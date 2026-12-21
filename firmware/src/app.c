/*
 * Application layer for the NinoTNC N9600A4r2 native-host firmware.
 *
 * Single-mode images wrap the AFSK mule or NinoTNC mode 5/9 PSK modem in
 * the native binary Packet.ModemHost wire protocol
 * (packet-net/modem-host docs/wire-format.md) instead of KISS. KISS only remains as an
 * idle-state maintenance escape for the stock bootloader so stock
 * flashtnc.py can still reflash the board.
 */
#include <xc.h>
#include <stdint.h>
#include <string.h>
#include <libpic30.h>

#include "board.h"
#include "app.h"
#include "host/wire.h"
#include "modem/ax25.h"
#include "modem/hdlc.h"
#include "modem/afsk.h"

#ifndef APP_MODE
#define APP_MODE 6
#endif

#define APP_MODEM_NAME "N9600A native modem"
#define APP_MAX_DATAGRAM 512u
#define DEFAULT_TXTAIL_MS 20u
#ifndef APP_HW_MCU
#if defined(APP_CHIP_512) && APP_CHIP_512
#define APP_HW_MCU "dsPIC33EP512GP502"
#else
#define APP_HW_MCU "dsPIC33EP256GP502"
#endif
#endif

#if APP_MODE == 6
/* Plain-profile mule: 1200 baud Bell 202 AFSK AX.25. */
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "1200 AFSK AX.25 (native mule)"
#define APP_MODULATION "AFSK Bell 202"
#define APP_FRAMING "AX.25 HDLC"
#define APP_FORMAT_ID 6u
#define APP_RATE_BPS 1200ul
#define APP_BIT_RATE 1200ul
#define APP_SYMBOL_RATE 1200ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 0ul
#define DEFAULT_KEYUP_MS 300u
#define TX_PREAMBLE_FLAGS 16u
#define TX_TAIL_FLAGS 2u
#elif APP_MODE == 5
/* NinoTNC mode 5: 3600 bit/s QPSK, 1800 baud, 1650 Hz, IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/qpsk_tx.h"
#include "modem/qpsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "3600 QPSK IL2P+CRC (NinoTNC mode 5)"
#define APP_MODULATION "QPSK 1800 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 5u
#define APP_RATE_BPS 3600ul
#define APP_BIT_RATE 3600ul
#define APP_SYMBOL_RATE 1800ul
#define APP_CARRIER_HZ 1650ul
#define APP_OCC_BW_HZ 3000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 9
/* NinoTNC mode 9: 600 bit/s QPSK, 300 baud, 1500 Hz, IL2P+CRC, 500 Hz chunk. */
#include "modem/il2p.h"
#include "modem/qpsk_tx.h"
#include "modem/qpsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "600 QPSK IL2P+CRC (NinoTNC mode 9)"
#define APP_MODULATION "QPSK 300 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 9u
#define APP_RATE_BPS 600ul
#define APP_BIT_RATE 600ul
#define APP_SYMBOL_RATE 300ul
#define APP_CARRIER_HZ 1500ul
#define APP_OCC_BW_HZ 500ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 8
/* NinoTNC mode 8: 300 bit/s BPSK, 300 baud, 1500 Hz, IL2P+CRC, 500 Hz chunk. */
#include "modem/il2p.h"
#include "modem/bpsk_tx.h"
#include "modem/qpsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "300 BPSK IL2P+CRC (NinoTNC mode 8)"
#define APP_MODULATION "BPSK 300 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 8u
#define APP_RATE_BPS 300ul
#define APP_BIT_RATE 300ul
#define APP_SYMBOL_RATE 300ul
#define APP_CARRIER_HZ 1500ul
#define APP_OCC_BW_HZ 500ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 10
/* NinoTNC mode 10: 1200 bit/s BPSK, 1200 baud, 1500 Hz, IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/bpsk_tx.h"
#include "modem/qpsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "1200 BPSK IL2P+CRC (NinoTNC mode 10)"
#define APP_MODULATION "BPSK 1200 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 10u
#define APP_RATE_BPS 1200ul
#define APP_BIT_RATE 1200ul
#define APP_SYMBOL_RATE 1200ul
#define APP_CARRIER_HZ 1500ul
#define APP_OCC_BW_HZ 2400ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 11
/* NinoTNC mode 11: 2400 bit/s QPSK, 1200 baud, 1500 Hz, IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/qpsk_tx.h"
#include "modem/qpsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "2400 QPSK IL2P+CRC (NinoTNC mode 11)"
#define APP_MODULATION "QPSK 1200 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 11u
#define APP_RATE_BPS 2400ul
#define APP_BIT_RATE 2400ul
#define APP_SYMBOL_RATE 1200ul
#define APP_CARRIER_HZ 1500ul
#define APP_OCC_BW_HZ 2400ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 3
/* NinoTNC mode 3: 9600 bit/s C4FSK, 4800 Bd, IL2P+CRC, 10 kHz OBW. */
#include "modem/il2p.h"
#include "modem/c4fsk_tx.h"
#include "modem/c4fsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "9600 C4FSK IL2P+CRC (NinoTNC mode 3)"
#define APP_MODULATION "C4FSK 4800 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 3u
#define APP_RATE_BPS 9600ul
#define APP_BIT_RATE 9600ul
#define APP_SYMBOL_RATE 4800ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 10000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 1
/* NinoTNC mode 1: 19200 bit/s C4FSK, 9600 Bd, IL2P+CRC, 20 kHz OBW. */
#include "modem/il2p.h"
#include "modem/c4fsk_tx.h"
#include "modem/c4fsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "19200 C4FSK IL2P+CRC (NinoTNC mode 1)"
#define APP_MODULATION "C4FSK 9600 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 1u
#define APP_RATE_BPS 19200ul
#define APP_BIT_RATE 19200ul
#define APP_SYMBOL_RATE 9600ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 20000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 0
/* NinoTNC mode 0: 9600 GFSK AX.25. */
#include "modem/gfsk_tx.h"
#include "modem/gfsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "9600 GFSK AX.25 (NinoTNC mode 0)"
#define APP_MODULATION "GFSK 9600 Bd"
#define APP_FRAMING "AX.25 HDLC"
#define APP_FORMAT_ID 0u
#define APP_RATE_BPS 9600ul
#define APP_BIT_RATE 9600ul
#define APP_SYMBOL_RATE 9600ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 20000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 2
/* NinoTNC mode 2: 9600 GFSK IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/gfsk_tx.h"
#include "modem/gfsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "9600 GFSK IL2P+CRC (NinoTNC mode 2)"
#define APP_MODULATION "GFSK 9600 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 2u
#define APP_RATE_BPS 9600ul
#define APP_BIT_RATE 9600ul
#define APP_SYMBOL_RATE 9600ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 20000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 4
/* NinoTNC mode 4: 4800 GFSK IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/gfsk_tx.h"
#include "modem/gfsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "4800 GFSK IL2P+CRC (NinoTNC mode 4)"
#define APP_MODULATION "GFSK 4800 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 4u
#define APP_RATE_BPS 4800ul
#define APP_BIT_RATE 4800ul
#define APP_SYMBOL_RATE 4800ul
#define APP_CARRIER_HZ 0ul
#define APP_OCC_BW_HZ 10000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 7
/* NinoTNC mode 7: 1200 AFSK IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/afsk_tx.h"
#include "modem/afsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "1200 AFSK IL2P+CRC (NinoTNC mode 7)"
#define APP_MODULATION "AFSK Bell 202"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 7u
#define APP_RATE_BPS 1200ul
#define APP_BIT_RATE 1200ul
#define APP_SYMBOL_RATE 1200ul
#define APP_CARRIER_HZ 1700ul
#define APP_OCC_BW_HZ 3000ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 12
/* NinoTNC mode 12: 300 AFSK AX.25. */
#include "modem/afsk_tx.h"
#include "modem/afsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "300 AFSK AX.25 (NinoTNC mode 12)"
#define APP_MODULATION "AFSK 300 Bd"
#define APP_FRAMING "AX.25 HDLC"
#define APP_FORMAT_ID 12u
#define APP_RATE_BPS 300ul
#define APP_BIT_RATE 300ul
#define APP_SYMBOL_RATE 300ul
#define APP_CARRIER_HZ 1700ul
#define APP_OCC_BW_HZ 500ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 14
/* NinoTNC mode 14: 300 AFSK IL2P+CRC. */
#include "modem/il2p.h"
#include "modem/afsk_tx.h"
#include "modem/afsk_rx.h"
#define APP_VERSION "0.4.0"
#define APP_MODE_NAME "300 AFSK IL2P+CRC (NinoTNC mode 14)"
#define APP_MODULATION "AFSK 300 Bd"
#define APP_FRAMING "IL2P+CRC"
#define APP_FORMAT_ID 14u
#define APP_RATE_BPS 300ul
#define APP_BIT_RATE 300ul
#define APP_SYMBOL_RATE 300ul
#define APP_CARRIER_HZ 1700ul
#define APP_OCC_BW_HZ 500ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 50u
#elif APP_MODE == 192
/* M0LTE.OfdmFm-compatible bounded formats 192-198 with adaptive selection. */
#include "modem/ofdm.h"
#include "modem/m0_ofdm.h"
#include "modem/m0_adapt.h"
#if M0_OFDM_ENABLE_Z32
#define APP_VERSION "0.7.2"
#else
#define APP_VERSION "0.6.1"
#endif
#define APP_MODE_NAME "OFDM-FM adaptive 192-198 (56 BPSK/QPSK)"
#define APP_MODULATION "OFDM-FM 56 BPSK/QPSK"
#define APP_FRAMING "M0LTE.OfdmFm formats 192-198"
#define APP_FORMAT_ID 192u
#define APP_NINO_MODE_NUMBER 0u
#define APP_RATE_BPS 1273ul
#define APP_BIT_RATE 1273ul
#define APP_SYMBOL_RATE 23ul
#define APP_CARRIER_HZ 1500ul
#define APP_OCC_BW_HZ 1500ul
#define DEFAULT_KEYUP_MS 0u
#define DEFAULT_PREAMBLE_MS 0u
#else
#error "APP_MODE must be 6 (mule), 0/2/4 (GFSK), 7/12/14 (AFSK), 1/3 (C4FSK), 5/8/9/10/11 (PSK) or 192 (OFDM)"
#endif

#define APP_IS_MULE (APP_MODE == 6)
#define APP_IS_QPSK ((APP_MODE == 5) || (APP_MODE == 9) || (APP_MODE == 11))
#define APP_IS_BPSK ((APP_MODE == 8) || (APP_MODE == 10))
#define APP_IS_PSK (APP_IS_QPSK || APP_IS_BPSK)
#define APP_IS_C4FSK ((APP_MODE == 1) || (APP_MODE == 3))
#define APP_IS_GFSK ((APP_MODE == 0) || (APP_MODE == 2) || (APP_MODE == 4))
#define APP_IS_AFSK_NEW ((APP_MODE == 7) || (APP_MODE == 12) || (APP_MODE == 14))
#define APP_IS_GFSK_IL2P ((APP_MODE == 2) || (APP_MODE == 4))
#define APP_IS_AFSK_NEW_IL2P ((APP_MODE == 7) || (APP_MODE == 14))
#define APP_IS_NEW (APP_IS_GFSK || APP_IS_AFSK_NEW)
#define APP_IS_IL2P (APP_IS_PSK || APP_IS_C4FSK || APP_IS_GFSK_IL2P || APP_IS_AFSK_NEW_IL2P)
#define APP_HAS_PREAMBLE (APP_IS_PSK || APP_IS_C4FSK || APP_IS_NEW)

#if APP_MODE == 192
#undef APP_MAX_DATAGRAM
#define APP_MAX_DATAGRAM M0_OFDM_MAX_DATAGRAM
#endif
#ifndef APP_NINO_MODE_NUMBER
#define APP_NINO_MODE_NUMBER APP_FORMAT_ID
#endif

/* PWM audio output scaling. All modes share the same peak deviation of
 * 125 counts around BOARD_PWM_MID (128), leaving two counts to each rail
 * of the 8-bit PWM (0..255). Each gain is in counts per full-scale sample
 * in Q15 form:
 * - mule: sine table full scale +/-127 -> 125 counts (32252/32768);
 * - modes 5/8/9/10/11: PSK TX worst-case 0.8 int16 envelope (26214) -> 125 counts;
 * - modes 1/3: C4FSK TX shaper peak (about 32073 counts) -> 125 counts;
 * - OFDM: format 192 reference drive (RMS -6.8 dBFS, 0.95 FS peak limit)
 *   mapped so the peak limit is 125 counts and larger peaks clip there,
 *   matching the reference renderer.
 * - mode 7: full-scale Q15 sine (32767) -> 125 counts (125/32768);
 * - modes 2/4/12/14: shaped output peaks near 0.8 int16 full scale
 *   (about 26000 counts) -> 125 counts with gain 156. */
#define PWM_PEAK_DEVIATION 125
#define PWM_MULE_GAIN 32252l
#define PWM_QPSK_GAIN 156l
#define PWM_C4FSK_GAIN 128l
#define PWM_OFDM_GAIN 2904l
#define PWM_AFSK1200_GAIN 125l
#define PWM_AFSK300_GAIN 156l
#define PWM_GFSK_GAIN 156l

/* Host/UART rings. */
#define URX_RING_SIZE 1024u
#define UTX_RING_SIZE 2048u

/* Native host buffers and queue limits. */
#define EVT_RING_SIZE 4096u
#define OUTCOME_RESERVE_BYTES 66u
#define REQUEST_HEADROOM_BYTES 600u
#define MAX_ADDRESSES 8u
#define MAX_QUEUE 4u
#define ACK_TIMEOUT_MS 400u
#define LEASE_TIMEOUT_MS 5000u
#define OWN_TAIL_MS 100u
#define MIN_HOST_MAX_FRAME 600u
#define ADDR_IDX_EVERYONE 0xFFu

/* RX slots and timing. */
#define RX_SLOTS 4u
#define DCD_THRESHOLD 1200
#define PKT_LED_MS 80u
#define CRC_LED_MS 120u
#define BOOT_BLINK_MS 250u
#define MS_TICK_DIV 58u

/* ------------------------------------------------------------------ */
/* Driver state                                                        */
/* ------------------------------------------------------------------ */

/* UART receive ring: U1RX ISR producer, main loop consumer. */
static volatile uint8_t g_urx[URX_RING_SIZE];
static volatile uint16_t g_urx_head;
static volatile uint16_t g_urx_tail;

/* UART transmit ring: main loop producer, U1TX ISR consumer. */
static volatile uint8_t g_utx[UTX_RING_SIZE];
static volatile uint16_t g_utx_head;
static volatile uint16_t g_utx_tail;

/* Modem clock: 57.6 kHz sample ticks and a millisecond-ish tick. */
static volatile uint64_t g_clock_ticks;
static volatile uint16_t g_ms_ticks;
static volatile uint32_t g_uptime_ms;
static uint16_t g_ms_div;

static uint64_t read_clock_ticks(void)
{
    uint64_t v;
    INTCON2bits.GIE = 0;
    v = g_clock_ticks;
    INTCON2bits.GIE = 1;
    return v;
}

static uint8_t time_after16(uint16_t now, uint16_t deadline)
{
    return (uint8_t)((int16_t)(now - deadline) >= 0);
}

/* TX radio state. */
enum {
    TX_IDLE = 0,
    TX_DELAY = 1,
    TX_BITS = 2,
    TX_TAIL = 3
};

static volatile uint8_t g_tx_state;
static uint8_t g_tx_bits[HDLC_TX_BITS_CAP_BYTES];
static uint16_t g_tx_nbits;
static uint16_t g_tx_bit_idx;
static uint8_t g_tx_bit_phase;
static uint8_t g_tx_tone;
static volatile uint32_t g_tx_count;
static uint32_t g_tx_tail_samples;
static volatile uint64_t g_tx_audio_start_tick;
static volatile uint64_t g_tx_audio_end_tick;
static volatile uint8_t g_tx_abort;
#if APP_IS_MULE
static afsk_mod_t g_tx_mod;
#elif APP_MODE == 192
typedef union {
    struct {
        m0_tx_t tx;
        int16_t slots[2][M0_OFDM_SYMBOL_SAMPLES];
    } tx;
    m0_rx_t rx;
} ofdm_work_t;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
/* Allocation-only attribute: the upper 32 KB data window is mapped to the
 * 512GP's upper RAM at fixed page 1 (see board_init_clock), so access stays
 * ordinary direct 16-bit addressing while the linker may place the 21956-byte
 * union across the 32 KB data boundary. */
static ofdm_work_t g_ofdm_work __attribute__((eds));
#else
static ofdm_work_t g_ofdm_work;
#endif
static volatile uint16_t g_ofdm_tx_total_symbols;
static volatile uint16_t g_ofdm_tx_cur_symbol;
static uint16_t g_ofdm_tx_next_symbol;
static volatile uint8_t g_ofdm_tx_slot_ready[2];
static volatile uint8_t g_ofdm_tx_slot_symbol[2];
static volatile uint8_t g_ofdm_tx_cur_slot;
static volatile uint8_t g_ofdm_tx_next_slot;
static volatile uint16_t g_ofdm_tx_sample_pos;
static volatile uint8_t g_ofdm_tx_phase;
static volatile uint8_t g_ofdm_tx_active;
static volatile uint32_t g_ofdm_tx_underruns;
static uint8_t g_ofdm_rx_ready;
static m0_adapt_t g_ofdm_adapt;
typedef struct {
    uint8_t pending;
    uint8_t dest;
    uint8_t recommended;
    uint8_t failed;
    uint8_t wanted;
    uint8_t query;
} ofdm_report_req_t;
static ofdm_report_req_t g_ofdm_reports[2];
typedef struct {
    uint8_t pending;
    uint8_t dest;
    uint32_t from_key;
} ofdm_announce_req_t;
static ofdm_announce_req_t g_ofdm_announce[2];
typedef struct {
    uint8_t pending;
    uint8_t clash;
    uint8_t clash_number;
    uint32_t clash_id;
} ofdm_ident_req_t;
static ofdm_ident_req_t g_ofdm_ident;
#define OFDM_OWN_KEYS_MAX 8u
static uint32_t g_ofdm_own_keys[OFDM_OWN_KEYS_MAX];
static uint8_t g_ofdm_own_key_count;
static volatile uint8_t g_ofdm_pot_inflight;
static volatile uint8_t g_ofdm_pot_new;
static volatile uint16_t g_ofdm_pot_raw;
static uint32_t g_ofdm_pot_sum;
static uint8_t g_ofdm_pot_samples;
static uint32_t g_ofdm_pot_next_ms;
static uint8_t g_ofdm_pot_band;
static uint8_t g_ofdm_pot_valid;
static uint8_t g_ofdm_pot_cap = 198u;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
static const uint8_t g_ofdm_transmit_item[6] = {
    M0_OFDM_TRANSMIT_LIMITS_0, M0_OFDM_TRANSMIT_LIMITS_1,
    M0_OFDM_TRANSMIT_LIMITS_2, M0_OFDM_TRANSMIT_LIMITS_3,
    M0_OFDM_TRANSMIT_DEVIATION, M0_OFDM_TRANSMIT_ANCHOR
};
#endif
#else
#if APP_IS_QPSK
static qpsk_tx_t g_qpsk_tx;
#elif APP_IS_BPSK
static bpsk_tx_t g_bpsk_tx;
#elif APP_IS_C4FSK
static c4fsk_tx_t g_c4fsk_tx;
#elif APP_IS_GFSK
static gfsk_tx_t g_gfsk_tx;
#elif APP_IS_AFSK_NEW
static afsk_tx_t g_afsk_tx;
#endif
#if APP_IS_IL2P
static uint8_t g_psk_wire[IL2P_MAX_WIRE_BYTES];
#endif
#endif

/* RX state shared by the AFSK and PSK paths. The profile protocol wrapper
 * adds 2 bytes; the mule also carries a 2-byte FCS. */
#define RX_FRAME_BUF_BYTES (AX25_MAX_FRAME + 2u)
#if APP_MODE != 192
static uint8_t g_rx_buf[RX_SLOTS][RX_FRAME_BUF_BYTES];
#endif
static volatile uint8_t g_rx_full[RX_SLOTS];
static volatile uint16_t g_rx_len[RX_SLOTS];
#if APP_IS_MULE
static uint8_t g_rx_scratch[RX_FRAME_BUF_BYTES];
static uint8_t g_rx_active;
static afsk_demod_t g_demod;
static hdlc_rx_t g_hdlc;
static volatile uint16_t g_demod_energy;
#else
#define PSK_ADC_RING_SIZE 1024u
static volatile int16_t g_psk_adc_ring[PSK_ADC_RING_SIZE];
static volatile uint16_t g_psk_adc_head;
static volatile uint16_t g_psk_adc_tail;
static volatile uint16_t g_psk_adc_drops;
#if APP_MODE == 192
static uint8_t g_ofdm_adc_phase;
static int16_t g_ofdm_adc_hist[5];
static uint8_t g_ofdm_adc_hist_pos;
static int32_t g_ofdm_adc_sum;
static volatile uint16_t g_ofdm_rx_energy;
#elif APP_IS_PSK
static qpsk_rx_t g_qpsk_rx;
static uint32_t g_psk_last_failures;
#elif APP_IS_C4FSK
static c4fsk_rx_t g_c4fsk_rx;
static uint32_t g_psk_last_failures;
#elif APP_IS_AFSK_NEW
static afsk_rx_t g_afsk_rx;
static uint32_t g_psk_last_failures;
#elif APP_IS_GFSK
static gfsk_rx_t g_gfsk_rx;
static uint32_t g_psk_last_failures;
#endif
#endif

/* LEDs and time. */
static uint16_t g_pkt_led_until;
static uint16_t g_crc_led_until;
#if APP_MODE == 192
static uint16_t g_pkt_led_second_at;
static uint16_t g_pkt_led_second_until;
static uint16_t g_crc_led_second_at;
static uint16_t g_crc_led_second_until;
#endif
static uint16_t g_own_tail_until;
static uint8_t g_busy_state;
static uint16_t g_last_occ_ms;
static uint16_t g_occ_sec_ms;
static uint16_t g_occ_sec_own_ms;
static uint16_t g_occ_sec_rx_ms;
static uint16_t g_occ_sec_own_bucket[60];
static uint16_t g_occ_sec_rx_bucket[60];
static uint8_t g_occ_sec_idx;
static uint32_t g_occ_min_own_ms[10];
static uint32_t g_occ_min_rx_ms[10];
static uint8_t g_occ_min_idx;
static uint32_t g_occ_cur_min_own_ms;
static uint32_t g_occ_cur_min_rx_ms;
static uint8_t g_occ_sec_in_minute;
static uint16_t g_occ_report_at_ms;

/* Host session/transport state. */
static uint8_t g_session_active;
static uint8_t g_closing;
static uint8_t g_close_queued;
static uint8_t g_modem_waiting_ack;
static uint8_t g_modem_out_type;
static uint8_t g_modem_out_buf[WIRE_MAX_ENCODED];
static uint16_t g_modem_out_len;
static uint16_t g_modem_wait_seq;
static uint16_t g_modem_seq_next;
static uint16_t g_modem_retry_at_ms;
static uint16_t g_host_seq_expected;
static uint16_t g_host_seq_last_acked;
static uint16_t g_last_host_ms;
static uint32_t g_protocol_features;

/* Wire RX framing state. */
static uint8_t g_cobs_rx[WIRE_MAX_ENCODED];
static uint16_t g_cobs_len;
static uint8_t g_cobs_overflow;
static uint8_t g_rx_in_frame;
static uint8_t g_legacy_idx;
static uint8_t g_wire_decoded[WIRE_MAX_DECODED];
static uint8_t g_event_payload[600];

/* Native event ring: [type u8][len u16][payload]. */
static uint8_t g_evt_ring[EVT_RING_SIZE];
static uint16_t g_evt_head;
static uint16_t g_evt_tail;
static uint16_t g_outcome_reserve;

/* Radio timing configuration (persists across sessions until reboot). */
static uint16_t g_tx_keyup_ms;
static uint16_t g_tx_tail_ms;
#if APP_HAS_PREAMBLE
static uint16_t g_tx_preamble_ms;
#endif

/* Identity (persists across sessions until reboot). */
static uint8_t g_has_identity;
static uint8_t g_identity[17];
static uint8_t g_identity_len;

/* Plain-profile address table, kept in first-sent order. */
typedef struct {
    uint8_t valid;
    uint8_t kind;          /* 1 full, 2 key-only */
    uint8_t len;
    uint8_t bytes[32];
    uint32_t key;
    uint8_t congestion_full;
#if APP_MODE == 192
    uint8_t link_sent;
    uint8_t link_gone;
    uint8_t link_knowledge;
    uint8_t link_path_state;
    uint8_t link_located;
    uint8_t link_pad;
    uint16_t link_format;
    uint16_t link_room;
    uint16_t link_burst_room;
    uint32_t link_rate;
    uint32_t link_rec_rate;
#endif
} stored_addr_t;

typedef struct {
    uint8_t kind;          /* 0 empty, 1 full, 2 key-only, 3 everyone */
    uint8_t len;
    uint8_t bytes[32];
    uint32_t key;
} net_addr_t;

static stored_addr_t g_addrs[MAX_ADDRESSES];
static uint8_t g_addr_count;
static uint8_t g_everyone_congestion_full;

/* TX queue and active transmit metadata. */
#if APP_MODE == 192
#define TXQ_DATA_BYTES (APP_MAX_DATAGRAM + 4u)
#else
#define TXQ_DATA_BYTES (AX25_MAX_PAYLOAD + 4u)
#endif
typedef struct {
    uint8_t used;
    uint8_t priority;
    uint8_t addr_idx;      /* 0..7 table, ADDR_IDX_EVERYONE */
    uint8_t protocol;
    uint32_t tag;
    uint32_t order;
    uint16_t len;
    net_addr_t from;       /* opaque from address, used by OFDM host framing */
    uint8_t data[TXQ_DATA_BYTES]; /* wrapper and FCS at kickoff */
} txq_entry_t;

typedef struct {
    uint8_t active;
    uint8_t priority;
    uint8_t addr_idx;
    uint32_t tag;
    uint32_t burst;
#if APP_MODE == 192
    uint16_t format;
    uint32_t rate_bps;
    uint8_t internal_report;
#endif
} tx_active_t;

static txq_entry_t g_txq[MAX_QUEUE];
static uint32_t g_queue_order;
static tx_active_t g_tx_active;
static uint32_t g_burst_counter;

/* Counters for diagnostics. */
static volatile uint32_t g_rx_packets;
static volatile uint32_t g_rx_crc_errors;

static void pulse_pkt_led(void);
static void pulse_crc_led(void);
#if APP_MODE == 192
static uint32_t ofdm_wire_rate_bps(uint8_t format);
static void pulse_pkt_led_double(void);
static void pulse_crc_led_second(void);
#endif

/* ------------------------------------------------------------------ */
/* UART rings                                                          */
/* ------------------------------------------------------------------ */

static uint16_t utx_free(void)
{
    uint16_t head = g_utx_head;
    uint16_t tail = g_utx_tail;
    uint16_t used;

    if (head >= tail) {
        used = (uint16_t)(head - tail);
    } else {
        used = (uint16_t)(UTX_RING_SIZE - tail + head);
    }
    if (used >= UTX_RING_SIZE) {
        return 0u;
    }
    return (uint16_t)(UTX_RING_SIZE - 1u - used);
}

static uint8_t utx_write(const uint8_t *data, uint16_t len)
{
    uint16_t i;

    if (len == 0u || utx_free() < len) {
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        uint16_t next = (uint16_t)(g_utx_head + 1u);
        if (next >= UTX_RING_SIZE) {
            next = 0u;
        }
        g_utx[g_utx_head] = data[i];
        g_utx_head = next;
    }
    if (!IEC0bits.U1TXIE) {
        /* Prime the UART if TXREG is empty. U1TXIF was cleared when the
         * previous transmission finished and does not set itself again
         * until a character is written, so an interrupt-only start can
         * leave the ring stalled. */
        IFS0bits.U1TXIF = 0;
        if (!U1STAbits.UTXBF && g_utx_tail != g_utx_head) {
            U1TXREG = g_utx[g_utx_tail];
            g_utx_tail++;
            if (g_utx_tail >= UTX_RING_SIZE) {
                g_utx_tail = 0u;
            }
        }
        IEC0bits.U1TXIE = 1;
    }
    return 1u;
}

static void utx_flush(void)
{
    IEC0bits.U1TXIE = 0;
    g_utx_head = 0u;
    g_utx_tail = 0u;
}

/* Build a 0x00-delimited COBS frame from a decoded wire frame. */
static uint16_t wire_encode_delimited(const uint8_t *dec, uint16_t dlen,
                                      uint8_t *enc, uint16_t cap)
{
    uint16_t clen;

    if (cap < 4u) {
        return 0u;
    }
    enc[0] = 0x00u;
    clen = wire_cobs_encode(dec, dlen, enc + 1u, (uint16_t)(cap - 2u));
    if (clen == 0u) {
        return 0u;
    }
    enc[clen + 1u] = 0x00u;
    return (uint16_t)(clen + 2u);
}

/* ------------------------------------------------------------------ */
/* Event ring                                                          */
/* ------------------------------------------------------------------ */

static uint16_t evt_used(void)
{
    uint16_t head = g_evt_head;
    uint16_t tail = g_evt_tail;
    if (head >= tail) {
        return (uint16_t)(head - tail);
    }
    return (uint16_t)(EVT_RING_SIZE - tail + head);
}

static uint16_t evt_free(void)
{
    return (uint16_t)(EVT_RING_SIZE - 1u - evt_used());
}

static uint8_t evt_put_checked(uint8_t type, const uint8_t *payload,
                               uint16_t len, uint8_t outcome)
{
    uint16_t need = (uint16_t)(3u + len);
    uint16_t free_bytes = evt_free();
    uint16_t i;

    if (outcome) {
        if (need > free_bytes) {
            return 0u;
        }
    } else if ((uint32_t)need + (uint32_t)g_outcome_reserve > (uint32_t)free_bytes) {
        return 0u;
    }
    g_evt_ring[g_evt_head] = type;
    g_evt_head++;
    if (g_evt_head >= EVT_RING_SIZE) {
        g_evt_head = 0u;
    }
    g_evt_ring[g_evt_head] = (uint8_t)(len & 0xFFu);
    g_evt_head++;
    if (g_evt_head >= EVT_RING_SIZE) {
        g_evt_head = 0u;
    }
    g_evt_ring[g_evt_head] = (uint8_t)(len >> 8);
    g_evt_head++;
    if (g_evt_head >= EVT_RING_SIZE) {
        g_evt_head = 0u;
    }
    for (i = 0u; i < len; i++) {
        g_evt_ring[g_evt_head] = payload[i];
        g_evt_head++;
        if (g_evt_head >= EVT_RING_SIZE) {
            g_evt_head = 0u;
        }
    }
    return 1u;
}

static uint8_t evt_put(uint8_t type, const uint8_t *payload, uint16_t len)
{
    return evt_put_checked(type, payload, len, 0u);
}

static uint8_t evt_put_outcome(uint8_t type, const uint8_t *payload,
                               uint16_t len)
{
    return evt_put_checked(type, payload, len, 1u);
}

static void outcome_release(void)
{
    if (g_outcome_reserve >= OUTCOME_RESERVE_BYTES) {
        g_outcome_reserve = (uint16_t)(g_outcome_reserve - OUTCOME_RESERVE_BYTES);
    } else {
        g_outcome_reserve = 0u;
    }
}

static uint8_t evt_peek_size(uint8_t *type, uint16_t *len)
{
    uint16_t p = g_evt_tail;
    uint16_t need;

    if (g_evt_head == g_evt_tail) {
        return 0u;
    }
    *type = g_evt_ring[p];
    p++;
    if (p >= EVT_RING_SIZE) {
        p = 0u;
    }
    *len = (uint16_t)g_evt_ring[p];
    p++;
    if (p >= EVT_RING_SIZE) {
        p = 0u;
    }
    *len |= (uint16_t)((uint16_t)g_evt_ring[p] << 8);
    need = (uint16_t)(3u + *len);
    (void)need;
    return 1u;
}

static uint8_t evt_pop(uint8_t *type, uint8_t *payload, uint16_t *len)
{
    uint16_t p;
    uint16_t i;

    if (!evt_peek_size(type, len)) {
        return 0u;
    }
    p = g_evt_tail;
    p++;
    if (p >= EVT_RING_SIZE) p = 0u;
    p++;
    if (p >= EVT_RING_SIZE) p = 0u;
    p++;
    if (p >= EVT_RING_SIZE) p = 0u;
    for (i = 0u; i < *len; i++) {
        payload[i] = g_evt_ring[p];
        p++;
        if (p >= EVT_RING_SIZE) p = 0u;
    }
    g_evt_tail = p;
    return 1u;
}

static void evt_clear(void)
{
    g_evt_head = 0u;
    g_evt_tail = 0u;
}

/* ------------------------------------------------------------------ */
/* Helpers and address handling                                        */
/* ------------------------------------------------------------------ */

static uint32_t contract_key(const uint8_t *bytes, uint8_t len)
{
    uint32_t crc = 0xFFFFFFFFul;
    uint8_t i;
    uint8_t bit;

    for (i = 0u; i < len; i++) {
        uint8_t b = bytes[i];
        for (bit = 0u; bit < 8u; bit++) {
            uint32_t top = (crc >> 31) & 1ul;
            uint32_t in = (uint32_t)((b >> (7u - bit)) & 1u);
            crc <<= 1;
            if ((top ^ in) != 0ul) {
                crc ^= 0x04C11DB7ul;
            }
        }
    }
    return crc;
}

static uint8_t read_mode_switches(void)
{
    uint8_t v = 0u;
    if (PIN_MODE0_PORT) v |= 0x01u;
    if (PIN_MODE1_PORT) v |= 0x02u;
    if (PIN_MODE2_PORT) v |= 0x04u;
    if (PIN_MODE3_PORT) v |= 0x08u;
    return v;
}

static uint8_t addr_parse(const uint8_t *p, uint16_t len, uint16_t *pos,
                          net_addr_t *a)
{
    uint8_t tag;
    uint16_t o = *pos;
    uint8_t i;

    if (o >= len) {
        return 0u;
    }
    tag = p[o++];
    memset(a, 0, sizeof(*a));
    if (tag == ADDR_KIND_EVERYONE) {
        a->kind = 3u;
        *pos = o;
        return 1u;
    }
    if (tag == ADDR_KIND_KEYONLY) {
        if ((uint32_t)o + 4u > len) {
            return 0u;
        }
        a->kind = 2u;
        a->key = rd_u32(p + o);
        o = (uint16_t)(o + 4u);
        *pos = o;
        return 1u;
    }
    if (tag == 0u || tag > 32u || (uint32_t)o + tag > len) {
        return 0u;
    }
    a->kind = 1u;
    a->len = tag;
    for (i = 0u; i < tag; i++) {
        a->bytes[i] = p[o + i];
    }
    a->key = contract_key(a->bytes, tag);
    o = (uint16_t)(o + tag);
    *pos = o;
    return 1u;
}

static uint16_t addr_encode(uint8_t *out, const net_addr_t *a)
{
    uint8_t i;
    if (a->kind == 3u) {
        out[0] = ADDR_KIND_EVERYONE;
        return 1u;
    }
    if (a->kind == 2u) {
        out[0] = ADDR_KIND_KEYONLY;
        wr_u32(out + 1, a->key);
        return 5u;
    }
    out[0] = a->len;
    for (i = 0u; i < a->len; i++) {
        out[1u + i] = a->bytes[i];
    }
    return (uint16_t)(1u + a->len);
}

static uint16_t addr_encode_idx(uint8_t *out, uint8_t addr_idx)
{
    net_addr_t a;
    if (addr_idx == ADDR_IDX_EVERYONE) {
        a.kind = 3u;
        return addr_encode(out, &a);
    }
    memset(&a, 0, sizeof(a));
    a.kind = g_addrs[addr_idx].kind;
    a.len = g_addrs[addr_idx].len;
    memcpy(a.bytes, g_addrs[addr_idx].bytes, g_addrs[addr_idx].len);
    a.key = g_addrs[addr_idx].key;
    return addr_encode(out, &a);
}

static int8_t addr_table_find_by_key(uint32_t key)
{
    uint8_t i;
    for (i = 0u; i < g_addr_count; i++) {
        if (g_addrs[i].valid && g_addrs[i].key == key) {
            return (int8_t)i;
        }
    }
    return -1;
}

/* Find or add an address. Returns index, or -1 when the table is full. */
static int8_t addr_table_claim(const net_addr_t *a, uint8_t *is_new)
{
    int8_t idx = addr_table_find_by_key(a->key);
    stored_addr_t *s;

    if (idx >= 0) {
        *is_new = 0u;
        return idx;
    }
    if (g_addr_count >= MAX_ADDRESSES) {
        return -1;
    }
    s = &g_addrs[g_addr_count];
    memset(s, 0, sizeof(*s));
    s->valid = 1u;
    s->kind = a->kind;
    s->len = a->len;
    if (a->kind == 1u) {
        memcpy(s->bytes, a->bytes, a->len);
    }
    s->key = a->key;
    s->congestion_full = 0u;
    *is_new = 1u;
    g_addr_count++;
    return (int8_t)(g_addr_count - 1u);
}

/* ------------------------------------------------------------------ */
/* Event emitters                                                      */
/* ------------------------------------------------------------------ */

static void put8(uint8_t *b, uint16_t *p, uint8_t v)
{
    b[*p] = v;
    (*p)++;
}

static void put16(uint8_t *b, uint16_t *p, uint16_t v)
{
    wr_u16(b + *p, v);
    *p = (uint16_t)(*p + 2u);
}

static void put32(uint8_t *b, uint16_t *p, uint32_t v)
{
    wr_u32(b + *p, v);
    *p = (uint16_t)(*p + 4u);
}

static void put64(uint8_t *b, uint16_t *p, uint64_t v)
{
    wr_u64(b + *p, v);
    *p = (uint16_t)(*p + 8u);
}

static void put_bytes(uint8_t *b, uint16_t *p, const uint8_t *src, uint16_t n)
{
    uint16_t i;
    for (i = 0u; i < n; i++) {
        b[*p] = src[i];
        (*p)++;
    }
}

static uint8_t emit_dropped(uint32_t tag, uint8_t reason)
{
    uint16_t p = 0u;
    put32(g_event_payload, &p, tag);
    put8(g_event_payload, &p, reason);
    if (!evt_put_outcome(MSG_DROPPED, g_event_payload, p)) {
        return 0u;
    }
    outcome_release();
    return 1u;
}

static uint8_t emit_transmitted(void)
{
    uint16_t p = 0u;
    uint64_t start = g_tx_audio_start_tick;
    uint64_t end = g_tx_audio_end_tick;
    uint64_t air = (end >= start) ? (uint64_t)(end - start) : 0ul;

    put32(g_event_payload, &p, g_tx_active.tag);
    p = (uint16_t)(p + addr_encode_idx(g_event_payload + p,
                                       g_tx_active.addr_idx));
    put32(g_event_payload, &p, g_tx_active.burst);
#if APP_MODE == 192
    put16(g_event_payload, &p, g_tx_active.format);
    put32(g_event_payload, &p, g_tx_active.rate_bps);
#else
    put16(g_event_payload, &p, APP_FORMAT_ID);
    put32(g_event_payload, &p, APP_RATE_BPS);
#endif
    put64(g_event_payload, &p, end);
    put64(g_event_payload, &p, air);
    if (!evt_put_outcome(MSG_TRANSMITTED, g_event_payload, p)) {
        return 0u;
    }
    outcome_release();
    return 1u;
}

#if APP_MODE == 192
typedef struct {
    uint8_t flags;
    uint8_t knowledge;
    uint8_t path_state;
    uint16_t format;
    uint16_t datagram_room;
    uint16_t burst_room;
    uint32_t rate;
    uint32_t rec_rate;
    uint32_t age_ms;
} ofdm_link_view_t;

static uint32_t ofdm_age_ms(uint32_t now, uint32_t then)
{
    if (now >= then) {
        return now - then;
    }
    return 0ul;
}

static void ofdm_clear_gone_key(uint32_t key)
{
    uint8_t i;
    if (key == 0ul) {
        return;
    }
    for (i = 0u; i < g_addr_count; i++) {
        if (g_addrs[i].valid && g_addrs[i].key == key) {
            g_addrs[i].link_gone = 0u;
        }
    }
}

static void ofdm_link_state_values(uint8_t addr_idx, ofdm_link_view_t *v)
{
    uint32_t now = g_uptime_ms;
    m0_peer_t *p = NULL;
    uint8_t located = 0u;

    memset(v, 0, sizeof(*v));
    v->knowledge = KNOWLEDGE_FIRST_CONTACT;
    v->datagram_room = m0_link_datagram_room(M0_OFDM_FORMAT, 0u, 1u);
    v->burst_room = m0_link_burst_room(M0_OFDM_FORMAT, 0u, 1u);

    if (addr_idx >= g_addr_count || !g_addrs[addr_idx].valid) {
        return;
    }
    p = m0_adapt_find_key(&g_ofdm_adapt, g_addrs[addr_idx].key, now);
    if (p != NULL && p->heard_once && p->station != 0u) {
        located = 1u;
    }
    if (!located) {
        uint8_t gone = (uint8_t)(g_addrs[addr_idx].link_gone ||
                                 g_addrs[addr_idx].link_located);
        if (gone != 0u) {
            v->flags = 0x10u | 0x40u;
            v->path_state = 2u;
        }
        return;
    }

    v->flags = 0x01u | 0x40u;
    v->path_state = m0_adapt_path_state(p);
    {
        uint8_t wanted;
        uint8_t fmt = m0_adapt_choose(p, now, &wanted);
        uint8_t know;
        uint32_t age = 0ul;
        if (fmt > g_ofdm_pot_cap) {
            fmt = g_ofdm_pot_cap;
        }
        if (p->tx_report_format != 0u) {
            know = KNOWLEDGE_REPORT;
            age = ofdm_age_ms(now, p->tx_report_ms);
        } else if (p->rx_recommended != 0u) {
            know = KNOWLEDGE_OWN_ESTIMATE;
            age = ofdm_age_ms(now, p->rx_measured_ms);
        } else {
            know = KNOWLEDGE_FIRST_CONTACT;
        }
        v->knowledge = know;
        if (know != KNOWLEDGE_FIRST_CONTACT) {
            v->flags |= 0x02u | 0x04u;
            v->format = fmt;
            v->rate = ofdm_wire_rate_bps(fmt);
            v->datagram_room = m0_link_datagram_room(fmt, 1u, 0u);
            v->burst_room = m0_link_burst_room(fmt, 1u, 0u);
        } else {
            v->datagram_room = m0_link_datagram_room(M0_OFDM_FORMAT, 1u, 0u);
            v->burst_room = m0_link_burst_room(M0_OFDM_FORMAT, 1u, 0u);
        }
        if (p->rx_told != 0u) {
            v->flags |= 0x08u;
            v->rec_rate = ofdm_wire_rate_bps(p->rx_told);
        }
        v->age_ms = age;
    }
}

static uint16_t ofdm_room_for_destination(const net_addr_t *to)
{
    m0_peer_t *p;
    uint8_t wanted;
    uint8_t fmt;

    if (to->kind == 3u) {
        return m0_link_datagram_room(M0_OFDM_FORMAT, 0u, 0u);
    }
    p = m0_adapt_find_key(&g_ofdm_adapt, to->key, g_uptime_ms);
    if (p != NULL && p->heard_once && p->station != 0u) {
        fmt = m0_adapt_choose(p, g_uptime_ms, &wanted);
        if (fmt > g_ofdm_pot_cap) {
            fmt = g_ofdm_pot_cap;
        }
        return m0_link_datagram_room(fmt, 1u, 0u);
    }
    return m0_link_datagram_room(M0_OFDM_FORMAT, 0u, 1u);
}
#endif

static uint8_t emit_link_state_idx(uint8_t addr_idx)
{
#if APP_MODE == 192
    uint16_t p = 0u;
    ofdm_link_view_t v;
    uint8_t flags;
    uint16_t fmt;
    uint32_t rate;
    uint8_t know;
    uint16_t room;
    uint16_t burst_room;
    uint32_t rec_rate;
    uint32_t age;
    uint8_t path_state;
    uint8_t ok;

    ofdm_link_state_values(addr_idx, &v);
    flags = v.flags;
    fmt = v.format;
    rate = v.rate;
    know = v.knowledge;
    room = v.datagram_room;
    burst_room = v.burst_room;
    rec_rate = v.rec_rate;
    age = v.age_ms;
    path_state = v.path_state;
    p = (uint16_t)(p + addr_encode_idx(g_event_payload + p, addr_idx));
    put8(g_event_payload, &p, flags);
    if ((flags & 0x02u) != 0u) {
        put16(g_event_payload, &p, fmt);
    }
    if ((flags & 0x04u) != 0u) {
        put32(g_event_payload, &p, rate);
    }
    if ((flags & 0x08u) != 0u) {
        put32(g_event_payload, &p, rec_rate);
    }
    put8(g_event_payload, &p, know);
    put32(g_event_payload, &p, age);
    put16(g_event_payload, &p, room);
    put16(g_event_payload, &p, burst_room);
    if ((flags & 0x40u) != 0u) {
        put8(g_event_payload, &p, path_state);
    }
    ok = evt_put(MSG_LINK_STATE, g_event_payload, p);
    if (ok && addr_idx < MAX_ADDRESSES && g_addrs[addr_idx].valid) {
        g_addrs[addr_idx].link_sent = 1u;
        g_addrs[addr_idx].link_gone = (uint8_t)((flags & 0x10u) ? 1u : 0u);
        g_addrs[addr_idx].link_knowledge = know;
        g_addrs[addr_idx].link_path_state = path_state;
        g_addrs[addr_idx].link_located =
            (uint8_t)((flags & 0x01u) ? 1u : 0u);
        g_addrs[addr_idx].link_format = fmt;
        g_addrs[addr_idx].link_room = room;
        g_addrs[addr_idx].link_burst_room = burst_room;
        g_addrs[addr_idx].link_rate = rate;
        g_addrs[addr_idx].link_rec_rate = rec_rate;
    }
    return ok;
#else
    uint16_t p = 0u;
    uint8_t flags = 0x01u | 0x02u | 0x04u; /* located, format, rate */
    uint16_t fmt = APP_FORMAT_ID;
    uint32_t rate = APP_RATE_BPS;
    uint8_t know = KNOWLEDGE_CONFIGURED;
    uint8_t ok;

    p = (uint16_t)(p + addr_encode_idx(g_event_payload + p, addr_idx));
    put8(g_event_payload, &p, flags);
    if ((flags & 0x02u) != 0u) {
        put16(g_event_payload, &p, fmt);
    }
    if ((flags & 0x04u) != 0u) {
        put32(g_event_payload, &p, rate);
    }
    put8(g_event_payload, &p, know);
    put32(g_event_payload, &p, 0ul);
    put16(g_event_payload, &p, APP_MAX_DATAGRAM);
    put16(g_event_payload, &p, APP_MAX_DATAGRAM);
    ok = evt_put(MSG_LINK_STATE, g_event_payload, p);
    return ok;
#endif
}

static uint8_t emit_channel_busy(uint8_t busy)
{
    return evt_put(MSG_CHANNEL_BUSY, &busy, 1u);
}

static uint8_t emit_congestion(uint8_t addr_idx, uint8_t writable)
{
    uint16_t p = 0u;
    p = (uint16_t)(p + addr_encode_idx(g_event_payload + p, addr_idx));
    put8(g_event_payload, &p, writable);
    return evt_put(MSG_CONGESTION, g_event_payload, p);
}

static uint32_t occ_ppm_min(uint16_t ms)
{
    return ((uint32_t)ms * 50ul) / 3ul;
}

static uint32_t occ_ppm_ten(uint32_t ms)
{
    return (ms * 5ul) / 3ul;
}

static uint8_t emit_occupancy(void)
{
    uint16_t p = 0u;
    uint16_t own_min = 0u;
    uint16_t rx_min = 0u;
    uint32_t own_ten = 0ul;
    uint32_t rx_ten = 0ul;
    uint8_t i;
    uint32_t o;
    uint32_t r;

    for (i = 0u; i < 60u; i++) {
        own_min = (uint16_t)(own_min + g_occ_sec_own_bucket[i]);
        rx_min = (uint16_t)(rx_min + g_occ_sec_rx_bucket[i]);
    }
    for (i = 0u; i < 10u; i++) {
        own_ten += g_occ_min_own_ms[i];
        rx_ten += g_occ_min_rx_ms[i];
    }
    o = occ_ppm_min(own_min);
    r = occ_ppm_min(rx_min);
    if (o > 1000000ul) o = 1000000ul;
    if (r > 1000000ul) r = 1000000ul;
    if (o + r > 1000000ul) {
        /* Defensive clamp; bucket accounting keeps the sum within range. */
        r = 1000000ul - o;
    }
    put64(g_event_payload, &p, read_clock_ticks());
    put32(g_event_payload, &p, o + r);
    put32(g_event_payload, &p, o);
    put32(g_event_payload, &p, 0ul);
    put32(g_event_payload, &p, r);
    o = occ_ppm_ten(own_ten);
    r = occ_ppm_ten(rx_ten);
    if (o > 1000000ul) o = 1000000ul;
    if (r > 1000000ul) r = 1000000ul;
    if (o + r > 1000000ul) {
        r = 1000000ul - o;
    }
    put32(g_event_payload, &p, o + r);
    put32(g_event_payload, &p, o);
    put32(g_event_payload, &p, 0ul);
    put32(g_event_payload, &p, r);
    return evt_put(MSG_OCCUPANCY, g_event_payload, p);
}

/* ------------------------------------------------------------------ */
/* Address queues and congestion                                       */
/* ------------------------------------------------------------------ */

static uint8_t congestion_get(uint8_t addr_idx)
{
    if (addr_idx == ADDR_IDX_EVERYONE) {
        return g_everyone_congestion_full;
    }
    return g_addrs[addr_idx].congestion_full;
}

static void congestion_set(uint8_t addr_idx, uint8_t v)
{
    if (addr_idx == ADDR_IDX_EVERYONE) {
        g_everyone_congestion_full = v;
    } else {
        g_addrs[addr_idx].congestion_full = v;
    }
}

static uint8_t queue_total_used(void)
{
    uint8_t i;
    uint8_t n = 0u;
    for (i = 0u; i < MAX_QUEUE; i++) {
        if (g_txq[i].used) {
            n++;
        }
    }
    return n;
}

static void queue_clear_all(void)
{
    uint8_t i;
    for (i = 0u; i < MAX_QUEUE; i++) {
        g_txq[i].used = 0u;
    }
    g_outcome_reserve = 0u;
    g_queue_order = 0ul;
    g_everyone_congestion_full = 0u;
    for (i = 0u; i < MAX_ADDRESSES; i++) {
        g_addrs[i].congestion_full = 0u;
    }
}

static uint8_t queue_remove(uint8_t slot, uint8_t emit_reason, uint8_t reason)
{
    uint32_t tag = g_txq[slot].tag;
    uint8_t i;

    if (!g_txq[slot].used) {
        return 0u;
    }
    if (emit_reason) {
        if (!emit_dropped(tag, reason)) {
            return 0u;
        }
    }
    g_txq[slot].used = 0u;
    if (queue_total_used() == 0u) {
        g_queue_order = 0ul;
    }
    if (!g_closing && g_session_active && queue_total_used() < MAX_QUEUE) {
        if (g_everyone_congestion_full) {
            congestion_set(ADDR_IDX_EVERYONE, 0u);
            (void)emit_congestion(ADDR_IDX_EVERYONE, 1u);
        }
        for (i = 0u; i < g_addr_count; i++) {
            if (g_addrs[i].valid && g_addrs[i].congestion_full) {
                congestion_set(i, 0u);
                (void)emit_congestion(i, 1u);
            }
        }
    }
    return 1u;
}

/* ------------------------------------------------------------------ */
/* Host session lifecycle                                              */
/* ------------------------------------------------------------------ */

static void tx_abort_now(void)
{
    g_tx_abort = 1u;
    PIN_PTT_LAT = 0;
    g_tx_active.active = 0u;
}

static void occupancy_reset(void)
{
    uint8_t i;
    for (i = 0u; i < 60u; i++) {
        g_occ_sec_own_bucket[i] = 0u;
        g_occ_sec_rx_bucket[i] = 0u;
    }
    for (i = 0u; i < 10u; i++) {
        g_occ_min_own_ms[i] = 0ul;
        g_occ_min_rx_ms[i] = 0ul;
    }
    g_occ_sec_idx = 0u;
    g_occ_min_idx = 0u;
    g_occ_cur_min_own_ms = 0ul;
    g_occ_cur_min_rx_ms = 0ul;
    g_occ_sec_in_minute = 0u;
    g_occ_sec_ms = 0u;
    g_occ_sec_own_ms = 0u;
    g_occ_sec_rx_ms = 0u;
    g_last_occ_ms = g_ms_ticks;
    g_occ_report_at_ms = (uint16_t)(g_ms_ticks + 10000u);
}

static void session_deactivate(void)
{
    uint8_t i;

    g_session_active = 0u;
    g_closing = 0u;
    g_close_queued = 0u;
    g_protocol_features = 0u;
    g_modem_waiting_ack = 0u;
    g_modem_out_len = 0u;
    for (i = 0u; i < RX_SLOTS; i++) {
        g_rx_full[i] = 0u;
    }
    evt_clear();
    queue_clear_all();
    tx_abort_now();
#if APP_MODE == 192
    memset(g_ofdm_reports, 0, sizeof(g_ofdm_reports));
    memset(g_ofdm_announce, 0, sizeof(g_ofdm_announce));
    memset(&g_ofdm_ident, 0, sizeof(g_ofdm_ident));
    g_ofdm_own_key_count = 0u;
#endif
    utx_flush();
    g_rx_in_frame = 0u;
    g_cobs_len = 0u;
    g_cobs_overflow = 0u;
    g_legacy_idx = 0u;
}

static void send_wire_unsequenced(uint8_t type, const uint8_t *payload,
                                  uint16_t len)
{
    uint8_t dec[192];
    uint8_t enc[208];
    uint16_t dlen;
    uint16_t elen;

    dlen = wire_build(type, 0u, 0u, payload, len, dec, sizeof(dec));
    if (dlen == 0u) {
        return;
    }
    elen = wire_encode_delimited(dec, dlen, enc, sizeof(enc));
    if (elen > 0u) {
        (void)utx_write(enc, elen);
    }
}

static void send_wire_ack(uint16_t seq)
{
    uint8_t dec[16];
    uint8_t enc[24];
    uint16_t dlen;
    uint16_t elen;

    dlen = wire_build(MSG_ACK, 0u, seq, 0, 0u, dec, sizeof(dec));
    if (dlen == 0u) {
        return;
    }
    elen = wire_encode_delimited(dec, dlen, enc, sizeof(enc));
    if (elen > 0u) {
        (void)utx_write(enc, elen);
    }
}

static void send_hello_ack(void)
{
    uint8_t pl[96];
    uint16_t p = 0u;
    uint8_t name_len = (uint8_t)(sizeof(APP_MODEM_NAME) - 1u);
    uint8_t ver_len = (uint8_t)(sizeof(APP_VERSION) - 1u);
    uint32_t caps = CAP_EXACT_TRANSMITTED | CAP_CANCEL | CAP_CHANNEL_BUSY |
                    CAP_CONGESTION | CAP_OCCUPANCY | CAP_EXPEDITED_SLOT;
#if APP_MODE == 192
    caps |= CAP_ADAPTIVE;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    caps |= CAP_QUALITY;
#endif
#endif

    put8(pl, &p, WIRE_VERSION);
    put16(pl, &p, WIRE_MAX_DECODED);
    put16(pl, &p, APP_MAX_DATAGRAM);
    put32(pl, &p, BOARD_T3_TICK_HZ);
    put32(pl, &p, caps);
    put32(pl, &p, g_protocol_features);
    put16(pl, &p, LEASE_TIMEOUT_MS);
    put32(pl, &p, ACK_TIMEOUT_MS);
    put8(pl, &p, name_len);
    put_bytes(pl, &p, (const uint8_t *)APP_MODEM_NAME, name_len);
    put8(pl, &p, ver_len);
    put_bytes(pl, &p, (const uint8_t *)APP_VERSION, ver_len);
    send_wire_unsequenced(MSG_HELLO_ACK, pl, p);
}

static uint8_t host_start_session(const uint8_t *payload, uint16_t len)
{
    uint8_t min_v;
    uint8_t max_v;
    uint16_t host_max;
    uint32_t host_features;
    uint8_t name_len;
    uint8_t i;

    if (len < 9u) {
        return 0u;
    }
    min_v = payload[0];
    max_v = payload[1];
    host_max = rd_u16(payload + 2);
    host_features = rd_u32(payload + 4);
    name_len = payload[8];
    if ((uint16_t)(9u + name_len) != len || name_len > 31u) {
        return 0u;
    }
    if (min_v > WIRE_VERSION || max_v < WIRE_VERSION ||
        host_max < MIN_HOST_MAX_FRAME) {
        return 0u;
    }
    g_protocol_features = host_features & FEAT_SUPPORTED;

    tx_abort_now();
    utx_flush();
    evt_clear();
    queue_clear_all();
    g_addr_count = 0u;
    memset(g_addrs, 0, sizeof(g_addrs));
#if APP_MODE == 192
    memset(g_ofdm_reports, 0, sizeof(g_ofdm_reports));
    memset(g_ofdm_announce, 0, sizeof(g_ofdm_announce));
    memset(&g_ofdm_ident, 0, sizeof(g_ofdm_ident));
    g_ofdm_own_key_count = 0u;
#endif
    g_modem_waiting_ack = 0u;
    g_modem_out_len = 0u;
    g_modem_seq_next = 1u;
    g_modem_wait_seq = 0u;
    g_host_seq_expected = 1u;
    g_host_seq_last_acked = 0u;
    g_closing = 0u;
    g_close_queued = 0u;
    g_session_active = 1u;
    g_last_host_ms = g_ms_ticks;
    g_own_tail_until = 0u;
    g_busy_state = 0u;
    for (i = 0u; i < RX_SLOTS; i++) {
        g_rx_full[i] = 0u;
    }
    g_rx_in_frame = 0u;
    g_cobs_len = 0u;
    g_cobs_overflow = 0u;
    g_legacy_idx = 0u;
    occupancy_reset();

    send_hello_ack();
    return 1u;
}

/* ------------------------------------------------------------------ */
/* Metadata                                                            */
/* ------------------------------------------------------------------ */

static uint8_t meta_append_str(uint8_t *b, uint16_t *p, uint16_t cap,
                               uint16_t key, const char *s)
{
    uint16_t n = (uint16_t)strlen(s);
    if ((uint32_t)*p + 5u + n > cap) {
        return 0u;
    }
    put16(b, p, key);
    put8(b, p, META_TYPE_STRING);
    put16(b, p, n);
    put_bytes(b, p, (const uint8_t *)s, n);
    return 1u;
}

static uint8_t meta_append_num(uint8_t *b, uint16_t *p, uint16_t cap,
                               uint16_t key, uint8_t type, uint64_t v,
                               uint8_t n)
{
    uint8_t i;
    if ((uint32_t)*p + 5u + n > cap) {
        return 0u;
    }
    put16(b, p, key);
    put8(b, p, type);
    put16(b, p, n);
    for (i = 0u; i < n; i++) {
        put8(b, p, (uint8_t)((v >> (8u * i)) & 0xFFu));
    }
    return 1u;
}

#if APP_IS_PSK
static uint8_t meta_append_i32(uint8_t *b, uint16_t *p, uint16_t cap,
                               uint16_t key, int32_t v)
{
    if ((uint32_t)*p + 9u > cap) {
        return 0u;
    }
    put16(b, p, key);
    put8(b, p, META_TYPE_I32);
    put16(b, p, 4u);
    put32(b, p, (uint32_t)v);
    return 1u;
}
#endif

static uint8_t meta_append_key(uint8_t *b, uint16_t *p, uint16_t cap,
                               uint16_t key)
{
    switch (key) {
    case META_FW_NAME:
        return meta_append_str(b, p, cap, key, APP_MODEM_NAME);
    case META_FW_VERSION:
        return meta_append_str(b, p, cap, key, APP_VERSION);
    case META_HW_BOARD:
        return meta_append_str(b, p, cap, key, "N9600A4r2");
    case META_HW_MCU:
        return meta_append_str(b, p, cap, key, APP_HW_MCU);
    case META_HW_FCY_HZ:
        return meta_append_num(b, p, cap, key, META_TYPE_U32, BOARD_FCY_HZ, 4u);
    case META_MODE_NAME:
        return meta_append_str(b, p, cap, key, APP_MODE_NAME);
    case META_MODULATION:
        return meta_append_str(b, p, cap, key, APP_MODULATION);
    case META_FRAMING:
        return meta_append_str(b, p, cap, key, APP_FRAMING);
    case META_BIT_RATE:
        return meta_append_num(b, p, cap, key, META_TYPE_U32, APP_BIT_RATE, 4u);
    case META_SYMBOL_RATE:
        return meta_append_num(b, p, cap, key, META_TYPE_U32, APP_SYMBOL_RATE, 4u);
    case META_CARRIER_HZ:
        return meta_append_num(b, p, cap, key, META_TYPE_U32, APP_CARRIER_HZ, 4u);
    case META_OCC_BW_HZ:
        return meta_append_num(b, p, cap, key, META_TYPE_U32, APP_OCC_BW_HZ, 4u);
    case META_MAX_DATAGRAM:
        return meta_append_num(b, p, cap, key, META_TYPE_U16, APP_MAX_DATAGRAM, 2u);
    case META_NINO_MODE:
        return meta_append_num(b, p, cap, key, META_TYPE_U16, APP_NINO_MODE_NUMBER, 2u);
#if APP_IS_PSK
    case META_RX_FREQ_OFFSET:
        return meta_append_i32(b, p, cap, key,
                               qpsk_rx_frequency_offset_centihz(&g_qpsk_rx));
#endif
#if APP_HAS_PREAMBLE
    case META_TX_PREAMBLE_MS:
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               g_tx_preamble_ms, 2u);
    case META_TX_PREAMBLE_BITS:
#if APP_IS_QPSK
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               qpsk_tx_preamble_bits((uint8_t)APP_MODE,
                                                     g_tx_preamble_ms),
                               2u);
#elif APP_IS_BPSK
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               bpsk_tx_preamble_bits((uint8_t)APP_MODE,
                                                     g_tx_preamble_ms),
                               2u);
#elif APP_IS_AFSK_NEW
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               afsk_tx_preamble_bits((uint8_t)APP_MODE,
                                                     g_tx_preamble_ms),
                               2u);
#elif APP_IS_GFSK
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               gfsk_tx_preamble_bits((uint8_t)APP_MODE,
                                                     g_tx_preamble_ms),
                               2u);
#else
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               c4fsk_tx_preamble_bits((uint8_t)APP_MODE,
                                                      g_tx_preamble_ms),
                               2u);
#endif
#endif
    case META_TX_KEYUP_MS:
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               g_tx_keyup_ms, 2u);
    case META_TX_TAIL_MS:
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               g_tx_tail_ms, 2u);
    case META_SWITCHES:
        return meta_append_num(b, p, cap, key, META_TYPE_U8, read_mode_switches(), 1u);
    case META_TX_PTT:
        return meta_append_num(b, p, cap, key, META_TYPE_U8,
                               (PIN_PTT_LAT ? 1u : 0u), 1u);
    case META_UPTIME_TICKS:
        return meta_append_num(b, p, cap, key, META_TYPE_U64,
                               read_clock_ticks(), 8u);
#if APP_MODE == 192
    case META_TX_FORMAT_CAP:
        return meta_append_num(b, p, cap, key, META_TYPE_U16,
                               g_ofdm_pot_cap, 2u);
#endif
    default:
        return 0u;
    }
}

static const uint16_t k_all_meta_keys[] = {
    META_FW_NAME, META_FW_VERSION, META_HW_BOARD, META_HW_MCU, META_HW_FCY_HZ,
    META_MODE_NAME, META_MODULATION, META_FRAMING, META_BIT_RATE,
    META_SYMBOL_RATE, META_CARRIER_HZ, META_OCC_BW_HZ, META_MAX_DATAGRAM,
    META_NINO_MODE, META_SWITCHES, META_TX_PTT, META_UPTIME_TICKS,
    META_RX_FREQ_OFFSET, META_TX_KEYUP_MS, META_TX_PREAMBLE_MS,
    META_TX_TAIL_MS, META_TX_PREAMBLE_BITS
#if APP_MODE == 192
    , META_TX_FORMAT_CAP
#endif
};

/* ------------------------------------------------------------------ */
/* Request handlers                                                    */
/* ------------------------------------------------------------------ */

static void enqueue_response(uint8_t type, uint16_t corr_seq,
                             const uint8_t *extra, uint16_t extra_len)
{
    uint16_t p = 0u;
    put16(g_event_payload, &p, corr_seq);
    if (extra_len > 0u) {
        put_bytes(g_event_payload, &p, extra, extra_len);
    }
    (void)evt_put(type, g_event_payload, p);
}

static void handle_set_identity(const wire_msg_t *msg)
{
    uint8_t len;
    uint8_t i;
    uint8_t valid = 1u;
    uint8_t result;
    uint8_t extra;

    if (msg->len < 1u) {
        result = IDENTITY_INVALID;
    } else {
        len = msg->payload[0];
        if (len < 1u || len > 16u || (uint16_t)(1u + len) != msg->len) {
            result = IDENTITY_INVALID;
        } else {
            for (i = 0u; i < len; i++) {
                uint8_t c = msg->payload[1u + i];
                if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '/' || c == '-')) {
                    valid = 0u;
                }
            }
            if (!valid) {
                result = IDENTITY_INVALID;
            } else if (g_has_identity) {
                if (g_identity_len == len &&
                    memcmp(g_identity, msg->payload + 1, len) == 0) {
                    result = IDENTITY_ACCEPTED;
                } else {
                    result = IDENTITY_DIFFERENT;
                }
            } else {
                memcpy(g_identity, msg->payload + 1, len);
                g_identity[len] = 0u;
                g_identity_len = len;
                g_has_identity = 1u;
#if APP_MODE == 192
                {
                    uint32_t seed = m0_crc32_key(g_identity,
                                                 (uint16_t)g_identity_len) ^
                                    (uint32_t)g_clock_ticks ^ 0x9e3779b9ul;
                    m0_adapt_set_identity(&g_ofdm_adapt, seed, g_uptime_ms);
                }
#endif
                result = IDENTITY_ACCEPTED;
            }
        }
    }
    extra = result;
    enqueue_response(MSG_IDENTITY_RESPONSE, msg->seq, &extra, 1u);
}

static void handle_send(const wire_msg_t *msg)
{
    uint32_t tag;
    uint8_t flags;
    uint8_t protocol;
    uint16_t pos = 0u;
    net_addr_t to;
    net_addr_t from;
    uint16_t dlen;
    uint8_t result;
    int8_t addr_idx;
    uint8_t is_new = 0u;
    uint8_t slot;
    uint16_t i;
    uint8_t found = 0u;
    uint8_t resp;

    if (msg->len < 6u) {
        return;
    }
    tag = rd_u32(msg->payload);
    flags = msg->payload[4];
    protocol = msg->payload[5];
    pos = 6u;
    if (!addr_parse(msg->payload, msg->len, &pos, &to)) {
        return;
    }
    if (!addr_parse(msg->payload, msg->len, &pos, &from)) {
        return;
    }
    if (to.kind == 0u || from.kind == 0u || from.kind == 3u) {
        return;
    }
    if ((uint32_t)pos + 2u > msg->len) {
        return;
    }
    dlen = rd_u16(msg->payload + pos);
    pos = (uint16_t)(pos + 2u);
    if ((uint32_t)pos + dlen != msg->len) {
        return;
    }

    if (!g_has_identity) {
        result = SEND_NO_IDENTITY;
    } else if (dlen == 0u || dlen > APP_MAX_DATAGRAM) {
        result = SEND_TOO_LARGE;
#if APP_MODE == 192
    } else if (dlen > ofdm_room_for_destination(&to)) {
        result = SEND_TOO_LARGE;
#endif
    } else if (queue_total_used() >= MAX_QUEUE) {
        result = SEND_QUEUE_FULL;
        if (to.kind == 3u) {
            if (!g_everyone_congestion_full) {
                congestion_set(ADDR_IDX_EVERYONE, 1u);
                (void)emit_congestion(ADDR_IDX_EVERYONE, 0u);
            }
        } else {
            int8_t existing = addr_table_find_by_key(to.key);
            if (existing >= 0 && !g_addrs[existing].congestion_full) {
                congestion_set((uint8_t)existing, 1u);
                (void)emit_congestion((uint8_t)existing, 0u);
            }
        }
    } else {
        addr_idx = -1;
        is_new = 0u;
        if (to.kind == 3u) {
            addr_idx = (int8_t)ADDR_IDX_EVERYONE;
        } else {
            addr_idx = addr_table_find_by_key(to.key);
            if (addr_idx < 0) {
                if (g_addr_count >= MAX_ADDRESSES) {
                    result = SEND_QUEUE_FULL;
                    goto send_refused;
                }
                addr_idx = addr_table_claim(&to, &is_new);
                if (addr_idx < 0) {
                    result = SEND_QUEUE_FULL;
                    goto send_refused;
                }
            }
        }

        for (slot = 0u; slot < MAX_QUEUE; slot++) {
            if (!g_txq[slot].used) {
                found = 1u;
                break;
            }
        }
        if (!found) {
            if (is_new) {
                g_addr_count--;
                g_addrs[g_addr_count].valid = 0u;
            }
            result = SEND_QUEUE_FULL;
            goto send_refused;
        }

        g_txq[slot].used = 1u;
        g_txq[slot].priority = (uint8_t)((flags & 0x01u) ? 1u : 0u);
        g_txq[slot].addr_idx = (uint8_t)addr_idx;
        g_txq[slot].tag = tag;
        g_txq[slot].protocol = protocol;
        g_txq[slot].from = from;
#if APP_MODE == 192
        if (from.key != 0ul) {
            uint8_t ki;
            uint8_t known = 0u;
            for (ki = 0u; ki < g_ofdm_own_key_count; ki++) {
                if (g_ofdm_own_keys[ki] == from.key) {
                    known = 1u;
                    break;
                }
            }
            if (!known && g_ofdm_own_key_count < OFDM_OWN_KEYS_MAX) {
                g_ofdm_own_keys[g_ofdm_own_key_count++] = from.key;
            }
        }
#endif
        g_queue_order++;
        if (g_queue_order == 0ul || g_queue_order == 0xFFFFFFFFul) {
            g_queue_order = 1ul;
        }
        g_txq[slot].order = g_queue_order;
        g_txq[slot].len = dlen;
        for (i = 0u; i < dlen; i++) {
            g_txq[slot].data[i] = msg->payload[pos + i];
        }
        g_outcome_reserve = (uint16_t)(g_outcome_reserve + OUTCOME_RESERVE_BYTES);

        if (is_new) {
            (void)emit_link_state_idx((uint8_t)addr_idx);
        }
        if (queue_total_used() >= MAX_QUEUE &&
            !congestion_get((uint8_t)addr_idx)) {
            congestion_set((uint8_t)addr_idx, 1u);
            (void)emit_congestion((uint8_t)addr_idx, 0u);
        }
        result = SEND_ACCEPTED;
    }

send_refused:
    resp = result;
    enqueue_response(MSG_SEND_RESPONSE, msg->seq, &resp, 1u);
}

static uint16_t cancel_matching(uint32_t tag, uint8_t by_tag,
                                uint8_t target_addr_idx)
{
    uint16_t count = 0u;
    uint8_t i;

    /* Remove in FIFO order. */
    for (;;) {
        uint8_t best = 0xFFu;
        uint32_t best_order = 0xFFFFFFFFul;
        for (i = 0u; i < MAX_QUEUE; i++) {
            if (!g_txq[i].used) {
                continue;
            }
            if (by_tag) {
                if (g_txq[i].tag != tag) {
                    continue;
                }
            } else {
                if (g_txq[i].addr_idx != target_addr_idx) {
                    continue;
                }
            }
            if (g_txq[i].order < best_order) {
                best_order = g_txq[i].order;
                best = i;
            }
        }
        if (best == 0xFFu) {
            break;
        }
        if (!queue_remove(best, 1u, DROP_CANCELLED)) {
            break;
        }
        count++;
    }
    return count;
}

static void handle_cancel_tag(const wire_msg_t *msg)
{
    uint32_t tag;
    uint16_t count = 0u;
    uint8_t extra[2];

    if (msg->len != 4u) {
        return;
    }
    tag = rd_u32(msg->payload);
    if (!g_closing) {
        count = cancel_matching(tag, 1u, 0u);
    }
    wr_u16(extra, count);
    enqueue_response(MSG_CANCEL_RESPONSE, msg->seq, extra, 2u);
}

static void handle_cancel_address(const wire_msg_t *msg)
{
    uint16_t pos = 0u;
    net_addr_t addr;
    uint16_t count = 0u;
    uint8_t addr_idx = 0u;
    uint8_t found = 0u;
    int8_t idx;
    uint8_t extra[2];

    if (!addr_parse(msg->payload, msg->len, &pos, &addr) || pos != msg->len) {
        return;
    }
    if (!g_closing) {
        if (addr.kind == 3u) {
            addr_idx = ADDR_IDX_EVERYONE;
            found = 1u;
        } else {
            idx = addr_table_find_by_key(addr.key);
            if (idx >= 0) {
                addr_idx = (uint8_t)idx;
                found = 1u;
            }
        }
        if (found) {
            count = cancel_matching(0ul, 0u, addr_idx);
        }
    }
    wr_u16(extra, count);
    enqueue_response(MSG_CANCEL_RESPONSE, msg->seq, extra, 2u);
}

static void handle_snapshot(const wire_msg_t *msg)
{
    uint16_t p = 0u;
    uint8_t i;
#if APP_MODE == 192
    put16(g_event_payload, &p, msg->seq);
    put8(g_event_payload, &p, g_addr_count);
    for (i = 0u; i < g_addr_count; i++) {
        ofdm_link_view_t v;
        ofdm_link_state_values(i, &v);
        p = (uint16_t)(p + addr_encode_idx(g_event_payload + p, i));
        put8(g_event_payload, &p, v.flags);
        if ((v.flags & 0x02u) != 0u) {
            put16(g_event_payload, &p, v.format);
        }
        if ((v.flags & 0x04u) != 0u) {
            put32(g_event_payload, &p, v.rate);
        }
        if ((v.flags & 0x08u) != 0u) {
            put32(g_event_payload, &p, v.rec_rate);
        }
        put8(g_event_payload, &p, v.knowledge);
        put32(g_event_payload, &p, v.age_ms);
        put16(g_event_payload, &p, v.datagram_room);
        put16(g_event_payload, &p, v.burst_room);
        if ((v.flags & 0x40u) != 0u) {
            put8(g_event_payload, &p, v.path_state);
        }
    }
#else
    uint8_t flags = 0x01u | 0x02u | 0x04u;

    put16(g_event_payload, &p, msg->seq);
    put8(g_event_payload, &p, g_addr_count);
    for (i = 0u; i < g_addr_count; i++) {
        uint16_t fmt = APP_FORMAT_ID;
        uint32_t rate = APP_RATE_BPS;
        uint8_t know = KNOWLEDGE_CONFIGURED;
        uint8_t f = flags;
        p = (uint16_t)(p + addr_encode_idx(g_event_payload + p, i));
        put8(g_event_payload, &p, f);
        if ((f & 0x02u) != 0u) {
            put16(g_event_payload, &p, fmt);
        }
        if ((f & 0x04u) != 0u) {
            put32(g_event_payload, &p, rate);
        }
        put8(g_event_payload, &p, know);
        put32(g_event_payload, &p, 0ul);
        put16(g_event_payload, &p, APP_MAX_DATAGRAM);
        put16(g_event_payload, &p, APP_MAX_DATAGRAM);
    }
#endif
    (void)evt_put(MSG_SNAPSHOT_RESPONSE, g_event_payload, p);
}

static void handle_meta_get(const wire_msg_t *msg)
{
    uint16_t p = 0u;
    uint16_t count;
    uint16_t items = 0u;
    uint16_t keys_pos;
    uint16_t i;
    uint16_t cap = 560u;

    if (msg->len < 2u) {
        return;
    }
    count = rd_u16(msg->payload);
    if ((uint32_t)2u + (uint32_t)count * 2u != msg->len) {
        return;
    }
    put16(g_event_payload, &p, msg->seq);
    keys_pos = p;
    put16(g_event_payload, &p, 0u); /* item count filled later */

    if (count == 0u) {
        for (i = 0u; i < (uint16_t)(sizeof(k_all_meta_keys) / sizeof(k_all_meta_keys[0])); i++) {
            if (meta_append_key(g_event_payload, &p, cap, k_all_meta_keys[i])) {
                items++;
            }
        }
    } else {
        for (i = 0u; i < count; i++) {
            uint16_t key = rd_u16(msg->payload + 2u + i * 2u);
            if (meta_append_key(g_event_payload, &p, cap, key)) {
                items++;
            }
        }
    }
    wr_u16(g_event_payload + keys_pos, items);
    (void)evt_put(MSG_META_LIST, g_event_payload, p);
}

static void handle_set_config(const wire_msg_t *msg)
{
    uint16_t pos = 0u;
    uint16_t count;
    uint16_t i;
    uint16_t new_keyup = g_tx_keyup_ms;
    uint16_t new_tail = g_tx_tail_ms;
#if APP_HAS_PREAMBLE
    uint16_t new_preamble = g_tx_preamble_ms;
#endif
    uint8_t result = CONFIG_ACCEPTED;

    if (msg->len < 2u) {
        result = CONFIG_INVALID;
    } else {
        count = rd_u16(msg->payload);
        pos = 2u;
        for (i = 0u; i < count; i++) {
            uint16_t key;
            uint16_t vlen;
            uint16_t value;
            if ((uint32_t)pos + 4u > msg->len) {
                result = CONFIG_INVALID;
                break;
            }
            key = rd_u16(msg->payload + pos);
            vlen = rd_u16(msg->payload + pos + 2u);
            pos = (uint16_t)(pos + 4u);
            if ((uint32_t)pos + vlen > msg->len) {
                result = CONFIG_INVALID;
                break;
            }
            if (key == META_TX_KEYUP_MS || key == META_TX_TAIL_MS ||
                key == META_TX_PREAMBLE_MS) {
                if (vlen != 2u) {
                    result = CONFIG_INVALID;
                    break;
                }
                value = rd_u16(msg->payload + pos);
                if (value > TX_TIMING_MAX_MS) {
                    result = CONFIG_INVALID;
                    break;
                }
                if (key == META_TX_KEYUP_MS) {
                    new_keyup = value;
                } else if (key == META_TX_TAIL_MS) {
                    new_tail = value;
                } else {
#if APP_HAS_PREAMBLE
                    new_preamble = value;
#else
                    result = CONFIG_UNSUPPORTED;
                    break;
#endif
                }
            } else {
                result = CONFIG_UNSUPPORTED;
                break;
            }
            pos = (uint16_t)(pos + vlen);
        }
        if (result == CONFIG_ACCEPTED && pos != msg->len) {
            result = CONFIG_INVALID;
        }
    }
    if (result == CONFIG_ACCEPTED) {
        g_tx_keyup_ms = new_keyup;
        g_tx_tail_ms = new_tail;
#if APP_HAS_PREAMBLE
        g_tx_preamble_ms = new_preamble;
#endif
    }
    enqueue_response(MSG_CONFIG_RESPONSE, msg->seq, &result, 1u);
}

static void drop_all_queued(uint8_t reason)
{
    for (;;) {
        uint8_t best = 0xFFu;
        uint32_t best_order = 0xFFFFFFFFul;
        uint8_t i;
        for (i = 0u; i < MAX_QUEUE; i++) {
            if (g_txq[i].used && g_txq[i].order < best_order) {
                best_order = g_txq[i].order;
                best = i;
            }
        }
        if (best == 0xFFu) {
            break;
        }
        if (!queue_remove(best, 1u, reason)) {
            break;
        }
    }
}

static void handle_close(const wire_msg_t *msg)
{
    if (msg->len != 0u) {
        return;
    }
    if (g_closing) {
        return;
    }
    g_closing = 1u;
    g_close_queued = 0u;
    /* Drop every queued datagram in FIFO order while still connected. */
    drop_all_queued(DROP_LINK_CLOSED);
}

static void handle_enter_bootloader(const wire_msg_t *msg)
{
    if (msg->len != 0u) {
        return;
    }
    while (g_utx_head != g_utx_tail || !U1STAbits.TRMT) {
        ClrWdt();
    }
    board_enter_stock_bootloader();
}

static void host_handle_reliable(const wire_msg_t *msg)
{
    if (g_closing && msg->type != MSG_CLOSE) {
        return;
    }
    switch (msg->type) {
    case MSG_SET_IDENTITY:
        handle_set_identity(msg);
        break;
    case MSG_SEND:
        handle_send(msg);
        break;
    case MSG_CANCEL_TAG:
        handle_cancel_tag(msg);
        break;
    case MSG_CANCEL_ADDRESS:
        handle_cancel_address(msg);
        break;
    case MSG_SNAPSHOT:
        if (msg->len == 0u) {
            handle_snapshot(msg);
        }
        break;
    case MSG_META_GET:
        if ((g_protocol_features & FEAT_METADATA) != 0ul) {
            handle_meta_get(msg);
        }
        break;
    case MSG_SET_CONFIG:
        if ((g_protocol_features & FEAT_MANAGEMENT_CONFIG) != 0ul) {
            handle_set_config(msg);
        }
        break;
    case MSG_CLOSE:
        handle_close(msg);
        break;
    case MSG_ENTER_BOOTLOADER:
        if ((g_protocol_features & FEAT_PROFILE_EXTENSIONS) != 0ul) {
            handle_enter_bootloader(msg);
        }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Wire receive path                                                   */
/* ------------------------------------------------------------------ */

static void host_handle_message(const wire_msg_t *msg)
{
    uint16_t p;
    uint8_t busy;

    if (msg->type == MSG_HELLO) {
        g_last_host_ms = g_ms_ticks;
        (void)host_start_session(msg->payload, msg->len);
        return;
    }
    if (msg->type == MSG_PING) {
        uint8_t pl[12];
        if (g_session_active && msg->len == 4u) {
            g_last_host_ms = g_ms_ticks;
            wr_u32(pl, rd_u32(msg->payload));
            wr_u64(pl + 4, read_clock_ticks());
            send_wire_unsequenced(MSG_PONG, pl, 12u);
        }
        return;
    }
    if (msg->type == MSG_ACK) {
        if (!g_session_active) {
            return;
        }
        g_last_host_ms = g_ms_ticks;
        if (g_modem_waiting_ack && msg->ack == g_modem_wait_seq) {
            g_modem_waiting_ack = 0u;
            if (g_modem_out_type == MSG_CLOSED && g_closing) {
                /* Closed was acknowledged: raise nothing more in this session. */
                g_session_active = 0u;
                g_closing = 0u;
                g_close_queued = 0u;
                g_modem_out_len = 0u;
                evt_clear();
            }
        }
        return;
    }
    if (msg->type == MSG_PONG || msg->type == MSG_HELLO_ACK ||
        msg->type == MSG_ERROR) {
        return;
    }

    if (!g_session_active) {
        return;
    }
    g_last_host_ms = g_ms_ticks;
    if (msg->seq == 0u) {
        return;
    }
    if (msg->seq == g_host_seq_expected) {
        if (g_closing && msg->type != MSG_CLOSE) {
            /* Do not accept new work while close events are draining. */
            return;
        }
        if ((uint32_t)evt_free() <
            (uint32_t)g_outcome_reserve + (uint32_t)REQUEST_HEADROOM_BYTES) {
            /* Defer: the host retransmits after its ACK timeout. */
            return;
        }
        if (utx_free() < 32u) {
            return;
        }
        send_wire_ack(msg->seq);
        g_host_seq_last_acked = msg->seq;
        g_host_seq_expected++;
        if (g_host_seq_expected == 0u) {
            g_host_seq_expected = 1u;
        }
        host_handle_reliable(msg);
    } else if (msg->seq == g_host_seq_last_acked) {
        if (utx_free() >= 32u) {
            send_wire_ack(msg->seq);
        }
    }
    (void)p;
    (void)busy;
}

static void host_process_decoded(void)
{
    wire_msg_t msg;
    int16_t dlen;

    dlen = wire_cobs_decode(g_cobs_rx, g_cobs_len, g_wire_decoded,
                            sizeof(g_wire_decoded));
    if (dlen < 0) {
        return;
    }
    if (!wire_parse(g_wire_decoded, (uint16_t)dlen, &msg)) {
        return;
    }
    host_handle_message(&msg);
}

static void host_rx_byte(uint8_t b)
{
    static const uint8_t legacy[4] = { 0xC0u, 0x0Du, 0x37u, 0xC0u };

    if (g_rx_in_frame) {
        if (b == 0x00u) {
            if (g_cobs_len == 0u && !g_cobs_overflow) {
                /* Repeated delimiter: still between frames, stay ready. */
                g_legacy_idx = 0u;
            } else {
                if (!g_cobs_overflow) {
                    host_process_decoded();
                }
                g_rx_in_frame = 0u;
                g_cobs_len = 0u;
                g_cobs_overflow = 0u;
                g_legacy_idx = 0u;
            }
        } else if (g_cobs_len < sizeof(g_cobs_rx)) {
            g_cobs_rx[g_cobs_len++] = b;
        } else {
            g_cobs_overflow = 1u;
        }
    } else {
        if (b == 0x00u) {
            g_rx_in_frame = 1u;
            g_cobs_len = 0u;
            g_cobs_overflow = 0u;
            g_legacy_idx = 0u;
        } else if (b == legacy[g_legacy_idx]) {
            g_legacy_idx++;
            if (g_legacy_idx == 4u) {
                g_legacy_idx = 0u;
                board_enter_stock_bootloader();
            }
        } else {
            g_legacy_idx = (uint8_t)((b == legacy[0]) ? 1u : 0u);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Host pump, TX queue and radio integration                           */
/* ------------------------------------------------------------------ */

static void host_pump_tx(void)
{
    uint16_t now;
    uint8_t type;
    uint16_t plen;
    uint16_t seq;
    uint16_t flen;
    uint16_t elen;

    if (!g_session_active) {
        return;
    }
    now = g_ms_ticks;

    if (g_modem_waiting_ack) {
        if (time_after16(now, g_modem_retry_at_ms)) {
            if (utx_free() >= g_modem_out_len) {
                (void)utx_write(g_modem_out_buf, g_modem_out_len);
                g_modem_retry_at_ms = (uint16_t)(now + ACK_TIMEOUT_MS);
            }
        }
        return;
    }

    if (g_evt_head == g_evt_tail) {
        return;
    }
    if (utx_free() < WIRE_MAX_ENCODED) {
        return;
    }
    if (!evt_pop(&type, g_event_payload, &plen)) {
        return;
    }
    seq = g_modem_seq_next;
    g_modem_seq_next++;
    if (g_modem_seq_next == 0u) {
        g_modem_seq_next = 1u;
    }
    flen = wire_build(type, seq, 0u, g_event_payload, plen,
                      g_wire_decoded, sizeof(g_wire_decoded));
    if (flen == 0u) {
        return;
    }
    elen = wire_encode_delimited(g_wire_decoded, flen,
                                 g_modem_out_buf, sizeof(g_modem_out_buf));
    if (elen == 0u) {
        return;
    }
    if (!utx_write(g_modem_out_buf, elen)) {
        return;
    }
    g_modem_out_len = elen;
    g_modem_wait_seq = seq;
    g_modem_out_type = type;
    g_modem_waiting_ack = 1u;
    g_modem_retry_at_ms = (uint16_t)(now + ACK_TIMEOUT_MS);
    if (type == MSG_CLOSED) {
        g_close_queued = 1u;
    }
}

static uint16_t pwm_duty_scaled(int32_t sample, int32_t gain_q15)
{
    int32_t dev;

    if (sample >= 0) {
        dev = (sample * gain_q15 + 16384l) >> 15;
    } else {
        dev = -(((-sample) * gain_q15 + 16384l) >> 15);
    }
    if (dev > PWM_PEAK_DEVIATION) {
        dev = PWM_PEAK_DEVIATION;
    } else if (dev < -PWM_PEAK_DEVIATION) {
        dev = -PWM_PEAK_DEVIATION;
    }
    return (uint16_t)((int32_t)BOARD_PWM_MID + dev);
}

static uint32_t ms_to_samples(uint16_t ms)
{
    return ((uint32_t)ms * 576ul) / 10ul;
}

#if APP_MODE == 192
static void ofdm_tx_fill_slot(uint8_t slot, uint16_t symbol_index)
{
    m0_tx_render_symbol(&g_ofdm_work.tx.tx, symbol_index,
                        g_ofdm_work.tx.slots[slot]);
    g_ofdm_tx_slot_symbol[slot] = (uint8_t)symbol_index;
    g_ofdm_tx_slot_ready[slot] = 1u;
}

static void service_ofdm_tx(void)
{
    uint8_t slot;
    uint16_t sym;

    if (!g_ofdm_tx_active || g_tx_state == TX_IDLE) {
        return;
    }
    for (slot = 0u; slot < 2u; slot++) {
        if (!g_ofdm_tx_slot_ready[slot] &&
            g_ofdm_tx_next_symbol < g_ofdm_tx_total_symbols) {
            sym = g_ofdm_tx_next_symbol;
            g_ofdm_tx_next_symbol++;
            ofdm_tx_fill_slot(slot, sym);
        }
    }
}

static uint32_t ofdm_wire_rate_bps(uint8_t format)
{
    return (m0_format_constellation_bits(format) == 2u) ? 2545ul : 1273ul;
}

static uint8_t ofdm_own_key_exists(uint32_t key)
{
    uint8_t i;
    if (key == 0ul) {
        return 0u;
    }
    for (i = 0u; i < g_ofdm_own_key_count; i++) {
        if (g_ofdm_own_keys[i] == key) {
            return 1u;
        }
    }
    return 0u;
}

static void ofdm_queue_report(uint8_t dest, uint8_t recommended,
                              uint8_t failed, uint8_t wanted, uint8_t query)
{
    uint8_t i;
    uint8_t free_idx = 0xFFu;

    if (dest == 0u || dest > 63u || recommended < 192u ||
        recommended > 198u) {
        return;
    }
    if (failed != 0u && query == 0u) {
        pulse_crc_led_second();
    }
    for (i = 0u; i < 2u; i++) {
        if (g_ofdm_reports[i].pending) {
            if (g_ofdm_reports[i].dest == dest) {
                g_ofdm_reports[i].recommended = recommended;
                g_ofdm_reports[i].failed = failed;
                g_ofdm_reports[i].wanted = wanted;
                g_ofdm_reports[i].query = query;
                return;
            }
        } else if (free_idx == 0xFFu) {
            free_idx = i;
        }
    }
    if (free_idx != 0xFFu) {
        g_ofdm_reports[free_idx].pending = 1u;
        g_ofdm_reports[free_idx].dest = dest;
        g_ofdm_reports[free_idx].recommended = recommended;
        g_ofdm_reports[free_idx].failed = failed;
        g_ofdm_reports[free_idx].wanted = wanted;
        g_ofdm_reports[free_idx].query = query;
    }
}

static void ofdm_queue_announcement(uint8_t dest, uint32_t from_key)
{
    uint8_t i;
    uint8_t free_idx = 0xFFu;

    if (dest == 0u || dest > 63u || from_key == 0ul) {
        return;
    }
    for (i = 0u; i < 2u; i++) {
        if (g_ofdm_announce[i].pending) {
            if (g_ofdm_announce[i].dest == dest) {
                g_ofdm_announce[i].from_key = from_key;
                return;
            }
        } else if (free_idx == 0xFFu) {
            free_idx = i;
        }
    }
    if (free_idx != 0xFFu) {
        g_ofdm_announce[free_idx].pending = 1u;
        g_ofdm_announce[free_idx].dest = dest;
        g_ofdm_announce[free_idx].from_key = from_key;
    }
}

static void ofdm_queue_ident(uint8_t clash, uint8_t number, uint32_t id)
{
    if (g_ofdm_ident.pending && g_ofdm_ident.clash && !clash) {
        return;
    }
    g_ofdm_ident.pending = 1u;
    g_ofdm_ident.clash = clash;
    if (clash != 0u) {
        g_ofdm_ident.clash_number = number;
        g_ofdm_ident.clash_id = id;
    }
}

static void ofdm_rx_frame_callback(void *user, uint32_t from_key,
                                   uint32_t for_key, uint8_t has_for,
                                   uint8_t protocol, uint8_t addressing,
                                   uint8_t destination,
                                   const uint8_t *datagram,
                                   uint16_t datagram_len)
{
    uint16_t p = 0u;
    uint8_t flags = 0x01u; /* from key is always present */
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    int16_t quality;
#endif

#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    quality = m0_snr_q8_to_centidb(
        m0_rx_path_snr_q8((const m0_rx_t *)user));
    flags |= 0x04u; /* has_quality */
#else
    (void)user;
#endif
    (void)destination;
    if (!g_session_active || g_closing || datagram_len > APP_MAX_DATAGRAM) {
        return;
    }
    if (has_for != 0u) {
        flags |= 0x02u;
    }
    if ((uint32_t)3u + 10u + (flags & 0x02u ? 10u : 5u) +
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
            2u +
#endif
            (uint32_t)datagram_len + g_outcome_reserve > evt_free()) {
        return;
    }
    put8(g_event_payload, &p, flags);
    put8(g_event_payload, &p, protocol);
    put8(g_event_payload, &p, addressing);
    put8(g_event_payload, &p, ADDR_KIND_KEYONLY);
    put32(g_event_payload, &p, from_key);
    if (has_for != 0u) {
        put8(g_event_payload, &p, ADDR_KIND_KEYONLY);
        put32(g_event_payload, &p, for_key);
    }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    put16(g_event_payload, &p, (uint16_t)quality);
#endif
    put16(g_event_payload, &p, datagram_len);
    put_bytes(g_event_payload, &p, datagram, datagram_len);
    if (evt_put(MSG_RECEIVED, g_event_payload, p)) {
        g_rx_packets++;
        pulse_pkt_led();
    }
}

static void ofdm_rx_link_callback(void *user, uint8_t sender,
                                  uint8_t destination, uint8_t flags,
                                  uint8_t recommended_format,
                                  uint16_t capability)
{
    m0_rx_t *rx = (m0_rx_t *)user;
    m0_peer_t *p;
    uint32_t now = g_uptime_ms;
    uint32_t key;
    uint8_t own;
    uint8_t rec;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    m0_tune_t tune;
    uint8_t used_offset = 0u;
#endif

    (void)capability;
    if (sender == 0u || sender > 63u) {
        return;
    }
    (void)m0_adapt_heard_header(&g_ofdm_adapt, sender, now);
    own = m0_adapt_own_station(&g_ofdm_adapt);
    p = m0_adapt_peer(&g_ofdm_adapt, sender, now);
    if (p == NULL) {
        return;
    }
    key = m0_rx_from_key(rx);
    m0_adapt_bind(&g_ofdm_adapt, p, sender, key, now);
    ofdm_clear_gone_key(key);
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    if ((flags & 0x40u) != 0u) {
        p->capability_valid = 1u;
        p->capability = capability;
    }
    if (m0_rx_has_transmit_item(rx) != 0u) {
        uint8_t ti;
        p->transmit_valid = 1u;
        p->transmit_len = rx->transmit_item_len;
        for (ti = 0u; ti < rx->transmit_item_len; ti++) {
            p->transmit_item[ti] = rx->transmit_item[ti];
        }
    }
    if (m0_rx_has_tune_item(rx) != 0u) {
        uint8_t tb = m0_rx_tune_item(rx);
        (void)m0_adapt_tune_decode(tb, &tune);
        used_offset = tune.used;
        m0_adapt_heard_tune(p, tb,
                            (uint8_t)((own != 0u && destination == own) ?
                                      1u : 0u),
                            now);
    }
#endif
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    m0_adapt_heard_decoded(p, rx->format, m0_rx_path_snr_q8(rx), now);
    if (own != 0u && destination == own &&
        m0_adapt_can_tune(p, own, sender, now) != 0u) {
        m0_adapt_drive_heard_decoded(
            p, rx->format, used_offset,
            m0_snr_q8_to_centidb(m0_rx_path_snr_q8(rx)), now);
    }
#else
    m0_adapt_heard_decoded(p, rx->format, m0_rx_snr_q8(rx), now);
#endif
    if (m0_rx_is_announcement(rx) != 0u) {
        pulse_pkt_led_double();
    }
    if (destination == 0u && m0_rx_has_for(rx) != 0u &&
        own != 0u && sender != own &&
        ofdm_own_key_exists(m0_rx_for_key(rx))) {
        ofdm_queue_announcement(sender, m0_rx_for_key(rx));
    }
    if (own != 0u && destination == own) {
        if ((flags & 0x20u) != 0u && recommended_format != 0u) {
            m0_adapt_heard_report(p, recommended_format,
                                  (uint8_t)((flags & 0x10u) ? 1u : 0u), now);
        }
        if ((flags & 0x80u) != 0u) {
            rec = m0_adapt_report_for(p);
            if (rec != 0u) {
                ofdm_queue_report(sender, rec, 0u, 0u, 0u);
            }
        }
    }
    if (m0_adapt_report_drop_due(p)) {
        rec = m0_adapt_report_for(p);
        if (rec != 0u) {
            ofdm_queue_report(sender, rec, 0u, 0u, 0u);
        }
    }
}

static void ofdm_rx_fail_callback(void *user, uint8_t sender,
                                  uint8_t destination, uint8_t format,
                                  uint8_t payload_symbols)
{
    m0_rx_t *rx = (m0_rx_t *)user;
    m0_peer_t *p;
    uint32_t now = g_uptime_ms;
    uint32_t key;
    uint8_t own;
    uint8_t rec;

    (void)payload_symbols;
    pulse_crc_led();
    if (sender == 0u || sender > 63u) {
        return;
    }
    (void)m0_adapt_heard_header(&g_ofdm_adapt, sender, now);
    own = m0_adapt_own_station(&g_ofdm_adapt);
    p = m0_adapt_peer(&g_ofdm_adapt, sender, now);
    if (p == NULL) {
        return;
    }
    key = m0_rx_from_key(rx);
    if (key != 0ul) {
        m0_adapt_bind(&g_ofdm_adapt, p, sender, key, now);
        ofdm_clear_gone_key(key);
    }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    m0_adapt_heard_failed(p, format, m0_rx_path_snr_q8(rx), now);
    if (own != 0u && destination == own &&
        m0_adapt_can_tune(p, own, sender, now) != 0u) {
        m0_adapt_drive_heard_failed(
            p, format,
            m0_snr_q8_to_centidb(m0_rx_path_snr_q8(rx)), now);
    }
#else
    m0_adapt_heard_failed(p, format, m0_rx_snr_q8(rx), now);
#endif
    if (own != 0u && destination != 0u && destination == own) {
        rec = m0_adapt_report_for(p);
        if (rec != 0u) {
            ofdm_queue_report(sender, rec, 1u, 0u, 0u);
        }
    }
}

static void ofdm_rx_header_fail_callback(void *user)
{
    (void)user;
    pulse_crc_led();
}

static void ofdm_rx_report_callback(void *user, uint8_t sender,
                                    uint8_t destination,
                                    uint8_t recommended_format,
                                    uint8_t failed, uint8_t report_wanted,
                                    uint8_t not_held)
{
    m0_peer_t *p;
    uint32_t now = g_uptime_ms;
    uint8_t own;
    uint8_t rec;

    (void)user;
    (void)not_held;
    pulse_pkt_led_double();
    if (sender == 0u || sender > 63u) {
        return;
    }
    (void)m0_adapt_heard_header(&g_ofdm_adapt, sender, now);
    own = m0_adapt_own_station(&g_ofdm_adapt);
    if (own == 0u || destination != own) {
        return;
    }
    p = m0_adapt_peer(&g_ofdm_adapt, sender, now);
    if (p == NULL) {
        return;
    }
    m0_adapt_heard_report(p, recommended_format, failed, now);
    if (report_wanted != 0u) {
        rec = m0_adapt_report_for(p);
        if (rec == 0u) {
            rec = M0_ADAPT_FIRST_FORMAT;
        }
        ofdm_queue_report(sender, rec, 0u, 0u, 0u);
    }
}

static void ofdm_rx_identification_callback(void *user, uint8_t sender,
                                            const uint8_t *callsign,
                                            uint8_t callsign_len,
                                            uint16_t capability,
                                            uint8_t station_id_valid,
                                            uint32_t station_id,
                                            uint8_t clash_valid,
                                            uint8_t clash_number,
                                            uint32_t clash_id)
{
    m0_peer_t *old_peer;
    uint32_t old_key = 0ul;
    uint32_t now = g_uptime_ms;
    uint8_t i;

    (void)user;
    (void)callsign;
    (void)callsign_len;
    (void)capability;
    pulse_pkt_led_double();
    if (sender == 0u || sender > 63u) {
        return;
    }
    old_peer = m0_adapt_find_station(&g_ofdm_adapt, sender, now);
    if (old_peer != NULL && old_peer->addr_known) {
        old_key = old_peer->addr_key;
    }
    m0_adapt_heard_identification(&g_ofdm_adapt, sender, station_id_valid,
                                  station_id, clash_valid, clash_number,
                                  clash_id, now);
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    {
        m0_peer_t *p = m0_adapt_find_station(&g_ofdm_adapt, sender, now);
        m0_rx_t *irx = (m0_rx_t *)user;
        if (p != NULL) {
            p->capability_valid = 1u;
            p->capability = capability;
            if (m0_rx_has_transmit_item(irx) != 0u) {
                uint8_t ti;
                p->transmit_valid = 1u;
                p->transmit_len = irx->transmit_item_len;
                for (ti = 0u; ti < irx->transmit_item_len; ti++) {
                    p->transmit_item[ti] = irx->transmit_item[ti];
                }
            }
            if (m0_rx_has_tune_item(irx) != 0u) {
                m0_adapt_heard_tune(p, m0_rx_tune_item(irx), 0u, now);
            }
        }
    }
#endif
    if (old_key != 0ul &&
        m0_adapt_find_key(&g_ofdm_adapt, old_key, now) == NULL) {
        for (i = 0u; i < g_addr_count; i++) {
            if (g_addrs[i].valid && g_addrs[i].key == old_key) {
                g_addrs[i].link_gone = 1u;
                g_addrs[i].link_sent = 0u;
            }
        }
    }
}

static void ofdm_rx_configure(void)
{
    m0_rx_init(&g_ofdm_work.rx, ofdm_rx_frame_callback, &g_ofdm_work.rx);
    m0_rx_set_link_callback(&g_ofdm_work.rx, ofdm_rx_link_callback);
    m0_rx_set_report_callback(&g_ofdm_work.rx, ofdm_rx_report_callback);
    m0_rx_set_fail_callback(&g_ofdm_work.rx, ofdm_rx_fail_callback);
    m0_rx_set_header_fail_callback(&g_ofdm_work.rx,
                                   ofdm_rx_header_fail_callback);
    m0_rx_set_identification_callback(&g_ofdm_work.rx,
                                      ofdm_rx_identification_callback);
}

static void ofdm_tx_begin_symbols(uint16_t total_symbols)
{
    g_ofdm_rx_ready = 0u;
    g_ofdm_tx_total_symbols = total_symbols;
    g_ofdm_tx_next_symbol = 2u;
    g_ofdm_tx_cur_symbol = 0u;
    g_ofdm_tx_slot_ready[0] = 0u;
    g_ofdm_tx_slot_ready[1] = 0u;
    g_ofdm_tx_slot_symbol[0] = 0u;
    g_ofdm_tx_slot_symbol[1] = 0u;
    ofdm_tx_fill_slot(0u, 0u);
    ofdm_tx_fill_slot(1u, 1u);
    g_ofdm_tx_cur_slot = 0u;
    g_ofdm_tx_next_slot = 1u;
    g_ofdm_tx_sample_pos = 0u;
    g_ofdm_tx_phase = 0u;
    g_ofdm_tx_active = 1u;
    g_ofdm_tx_underruns = 0ul;
}

static void ofdm_start_internal_common(uint16_t format, uint32_t rate,
                                       uint8_t kind)
{
    g_tx_count = ms_to_samples(g_tx_keyup_ms);
    g_tx_tail_samples = ms_to_samples(g_tx_tail_ms);
    g_tx_audio_start_tick = 0ul;
    g_tx_audio_end_tick = 0ul;
    g_tx_active.active = 1u;
    g_tx_active.priority = 1u;
    g_tx_active.addr_idx = ADDR_IDX_EVERYONE;
    g_tx_active.tag = 0ul;
    g_tx_active.burst = 0ul;
    g_tx_active.internal_report = kind;
    g_tx_active.format = format;
    g_tx_active.rate_bps = rate;
    PIN_PTT_LAT = 1;
    g_tx_state = TX_DELAY;
}

static uint8_t ofdm_start_report_tx(void)
{
    uint8_t i;

    for (i = 0u; i < 2u; i++) {
        ofdm_report_req_t req;
        if (!g_ofdm_reports[i].pending) {
            continue;
        }
        req = g_ofdm_reports[i];
        g_ofdm_reports[i].pending = 0u;
        if (m0_tx_prepare_report(&g_ofdm_work.tx.tx,
                                 m0_adapt_own_station(&g_ofdm_adapt),
                                 req.dest, req.recommended, req.failed,
                                 req.wanted, 0u) != 0) {
            continue;
        }
        ofdm_tx_begin_symbols((uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                         M0_OFDM_TRAINING_SYMBOLS +
                                         M0_OFDM_HEADER_SYMBOLS));
        if (req.query != 0u) {
            m0_peer_t *p = m0_adapt_peer(&g_ofdm_adapt, req.dest,
                                         g_uptime_ms);
            if (p != NULL) {
                m0_adapt_query_sent(&g_ofdm_adapt, p, g_uptime_ms);
            }
        }
        ofdm_start_internal_common(req.recommended,
                                   ofdm_wire_rate_bps(req.recommended), 1u);
        return 1u;
    }
    return 0u;
}

static uint8_t ofdm_start_ident_tx(void)
{
    uint8_t burst_number;
    uint8_t clash_valid = 0u;
    uint8_t clash_number = 0u;
    uint32_t clash_id = 0ul;
    uint32_t now = g_uptime_ms;
    uint8_t own;

    if (!g_ofdm_ident.pending || !g_has_identity ||
        g_identity_len < 1u || g_identity_len > 16u) {
        if (g_ofdm_ident.pending && !g_has_identity) {
            g_ofdm_ident.pending = 0u;
        }
        return 0u;
    }
    own = m0_adapt_own_station(&g_ofdm_adapt);
    if (own == 0u) {
        return 0u;
    }
    if (g_ofdm_ident.clash != 0u) {
        if (m0_adapt_clash_pending(&g_ofdm_adapt, now, &clash_number,
                                   &clash_id) != 0u) {
            clash_valid = 1u;
        } else if (!m0_adapt_ident_due(&g_ofdm_adapt, now)) {
            g_ofdm_ident.pending = 0u;
            return 0u;
        }
    }
    burst_number = (uint8_t)((g_burst_counter + 1ul) & 15ul);
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    if (m0_tx_prepare_identification_ex(&g_ofdm_work.tx.tx, own,
                                        burst_number, g_identity,
                                        g_identity_len,
                                        M0_OFDM_IDENT_CAPABILITY_WORD, 1u,
                                        m0_adapt_own_id(&g_ofdm_adapt),
                                        clash_valid, clash_number,
                                        clash_id,
                                        g_ofdm_transmit_item) != 0) {
#else
    if (m0_tx_prepare_identification(&g_ofdm_work.tx.tx, own,
                                     burst_number, g_identity,
                                     g_identity_len, 0u, 1u,
                                     m0_adapt_own_id(&g_ofdm_adapt),
                                     clash_valid, clash_number,
                                     clash_id) != 0) {
#endif
        g_ofdm_ident.pending = 0u;
        return 0u;
    }
    g_burst_counter++;
    g_ofdm_ident.pending = 0u;
    if (clash_valid != 0u) {
        m0_adapt_clash_sent(&g_ofdm_adapt, now);
    } else {
        m0_adapt_mark_identified(&g_ofdm_adapt, now);
    }
    ofdm_tx_begin_symbols((uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                     M0_OFDM_TRAINING_SYMBOLS +
                                     M0_OFDM_HEADER_SYMBOLS +
                                     g_ofdm_work.tx.tx.payload_symbols));
    ofdm_start_internal_common(M0_OFDM_FORMAT, APP_RATE_BPS, 2u);
    return 1u;
}

static uint8_t ofdm_start_announce_tx(void)
{
    uint8_t i;

    for (i = 0u; i < 2u; i++) {
        ofdm_announce_req_t req;
        m0_peer_t *p;
        m0_prelude_t prelude;
        uint8_t format = M0_OFDM_FORMAT;
        uint8_t f;
        uint8_t prepared = 0u;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
        uint8_t tune_byte = 0u;
        uint8_t tune_due = 0u;
#endif

        if (!g_ofdm_announce[i].pending) {
            continue;
        }
        req = g_ofdm_announce[i];
        g_ofdm_announce[i].pending = 0u;
        memset(&prelude, 0, sizeof(prelude));
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
        prelude.has_transmit = 1u;
        memcpy(prelude.transmit_item, g_ofdm_transmit_item, 6u);
#endif
        p = m0_adapt_find_station(&g_ofdm_adapt, req.dest, g_uptime_ms);
        if (p == NULL) {
            p = m0_adapt_peer(&g_ofdm_adapt, req.dest, g_uptime_ms);
        }
        if (p != NULL && p->station == req.dest) {
            uint8_t wanted;
            uint8_t rec;
            format = m0_adapt_choose(p, g_uptime_ms, &wanted);
            if (format > g_ofdm_pot_cap) {
                format = g_ofdm_pot_cap;
            }
            rec = m0_adapt_report_for(p);
            if (rec != 0u) {
                prelude.has_recommended = 1u;
                prelude.recommended_format = rec;
            }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
            if (m0_adapt_tune_for(p,
                                  m0_adapt_own_station(&g_ofdm_adapt),
                                  req.dest, format, 0u, g_uptime_ms,
                                  &tune_byte) != 0u) {
                prelude.has_tune = 1u;
                prelude.tune_item = tune_byte;
                tune_due = 1u;
            }
#endif
        }
        f = format;
        for (;;) {
            if (m0_tx_prepare_announcement(&g_ofdm_work.tx.tx, f,
                                           m0_adapt_own_station(&g_ofdm_adapt),
                                           req.dest,
                                           (uint8_t)((g_burst_counter + 1ul) & 15ul),
                                           req.from_key, &prelude,
                                           0u) == 0) {
                prepared = 1u;
                break;
            }
            if (f == M0_OFDM_FORMAT) {
                break;
            }
            f--;
        }
        if (!prepared) {
            continue;
        }
        g_burst_counter++;
        if (p != NULL && p->station == req.dest) {
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
            if (tune_due != 0u &&
                g_ofdm_work.tx.tx.tune_included != 0u) {
                m0_adapt_tune_sent(p, tune_byte, g_uptime_ms);
            }
#endif
            m0_adapt_sent(p, 0u,
                          (uint16_t)((M0_OFDM_LEAD_SYMBOLS +
                                      M0_OFDM_TRAINING_SYMBOLS +
                                      M0_OFDM_HEADER_SYMBOLS +
                                      g_ofdm_work.tx.tx.payload_symbols) * 44u),
                          g_uptime_ms);
        }
        ofdm_tx_begin_symbols((uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                         M0_OFDM_TRAINING_SYMBOLS +
                                         M0_OFDM_HEADER_SYMBOLS +
                                         g_ofdm_work.tx.tx.payload_symbols));
        ofdm_start_internal_common(f, ofdm_wire_rate_bps(f), 3u);
        return 1u;
    }
    return 0u;
}

static void service_ofdm_pot(void)
{
    uint32_t now = g_uptime_ms;
    uint8_t tx_busy;

    if (g_ofdm_pot_inflight != 0u) {
        return;
    }
    if (g_ofdm_pot_new != 0u) {
        uint16_t raw = g_ofdm_pot_raw;
        g_ofdm_pot_new = 0u;
        g_ofdm_pot_sum += raw;
        g_ofdm_pot_samples++;
        g_ofdm_pot_next_ms = now + 20ul;
        if (g_ofdm_pot_samples >= 8u) {
            uint32_t avg = g_ofdm_pot_sum / g_ofdm_pot_samples;
            uint8_t band = (uint8_t)((avg * 7ul) / 4096ul);
            if (band > 6u) {
                band = 6u;
            }
            g_ofdm_pot_sum = 0ul;
            g_ofdm_pot_samples = 0u;
            if (!g_ofdm_pot_valid) {
                g_ofdm_pot_valid = 1u;
                g_ofdm_pot_band = band;
            } else {
                uint32_t lower = ((uint32_t)g_ofdm_pot_band * 4096ul) / 7ul;
                uint32_t upper = ((uint32_t)(g_ofdm_pot_band + 1u) * 4096ul) / 7ul;
                if (band > g_ofdm_pot_band && avg >= upper + 64ul) {
                    g_ofdm_pot_band++;
                } else if (band < g_ofdm_pot_band &&
                           avg + 64ul <= lower) {
                    g_ofdm_pot_band--;
                }
            }
            g_ofdm_pot_cap = (uint8_t)(M0_ADAPT_FIRST_FORMAT +
                                       g_ofdm_pot_band);
        }
        return;
    }
    if (now < g_ofdm_pot_next_ms) {
        return;
    }
    tx_busy = (uint8_t)((g_tx_state != TX_IDLE || g_tx_active.active) ? 1u : 0u);
    if (tx_busy != 0u ||
        (g_ofdm_work.rx.state == 0u && g_ofdm_rx_energy < 512u)) {
        AD1CHS0bits.CH0SA = 1;
        g_ofdm_pot_inflight = 1u;
    }
}

static void service_ofdm_adapt(void)
{
    uint32_t now = g_uptime_ms;
    uint8_t i;
    uint8_t own = m0_adapt_own_station(&g_ofdm_adapt);

    if (own != 0u) {
        uint8_t cnum;
        uint32_t cid;
        if (!g_ofdm_ident.pending &&
            m0_adapt_clash_pending(&g_ofdm_adapt, now, &cnum, &cid)) {
            ofdm_queue_ident(1u, cnum, cid);
        }
        for (i = 0u; i < M0_ADAPT_PEERS; i++) {
            m0_peer_t *p = &g_ofdm_adapt.peer[i];
            if (!p->used || p->station == 0u) {
                continue;
            }
            if (m0_adapt_query_due(&g_ofdm_adapt, p, now)) {
                uint8_t rec = m0_adapt_report_for(p);
                if (rec == 0u) {
                    rec = M0_ADAPT_FIRST_FORMAT;
                }
                ofdm_queue_report(p->station, rec, 0u, 1u, 1u);
            }
        }
    }
    if (g_session_active && !g_closing) {
        for (i = 0u; i < g_addr_count; i++) {
            ofdm_link_view_t v;
            if (!g_addrs[i].valid) {
                continue;
            }
            ofdm_link_state_values(i, &v);
            if (!g_addrs[i].link_sent ||
                g_addrs[i].link_located !=
                    (uint8_t)((v.flags & 0x01u) ? 1u : 0u) ||
                g_addrs[i].link_gone !=
                    (uint8_t)((v.flags & 0x10u) ? 1u : 0u) ||
                g_addrs[i].link_format != v.format ||
                g_addrs[i].link_rate != v.rate ||
                g_addrs[i].link_rec_rate != v.rec_rate ||
                g_addrs[i].link_room != v.datagram_room ||
                g_addrs[i].link_burst_room != v.burst_room ||
                g_addrs[i].link_knowledge != v.knowledge ||
                g_addrs[i].link_path_state != v.path_state) {
                if (!emit_link_state_idx(i)) {
                    break;
                }
            }
        }
    }
}

static void service_ofdm_rx(void)
{
    uint16_t budget = 256u;
    uint32_t sum_abs = 0ul;
    uint16_t count = 0u;
    uint8_t tx_busy;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    uint8_t rx_busy;
#endif

    tx_busy = (uint8_t)((g_tx_state != TX_IDLE || g_tx_active.active) ? 1u : 0u);
    if (!tx_busy && g_ofdm_rx_ready == 0u) {
        ofdm_rx_configure();
        g_ofdm_rx_ready = 1u;
    }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    rx_busy = m0_rx_busy(&g_ofdm_work.rx);
#endif
    while (budget-- > 0u && g_psk_adc_tail != g_psk_adc_head) {
        int16_t sample = g_psk_adc_ring[g_psk_adc_tail];
        g_psk_adc_tail++;
        if (g_psk_adc_tail >= PSK_ADC_RING_SIZE) {
            g_psk_adc_tail = 0u;
        }
        sum_abs += (uint32_t)(sample < 0 ? -(int32_t)sample : sample);
        count++;
        if (g_ofdm_rx_ready != 0u && tx_busy == 0u
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
            && rx_busy == 0u
#endif
            ) {
            m0_rx_push_sample(&g_ofdm_work.rx, sample);
        }
    }
    if (count > 0u) {
        uint32_t e = sum_abs / count;
        if (e > 65535ul) {
            e = 65535ul;
        }
        g_ofdm_rx_energy = (uint16_t)e;
    }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    if (g_ofdm_rx_ready != 0u && tx_busy == 0u && rx_busy != 0u) {
        m0_rx_service(&g_ofdm_work.rx, 8u);
    }
#endif
}
#endif

static void tx_kickoff(void)
{
    uint8_t slot = 0xFFu;
    uint32_t best_order = 0xFFFFFFFFul;
    uint8_t i;
    uint8_t want_priority;
    uint16_t flen;
    uint16_t work_len;
    uint16_t j;
    int32_t nbits;
    uint8_t addr_idx;
    uint32_t tag;
    uint8_t priority;

    if (!g_session_active || g_closing || g_tx_active.active ||
        g_tx_state != TX_IDLE || g_tx_abort) {
        return;
    }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    if (m0_rx_busy(&g_ofdm_work.rx) != 0u) {
        return;
    }
#endif
#if APP_MODE == 192
    if (ofdm_start_report_tx()) {
        return;
    }
    if (g_ofdm_ident.pending && ofdm_start_ident_tx()) {
        return;
    }
    if (m0_adapt_ident_due(&g_ofdm_adapt, g_uptime_ms) &&
        (queue_total_used() > 0u || g_ofdm_announce[0].pending ||
         g_ofdm_announce[1].pending)) {
        ofdm_queue_ident(0u, 0u, 0ul);
        if (ofdm_start_ident_tx()) {
            return;
        }
    }
    if (ofdm_start_announce_tx()) {
        return;
    }
#endif
    if (queue_total_used() == 0u) {
        return;
    }
    for (want_priority = 1u;; want_priority--) {
        for (i = 0u; i < MAX_QUEUE; i++) {
            if (g_txq[i].used && g_txq[i].priority == want_priority &&
                g_txq[i].order < best_order) {
#if APP_MODE == 192
                if (g_txq[i].addr_idx != ADDR_IDX_EVERYONE) {
                    m0_peer_t *qp = m0_adapt_find_key(
                        &g_ofdm_adapt, g_addrs[g_txq[i].addr_idx].key,
                        g_uptime_ms);
                    if (qp != NULL && m0_adapt_query_blocks(qp)) {
                        continue;
                    }
                }
#endif
                best_order = g_txq[i].order;
                slot = i;
            }
        }
        if (slot != 0xFFu || want_priority == 0u) {
            break;
        }
    }
    if (slot == 0xFFu) {
        return;
    }
    addr_idx = g_txq[slot].addr_idx;
    tag = g_txq[slot].tag;
    priority = g_txq[slot].priority;
    work_len = g_txq[slot].len;
#if APP_MODE == 192
    {
        uint32_t from_key;
        uint32_t to_key = 0ul;
        uint8_t burst_number;
        uint8_t format = M0_OFDM_FORMAT;
        uint8_t destination = 0u;
        uint8_t report_wanted = 0u;
        uint8_t have_prelude = 0u;
        uint8_t rec = 0u;
        uint8_t prepared = 0u;
        m0_prelude_t prelude;
        m0_peer_t *peer = NULL;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
        uint8_t drive_offset = 0u;
        uint8_t drive_trial = 0u;
        uint8_t tune_due = 0u;
        uint8_t tune_byte = 0u;
#endif

        uint8_t sender = m0_adapt_own_station(&g_ofdm_adapt);
        memset(&prelude, 0, sizeof(prelude));
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
        prelude.has_transmit = 1u;
        memcpy(prelude.transmit_item, g_ofdm_transmit_item, 6u);
#endif
        from_key = g_txq[slot].from.key;
        burst_number = (uint8_t)((g_burst_counter + 1ul) & 15ul);
        if (addr_idx != ADDR_IDX_EVERYONE) {
            to_key = g_addrs[addr_idx].key;
            peer = m0_adapt_find_key(&g_ofdm_adapt, to_key, g_uptime_ms);
            if (peer == NULL) {
                peer = m0_adapt_ensure_key(&g_ofdm_adapt, to_key,
                                           g_uptime_ms);
            }
            if (peer != NULL && peer->station != 0u) {
                destination = peer->station;
                format = m0_adapt_choose(peer, g_uptime_ms,
                                         &report_wanted);
                if (format > g_ofdm_pot_cap) {
                    format = g_ofdm_pot_cap;
                }
                rec = m0_adapt_report_for(peer);
                prelude.report_wanted = report_wanted;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
                if (report_wanted != 0u) {
                    prelude.has_capability = 1u;
                    prelude.capability = M0_OFDM_CAPABILITY_WORD;
                }
#endif
                if (rec != 0u) {
                    prelude.has_recommended = 1u;
                    prelude.recommended_format = rec;
                }
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
                drive_offset = m0_adapt_drive_choose(peer, format,
                                                     g_uptime_ms,
                                                     &drive_trial);
                if (drive_trial != 0u &&
                    m0_adapt_tune_for(peer, sender, destination,
                                      format, drive_offset, g_uptime_ms,
                                      &tune_byte) != 0u) {
                    uint8_t saved_wanted = prelude.report_wanted;
                    uint8_t saved_cap = prelude.has_capability;
                    uint8_t trial_ok = 0u;

                    prelude.report_wanted = 0u;
                    prelude.has_capability = 0u;
                    prelude.has_transmit = 0u;
                    prelude.has_tune = 1u;
                    prelude.tune_item = tune_byte;
                    if (m0_tx_prepare_announcement(
                            &g_ofdm_work.tx.tx, format, sender,
                            destination, burst_number, from_key,
                            &prelude, 0u) == 0 &&
                        g_ofdm_work.tx.tx.payload_symbols <= 8u &&
                        g_ofdm_work.tx.tx.tune_included != 0u) {
                        trial_ok = 1u;
                    } else {
                        prelude.has_tune = 0u;
                        prelude.has_transmit = 1u;
                        prelude.report_wanted = saved_wanted;
                        prelude.has_capability = saved_cap;
                        if (drive_offset > 0u) {
                            drive_offset--;
                        }
                        drive_trial = 0u;
                    }
                    if (trial_ok != 0u) {
                        m0_tx_set_drive_offset(&g_ofdm_work.tx.tx,
                                               drive_offset);
                        m0_adapt_tune_sent(peer, tune_byte,
                                           g_uptime_ms);
                        m0_adapt_drive_sent(peer, format,
                                            drive_offset, 1u,
                                            g_uptime_ms);
                        g_burst_counter++;
                        ofdm_tx_begin_symbols((uint16_t)(
                            M0_OFDM_LEAD_SYMBOLS +
                            M0_OFDM_TRAINING_SYMBOLS +
                            M0_OFDM_HEADER_SYMBOLS +
                            g_ofdm_work.tx.tx.payload_symbols));
                        ofdm_start_internal_common(
                            format, ofdm_wire_rate_bps(format), 3u);
                        return;
                    }
                } else if (drive_trial != 0u && drive_offset > 0u) {
                    drive_offset--;
                    drive_trial = 0u;
                }
                if (m0_adapt_tune_for(peer, sender, destination,
                                      format, drive_offset, g_uptime_ms,
                                      &tune_byte) != 0u) {
                    prelude.has_tune = 1u;
                    prelude.tune_item = tune_byte;
                    tune_due = 1u;
                }
#endif
                have_prelude = 1u;
                to_key = 0ul;
            }
        }
        if (have_prelude) {
            uint8_t f = format;
            for (;;) {
                if (m0_tx_prepare_ex(&g_ofdm_work.tx.tx, f,
                                     sender, destination,
                                     burst_number, from_key, to_key,
                                     g_txq[slot].protocol, &prelude,
                                     g_txq[slot].data, work_len, 0u) == 0) {
                    format = f;
                    prepared = 1u;
                    break;
                }
                if (f == M0_OFDM_FORMAT) {
                    break;
                }
                f--;
            }
        } else {
            if (m0_tx_prepare_ex(&g_ofdm_work.tx.tx, format,
                                 sender, destination,
                                 burst_number, from_key, to_key,
                                 g_txq[slot].protocol, NULL,
                                 g_txq[slot].data, work_len, 0u) == 0) {
                prepared = 1u;
            }
        }
        if (!prepared) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
        if (peer != NULL && destination != 0u) {
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
            m0_tx_set_drive_offset(&g_ofdm_work.tx.tx, drive_offset);
            if (tune_due != 0u &&
                g_ofdm_work.tx.tx.tune_included != 0u) {
                m0_adapt_tune_sent(peer, tune_byte, g_uptime_ms);
            }
            m0_adapt_drive_sent(peer, format, drive_offset, 0u,
                                g_uptime_ms);
#endif
            m0_adapt_sent(peer, have_prelude ? report_wanted : 0u,
                          (uint16_t)((M0_OFDM_LEAD_SYMBOLS +
                                      M0_OFDM_TRAINING_SYMBOLS +
                                      M0_OFDM_HEADER_SYMBOLS +
                                      g_ofdm_work.tx.tx.payload_symbols) * 44u),
                          g_uptime_ms);
        }
        ofdm_tx_begin_symbols((uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                         M0_OFDM_TRAINING_SYMBOLS +
                                         M0_OFDM_HEADER_SYMBOLS +
                                         g_ofdm_work.tx.tx.payload_symbols));
    }
#else
    if (g_txq[slot].protocol != 0u) {
        /* Profile encapsulation for non-AX.25 host protocols: a leading
         * 0xFF cannot be the first byte of an AX.25 address field. */
        for (j = work_len; j > 0u; j--) {
            g_txq[slot].data[j + 1u] = g_txq[slot].data[j - 1u];
        }
        g_txq[slot].data[0] = HOST_PROTO_MAGIC;
        g_txq[slot].data[1] = g_txq[slot].protocol;
        work_len = (uint16_t)(work_len + 2u);
    }
#endif
#if APP_IS_MULE
    flen = ax25_append_fcs(g_txq[slot].data, work_len,
                           sizeof(g_txq[slot].data));
    nbits = (flen == 0u) ? -1 :
            hdlc_encode(g_txq[slot].data, flen, g_tx_bits, sizeof(g_tx_bits),
                        TX_PREAMBLE_FLAGS, TX_TAIL_FLAGS);
    if (flen == 0u || nbits <= 0) {
        (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
        return;
    }
#elif APP_MODE == 192
    (void)flen;
    (void)nbits;
    (void)work_len;
    (void)j;
#elif APP_IS_GFSK
    flen = 0u;
#if APP_MODE == 0
    flen = ax25_append_fcs(g_txq[slot].data, work_len,
                           sizeof(g_txq[slot].data));
    nbits = (flen == 0u) ? -1 :
            (int32_t)gfsk_tx_pack_hdlc_bits(
                g_tx_bits, (uint32_t)sizeof(g_tx_bits) * 8ul,
                (uint8_t)APP_MODE, g_tx_preamble_ms,
                g_txq[slot].data, flen);
    if (flen == 0u || nbits <= 0 ||
        gfsk_tx_init(&g_gfsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                     (uint32_t)nbits) != GFSK_TX_OK) {
        (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
        return;
    }
#else
    {
        uint16_t wire_len = 0u;

        if (il2p_encode_frame(g_txq[slot].data, work_len,
                              g_psk_wire, sizeof(g_psk_wire),
                              &wire_len) != IL2P_OK) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
        nbits = (int32_t)gfsk_tx_pack_il2p_bits(
            g_tx_bits, (uint32_t)sizeof(g_tx_bits) * 8ul,
            (uint8_t)APP_MODE, g_tx_preamble_ms,
            g_psk_wire, wire_len);
        if (nbits <= 0 ||
            gfsk_tx_init(&g_gfsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                         (uint32_t)nbits) != GFSK_TX_OK) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
    }
#endif
#elif APP_IS_AFSK_NEW
    flen = 0u;
#if APP_MODE == 12
    flen = ax25_append_fcs(g_txq[slot].data, work_len,
                           sizeof(g_txq[slot].data));
    nbits = (flen == 0u) ? -1 :
            (int32_t)afsk_tx_pack_hdlc_bits(
                g_tx_bits, (uint32_t)sizeof(g_tx_bits) * 8ul,
                (uint8_t)APP_MODE, g_tx_preamble_ms,
                g_txq[slot].data, flen);
    if (flen == 0u || nbits <= 0 ||
        afsk_tx_init(&g_afsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                     (uint32_t)nbits) != AFSK_TX_OK) {
        (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
        return;
    }
#else
    {
        uint16_t wire_len = 0u;

        if (il2p_encode_frame(g_txq[slot].data, work_len,
                              g_psk_wire, sizeof(g_psk_wire),
                              &wire_len) != IL2P_OK) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
        nbits = (int32_t)afsk_tx_pack_il2p_bits(
            g_tx_bits, (uint32_t)sizeof(g_tx_bits) * 8ul,
            (uint8_t)APP_MODE, g_tx_preamble_ms,
            g_psk_wire, wire_len);
        if (nbits <= 0 ||
            afsk_tx_init(&g_afsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                         (uint32_t)nbits) != AFSK_TX_OK) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
    }
#endif
#else
    {
        uint16_t wire_len = 0u;

        if (il2p_encode_frame(g_txq[slot].data, work_len,
                              g_psk_wire, sizeof(g_psk_wire),
                              &wire_len) != IL2P_OK) {
            (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
            return;
        }
#if APP_IS_PSK
        {
            uint32_t pbits;
#if APP_IS_QPSK
            pbits = qpsk_tx_pack_frame_bits(g_tx_bits,
                                            (uint32_t)sizeof(g_tx_bits) * 8ul,
                                            (uint8_t)APP_MODE,
                                            g_tx_preamble_ms,
                                            g_psk_wire, wire_len);
            if (pbits == 0ul ||
                qpsk_tx_init(&g_qpsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                             pbits) != QPSK_TX_OK) {
                (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
                return;
            }
#else
            pbits = bpsk_tx_pack_frame_bits(g_tx_bits,
                                            (uint32_t)sizeof(g_tx_bits) * 8ul,
                                            (uint8_t)APP_MODE,
                                            g_tx_preamble_ms,
                                            g_psk_wire, wire_len);
            if (pbits == 0ul ||
                bpsk_tx_init(&g_bpsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                             pbits) != BPSK_TX_OK) {
                (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
                return;
            }
#endif
        }
#else
        {
            uint32_t slen = c4fsk_tx_pack_stream(
                g_tx_bits, (uint16_t)sizeof(g_tx_bits), (uint8_t)APP_MODE,
                g_tx_preamble_ms, g_psk_wire, wire_len);
            if (slen == 0ul ||
                c4fsk_tx_init(&g_c4fsk_tx, (uint8_t)APP_MODE, g_tx_bits,
                              (uint16_t)slen) != C4FSK_TX_OK) {
                (void)queue_remove(slot, 1u, DROP_NO_LONGER_FITS);
                return;
            }
        }
#endif
    }
    (void)flen;
    (void)nbits;
#endif
    /* Release the queue slot (and possibly congestion) before keying. */
    (void)queue_remove(slot, 0u, 0u);
#if APP_IS_MULE
    g_tx_nbits = (uint16_t)nbits;
    g_tx_bit_idx = 0u;
    g_tx_bit_phase = 0u;
    g_tx_tone = 1u;
    afsk_mod_init(&g_tx_mod);
#endif
    g_tx_count = ms_to_samples(g_tx_keyup_ms);
    g_tx_tail_samples = ms_to_samples(g_tx_tail_ms);
    g_tx_audio_start_tick = 0ul;
    g_tx_audio_end_tick = 0ul;
    g_tx_active.active = 1u;
    g_tx_active.priority = priority;
    g_tx_active.addr_idx = addr_idx;
    g_tx_active.tag = tag;
    g_tx_active.burst = ++g_burst_counter;
#if APP_MODE == 192
    g_tx_active.internal_report = 0u;
    g_tx_active.format = g_ofdm_work.tx.tx.format;
    g_tx_active.rate_bps = ofdm_wire_rate_bps(g_ofdm_work.tx.tx.format);
#endif
    PIN_PTT_LAT = 1;
    g_tx_state = TX_DELAY;
}

static void service_tx_completion(void)
{
    if (g_tx_active.active &&
        (g_tx_state == TX_TAIL || g_tx_state == TX_IDLE)) {
#if APP_MODE == 192
        if (g_tx_active.internal_report != 0u) {
            uint8_t kind = g_tx_active.internal_report;
            g_tx_active.active = 0u;
            g_own_tail_until = (uint16_t)(g_ms_ticks + OWN_TAIL_MS);
            if (kind == 1u && !g_ofdm_ident.pending &&
                m0_adapt_ident_due(&g_ofdm_adapt, g_uptime_ms)) {
                ofdm_queue_ident(0u, 0u, 0ul);
            }
            return;
        }
#endif
        if (emit_transmitted()) {
            g_tx_active.active = 0u;
            g_own_tail_until = (uint16_t)(g_ms_ticks + OWN_TAIL_MS);
        }
    }
}

static void service_close(void)
{
    if (g_closing && !g_close_queued) {
        if (queue_total_used() > 0u) {
            drop_all_queued(DROP_LINK_CLOSED);
        }
        if (!g_tx_active.active && queue_total_used() == 0u) {
            if (evt_put(MSG_CLOSED, 0, 0u)) {
                g_close_queued = 1u;
            }
        }
    }
}

static void service_host_timeout(void)
{
    if (!g_session_active) {
        return;
    }
    if ((uint16_t)(g_ms_ticks - g_last_host_ms) >= LEASE_TIMEOUT_MS) {
        session_deactivate();
    }
}

static uint8_t pulse_time_before(uint16_t now, uint16_t deadline)
{
    if (deadline == 0u) {
        return 0u;
    }
    return (uint8_t)((int16_t)(now - deadline) < 0);
}

static uint8_t rx_busy_now(void)
{
#if APP_IS_MULE
    return (uint8_t)(g_demod_energy > DCD_THRESHOLD);
#elif APP_MODE == 192
    return (uint8_t)((g_ofdm_rx_ready != 0u && g_ofdm_work.rx.state != 0u) ? 1u : 0u);
#elif APP_IS_C4FSK
    return c4fsk_rx_dcd(&g_c4fsk_rx);
#elif APP_IS_AFSK_NEW
    {
        afsk_rx_stats_t st;
        afsk_rx_get_stats(&g_afsk_rx, &st);
        return (uint8_t)(st.dcd != 0u ? 1u : 0u);
    }
#elif APP_IS_GFSK
    {
        gfsk_rx_stats_t st;
        gfsk_rx_get_stats(&g_gfsk_rx, &st);
        return (uint8_t)(st.dcd != 0u ? 1u : 0u);
    }
#else
    /* DCD is decision coherence; energy_busy is too prone to noise bursts
     * for channel-busy edges. */
    qpsk_rx_stats_t st;
    qpsk_rx_get_stats(&g_qpsk_rx, &st);
    return (uint8_t)(st.dcd != 0u ? 1u : 0u);
#endif
}

static uint8_t rx_energy_now(void)
{
#if APP_IS_MULE
    return (uint8_t)(g_demod_energy > DCD_THRESHOLD);
#elif APP_MODE == 192
    return (uint8_t)(((g_ofdm_rx_ready != 0u && g_ofdm_work.rx.state != 0u) ||
                      g_ofdm_rx_energy > 2048u) ? 1u : 0u);
#elif APP_IS_C4FSK
    {
        c4fsk_rx_stats_t st;
        c4fsk_rx_get_stats(&g_c4fsk_rx, &st);
        return (uint8_t)((st.dcd != 0u || st.energy_busy != 0u) ? 1u : 0u);
    }
#elif APP_IS_AFSK_NEW
    {
        afsk_rx_stats_t st;
        afsk_rx_get_stats(&g_afsk_rx, &st);
        return (uint8_t)((st.dcd != 0u || st.energy_busy != 0u) ? 1u : 0u);
    }
#elif APP_IS_GFSK
    {
        gfsk_rx_stats_t st;
        gfsk_rx_get_stats(&g_gfsk_rx, &st);
        return (uint8_t)((st.dcd != 0u || st.energy_busy != 0u) ? 1u : 0u);
    }
#else
    qpsk_rx_stats_t st;
    qpsk_rx_get_stats(&g_qpsk_rx, &st);
    return (uint8_t)((st.dcd != 0u || st.energy_busy != 0u) ? 1u : 0u);
#endif
}

static void service_channel_and_occupancy(void)
{
    uint16_t now = g_ms_ticks;
    uint8_t own_now = (uint8_t)((g_tx_state != TX_IDLE) ||
                                g_tx_active.active ||
                                pulse_time_before(now, g_own_tail_until));
    uint8_t rx_dcd = rx_busy_now();
    uint8_t rx_energy = rx_energy_now();
    uint8_t busy = (uint8_t)(own_now || rx_dcd);
    uint16_t dt;

    if (busy != g_busy_state) {
        if (g_session_active && !g_closing) {
            if (emit_channel_busy(busy)) {
                g_busy_state = busy;
            }
        } else {
            g_busy_state = busy;
        }
    }

    dt = (uint16_t)(now - g_last_occ_ms);
    if (dt > 500u) {
        dt = 500u;
    }
    g_last_occ_ms = now;
    if (own_now) {
        if ((uint32_t)g_occ_sec_own_ms + dt > 65000ul) {
            g_occ_sec_own_ms = 65000u;
        } else {
            g_occ_sec_own_ms = (uint16_t)(g_occ_sec_own_ms + dt);
        }
    } else if (rx_energy) {
        if ((uint32_t)g_occ_sec_rx_ms + dt > 65000ul) {
            g_occ_sec_rx_ms = 65000u;
        } else {
            g_occ_sec_rx_ms = (uint16_t)(g_occ_sec_rx_ms + dt);
        }
    }
    g_occ_sec_ms = (uint16_t)(g_occ_sec_ms + dt);
    if (g_occ_sec_ms >= 1000u) {
        uint16_t bo = g_occ_sec_own_ms;
        uint16_t br = g_occ_sec_rx_ms;
        if (bo > 1000u) bo = 1000u;
        if (br > 1000u) br = 1000u;
        if ((uint32_t)bo + (uint32_t)br > 1000ul) {
            br = (uint16_t)(1000u - bo);
        }
        g_occ_sec_ms = (uint16_t)(g_occ_sec_ms - 1000u);
        g_occ_sec_own_bucket[g_occ_sec_idx] = bo;
        g_occ_sec_rx_bucket[g_occ_sec_idx] = br;
        g_occ_sec_idx++;
        if (g_occ_sec_idx >= 60u) {
            g_occ_sec_idx = 0u;
        }
        g_occ_cur_min_own_ms += bo;
        g_occ_cur_min_rx_ms += br;
        g_occ_sec_own_ms = 0u;
        g_occ_sec_rx_ms = 0u;
        g_occ_sec_in_minute++;
        if (g_occ_sec_in_minute >= 60u) {
            g_occ_sec_in_minute = 0u;
            g_occ_min_own_ms[g_occ_min_idx] = g_occ_cur_min_own_ms;
            g_occ_min_rx_ms[g_occ_min_idx] = g_occ_cur_min_rx_ms;
            g_occ_cur_min_own_ms = 0ul;
            g_occ_cur_min_rx_ms = 0ul;
            g_occ_min_idx++;
            if (g_occ_min_idx >= 10u) {
                g_occ_min_idx = 0u;
            }
        }
    }

    if (g_session_active && !g_closing &&
        time_after16(now, g_occ_report_at_ms)) {
        if (emit_occupancy()) {
            g_occ_report_at_ms = (uint16_t)(now + 10000u);
        }
    }
}

/* ------------------------------------------------------------------ */
/* RX slots and service                                                */
/* ------------------------------------------------------------------ */

static void pulse_pkt_led(void)
{
    g_pkt_led_until = (uint16_t)(g_ms_ticks + PKT_LED_MS);
}

static void pulse_crc_led(void)
{
    g_crc_led_until = (uint16_t)(g_ms_ticks + CRC_LED_MS);
}

#if APP_MODE == 192
static void pulse_pkt_led_double(void)
{
    uint16_t now = g_ms_ticks;
    g_pkt_led_until = (uint16_t)(now + PKT_LED_MS);
    g_pkt_led_second_at = (uint16_t)(now + 2u * PKT_LED_MS);
    g_pkt_led_second_until = (uint16_t)(now + 3u * PKT_LED_MS);
}

static void pulse_crc_led_second(void)
{
    uint16_t now = g_ms_ticks;
    g_crc_led_second_at = (uint16_t)(now + 2u * CRC_LED_MS);
    g_crc_led_second_until = (uint16_t)(now + 3u * CRC_LED_MS);
}
#endif

static uint8_t emit_received(const uint8_t *datagram, uint16_t len,
                             uint8_t protocol)
{
    uint16_t p = 0u;
    put8(g_event_payload, &p, 0u); /* no from, no for, no quality */
    put8(g_event_payload, &p, protocol);
    put8(g_event_payload, &p, 3u); /* Addressing.Unknown */
    put16(g_event_payload, &p, len);
    put_bytes(g_event_payload, &p, datagram, len);
    return evt_put(MSG_RECEIVED, g_event_payload, p);
}

static void service_rx_frames(void)
{
#if APP_MODE != 192
    uint8_t i;

    for (i = 0u; i < RX_SLOTS; i++) {
        if (g_rx_full[i]) {
            uint16_t len = g_rx_len[i];
            uint16_t raw_len;
            uint16_t out_len;
            uint8_t protocol = 0u;
            const uint8_t *payload = g_rx_buf[i];
#if APP_IS_MULE
            uint8_t valid = (uint8_t)(len >= 3u && len <= RX_FRAME_BUF_BYTES &&
                                      ax25_check_frame(g_rx_buf[i], len));
            raw_len = (uint16_t)(len - 2u);
#else
            uint8_t valid = (uint8_t)(len >= 1u && len <= AX25_MAX_FRAME);
            raw_len = len;
#endif
            out_len = raw_len;
            if (valid && raw_len >= 2u && payload[0] == HOST_PROTO_MAGIC) {
                protocol = payload[1];
                payload += 2;
                out_len = (uint16_t)(raw_len - 2u);
                if (out_len == 0u) {
                    valid = 0u;
                }
            }
            if (out_len > APP_MAX_DATAGRAM) {
                valid = 0u;
            }
            if (!g_session_active || g_closing) {
                g_rx_full[i] = 0u;
            } else if (valid) {
                if ((uint32_t)evt_free() >=
                    (uint32_t)3u + 10u + out_len + g_outcome_reserve) {
                    if (emit_received(payload, out_len, protocol)) {
                        g_rx_packets++;
                        pulse_pkt_led();
                    }
                    g_rx_full[i] = 0u;
                }
                /* else keep the slot until the host drains events */
            } else {
                g_rx_crc_errors++;
                pulse_crc_led();
                g_rx_full[i] = 0u;
            }
        }
    }
#endif
}

#if APP_MODE != 6 && APP_MODE != 192
static void psk_rx_frame_cb(void *user, const uint8_t *frame, uint16_t len)
{
    uint8_t i;

    (void)user;
    if (len == 0u || len > AX25_MAX_FRAME) {
        return;
    }
    for (i = 0u; i < RX_SLOTS; i++) {
        if (!g_rx_full[i]) {
            memcpy(g_rx_buf[i], frame, len);
            g_rx_len[i] = len;
            g_rx_full[i] = 1u;
            return;
        }
    }
    g_rx_crc_errors++;
}

#if APP_IS_PSK
static void service_psk_rx(void)
{
    uint16_t budget = 256u;
    qpsk_rx_stats_t st;
    uint32_t fails;

    while (budget-- > 0u && g_psk_adc_tail != g_psk_adc_head) {
        int16_t sample = g_psk_adc_ring[g_psk_adc_tail];
        g_psk_adc_tail++;
        if (g_psk_adc_tail >= PSK_ADC_RING_SIZE) {
            g_psk_adc_tail = 0u;
        }
        (void)qpsk_rx_push_sample(&g_qpsk_rx, sample);
    }
    qpsk_rx_get_stats(&g_qpsk_rx, &st);
    fails = st.rs_failures + st.crc_failures + st.format_failures;
    if (fails != g_psk_last_failures) {
        if (fails > g_psk_last_failures) {
            g_rx_crc_errors += fails - g_psk_last_failures;
        }
        g_psk_last_failures = fails;
        pulse_crc_led();
    }
}
#elif APP_IS_C4FSK
static void service_c4fsk_rx(void)
{
    uint16_t budget = 256u;
    c4fsk_rx_stats_t st;
    uint32_t fails;

    while (budget-- > 0u && g_psk_adc_tail != g_psk_adc_head) {
        int16_t sample = g_psk_adc_ring[g_psk_adc_tail];
        g_psk_adc_tail++;
        if (g_psk_adc_tail >= PSK_ADC_RING_SIZE) {
            g_psk_adc_tail = 0u;
        }
        (void)c4fsk_rx_push_sample(&g_c4fsk_rx, sample);
    }
    c4fsk_rx_get_stats(&g_c4fsk_rx, &st);
    fails = st.rs_failures + st.crc_failures + st.format_failures;
    if (fails != g_psk_last_failures) {
        if (fails > g_psk_last_failures) {
            g_rx_crc_errors += fails - g_psk_last_failures;
        }
        g_psk_last_failures = fails;
        pulse_crc_led();
    }
}
#elif APP_IS_AFSK_NEW
static void service_afsk_rx(void)
{
    uint16_t budget = 256u;
    afsk_rx_stats_t st;
    uint32_t fails;

    while (budget-- > 0u && g_psk_adc_tail != g_psk_adc_head) {
        int16_t sample = g_psk_adc_ring[g_psk_adc_tail];
        g_psk_adc_tail++;
        if (g_psk_adc_tail >= PSK_ADC_RING_SIZE) {
            g_psk_adc_tail = 0u;
        }
        (void)afsk_rx_push_sample(&g_afsk_rx, sample);
    }
    afsk_rx_get_stats(&g_afsk_rx, &st);
    fails = st.rs_failures + st.crc_failures + st.format_failures;
    if (fails != g_psk_last_failures) {
        if (fails > g_psk_last_failures) {
            g_rx_crc_errors += fails - g_psk_last_failures;
        }
        g_psk_last_failures = fails;
        pulse_crc_led();
    }
}
#elif APP_IS_GFSK
static void service_gfsk_rx(void)
{
    uint16_t budget = 256u;
    gfsk_rx_stats_t st;
    uint32_t fails;

    while (budget-- > 0u && g_psk_adc_tail != g_psk_adc_head) {
        int16_t sample = g_psk_adc_ring[g_psk_adc_tail];
        g_psk_adc_tail++;
        if (g_psk_adc_tail >= PSK_ADC_RING_SIZE) {
            g_psk_adc_tail = 0u;
        }
        (void)gfsk_rx_push_sample(&g_gfsk_rx, sample);
    }
    gfsk_rx_get_stats(&g_gfsk_rx, &st);
    fails = st.rs_failures + st.crc_failures + st.format_failures;
    if (fails != g_psk_last_failures) {
        if (fails > g_psk_last_failures) {
            g_rx_crc_errors += fails - g_psk_last_failures;
        }
        g_psk_last_failures = fails;
        pulse_crc_led();
    }
}
#endif
#endif

static void service_host_rx(void)
{
    uint8_t budget = 128u;
    uint8_t b;

    while (budget-- > 0u && g_urx_tail != g_urx_head) {
        b = g_urx[g_urx_tail];
        g_urx_tail++;
        if (g_urx_tail >= URX_RING_SIZE) {
            g_urx_tail = 0u;
        }
        host_rx_byte(b);
    }
}

static void service_leds(void)
{
    uint16_t now = g_ms_ticks;
    uint8_t rx_dcd = rx_busy_now();
    uint8_t pkt_on = pulse_time_before(now, g_pkt_led_until) ? 1u : 0u;
    uint8_t crc_on = pulse_time_before(now, g_crc_led_until) ? 1u : 0u;

#if APP_MODE == 192
    if (g_pkt_led_second_until != 0u) {
        if (time_after16(now, g_pkt_led_second_at) &&
            pulse_time_before(now, g_pkt_led_second_until)) {
            pkt_on = 1u;
        }
        if (time_after16(now, g_pkt_led_second_until)) {
            g_pkt_led_second_at = 0u;
            g_pkt_led_second_until = 0u;
        }
    }
    if (g_crc_led_second_until != 0u) {
        if (time_after16(now, g_crc_led_second_at) &&
            pulse_time_before(now, g_crc_led_second_until)) {
            crc_on = 1u;
        }
        if (time_after16(now, g_crc_led_second_until)) {
            g_crc_led_second_at = 0u;
            g_crc_led_second_until = 0u;
        }
    }
    rx_dcd = (uint8_t)(((g_ofdm_work.rx.state != 0u) ||
                        g_ofdm_rx_energy > 2048u) ? 1u : 0u);
#endif
    PIN_PKT_LAT = pkt_on;
    PIN_CRC_LAT = crc_on;
    PIN_DCD_LAT = rx_dcd ? 1 : 0;
#if APP_MODE == 192
    {
        uint8_t txq_busy = (uint8_t)((g_tx_active.active ||
                                      queue_total_used() > 0u ||
                                      g_ofdm_ident.pending ||
                                      g_ofdm_reports[0].pending ||
                                      g_ofdm_reports[1].pending ||
                                      g_ofdm_announce[0].pending ||
                                      g_ofdm_announce[1].pending) ? 1u : 0u);
        uint8_t hold = (uint8_t)((g_ofdm_ident.pending ||
                                  g_ofdm_reports[0].pending ||
                                  g_ofdm_reports[1].pending ||
                                  g_ofdm_announce[0].pending ||
                                  g_ofdm_announce[1].pending) ? 1u : 0u);
        uint8_t i;
        for (i = 0u; i < M0_ADAPT_PEERS; i++) {
            if (g_ofdm_adapt.peer[i].used &&
                m0_adapt_query_blocks(&g_ofdm_adapt.peer[i])) {
                hold = 1u;
            }
        }
        if (txq_busy && hold) {
            PIN_TXQ_LAT = (uint8_t)((now / 250u) & 1u);
        } else {
            PIN_TXQ_LAT = txq_busy;
        }
    }
#else
    PIN_TXQ_LAT = (g_tx_active.active || queue_total_used() > 0u) ? 1 : 0;
#endif
}

/* ------------------------------------------------------------------ */
/* Initialisation                                                      */
/* ------------------------------------------------------------------ */

void app_init(void)
{
    uint8_t i;

    g_urx_head = 0u;
    g_urx_tail = 0u;
    g_utx_head = 0u;
    g_utx_tail = 0u;
    g_clock_ticks = 0ul;
    g_ms_ticks = 0u;
    g_uptime_ms = 0ul;
    g_ms_div = 0u;

    g_tx_state = TX_IDLE;
    g_tx_nbits = 0u;
    g_tx_bit_idx = 0u;
    g_tx_bit_phase = 0u;
    g_tx_tone = 1u;
    g_tx_count = 0ul;
    g_tx_tail_samples = 0ul;
    g_tx_abort = 0u;
    g_tx_active.active = 0u;
    g_burst_counter = 0ul;

    for (i = 0u; i < RX_SLOTS; i++) {
        g_rx_full[i] = 0u;
        g_rx_len[i] = 0u;
    }
#if APP_IS_MULE
    g_rx_active = 0u;
    afsk_demod_init(&g_demod);
    hdlc_rx_init(&g_hdlc, g_rx_buf[0], RX_FRAME_BUF_BYTES);
    g_demod_energy = 0;
#else
    g_psk_adc_head = 0u;
    g_psk_adc_tail = 0u;
    g_psk_adc_drops = 0u;
#if APP_MODE == 192
    g_ofdm_adc_phase = 0u;
    g_ofdm_adc_hist_pos = 0u;
    g_ofdm_adc_sum = 0;
    g_ofdm_rx_energy = 0u;
    memset(g_ofdm_adc_hist, 0, sizeof(g_ofdm_adc_hist));
    m0_adapt_init(&g_ofdm_adapt);
    memset(g_ofdm_reports, 0, sizeof(g_ofdm_reports));
    memset(g_ofdm_announce, 0, sizeof(g_ofdm_announce));
    memset(&g_ofdm_ident, 0, sizeof(g_ofdm_ident));
    memset(g_ofdm_own_keys, 0, sizeof(g_ofdm_own_keys));
    g_ofdm_own_key_count = 0u;
    g_ofdm_pot_inflight = 0u;
    g_ofdm_pot_new = 0u;
    g_ofdm_pot_raw = 0u;
    g_ofdm_pot_sum = 0ul;
    g_ofdm_pot_samples = 0u;
    g_ofdm_pot_next_ms = 0ul;
    g_ofdm_pot_band = 0u;
    g_ofdm_pot_valid = 0u;
    g_ofdm_pot_cap = M0_ADAPT_FASTEST_FORMAT;
    g_pkt_led_second_at = 0u;
    g_pkt_led_second_until = 0u;
    g_crc_led_second_at = 0u;
    g_crc_led_second_until = 0u;
    ofdm_rx_configure();
    g_ofdm_rx_ready = 1u;
    g_ofdm_tx_active = 0u;
    g_ofdm_tx_slot_ready[0] = 0u;
    g_ofdm_tx_slot_ready[1] = 0u;
    g_ofdm_tx_total_symbols = 0u;
    g_ofdm_tx_next_symbol = 0u;
#elif APP_IS_PSK
    g_psk_last_failures = 0ul;
    (void)qpsk_rx_init(&g_qpsk_rx, (uint8_t)APP_MODE, psk_rx_frame_cb, 0);
#elif APP_IS_C4FSK
    g_psk_last_failures = 0ul;
    (void)c4fsk_rx_init(&g_c4fsk_rx, (uint8_t)APP_MODE, psk_rx_frame_cb, 0);
#elif APP_IS_AFSK_NEW
    g_psk_last_failures = 0ul;
    (void)afsk_rx_init(&g_afsk_rx, (uint8_t)APP_MODE, psk_rx_frame_cb, 0);
#elif APP_IS_GFSK
    g_psk_last_failures = 0ul;
    (void)gfsk_rx_init(&g_gfsk_rx, (uint8_t)APP_MODE, psk_rx_frame_cb, 0);
#endif
#endif

    g_rx_packets = 0ul;
    g_rx_crc_errors = 0ul;

    g_session_active = 0u;
    g_closing = 0u;
    g_close_queued = 0u;
    g_protocol_features = 0u;
    g_modem_waiting_ack = 0u;
    g_modem_out_len = 0u;
    g_modem_seq_next = 1u;
    g_modem_wait_seq = 0u;
    g_host_seq_expected = 1u;
    g_host_seq_last_acked = 0u;
    g_last_host_ms = 0u;
    g_has_identity = 0u;
    g_identity_len = 0u;

    g_tx_keyup_ms = DEFAULT_KEYUP_MS;
    g_tx_tail_ms = DEFAULT_TXTAIL_MS;
#if APP_HAS_PREAMBLE
    g_tx_preamble_ms = DEFAULT_PREAMBLE_MS;
#endif

    g_cobs_len = 0u;
    g_cobs_overflow = 0u;
    g_rx_in_frame = 0u;
    g_legacy_idx = 0u;

    evt_clear();
    queue_clear_all();
    g_addr_count = 0u;
    memset(g_addrs, 0, sizeof(g_addrs));
    g_queue_order = 0u;
    g_own_tail_until = 0u;
    g_busy_state = 0u;
    occupancy_reset();

    g_pkt_led_until = (uint16_t)(g_ms_ticks + BOOT_BLINK_MS);
    g_crc_led_until = 0u;

    IFS0bits.U1RXIF = 0;
    IFS0bits.U1TXIF = 0;
    IFS0bits.T3IF = 0;
    IFS0bits.AD1IF = 0;
    IEC0bits.U1TXIE = 0;
    IEC0bits.U1RXIE = 1;
    IEC0bits.T3IE = 1;
    IEC0bits.AD1IE = 1;
}

void app_service(void)
{
    ClrWdt();

    service_host_rx();
#if APP_MODE == 192
    service_ofdm_rx();
    service_ofdm_tx();
#elif APP_IS_PSK
    service_psk_rx();
#elif APP_IS_C4FSK
    service_c4fsk_rx();
#elif APP_IS_AFSK_NEW
    service_afsk_rx();
#elif APP_IS_GFSK
    service_gfsk_rx();
#endif
    service_tx_completion();
#if APP_MODE == 192
    service_ofdm_adapt();
    service_ofdm_pot();
#endif
    tx_kickoff();
    service_rx_frames();
    service_close();
    service_host_timeout();
    host_pump_tx();
    service_channel_and_occupancy();
    service_leds();
}

/* ------------------------------------------------------------------ */
/* Interrupt service routines                                          */
/* ------------------------------------------------------------------ */

void __attribute__((interrupt, no_auto_psv)) _U1RXInterrupt(void)
{
    uint8_t b;
    uint16_t next;

    if (U1STAbits.OERR) {
        U1STAbits.OERR = 0;
    }
    while (U1STAbits.URXDA) {
        b = (uint8_t)U1RXREG;
        next = (uint16_t)(g_urx_head + 1u);
        if (next >= URX_RING_SIZE) {
            next = 0u;
        }
        if (next != g_urx_tail) {
            g_urx[g_urx_head] = b;
            g_urx_head = next;
        }
    }
    IFS0bits.U1RXIF = 0;
}

void __attribute__((interrupt, no_auto_psv)) _U1TXInterrupt(void)
{
    uint16_t tail = g_utx_tail;

    IFS0bits.U1TXIF = 0;
    if (tail != g_utx_head) {
        U1TXREG = g_utx[tail];
        tail++;
        if (tail >= UTX_RING_SIZE) {
            tail = 0u;
        }
        g_utx_tail = tail;
    } else {
        IEC0bits.U1TXIE = 0;
    }
}

void __attribute__((interrupt, no_auto_psv)) _T3Interrupt(void)
{
    uint16_t duty = BOARD_PWM_MID;
    int16_t s;

    IFS0bits.T3IF = 0;
    g_clock_ticks++;

    if (++g_ms_div >= MS_TICK_DIV) {
        g_ms_div = 0u;
        g_ms_ticks++;
        g_uptime_ms++;
    }

    if (g_tx_abort) {
        g_tx_state = TX_IDLE;
        g_tx_count = 0ul;
        PIN_PTT_LAT = 0;
        g_tx_abort = 0u;
#if APP_MODE == 192
        g_ofdm_tx_active = 0u;
#endif
        OC1R = duty;
        return;
    }

    switch (g_tx_state) {
    case TX_DELAY:
        if (g_tx_count == 0ul) {
            g_tx_state = TX_BITS;
#if APP_IS_MULE
            g_tx_bit_idx = 0u;
            g_tx_bit_phase = 0u;
            g_tx_tone = 1u;
            afsk_mod_init(&g_tx_mod);
#endif
            g_tx_audio_start_tick = g_clock_ticks;
        } else {
            g_tx_count--;
        }
        break;

    case TX_BITS:
#if APP_IS_MULE
        if (g_tx_bit_phase == 0u) {
            uint8_t bit;
            if (g_tx_bit_idx >= g_tx_nbits) {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                      (g_clock_ticks - 1ul) : 0ul;
                break;
            }
            bit = (uint8_t)((g_tx_bits[g_tx_bit_idx >> 3] >>
                             (g_tx_bit_idx & 7u)) & 1u);
            if (bit == 0u) {
                g_tx_tone ^= 1u;
            }
            g_tx_bit_idx++;
        }
        s = afsk_mod_sample(&g_tx_mod, g_tx_tone);
        duty = pwm_duty_scaled((int32_t)s, PWM_MULE_GAIN);
        g_tx_bit_phase++;
        if (g_tx_bit_phase >= AFSK_SAMPLES_PER_BIT) {
            g_tx_bit_phase = 0u;
        }
#elif APP_MODE == 192
        {
            uint8_t cur_slot = g_ofdm_tx_cur_slot;
            uint8_t next_slot = (uint8_t)(cur_slot ^ 1u);
            uint16_t pos = g_ofdm_tx_sample_pos;
            int16_t cur;
            int16_t next;
            int32_t v;

            if (!g_ofdm_tx_active) {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ? (g_clock_ticks - 1ul) : 0ul;
                break;
            }
            cur = g_ofdm_work.tx.slots[cur_slot][pos];
            if ((uint16_t)(pos + 1u) < OFDM_SYMBOL_SAMPLES) {
                next = g_ofdm_work.tx.slots[cur_slot][pos + 1u];
            } else if (g_ofdm_tx_slot_ready[next_slot]) {
                next = g_ofdm_work.tx.slots[next_slot][0];
            } else {
                next = cur;
                g_ofdm_tx_underruns++;
            }
            v = (int32_t)cur + ((((int32_t)next - (int32_t)cur) * (int32_t)g_ofdm_tx_phase) / 24);
            duty = pwm_duty_scaled(v, PWM_OFDM_GAIN);
            g_ofdm_tx_phase = (uint8_t)(g_ofdm_tx_phase + 5u);
            if (g_ofdm_tx_phase >= 24u) {
                g_ofdm_tx_phase = (uint8_t)(g_ofdm_tx_phase - 24u);
                pos++;
                if (pos >= OFDM_SYMBOL_SAMPLES) {
                    g_ofdm_tx_slot_ready[cur_slot] = 0u;
                    g_ofdm_tx_cur_symbol++;
                    if (g_ofdm_tx_cur_symbol >= g_ofdm_tx_total_symbols) {
                        g_ofdm_tx_active = 0u;
                        g_tx_state = TX_TAIL;
                        g_tx_count = g_tx_tail_samples;
                        g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                              (g_clock_ticks - 1ul) : 0ul;
                    } else {
                        g_ofdm_tx_cur_slot = next_slot;
                        g_ofdm_tx_next_slot = cur_slot;
                        if (!g_ofdm_tx_slot_ready[next_slot]) {
                            g_ofdm_tx_underruns++;
                        }
                        pos = 0u;
                    }
                }
                g_ofdm_tx_sample_pos = pos;
            }
        }
        (void)s;
#elif APP_IS_C4FSK
        {
            int16_t cs;
            if (c4fsk_tx_next(&g_c4fsk_tx, &cs) == 1) {
                duty = pwm_duty_scaled((int32_t)cs, PWM_C4FSK_GAIN);
            } else {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                      (g_clock_ticks - 1ul) : 0ul;
            }
        }
        (void)s;
#elif APP_IS_AFSK_NEW
        {
            int16_t as;
            if (afsk_tx_next(&g_afsk_tx, &as) == 1) {
#if APP_MODE == 7
                duty = pwm_duty_scaled((int32_t)as, PWM_AFSK1200_GAIN);
#else
                duty = pwm_duty_scaled((int32_t)as, PWM_AFSK300_GAIN);
#endif
            } else {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                      (g_clock_ticks - 1ul) : 0ul;
            }
        }
        (void)s;
#elif APP_IS_GFSK
        {
            int16_t gs;
            if (gfsk_tx_next(&g_gfsk_tx, &gs) == 1) {
                duty = pwm_duty_scaled((int32_t)gs, PWM_GFSK_GAIN);
            } else {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                      (g_clock_ticks - 1ul) : 0ul;
            }
        }
        (void)s;
#else
        {
            int16_t ps;
#if APP_IS_QPSK
            int tx_rc = qpsk_tx_next(&g_qpsk_tx, &ps);
#else
            int tx_rc = bpsk_tx_next(&g_bpsk_tx, &ps);
#endif
            if (tx_rc == 1) {
                duty = pwm_duty_scaled((int32_t)ps, PWM_QPSK_GAIN);
            } else {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                g_tx_audio_end_tick = (g_clock_ticks > 0ul) ?
                                      (g_clock_ticks - 1ul) : 0ul;
            }
        }
        (void)s;
#endif
        break;

    case TX_TAIL:
        if (g_tx_count == 0ul) {
            g_tx_state = TX_IDLE;
            PIN_PTT_LAT = 0;
        } else {
            g_tx_count--;
        }
        break;

    default:
        break;
    }

    OC1R = duty;
}

void __attribute__((interrupt, no_auto_psv)) _AD1Interrupt(void)
{
#if APP_IS_MULE
    int8_t bit;
    int16_t sample;
    uint8_t k;

    IFS0bits.AD1IF = 0;
    sample = (int16_t)ADC1BUF0;

    bit = afsk_demod_sample(&g_demod, sample);
    if (bit >= 0) {
        if (hdlc_rx_bit(&g_hdlc, (uint8_t)bit)) {
            uint8_t slot = g_rx_active;
            uint8_t next = RX_SLOTS;

            if (slot < RX_SLOTS) {
                g_rx_len[slot] = g_hdlc.frame_len;
                g_rx_full[slot] = 1u;
            }

            for (k = 0u; k < RX_SLOTS; k++) {
                if (!g_rx_full[k]) {
                    next = k;
                    break;
                }
            }
            g_rx_active = next;
            if (next < RX_SLOTS) {
                hdlc_rx_rebind(&g_hdlc, g_rx_buf[next], RX_FRAME_BUF_BYTES);
            } else {
                hdlc_rx_rebind(&g_hdlc, g_rx_scratch, RX_FRAME_BUF_BYTES);
            }
        }
    }

    {
        int32_t e = g_demod.energy_avg;
        if (e < 0) {
            e = 0;
        } else if (e > 65535) {
            e = 65535;
        }
        g_demod_energy = (uint16_t)e;
    }
#else
    uint16_t next;
    int16_t sample;
    IFS0bits.AD1IF = 0;
#if APP_MODE == 192
    if (g_ofdm_pot_inflight != 0u) {
        if (g_ofdm_pot_inflight == 1u) {
            g_ofdm_pot_inflight = 2u;
            return;
        }
        if (g_ofdm_pot_inflight == 2u) {
            g_ofdm_pot_raw = ADC1BUF0;
            g_ofdm_pot_inflight = 3u;
            AD1CHS0bits.CH0SA = 0u;
            return;
        }
        g_ofdm_pot_inflight = 0u;
        g_ofdm_pot_new = 1u;
        return;
    }
#endif
    sample = (int16_t)(((int32_t)ADC1BUF0 - 2048) * 16L);
#if APP_MODE == 192
    /* Decimate 57.6 kHz ADC samples to 12 kHz in the ISR so the receiver
     * ring stores 1024 12 kHz samples (85 ms) instead of 1024 raw samples
     * (17.8 ms). The ring then covers header LDPC/permutation work without
     * dropping samples between header and payload symbols. Skip the work
     * while transmitting: the receiver ignores audio then, and keeping the
     * ADC interrupt short leaves Timer3's PWM sample interrupt on time. */
    if (g_tx_state != TX_IDLE || g_tx_active.active) {
        return;
    }
    g_ofdm_adc_sum -= g_ofdm_adc_hist[g_ofdm_adc_hist_pos];
    g_ofdm_adc_hist[g_ofdm_adc_hist_pos] = sample;
    g_ofdm_adc_sum += sample;
    g_ofdm_adc_hist_pos++;
    if (g_ofdm_adc_hist_pos >= 5u) {
        g_ofdm_adc_hist_pos = 0u;
    }
    g_ofdm_adc_phase = (uint8_t)(g_ofdm_adc_phase + 5u);
    if (g_ofdm_adc_phase < 24u) {
        return;
    }
    g_ofdm_adc_phase = (uint8_t)(g_ofdm_adc_phase - 24u);
    sample = (int16_t)((g_ofdm_adc_sum * 6554l + 16384l) >> 15);
#endif
    next = (uint16_t)(g_psk_adc_head + 1u);
    if (next >= PSK_ADC_RING_SIZE) {
        next = 0u;
    }
    if (next != g_psk_adc_tail) {
        g_psk_adc_ring[g_psk_adc_head] = sample;
        g_psk_adc_head = next;
    } else {
        g_psk_adc_drops++;
    }
#endif
}
