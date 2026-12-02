"""Pure helpers for the dashboard track view (decision D2): no Tk, no network, no matplotlib.

The node publishes its simulated distance travelled (`odo_m`) and speed (`speed_kmh`). The truth
about where a node is, is always the last published `odo_m` (`TrackNode.odo_m`): laps, reboot
detection and the label come from it.

For a fluid picture the marker is *displayed* at `disp_odo`, a presentation value that follows
`last odo_m + speed_kmh/3.6 x (time since that message)` and is blended toward each new published
`odo_m`. This is display smoothing only: the dashboard never integrates speed into a position of its
own, `disp_odo` is re-anchored to the published value on every message and nothing but the drawing
reads it (D2).
"""
from __future__ import annotations

import math

TRACK_LENGTH_M = 1000.0      # PROPOSED circuit length in metres; change here only
NODE_STALE_S = 2.0           # a node silent for longer than this freezes and is drawn grey
ALERT_FLASH_S = 3.0          # a marker flashes this long after an alert (= default command duration)
FLASH_HZ = 4.0               # flash rate of an alerting marker

ANIM_FPS = 30                # marker animation rate
MAX_FRAME_DT_S = 0.25        # a longer gap between two frames (window dragged, laptop asleep) counts as this
BLEND_S = 0.3                # a new published odo_m is blended in over about this time (95 % done)
SNAP_M = 50.0                # error larger than this (reboot, long gap): jump instead of blending
CATCHUP_FACTOR = 0.2         # while the display is ahead of the real position it still moves at this
                             # fraction of the speed (never backwards) until the real position catches up


def _valid_number(value, minimum: float = 0.0) -> bool:
    return (isinstance(value, (int, float)) and not isinstance(value, bool)
            and math.isfinite(value) and value >= minimum)


def parse_track_fields(data: dict) -> tuple[float | None, float | None]:
    """(odo_m, speed_kmh) from a telemetry payload. A missing or invalid field gives None."""
    odo = data.get("odo_m")
    speed = data.get("speed_kmh")
    return (float(odo) if _valid_number(odo) else None,
            float(speed) if _valid_number(speed) else None)


def wrap_odo(odo_m: float, length_m: float = TRACK_LENGTH_M) -> float:
    """Distance along the circuit from the start/finish line, in [0, length)."""
    return odo_m % length_m


def track_fraction(odo_m: float, length_m: float = TRACK_LENGTH_M) -> float:
    """Position on the circuit as a fraction in [0, 1)."""
    return wrap_odo(odo_m, length_m) / length_m


def lap_count(odo_m: float, length_m: float = TRACK_LENGTH_M) -> int:
    """Completed laps for a distance travelled."""
    return int(odo_m // length_m)


def extrapolate_odo(odo_m: float, speed_kmh: float, age_s: float,
                    max_age_s: float = NODE_STALE_S) -> float:
    """Last real odo advanced with the last speed for the time since that message.

    The age is limited to `max_age_s` (the stale limit): a silent node is never extrapolated further.
    """
    dt = min(max(age_s, 0.0), max_age_s)
    return odo_m + max(speed_kmh, 0.0) / 3.6 * dt


def blend_factor(dt: float, blend_s: float = BLEND_S) -> float:
    """Fraction of an error closed in dt seconds: 95 % of it after blend_s, whatever the frame rate."""
    return 1.0 - math.exp(-3.0 * max(dt, 0.0) / blend_s)


def step_display(disp: float, target: float, speed_kmh: float, dt: float,
                 blend_s: float = BLEND_S, snap_m: float = SNAP_M,
                 catchup: float = CATCHUP_FACTOR) -> float:
    """One animation step of the displayed odometer.

    `target` is the extrapolated real position now (last odo_m + speed x age). The display moves with
    the speed and closes its error to the target:
    - error larger than `snap_m`: jump to the target (reboot, long gap);
    - display behind the target: it speeds up and blends the error in over about `blend_s`;
    - display ahead of the target (the car braked): it is never moved backwards. It slows to
      `catchup` x the speed until the real position catches up.
    """
    if abs(target - disp) > snap_m:
        return target
    advance = max(speed_kmh, 0.0) / 3.6 * dt
    err = target - (disp + advance)           # what is still missing after moving with the speed
    if err >= 0.0:
        advance += err * blend_factor(dt, blend_s)
    else:
        advance = max(advance + err * blend_factor(dt, blend_s), advance * catchup)
    return disp + max(advance, 0.0)


def blend_value(current: float, target: float, dt: float, blend_s: float = BLEND_S) -> float:
    """Ease a displayed number (the speed label) toward its published value."""
    return current + (target - current) * blend_factor(dt, blend_s)


def is_stale(last_seen: float | None, now: float, online: bool = True,
             limit_s: float = NODE_STALE_S) -> bool:
    """True when the node must be drawn grey: offline, never seen, or silent for more than limit_s."""
    return (not online) or last_seen is None or now - last_seen > limit_s


def odo_reset(previous_m: float | None, new_m: float) -> bool:
    """True when odo_m went down: the node rebooted (odo is monotonic until then)."""
    return previous_m is not None and new_m < previous_m


def alert_active(alert_until: float | None, now: float) -> bool:
    return alert_until is not None and now < alert_until


def flash_on(now: float, hz: float = FLASH_HZ) -> bool:
    """Square wave: True for the first half of each flash period."""
    return int(now * hz * 2) % 2 == 0


class TrackNode:
    """Last published odo/speed of one node, plus the smoothed values used to draw it."""

    def __init__(self, length_m: float = TRACK_LENGTH_M):
        self.length_m = length_m
        self.odo_m: float | None = None      # THE truth: last published odo_m
        self.speed_kmh: float = 0.0          # last published speed
        self.stamp: float | None = None      # monotonic time of the last message that carried odo_m
        self.last_seen: float | None = None  # monotonic time of any message with track data
        self.resets = 0
        self.disp_odo: float | None = None   # drawn position (smoothing only, never fed back)
        self.disp_speed: float = 0.0         # drawn speed label
        self._anim_t: float | None = None    # time of the previous animate() call

    def update(self, odo_m: float | None, speed_kmh: float | None, now: float) -> bool:
        """Feed a telemetry sample. Returns True when odo_m dropped (node rebooted)."""
        reset = False
        if speed_kmh is not None:
            self.speed_kmh = speed_kmh
            self.last_seen = now
        if odo_m is not None:
            reset = odo_reset(self.odo_m, odo_m)
            if reset:
                self.resets += 1
                self.disp_odo = odo_m                # reboot: the display restarts too, no blending
                self.disp_speed = self.speed_kmh
            self.odo_m, self.stamp, self.last_seen = odo_m, now, now
        return reset

    def update_speed(self, speed_kmh: float, now: float) -> None:
        """Speed from the sensor/speed_kmh topic (used for extrapolation only)."""
        self.speed_kmh = speed_kmh
        self.last_seen = now

    def target_at(self, now: float) -> float | None:
        """Last published odo_m advanced with the last speed: where the node is expected to be now."""
        if self.odo_m is None or self.stamp is None:
            return None
        return extrapolate_odo(self.odo_m, self.speed_kmh, now - self.stamp)

    def animate(self, now: float, online: bool = True) -> float | None:
        """Advance the drawn position to `now` (call once per frame). Returns the displayed odo.

        A stale node freezes: its drawn position and speed stop changing.
        """
        target = self.target_at(now)
        if target is None:
            return None
        dt = 0.0 if self._anim_t is None else min(max(now - self._anim_t, 0.0), MAX_FRAME_DT_S)
        self._anim_t = now
        if self.disp_odo is None:
            self.disp_odo, self.disp_speed = target, self.speed_kmh
        elif not self.stale(now, online):
            self.disp_odo = step_display(self.disp_odo, target, self.speed_kmh, dt)
            self.disp_speed = blend_value(self.disp_speed, self.speed_kmh, dt)
        return self.disp_odo

    def display_fraction(self) -> float | None:
        return None if self.disp_odo is None else track_fraction(self.disp_odo, self.length_m)

    @property
    def laps(self) -> int:
        """Completed laps from the last real odo (never from the smoothed one: no flicker)."""
        return 0 if self.odo_m is None else lap_count(self.odo_m, self.length_m)

    def stale(self, now: float, online: bool = True) -> bool:
        return is_stale(self.last_seen, now, online)


def stadium_point(fraction: float, cx: float, cy: float, width: float, height: float
                  ) -> tuple[float, float, float, float]:
    """Point on a racetrack-shaped (stadium) circuit and its outward unit normal.

    The circuit is two straights joined by two half circles, `width` x `height` centred on
    (cx, cy), canvas coordinates (y grows down). Fraction 0 is the middle of the bottom straight
    (start/finish line); travel then goes right, up and over the top, i.e. counter-clockwise.
    Returns (x, y, nx, ny).
    """
    r = height / 2.0
    s = max(width - height, 0.0)              # straight length
    arc = math.pi * r
    total = 2.0 * s + 2.0 * arc
    d = (fraction % 1.0) * total
    half = s / 2.0
    if d < half:                              # bottom straight, right half
        return cx + d, cy + r, 0.0, 1.0
    d -= half
    if d < arc:                               # right semicircle, bottom -> top
        phi = d / r
        return (cx + half + r * math.sin(phi), cy + r * math.cos(phi),
                math.sin(phi), math.cos(phi))
    d -= arc
    if d < s:                                 # top straight, right -> left
        return cx + half - d, cy - r, 0.0, -1.0
    d -= s
    if d < arc:                               # left semicircle, top -> bottom
        phi = d / r
        return (cx - half - r * math.sin(phi), cy - r * math.cos(phi),
                -math.sin(phi), -math.cos(phi))
    d -= arc                                  # bottom straight, left half
    return cx - half + d, cy + r, 0.0, 1.0


def lane_offsets(count: int, band_w: float, margin: float = 0.0) -> list[float]:
    """Signed offsets from the centre line, one lane per node, all inside the asphalt band.

    Lane i of n sits at (i+1)/(n+1) of the band width measured from the inner edge: two nodes ride at
    1/3 and 2/3. Positive = outside of the circuit. `margin` keeps the marker radius inside the band.
    """
    limit = max(band_w / 2.0 - margin, 0.0)
    return [max(-limit, min(limit, (-0.5 + (i + 1) / (count + 1)) * band_w)) for i in range(count)]


def lane_point(fraction: float, cx: float, cy: float, width: float, height: float,
               offset: float) -> tuple[float, float, float, float]:
    """stadium_point() moved `offset` along the outward normal (the lane position)."""
    x, y, nx, ny = stadium_point(fraction, cx, cy, width, height)
    return x + nx * offset, y + ny * offset, nx, ny


def centerline_offset(x: float, y: float, cx: float, cy: float, width: float, height: float) -> float:
    """Signed distance of a point from the circuit centre line, positive = outside. Inverse of lane_point."""
    r = height / 2.0
    half = max(width - height, 0.0) / 2.0
    dx = abs(x - cx)
    if dx <= half:                            # beside a straight
        return abs(y - cy) - r
    return math.hypot(dx - half, y - cy) - r  # around a half circle
