/**
 * node_lcd.h - 16x2 character LCD (HD44780 + PCF8574T I2C backpack), same display and text as node A.
 *
 * Library: hd44780 by Bill Perry (hd44780_I2Cexp). Chosen because it is maintained, it detects the
 * PCF8574 pin mapping of unknown backpacks on its own (the Radox 870-408 backpack wiring is not
 * documented), it drives the bus with plain Wire calls (no busy-wait on the display) and it reports
 * a missing display from begin() instead of hanging.
 *
 * The LCD runs in its own task at LCD_PERIOD_MS (4 Hz) so loop() and the telemetry path never wait
 * for I2C. Behind LCD_ENABLE: with 0 nothing here is compiled and the library is not needed.
 */
#ifndef NODE_LCD_H
#define NODE_LCD_H

#include "config.h"

#ifndef LCD_ENABLE
#define LCD_ENABLE 1
#endif

#if LCD_ENABLE

#include "src/lcd_text.h"

/** Start the LCD task: scans the I2C bus, initialises the display, then refreshes it. Call once from setup(). */
void lcd_start(void);

/** Hand the latest values to the LCD task (1-slot mailbox, never blocks). Call from loop(). */
void lcd_post(const lcd_dash_t *d);

#else

#include "src/lcd_text.h"

static inline void lcd_start(void) {}
static inline void lcd_post(const lcd_dash_t *d) { (void)d; }

#endif /* LCD_ENABLE */

#endif /* NODE_LCD_H */
