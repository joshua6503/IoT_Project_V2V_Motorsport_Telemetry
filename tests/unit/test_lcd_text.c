/**
 * @file test_lcd_text.c
 * @brief Unity tests for firmware/common lcd_text: 16x2 line formats, clamping, fixed width and
 *        changed-run detection.
 */
#include <string.h>

#include "unity.h"

#include "lcd_text.h"

void setUp(void) {}
void tearDown(void) {}

static lcd_dash_t dash(void)
{
    lcd_dash_t d = {0};
    d.alert_type = V2V_ALERT_NONE;
    return d;
}

static void assert_line_ok(const char *s)
{
    TEST_ASSERT_EQUAL_size_t(LCD_TEXT_COLS, strlen(s));
    for (size_t i = 0u; i < LCD_TEXT_COLS; i++)
    {
        TEST_ASSERT_TRUE_MESSAGE((s[i] >= 0x20) && (s[i] <= 0x7D), s); /* printable, no '~' / DEL */
    }
}

/* ------------------------------------------------------------------------- */
/* line 1: speed                                                             */
/* ------------------------------------------------------------------------- */

static void test_line1_speed(void)
{
    char s[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.speed_valid = true;
    d.speed_kmh   = 123.0f;
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL  123 km/h   ", s);

    d.speed_kmh = 7.4f;
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL    7 km/h   ", s);

    d.speed_kmh = 87.5f;
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL   88 km/h   ", s);
}

static void test_line1_invalid_and_clamped(void)
{
    char s[LCD_TEXT_BUF];
    lcd_dash_t d = dash();
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL  --- km/h   ", s);

    d.speed_valid = true;
    d.speed_kmh   = 5000.0f;
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL  999 km/h   ", s);

    d.speed_kmh = -3.0f;
    lcd_text_line1(s, &d);
    TEST_ASSERT_EQUAL_STRING("VEL    0 km/h   ", s);

    lcd_text_line1(s, NULL);
    TEST_ASSERT_EQUAL_STRING("VEL  --- km/h   ", s);
}

/* ------------------------------------------------------------------------- */
/* line 2: TPS, brake, alert                                                 */
/* ------------------------------------------------------------------------- */

static void test_line2_values_and_alerts(void)
{
    char s[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.tps_valid   = true;
    d.tps_pct     = 44.6f;
    d.brake_valid = true;
    d.brake_pct   = 12.2f;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T45  B12  OK    ", s);

    d.alert_type = V2V_ALERT_HARD_BRAKE;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T45  B12  HBRAKE", s);

    d.tps_pct   = 100.0f;
    d.brake_pct = 100.0f;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T100 B100 HBRAKE", s);
}

static void test_line2_invalid_and_clamped(void)
{
    char s[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.brake_valid = true;
    d.brake_pct   = -4.0f;
    d.alert_type  = V2V_ALERT_OBSTACLE;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T--  B0   OBSTCL", s);

    d.tps_valid = true;
    d.tps_pct   = 250.0f;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T100 B0   OBSTCL", s);
}

static void test_alert_names_fit(void)
{
    static const v2v_alert_type_t all[] = {V2V_ALERT_NONE, V2V_ALERT_MANUAL, V2V_ALERT_HARD_BRAKE, V2V_ALERT_OBSTACLE,
                                           V2V_ALERT_OVERTEMP, (v2v_alert_type_t)0x7F};
    for (size_t i = 0u; i < sizeof all / sizeof all[0]; i++)
    {
        TEST_ASSERT_TRUE(strlen(lcd_text_alert(all[i])) <= 6u);
    }
    TEST_ASSERT_EQUAL_STRING("OK", lcd_text_alert((v2v_alert_type_t)0x7F));
}

/** Every combination of extremes stays exactly 16 printable characters. */
static void test_lines_always_16(void)
{
    static const float vals[] = {-1000.0f, -0.4f, 0.0f, 9.5f, 99.5f, 100.0f, 1e9f};
    char s[LCD_TEXT_BUF];
    for (size_t a = 0u; a < sizeof vals / sizeof vals[0]; a++)
    {
        for (size_t b = 0u; b < sizeof vals / sizeof vals[0]; b++)
        {
            for (int t = 0; t <= 5; t++)
            {
                lcd_dash_t d  = dash();
                d.speed_valid = (a % 2u) == 0u;
                d.speed_kmh   = vals[a] * 10.0f;
                d.tps_valid   = true;
                d.tps_pct     = vals[a];
                d.brake_valid = (b % 3u) != 0u;
                d.brake_pct   = vals[b];
                d.alert_type  = (v2v_alert_type_t)t;
                lcd_text_line1(s, &d);
                assert_line_ok(s);
                lcd_text_line2(s, &d);
                assert_line_ok(s);
            }
        }
    }
}

static void test_fields_at_fixed_columns(void)
{
    char a[LCD_TEXT_BUF];
    char b[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.tps_valid   = true;
    d.brake_valid = true;
    d.tps_pct     = 5.0f;
    d.brake_pct   = 100.0f;
    lcd_text_line2(a, &d);
    d.tps_pct   = 100.0f;
    d.brake_pct = 5.0f;
    lcd_text_line2(b, &d);
    TEST_ASSERT_EQUAL_CHAR('B', a[5]);
    TEST_ASSERT_EQUAL_CHAR('B', b[5]);
    TEST_ASSERT_EQUAL_STRING_LEN(&a[10], &b[10], 6u);
}

/* ------------------------------------------------------------------------- */
/* changed runs                                                              */
/* ------------------------------------------------------------------------- */

static void test_next_run(void)
{
    const char *o = "VEL   40 km/h   ";
    const char *n = "VEL  141 km/h   ";
    size_t st     = 99u;
    size_t len    = 99u;
    TEST_ASSERT_TRUE(lcd_text_next_run(o, n, 16u, 0u, &st, &len));
    TEST_ASSERT_EQUAL_size_t(5u, st);
    TEST_ASSERT_EQUAL_size_t(1u, len);
    TEST_ASSERT_TRUE(lcd_text_next_run(o, n, 16u, st + len, &st, &len));
    TEST_ASSERT_EQUAL_size_t(7u, st);
    TEST_ASSERT_EQUAL_size_t(1u, len);
    TEST_ASSERT_FALSE(lcd_text_next_run(o, n, 16u, st + len, &st, &len));
}

static void test_next_run_identical_and_full(void)
{
    size_t st;
    size_t len;
    TEST_ASSERT_FALSE(lcd_text_next_run("ABCD", "ABCD", 4u, 0u, &st, &len));
    TEST_ASSERT_TRUE(lcd_text_next_run("ABCD", "WXYZ", 4u, 0u, &st, &len));
    TEST_ASSERT_EQUAL_size_t(0u, st);
    TEST_ASSERT_EQUAL_size_t(4u, len);
    TEST_ASSERT_FALSE(lcd_text_next_run(NULL, "WXYZ", 4u, 0u, &st, &len));
    TEST_ASSERT_FALSE(lcd_text_next_run("ABCD", "WXYZ", 4u, 4u, &st, &len));
}

/* ------------------------------------------------------------------------- */
/* line 2: remote alert source (BLE / MQTT)                                  */
/* ------------------------------------------------------------------------- */

static void test_line2_remote_zero_init_is_plain(void)
{
    char a[LCD_TEXT_BUF];
    char b[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.tps_valid   = true;
    d.tps_pct     = 45.0f;
    d.brake_valid = true;
    d.brake_pct   = 12.0f;
    lcd_text_line2(a, &d);
    TEST_ASSERT_EQUAL_STRING("T45  B12  OK    ", a);
    d.remote_type = V2V_ALERT_HARD_BRAKE; /* ignored while remote_src is NONE */
    d.remote_sev  = V2V_SEVERITY_CRITICAL;
    lcd_text_line2(b, &d);
    TEST_ASSERT_EQUAL_STRING(a, b);
}

static void test_line2_remote_sources(void)
{
    char s[LCD_TEXT_BUF];
    lcd_dash_t d  = dash();
    d.alert_type  = V2V_ALERT_OBSTACLE; /* local alert is hidden while the remote one is shown */
    d.remote_src  = LCD_SRC_BLE;
    d.remote_type = V2V_ALERT_HARD_BRAKE;
    d.remote_sev  = V2V_SEVERITY_CRITICAL;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("BLE HBRAKE CRIT ", s);

    d.remote_src  = LCD_SRC_MQTT;
    d.remote_type = V2V_ALERT_MANUAL;
    d.remote_sev  = V2V_SEVERITY_WARNING;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("MQT MANUAL WARN ", s);

    d.remote_src  = LCD_SRC_BLE;
    d.remote_type = V2V_ALERT_OVERTEMP;
    d.remote_sev  = V2V_SEVERITY_INFO;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("BLE OVTEMP INFO ", s);

    d.remote_type = (v2v_alert_type_t)99; /* unknown type: "OK", still 16 columns */
    d.remote_sev  = (v2v_severity_t)7;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("BLE OK     INFO ", s);
    assert_line_ok(s);

    d.remote_src = (lcd_src_t)9; /* unknown source: plain line */
    d.alert_type = V2V_ALERT_NONE;
    lcd_text_line2(s, &d);
    TEST_ASSERT_EQUAL_STRING("T--  B--  OK    ", s);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_line1_speed);
    RUN_TEST(test_line1_invalid_and_clamped);
    RUN_TEST(test_line2_values_and_alerts);
    RUN_TEST(test_line2_invalid_and_clamped);
    RUN_TEST(test_alert_names_fit);
    RUN_TEST(test_lines_always_16);
    RUN_TEST(test_fields_at_fixed_columns);
    RUN_TEST(test_next_run);
    RUN_TEST(test_next_run_identical_and_full);
    RUN_TEST(test_line2_remote_zero_init_is_plain);
    RUN_TEST(test_line2_remote_sources);
    return UNITY_END();
}
