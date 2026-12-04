"""pytest for the fan PID dashboard: line parser (fan_link) and step metrics (fan_metrics).

Run from the repo root:  pytest dashboard/fan-pid
"""
from __future__ import annotations

import math
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import fan_link  # noqa: E402
import fan_metrics as fm  # noqa: E402

TS = 0.05


# ---------------------------------------------------------------------------
# Parser
# ---------------------------------------------------------------------------

def test_parse_data_line():
    kind, row = fan_link.parse_line("[fan] d 12345,a,0,62.0,0.0,71.5,71.5,70.9,58.3,1276,1800,0")
    assert kind == "d"
    assert row["t_ms"] == 12345 and row["mode"] == "a" and row["sup"] == 0
    assert row["ref"] == pytest.approx(71.5) and row["u"] == pytest.approx(58.3)
    assert row["rpm"] == pytest.approx(1276) and row["rpm_max"] == pytest.approx(1800) and row["rej"] == 0


def test_parse_header_and_custom_columns():
    kind, cols = fan_link.parse_line("[fan] hdr t_ms,mode,sup,tps,brake,ref_drv,ref,y,u,rpm,rpm_max,rej\r\n")
    assert kind == "hdr" and cols == fan_link.DEFAULT_COLUMNS
    kind, row = fan_link.parse_line("[fan] d 5,o,2", columns=("t_ms", "mode", "sup"))
    assert kind == "d" and row == {"t_ms": 5, "mode": "o", "sup": 2}


@pytest.mark.parametrize("line", [
    "[fan] d 1,a,0,1,2",                                   # too few columns
    "[fan] d x,a,0,62.0,0.0,71.5,71.5,70.9,58.3,1276,1800,0",  # bad int
    "[fan] d 1,a,0,nan,0.0,71.5,71.5,70.9,58.3,1276,1800,0",   # non-finite
    "[fan] hdr foo,bar",
])
def test_parse_bad_lines(line):
    assert fan_link.parse_line(line)[0] == "bad"


def test_parse_events_ok_err_other():
    assert fan_link.parse_line("[fan] ev alert hold_ms=3000 src=ble") == ("ev", "alert", {"hold_ms": "3000", "src": "ble"})
    assert fan_link.parse_line("[fan] ev clear") == ("ev", "clear", {})
    assert fan_link.parse_line("[fan] ev cal rpm_max=1795") == ("ev", "cal", {"rpm_max": "1795"})
    kind, name, kv = fan_link.parse_line("[fan] ev gains kp=1.230 ti=1.470 td=0.000")
    assert (kind, name, float(kv["kp"])) == ("ev", "gains", 1.23)
    kind, text, kv = fan_link.parse_line("[fan] ok ? mode=a sup=0 kp=1.230 ti=1.470 td=0.000 rpm_max=1800")
    assert kind == "ok" and kv["mode"] == "a" and kv["rpm_max"] == "1800"
    assert fan_link.parse_line("[fan] err o <pct 0..100>") == ("err", "o <pct 0..100>")
    assert fan_link.parse_line("[st] wifi=1 mqtt=1")[0] == "other"
    assert fan_link.parse_line("[fan] PWM on GPIO16, ledcAttach ok")[0] == "other"


# ---------------------------------------------------------------------------
# Synthetic signals
# ---------------------------------------------------------------------------

def first_order(r0, r1, tau, t_step=1.0, t_end=15.0):
    out = []
    n = int(round(t_end / TS))
    for k in range(n + 1):
        t = k * TS
        if t < t_step - 1e-9:
            out.append(fm.Sample(t, r0, r0, 30.0))
        else:
            y = r1 + (r0 - r1) * math.exp(-(t - t_step) / tau)
            out.append(fm.Sample(t, r1, y, 50.0))
    return out


def second_order(r0, r1, zeta, wn, t_step=1.0, t_end=20.0):
    wd = wn * math.sqrt(1 - zeta ** 2)
    phi = math.acos(zeta)
    out = []
    n = int(round(t_end / TS))
    for k in range(n + 1):
        t = k * TS
        if t < t_step - 1e-9:
            out.append(fm.Sample(t, r0, r0, 30.0))
        else:
            tt = t - t_step
            s = 1 - math.exp(-zeta * wn * tt) / math.sqrt(1 - zeta ** 2) * math.sin(wd * tt + phi)
            out.append(fm.Sample(t, r1, r0 + (r1 - r0) * s, 100.0 if tt < 0.3 else 60.0))
    return out


# ---------------------------------------------------------------------------
# Metrics
# ---------------------------------------------------------------------------

def test_first_order_known_values():
    tau = 1.47
    steps = fm.analyze(first_order(40.0, 70.0, tau))
    assert len(steps) == 1
    s = steps[0]
    assert (s.r_from, s.r_to) == (40.0, 70.0)
    assert s.t0 == pytest.approx(1.0)
    assert s.t_r == pytest.approx(tau * math.log(9), abs=0.02)          # 10-90 %: tau ln 9
    assert s.t_s == pytest.approx(tau * math.log(50), abs=TS + 1e-6)     # 2 % band: tau ln 50
    assert s.m_p == pytest.approx(0.0, abs=1e-9)
    assert s.e_ss == pytest.approx(0.0, abs=0.05)
    assert s.status == "settled"
    assert not s.saturated and s.u_max == pytest.approx(50.0)


def test_second_order_underdamped_overshoot():
    zeta, wn = 0.5, 3.0
    s = fm.analyze(second_order(40.0, 70.0, zeta, wn))[0]
    mp_theory = 100 * math.exp(-math.pi * zeta / math.sqrt(1 - zeta ** 2))   # 16.3 %
    assert s.m_p == pytest.approx(mp_theory, abs=0.3)
    assert s.saturated and s.u_max == pytest.approx(100.0)
    assert s.status == "settled" and s.t_s is not None
    assert s.t_s == pytest.approx(4.0 / (zeta * wn), rel=0.35)  # classic 2 % estimate, loose


def test_down_step():
    s = fm.analyze(first_order(70.0, 40.0, 1.0))[0]
    assert (s.r_from, s.r_to) == (70.0, 40.0)
    assert s.t_r == pytest.approx(math.log(9), abs=0.02)
    assert s.m_p == pytest.approx(0.0, abs=1e-9)
    assert s.e_ss == pytest.approx(0.0, abs=0.05)


def test_down_step_overshoot_is_below_target():
    s = fm.analyze(second_order(70.0, 40.0, 0.5, 3.0))[0]
    assert s.m_p == pytest.approx(16.3, abs=0.3)


def test_no_step():
    flat = [fm.Sample(k * TS, 50.0, 50.0 + 0.1 * math.sin(k), 40.0) for k in range(400)]
    assert fm.analyze(flat) == []
    small = [fm.Sample(k * TS, 50.0 + (2.0 if k > 100 else 0.0), 50.0, 40.0) for k in range(400)]
    assert fm.analyze(small) == []  # 2 % change < 5 % threshold


def test_in_progress_and_not_settled():
    data = first_order(40.0, 70.0, 1.47, t_end=3.0)  # cut before settling
    s = fm.analyze(data)[0]
    assert s.status == "in_progress" and s.t_s is None
    assert s.row()[2] == "en curso"
    # a second step arrives before the first settles
    a = first_order(40.0, 70.0, 1.47, t_end=3.0)
    b = [fm.Sample(x.t + 3.05, 40.0, x.y, x.u) for x in first_order(70.0, 40.0, 1.47, t_step=0.0, t_end=10.0)]
    steps = fm.analyze(a + b)
    assert [x.status for x in steps] == ["not_settled", "settled"]


def test_cmd_time_marks_a_step():
    # the reference moves by only 3 % (below the threshold) but an "r" command was sent at t=1.0
    data = first_order(50.0, 53.0, 0.5)
    assert fm.analyze(data) == []
    steps = fm.analyze(data, cmd_times=[1.0])
    assert len(steps) == 1 and steps[0].r_to == 53.0
    # stamped two samples early (serial latency): still one step, at the real change
    steps = fm.analyze(data, cmd_times=[0.9])
    assert len(steps) == 1 and steps[0].t0 == pytest.approx(1.0)
    # a command that does not change the reference is not a step
    assert fm.analyze(data, cmd_times=[5.0]) == []


def test_steady_state_error_of_p_controller():
    # P-only loop on the bench plant leaves e_ss = r / (1 + K kp)
    k, tau, kp, r = 1.08, 1.47, 1.0, 40.0
    a = math.exp(-TS / tau)
    y, data = 0.0, []
    for i in range(800):
        ref = 0.0 if i < 20 else r
        u = max(0.0, min(100.0, kp * (ref - y)))
        data.append(fm.Sample(i * TS, ref, y, u))
        y = a * y + (1 - a) * k * u
    s = fm.analyze(data)[0]
    assert s.e_ss == pytest.approx(r / (1 + k * kp), abs=0.05)


# ---------------------------------------------------------------------------
# Simulator (same lines and commands as node B)
# ---------------------------------------------------------------------------

def run_sim(cmds, steps):
    out = []
    sim = fan_link.SimFan(out.append, seed=1)
    for c in cmds:
        sim.command(c)
    for _ in range(steps):
        sim.step()
    return sim, out


def test_sim_logs_and_answers_commands():
    sim, out = run_sim(["l 1", "r 60", "?", "o 150", "zz"], 600)
    kinds = [fan_link.parse_line(x)[0] for x in out]
    assert out[0] == "[fan] ok l 1" and kinds[1] == "hdr"
    assert "[fan] ok r 60.0" in out
    assert any(x.startswith("[fan] ok ? mode=r") for x in out)
    assert sum(1 for k in kinds if k == "err") == 2
    rows = [fan_link.parse_line(x)[1] for x in out if x.startswith("[fan] d ")]
    assert len(rows) == 600
    assert rows[-1]["y"] == pytest.approx(60.0, abs=3.0)  # PI reaches the fixed reference


def test_sim_cooperative_brake_cycle():
    sim, out = run_sim(["l 1", "sim tps 100", "a"], 100)
    sim.command("sim alert 2000")
    for _ in range(200):
        sim.step()
    rows = [fan_link.parse_line(x)[1] for x in out if x.startswith("[fan] d ")]
    sups = [r["sup"] for r in rows]
    assert 1 in sups and 2 in sups and 3 in sups and sups[-1] == 0
    assert min(r["ref"] for r in rows) == pytest.approx(30.0, abs=0.01)
    assert any(x == "[fan] ev alert hold_ms=2000 src=sim" for x in out)


def test_sim_supervisor_matches_c_rules():
    s = fan_link.Supervisor(30.0, 40.0, 20.0, 25.0)
    s.step(100.0, 0, TS)
    s.alert(0, 3000)
    for t in range(50, 300, 50):
        s.step(100.0, t, TS)
    assert s.ref == pytest.approx(90.0)
    s.alert(300, 3000)                     # new alert in BRAKE: extend, no ramp restart
    assert s.state == s.BRAKE and s.hold_until == 3300
    assert s.step(100.0, 300, TS) == pytest.approx(88.0)


def test_sim_bumpless_from_open_loop():
    sim, out = run_sim(["l 1", "o 40"], 200)
    sim.command("r 50")
    sim.step()
    rows = [fan_link.parse_line(x)[1] for x in out if x.startswith("[fan] d ")]
    assert abs(rows[-1]["u"] - rows[-2]["u"]) < 6.0  # only the P part of the new error, no jump to the I state


# ---------------------------------------------------------------------------
# Zero-lag smoothing (Joshua 2026-12-03) and port detection
# ---------------------------------------------------------------------------

def test_centered_ma_has_no_lag():
    ramp = [float(k) for k in range(50)]
    out = fm.centered_ma(ramp, 5)
    assert out[10:40] == pytest.approx(ramp[10:40])      # a centred window does not delay a ramp
    assert fm.centered_ma([1.0, 2.0, 3.0], 0) == [1.0, 2.0, 3.0]
    assert fm.centered_ma([0.0, 10.0], 5) == [5.0, 5.0]   # window shrinks at the ends


def test_smoothing_removes_noise_but_keeps_times():
    rng = __import__("random").Random(3)
    clean = first_order(40.0, 70.0, 1.47)
    noisy = [fm.Sample(s.t, s.ref, s.y + rng.gauss(0.0, 1.0), s.u) for s in clean]
    ref = fm.analyze(clean)[0]
    raw = fm.analyze(noisy)[0]
    sm = fm.analyze(noisy, smooth_s=0.5)[0]
    assert raw.m_p > 3.0                                   # noise alone looks like overshoot
    assert sm.m_p < 2.0
    assert sm.t_r == pytest.approx(ref.t_r, abs=0.15)
    s5 = fm.analyze(noisy, band_pct=5.0, smooth_s=0.5)[0]
    assert s5.t_s == pytest.approx(1.47 * math.log(20), abs=1.0)   # 5 % band: tau ln 20 (residual noise near the edge)


def test_pick_port():
    assert fan_link.pick_port([]) == (None, fan_link.pick_port([])[1])
    assert fan_link.pick_port([("COM1", None), ("COM9", 0x2341)])[0] is None
    dev, msg = fan_link.pick_port([("COM1", None), ("COM3", 0x1A86)])
    assert dev == "COM3" and "CH340" in msg
    dev, msg = fan_link.pick_port([("COM7", 0x10C4), ("COM3", 0x1A86)])
    assert dev == "COM3" and "COM7" in msg and "CP210x" in msg


def test_sim_h_command_brakes_in_r_mode_and_extends():
    sim, out = run_sim(["l 1", "r 80"], 200)       # settle at 80 %
    sim.command("h 3000")
    for _ in range(30):                           # 1.5 s later, a second alert
        sim.step()
    sim.command("h 3000")
    for _ in range(300):
        sim.step()
    assert "[fan] ok h 3000" in out
    assert out.count("[fan] ev alert hold_ms=3000 src=serial") == 2
    rows = [fan_link.parse_line(x)[1] for x in out if x.startswith("[fan] d ")]
    after = rows[200:]
    sups = [r["sup"] for r in after]
    assert sups[0] == 1 and 2 in sups and 3 in sups and sups[-1] == 0
    assert min(r["ref"] for r in after) == pytest.approx(30.0, abs=0.01)
    # HOLD lasts until second alert + 3 s = 4.5 s after the first one, not 3 s
    t_first = after[0]["t_ms"] - 50
    t_rec = next(r["t_ms"] for r in after if r["sup"] == 3)
    assert t_rec - t_first == pytest.approx(4500, abs=60)
    assert rows[-1]["ref"] == pytest.approx(80.0)


def test_sim_h_defaults_and_errors():
    sim, out = run_sim(["h", "h 20000", "h x"], 1)
    assert "[fan] ok h 3000" in out
    assert sum(1 for x in out if x.startswith("[fan] err")) == 2
