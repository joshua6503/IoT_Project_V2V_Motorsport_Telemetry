# Bill of materials

| # | Item | Model / part number | Qty | Interface | Supply | Milestone | Status | Datasheet / link |
|---|---|---|---|---|---|---|---|---|
| 1 | Main node | NXP FRDM-RW612 | 1 | — | USB | M1 | available | TBD |
| 2 | Secondary node | ESP32 dev kit (exact model TBD) | 1 | — | USB | M1 | available | TBD |
| 3 | IMU | TBD | 1 | TBD (I2C/SPI) | TBD | M3 | to buy/confirm | TBD |
| 4 | Ultrasonic distance sensor | TBD | 1 | TBD | TBD | M3 | to buy/confirm | TBD |
| 5 | Temperature sensor | TBD | 1 | TBD | TBD | M3 | to buy/confirm | TBD |
| 6 | LED / shift light | TBD | TBD | GPIO | TBD | M1/M3 | TBD | TBD |
| 7 | Buzzer | TBD (active/passive?) | 2 | GPIO/PWM | TBD | M1 | TBD | TBD |
| 8 | Haptic vibration motor + driver | TBD | 1 | GPIO/PWM | TBD | M3 | TBD | TBD |
| 9 | Relay module | TBD | 1 | GPIO | TBD | M3 | TBD | TBD |
| 10 | Level shifter (if 5 V sensors) | TBD | TBD | — | — | M3 | TBD | TBD |
| 11 | Gateway laptop | team PC with Docker | 1 | Wi-Fi | — | M2 | available | — |
| 12 | Wi-Fi access point | TBD (phone hotspot / router) | 1 | — | — | M2 | TBD | — |

## MP1 (DEC-002)

| # | Item | Model / part number | Qty | Interface | Supply | Milestone | Status | Datasheet / link |
|---|---|---|---|---|---|---|---|---|
| 13 | Ultrasonic distance sensor | HC-SR04 (Steren ARD-350) | 1 | GPIO: TRIG D7, ECHO D8 via divider (#21) | 5 V, 15 mA | MP1 | available | [HCSR04.pdf, SparkFun](https://cdn.sparkfun.com/datasheets/Sensors/Proximity/HCSR04.pdf) |
| 14 | Temperature/humidity sensor | DHT11 (Steren ARD-360) | 1 | GPIO D9, single-wire bidirectional | 3.3 V (cable < 100 cm) | MP1 | available | DHT11 datasheet, Aosong |
| 15 | Potentiometer #1 — brake-pressure transducer simulator | 2 kΩ (DEC-011) | 1 | ADC, A0 (J4-2, CH0; moved from J7-3, shorted, 2026-12-02), via divider (#22) | 3.3 V | MP1 | available | — |
| 16 | Potentiometer #2 — TPS simulator (shift light, speed simulation) | 1 kΩ (DEC-011) | 1 | ADC, A1 (J4-4, CH1, bench 2026-12-02), via divider (#22) | 3.3 V | MP1 | available | — |
| 17 | LED green / yellow / red | TBD | 1 each | GPIO D3 / D4 / D5, active high | 3.3 V | MP1 | available | TBD |
| 18 | Buzzer | type TBD (OPEN-013): 3 unmarked with "+" on top; 1 TMB12A05 (active, 5 V, 25 mA, 2400 ± 200 Hz per the thingbits TMB12A05 sheet) | 1 | GPIO D6 via NPN (#20) | 5 V | MP1 | bench test pending | [LCSC C781864](https://www.lcsc.com/datasheet/C781864.pdf) |
| 19 | Resistor 330 Ω | — | 3 | LED series | — | MP1 | check stock | — |
| 20 | NPN transistor for the buzzer | 2N2222 (or BC547) | 1 | GPIO D6 → base | — | MP1 | to buy | [2N2222A](https://docs.rs-online.com/1ce3/A700000013465269.pdf) |
| 21 | Resistors 2 kΩ (top) + 2.7 kΩ (bottom) | — | 1 + 1 | ECHO divider, 5 V → ≈ 2.9 V calc. (DEC-011, OPEN-015) | — | MP1 | wired | — |
| 22 | Resistors 5.1 kΩ + 2.7 kΩ (tops) + 220 Ω (bottoms) | — | 1 + 1 + 2 | pot dividers from 3.3 V: brake 5.1 kΩ / pot / 220 Ω → 0.10–1.00 V; TPS 2.7 kΩ / pot / 220 Ω → 0.19–1.03 V (calc., DEC-011) | — | MP1 | wired | — |
| 23 | Resistor 1 kΩ | — | 1 | NPN base | — | MP1 | check stock | — |
| 24 | Resistor 5.1 kΩ (optional) | — | 1 | DHT11 pull-up, only for a bare sensor | — | MP1 | check stock | DHT11 datasheet p.3 |
| 25 | Flyback diode | 1N4148 or 1N4007 | 1 | across the buzzer, cathode to +5 V | — | MP1 | to buy | TBD |
| 26 | Breadboard + male-male jumpers | — | 1 | — | — | MP1 | check stock | — |

## New phase (speed simulation, track, displays, BLE)

| # | Item | Model / part number | Qty | Interface | Supply | Milestone | Status | Datasheet / link |
|---|---|---|---|---|---|---|---|---|
| 27 | OLED display 0.96" 128x64 (no node uses it any more: node A replaced by #34 and node B by #35, Joshua 2026-12-01) | SSD1306, module labeled GME12864 | 0 needed (1 bought, unused) | — | — | superseded | 1 bought | SSD1306 datasheet |
| 28 | Ultrasonic distance sensor, node B | HC-SR04 compatible (Steren ARD-350), second unit | 1 | GPIO18 TRIG, GPIO19 ECHO via divider (#31), proposed | 5 V (VIN) | new phase | available | same as #13 |
| 29 | Temperature/humidity sensor, node B | DHT11 (Steren ARD-360), second unit | 1 | GPIO4 single-wire, proposed | 3.3 V | new phase | available | same as #14 |
| 30 | Potentiometer — TPS simulator, node B | 10 kΩ (was 100 kΩ, Joshua 2026-12-01) | 1 | ADC1, GPIO34 (ADC1_CH6), via divider (#32), proposed | 3.3 V | new phase | available | — |
| 31 | Resistors 2 kΩ (series) + 2.7 kΩ (to GND), node B | — | 1 + 1 | ECHO divider, 5 V → ≈ 2.9 V calc. | — | new phase | check stock | — |
| 32 | Resistors 5.6 kΩ (top) + 2.7 kΩ (bottom), node B | — | 1 + 1 | TPS divider, 3.3 V → 5.6 kΩ / pot / 2.7 kΩ, 0.49–2.29 V calc. (10 kΩ pot) | — | new phase | check stock | — |
| 33 | Resistor 10 kΩ (optional), node B | — | 1 | DHT11 pull-up to 3.3 V, only for a bare sensor | — | new phase | check stock | DHT11 datasheet p.3 |
| 34 | Character LCD 16x2, node A | Radox 870-408 (HD44780-type) with PCF8574T I2C backpack (GND, VCC, SDA, SCL) | 1 | I2C: FC2 (J2-18 SDA / J2-20 SCL), address TBD (0x27 ASSUMPTION, bus scan) | Backpack VCC = 3.3 V (3V3_OUT, J3), so SDA/SCL stay at 3.3 V; LCD pin 2 (VDD) = 5 V from J3-10, cut from the backpack VCC (hand modification); GND common. Verified on the bench 2026-12-01 (characters visible, SDA/SCL idle ~3.3 V) | new phase | available | Hitachi HD44780U ADE-207-272(Z) Rev. 0.0; NXP PCF8574 data sheet Rev. 5 |
| 35 | Character LCD 16x2, node B (same display as node A, decision D4) | Radox 870-408 (HD44780-type) with PCF8574T I2C backpack (GND, VCC, SDA, SCL) | 1 | I2C: GPIO21 SDA / GPIO22 SCL (proposed), address TBD (0x27 ASSUMPTION, the firmware scans the bus) | Backpack VCC = 3.3 V (SDA/SCL stay at 3.3 V); LCD pin 2 (VDD) = 5 V from VIN, cut from the backpack VCC (hand modification); GND common. Verified on the bench 2026-12-01 (characters visible, SDA/SCL idle ~3.3 V) | new phase | available | Hitachi HD44780U ADE-207-272(Z) Rev. 0.0; NXP PCF8574 data sheet Rev. 5 |
