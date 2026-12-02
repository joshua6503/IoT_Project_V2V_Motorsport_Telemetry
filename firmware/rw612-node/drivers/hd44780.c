/**
 * @file hd44780.c
 * @brief HD44780 over PCF8574. See hd44780.h for the references ([HD p.N], [PCF p.N]).
 *
 * Transport: each PCF8574 data byte drives P7..P0 after its acknowledge, in order, within one I2C
 * write [PCF p.8, §8.2 "Writing to the port (Output mode)", Fig 8]. One 4-bit transfer is three bytes:
 * data with E low, data with E high, data with E low. The LCD latches on the falling edge of E
 * [HD p.33 Figure 17; p.49 AC Characteristics]. At 100 kHz one byte takes about 90 us, so every timing of
 * the write cycle at VCC 2.7-4.5 V [HD p.49, AC Characteristics "Write Operation": tcycE >= 1000 ns,
 * PWEH >= 450 ns, tAS >= 60 ns, tDSW >= 195 ns, tH >= 10 ns] is met with a wide margin without any delay.
 *
 * The busy flag is never read (R/W is held low), so waits between instructions follow the "BF not checked"
 * rule: longer than the execution time [HD p.46 Figure 24 note; p.24-25 Table 6]. 37 us instructions:
 * the next one starts at least 3 bytes (~270 us) later. Clear display: Table 6 gives no time; 2 ms is used,
 * above the 1.52 ms of Return home (ASSUMPTION).
 */
#include "hd44780.h"

#include "board_io.h"

/* Instructions [HD p.24-25, Table 6]. */
#define HD_CLEAR           0x01u /* clear display */
#define HD_ENTRY_INC       0x06u /* entry mode set: I/D = 1 (increment), S = 0 (no shift) */
#define HD_DISPLAY_OFF     0x08u /* display on/off control: D = C = B = 0 */
#define HD_DISPLAY_ON      0x0Cu /* D = 1, cursor C = 0, blink B = 0 */
#define HD_FUNC_4BIT_2LINE 0x28u /* function set: DL = 0 (4-bit), N = 1 (2 lines), F = 0 (5x8 dots) [HD p.27-28] */
#define HD_SET_DDRAM       0x80u /* set DDRAM address: 1AAAAAAA */
#define HD_LINE2_ADDR      0x40u /* 2-line display: 00H-27H line 1, 40H-67H line 2 [HD p.29] */

/* Waits of the 4-bit initialisation [HD p.46 Figure 24]. */
#define HD_POWER_ON_MS  50u /* "more than 40 ms after VCC rises to 2.7 V" */
#define HD_INIT_WAIT1_MS 5u /* "more than 4.1 ms" */
#define HD_INIT_WAIT2_MS 1u /* "more than 100 us" (1 ms: the delay function's resolution) */
#define HD_CLEAR_MS      2u /* see file comment */

static uint8_t s_addr;
static hd44780_delay_ms_t s_delay;
static bool s_bl = true;
static hd44780_bus_guard_t s_enter;
static hd44780_bus_guard_t s_leave;

void hd44780_set_bus_guard(hd44780_bus_guard_t enter, hd44780_bus_guard_t leave)
{
    s_enter = enter;
    s_leave = leave;
}

static bool i2c_write_guarded(uint8_t prefix, const uint8_t *data, size_t len)
{
    if (s_enter != NULL)
    {
        s_enter();
    }
    bool ok = board_i2c_write(s_addr, prefix, data, len);
    if (s_leave != NULL)
    {
        s_leave();
    }
    return ok;
}

bool hd44780_is_pcf_addr(uint8_t addr7)
{
    return ((addr7 >= 0x20u) && (addr7 <= 0x27u)) || ((addr7 >= 0x38u) && (addr7 <= 0x3Fu));
}

/** Port byte for a 4-bit value @p nib (bit 0 -> D4) with RS = @p rs and E = @p e. R/W stays low (write). */
static uint8_t port_byte(uint8_t nib, bool rs, bool e)
{
    uint8_t b = 0u;
    b |= (uint8_t)(((nib >> 0) & 1u) << HD44780_PCF_BIT_D4);
    b |= (uint8_t)(((nib >> 1) & 1u) << HD44780_PCF_BIT_D5);
    b |= (uint8_t)(((nib >> 2) & 1u) << HD44780_PCF_BIT_D6);
    b |= (uint8_t)(((nib >> 3) & 1u) << HD44780_PCF_BIT_D7);
    if (rs)
    {
        b |= (uint8_t)(1u << HD44780_PCF_BIT_RS);
    }
    if (e)
    {
        b |= (uint8_t)(1u << HD44780_PCF_BIT_E);
    }
    if (s_bl == (HD44780_PCF_BL_ACTIVE_HIGH != 0))
    {
        b |= (uint8_t)(1u << HD44780_PCF_BIT_BL);
    }
    return b;
}

/** Fill 3 bytes: E low, E high, E low with the same data (one falling edge of E). */
static void nibble_bytes(uint8_t out[3], uint8_t nib, bool rs)
{
    out[0] = port_byte(nib, rs, false);
    out[1] = port_byte(nib, rs, true);
    out[2] = port_byte(nib, rs, false);
}

/** Send bytes in one I2C write (board_i2c_write sends its prefix byte first). */
static bool send(const uint8_t *b, size_t n)
{
    return (n > 0u) && i2c_write_guarded(b[0], &b[1], (n > 1u) ? (n - 1u) : 0u);
}

static bool send_nibble(uint8_t nib, bool rs)
{
    uint8_t b[3];
    nibble_bytes(b, nib, rs);
    return send(b, sizeof b);
}

/** One 8-bit instruction or data byte as two 4-bit transfers, high nibble first [HD p.22 Figure 9]. */
static bool send_byte(uint8_t v, bool rs)
{
    uint8_t b[6];
    nibble_bytes(&b[0], (uint8_t)(v >> 4), rs);
    nibble_bytes(&b[3], (uint8_t)(v & 0x0Fu), rs);
    return send(b, sizeof b);
}

bool hd44780_init(uint8_t addr7, hd44780_delay_ms_t delay_ms)
{
    if ((delay_ms == NULL) || !hd44780_is_pcf_addr(addr7))
    {
        return false;
    }
    s_addr  = addr7;
    s_delay = delay_ms;
    s_bl    = true;

    /* [HD p.46 Figure 24, 4-Bit Interface] */
    s_delay(HD_POWER_ON_MS);
    bool ok = send_nibble(0x3u, false); /* function set, interface 8 bits */
    s_delay(HD_INIT_WAIT1_MS);
    ok = ok && send_nibble(0x3u, false);
    s_delay(HD_INIT_WAIT2_MS);
    ok = ok && send_nibble(0x3u, false);
    s_delay(HD_INIT_WAIT2_MS);
    ok = ok && send_nibble(0x2u, false);          /* function set: interface 4 bits (still an 8-bit write) */
    ok = ok && send_byte(HD_FUNC_4BIT_2LINE, false); /* lines and font: cannot change after this */
    ok = ok && send_byte(HD_DISPLAY_OFF, false);
    ok = ok && hd44780_clear();
    ok = ok && send_byte(HD_ENTRY_INC, false);
    /* "Initialization ends" here [HD p.46]; then switch the display on. */
    ok = ok && send_byte(HD_DISPLAY_ON, false);
    return ok;
}

bool hd44780_clear(void)
{
    bool ok = send_byte(HD_CLEAR, false);
    if (s_delay != NULL)
    {
        s_delay(HD_CLEAR_MS);
    }
    return ok;
}

bool hd44780_set_cursor(uint8_t row, uint8_t col)
{
    if ((row > 1u) || (col > 39u))
    {
        return false;
    }
    uint8_t a = (uint8_t)((row == 0u) ? col : (HD_LINE2_ADDR + col));
    return send_byte((uint8_t)(HD_SET_DDRAM | a), false);
}

bool hd44780_write(const char *s, size_t n)
{
    if (s == NULL)
    {
        return false;
    }
    /* One I2C write per character (6 bytes, ~0.6 ms at 100 kHz). */
    for (size_t i = 0u; i < n; i++)
    {
        if (!send_byte((uint8_t)s[i], true))
        {
            return false;
        }
    }
    return true;
}

bool hd44780_backlight(bool on)
{
    s_bl      = on;
    uint8_t b = port_byte(0u, false, false);
    return i2c_write_guarded(b, &b, 1u); /* same port value twice; E stays low */
}
