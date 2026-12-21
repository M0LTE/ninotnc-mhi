/*
 * M0LTE.OfdmFm-compatible bounded multi-format OFDM-FM codec.
 *
 * Bounded subset of standard formats 192..198 (band 6, rungs 0..6):
 * 1500 Hz top, 56 carriers, UpTo1500Hz opening (6 training plus 3 header
 * symbols, QPSK), 528-sample symbols at 12 kHz (equivalent to 2112 at
 * 48 kHz). Formats 192..197 use BPSK payload, format 198 uses QPSK.
 * The default build keeps the bounded Z=16 single-block subset: 4 to each
 * format's maximum payload symbols (32 for format 192, shorter caps for
 * higher code rates), at most 44 payload bytes and 384 info bits.
 * M0_OFDM_ENABLE_Z32=1 enables the 512GP single-block superset: symbols up
 * to 136/120/104/88/80/72/64, using Z=16 up to 384 info bits, Z=32 up to
 * 768, Z=48 up to 1152 and Z=64 up to 1536 (186 payload bytes). Header
 * CRC-16 0x1021 and LDPC header code; payload scrambler seed, CRC-32
 * 0x04C11DB7, M0LTE link QC-LDPC block, Fisher-Yates interleaver.
 *
 * Payload shortening, info positions, row count and the interleaver/code
 * permutation are generated at run time from the reference InfoBits table
 * and the shared LDPC base tables, so the bounded multi-format codec adds
 * no large per-format tables. Reports (kind 1), data preludes with
 * recommendation/capability flags and the report/query flags are supported.
 *
 * Transmit state is a codeword plus packed header bits and the generated
 * permutation; symbols are rendered on demand so firmware can stream them.
 */
#ifndef HELLO_M0_OFDM_H
#define HELLO_M0_OFDM_H

#include <stdint.h>

#include "modem/ofdm.h"

#ifndef M0_OFDM_ENABLE_Z32
#define M0_OFDM_ENABLE_Z32 0
#endif

#define M0_OFDM_FORMAT 192u
#define M0_OFDM_MIN_PAYLOAD_SYMBOLS 4u
#if M0_OFDM_ENABLE_Z32
#define M0_OFDM_MAX_PAYLOAD_SYMBOLS 136u
#define M0_OFDM_PAYLOAD_BYTES 186u
#define M0_OFDM_MAX_DATAGRAM 175u
#define M0_OFDM_MAX_INFO_BITS 1536u
#define M0_OFDM_MAX_CODED_BITS 7616u
#define M0_OFDM_TOTAL_SYMBOLS 147u
#define M0_OFDM_MAX_TOTAL_SYMBOLS 147u
#define M0_OFDM_CW_BITS 7808u
#define M0_OFDM_PAYLOAD_Z 32u
#define M0_OFDM_PAYLOAD_MAX_Z 64u
#define M0_OFDM_PAYLOAD_EDGES 506u
#define M0_OFDM_PAYLOAD_CHK_BYTES (M0_OFDM_PAYLOAD_EDGES * 32u)
#define M0_OFDM_RX_RING_SAMPLES 864u
/* Capability word in data preludes: format-list revision 0, no optional
 * flags. Identification carries the tuning feature flag (bit 1) because
 * the 512GP image implements the Tune item and adaptive drive. */
#define M0_OFDM_CAPABILITY_WORD 0x0000u
#define M0_OFDM_IDENT_CAPABILITY_WORD 0x0002u
/* Transmit item value: band 0..7 nibbles, only the 1.5 kHz band (6) is
 * used, at total drive up to 9 dB (6 dB format drive plus 3 dB adaptive
 * offset); calibrated deviation unknown. */
#define M0_OFDM_TRANSMIT_LIMITS_0 0xFFu
#define M0_OFDM_TRANSMIT_LIMITS_1 0xFFu
#define M0_OFDM_TRANSMIT_LIMITS_2 0xFFu
#define M0_OFDM_TRANSMIT_LIMITS_3 0x9Fu
#define M0_OFDM_TRANSMIT_DEVIATION 0x00u
#define M0_OFDM_TRANSMIT_ANCHOR 0x00u
#else
#define M0_OFDM_MAX_PAYLOAD_SYMBOLS 32u
#define M0_OFDM_PAYLOAD_BYTES 44u
#define M0_OFDM_MAX_DATAGRAM 31u
#define M0_OFDM_MAX_INFO_BITS 384u
#define M0_OFDM_MAX_CODED_BITS 1792u
#define M0_OFDM_TOTAL_SYMBOLS 43u
#define M0_OFDM_MAX_TOTAL_SYMBOLS 43u
#define M0_OFDM_CW_BITS 1856u
#define M0_OFDM_PAYLOAD_Z 16u
#define M0_OFDM_PAYLOAD_EDGES 483u
#define M0_OFDM_RX_RING_SAMPLES (M0_OFDM_SYMBOL_SAMPLES + 2u)
#endif
#define M0_OFDM_LEAD_SYMBOLS 2u
#define M0_OFDM_TRAINING_SYMBOLS 6u
#define M0_OFDM_HEADER_SYMBOLS 3u
#define M0_OFDM_SYMBOL_SAMPLES 528u
#define M0_OFDM_MAX_BURST_SAMPLES (M0_OFDM_MAX_TOTAL_SYMBOLS * M0_OFDM_SYMBOL_SAMPLES)
#define M0_OFDM_BURST_SAMPLES M0_OFDM_MAX_BURST_SAMPLES
#define M0_OFDM_HEADER_PACKED_BYTES 42u
#define M0_OFDM_PAYLOAD_KB 24u

typedef struct {
    uint8_t report_wanted;
    uint8_t has_recommended;
    uint8_t recommended_format;
    uint8_t has_capability;
    uint16_t capability;
    uint8_t failed;
    uint8_t pad;
#if M0_OFDM_ENABLE_Z32
    /* Optional Transmit item (tag 4) in a to-one extension block or an
     * announcement; omitted when the datagram would not otherwise fit. */
    uint8_t has_transmit;
    uint8_t transmit_item[6];
    uint8_t has_tune;
    uint8_t tune_item;
#endif
} m0_prelude_t;

typedef struct {
    uint8_t cw[M0_OFDM_CW_BITS];
    uint8_t header_coded[M0_OFDM_HEADER_PACKED_BYTES];
    uint8_t payload_symbols;
    uint8_t format;
    uint8_t constellation_bits;
    uint8_t kind;
    uint16_t info_bits;
    uint16_t coded_bits;
    uint8_t rows;
    uint8_t pad;
    int16_t fft_re[512];
    int16_t fft_im[512];
    uint16_t perm[M0_OFDM_MAX_CODED_BITS];
#if M0_OFDM_ENABLE_Z32
    uint8_t drive_offset;
    uint8_t tune_included;
#endif
} m0_tx_t;

/* Format metadata for the bounded 192..198 subset. */
uint8_t m0_format_supported(uint8_t format);
uint8_t m0_format_max_symbols(uint8_t format);
uint8_t m0_format_constellation_bits(uint8_t format);
uint16_t m0_format_info_bits(uint8_t format, uint8_t payload_symbols);
uint16_t m0_format_rate_bps(uint8_t format);

/* Payload capacity at the format's maximum symbols, and the datagram and
 * burst room in bytes for a located to-one burst (with prelude) or an
 * unlocated to-everyone burst (optional For item). */
uint16_t m0_format_capacity(uint8_t format);
uint16_t m0_link_datagram_room(uint8_t format, uint8_t located,
                               uint8_t with_for);
uint16_t m0_link_burst_room(uint8_t format, uint8_t located,
                            uint8_t with_for);

/* Prepares one data burst in tx using the shortest payload size from 4 to
 * the format's Z=16 maximum (multiple of four) that fits. sender and
 * destination are 6-bit M0LTE station numbers (destination 0 is everyone);
 * burst_number is 0..15. from_key is the sender's link address key; to_key
 * is included as a For item when destination is 0 and to_key is nonzero.
 * When destination is nonzero the payload is a prelude plus extension block
 * rather than a to-everyone leading block. prelude may be NULL for the
 * original flags (extension block, no recommendation/capability/report
 * request); it is ignored for destination 0. payload_symbols in the _ex
 * form selects an explicit size when nonzero, otherwise the shortest fit.
 * Returns 0, or negative when the datagram does not fit. */
int m0_tx_prepare_ex(m0_tx_t *tx, uint8_t format, uint8_t sender,
                     uint8_t destination, uint8_t burst_number,
                     uint32_t from_key, uint32_t to_key, uint8_t protocol,
                     const m0_prelude_t *prelude, const uint8_t *datagram,
                     uint16_t datagram_len, uint8_t payload_symbols);
int m0_tx_prepare_format(m0_tx_t *tx, uint8_t format, uint8_t sender,
                         uint8_t destination, uint8_t burst_number,
                         uint32_t from_key, uint32_t to_key, uint8_t protocol,
                         const uint8_t *datagram, uint16_t datagram_len);
int m0_tx_prepare_format_sized(m0_tx_t *tx, uint8_t format, uint8_t sender,
                               uint8_t destination, uint8_t burst_number,
                               uint32_t from_key, uint32_t to_key,
                               uint8_t protocol, const uint8_t *datagram,
                               uint16_t datagram_len,
                               uint8_t payload_symbols);
int m0_tx_prepare(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                  uint8_t burst_number, uint32_t from_key, uint32_t to_key,
                  uint8_t protocol, const uint8_t *datagram,
                  uint16_t datagram_len);
int m0_tx_prepare_sized(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                        uint8_t burst_number, uint32_t from_key,
                        uint32_t to_key, uint8_t protocol,
                        const uint8_t *datagram, uint16_t datagram_len,
                        uint8_t payload_symbols);

/* Prepares a header-only report burst (kind 1, no payload) recommending a
 * format to destination. failed, report_wanted (query) and not_held map to
 * the burst-number bits defined by M0LTE.OfdmFm. */
int m0_tx_prepare_report(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                         uint8_t recommended_format, uint8_t failed,
                         uint8_t report_wanted, uint8_t not_held);

/* Renders one symbol of a prepared burst into 528 12 kHz int16 samples.
 * Symbols 0 and 1 are the silent lead-in; symbols 2..7 are the six QPSK
 * training symbols; 8..10 are header symbols; then tx->payload_symbols
 * payload symbols follow. */
void m0_tx_render_symbol(m0_tx_t *tx, uint16_t symbol_index,
                         int16_t out[M0_OFDM_SYMBOL_SAMPLES]);
#if M0_OFDM_ENABLE_Z32
/* Drive offset 0..3 dB over the format's own drive; above 0 data symbols
 * are rendered with the per-symbol clip and band filter and scaled to the
 * common peak limit. */
void m0_tx_set_drive_offset(m0_tx_t *tx, uint8_t offset_db);
#endif

/* Encodes a complete burst into 12 kHz samples (host tests and tools).
 * The convenience form chooses the shortest payload size that fits; the
 * sized form selects an explicit payload symbol count. */
int m0_ofdm_encode_burst(uint8_t sender, uint8_t destination,
                         uint8_t burst_number, uint32_t from_key,
                         uint32_t to_key, uint8_t protocol,
                         const uint8_t *datagram, uint16_t datagram_len,
                         int16_t *out_samples, uint32_t capacity_samples,
                         uint32_t *out_samples_count);
int m0_ofdm_encode_burst_sized(uint8_t sender, uint8_t destination,
                               uint8_t burst_number, uint32_t from_key,
                               uint32_t to_key, uint8_t protocol,
                               const uint8_t *datagram, uint16_t datagram_len,
                               uint8_t payload_symbols,
                               int16_t *out_samples, uint32_t capacity_samples,
                               uint32_t *out_samples_count);
int m0_ofdm_encode_burst_format(uint8_t format, uint8_t sender,
                                uint8_t destination, uint8_t burst_number,
                                uint32_t from_key, uint32_t to_key,
                                uint8_t protocol, const uint8_t *datagram,
                                uint16_t datagram_len, int16_t *out_samples,
                                uint32_t capacity_samples,
                                uint32_t *out_samples_count);
int m0_ofdm_encode_burst_format_ex(uint8_t format, uint8_t sender,
                                   uint8_t destination, uint8_t burst_number,
                                   uint32_t from_key, uint32_t to_key,
                                   uint8_t protocol,
                                   const m0_prelude_t *prelude,
                                   const uint8_t *datagram,
                                   uint16_t datagram_len,
                                   uint8_t payload_symbols,
                                   int16_t *out_samples,
                                   uint32_t capacity_samples,
                                   uint32_t *out_samples_count);
int m0_ofdm_encode_report(uint8_t sender, uint8_t destination,
                          uint8_t recommended_format, uint8_t failed,
                          uint8_t report_wanted, uint8_t not_held,
                          int16_t *out_samples, uint32_t capacity_samples,
                          uint32_t *out_samples_count);

/* Identification burst (kind 2, destination 0, first-contact format 192):
 * callsign, capability word, optional Station id item (tag 1) and optional
 * Clash item (tag 2). */
int m0_tx_prepare_identification(m0_tx_t *tx, uint8_t sender,
                                 uint8_t burst_number,
                                 const uint8_t *callsign,
                                 uint8_t callsign_len, uint16_t capability,
                                 uint8_t has_station_id,
                                 uint32_t station_id, uint8_t clash_valid,
                                 uint8_t clash_number, uint32_t clash_id);
int m0_ofdm_encode_identification(uint8_t sender, uint8_t burst_number,
                                  const uint8_t *callsign,
                                  uint8_t callsign_len,
                                  uint16_t capability,
                                  uint8_t has_station_id,
                                  uint32_t station_id,
                                  uint8_t clash_valid,
                                  uint8_t clash_number, uint32_t clash_id,
                                  int16_t *out_samples,
                                  uint32_t capacity_samples,
                                  uint32_t *out_samples_count);
#if M0_OFDM_ENABLE_Z32
/* As above, with an optional six-byte Transmit item (tag 4) placed after
 * the Station id item and before any Clash item. */
int m0_tx_prepare_identification_ex(m0_tx_t *tx, uint8_t sender,
                                    uint8_t burst_number,
                                    const uint8_t *callsign,
                                    uint8_t callsign_len,
                                    uint16_t capability,
                                    uint8_t has_station_id,
                                    uint32_t station_id,
                                    uint8_t clash_valid,
                                    uint8_t clash_number,
                                    uint32_t clash_id,
                                    const uint8_t *transmit_item);
int m0_ofdm_encode_identification_ex(uint8_t sender, uint8_t burst_number,
                                     const uint8_t *callsign,
                                     uint8_t callsign_len,
                                     uint16_t capability,
                                     uint8_t has_station_id,
                                     uint32_t station_id,
                                     uint8_t clash_valid,
                                     uint8_t clash_number,
                                     uint32_t clash_id,
                                     const uint8_t *transmit_item,
                                     int16_t *out_samples,
                                     uint32_t capacity_samples,
                                     uint32_t *out_samples_count);
#endif

/* Announcement burst: to-one data burst with prelude and a From item of
 * count 0 (no datagrams), carrying the requested own address key. */
int m0_tx_prepare_announcement(m0_tx_t *tx, uint8_t format, uint8_t sender,
                               uint8_t destination, uint8_t burst_number,
                               uint32_t from_key,
                               const m0_prelude_t *prelude,
                               uint8_t payload_symbols);
int m0_ofdm_encode_announcement(uint8_t format, uint8_t sender,
                                uint8_t destination, uint8_t burst_number,
                                uint32_t from_key,
                                const m0_prelude_t *prelude,
                                int16_t *out_samples, uint32_t capacity_samples,
                                uint32_t *out_samples_count);


/* Streaming receiver for formats 192..198 data bursts within the build's
 * single-block symbol limits, plus report headers. */

typedef void (*m0_rx_frame_cb_t)(void *user, uint32_t from_key,
                                 uint32_t for_key, uint8_t has_for,
                                 uint8_t protocol, uint8_t addressing,
                                 uint8_t destination,
                                 const uint8_t *datagram, uint16_t len);
typedef void (*m0_rx_report_cb_t)(void *user, uint8_t sender,
                                  uint8_t destination,
                                  uint8_t recommended_format, uint8_t failed,
                                  uint8_t report_wanted, uint8_t not_held);
typedef void (*m0_rx_link_cb_t)(void *user, uint8_t sender,
                                uint8_t destination, uint8_t flags,
                                uint8_t recommended_format,
                                uint16_t capability);
typedef void (*m0_rx_identification_cb_t)(void *user, uint8_t sender,
                                          const uint8_t *callsign,
                                          uint8_t callsign_len,
                                          uint16_t capability,
                                          uint8_t station_id_valid,
                                          uint32_t station_id,
                                          uint8_t clash_valid,
                                          uint8_t clash_number,
                                          uint32_t clash_id);
typedef void (*m0_rx_fail_cb_t)(void *user, uint8_t sender,
                                uint8_t destination, uint8_t format,
                                uint8_t payload_symbols);
typedef void (*m0_rx_header_fail_cb_t)(void *user);

typedef struct {
    int16_t ring[M0_OFDM_RX_RING_SAMPLES];
    union {
        struct {
            int32_t sum_re[OFDM_CARRIERS];
            int32_t sum_im[OFDM_CARRIERS];
        } train;
        int8_t llr[M0_OFDM_CW_BITS];
        /* Quarter-wave half-difference for the complex cyclic-prefix
         * search; only live in SEARCH, before LLR/check storage is used. */
        struct {
            int16_t q[M0_OFDM_RX_RING_SAMPLES];
        } search;
    } l;
    union {
        struct {
            int16_t fft_re[512];
            int16_t fft_im[512];
            int16_t h_re[OFDM_CARRIERS];
            int16_t h_im[OFDM_CARRIERS];
            int16_t train_re[6][OFDM_CARRIERS];
            int16_t train_im[6][OFDM_CARRIERS];
            uint16_t perm[M0_OFDM_MAX_CODED_BITS];
        } demod;
#if M0_OFDM_ENABLE_Z32
        struct {
            int8_t chk[M0_OFDM_PAYLOAD_CHK_BYTES];
            int16_t row_tmp[27u * M0_OFDM_PAYLOAD_MAX_Z];
        } decode;
#else
        int8_t chk[M0_OFDM_PAYLOAD_EDGES * M0_OFDM_PAYLOAD_Z];
#endif
    } u;
    m0_rx_frame_cb_t callback;
    m0_rx_report_cb_t report_callback;
    m0_rx_link_cb_t link_callback;
    m0_rx_identification_cb_t identification_callback;
    m0_rx_fail_cb_t fail_callback;
    m0_rx_header_fail_cb_t header_fail_callback;
    void *user;
    uint32_t from_key;
    uint32_t for_key;
    uint8_t has_for;
    uint8_t is_announcement;
    uint16_t ring_pos;
    uint16_t filled;
    uint16_t collect_base;
    uint16_t collect_wait;
    int16_t timing_shift;
    int32_t cp_sa_re;
    int32_t cp_sa_im;
    int32_t cp_sb_re;
    int32_t cp_sb_im;
    int32_t cp_s2a;
    int32_t cp_s2b;
    int32_t cp_cre;
    int32_t cp_cim;
    int32_t dc_est;
    int32_t best_score;
    int32_t cp_score;
    uint16_t snr_q8;
    int16_t rot_re;
    int16_t rot_im;
    int16_t step_re;
    int16_t step_im;
    int16_t cfo_step_re;
    int16_t cfo_step_im;
    int16_t cfo_nco_re;
    int16_t cfo_nco_im;
    uint8_t cfo_active;
    uint8_t cp_run;
    uint8_t cp_armed;
    uint8_t state;
    uint8_t symbol_index;
    uint8_t llr_shift;
    uint8_t sender;
    uint8_t destination;
    uint8_t burst_number;
    uint8_t payload_symbols;
    uint8_t format;
    uint8_t kind;
    uint8_t short_per[M0_OFDM_PAYLOAD_KB];
#if M0_OFDM_ENABLE_Z32
    uint8_t decode_iter;
    uint8_t decode_row;
    uint8_t decode_block;
    uint8_t has_transmit_item;
    uint8_t transmit_item_len;
    uint8_t transmit_item[6];
    uint8_t has_tune_item;
    uint8_t tune_item;
    uint16_t carrier_snr_q8[OFDM_CARRIERS];
#endif
} m0_rx_t;

void m0_rx_init(m0_rx_t *rx, m0_rx_frame_cb_t callback, void *user);
void m0_rx_set_report_callback(m0_rx_t *rx, m0_rx_report_cb_t callback);
void m0_rx_set_link_callback(m0_rx_t *rx, m0_rx_link_cb_t callback);
void m0_rx_set_identification_callback(m0_rx_t *rx,
                                       m0_rx_identification_cb_t callback);
void m0_rx_set_fail_callback(m0_rx_t *rx, m0_rx_fail_cb_t callback);
void m0_rx_set_header_fail_callback(m0_rx_t *rx,
                                    m0_rx_header_fail_cb_t callback);
void m0_rx_push_sample(m0_rx_t *rx, int16_t sample);
#if M0_OFDM_ENABLE_Z32
/* True while the bounded, row-sliced Z=32 payload decode is in progress. */
uint8_t m0_rx_busy(const m0_rx_t *rx);
/* Advances a pending payload decode by up to max_rows check rows. While
 * busy, incoming samples are ignored so the ring can hold row scratch. */
void m0_rx_service(m0_rx_t *rx, uint16_t max_rows);
/* Transmit item (tag 4) carried by the current data or identification
 * burst: four band-limit nibbles (band 0 in the top nibble) and optional
 * deviation/anchor bytes. Band limit is 15 when the band is not used. */
uint8_t m0_rx_has_transmit_item(const m0_rx_t *rx);
uint8_t m0_rx_transmit_band_limit(const m0_rx_t *rx, uint8_t band);
/* Tune item (tag 6) one-byte value from the current data or
 * identification burst: low nibble used offset, high nibble advice. */
uint8_t m0_rx_has_tune_item(const m0_rx_t *rx);
uint8_t m0_rx_tune_item(const m0_rx_t *rx);
/* Per-carrier linear SNR from the six training symbols, Q8 (256=0 dB),
 * saturated to 65535; valid after channel finalization for the current
 * burst. */
uint16_t m0_rx_carrier_snr_q8(const m0_rx_t *rx, uint8_t carrier);
/* Effective path SNR for adaptation and quality: the lower of the
 * aggregate training SNR and the mean of the 56 per-carrier SNRs. */
uint16_t m0_rx_path_snr_q8(const m0_rx_t *rx);
/* Converts linear SNR Q8 to signed 0.01 dB units for MHI Quality. */
int16_t m0_snr_q8_to_centidb(uint16_t snr_q8);
#endif
uint32_t m0_rx_from_key(const m0_rx_t *rx);
uint32_t m0_rx_for_key(const m0_rx_t *rx);
uint8_t m0_rx_has_for(const m0_rx_t *rx);
uint8_t m0_rx_is_announcement(const m0_rx_t *rx);

/* Accessors for host tests. */
uint8_t m0_tx_codeword_bit(const m0_tx_t *tx, uint16_t pos);
uint8_t m0_tx_info_bit(const m0_tx_t *tx, uint16_t info_index);

/* Receiver signal-to-noise estimate from the six training symbols, linear
 * ratio in Q8 (256 = 0 dB), saturated to 0xffff. Zero before lock. */
uint16_t m0_rx_snr_q8(const m0_rx_t *rx);

/* CRC-32 used by M0LTE LinkAddress keys (poly 0x04C11DB7, init all ones,
 * MSB first, no final invert). */
uint32_t m0_crc32_key(const uint8_t *data, uint16_t len);

#endif
