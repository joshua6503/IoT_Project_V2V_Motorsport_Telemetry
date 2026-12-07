# Fan PID dashboard (Control Theory line C)

Laptop dashboard for the fan speed loop on node B (ESP32). It reads node B's **serial port** (USB);
MQTT is not involved (D-FAN-7). The MP2 dashboard in `dashboard/python/` is a separate program and is
not changed. The line C decisions D-FAN-1..9 are listed in `docs/ARQUITECTURA.md` §7.

## What runs where

| Part | File | What it does |
|---|---|---|
| Control logic | `firmware/common/src/fan_ctrl.c` | PI (D optional), cooperative-brake supervisor, driver reference; unit tests in `tests/unit/test_fan_ctrl.c` |
| Node B | `firmware/esp32-node/esp32-node/node_fan.cpp` | PWM on GPIO16, tachometer on GPIO35, task `fan` at 20 Hz, serial commands, CSV. Only with `APP_ENABLE_FAN_PID 1` in `config.h` |
| Dashboard | `fan_dashboard.py` | GUI (Tkinter + matplotlib) |
| | `fan_link.py` | serial reader thread, line parser, simulator (`--sim`) |
| | `fan_metrics.py` | step metrics (t_r, t_s, M_p, e_ss) |
| | `fan_replay.py` | replay of recorded captures (`--replay`) |

## Start

Close the Arduino IDE **Serial Monitor** first: a serial port can only be opened by one program. The
dashboard says "ocupado" when another program holds the port.

```powershell
.\dashboard\fan-pid\start-fan-dashboard.ps1              # auto-detects the port (creates .venv the first time)
.\dashboard\fan-pid\start-fan-dashboard.ps1 -Port COM7
.\dashboard\fan-pid\start-fan-dashboard.ps1 -Sim         # no hardware
```

Or by hand: `pip install -r dashboard/fan-pid/requirements.txt`, then
`python dashboard/fan-pid/fan_dashboard.py [--port COMx] [--sim]`.

Without `--port` the dashboard picks the first USB-serial port of an ESP32 dev kit bridge: CH340 (USB VID
0x1A86) or CP210x (VID 0x10C4). With more than one it takes the first by name and says which; with none the
port box stays empty and you choose it by hand. Node B showed up as COM3 (CH340) on 2026-12-03.

On connect the dashboard sends `l 1` (CSV on) and `?` (state and gains). It reconnects by itself when
the USB cable comes back.

## What it shows

- **Live:** current RPM, target speed (RPM and %), error `r − y` (% and RPM), duty `u`, TPS and brake bars,
  driver reference `ref_drv` vs effective reference `ref` (they differ while the supervisor acts), mode,
  supervisor state (NORMAL green, BRAKE red, HOLD orange, RECOVER yellow), `rpm_max`, rejected tach pulses,
  gains, and a "datos frescos" light (red when no data line arrived in 0.5 s).
- **Plots** (window 10 / 30 / 60 s, pause keeps capturing): speed (`ref`, `y`, dashed `ref_drv`, RPM on the
  right axis), control effort `u` with 0 / 100 % lines, error `r − y`. The background is shaded while the
  supervisor is not NORMAL; vertical lines mark alerts (red), clears (green), gain changes (purple),
  calibration (blue) and mode changes (grey, dash-dot).
- **Step metrics** (last 10, closed loop only: modes `a` and `r`): a step is a reference change of at least
  5 % between two samples, or an `r` command. The metrics use `y` smoothed by a centred 0.5 s moving average
  (zero lag, so the times do not move): the raw fan speed has about 1 pp of noise, more than a 2 % band on a
  30-point step. Rise time `t_r` (10–90 %), settling time `t_s` (band 5 % of the step by default,
  adjustable), overshoot `M_p`, steady-state error `e_ss` (mean of the last 10 % of the window),
  max `u` and whether it saturated. "en curso" = the last step has not settled yet; "no asentó" = the next
  step came first. "Copiar tabla" puts it on the clipboard as tab-separated text.
- **Log:** the last 200 non-data lines (`[st]`, command replies, events).

## Serial commands (D-FAN-8)

One line, ended with Enter. Node B answers every command with `[fan] ok ...` or `[fan] err ...`.

| Command | Effect |
|---|---|
| `a` | automatic: TPS and brake → driver reference → supervisor → PI (default) |
| `p` | open loop, duty = (supervised) driver reference: the "no control" case |
| `o <pct>` | open loop, fixed duty |
| `r <pct>` | closed loop, fixed reference (step tests) |
| `k <kp> <ti> [td]` | gains on the fly, no jump in `u`; `ti 0` = pure P; `td` omitted keeps the current one |
| `l 0` / `l 1` | CSV off / on |
| `c` | recalibrate `rpm_max`: 100 % for 6 s, then the median RPM of the last second |
| `h [ms]` | local cooperative-brake test: a `hard_brake` alert with hold `ms` (3000 by default, 0..10000), the same path as a remote one; `[fan] ev alert hold_ms=<ms> src=serial` |
| `?` | state and gains |

Going from an open-loop mode (`o`, `p`) or a calibration to `a` or `r` is bumpless.

The braking supervisor acts in modes `a`, `p` and `r` (in `r` it ramps the fixed reference down and back).
Alert sources: `h` (`src=serial`), node B's own `hard_brake` from the brake pot (`src=local`, with
`FAN_LOCAL_BRAKE_TRIGGER 1`; its end clears the alert) and, kept in the code but out of the line C tests, BLE and
MQTT `cmd` (`src=ble`, `src=mqtt`). All of them are marked the same way on the plots. The "Frenado (h)" button
sends `h` with the milliseconds of its box.

In `--sim` the dashboard also shows TPS and brake sliders and alert / clear buttons; they send the
sim-only commands `sim tps <pct>`, `sim brake <pct>`, `sim alert <hold_ms>`, `sim clear`. On the real node
the alerts come from `h`, the local brake pot or, outside the line C tests, BLE / MQTT (`hard_brake` only).

## Serial line format

```
[fan] hdr t_ms,mode,sup,tps,brake,ref_drv,ref,y,u,rpm,rpm_max,rej
[fan] d 12345,a,0,62.0,0.0,71.5,71.5,70.9,58.3,1276,1800,0
[fan] ev alert hold_ms=3000 src=serial     (src = serial | local | ble | mqtt; sim in --sim)
[fan] ev clear
[fan] ev cal rpm_max=1795                  (also ev cal_start, ev cal_fail)
[fan] ev gains kp=1.230 ti=1.470 td=0.000
```

- `t_ms`: node `millis()`. `mode`: `a o p r` (`o` also during a calibration). `sup`: 0 NORMAL, 1 BRAKE,
  2 HOLD, 3 RECOVER. `tps`, `brake`, `ref_drv`, `ref`, `y`, `u` in % (one decimal); `y` = rpm / rpm_max · 100.
  `rej`: tach pulses rejected as noise (cumulative).
- The `hdr` line is printed when the CSV is switched on (`l 1` or `FAN_LOG_CSV 1`).

## Recording for the report

"Grabar" / "Detener" writes to `dashboard/fan-pid/captures/` (git-ignored):

- `YYYY-MM-DD_HHMMSS_<label>.csv`: every data line, same columns as `hdr`, plus `t_pc` (laptop Unix time).
- `YYYY-MM-DD_HHMMSS_<label>.txt`: commands sent, events and replies with time stamps, then the step
  metrics table.

"Exportar PNG" saves the three current plots (150 dpi) in the same folder. "Escalón 40↔70" alternates
`r 40` / `r 70` every N s (8 s by default) for the step-response test.

## Replay of a recorded capture

```powershell
python dashboard/fan-pid/fan_dashboard.py --replay <capture.csv> [--events <capture.log|capture.txt>] [--speed 1]
```

Feeds the GUI with a recorded CSV (`[fan] hdr` columns + `t_pc`; other column sets are converted when
loading, the file is not changed) through the same line path as the serial port, paced by `t_ms`, so the live
values, plots, supervisor shading, event marks and step metrics are computed as live. Events come from a bench
`.log` (`bench_capture.py`: each line gets the node time of the data line before it) or from a dashboard
`.txt` (its `t=` is relative to the dashboard's first data line: `fan_replay.align_txt()` finds that base from
the laptop clock and the supervisor transitions); by default the file with the same name. `--gains KP,TI,TD`
sets the gains in force at the start when the events do not say. The x axis is node time (`t_ms / 1000`).

No serial port is opened and every control is disabled; the bar shows "Reproducción: <file> ×<speed>" and the
title "REPRODUCCIÓN". "⏸ Pausa" / "▶ Continuar" and "Ir a t [s]" (node time; going back replays from the start)
control the replay. `--speed 0` plays as fast as possible.

Screenshots of the whole window (Pillow): `--snap-at T1,T2 --snap-dir <folder> [--snap-names N1,N2]
[--snap-window 30] [--snap-exit]`. At each node time the replay pauses, the GUI redraws, the window (maximized,
always on top) is saved as PNG and the replay goes on. Do not move or cover the window while it runs. Example
and the 2026-12-03 screenshots: `docs/04-testing/evidence/fan-pid-2026-12-03/dashboard_replay/`.

## Simulator

`--sim` runs the bench model identified on the ESP32-C3 bench, `K = 1.08`, `τ = 1.47 s`, `L = 0.37 s`,
`Ts = 50 ms`, with the same PI, supervisor and driver reference as `fan_ctrl.c` (Python port in
`fan_link.py`). Useful to test the GUI and to practise without the fan. The plant is a model, not a
measurement of node B's fan: real numbers come from the bench.

## Tests

```powershell
pytest dashboard/fan-pid -v
```

Parser, step metrics on synthetic signals (first order, underdamped second order, down step, no step),
the simulator, and the replay (CSV conversion, `.log` / `.txt` events, `.txt` alignment, replay link). CI runs them in the `python-checks` job.
