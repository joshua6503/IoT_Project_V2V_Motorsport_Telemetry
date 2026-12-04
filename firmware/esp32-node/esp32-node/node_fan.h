/**
 * node_fan.h - fan plant with PI speed control (Control Theory line C, D-FAN-1..8).
 *
 * The PWM fan stands for the vehicle's propulsion. A discrete PI (src/fan_ctrl.c) tracks a reference
 * built from the throttle and the brake (D-FAN-5); a remote hard_brake ramps it down (supervisor, D-FAN-6).
 * Everything here exists only with APP_ENABLE_FAN_PID 1; with 0 node B behaves exactly as on main.
 * Fan data goes out on the serial port only (D-FAN-7): CSV lines "[fan] d ..." for dashboard/fan-pid/.
 *
 * Threads: fan_set_driver / fan_on_alert / fan_on_clear / fan_serial_poll / fan_status are called from
 * loop(); the control logic runs only in the "fan" task (core 1, priority 3). The two share data through
 * variables guarded by a portMUX.
 */
#ifndef NODE_FAN_H
#define NODE_FAN_H

#include <stdbool.h>
#include <stdint.h>

#include "config.h"

#ifndef APP_ENABLE_FAN_PID
#define APP_ENABLE_FAN_PID 0
#endif

#if APP_ENABLE_FAN_PID

/** Snapshot of the last control cycle (for the [st] line and the "?" command). */
typedef struct
{
    float    rpm;     /**< Measured speed, RPM. */
    float    rpm_max; /**< Calibrated full speed, RPM. */
    float    ref_drv; /**< Driver reference (D-FAN-5), %. */
    float    ref;     /**< Reference used this cycle (supervisor output or fixed), %. */
    float    y;       /**< Measurement, % of rpm_max. */
    float    u;       /**< PWM duty, %. */
    int      sup;     /**< fan_sup_state_t. */
    char     mode;    /**< 'a' auto, 'o' open fixed, 'p' open = driver ref, 'r' fixed reference. */
    uint32_t rej;     /**< Tachometer pulses rejected as noise. */
    float    kp, ti, td;
    bool     log;     /**< CSV on. */
    bool     cal;     /**< Calibration running. */
} fan_status_t;

/** PWM, tachometer timer and the "fan" task. Call once from setup(), after io_init(). */
void fan_start(void);

/** Latest throttle and brake (loop context). An invalid sensor counts as 0 % (D-FAN-5). */
void fan_set_driver(float tps_pct, float brake_pct, bool tps_ok, bool brake_ok);

/** Remote hard_brake (BLE or MQTT cmd): supervisor alert, hold counted from @p now_ms (D-FAN-6). */
void fan_on_alert(uint32_t now_ms, uint32_t hold_ms, const char *src);

/** Remote clear: supervisor RECOVER. */
void fan_on_clear(void);

/** Non-blocking serial command reader (D-FAN-8). The only reader of Serial on node B. */
void fan_serial_poll(void);

/** Copy of the last cycle. */
void fan_status(fan_status_t *st);

#endif /* APP_ENABLE_FAN_PID */

#endif /* NODE_FAN_H */
