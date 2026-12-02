"""Track view (decision D2): pure helpers, the driving simulator and the contract of what it publishes."""
from __future__ import annotations

import json
import math
import random

import pytest

import dashboard
import simulator
import track

L = track.TRACK_LENGTH_M


# -- odo -> position, laps -----------------------------------------------------

@pytest.mark.parametrize("odo,frac,laps", [
    (0.0, 0.0, 0), (250.0, 0.25, 0), (999.9, 0.9999, 0),
    (1000.0, 0.0, 1), (1250.0, 0.25, 1), (3500.0, 0.5, 3),
])
def test_fraction_and_laps(odo, frac, laps):
    assert track.track_fraction(odo) == pytest.approx(frac)
    assert track.lap_count(odo) == laps


def test_custom_track_length():
    assert track.track_fraction(150.0, 100.0) == pytest.approx(0.5)
    assert track.lap_count(150.0, 100.0) == 1


# -- extrapolation ---------------------------------------------------------------

def test_extrapolation_follows_speed_and_stops_at_the_stale_limit():
    v = 72.0                                     # 20 m/s
    assert track.extrapolate_odo(100.0, v, 0.0) == 100.0
    assert track.extrapolate_odo(100.0, v, 0.1) == pytest.approx(102.0)
    assert track.extrapolate_odo(100.0, v, 1.0) == pytest.approx(120.0)      # more than one telemetry period
    cap = 100.0 + 20.0 * track.NODE_STALE_S
    assert track.extrapolate_odo(100.0, v, 5.0) == pytest.approx(cap)        # a silent node stops advancing
    assert track.extrapolate_odo(100.0, v, -1.0) == 100.0                    # clock oddity
    assert track.extrapolate_odo(100.0, -5.0, 0.1) == 100.0                  # no backwards motion


def test_target_is_last_published_odo_plus_speed_times_age():
    n = track.TrackNode()
    n.update(100.0, 72.0, now=10.0)
    assert n.target_at(10.1) == pytest.approx(102.0)
    n.update(101.5, 72.0, now=10.2)              # a new real value replaces the old one, no memory of it
    assert n.target_at(10.2) == pytest.approx(101.5)


def test_no_data_no_position():
    n = track.TrackNode()
    assert n.target_at(0.0) is None and n.animate(0.0) is None
    assert n.display_fraction() is None and n.laps == 0
    assert n.stale(0.0) is True


# -- stale -------------------------------------------------------------------------

def test_stale_rules():
    assert track.is_stale(None, 5.0)                         # never seen
    assert not track.is_stale(10.0, 11.9)
    assert not track.is_stale(10.0, 12.0)                    # exactly 2 s is still fresh
    assert track.is_stale(10.0, 12.01)                       # more than 2 s
    assert track.is_stale(10.0, 10.1, online=False)          # offline wins


def test_tracknode_stale_follows_last_message():
    n = track.TrackNode()
    n.update(10.0, 30.0, now=100.0)
    assert not n.stale(101.0) and n.stale(102.5) and n.stale(100.5, online=False)


# -- reboot --------------------------------------------------------------------------

def test_odo_drop_restarts_laps_without_crashing():
    n = track.TrackNode()
    assert n.update(2500.0, 80.0, now=1.0) is False
    assert n.laps == 2
    assert n.update(2501.0, 80.0, now=1.2) is False
    assert n.update(3.0, 5.0, now=1.4) is True               # reboot
    assert n.laps == 0 and n.resets == 1
    assert n.display_fraction() == pytest.approx(0.003)     # the drawing restarts too, no blending
    assert track.odo_reset(None, 5.0) is False and track.odo_reset(5.0, 5.0) is False


def test_laps_use_the_real_odo_not_the_extrapolated_one():
    n = track.TrackNode()
    n.update(999.9, 360.0, now=1.0)                          # 100 m/s: crosses the line within 0.2 s
    assert n.target_at(1.1) > L and n.laps == 0              # marker past the line, lap not counted yet
    n.update(1010.0, 360.0, now=1.2)
    assert n.laps == 1


# -- telemetry parsing ------------------------------------------------------------------

def test_parse_track_fields():
    assert track.parse_track_fields({"odo_m": 12.5, "speed_kmh": 40}) == (12.5, 40.0)
    assert track.parse_track_fields({}) == (None, None)
    assert track.parse_track_fields({"odo_m": -1, "speed_kmh": -2}) == (None, None)
    assert track.parse_track_fields({"odo_m": None, "speed_kmh": "fast"}) == (None, None)
    assert track.parse_track_fields({"odo_m": True, "speed_kmh": math.inf}) == (None, None)
    assert track.parse_track_fields({"odo_m": 5, "speed_kmh": math.nan}) == (5.0, None)


# -- alert flash ---------------------------------------------------------------------------

def test_alert_active_and_flash():
    assert not track.alert_active(None, 1.0)
    assert track.alert_active(4.0, 3.99) and not track.alert_active(4.0, 4.0)
    assert track.flash_on(0.0) and not track.flash_on(0.13) and track.flash_on(0.26)


# -- geometry -----------------------------------------------------------------------------

def test_stadium_start_is_middle_of_bottom_straight_and_closes():
    cx, cy, w, h = 300.0, 200.0, 400.0, 200.0
    x, y, nx, ny = track.stadium_point(0.0, cx, cy, w, h)
    assert (x, y, nx, ny) == pytest.approx((cx, cy + h / 2, 0.0, 1.0))
    assert track.stadium_point(1.0, cx, cy, w, h) == pytest.approx((x, y, nx, ny))


def test_stadium_points_stay_on_the_circuit_and_are_continuous():
    cx, cy, w, h = 300.0, 200.0, 400.0, 200.0
    r, half = h / 2, (w - h) / 2
    prev = None
    for i in range(1001):
        x, y, nx, ny = track.stadium_point(i / 1000, cx, cy, w, h)
        assert math.hypot(nx, ny) == pytest.approx(1.0)
        if abs(x - cx) <= half:
            assert abs(y - cy) == pytest.approx(r)               # on a straight
        else:
            assert math.hypot(abs(x - cx) - half, y - cy) == pytest.approx(r)   # on an arc
        if prev:
            assert math.hypot(x - prev[0], y - prev[1]) < 6.0   # no jumps (perimeter ~1228 / 1000)
        prev = (x, y)


def test_stadium_quarter_points():
    cx, cy, w, h = 0.0, 0.0, 400.0, 200.0
    total = 2 * 200.0 + 2 * math.pi * 100.0
    x, y, *_ = track.stadium_point((100.0 + math.pi * 50.0) / total, cx, cy, w, h)   # right end
    assert (x, y) == pytest.approx((200.0, 0.0), abs=1e-6)
    x, y, *_ = track.stadium_point(0.5, cx, cy, w, h)                                  # left-right symmetric
    assert (x, y) == pytest.approx((0.0, -100.0), abs=1e-6)                           # middle of the top


def test_degenerate_circle():
    x, y, *_ = track.stadium_point(0.25, 0.0, 0.0, 100.0, 100.0)
    assert (x, y) == pytest.approx((50.0, 0.0), abs=1e-6)


# -- simulator driving pattern ----------------------------------------------------------------

def run_model(model: simulator.DrivingModel, seconds: float, dt: float = 0.2):
    out = []
    for _ in range(int(seconds / dt)):
        applied = model.step(dt)
        out.append((applied, model.speed_kmh, model.odo_m))
    return out


def test_driving_model_is_monotonic_and_bounded():
    odo, rows = 0.0, run_model(simulator.DrivingModel(), 180.0)
    for (tps, brake), speed, o in rows:
        assert 0.0 <= tps <= 100.0 and 0.0 <= brake <= 100.0
        assert 0.0 <= speed <= simulator.V_MAX_KMH
        assert o >= odo
        odo = o
    assert odo > 3 * L                                     # several laps in three minutes


def test_driving_model_has_visible_hard_brakes():
    rows = run_model(simulator.DrivingModel(), 120.0)
    hard = [i for i, ((_t, b), _s, _o) in enumerate(rows) if b >= simulator.HARD_BRAKE_PCT]
    assert hard, "pattern must contain hard brakes"
    first, last = hard[0], hard[0]
    while last + 1 in hard:
        last += 1                                           # end of the first contiguous brake
    drop = rows[first - 1][1] - rows[last][1]
    assert drop > 40.0, f"a hard brake must cut at least 40 km/h, got {drop:.1f}"
    assert rows[last][1] > 0.0, "the car must slow down, not stop dead"


def test_driving_model_offset_and_reboot():
    a, b = simulator.DrivingModel(0.0), simulator.DrivingModel(17.0)
    assert a.inputs() != b.inputs() or run_model(a, 30)[-1] != run_model(b, 30)[-1]
    a.step(1.0)
    a.reboot()
    assert a.odo_m == 0.0 and a.speed_kmh == 0.0


def test_driven_telemetry_matches_schema_and_sensor_topics(validator_for):
    validator = validator_for("telemetry")
    rng = random.Random(7)
    drive = simulator.DrivingModel()
    for seq in range(400):
        applied = drive.step(0.2)
        sample = simulator.make_telemetry("rw612-a", seq, seq * 200, rng, drive, applied)
        validator.validate(json.loads(json.dumps(sample)))
        assert sample["odo_m"] == pytest.approx(drive.odo_m, abs=0.05)
        for leaf, text in simulator.make_sensor_messages("rw612-a", sample):
            node, var, value = dashboard.parse_sensor(f"v2v/rw612-a/{leaf}", text.encode())
            assert value == pytest.approx(sample[var], abs=0.05)


def test_hard_brake_alert_payload_matches_schema(validator_for):
    validator_for("alert").validate(simulator.make_hard_brake_alert("rw612-a", 3, 1234))


def test_track_follows_the_simulated_drive():
    """Feed the dashboard model what the simulator publishes, animate at 30 fps: the drawn position
    stays close to the truth and never runs backwards."""
    drive, node = simulator.DrivingModel(), track.TrackNode()
    rng, t, worst, prev = random.Random(1), 0.0, 0.0, 0.0
    frame = 1.0 / track.ANIM_FPS
    for seq in range(600):                                   # 5 Hz telemetry for 2 minutes
        applied = drive.step(0.2)
        sample = simulator.make_telemetry("rw612-a", seq, int(t * 1000), rng, drive, applied)
        node.update(*track.parse_track_fields(sample), now=t)
        for k in range(6):                                   # ~6 frames between two messages
            f = t + k * frame
            disp = node.animate(f)
            assert disp >= prev - 1e-9, "the drawn position went backwards"
            prev = disp
            truth = drive.odo_m + drive.speed_kmh / 3.6 * k * frame
            worst = max(worst, abs(disp - truth))
        t += 0.2
    assert worst < 8.0, f"drawn position strayed {worst:.1f} m from the published one"


# -- smooth display: blend, no backwards, snap, stale freeze -----------------------------------

def run_display(node: track.TrackNode, t0: float, seconds: float, fps: int = track.ANIM_FPS):
    out, t = [], t0
    for _ in range(int(seconds * fps)):
        out.append((t, node.animate(t)))
        t += 1.0 / fps
    return out


def test_blend_factor_is_95_percent_at_blend_time_and_frame_rate_independent():
    assert track.blend_factor(track.BLEND_S) == pytest.approx(1 - math.exp(-3))
    assert track.blend_factor(0.0) == 0.0
    one = 1 - track.blend_factor(0.1)
    two = (1 - track.blend_factor(0.05)) ** 2
    assert one == pytest.approx(two)


def test_step_display_steady_state_moves_with_speed():
    disp = 100.0
    for _ in range(30):
        disp = track.step_display(disp, disp + 20.0 / 30, 72.0, 1 / 30)   # target advances 20 m/s too
    assert disp == pytest.approx(120.0)


def test_step_display_blends_a_small_error_without_snapping():
    disp = 100.0
    target = 105.0                                           # 5 m behind, car stopped
    first = track.step_display(disp, target, 0.0, 1 / 30)
    assert disp < first < target                             # moved part of the way, no jump
    for _ in range(int(track.BLEND_S * 30)):
        disp = track.step_display(disp, target, 0.0, 1 / 30)
    assert target - disp < 0.06 * 5.0                        # about 95 % blended in ~300 ms


def test_step_display_snaps_when_the_error_is_large():
    assert track.step_display(100.0, 100.0 + track.SNAP_M + 0.1, 50.0, 1 / 30) == 100.0 + track.SNAP_M + 0.1
    assert track.step_display(500.0, 100.0, 50.0, 1 / 30) == 100.0        # far ahead: snap too
    near = track.step_display(100.0, 100.0 + track.SNAP_M - 1.0, 0.0, 1 / 30)
    assert near < 100.0 + track.SNAP_M - 1.0                              # at the threshold: still a blend


def test_step_display_never_goes_backwards_and_slows_while_ahead():
    disp, target, v = 110.0, 100.0, 72.0                     # display 10 m ahead of the real position
    last = disp
    for _ in range(200):
        disp = track.step_display(disp, target, v, 1 / 30)
        assert disp >= last                                   # never backwards
        assert disp - last <= v / 3.6 / 30 + 1e-9             # never faster than the speed
        last = disp
        target += v / 3.6 / 30                                # the real position moves on
        if disp <= target:
            break
    else:
        pytest.fail("the display never let the real position catch up")
    slowed = track.step_display(110.0, 100.0, v, 1 / 30)
    assert 110.0 < slowed < 110.0 + v / 3.6 / 30 * 0.5       # visibly slower than the speed


def test_step_display_holds_when_ahead_and_stopped():
    assert track.step_display(110.0, 100.0, 0.0, 1 / 30) == 110.0


def test_display_never_runs_backwards_when_a_message_lands_behind():
    n = track.TrackNode()
    n.update(100.0, 72.0, now=0.0)
    frames = run_display(n, 0.0, 0.3)
    shown = frames[-1][1]
    assert shown > 105.0
    n.update(shown - 4.0, 72.0, now=0.3)                      # the real position is 4 m behind the picture
    prev = shown
    for t, d in run_display(n, 0.3, 1.0):
        assert d >= prev
        prev = d


def test_display_blends_toward_a_new_real_odo_without_jumping():
    n = track.TrackNode()
    n.update(100.0, 0.0, now=0.0)
    run_display(n, 0.0, 0.2)
    before = n.disp_odo
    n.update(103.0, 0.0, now=0.2)                             # 3 m ahead of the picture, car "stopped"
    t = 0.2
    nxt = n.animate(t + 1 / 30)
    assert before < nxt < 103.0                               # moved toward it, did not jump
    for t, d in run_display(n, 0.2, 0.5):
        pass
    assert n.disp_odo == pytest.approx(103.0, abs=0.2)


def test_display_snaps_on_a_large_error_and_on_reboot():
    n = track.TrackNode()
    n.update(100.0, 0.0, now=0.0)
    run_display(n, 0.0, 0.2)
    n.update(100.0 + track.SNAP_M + 20.0, 0.0, now=0.2)
    assert n.animate(0.2 + 1 / 30) == pytest.approx(100.0 + track.SNAP_M + 20.0)
    n.update(5.0, 0.0, now=0.3)                               # odo dropped: reboot
    assert n.disp_odo == 5.0 and n.resets == 1                # resets at once, even though it is backwards
    assert n.animate(0.3 + 1 / 30) == pytest.approx(5.0)


def test_display_freezes_when_stale_and_follows_again_after():
    n = track.TrackNode()
    n.update(100.0, 72.0, now=0.0)
    run_display(n, 0.0, 1.0)
    run_display(n, 1.0, 1.5)                                  # silent for 2.5 s in total
    frozen = n.disp_odo
    assert n.stale(2.6)
    for t, d in run_display(n, 2.6, 1.0):
        assert d == frozen                                    # frozen while stale
    n.update(frozen + 1.0, 72.0, now=3.6)                     # the node is back
    assert not n.stale(3.6)
    assert n.animate(3.6 + 1 / 30) > frozen


def test_display_freezes_when_offline():
    n = track.TrackNode()
    n.update(100.0, 72.0, now=0.0)
    run_display(n, 0.0, 0.5)
    frozen = n.disp_odo
    for t in (0.6, 0.7, 0.8):
        assert n.animate(t, online=False) == frozen


def test_displayed_speed_eases_to_the_published_one():
    n = track.TrackNode()
    n.update(0.0, 100.0, now=0.0)
    n.animate(0.0)
    n.update(10.0, 40.0, now=0.1)
    first = n.animate(0.1 + 1 / 30)
    assert 40.0 < n.disp_speed < 100.0
    run_display(n, 0.2, 0.6)
    assert n.disp_speed == pytest.approx(40.0, abs=1.0)
    assert first is not None


def test_truth_is_always_the_last_published_odo():
    """D2: smoothing never feeds back into the position state."""
    n = track.TrackNode()
    n.update(100.0, 72.0, now=0.0)
    run_display(n, 0.0, 1.0)
    assert n.odo_m == 100.0 and n.laps == 0                   # untouched by the animation
    n.update(1000.5, 72.0, now=1.0)
    assert n.laps == 1 and n.odo_m == 1000.5


# -- lanes stay on the asphalt -------------------------------------------------------------------

BAND, MARKER = 44.0, 9.0


@pytest.mark.parametrize("count", [1, 2, 3, 4, 6])
@pytest.mark.parametrize("size", [(400.0, 240.0), (520.0, 300.0), (300.0, 300.0), (800.0, 200.0)])
def test_every_lane_point_lies_between_the_band_edges(count, size):
    w, h = size
    cx, cy = 400.0, 300.0
    offsets = track.lane_offsets(count, BAND, MARKER)
    assert len(offsets) == count
    for i, off in enumerate(offsets):
        assert abs(off) + MARKER <= BAND / 2 + 1e-9, "marker must be fully inside the band"
        for k in range(2001):
            odo = k * 0.5 * track.TRACK_LENGTH_M / 100.0       # many odo positions, several laps
            x, y, _nx, _ny = track.lane_point(track.track_fraction(odo), cx, cy, w, h, off)
            signed = track.centerline_offset(x, y, cx, cy, w, h)
            assert signed == pytest.approx(off, abs=1e-6)
            assert -BAND / 2 <= signed <= BAND / 2             # between the inner and the outer edge


def test_two_lanes_ride_at_one_third_and_two_thirds_of_the_band():
    inner, outer = track.lane_offsets(2, BAND)
    assert inner == pytest.approx(-BAND / 6) and outer == pytest.approx(BAND / 6)
    assert (inner + BAND / 2) / BAND == pytest.approx(1 / 3)
    assert (outer + BAND / 2) / BAND == pytest.approx(2 / 3)
    assert track.lane_offsets(1, BAND) == [0.0]


def test_centerline_offset_inverts_lane_point_on_both_straights_and_arcs():
    cx, cy, w, h = 0.0, 0.0, 400.0, 200.0
    for frac in (0.0, 0.1, 0.25, 0.4, 0.5, 0.6, 0.75, 0.9):
        for off in (-15.0, 0.0, 15.0):
            x, y, *_ = track.lane_point(frac, cx, cy, w, h, off)
            assert track.centerline_offset(x, y, cx, cy, w, h) == pytest.approx(off, abs=1e-6)


# -- the real canvas: markers inside the band, ~30 fps loop moves items only -------------------------

tk = pytest.importorskip("tkinter")


@pytest.fixture(scope="session")
def tk_root():
    """One Tk interpreter for the whole session (creating several in one process is flaky on Windows)."""
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        pytest.skip(f"no display for Tk: {exc}")
    root.withdraw()
    yield root
    root.destroy()


@pytest.fixture
def view(tk_root):
    frame = tk.Frame(tk_root)
    v = dashboard.TrackView(frame)
    v.layout(620, 400)
    yield v
    frame.destroy()


class FakeCard:
    def __init__(self):
        self.track = track.TrackNode()
        self.online = True
        self.alert_until = None


def canvas_offset(view, item):
    x0, y0, x1, y1 = view.canvas.coords(item)
    cx, cy, w, h = view.geom
    return track.centerline_offset((x0 + x1) / 2, (y0 + y1) / 2, cx, cy, w, h)


def test_canvas_markers_stay_on_the_asphalt_for_two_and_three_nodes(view):
    for n_nodes in (2, 3):
        cards = [FakeCard() for _ in range(n_nodes)]
        nodes = [(f"n{i}", c, "#1f5fbf") for i, c in enumerate(cards)]
        for step in range(400):
            now = step / track.ANIM_FPS
            for i, c in enumerate(cards):
                if step % 6 == 0:
                    c.track.update(step * 3.1 + i * 400.0, 40.0 * 3.6, now)   # ~110 km/h, spread out
            view.update(nodes, now)
            for i in range(n_nodes):
                off = canvas_offset(view, view.items[f"n{i}"][0])
                assert abs(off) + view.MARKER_R <= view.BAND_W / 2 + 1e-6, (n_nodes, i, step, off)


def test_canvas_loop_only_moves_items(view):
    card = FakeCard()
    card.track.update(100.0, 72.0, 0.0)
    nodes = [("a", card, "#1f5fbf")]
    view.update(nodes, 0.0)
    static_before = view.canvas.find_withtag("static")
    marker = view.items["a"][0]
    c1 = view.canvas.coords(marker)
    view.update(nodes, 1 / 30)
    assert view.canvas.find_withtag("static") == static_before       # the circuit was not redrawn
    assert view.canvas.coords(marker) != c1                         # the marker moved
    moved = view.canvas.coords(marker)
    shown = dict(view.shown)
    view.update(nodes, 1 / 30)                                       # same frame again: nothing changed
    assert view.canvas.coords(marker) == moved and view.shown == shown


def test_canvas_marker_goes_grey_and_freezes_when_stale(view):
    card = FakeCard()
    card.track.update(100.0, 72.0, 0.0)
    nodes = [("a", card, "#1f5fbf")]
    for k in range(30):
        view.update(nodes, k / 30)
    marker = view.items["a"][0]
    for k in range(30, 150):                                          # silence: 5 s
        view.update(nodes, k / 30)
    frozen = view.canvas.coords(marker)
    for k in range(150, 180):
        view.update(nodes, k / 30)
    assert view.canvas.coords(marker) == frozen
    assert view.canvas.itemcget(marker, "fill") == view.GREY
