/**
 * @file test_speed_model.c
 * @brief Unity tests for firmware/common speed_model (decision D1).
 */
#include <math.h>

#include "unity.h"

#include "speed_model.h"

#define DT 0.05f /* 20 Hz */

void setUp(void) {}
void tearDown(void) {}

static speed_model_t fresh(void)
{
    speed_model_t m;
    speed_model_init(&m, NULL);
    return m;
}

/** Config without drag or rolling: a pure a_max / b_max ramp. */
static speed_model_t ideal(void)
{
    speed_model_config_t c = speed_model_config_default();
    c.drag_per_s           = 0.0f;
    c.roll_kmhps           = 0.0f;
    speed_model_t m;
    speed_model_init(&m, &c);
    return m;
}

static void run(speed_model_t *m, float tps, float brake, float seconds)
{
    int steps = (int)((seconds / DT) + 0.5f);
    for (int i = 0; i < steps; i++)
    {
        speed_model_step(m, tps, brake, DT);
    }
}

static void test_defaults(void)
{
    speed_model_config_t c = speed_model_config_default();
    TEST_ASSERT_EQUAL_FLOAT(200.0f, c.v_max_kmh);
    TEST_ASSERT_EQUAL_FLOAT(8.0f, c.a_max_kmhps);
    TEST_ASSERT_EQUAL_FLOAT(40.0f, c.b_max_kmhps);
}

static void test_starts_at_rest(void)
{
    speed_model_t m = fresh();
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.odo_m);
}

static void test_idle_stays_at_rest(void)
{
    speed_model_t m = fresh();
    run(&m, 0.0f, 0.0f, 10.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.odo_m);
}

static void test_throttle_accelerates_at_a_max(void)
{
    speed_model_t m = ideal();
    run(&m, 100.0f, 0.0f, 5.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, m.speed_kmh); /* 8 km/h/s * 5 s */
    /* Half throttle = half the acceleration. */
    speed_model_t h = ideal();
    run(&h, 50.0f, 0.0f, 5.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.0f, h.speed_kmh);
}

static void test_full_throttle_reaches_v_max_and_never_exceeds_it(void)
{
    speed_model_t m = fresh();
    float peak      = 0.0f;
    for (int i = 0; i < (int)(120.0f / DT); i++)
    {
        speed_model_step(&m, 100.0f, 0.0f, DT);
        if (m.speed_kmh > peak)
        {
            peak = m.speed_kmh;
        }
    }
    TEST_ASSERT_EQUAL_FLOAT(200.0f, m.speed_kmh);
    TEST_ASSERT_TRUE(peak <= 200.0f);
}

static void test_full_brake_from_v_max_stops_in_v_max_over_b_max(void)
{
    speed_model_t m = ideal();
    m.speed_kmh     = 200.0f;
    run(&m, 0.0f, 100.0f, 4.9f);
    TEST_ASSERT_TRUE(m.speed_kmh > 0.0f);
    run(&m, 0.0f, 100.0f, 0.2f); /* 5.1 s in total: 200 / 40 = 5 s */
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
}

static void test_full_brake_with_default_drag_stops_a_bit_sooner(void)
{
    speed_model_t m = fresh();
    m.speed_kmh     = 200.0f;
    run(&m, 0.0f, 100.0f, 3.5f);
    TEST_ASSERT_TRUE(m.speed_kmh > 0.0f);
    run(&m, 0.0f, 100.0f, 1.5f); /* 5.0 s in total */
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
}

static void test_brake_overrides_throttle(void)
{
    speed_model_t m = fresh();
    m.speed_kmh     = 100.0f;
    run(&m, 100.0f, 100.0f, 1.0f);
    TEST_ASSERT_TRUE(m.speed_kmh < 100.0f - 30.0f); /* decelerates as without throttle */

    speed_model_t a = ideal();
    speed_model_t b = ideal();
    a.speed_kmh     = 100.0f;
    b.speed_kmh     = 100.0f;
    run(&a, 100.0f, 50.0f, 2.0f);
    run(&b, 0.0f, 50.0f, 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(b.speed_kmh, a.speed_kmh);

    /* At rest with both pedals the car does not move. */
    speed_model_t r = fresh();
    run(&r, 100.0f, 100.0f, 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, r.speed_kmh);
}

static void test_light_brake_below_cut_keeps_throttle(void)
{
    speed_model_t m = ideal();
    run(&m, 100.0f, 4.0f, 5.0f); /* brake 4 % <= cut 5 % */
    /* accel 8 - decel 1.6 = 6.4 km/h/s */
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 32.0f, m.speed_kmh);
}

static void test_speed_never_negative(void)
{
    speed_model_t m = fresh();
    m.speed_kmh     = 3.0f;
    for (int i = 0; i < 400; i++)
    {
        speed_model_step(&m, 0.0f, 100.0f, DT);
        TEST_ASSERT_TRUE(m.speed_kmh >= 0.0f);
    }
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
    /* Coasting with only drag and rolling also ends at 0, not below. */
    speed_model_t c = fresh();
    c.speed_kmh     = 10.0f;
    for (int i = 0; i < 2000; i++)
    {
        speed_model_step(&c, 0.0f, 0.0f, DT);
        TEST_ASSERT_TRUE(c.speed_kmh >= 0.0f);
    }
    TEST_ASSERT_EQUAL_FLOAT(0.0f, c.speed_kmh);
}

static void test_odo_is_monotonic_and_matches_distance(void)
{
    speed_model_t m = ideal();
    float last      = 0.0f;
    for (int i = 0; i < 400; i++) /* 10 s throttle, 10 s brake */
    {
        speed_model_step(&m, 100.0f, 0.0f, DT);
        TEST_ASSERT_TRUE(m.odo_m >= last);
        last = m.odo_m;
    }
    /* 8 km/h/s for 20 s: 0.5 * a * t^2 = 0.5 * (8/3.6) * 400 = 444.4 m */
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 444.4f, m.odo_m);
    for (int i = 0; i < 800; i++)
    {
        speed_model_step(&m, 0.0f, 100.0f, DT);
        TEST_ASSERT_TRUE(m.odo_m >= last);
        last = m.odo_m;
    }
    /* Stopped: the odometer no longer moves. */
    float stopped = m.odo_m;
    run(&m, 0.0f, 0.0f, 5.0f);
    TEST_ASSERT_EQUAL_FLOAT(stopped, m.odo_m);
}

static void test_dt_zero_or_negative_changes_nothing(void)
{
    speed_model_t m = fresh();
    run(&m, 100.0f, 0.0f, 3.0f);
    speed_model_t before = m;
    speed_model_step(&m, 100.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_FLOAT(before.speed_kmh, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(before.odo_m, m.odo_m);
    speed_model_step(&m, 0.0f, 100.0f, -0.05f);
    TEST_ASSERT_EQUAL_FLOAT(before.speed_kmh, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(before.odo_m, m.odo_m);
    speed_model_step(&m, 100.0f, 0.0f, NAN);
    TEST_ASSERT_EQUAL_FLOAT(before.speed_kmh, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(before.odo_m, m.odo_m);
}

static void test_out_of_range_and_nan_inputs(void)
{
    speed_model_t a = ideal();
    speed_model_t b = ideal();
    run(&a, 250.0f, -10.0f, 2.0f); /* clamped to 100 % / 0 % */
    run(&b, 100.0f, 0.0f, 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(b.speed_kmh, a.speed_kmh);

    speed_model_t n = ideal();
    run(&n, NAN, NAN, 2.0f); /* NaN counts as 0 */
    TEST_ASSERT_EQUAL_FLOAT(0.0f, n.speed_kmh);
}

static void test_init_and_null_handling(void)
{
    speed_model_t m = fresh();
    run(&m, 100.0f, 0.0f, 3.0f);
    speed_model_init(&m, NULL);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.speed_kmh);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.odo_m);

    speed_model_config_t bad = speed_model_config_default();
    bad.v_max_kmh            = 0.0f;
    speed_model_init(&m, &bad);
    TEST_ASSERT_EQUAL_FLOAT(200.0f, m.cfg.v_max_kmh);

    speed_model_init(NULL, NULL); /* must not crash */
    speed_model_step(NULL, 50.0f, 0.0f, DT);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults);
    RUN_TEST(test_starts_at_rest);
    RUN_TEST(test_idle_stays_at_rest);
    RUN_TEST(test_throttle_accelerates_at_a_max);
    RUN_TEST(test_full_throttle_reaches_v_max_and_never_exceeds_it);
    RUN_TEST(test_full_brake_from_v_max_stops_in_v_max_over_b_max);
    RUN_TEST(test_full_brake_with_default_drag_stops_a_bit_sooner);
    RUN_TEST(test_brake_overrides_throttle);
    RUN_TEST(test_light_brake_below_cut_keeps_throttle);
    RUN_TEST(test_speed_never_negative);
    RUN_TEST(test_odo_is_monotonic_and_matches_distance);
    RUN_TEST(test_dt_zero_or_negative_changes_nothing);
    RUN_TEST(test_out_of_range_and_nan_inputs);
    RUN_TEST(test_init_and_null_handling);
    return UNITY_END();
}
