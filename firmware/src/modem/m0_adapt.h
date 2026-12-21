/*
 * Bounded OFDM-FM adaptive format selection over formats 192..198.
 *
 * Small fixed-point subset of the M0LTE.OfdmFm adaptation rules for the
 * NinoTNC: one training-SNR estimate, seven supported formats, fixed
 * recommendation thresholds, learned station/key peers, random station
 * number and id with clash detection, report/prelude exchange and a
 * bounded query retry/backoff state machine.
 */
#ifndef HELLO_M0_ADAPT_H
#define HELLO_M0_ADAPT_H

#include <stdint.h>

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

#endif /* HELLO_M0_ADAPT_H */
