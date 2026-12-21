#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/m0_adapt.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } \
} while (0)

static void test_format_helpers(void)
{
    CHECK(m0_adapt_clamp_format(191u) == 198u, "clamp faster");
    CHECK(m0_adapt_clamp_format(192u) == 192u, "clamp first");
    CHECK(m0_adapt_clamp_format(198u) == 198u, "clamp fastest");
    CHECK(m0_adapt_clamp_format(199u) == 192u, "clamp unsupported");
    CHECK(m0_adapt_clamp_format(255u) == 192u, "clamp high");
    CHECK(m0_adapt_slower(198u, 1u) == 197u, "slower 1");
    CHECK(m0_adapt_slower(198u, 6u) == 192u, "slower 6");
    CHECK(m0_adapt_slower(192u, 3u) == 192u, "slower floor");
    CHECK(m0_adapt_slower(197u, 5u) == 192u, "slower clamp");

    CHECK(m0_adapt_recommend(0u, 0u) == 192u, "snr none");
    CHECK(m0_adapt_recommend(1399u, 0u) == 192u, "below first");
    CHECK(m0_adapt_recommend(1400u, 0u) == 192u, "first threshold");
    CHECK(m0_adapt_recommend(1500u, 0u) == 193u, "second threshold");
    CHECK(m0_adapt_recommend(1600u, 0u) == 194u, "third threshold");
    CHECK(m0_adapt_recommend(2000u, 0u) == 198u, "fastest threshold");
    CHECK(m0_adapt_recommend(4000u, 0u) == 198u, "saturated fast");
    CHECK(m0_adapt_recommend(4000u, 195u) == 195u, "ceiling");
    CHECK(m0_adapt_recommend(4000u, 193u) == 193u, "low ceiling");
    CHECK(m0_adapt_recommend(1200u, 197u) == 192u, "ceiling no quality");
}

static void test_peer_table(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    m0_peer_t *q;
    uint8_t i;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 7u, 1000ul);
    CHECK(p != NULL && p->station == 7u && p->used, "peer alloc");
    CHECK(m0_adapt_peer(&a, 7u, 2000ul) == p, "peer lookup");
    m0_adapt_bind(&a, p, 7u, 0x11223344ul, 2000ul);
    CHECK(m0_adapt_find_key(&a, 0x11223344ul, 2000ul) == p, "key lookup");
    q = m0_adapt_ensure_key(&a, 0x55667788ul, 2000ul);
    CHECK(q != NULL && q->addr_known && q->station == 0u, "key alloc");
    m0_adapt_bind(&a, q, 8u, 0x55667788ul, 2000ul);
    CHECK(q->station == 8u && q->addr_key == 0x55667788ul, "bind");
    CHECK(m0_adapt_peer(&a, 8u, 2100ul) == q, "station lookup after key");
    CHECK(m0_adapt_find_key(&a, 0x11223344ul,
                            2000ul + M0_ADAPT_FORGET_MS + 1ul) == NULL,
          "key expired with peer");
    p = m0_adapt_peer(&a, 7u, 2000ul + M0_ADAPT_FORGET_MS + 1ul);
    CHECK(p != NULL && p->station == 7u && !p->addr_known &&
          p->heard_once == 0u && p->rx_recommended == 0u,
          "peer reset after quiet");

    /* A host-created unknown-key placeholder must not shadow the peer
     * that later binds the same learned From key. */
    m0_adapt_init(&a);
    q = m0_adapt_ensure_key(&a, 0xabcdef01ul, 1000ul);
    CHECK(q != NULL && q->station == 0u && !q->heard_once,
          "placeholder key peer");
    p = m0_adapt_peer(&a, 17u, 1100ul);
    CHECK(p != NULL && p != q, "station peer separate");
    m0_adapt_bind(&a, p, 17u, 0xabcdef01ul, 1100ul);
    CHECK(m0_adapt_find_key(&a, 0xabcdef01ul, 1100ul) == p &&
          p->station == 17u && p->heard_once && !q->used,
          "placeholder cleared on key bind");

    m0_adapt_init(&a);
    for (i = 1u; i <= M0_ADAPT_PEERS; i++) {
        p = m0_adapt_peer(&a, i, (uint32_t)i * 10ul);
        CHECK(p != NULL, "fill peer %u", (unsigned)i);
    }
    p = m0_adapt_peer(&a, 33u, 1000ul);
    CHECK(p != NULL && p->station == 33u, "peer evict oldest");
}

static void test_receiver_rules(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint8_t fmt;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 5u, 1000ul);
    CHECK(p != NULL, "rx peer");

    /* First three measurements may raise the recommendation at once. */
    m0_adapt_heard_decoded(p, 192u, 1400u, 1000ul);
    CHECK(p->rx_recommended == 192u, "low first rec %u",
          (unsigned)p->rx_recommended);
    m0_adapt_heard_decoded(p, 192u, 2000u, 2000ul);
    CHECK(p->rx_recommended == 198u, "early raise %u",
          (unsigned)p->rx_recommended);
    CHECK(p->rx_pending == 0u, "early pending");

    /* After settling, a faster format waits for a second burst. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 6u, 1000ul);
    m0_adapt_heard_decoded(p, 192u, 1400u, 1000ul);
    m0_adapt_heard_decoded(p, 192u, 1400u, 2000ul);
    m0_adapt_heard_decoded(p, 192u, 1400u, 3000ul);
    m0_adapt_heard_decoded(p, 192u, 1400u, 4000ul);
    CHECK(p->rx_recommended == 192u && p->rx_pending == 0u,
          "settled low rec %u pending %u", (unsigned)p->rx_recommended,
          (unsigned)p->rx_pending);
    m0_adapt_heard_decoded(p, 192u, 4000u, 5000ul);
    CHECK(p->rx_recommended == 192u && p->rx_pending == 198u,
          "step pending rec %u pending %u", (unsigned)p->rx_recommended,
          (unsigned)p->rx_pending);
    m0_adapt_heard_decoded(p, 192u, 4000u, 6000ul);
    CHECK(p->rx_recommended == 198u && p->rx_pending == 0u,
          "step confirmed rec %u pending %u", (unsigned)p->rx_recommended,
          (unsigned)p->rx_pending);

    /* A failure caps one rung below the failed format at once. */
    m0_adapt_heard_failed(p, 197u, 4000u, 7000ul);
    CHECK(p->rx_cap == 196u, "failure cap %u", (unsigned)p->rx_cap);
    CHECK(p->rx_recommended <= 196u, "failure drop %u",
          (unsigned)p->rx_recommended);
    CHECK(p->rx_recommended == 196u, "failure rec %u",
          (unsigned)p->rx_recommended);
    m0_adapt_heard_decoded(p, 196u, 4000u, 8000ul);
    CHECK(p->rx_cap == 196u, "cap still after one good");
    m0_adapt_heard_decoded(p, 196u, 4000u, 9000ul);
    CHECK(p->rx_cap == 0u, "cap cleared after two");
    CHECK(p->rx_recommended == 196u && p->rx_pending == 198u,
          "post-cap pending rec %u pending %u",
          (unsigned)p->rx_recommended, (unsigned)p->rx_pending);
    m0_adapt_heard_decoded(p, 196u, 4000u, 10000ul);
    CHECK(p->rx_recommended == 198u, "post-cap rec %u",
          (unsigned)p->rx_recommended);

    /* Failure of the first observed burst leaves first-contact format. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 9u, 1000ul);
    m0_adapt_heard_failed(p, 198u, 0u, 1000ul);
    CHECK(p->rx_recommended == 192u && p->rx_cap == 197u &&
          p->rx_measures == 0u, "first failure rec %u cap %u",
          (unsigned)p->rx_recommended, (unsigned)p->rx_cap);

    /* Reported drop is due only until told. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 10u, 1000ul);
    m0_adapt_heard_decoded(p, 192u, 4000u, 1000ul);
    fmt = m0_adapt_report_for(p);
    CHECK(fmt == 198u && p->rx_told == 198u, "told %u", (unsigned)fmt);
    CHECK(m0_adapt_report_drop_due(p) == 0u, "drop not due");
    m0_adapt_heard_failed(p, 198u, 4000u, 2000ul);
    CHECK(m0_adapt_report_drop_due(p) == 1u, "drop due");
    fmt = m0_adapt_report_for(p);
    CHECK(fmt == p->rx_recommended && m0_adapt_report_drop_due(p) == 0u,
          "drop told");
}

static void test_sender_rules(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint8_t wanted = 2u;
    uint8_t fmt;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 3u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 192u && wanted == 1u, "cold %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);

    /* Own measurement drives a cautious two-rung-slower start. */
    m0_adapt_heard_decoded(p, 192u, 4000u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 196u && wanted == 1u, "own estimate %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);

    /* A fresh report is obeyed directly. */
    m0_adapt_heard_report(p, 198u, 0u, 5000ul);
    fmt = m0_adapt_choose(p, 5000ul, &wanted);
    CHECK(fmt == 198u && wanted == 0u, "fresh report %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);
    fmt = m0_adapt_choose(p, 5000ul + 29999ul, &wanted);
    CHECK(fmt == 198u && wanted == 0u, "just fresh %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);
    fmt = m0_adapt_choose(p, 5000ul + 30000ul, &wanted);
    CHECK(fmt == 197u && wanted == 1u, "aged 30s %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);
    fmt = m0_adapt_choose(p, 5000ul + 60000ul, &wanted);
    CHECK(fmt == 196u && wanted == 1u, "aged 60s %u wanted %u",
          (unsigned)fmt, (unsigned)wanted);

    /* Ageing stops at the slower of the report and our own two-rung estimate. */
    fmt = m0_adapt_choose(p, 5000ul + 300000ul, &wanted);
    CHECK(fmt == 196u && wanted == 1u, "aged floor %u", (unsigned)fmt);

    /* Silence fallback and report request. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 4u, 1000ul);
    m0_adapt_heard_report(p, 198u, 0u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 198u && wanted == 0u, "silence fresh");
    m0_adapt_sent(p, 0u, 0u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 198u && wanted == 0u, "one unanswered");
    m0_adapt_sent(p, 0u, 0u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 198u && wanted == 1u, "two unanswered asks");
    m0_adapt_no_answer(p);
    m0_adapt_no_answer(p);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 196u && wanted == 1u, "two silences %u", (unsigned)fmt);
    m0_adapt_no_answer(p);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 192u && wanted == 1u, "three silences %u", (unsigned)fmt);

    /* Unsupported recommendations clamp to the bounded subset. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 11u, 1000ul);
    m0_adapt_heard_report(p, 10u, 0u, 1000ul);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 198u, "faster band clamped %u", (unsigned)fmt);
    m0_adapt_heard_report(p, 240u, 0u, 2000ul);
    fmt = m0_adapt_choose(p, 2000ul, &wanted);
    CHECK(fmt == 192u, "slower band clamped %u", (unsigned)fmt);

    /* A prelude with no recommendation is heard but not a report. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 12u, 1000ul);
    m0_adapt_heard_report(p, 198u, 0u, 1000ul);
    m0_adapt_no_answer(p);
    m0_adapt_heard_report(p, 0u, 0u, 2000ul);
    CHECK(p->tx_report_format == 198u && p->tx_silences == 1u,
          "no-recommendation report");
    CHECK(p->tx_unanswered == 0u, "no-recommendation heard");
}

static void test_station_numbers(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint8_t i;
    uint8_t s;
    uint8_t cnum = 0u;
    uint32_t cid = 0ul;
    uint8_t first;
    uint32_t first_id;

    m0_adapt_init(&a);
    CHECK(m0_adapt_own_station(&a) == 0u && m0_adapt_own_id(&a) == 0ul,
          "no identity");
    CHECK(m0_adapt_ident_due(&a, 1000ul) == 0u, "no ident without id");
    for (i = 1u; i <= 63u; i++) {
        if (i != 42u) {
            m0_adapt_note_station(&a, i, 1000ul);
        }
    }
    m0_adapt_set_identity(&a, 0x12345678ul, 1000ul);
    CHECK(m0_adapt_own_station(&a) == 42u, "unseen station %u",
          (unsigned)m0_adapt_own_station(&a));
    CHECK(m0_adapt_own_id(&a) != 0ul, "own id nonzero");
    first = m0_adapt_own_station(&a);
    first_id = m0_adapt_own_id(&a);
    m0_adapt_set_identity(&a, 0x87654321ul, 2000ul);
    CHECK(m0_adapt_own_station(&a) == first &&
          m0_adapt_own_id(&a) == first_id, "identity set once");
    CHECK(m0_adapt_ident_due(&a, 1000ul) == 1u, "first ident due");
    m0_adapt_mark_identified(&a, 5000ul);
    CHECK(m0_adapt_ident_due(&a, 5000ul + M0_ADAPT_IDENT_MS - 1u) == 0u,
          "ident fresh");
    CHECK(m0_adapt_ident_due(&a, 5000ul + M0_ADAPT_IDENT_MS) == 1u,
          "ident aged");

    /* Direct own-number header moves the station at once. */
    s = m0_adapt_own_station(&a);
    first_id = m0_adapt_own_id(&a);
    CHECK(m0_adapt_heard_header(&a, s, 6000ul) == 1u, "own header clash");
    CHECK(m0_adapt_own_station(&a) != s && m0_adapt_own_id(&a) != first_id &&
          m0_adapt_ident_due(&a, 6000ul) == 1u, "moved on own header");

    /* All 63 heard picks the least recently heard. */
    m0_adapt_init(&a);
    for (i = 1u; i <= 63u; i++) {
        m0_adapt_note_station(&a, i,
                              (i == 9u) ? 1000ul : 400000ul);
    }
    m0_adapt_set_identity(&a, 1ul, 500000ul);
    CHECK(m0_adapt_own_station(&a) == 9u, "oldest heard station %u",
          (unsigned)m0_adapt_own_station(&a));

    /* Changed id resets the peer, owes a delayed Clash, and a received
     * Clash cancels it and can move us when it names our number and id. */
    m0_adapt_init(&a);
    m0_adapt_set_identity(&a, 0x13579bdful, 1000ul);
    p = m0_adapt_peer(&a, 5u, 1000ul);
    m0_adapt_bind(&a, p, 5u, 0x11112222ul, 1000ul);
    m0_adapt_heard_identification(&a, 5u, 1u, 0xaaaa0001ul, 0u, 0u, 0ul,
                                  1000ul);
    CHECK(m0_adapt_find_station(&a, 5u, 1100ul) != NULL, "peer exists");
    m0_adapt_heard_identification(&a, 5u, 1u, 0xaaaa0002ul, 0u, 0u, 0ul,
                                  2000ul);
    CHECK(m0_adapt_find_station(&a, 5u, 2100ul) == NULL,
          "peer reset on id change");
    CHECK(m0_adapt_clash_pending(&a, 2000ul, &cnum, &cid) == 0u,
          "clash waits random delay");
    CHECK(m0_adapt_clash_pending(&a, 12001ul, &cnum, &cid) == 1u &&
          cnum == 5u && cid == 0xaaaa0002ul, "clash due %u/%08lx",
          (unsigned)cnum, (unsigned long)cid);
    m0_adapt_heard_identification(&a, 6u, 1u, 0xbbbb0001ul, 1u, 5u,
                                  0xaaaa0002ul, 13000ul);
    CHECK(m0_adapt_clash_pending(&a, 14000ul, &cnum, &cid) == 0u,
          "heard clash cancels owed");
    CHECK(a.station_id_seen[5] == 0ul, "clash clears id record");
    s = m0_adapt_own_station(&a);
    m0_adapt_heard_identification(&a, 6u, 1u, 0xbbbb0001ul, 1u, s,
                                  m0_adapt_own_id(&a), 15000ul);
    CHECK(m0_adapt_own_station(&a) != s, "clash naming us moves station");
}

static void test_query_rules(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint8_t i;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 4u, 1000ul);
    m0_adapt_heard_report(p, 198u, 0u, 1000ul);
    m0_adapt_sent(p, 1u, 1000u, 2000ul);
    CHECK(p->tx_query_state == 1u, "awaiting report");
    CHECK(m0_adapt_query_due(&a, p, 6999ul) == 0u, "not due yet");
    CHECK(m0_adapt_query_due(&a, p, 7000ul) == 1u &&
          p->tx_query_state == 2u, "query owed");
    CHECK(m0_adapt_query_blocks(p) == 1u, "query blocks data");
    m0_adapt_query_sent(&a, p, 7000ul);
    CHECK(p->tx_query_state == 3u && p->tx_query_count == 1u,
          "query sent state %u count %u",
          (unsigned)p->tx_query_state, (unsigned)p->tx_query_count);
    CHECK(m0_adapt_query_due(&a, p, 8500ul) == 0u, "query wait running");
    CHECK(m0_adapt_query_due(&a, p, 11000ul) == 1u, "second query owed");
    m0_adapt_heard_report(p, 198u, 0u, 12000ul);
    CHECK(p->tx_query_state == 0u && p->tx_query_count == 0u &&
          m0_adapt_query_blocks(p) == 0u, "report clears query");

    m0_adapt_heard_decoded(p, 198u, 3000u, 13000ul);
    m0_adapt_sent(p, 1u, 1000u, 14000ul);
    CHECK(p->tx_query_state == 1u, "awaiting again");
    m0_adapt_heard_decoded(p, 198u, 3000u, 15000ul);
    CHECK(p->tx_query_state == 0u, "header clears await");

    /* Six unanswered queries then give up and unblock traffic. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 8u, 1000ul);
    m0_adapt_heard_report(p, 198u, 0u, 1000ul);
    m0_adapt_sent(p, 1u, 1000u, 2000ul);
    CHECK(m0_adapt_query_due(&a, p, 7000ul) == 1u, "first owed");
    for (i = 1u; i < M0_ADAPT_QUERY_MAX; i++) {
        uint32_t now = 7000ul + (uint32_t)i * 70000ul;
        m0_adapt_query_sent(&a, p, now);
        CHECK(p->tx_query_count == i, "query count %u",
              (unsigned)p->tx_query_count);
        CHECK(m0_adapt_query_due(&a, p, now + 65000ul) == 1u,
              "query reowed");
    }
    m0_adapt_query_sent(&a, p, 800000ul);
    CHECK(p->tx_query_count == M0_ADAPT_QUERY_MAX, "capped count");
    CHECK(m0_adapt_query_due(&a, p, 850000ul) == 0u &&
          p->tx_query_state == 3u, "sixth query still waiting");
    CHECK(m0_adapt_path_state(p) == 1u, "path queried while sixth wait");
    CHECK(m0_adapt_query_due(&a, p, 800000ul + 65000ul) == 0u &&
          p->tx_query_state == 0u && m0_adapt_query_blocks(p) == 0u,
          "query given up state %u", (unsigned)p->tx_query_state);
    CHECK(m0_adapt_path_state(p) == 2u, "path gone after give up");
    m0_adapt_heard_decoded(p, 192u, 3000u, 900000ul);
    CHECK(m0_adapt_path_state(p) == 0u, "path up after heard");

    /* Awaiting a first report is still Up; an owed or sent query is
     * BeingQueried; a report or any header clears a gone path. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 13u, 1000ul);
    CHECK(m0_adapt_path_state(p) == 0u, "path start");
    m0_adapt_heard_report(p, 198u, 0u, 1000ul);
    m0_adapt_sent(p, 1u, 1000u, 2000ul);
    CHECK(m0_adapt_path_state(p) == 0u, "path awaiting first report");
    CHECK(m0_adapt_query_due(&a, p, 7000ul) == 1u, "path query owed");
    CHECK(m0_adapt_path_state(p) == 1u, "path owed queried");
    m0_adapt_query_sent(&a, p, 7000ul);
    CHECK(m0_adapt_path_state(p) == 1u, "path sent queried");
    m0_adapt_heard_report(p, 198u, 0u, 8000ul);
    CHECK(m0_adapt_path_state(p) == 0u, "path report clears query");
    m0_adapt_heard_failed(p, 192u, 0u, 9000ul);
    CHECK(m0_adapt_path_state(p) == 0u, "path failed heard");
}

#if M0_OFDM_ENABLE_Z32
static void test_drive_tune_codec(void)
{
    m0_tune_t t;

    CHECK(m0_adapt_tune_decode(0x32u, &t) == 1u &&
          t.used == 2u && t.advised_valid == 1u &&
          t.advised == 3u && t.barred == 0u, "tune decode advice");
    CHECK(m0_adapt_tune_decode(0x4Fu, &t) == 1u &&
          t.used == 0u && t.advised_valid == 1u &&
          t.advised == 0u && t.barred == 1u, "tune decode barred low clamp");
    CHECK(m0_adapt_tune_decode(0xFAu, &t) == 1u &&
          t.used == 0u && t.advised_valid == 0u &&
          t.barred == 0u, "tune decode none");
    CHECK(m0_adapt_tune_decode(0x8Au, &t) == 1u &&
          t.used == 0u && t.advised_valid == 0u &&
          t.barred == 0u, "tune decode invalid high ignored");
    CHECK(m0_adapt_tune_encode(2u, 1u, 3u, 0u) == 0x32u,
          "tune encode advice");
    CHECK(m0_adapt_tune_encode(3u, 1u, 1u, 1u) == 0x53u,
          "tune encode barred");
    CHECK(m0_adapt_tune_encode(0u, 0u, 0u, 0u) == 0xF0u,
          "tune encode none");
    CHECK(m0_adapt_tune_encode(0u, 0u, 0u, 1u) == 0x40u,
          "tune encode no advice barred");
    CHECK(m0_adapt_tune_encode(7u, 1u, 9u, 0u) == 0x33u,
          "tune encode clamp");
}

static void test_drive_receiver_rules(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint32_t now = 1000ul;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 7u, now);
    CHECK(p != NULL && p->drive_advice_valid == 0u,
          "drive advice starts absent");
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now);
    CHECK(p->drive_advice_valid == 1u && p->drive_advice == 0u,
          "drive first decoded advice 0");

    /* Two paired trial gains raise the advice one decibel. */
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 100ul);
    CHECK(p->drive_trial_pending == 1u, "drive first trial pending");
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 200ul);
    CHECK(p->drive_advice == 0u && p->drive_gain_run == 1u &&
          p->drive_trial_pending == 0u, "drive first gain run %u",
          (unsigned)p->drive_gain_run);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 300ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 400ul);
    CHECK(p->drive_advice == 1u && p->drive_advice_bursts > 0u &&
          p->drive_gain_run == 0u, "drive advice raised %u",
          (unsigned)p->drive_advice);

    /* Two misses bar the next offset for ten minutes. */
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 3000, now + 500ul);
    m0_adapt_drive_heard_decoded(p, 192u, 2u, 3000, now + 600ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 3000, now + 700ul);
    CHECK(p->drive_miss_run == 1u, "drive first miss %u",
          (unsigned)p->drive_miss_run);
    m0_adapt_drive_heard_decoded(p, 192u, 2u, 3000, now + 800ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 3000, now + 900ul);
    CHECK(p->drive_bar_offset == 2u &&
          p->drive_bar_until >= now + 600000ul &&
          p->drive_miss_run == 0u, "drive bar offset %u until %lu",
          (unsigned)p->drive_bar_offset,
          (unsigned long)p->drive_bar_until);
    /* A high-quality trial while the offset is barred is not measured. */
    m0_adapt_drive_heard_decoded(p, 192u, 2u, 9000, now + 1000ul);
    CHECK(p->drive_trial_pending == 0u && p->drive_advice == 1u,
          "drive barred trial ignored");

    /* A healthy opening failure soon after a rise takes one decibel back. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 8u, now);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 10ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 20ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 30ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 40ul);
    CHECK(p->drive_advice == 1u, "drive rise before failure");
    m0_adapt_drive_heard_failed(p, 192u, 950, now + 50ul);
    CHECK(p->drive_advice == 0u, "drive failure undo %u",
          (unsigned)p->drive_advice);

    /* A much weaker opening leaves the drive alone. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 9u, now);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 10ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 20ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 30ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 40ul);
    m0_adapt_drive_heard_failed(p, 192u, 500, now + 50ul);
    CHECK(p->drive_advice == 1u, "drive weak failure keeps advice %u",
          (unsigned)p->drive_advice);

    /* The peer's Transmit band 6 limit caps the advice offset. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 10u, now);
    p->transmit_valid = 1u;
    p->transmit_len = 4u;
    p->transmit_item[3] = 0x7Fu; /* band 6 limit 7 dB = 1 dB offset */
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now);
    m0_adapt_drive_heard_decoded(p, 192u, 2u, 5000, now + 10ul);
    CHECK(p->drive_trial_pending == 0u, "drive over cap not a trial");
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 20ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 30ul);
    CHECK(p->drive_trial_pending == 1u, "drive within cap trial");
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 40ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 2000, now + 50ul);
    CHECK(p->drive_trial_pending == 1u, "drive second trial pending");
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 60ul);
    CHECK(p->drive_advice == 1u, "drive capped rise %u",
          (unsigned)p->drive_advice);
    p->transmit_item[3] = 0x1Fu; /* cap 1 dB below format drive -> 0 */
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 70ul);
    m0_adapt_drive_heard_decoded(p, 192u, 1u, 9000, now + 80ul);
    CHECK(p->drive_trial_pending == 0u, "drive unavailable band no trial");
}

static void test_drive_sender_rules(void)
{
    m0_adapt_t a;
    m0_peer_t *p;
    uint8_t byte = 0u;
    uint8_t trial = 0u;
    uint8_t off;
    uint32_t now = 1000ul;
    uint8_t i;

    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 5u, now);
    CHECK(m0_adapt_can_tune(p, 1u, 5u, now) == 0u,
          "lower cannot tune before heard");
    m0_adapt_bind(&a, p, 5u, 0x11223344ul, now);
    CHECK(m0_adapt_can_tune(p, 1u, 5u, now) == 1u,
          "lower can tune after heard");
    CHECK(m0_adapt_can_tune(p, 8u, 5u, now) == 0u, "higher waits for tune item");
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 0u, now, &byte) == 0u,
          "no tune item before advice");

    /* First Tune item from the peer gives advice 1 and starts the exchange. */
    m0_adapt_heard_tune(p, 0x10u, 1u, now);
    CHECK(p->tune_heard == 1u && p->advised_valid == 1u &&
          p->advised_offset == 1u && p->advised_barred == 0u,
          "heard tune advice 1");
    off = m0_adapt_drive_choose(p, 192u, now, &trial);
    CHECK(off == 1u && trial == 0u, "drive choose advice %u trial %u",
          (unsigned)off, (unsigned)trial);
    for (i = 0u; i < 13u; i++) {
        m0_adapt_drive_sent(p, 192u, 1u, 0u, now + (uint32_t)i);
    }
    off = m0_adapt_drive_choose(p, 192u, now + 20ul, &trial);
    CHECK(off == 2u && trial == 1u, "drive trial due off %u trial %u",
          (unsigned)off, (unsigned)trial);
    off = m0_adapt_drive_choose(p, 193u, now + 20ul, &trial);
    CHECK(off == 1u && trial == 0u, "drive format change reset");

    /* Our own advice to the peer appears in the Tune item. */
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, now + 30ul);
    CHECK(p->drive_advice_valid == 1u && p->drive_advice == 0u,
          "sender receiver advice 0");
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 0u, now + 30ul, &byte) == 1u &&
          byte == 0x00u, "tune news advice 0 byte %02x", (unsigned)byte);
    m0_adapt_tune_sent(p, byte, now + 30ul);
    CHECK(p->tune_sent_high == 0u && p->tune_bursts_since_sent == 0u,
          "tune sent state");
    m0_adapt_drive_sent(p, 192u, 1u, 0u, now + 40ul);
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 0u, now + 40ul, &byte) == 0u,
          "unchanged tune item suppressed");
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 1u, now + 40ul, &byte) == 1u &&
          byte == 0x01u, "driven burst carries tune %02x", (unsigned)byte);
    for (i = 0u; i < 8u; i++) {
        m0_adapt_drive_sent(p, 192u, 1u, 0u, now + 50ul + (uint32_t)i);
    }
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 0u, now + 60ul, &byte) == 1u &&
          byte == 0x00u, "tune item repeat after eight");
    m0_adapt_tune_sent(p, byte, now + 60ul);

    /* A receiver bar makes the high nibble carry no-trials. */
    p->drive_bar_offset = 1u;
    p->drive_bar_until = now + 600000ul;
    CHECK(m0_adapt_tune_for(p, 1u, 5u, 192u, 0u, now + 70ul, &byte) == 1u &&
          byte == 0x40u, "tune barred byte %02x", (unsigned)byte);

    /* An incoming no-trials form stops trials after the hold. */
    m0_adapt_heard_tune(p, 0x40u, 1u, now + 80ul);
    CHECK(p->advised_offset == 0u && p->advised_barred == 1u,
          "incoming barred advice");
    p->sent_format = 192u;
    p->sent_format_held = 12u;
    p->sent_since_settled = 4u;
    off = m0_adapt_drive_choose(p, 192u, now + 90ul, &trial);
    CHECK(off == 0u && trial == 0u && m0_adapt_drive_barred(p, now + 90ul) == 1u,
          "barred sender no trial");

    /* Sixteen unraised trials bar that drive on the sender. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 6u, now);
    m0_adapt_bind(&a, p, 6u, 0x55667788ul, now);
    m0_adapt_heard_tune(p, 0x10u, 1u, now);
    p->sent_format = 192u;
    p->sent_format_held = 12u;
    p->sent_since_settled = 4u;
    p->sent_trials = 16u;
    m0_adapt_heard_tune(p, 0x10u, 1u, now + 100ul);
    CHECK(p->sent_trials == 0u && p->sent_bar_offset == 2u &&
          p->sent_bar_until >= now + 600000ul,
          "sender trial bar offset %u until %lu",
          (unsigned)p->sent_bar_offset,
          (unsigned long)p->sent_bar_until);
    off = m0_adapt_drive_choose(p, 192u, now + 110ul, &trial);
    CHECK(off == 1u && trial == 0u, "sender bar stops trial");

    /* Three unanswered items back off, doubling, then resume. */
    m0_adapt_init(&a);
    p = m0_adapt_peer(&a, 9u, 1000ul);
    m0_adapt_bind(&a, p, 9u, 0xaabbccddul, 1000ul);
    m0_adapt_drive_heard_decoded(p, 192u, 0u, 1000, 1100ul);
    for (i = 0u; i < 3u; i++) {
        CHECK(m0_adapt_tune_for(p, 1u, 9u, 192u, 1u,
                                1200ul + (uint32_t)i, &byte) == 1u,
              "backoff tune %u", (unsigned)i);
        m0_adapt_tune_sent(p, byte, 1200ul + (uint32_t)i);
    }
    CHECK(m0_adapt_can_tune(p, 1u, 9u, 1202ul) == 0u &&
          p->tune_give_up_until >= 61200ul,
          "backoff gives up until %lu",
          (unsigned long)p->tune_give_up_until);
    CHECK(m0_adapt_can_tune(p, 1u, 9u, 61202ul) == 1u,
          "backoff expires");
    m0_adapt_heard_tune(p, 0xF0u, 0u, 62000ul);
    CHECK(p->tune_heard == 1u && p->tune_give_up_until == 0ul,
          "heard tune clears backoff");
}
#endif

int main(void)
{
    test_format_helpers();
    test_peer_table();
    test_station_numbers();
    test_receiver_rules();
    test_sender_rules();
    test_query_rules();
#if M0_OFDM_ENABLE_Z32
    test_drive_tune_codec();
    test_drive_receiver_rules();
    test_drive_sender_rules();
#endif
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
