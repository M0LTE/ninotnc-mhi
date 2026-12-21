/* Exercise the real main-loop state machine with the default mule image. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The XC16 ISR calling convention is not available on the host. */
#define __attribute__(attrs)
#include "app.c"
#undef __attribute__

void board_enter_stock_bootloader(void)
{
    assert(0);
}

static void test_host_hello(void)
{
    /* The HELLO emitted by both host implementations for client "pdn-qso". */
    static const uint8_t hello[] = {
        0x00u, 0x03u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
        0x02u, 0x10u, 0x06u, 0x01u, 0x01u, 0x80u, 0x02u, 0x07u,
        0x01u, 0x01u, 0x0bu, 0x07u, 0x70u, 0x64u, 0x6eu, 0x2du,
        0x71u, 0x73u, 0x6fu, 0xd9u, 0x59u, 0x00u
    };
    uint8_t decoded[96];
    int16_t decoded_len;
    wire_msg_t reply;
    uint16_t i;

    app_init();
    for (i = 0u; i < sizeof(hello); i++) {
        host_rx_byte(hello[i]);
    }

    assert(g_session_active);
    assert(g_utx_head > 2u);
    assert(g_utx[0] == 0u && g_utx[g_utx_head - 1u] == 0u);
    for (i = 1u; i < g_utx_head - 1u; i++) {
        g_cobs_rx[i - 1u] = g_utx[i];
    }
    decoded_len = wire_cobs_decode(g_cobs_rx, (uint16_t)(g_utx_head - 2u),
                                   decoded, sizeof(decoded));
    assert(decoded_len > 0);
    assert(wire_parse(decoded, (uint16_t)decoded_len, &reply));
    assert(reply.version == 1u && reply.type == MSG_HELLO_ACK);
    assert(reply.payload[0] == 1u && rd_u32(reply.payload + 13u) == FEAT_SUPPORTED);
}

static void test_congestion_retry(void)
{
    app_init();
    g_session_active = 1u;
    g_evt_head = EVT_RING_SIZE - 1u;
    g_everyone_congestion_full = 1u;
    g_addrs[0].valid = 1u;
    g_addrs[0].kind = 2u;
    g_addrs[0].congestion_full = 1u;
    g_addr_count = 1u;
    g_txq[0].used = 1u;
    assert(queue_remove(0u, 0u, 0u));
    assert(g_retry_writable);
    assert(g_everyone_congestion_full && g_addrs[0].congestion_full);

    /* Release just enough room for Everyone, then the key-only address. */
    g_evt_tail = 5u;
    service_writable();
    assert(!g_everyone_congestion_full && g_addrs[0].congestion_full);
    assert(g_retry_writable);
    g_evt_tail += 9u;
    service_writable();
    assert(!g_retry_writable && !g_addrs[0].congestion_full);
    assert(evt_free() == 0u);
}

static void test_expired_lease(void)
{
    app_init();
    g_session_active = 1u;
    g_ms_ticks = LEASE_TIMEOUT_MS;
    g_txq[0].used = 1u;
    g_txq[0].len = 1u;
    app_service();
    assert(!g_session_active && !g_txq[0].used && !PIN_PTT_LAT);
    assert(g_burst_counter == 0u);
}

static void test_busy_and_led_expiry(void)
{
    uint32_t i;
    app_init();
    pulse_arm(&g_own_tail, 0u, 0u, OWN_TAIL_MS);
    for (i = 0; i < 135000ul; i++) {
        g_ms_ticks = (uint16_t)i;
        service_channel_and_occupancy();
        service_leds();
        assert(g_busy_state == (i < OWN_TAIL_MS));
        assert(PIN_PKT_LAT == (i < BOOT_BLINK_MS));
    }
}

int main(void)
{
    pulse_t pulse = {0};
    uint32_t elapsed;

    assert(!pulse_poll(&pulse, 0x8001u));
    /* End exactly at zero, then stay idle through two complete wraps. */
    pulse_arm(&pulse, 65436u, 0u, 100u);
    for (elapsed = 0; elapsed < 132000ul; elapsed++) {
        assert(pulse_poll(&pulse, (uint16_t)(65436u + elapsed)) ==
               (elapsed < 100u));
    }

    /* Delayed OFDM blink crossing wrap, then a replacement pulse. */
    pulse_arm(&pulse, 65336u, 160u, 80u);
    assert(!pulse_poll(&pulse, 65495u));
    assert(pulse_poll(&pulse, 65496u));
    assert(pulse_poll(&pulse, 0u));
    assert(!pulse_poll(&pulse, 40u));
    pulse_arm(&pulse, 45u, 0u, 80u);
    pulse_arm(&pulse, 100u, 0u, 80u);
    assert(pulse_poll(&pulse, 125u));
    assert(!pulse_poll(&pulse, 181u));
    assert(!pulse_poll(&pulse, 40000u));
    test_host_hello();
    test_congestion_retry();
    test_expired_lease();
    test_busy_and_led_expiry();
    puts("application tests passed");
    return 0;
}
