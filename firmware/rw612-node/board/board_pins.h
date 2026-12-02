/**
 * @file board_pins.h
 * @brief Every pin and peripheral instance used by the MP1 node. The ONLY place
 *        where they are written.
 *
 * MP1 pin map DEC-005 (HANDOFF-002/003); sources per row in hardware/pinout.md.
 * Included only by board/board_io.c, after app_config.h (fsl_* types are referenced here).
 *
 * Value formats:
 *   *_PORT, *_PIN  GPIO port and pin for fsl_gpio.h. GPIO_n -> port 0 pin n (n < 32),
 *                  port 1 pin n-32 (n >= 32) [SDK: driver_examples/ctimer/capture/app.h
 *                  "GPIO52: Port 1 Pin 20"; component_examples/memfault/pin_mux.c GPIO_55 = PIO1_23].
 *   *_MUX          IO_MUX_* function from fsl_io_mux.h passed to IO_MUX_SetPinMux().
 *
 * Headers: Arduino D3..D9 [UM12160 p.19-20, Tables 14-15], A0/A1 [UM12160 Rev. 2.0 p.21, Table 17].
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

/* ------------------------------------------------------------------------- */
/* Status LEDs — external LED + 330 ohm to GND, active high                  */
/* ------------------------------------------------------------------------- */
#define BOARD_LED_GREEN_PORT  0U /* GPIO_15, D3 (J1-8) */
#define BOARD_LED_GREEN_PIN   15U
#define BOARD_LED_GREEN_MUX   IO_MUX_GPIO15
#define BOARD_LED_YELLOW_PORT 0U /* GPIO_18, D4 (J1-10) */
#define BOARD_LED_YELLOW_PIN  18U
#define BOARD_LED_YELLOW_MUX  IO_MUX_GPIO18
#define BOARD_LED_RED_PORT    0U /* GPIO_27, D5 (J1-12) */
#define BOARD_LED_RED_PIN     27U
#define BOARD_LED_RED_MUX     IO_MUX_GPIO27

#define BOARD_LED_ACTIVE_HIGH 1U

/* ------------------------------------------------------------------------- */
/* Shift-light bar — not fitted in MP1 (APP_ENABLE_SHIFT_LIGHT 0)            */
/* ------------------------------------------------------------------------- */
#define BOARD_SHIFT_LED_COUNT      0U
#define BOARD_SHIFT_LED_PORTS      {0U}
#define BOARD_SHIFT_LED_PINS       {0U}
#define BOARD_SHIFT_LED_INIT_MUX() do { } while (0)

/* ------------------------------------------------------------------------- */
/* Buzzer — GPIO_0, D6 (J1-14), through an NPN (high = on).                  */
/* GPIO_0 also lights the on-board blue LED via SJ2 [UM12160 p.19, Table 14]. */
/* Passive: CTIMER0 match 0 on GPIO_0 [SDK: ctimer/simple_pwm/pin_mux.c:63].  */
/* ------------------------------------------------------------------------- */
#define BOARD_BUZZER_PORT             0U
#define BOARD_BUZZER_PIN              0U
#define BOARD_BUZZER_GPIO_MUX         IO_MUX_GPIO0
#define BOARD_BUZZER_PWM_MUX          IO_MUX_CT0_MAT0_OUT
#define BOARD_BUZZER_PWM_CTIMER       CTIMER0
#define BOARD_BUZZER_PWM_CTIMER_ID    0U
#define BOARD_BUZZER_PWM_CLK_ATTACH   kSFRO_to_CTIMER0
#define BOARD_BUZZER_PWM_MATCH        kCTIMER_Match_0
#define BOARD_BUZZER_PWM_PERIOD_MATCH kCTIMER_Match_3 /* as ctimer/simple_pwm/simple_pwm.c:21 */

/* ------------------------------------------------------------------------- */
/* HC-SR04 — TRIG GPIO_20 D7 (J1-16); ECHO GPIO_50 D8 (J2-2) via 2.2k/3.3k   */
/* divider (5 V tolerance unknown, OPEN-015).                                */
/* ------------------------------------------------------------------------- */
#define BOARD_HCSR04_TRIG_PORT 0U
#define BOARD_HCSR04_TRIG_PIN  20U
#define BOARD_HCSR04_TRIG_MUX  IO_MUX_GPIO20
#define BOARD_HCSR04_ECHO_PORT 1U
#define BOARD_HCSR04_ECHO_PIN  18U
#define BOARD_HCSR04_ECHO_MUX  IO_MUX_GPIO50

/* ------------------------------------------------------------------------- */
/* DHT11 — GPIO_52, D9 (J2-4); drive low / release as input                 */
/* ------------------------------------------------------------------------- */
#define BOARD_DHT11_PORT 1U
#define BOARD_DHT11_PIN  20U
#define BOARD_DHT11_MUX  IO_MUX_GPIO52

/* ------------------------------------------------------------------------- */
/* Potentiometers on the ADC (Vref 1.2 V, valid input > 0.2 V)               */
/* ------------------------------------------------------------------------- */
#define BOARD_ADC_BASE     GAU_GPADC0 /* [SDK: adc/software_trigger/app.h] */
/* GPIO -> GPADC channel. No document gives a GPIO -> GPADC table; known points:
 *  - GPIO_42 (A0, J4-2) = kADC_CH0: bench boot scan 2026-12-02 (OPEN-014 closed): only ch0 followed the pot on
 *    A0 (3436 at one end, 26955 at the other). Fits GPIO_42 = ACOMP positive channel 0
 *    [SDK: driver_examples/acomp/basic/example_board_readme.md:40, app.h kACOMP_PosCh0].
 *  - GPIO_46 (Pmod J7-3) = kADC_CH4 [SDK: driver_examples/adc/software_trigger/app.h:16, example_board_readme.md:37].
 *    DO NOT USE on this board: shorted to GND on the board itself (measured 2026-12-02; suspected damage).
 *  - GPIO_(42+n) = channel n fits both; GPIO42-50 are the pins muxed with the GAU analog block
 *    [SDK: demo_apps/hello_world/board.c:439-441]; single-ended inputs gpadc_ch[0..7] vs vssa [RM00278 §22, p.525-526].
 * Brake moved from J7-3 to A0 after the GPIO_46 short (Joshua, 2026-12-02). */
#define BOARD_ADC_CH_BRAKE kADC_CH0 /* GPIO_42, Arduino A0 = J4-2 [UM12160 Rev. 2.0 p.21, Table 17] */
/* TPS on Arduino A1 = J4-4, GPIO_43 [UM12160 Rev. 2.0 p.21, Table 17]. Channel: ASSUMPTION kADC_CH1 (GPIO_42+1,
 * inferred from the rule above; confirm with the boot ADC scan). GPIO_43 is also the DAC output pin of the SDK
 * DAC examples [SDK: driver_examples/dac/normal/example_board_readme.md:37]; the DAC is never enabled here. */
#define BOARD_ADC_CH_TPS kADC_CH1

/* ------------------------------------------------------------------------- */
/* I2C master on FLEXCOMM2 — SDA GPIO_16 (J2-18), SCL GPIO_17 (J2-20).        */
/* Shared with the on-board P3T1755 and the MCU-Link I2C bridge [UM12160 p.15  */
/* §2.5; p.20 Table 15]. Example: driver_examples/i2c/polling_b2b/master       */
/* (pin_mux.c:63 IO_MUX_FC2_I2C_16_17, hardware_init.c kSFRO_to_FLEXCOMM2,     */
/* app.h:15-16 I2C2 / CLOCK_GetFlexCommClkFreq(2U), i2c_polling_b2b_master.c:23 */
/* I2C_BAUDRATE 100000U).                                                     */
/* ------------------------------------------------------------------------- */
#define BOARD_I2C_BASE       I2C2
#define BOARD_I2C_FC_ID      2U
#define BOARD_I2C_MUX        IO_MUX_FC2_I2C_16_17
#define BOARD_I2C_CLK_ATTACH kSFRO_to_FLEXCOMM2
#define BOARD_I2C_BAUD_HZ    100000U

/* ------------------------------------------------------------------------- */
/* Free-running microsecond timebase — CTIMER1 from SFRO 16 MHz (DEC-007).   */
/* CTIMER0 is reserved for the passive-buzzer PWM on GPIO_0.                 */
/* ------------------------------------------------------------------------- */
#define BOARD_TIMEBASE_CTIMER     CTIMER1
#define BOARD_TIMEBASE_CTIMER_ID  1U
#define BOARD_TIMEBASE_CLK_ATTACH kSFRO_to_CTIMER1 /* fsl_clock.h, clock_attach_id_t */

#endif /* BOARD_PINS_H */
