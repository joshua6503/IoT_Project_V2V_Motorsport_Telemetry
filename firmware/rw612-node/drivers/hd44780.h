/**
 * @file hd44780.h
 * @brief HD44780 16x2 character LCD in 4-bit mode through a PCF8574(T) I2C backpack (write-only).
 *
 * Talks to the MCU only through board/ (board_i2c_write). Blocking; call from one low-priority task.
 * Delays go through a caller-supplied function (the caller's task sleeps, nothing busy-waits).
 *
 * References:
 *  [HD p.N]  Hitachi "HD44780U (LCD-II) Dot Matrix Liquid Crystal Display Controller/Driver",
 *            ADE-207-272(Z), '99.9, Rev. 0.0 (printed page numbers).
 *  [PCF p.N] NXP "PCF8574; PCF8574A Remote 8-bit I/O expander for I2C-bus with interrupt",
 *            Product data sheet Rev. 5, 27 May 2013.
 */
#ifndef HD44780_H
#define HD44780_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Backpack wiring: which PCF8574 port bit (P0..P7) drives each LCD line. ASSUMPTION: the common
 * PCF8574T backpack mapping (P0 RS, P1 R/W, P2 E, P3 backlight, P4..P7 = D4..D7). It is NOT in either
 * datasheet and varies between backpacks: if the bench shows garbage or nothing, change these numbers.
 */
#ifndef HD44780_PCF_BIT_RS
#define HD44780_PCF_BIT_RS 0u
#endif
#ifndef HD44780_PCF_BIT_RW
#define HD44780_PCF_BIT_RW 1u
#endif
#ifndef HD44780_PCF_BIT_E
#define HD44780_PCF_BIT_E 2u
#endif
#ifndef HD44780_PCF_BIT_BL
#define HD44780_PCF_BIT_BL 3u
#endif
#ifndef HD44780_PCF_BIT_D4
#define HD44780_PCF_BIT_D4 4u
#endif
#ifndef HD44780_PCF_BIT_D5
#define HD44780_PCF_BIT_D5 5u
#endif
#ifndef HD44780_PCF_BIT_D6
#define HD44780_PCF_BIT_D6 6u
#endif
#ifndef HD44780_PCF_BIT_D7
#define HD44780_PCF_BIT_D7 7u
#endif
/** 1 = backlight on when its bit is high (ASSUMPTION, common backpack: NPN/PNP stage, check on the bench). */
#ifndef HD44780_PCF_BL_ACTIVE_HIGH
#define HD44780_PCF_BL_ACTIVE_HIGH 1
#endif

/**
 * PCF8574 7-bit addresses: 0100 A2 A1 A0 = 0x20..0x27; PCF8574A: 0111 A2 A1 A0 = 0x38..0x3F
 * [PCF p.5, Fig 6, Table 4]. 0x27 = A2..A0 all high, the usual backpack default (ASSUMPTION: the bus scan
 * decides).
 */
#define HD44780_PCF_ADDR_DEFAULT 0x27u

/** true if @p addr7 is a PCF8574 or PCF8574A address [PCF p.5]. */
bool hd44780_is_pcf_addr(uint8_t addr7);

/** Called around every I2C transfer (e.g. suspend/resume the scheduler); NULL = nothing. */
typedef void (*hd44780_bus_guard_t)(void);

/**
 * @brief Optional guard around each I2C transfer. The FC I2C master holds SCL low while it waits for the CPU;
 *        if the calling task is preempted for longer than the controller timeout mid-transfer, the transfer fails.
 */
void hd44780_set_bus_guard(hd44780_bus_guard_t enter, hd44780_bus_guard_t leave);

/** Sleep at least @p ms milliseconds. */
typedef void (*hd44780_delay_ms_t)(uint32_t ms);

/**
 * @brief 4-bit "initializing by instruction" sequence, then 2 lines / 5x8 font, display on, cursor off,
 *        increment, cleared, backlight on [HD p.46 Figure 24].
 * @return false on the first I2C error.
 */
bool hd44780_init(uint8_t addr7, hd44780_delay_ms_t delay_ms);

/** Clear the display and return the cursor home (waits for the instruction to finish). */
bool hd44780_clear(void);

/** Move the cursor: @p row 0..1, @p col 0..39. */
bool hd44780_set_cursor(uint8_t row, uint8_t col);

/** Write @p n characters at the cursor (the cursor increments). */
bool hd44780_write(const char *s, size_t n);

/** Backlight on/off (sent immediately; kept for every later write). */
bool hd44780_backlight(bool on);

#ifdef __cplusplus
}
#endif

#endif /* HD44780_H */
