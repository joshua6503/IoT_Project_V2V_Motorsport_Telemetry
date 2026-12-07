"""pytest for the dashboard replay (fan_replay): CSV parser, event loading, .txt alignment, replay link. No GUI.

Run from the repo root:  pytest dashboard/fan-pid
"""
from __future__ import annotations

import os
import queue
import sys
import time
from datetime import datetime

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import fan_link  # noqa: E402
import fan_replay as fr  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
EVIDENCE = os.path.join(HERE, "..", "..", "docs", "04-testing", "evidence", "fan-pid-2026-12-03")
PRES = os.path.join(EVIDENCE, "presentacion", "presentacion_kp9")
HDR = ",".join(fan_link.DEFAULT_COLUMNS) + ",t_pc"
OFF = 1_796_000_000.0  # laptop clock - node clock in the synthetic files


def _row(t_ms, sup=0, mode="a", ref=50.0, y=50.0):
    return f"{t_ms},{mode},{sup},40.0,0.0,{ref},{ref},{y},55.0,850,1700,0,{OFF + t_ms / 1000 + 0.03:.3f}"


def _write(tmp_path, name, lines):
    p = tmp_path / name
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return str(p)


# ---------------------------------------------------------------------------
# CSV
# ---------------------------------------------------------------------------

def test_load_csv_native_columns(tmp_path):
    path = _write(tmp_path, "c.csv", [HDR, _row(1100), _row(1000, sup=2), "garbage,row"])
    rows = fr.load_csv(path)
    assert [r[0] for r in rows] == [1000, 1100]                 # sorted, bad row skipped
    kind, d = fan_link.parse_line(rows[0][2])                    # same line the serial reader would give
    assert kind == "d" and d["sup"] == 2 and d["rpm_max"] == 1700
    assert rows[0][1] == pytest.approx(OFF + 1.03)


def test_load_csv_converts_other_columns(tmp_path):
    path = _write(tmp_path, "o.csv", ["t_s,rpm,rpm_max,u", "1.5,850,1700,40", "1.55,,1700,41"])
    rows = fr.load_csv(path)
    assert len(rows) == 1                                        # the row without y or rpm is skipped
    t_ms, t_pc, line = rows[0]
    _, d = fan_link.parse_line(line)
    assert t_ms == 1500 and t_pc is None
    assert d["y"] == pytest.approx(50.0) and d["ref"] == pytest.approx(50.0) and d["u"] == pytest.approx(40.0)
    assert d["mode"] == "a" and d["sup"] == 0 and d["ref_drv"] == pytest.approx(50.0)


def test_convert_row_needs_time_and_speed():
    with pytest.raises(ValueError):
        fr.convert_row({"y": "50"})
    with pytest.raises(ValueError):
        fr.convert_row({"t_ms": "5", "rpm": "800"})                 # rpm without rpm_max


# ---------------------------------------------------------------------------
# Events from a bench .log
# ---------------------------------------------------------------------------

def test_log_events_take_node_time_of_previous_data_line(tmp_path):
    log = _write(tmp_path, "e.log", [
        "100.000 >> k 1.23 1.47 0",
        "100.100 [fan] ok k 1.230 1.470 0.000",
        "100.200 [fan] d 5000,a,0,40.0,0.0,50.0,50.0,49.0,55.0,850,1700,0",
        "100.250 [fan] d 5050,a,0,40.0,0.0,50.0,50.0,49.0,55.0,850,1700,0",
        "100.250 [fan] ev alert hold_ms=3000 src=local",
        "100.300 [st] heap 40000",
        "not a log line",
        "100.400 >> r 70",
    ])
    ev = fr.load_log_events(log, first_t_ms=5000)
    assert [(e.t_ms, e.order, e.kind) for e in ev] == [
        (5000, -1, "cmd"), (5000, -1, "line"), (5050, 1, "line"), (5050, 1, "line"), (5050, 1, "cmd")]
    assert ev[0].text == "k 1.23 1.47 0" and ev[2].text == "[fan] ev alert hold_ms=3000 src=local"
    assert ev[4].text == "r 70" and ev[4].t_pc == pytest.approx(100.4)


def test_load_replay_merges_in_node_time_order(tmp_path):
    csv_path = _write(tmp_path, "m.csv", [HDR, _row(5000), _row(5050, sup=1), _row(5100, sup=2)])
    _write(tmp_path, "m.log", [
        "1.0 >> h 3000",
        f"1.1 [fan] d 5000,a,0,40.0,0.0,50.0,50.0,49.0,55.0,850,1700,0",
        "1.1 [fan] ev alert hold_ms=3000 src=serial",
    ])
    rp = fr.load_replay(csv_path)                                  # events found by name (.log)
    kinds = [(it.t_ms, it.kind, it.text.split(" ")[1] if it.kind == "line" else it.text) for it in rp.items]
    assert kinds == [(5000, "cmd", "h 3000"), (5000, "line", "d"), (5000, "line", "ev"),
                     (5050, "line", "d"), (5100, "line", "d")]
    assert rp.t0_ms == 5000 and rp.t1_ms == 5100 and rp.gains0 is None


# ---------------------------------------------------------------------------
# Events from a dashboard .txt and their alignment
# ---------------------------------------------------------------------------

def _txt_lines(start: datetime, base_ms: int, events: list[tuple[int, str]], lag_s: float = 0.08):
    """Dashboard-style .txt: events at node time t_ms, wall clock = node + OFF + lag, t= relative to base."""
    out = [f"# start {start.isoformat(timespec='seconds')} port=COM3 gains=(1.23, 1.47, 0.0)"]
    for t_ms, text in events:
        wall = datetime.fromtimestamp(OFF + t_ms / 1000 + lag_s)
        out.append(f"{wall.strftime('%H:%M:%S.%f')[:-3]}\tt={(t_ms - base_ms) / 1000:.2f}s\t{text}")
    out += ["# stop 2026-12-04T12:17:12", "", "# step metrics", "hora\tde_a", "20:28:15\t86.8 → 95.5"]
    return out


def test_parse_txt_start_gains_and_events(tmp_path):
    start = datetime.fromtimestamp(OFF + 9.0)
    path = _write(tmp_path, "d.txt", _txt_lines(start, 2000, [(10000, ">> k 9 1.47 0"),
                                                              (10150, "[fan] ev gains kp=9.000 ti=1.470 td=0.000")]))
    st, gains, evs = fr.parse_txt(path)
    assert st == start and gains == (1.23, 1.47, 0.0)
    assert [(e.t_rel, e.text) for e in evs] == [(8.0, ">> k 9 1.47 0"),
                                                 (8.15, "[fan] ev gains kp=9.000 ti=1.470 td=0.000")]
    assert evs[0].wall == pytest.approx(OFF + 10.08, abs=1e-3)


def test_parse_txt_crosses_midnight(tmp_path):
    path = _write(tmp_path, "n.txt", ["# start 2026-12-03T23:59:59 gains=(1, 2, 0)",
                                      "23:59:59.900\tt=1.00s\t[fan] ev clear",
                                      "00:00:00.100\tt=1.20s\t[fan] ev clear"])
    _st, _g, evs = fr.parse_txt(path)
    assert evs[1].wall - evs[0].wall == pytest.approx(0.2, abs=1e-3)


def test_align_txt_finds_dashboard_base_from_supervisor_transitions():
    # data 30.00–40.00 s; the dashboard started at node 11.20 s, so t= is 11.20 s behind the CSV t_ms
    base = 11200
    rows = []
    for t in range(30000, 40001, 50):
        sup = 1 if 34000 <= t < 34050 else 2 if 34050 <= t < 36050 else 0
        rows.append((t, OFF + t / 1000 + 0.03, "[fan] d " + _row(t, sup=sup).rsplit(",", 1)[0]))
    evs = [fr.TxtEvent(OFF + 31.0 + 0.15, (31000 - base) / 1000, "[fan] ev gains kp=9.000 ti=1.470 td=0.000"),
           fr.TxtEvent(OFF + 34.0 + 0.19, (34000 - base) / 1000, "[fan] ev alert hold_ms=3000 src=local"),
           fr.TxtEvent(OFF + 36.05 + 0.02, (36050 - base) / 1000, "[fan] ev clear")]
    al = fr.align_txt(evs, rows)
    assert al.base_ms == base and al.matched == 2 and al.checkable == 2
    assert abs(al.wall_base_ms - base) <= 200                      # the wall clock alone is only ±0.2 s
    items = fr.txt_items(evs, al)
    assert [it.t_ms for it in items] == [31000, 34000, 36050]


@pytest.mark.skipif(not os.path.exists(PRES + ".csv"), reason="presentation evidence not present")
def test_presentation_capture_alignment():
    """2026-12-03_203231_prueba (presentacion_kp9): the .txt t= is dashboard time, not node time.

    The local alert written as t=375.30 s is node 386.50 s, the first sample with sup != 0 in the CSV;
    the clear (t=377.35 s) is node 388.55 s, where sup returns to NORMAL; Kp 9 is applied at node 383.60 s.
    """
    rp = fr.load_replay(PRES + ".csv", PRES + ".txt")
    ev = {it.text: it.t_ms for it in rp.items if it.order != 0}
    assert ev["[fan] ev alert hold_ms=3000 src=local"] == 386500
    assert ev["[fan] ev clear"] == 388550
    assert ev["[fan] ev gains kp=9.000 ti=1.470 td=0.000"] == 383600
    assert rp.gains0 == (1.23, 1.47, 0.0)
    assert (rp.t0_ms, rp.t1_ms) == (367300, 406950)


# ---------------------------------------------------------------------------
# Replay link
# ---------------------------------------------------------------------------

def _replay(n=20, gains=(1.23, 1.47, 0.0)):
    items = [fr.Item(1000 + 50 * i, 0, "line", "[fan] d " + _row(1000 + 50 * i).rsplit(",", 1)[0], 1.0 + i)
             for i in range(n)]
    items.insert(5, fr.Item(1200, 1, "cmd", "r 70", 5.5))
    return fr.Replay("x.csv", items, gains, "test", 1000, 1000 + 50 * (n - 1), [])


def _drain(link, until_kind, timeout=3.0):
    out, end = [], time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            item = link.q.get(timeout=0.05)
        except queue.Empty:
            continue
        out.append(item)
        if item[0] == until_kind:
            return out
    raise AssertionError(f"no {until_kind!r} in {out}")


def test_replay_link_emits_all_items_in_order_and_writes_nothing():
    link = fr.ReplayLink(_replay(), speed=0)
    link.start()
    try:
        out = _drain(link, "end")
    finally:
        link.stop()
    assert out[0] == ("gains0", pytest.approx(out[0][1]), (1.23, 1.47, 0.0))
    body = out[1:-1]
    assert len(body) == 21 and body[5] == ("cmd", 5.5, "r 70")
    t = [int(p.split(" ")[2].split(",")[0]) for k, _, p in body if k == "line"]
    assert t == sorted(t) and t[0] == 1000 and t[-1] == 1950
    assert link.write("r 50") is False


def test_replay_link_snap_pauses_after_the_snap_time_and_resumes():
    link = fr.ReplayLink(_replay(), speed=0, snap_ms=[1300, 5000])
    link.start()
    try:
        first = _drain(link, "snap")
        assert first[-1][2] == 1300 and link.paused
        last_t = int(first[-2][2].split(" ")[2].split(",")[0])
        assert last_t == 1300                                       # everything up to t, nothing after
        time.sleep(0.2)
        assert link.q.empty()                                       # stays paused until the GUI resumes it
        link.resume()
        second = _drain(link, "snap")                               # 5000 is after the data: at the end
        assert second[-1][2] == 5000
        link.resume()
        _drain(link, "end")
    finally:
        link.stop()


def test_replay_link_seek_back_resets_and_fast_forwards():
    link = fr.ReplayLink(_replay(), speed=0)
    link.start()
    try:
        _drain(link, "end")
        link.seek(1100)
        out = _drain(link, "reset")
        nxt = _drain(link, "end")
    finally:
        link.stop()
    assert out[-1][0] == "reset" and nxt[0][0] == "gains0"
    assert sum(1 for k, _, _ in nxt if k == "line") == 20


def test_replay_link_real_time_pacing():
    link = fr.ReplayLink(_replay(n=11), speed=2.0)                  # 0.5 s of data at x2 = 0.25 s
    t0 = time.monotonic()
    link.start()
    try:
        _drain(link, "end")
    finally:
        link.stop()
    assert 0.2 <= time.monotonic() - t0 < 1.0
