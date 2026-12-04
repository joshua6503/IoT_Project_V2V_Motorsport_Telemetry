/**
 * config.example.h - template for config.h (secrets and per-device settings).
 *
 * Copy to config.h and fill in. config.h is git-ignored: never commit it.
 *   Copy-Item config.example.h config.h
 */
#ifndef CONFIG_H
#define CONFIG_H

/* ------------------------------------------------------------------------- */
/* Wi-Fi: the Raspberry Pi 5 access point (2.4 GHz, ARQUITECTURA §4)          */
/* ------------------------------------------------------------------------- */
#define WIFI_SSID     "V2V-PIT"
#define WIFI_PASSWORD "TBD_PASSWORD"

/* ------------------------------------------------------------------------- */
/* MQTT broker (Mosquitto on the Pi; use a laptop broker for bench tests)     */
/* ------------------------------------------------------------------------- */
#define MQTT_HOST     "192.168.TBD.TBD"
#define MQTT_PORT     1883
#define MQTT_USER     "TBD_MQTT_USER"
#define MQTT_PASSWORD "TBD_MQTT_PASSWORD"

/* Identity - must match interfaces/README.md (identifier mapping) */
#define NODE_ID_STR "esp32-b"
#define NODE_ID_NUM 0x0002u

/* ------------------------------------------------------------------------- */
/* Pins - see hardware/pinout.md (Node B) for the citations.                  */
/* ADC1 only: ADC2 cannot be used while Wi-Fi is on. Avoid strapping pins     */
/* (0, 2, 5, 12, 15), flash pins (6-11) and input-only pins for outputs.      */
/* ------------------------------------------------------------------------- */
#define PIN_BRAKE_POT   32 /* ADC1_CH4, pot wiper                              */
#define PIN_LED_GREEN   25 /* active high, 220 ohm to GND                      */
#define PIN_LED_YELLOW  26 /* active high, 220 ohm to GND                      */
#define PIN_LED_RED     27 /* active high, 220 ohm to GND                      */
#define PIN_BUZZER      33 /* NPN base through 1 kohm (LEDC PWM when passive); */
                           /* GPIO23 had a breadboard wiring/pin-location      */
                           /* problem (2026-11-23), GPIO33 works and stays.    */
                           /* GPIO33 is next to GPIO32 (pot wiper): keep wires apart */
                           /* Buzzer type. Node B buzzer is PASSIVE (clicks with DC, needs a tone).      */
/* Set BUZZER_PASSIVE 0 for an active buzzer such as the TMB12A05.            */
#define BUZZER_PASSIVE      1
#define BUZZER_SELFTEST     0 /* bench aid at boot: 1 sweep 1-5 kHz, 2 tone 60 s (scope), 3 digital HIGH/LOW */
#define BUZZER_TONE_HZ   2500 /* passive tone, 50 % duty (resonance varies;   */
                              /* tune by ear on the bench)                    */
#define PIN_BUTTON       0 /* on-board BOOT button, active low (strapping pin: */
                           /* do not hold it while resetting or it enters      */
                           /* download mode)                                   */

/* ------------------------------------------------------------------------- */
/* Timing                                                                     */
/* ------------------------------------------------------------------------- */
#define TELEMETRY_PERIOD_MS 200u /* 5 Hz (target, to validate)                 */
#define SENSOR_PERIOD_MS    500u /* 2 Hz per-variable topic sensor/brake_pct   */
#define BRAKE_SAMPLE_MS     50u /* 20 Hz brake sampling (ASSUMPTION)          */
#define STATUS_LOG_MS      1000u /* 1 Hz serial status line                    */
#define MQTT_KEEPALIVE_S     10  /* LWT fires ~1.5x this after an unclean drop */
                                 /* (ASSUMPTION, MQTT 3.1.1; to validate)      */
#define RECONNECT_MIN_MS   1000u /* MQTT reconnect backoff: 1 s, doubling...   */
#define RECONNECT_MAX_MS  30000u /* ...capped at 30 s                          */
#define WIFI_RETRY_MS     15000u /* force a Wi-Fi reconnect if no IP this long */

/* Wi-Fi radio experiments (esp32-b stability, see README). 1 = apply.         */
#define WIFI_FORCE_HT20 0 /* 20 MHz channel width (tested, no help)             */
#define WIFI_FORCE_11BG 0 /* b/g only, 802.11n off (tested, no help)          */
#define WIFI_TX_POWER_DBM_X4 34 /* Wi-Fi TX power in 0.25 dBm units: 34 = 8.5 dBm. */
                                /* Fixed the stalls on the bench (README); remove the line for the 20 dBm default */

/* ------------------------------------------------------------------------- */
/* Local logic. All values are bench defaults, not measured.                  */
/* ------------------------------------------------------------------------- */
/* Brake pot: 3.3 V -> 5.6 kohm -> 50 kohm pot -> 2.7 kohm -> GND, wiper to   */
/* PIN_BRAKE_POT, no capacitor (100 nF to GND optional, not fitted).          */
/* Calculated wiper range 0.15-2.98 V; measured on the bench 2026-11-23:      */
/* 169-3019 mV. The four BRAKE_MV_* values below come from that sweep.        */
#define BRAKE_MV_MIN        170  /* measured 2026-11-23: wiper mV at 0 %       */
#define BRAKE_MV_MAX       3010  /* measured 2026-11-23: wiper mV at 100 %     */
#define BRAKE_MV_FAULT_LO   80   /* below -> wiper shorted/open (bench-checked)*/
#define BRAKE_MV_FAULT_HI 3090   /* above -> wiper open; floating pin read 3139*/
#define BRAKE_AVG_SAMPLES    8   /* ADC reads averaged per brake sample        */

#define BUTTON_DEBOUNCE_MS  30u  /* ASSUMPTION */

/* Local confirmation of a manual alert (node-local, not part of DEC-004). */
#define MANUAL_FEEDBACK_MS       300u /* ASSUMPTION: total confirmation time  */
#define MANUAL_FEEDBACK_BLINK_MS 100u /* ASSUMPTION: yellow on/off step       */
#define MANUAL_FEEDBACK_BEEP_MS  100u /* ASSUMPTION: beep at the start        */

/* Hard-brake thresholds (>= 70 %, >= 150 %/s, held 2 s) come from
 * alert_config_default() in firmware/common (ASSUMPTION, OPEN-005). */

/* ------------------------------------------------------------------------- */
/* Node B sensors, TPS and LCD (F5). Pins: hardware/pinout.md (Node B).        */
/* ------------------------------------------------------------------------- */
#define PIN_US_TRIG     18 /* HC-SR04 (Steren ARD-350) TRIG, 3.3 V out, sensor at 5 V (VIN)  */
#define PIN_US_ECHO     19 /* HC-SR04 ECHO through 2 kohm series / 2.7 kohm to GND (~2.9 V)  */
#define PIN_DHT          4 /* DHT11 (Steren ARD-360) DATA, 3.3 V; digital only (ADC2 pin)    */
#define PIN_TPS_POT     34 /* ADC1_CH6, input-only; 3.3 V -> 5.6 k -> 10 k pot -> 2.7 k -> GND */
#define PIN_I2C_SDA     21 /* LCD backpack (PCF8574T) SDA                                    */
#define PIN_I2C_SCL     22 /* LCD backpack (PCF8574T) SCL                                    */

/* HC-SR04: one measurement per period, never blocking (echo timed by an ISR). */
#define US_PERIOD_MS     100u  /* datasheet: measurement cycle > 60 ms (as node A)           */
#define US_START_TIMEOUT_US 5000u /* no rising edge on ECHO this long after TRIG = no pulse: sensor fault (node A) */
#define US_TIMEOUT_US  30000u  /* ECHO still high this long after rising = out of range: VALID, not a fault (node A) */
#define US_OUT_OF_RANGE_CM 500.0f /* distance reported when nothing is in range (node A HCSR04_MAX_CM, DEC-008) */

/* DHT11: own task; the datasheet sampling period is > 2 s (as node A, DEC-006). */
#define DHT_PERIOD_MS   2500u
#define DHT_STALE_MS    7500u  /* no good read for this long -> temperature invalid (3 periods) */

/* TPS pot (same scaling as the brake): wiper mV at 0 % and 100 %.                */
/* Pot 10 kohm: calculated wiper range 0.49-2.29 V; the bench measured 525-2287 mV (multimeter 0.48-2.20 V). */
/* MIN/MAX sit a little inside the measured range, the fault window a little outside it. */
#define TPS_MV_MIN        545  /* measured 2026-12-02: wiper mV at 0 % (525-531 mV) + margin */
#define TPS_MV_MAX       2265  /* measured 2026-12-02: wiper mV at 100 % (2280-2287 mV) - margin */
#define TPS_MV_FAULT_LO   300  /* below -> wiper open/shorted to GND (measured min 525) */
#define TPS_MV_FAULT_HI  2500  /* above -> wiper open (floating pin) (measured max 2287) */
/* Fault window like the brake (BRAKE_MV_FAULT_LO/HI): outside it the TPS is invalid, tps_pct = null. */

/* 16x2 character LCD, Radox 870-408 with PCF8574T backpack (decision D4), same as node A. */
/* Backpack VCC = 3.3 V (SDA/SCL stay at 3.3 V); LCD pin 2 (VDD) = 5 V from VIN, cut from */
/* the backpack VCC (hand modification, pending bench check). I2C address: scanned at boot. */
#define LCD_ENABLE         1   /* 0 = no LCD code or library at all (compiles without it) */
#define LCD_PERIOD_MS    250u  /* 4 Hz refresh, runs in its own task                      */

/* ------------------------------------------------------------------------- */
/* V2V over BLE advertising (interfaces/ble-adv.md, ADR-0006, node_ble.cpp)   */
/* ------------------------------------------------------------------------- */
/* 0 = no BLE code and no BLE library (the image does not grow). 1 = broadcast local alerts and scan for the */
/* other node's. The built-in BLE adds about 726 KB of flash (measured 2026-12-01): 1 needs the huge_app    */
/* partition (3 MB app) on a board with 4 MB flash, otherwise the build fails with "text section exceeds".  */
#define BLE_ENABLE 0
/* Optional overrides (defaults come from v2v_protocol.h, all target, to validate):                         */
/* BLE_BURST_MS, BLE_ADV_MIN_UNITS / BLE_ADV_MAX_UNITS (0.625 ms units), BLE_SCAN_INTERVAL_MS, BLE_SCAN_WINDOW_MS */

/* ---- Control Theory line C: fan PID (APP_ENABLE_FAN_PID 0 = no fan code at all) ---- */
#define APP_ENABLE_FAN_PID   0
#define PIN_FAN_PWM         16    /* PROPOSED: NPN base through 1 kohm, collector -> fan P; WROOM-32 only */
#define PIN_FAN_TACH        35    /* PROPOSED: input-only, 10 k pull-up to 3.3 V + 10 nF to GND           */
#define FAN_PWM_INVERT       1    /* open collector inverts                                               */
#define FAN_TS_MS           50u
#define FAN_RPM_MAX       1705.0f /* measured on node B 2026-12-03, recalibrate with `c` each session     */
#define FAN_CAL_AT_BOOT      0
#define FAN_KP               1.23f /* SIMC PI, lambda = tau/2, model 1.08 e^-0.37s/(1.47s+1) (C3 bench)   */
#define FAN_TI_S             1.47f
#define FAN_TD_S             0.0f
#define FAN_REF_MIN_PCT     25.0f  /* dead zone: fan never goes below ~15 %                               */
#define FAN_BRAKE_LEVEL_PCT 30.0f
#define FAN_RAMP_DOWN_PCT_S 40.0f
#define FAN_RAMP_UP_PCT_S   20.0f
#define FAN_LOG_CSV          0
#define FAN_LOCAL_BRAKE_TRIGGER  1     /* node B's own hard_brake drives the fan supervisor (local bench test) */
#define FAN_LOCAL_BRAKE_HOLD_MS  3000u /* hold of that local alert; the end of the local hard_brake clears it */

#endif /* CONFIG_H */
