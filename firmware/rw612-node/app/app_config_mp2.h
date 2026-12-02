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
/* FreeRTOS tasks. configMAX_PRIORITIES = 5 in the wifi_mqtt base            */
/* (FreeRTOSConfig.h:45). Wi-Fi driver/core/wlcmgr tasks run at 3, tcpip at  */
/* 2, timer service at 4 (see README "Priorities").                          */
/* ------------------------------------------------------------------------- */
/** Sensor task priority. 4 = above the Wi-Fi tasks (first try). Fallback B: 2 (see README). */
#define APP_SENSE_PRIO        4u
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
/* TPS pot (A0, GPIO_42; ADC channel: ASSUMPTION CH0, OPEN-014)               */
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

/** Diagnostic only: 1 = do not create the sense task (Wi-Fi/MQTT link measured without the sensor load; no telemetry is published). */
#define APP_DIAG_NO_SENSE 0

#endif /* APP_CONFIG_MP2_H */
