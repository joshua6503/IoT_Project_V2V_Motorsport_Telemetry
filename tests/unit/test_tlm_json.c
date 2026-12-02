/**
 * @file test_tlm_json.c
 * @brief Unity tests for firmware/common tlm_json: golden strings for the MQTT payloads
 *        of interfaces/mqtt-topics.md (telemetry, alert, status).
 */
#include <math.h>
#include <string.h>

#include "unity.h"

#include "tlm_json.h"

#define NODE "rw612-a"

void setUp(void) {}
void tearDown(void) {}

static tlm_json_telemetry_t nominal(void)
{
    tlm_json_telemetry_t t = {0};
    t.node_id              = NODE;
    t.ts_ms                = 123456u;
    t.seq                  = 812u;
    t.brake_pct            = 42.34f;
    t.temp_valid           = true;
    t.temp_c               = 36.8f;
    t.dist_valid           = true;
    t.distance_cm          = 250.0f;
    return t;
}

/* ------------------------------------------------------------------------- */
/* telemetry                                                                 */
/* ------------------------------------------------------------------------- */

static void test_telemetry_nominal_without_optionals(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    const char *want =
        "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":36.8,\"distance_cm\":250.0}";
    int n = tlm_json_telemetry(buf, sizeof buf, &t);
    TEST_ASSERT_EQUAL_INT((int)strlen(want), n);
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_telemetry_with_tps_and_sensor_ok(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.has_tps              = true;
    t.tps_pct              = 7.0f;
    t.has_sensor_ok        = true;
    t.sensor_ok            = 7u;
    const char *want = "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":36.8,"
                       "\"distance_cm\":250.0,\"tps_pct\":7.0,\"sensor_ok\":7}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want), tlm_json_telemetry(buf, sizeof buf, &t));
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_telemetry_with_speed_and_odo(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.has_tps              = true;
    t.tps_pct              = 7.0f;
    t.has_sensor_ok        = true;
    t.sensor_ok            = 7u;
    t.has_speed            = true;
    t.speed_kmh            = 87.46f;
    t.has_odo              = true;
    t.odo_m                = 1234.56f;
    const char *want = "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":36.8,"
                       "\"distance_cm\":250.0,\"tps_pct\":7.0,\"sensor_ok\":7,\"speed_kmh\":87.5,\"odo_m\":1234.6}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want), tlm_json_telemetry(buf, sizeof buf, &t));
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_telemetry_speed_only_and_odo_only(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.has_speed            = true;
    t.speed_kmh            = 0.0f;
    const char *want_speed = "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":36.8,"
                             "\"distance_cm\":250.0,\"speed_kmh\":0.0}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want_speed), tlm_json_telemetry(buf, sizeof buf, &t));
    TEST_ASSERT_EQUAL_STRING(want_speed, buf);

    t           = nominal();
    t.has_odo   = true;
    t.odo_m     = 5.0f;
    const char *want_odo = "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":36.8,"
                           "\"distance_cm\":250.0,\"odo_m\":5.0}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want_odo), tlm_json_telemetry(buf, sizeof buf, &t));
    TEST_ASSERT_EQUAL_STRING(want_odo, buf);
}

static void test_telemetry_speed_and_odo_never_negative_or_nan(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.has_speed            = true;
    t.speed_kmh            = -3.2f;
    t.has_odo              = true;
    t.odo_m                = NAN;
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"speed_kmh\":0.0,\"odo_m\":0.0}"));
    t.speed_kmh = INFINITY;
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"speed_kmh\":0.0,"));
}

static void test_telemetry_speed_and_odo_absent_by_default(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal(); /* has_speed and has_odo stay false */
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NULL(strstr(buf, "speed_kmh"));
    TEST_ASSERT_NULL(strstr(buf, "odo_m"));
}

static void test_telemetry_null_on_sensor_fault(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.temp_valid           = false;
    t.dist_valid           = false;
    const char *want       = "{\"node_id\":\"rw612-a\",\"ts_ms\":123456,\"seq\":812,\"brake_pct\":42.3,\"temp_c\":null,"
                             "\"distance_cm\":null}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want), tlm_json_telemetry(buf, sizeof buf, &t));
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_telemetry_nan_values_become_null_or_zero(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.temp_c               = NAN;
    t.distance_cm          = INFINITY;
    t.brake_pct            = NAN;
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"brake_pct\":0.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"temp_c\":null"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"distance_cm\":null"));
}

static void test_telemetry_negative_and_rounding(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.temp_c               = -5.26f;  /* -> -5.3 */
    t.distance_cm          = 99.96f;  /* -> 100.0 (carry) */
    t.brake_pct            = 0.04f;   /* -> 0.0 */
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"temp_c\":-5.3"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"distance_cm\":100.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"brake_pct\":0.0,"));
}

static void test_telemetry_small_negative_has_no_minus_zero(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.temp_c               = -0.04f;
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"temp_c\":0.0"));
    TEST_ASSERT_NULL(strstr(buf, "-0.0"));
}

static void test_telemetry_extreme_values_do_not_overflow(void)
{
    char buf[256];
    tlm_json_telemetry_t t = nominal();
    t.ts_ms                = 0xFFFFFFFFu;
    t.seq                  = 0xFFFFFFFFu;
    t.distance_cm          = 3.0e38f;
    t.temp_c               = -3.0e38f;
    TEST_ASSERT_TRUE(tlm_json_telemetry(buf, sizeof buf, &t) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"ts_ms\":4294967295,\"seq\":4294967295"));
}

static void test_telemetry_fits_the_mqtt_ring_buffer(void)
{
    /* Worst case must stay well below MQTT_OUTPUT_RINGBUF_SIZE (1024, see rw612-node README). */
    char buf[512];
    tlm_json_telemetry_t t = nominal();
    t.ts_ms                = 0xFFFFFFFFu;
    t.seq                  = 0xFFFFFFFFu;
    t.brake_pct            = 100.0f;
    t.temp_c               = -40.0f;
    t.distance_cm          = 400.0f;
    t.has_tps              = true;
    t.tps_pct              = 100.0f;
    t.has_sensor_ok        = true;
    t.sensor_ok            = 255u;
    int n                  = tlm_json_telemetry(buf, sizeof buf, &t);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < 220);
    TEST_ASSERT_EQUAL_INT((int)strlen(buf), n);
}

static void test_telemetry_with_all_fields_fits_the_mqtt_ring_buffer(void)
{
    char buf[512];
    tlm_json_telemetry_t t = nominal();
    t.ts_ms                = 0xFFFFFFFFu;
    t.seq                  = 0xFFFFFFFFu;
    t.brake_pct            = 100.0f;
    t.temp_c               = -40.0f;
    t.distance_cm          = 400.0f;
    t.has_tps              = true;
    t.tps_pct              = 100.0f;
    t.has_sensor_ok        = true;
    t.sensor_ok            = 255u;
    t.has_speed            = true;
    t.speed_kmh            = 200.0f;
    t.has_odo              = true;
    t.odo_m                = 1.0e12f; /* clamped by the formatter */
    int n                  = tlm_json_telemetry(buf, sizeof buf, &t);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < 260);
    TEST_ASSERT_EQUAL_INT((int)strlen(buf), n);
}

/* ------------------------------------------------------------------------- */
/* alert                                                                     */
/* ------------------------------------------------------------------------- */

static void test_alert_hard_brake_critical(void)
{
    char buf[128];
    const char *want = "{\"node_id\":\"rw612-a\",\"ts_ms\":123789,\"seq\":17,\"alert_type\":\"hard_brake\","
                       "\"severity\":\"critical\"}";
    TEST_ASSERT_EQUAL_INT((int)strlen(want),
                          tlm_json_alert(buf, sizeof buf, NODE, 123789u, 17u, V2V_ALERT_HARD_BRAKE, V2V_SEVERITY_CRITICAL));
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_alert_every_type_and_severity(void)
{
    char buf[128];
    TEST_ASSERT_TRUE(tlm_json_alert(buf, sizeof buf, NODE, 1u, 0u, V2V_ALERT_OBSTACLE, V2V_SEVERITY_WARNING) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"alert_type\":\"obstacle\",\"severity\":\"warning\""));
    TEST_ASSERT_TRUE(tlm_json_alert(buf, sizeof buf, NODE, 1u, 65535u, V2V_ALERT_OVERTEMP, V2V_SEVERITY_INFO) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"seq\":65535,\"alert_type\":\"overtemp\",\"severity\":\"info\""));
    TEST_ASSERT_TRUE(tlm_json_alert(buf, sizeof buf, NODE, 1u, 1u, V2V_ALERT_MANUAL, V2V_SEVERITY_CRITICAL) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"alert_type\":\"manual\""));
}

static void test_alert_none_or_unknown_is_rejected(void)
{
    char buf[128] = "x";
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_alert(buf, sizeof buf, NODE, 1u, 1u, V2V_ALERT_NONE, V2V_SEVERITY_INFO));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_alert(buf, sizeof buf, NODE, 1u, 1u, (v2v_alert_type_t)9, V2V_SEVERITY_INFO));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_alert(buf, sizeof buf, NODE, 1u, 1u, V2V_ALERT_OBSTACLE, (v2v_severity_t)9));
}

/* ------------------------------------------------------------------------- */
/* status                                                                    */
/* ------------------------------------------------------------------------- */

static void test_status_online_offline(void)
{
    char buf[64];
    const char *on  = "{\"node_id\":\"rw612-a\",\"state\":\"online\"}";
    const char *off = "{\"node_id\":\"rw612-a\",\"state\":\"offline\"}";
    TEST_ASSERT_EQUAL_INT((int)strlen(on), tlm_json_status(buf, sizeof buf, NODE, true));
    TEST_ASSERT_EQUAL_STRING(on, buf);
    TEST_ASSERT_EQUAL_INT((int)strlen(off), tlm_json_status(buf, sizeof buf, NODE, false));
    TEST_ASSERT_EQUAL_STRING(off, buf);
}

/* ------------------------------------------------------------------------- */
/* Safety: truncation, NULLs, node_id validation                              */
/* ------------------------------------------------------------------------- */

static void test_truncation_returns_minus_one_and_never_writes_past_n(void)
{
    /* Every n below strlen + 1 must fail without a write past n. */
    const size_t len = strlen("{\"node_id\":\"rw612-a\",\"state\":\"online\"}");
    for (size_t n = 0u; n <= (len + 1u); n++)
    {
        char guarded[64];
        memset(guarded, 0x5A, sizeof guarded);
        int r = tlm_json_status(guarded, n, NODE, true);
        if (n >= (len + 1u))
        {
            TEST_ASSERT_EQUAL_INT((int)len, r);
        }
        else
        {
            TEST_ASSERT_EQUAL_INT(-1, r);
            if (n > 0u)
            {
                TEST_ASSERT_EQUAL_CHAR('\0', guarded[0]); /* empty string, never a half payload */
            }
        }
        for (size_t i = n; i < sizeof guarded; i++)
        {
            TEST_ASSERT_EQUAL_HEX8(0x5A, (unsigned char)guarded[i]);
        }
    }
}

static void test_telemetry_truncation_never_writes_past_n(void)
{
    tlm_json_telemetry_t t = nominal();
    char big[256];
    int full = tlm_json_telemetry(big, sizeof big, &t);
    TEST_ASSERT_TRUE(full > 0);
    for (size_t n = 1u; n < (size_t)full + 1u; n++)
    {
        char guarded[256];
        memset(guarded, 0x5A, sizeof guarded);
        TEST_ASSERT_EQUAL_INT(-1, tlm_json_telemetry(guarded, n, &t));
        TEST_ASSERT_EQUAL_CHAR('\0', guarded[0]);
        for (size_t i = n; i < sizeof guarded; i++)
        {
            TEST_ASSERT_EQUAL_HEX8(0x5A, (unsigned char)guarded[i]);
        }
    }
}

static void test_null_arguments(void)
{
    char buf[64];
    tlm_json_telemetry_t t = nominal();
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_telemetry(NULL, 64u, &t));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_telemetry(buf, sizeof buf, NULL));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(NULL, 64u, NODE, true));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, NULL, true));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_alert(NULL, 64u, NODE, 1u, 1u, V2V_ALERT_OBSTACLE, V2V_SEVERITY_INFO));
}

static void test_node_id_must_match_schema_pattern(void)
{
    char buf[128];
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, "", true));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, "RW612", true));        /* uppercase */
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, "a\"b", true));         /* quote would break JSON */
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, "a b", true));
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_status(buf, sizeof buf, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", true)); /* 33 */
    TEST_ASSERT_TRUE(tlm_json_status(buf, sizeof buf, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", true) > 0);       /* 32 */
    TEST_ASSERT_TRUE(tlm_json_status(buf, sizeof buf, "esp32-b", true) > 0);
}

/* ------------------------------------------------------------------------- */
/* per-sensor value: plain decimal text or "null" (topics v2v/{node_id}/sensor/..) */
/* ------------------------------------------------------------------------- */

static void check_value1(bool valid, float x, const char *want)
{
    char buf[16];
    TEST_ASSERT_EQUAL_INT((int)strlen(want), tlm_json_value1(buf, sizeof buf, valid, x));
    TEST_ASSERT_EQUAL_STRING(want, buf);
}

static void test_value1_one_decimal(void)
{
    check_value1(true, 42.5f, "42.5");
    check_value1(true, 250.0f, "250.0");
    check_value1(true, 500.0f, "500.0"); /* HC-SR04 out of range is valid (DEC-008): a number, not null */
    check_value1(true, 0.0f, "0.0");
    check_value1(true, 36.86f, "36.9");
    check_value1(true, 99.96f, "100.0"); /* carry */
}

static void test_value1_negative_and_no_minus_zero(void)
{
    check_value1(true, -5.25f, "-5.3");
    check_value1(true, -0.04f, "0.0");
    check_value1(true, -0.0f, "0.0");
}

static void test_value1_null_on_fault_or_non_finite(void)
{
    check_value1(false, 42.5f, "null");
    check_value1(false, NAN, "null");
    check_value1(true, NAN, "null");
    check_value1(true, INFINITY, "null");
    check_value1(true, -INFINITY, "null");
}

static void test_value1_extreme_is_clamped(void)
{
    /* FIXED1_MAX 99999999.0f is not representable in float and rounds to 1e8; same as the telemetry numbers. */
    check_value1(true, 3.0e38f, "100000000.0");
    check_value1(true, -3.0e38f, "-100000000.0");
}

static void test_value1_truncation_and_nulls(void)
{
    char buf[16];
    TEST_ASSERT_EQUAL_INT(4, tlm_json_value1(buf, 5u, true, 42.5f)); /* exact fit with the NUL */
    TEST_ASSERT_EQUAL_STRING("42.5", buf);
    TEST_ASSERT_EQUAL_INT(4, tlm_json_value1(buf, 5u, false, 0.0f));
    TEST_ASSERT_EQUAL_STRING("null", buf);

    for (size_t n = 1u; n < 5u; n++) /* one byte short or less: -1, empty string, no write past n */
    {
        char guarded[16];
        memset(guarded, 0x5A, sizeof guarded);
        TEST_ASSERT_EQUAL_INT(-1, tlm_json_value1(guarded, n, true, 42.5f));
        TEST_ASSERT_EQUAL_CHAR('\0', guarded[0]);
        for (size_t i = n; i < sizeof guarded; i++)
        {
            TEST_ASSERT_EQUAL_HEX8(0x5A, (unsigned char)guarded[i]);
        }
        memset(guarded, 0x5A, sizeof guarded);
        TEST_ASSERT_EQUAL_INT(-1, tlm_json_value1(guarded, n, false, 0.0f));
        TEST_ASSERT_EQUAL_CHAR('\0', guarded[0]);
        for (size_t i = n; i < sizeof guarded; i++)
        {
            TEST_ASSERT_EQUAL_HEX8(0x5A, (unsigned char)guarded[i]);
        }
    }

    char untouched[4] = {'x', 'x', 'x', 'x'};
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_value1(untouched, 0u, true, 1.0f));
    TEST_ASSERT_EQUAL_CHAR('x', untouched[0]);
    TEST_ASSERT_EQUAL_INT(-1, tlm_json_value1(NULL, 16u, true, 1.0f));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_value1_one_decimal);
    RUN_TEST(test_value1_negative_and_no_minus_zero);
    RUN_TEST(test_value1_null_on_fault_or_non_finite);
    RUN_TEST(test_value1_extreme_is_clamped);
    RUN_TEST(test_value1_truncation_and_nulls);
    RUN_TEST(test_telemetry_nominal_without_optionals);
    RUN_TEST(test_telemetry_with_tps_and_sensor_ok);
    RUN_TEST(test_telemetry_with_speed_and_odo);
    RUN_TEST(test_telemetry_speed_only_and_odo_only);
    RUN_TEST(test_telemetry_speed_and_odo_never_negative_or_nan);
    RUN_TEST(test_telemetry_speed_and_odo_absent_by_default);
    RUN_TEST(test_telemetry_with_all_fields_fits_the_mqtt_ring_buffer);
    RUN_TEST(test_telemetry_null_on_sensor_fault);
    RUN_TEST(test_telemetry_nan_values_become_null_or_zero);
    RUN_TEST(test_telemetry_negative_and_rounding);
    RUN_TEST(test_telemetry_small_negative_has_no_minus_zero);
    RUN_TEST(test_telemetry_extreme_values_do_not_overflow);
    RUN_TEST(test_telemetry_fits_the_mqtt_ring_buffer);
    RUN_TEST(test_alert_hard_brake_critical);
    RUN_TEST(test_alert_every_type_and_severity);
    RUN_TEST(test_alert_none_or_unknown_is_rejected);
    RUN_TEST(test_status_online_offline);
    RUN_TEST(test_truncation_returns_minus_one_and_never_writes_past_n);
    RUN_TEST(test_telemetry_truncation_never_writes_past_n);
    RUN_TEST(test_null_arguments);
    RUN_TEST(test_node_id_must_match_schema_pattern);
    return UNITY_END();
}
