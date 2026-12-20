/*
 * Bounded OFDM-FM adaptive format selection over formats 192..198.
 *
 * This is the small, fixed-point subset of the M0LTE.OfdmFm adaptation
 * rules that fits the NinoTNC: one flat quality estimate from the six
 * training symbols instead of per-carrier estimates, seven supported
 * formats, fixed recommendation thresholds with no dynamic margin, and a
 * small learned peer table keyed by station number and link-address key.
 *
 * Receiver role: recommend a format from the measured signal quality,
 * step up only after confirmation, step down at once on failure and cap
 * after a failure until two bursts decode.
 *
 * Sender role: choose a format from the last report, age it in 30 s
 * rungs, use two rungs of caution when only our own measurement exists,
 * ask for a report when the report is missing or stale, and obey silence
 * fallbacks. Reports and preludes remain standard M0LTE.OfdmFm fields.
 */
#ifndef HELLO_M0_ADAPT_H
#define HELLO_M0_ADAPT_H

#include <stdint.h>

#define M0_ADAPT_PEERS 8u
#define M0_ADAPT_FIRST_FORMAT 192u
#define M0_ADAPT_FASTEST_FORMAT 198u
#define M0_ADAPT_FRESH_MS 30000ul
#define M0_ADAPT_FORGET_MS 600000ul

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
    uint16_t rx_snr_q8;     /* filtered linear SNR, 256 = 0 dB */
    uint32_t addr_key;      /* learned From key */
    uint32_t last_heard_ms;
    uint32_t rx_measured_ms;
    uint32_t tx_report_ms;
} m0_peer_t;

typedef struct {
    m0_peer_t peer[M0_ADAPT_PEERS];
} m0_adapt_t;

void m0_adapt_init(m0_adapt_t *a);

/* Format helpers over the bounded 192..198 subset. */
uint8_t m0_adapt_clamp_format(uint8_t format);
uint8_t m0_adapt_slower(uint8_t format, uint8_t rungs);
uint8_t m0_adapt_recommend(uint16_t snr_q8, uint8_t cap);

/* Peer table: looks up by station or link-address key, allocating a slot
 * and dropping a peer unheard for ten minutes when needed. */
m0_peer_t *m0_adapt_peer(m0_adapt_t *a, uint8_t station, uint32_t now_ms);
m0_peer_t *m0_adapt_find_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms);
m0_peer_t *m0_adapt_ensure_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms);
void m0_adapt_bind(m0_peer_t *p, uint8_t station, uint32_t key,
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

/* Sending. */
uint8_t m0_adapt_choose(m0_peer_t *p, uint32_t now_ms,
                        uint8_t *report_wanted);
void m0_adapt_sent(m0_peer_t *p);
void m0_adapt_no_answer(m0_peer_t *p);

#endif /* HELLO_M0_ADAPT_H */
