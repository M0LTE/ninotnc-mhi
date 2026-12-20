/*
 * Portable fixed-point C4FSK transmit modulator for NinoTNC modes 3 and 1
 * at 57600 Hz. See c4fsk_tx.h for waveform parameters.
 */
#include "c4fsk_tx.h"

#include "c4fsk_tables.inc"

/* Level index 0=-outer, 1=-inner, 2=+inner, 3=+outer. */
static const int16_t c4fsk_level_amp[4] = {
    (int16_t)-24576, (int16_t)-8192, (int16_t)8192, (int16_t)24576
};

/* Dibit value (left bit << 1 | right bit) to level index, from pdn's
 * C4fskModem.DibitToLevel. */
static const uint8_t c4fsk_dibit_to_level[4] = { 2u, 3u, 1u, 0u };

uint8_t c4fsk_tx_sps(uint8_t mode)
{
    if (mode == C4FSK_TX_MODE3) {
        return 12u;
    }
    if (mode == C4FSK_TX_MODE1) {
        return 6u;
    }
    return 0u;
}

uint32_t c4fsk_tx_preamble_bytes(uint8_t mode, uint32_t txdelay_ms)
{
    uint32_t symbol_rate;
    uint32_t bit_rate;
    uint32_t minimum;
    uint32_t wanted;

    if (mode == C4FSK_TX_MODE3) {
        symbol_rate = 4800ul;
        bit_rate = 9600ul;
    } else if (mode == C4FSK_TX_MODE1) {
        symbol_rate = 9600ul;
        bit_rate = 19200ul;
    } else {
        return 0ul;
    }
    minimum = symbol_rate / 50ul / 4ul;
    wanted = txdelay_ms * bit_rate / 1000ul / 8ul;
    return (wanted > minimum) ? wanted : minimum;
}

uint32_t c4fsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    uint32_t bytes = c4fsk_tx_preamble_bytes(mode, txdelay_ms);
    return bytes * 8ul;
}

uint32_t c4fsk_tx_pack_stream(uint8_t *out, uint16_t cap, uint8_t mode,
                              uint32_t txdelay_ms, const uint8_t *wire,
                              uint16_t wire_len)
{
    uint32_t pre;
    uint32_t total;
    uint32_t i;

    if (out == 0) {
        return 0ul;
    }
    if (wire == 0 && wire_len != 0u) {
        return 0ul;
    }
    pre = c4fsk_tx_preamble_bytes(mode, txdelay_ms);
    if (pre == 0ul) {
        return 0ul;
    }
    total = pre + 4ul + (uint32_t)wire_len;
    if (total > (uint32_t)cap) {
        return 0ul;
    }
    for (i = 0ul; i < pre; i++) {
        out[i] = 0x77u;
    }
    out[pre] = C4FSK_TX_SYNC0;
    out[pre + 1ul] = C4FSK_TX_SYNC1;
    out[pre + 2ul] = C4FSK_TX_SYNC2;
    out[pre + 3ul] = C4FSK_TX_SYNC3;
    for (i = 0ul; i < (uint32_t)wire_len; i++) {
        out[pre + 4ul + i] = wire[i];
    }
    return total;
}

int c4fsk_tx_init(c4fsk_tx_t *tx, uint8_t mode, const uint8_t *stream,
                  uint16_t stream_bytes)
{
    uint8_t sps = c4fsk_tx_sps(mode);
    uint32_t total_symbols;
    uint32_t total_samples;

    if (tx == 0 || stream == 0) {
        return C4FSK_TX_ERR_ARG;
    }
    if (sps == 0u) {
        return C4FSK_TX_ERR_MODE;
    }
    if (stream_bytes == 0u || stream_bytes > C4FSK_TX_MAX_STREAM) {
        return C4FSK_TX_ERR_RANGE;
    }
    total_symbols = (uint32_t)stream_bytes * 4ul;
    total_samples = total_symbols * (uint32_t)sps +
                    (uint32_t)C4FSK_TX_FIR_TAPS;
    tx->stream = stream;
    tx->stream_bytes = stream_bytes;
    tx->total_symbols = (uint16_t)total_symbols;
    tx->total_samples = total_samples;
    tx->samples_left = (uint16_t)total_samples;
    tx->audio_left = (uint16_t)(total_symbols * (uint32_t)sps);
    tx->byte_index = 0u;
    tx->mode = mode;
    tx->samples_per_symbol = sps;
    tx->fir_head = 0u;
    tx->sps_left = 0u;
    tx->symbol_pos = 0u;
    tx->pad[0] = 0u;
    tx->pad[1] = 0u;
    tx->pad[2] = 0u;
    tx->current_input = 0;
    {
        uint16_t i;
        for (i = 0u; i < (uint16_t)(2u * C4FSK_TX_FIR_TAPS); i++) {
            tx->fir_buf[i] = 0;
        }
    }
    return C4FSK_TX_OK;
}

int c4fsk_tx_next(c4fsk_tx_t *tx, int16_t *sample)
{
    const int16_t *coeff;
    const int16_t *left;
    const int16_t *right;
    int16_t input;
    uint8_t head;
    int32_t acc;
    int32_t out;
    uint16_t i;

    if (tx == 0 || sample == 0) {
        return -1;
    }
    if (tx->samples_left == 0u) {
        return 0;
    }
    if (tx->audio_left != 0u) {
        tx->audio_left--;
        if (tx->sps_left == 0u) {
            uint8_t stream_byte = tx->stream[tx->byte_index];
            uint8_t dibit = (uint8_t)((stream_byte >>
                                       (6u - 2u * tx->symbol_pos)) & 3u);
            tx->current_input =
                c4fsk_level_amp[c4fsk_dibit_to_level[dibit]];
            tx->sps_left = tx->samples_per_symbol;
            tx->symbol_pos++;
            if (tx->symbol_pos >= 4u) {
                tx->symbol_pos = 0u;
                tx->byte_index++;
            }
        }
        tx->sps_left--;
        input = tx->current_input;
    } else {
        input = 0;
    }

    coeff = (tx->mode == C4FSK_TX_MODE3) ? c4fsk_tx_lpf_mode3
                                         : c4fsk_tx_lpf_mode1;
    head = tx->fir_head;
    tx->fir_buf[head] = input;
    tx->fir_buf[head + C4FSK_TX_FIR_TAPS] = input;
    head++;
    if (head >= C4FSK_TX_FIR_TAPS) {
        head = 0u;
    }
    tx->fir_head = head;

    /* Symmetric 57-tap FIR with 16x16 products into a 32-bit accumulator.
     * Keep this short: it runs in the 57.6 kHz Timer3 ISR. */
    left = &tx->fir_buf[head];
    right = &tx->fir_buf[head + C4FSK_TX_FIR_TAPS - 1u];
    acc = 0;
    for (i = 0u; i < (uint16_t)(C4FSK_TX_FIR_HALF - 1u); i++) {
        int16_t c = coeff[i];
        acc += (int32_t)left[i] * (int32_t)c;
        acc += (int32_t)right[-(int16_t)i] * (int32_t)c;
    }
    acc += (int32_t)left[C4FSK_TX_FIR_HALF - 1u] *
           (int32_t)coeff[C4FSK_TX_FIR_HALF - 1u];
    out = (acc + 16384l) >> 15;
    if (out > 32767l) {
        out = 32767l;
    } else if (out < -32768l) {
        out = -32768l;
    }
    *sample = (int16_t)out;
    tx->samples_left--;
    return 1;
}
