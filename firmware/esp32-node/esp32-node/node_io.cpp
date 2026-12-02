/**
 * node_io.cpp - see node_io.h.
 */
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_timer.h>

#include "config.h"
#include "node_io.h"

/* Buzzer type: 1 = passive (needs a tone, LEDC PWM), 0 = active (plain on/off). */
#ifndef BUZZER_PASSIVE
#define BUZZER_PASSIVE 0
#endif
#ifndef BUZZER_TONE_HZ
#define BUZZER_TONE_HZ 2500
#endif
#ifndef BUZZER_SELFTEST
#define BUZZER_SELFTEST 0
#endif

/* Defaults so an older config.h still builds; the real values live in config.h. */
#ifndef PIN_US_TRIG
#define PIN_US_TRIG 18
#endif
#ifndef PIN_US_ECHO
#define PIN_US_ECHO 19
#endif
#ifndef PIN_TPS_POT
#define PIN_TPS_POT 34
#endif
#ifndef US_PERIOD_MS
#define US_PERIOD_MS 100u
#endif
#ifndef US_START_TIMEOUT_US
#define US_START_TIMEOUT_US 5000u /* no rising edge on ECHO this long after TRIG = no pulse at all: fault (as node A) */
#endif
#ifndef US_TIMEOUT_US
#define US_TIMEOUT_US 30000u /* ECHO still high this long after rising: out of range, valid (as node A) */
#endif
#ifndef US_OUT_OF_RANGE_CM
#define US_OUT_OF_RANGE_CM 500.0f /* reading reported for "nothing in range" (node A HCSR04_MAX_CM, DEC-008) */
#endif
#ifndef TPS_MV_MIN
#define TPS_MV_MIN 510
#endif
#ifndef TPS_MV_MAX
#define TPS_MV_MAX 2270
#endif
#ifndef TPS_MV_FAULT_LO
#define TPS_MV_FAULT_LO 300
#endif
#ifndef TPS_MV_FAULT_HI
#define TPS_MV_FAULT_HI 2500
#endif

/* HC-SR04 datasheet (SparkFun HCSR04.pdf): distance = echo width / 58 (cm), max range 4 m. */
#define US_US_PER_CM 58u

static void IRAM_ATTR us_echo_isr(void);

static uint32_t s_feedback_start_ms = 0;
static bool     s_feedback_active   = false;

/* Button debounce state (active low, INPUT_PULLUP). */
static bool     s_btn_stable_down = false;
static bool     s_btn_last_raw    = false;
static uint32_t s_btn_change_ms   = 0;

/** Sound the buzzer: 50 % duty tone at BUZZER_TONE_HZ (passive) or DC (active). */
static void buzzer_set(bool on)
{
#if BUZZER_PASSIVE
    /* 8-bit resolution: 128/256 = 50 % duty. Log a failure once, not every loop. */
    static bool s_logged_fail = false;
    bool        ok            = ledcWrite(PIN_BUZZER, on ? 128 : 0);
    if (!ok && !s_logged_fail)
    {
        s_logged_fail = true;
        Serial.println("[buzz] ledcWrite FAILED (pin not attached to LEDC?)");
    }
#else
    digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#endif
}

void io_init(void)
{
    pinMode(PIN_LED_GREEN, OUTPUT);
    pinMode(PIN_LED_YELLOW, OUTPUT);
    pinMode(PIN_LED_RED, OUTPUT);
#if BUZZER_PASSIVE
    bool attached = ledcAttach(PIN_BUZZER, BUZZER_TONE_HZ, 8); /* Arduino-ESP32 3.x LEDC API: pin, freq, bits */
    Serial.printf("[buzz] passive on GPIO%d, ledcAttach(%u Hz, 8 bit) %s\n", (int)PIN_BUZZER,
                  (unsigned)BUZZER_TONE_HZ, attached ? "ok" : "FAILED");
#else
    pinMode(PIN_BUZZER, OUTPUT);
#endif
    digitalWrite(PIN_LED_GREEN, LOW);
    digitalWrite(PIN_LED_YELLOW, LOW);
    digitalWrite(PIN_LED_RED, LOW);
    buzzer_set(false);

    pinMode(PIN_BUTTON, INPUT_PULLUP);

    analogReadResolution(12);
    /* 12 dB attenuation (ADC_11db is the Arduino alias of ADC_ATTEN_DB_12). The
     * usable full-scale (about 3.1 V) is an ASSUMPTION, not sourced: verify on the bench. */
    analogSetPinAttenuation(PIN_BRAKE_POT, ADC_11db);
    analogSetPinAttenuation(PIN_TPS_POT, ADC_11db); /* same 12 dB range; the 10 kohm TPS tops out near 2.3 V */

    pinMode(PIN_US_TRIG, OUTPUT);
    digitalWrite(PIN_US_TRIG, LOW);
    pinMode(PIN_US_ECHO, INPUT);
    attachInterrupt(digitalPinToInterrupt(PIN_US_ECHO), us_echo_isr, CHANGE);
}

uint32_t io_read_tps_mv(void)
{
    uint32_t sum = 0;
    for (int i = 0; i < BRAKE_AVG_SAMPLES; i++)
    {
        sum += analogReadMilliVolts(PIN_TPS_POT);
    }
    return sum / BRAKE_AVG_SAMPLES;
}

bool io_tps_mv_valid(uint32_t mv)
{
    return (mv >= (uint32_t)TPS_MV_FAULT_LO) && (mv <= (uint32_t)TPS_MV_FAULT_HI);
}

float io_tps_pct_from_mv(uint32_t mv)
{
    float pct = ((float)mv - (float)TPS_MV_MIN) * 100.0f / (float)(TPS_MV_MAX - TPS_MV_MIN);
    if (pct < 0.0f)
    {
        pct = 0.0f;
    }
    if (pct > 100.0f)
    {
        pct = 100.0f;
    }
    return pct;
}

/* ---- HC-SR04 ------------------------------------------------------------------------------------
 * The echo is timed by a CHANGE interrupt, so loop() only starts a measurement (10 us TRIG pulse)
 * and later reads the result: it never waits for the echo (pulseIn would block up to 30 ms).
 *
 * Classification matches node A (firmware/rw612-node/drivers/hcsr04.c, DEC-008):
 *   - ECHO already high before TRIG, or no rising edge within US_START_TIMEOUT_US -> sensor fault
 *   - ECHO still high US_TIMEOUT_US after rising -> out of range: VALID, US_OUT_OF_RANGE_CM (no obstacle)
 *   - echo fell -> VALID, width / 58 cm
 * With nothing in range the module holds ECHO high for a long time (the datasheets of this module family
 * quote about 38 ms; the SparkFun HCSR04.pdf only gives the 4 m range and uS/58), so it must not be a fault. */
static volatile uint32_t s_us_rise_us  = 0;
static volatile uint32_t s_us_width_us = 0;
static volatile bool     s_us_rose     = false;
static volatile bool     s_us_done     = false;
static volatile bool     s_us_disturbed = false;

static void IRAM_ATTR us_echo_isr(void)
{
    uint32_t t = (uint32_t)esp_timer_get_time();
    if (gpio_get_level((gpio_num_t)PIN_US_ECHO) != 0)
    {
        s_us_rise_us = t;
        s_us_rose    = true;
    }
    else if (s_us_rose && !s_us_done)
    {
        s_us_width_us = t - s_us_rise_us;
        s_us_done     = true;
    }
}

static bool     s_us_inflight  = false;
static uint32_t s_us_trig_us   = 0;
static uint32_t s_us_next_ms   = 0;
static bool     s_us_valid     = false;
static float    s_us_dist_cm   = -1.0f;
static uint32_t s_us_last_echo = 0;
static const char *s_us_status = "none";

void io_us_disturb(void)
{
    s_us_disturbed = true;
}

uint32_t io_us_last_echo_us(void)
{
    return s_us_last_echo;
}

const char *io_us_status(void)
{
    return s_us_status;
}

static void us_set_fault(const char *why)
{
    s_us_valid     = false;
    s_us_dist_cm   = -1.0f;
    s_us_last_echo = 0;
    s_us_status    = why;
}

bool io_us_poll(uint32_t now_ms, float *dist_cm)
{
    if (s_us_inflight)
    {
        uint32_t now_us = (uint32_t)esp_timer_get_time();
        if (s_us_done)
        {
            s_us_inflight = false;
            if (!s_us_disturbed) /* a DHT read can delay the ISR: keep the previous state instead */
            {
                s_us_last_echo = s_us_width_us;
                s_us_dist_cm   = (float)s_us_width_us / (float)US_US_PER_CM;
                s_us_valid     = true;
                s_us_status    = "ok";
            }
        }
        else if (!s_us_rose)
        {
            if ((uint32_t)(now_us - s_us_trig_us) >= US_START_TIMEOUT_US)
            {
                s_us_inflight = false;
                if (!s_us_disturbed)
                {
                    us_set_fault("norise"); /* ECHO never rose: sensor fault */
                }
            }
        }
        else if ((uint32_t)(now_us - s_us_rise_us) >= US_TIMEOUT_US)
        {
            s_us_inflight = false;
            if (!s_us_disturbed)
            {
                s_us_last_echo = now_us - s_us_rise_us;
                s_us_dist_cm   = US_OUT_OF_RANGE_CM; /* nothing in range: valid, no obstacle */
                s_us_valid     = true;
                s_us_status    = "range";
            }
        }
    }

    if (!s_us_inflight && ((int32_t)(now_ms - s_us_next_ms) >= 0))
    {
        s_us_next_ms = now_ms + US_PERIOD_MS;
        if (gpio_get_level((gpio_num_t)PIN_US_ECHO) != 0)
        {
            /* A previous echo is still high: the sensor is not ready (node A: BUSY, fault). */
            us_set_fault("busy");
        }
        else
        {
            s_us_done      = false;
            s_us_rose      = false;
            s_us_rise_us   = 0u;
            s_us_disturbed = false;
            s_us_trig_us   = (uint32_t)esp_timer_get_time();
            digitalWrite(PIN_US_TRIG, HIGH);
            delayMicroseconds(10); /* the only wait: the 10 us trigger pulse */
            digitalWrite(PIN_US_TRIG, LOW);
            s_us_inflight = true;
        }
    }

    *dist_cm = s_us_valid ? s_us_dist_cm : -1.0f;
    return s_us_valid;
}

uint32_t io_read_brake_mv(void)
{
    uint32_t sum = 0;
    for (int i = 0; i < BRAKE_AVG_SAMPLES; i++)
    {
        sum += analogReadMilliVolts(PIN_BRAKE_POT);
    }
    return sum / BRAKE_AVG_SAMPLES;
}

bool io_brake_mv_valid(uint32_t mv)
{
    return (mv >= BRAKE_MV_FAULT_LO) && (mv <= BRAKE_MV_FAULT_HI);
}

float io_brake_pct_from_mv(uint32_t mv)
{
    float pct = ((float)mv - (float)BRAKE_MV_MIN) * 100.0f / (float)(BRAKE_MV_MAX - BRAKE_MV_MIN);
    if (pct < 0.0f)
    {
        pct = 0.0f;
    }
    if (pct > 100.0f)
    {
        pct = 100.0f;
    }
    return pct;
}

bool io_button_pressed(uint32_t now_ms)
{
    bool raw = (digitalRead(PIN_BUTTON) == LOW);
    if (raw != s_btn_last_raw)
    {
        s_btn_last_raw  = raw;
        s_btn_change_ms = now_ms;
    }
    if ((raw != s_btn_stable_down) && ((uint32_t)(now_ms - s_btn_change_ms) >= BUTTON_DEBOUNCE_MS))
    {
        s_btn_stable_down = raw;
        return raw; /* true only on the press edge */
    }
    return false;
}

void io_manual_feedback(uint32_t now_ms)
{
    s_feedback_start_ms = now_ms;
    s_feedback_active   = true;
}

/* Remote alert state (DEC-013), loop() context only. */
#define REMOTE_MAX_MS 10000u
static alert_t  s_remote        = {V2V_ALERT_NONE, V2V_SEVERITY_INFO, false};
static bool     s_remote_active = false;
static uint32_t s_remote_start  = 0;
static uint32_t s_remote_len    = 0;

void io_remote_alert(const alert_t *a, uint32_t duration_ms, uint32_t now_ms)
{
    s_remote        = *a;
    s_remote_len    = (duration_ms > REMOTE_MAX_MS) ? REMOTE_MAX_MS : duration_ms;
    s_remote_start  = now_ms;
    s_remote_active = true;
}

void io_remote_clear(uint32_t now_ms)
{
    (void)now_ms;
    s_remote_active = false;
}

bool io_remote_active(uint32_t now_ms)
{
    if (s_remote_active && (uint32_t)(now_ms - s_remote_start) >= s_remote_len)
    {
        s_remote_active = false;
        Serial.println("[cmd] remote alert expired");
    }
    return s_remote_active;
}

alert_t io_effective_alert(const alert_t *local, uint32_t now_ms)
{
    if (io_remote_active(now_ms) &&
        ((local->type == V2V_ALERT_NONE) || (s_remote.severity > local->severity)))
    {
        alert_t out       = s_remote;
        out.sensor_fault  = local->sensor_fault;
        return out;
    }
    return *local;
}

void io_apply(const alert_pattern_t *p, uint32_t now_ms)
{
    bool yellow = p->led_yellow;
    bool buzzer = p->buzzer_on;

    if (s_feedback_active)
    {
        uint32_t el = (uint32_t)(now_ms - s_feedback_start_ms);
        if (el >= MANUAL_FEEDBACK_MS)
        {
            s_feedback_active = false;
        }
        else
        {
            /* Yellow on in even blink steps, short beep at the start. */
            if (((el / MANUAL_FEEDBACK_BLINK_MS) % 2u) == 0u)
            {
                yellow = true;
            }
            if (el < MANUAL_FEEDBACK_BEEP_MS)
            {
                buzzer = true;
            }
        }
    }

    digitalWrite(PIN_LED_GREEN, p->led_green ? HIGH : LOW);
    digitalWrite(PIN_LED_YELLOW, yellow ? HIGH : LOW);
    digitalWrite(PIN_LED_RED, p->led_red ? HIGH : LOW);
    buzzer_set(buzzer);
}

#if BUZZER_SELFTEST
/* TEMPORARY bench aid, blocks at boot on purpose. BUZZER_SELFTEST in config.h:
 *   1 = sweep 1000-5000 Hz in 500 Hz steps (0.5 s each) then 3 s at 2500 Hz
 *   2 = continuous BUZZER_TONE_HZ tone, 50 % duty, forever, a line every 5 s (scope)
 *   3 = plain digital GPIO test: 2 s HIGH, 2 s LOW, forever, LEDC detached meanwhile
 * Modes 2 and 3 never return: reset or reflash to leave them. */
static void selftest_restore(void)
{
#if BUZZER_PASSIVE
    ledcWriteTone(PIN_BUZZER, 0);
    uint32_t cf = ledcChangeFrequency(PIN_BUZZER, BUZZER_TONE_HZ, 8); /* back to the normal PWM setup */
    Serial.printf("[buzz] SELFTEST done, ledcChangeFrequency(%u) returned %lu\n", (unsigned)BUZZER_TONE_HZ, (unsigned long)cf);
#endif
    buzzer_set(false);
}

void io_buzzer_selftest(void)
{
#if BUZZER_PASSIVE
#if BUZZER_SELFTEST == 1
    Serial.println("[buzz] SELFTEST 1 start: 1000-5000 Hz in 500 Hz steps, 0.5 s each, then 3 s at 2500 Hz");
    for (uint32_t f = 1000; f <= 5000; f += 500)
    {
        uint32_t r = ledcWriteTone(PIN_BUZZER, f);
        Serial.printf("[buzz] %4lu Hz -> ledcWriteTone returned %lu, duty %lu %s\n", (unsigned long)f,
                      (unsigned long)r, (unsigned long)ledcRead(PIN_BUZZER), (r != 0) ? "ok" : "FAIL");
        delay(500);
    }
    uint32_t r = ledcWriteTone(PIN_BUZZER, 2500);
    Serial.printf("[buzz] 2500 Hz for 3 s -> ledcWriteTone returned %lu %s\n", (unsigned long)r, (r != 0) ? "ok" : "FAIL");
    delay(3000);
    selftest_restore();
#elif BUZZER_SELFTEST == 2
    uint32_t r = ledcWriteTone(PIN_BUZZER, BUZZER_TONE_HZ);
    Serial.printf("[buzz] SELFTEST 2 start: %u Hz continuous on GPIO%d, until reset, ledcWriteTone returned %lu duty %lu (50 %% = 511 of 1023)\n",
                  (unsigned)BUZZER_TONE_HZ, (int)PIN_BUZZER, (unsigned long)r, (unsigned long)ledcRead(PIN_BUZZER));
    for (int t = 5;; t += 5)
    {
        delay(5000);
        Serial.printf("[buzz] tone running, t=%d s, duty %lu\n", t, (unsigned long)ledcRead(PIN_BUZZER));
    }
    selftest_restore();
#elif BUZZER_SELFTEST == 3
    bool det = ledcDetach(PIN_BUZZER);
    pinMode(PIN_BUZZER, OUTPUT);
    Serial.printf("[buzz] SELFTEST 3 start: digital GPIO%d, 2 s HIGH / 2 s LOW until reset, ledcDetach %s\n", (int)PIN_BUZZER, det ? "ok" : "FAILED");
    for (int i = 0;; i++)
    {
        digitalWrite(PIN_BUZZER, HIGH);
        Serial.printf("[buzz] HIGH (cycle %d)\n", i + 1);
        delay(2000);
        digitalWrite(PIN_BUZZER, LOW);
        Serial.printf("[buzz] LOW  (cycle %d)\n", i + 1);
        delay(2000);
    }
    bool att = ledcAttach(PIN_BUZZER, BUZZER_TONE_HZ, 8);
    Serial.printf("[buzz] SELFTEST 3 done, ledcAttach %s\n", att ? "ok" : "FAILED");
    buzzer_set(false);
#else
    Serial.println("[buzz] SELFTEST: unknown mode (use 1, 2 or 3)");
#endif
#else
    Serial.println("[buzz] SELFTEST skipped: BUZZER_PASSIVE is 0");
#endif
}
#endif
