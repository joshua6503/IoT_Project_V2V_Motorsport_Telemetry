/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/src/lcd_text.c
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file lcd_text.c
 * @brief 16x2 LCD text formatter. See lcd_text.h.
 */
#include "lcd_text.h"

#include <stdio.h>
#include <string.h>

/** Round @p v to the nearest integer and clamp it to lo..hi (NaN -> lo). */
static int round_clamp(float v, int lo, int hi)
{
    if (!(v == v))
    {
        return lo;
    }
    if (v <= (float)lo)
    {
        return lo;
    }
    if (v >= (float)hi)
    {
        return hi;
    }
    return (int)(v + 0.5f);
}

/** Copy @p s into @p out and pad with spaces to exactly LCD_TEXT_COLS characters. */
static void pad16(char out[LCD_TEXT_BUF], const char *s)
{
    size_t n = strlen(s);
    if (n > LCD_TEXT_COLS)
    {
        n = LCD_TEXT_COLS;
    }
    (void)memcpy(out, s, n);
    (void)memset(&out[n], ' ', LCD_TEXT_COLS - n);
    out[LCD_TEXT_COLS] = '\0';
}

const char *lcd_text_alert(v2v_alert_type_t t)
{
    switch (t)
    {
        case V2V_ALERT_MANUAL:
            return "MANUAL";
        case V2V_ALERT_HARD_BRAKE:
            return "HBRAKE";
        case V2V_ALERT_OBSTACLE:
            return "OBSTCL";
        case V2V_ALERT_OVERTEMP:
            return "OVTEMP";
        default:
            return "OK";
    }
}

void lcd_text_line1(char out[LCD_TEXT_BUF], const lcd_dash_t *d)
{
    if (out == NULL)
    {
        return;
    }
    char tmp[32];
    if ((d == NULL) || !d->speed_valid)
    {
        (void)snprintf(tmp, sizeof tmp, "VEL  --- km/h");
    }
    else
    {
        (void)snprintf(tmp, sizeof tmp, "VEL %4d km/h", round_clamp(d->speed_kmh, 0, 999));
    }
    pad16(out, tmp);
}

static void pct3(char out[4], bool valid, float v)
{
    if (valid)
    {
        (void)snprintf(out, 4, "%d", round_clamp(v, 0, 100));
    }
    else
    {
        (void)snprintf(out, 4, "--");
    }
}

void lcd_text_line2(char out[LCD_TEXT_BUF], const lcd_dash_t *d)
{
    if (out == NULL)
    {
        return;
    }
    if (d == NULL)
    {
        pad16(out, "");
        return;
    }
    char t[4];
    char b[4];
    char tmp[32];
    if ((d->remote_src == LCD_SRC_BLE) || (d->remote_src == LCD_SRC_MQTT))
    {
        const char *src = (d->remote_src == LCD_SRC_BLE) ? "BLE" : "MQT";
        const char *sev = (d->remote_sev == V2V_SEVERITY_CRITICAL) ? "CRIT"
                          : (d->remote_sev == V2V_SEVERITY_WARNING) ? "WARN"
                                                                    : "INFO";
        (void)snprintf(tmp, sizeof tmp, "%s %-6.6s %s", src, lcd_text_alert(d->remote_type), sev);
        pad16(out, tmp);
        return;
    }
    pct3(t, d->tps_valid, d->tps_pct);
    pct3(b, d->brake_valid, d->brake_pct);
    (void)snprintf(tmp, sizeof tmp, "T%-3s B%-3s %-6.6s", t, b, lcd_text_alert(d->alert_type));
    pad16(out, tmp);
}

bool lcd_text_next_run(const char *old_line, const char *new_line, size_t n, size_t from, size_t *start,
                       size_t *len)
{
    if ((old_line == NULL) || (new_line == NULL) || (start == NULL) || (len == NULL))
    {
        return false;
    }
    size_t i = from;
    while ((i < n) && (old_line[i] == new_line[i]))
    {
        i++;
    }
    if (i >= n)
    {
        return false;
    }
    size_t j = i;
    while ((j < n) && (old_line[j] != new_line[j]))
    {
        j++;
    }
    *start = i;
    *len   = j - i;
    return true;
}
