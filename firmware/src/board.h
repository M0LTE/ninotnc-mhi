/*
 * NinoTNC N9600A4r2 board support for the dsPIC33EP256GP502 and
 * pin-compatible dsPIC33EP512GP502.
 *
 * Pin map derived from the 2020-11-21 N9600A4r2 schematic and checked
 * against the stock 3.44 firmware's peripheral setup.
 */
#ifndef HELLO_BOARD_H
#define HELLO_BOARD_H

#include <xc.h>
#include <stdint.h>
#include <libpic30.h>

/* 7.3728 MHz crystal, PLLFBD = 70 (M = 72), CLKDIV = 0 -> 66.36 MIPS. */
#define BOARD_FCY_HZ 66360000ul

/* UART1: 57600 8N1. 66.36e6 / (4 * (287 + 1)) = 57604 baud (+72 ppm). */
#define BOARD_UART_BRG 287u

/* Audio sample / symbol tick: Fcy / 1152 = 57604 Hz (and 1200.09 baud
 * with 48 samples per bit). PR3 is the period register value. */
#define BOARD_T3_PERIOD 1151u
#define BOARD_T3_TICK_HZ 57604ul

/* PTT / LED outputs (PORTB). */
#define PIN_PTT_LAT   LATBbits.LATB0
#define PIN_TXQ_LAT   LATBbits.LATB7
#define PIN_PKT_LAT   LATBbits.LATB12
#define PIN_CRC_LAT   LATBbits.LATB13
#define PIN_DCD_LAT   LATBbits.LATB14

/* Switch inputs (PORTB). All have internal pull-downs enabled below. */
#define PIN_TESTTX_PORT PORTBbits.RB11
#define PIN_MODE0_PORT  PORTBbits.RB3
#define PIN_MODE1_PORT  PORTBbits.RB2
#define PIN_MODE2_PORT  PORTBbits.RB1
#define PIN_MODE3_PORT  PORTBbits.RB15

/* OC1 PWM carrier / output compare on RP42 (RB10, pin 21). */
#define BOARD_OC1_PPS_VALUE 16u

/* PWM carrier period: Fcy / (OC1RS + 1) = 66.36 MHz / 256 = 259.2 kHz.
 * Eight-bit resolution is plenty for a 4th-order 8.16 kHz Bessel filter. */
#define BOARD_PWM_PERIOD 255u
#define BOARD_PWM_MID    128u

void board_init_clock(void);
void board_init_gpio_and_pps(void);
void board_init_pwm(void);
void board_init_uart(void);
void board_init_timers_and_adc(void);
void board_enable_interrupts(void);

/* Enter the resident stock NinoTNC bootloader at the target's entry point
 * (PC 0x029400 on 256GP, PC 0x054400 on 512GP; bound by the build). Never
 * returns. */
void board_enter_stock_bootloader(void);

#endif /* HELLO_BOARD_H */
