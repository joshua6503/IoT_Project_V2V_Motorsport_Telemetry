/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/include/speed_model.h
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file speed_model.h
 * @brief Simulated vehicle speed and odometer from throttle and brake (decision D1).
 *
 * Pure C99: no SDK, RTOS, I/O, malloc or <math.h>. Runs unchanged on the RW612, the ESP32 and
 * the host PC (unit tests in tests/unit/). Each node owns one speed_model_t and calls
 * speed_model_step() at its own fixed period (20 Hz suggested, dt <= 0.1 s: the integration
 * is explicit Euler, so a large dt makes the result coarse).
 *
 * Model, per step of dt seconds (v in km/h):
 *   accel = a_max * tps / 100                       (0 when the brake is pressed)
 *   decel = b_max * brake / 100 + drag * v + roll   (roll only while v > 0)
 *   v    += (accel - decel) * dt,  clamped to [0, v_max]
 *   odo  += (v_old + v_new) / 2 / 3.6 * dt          (metres, never decreases)
 *
 * Brake wins over throttle: when brake_pct > brake_cut_pct the throttle term is dropped.
 *
 * No default value comes from a spec or a measurement: all of them are (target, to validate).
 */
#ifndef SPEED_MODEL_H
#define SPEED_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif

/** Tunable parameters. Fill with speed_model_config_default() and then change fields. */
typedef struct
{
    float v_max_kmh;      /**< Top speed, km/h. Must be > 0. */
    float a_max_kmhps;    /**< Acceleration at 100 % throttle, km/h per second. */
    float b_max_kmhps;    /**< Deceleration at 100 % brake, km/h per second. */
    float drag_per_s;     /**< Speed-proportional drag, 1/s (decel = drag * v). */
    float roll_kmhps;     /**< Constant rolling resistance while moving, km/h per second. */
    float brake_cut_pct;  /**< Brake above this percent cuts the throttle. */
} speed_model_config_t;

/** Model state plus its configuration. */
typedef struct
{
    speed_model_config_t cfg;
    float speed_kmh; /**< Current speed, 0..v_max_kmh. */
    float odo_m;     /**< Distance since init, metres, monotonic. */
} speed_model_t;

/**
 * @brief Default parameters, all (target, to validate):
 *        v_max 200 km/h, a_max 8 km/h/s, b_max 40 km/h/s, drag 0.02 1/s, roll 0.5 km/h/s,
 *        brake_cut 5 %.
 */
speed_model_config_t speed_model_config_default(void);

/**
 * @brief Reset to rest (speed 0, odo 0) with the given configuration.
 * @param cfg Configuration to copy; NULL uses speed_model_config_default(). A config with a
 *            non-positive or non-finite v_max_kmh falls back to the default for that field.
 */
void speed_model_init(speed_model_t *m, const speed_model_config_t *cfg);

/**
 * @brief Advance the model by dt_s seconds.
 * @param tps_pct   Throttle 0..100; clamped, NaN counts as 0.
 * @param brake_pct Brake 0..100; clamped, NaN counts as 0.
 * @param dt_s      Step in seconds. dt_s <= 0 or NaN changes nothing.
 * @note NULL @p m is ignored.
 */
void speed_model_step(speed_model_t *m, float tps_pct, float brake_pct, float dt_s);

#ifdef __cplusplus
}
#endif

#endif /* SPEED_MODEL_H */
