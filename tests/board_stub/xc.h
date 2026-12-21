/* Minimal register storage for the mule main-loop test. No peripheral
 * behaviour or interrupt scheduling is simulated here. */
#ifndef TEST_XC_H
#define TEST_XC_H
#include <stdint.h>

static struct { unsigned GIE; } INTCON2bits;
static struct { unsigned U1TXIE, U1RXIE, T3IE, AD1IE; } IEC0bits;
static struct { unsigned U1TXIF, U1RXIF, T3IF, AD1IF; } IFS0bits;
static struct { unsigned UTXBF, TRMT, URXDA, OERR; } U1STAbits;
static struct { unsigned LATB0, LATB7, LATB12, LATB13, LATB14; } LATBbits;
static struct { unsigned RB1, RB2, RB3, RB15; } PORTBbits;
static uint16_t U1TXREG, U1RXREG, ADC1BUF0, OC1R;

#endif
