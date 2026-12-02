# esp32-node — secondary node (ESP32 classic, Arduino)

Test/support node for V2V. See [ADR-0002](../../docs/adr/0002-esp32-arduino-as-secondary-node.md).

**Phase F2 (Wi-Fi + MQTT, no BLE):** node `esp32-b` joins the Pi access point `V2V-PIT` and
publishes to Mosquitto: `v2v/esp32-b/telemetry` (QoS 0, 5 Hz target), `/alert` (QoS 1),
`/status` (QoS 1, retained `online`, LWT `offline`) and the per-variable topic
`v2v/esp32-b/sensor/brake_pct` (QoS 0, 2 Hz, plain text). Contract: `interfaces/mqtt-topics.md`.

## Layout

```
esp32-node/
└── esp32-node/            <- Arduino sketch folder (name must match the .ino)
    ├── esp32-node.ino
    ├── config.example.h   <- template, committed
    ├── config.h           <- your copy, git-ignored (Wi-Fi/MQTT secrets)
    ├── node_net.{h,cpp}   <- Wi-Fi + MQTT (esp-mqtt), LWT, reconnect with backoff
    ├── node_io.{h,cpp}    <- brake pot, BOOT button, LEDs, buzzer
    └── src/               <- AUTO-GENERATED copies, never edit:
        ├── v2v_protocol.h          (from interfaces/c/)
        └── alert_logic.{h,c}, alert_pattern.{h,c}   (from firmware/common/)
```

**Serial port:** this board (node B) enumerates as **COM5** (CH340) on the team laptop (2026-11-23); the RW612 J-Link is COM4.

## Hardware (pins in `config.example.h`, citations in `hardware/pinout.md`)

| Function | GPIO |
|---|---|
| Brake pot wiper (ADC1_CH4) | 32 |
| LED green / yellow / red | 25 / 26 / 27 (220 Ω each to GND) |
| Buzzer (**passive**) through NPN 2N2222A | 33 → 1 kΩ → base; buzzer VIN→collector; emitter GND; flyback diode across the buzzer, cathode to +5 V |
| Manual alert | 0 (on-board BOOT button) |
| HC-SR04 (Steren ARD-350) TRIG / ECHO | 18 / 19 (ECHO through 2 kΩ series, 2.7 kΩ to GND; sensor at 5 V from VIN) |
| DHT11 (Steren ARD-360) DATA | 4 (digital only) |
| TPS pot wiper (ADC1_CH6, input-only) | 34 (3.3 V → 5.6 kΩ → 10 kΩ pot → 2.7 kΩ → GND, 0.49–2.29 V calc.) |
| I2C SDA / SCL (LCD backpack) | 21 / 22 |

Brake pot: 3.3 V → 5.6 kΩ → 50 kΩ pot → 2.7 kΩ → GND, wiper to GPIO32, no capacitor (100 nF
wiper→GND optional, not fitted); calculated wiper range 0.15–2.98 V, measured 169–3019 mV on the bench (2026-11-23). The series resistors make a shorted/open wiper detectable.
Do not hold BOOT while pressing EN/reset (it enters download mode).

Buzzer: the node B buzzer is **passive** (it only clicks with DC), so GPIO33 (DevKitC J2 pin 8, next to GPIO32 = pot wiper, keep their wires apart) is driven with LEDC PWM at
`BUZZER_TONE_HZ` (2500 Hz, 50 % duty), on only while the alert pattern or the BOOT confirmation says
"buzzer on". This resolves OPEN-013 for node B. `BUZZER_PASSIVE 0` in `config.h` switches back to plain
on/off for an active buzzer (e.g. TMB12A05).

Bench finding (2026-11-23): GPIO23 stayed silent, GPIO33 works with the same firmware, so the GPIO23
problem was the breadboard wiring/pin location, not the code. Measured on the bench: the digital
HIGH/LOW test clicks and the 2.5 kHz tone is loud on GPIO33. The buzzer stays on GPIO33.

Buzzer self-test (temporary bench aid, **off by default**): set `BUZZER_SELFTEST` in `config.h`
to run it at boot, blocking on purpose: `1` sweep 1–5 kHz in 500 Hz steps then 3 s at 2.5 kHz,
`2` continuous tone until reset (for a scope), `3` digital HIGH 2 s / LOW 2 s until reset
(LEDC detached). Modes 2 and 3 never return; reset or reflash to leave them. Keep it at `0` otherwise.

Brake calibration (`BRAKE_MV_MIN/MAX` = 170 / 3010 mV, fault window 80–3090 mV) was measured on the
bench on 2026-11-23 and is no longer an ASSUMPTION.

## Sensors (F5, all pins PROPOSED until the bench check)

- **HC-SR04**: a CHANGE interrupt on ECHO times the pulse; `loop()` only fires the 10 µs TRIG every
  `US_PERIOD_MS` (100 ms) and classifies the result later, so it never waits for the echo. Same rule as node A
  (DEC-008): ECHO already high before TRIG, or no rising edge within 5 ms = sensor fault (`distance_cm` null,
  `sensor_ok` bit 0 clear); ECHO still high 30 ms after rising = **out of range, valid, 500 cm, bit 0 set** (no
  obstacle, not a fault); otherwise width / 58 cm. The status line shows the class (`ok`, `range`, `norise`, `busy`).
- **DHT11**: own task, one read every `DHT_PERIOD_MS` (2.5 s, datasheet > 2 s). Library: Adafruit
  "DHT sensor library" (maintained; it disables interrupts only for the ~4 ms bit-banged part).
  A read that overlaps an ultrasonic measurement discards that measurement (`io_us_disturb()`).
- **TPS**: ADC1 GPIO34, scaled like the brake with `TPS_MV_MIN/MAX` = 545/2265 mV and a fault window
  `TPS_MV_FAULT_LO/HI` = 300/2500 mV (measured on the bench 2026-12-02: 525–2287 mV, matches the calculated 0.49–2.29 V).
- Distance and temperature feed `alert_evaluate()`, so `obstacle` and `overtemp` alerts work like on node A
  and every new alert (type or severity change) is published.

## Speed and topics (F5, decisions D1, D2)

`speed_model_step()` (firmware/common, synced into `src/`) runs every brake sample (20 Hz) with TPS and
brake; an invalid input counts as 0 %. The JSON `telemetry` gains `tps_pct`, `temp_c`, `distance_cm`
(`null` when invalid), `speed_kmh` and `odo_m`. Five per-variable topics `v2v/esp32-b/sensor/{brake_pct,
tps_pct,speed_kmh,temp_c,distance_cm}` go out at 2 Hz each, one per 100 ms slot, round-robin
(`speed_kmh` is never `null`). Model parameters are (target, to validate).

## LCD (F5, decision D4)

Node B uses the same display as node A: Radox 870-408 16x2 (HD44780) with a PCF8574T I2C backpack on
GPIO21 (SDA) / GPIO22 (SCL), 100 kHz. Backpack VCC = 3.3 V so SDA/SCL stay at 3.3 V; the LCD's own pin 2 (VDD)
is cut from the backpack VCC and fed 5 V from VIN (hand modification, **pending bench check**).

- Library: **hd44780** (Bill Perry), class `hd44780_I2Cexp`: maintained, detects the PCF8574 pin mapping
  of unknown backpacks by itself, plain `Wire` calls, reports a missing display from `begin()`.
- The address is not assumed: at boot the task scans 0x20-0x27 and 0x38-0x3F, logs every answer
  (`[lcd] i2c device at 0x..`) and uses the first one (0x27 expected, ASSUMPTION). No answer: the task ends and
  the node keeps running.
- Text: the same two lines as node A through `lcd_text` (synced into `src/` by `tools/sync_protocol.py`);
  only the changed character runs are rewritten. Own task at `LCD_PERIOD_MS` (250 ms = 4 Hz), so `loop()`
  and the MQTT path never wait for I2C. An I2C error re-initialises the display after 2 s.
- `LCD_ENABLE 0` in `config.h` removes the LCD code and the library dependency.

## Behaviour

- Brake % from the pot, 20 Hz, fed to `alert_evaluate()` (firmware/common): ≥ 70 % and ≥ 150 %/s
  raises `hard_brake` (critical, latched 2 s). Thresholds are bench defaults (ASSUMPTION, OPEN-005).
- BOOT press → `manual` / `info` alert, plus a node-local confirmation (yellow blink ~300 ms and a
  short beep, ASSUMPTION), not part of DEC-004.
- LEDs/buzzer follow `alert_pattern_for()` (DEC-004). Brake reading out of range → `sensor_ok` 0 and
  the red/yellow fault pattern.
- `sensor_ok` is the bitmask of `alert_logic.h`: `ALERT_SENSOR_BRAKE` (4) when the brake is valid, else 0.
- Telemetry `{"node_id","ts_ms","seq","brake_pct","sensor_ok"}`; alert `{"node_id","ts_ms","seq","alert_type","severity"}`
  (alert `seq` is uint16). MQTT is informative: with the link down, messages are dropped and logged, not queued.
- Per-variable topic `v2v/esp32-b/sensor/brake_pct` (MP2: one topic per sensor variable): plain decimal text
  with one decimal (`42.5`), `null` when the brake reading is invalid; QoS 0, not retained, every
  `SENSOR_PERIOD_MS` (500 ms = 2 Hz, offset 100 ms from the telemetry tick). It goes through the same queue and
  publish task as telemetry (`tlm_item_t.sensor`), so `loop()` never waits. The watchdog and the `pubok`/`pubfail`
  counters still count telemetry only; the `[st]` line adds `sensok`. Bench (2026-11-25, V2V-PIT, 178 s):
  356 sensor messages (2.0 Hz), 890 telemetry (5.0 Hz), 0 `seq` gaps, 0 `offline`, no retained sensor
  message, `alert`/`clear` commands still applied.
- Serial 115200: `[wifi]`, `[mqtt]`, `[btn]`, `[alert]` events and a 1 Hz `[st]` line.

## Remote commands (DEC-013)

The node subscribes (QoS 1, again on every MQTT (re)connect) to `v2v/esp32-b/cmd` and `v2v/all/cmd`.
Commands are not retained. A command only drives the LEDs/buzzer: it never publishes an alert (no loops).

```json
{"cmd":"alert","seq":1,"origin":"dashboard","alert_type":"manual|hard_brake|obstacle|overtemp",
 "severity":"info|warning|critical","duration_ms":3000,"source_node":"rw612-a"}
{"cmd":"clear","seq":2,"origin":"dashboard"}
```

- **Validation** (`node_net.cpp`, cJSON from the core): `cmd` is `alert` or `clear`; `seq` is an integer
  0..4294967295; `origin` and `source_node` (optional, `alert` only) match the node_id pattern
  `^[a-z0-9-]{1,32}$`; `duration_ms` is optional (default 3000) and must be an integer 100..10000. Anything
  else (invalid JSON, unknown `cmd`, a field out of range, a message over 255 bytes or fragmented) is ignored
  and logged, and the whole command is dropped.
- **Dedupe:** the last 8 `(origin, seq)` pairs are remembered, so the same command arriving on both
  topics, or re-sent, is applied once.
- **Actuation** (`node_io.cpp`): `io_effective_alert()` returns the remote alert while it is active and
  strictly more severe than the local alert (or the local one is NONE), so a local alert of equal or higher
  severity wins. The result goes through the same `alert_pattern_for()` as local alerts (DEC-004). `clear`
  ends it early; otherwise it expires after `duration_ms`. `info` has no pattern in DEC-004, so the LEDs
  stay green.
- **Threads:** parsing runs in the esp-mqtt task and hands the command to `loop()` through a 4-deep queue.
  The telemetry task, its queue and the watchdog are not touched.
- **Serial log**, one `[cmd]` line per event: `subscribe`, `subscribed`, `rx <topic> <payload>`, then
  `queued` / `ignored: <reason>`, `applied ...`, `remote alert expired`. The 1 Hz `[st]` line has `remote=0|1`.

Bench (2026-11-23, Pi 192.168.0.239, 8.5 dBm): warning, critical, clear, broadcast on `v2v/all/cmd`, duplicate
seq, invalid JSON, unknown `cmd`, `duration_ms` 20000 and an uppercase `origin` all behaved as above. 5 min
with a command every 30 s: 1530 telemetry messages on the broker, 0 `seq` gaps, 300 per full minute (5 Hz),
0 `offline`, no `[wd]` restart, no alert published by the node.

Test with `mosquitto_pub -q 1 -t v2v/esp32-b/cmd -f msg.json`. On Windows PowerShell 5.1 pass the JSON
with `-f <file>`: passing it with `-m` strips the double quotes before `mosquitto_pub` sees them.

## MQTT library

**ESP-IDF `esp-mqtt` (`mqtt_client.h`), bundled with the Arduino core — no library to install.**
Pinned by the core: **esp32 by Espressif Systems 3.3.8** (`esp32:esp32`). Why not PubSubClient:
it cannot publish at QoS 1, which `alert` and `status` require. esp-mqtt gives QoS 1, retained LWT,
user/password, and runs its own task, so `esp_mqtt_client_enqueue()` never blocks `loop()`.
Reconnect: auto-reconnect is disabled and `net_loop()` retries with backoff 1 s → 30 s (doubling);
keepalive 10 s (LWT after ~15 s is an ASSUMPTION from MQTT 3.1.1, to validate).
Measured on the bench (2026-11-23, Pi on the home router): LWT `offline` arrives 16.0 s after the
last telemetry when the USB is unplugged; after `systemctl restart mosquitto` the node reconnects
about 1 s after it notices the drop (twice in a row, telemetry back at 5 Hz with no `seq` gaps).
Design notes: telemetry (QoS 0) is sent by a small task with `esp_mqtt_client_publish()`;
`esp_mqtt_client_enqueue()` for QoS 0 only delivered ~1 msg/s and was dropped. `network.timeout_ms` is
left at the default (a 3 s timeout made the node flap: an MQTT connect takes ~3 s here), Wi-Fi modem
sleep is off, and a watchdog restarts the node on a real stall (see "Wi-Fi stability findings").

### Wi-Fi stability findings (2026-11-23, home network Familia_CM)

Problem: with the default 20 dBm TX power the node lost most of its telemetry on the home Wi-Fi
(10 min clean test, serial closed: 34 % delivered, ~20 reconnects) while the RW612 on the same
network and broker delivered 100 %. Symptoms: `mqtt_client: No PING_RESP, disconnected`, `Writing
didn't complete ... errno=119` / `errno=113`, `esp_mqtt_client_publish()` blocking for 6-10 s, gaps of
5-38 s (they match lwIP's 3/6/12/24 s TCP retransmit backoff, fixed by the precompiled core).
The Wi-Fi association itself stayed up (ICMP kept answering during the stalls).

What was measured (broker-side counts from a timestamped `mosquitto_sub`, rw612-a as control):

| Test | Change | esp32-b delivered | offline events |
|---|---|---|---|
| 5 min, serial open | baseline (boot scan + diagnostics only) | 92.0 % | 3 |
| 5 min, serial open | HT20 | 97.4 % | 1 |
| 10 min, closed | HT20 | 64.4 % | 16 |
| 10 min, closed | HT20 + 802.11b/g only | 27.6 % (2 watchdog reboots) | 16 |
| 5 min, serial open | baseline | 96.6 % | 2 |
| 10 min, closed | baseline | 75.8 % | 11 |
| 6 min, closed | baseline, status line once per 60 s | 61.9 % | 8 |
| 6 min, closed | **TX power 8.5 dBm** | **100 %** | **0** |
| 10 min, closed | **TX power 8.5 dBm + new watchdog (final firmware)** | **100 % (3050/3050)** | **0** |

- **BSSID (rejected):** Familia_CM has two 2.4 GHz BSSIDs on channel 10 (`04:95:E6:DF:3A:51` at -45 dBm and
  `...3A:81` at -72 dBm in the boot scan). The node joined `...3A:51` every time and never changed; connected RSSI
  averaged -36 dBm (min -69 in one sample). Pinning would change nothing, so **no `WIFI_BSSID` option exists**;
  the boot scan only logs the BSSIDs. (If pinning is ever added it must apply only when the scanned SSID equals
  `WIFI_SSID` and the BSSID is found, so it cannot break the `V2V-PIT` access point.)
- **HT20 and 802.11b/g only (rejected):** no consistent improvement (`WIFI_FORCE_HT20`, `WIFI_FORCE_11BG`,
  both left at 0).
- **Serial / status line (rejected as a cause):** serial-open runs looked better than closed runs, but a build that
  prints the status line once per minute was equally bad when closed.
- **TX power (fix):** `WIFI_TX_POWER_DBM_X4 34` (8.5 dBm) made all the stalls disappear: 2 clean runs
  (6 and 10 min) against 6 bad ones at the default power. **The mechanism is not proven.** Candidates: current peaks of
  the 20 dBm transmitter on the laptop's bus power, or the strong signal overloading the mesh node (RSSI is -31 to -36 dBm,
  the board sits next to it). To tell them apart, repeat the 20 dBm test powered from a wall USB charger. Open point:
  8.5 dBm reduces range, so re-check it in pit mode (V2V-PIT) and at the real distance. Remove the define to go back to the default.
- Not changed (no evidence they were needed): `network.timeout_ms` (default 10 s; 3 s flapped before), keepalive (10 s,
  same as the RW612), publish path. lwIP timers and buffers are fixed by the precompiled core.

Watchdog (final): the node restarts itself, independent of the MQTT state, when (a) the telemetry queue is full and
the publish task made no progress for 20 s, or (b) Wi-Fi is up but no telemetry was accepted by the client for 60 s.
The reason is printed (`[wd] restarting node: ...`) and stored in NVS; the serial `[boot]` and `[st]` lines show
`boots`, `rst` (this boot), `prev` (previous boot) and `wd` (last watchdog reason, with the boot number).
Note: with the broker down for more than 60 s while Wi-Fi is up, rule (b) reboots the node every ~60 s (seq restarts).

Diagnostics in the 1 Hz `[st]` line: `bssid`, `ch`, `rssi`, `pubmax` (longest publish in the last second), `pubok`/`pubfail`,
`errno=<type>/<errno>` of the last MQTT transport error. The boot log lists every BSSID of the SSID (`[wifi] scan:`).

Test method: one timestamped `mosquitto_sub` for both nodes, serial port closed, counted per minute on the broker
side; the boot counter and reset reason are read once at the end (open the port without toggling DTR/RTS or it resets the board).

## Why a copied header

Arduino IDE only compiles files **inside the sketch folder** (including `src/`).
`#include "../../../interfaces/c/v2v_protocol.h"` fails. So:

- `interfaces/c/` is the source of truth.
- `tools/sync_protocol.py` copies the header into `src/` with an
  `AUTO-GENERATED COPY` banner.
- CI regenerates the copy and fails if the committed one is stale.

**Never edit `src/v2v_protocol.h` by hand.**

## V2V over BLE advertising (`BLE_ENABLE`, off by default)

`node_ble.{h,cpp}` broadcasts a burst when a **local** alert starts or ends and scans for the other node's packets
(`interfaces/ble-adv.md`, ADR-0006). A received alert goes through `io_remote_alert()` / `io_remote_clear()`, the same calls
as an MQTT `cmd`, and is never re-broadcast. Library: the built-in Arduino `BLE` (Bluedroid) of core 3.3.8.

- `config.h`: `#define BLE_ENABLE 1`. With 0 (the default in `config.example.h`) no BLE code is built and the image is unchanged.
- **Partition scheme is required:** BLE adds about 730 KB of flash (measured 2026-12-01: 1,055,879 B without BLE, 1,784,826 B with BLE and
  the committed sketch), which does not fit the default 1.25 MB app partition (build error `text section exceeds available space in board`).
  Arduino IDE: *Tools -> Partition Scheme -> Huge APP (3MB No OTA/1MB SPIFFS)*. Arduino CLI: add `--board-options PartitionScheme=huge_app`.
  The NVS partition keeps the same offset and size, so the stored boot counter survives. A `partitions.csv` in the sketch folder does **not**
  lift the size limit check (it is taken from the menu), so none is committed.
- **Full build with the real libraries** (DHT sensor library 1.4.7, Adafruit Unified Sensor 1.1.15, hd44780 1.3.2, `LCD_ENABLE 1`,
  `PartitionScheme=huge_app`, 2026-12-01): `BLE_ENABLE 0` = 1,118,095 B flash (35 % of 3 MB), 50,132 B static RAM (15 %);
  `BLE_ENABLE 1` = **1,859,354 B flash (59 %)**, **66,160 B static RAM (20 %)**; BLE adds 741,259 B flash and 16,028 B static RAM.
  The libraries are in the user sketchbook (`Documents/Arduino/libraries` under OneDrive, see `arduino-cli lib list`).
  Free heap at run time is measured on the bench (`[ble] ready ... heap= min=` line).
- Flash size of node B read with `esptool flash-id` on 2026-12-01: **4 MB** (ESP32-D0WD-V3 rev v3.1, manufacturer 0x68, device 0x4016), so `huge_app` fits.
- Serial: `[ble] controller BLE-only ...` and `[ble] ready ...` at start, `[ble] tx ...`, `[ble] rx alert ... (BLE, no broker)`;
  the `[st]` line adds `ble= tx= rx= dup= bad= self= unk= qdrop= heap= hmin=`; telemetry gains `ble_rx` and `ble_tx` (contract v0.5).
- **Heap fix (bench 2026-12-02):** `BLEDevice::init()` starts the controller through `btStart()`, which in core 3.3.8 uses BTDM mode
  (`cores/esp32/esp32-hal-bt.c:32-33`) and keeps the classic-BT controller memory. With Wi-Fi + MQTT + LCD that left 24.8 KB free
  after BLE init and the first run aborted after 24 s in `BLEScan::handleGAPEvent` (`operator new` -> `bad_alloc`,
  `BLEScan.cpp:380`, decoded with `xtensa-esp32-elf-addr2line`). `node_ble.cpp` now calls
  `esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT)` and `btStartMode(BT_MODE_BLE)` before `BLEDevice::init()`:
  45.6 KB free after BLE init; with Wi-Fi + MQTT + scan the heap stays at ~32.7 KB, minimum 28.8 KB, flat over 15 min, telemetry
  5 msg/s with `pubfail=0`.
- **Advertising data** (contract v0.3): the 20-byte manufacturer element, then the Complete Local Name `V2V-B` (27 of 31 bytes).
  Seen in nRF Connect (iPhone) on 2026-12-02: name `V2V-B`, *Connectable: No*, manufacturer data `<FFFF> 02 01 00 01 02 00 ...`
  after each BOOT press, events ~66-70 ms apart.
- BOOT (`manual`) is a one-shot event: it sends an alert burst and no clear (the receiver lets it expire after 3 s).
- LCD line 2 shows `BLE HBRAKE CRIT` (or `MQT ...` for a dashboard command) while a remote alert is active (`lcd_text`, shared with node A).

## Build

Libraries (Library Manager, or `arduino-cli lib install`): **DHT sensor library** 1.4.7 and
**Adafruit Unified Sensor** 1.1.15 (Adafruit), **hd44780** 1.3.2 (Bill Perry, only with `LCD_ENABLE 1`).
CI installs the same versions.

1. Arduino IDE → Boards Manager → install **esp32 by Espressif Systems**.
   Version 3.3.8. Board: *ESP32 Dev Module* (`esp32:esp32:esp32`). Exact dev-kit model: TBD (`hardware/bom.md`).
2. (With `BLE_ENABLE 1`: select the *Huge APP* partition scheme, see above.) From the repo root (PowerShell):

   ```powershell
   python tools/sync_protocol.py
   Copy-Item firmware/esp32-node/esp32-node/config.example.h firmware/esp32-node/esp32-node/config.h
   ```

3. Edit `config.h` (Wi-Fi password, broker IP, MQTT user/password), open `esp32-node.ino`, Upload.
   Serial monitor at 115200.

With arduino-cli (same as CI):

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/esp32-node/esp32-node
```

Observe (replace user/password and host):

```powershell
mosquitto_sub -h <broker> -u <user> -P <pass> -t "v2v/esp32-b/#" -v
```
