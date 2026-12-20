/*
 * Generated C4FSK pulse-shaping and receive low-pass tables for 57600 Hz.
 * Do not edit by hand.
 *
 * Symmetric half of a 57-tap Hann-windowed sinc low-pass, Q15, sum 32768.
 * TX shaping: cutoff = symbol rate (4800 Hz mode 3, 9600 Hz mode 1).
 * RX filtering: cutoff = 1.5 * symbol rate (7200 Hz, 14400 Hz).
 */

/* Mode 3 TX shaping, cutoff 4800 Hz at 57600 Hz. */
static const int16_t c4fsk_tx_lpf_mode3[29] = {
         0,      1,      4,      6,      0,    -17,    -45,    -73,    -85,    -64,
         0,    103,    220,    309,    323,    223,      0,   -315,   -648,   -888,
      -917,   -636,      0,    963,   2147,   3380,   4461,   5200,   5464
};

/* Mode 1 TX shaping, cutoff 9600 Hz at 57600 Hz. */
static const int16_t c4fsk_tx_lpf_mode1[29] = {
         0,      0,      4,     10,      0,    -30,    -45,      0,     85,    111,
         0,   -178,   -219,      0,    323,    386,      0,   -546,   -648,      0,
       917,   1102,      0,  -1668,  -2147,      0,   4460,   9005,  10924
};

/* Mode 3 RX low-pass, cutoff 7200 Hz at 57600 Hz. */
static const int16_t c4fsk_rx_lpf_mode3[29] = {
         0,      1,      5,      8,      0,    -25,    -52,    -51,      0,     91,
       164,    145,      0,   -218,   -373,   -316,      0,    446,    748,    628,
         0,   -900,  -1549,  -1362,      0,   2390,   5151,   7354,   8198
};

/* Mode 1 RX low-pass, cutoff 14400 Hz at 57600 Hz. */
static const int16_t c4fsk_rx_lpf_mode1[29] = {
         0,     -1,      0,     12,      0,    -35,      0,     73,      0,   -128,
         0,    205,      0,   -309,      0,    446,      0,   -631,      0,    888,
         0,  -1272,      0,   1926,      0,  -3379,      0,  10397,  16384
};
