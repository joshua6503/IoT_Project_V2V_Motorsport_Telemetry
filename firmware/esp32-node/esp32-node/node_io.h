/**
 * node_io.h - local I/O of node B: brake pot, BOOT button, LEDs and buzzer.
 * Everything is non-blocking; time is passed in (millis()).
 */
#ifndef NODE_IO_H
#define NODE_IO_H

#include <stdbool.h>
#include <stdint.h>

#include "src/alert_pattern.h"

/** Configure pins and the ADC. Call once from setup(). */
void io_init(void);

/** Averaged wiper voltage in mV (ADC1, calibrated by the core). */
uint32_t io_read_brake_mv(void);

/** true if the wiper voltage is inside the plausible window (not shorted/open). */
bool io_brake_mv_valid(uint32_t mv);

/** Linear map of the wiper voltage to 0-100 % (BRAKE_MV_MIN..MAX, clamped). */
float io_brake_pct_from_mv(uint32_t mv);

/** Averaged TPS wiper voltage in mV (ADC1, calibrated by the core). */
uint32_t io_read_tps_mv(void);

/** true if the TPS wiper voltage is inside the plausible window (TPS_MV_FAULT_LO..HI: not open/shorted). */
bool io_tps_mv_valid(uint32_t mv);

/** Linear map of the TPS wiper voltage to 0-100 % (TPS_MV_MIN..MAX, clamped). */
float io_tps_pct_from_mv(uint32_t mv);

/**
 * HC-SR04 service, non-blocking: call every loop iteration. Every US_PERIOD_MS it classifies the previous
 * measurement (the echo is timed by an ISR) and starts a new one with a 10 us TRIG pulse. Same rule as node A
 * (DEC-008):
 *  - ECHO already high before TRIG, or no rising edge within US_START_TIMEOUT_US: sensor fault, invalid;
 *  - ECHO still high US_TIMEOUT_US after rising: out of range, VALID, distance US_OUT_OF_RANGE_CM (no obstacle);
 *  - otherwise VALID, width / 58 cm.
 * A measurement that overlaps a DHT11 read is discarded and the previous state is kept.
 * @param[out] dist_cm Distance in cm, or -1 when invalid (fault).
 * @return true when the reading is valid (sets ALERT_SENSOR_DIST), false on a sensor fault.
 */
bool io_us_poll(uint32_t now_ms, float *dist_cm);

/** Called by the DHT11 task around a read: its interrupt-off window can delay the echo ISR, so a
 *  measurement that overlaps it is discarded. Safe from any task. */
void io_us_disturb(void);

/** Last raw echo width in us (0 = none), for the status line. */
uint32_t io_us_last_echo_us(void);

/** Outcome of the last classified measurement: "ok", "range" (out of range, valid), "norise", "busy", "none". */
const char *io_us_status(void);

/** true once per debounced BOOT press (falling edge). */
bool io_button_pressed(uint32_t now_ms);

#if defined(BUZZER_SELFTEST) && BUZZER_SELFTEST
/** TEMPORARY: sweep the buzzer 1-5 kHz at boot (blocking), see config.h BUZZER_SELFTEST. */
void io_buzzer_selftest(void);
#endif

/** Start the node-local confirmation of a manual alert (yellow blink + beep). */
void io_manual_feedback(uint32_t now_ms);

/** Remote alert (DEC-013): show @p a for @p duration_ms (capped at 10 s) on top of the local logic. */
void io_remote_alert(const alert_t *a, uint32_t duration_ms, uint32_t now_ms);

/** End the remote alert early. */
void io_remote_clear(uint32_t now_ms);

/** true while a remote alert is active (not expired, not cleared). */
bool io_remote_active(uint32_t now_ms);

/**
 * Alert to display: the remote one while active and strictly more severe than @p local
 * (or while @p local is NONE); otherwise @p local. The local sensor_fault flag is kept.
 * Feed the result to alert_pattern_for(). Expires the remote alert on its own.
 */
alert_t io_effective_alert(const alert_t *local, uint32_t now_ms);

/**
 * Drive the LEDs and buzzer: @p p from alert_pattern_for(), with the manual
 * confirmation overlaid while it is active. Call every loop iteration.
 */
void io_apply(const alert_pattern_t *p, uint32_t now_ms);

#endif /* NODE_IO_H */
