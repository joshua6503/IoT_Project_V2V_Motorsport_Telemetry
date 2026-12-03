/**
 * @file app_config_mp2.h
 * @brief MP2 (Wi-Fi + MQTT, FreeRTOS) build-time configuration, on top of app_config.h.
 *
 * app_config.h (periods, FIR switch, pot calibration) is shared with MP1 and is NOT changed.
 * Credentials do NOT go here: see net_config.example.h.
 */
#ifndef APP_CONFIG_MP2_H
#define APP_CONFIG_MP2_H

/* ------------------------------------------------------------------------- */
/* Node identity and MQTT                                                    */
/* ------------------------------------------------------------------------- */
#define APP_NODE_ID          "rw612-a" /* interfaces/mqtt-topics.md, ^[a-z0-9-]{1,32}$ */
#define APP_MQTT_KEEPALIVE_S 10u       /* ASSUMPTION: broker declares the node dead after 1.5x = 15 s */

/** Telemetry publish period: 5 Hz target (to validate, interfaces/mqtt-topics.md). */
#define APP_TLM_PERIOD_MS 200u
/** The tlm task wakes this often; alerts are drained every wake-up, telemetry every APP_TLM_PERIOD_MS. */
#define APP_TLM_TICK_MS 50u
/** Per-variable topics v2v/{node_id}/sensor/{brake_pct,temp_c,distance_cm}: 2 Hz (MP2 requirement). Published one
 *  tick after a telemetry tick (500 ms vs 200 ms: the two never share a wake-up), to spread the MQTT ring buffer load. */
#define APP_SENSOR_TOPIC_PERIOD_MS 500u
/** 0 = per-sensor topics off (before/after measurements). */
#ifndef APP_SENSOR_TOPICS
#define APP_SENSOR_TOPICS 1
#endif

/* ------------------------------------------------------------------------- */
/* FreeRTOS tasks. configMAX_PRIORITIES = 10 since F5 BLE (was 5; EdgeFast   */
/* uses priorities up to 9, docs/ble-v2v-plan.md decision 7). The Wi-Fi OSA  */
/* priorities are max - x, so Wi-Fi driver/core/wlcmgr moved from 3 to 8 and */
/* Wi-Fi TX from 2 to 7; tcpip stays 2, timer service is max - 1 = 9          */
/* (see README "Tasks and priorities"). Relative order kept: sense > Wi-Fi > */
/* tcpip > tlm > lcd.                                                        */
/* ------------------------------------------------------------------------- */
/** Sensor task priority. 9 = above the Wi-Fi tasks, equal to the timer service (as 4 was with 5 levels). */
#define APP_SENSE_PRIO        9u
#define APP_SENSE_STACK_WORDS 1024u /* ASSUMPTION, check free heap in the log */
#define APP_SENSE_YIELD_MS    1u    /* the sensor task blocks this long between iterations */

/** MQTT/telemetry task priority = lwIP DEFAULT_THREAD_PRIO (lwipopts.h:103). */
#define APP_TLM_PRIO        1u
#define APP_TLM_STACK_WORDS 1536u /* ASSUMPTION, check free heap in the log */

#define APP_ALERT_QUEUE_LEN 8u

/** tlm task -> sense task: accepted dashboard commands (DEC-013). A command is a rare human action; 4 is plenty. */
#define APP_REMOTE_QUEUE_LEN 4u

/**
 * 1: wrap only the DHT11 40-bit frame read (about 4-5 ms) in taskENTER_CRITICAL, masking
 * interrupts at or below configMAX_SYSCALL_INTERRUPT_PRIORITY (FreeRTOSConfigBoard.h:74,81).
 * Default 0: enable only if the DHT11 checksum/timeout counters in the log are high.
 */
#define APP_DHT11_FRAME_CRITICAL 0

/** 1: turn the Wi-Fi driver's IEEE and deep-sleep power save off after each join (the SDK enables it by default,
 *  CONFIG_WIFI_AUTO_POWER_SAVE 1 in wifi_config_default.h:56-58; a sleeping client missed ARP/frames on the hotspot). */
#define APP_WIFI_POWER_SAVE_OFF 0

/** Diagnostic: 1 = every APP_ADC_DIAG_EVERY pot slots also convert the ADC's internal sources (vref_12, vbat_s,
 *  vssa) and print them in the log line as `adc_vref= adc_vbat= adc_vss=` (INT32_MIN = no result).
 *  Separates a changed ADC scale from a changed input voltage. Default 0. */
#define APP_ADC_DIAG       0
#define APP_ADC_DIAG_EVERY 4u

/* ------------------------------------------------------------------------- */
/* TPS pot (A1 = J4-4, GPIO_43; ADC channel: ASSUMPTION CH1, board_pins.h)  */
/* ------------------------------------------------------------------------- */
/** 1 = read the TPS pot every pot slot (brake and TPS channels alternate; the first conversion after each
 *  channel change is discarded, board_io.c). 0 = brake channel only, the behaviour before this change:
 *  set 0 if the bench shows the brake reading disturbed by the TPS read. */
#ifndef APP_TPS_ENABLE
#define APP_TPS_ENABLE 1
#endif

/* ------------------------------------------------------------------------- */
/* LCD dashboard: 16x2 HD44780 with a PCF8574T I2C backpack on FC2 I2C        */
/* (GPIO_16 SDA, GPIO_17 SCL; hardware/pinout.md)                            */
/* ------------------------------------------------------------------------- */
/** 1 = create the "lcd" task at priority 0 (I2C bus scan at start, then the dashboard). 0 = no display code runs. */
#ifndef APP_ENABLE_LCD
#define APP_ENABLE_LCD 1
#endif
/** Refresh period: 4 Hz (the requirement is 4 Hz or less). Only the characters that changed are rewritten. */
#define APP_LCD_PERIOD_MS 250u
/** Wait before retrying a failed LCD init. */
#define APP_LCD_RETRY_MS 2000u
/** ASSUMPTION: 384 words (1.5 KB, from the FreeRTOS heap); the task logs its stack high-water mark after the first update. */
#define APP_LCD_STACK_WORDS 384u

/* ------------------------------------------------------------------------- */
/* V2V over BLE advertising (F5, ADR-0006, services/v2v_ble.c)               */
/* ------------------------------------------------------------------------- */
/** 1 = EdgeFast BLE broadcast + scan (needs the BLE controller image at 0x08540000, README). 0 = no BLE code runs. */
#ifndef APP_BLE_ENABLE
#define APP_BLE_ENABLE 1
#endif
/** BLE node id of this node (interfaces/README.md: rw612-a = 0x0001). */
#define APP_BLE_NODE_ID 0x0001u
/** v2v_ble task: mostly blocked on its queue. Above tlm (1), equal to tcpip (2), below Wi-Fi and sense. */
#define APP_BLE_PRIO        2u
#define APP_BLE_STACK_WORDS 1024u /* ASSUMPTION: bt_enable runs here; check the heap/stack lines in the log */
/** BLE starts after Wi-Fi reports started, or after this timeout without Wi-Fi (BLE never depends on Wi-Fi). */
#define APP_BLE_WIFI_WAIT_MS 10000u
/** Gap between Wi-Fi start and the BLE controller start (SDK coex example: 1500, controller_coex_nxp.c:437). */
#define APP_BLE_AFTER_WIFI_MS 1500u
/** BLE scan on node A: 15 ms window every 150 ms (10 % duty) instead of the contract's 50/100 ms. The RW612 shares
 *  the 2.4 GHz radio between Wi-Fi and BLE; at 50 % the MQTT link starved (lwIP ERR_MEM on publish, keepalive
 *  timeouts, 2026-12-02 bench). A 1 s burst at 30-60 ms advertising interval still gives several windows. */
#ifndef APP_BLE_SCAN_INTERVAL_MS
#define APP_BLE_SCAN_INTERVAL_MS 150u
#endif
#ifndef APP_BLE_SCAN_WINDOW_MS
#define APP_BLE_SCAN_WINDOW_MS 15u
#endif

/** Diagnostic only: 1 = do not create the sense task (Wi-Fi/MQTT link measured without the sensor load; no telemetry is published). */
#define APP_DIAG_NO_SENSE 0

#endif /* APP_CONFIG_MP2_H */
