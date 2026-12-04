# Pinout

MP1 rows are DECIDED by DEC-005 (2026-10-14), divider values as wired by DEC-011
(2026-11-10, voltages calculated, not measured); firmware copy in
`firmware/rw612-node/board/board_pins.h`. Other rows stay **TBD**.

Port/pin rule: GPIO_n → port 0 pin n (n < 32), port 1 pin n−32 (n ≥ 32)
[SDK: driver_examples/ctimer/capture/app.h "GPIO52: Port 1 Pin 20";
component_examples/memfault/pin_mux.c GPIO_55 = PIO1_23].

## Node A — FRDM-RW612

| Function | Signal | RW612 pin / GPIO | Header pin | Peripheral | Voltage | Source |
|---|---|---|---|---|---|---|
| Ultrasonic TRIG (HC-SR04) | output | GPIO_20 (port 0, pin 20) | D7, J1-16 | GPIO, `IO_MUX_GPIO20` | 3.3 V out (HC-SR04 at 5 V) | [UM12160 p.18-19, Fig. 13 / Table 14] |
| Ultrasonic ECHO (HC-SR04) | input | GPIO_50 (port 1, pin 18) | D8, J2-2 | GPIO, `IO_MUX_GPIO50` | 5 V → 2 kΩ / 2.7 kΩ divider ≈ 2.9 V (calc., DEC-011; input-high threshold OPEN-015) | [UM12160 p.19, Table 15] |
| Temperature (DHT11 DATA) | bidirectional | GPIO_52 (port 1, pin 20) | D9, J2-4 | GPIO, `IO_MUX_GPIO52` (drive low / release as input) | 3.3 V | [UM12160 p.20, Table 15]; [SDK: ctimer/capture/app.h] |
| Brake pot (pot #1) | analog | GPIO_42 | A0 (J4-2) | `GAU_GPADC0`, `kADC_CH0` (bench boot scan 2026-12-02, OPEN-014 closed), Vref 1.2 V; calibrated RAW_MIN 2850 / RAW_MAX 28000 (`app/app_config.h`) | 0.10–1.00 V calc. (3.3 V → 5.1 kΩ / 2 kΩ pot / 220 Ω, DEC-011); moved here from J7-3 on 2026-12-02 (Joshua) | [UM12160 Rev. 2.0 p.21, Table 17 pin 2 "GPIO[42] ARD_A0"] |
| TPS pot (pot #2, drives the speed simulation) | analog | GPIO_43 | A1 (J4-4) | `GAU_GPADC0`, `kADC_CH1`: inferred (GPIO_42+n = CHn), ASSUMPTION confirmed on the bench 2026-12-02 (boot scan: only ch1 followed this pot); calibrated RAW_MIN 5350 / RAW_MAX 26900 (`app/app_config.h`). GPIO_43 is also the SDK DAC output pin [SDK: dac/normal/example_board_readme.md:37]; the DAC is never enabled | 0.19–1.03 V calc. (3.3 V → 2.7 kΩ / 1 kΩ pot / 220 Ω, DEC-011) | [UM12160 Rev. 2.0 p.21, Table 17 pin 4 "GPIO[43] ARD_A1"] |
| (unused) | — | GPIO_46 | Pmod J7-3 | `kADC_CH4` [SDK: adc/software_trigger/app.h:16] | **Do not use: shorted to GND, suspected damage 2026-12-02** (continuity J7-3 to GND with the board unpowered and the wire removed; likely over-voltage during a wire swap, not proven) | measured on the bench |
| LCD SDA (16x2 character LCD Radox 870-408, HD44780-type, PCF8574T I2C backpack; replaces the OLED, Joshua 2026-12-01) | I2C data | GPIO_16 (port 0, pin 16) | D18/I2C_SDA, J2-18 | FC2 I2C, `IO_MUX_FC2_I2C_16_17`; address **TBD**: 0x27 ASSUMPTION, the firmware uses what the bus scan finds | 3.3 V (backpack VCC at 3.3 V, verified on the bench 2026-12-01) | [UM12160 p.20, Table 15]; [SDK: driver_examples/i2c/polling_b2b/master/pin_mux.c:63]; PCF8574 addresses 0x20-0x27 / PCF8574A 0x38-0x3F [PCF8574 data sheet Rev. 5, p.5 Fig 6, Table 4] |
| LCD SCL | I2C clock | GPIO_17 (port 0, pin 17) | D19/I2C_SCL, J2-20 | FC2 I2C, `IO_MUX_FC2_I2C_16_17`, 100 kHz | 3.3 V | [UM12160 p.20, Table 15] |
| LED green | output | GPIO_15 (port 0, pin 15) | D3, J1-8 | GPIO, `IO_MUX_GPIO15`, active high (330 Ω to GND) | 3.3 V | [UM12160 p.19, Table 14] |
| LED yellow | output | GPIO_18 (port 0, pin 18) | D4, J1-10 | GPIO, `IO_MUX_GPIO18`, active high | 3.3 V | [UM12160 p.19, Table 14] (shared with Pmod J7-2, unused) |
| LED red | output | GPIO_27 (port 0, pin 27) | D5, J1-12 | GPIO, `IO_MUX_GPIO27`, active high | 3.3 V | [UM12160 p.19, Table 14] |
| Buzzer | output | GPIO_0 (port 0, pin 0) | D6, J1-14 | Active: GPIO `IO_MUX_GPIO0`, high = on (NPN). Passive: `IO_MUX_CT0_MAT0_OUT`, CTIMER0 match 0. Also lights the on-board blue LED via SJ2. | 3.3 V to NPN base (buzzer at 5 V) | [UM12160 p.19, Table 14]; [SDK: ctimer/simple_pwm/pin_mux.c] |
| Shift light (optional, not used in MP1) | output | GPIO_12 green / GPIO_1 red (on-board RGB) | — | GPIO | 3.3 V | [UM12160 p.9, Table 5] |
| Debug console | UART | GPIO_24 | MCU-Link VCOM (J10) | FLEXCOMM3, 115200 8N1 | 3.3 V | [SDK: hello_world pin_mux.c `IO_MUX_FC3_USART_DATA`, board.h] |
| Timebase (internal) | — | — | — | CTIMER1, SFRO 16 MHz → 1 MHz (DEC-007) | — | [SDK: ctimer/simple_match/hardware_init.c; fsl_clock.h `kSFRO_to_CTIMER1`] |
| Test button (M1) | input | TBD (on-board user button?) | TBD | GPIO | 3.3 V | TBD |
| Haptic motor | output (via driver) | TBD | TBD | GPIO / PWM | TBD | TBD |
| Relay | output (via driver) | TBD | TBD | GPIO | TBD | TBD |
| IMU SDA / SCL | I2C | TBD | TBD | Flexcomm I2C (TBD) | 3.3 V | TBD |
| Latency probe (HIL-04) | output | TBD | TBD | GPIO | 3.3 V | TBD |

**Do not use in MP1:** GPIO_11 (D2, shared with SW2 via R220 [UM12160 p.8, Table 4]),
GPIO_8/9 (D0/D1, FC1), GPIO_6/7 (D10, D13) [UM12160 p.19-20].

LCD power (verified on the bench by Joshua 2026-12-01: characters visible, SDA/SCL idle at ~3.3 V): the PCF8574T
backpack has 4 pins (GND, VCC, SDA, SCL); backpack VCC from 3V3_OUT (J3), so the whole bus stays at 3.3 V. LCD pin 2
(VDD) is cut from the backpack VCC (hand modification) and fed 5 V from J3-10 by its own wire; GND common. Contrast
pot and backlight jumper are on the backpack. The FC2 I2C bus (GPIO_16 / GPIO_17) is shared with the on-board P3T1755 temperature sensor and the
MCU-Link USB-to-I2C bridge [UM12160 p.15 §2.5; p.20 Table 15]; the LCD address is TBD until a bus scan is
done. Backpack bit mapping (P0 RS, P1 R/W, P2 E, P3 backlight, P4-P7 D4-D7) is an ASSUMPTION in
`firmware/rw612-node/drivers/hd44780.h`.

**Power:** 5 V from J3-10 (HC-SR04, buzzer, LCD pin 2 VDD) [UM12160 p.10, Table 6, note 1]; 3.3 V from
3V3_OUT on J3 (DHT11, pots, LCD backpack VCC; pin 8 is an ASSUMPTION from the Fig. 13 order) [UM12160 p.18];
common GND.

## Node B — ESP32 (classic, ESP32-WROOM-32 DevKitC-style; exact dev-kit model TBD in `bom.md`)

Assigned in F2 (2026-11-23); mirrored in `firmware/esp32-node/esp32-node/config.example.h`.
Rules applied: ADC1 only (ADC2 pins cannot be used while Wi-Fi is on), no strapping pins as
outputs, no flash pins (GPIO6-11), no input-only pins as outputs.

| Function | Signal | GPIO | Voltage | Source |
|---|---|---|---|---|
| Brake pot wiper | analog | GPIO32 (ADC1_CH4) | 0.15-2.98 V calc. (3.3 V → 5.6 kΩ / 50 kΩ pot / 2.7 kΩ → GND, no capacitor (100 nF optional, not fitted); calculated 0.15–2.98 V; measured 169–3019 mV on 2026-11-23) | [ESP-IDF GPIO Summary table "GPIO32 / ADC1_CH4"]; [ESP-IDF GPIO Summary note "ADC2 pins cannot be used when Wi-Fi is used"] |
| LED green | output | GPIO25 | 3.3 V, active high, 220 Ω to GND | ordinary GPIO (not strapping, not flash, not input-only) [ESP32 Datasheet v5.3 §3 Table 3-1] |
| LED yellow | output | GPIO26 | 3.3 V, active high, 220 Ω to GND | same |
| LED red | output | GPIO27 | 3.3 V, active high, 220 Ω to GND | same |
| Buzzer (passive) | output | GPIO33 (J2 pin 8 of the DevKitC, between IO32 and IO25). GPIO23 was tried first and did not sound; the cause was the breadboard wiring/pin location, not the firmware (same code works on GPIO33), so the buzzer stays on GPIO33 | LEDC PWM ~2.5 kHz, 50 % duty (`BUZZER_PASSIVE 1`) to NPN base through 1 kΩ (2N2222A); buzzer between VIN (5 V) and collector, emitter GND; flyback diode across the buzzer, cathode to +5 V | [ESP-IDF GPIO Summary table "GPIO33 / ADC1_CH5 / RTC_GPIO8", not named in the "GPI" input-only or "SPI0/1" flash notes]; not a strapping pin [ESP32 Datasheet v5.3 §3 Table 3-1]; [ESP32-DevKitC V4 User Guide, "Header Block" J2 pin 8 "GPIO33 … XTAL_32K_N"]; passive buzzer confirmed on the bench (clicks with DC, needs a tone): resolves OPEN-013 for node B. An active one (TMB12A05) works with `BUZZER_PASSIVE 0` |
| Manual alert | input | GPIO0 (BOOT button) | 3.3 V, on-board pull-up, button to GND, active low | [ESP32-DevKitC V4 User Guide, "Header Block" J3 "GPIO0 … Boot"]; strapping pin, free as normal I/O after reset [ESP32 Datasheet v5.3 §3 "Boot Configurations"] |
| Latency probe (HIL-04) | output | TBD | 3.3 V | TBD |
| Ultrasonic TRIG (HC-SR04 compatible, Steren ARD-350) — **PROPOSED (pending bench check)** | output | GPIO18 | 3.3 V out (sensor at 5 V from VIN) | ordinary GPIO (not strapping, not flash, not input-only) [ESP32 Datasheet v5.3 §3 Table 3-1]; [ESP-IDF GPIO Summary table] |
| Ultrasonic ECHO (same sensor) — **PROPOSED (pending bench check)** | input | GPIO19 | 5 V → 2 kΩ (series) / 2.7 kΩ (to GND) divider ≈ 2.9 V (calc.) | same as GPIO18 |
| Temperature/humidity (DHT11, Steren ARD-360) DATA — **PROPOSED (pending bench check)** | bidirectional | GPIO4 | 3.3 V; 10 kΩ pull-up to 3.3 V only if the bare sensor is used (module: none) | digital use only, not strapping [ESP32 Datasheet v5.3 §3 Table 3-1]; GPIO4 is an ADC2 pin, not used for analog (rule above) [ESP-IDF GPIO Summary note "ADC2 pins cannot be used when Wi-Fi is used"] |
| TPS pot wiper (speed simulation) — **PROPOSED (pending bench check)** | analog | GPIO34 (ADC1_CH6) | 0.49–2.29 V calc. (3.3 V → 5.6 kΩ / 10 kΩ pot / 2.7 kΩ → GND) | [ESP-IDF GPIO Summary note "GPI"]: GPIO34 is input-only, used as input; ADC1 channel (standard ESP32 naming, "GPIO34 / ADC1_CH6" row not quoted) |
| LCD SDA (16x2 LCD, PCF8574T backpack, decision D4) — **PROPOSED (pending bench check)** | I2C data | GPIO21 | 3.3 V (backpack VCC = 3.3 V, so the bus stays at 3.3 V) | ordinary GPIO, not strapping/flash/input-only [ESP32 Datasheet v5.3 §3 Table 3-1]; I2C default pins of the Arduino ESP32 core (not quoted) |
| LCD SCL (same backpack; address 0x27 ASSUMPTION, the firmware scans the bus at boot) — **PROPOSED (pending bench check)** | I2C clock | GPIO22 | 3.3 V | same as GPIO21 |
| Fan PWM (line C, fan PID; `APP_ENABLE_FAN_PID 1` only) — **verified on the bench 2026-12-03** | output | GPIO16 | 3.3 V out to an NPN base (2N2222) through 1 kΩ; collector to the fan PWM wire (P), emitter GND; 25 kHz, 10 bit, inverted by the open collector (`FAN_PWM_INVERT 1`); fan powered from its own 12 V supply, GND common | ordinary GPIO, not strapping/flash/input-only [ESP32 Datasheet v5.3 §3 Table 3-1]. **WROOM-32 only:** on a WROVER module GPIO16/17 drive the PSRAM, so use GPIO13 there. Node B checked 2026-12-03: `ESP.getPsramSize()` = 0, chip ESP32-D0WD-V3 rev 3.1, so no PSRAM and GPIO16 is free; the fan followed duty 0–100 % (static sweep, `docs/04-testing/evidence/fan-pid-2026-12-03/`) |
| Fan tachometer (line C) — **verified on the bench 2026-12-03** | input | GPIO35 | fan tach wire (S, open collector) with an external 10 kΩ pull-up to 3.3 V and 10 nF to GND; 2 pulses per revolution; sampled at 20 kHz by a hardware timer (`node_fan.cpp`) | [ESP-IDF GPIO Summary note "GPI"]: GPIO34-39 are input-only with no internal pull-up/down, hence the external pull-up. Bench 2026-12-03: 260–1709 RPM read consistently, 0 rejected pulses in about 6 min (BLE on, Wi-Fi down: not yet checked with Wi-Fi traffic) |

TPS pot node B: 10 kΩ (changed from 100 kΩ, Joshua 2026-12-01), same divider. Calculated wiper range
3.3 V × 2.7 / 18.3 = 0.49 V to 3.3 V × 12.7 / 18.3 = 2.29 V (calc., not measured), inside the ADC range, so the
top no longer clips. Firmware: `TPS_MV_MIN/MAX` 510/2270 mV and fault window 300–2500 mV, all (to calibrate on the bench).

Avoided: GPIO0/2/5/12/15 are strapping pins (GPIO0 is used only because the BOOT button is
already wired to it; do not hold BOOT during reset or the chip enters download mode)
[ESP32 Datasheet v5.3 §3 Table 3-1: GPIO0, GPIO2, MTDI, MTDO, GPIO5; MTDI = GPIO12, MTDO = GPIO15
(pin names from the same datasheet; the GPIO numbers are standard ESP32 naming, not quoted)].
GPIO6-11 connect to the SPI flash; GPIO34-39 are input-only with no pull-up/down
[ESP-IDF GPIO Summary notes "SPI0/1" and "GPI"]. ADC2 pins (GPIO0, 2, 4, 12-15, 25-27) are
not used for analog input.

Pot: 50 kΩ (Joshua has 50 kΩ and 100 kΩ); 50 kΩ keeps the source impedance lower for the ADC.
12 dB attenuation full-scale (~3.1 V) is an ASSUMPTION: the ESP-IDF ADC page defers the exact
range to the datasheet, which was not read for that table. `BRAKE_MV_MIN/MAX` (170 / 3010 mV) were measured on the bench on 2026-11-23 (pot swept end to end: 169–3019 mV), no longer ASSUMPTION; the fault window is 80–3090 mV.

**LCD power (node B, verified on the bench by Joshua 2026-12-01: characters visible, SDA/SCL idle at ~3.3 V):** Radox 870-408 16x2 (HD44780) with the PCF8574T
backpack, the same display as node A (decision D4, node B no longer uses an OLED).
Backpack VCC = 3.3 V (so SDA/SCL stay at 3.3 V, the ESP32 GPIOs are not 5 V tolerant); LCD pin 2 (VDD) = 5 V
(VIN), cut from the backpack VCC (hand modification, Joshua); GND common. The firmware scans the I2C bus at
boot and uses the PCF8574 that answers.

**Power:** USB 5 V (VIN) for the buzzer, the ultrasonic sensor and the LCD's own VDD (pin 2); 3.3 V for
the pots, DHT11 and the LCD backpack VCC; common GND.

Fan (line C, 2026-12-03): the two fan rows add GPIO16 and GPIO35 only; no existing pin changes (in use:
0, 4, 18, 19, 21, 22, 25, 26, 27, 32, 33, 34). The bench sketch used GPIO18/19 on a classic ESP32, which
node B already uses for the HC-SR04. The fan runs from its own 12 V supply, never from the dev kit.

Mirror ESP32 assignments in `firmware/esp32-node/esp32-node/config.example.h`.
