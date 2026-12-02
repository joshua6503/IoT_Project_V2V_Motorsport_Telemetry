/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/src/speed_model.c
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file speed_model.c
 * @brief Simulated speed and odometer. See speed_model.h.
 */
#include "speed_model.h"

#include <stddef.h>

#define KMH_PER_MS 3.6f

/* Every default is (target, to validate): none comes from a spec. */
#define DEFAULT_V_MAX_KMH     200.0f
#define DEFAULT_A_MAX_KMHPS   8.0f
#define DEFAULT_B_MAX_KMHPS   40.0f
#define DEFAULT_DRAG_PER_S    0.02f
#define DEFAULT_ROLL_KMHPS    0.5f
#define DEFAULT_BRAKE_CUT_PCT 5.0f

/** Percent clamped to 0..100; NaN (x != x) becomes 0. */
static float clamp_pct(float x)
{
    if (!(x > 0.0f))
    {
        return 0.0f; /* also catches NaN */
    }
    return (x > 100.0f) ? 100.0f : x;
}

speed_model_config_t speed_model_config_default(void)
{
    speed_model_config_t c;
    c.v_max_kmh     = DEFAULT_V_MAX_KMH;
    c.a_max_kmhps   = DEFAULT_A_MAX_KMHPS;
    c.b_max_kmhps   = DEFAULT_B_MAX_KMHPS;
    c.drag_per_s    = DEFAULT_DRAG_PER_S;
    c.roll_kmhps    = DEFAULT_ROLL_KMHPS;
    c.brake_cut_pct = DEFAULT_BRAKE_CUT_PCT;
    return c;
}

void speed_model_init(speed_model_t *m, const speed_model_config_t *cfg)
{
    if (m == NULL)
    {
        return;
    }
    m->cfg       = (cfg != NULL) ? *cfg : speed_model_config_default();
    m->speed_kmh = 0.0f;
    m->odo_m     = 0.0f;
    /* v_max <= 0 or NaN would pin the speed at 0 forever: use the default instead. */
    if (!(m->cfg.v_max_kmh > 0.0f))
    {
        m->cfg.v_max_kmh = DEFAULT_V_MAX_KMH;
    }
}

void speed_model_step(speed_model_t *m, float tps_pct, float brake_pct, float dt_s)
{
    if ((m == NULL) || !(dt_s > 0.0f))
    {
        return; /* dt <= 0 or NaN: nothing changes */
    }

    float tps   = clamp_pct(tps_pct);
    float brake = clamp_pct(brake_pct);
    float v     = m->speed_kmh;

    float accel = (brake > m->cfg.brake_cut_pct) ? 0.0f : (m->cfg.a_max_kmhps * tps / 100.0f);
    float decel = (m->cfg.b_max_kmhps * brake / 100.0f) + (m->cfg.drag_per_s * v);
    if (v > 0.0f)
    {
        decel += m->cfg.roll_kmhps;
    }

    float v_new = v + ((accel - decel) * dt_s);
    if (v_new < 0.0f)
    {
        v_new = 0.0f;
    }
    if (v_new > m->cfg.v_max_kmh)
    {
        v_new = m->cfg.v_max_kmh;
    }

    /* Trapezoid: both speeds are >= 0, so the odometer never decreases. */
    m->odo_m += ((v + v_new) * 0.5f / KMH_PER_MS) * dt_s;
    m->speed_kmh = v_new;
}
