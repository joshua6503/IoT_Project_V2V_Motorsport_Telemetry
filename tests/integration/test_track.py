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

def test_extrapolation_is_capped_at_one_telemetry_period():
    v = 72.0                                     # 20 m/s
    assert track.extrapolate_odo(100.0, v, 0.0) == 100.0
    assert track.extrapolate_odo(100.0, v, 0.1) == pytest.approx(102.0)
    cap = 100.0 + 20.0 * track.TELEMETRY_PERIOD_S
    assert track.extrapolate_odo(100.0, v, 0.2) == pytest.approx(cap)
    assert track.extrapolate_odo(100.0, v, 5.0) == pytest.approx(cap)   # never beyond one period
    assert track.extrapolate_odo(100.0, v, -1.0) == 100.0               # clock oddity
    assert track.extrapolate_odo(100.0, -5.0, 0.1) == 100.0             # no backwards motion


def test_snap_to_next_real_odo():
    n = track.TrackNode()
    n.update(100.0, 72.0, now=10.0)
    assert n.odo_at(10.1) == pytest.approx(102.0)
    n.update(101.5, 72.0, now=10.2)              # the real value is behind the extrapolation
    assert n.odo_at(10.2) == pytest.approx(101.5)


def test_no_data_no_position():
    n = track.TrackNode()
    assert n.fraction(0.0) is None and n.laps == 0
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
    assert n.fraction(1.4) == pytest.approx(0.003)
    assert track.odo_reset(None, 5.0) is False and track.odo_reset(5.0, 5.0) is False


def test_laps_use_the_real_odo_not_the_extrapolated_one():
    n = track.TrackNode()
    n.update(999.9, 360.0, now=1.0)                          # 100 m/s: crosses the line within 0.2 s
    assert n.odo_at(1.1) > L and n.laps == 0                 # marker past the line, lap not counted yet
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


def test_track_follows_the_simulated_drive_within_one_period():
    """Feed the dashboard model with what the simulator publishes: error never exceeds one period of travel."""
    drive, node = simulator.DrivingModel(), track.TrackNode()
    rng, t, worst = random.Random(1), 0.0, 0.0
    for seq in range(600):
        applied = drive.step(0.2)
        t += 0.2
        sample = simulator.make_telemetry("rw612-a", seq, int(t * 1000), rng, drive, applied)
        node.update(*track.parse_track_fields(sample), now=t)
        # between messages: what the dashboard would draw 0.15 s later vs the truth
        truth = drive.odo_m + drive.speed_kmh / 3.6 * 0.15
        worst = max(worst, abs(node.odo_at(t + 0.15) - truth))
    assert worst < simulator.V_MAX_KMH / 3.6 * 0.2          # under one period at top speed
