"""Step-response metrics for the fan PID dashboard (pure: no GUI, no serial).

A step starts where the reference changes by at least `threshold` percentage points between two samples,
or at a time given in `cmd_times` (an `r <pct>` command sent from the dashboard). It lasts until the next
step or the end of the data. For each step:

    t_r   rise time, 10 % -> 90 % of the change, s (linear interpolation between samples)
    t_s   settling time: from the step to the last sample outside the band (band_pct % of |change|), s
    M_p   overshoot beyond the final reference, % of |change| (0 if none)
    e_ss  mean of (ref - y) over the last 10 % of the window, percentage points
    u_max largest duty in the window, %, and whether u saturated (<= 0 or >= 100)

status: "settled" (inside the band for at least `hold_s` at the end), "in_progress" (last step, not yet
settled) or "not_settled" (the next step came first).

Measurement noise: the fan's speed has a noise of about 1 pp (sigma at 70 %, node B bench 2026-12-03), larger than a
2 % band on a 30-point step. `analyze(..., smooth_s=0.5)` first applies a centred moving average of about 0.5 s to y
(zero lag: it does not move t_r or t_s) and computes every metric on the smoothed y. Near the end of the data the
window shrinks to the samples available.
"""
from __future__ import annotations

from dataclasses import dataclass, field

DEFAULT_THRESHOLD = 5.0   # percentage points of ref between two samples
DEFAULT_BAND_PCT = 2.0    # settling band, % of the step size (the live dashboard uses LIVE_BAND_PCT)
LIVE_BAND_PCT = 5.0       # default band in the dashboard (Joshua 2026-12-03)
DEFAULT_SMOOTH_S = 0.5    # centred moving average applied to y before the metrics
DEFAULT_HOLD_S = 1.0      # time inside the band at the end of an open step to call it settled
SAT_EPS = 0.05            # u within this of 0 / 100 counts as saturated
CMD_LAG_S = 1.0           # a command's ref change must show up within this time


@dataclass
class Sample:
    t: float      # s
    ref: float    # %
    y: float      # %
    u: float      # %


@dataclass
class StepResult:
    t0: float
    r_from: float
    r_to: float
    t_r: float | None = None
    t_s: float | None = None
    m_p: float = 0.0
    e_ss: float | None = None
    u_max: float = 0.0
    saturated: bool = False
    status: str = "in_progress"
    n: int = 0
    extra: dict = field(default_factory=dict)

    def row(self) -> tuple[str, ...]:
        """Display strings: from -> to, t_r, t_s, M_p, e_ss (the time column is added by the GUI)."""
        def f(v, fmt):
            return "--" if v is None else format(v, fmt)
        t_s = {"in_progress": "en curso", "not_settled": "no asentó"}.get(self.status, f(self.t_s, ".2f"))
        return (f"{self.r_from:.1f} → {self.r_to:.1f}", f(self.t_r, ".2f"), t_s, f"{self.m_p:.1f}",
                f(self.e_ss, ".2f"), f"{self.u_max:.1f}{' sat' if self.saturated else ''}")


def detect_steps(samples: list[Sample], threshold: float = DEFAULT_THRESHOLD,
                 cmd_times: list[float] | tuple[float, ...] = ()) -> list[int]:
    """Indices where a step starts (the first sample with the new reference)."""
    idx = []
    for k in range(1, len(samples)):
        if abs(samples[k].ref - samples[k - 1].ref) >= threshold:
            idx.append(k)
    for tc in cmd_times:
        # The command is stamped before the node applies it: the step is the first later sample (within
        # CMD_LAG_S) whose ref differs from the one before the command. No change = no step.
        k0 = next((i for i, s in enumerate(samples) if s.t >= tc), None)
        if k0 is None or k0 == 0:
            continue
        before = samples[k0 - 1].ref
        k = next((i for i in range(k0, len(samples))
                  if samples[i].t - tc <= CMD_LAG_S and samples[i].ref != before), None)
        if k is not None and all(abs(k - j) > 1 for j in idx):
            idx.append(k)
    return sorted(set(idx))


def _crossing_time(seg: list[Sample], level: float, rising: bool) -> float | None:
    """First time y crosses `level` in the step direction, interpolated."""
    for a, b in zip(seg, seg[1:]):
        if rising and a.y < level <= b.y or (not rising) and a.y > level >= b.y:
            if b.y == a.y:
                return b.t
            return a.t + (level - a.y) * (b.t - a.t) / (b.y - a.y)
    if seg and (seg[0].y >= level if rising else seg[0].y <= level):
        return seg[0].t
    return None


def step_metrics(seg: list[Sample], r_from: float, band_pct: float = DEFAULT_BAND_PCT,
                 is_last: bool = True, hold_s: float = DEFAULT_HOLD_S) -> StepResult:
    """Metrics of one window `seg` that starts at the step sample."""
    r_to = seg[0].ref
    res = StepResult(t0=seg[0].t, r_from=r_from, r_to=r_to, n=len(seg))
    delta = r_to - r_from
    res.u_max = max(s.u for s in seg)
    res.saturated = any(s.u >= 100.0 - SAT_EPS or s.u <= SAT_EPS for s in seg)
    tail = seg[-max(1, len(seg) // 10):]
    res.e_ss = sum(s.ref - s.y for s in tail) / len(tail)
    if delta == 0:
        res.status = "settled"
        return res
    rising = delta > 0
    y0 = r_from

    t10 = _crossing_time(seg, y0 + 0.1 * delta, rising)
    t90 = _crossing_time(seg, y0 + 0.9 * delta, rising)
    if t10 is not None and t90 is not None and t90 >= t10:
        res.t_r = t90 - t10

    peak = max(s.y for s in seg) if rising else min(s.y for s in seg)
    over = (peak - r_to) if rising else (r_to - peak)
    res.m_p = max(0.0, over / abs(delta) * 100.0)

    band = abs(delta) * band_pct / 100.0
    last_out = None
    for i, s in enumerate(seg):
        if abs(s.y - r_to) > band:
            last_out = i
    if last_out is None:
        settle_idx = 0
    elif last_out + 1 < len(seg):
        settle_idx = last_out + 1
    else:
        settle_idx = None

    if settle_idx is not None:
        inside_for = seg[-1].t - seg[settle_idx].t
        if is_last and inside_for < hold_s:
            res.status = "in_progress"
        else:
            res.status = "settled"
            res.t_s = seg[settle_idx].t - seg[0].t
    else:
        res.status = "in_progress" if is_last else "not_settled"
    return res


def centered_ma(values: list[float], half: int) -> list[float]:
    """Centred moving average over 2*half+1 samples (zero phase); the window shrinks at both ends."""
    if half <= 0:
        return list(values)
    n = len(values)
    prefix = [0.0]
    for v in values:
        prefix.append(prefix[-1] + v)
    out = []
    for i in range(n):
        a, b = max(0, i - half), min(n, i + half + 1)
        out.append((prefix[b] - prefix[a]) / (b - a))
    return out


def smooth(samples: list[Sample], smooth_s: float) -> list[Sample]:
    """Samples with y replaced by its centred moving average over about `smooth_s` seconds."""
    if smooth_s <= 0 or len(samples) < 3:
        return list(samples)
    dts = sorted(b.t - a.t for a, b in zip(samples, samples[1:]))
    dt = dts[len(dts) // 2]
    if dt <= 0:
        return list(samples)
    half = int(round(smooth_s / dt / 2.0))
    ys = centered_ma([s.y for s in samples], half)
    return [Sample(s.t, s.ref, y, s.u) for s, y in zip(samples, ys)]


def analyze(samples: list[Sample], threshold: float = DEFAULT_THRESHOLD, band_pct: float = DEFAULT_BAND_PCT,
            cmd_times: list[float] | tuple[float, ...] = (), hold_s: float = DEFAULT_HOLD_S,
            smooth_s: float = 0.0) -> list[StepResult]:
    """All steps in `samples`, oldest first. `smooth_s` > 0 smooths y first (see the module docstring)."""
    samples = smooth(samples, smooth_s)
    starts = detect_steps(samples, threshold, cmd_times)
    out = []
    for n, k in enumerate(starts):
        end = starts[n + 1] if n + 1 < len(starts) else len(samples)
        seg = samples[k:end]
        if len(seg) < 2:
            continue
        out.append(step_metrics(seg, samples[k - 1].ref, band_pct, is_last=(n + 1 == len(starts)),
                                hold_s=hold_s))
    return out
