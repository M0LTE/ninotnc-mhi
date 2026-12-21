/*
 * NinoTNC N9600A4r2 board support for the dsPIC33EP256GP502 and
 * pin-compatible dsPIC33EP512GP502.
 */
#include "board.h"

/* Resident NinoTNC bootloader entry. The linker binds this symbol with
 * --defsym=_stock_bootloader=0x29400 for 256GP or 0x54400 for 512GP, where
 * the final image places the stock bootloader. -mlarge-code is required for
 * the 24-bit CALL from the application region to reach it. */
extern void stock_bootloader(void);

void board_init_clock(void)
{
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    /* The 512GP OFDM build maps both upper 32 KB data windows to the upper
     * RAM page (page 1) once, before any access to the work union that the
     * linker may place above 0x8000. Small constants stay in data and the
     * OFDM read-only tables live in program memory, read with table-read
     * helpers (m0_prog.h). No EDS pointer qualifiers are used. */
    DSRPAG = 1;
    DSWPAG = 1;
#endif
    /* Same clock recipe as stock firmware v3.44: 7.3728 MHz XT crystal,
     * PLLFBD = 70, CLKDIV = 0 -> Fosc = 132.72 MHz, Fcy = 66.36 MHz. */
    INTCON1 = 0x0000;
    INTCON2 = 0x0000;
    CLKDIV = 0x0000;
    PLLFBD = 0x0046;

    /* Wait for the PLL to lock; kick the watchdog while waiting. */
    while (!OSCCONbits.LOCK) {
        ClrWdt();
    }
}

void board_init_gpio_and_pps(void)
{
    ANSELA = 0x0003;   /* RA0 (RX audio) and RA1 (TX delay pot) analog */
    ANSELB = 0x0000;   /* PORTB is digital */
    TRISA = 0xFFFF;
    LATA = 0x0000;

    /* PORTB directions:
     *   outputs: RB0 PTT, RB7 TX QUEUE LED, RB10 OC1 PWM, RB12 PKT LED,
     *            RB13 CRC LED, RB14 DCD LED, RB6 U1TX
     *   inputs:  RB1 MODE2, RB2 MODE1, RB3 MODE0, RB4 INH2, RB5 U1RX,
     *            RB8/RB9 ID net, RB11 TEST TX, RB15 MODE3 */
    TRISB = 0x8B3Eu;
    LATB = 0x0000;

    /* Pull-downs for the four mode switches and TEST TX. Switch ON pulls
     * the pin to +3.3 V. Matches stock 28-pin firmware CNPDB = 0x880E. */
    CNPUA = 0x0000;
    CNPUB = 0x0000;
    CNPDA = 0x0000;
    CNPDB = 0x880Eu;

    /* Peripheral pin select:
     *   RP38 (RB6, pin 15) = U1TX   -> function 1 in RPOR2
     *   RP37 (RB5, pin 14) = U1RX   -> RPINR18.U1RXR = 37
     *   RP42 (RB10, pin 21) = OC1   -> function 16 in RPOR4 */
    RPOR2bits.RP38R = 1u;
    RPINR18bits.U1RXR = 37u;
    RPOR4bits.RP42R = BOARD_OC1_PPS_VALUE;

    /* Keep the PTT switch off until a frame is transmitted. */
    PIN_PTT_LAT = 0;
    PIN_TXQ_LAT = 0;
    PIN_PKT_LAT = 0;
    PIN_CRC_LAT = 0;
    PIN_DCD_LAT = 0;
}

void board_init_pwm(void)
{
    /* OC1 self-timed edge-aligned PWM from Fcy:
     *   OCTSEL = 111 (Fcy), SYNCSEL = 11111 (this OC module),
     *   OC1RS = period (255 -> 259.2 kHz), OC1R = high time (duty).
     * Idle at 50% so the Bessel filter sits at mid-rail; audio samples
     * move OC1R around BOARD_PWM_MID. */
    OC1CON1 = 0x0000;
    OC1CON2 = 0x0000;
    OC1CON1bits.OCTSEL = 7u;
    OC1CON2bits.SYNCSEL = 0x1Fu;
    OC1R = BOARD_PWM_MID;
    OC1RS = BOARD_PWM_PERIOD;
    OC1CON1bits.OCM = 6u;  /* edge-aligned PWM mode */
}

void board_init_uart(void)
{
    /* UART1, 57600 8N1, high baud rate mode (BRGH = 1). */
    U1MODE = 0x0000;
    U1STA = 0x0000;
    U1BRG = BOARD_UART_BRG;
    U1MODE = 0x8008;       /* UARTEN + BRGH, 8N1, no flow control */
    U1STA = 0x0400;        /* UTXEN; URXISEL = 00 (interrupt per char) */

    IFS0bits.U1RXIF = 0;
    IFS0bits.U1TXIF = 0;
    IEC0bits.U1RXIE = 0;   /* enabled by app_init after rings are set up */
    IEC0bits.U1TXIE = 0;
}

void board_init_timers_and_adc(void)
{
    /* Timer2 is unused. */

    /* Timer3: 57.6 kHz audio/symbol tick. Also the ADC conversion trigger. */
    T3CON = 0x0000;
    TMR3 = 0x0000;
    PR3 = BOARD_T3_PERIOD;
    IFS0bits.T3IF = 0;
    IEC0bits.T3IE = 0;     /* enabled by app_init */

    /* ADC1: 12-bit, unsigned integer, AN0 (RA0, pin 2) single-ended,
     * auto-sample, Timer3 compare starts each conversion. */
    AD1CON1 = 0x0000;
    AD1CON2 = 0x0000;
    AD1CON3 = 0x0000;
    AD1CON4 = 0x0000;
    AD1CHS0 = 0x0000;      /* CH0SA = AN0, CH0NA = VREFL */
    AD1CHS123 = 0x0000;
    AD1CSSH = 0x0000;
    AD1CSSL = 0x0000;

    AD1CON1bits.AD12B = 1; /* 12-bit conversion */
    AD1CON1bits.FORM = 0;  /* unsigned integer */
    AD1CON1bits.SSRC = 2;  /* Timer3 compare triggers conversion */
    AD1CON1bits.ASAM = 1;  /* auto-sample after each conversion */
    AD1CON2bits.VCFG = 0;  /* AVDD / AVSS references */
    AD1CON2bits.SMPI = 0;  /* interrupt after every sample */
    AD1CON3bits.ADRC = 0;  /* Tad from system clock */
    AD1CON3bits.ADCS = 15; /* Tad = 16 * Tcy = 241 ns */
    AD1CON3bits.SAMC = 15;
    AD1CHS0bits.CH0SA = 0; /* AN0 */
    AD1CHS0bits.CH0NA = 0; /* VREFL */

    IFS0bits.AD1IF = 0;
    IEC0bits.AD1IE = 0;    /* enabled by app_init */
    AD1CON1bits.ADON = 1;

    /* Start Timer3; ADC conversions begin on its first period match. */
    T3CON = 0x8000;        /* TON = 1, prescaler 1:1, internal Fcy */
}

void board_enable_interrupts(void)
{
    INTCON2bits.GIE = 1;
}

void board_enter_stock_bootloader(void)
{
    /* From this point the resident bootloader owns the UART and the chip.
     * Silence the application's peripherals, drop PTT, and jump to the
     * stock bootloader entry exactly as the stock application does
     * (W0 = 0x2000, call to the bound _stock_bootloader symbol). */
    INTCON2bits.GIE = 0;
    T3CON = 0x0000;
    IEC0bits.T3IE = 0;
    IEC0bits.AD1IE = 0;
    IEC0bits.U1RXIE = 0;
    IEC0bits.U1TXIE = 0;
    PIN_PTT_LAT = 0;
    PIN_TXQ_LAT = 0;
    PIN_PKT_LAT = 0;
    PIN_CRC_LAT = 0;
    PIN_DCD_LAT = 0;
    OC1R = BOARD_PWM_MID;
    ClrWdt();

    __asm__ volatile ("mov #0x2000, w0");
    stock_bootloader();

    /* The bootloader's 'R' command resets the chip; reaching here would
     * mean the call returned unexpectedly. Reset to be safe. */
    for (;;) {
        __asm__ volatile ("reset");
    }
}
