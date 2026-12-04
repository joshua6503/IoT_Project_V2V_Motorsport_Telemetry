/**
 * node_lcd.cpp - see node_lcd.h.
 */
#include "node_lcd.h"

#if LCD_ENABLE

#include <Arduino.h>
#include <Wire.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_I2Cexp.h>

#ifndef APP_ENABLE_FAN_PID
#define APP_ENABLE_FAN_PID 0
#endif
#if APP_ENABLE_FAN_PID
#include <stdio.h>
#include "node_fan.h" /* line 1 shows the fan speed (line C) instead of the speed_model km/h */
#endif

#ifndef PIN_I2C_SDA
#define PIN_I2C_SDA 21
#endif
#ifndef PIN_I2C_SCL
#define PIN_I2C_SCL 22
#endif
#ifndef LCD_PERIOD_MS
#define LCD_PERIOD_MS 250u
#endif

#define LCD_I2C_HZ        100000u /* PCF8574 is a 100 kHz part */
#define LCD_RETRY_MS      2000u
#define LCD_REFRESH_ALL_MS 10000u /* rewrite everything now and then: recovers a glitched display */

static QueueHandle_t   s_mailbox = NULL;
static hd44780_I2Cexp *s_lcd     = NULL;

void lcd_post(const lcd_dash_t *d)
{
    if (s_mailbox != NULL)
    {
        (void)xQueueOverwrite(s_mailbox, d);
    }
}

/** Scan the usual PCF8574 (0x20-0x27) and PCF8574A (0x38-0x3F) ranges; log everything that answers. */
static uint8_t scan_for_lcd(void)
{
    uint8_t found = 0;
    for (uint8_t a = 0x20; a <= 0x3F; a++)
    {
        if ((a > 0x27) && (a < 0x38))
        {
            continue;
        }
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0)
        {
            Serial.printf("[lcd] i2c device at 0x%02X\n", (unsigned)a);
            if (found == 0)
            {
                found = a;
            }
        }
    }
    return found;
}

static bool probe(uint8_t addr)
{
    Wire.beginTransmission(addr);
    return Wire.endTransmission() == 0;
}

/** Rewrite only the runs of characters that differ between @p shown and @p want (row @p row). */
static void update_row(uint8_t row, char *shown, const char *want)
{
    size_t from = 0;
    size_t st;
    size_t n;
    while (lcd_text_next_run(shown, want, LCD_TEXT_COLS, from, &st, &n))
    {
        s_lcd->setCursor((uint8_t)st, row);
        s_lcd->write((const uint8_t *)&want[st], n);
        memcpy(&shown[st], &want[st], n);
        from = st + n;
    }
}

static void lcd_task(void *arg)
{
    (void)arg;
    static char shown[LCD_TEXT_ROWS][LCD_TEXT_BUF];
    static char want[LCD_TEXT_ROWS][LCD_TEXT_BUF];

    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, LCD_I2C_HZ);
    uint8_t addr = scan_for_lcd();
    if (addr == 0)
    {
        Serial.println("[lcd] no PCF8574 backpack on the bus (0x20-0x27, 0x38-0x3F): LCD task ends, node keeps running");
        vTaskDelete(NULL);
    }
    Serial.printf("[lcd] using 0x%02X\n", (unsigned)addr);
    s_lcd = new hd44780_I2Cexp(addr);

    bool     need_init = true;
    uint32_t last_all  = 0;
    lcd_dash_t d = {};
    d.alert_type = V2V_ALERT_NONE;
    TickType_t last = xTaskGetTickCount();
    for (;;)
    {
        if (need_init)
        {
            int rc = s_lcd->begin(LCD_TEXT_COLS, LCD_TEXT_ROWS);
            if (rc != 0)
            {
                Serial.printf("[lcd] begin failed (%d), retry in %u ms\n", rc, (unsigned)LCD_RETRY_MS);
                vTaskDelay(pdMS_TO_TICKS(LCD_RETRY_MS));
                last = xTaskGetTickCount();
                continue;
            }
            s_lcd->noCursor();
            memset(shown, ' ', sizeof(shown)); /* init clears the display: all spaces */
            for (unsigned r = 0; r < LCD_TEXT_ROWS; r++)
            {
                shown[r][LCD_TEXT_COLS] = '\0';
            }
            need_init = false;
            last_all  = millis();
            Serial.printf("[lcd] HD44780 via PCF8574 at 0x%02X ready\n", (unsigned)addr);
        }

        if (!probe(addr))
        {
            Serial.println("[lcd] i2c error, will re-init");
            need_init = true;
            vTaskDelay(pdMS_TO_TICKS(LCD_RETRY_MS));
            last = xTaskGetTickCount();
            continue;
        }

        if ((uint32_t)(millis() - last_all) >= LCD_REFRESH_ALL_MS)
        {
            last_all = millis();
            for (unsigned r = 0; r < LCD_TEXT_ROWS; r++)
            {
                memset(shown[r], 0, LCD_TEXT_BUF); /* differs from every want char: full rewrite */
            }
        }

        (void)xQueuePeek(s_mailbox, &d, 0); /* keep the previous values if loop() has not posted yet */
#if APP_ENABLE_FAN_PID
        {
            /* Line 1: "FAN 1234 rpm", the same rpm as the [fan] lines (fan_status), padded to 16 columns. */
            fan_status_t fs;
            fan_status(&fs);
            int rpm = (fs.rpm > 9999.0f) ? 9999 : ((fs.rpm > 0.0f) ? (int)(fs.rpm + 0.5f) : 0);
            char tmp[LCD_TEXT_BUF + 8];
            (void)snprintf(tmp, sizeof tmp, "FAN %4d rpm", rpm);
            (void)snprintf(want[0], LCD_TEXT_BUF, "%-16.16s", tmp);
        }
#else
        lcd_text_line1(want[0], &d);
#endif
        lcd_text_line2(want[1], &d);
        update_row(0, shown[0], want[0]);
        update_row(1, shown[1], want[1]);

        vTaskDelayUntil(&last, pdMS_TO_TICKS(LCD_PERIOD_MS));
    }
}

void lcd_start(void)
{
    s_mailbox = xQueueCreate(1, sizeof(lcd_dash_t));
    xTaskCreate(lcd_task, "lcd", 4096, NULL, 1, NULL);
}

#endif /* LCD_ENABLE */
