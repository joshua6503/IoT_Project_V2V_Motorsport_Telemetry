# Fan PID bench evidence, node B, 2026-12-03 (line C)

Node B (ESP32-D0WD-V3 rev 3.1, CH340 on COM3), branch `feat/control-fan-pid`, `config.h` with
`APP_ENABLE_FAN_PID 1`, `BLE_ENABLE 1`, `LCD_ENABLE 1`, `PartitionScheme=huge_app`. Fan: 4-pin PWM fan, PWM on
GPIO16 through a 2N2222 (open collector, inverted), tach on GPIO35 with 10 kΩ pull-up + 10 nF, own 12 V supply,
common GND. Wi-Fi was **down** during the whole session (V2V-PIT not up, MQTT not reachable): the fan was tested
with BLE on but without Wi-Fi traffic.

**Scope (Joshua, 2026-12-03): line C is local, node B only.** MQTT, the Pi, node A and BLE are out of the line C
tests; the remote cooperative-brake hooks stay in the code behind `APP_ENABLE_FAN_PID` but are not tested. The
braking supervisor is tested locally with the serial command `h [ms]` (`src=serial`) and with node B's own
`hard_brake` from its brake pot (`FAN_LOCAL_BRAKE_TRIGGER 1`, `src=local`). Firmware for E5L: same config plus
those two additions; in mode `r` the supervisor now ramps the fixed reference.

Files: `<stage>_<test>.csv` are the `[fan] d` lines (columns of `[fan] hdr` + `t_pc`, laptop Unix time);
`.log` is every serial line with the laptop time stamp (commands sent are `>>` lines). `bench_capture.py` is the
pyserial script that sent the commands and recorded them (opens the port without resetting the board; `--reset`
for the boot capture); `sup_profile.py` prints the supervisor transitions and delays of a `.log` (`*_profile.txt`).

| Test | Conditions | Result |
|---|---|---|
| E2b boot (`E2b_boot`) | reset, 30 s, mode `a`, pots at rest | `[fan] chip ESP32-D0WD-V3 rev 301, PSRAM 0 B`: no PSRAM, so not a WROVER: GPIO16 usable. `ledcAttach(25000 Hz, 10 bit) ok`, tach timer ok. Fan at rest 431–497 RPM (ref 26.7 %, u 31–39 %), `rej` 0. LCD at 0x27, DHT11 ok, HC-SR04 ok, BLE ready, heap 39.6–40.2 KB (min 37.2 KB). Wi-Fi 0 / MQTT 0 (network not up) |
| E3.1 calibration (`E3_cal`) | `c`: 100 % for 6 s | `rpm_max = 1705` RPM (C3 bench: 1770–1820) |
| E3.2 static sweep (`E3_sweep`) | `o` 0..100 % in 10 % steps, 6 s each, mean of the last 3 s | 0 % 318\*, 10 % 262, 20 % 259, 30 % 419, 40 % 628, 50 % 829, 60 % 1013, 70 % 1202, 80 % 1345, 90 % 1499, 100 % 1709 RPM. Dead zone 0–20 % duty: the fan stays at its floor, about 260 RPM = 15 % of `rpm_max`. Linear from 30 % on, slope about 1.08 %/%. \*0 % was still slowing down from the previous state |
| E3.3–4 open-loop steps + fit (`E3_steps`, `E3_steps_ajuste.txt/.png`) | `o 40` ↔ `o 70`, 10 s each, 3 cycles; `ajuste_modelo.py --rpm-max 1705` | Mean model `G(s) = 1.071 e^(-0.405 s) / (1.434 s + 1)`, fit 92.6–95.9 % per step. C3 bench: K 1.08, τ 1.47 s, L 0.37 s, fit 95–97 %. Change: K −1 %, τ −2 %, L +9 %: all under 20 %, gains kept (SIMC λ = τ/2 on this model: Kp 1.193, Ti 1.434 s, vs configured 1.23 / 1.47). Open-loop t_s(2 %) 7.6–10 s |
| E4.1 closed-loop steps (`E4_steps_r40_70`, `_metrics.txt`) | `r 40` ↔ `r 70`, 10 s each, 3 cycles, Kp 1.23 Ti 1.47 Td 0. Metrics on y smoothed by a **centred 0.5 s moving average** (zero lag, applied after the capture) | t_r 1.42–1.63 s (mean |e_ss| 0.14 pp). u 21–88 %, no saturation.1.53 s). M_p 3.3–4.5 % of the step (1.0–1.3 pp; mean 3.67 %). e_ss −0.40…+0.28 pp (mean \|e_ss\| 0.14 pp). u 41–88 %, no saturation. **t_s band 5 %: 2.20–2.35 s (mean 2.30 s, 6/6 settled). t_s band 2 %: 5.6–6.1 s on the steps down to 40 %, 9.2–9.5 s or not settled on the steps up to 70 %** (mean 7.26 s, 5/6): at 70 % the smoothed noise still touches the 0.6 pp band |
| E4.2 "no control" (`E4_open_vs_closed.txt/.png`, `E4_open_p_tps_brake`) | open loop with duty = reference (`o`, E3_steps) vs PI (`r`, E4_steps); plus mode `p` with the same pot manoeuvre as E4.3 | Steady state: open loop (mean |e_ss| 0.14 pp). u 21–88 %, no saturation. +0.63 pp (40 %) / −1.16 pp (70 %), PI +0.16 / −0.21 pp. Open loop settles in 7.6–10 s (2 %), the PI in about 2.2 s (5 %). In `p` the pot manoeuvre tracks with mean \|r − y\| 1.3–13.7 pp per phase |
| E4.3 mode `a`, TPS then brake (`E4_auto_tps_brake`, `E4_tps_brake_summary.txt`) | Joshua: TPS min → max over 20 s, hold, then brake slowly to full, release | `ref_drv` matches D-FAN-5 within 0.10 pp (CSV resolution) over tps 1.3–99.5 % and brake 0.1–90.6 %. The fan follows: at full TPS ref 93.3 % / y 93.4 %; during the ramps mean \|r − y\| 4.8–6.7 pp (tracking a moving reference); u reached 100 % on the fastest TPS ramp. Supervisor stayed NORMAL (no alert) |
| E4.4 health during E2b–E4 (`E4_open_vs_closed.txt`) | `[st]` every 1 s, about 6 min | heap 39.1–40.2 KB, heap min 37.2 → 36.4 KB; `rej` 0 in every capture; LCD, DHT11, HC-SR04 normal. `tlm drop` grows about 5/s only because MQTT is down (no Wi-Fi) |
| E5L.1 local brake, serial (`E5L1_r80_h3000`, `_profile.txt`, `E5L_supervisor.png`) | `r 80` settled, then `h 3000` | Event `[fan] ev alert hold_ms=3000 src=serial`; ref starts down in the same 50 ms cycle; y measurably lower (> 3σ) 0.75 s later (dead time L ≈ 0.4 s + ramp). BRAKE 80 → 30 % in 1.20 s (40 %/s: 1.25 s); HOLD until alert + 3.00 s; RECOVER 30 → 80 % in 2.50 s (20 %/s: 2.5 s); NORMAL. y bottoms at about 33 % (the 3 s hold is shorter than the time y needs to reach 30 %); u 15–100 %, `rej` 0 |
| E5L.2 repeated alert (`E5L2_r80_h3000_twice`, `_profile.txt`) | `r 80`, `h 3000`, a second `h 3000` sent 1.5 s later (applied 1.15 s after the first in node time: serial timing) | Second event in BRAKE: the ramp does not restart (BRAKE → HOLD at 1.20 s as in E5L.1) and HOLD ends at **second alert + 3.00 s** (14.55 s instead of 13.40 s): `hold_until` extended, no early exit. RECOVER 2.50 s, NORMAL. y reaches 29 % |
| E5L.3 local brake pot, mode `a` (`E5L3b_auto_local_brake_short`, `_profile.txt`; first attempt `E5L3_auto_local_brake`) | Joshua: TPS at maximum, short stomp on node B's brake pot (to 94 % in < 0.5 s, released after about 1 s) | node B `hard_brake` → `[fan] ev alert hold_ms=3000 src=local`; ref held at 30 % although the driver reference went back to 98 % on release (the supervisor, not the pot, holds the speed down); the local `hard_brake` ends 2.05 s after the stomp → `[fan] ev clear` → RECOVER 30 → 98 % at 20 %/s (3.4 s) → NORMAL. y 96 → 41 % → back to 96 %. The first attempt (`E5L3_...`, stomps with the TPS low and one at the very end of the capture) also shows three local triggers; the first two were cleared 2.05 s later, the third came at the very end of the capture |
| E5 remote (MQTT / BLE) | — | **Out of scope** (Joshua, 2026-12-03: line C is local, node B only). Code kept, untested |

## Measurement noise

Speed noise in steady state (σ of y over the last 4 s of each step, `E4_steps_r40_70_metrics.txt`):

| Level | σ raw | σ after the centred 0.5 s average |
|---|---|---|
| 40 % (about 680 RPM) | 0.30–0.40 pp | 0.10–0.23 pp |
| 70 % (about 1190 RPM) | 0.95–1.01 pp | 0.41–0.52 pp |

A 2 % band on the 30-point step is ±0.6 pp: larger than the raw noise at 40 % but not at 70 %. That is why the
metrics are reported on the smoothed y, with both a 2 % and a 5 % band. The live dashboard uses the same 0.5 s
smoothing and a 5 % band by default (adjustable).

**About the C3 bench numbers** (t_s 4.05 s, M_p 0.83 %, (mean |e_ss| 0.14 pp). u 21–88 %, no saturation. 0.44 %): they come from a different test (from
maximum speed down to 30 % with an alert, the cooperative-brake profile), not from a 40 ↔ 70 % step, so they are
not directly comparable with E4.1. The model parameters (E3.4) are the comparable part.

## Notes from E5L

- With the local trigger the brake pot already lowers the driver reference (D-FAN-5), so a hard stomp usually goes
  straight to HOLD (the reference is already at or below the 30 % level). The visible effect of the supervisor
  is on release: the speed stays at the level until the alert ends and then ramps up at 20 %/s instead of jumping.
- The local `hard_brake` lasts 2 s (`hard_brake_hold_ms`, alert_logic) and its end sends `fan_on_clear()`, which
  ends HOLD before the 3 s of `FAN_LOCAL_BRAKE_HOLD_MS`. If the pot is still pressed at that moment, the driver
  reference is below the ramp and RECOVER goes to NORMAL at once (seen in `E5L3_auto_local_brake`).
- Near full speed (y 95–100 %) the measurement moves in steps of about 4 pp (`E5L3b`, `E4_auto`); not analysed.

## Out of scope for line C

Remote cooperative brake over MQTT and BLE (E5.1–E5.3 of the first plan) and the tachometer `rej` with real Wi-Fi
traffic: line C is local, node B only (Joshua, 2026-12-03).

## Presentation capture and dashboard replay screenshots (added 2026-12-07)

- `presentacion/presentacion_kp9.csv` / `.txt`: copy of the dashboard recording made during the presentation
  (`dashboard/fan-pid/captures/2026-12-03_203231_prueba.*`, git-ignored there). 40 s only (node 367.3–406.95 s),
  with the change from Kp 1.23 to Kp 9 and the oscillation that followed. The `.txt` `t=` values are dashboard
  time: node time = t + 11.20 s.
- `dashboard_replay/`: screenshots of the real dashboard window replaying these captures
  (`fan_dashboard.py --replay`), with a README in Spanish for the report.
