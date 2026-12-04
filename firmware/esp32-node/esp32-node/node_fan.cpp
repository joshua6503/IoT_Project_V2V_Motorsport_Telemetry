/**
 * node_fan.cpp - see node_fan.h.
 */
#include "config.h"

#ifndef APP_ENABLE_FAN_PID
#define APP_ENABLE_FAN_PID 0
#endif

#if APP_ENABLE_FAN_PID

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "node_fan.h"
#include "src/fan_ctrl.h"

/* Defaults so an older config.h still builds; the real values live in config.h. */
#ifndef PIN_FAN_PWM
#define PIN_FAN_PWM 16
#endif
#ifndef PIN_FAN_TACH
#define PIN_FAN_TACH 35
#endif
#ifndef FAN_PWM_INVERT
#define FAN_PWM_INVERT 1
#endif
#ifndef FAN_TS_MS
#define FAN_TS_MS 50u
#endif
#ifndef FAN_RPM_MAX
#define FAN_RPM_MAX 1705.0f
#endif
#ifndef FAN_CAL_AT_BOOT
#define FAN_CAL_AT_BOOT 0
#endif
#ifndef FAN_KP
#define FAN_KP 1.23f
#endif
#ifndef FAN_TI_S
#define FAN_TI_S 1.47f
#endif
#ifndef FAN_TD_S
#define FAN_TD_S 0.0f
#endif
#ifndef FAN_REF_MIN_PCT
#define FAN_REF_MIN_PCT 25.0f
#endif
#ifndef FAN_BRAKE_LEVEL_PCT
#define FAN_BRAKE_LEVEL_PCT 30.0f
#endif
#ifndef FAN_RAMP_DOWN_PCT_S
#define FAN_RAMP_DOWN_PCT_S 40.0f
#endif
#ifndef FAN_RAMP_UP_PCT_S
#define FAN_RAMP_UP_PCT_S 20.0f
#endif
#ifndef FAN_LOG_CSV
#define FAN_LOG_CSV 0
#endif

#define FAN_PWM_FREQ_HZ  25000u /* 4-pin fan PWM spec */
#define FAN_PWM_BITS     10u
#define FAN_TASK_STACK   4096u
#define FAN_TASK_PRIO    3
#define FAN_TASK_CORE    1
#define FAN_HOLD_MAX_MS  10000u /* same cap as io_remote_alert() (DEC-013) */
#define FAN_CAL_MS       6000u  /* calibration: 100 % for 6 s ... */
#define FAN_CAL_WIN      (1000u / FAN_TS_MS) /* ... rpm_max = median of the last second */
#define FAN_LINE_MAX     64

/* ---- Tachometer ---------------------------------------------------------------------------------
 * Ported from the bench sketch PID_Ventilador/fan_pid_test/fan_pid_test.ino (ESP32-C3/C6 bench).
 * This fan chops its tach output with the PWM: each low phase arrives as a 25 kHz burst, plus isolated
 * spikes of a few us from the motor commutation, so edge interrupts are not used. A timer samples the
 * line at 20 kHz and rebuilds the phase:
 *   - LOW phase: at least TACH_HITS low samples within TACH_HIT_WIN_US (a lone spike rarely hits two);
 *   - back to HIGH after TACH_RELEASE_US without any low sample.
 * Each start of a low phase is one pulse; at least TACH_MIN_US between pulses; the period is the median
 * of the last 3; 0 RPM after TACH_TIMEOUT_US without pulses; 2 pulses per revolution. */
#define TACH_SAMPLE_US  50u     /* 20 kHz */
#define TACH_HITS       2u
#define TACH_HIT_WIN_US 2000u
#define TACH_RELEASE_US 2000u
#define PULSES_PER_REV  2u
#define RPM_LIMIT       3000u   /* a 120 mm fan stays well below ~2000 RPM */
#define TACH_MIN_US     (60000000UL / (PULSES_PER_REV * RPM_LIMIT)) /* 10 ms */
#ifndef FAN_TACH_TIMEOUT_US
#define FAN_TACH_TIMEOUT_US 500000u /* no pulse for 0.5 s -> 0 RPM (the bench sketch used 0.3 s) */
#endif

static portMUX_TYPE      s_tach_mux   = portMUX_INITIALIZER_UNLOCKED;
static hw_timer_t       *s_tach_timer = nullptr;
static volatile bool     s_low_state  = false;
static volatile uint32_t s_first_hit  = 0;
static volatile uint32_t s_last_low   = 0;
static volatile uint32_t s_valid_fall = 0;
static volatile uint8_t  s_hits       = 0;
static volatile uint32_t s_per[3]     = {0, 0, 0};
static volatile uint8_t  s_pi         = 0;
static volatile bool     s_have       = false;
static volatile uint32_t s_rejects    = 0;

static inline void IRAM_ATTR tach_accept(uint32_t t)
{
    uint32_t p = t - s_valid_fall;
    if (!s_have || (p > TACH_MIN_US))
    {
        if (s_have)
        {
            s_per[s_pi] = p;
            s_pi        = (uint8_t)((s_pi + 1u) % 3u);
        }
        s_valid_fall = t;
        s_have       = true;
    }
    else
    {
        s_rejects = s_rejects + 1u;
    }
}

static void ARDUINO_ISR_ATTR tach_sample_isr(void)
{
    uint32_t now = micros();
    bool     low = (digitalRead(PIN_FAN_TACH) == LOW);
    portENTER_CRITICAL_ISR(&s_tach_mux);
    if (!s_low_state)
    {
        if (low)
        {
            if ((s_hits == 0u) || ((uint32_t)(now - s_first_hit) > TACH_HIT_WIN_US))
            {
                if (s_hits == 1u)
                {
                    s_rejects = s_rejects + 1u; /* the previous one was a lone spike */
                }
                s_first_hit = now;
                s_hits      = 1u;
            }
            else
            {
                s_hits = (uint8_t)(s_hits + 1u);
            }
            s_last_low = now;
            if (s_hits >= TACH_HITS)
            {
                s_low_state = true;
                s_hits      = 0u;
                tach_accept(s_first_hit);
            }
        }
    }
    else
    {
        if (low)
        {
            s_last_low = now;
        }
        else if ((uint32_t)(now - s_last_low) >= TACH_RELEASE_US)
        {
            s_low_state = false;
        }
    }
    portEXIT_CRITICAL_ISR(&s_tach_mux);
}

static uint32_t med3(uint32_t a, uint32_t b, uint32_t c)
{
    if (a > b)
    {
        uint32_t t = a;
        a          = b;
        b          = t;
    }
    if (b > c)
    {
        b = c;
    }
    return (a > b) ? a : b;
}

static float tach_rpm(void)
{
    portENTER_CRITICAL(&s_tach_mux);
    uint32_t a    = s_per[0];
    uint32_t b    = s_per[1];
    uint32_t c    = s_per[2];
    uint32_t last = s_valid_fall;
    bool     have = s_have;
    portEXIT_CRITICAL(&s_tach_mux);
    if (!have || ((uint32_t)(micros() - last) > FAN_TACH_TIMEOUT_US))
    {
        portENTER_CRITICAL(&s_tach_mux);
        s_per[0] = 0u;
        s_per[1] = 0u;
        s_per[2] = 0u;
        portEXIT_CRITICAL(&s_tach_mux);
        return 0.0f;
    }
    uint32_t p = med3(a, b, c);
    if (p == 0u)
    {
        return 0.0f;
    }
    return 60.0e6f / ((float)PULSES_PER_REV * (float)p);
}

static uint32_t tach_rejects(void)
{
    portENTER_CRITICAL(&s_tach_mux);
    uint32_t r = s_rejects;
    portEXIT_CRITICAL(&s_tach_mux);
    return r;
}

/* ---- PWM ----------------------------------------------------------------------------------------- */
static void set_duty(float pct)
{
    if (!(pct > 0.0f))
    {
        pct = 0.0f;
    }
    if (pct > 100.0f)
    {
        pct = 100.0f;
    }
    uint32_t full = (1u << FAN_PWM_BITS) - 1u;
    uint32_t d    = (uint32_t)(pct * (float)full / 100.0f);
#if FAN_PWM_INVERT
    d = full - d; /* open collector NPN inverts */
#endif
    ledcWrite(PIN_FAN_PWM, d);
}

/* ---- Shared data: loop() -> fan task (guarded by s_mux) ------------------------------------------- */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct
{
    float    tps, brake;
    bool     alert;
    uint32_t alert_now, alert_hold;
    char     alert_src[8];
    bool     clear;
    bool     mode_req;
    char     mode;   /* requested mode */
    float    mode_arg;
    bool     gains_req;
    float    kp, ti, td;
    bool     log_req;
    bool     log_on;
    bool     cal_req;
} fan_in_t;

static fan_in_t     s_in  = {};
static fan_status_t s_out = {};

void fan_set_driver(float tps_pct, float brake_pct, bool tps_ok, bool brake_ok)
{
    portENTER_CRITICAL(&s_mux);
    s_in.tps   = tps_ok ? tps_pct : 0.0f;
    s_in.brake = brake_ok ? brake_pct : 0.0f;
    portEXIT_CRITICAL(&s_mux);
}

void fan_on_alert(uint32_t now_ms, uint32_t hold_ms, const char *src)
{
    portENTER_CRITICAL(&s_mux);
    s_in.alert      = true;
    s_in.alert_now  = now_ms;
    s_in.alert_hold = (hold_ms > FAN_HOLD_MAX_MS) ? FAN_HOLD_MAX_MS : hold_ms;
    strncpy(s_in.alert_src, (src != nullptr) ? src : "?", sizeof(s_in.alert_src) - 1u);
    s_in.alert_src[sizeof(s_in.alert_src) - 1u] = '\0';
    s_in.clear                                  = false; /* the newest event wins */
    portEXIT_CRITICAL(&s_mux);
}

void fan_on_clear(void)
{
    portENTER_CRITICAL(&s_mux);
    s_in.clear = true;
    s_in.alert = false;
    portEXIT_CRITICAL(&s_mux);
}

void fan_status(fan_status_t *st)
{
    if (st == nullptr)
    {
        return;
    }
    portENTER_CRITICAL(&s_mux);
    *st = s_out;
    portEXIT_CRITICAL(&s_mux);
}

/* ---- Fan task (the only caller of fan_ctrl) -------------------------------------------------------- */
static void fan_task(void *arg)
{
    (void)arg;
    const float ts = (float)FAN_TS_MS / 1000.0f;

    fan_pid_t pid;
    fan_pid_init(&pid, FAN_KP, FAN_TI_S, FAN_TD_S, ts);
    fan_sup_t sup;
    fan_sup_init(&sup, FAN_BRAKE_LEVEL_PCT, FAN_RAMP_DOWN_PCT_S, FAN_RAMP_UP_PCT_S, FAN_REF_MIN_PCT);

    char  mode     = 'a';
    float u_open   = 0.0f;  /* duty of mode 'o' */
    float r_fixed  = 50.0f; /* reference of mode 'r' */
    float rpm_max  = FAN_RPM_MAX;
    float u_last   = 0.0f;
    bool  log_on   = (FAN_LOG_CSV != 0);
    bool  hdr_due  = log_on;
    bool  cal      = (FAN_CAL_AT_BOOT != 0);
    bool  bumpless = false;
    uint32_t cal_t0 = millis();
    float cal_buf[FAN_CAL_WIN];
    uint32_t cal_n = 0;
    if (cal)
    {
        Serial.printf("[fan] ev cal_start ms=%lu\n", (unsigned long)FAN_CAL_MS);
    }

    TickType_t last = xTaskGetTickCount();
    for (;;)
    {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(FAN_TS_MS));
        uint32_t now = millis();

        /* 1. take the inputs posted by loop() */
        fan_in_t in;
        portENTER_CRITICAL(&s_mux);
        in               = s_in;
        s_in.alert       = false;
        s_in.clear       = false;
        s_in.mode_req    = false;
        s_in.gains_req   = false;
        s_in.log_req     = false;
        s_in.cal_req     = false;
        portEXIT_CRITICAL(&s_mux);

        if (in.alert)
        {
            fan_sup_alert(&sup, in.alert_now, in.alert_hold);
            Serial.printf("[fan] ev alert hold_ms=%lu src=%s\n", (unsigned long)in.alert_hold, in.alert_src);
        }
        if (in.clear)
        {
            fan_sup_clear(&sup);
            Serial.printf("[fan] ev clear\n");
        }
        if (in.gains_req)
        {
            fan_pid_set_gains(&pid, in.kp, in.ti, in.td);
            Serial.printf("[fan] ev gains kp=%.3f ti=%.3f td=%.3f\n", (double)pid.kp, (double)pid.ti_s,
                          (double)pid.td_s);
        }
        if (in.log_req)
        {
            hdr_due = in.log_on && !log_on;
            log_on  = in.log_on;
        }
        if (in.mode_req)
        {
            bool was_open = (mode == 'o') || (mode == 'p');
            if (in.mode == 'o')
            {
                u_open = in.mode_arg;
            }
            else if (in.mode == 'r')
            {
                r_fixed = in.mode_arg;
            }
            if (was_open && ((in.mode == 'a') || (in.mode == 'r')))
            {
                bumpless = true;
            }
            mode = in.mode;
        }
        if (in.cal_req && !cal)
        {
            cal    = true;
            cal_t0 = now;
            cal_n  = 0;
            Serial.printf("[fan] ev cal_start ms=%lu\n", (unsigned long)FAN_CAL_MS);
        }

        /* 2. measurement and references */
        float rpm     = tach_rpm();
        float y       = (rpm_max > 0.0f) ? (rpm / rpm_max * 100.0f) : 0.0f;
        float ref_drv = fan_driver_ref(in.tps, in.brake, FAN_REF_MIN_PCT);
        /* Supervisor input: the fixed reference in mode 'r', the driver reference otherwise. Always stepped, so
         * alerts keep their timing in every mode. */
        float sup_in  = (mode == 'r') ? r_fixed : ref_drv;
        float ref_sup = fan_sup_step(&sup, sup_in, now, ts);

        /* 3. control */
        float ref;
        float u;
        char  mode_out = mode;
        if (cal)
        {
            u        = 100.0f;
            ref      = 100.0f;
            mode_out = 'o';
            uint32_t el = (uint32_t)(now - cal_t0);
            if (el + 1000u > FAN_CAL_MS) /* last second: keep the samples */
            {
                cal_buf[cal_n % FAN_CAL_WIN] = rpm;
                cal_n++;
            }
            if (el >= FAN_CAL_MS)
            {
                uint32_t n = (cal_n < FAN_CAL_WIN) ? cal_n : FAN_CAL_WIN;
                /* median: insertion sort of at most 20 samples */
                for (uint32_t i = 1; i < n; i++)
                {
                    float v = cal_buf[i];
                    uint32_t j = i;
                    while ((j > 0u) && (cal_buf[j - 1u] > v))
                    {
                        cal_buf[j] = cal_buf[j - 1u];
                        j--;
                    }
                    cal_buf[j] = v;
                }
                float med = (n > 0u) ? cal_buf[n / 2u] : 0.0f;
                if (med > 100.0f)
                {
                    rpm_max = med;
                    Serial.printf("[fan] ev cal rpm_max=%.0f\n", (double)rpm_max);
                }
                else
                {
                    Serial.printf("[fan] ev cal_fail rpm=%.0f rpm_max=%.0f (kept)\n", (double)med, (double)rpm_max);
                }
                cal      = false;
                bumpless = true; /* back to the mode it was in, from 100 % open loop */
            }
        }
        else if ((mode == 'a') || (mode == 'r'))
        {
            ref = ref_sup; /* 'a': supervised driver ref; 'r': supervised fixed ref (equal to it in NORMAL) */
            if (bumpless)
            {
                fan_pid_bumpless(&pid, u_last, ref, y); /* from open loop or calibration: no jump in u */
                bumpless = false;
            }
            u = fan_pid_step(&pid, ref, y);
        }
        else
        {
            ref = (mode == 'o') ? u_open : ref_sup; /* 'p': no control, duty = (supervised) driver ref */
            u   = ref;
        }
        set_duty(u);
        u_last = u;

        /* 4. status and CSV */
        uint32_t rej = tach_rejects();
        portENTER_CRITICAL(&s_mux);
        s_out.rpm     = rpm;
        s_out.rpm_max = rpm_max;
        s_out.ref_drv = ref_drv;
        s_out.ref     = ref;
        s_out.y       = y;
        s_out.u       = u;
        s_out.sup     = (int)sup.state;
        s_out.mode    = mode_out;
        s_out.rej     = rej;
        s_out.kp      = pid.kp;
        s_out.ti      = pid.ti_s;
        s_out.td      = pid.td_s;
        s_out.log     = log_on;
        s_out.cal     = cal;
        portEXIT_CRITICAL(&s_mux);

        if (hdr_due)
        {
            hdr_due = false;
            Serial.printf("[fan] hdr t_ms,mode,sup,tps,brake,ref_drv,ref,y,u,rpm,rpm_max,rej\n");
        }
        if (log_on)
        {
            Serial.printf("[fan] d %lu,%c,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.0f,%.0f,%lu\n", (unsigned long)now,
                          mode_out, (int)sup.state, (double)in.tps, (double)in.brake, (double)ref_drv, (double)ref,
                          (double)y, (double)u, (double)rpm, (double)rpm_max, (unsigned long)rej);
        }
    }
}

void fan_start(void)
{
    /* GPIO16 is free only on a module without PSRAM (WROOM-32); on a WROVER it drives the PSRAM (D-FAN-3). */
    Serial.printf("[fan] chip %s rev %u, PSRAM %lu B -> %s\n", ESP.getChipModel(), (unsigned)ESP.getChipRevision(),
                  (unsigned long)ESP.getPsramSize(),
                  (ESP.getPsramSize() == 0u) ? "no PSRAM, GPIO16 usable" : "PSRAM present: GPIO16 is taken, move the PWM");
    bool attached = ledcAttach(PIN_FAN_PWM, FAN_PWM_FREQ_HZ, FAN_PWM_BITS); /* Arduino-ESP32 3.x LEDC API */
    Serial.printf("[fan] PWM on GPIO%d, ledcAttach(%u Hz, %u bit) %s, invert=%d\n", (int)PIN_FAN_PWM,
                  (unsigned)FAN_PWM_FREQ_HZ, (unsigned)FAN_PWM_BITS, attached ? "ok" : "FAILED", (int)FAN_PWM_INVERT);
    set_duty(0.0f);

    pinMode(PIN_FAN_TACH, INPUT); /* GPIO35 is input-only: external 10 k pull-up to 3.3 V */
    s_tach_timer = timerBegin(1000000); /* 1 MHz */
    if (s_tach_timer != nullptr)
    {
        timerAttachInterrupt(s_tach_timer, &tach_sample_isr);
        timerAlarm(s_tach_timer, TACH_SAMPLE_US, true, 0); /* tach sampling at 20 kHz */
    }
    Serial.printf("[fan] tach on GPIO%d, timer %s, Ts=%lu ms, kp=%.3f ti=%.3f td=%.3f rpm_max=%.0f\n",
                  (int)PIN_FAN_TACH, (s_tach_timer != nullptr) ? "ok" : "FAILED", (unsigned long)FAN_TS_MS,
                  (double)FAN_KP, (double)FAN_TI_S, (double)FAN_TD_S, (double)FAN_RPM_MAX);

    s_in.log_on = (FAN_LOG_CSV != 0);
    xTaskCreatePinnedToCore(fan_task, "fan", FAN_TASK_STACK, nullptr, FAN_TASK_PRIO, nullptr, FAN_TASK_CORE);
}

/* ---- Serial commands (D-FAN-8), loop() context --------------------------------------------------- */
static bool parse_pct(const char *s, float *out)
{
    char *end = nullptr;
    float v   = strtof(s, &end);
    if ((end == s) || !(v >= 0.0f) || (v > 100.0f))
    {
        return false;
    }
    while ((*end == ' ') || (*end == '\t'))
    {
        end++;
    }
    if (*end != '\0')
    {
        return false;
    }
    *out = v;
    return true;
}

static void post_mode(char mode, float arg)
{
    portENTER_CRITICAL(&s_mux);
    s_in.mode_req = true;
    s_in.mode     = mode;
    s_in.mode_arg = arg;
    portEXIT_CRITICAL(&s_mux);
}

static void handle_line(char *ln)
{
    while ((*ln == ' ') || (*ln == '\t'))
    {
        ln++;
    }
    char        c    = ln[0];
    const char *args = (c != '\0') ? ln + 1 : ln;
    while ((*args == ' ') || (*args == '\t'))
    {
        args++;
    }
    float v = 0.0f;

    switch (c)
    {
    case 'a':
        post_mode('a', 0.0f);
        Serial.printf("[fan] ok a\n");
        break;
    case 'p':
        post_mode('p', 0.0f);
        Serial.printf("[fan] ok p\n");
        break;
    case 'o':
        if (!parse_pct(args, &v))
        {
            Serial.printf("[fan] err o <pct 0..100>\n");
            break;
        }
        post_mode('o', v);
        Serial.printf("[fan] ok o %.1f\n", (double)v);
        break;
    case 'r':
        if (!parse_pct(args, &v))
        {
            Serial.printf("[fan] err r <pct 0..100>\n");
            break;
        }
        post_mode('r', v);
        Serial.printf("[fan] ok r %.1f\n", (double)v);
        break;
    case 'k':
    {
        float kp = 0.0f;
        float ti = 0.0f;
        float td = 0.0f;
        int   n  = sscanf(args, "%f %f %f", &kp, &ti, &td);
        if ((n < 2) || !(kp >= 0.0f) || !(ti >= 0.0f) || !(td >= 0.0f) || (kp > 100.0f) || (ti > 1000.0f) ||
            (td > 100.0f))
        {
            Serial.printf("[fan] err k <kp> <ti> [td] (>= 0; ti 0 = pure P)\n");
            break;
        }
        if (n < 3)
        {
            fan_status_t st;
            fan_status(&st);
            td = st.td; /* td omitted: keep the current one */
        }
        portENTER_CRITICAL(&s_mux);
        s_in.gains_req = true;
        s_in.kp        = kp;
        s_in.ti        = ti;
        s_in.td        = td;
        portEXIT_CRITICAL(&s_mux);
        Serial.printf("[fan] ok k %.3f %.3f %.3f\n", (double)kp, (double)ti, (double)td);
        break;
    }
    case 'l':
        if ((strcmp(args, "0") != 0) && (strcmp(args, "1") != 0))
        {
            Serial.printf("[fan] err l <0|1>\n");
            break;
        }
        portENTER_CRITICAL(&s_mux);
        s_in.log_req = true;
        s_in.log_on  = (args[0] == '1');
        portEXIT_CRITICAL(&s_mux);
        Serial.printf("[fan] ok l %c\n", args[0]);
        break;
    case 'c':
        portENTER_CRITICAL(&s_mux);
        s_in.cal_req = true;
        portEXIT_CRITICAL(&s_mux);
        Serial.printf("[fan] ok c (100 %% for %lu ms)\n", (unsigned long)FAN_CAL_MS);
        break;
    case 'h':
    {
        /* Local cooperative-brake test: the same path as a remote hard_brake (fan_on_alert). */
        unsigned long ms = 3000ul;
        if (*args != '\0')
        {
            char *end = nullptr;
            ms        = strtoul(args, &end, 10);
            while ((*end == ' ') || (*end == '\t'))
            {
                end++;
            }
            if ((end == args) || (*end != '\0') || (ms > FAN_HOLD_MAX_MS))
            {
                Serial.printf("[fan] err h [ms 0..%lu]\n", (unsigned long)FAN_HOLD_MAX_MS);
                break;
            }
        }
        fan_on_alert(millis(), (uint32_t)ms, "serial");
        Serial.printf("[fan] ok h %lu\n", ms);
        break;
    }
    case '?':
    {
        fan_status_t st;
        fan_status(&st);
        Serial.printf("[fan] ok ? mode=%c sup=%d kp=%.3f ti=%.3f td=%.3f rpm_max=%.0f rpm=%.0f ref=%.1f y=%.1f "
                      "u=%.1f rej=%lu log=%d cal=%d ref_min=%.1f level=%.1f down=%.1f up=%.1f ts_ms=%lu\n",
                      st.mode ? st.mode : 'a', st.sup, (double)st.kp, (double)st.ti, (double)st.td,
                      (double)st.rpm_max, (double)st.rpm, (double)st.ref, (double)st.y, (double)st.u,
                      (unsigned long)st.rej, (int)st.log, (int)st.cal, (double)FAN_REF_MIN_PCT,
                      (double)FAN_BRAKE_LEVEL_PCT, (double)FAN_RAMP_DOWN_PCT_S, (double)FAN_RAMP_UP_PCT_S,
                      (unsigned long)FAN_TS_MS);
        break;
    }
    default:
        Serial.printf("[fan] err unknown command '%s' (a, p, o <pct>, r <pct>, k <kp> <ti> [td], l 0|1, c, h [ms], ?)\n", ln);
        break;
    }
}

void fan_serial_poll(void)
{
    static char     s_buf[FAN_LINE_MAX];
    static uint32_t s_len      = 0;
    static bool     s_overflow = false;

    int budget = 64; /* bounded work per loop() pass */
    while ((budget-- > 0) && (Serial.available() > 0))
    {
        int ch = Serial.read();
        if (ch < 0)
        {
            break;
        }
        if (ch == '\r')
        {
            continue;
        }
        if (ch == '\n')
        {
            s_buf[s_len] = '\0';
            if (s_overflow)
            {
                Serial.printf("[fan] err line too long (max %d)\n", FAN_LINE_MAX - 1);
            }
            else if (s_len > 0u)
            {
                handle_line(s_buf);
            }
            s_len      = 0;
            s_overflow = false;
            continue;
        }
        if (s_len < (uint32_t)(FAN_LINE_MAX - 1))
        {
            s_buf[s_len++] = (char)ch;
        }
        else
        {
            s_overflow = true;
        }
    }
}

#endif /* APP_ENABLE_FAN_PID */
