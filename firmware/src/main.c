/*
 * NinoTNC N9600A4r2 custom firmware: 1200 baud AFSK AX.25 protocol mule
 * behind the native binary host interface (packet-net/modem-host
docs/wire-format.md),
 * compatible with the stock NinoTNC 256GP or 512GP bootloader.
 */
#include <xc.h>
#include <stdint.h>
#include <libpic30.h>

#include "board.h"
#include "app.h"

int main(void)
{
    board_init_clock();
    board_init_gpio_and_pps();
    board_init_pwm();
    board_init_uart();
    board_init_timers_and_adc();
    app_init();
    board_enable_interrupts();

    for (;;) {
        app_service();
    }
}
