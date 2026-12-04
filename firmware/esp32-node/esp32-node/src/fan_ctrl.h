/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/include/fan_ctrl.h
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file fan_ctrl.h
 * @brief Fan speed control (Control Theory line C, D-FAN-5/6): discrete PID, cooperative-brake supervisor
 *        and the driver reference from throttle and brake.
 *
 * Pure C99: no SDK, RTOS, I/O, malloc or <math.h>. Runs on the ESP32 (node B, node_fan.cpp) and on the
 * host PC (unit tests in tests/unit/test_fan_ctrl.c). Every quantity is in percent: the measurement y is
 * rpm / rpm_max * 100, the setpoint is a percent of rpm_max and the output u is the PWM duty.
 *
 * PID (positional form, one call per sample of ts_s seconds):
 *   P = kp * e,  e = sp - y
 *   D = derivative on the measurement (no kick on setpoint steps), first-order filter with N:
 *       D[k] = td/(td + N ts) * D[k-1] - kp td N/(td + N ts) * (y[k] - y[k-1])
 *   u = clamp(P + I + D, u_min, u_max)
 *   I += kp ts / ti * e after the output, for the next sample. With anti_windup the integration is
 *       conditional: skipped while the unclamped output is above u_max and e > 0, or below u_min and e < 0.
 * ti_s <= 0 disables I (pure P); td_s <= 0 disables D.
 *
 * Supervisor (D-FAN-6), per step:
 *   NORMAL : ref = driver reference
 *   BRAKE  : ref ramps down at ramp_down_pct_s until brake_level_pct, then HOLD
 *   HOLD   : ref = brake level until hold_until_ms (alert time + hold_ms), then RECOVER
 *   RECOVER: ref ramps up at ramp_up_pct_s toward the driver reference, then NORMAL
 * The driver always wins downwards: in BRAKE and HOLD the ref never exceeds the driver reference, and in
 * RECOVER a driver reference at or below the current ref is followed at once (state NORMAL).
 * A new alert in BRAKE or HOLD only extends hold_until_ms (now + hold_ms); the ramp does not restart.
 * Times are wrap-safe: due when (int32_t)(now - until) >= 0.
 *
 * Invalid inputs never propagate NaN: percentages are clamped like speed_model.c (NaN -> 0 %).
 */
#ifndef FAN_CTRL_H
#define FAN_CTRL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** PID state and parameters. Fill with fan_pid_init(), then change n / u_min / u_max / anti_windup. */
typedef struct
{
    float kp, ti_s, td_s; /**< ti_s <= 0 disables I (pure P); td_s <= 0 disables D. */
    float n;              /**< Derivative filter, typ. 10. */
    float ts_s;           /**< Sample time, s. <= 0 disables I and D. */
    float u_min, u_max;   /**< Output limits, %. Default 0..100. */
    bool  anti_windup;    /**< Conditional integration. Default true. */
    float i, d, y_prev;   /**< Integral term, filtered derivative term, previous measurement. */
    float e_prev;         /**< Error of the last step; fan_pid_set_gains() needs it to keep u continuous. */
} fan_pid_t;

/** @brief Reset the state (i = d = 0) with u limits 0..100, n = 10 and anti-windup on. */
void fan_pid_init(fan_pid_t *c, float kp, float ti_s, float td_s, float ts_s);

/**
 * @brief Change gains on the fly. The integral is re-seeded so that a next step with the same sp and y
 *        gives the same u as before the change (exact when td_s is 0; with D the filter state is rescaled).
 */
void fan_pid_set_gains(fan_pid_t *c, float kp, float ti_s, float td_s);

/**
 * @brief Bumpless transfer from an open-loop output @p u_now: the next fan_pid_step(c, sp, y) returns
 *        u_now. Sets d = 0 and y_prev = y. With ti_s <= 0 the offset stays as a constant bias (manual reset).
 */
void fan_pid_bumpless(fan_pid_t *c, float u_now, float sp, float y);

/**
 * @brief One sample. @return u in [u_min, u_max].
 * @param sp Setpoint %, clamped to 0..100, NaN -> 0.
 * @param y  Measurement %, clamped to 0..200, NaN -> previous measurement.
 */
float fan_pid_step(fan_pid_t *c, float sp, float y);

typedef enum
{
    FAN_SUP_NORMAL = 0,
    FAN_SUP_BRAKE,
    FAN_SUP_HOLD,
    FAN_SUP_RECOVER
} fan_sup_state_t;

/** Cooperative-brake supervisor (D-FAN-6). */
typedef struct
{
    float           brake_level_pct, ramp_down_pct_s, ramp_up_pct_s, ref_min_pct;
    fan_sup_state_t state;
    float           ref_eff;       /**< Effective reference, % (the output of fan_sup_step()). */
    uint32_t        hold_until_ms; /**< End of the alert: alert time + hold_ms. */
} fan_sup_t;

/** @brief State NORMAL, ref_eff 0. The brake level is never below @p ref_min; NaN rates count as 0. */
void fan_sup_init(fan_sup_t *s, float level, float down, float up, float ref_min);

/**
 * @brief Remote hard_brake. NORMAL / RECOVER -> BRAKE (or HOLD at once when ref_eff is already at or below
 *        the brake level); BRAKE / HOLD -> same state, hold_until_ms extended. Always sets
 *        hold_until_ms = now_ms + hold_ms.
 */
void fan_sup_alert(fan_sup_t *s, uint32_t now_ms, uint32_t hold_ms);

/** @brief Remote clear: BRAKE / HOLD -> RECOVER. NORMAL and RECOVER are unchanged. */
void fan_sup_clear(fan_sup_t *s);

/**
 * @brief Advance by dt_s seconds. @return the effective reference, %.
 * @param driver_ref Driver reference %, clamped to 0..100, NaN -> ref_min.
 * @param dt_s       Step, s. <= 0 or NaN: no ramp movement this step.
 */
float fan_sup_step(fan_sup_t *s, float driver_ref, uint32_t now_ms, float dt_s);

/**
 * @brief Driver reference (D-FAN-5): ref_min + (100 - ref_min) * tps/100 * (1 - brake/100), in %.
 *        Inputs clamped to 0..100; NaN counts as 0 % (an invalid sensor is 0 %, as in speed_model).
 */
float fan_driver_ref(float tps_pct, float brake_pct, float ref_min_pct);

#ifdef __cplusplus
}
#endif

#endif /* FAN_CTRL_H */
