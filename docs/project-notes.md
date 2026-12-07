# Project notes (decision log)

Short, dated entries. Anything that becomes a lasting decision gets an ADR.

## 2026-12-07

- Line C: `dashboard/fan-pid/fan_dashboard.py --replay <csv> [--events <log|txt>]` replays a recorded capture
  through the same line path as the serial port (`fan_replay.py`, pytest), with pause / seek, controls disabled
  and a "Reproducción: <file>" label; `--snap-at` saves PNGs of the whole window. Seven screenshots of the
  2026-12-03 data in `docs/04-testing/evidence/fan-pid-2026-12-03/dashboard_replay/` (README in Spanish); the
  presentation capture is copied to `.../presentacion/presentacion_kp9.csv/.txt` (40 s, only the change to
  Kp 9). The `t=` column of a dashboard `.txt` is relative to the dashboard's first data line, not node time:
  in the presentation capture node time = t + 11.20 s (alert t=375.30 s = node 386.50 s, where `sup` leaves
  NORMAL in the CSV).

## 2026-12-03

- Line C (Control Theory, fan PID), branch `feat/control-fan-pid`, frozen like line B (D-FAN-1..9, approved by
  Joshua, listed in `ARQUITECTURA.md` §7). `firmware/common/fan_ctrl`: positional PID (derivative on the
  measurement with filter N, conditional anti-windup, bumpless transfer and gain change without a jump in `u`),
  cooperative-brake supervisor (BRAKE ramp down to the level, HOLD until alert time + `duration_ms`, RECOVER ramp
  up; a new alert in BRAKE/HOLD only extends the end time; the driver always wins downwards) and the driver
  reference from TPS and brake; 29 Unity tests. `fan_pid_t` gained `e_prev` (needed by `fan_pid_set_gains()` to
  keep `u` continuous).
- Node B: `node_fan.cpp` behind `APP_ENABLE_FAN_PID` (0 in the template: same image size as `main`, 1,085,559 B
  flash / 50,084 B RAM). PWM GPIO16 at 25 kHz / 10 bit, tachometer GPIO35 decoded by a 20 kHz timer, ported from
  the bench sketch `fan_pid_test.ino` (ESP32-C3/C6 bench, kept outside the repo); the no-pulse timeout is 500 ms
  (the bench sketch used 300 ms). Task `fan` core 1 priority 3, Ts 50 ms. Serial commands `a o p r k l c ?`; in
  `p` the duty follows the supervised driver reference, so an alert also acts without control. CSV `[fan] d ...`
  and fan fields at the end of `[st]`. Not bench-tested yet: pins PROPOSED, gains and `rpm_max` come from the C3
  bench (model 1.08 e^-0.37s/(1.47s+1)).
- `dashboard/fan-pid/`: serial dashboard (Tkinter + matplotlib + pyserial) with live values, three plots, step
  metrics, commands, CSV/PNG capture and a `--sim` mode on the bench model; pytest in CI. CI also compiles node B
  with `APP_ENABLE_FAN_PID 1`.
- Line C bench, node B only (Joshua: no node A / RW612 in this session), evidence in
  `docs/04-testing/evidence/fan-pid-2026-12-03/`. Board ESP32-D0WD-V3 rev 3.1 on COM3 (not COM5), PSRAM 0 B:
  not a WROVER, so GPIO16 (PWM) is valid; GPIO16 and GPIO35 marked verified in `hardware/pinout.md`. Wi-Fi was down
  (V2V-PIT not up), so MQTT tests were skipped (Joshua) and the tach was checked with BLE on but no Wi-Fi traffic.
  `rpm_max` 1705 RPM; dead zone 0-20 % duty (floor about 260 RPM = 15 %), linear from 30 %. FOPDT fit
  (`ajuste_modelo.py`): K 1.071, tau 1.434 s, L 0.405 s, fit 92.6-95.9 %, within 10 % of the C3 bench, so the
  SIMC gains 1.23 / 1.47 stay (`config.example.h` unchanged). Closed-loop steps 40/70 %: t_r 1.55 s, M_p 3.3-4.7 %
  (1.0-1.4 pp, the size of the noise), e_ss within 0.21 pp, no saturation; t_s(2 %) is noise-limited on this fan
  (y sigma 1.0 pp at 70 % against a 0.6 pp band), t_s(5 %) 2.2 s. D-FAN-5 reference checked within 0.1 pp in mode
  `a`; `rej` 0 and heap about 39 KB throughout. E5 (cooperative brake over MQTT / BLE) not run: no alert source
  today; the supervisor rules stay covered by the unit tests. The `[fan] chip ... PSRAM` boot line stays as a
  diagnostic.
- Rule change for this session only (Joshua): Claude Code ran the commits and the push of
  `feat/control-fan-pid` itself (explicit paths, no attribution lines, never `config.h`, nothing on `main`).
- Line C follow-up (Joshua's decisions after the bench): `FAN_RPM_MAX` 1800 -> 1705 (measured on node B, recalibrate
  with `c` each session) in `config.example.h` and the local `config.h`. Step metrics are computed on y smoothed by a
  centred 0.5 s moving average (zero lag; `fan_metrics.analyze(..., smooth_s=0.5)`), reported with 2 % and 5 % bands;
  the live dashboard defaults to the 5 % band. E4.1 recomputed: t_r 1.53 s, M_p 3.67 %, |e_ss| 0.14 pp, t_s 2.30 s
  (5 %) / 7.26 s (2 %, noise-limited at 70 %: sigma 1.0 pp raw, 0.4-0.5 pp smoothed). The C3 bench t_s 4.05 s came
  from a different test (maximum -> 30 % with an alert), not comparable with the 40/70 % step. The dashboard no longer
  defaults to COM5: it picks the first CH340 (VID 0x1A86) or CP210x (VID 0x10C4) port, says which when there are
  several, and leaves the box empty when there is none.
- Scope change (Joshua): line C is local, node B only. MQTT, the Pi, node A and BLE are out of the line C tests (E5
  remote and the tach `rej` with Wi-Fi traffic: out of scope, not pending); the remote hooks stay in the code behind the
  flag. To test the supervisor locally: serial command `h [ms]` (default 3000, same path as a remote alert,
  `src=serial`) and node B's own `hard_brake` (`FAN_LOCAL_BRAKE_TRIGGER 1`, `FAN_LOCAL_BRAKE_HOLD_MS 3000u`; rising edge
  -> `fan_on_alert(..., "local")`, end -> `fan_on_clear()`). This replaces the "local hard_brake does not trigger the
  supervisor" part of D-FAN-6. In mode `r` the supervisor now ramps the fixed reference. Dashboard: "Frenado (h)"
  button; `--sim` accepts `h`.
- Bench E5L (evidence README): `r 80` + `h 3000`: BRAKE 1.20 s, HOLD until alert + 3.00 s, RECOVER 2.50 s, y lower
  0.75 s after the event; a second `h` 1.15 s later extended HOLD to second alert + 3.00 s; brake-pot stomp in mode `a`
  triggered `src=local`, held 30 % after release until the local alert ended (2.05 s), then ramped up at 20 %/s.
  With the local trigger the pot already lowers the driver reference, so the supervisor shows mainly on release.
- CI not run on this branch yet (`ci.yml` triggers on `main` and pull requests only; left unchanged by Joshua's
  decision). The follow-up commits after the first bench push are local only, not pushed (Joshua).
- Pending for after the presentation (Joshua, not applied): local brake trigger behaviour (the local `hard_brake` clear
  ends the 3 s HOLD after 2 s), REF_MAX, and the analysis of the speed steps near 100 %. Node B left flashed with the
  firmware of commit 4581901 (the E5L bench build); nothing rebuilt or reflashed afterwards.

## 2026-12-02

- F5 BLE step 2, node A: EdgeFast BLE merged into the `wifi_mqtt` base (non-monolithic, `rw61x_sb_ble_a2.bin` at
  0x08540000, setup in `firmware/rw612-node/README.md`). Bench: `ble: ready`, heap_min 88 KB, V2V alerts work both
  ways over BLE (A hard_brake -> B, B obstacle/manual -> A, LCD "BLE ..."). Open: node A MQTT publish errors with BLE on
  (`pub_err` 7171, `mq_dc` 6 in ~10 min). Broker-off test not run (presentation day). Known-good no-BLE image kept
  outside the repo as fallback.

- F5 BLE step 1, node B on the bench with `BLE_ENABLE 1` + `huge_app` (+ LCD): first run aborted after 24 s (heap
  exhaustion in the Bluedroid scan callback, 24.8 KB free after BLE init). Fix: release classic-BT controller memory and
  start the controller BLE-only before `BLEDevice::init()` (45.6 KB after init, ~32.7 KB steady, min 28.8 KB, flat over
  15 min; Wi-Fi/MQTT 5 msg/s, `pubfail=0`). nRF Connect (iPhone) sees the bursts: non-connectable, `0xFFFF` + the 16-byte
  packet, decoded and CRC-checked by hand (seq 37717, `manual`/`info`, node 0x0002). nRF Connect labels 0xFFFF "Bluetooth
  SIG Specification Reserved Default Vendor ID ..." (supporting evidence only, SIG document still not consulted).
  Contract `ble-adv.md` v0.3: Complete Local Name element (`V2V-A` / `V2V-B`, 27 of 31 bytes, 30 with Flags), receivers
  never match on it. `lcd_text`: line 2 shows the remote alert source (`BLE` / `MQT`); a zero-initialised `lcd_dash_t`
  gives the old output (node A rebuilt headless, 0 errors).

- Node A bench (Joshua + session): Pmod J7-3 (GPIO_46, brake input, `kADC_CH4`) found shorted to GND on the board
  (continuity measured unpowered, wire removed); the brake read the ADC floor with or without the TPS read. Likely
  over-voltage during a wire swap (suspected, not proven). Fallback decided by Joshua: brake on A0 (J4-2, GPIO_42,
  CH0), TPS on A1 (J4-4, GPIO_43, CH1, inferred then confirmed by the boot scan). **OPEN-014 closed**: GPIO_42 = CH0
  and GPIO_43 = CH1 on the bench. Calibration: brake 3200..31500 (rest 3151-3194, full press up to 32767), TPS
  5350..26900 (brake 2850..28000). HARD_BRAKE fires on every full press; speed drops to 0.
- ADC self-calibration bug found on the same bench: some boots left `GAIN_CAL` (16-bit signed, RM00278 p.537) at the
  good value (about -32) plus n x 4096, and every channel read 12-60 % high; it also explains older unexplained
  brake rest jumps. Fix in `board_io.c adc_init()`: one calibration per GAU init, accepted only if |GAIN_CAL| <= 1024,
  up to 3 GAU inits, else no correction. 12/12 resets then read the same (ch0 2803-2836, ch1 26935-26971). Two pot
  ends were swept on a bad-gain boot and converted by the measured ratio 0.888. Root cause in silicon: unknown.
- LCD froze after ~16 s (lcd_err +1 every 2 s): RW612 does not define `FSL_FEATURE_I2C_TIMEOUT_RECOVERY`, so after an
  I2C timeout the master stayed stuck. Fix: `board_i2c_write()` resets the master after any failure, and each LCD
  transfer runs with the scheduler suspended (~0.6 ms; the priority-0 lcd task was preempted mid-transfer past the
  35 ms timeout). Bench: lcd_err 0, LCD updating for 2 min (Joshua).
- `sensor/speed_kmh` never published (`sen_err` +2/s, err -1 ERR_MEM): lwIP MQTT holds a request slot per publish,
  QoS 0 included, until the TCP segment is sent, and `MQTT_REQ_MAX_IN_FLIGHT` is 4; speed_kmh is the 5th topic of
  the 2 Hz burst. Fix: `-DMQTT_REQ_MAX_IN_FLIGHT=10` in the project. Bench: sen_err stays flat after connect;
  rw612-a speed on the dashboard gauge and track (Joshua). heap_min with LCD + speed: 6896 B (was 8576 B before the
  LCD task).
- LCD backlight is fed from the backpack 3.3 V side; Joshua rewires it to 5 V (hardware only).

## 2026-12-01

- Node B TPS pot changed (Joshua): 10 kΩ instead of 100 kΩ, same divider (3.3 V → 5.6 kΩ → pot → 2.7 kΩ → GND, GPIO34).
  Calculated wiper range 0.49–2.29 V (calc., not measured); the top no longer clips near 3.1 V, so the clip ASSUMPTION is
  gone. Firmware: `TPS_MV_MIN/MAX` 510/2270 mV and a new fault window `TPS_MV_FAULT_LO/HI` 300/2500 mV like the brake,
  all (to calibrate on the bench). Pinout, BOM and the ESP32 diagram updated.
- Architect's follow-up on the LCD and dashboards: ARQUITECTURA D4 row records the LCD power as verified on the bench
  (backpack VCC 3.3 V, LCD pin 2 VDD 5 V cut from it, GND common); I2C to the LCD is not yet bench-tested on either node,
  so node B SDA/SCL (GPIO21/22) stay PROPOSED until the node B bench shows text on the LCD. BOM #35 unit is in place.
  Per Joshua's 2026-12-01 decision, CLAUDE.md, the D2 and DEC-015 rows and the components table now say the Python
  dashboard is the one presented at NXP; Node-RED stays in the repo as is, not updated for F5 and not presented.
- Joshua's decision: the Python dashboard (`dashboard/python/`) is the one presented at NXP. The Node-RED dashboard
  (`dashboard/node-red/`) stays as it is and is not updated for F5.
- Dashboard track view (decision D2, commits 74b4e27, a3e0907): each node is placed on a drawn circuit from its `odo_m`,
  with speed and TPS gauges; lanes inside the track band, markers animated at ~30 fps, scrollable node cards; the node
  simulator gained a driving pattern.
- LCD power verified on the bench by Joshua on both nodes: characters visible, SDA/SCL idle at ~3.3 V. PCF8574T backpack
  (GND, VCC, SDA, SCL) with VCC at 3.3 V (node A 3V3_OUT on J3, node B 3V3); LCD pin 2 (VDD) cut from the backpack VCC and
  fed 5 V by its own wire (node A J3-10, node B VIN); GND common. `hardware/pinout.md` and `bom.md` updated (LCD power only).
- Diagrams: node A connection diagram now shows the LCD + backpack instead of the OLED; node A and node B draw the LCD the
  same way (shared `tools/diagrams/lcd.py`: 4 backpack pins + separate 5 V wire to LCD pin 2). New F5 system diagram
  `docs/diagrams/sistema_f5.{png,svg}` (`tools/diagrams/sistema_f5.py`) next to the MP2 one: sensors and LCD on each node,
  TPS + brake -> speed model, MQTT to Mosquitto on the Pi (V2V-PIT pit mode, ACL), Python dashboard with track view and
  commands, BLE V2V by advertising (ADR-0006) drawn as in progress.

- Joshua's decisions on `docs/ble-v2v-plan.md` (BLE V2V, F5; none changes ADR-0006, so no new ADR; summary row D6 in ARQUITECTURA §6):
  1. ESP32: `huge_app` partition approved **if the board has 4 MB flash** (read with `esptool flash_id` when node B is connected and
     report it); built-in BLE (Bluedroid), NimBLE-Arduino only if it fails on size, RAM or coexistence.
  2. Node A: keep the `wifi_mqtt` base and add EdgeFast BLE; time box 3 h of integration; if it does not build and advertise/scan with
     Wi-Fi up by then, stop and report (fallback: port our app onto `coex_wifi_edgefast`).
  3. Flashing `rw61x_sb_ble_a2.bin` at `0x08540000` by hand, once per board (SDK `conn_fwloader/readme.txt`, steps 2-4), steps go in the firmware README.
  4. Company ID `0xFFFF` for the demo, ASSUMPTION (test/internal-use value; official SIG source not consulted).
  5. `V2V_FLAG_CLEAR` added; `v2v_node_info_t` stays for now.
  6. BLE stack calls in `services/`; `fsl_*` includes only in `board/`.
  7. `configMAX_PRIORITIES` 5 -> 10, keep sense > tlm > lcd, give EdgeFast the priorities it expects.
  8. Random initial `seq` at boot; `configTOTAL_HEAP_SIZE` 160 KiB, then tune with `heap_min`.
- Node B flash read with `esptool flash-id` (COM5, read only, nothing flashed): ESP32-D0WD-V3 rev v3.1, **4 MB** flash (manufacturer 0x68,
  device 0x4016, 3.3 V). Condition of decision 1 met: `huge_app` approved. Measured with `arduino-cli`: node B 1,055,879 B (80 % of the
  default 1.25 MB app partition) with `BLE_ENABLE 0`; 1,784,826 B (56 % of 3 MB) with BLE wired and `PartitionScheme=huge_app`; with the default
  partition the BLE build does not link. A sketch-folder `partitions.csv` does not lift that size check, so the scheme is chosen in the IDE menu / `--board-options`.
- `node_ble` for node B written (not yet bench-tested): commits `8573b5e` (module, `BLE_ENABLE 0` default) and the wiring commit (hooks in `esp32-node.ino`).
- Contract step done: `interfaces/ble-gatt.md` replaced by `interfaces/ble-adv.md` (v0.2), `v2v_protocol.h` v0.2 (`V2V_FLAG_CLEAR`,
  `V2V_BLE_*` constants, minor 1 -> 2), MQTT contract v0.5 (optional `ble_rx`, `ble_tx`). Order: pure logic `firmware/common/v2v_adv` next;
  ESP32 integration after the node B HC-SR04 timeout commit; RW612 integration after the commit that closes OPEN-014.

- Node B (esp32-b) firmware F5, not yet bench-tested: HC-SR04 (echo ISR, non-blocking), DHT11 (own task,
  Adafruit library), TPS pot on GPIO34, `speed_model`, v0.4 telemetry fields and the five sensor topics at 2 Hz;
  distance and temperature feed `alert_evaluate()`. Node B now also uses the 16x2 LCD + PCF8574T (hd44780 library,
  `lcd_text` shared with node A, `LCD_ENABLE`), so the OLED is dropped there too. D4 row, `hardware/` and the ESP32
  connection diagram updated. LCD power (pendiente de verificar en banco): backpack VCC 3.3 V, LCD pin 2 (VDD) cut
  from it and fed 5 V from VIN, so SDA/SCL stay at 3.3 V. TPS mV limits are (to calibrate on the bench).
- Node A display changed (Joshua): 16x2 character LCD Radox 870-408 (HD44780-type) with a PCF8574T I2C backpack
  replaces the SSD1306 OLED, same FC2 bus (J2-18 / J2-20); backpack powered at 3.3 V first. D4 row updated.
- Node A code (not yet bench-tested): TPS pot on A0 read every pot slot, ADC channel `kADC_CH0` = ASSUMPTION
  (OPEN-014 still open: SDK acomp/basic shows GPIO_42 = ACOMP channel 0 and adc/software_trigger shows GPIO_46 =
  `kADC_CH4`; no document maps GPIO to GPADC channel). `APP_TPS_ENABLE` switch; the first ADC conversion after a
  channel change is discarded (ASSUMPTION). FC2 I2C master in `board/` (SDK `i2c/polling_b2b/master`, 100 kHz,
  35 ms controller timeout), boot bus scan, HD44780 4-bit driver through the PCF8574 (bit mapping = ASSUMPTION),
  `lcd_text` formatter in `firmware/common` with unit tests, task `lcd` at priority 0, 4 Hz, changed characters
  only. Headless Debug build 0 errors / 0 warnings; unit tests 115/115 (MCUXpresso make + `.venv` zig cc).
- Bench observation 2026-12-01 (board flashed with the LCD-off image, before the channel-change discard): the
  boot `adc_scan` printed `-30142` on all 8 channels in all 3 passes (ch4 = brake included), so the scan as it
  was could not identify the TPS channel. No `t=` lines (V2V-PIT was down), so no heap or `tps_raw` figures yet.
- Speed (D1/D2) integrated on node A (not yet bench-tested): `speed_model_step()` once per 50 ms pot slot with the
  TPS and the filtered brake (an invalid input counts as 0 %), default config; telemetry carries `speed_kmh` and
  `odo_m`; new 2 Hz topics `sensor/tps_pct` (`null` when the TPS read fails) and `sensor/speed_kmh`; LCD line 1
  shows the speed; log line gains `spd=` and `odo=`. Build 0/0, unit tests 134/134. No CONFLICT with S1's API.

- Phase status: F2 and F4 closed (MP2 delivered 2026-11-25); F5 opened, target 2026-12-02.
- D1 (decided, approved by Joshua): each node computes its own simulated speed from TPS and brake (throttle accel, brake decel, drag), pure C in `firmware/common` with unit tests, shared by both nodes.
- D2 (decided): nodes publish `tps_pct`, `speed_kmh`, `odo_m`; the dashboard maps `odo_m` to a position on a drawn track and does not integrate speed.
- D3 (decided): BLE V2V uses advertising broadcast (each node advertises its events and scans the other's), no GATT connection. See ADR-0006.
- D4 (decided): OLED 0.96" 128x64 SSD1306 I2C (module GME12864); node A now, node B when the second unit is bought.
- D5 (REJECTED): no BLE-only fallback; Wi-Fi and BLE must run at the same time on the RW612, based on the SDK example `coex_wifi_edgefast`.
- ADR-0006 accepted; ADR-0001 marked partially superseded (connection/GATT part). `interfaces/ble-gatt.md` still describes GATT and must change before F5 BLE code.
- New phase wiring recorded (docs only): node A OLED 0.96" SSD1306 on FC2 I2C (J2-18 GPIO_16 SDA, J2-20 GPIO_17 SCL, bus shared with P3T1755 and MCU-Link, address TBD); TPS pot now drives the speed simulation; node B PROPOSED pins (pending bench check): ultrasonic TRIG GPIO18 / ECHO GPIO19 (divider), DHT11 GPIO4, TPS pot GPIO34 (100 kΩ, top ~30 mV may clip, ASSUMPTION), OLED GPIO21/22 (2nd unit not yet bought); `pinout.md`, `bom.md` and both connection diagrams updated.

## 2026-11-25

- F1 closed: pit mode tested on the Pi 5. `pi-mode pit` + `confirm` (V2V-PIT AP, channel 6, broker
  10.42.0.1:1883), confirmed mode `pit`; after `sudo reboot` the AP and the broker came back by themselves
  (broker reachable ~70 s after the command, Pi kernel up ~13 s after it) and both nodes reconnected without
  being touched. Laptop: Wi-Fi on V2V-PIT, internet through the Ethernet cable (interface metric Ethernet 10,
  Wi-Fi 500; reverted with `-AutomaticMetric Enabled`) instead of the iPhone USB tether, which was not used.
- Both nodes reflashed for V2V-PIT / 10.42.0.1 (ESP32 TX power kept at 8.5 dBm, RW612 unchanged). Clean 3-min
  capture on the Pi broker (serial ports closed): esp32-b 925 msgs, rw612-a 925 msgs, both 4.97 msg/s, 0 `seq`
  gaps, 0 `offline`, no reconnects. RW612 own counters after 12 min incl. the reboot test: `pub_err` 3 of
  2455, one Wi-Fi drop and one MQTT reconnect (the Pi reboot), RSSI -42 dBm, `heap_min` 8128. Hotspot run was
  ~4.5 msg/s, ~91 %, `pub_err` ~31 %; Familia_CM run 5.0 msg/s, 100 %; pit matches the home result.
  The ESP32 check is only 3 min at 8.5 dBm (the 10-min run in pit and the range at distance are still open).
- Pi Wi-Fi country: `raspi-config` stored value is MX; `iw reg get` shows the global domain `US` and the
  brcmfmac phy as unset (`99`). Not changed (changing it while connected over `wlan0` can drop SSH); the AP
  works on channel 6 either way.
- Tooling notes: `mosquitto_sub -F` does not support `%U` on Windows (use `%I`); `pi-mode` lives in
  `/usr/local/sbin` (not in a non-root PATH; `status` works without sudo by full path).

## 2026-11-23

- F1 started. D1: MP2 = both nodes (rw612-a, esp32-b) publish directly over Wi-Fi/MQTT; BLE V2V moves to F5.
  D2: gateway = Raspberry Pi 5 + Mosquitto with user/password; home/pit network modes (pit = AP
  "V2V-PIT", broker 10.42.0.1:1883). ADR-0003 rewritten and Accepted. F0 closed.
- End-of-day state (MP2 sprint). F1 done except the real-node dashboard screenshot. F3 done: `rw612-a`
  runs FreeRTOS + lwIP (DEC-012, base `wifi_mqtt`), 3082/3082 msgs in 10 min on home Wi-Fi
  Familia_CM, unstable on the iPhone hotspot. F2 in progress: `esp32-b` publishes but drops on home
  Wi-Fi (~34 % delivered in a clean 10-min test, TCP stalls errno 119, 20 reconnects); cause is
  ESP32-side since the RW612 is perfect on the same network/broker. ESP32 passive buzzer on GPIO33
  (OPEN-013 for node B), brake calibration 170-3010 mV (fault 80/3090). Pi on Familia_CM
  192.168.0.239 (DHCP); pit mode prepared, untested. Next steps in ARQUITECTURA §9.
- DEC-013..015 approved. DEC-013: command contract frozen (closes OPEN-010): `v2v/{node_id}/cmd` and
  `v2v/all/cmd` (`all` reserved), QoS 1, not retained; `alert` and `clear` payloads in
  `interfaces/payload.schema.json` (`$defs/cmd`). DEC-014: the dashboard relays `hard_brake` to the other
  nodes when its toggle is on (remote actuation, not the safety path). DEC-015: MP2 dashboard is Python
  (`dashboard/python/`), Node-RED stays for NXP. Simulator logs/validates cmd; node firmware for cmd pending.
- Contract v0.2: telemetry requires only `node_id`, `ts_ms`, `seq`; added `brake_pct`, `tps_pct`,
  `sensor_ok`; `temp_c` nullable. Simulator publishes two nodes with LWT; broker/credentials from
  args or env vars.

## 2026-11-11

- F0: switched to phase-based workflow. `docs/ARQUITECTURA.md` (Spanish) is now the single
  source of truth (objective, components, decisions, phase table F0–F5). Vision,
  requirements, architecture, `STATUS.md` and `process/workflow.md` archived with `git mv`
  under `docs/archive/layers/` (frozen; REQ/DEC/OPEN/CONFLICT/HIL IDs still valid).
  `CLAUDE.md` updated to the phase workflow.
- ADR-0002, ADR-0004 and ADR-0005 moved to Accepted (already implemented and in use).
  ADR-0003 stays Proposed; it is rewritten in F1 (gateway moves to the Raspberry Pi 5).
- F0 verification: unit tests 47/47 pass (MCUXpresso `make.exe` + `python-zig cc`, see
  `tests/README.md`); integration 6/6 pass including the broker round trip; ESP32 sketch
  compiles (local core 3.3.8); RW612 not built headless (IDE only); CI runs not checked.
- Risks for later phases (no action now):
  - The MCUXpresso project for the RW612 (`firmware/rw612-node/V2V_IOT/`) is git-ignored
    and exists only on Joshua's laptop; how to version it without SDK files is decided in F3.
  - The native Mosquitto on the laptop uses port 1883 (conflicts with
    `gateway/docker-compose.yml`); irrelevant once the Pi is the gateway.

## 2026-11-10

- HANDOFF-006: bench capture `capture3` (FW `ec329fe`, FIR on, CSV on) stored as evidence in
  `docs/04-testing/evidence/pds-2026-11-10/`; HIL-19 passed. DEC-010 confirmed on the bench:
  576 / 600 intervals exactly 50 ms, 12 pairs of 74 / 26 ms (one per DHT11 read), 20.000 Hz,
  fs/2 image gone. DEC-009 parameters (fs 20 Hz, N 9, fc 2 Hz, Hamming) validated, no longer
  ASSUMPTION: useful brake content < ~1.5 Hz; 20–30 dB attenuation above ~3.5 Hz, below −80 dB
  above 5.5 Hz; 2.5 Hz tapping attenuated only ~5 dB (transition band of 9 taps). Trade-off:
  21 taps (500 ms group delay) would be more selective, but low delay on HARD_BRAKE is
  prioritised over selectivity. `APP_LOG_DSP_CSV` back to 0 (normal debug log).
- Bench: the 100 % → 0 % spikes in the first DSP capture were a loose contact (wires and pot
  now fixed in place). No code issue.
- Bench capture 2 (`tools/dsp/out/capture2.csv`, not committed): the brake sample interval
  alternated 62 / 38 ms (mean 50.0 ms). Cause: the blocking HC-SR04 read ran before the pot slot
  and `t_sensor = now` carried its delay forward. The periodic non-uniform sampling put a
  spurious image near fs/2 (≈ 9.6 Hz) in the raw FFT.
- HANDOFF-005 applied:
  - DEC-010: pot slot runs before the HC-SR04 and keeps a fixed 50 ms grid
    (`t_sensor += period`, resync if more than one period late). Host model of the loop: the
    old order reproduces the bench 62 / 38 ms exactly (12 ms echo); with DEC-010 the interval
    is 50 ms outside DHT11 reads (std 0.0–1.0 ms for echo blocks of 5–30 ms; ≈ 5.1 ms with ECHO in
    fault, 35 ms block, because the HC-SR04 phase moves after each DHT11 read), 74 / 26 ms around
    each DHT11 read. With `APP_ENABLE_BRAKE_FIR 0` the only change from the previous firmware is
    DEC-010 plus the brake calibration.
  - DEC-011: divider values as wired (ECHO 2 kΩ / 2.7 kΩ ≈ 2.9 V; brake 5.1 kΩ / 2 kΩ pot /
    220 Ω, 0.10–1.00 V; TPS 2.7 kΩ / 1 kΩ pot / 220 Ω, 0.19–1.03 V; calculated). Brake pot
    calibrated on the bench: raw 2850 / 29320.
  - CONFLICT-003 resolved, option A: filtered brake keeps feeding `alert_evaluate()`;
    HIL-18 uses fast presses to ≥ 90 %; thresholds stay ASSUMPTION (OPEN-005).
    On the bench Joshua reports that HARD_BRAKE does trigger on fast presses with the filter
    on (informal check, not HIL-18 evidence).

## 2026-11-09

- HANDOFF-004 (PDS brake-pressure FIR on top of MP1) applied:
  - REQ-F-015 (FIR as discrete convolution in `firmware/common/`) and REQ-F-016 (UART export
    + host FFT) added.
  - DEC-009: `APP_ENABLE_BRAKE_FIR` (default 1) feeds the filtered brake to `alert_evaluate()`;
    0 = MP1 unchanged (preprocessed translation unit identical to the MP1 commit).
    fs = 20 Hz, N = 9, fc = 2 Hz, Hamming — ASSUMPTION, to validate with a raw capture.
    Group delay 200 ms, logged at boot.
  - `fir_filter.c` + `test_fir_filter.c` (golden test vs `numpy.convolve`); coefficients and
    reference generated by `tools/dsp/design_fir.py`; `tools/dsp/analyze_capture.py` for the
    spectra; `APP_LOG_DSP_CSV` for a clean `dsp,` capture.
  - New: OPEN-016 (faster, timer-triggered ADC sampling). CONFLICT-003 reported: with the
    filter on, fast presses peaking at 75–80 % may no longer meet the HARD_BRAKE rate rule
    (host simulation); HIL-18/HIL-20 will measure it.

## 2026-10-14

- HANDOFF-002 + HANDOFF-003 (MP1 pin map and review fixes) applied:
  - DEC-005 MP1 pin map (D3–D9, Pmod J7-3) in `board_pins.h` and `hardware/pinout.md`;
    OPEN-003 resolved for MP1.
  - DEC-006 HC-SR04 every 100 ms, DHT11 every 2500 ms (datasheet limits enforced at build time).
  - DEC-007 timebase on CTIMER1; CTIMER0 kept for the passive-buzzer PWM on GPIO_0.
  - DEC-008 HC-SR04 out of range = valid 500 cm reading, no echo start = fault;
    `sensor_fault` from the `sensor_ok` bits only.
  - New: OPEN-014 (ADC channel of A0, boot scan), OPEN-015 (5 V tolerance, ECHO divider).
  - Log line gains `brake_raw=` to calibrate `APP_POT_BRAKE_RAW_MIN/MAX` on the bench.

- HANDOFF-001 (MP1 perception node) applied. Approved in chat today:
  - CONFLICT-001 resolved: V2V = BLE; ADR-0001 → Accepted; Thread/802.15.4 stays M4.
  - CONFLICT-002 resolved: MP1 = local part of M3; V2V moves to MP2.
  - REQ-F-014 added (local decide + actuate, no network); REQ-F-009 note: IMU replaced by
    the brake-pressure potentiometer for MP1.
  - DEC-001 `hello_world` base, bare-metal superloop (FreeRTOS deferred to MP2).
  - DEC-002 MP1 scope: HC-SR04, DHT11, 2 potentiometers (brake, TPS), LEDs, buzzer, UART log.
  - DEC-003 arbitration: highest severity, tie-break HARD_BRAKE > OBSTACLE > OVERTEMP.
  - DEC-004 actuator patterns; closes OPEN-006 for MP1.
- New open items: OPEN-012 (`brake_pct`/`tps_pct` in the JSON schema before MP2),
  OPEN-013 (buzzer active vs passive, bench test). OPEN-005 stays open; bench defaults
  in `alert_config_default()`.
- Code: stateful `alert_evaluate()` + `alert_pattern` in `firmware/common` with unit tests;
  RW612 layers `app/services/drivers/board` for MP1; pins pending HANDOFF-002.

## 2026-09-30

- Repository scaffold created (structure, contracts, CI, docs). No firmware logic yet.
- ADR-0001..0005 accepted: BLE for V2V, ESP32/Arduino as node B, local
  Mosquitto, contracts-first monorepo, layered firmware.
- Protocol v0.1: 16-byte `v2v_packet_t`, GATT service UUID base `2b7b0001-fbc4-4f74-84ba-26504f32ca72`.
- Locally installed MCUXpresso SDK for FRDM-RW612 reports version 26.06.00 in its
  manifest; team-wide SDK version → OPEN-001.
- To validate: BLE/802.15.4 simultaneity on the RW612 → OPEN-011 (ASSUMPTION).
- Pending, tracked in [`STATUS.md`](archive/layers/STATUS.md): pin assignment → OPEN-003;
  sensor/actuator and ESP32 dev-kit models → OPEN-004; alert thresholds → OPEN-005;
  time base → OPEN-007.
- Workflow adopted: chat = architect, Claude Code = implementer, rw612-tutor = technical
  advisor; L0–L3 and ADR-0001..0005 moved back to Proposed pending team review.
