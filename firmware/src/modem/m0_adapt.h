/*
 * Bounded OFDM-FM adaptive format selection over formats 192..198.
 *
 * Small fixed-point subset of the M0LTE.OfdmFm adaptation rules for the
 * NinoTNC: one training-SNR estimate, seven supported formats, fixed
 * recommendation thresholds, learned station/key peers, random station
 * number and id with clash detection, report/prelude exchange, a bounded
 * query retry/backoff state machine and, gated on M0_OFDM_ENABLE_Z32, the
 * Tune item, receiver drive advice, trials, bars and sender backoff.
 */
#ifndef HELLO_M0_ADAPT_H
#define HELLO_M0_ADAPT_H

#include <stdint.h>

#include "modem/m0_prog.h"

#define M0_ADAPT_PEERS 8u
#define M0_ADAPT_FIRST_FORMAT 192u
#define M0_ADAPT_FASTEST_FORMAT 198u
#define M0_ADAPT_FRESH_MS 30000ul
#define M0_ADAPT_FORGET_MS 600000ul
#define M0_ADAPT_IDENT_MS 900000ul
#define M0_ADAPT_QUERY_MAX 6u

typedef struct {
    uint8_t used;
    uint8_t heard_once;
    uint8_t station;        /* 1..63, 0 unknown */
    uint8_t addr_known;     /* addr_key holds a learned From key */
    uint8_t rx_recommended; /* 0 none, else 192..198 */
    uint8_t rx_pending;     /* faster format waiting for confirmation */
    uint8_t rx_cap;         /* 0 none, else 192..198 */
    uint8_t rx_good;        /* decoded bursts running */
    uint8_t rx_measures;    /* measurements in current age */
    uint8_t rx_told;        /* last recommendation given to them */
    uint8_t tx_report_format; /* 0 none, else 192..198 */
    uint8_t tx_silences;
    uint8_t tx_unanswered;
    uint8_t tx_query_state; /* 0 none, 1 awaiting report, 2 owed, 3 sent */
    uint8_t tx_query_count;
    uint8_t tx_path_gone;   /* query gave up; clear when station heard */
    uint16_t rx_snr_q8;     /* filtered linear SNR, 256 = 0 dB */
    uint32_t addr_key;      /* learned From key */
    uint32_t last_heard_ms;
    uint32_t rx_measured_ms;
    uint32_t tx_report_ms;
    uint32_t tx_query_at_ms;
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    uint8_t capability_valid;
    uint16_t capability;
    uint8_t transmit_valid;
    uint8_t transmit_len;
    uint8_t transmit_item[6];
    /* Sender side, our bursts to this peer. */
    uint8_t tune_heard;
    uint8_t tune_sent_high;     /* 0xFF before any Tune item sent */
    uint8_t tune_bursts_since_sent;
    uint8_t tune_sent_since_heard;
    uint8_t tune_backoff_count;
    uint32_t tune_give_up_until;
    uint8_t advised_valid;
    uint8_t advised_offset;
    uint8_t advised_barred;
    uint8_t sent_format;
    uint8_t sent_format_held;
    uint16_t sent_since_settled;
    uint8_t sent_trials;
    uint8_t sent_bar_offset;
    uint8_t sent_bar_count;
    uint32_t sent_bar_until;
    /* Receiver side, advice to this peer. */
    uint8_t drive_advice_valid;
    uint8_t drive_advice;
    uint8_t drive_gain_run;
    uint8_t drive_miss_run;
    uint8_t drive_bar_offset;
    uint8_t drive_bar_count;
    uint32_t drive_bar_until;
    uint16_t drive_bursts;
    uint16_t drive_advice_bursts;
    uint8_t drive_format;
    uint8_t drive_offset;
    uint8_t drive_last_valid;
    int16_t drive_last_cdb;
    uint8_t drive_trial_pending;
    uint8_t drive_trial_offset;
    uint8_t drive_trial_format;
    int16_t drive_trial_cdb;
    int16_t drive_trial_before_cdb;
#endif
} m0_peer_t;

typedef struct {
    m0_peer_t peer[M0_ADAPT_PEERS];
    uint8_t own_station;    /* 0 until identity is set */
    uint8_t ident_sent;
    uint8_t clash_pending;
    uint8_t clash_station;
    uint32_t own_id;
    uint32_t rng;
    uint32_t last_ident_ms;
    uint32_t clash_id;
    uint32_t clash_at_ms;
    uint32_t station_heard_ms[64];
    uint32_t station_id_seen[64];
    uint32_t station_id_at_ms[64];
} m0_adapt_t;

void m0_adapt_init(m0_adapt_t *a);

/* Station identity, random numbers and identification/clash bookkeeping. */
void m0_adapt_set_identity(m0_adapt_t *a, uint32_t seed, uint32_t now_ms);
uint8_t m0_adapt_own_station(const m0_adapt_t *a);
uint32_t m0_adapt_own_id(const m0_adapt_t *a);
void m0_adapt_note_station(m0_adapt_t *a, uint8_t station, uint32_t now_ms);
/* Returns 1 when the sender held our number and we moved at once. */
uint8_t m0_adapt_heard_header(m0_adapt_t *a, uint8_t sender, uint32_t now_ms);
void m0_adapt_heard_identification(m0_adapt_t *a, uint8_t sender,
                                   uint8_t id_valid, uint32_t station_id,
                                   uint8_t clash_valid, uint8_t clash_number,
                                   uint32_t clash_id, uint32_t now_ms);
uint8_t m0_adapt_ident_due(const m0_adapt_t *a, uint32_t now_ms);
void m0_adapt_mark_identified(m0_adapt_t *a, uint32_t now_ms);
uint8_t m0_adapt_clash_pending(const m0_adapt_t *a, uint32_t now_ms,
                               uint8_t *number, uint32_t *id);
void m0_adapt_clash_sent(m0_adapt_t *a, uint32_t now_ms);

/* Format helpers over the bounded 192..198 subset. */
uint8_t m0_adapt_clamp_format(uint8_t format);
uint8_t m0_adapt_slower(uint8_t format, uint8_t rungs);
uint8_t m0_adapt_recommend(uint16_t snr_q8, uint8_t cap);

/* Peer table: looks up by station or link-address key, allocating a slot
 * and dropping a peer unheard for ten minutes when needed. */
m0_peer_t *m0_adapt_peer(m0_adapt_t *a, uint8_t station, uint32_t now_ms);
m0_peer_t *m0_adapt_find_station(m0_adapt_t *a, uint8_t station,
                                 uint32_t now_ms);
m0_peer_t *m0_adapt_find_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms);
m0_peer_t *m0_adapt_ensure_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms);
void m0_adapt_bind(m0_adapt_t *a, m0_peer_t *p, uint8_t station, uint32_t key,
                   uint32_t now_ms);

/* Receiving. */
void m0_adapt_heard_decoded(m0_peer_t *p, uint8_t format, uint16_t snr_q8,
                            uint32_t now_ms);
void m0_adapt_heard_failed(m0_peer_t *p, uint8_t format, uint16_t snr_q8,
                           uint32_t now_ms);
void m0_adapt_heard_report(m0_peer_t *p, uint8_t recommended, uint8_t failed,
                           uint32_t now_ms);

/* The recommendation to carry to this peer (0 when none), noting it was
 * told. A 1 from m0_adapt_report_drop_due means the recommendation has
 * fallen below what they were last told, so a lone report is due. */
uint8_t m0_adapt_report_for(m0_peer_t *p);
uint8_t m0_adapt_report_drop_due(m0_peer_t *p);

/* Sending and query state. */
uint8_t m0_adapt_choose(m0_peer_t *p, uint32_t now_ms,
                        uint8_t *report_wanted);
void m0_adapt_sent(m0_peer_t *p, uint8_t report_wanted,
                   uint16_t airtime_ms, uint32_t now_ms);
uint8_t m0_adapt_query_due(m0_adapt_t *a, m0_peer_t *p, uint32_t now_ms);
void m0_adapt_query_sent(m0_adapt_t *a, m0_peer_t *p, uint32_t now_ms);
uint8_t m0_adapt_query_blocks(const m0_peer_t *p);
uint8_t m0_adapt_path_state(const m0_peer_t *p);
void m0_adapt_no_answer(m0_peer_t *p);

#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
/* Adaptive drive: Tune item tag 6, receiver advice and sender trials. */
#define M0_ADAPT_DRIVE_MAX 3u
#define M0_ADAPT_TUNE_NONE 15u

typedef struct {
    uint8_t used;          /* 0..3 dB over the format's own drive */
    uint8_t advised_valid; /* high nibble carried advice 0..3 or 4..7 */
    uint8_t advised;       /* 0..3 */
    uint8_t barred;        /* 4..7 no-trials form */
} m0_tune_t;

uint8_t m0_adapt_tune_decode(uint8_t tune_byte, m0_tune_t *out);
uint8_t m0_adapt_tune_encode(uint8_t used_offset, uint8_t advised_valid,
                             uint8_t advised, uint8_t barred);
void m0_adapt_heard_tune(m0_peer_t *p, uint8_t tune_byte,
                         uint8_t addressed_to_us, uint32_t now);
uint8_t m0_adapt_can_tune(const m0_peer_t *p, uint8_t own_station,
                          uint8_t peer_station, uint32_t now);
uint8_t m0_adapt_tune_for(m0_peer_t *p, uint8_t own_station, uint8_t dest,
                          uint8_t format, uint8_t used_offset_db,
                          uint32_t now, uint8_t *tune_byte);
void m0_adapt_tune_sent(m0_peer_t *p, uint8_t tune_byte, uint32_t now);
uint8_t m0_adapt_drive_choose(const m0_peer_t *p, uint8_t format,
                              uint32_t now, uint8_t *trial);
void m0_adapt_drive_sent(m0_peer_t *p, uint8_t format, uint8_t offset_db,
                         uint8_t trial, uint32_t now);
void m0_adapt_drive_heard_decoded(m0_peer_t *p, uint8_t format,
                                  uint8_t used_offset_db, int16_t quality_cdb,
                                  uint32_t now);
void m0_adapt_drive_heard_failed(m0_peer_t *p, uint8_t format,
                                 int16_t quality_cdb, uint32_t now);
/* Accessors for tests and status. */
uint8_t m0_adapt_drive_advice(const m0_peer_t *p);
uint8_t m0_adapt_drive_advised(const m0_peer_t *p, uint8_t *valid);
uint8_t m0_adapt_drive_barred(const m0_peer_t *p, uint32_t now);
#endif

#endif /* HELLO_M0_ADAPT_H */
