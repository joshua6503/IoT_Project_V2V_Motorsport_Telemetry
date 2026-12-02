/**
 * @file board_io.h
 * @brief Thin, SDK-free interface over the RW612 peripherals used by MP1.
 *
 * Upper layers address pins by logical id (board_io_t), never by number; the
 * mapping lives in board_pins.h. Only board_io.c includes fsl_*.h.
 */
#ifndef BOARD_IO_H
#define BOARD_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Upper bound for the shift-light bar; the fitted count is board_shift_led_count(). */
#define BOARD_SHIFT_LED_MAX 8u

/** Logical GPIO lines. */
typedef enum
{
    BOARD_IO_LED_GREEN = 0,
    BOARD_IO_LED_YELLOW,
    BOARD_IO_LED_RED,
    BOARD_IO_BUZZER,
    BOARD_IO_HCSR04_TRIG,
    BOARD_IO_HCSR04_ECHO,
    BOARD_IO_DHT11,
    BOARD_IO_SHIFT_0, /**< BOARD_IO_SHIFT_0 + i, i < board_shift_led_count() */
    BOARD_IO_COUNT = BOARD_IO_SHIFT_0 + BOARD_SHIFT_LED_MAX
} board_io_t;

/** Logical ADC inputs. */
typedef enum
{
    BOARD_ADC_BRAKE = 0,
    BOARD_ADC_TPS,
    BOARD_ADC_COUNT
} board_adc_t;

/** Pins, clocks, debug console, GPIO, ADC and timebase. Call once, first. */
void board_init_all(void);

/** Configure @p io as output and drive @p level. */
void board_gpio_set_output(board_io_t io, bool level);
/** Configure @p io as input (external pull-up/down as wired). */
void board_gpio_set_input(board_io_t io);
/** Drive an output previously configured with board_gpio_set_output(). */
void board_gpio_write(board_io_t io, bool level);
/** Read the level of @p io. */
bool board_gpio_read(board_io_t io);

/** LED polarity from board_pins.h: true if a high level lights the LED. */
bool board_led_active_high(void);
/** Number of shift-light LEDs fitted (0..BOARD_SHIFT_LED_MAX). */
uint8_t board_shift_led_count(void);

/**
 * @brief One blocking single-shot ADC conversion.
 * @param[out] raw Raw conversion result (format: see TODO(tutor) in board_io.c).
 * @return false on timeout or invalid arguments.
 */
bool board_adc_read_raw(board_adc_t ch, int32_t *raw);

/** Number of single-ended ADC channels board_adc_read_channel_raw() accepts (CH0..CH7). */
#define BOARD_ADC_SCAN_CHANNELS 8u

/**
 * @brief Raw conversion of single-ended channel @p channel (0..7), for the boot scan (OPEN-014).
 * @return false on timeout, invalid channel or NULL @p raw.
 */
bool board_adc_read_channel_raw(uint8_t channel, int32_t *raw);

/** ADC self-calibration result kept at init (board_io.c adc_init). */
#define BOARD_ADC_CAL_HIST 12u
typedef struct
{
    bool ok;        /**< self-calibration accepted; false = no correction applied (user calibration 0/0) */
    int16_t off;    /**< OFFSET_CAL kept (16-bit signed) */
    int16_t gain;   /**< GAIN_CAL kept (16-bit signed) */
    uint8_t inits;  /**< GAU inits done */
    uint8_t runs;   /**< calibration runs done in total */
    int16_t hist[BOARD_ADC_CAL_HIST]; /**< GAIN_CAL of each run */
} board_adc_cal_t;
void board_adc_cal_diag(board_adc_cal_t *out);

/**
 * @brief Diagnostic (brake-range investigation): raw conversions of the ADC's own internal sources with the
 *        same configuration as the pots, in this order: vref_12, vbat_s, vssa (kADC_VREF, kADC_VBATS, kADC_VSSA,
 *        fsl_adc.h:316-320; kADC_TEMPP is compiled out for the RW612, fsl_adc.h:322-324).
 *
 * Reading the internal reference/ground next to the pot separates "the ADC scale changed" from "the input
 * voltage changed". Same rules as board_adc_read_raw(): call from one task only.
 * @param[out] out BOARD_ADC_INTERNAL_COUNT values; a source that does not convert in time gives INT32_MIN there.
 */
#define BOARD_ADC_INTERNAL_COUNT 3u
void board_adc_read_internal(int32_t out[BOARD_ADC_INTERNAL_COUNT]);

/** Last ADC conversion: full 32-bit result word and FIFO data count seen before the read. */
void board_adc_last_diag(uint32_t *raw32, uint8_t *fifo_count);

/** Timebase clock as reported by the SDK (CLOCK_GetCTimerClkFreq) and the prescale applied. */
void board_timebase_info(uint32_t *ctimer_hz, uint32_t *prescale);

/**
 * @brief Run board_delay_us(@p us) and measure it with the timebase CTIMER and with the
 *        core cycle counter (independent of the CTIMER clock).
 * @param[out] ctimer_ticks CTIMER TC delta (expected == us).
 * @param[out] core_cycles  DWT CYCCNT delta (expected == us * core_hz / 1e6).
 * @param[out] core_hz      SystemCoreClock.
 * @return false if the core has no cycle counter or an argument is NULL.
 */
bool board_timebase_measure(uint32_t us, uint32_t *ctimer_ticks, uint32_t *core_cycles, uint32_t *core_hz);

/** Free-running microsecond counter (wraps after ~71 min; use unsigned differences). */
uint32_t board_time_us(void);
/** Milliseconds since board_init_all() (wraps after ~49 days). */
uint32_t board_time_ms(void);
/** Busy-wait at least @p us microseconds. */
void board_delay_us(uint32_t us);

/** Start a 50 % square wave at @p freq_hz on the buzzer pin (passive buzzer). */
void board_tone_start(uint32_t freq_hz);
/** Stop the square wave. */
void board_tone_stop(void);

/**
 * @brief I2C master (FLEXCOMM2, 100 kHz): is a device answering at 7-bit address @p addr7?
 *
 * Blocking, polling. The bus is shared with the on-board P3T1755 and the MCU-Link bridge; call the
 * I2C functions from one task only. A stuck bus returns false after the controller timeout (35 ms).
 */
bool board_i2c_probe(uint8_t addr7);

/**
 * @brief Blocking write: start, @p addr7 (W), @p prefix, @p len bytes of @p data, stop.
 * @return false on NAK, timeout, arbitration loss or invalid arguments.
 */
bool board_i2c_write(uint8_t addr7, uint8_t prefix, const uint8_t *data, size_t len);

/** Status code of the last failed board_i2c_write() (fsl status_t) and how many times the master was reset. */
void board_i2c_diag(int32_t *last_status, uint32_t *recoveries);

/** printf-style line to the debug console (UART over MCU-Link). */
void board_log(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_IO_H */
