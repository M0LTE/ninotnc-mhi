#include "modem/m0_adapt.h"

#include <string.h>

/* Linear SNR thresholds (Q8, 256 = 0 dB) for formats 192..198. */
static const M0_OFDM_PROG_CONST uint16_t m0_adapt_need_q8[7] = {
    1400u, 1500u, 1600u, 1700u, 1800u, 1900u, 2000u
};

static const M0_OFDM_PROG_CONST uint16_t m0_adapt_query_wait_ms[M0_ADAPT_QUERY_MAX] = {
    2000u, 4000u, 8000u, 16000u, 32000u, 60000u
};

void m0_adapt_init(m0_adapt_t *a)
{
    if (a != NULL) {
        memset(a, 0, sizeof(*a));
    }
}

static uint32_t rng_next(m0_adapt_t *a)
{
    uint32_t x = a->rng;
    if (x == 0ul) {
        x = 0x6d2b79f5ul;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    a->rng = x;
    return x;
}

static uint8_t pick_station(m0_adapt_t *a, uint32_t now_ms)
{
    uint8_t start = (uint8_t)(rng_next(a) % 63u);
    uint8_t i;
    uint8_t best = 1u;
    uint32_t best_age = 0ul;

    for (i = 0u; i < 63u; i++) {
        uint8_t s = (uint8_t)(((uint16_t)start + i) % 63u + 1u);
        uint32_t heard = a->station_heard_ms[s];
        if (heard == 0ul ||
            (uint32_t)(now_ms - heard) > M0_ADAPT_FORGET_MS) {
            return s;
        }
        if ((uint32_t)(now_ms - heard) >= best_age) {
            best_age = (uint32_t)(now_ms - heard);
            best = s;
        }
    }
    return best;
}

static void move_own(m0_adapt_t *a, uint32_t now_ms)
{
    uint8_t old = a->own_station;

    if (old != 0u) {
        /* A station leaving a number does not take it again soon. */
        a->station_heard_ms[old] = (now_ms != 0ul) ? now_ms : 1ul;
        a->station_id_seen[old] = 0ul;
        a->station_id_at_ms[old] = 0ul;
    }
    a->own_station = pick_station(a, now_ms);
    a->own_id = rng_next(a);
    if (a->own_id == 0ul) {
        a->own_id = 0x5a5a5a5aul;
    }
    a->ident_sent = 0u;
    a->last_ident_ms = 0ul;
}

void m0_adapt_set_identity(m0_adapt_t *a, uint32_t seed, uint32_t now_ms)
{
    if (a == NULL || a->own_station != 0u) {
        return;
    }
    a->rng = (seed != 0ul) ? seed : 0x1f123bb5ul;
    a->own_station = pick_station(a, now_ms);
    a->own_id = rng_next(a);
    if (a->own_id == 0ul) {
        a->own_id = 0x5a5a5a5aul;
    }
    a->ident_sent = 0u;
    a->last_ident_ms = 0ul;
}

uint8_t m0_adapt_own_station(const m0_adapt_t *a)
{
    return (a == NULL) ? 0u : a->own_station;
}

uint32_t m0_adapt_own_id(const m0_adapt_t *a)
{
    return (a == NULL) ? 0ul : a->own_id;
}

void m0_adapt_note_station(m0_adapt_t *a, uint8_t station, uint32_t now_ms)
{
    if (a != NULL && station >= 1u && station <= 63u) {
        a->station_heard_ms[station] = (now_ms != 0ul) ? now_ms : 1ul;
    }
}

static m0_peer_t *find_peer_station(m0_adapt_t *a, uint8_t station,
                                    uint32_t now_ms)
{
    uint8_t i;
    m0_peer_t *p;

    if (a == NULL || station == 0u) {
        return NULL;
    }
    for (i = 0u; i < M0_ADAPT_PEERS; i++) {
        p = &a->peer[i];
        if (p->used && p->station == station) {
            if (p->heard_once &&
                (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FORGET_MS) {
                memset(p, 0, sizeof(*p));
                return NULL;
            }
            return p;
        }
    }
    return NULL;
}

static void note_header_seen(m0_adapt_t *a, uint8_t sender, uint32_t now_ms)
{
    m0_peer_t *p = find_peer_station(a, sender, now_ms);
    if (p != NULL && p->tx_query_state == 1u) {
        p->tx_query_state = 0u;
        p->tx_query_at_ms = 0ul;
    }
    if (p != NULL) {
        p->tx_path_gone = 0u;
    }
}

uint8_t m0_adapt_heard_header(m0_adapt_t *a, uint8_t sender, uint32_t now_ms)
{
    if (a == NULL || sender == 0u || sender > 63u) {
        return 0u;
    }
    if (a->own_station != 0u && sender == a->own_station) {
        move_own(a, now_ms);
        return 1u;
    }
    m0_adapt_note_station(a, sender, now_ms);
    note_header_seen(a, sender, now_ms);
    return 0u;
}

static void reset_peer_station(m0_adapt_t *a, uint8_t station)
{
    uint8_t i;
    if (a == NULL) {
        return;
    }
    for (i = 0u; i < M0_ADAPT_PEERS; i++) {
        if (a->peer[i].used && a->peer[i].station == station) {
            memset(&a->peer[i], 0, sizeof(a->peer[i]));
        }
    }
}

void m0_adapt_heard_identification(m0_adapt_t *a, uint8_t sender,
                                   uint8_t id_valid, uint32_t station_id,
                                   uint8_t clash_valid, uint8_t clash_number,
                                   uint32_t clash_id, uint32_t now_ms)
{
    if (a == NULL || sender == 0u || sender > 63u) {
        return;
    }
    if (a->own_station != 0u && sender == a->own_station) {
        move_own(a, now_ms);
        return;
    }
    m0_adapt_note_station(a, sender, now_ms);
    note_header_seen(a, sender, now_ms);

    if (id_valid != 0u && station_id != 0ul) {
        uint32_t old = a->station_id_seen[sender];
        uint32_t old_at = a->station_id_at_ms[sender];
        if (old != 0ul && old != station_id) {
            reset_peer_station(a, sender);
            if (a->own_station != 0u && old_at != 0ul &&
                (uint32_t)(now_ms - old_at) <= M0_ADAPT_FORGET_MS) {
                uint32_t delay = rng_next(a) % 10001ul;
                a->clash_pending = 1u;
                a->clash_station = sender;
                a->clash_id = station_id;
                a->clash_at_ms = now_ms + delay;
            }
        }
        a->station_id_seen[sender] = station_id;
        a->station_id_at_ms[sender] = (now_ms != 0ul) ? now_ms : 1ul;
    }
    if (clash_valid != 0u && clash_number >= 1u && clash_number <= 63u) {
        if (a->clash_pending != 0u &&
            a->clash_station == clash_number) {
            a->clash_pending = 0u;
        }
        a->station_id_seen[clash_number] = 0ul;
        a->station_id_at_ms[clash_number] = 0ul;
        if (a->own_station != 0u && clash_number == a->own_station &&
            clash_id == a->own_id) {
            move_own(a, now_ms);
        }
    }
}

uint8_t m0_adapt_ident_due(const m0_adapt_t *a, uint32_t now_ms)
{
    if (a == NULL || a->own_station == 0u) {
        return 0u;
    }
    if (!a->ident_sent) {
        return 1u;
    }
    return (uint8_t)((uint32_t)(now_ms - a->last_ident_ms) >=
                     M0_ADAPT_IDENT_MS);
}

void m0_adapt_mark_identified(m0_adapt_t *a, uint32_t now_ms)
{
    if (a != NULL) {
        a->ident_sent = 1u;
        a->last_ident_ms = now_ms;
    }
}

uint8_t m0_adapt_clash_pending(const m0_adapt_t *a, uint32_t now_ms,
                               uint8_t *number, uint32_t *id)
{
    if (a == NULL || !a->clash_pending ||
        (int32_t)(now_ms - a->clash_at_ms) < 0) {
        return 0u;
    }
    if (number != NULL) {
        *number = a->clash_station;
    }
    if (id != NULL) {
        *id = a->clash_id;
    }
    return 1u;
}

void m0_adapt_clash_sent(m0_adapt_t *a, uint32_t now_ms)
{
    (void)now_ms;
    if (a != NULL && a->clash_pending) {
        a->station_id_seen[a->clash_station] = 0ul;
        a->station_id_at_ms[a->clash_station] = 0ul;
        a->clash_pending = 0u;
    }
}

uint8_t m0_adapt_clamp_format(uint8_t format)
{
    if (format < M0_ADAPT_FIRST_FORMAT) {
        return M0_ADAPT_FASTEST_FORMAT;
    }
    if (format > M0_ADAPT_FASTEST_FORMAT) {
        return M0_ADAPT_FIRST_FORMAT;
    }
    return format;
}

uint8_t m0_adapt_slower(uint8_t format, uint8_t rungs)
{
    format = m0_adapt_clamp_format(format);
    if ((uint16_t)format <= (uint16_t)M0_ADAPT_FIRST_FORMAT + rungs) {
        return M0_ADAPT_FIRST_FORMAT;
    }
    return (uint8_t)(format - rungs);
}

uint8_t m0_adapt_recommend(uint16_t snr_q8, uint8_t cap)
{
    uint8_t f;
    uint8_t limit = M0_ADAPT_FASTEST_FORMAT;
    uint8_t best = M0_ADAPT_FIRST_FORMAT;

    if (snr_q8 == 0u) {
        return M0_ADAPT_FIRST_FORMAT;
    }
    if (cap != 0u) {
        cap = m0_adapt_clamp_format(cap);
        if (cap < limit) {
            limit = cap;
        }
    }
    for (f = M0_ADAPT_FIRST_FORMAT; f <= limit; f++) {
        if (snr_q8 >= M0_PRD_U16(m0_adapt_need_q8, f - M0_ADAPT_FIRST_FORMAT)) {
            best = f;
        } else {
            break;
        }
    }
    return best;
}

static void peer_clear(m0_peer_t *p)
{
    memset(p, 0, sizeof(*p));
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
    p->tune_sent_high = 0xFFu;
    p->sent_bar_offset = 0xFFu;
    p->drive_bar_offset = 0xFFu;
#endif
}

static void peer_expire(m0_peer_t *p, uint32_t now_ms)
{
    if (p->used && p->heard_once &&
        (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FORGET_MS) {
        peer_clear(p);
    }
}

static m0_peer_t *peer_alloc(m0_adapt_t *a, uint32_t now_ms)
{
    uint8_t i;
    m0_peer_t *oldest = NULL;

    for (i = 0u; i < M0_ADAPT_PEERS; i++) {
        m0_peer_t *p = &a->peer[i];
        peer_expire(p, now_ms);
        if (!p->used) {
            peer_clear(p);
            return p;
        }
        if (oldest == NULL || !p->heard_once ||
            (oldest->heard_once &&
             (int32_t)(p->last_heard_ms - oldest->last_heard_ms) < 0)) {
            oldest = p;
        }
    }
    if (oldest != NULL) {
        peer_clear(oldest);
    }
    return oldest;
}

m0_peer_t *m0_adapt_find_station(m0_adapt_t *a, uint8_t station,
                                 uint32_t now_ms)
{
    return find_peer_station(a, station, now_ms);
}

m0_peer_t *m0_adapt_peer(m0_adapt_t *a, uint8_t station, uint32_t now_ms)
{
    uint8_t i;
    m0_peer_t *p;

    if (a == NULL || station == 0u || station > 63u) {
        return NULL;
    }
    for (i = 0u; i < M0_ADAPT_PEERS; i++) {
        p = &a->peer[i];
        peer_expire(p, now_ms);
        if (p->used && p->station == station) {
            return p;
        }
    }
    p = peer_alloc(a, now_ms);
    if (p == NULL) {
        return NULL;
    }
    p->used = 1u;
    p->station = station;
    p->last_heard_ms = now_ms;
    return p;
}

m0_peer_t *m0_adapt_find_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms)
{
    uint8_t i;
    m0_peer_t *p;

    if (a == NULL || key == 0ul) {
        return NULL;
    }
    for (i = 0u; i < M0_ADAPT_PEERS; i++) {
        p = &a->peer[i];
        peer_expire(p, now_ms);
        if (p->used && p->addr_known && p->addr_key == key) {
            return p;
        }
    }
    return NULL;
}

m0_peer_t *m0_adapt_ensure_key(m0_adapt_t *a, uint32_t key, uint32_t now_ms)
{
    m0_peer_t *p;

    p = m0_adapt_find_key(a, key, now_ms);
    if (p != NULL) {
        return p;
    }
    p = peer_alloc(a, now_ms);
    if (p == NULL) {
        return NULL;
    }
    p->used = 1u;
    p->last_heard_ms = now_ms;
    if (key != 0ul) {
        p->addr_known = 1u;
        p->addr_key = key;
    }
    return p;
}

void m0_adapt_bind(m0_adapt_t *a, m0_peer_t *p, uint8_t station, uint32_t key,
                   uint32_t now_ms)
{
    if (p == NULL) {
        return;
    }
    if (station != 0u && station <= 63u) {
        p->station = station;
    }
    if (key != 0ul) {
        if (a != NULL) {
            uint8_t i;
            for (i = 0u; i < M0_ADAPT_PEERS; i++) {
                m0_peer_t *q = &a->peer[i];
                if (q == p || !q->used || !q->addr_known ||
                    q->addr_key != key) {
                    continue;
                }
                q->addr_known = 0u;
                q->addr_key = 0ul;
                if (q->station == 0u || !q->heard_once) {
                    peer_clear(q);
                }
            }
        }
        p->addr_known = 1u;
        p->addr_key = key;
    }
    p->last_heard_ms = now_ms;
    p->heard_once = 1u;
}

void m0_adapt_heard_decoded(m0_peer_t *p, uint8_t format, uint16_t snr_q8,
                            uint32_t now_ms)
{
    uint8_t want;

    if (p == NULL) {
        return;
    }
    (void)format;
    p->tx_path_gone = 0u;
    if (p->tx_query_state == 1u) {
        p->tx_query_state = 0u;
        p->tx_query_at_ms = 0ul;
    }
    if (p->heard_once &&
        (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FORGET_MS) {
        uint8_t station = p->station;
        uint8_t addr_known = p->addr_known;
        uint32_t addr_key = p->addr_key;
        peer_clear(p);
        p->used = 1u;
        p->station = station;
        p->addr_known = addr_known;
        p->addr_key = addr_key;
    }
    if (!p->heard_once ||
        (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FRESH_MS) {
        p->rx_measures = 0u;
        p->rx_snr_q8 = 0u;
        p->rx_pending = 0u;
    }
    p->heard_once = 1u;
    p->last_heard_ms = now_ms;
    p->tx_unanswered = 0u;
    if (snr_q8 != 0u) {
        if (p->rx_measures == 0u) {
            p->rx_snr_q8 = snr_q8;
        } else if (p->rx_measures < 3u) {
            p->rx_snr_q8 = snr_q8;
        } else {
            p->rx_snr_q8 = (uint16_t)(((uint32_t)p->rx_snr_q8 + snr_q8) >> 1);
        }
        p->rx_measured_ms = now_ms;
        if (p->rx_measures < 255u) {
            p->rx_measures++;
        }
    }
    p->rx_good++;
    if (p->rx_good >= 2u) {
        p->rx_cap = 0u;
    }
    want = m0_adapt_recommend(p->rx_snr_q8, p->rx_cap);
    if (p->rx_recommended == 0u || want <= p->rx_recommended ||
        p->rx_measures <= 3u) {
        p->rx_recommended = want;
        p->rx_pending = 0u;
    } else if (want > p->rx_recommended) {
        if (p->rx_pending == 0u) {
            p->rx_pending = want;
        } else {
            p->rx_recommended = (want < p->rx_pending) ? want : p->rx_pending;
            p->rx_pending = 0u;
        }
    }
}

void m0_adapt_heard_failed(m0_peer_t *p, uint8_t format, uint16_t snr_q8,
                           uint32_t now_ms)
{
    uint8_t cap;

    if (p == NULL) {
        return;
    }
    p->tx_path_gone = 0u;
    if (p->tx_query_state == 1u) {
        p->tx_query_state = 0u;
        p->tx_query_at_ms = 0ul;
    }
    if (!p->heard_once ||
        (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FRESH_MS) {
        p->rx_measures = 0u;
        p->rx_snr_q8 = 0u;
    }
    if (snr_q8 != 0u && p->rx_measures == 0u) {
        uint16_t q = (uint16_t)(snr_q8 >> 1);
        p->rx_snr_q8 = (q != 0u) ? q : 1u;
        p->rx_measures = 1u;
        p->rx_measured_ms = now_ms;
    }
    p->heard_once = 1u;
    p->last_heard_ms = now_ms;
    p->tx_unanswered = 0u;
    cap = m0_adapt_slower(format, 1u);
    if (p->rx_cap == 0u || cap < p->rx_cap) {
        p->rx_cap = cap;
    }
    p->rx_good = 0u;
    p->rx_pending = 0u;
    p->rx_recommended = m0_adapt_recommend(p->rx_snr_q8, p->rx_cap);
}

void m0_adapt_heard_report(m0_peer_t *p, uint8_t recommended, uint8_t failed,
                           uint32_t now_ms)
{
    (void)failed;
    if (p == NULL) {
        return;
    }
    p->heard_once = 1u;
    p->last_heard_ms = now_ms;
    p->tx_unanswered = 0u;
    p->tx_path_gone = 0u;
    if (p->tx_query_state == 1u) {
        p->tx_query_state = 0u;
        p->tx_query_at_ms = 0ul;
    }
    if (recommended != 0u) {
        p->tx_report_format = m0_adapt_clamp_format(recommended);
        p->tx_report_ms = now_ms;
        p->tx_silences = 0u;
        p->tx_query_state = 0u;
        p->tx_query_count = 0u;
        p->tx_query_at_ms = 0ul;
    }
}

uint8_t m0_adapt_report_for(m0_peer_t *p)
{
    if (p == NULL || p->rx_recommended == 0u) {
        return 0u;
    }
    p->rx_told = p->rx_recommended;
    return p->rx_recommended;
}

uint8_t m0_adapt_report_drop_due(m0_peer_t *p)
{
    if (p == NULL || p->rx_recommended == 0u || p->rx_told == 0u) {
        return 0u;
    }
    return (uint8_t)(p->rx_recommended < p->rx_told);
}

uint8_t m0_adapt_choose(m0_peer_t *p, uint32_t now_ms,
                        uint8_t *report_wanted)
{
    uint8_t fmt;
    uint8_t wanted;

    if (report_wanted != NULL) {
        *report_wanted = 1u;
    }
    if (p == NULL || !p->heard_once ||
        (uint32_t)(now_ms - p->last_heard_ms) > M0_ADAPT_FORGET_MS) {
        return M0_ADAPT_FIRST_FORMAT;
    }
    if (p->tx_report_format != 0u) {
        uint32_t age = (uint32_t)(now_ms - p->tx_report_ms);
        uint8_t rungs = (uint8_t)(age / M0_ADAPT_FRESH_MS);
        uint8_t original = p->tx_report_format;
        if (rungs > 6u) {
            rungs = 6u;
        }
        fmt = m0_adapt_slower(original, rungs);
        wanted = (age >= M0_ADAPT_FRESH_MS) ? 1u : 0u;
        if (p->rx_recommended != 0u) {
            uint8_t floor = m0_adapt_slower(p->rx_recommended, 2u);
            uint8_t limit = (floor < original) ? floor : original;
            if (fmt < limit) {
                fmt = limit;
            }
        }
    } else {
        wanted = 1u;
        if (p->rx_recommended != 0u) {
            fmt = m0_adapt_slower(p->rx_recommended, 2u);
        } else {
            fmt = M0_ADAPT_FIRST_FORMAT;
        }
    }
    if (p->tx_silences >= 3u) {
        fmt = M0_ADAPT_FIRST_FORMAT;
    } else if (p->tx_silences == 2u) {
        fmt = m0_adapt_slower(fmt, 2u);
    }
    if (p->tx_silences != 0u || p->tx_unanswered >= 2u) {
        wanted = 1u;
    }
    if (report_wanted != NULL) {
        *report_wanted = wanted;
    }
    return m0_adapt_clamp_format(fmt);
}

void m0_adapt_sent(m0_peer_t *p, uint8_t report_wanted,
                   uint16_t airtime_ms, uint32_t now_ms)
{
    if (p == NULL) {
        return;
    }
    if (p->tx_unanswered < 255u) {
        p->tx_unanswered++;
    }
    if (report_wanted != 0u && (p->tx_query_state == 0u ||
                                p->tx_query_state == 1u)) {
        if (p->tx_query_state == 0u) {
            p->tx_query_count = 0u;
        }
        p->tx_query_state = 1u;
        p->tx_query_at_ms = now_ms + 3000ul +
                            2ul * (uint32_t)airtime_ms;
    }
}

uint8_t m0_adapt_query_due(m0_adapt_t *a, m0_peer_t *p, uint32_t now_ms)
{
    (void)a;
    if (p == NULL) {
        return 0u;
    }
    if (p->tx_query_state == 1u &&
        (int32_t)(now_ms - p->tx_query_at_ms) >= 0) {
        p->tx_query_state = 2u;
        return 1u;
    }
    if (p->tx_query_state == 2u) {
        return 1u;
    }
    if (p->tx_query_state == 3u &&
        (int32_t)(now_ms - p->tx_query_at_ms) >= 0) {
        if (p->tx_query_count >= M0_ADAPT_QUERY_MAX) {
            p->tx_query_state = 0u;
            p->tx_query_count = 0u;
            p->tx_query_at_ms = 0ul;
            p->tx_path_gone = 1u;
            return 0u;
        }
        p->tx_query_state = 2u;
        return 1u;
    }
    return 0u;
}

void m0_adapt_query_sent(m0_adapt_t *a, m0_peer_t *p, uint32_t now_ms)
{
    uint16_t wait;
    if (p == NULL || p->tx_query_state != 2u) {
        return;
    }
    if (p->tx_query_count < M0_ADAPT_QUERY_MAX) {
        p->tx_query_count++;
    }
    wait = M0_PRD_U16(m0_adapt_query_wait_ms, p->tx_query_count - 1u);
    if (a != NULL) {
        wait = (uint16_t)(wait + (uint16_t)(rng_next(a) % 1001ul));
    }
    p->tx_query_state = 3u;
    p->tx_query_at_ms = now_ms + (uint32_t)wait;
}

uint8_t m0_adapt_query_blocks(const m0_peer_t *p)
{
    if (p == NULL) {
        return 0u;
    }
    return (uint8_t)(p->tx_query_state == 2u || p->tx_query_state == 3u);
}

uint8_t m0_adapt_path_state(const m0_peer_t *p)
{
    if (p == NULL) {
        return 0u;
    }
    if (p->tx_path_gone != 0u) {
        return 2u;
    }
    if (p->tx_query_state >= 2u) {
        return 1u;
    }
    return 0u;
}

void m0_adapt_no_answer(m0_peer_t *p)
{
    if (p != NULL && p->tx_silences < 255u) {
        p->tx_silences++;
    }
}

#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
#define M0_ADAPT_BAR_MS 600000ul
#define M0_ADAPT_BAR_MAX_MS 86400000ul
#define M0_ADAPT_TUNE_BACKOFF_MS 60000ul
#define M0_ADAPT_TUNE_BACKOFF_MAX_MS 3600000ul
#define M0_ADAPT_DRIVE_HOLD_BURSTS 10u
#define M0_ADAPT_DRIVE_EARLY_PACE 4u
#define M0_ADAPT_DRIVE_EARLY_WINDOW 20u
#define M0_ADAPT_DRIVE_LATE_PACE 20u
#define M0_ADAPT_DRIVE_GAIN_CDB 50
#define M0_ADAPT_DRIVE_UNDO_BURSTS 5u
#define M0_ADAPT_SENDER_TRIALS_BAR 16u

static uint8_t m0_time_before(uint32_t now, uint32_t until)
{
    return (uint8_t)((int32_t)(now - until) < 0);
}

static uint32_t m0_bar_ms(uint8_t count)
{
    uint32_t ms = M0_ADAPT_BAR_MS;
    uint8_t i;
    for (i = 0u; i < count && ms < M0_ADAPT_BAR_MAX_MS; i++) {
        ms <<= 1;
    }
    return (ms > M0_ADAPT_BAR_MAX_MS) ? M0_ADAPT_BAR_MAX_MS : ms;
}

static uint8_t m0_peer_max_drive(const m0_peer_t *p, uint8_t format)
{
    uint8_t limit;
    (void)format;
    if (p == NULL || !p->transmit_valid || p->transmit_len < 4u) {
        return M0_ADAPT_DRIVE_MAX;
    }
    limit = (uint8_t)((p->transmit_item[3] >> 4) & 0x0Fu);
    if (limit == 15u || limit < 6u) {
        return 0u;
    }
    limit = (uint8_t)(limit - 6u);
    return (limit > M0_ADAPT_DRIVE_MAX) ? M0_ADAPT_DRIVE_MAX : limit;
}

uint8_t m0_adapt_tune_decode(uint8_t tune_byte, m0_tune_t *out)
{
    uint8_t used = (uint8_t)(tune_byte & 0x0Fu);
    uint8_t high = (uint8_t)(tune_byte >> 4);
    m0_tune_t local;

    if (out == NULL) {
        out = &local;
    }
    out->used = (used <= M0_ADAPT_DRIVE_MAX) ? used : 0u;
    out->advised_valid = 0u;
    out->advised = 0u;
    out->barred = 0u;
    if (high <= M0_ADAPT_DRIVE_MAX) {
        out->advised_valid = 1u;
        out->advised = high;
    } else if (high >= 4u && high <= 7u) {
        out->advised_valid = 1u;
        out->advised = (uint8_t)(high - 4u);
        out->barred = 1u;
    }
    return 1u;
}

uint8_t m0_adapt_tune_encode(uint8_t used_offset, uint8_t advised_valid,
                             uint8_t advised, uint8_t barred)
{
    uint8_t used;
    uint8_t high;

    used = (used_offset > M0_ADAPT_DRIVE_MAX) ? M0_ADAPT_DRIVE_MAX :
           used_offset;
    if (advised_valid != 0u) {
        if (advised > M0_ADAPT_DRIVE_MAX) {
            advised = M0_ADAPT_DRIVE_MAX;
        }
        high = (uint8_t)(advised + ((barred != 0u) ? 4u : 0u));
    } else {
        high = (barred != 0u) ? 4u : M0_ADAPT_TUNE_NONE;
    }
    return (uint8_t)(used | (uint8_t)(high << 4));
}

void m0_adapt_heard_tune(m0_peer_t *p, uint8_t tune_byte,
                         uint8_t addressed_to_us, uint32_t now)
{
    m0_tune_t tune;
    uint8_t old;

    if (p == NULL) {
        return;
    }
    (void)m0_adapt_tune_decode(tune_byte, &tune);
    p->tune_heard = 1u;
    p->tune_sent_since_heard = 0u;
    p->tune_give_up_until = 0ul;
    p->tune_backoff_count = 0u;
    if (addressed_to_us == 0u) {
        return;
    }
    old = p->advised_valid ? p->advised_offset : 0u;
    if (tune.advised_valid != 0u) {
        if (tune.advised > old) {
            p->sent_trials = 0u;
            if (p->sent_format != 0u) {
                p->sent_bar_until = 0ul;
                p->sent_bar_offset = 0xFFu;
                p->sent_bar_count = 0u;
            }
        } else if (tune.advised <= old &&
                   p->sent_trials >= M0_ADAPT_SENDER_TRIALS_BAR &&
                   p->sent_format != 0u) {
            p->sent_bar_offset = (uint8_t)(old + 1u);
            p->sent_bar_until = (uint32_t)(now +
                                           m0_bar_ms(p->sent_bar_count));
            if (p->sent_bar_count < 255u) {
                p->sent_bar_count++;
            }
            p->sent_trials = 0u;
        }
        p->advised_valid = 1u;
        p->advised_offset = tune.advised;
        p->advised_barred = tune.barred;
    } else {
        p->advised_barred = tune.barred;
    }
}

uint8_t m0_adapt_can_tune(const m0_peer_t *p, uint8_t own_station,
                          uint8_t peer_station, uint32_t now)
{
    if (p == NULL || peer_station == 0u || peer_station > 63u) {
        return 0u;
    }
    if (p->tune_heard != 0u) {
        return 1u;
    }
    if (own_station == 0u || own_station >= peer_station ||
        !p->heard_once) {
        return 0u;
    }
    return (uint8_t)!m0_time_before(now, p->tune_give_up_until);
}

static uint8_t m0_trials_barred_for(const m0_peer_t *p, uint32_t now)
{
    if (p == NULL || !p->drive_advice_valid) {
        return 0u;
    }
    if (m0_time_before(now, p->drive_bar_until) &&
        p->drive_bar_offset == (uint8_t)(p->drive_advice + 1u)) {
        return 1u;
    }
    return 0u;
}

uint8_t m0_adapt_tune_for(m0_peer_t *p, uint8_t own_station, uint8_t dest,
                          uint8_t format, uint8_t used_offset_db,
                          uint32_t now, uint8_t *tune_byte)
{
    uint8_t barred;
    uint8_t high;

    (void)format;
    if (p == NULL || tune_byte == NULL || dest == 0u ||
        dest > 63u) {
        return 0u;
    }
    if (!m0_adapt_can_tune(p, own_station, dest, now)) {
        return 0u;
    }
    barred = m0_trials_barred_for(p, now);
    if (p->drive_advice_valid) {
        high = (uint8_t)(p->drive_advice +
                         ((barred != 0u) ? 4u : 0u));
    } else {
        high = (barred != 0u) ? 4u : M0_ADAPT_TUNE_NONE;
    }
    if (used_offset_db == 0u) {
        if (!p->tune_heard && own_station > dest) {
            return 0u;
        }
        if (!p->drive_advice_valid && barred == 0u) {
            return 0u;
        }
        if (p->tune_bursts_since_sent < 8u &&
            high == p->tune_sent_high) {
            return 0u;
        }
    }
    *tune_byte = m0_adapt_tune_encode(used_offset_db,
                                      p->drive_advice_valid,
                                      p->drive_advice, barred);
    return 1u;
}

void m0_adapt_tune_sent(m0_peer_t *p, uint8_t tune_byte, uint32_t now)
{
    uint32_t wait;
    uint8_t i;

    if (p == NULL) {
        return;
    }
    p->tune_sent_high = (uint8_t)(tune_byte >> 4);
    p->tune_bursts_since_sent = 0u;
    if (p->tune_sent_since_heard < 255u) {
        p->tune_sent_since_heard++;
    }
    if (p->tune_sent_since_heard >= 3u) {
        p->tune_sent_since_heard = 0u;
        wait = M0_ADAPT_TUNE_BACKOFF_MS;
        for (i = 0u; i < p->tune_backoff_count &&
                    wait < M0_ADAPT_TUNE_BACKOFF_MAX_MS; i++) {
            wait <<= 1;
        }
        if (wait > M0_ADAPT_TUNE_BACKOFF_MAX_MS) {
            wait = M0_ADAPT_TUNE_BACKOFF_MAX_MS;
        }
        p->tune_give_up_until = (uint32_t)(now + wait);
        if (p->tune_backoff_count < 255u) {
            p->tune_backoff_count++;
        }
    }
}

uint8_t m0_adapt_drive_choose(const m0_peer_t *p, uint8_t format,
                              uint32_t now, uint8_t *trial)
{
    uint8_t advice;
    uint8_t target;
    uint8_t pace;
    uint8_t is_trial = 0u;

    if (trial != NULL) {
        *trial = 0u;
    }
    if (p == NULL || !p->advised_valid) {
        return 0u;
    }
    advice = p->advised_offset;
    if (advice > M0_ADAPT_DRIVE_MAX) {
        advice = M0_ADAPT_DRIVE_MAX;
    }
    if (p->advised_barred != 0u) {
        return advice;
    }
    target = (uint8_t)(advice + 1u);
    if (target <= M0_ADAPT_DRIVE_MAX &&
        p->sent_format == format &&
        p->sent_format_held >= M0_ADAPT_DRIVE_HOLD_BURSTS &&
        p->sent_since_settled > 0u) {
        pace = (p->sent_since_settled <= M0_ADAPT_DRIVE_EARLY_WINDOW) ?
               M0_ADAPT_DRIVE_EARLY_PACE : M0_ADAPT_DRIVE_LATE_PACE;
        if ((p->sent_since_settled % pace) == 0u &&
            !(m0_time_before(now, p->sent_bar_until) &&
              p->sent_bar_offset == target)) {
            is_trial = 1u;
        }
    }
    if (is_trial != 0u) {
        if (trial != NULL) {
            *trial = 1u;
        }
        return target;
    }
    return advice;
}

void m0_adapt_drive_sent(m0_peer_t *p, uint8_t format, uint8_t offset_db,
                         uint8_t trial, uint32_t now)
{
    (void)offset_db;
    (void)now;
    if (p == NULL) {
        return;
    }
    if (p->sent_format == format) {
        if (p->sent_format_held < 255u) {
            p->sent_format_held++;
        }
    } else {
        p->sent_format = format;
        p->sent_format_held = 1u;
        p->sent_since_settled = 0u;
    }
    if (p->sent_format_held >= M0_ADAPT_DRIVE_HOLD_BURSTS &&
        p->sent_since_settled < 65535u) {
        p->sent_since_settled++;
    }
    if (trial != 0u && p->sent_trials < 255u) {
        p->sent_trials++;
    }
    if (p->tune_bursts_since_sent < 255u) {
        p->tune_bursts_since_sent++;
    }
}

static void m0_drive_finish_trial(m0_peer_t *p, uint8_t format,
                                  int16_t current_cdb, uint32_t now)
{
    int16_t baseline;
    int32_t gain;
    uint8_t max;
    uint8_t advice = p->drive_advice;

    baseline = (int16_t)(((int32_t)p->drive_trial_before_cdb +
                          (int32_t)current_cdb) / 2);
    gain = (int32_t)p->drive_trial_cdb - (int32_t)baseline;
    p->drive_trial_pending = 0u;
    if (gain >= M0_ADAPT_DRIVE_GAIN_CDB) {
        if (p->drive_gain_run < 255u) {
            p->drive_gain_run++;
        }
        p->drive_miss_run = 0u;
        if (p->drive_gain_run >= 2u) {
            max = m0_peer_max_drive(p, format);
            if (p->drive_trial_offset <= max &&
                p->drive_trial_offset > advice) {
                p->drive_advice = p->drive_trial_offset;
                p->drive_advice_bursts = p->drive_bursts;
                p->drive_bar_offset = 0xFFu;
                p->drive_bar_until = 0ul;
                p->drive_bar_count = 0u;
            }
            p->drive_gain_run = 0u;
            p->drive_miss_run = 0u;
        }
    } else {
        if (p->drive_miss_run < 255u) {
            p->drive_miss_run++;
        }
        if (p->drive_miss_run >= 2u) {
            p->drive_bar_offset = p->drive_trial_offset;
            p->drive_bar_until = (uint32_t)(now +
                                            m0_bar_ms(p->drive_bar_count));
            if (p->drive_bar_count < 255u) {
                p->drive_bar_count++;
            }
            p->drive_miss_run = 0u;
        }
    }
}

void m0_adapt_drive_heard_decoded(m0_peer_t *p, uint8_t format,
                                  uint8_t used_offset_db, int16_t quality_cdb,
                                  uint32_t now)
{
    uint8_t advice;
    uint8_t max;
    uint8_t trial;

    if (p == NULL) {
        return;
    }
    if (p->drive_bursts < 65535u) {
        p->drive_bursts++;
    }
    if (!p->drive_advice_valid) {
        p->drive_advice_valid = 1u;
        p->drive_advice = 0u;
        p->drive_advice_bursts = p->drive_bursts;
    }
    advice = p->drive_advice;
    max = m0_peer_max_drive(p, format);
    trial = (uint8_t)((used_offset_db == (uint8_t)(advice + 1u) &&
                       used_offset_db <= max &&
                       !(m0_time_before(now, p->drive_bar_until) &&
                         p->drive_bar_offset == used_offset_db)) ? 1u : 0u);
    if (p->drive_trial_pending != 0u) {
        if (format == p->drive_trial_format && trial == 0u) {
            m0_drive_finish_trial(p, format, quality_cdb, now);
            advice = p->drive_advice;
        } else {
            p->drive_trial_pending = 0u;
        }
    }
    if (trial != 0u && p->drive_format == format &&
        p->drive_offset == advice && p->drive_last_valid != 0u) {
        p->drive_trial_pending = 1u;
        p->drive_trial_offset = used_offset_db;
        p->drive_trial_format = format;
        p->drive_trial_cdb = quality_cdb;
        p->drive_trial_before_cdb = p->drive_last_cdb;
    }
    p->drive_format = format;
    p->drive_offset = used_offset_db;
    p->drive_last_cdb = quality_cdb;
    p->drive_last_valid = 1u;
}

void m0_adapt_drive_heard_failed(m0_peer_t *p, uint8_t format,
                                 int16_t quality_cdb, uint32_t now)
{
    (void)format;
    (void)now;
    if (p == NULL) {
        return;
    }
    if (p->drive_bursts < 65535u) {
        p->drive_bursts++;
    }
    p->drive_trial_pending = 0u;
    if (p->drive_advice_valid && p->drive_advice > 0u &&
        (uint16_t)(p->drive_bursts - p->drive_advice_bursts) <
            M0_ADAPT_DRIVE_UNDO_BURSTS) {
        if (!p->drive_last_valid ||
            (int32_t)quality_cdb >=
                ((int32_t)p->drive_last_cdb - 200)) {
            p->drive_advice--;
            p->drive_gain_run = 0u;
            p->drive_miss_run = 0u;
            p->drive_bar_offset = 0xFFu;
            p->drive_bar_until = 0ul;
            p->drive_bar_count = 0u;
        }
    }
}

uint8_t m0_adapt_drive_advice(const m0_peer_t *p)
{
    if (p == NULL || !p->drive_advice_valid) {
        return 0u;
    }
    return p->drive_advice;
}

uint8_t m0_adapt_drive_advised(const m0_peer_t *p, uint8_t *valid)
{
    if (valid != NULL) {
        *valid = (p != NULL && p->advised_valid) ? 1u : 0u;
    }
    if (p == NULL || !p->advised_valid) {
        return 0u;
    }
    return p->advised_offset;
}

uint8_t m0_adapt_drive_barred(const m0_peer_t *p, uint32_t now)
{
    uint8_t advice;
    if (p == NULL || !p->advised_valid) {
        return 0u;
    }
    if (p->advised_barred != 0u) {
        return 1u;
    }
    advice = p->advised_offset;
    return (uint8_t)((m0_time_before(now, p->sent_bar_until) &&
                      p->sent_bar_offset == (uint8_t)(advice + 1u)) ? 1u :
                     0u);
}


#endif
