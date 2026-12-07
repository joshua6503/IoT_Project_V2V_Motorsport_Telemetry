"""Replay of recorded fan captures for the fan PID dashboard (no GUI).

A replay feeds the dashboard the same "[fan] ..." lines that the serial reader (fan_link.SerialLink) would
put in its queue, in node-time order and paced by `t_ms`, so the live values, plots, supervisor shading,
event marks and the step-metrics table are computed by the same code as live.

Sources:
- data: a `.csv` with the `[fan] hdr` columns plus `t_pc` (dashboard captures and bench_capture.py). Other
  column sets are converted in `load_csv()` (missing columns are derived or defaulted); the file is not modified.
- events, one of:
  - a bench `.log` (bench_capture.py): every serial line as "<t_pc> <line>", commands as "<t_pc> >> <cmd>".
    Each non-data line gets the node time of the last "[fan] d" line before it in the log: exact order.
  - a dashboard `.txt` (fan_dashboard.py recording): "# start <iso> port=.. gains=(kp, ti, td)", then
    "HH:MM:SS.mmm<TAB>t=<s>s<TAB><line>". `t=` is relative to the dashboard's own time base (the first data
    line it saw, not the start of the CSV), so `align_txt()` finds that base from the wall clock and the CSV
    `t_pc`, and the event node time is base + t.

Queue items are (kind, t_pc, payload) as in fan_link: "line" (a node line), plus the replay-only kinds
"cmd" (a command the operator sent, ">> ..." in the log), "gains0" (gains in force at the start of the
capture, not a node event), "reset" (seek backwards), "snap" (a requested screenshot time was reached),
"end" (no more data).
"""
from __future__ import annotations

import csv
import os
import queue
import re
import statistics
import threading
import time
from dataclasses import dataclass
from datetime import datetime, timedelta

import fan_link

FAN = fan_link.PREFIX


@dataclass
class Item:
    t_ms: int          # node time the item belongs to
    order: int         # tie-break at the same t_ms: -1 before the data line, 0 data, 1 after it
    kind: str          # "line" | "cmd"
    text: str
    t_pc: float | None = None


# ---------------------------------------------------------------------------
# Data (CSV)
# ---------------------------------------------------------------------------

def _fmt(v: float) -> str:
    return f"{v:.1f}"


def convert_row(raw: dict[str, str]) -> dict[str, str]:
    """One CSV row with any known column set -> the DEFAULT_COLUMNS as strings (missing ones derived).

    Required: t_ms (or t_s), y (or rpm with rpm_max). The rest is derived or defaulted:
    ref <- ref_drv or y, ref_drv <- ref, u <- ref, mode <- 'a', sup/rej <- 0, tps/brake <- 0,
    rpm <- y * rpm_max / 100, y <- rpm / rpm_max * 100, rpm_max <- 0 (unknown).
    """
    r = {k.strip(): (v or "").strip() for k, v in raw.items() if k is not None}
    out: dict[str, str] = {}
    if r.get("t_ms"):
        out["t_ms"] = str(int(round(float(r["t_ms"]))))
    elif r.get("t_s"):
        out["t_ms"] = str(int(round(float(r["t_s"]) * 1000)))
    else:
        raise ValueError("no t_ms / t_s column")
    rpm_max = float(r["rpm_max"]) if r.get("rpm_max") else 0.0
    if r.get("y"):
        y = float(r["y"])
    elif r.get("rpm") and rpm_max > 0:
        y = float(r["rpm"]) / rpm_max * 100.0
    else:
        raise ValueError("no y (or rpm + rpm_max) column")
    ref = r.get("ref") or r.get("ref_drv") or _fmt(y)
    out["mode"] = r.get("mode") or "a"
    out["sup"] = r.get("sup") or "0"
    out["tps"] = r.get("tps") or "0"
    out["brake"] = r.get("brake") or "0"
    out["ref_drv"] = r.get("ref_drv") or ref
    out["ref"] = ref
    out["y"] = r.get("y") or _fmt(y)
    out["u"] = r.get("u") or ref
    out["rpm"] = r.get("rpm") or f"{y * rpm_max / 100.0:.0f}"
    out["rpm_max"] = r.get("rpm_max") or "0"
    out["rej"] = r.get("rej") or "0"
    return out


def load_csv(path: str) -> list[tuple[int, float | None, str]]:
    """CSV -> [(t_ms, t_pc or None, "[fan] d ..." line)], sorted by t_ms. Bad rows are skipped."""
    rows = []
    with open(path, encoding="utf-8", newline="") as f:
        rd = csv.DictReader(f)
        native = tuple(rd.fieldnames or ()) [:len(fan_link.DEFAULT_COLUMNS)] == fan_link.DEFAULT_COLUMNS
        for raw in rd:
            try:
                vals = ([raw[c].strip() for c in fan_link.DEFAULT_COLUMNS] if native
                        else [convert_row(raw)[c] for c in fan_link.DEFAULT_COLUMNS])
            except (ValueError, KeyError, AttributeError):
                continue
            line = FAN + "d " + ",".join(vals)
            if fan_link.parse_line(line)[0] != "d":
                continue
            t_pc = raw.get("t_pc")
            rows.append((int(vals[0]), float(t_pc) if t_pc else None, line))
    rows.sort(key=lambda x: x[0])
    return rows


# ---------------------------------------------------------------------------
# Events from a bench .log
# ---------------------------------------------------------------------------

_LOG_RE = re.compile(r"^(\d+(?:\.\d+)?) (.*)$")


def load_log_events(path: str, first_t_ms: int) -> list[Item]:
    """Every non-data line of a bench .log, stamped with the node time of the last data line before it.

    Lines before the first data line get `first_t_ms` with order -1 (they happen before the capture starts).
    """
    items: list[Item] = []
    last_t_ms = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = _LOG_RE.match(raw.rstrip("\r\n"))
            if not m:
                continue
            t_pc, text = float(m.group(1)), m.group(2)
            if text.startswith(FAN + "d "):
                try:
                    last_t_ms = int(text[len(FAN) + 2:].split(",", 1)[0])
                except ValueError:
                    pass
                continue
            t_ms, order = (last_t_ms, 1) if last_t_ms is not None else (first_t_ms, -1)
            if text.startswith(">> "):
                items.append(Item(t_ms, order, "cmd", text[3:].strip(), t_pc))
            else:
                items.append(Item(t_ms, order, "line", text, t_pc))
    return items


# ---------------------------------------------------------------------------
# Events from a dashboard .txt
# ---------------------------------------------------------------------------

_START_RE = re.compile(r"^# start (\S+)(.*)$")
_GAINS_RE = re.compile(r"gains=\(([-\d.eE+]+),\s*([-\d.eE+]+),\s*([-\d.eE+]+)\)")
_TXT_RE = re.compile(r"^(\d\d):(\d\d):(\d\d)\.(\d{3})\tt=(-?[\d.]+)s\t(.*)$")


@dataclass
class TxtEvent:
    wall: float        # laptop Unix time (from the HH:MM:SS.mmm column and the start date)
    t_rel: float       # dashboard-relative time t= [s]
    text: str


def parse_txt(path: str) -> tuple[datetime | None, tuple[float, float, float] | None, list[TxtEvent]]:
    """Dashboard recording .txt -> (start time, gains at start, events). Stops at '# step metrics'."""
    start = gains = None
    events: list[TxtEvent] = []
    prev = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if line.startswith("# step metrics"):
                break
            m = _START_RE.match(line)
            if m:
                start = datetime.fromisoformat(m.group(1))
                g = _GAINS_RE.search(m.group(2))
                if g:
                    gains = (float(g.group(1)), float(g.group(2)), float(g.group(3)))
                continue
            m = _TXT_RE.match(line)
            if not m or start is None:
                continue
            hh, mm, ss, ms = (int(m.group(i)) for i in range(1, 5))
            wall_dt = start.replace(hour=hh, minute=mm, second=ss, microsecond=ms * 1000)
            if wall_dt < start - timedelta(seconds=1):
                wall_dt += timedelta(days=1)          # recording crossed midnight
            if prev is not None and wall_dt < prev:
                wall_dt += timedelta(days=1)
            prev = wall_dt
            events.append(TxtEvent(wall_dt.timestamp(), float(m.group(5)), m.group(6)))
    return start, gains, events


@dataclass
class TxtAlignment:
    base_ms: int                  # dashboard time base: node t_ms = base_ms + t_rel * 1000
    pc_offset_s: float            # min(t_pc - t_ms / 1000) over the CSV (laptop clock - node clock)
    residuals_ms: list[float]     # per event: node time from the wall clock - node time from t_rel
    wall_base_ms: int = 0         # base estimated from the wall clock alone
    matched: int = 0              # alert / clear events that land exactly on a supervisor transition
    checkable: int = 0            # alert / clear events in the file


def align_txt(events: list[TxtEvent], rows: list[tuple[int, float | None, str]]) -> TxtAlignment:
    """Find the dashboard time base of a .txt from its wall-clock column and the CSV t_pc.

    Laptop and node clocks are linked by the CSV: t_pc - t_ms/1000 (minimum: the least-delayed line).
    For each event, node time from its wall clock minus t_rel gives the base; the median, rounded to the
    50 ms sample period, is used, because t_rel is the exact node time of the last data line the dashboard
    had seen (the wall clock carries the USB and queue delay).
    """
    offs = [t_pc - t_ms / 1000.0 for t_ms, t_pc, _ in rows if t_pc is not None]
    if not offs or not events:
        raise ValueError("need CSV rows with t_pc and at least one event")
    off = min(offs)
    bases = [(e.wall - off) * 1000.0 - e.t_rel * 1000.0 for e in events]
    est = int(round(statistics.median(bases) / 50.0) * 50)
    # Refine on the data: an alert starts where sup leaves NORMAL, a clear where sup leaves BRAKE/HOLD.
    alert_t, clear_t = set(), set()
    prev = None
    for t_ms, _pc, line in rows:
        sup = int(line[len(FAN) + 2:].split(",")[2])
        if prev is not None:
            if prev == 0 and sup != 0:
                alert_t.add(t_ms)
            if prev in (1, 2) and sup in (0, 3):
                clear_t.add(t_ms)
        prev = sup
    marks = [(e.t_rel, alert_t if " ev alert" in e.text else clear_t) for e in events
             if " ev alert" in e.text or e.text.endswith(" ev clear")]
    matched = 0
    base = est
    if marks:
        best = None
        for cand in range(est - 300, est + 301, 50):
            n = sum(1 for t_rel, ts in marks if int(round(cand + t_rel * 1000)) in ts)
            key = (n, -abs(cand - est))
            if best is None or key > best[0]:
                best = (key, cand)
        matched, base = best[0][0], best[1]
    resid = [(e.wall - off) * 1000.0 - (base + e.t_rel * 1000.0) for e in events]
    return TxtAlignment(base, off, resid, est, matched, len(marks))


def txt_items(events: list[TxtEvent], al: TxtAlignment) -> list[Item]:
    items = []
    for e in events:
        t_ms = int(round(al.base_ms + e.t_rel * 1000.0))
        if e.text.startswith(">> "):
            items.append(Item(t_ms, 1, "cmd", e.text[3:].strip(), e.wall))
        else:
            items.append(Item(t_ms, 1, "line", e.text, e.wall))
    return items


# ---------------------------------------------------------------------------
# Replay set
# ---------------------------------------------------------------------------

@dataclass
class Replay:
    name: str
    items: list[Item]
    gains0: tuple[float, float, float] | None
    gains0_src: str
    t0_ms: int
    t1_ms: int
    notes: list[str]


def default_events_path(csv_path: str) -> str | None:
    stem = os.path.splitext(csv_path)[0]
    for ext in (".log", ".txt"):
        if os.path.exists(stem + ext):
            return stem + ext
    return None


def load_replay(csv_path: str, events_path: str | None = None,
                gains: tuple[float, float, float] | None = None) -> Replay:
    """CSV + optional events (.log or .txt; default: same stem) -> merged, sorted items."""
    rows = load_csv(csv_path)
    if not rows:
        raise ValueError(f"{csv_path}: no data rows")
    if events_path is None:
        events_path = default_events_path(csv_path)
    notes: list[str] = []
    items = [Item(t, 0, "line", line, t_pc) for t, t_pc, line in rows]
    gains0, gains0_src = gains, ("--gains" if gains else "")
    if events_path and events_path.lower().endswith(".log"):
        evs = load_log_events(events_path, rows[0][0])
        notes.append(f"events: {os.path.basename(events_path)} ({len(evs)} non-data lines, node time of the "
                     f"preceding data line)")
        items += evs
    elif events_path and events_path.lower().endswith(".txt"):
        _start, g, evs = parse_txt(events_path)
        if gains0 is None and g is not None:
            gains0, gains0_src = g, f"{os.path.basename(events_path)} '# start'"
        if evs:
            al = align_txt(evs, rows)
            notes.append(f"events: {os.path.basename(events_path)}, dashboard base t_ms={al.base_ms} "
                         f"(event node time = {al.base_ms / 1000:.2f} s + t=; wall clock alone: "
                         f"{al.wall_base_ms} ms; {al.matched}/{al.checkable} alert/clear on a supervisor "
                         f"transition); wall-clock residuals "
                         + ", ".join(f"{r:+.0f}" for r in al.residuals_ms) + " ms")
            items += txt_items(evs, al)
    items.sort(key=lambda it: (it.t_ms, it.order))
    # events without a laptop time take the one of the nearest data line before them
    last_pc = rows[0][1]
    for it in items:
        if it.t_pc is None:
            it.t_pc = last_pc
        elif it.order == 0:
            last_pc = it.t_pc
    return Replay(os.path.basename(csv_path), items, gains0, gains0_src, rows[0][0], rows[-1][0], notes)


# ---------------------------------------------------------------------------
# Replay link: same queue interface as fan_link.SerialLink
# ---------------------------------------------------------------------------

class ReplayLink:
    """Puts the replay items in `self.q` paced by t_ms / speed (speed <= 0: as fast as possible).

    `snap_ms`: node times where the link pauses itself and queues ("snap", t_pc, t_ms) after every item
    before that time; the GUI takes the screenshot and calls resume().
    """

    def __init__(self, replay: Replay, speed: float = 1.0, snap_ms: list[int] | tuple[int, ...] = ()):
        self.replay = replay
        self.port = "replay"
        self.speed = speed
        self.q: queue.Queue = queue.Queue()
        self.connected = False
        self.snaps = sorted(snap_ms)
        self._cv = threading.Condition()
        self._paused = False
        self._seek: int | None = None
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self.pos_ms = replay.t0_ms

    # -- control (GUI thread) --
    def start(self) -> None:
        self.connected = True
        self._thread = threading.Thread(target=self._run, name="fan-replay", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        with self._cv:
            self._cv.notify_all()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self.connected = False

    def write(self, cmd: str) -> bool:  # nothing is sent in a replay
        return False

    @property
    def paused(self) -> bool:
        return self._paused

    def pause(self) -> None:
        with self._cv:
            self._paused = True
            self._cv.notify_all()

    def resume(self) -> None:
        with self._cv:
            self._paused = False
            self._cv.notify_all()

    def seek(self, t_ms: int) -> None:
        with self._cv:
            self._seek = int(t_ms)
            self._cv.notify_all()

    # -- thread --
    def _put_gains0(self) -> None:
        if self.replay.gains0 is not None:
            self.q.put(("gains0", time.time(), self.replay.gains0))

    def _emit(self, it: Item) -> None:
        self.q.put((it.kind, it.t_pc if it.t_pc is not None else time.time(), it.text))

    def _run(self) -> None:
        items = self.replay.items
        i = 0
        fast_until: int | None = None          # seek target: emit without waiting up to here
        anchor_wall, anchor_ms = time.monotonic(), items[0].t_ms if items else 0
        self._put_gains0()
        while not self._stop.is_set():
            with self._cv:
                if self._seek is not None:
                    target, self._seek = self._seek, None
                    if i > 0 and target < items[min(i, len(items) - 1)].t_ms:
                        i = 0
                        self.q.put(("reset", time.time(), None))
                        self._put_gains0()
                    fast_until = target
                    self.snaps = [s for s in self.snaps if s > target]
                if self._paused and fast_until is None:
                    self._cv.wait(0.1)
                    anchor_wall = None
                    continue
            if i >= len(items):
                if self.snaps:                 # snap times at or after the last sample: the end of the data
                    snap = self.snaps.pop(0)
                    with self._cv:
                        self._paused = True
                    fast_until = None
                    self.q.put(("snap", time.time(), snap))
                    continue
                if fast_until is not None:
                    fast_until = None
                    anchor_wall = None
                if not getattr(self, "_ended", False):
                    self._ended = True
                    self.q.put(("end", time.time(), None))
                with self._cv:
                    self._cv.wait(0.1)
                continue
            self._ended = False
            it = items[i]
            if self.snaps and it.t_ms > self.snaps[0]:
                snap = self.snaps.pop(0)
                with self._cv:
                    self._paused = True
                fast_until = None
                self.pos_ms = snap
                self.q.put(("snap", time.time(), snap))
                continue
            if fast_until is not None:
                if it.t_ms <= fast_until:
                    self._emit(it)
                    self.pos_ms = it.t_ms
                    i += 1
                    continue
                fast_until = None
                anchor_wall = None
            if anchor_wall is None:
                anchor_wall, anchor_ms = time.monotonic(), it.t_ms
            if self.speed > 0:
                due = anchor_wall + (it.t_ms - anchor_ms) / 1000.0 / self.speed
                delay = due - time.monotonic()
                if delay > 0:
                    with self._cv:
                        self._cv.wait(min(delay, 0.1))
                    continue
            self._emit(it)
            self.pos_ms = it.t_ms
            i += 1
