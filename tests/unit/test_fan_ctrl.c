/**
 * @file test_fan_ctrl.c
 * @brief Unity tests for firmware/common fan_ctrl (Control Theory line C, D-FAN-5/6).
 */
#include <math.h>

#include "unity.h"

#include "fan_ctrl.h"

#define TS     0.05f /* 20 Hz, FAN_TS_MS 50 */
#define K_PL   1.08f /* bench plant gain (C3 bench model) */
#define TAU_PL 1.47f /* bench plant time constant, s */
#define KP     1.23f /* SIMC PI */
#define TI     1.47f

/* Supervisor defaults (config.example.h) */
#define LVL  30.0f
#define DOWN 40.0f
#define UP   20.0f
#define RMIN 25.0f

void setUp(void) {}
void tearDown(void) {}

/** First-order plant y' = (K u - y) / tau, discretised exactly with zero-order hold. */
typedef struct
{
    float a, b, y;
} plant_t;

static plant_t plant(float k, float tau)
{
    plant_t p;
    p.a = expf(-TS / tau);
    p.b = (1.0f - p.a) * k;
    p.y = 0.0f;
    return p;
}

static float plant_step(plant_t *p, float u)
{
    p->y = (p->a * p->y) + (p->b * u);
    return p->y;
}

/** Closed loop for @p steps samples; returns the last measurement. */
static float run_loop(fan_pid_t *c, plant_t *p, float sp, int steps)
{
    for (int k = 0; k < steps; k++)
    {
        float u = fan_pid_step(c, sp, p->y);
        (void)plant_step(p, u);
    }
    return p->y;
}

/* ---- PID ------------------------------------------------------------------------------------- */

static void test_init_defaults(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    TEST_ASSERT_EQUAL_FLOAT(KP, c.kp);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, c.u_min);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, c.u_max);
    TEST_ASSERT_EQUAL_FLOAT(10.0f, c.n);
    TEST_ASSERT_TRUE(c.anti_windup);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, c.i);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, c.d);
}

static void test_pure_p_steady_state_error(void)
{
    const float kp = 1.0f;
    const float sp = 40.0f;
    fan_pid_t   c;
    fan_pid_init(&c, kp, 0.0f, 0.0f, TS);
    plant_t p = plant(K_PL, TAU_PL);
    float   y = run_loop(&c, &p, sp, 2000); /* 100 s >> tau */

    float e_rel = (sp - y) / sp;
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f / (1.0f + (K_PL * kp)), e_rel);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, c.i); /* ti = 0: the integral never moves */
}

static void test_pi_removes_steady_state_error(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    plant_t p = plant(K_PL, TAU_PL);
    float   y = run_loop(&c, &p, 50.0f, 2000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, y);
}

static void test_pid_with_derivative_still_converges(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.2f, TS);
    plant_t p = plant(K_PL, TAU_PL);
    float   y = run_loop(&c, &p, 60.0f, 2000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.0f, y);
}

static void test_output_is_clamped(void)
{
    fan_pid_t c;
    fan_pid_init(&c, 100.0f, 0.0f, 0.0f, TS);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_pid_step(&c, 100.0f, 0.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, fan_pid_step(&c, 0.0f, 100.0f));
}

static void test_anti_windup_freezes_integral_while_saturated(void)
{
    /* Plant gain 0.5: y can reach 50 % at most, the 100 % setpoint is unreachable. */
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    plant_t p = plant(0.5f, TAU_PL);
    (void)run_loop(&c, &p, 100.0f, 400);
    float i_a = c.i;
    (void)run_loop(&c, &p, 100.0f, 400);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_pid_step(&c, 100.0f, p.y));
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, i_a, c.i);
    TEST_ASSERT_TRUE(c.i < 100.0f);
}

static void test_without_anti_windup_integral_grows(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    c.anti_windup = false;
    plant_t p     = plant(0.5f, TAU_PL);
    (void)run_loop(&c, &p, 100.0f, 400);
    float i_a = c.i;
    (void)run_loop(&c, &p, 100.0f, 400);
    TEST_ASSERT_TRUE(c.i > i_a + 100.0f);
}

static void test_anti_windup_recovers_faster(void)
{
    /* After a long saturation, drop the setpoint to a reachable value: with anti-windup the output
     * leaves saturation on the first sample, without it the wound-up integral keeps u at 100 %. */
    fan_pid_t aw;
    fan_pid_t nw;
    fan_pid_init(&aw, KP, TI, 0.0f, TS);
    fan_pid_init(&nw, KP, TI, 0.0f, TS);
    nw.anti_windup = false;
    plant_t pa     = plant(0.5f, TAU_PL);
    plant_t pn     = plant(0.5f, TAU_PL);
    (void)run_loop(&aw, &pa, 100.0f, 400);
    (void)run_loop(&nw, &pn, 100.0f, 400);
    TEST_ASSERT_TRUE(fan_pid_step(&aw, 20.0f, pa.y) < 100.0f);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_pid_step(&nw, 20.0f, pn.y));
}

static void test_bumpless_first_step_matches(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.3f, TS);
    (void)fan_pid_step(&c, 80.0f, 10.0f); /* some stale state */
    (void)fan_pid_step(&c, 80.0f, 20.0f);

    fan_pid_bumpless(&c, 37.0f, 60.0f, 30.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 37.0f, fan_pid_step(&c, 60.0f, 30.0f));
}

static void test_bumpless_pure_p_keeps_bias(void)
{
    fan_pid_t c;
    fan_pid_init(&c, 2.0f, 0.0f, 0.0f, TS);
    fan_pid_bumpless(&c, 55.0f, 40.0f, 35.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 55.0f, fan_pid_step(&c, 40.0f, 35.0f));
}

static void test_set_gains_keeps_u_continuous(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    plant_t p = plant(K_PL, TAU_PL);
    (void)run_loop(&c, &p, 70.0f, 30); /* mid-transient: e != 0, i != 0 */

    float sp = 70.0f;
    float y  = p.y;
    (void)fan_pid_step(&c, sp, y);

    fan_pid_t same = c;
    fan_pid_t chg  = c;
    fan_pid_set_gains(&chg, 2.5f, 0.8f, 0.0f);
    float u_same = fan_pid_step(&same, sp, y);
    float u_chg  = fan_pid_step(&chg, sp, y);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, u_same, u_chg);
    TEST_ASSERT_EQUAL_FLOAT(2.5f, chg.kp);
    TEST_ASSERT_EQUAL_FLOAT(0.8f, chg.ti_s);
}

static void test_set_gains_after_bumpless(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.0f, TS);
    fan_pid_bumpless(&c, 42.0f, 50.0f, 45.0f);
    fan_pid_set_gains(&c, 3.0f, 2.0f, 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 42.0f, fan_pid_step(&c, 50.0f, 45.0f));
}

static void test_derivative_on_measurement_no_setpoint_kick(void)
{
    fan_pid_t c;
    fan_pid_init(&c, 1.0f, 0.0f, 1.0f, TS);
    float u0 = fan_pid_step(&c, 20.0f, 0.0f);
    float u1 = fan_pid_step(&c, 80.0f, 0.0f); /* setpoint step, y unchanged */
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 20.0f, u0);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 80.0f, u1); /* only P moved */
    float u2 = fan_pid_step(&c, 80.0f, 10.0f);  /* measurement jump: D pushes down */
    TEST_ASSERT_TRUE(u2 < 70.0f);
}

static void test_pid_nan_inputs(void)
{
    fan_pid_t c;
    fan_pid_init(&c, KP, TI, 0.2f, TS);
    (void)fan_pid_step(&c, 50.0f, 40.0f);
    float u = fan_pid_step(&c, NAN, NAN);
    TEST_ASSERT_FALSE(isnan(u));
    TEST_ASSERT_FALSE(isnan(c.i));
    TEST_ASSERT_FALSE(isnan(c.d));
    TEST_ASSERT_EQUAL_FLOAT(40.0f, c.y_prev); /* NaN y holds the last measurement */
    u = fan_pid_step(&c, INFINITY, -INFINITY);
    TEST_ASSERT_FALSE(isnan(u));
    TEST_ASSERT_TRUE((u >= 0.0f) && (u <= 100.0f));

    fan_pid_t g;
    fan_pid_init(&g, NAN, NAN, NAN, NAN);
    TEST_ASSERT_FALSE(isnan(fan_pid_step(&g, 50.0f, 10.0f)));
    fan_pid_bumpless(&c, NAN, NAN, NAN);
    TEST_ASSERT_FALSE(isnan(fan_pid_step(&c, 50.0f, 40.0f)));
    fan_pid_set_gains(&c, NAN, NAN, NAN);
    TEST_ASSERT_FALSE(isnan(fan_pid_step(&c, 50.0f, 40.0f)));

    fan_pid_init(NULL, 1, 1, 1, 1); /* must not crash */
    fan_pid_set_gains(NULL, 1, 1, 1);
    fan_pid_bumpless(NULL, 1, 1, 1);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, fan_pid_step(NULL, 1, 1));
}

/* ---- Supervisor ------------------------------------------------------------------------------ */

static fan_sup_t sup_at(float drv, uint32_t now)
{
    fan_sup_t s;
    fan_sup_init(&s, LVL, DOWN, UP, RMIN);
    (void)fan_sup_step(&s, drv, now, TS);
    return s;
}

static void test_sup_normal_follows_driver(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_NORMAL, s.state);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, s.ref_eff);
    TEST_ASSERT_EQUAL_FLOAT(63.0f, fan_sup_step(&s, 63.0f, 50, TS));
}

static void test_sup_full_cycle(void)
{
    uint32_t  now = 1000;
    fan_sup_t s   = sup_at(100.0f, now);
    fan_sup_alert(&s, now, 3000);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_BRAKE, s.state);
    TEST_ASSERT_EQUAL_UINT32(4000u, s.hold_until_ms);

    /* Ramp down exactly DOWN * TS = 2 % per step, from 100 to 30: 35 steps. */
    float prev = s.ref_eff;
    int   k;
    for (k = 1; k <= 35; k++)
    {
        now += 50;
        float r = fan_sup_step(&s, 100.0f, now, TS);
        TEST_ASSERT_FLOAT_WITHIN(1e-3f, DOWN * TS, prev - r);
        prev = r;
        if (s.state != FAN_SUP_BRAKE)
        {
            break;
        }
    }
    TEST_ASSERT_EQUAL_INT(35, k);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    TEST_ASSERT_EQUAL_FLOAT(LVL, s.ref_eff);

    /* Stops at the level and holds until alert time + hold_ms (4000). */
    while (now + 50 < 4000u)
    {
        now += 50;
        TEST_ASSERT_EQUAL_FLOAT(LVL, fan_sup_step(&s, 100.0f, now, TS));
        TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    }
    now = 4000;
    (void)fan_sup_step(&s, 100.0f, now, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);

    /* Ramp up UP * TS = 1 % per step to the driver reference, then NORMAL. */
    prev  = s.ref_eff;
    int n = 0;
    while (s.state == FAN_SUP_RECOVER && n < 1000)
    {
        now += 50;
        float r = fan_sup_step(&s, 100.0f, now, TS);
        if (s.state == FAN_SUP_RECOVER)
        {
            TEST_ASSERT_FLOAT_WITHIN(1e-3f, UP * TS, r - prev);
        }
        prev = r;
        n++;
    }
    TEST_ASSERT_EQUAL_INT(FAN_SUP_NORMAL, s.state);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, s.ref_eff);
    TEST_ASSERT_INT_WITHIN(1, 70, n);
}

static void test_sup_alert_during_recover_goes_to_brake(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    fan_sup_alert(&s, 0, 100);
    for (uint32_t t = 50; t <= 2000; t += 50)
    {
        (void)fan_sup_step(&s, 100.0f, t, TS);
    }
    (void)fan_sup_step(&s, 100.0f, 2050, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);
    float r = s.ref_eff;
    fan_sup_alert(&s, 2100, 3000);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_BRAKE, s.state);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, r - (DOWN * TS), fan_sup_step(&s, 100.0f, 2100, TS));
}

static void test_sup_alert_below_level_goes_to_hold(void)
{
    fan_sup_t s = sup_at(28.0f, 0);
    fan_sup_alert(&s, 0, 3000);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    TEST_ASSERT_EQUAL_FLOAT(28.0f, fan_sup_step(&s, 28.0f, 50, TS)); /* driver below level wins */
}

static void test_sup_clear_from_hold_and_brake(void)
{
    fan_sup_t s = sup_at(20.0f, 0);
    fan_sup_alert(&s, 0, 5000);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    fan_sup_clear(&s);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);

    s = sup_at(100.0f, 0);
    fan_sup_alert(&s, 0, 5000);
    fan_sup_clear(&s);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);

    s = sup_at(100.0f, 0);
    fan_sup_clear(&s); /* NORMAL stays NORMAL */
    TEST_ASSERT_EQUAL_INT(FAN_SUP_NORMAL, s.state);
}

static void test_sup_new_alert_in_brake_extends_without_restarting_ramp(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    fan_sup_alert(&s, 0, 3000);
    for (uint32_t t = 50; t <= 250; t += 50)
    {
        (void)fan_sup_step(&s, 100.0f, t, TS);
    }
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 90.0f, s.ref_eff);
    fan_sup_alert(&s, 300, 3000);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_BRAKE, s.state);
    TEST_ASSERT_EQUAL_UINT32(3300u, s.hold_until_ms);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 88.0f, fan_sup_step(&s, 100.0f, 300, TS));
}

static void test_sup_new_alert_in_hold_extends(void)
{
    fan_sup_t s = sup_at(20.0f, 0);
    fan_sup_alert(&s, 0, 1000);
    (void)fan_sup_step(&s, 100.0f, 900, TS);
    fan_sup_alert(&s, 900, 1000);
    TEST_ASSERT_EQUAL_UINT32(1900u, s.hold_until_ms);
    (void)fan_sup_step(&s, 100.0f, 1500, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    (void)fan_sup_step(&s, 100.0f, 1900, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);
}

static void test_sup_recover_driver_below_wins_at_once(void)
{
    fan_sup_t s = sup_at(20.0f, 0);
    fan_sup_alert(&s, 0, 100);
    (void)fan_sup_step(&s, 100.0f, 200, TS); /* HOLD expired -> RECOVER */
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);
    (void)fan_sup_step(&s, 100.0f, 250, TS);
    (void)fan_sup_step(&s, 100.0f, 300, TS);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 32.0f, s.ref_eff);
    TEST_ASSERT_EQUAL_FLOAT(26.0f, fan_sup_step(&s, 26.0f, 350, TS));
    TEST_ASSERT_EQUAL_INT(FAN_SUP_NORMAL, s.state);
}

static void test_sup_brake_follows_lower_driver(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    fan_sup_alert(&s, 0, 3000);
    TEST_ASSERT_EQUAL_FLOAT(60.0f, fan_sup_step(&s, 60.0f, 50, TS)); /* driver below the ramp */
    TEST_ASSERT_EQUAL_INT(FAN_SUP_BRAKE, s.state);
    TEST_ASSERT_EQUAL_FLOAT(26.0f, fan_sup_step(&s, 26.0f, 100, TS)); /* below the level: HOLD at the driver */
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    TEST_ASSERT_EQUAL_FLOAT(LVL, fan_sup_step(&s, 100.0f, 150, TS)); /* HOLD never above the level */
}

static void test_sup_hold_expired_during_ramp_goes_to_recover(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    fan_sup_alert(&s, 0, 500); /* shorter than the 1.75 s ramp */
    uint32_t t = 0;
    while (s.state == FAN_SUP_BRAKE)
    {
        t += 50;
        (void)fan_sup_step(&s, 100.0f, t, TS);
    }
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);
    TEST_ASSERT_EQUAL_FLOAT(LVL, s.ref_eff); /* the ramp finished first */
}

static void test_sup_hold_until_wraps(void)
{
    uint32_t  now = 0xFFFFF000u;
    fan_sup_t s   = sup_at(20.0f, now);
    fan_sup_alert(&s, now, 0x2000u);
    TEST_ASSERT_EQUAL_UINT32(0x00001000u, s.hold_until_ms);
    (void)fan_sup_step(&s, 100.0f, 0xFFFFFF00u, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    (void)fan_sup_step(&s, 100.0f, 0x00000FFFu, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_HOLD, s.state);
    (void)fan_sup_step(&s, 100.0f, 0x00001000u, TS);
    TEST_ASSERT_EQUAL_INT(FAN_SUP_RECOVER, s.state);
}

static void test_sup_level_never_below_ref_min(void)
{
    fan_sup_t s;
    fan_sup_init(&s, 10.0f, DOWN, UP, RMIN);
    TEST_ASSERT_EQUAL_FLOAT(RMIN, s.brake_level_pct);
}

static void test_sup_nan_inputs(void)
{
    fan_sup_t s = sup_at(100.0f, 0);
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_sup_step(&s, NAN, 50, TS)); /* NaN driver -> ref_min */
    fan_sup_alert(&s, 100, 3000);
    float r = fan_sup_step(&s, 100.0f, 150, NAN); /* NaN dt: no movement */
    TEST_ASSERT_FALSE(isnan(r));
    TEST_ASSERT_FALSE(isnan(fan_sup_step(&s, NAN, 200, TS)));

    fan_sup_t g;
    fan_sup_init(&g, NAN, NAN, NAN, NAN);
    TEST_ASSERT_FALSE(isnan(fan_sup_step(&g, 50.0f, 0, TS)));

    fan_sup_init(NULL, 1, 1, 1, 1); /* must not crash */
    fan_sup_alert(NULL, 0, 0);
    fan_sup_clear(NULL);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, fan_sup_step(NULL, 1, 0, TS));
}

/* ---- Driver reference ------------------------------------------------------------------------ */

static void test_driver_ref(void)
{
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_driver_ref(0.0f, 0.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_driver_ref(100.0f, 0.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_driver_ref(100.0f, 100.0f, RMIN));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 25.0f + (75.0f * 0.5f * 0.5f), fan_driver_ref(50.0f, 50.0f, RMIN));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 43.75f, fan_driver_ref(50.0f, 50.0f, RMIN));
}

static void test_driver_ref_invalid_inputs(void)
{
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_driver_ref(NAN, 0.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_driver_ref(100.0f, NAN, RMIN)); /* NaN brake = no brake */
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_driver_ref(250.0f, -10.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_driver_ref(-5.0f, 0.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(RMIN, fan_driver_ref(100.0f, 300.0f, RMIN));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, fan_driver_ref(0.0f, 0.0f, NAN));
    TEST_ASSERT_EQUAL_FLOAT(100.0f, fan_driver_ref(0.0f, 0.0f, 150.0f));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_defaults);
    RUN_TEST(test_pure_p_steady_state_error);
    RUN_TEST(test_pi_removes_steady_state_error);
    RUN_TEST(test_pid_with_derivative_still_converges);
    RUN_TEST(test_output_is_clamped);
    RUN_TEST(test_anti_windup_freezes_integral_while_saturated);
    RUN_TEST(test_without_anti_windup_integral_grows);
    RUN_TEST(test_anti_windup_recovers_faster);
    RUN_TEST(test_bumpless_first_step_matches);
    RUN_TEST(test_bumpless_pure_p_keeps_bias);
    RUN_TEST(test_set_gains_keeps_u_continuous);
    RUN_TEST(test_set_gains_after_bumpless);
    RUN_TEST(test_derivative_on_measurement_no_setpoint_kick);
    RUN_TEST(test_pid_nan_inputs);
    RUN_TEST(test_sup_normal_follows_driver);
    RUN_TEST(test_sup_full_cycle);
    RUN_TEST(test_sup_alert_during_recover_goes_to_brake);
    RUN_TEST(test_sup_alert_below_level_goes_to_hold);
    RUN_TEST(test_sup_clear_from_hold_and_brake);
    RUN_TEST(test_sup_new_alert_in_brake_extends_without_restarting_ramp);
    RUN_TEST(test_sup_new_alert_in_hold_extends);
    RUN_TEST(test_sup_recover_driver_below_wins_at_once);
    RUN_TEST(test_sup_brake_follows_lower_driver);
    RUN_TEST(test_sup_hold_expired_during_ramp_goes_to_recover);
    RUN_TEST(test_sup_hold_until_wraps);
    RUN_TEST(test_sup_level_never_below_ref_min);
    RUN_TEST(test_sup_nan_inputs);
    RUN_TEST(test_driver_ref);
    RUN_TEST(test_driver_ref_invalid_inputs);
    return UNITY_END();
}
