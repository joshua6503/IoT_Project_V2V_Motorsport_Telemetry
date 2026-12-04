/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/src/fan_ctrl.c
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file fan_ctrl.c
 * @brief Fan PID, cooperative-brake supervisor and driver reference. See fan_ctrl.h.
 */
#include "fan_ctrl.h"

#include <stddef.h>

#define DEFAULT_N     10.0f
#define Y_MAX_PCT     200.0f /* the tachometer may read above the calibrated rpm_max */

/** Percent clamped to 0..100; NaN (x != x) becomes 0. */
static float clamp_pct(float x)
{
    if (!(x > 0.0f))
    {
        return 0.0f; /* also catches NaN */
    }
    return (x > 100.0f) ? 100.0f : x;
}

/** Finite value or 0 (NaN fails every comparison; +-inf are out of any sane gain range). */
static float finite_or_zero(float x)
{
    return ((x > -1.0e9f) && (x < 1.0e9f)) ? x : 0.0f;
}

static float clampf(float x, float lo, float hi)
{
    if (x < lo)
    {
        return lo;
    }
    return (x > hi) ? hi : x;
}

/** Derivative filter coefficients: D[k] = a D[k-1] - b (y[k] - y[k-1]). Both 0 when D is off. */
static void d_coeffs(const fan_pid_t *c, float *a, float *b)
{
    *a = 0.0f;
    *b = 0.0f;
    if ((c->td_s > 0.0f) && (c->ts_s > 0.0f) && (c->n > 0.0f))
    {
        float den = c->td_s + (c->n * c->ts_s);
        *a        = c->td_s / den;
        *b        = (c->kp * c->td_s * c->n) / den;
    }
}

void fan_pid_init(fan_pid_t *c, float kp, float ti_s, float td_s, float ts_s)
{
    if (c == NULL)
    {
        return;
    }
    c->kp          = finite_or_zero(kp);
    c->ti_s        = finite_or_zero(ti_s);
    c->td_s        = finite_or_zero(td_s);
    c->n           = DEFAULT_N;
    c->ts_s        = finite_or_zero(ts_s);
    c->u_min       = 0.0f;
    c->u_max       = 100.0f;
    c->anti_windup = true;
    c->i           = 0.0f;
    c->d           = 0.0f;
    c->y_prev      = 0.0f;
    c->e_prev      = 0.0f;
}

void fan_pid_set_gains(fan_pid_t *c, float kp, float ti_s, float td_s)
{
    if (c == NULL)
    {
        return;
    }
    float kp_new = finite_or_zero(kp);
    float td_new = finite_or_zero(td_s);

    /* Rescale the filtered derivative to the new kp * td (0 when either side has no D). */
    float kd_old = c->kp * c->td_s;
    float kd_new = kp_new * td_new;
    float d_new  = ((kd_old > 0.0f) && (kd_new > 0.0f)) ? (c->d * kd_new / kd_old) : 0.0f;

    /* Same P + I + D for the same error: move the P and D difference into I. */
    c->i    = c->i + ((c->kp - kp_new) * c->e_prev) + (c->d - d_new);
    c->d    = d_new;
    c->kp   = kp_new;
    c->ti_s = finite_or_zero(ti_s);
    c->td_s = td_new;
}

void fan_pid_bumpless(fan_pid_t *c, float u_now, float sp, float y)
{
    if (c == NULL)
    {
        return;
    }
    float spc = clamp_pct(sp);
    float yc  = (y == y) ? clampf(y, 0.0f, Y_MAX_PCT) : c->y_prev;
    float e   = spc - yc;
    float u   = (u_now == u_now) ? clampf(u_now, c->u_min, c->u_max) : c->u_min;

    c->d      = 0.0f;
    c->y_prev = yc;
    c->e_prev = e;
    c->i      = u - (c->kp * e);
}

float fan_pid_step(fan_pid_t *c, float sp, float y)
{
    if (c == NULL)
    {
        return 0.0f;
    }
    float spc = clamp_pct(sp);
    float yc  = (y == y) ? clampf(y, 0.0f, Y_MAX_PCT) : c->y_prev; /* NaN: hold the last measurement */
    float e   = spc - yc;

    float a;
    float b;
    d_coeffs(c, &a, &b);
    c->d = (a * c->d) - (b * (yc - c->y_prev));

    float v = (c->kp * e) + c->i + c->d;
    float u = clampf(v, c->u_min, c->u_max);
    if (u != u)
    {
        u = c->u_min; /* cannot happen with finite gains; never hand NaN to the PWM */
    }

    if ((c->ti_s > 0.0f) && (c->ts_s > 0.0f))
    {
        bool push_high = (v > c->u_max) && (e > 0.0f);
        bool push_low  = (v < c->u_min) && (e < 0.0f);
        if (!c->anti_windup || (!push_high && !push_low))
        {
            c->i += (c->kp * c->ts_s / c->ti_s) * e;
        }
    }

    c->y_prev = yc;
    c->e_prev = e;
    return u;
}

/* ---- Supervisor ------------------------------------------------------------------------------- */

static bool time_due(uint32_t now_ms, uint32_t until_ms)
{
    return (int32_t)(now_ms - until_ms) >= 0;
}

static float rate_or_zero(float x)
{
    return (x > 0.0f) ? finite_or_zero(x) : 0.0f;
}

void fan_sup_init(fan_sup_t *s, float level, float down, float up, float ref_min)
{
    if (s == NULL)
    {
        return;
    }
    s->ref_min_pct     = clamp_pct(ref_min);
    s->brake_level_pct = clamp_pct(level);
    if (s->brake_level_pct < s->ref_min_pct)
    {
        s->brake_level_pct = s->ref_min_pct;
    }
    s->ramp_down_pct_s = rate_or_zero(down);
    s->ramp_up_pct_s   = rate_or_zero(up);
    s->state           = FAN_SUP_NORMAL;
    s->ref_eff         = 0.0f;
    s->hold_until_ms   = 0u;
}

void fan_sup_alert(fan_sup_t *s, uint32_t now_ms, uint32_t hold_ms)
{
    if (s == NULL)
    {
        return;
    }
    s->hold_until_ms = now_ms + hold_ms; /* wraps like millis() */
    if ((s->state == FAN_SUP_NORMAL) || (s->state == FAN_SUP_RECOVER))
    {
        s->state = (s->ref_eff <= s->brake_level_pct) ? FAN_SUP_HOLD : FAN_SUP_BRAKE;
    }
    /* BRAKE / HOLD: only the end time moves; the ramp does not restart. */
}

void fan_sup_clear(fan_sup_t *s)
{
    if (s == NULL)
    {
        return;
    }
    if ((s->state == FAN_SUP_BRAKE) || (s->state == FAN_SUP_HOLD))
    {
        s->state = FAN_SUP_RECOVER;
    }
}

float fan_sup_step(fan_sup_t *s, float driver_ref, uint32_t now_ms, float dt_s)
{
    if (s == NULL)
    {
        return 0.0f;
    }
    float drv = (driver_ref == driver_ref) ? clamp_pct(driver_ref) : s->ref_min_pct;
    float dt  = (dt_s > 0.0f) ? finite_or_zero(dt_s) : 0.0f;
    float ref = (s->ref_eff == s->ref_eff) ? s->ref_eff : drv;

    switch (s->state)
    {
    case FAN_SUP_BRAKE:
        ref -= s->ramp_down_pct_s * dt;
        if (drv < ref)
        {
            ref = drv; /* the driver already asks for less */
        }
        if (ref <= s->brake_level_pct)
        {
            ref      = (drv < s->brake_level_pct) ? drv : s->brake_level_pct;
            s->state = FAN_SUP_HOLD;
            if (time_due(now_ms, s->hold_until_ms))
            {
                s->state = FAN_SUP_RECOVER; /* the alert ended during the ramp */
            }
        }
        break;

    case FAN_SUP_HOLD:
        ref = (drv < s->brake_level_pct) ? drv : s->brake_level_pct;
        if (time_due(now_ms, s->hold_until_ms))
        {
            s->state = FAN_SUP_RECOVER;
        }
        break;

    case FAN_SUP_RECOVER:
        if (drv <= ref)
        {
            ref      = drv; /* the driver wins downwards */
            s->state = FAN_SUP_NORMAL;
        }
        else
        {
            ref += s->ramp_up_pct_s * dt;
            if (ref >= drv)
            {
                ref      = drv;
                s->state = FAN_SUP_NORMAL;
            }
        }
        break;

    default:
        s->state = FAN_SUP_NORMAL;
        ref      = drv;
        break;
    }

    s->ref_eff = ref;
    return ref;
}

float fan_driver_ref(float tps_pct, float brake_pct, float ref_min_pct)
{
    float tps   = clamp_pct(tps_pct);
    float brake = clamp_pct(brake_pct);
    float rmin  = clamp_pct(ref_min_pct);
    return rmin + ((100.0f - rmin) * (tps / 100.0f) * (1.0f - (brake / 100.0f)));
}
