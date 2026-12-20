/*
 * Application layer: native host interface, 1200 baud AFSK AX.25 transmit
 * and receive engines, queue and event handling, LEDs and bootloader entry.
 */
#ifndef HELLO_APP_H
#define HELLO_APP_H

#include <stdint.h>

/* Initialise rings, modem state and interrupts. Call after board_init_*(). */
void app_init(void);

/* Drive the main loop. Non-blocking; call continuously. */
void app_service(void);

#endif /* HELLO_APP_H */
