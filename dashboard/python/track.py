"""Pure helpers for the dashboard track view (decision D2): no Tk, no network, no matplotlib.

The node publishes its simulated distance travelled (`odo_m`) and speed (`speed_kmh`). The
dashboard never integrates speed: it only places the node on the circuit from the last published
`odo_m`, and between two messages it extrapolates with the last speed for at most one telemetry
period, then snaps to the next real value.
"""
from __future__ import annotations

import math

TRACK_LENGTH_M = 1000.0      # PROPOSED circuit length in metres; change here only
TELEMETRY_PERIOD_S = 0.2     # extrapolation cap: one telemetry period (>= 5 Hz, interfaces/mqtt-topics.md)
NODE_STALE_S = 2.0           # a node silent for longer than this is drawn grey
ALERT_FLASH_S = 3.0          # a marker flashes this long after an alert (= default command duration)
FLASH_HZ = 4.0               # flash rate of an alerting marker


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
                    period_s: float = TELEMETRY_PERIOD_S) -> float:
    """Last real odo advanced with the last speed, for at most one telemetry period."""
    dt = min(max(age_s, 0.0), period_s)
    return odo_m + max(speed_kmh, 0.0) / 3.6 * dt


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
    """Last published odo/speed of one node, and where to draw it at time `now`."""

    def __init__(self, length_m: float = TRACK_LENGTH_M, period_s: float = TELEMETRY_PERIOD_S):
        self.length_m = length_m
        self.period_s = period_s
        self.odo_m: float | None = None
        self.speed_kmh: float = 0.0
        self.stamp: float | None = None      # monotonic time of the last message that carried odo_m
        self.last_seen: float | None = None  # monotonic time of any message with track data
        self.resets = 0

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
            self.odo_m, self.stamp, self.last_seen = odo_m, now, now
        return reset

    def update_speed(self, speed_kmh: float, now: float) -> None:
        """Speed from the sensor/speed_kmh topic (used for extrapolation only)."""
        self.speed_kmh = speed_kmh
        self.last_seen = now

    def odo_at(self, now: float) -> float | None:
        if self.odo_m is None or self.stamp is None:
            return None
        return extrapolate_odo(self.odo_m, self.speed_kmh, now - self.stamp, self.period_s)

    def fraction(self, now: float) -> float | None:
        odo = self.odo_at(now)
        return None if odo is None else track_fraction(odo, self.length_m)

    @property
    def laps(self) -> int:
        """Completed laps from the last real odo (never from the extrapolated one: no flicker)."""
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
