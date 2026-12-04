# Fan PID bench evidence, node B, 2026-12-03 (line C)

Node B (ESP32-D0WD-V3 rev 3.1, CH340 on COM3), branch `feat/control-fan-pid`, `config.h` with
`APP_ENABLE_FAN_PID 1`, `BLE_ENABLE 1`, `LCD_ENABLE 1`, `PartitionScheme=huge_app`. Fan: 4-pin PWM fan, PWM on
GPIO16 through a 2N2222 (open collector, inverted), tach on GPIO35 with 10 kΩ pull-up + 10 nF, own 12 V supply,
common GND. Wi-Fi was **down** during the whole session (V2V-PIT not up, MQTT not reachable): the fan was tested
with BLE on but without Wi-Fi traffic. Node A (RW612) was **not** used (Joshua, this session is node B only).

Files: `<stage>_<test>.csv` are the `[fan] d` lines (columns of `[fan] hdr` + `t_pc`, laptop Unix time);
`.log` is every serial line with the laptop time stamp (commands sent are `>>` lines). `bench_capture.py` is the
pyserial script that sent the commands and recorded them (opens the port without resetting the board; `--reset`
for the boot capture).

| Test | Conditions | Result |
|---|---|---|
| E2b boot (`E2b_boot`) | reset, 30 s, mode `a`, pots at rest | `[fan] chip ESP32-D0WD-V3 rev 301, PSRAM 0 B`: no PSRAM, so not a WROVER: GPIO16 usable. `ledcAttach(25000 Hz, 10 bit) ok`, tach timer ok. Fan at rest 431–497 RPM (ref 26.7 %, u 31–39 %), `rej` 0. LCD at 0x27, DHT11 ok, HC-SR04 ok, BLE ready, heap 39.6–40.2 KB (min 37.2 KB). Wi-Fi 0 / MQTT 0 (network not up) |
| E3.1 calibration (`E3_cal`) | `c`: 100 % for 6 s | `rpm_max = 1705` RPM (C3 bench: 1770–1820) |
| E3.2 static sweep (`E3_sweep`) | `o` 0..100 % in 10 % steps, 6 s each, mean of the last 3 s | 0 % 318\*, 10 % 262, 20 % 259, 30 % 419, 40 % 628, 50 % 829, 60 % 1013, 70 % 1202, 80 % 1345, 90 % 1499, 100 % 1709 RPM. Dead zone 0–20 % duty: the fan stays at its floor, about 260 RPM = 15 % of `rpm_max`. Linear from 30 % on, slope about 1.08 %/%. \*0 % was still slowing down from the previous state |
| E3.3–4 open-loop steps + fit (`E3_steps`, `E3_steps_ajuste.txt/.png`) | `o 40` ↔ `o 70`, 10 s each, 3 cycles; `ajuste_modelo.py --rpm-max 1705` | Mean model `G(s) = 1.071 e^(-0.405 s) / (1.434 s + 1)`, fit 92.6–95.9 % per step. C3 bench: K 1.08, τ 1.47 s, L 0.37 s, fit 95–97 %. Change: K −1 %, τ −2 %, L +9 %: all under 20 %, gains kept (SIMC λ = τ/2 on this model: Kp 1.193, Ti 1.434 s, vs configured 1.23 / 1.47). Open-loop t_s(2 %) 7.6–10 s |
| E4.1 closed-loop steps (`E4_steps_r40_70`, `_metrics.txt`) | `r 40` ↔ `r 70`, 10 s each, 3 cycles, Kp 1.23 Ti 1.47 Td 0 | t_r 1.43–1.67 s (mean 1.55 s). M_p 3.3–4.7 % of the step (1.0–1.4 pp, the size of the measurement noise). e_ss +0.16 pp at 40 %, −0.21 pp at 70 %. u 21–88 %, no saturation. t_s(2 %) 9.3–9.9 s or not reached: **noise-limited**, y has σ 1.0 pp at 70 % (peaks ±1.2 pp) against a 0.6 pp band. t_s with a 5 % band: 2.1–2.3 s. C3 bench: t_s 4.05 s, M_p 0.83 %, e_ss 0.44 % |
| E4.2 "no control" (`E4_open_vs_closed.txt/.png`, `E4_open_p_tps_brake`) | open loop with duty = reference (`o`, E3_steps) vs PI (`r`, E4_steps); plus mode `p` with the same pot manoeuvre as E4.3 | Steady state: open loop e_ss +0.63 pp (40 %) / −1.16 pp (70 %), PI +0.16 / −0.21 pp. Open loop settles in 7.6–10 s (2 %), the PI in about 2.2 s (5 %). In `p` the pot manoeuvre tracks with mean \|r − y\| 1.3–13.7 pp per phase |
| E4.3 mode `a`, TPS then brake (`E4_auto_tps_brake`, `E4_tps_brake_summary.txt`) | Joshua: TPS min → max over 20 s, hold, then brake slowly to full, release | `ref_drv` matches D-FAN-5 within 0.10 pp (CSV resolution) over tps 1.3–99.5 % and brake 0.1–90.6 %. The fan follows: at full TPS ref 93.3 % / y 93.4 %; during the ramps mean \|r − y\| 4.8–6.7 pp (tracking a moving reference); u reached 100 % on the fastest TPS ramp. Supervisor stayed NORMAL (no alert) |
| E4.4 health during E2b–E4 (`E4_open_vs_closed.txt`) | `[st]` every 1 s, about 6 min | heap 39.1–40.2 KB, heap min 37.2 → 36.4 KB; `rej` 0 in every capture; LCD, DHT11, HC-SR04 normal. `tlm drop` grows about 5/s only because MQTT is down (no Wi-Fi) |
| E5.1 cooperative brake, MQTT | — | **Not run**: broker not reachable (Wi-Fi down, Joshua: no MQTT today) |
| E5.2 cooperative brake, BLE | — | **Not run**: needs node A, out of scope for this session (Joshua: node B only) |
| E5.3 repeated alert | — | **Not run on hardware** (no alert source). Covered by unit tests (`test_sup_new_alert_in_brake_extends_without_restarting_ramp`, `test_sup_new_alert_in_hold_extends`) and the simulator test `test_sim_supervisor_matches_c_rules` |
