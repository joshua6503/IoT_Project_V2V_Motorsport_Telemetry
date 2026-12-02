/* AUTO-GENERATED COPY — edit interfaces/c/ instead.
 * Source: firmware/common/include/lcd_text.h
 * Regenerate with: python tools/sync_protocol.py
 */
/**
 * @file lcd_text.h
 * @brief Pure text formatter for the 16x2 character LCD of node A, plus changed-run detection.
 *
 * Hardware-independent (no SDK, no RTOS, no I/O, no allocation). Every line is exactly
 * LCD_TEXT_COLS printable ASCII characters (space padded), NUL-terminated, with every field
 * at a fixed column so that a change rewrites only the characters that changed.
 *
 *   line 1: "VEL  123 km/h   "   speed 0..999 km/h right-aligned in 4 columns, "---" when not valid
 *   line 2: "T45  B12  HBRAKE"   TPS and brake % (0..100, "--" when not valid) left-aligned in
 *                                3 columns each, then the alert (at most 6 characters)
 *
 * Line 2 layout: "T" + 3 + " B" + 3 + " " + 6 = 16. "T100 B100 " already takes 10 columns, so the alert
 * names are at most 6 characters: OK, MANUAL, HBRAKE, OBSTCL, OVTEMP.
 */
#ifndef LCD_TEXT_H
#define LCD_TEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "v2v_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LCD_TEXT_COLS 16u
#define LCD_TEXT_ROWS 2u
#define LCD_TEXT_BUF  (LCD_TEXT_COLS + 1u) /**< one line plus the terminator */

/** What the LCD shows. */
typedef struct
{
    bool speed_valid;
    float speed_kmh;
    bool tps_valid;
    float tps_pct;
    bool brake_valid;
    float brake_pct;
    v2v_alert_type_t alert_type;
} lcd_dash_t;

/** Line 1: "VEL " + speed (4 columns, right-aligned) + " km/h", padded to 16. */
void lcd_text_line1(char out[LCD_TEXT_BUF], const lcd_dash_t *d);

/** Line 2: "T" + tps (3, left) + " B" + brake (3, left) + " " + alert (6, left) = 16. */
void lcd_text_line2(char out[LCD_TEXT_BUF], const lcd_dash_t *d);

/** Alert name of at most 6 characters ("OK" for none or an unknown type). */
const char *lcd_text_alert(v2v_alert_type_t t);

/**
 * @brief Find the next run of differing characters between two lines of @p n characters,
 *        starting at column @p from.
 * @param[out] start first differing column
 * @param[out] len   run length (consecutive differing columns)
 * @return false when nothing differs from @p from on (or invalid arguments).
 */
bool lcd_text_next_run(const char *old_line, const char *new_line, size_t n, size_t from, size_t *start,
                       size_t *len);

#ifdef __cplusplus
}
#endif

#endif /* LCD_TEXT_H */
