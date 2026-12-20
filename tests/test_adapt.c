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
    m0_adapt_bind(p, 7u, 0x11223344ul, 2000ul);
    CHECK(m0_adapt_find_key(&a, 0x11223344ul, 2000ul) == p, "key lookup");
    q = m0_adapt_ensure_key(&a, 0x55667788ul, 2000ul);
    CHECK(q != NULL && q->addr_known && q->station == 0u, "key alloc");
    m0_adapt_bind(q, 8u, 0x55667788ul, 2000ul);
    CHECK(q->station == 8u && q->addr_key == 0x55667788ul, "bind");
    CHECK(m0_adapt_peer(&a, 8u, 2100ul) == q, "station lookup after key");
    CHECK(m0_adapt_find_key(&a, 0x11223344ul,
                            2000ul + M0_ADAPT_FORGET_MS + 1ul) == NULL,
          "key expired with peer");
    p = m0_adapt_peer(&a, 7u, 2000ul + M0_ADAPT_FORGET_MS + 1ul);
    CHECK(p != NULL && p->station == 7u && !p->addr_known &&
          p->heard_once == 0u && p->rx_recommended == 0u,
          "peer reset after quiet");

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
    m0_adapt_sent(p);
    fmt = m0_adapt_choose(p, 1000ul, &wanted);
    CHECK(fmt == 198u && wanted == 0u, "one unanswered");
    m0_adapt_sent(p);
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

int main(void)
{
    test_format_helpers();
    test_peer_table();
    test_receiver_rules();
    test_sender_rules();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
