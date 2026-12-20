/*
 * Application layer for the NinoTNC N9600A4r2 "hello world" modem.
 *
 * Host (USB-UART, 57600 8N1) speaks KISS. Over the air it is a single-mode
 * 1200 baud Bell 202 AFSK AX.25 TNC:
 *   - KISS data frames are HDLC framed (FCS appended), NRZI coded and
 *     transmitted on OC1/PWM -> RB10 -> Bessel filter -> DB9 TX.
 *   - ADC samples at 57.6 kHz from RA0 (DB9 RX through U1D). A quadrature
 *     AFSK demodulator, DPLL, NRZI decoder and HDLC deframer feed complete
 *     valid AX.25 frames back to the host as KISS data.
 *   - KISS 0x0D 0x37 jumps to the resident stock bootloader at 0x029400,
 *     so the stock flashtnc.py tool can reflash this image.
 */
#include <xc.h>
#include <stdint.h>
#include <string.h>
#include <libpic30.h>

#include "board.h"
#include "app.h"
#include "modem/ax25.h"
#include "modem/hdlc.h"
#include "modem/kiss.h"
#include "modem/afsk.h"

#define APP_VERSION "0.1.0"
#define APP_VERSION_LONG "0.1.0-hello"

/* Air interface: 16 preamble flags (~107 ms) plus KISS TXDELAY. */
#define TX_PREAMBLE_FLAGS 16u
#define TX_TAIL_FLAGS 2u
#define DEFAULT_TXDELAY_MS 300u
#define DEFAULT_TXTAIL_MS 20u
#define MAX_TXDELAY_MS 2550u
#define MAX_TXTAIL_MS 2550u

/* PWM audio deviation around mid-scale (BOARD_PWM_MID +/- about 100). */
#define TX_AMPLITUDE 100

/* Ring and slot sizes. */
#define URX_RING_SIZE 1024u
#define UTX_RING_SIZE 2048u
#define RX_SLOTS 4u

#define DCD_ENERGY_THRESHOLD 1200

/* LEDs: pulse lengths in millisecond ticks (1 tick = 58 Timer3 samples). */
#define PKT_LED_MS 80u
#define CRC_LED_MS 120u
#define BOOT_BLINK_MS 250u

/* ------------------------------------------------------------------ */
/* Driver state                                                        */
/* ------------------------------------------------------------------ */

/* UART receive ring: U1RX ISR producer, main loop consumer. */
static volatile uint8_t g_urx[URX_RING_SIZE];
static volatile uint16_t g_urx_head;
static volatile uint16_t g_urx_tail;
static volatile uint16_t g_urx_drops;

/* UART transmit ring: main loop producer, U1TX ISR consumer. */
static volatile uint8_t g_utx[UTX_RING_SIZE];
static volatile uint16_t g_utx_head;
static volatile uint16_t g_utx_tail;

/* Millisecond-ish tick: incremented in Timer3 ISR every 58 samples
 * (1.0069 ms) so 16-bit wrap-safe durations are simple. */
static volatile uint16_t g_ms_ticks;
static volatile uint32_t g_uptime_ms;
static uint16_t g_ms_div;

/* TX state. g_tx_state is touched by Timer3 ISR and main. */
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
static afsk_mod_t g_tx_mod;

/* One pending frame (stored without FCS until it is encoded at kickoff).
 * Byte array has room for the two FCS bytes appended in place. */
static uint8_t g_tx_pending[AX25_MAX_PAYLOAD + 2u];
static uint16_t g_tx_pending_len;
static volatile uint8_t g_tx_pending_valid;

static uint16_t g_txdelay_ms;
static uint16_t g_txtail_ms;

/* RX slots: ADC ISR fills one; main drains completed slots. */
static uint8_t g_rx_buf[RX_SLOTS][AX25_MAX_FRAME];
static uint8_t g_rx_scratch[AX25_MAX_FRAME];
static volatile uint8_t g_rx_full[RX_SLOTS];
static volatile uint16_t g_rx_len[RX_SLOTS];
static uint8_t g_rx_active;
static afsk_demod_t g_demod;
static hdlc_rx_t g_hdlc;
static volatile int32_t g_demod_energy;

/* KISS parser lives in main context. */
static kiss_rx_t g_kiss;
static uint8_t g_status_buf[256];

/* Counters. */
static volatile uint32_t g_tx_packets;
static volatile uint32_t g_rx_packets;
static volatile uint32_t g_rx_crc_errors;
static volatile uint32_t g_tx_dropped;
static volatile uint32_t g_kiss_tx_drops;

/* LED pulse deadlines (16-bit wrap-safe tick domain). */
static uint16_t g_pkt_led_until;
static uint16_t g_crc_led_until;

/* TEST TX button debounce. */
static uint8_t g_btn_last;
static uint8_t g_btn_stable;
static uint16_t g_btn_changed_ms;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static uint32_t ms_to_samples(uint16_t ms)
{
    /* 57600 samples/s = 57.6 samples/ms. 576 / 10 avoids floating point. */
    return ((uint32_t)ms * 576ul) / 10ul;
}

static uint8_t time_before(uint16_t now, uint16_t deadline)
{
    return (uint8_t)((int16_t)(now - deadline) < 0);
}

static void pulse_pkt_led(void)
{
    g_pkt_led_until = (uint16_t)(g_ms_ticks + PKT_LED_MS);
}

static void pulse_crc_led(void)
{
    g_crc_led_until = (uint16_t)(g_ms_ticks + CRC_LED_MS);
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

/* ------------------------------------------------------------------ */
/* UART transmit ring                                                  */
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
    return (uint16_t)(UTX_RING_SIZE - 1u - used);
}

static uint8_t utx_put(uint8_t b)
{
    uint16_t next = (uint16_t)(g_utx_head + 1u);
    if (next >= UTX_RING_SIZE) {
        next = 0u;
    }
    if (next == g_utx_tail) {
        return 0u;
    }
    g_utx[g_utx_head] = b;
    g_utx_head = next;
    return 1u;
}

/* Queue one KISS frame without blocking. The caller's frame is dropped
 * whole if the transmit ring cannot hold the worst-case escaped copy. */
static uint8_t kiss_send(uint8_t type, const uint8_t *payload, uint16_t len)
{
    uint16_t i;

    if ((uint32_t)len * 2ul + 4ul > (uint32_t)utx_free()) {
        g_kiss_tx_drops++;
        return 0u;
    }
    (void)utx_put(KISS_FEND);
    (void)utx_put(type);
    for (i = 0; i < len; i++) {
        uint8_t b = payload[i];
        if (b == KISS_FEND) {
            (void)utx_put(KISS_FESC);
            (void)utx_put(KISS_TFEND);
        } else if (b == KISS_FESC) {
            (void)utx_put(KISS_FESC);
            (void)utx_put(KISS_TFESC);
        } else {
            (void)utx_put(b);
        }
    }
    (void)utx_put(KISS_FEND);

    if (!IEC0bits.U1TXIE) {
        IEC0bits.U1TXIE = 1;
    }
    return 1u;
}

/* ------------------------------------------------------------------ */
/* TX scheduling                                                       */
/* ------------------------------------------------------------------ */

/* Queue an AX.25 payload (without FCS) for transmission. One frame may be
 * active and one pending. Returns 0 if busy or too long. */
static uint8_t app_tx_submit(const uint8_t *payload, uint16_t len)
{
    if (payload == 0 || len == 0u || len > AX25_MAX_PAYLOAD) {
        g_tx_dropped++;
        return 0u;
    }
    if (g_tx_pending_valid) {
        g_tx_dropped++;
        return 0u;
    }
    memcpy(g_tx_pending, payload, len);
    g_tx_pending_len = len;
    g_tx_pending_valid = 1u;
    return 1u;
}

/* Called from the main loop when the transmitter is idle and a pending
 * frame exists. Builds the FCS and the complete stuffed bitstream, then
 * hands ownership of g_tx_bits to the Timer3 ISR. */
static void app_tx_kickoff(void)
{
    uint16_t flen;
    int16_t nbits;

    if (!g_tx_pending_valid || g_tx_state != TX_IDLE) {
        return;
    }

    flen = ax25_append_fcs(g_tx_pending, g_tx_pending_len, sizeof(g_tx_pending));
    nbits = (flen == 0u) ? -1 :
            hdlc_encode(g_tx_pending, flen, g_tx_bits, sizeof(g_tx_bits),
                        TX_PREAMBLE_FLAGS, TX_TAIL_FLAGS);
    if (flen == 0u || nbits <= 0) {
        g_tx_pending_valid = 0u;
        g_tx_dropped++;
        return;
    }

    g_tx_nbits = (uint16_t)nbits;
    g_tx_bit_idx = 0u;
    g_tx_bit_phase = 0u;
    g_tx_tone = 1u; /* idle mark */
    afsk_mod_init(&g_tx_mod);
    g_tx_count = ms_to_samples(g_txdelay_ms);
    g_tx_tail_samples = ms_to_samples(g_txtail_ms);
    g_tx_packets++;

    /* Release the pending buffer before keying so the host can queue the
     * next frame immediately. */
    g_tx_pending_valid = 0u;
    PIN_PTT_LAT = 1;
    g_tx_state = TX_DELAY;
}

static void transmit_hello_frame(void)
{
    uint8_t frame[40];
    uint16_t len;

    len = ax25_build_hello(frame, sizeof(frame));
    if (len < 2u) {
        return;
    }
    /* ax25_build_hello includes the FCS; app_tx_submit expects the frame
     * without FCS and appends it again at kickoff. */
    (void)app_tx_submit(frame, (uint16_t)(len - 2u));
}

/* ------------------------------------------------------------------ */
/* KISS status replies                                                 */
/* ------------------------------------------------------------------ */

static uint16_t status_str(uint16_t pos, const char *s)
{
    while (*s != '\0' && pos < (uint16_t)(sizeof(g_status_buf) - 1u)) {
        g_status_buf[pos++] = (uint8_t)*s++;
    }
    return pos;
}

static uint16_t status_u32(uint16_t pos, uint32_t v)
{
    static char tmp[11];
    uint8_t n = 0u;

    if (v == 0ul) {
        tmp[n++] = '0';
    } else {
        while (v > 0ul && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (uint8_t)(v % 10ul));
            v /= 10ul;
        }
    }
    while (n > 0u && pos < (uint16_t)(sizeof(g_status_buf) - 1u)) {
        g_status_buf[pos++] = (uint8_t)tmp[--n];
    }
    return pos;
}

static uint16_t status_hex(uint16_t pos, uint32_t v, uint8_t digits)
{
    static const char hex[] = "0123456789ABCDEF";
    int8_t i;

    for (i = (int8_t)(digits - 1u); i >= 0; i--) {
        if (pos < (uint16_t)(sizeof(g_status_buf) - 1u)) {
            g_status_buf[pos++] = (uint8_t)hex[(v >> (i * 4)) & 0x0Fu];
        }
    }
    return pos;
}

static void send_getver(void)
{
    static const char ver[] = APP_VERSION_LONG;
    (void)kiss_send(KISS_REPLY_TYPE, (const uint8_t *)ver,
                    (uint16_t)(sizeof(ver) - 1u));
}

static void send_getall(void)
{
    uint16_t pos = 0u;
    uint32_t uptime;

    INTCON2bits.GIE = 0;
    uptime = g_uptime_ms;
    INTCON2bits.GIE = 1;

    pos = status_str(pos, "=FirmwareVr:");
    pos = status_str(pos, APP_VERSION);
    pos = status_str(pos, "=Name:N9600A-hello-modem=Mode:1200AFSK-AX25=Switches:");
    pos = status_hex(pos, (uint32_t)read_mode_switches(), 1u);
    pos = status_str(pos, "=TxPkts:");
    pos = status_u32(pos, g_tx_packets);
    pos = status_str(pos, "=RxPkts:");
    pos = status_u32(pos, g_rx_packets);
    pos = status_str(pos, "=CrcErr:");
    pos = status_u32(pos, g_rx_crc_errors);
    pos = status_str(pos, "=TxDrop:");
    pos = status_u32(pos, g_tx_dropped);
    pos = status_str(pos, "=KissDrop:");
    pos = status_u32(pos, g_kiss_tx_drops);
    pos = status_str(pos, "=UartDrop:");
    pos = status_u32(pos, (uint32_t)g_urx_drops);
    pos = status_str(pos, "=UptimeMs:");
    pos = status_u32(pos, uptime);
    g_status_buf[pos] = 0u;

    (void)kiss_send(KISS_REPLY_TYPE, g_status_buf, pos);
}

/* ------------------------------------------------------------------ */
/* KISS command callback (main loop context)                           */
/* ------------------------------------------------------------------ */

static void app_kiss_frame(void *ctx, uint8_t type,
                           const uint8_t *payload, uint16_t len)
{
    (void)ctx;

    /* Only port 0 is implemented. */
    if ((type & 0xF0u) != 0u) {
        return;
    }

    switch (type) {
    case KISS_CMD_DATA:
        if (len > 0u) {
            (void)app_tx_submit(payload, len);
        }
        break;

    case KISS_CMD_TXDELAY:
        if (len >= 1u) {
            uint16_t ms = (uint16_t)payload[0] * 10u;
            if (ms > MAX_TXDELAY_MS) {
                ms = MAX_TXDELAY_MS;
            }
            g_txdelay_ms = ms;
        }
        break;

    case KISS_CMD_TXTAIL:
        if (len >= 1u) {
            uint16_t ms = (uint16_t)payload[0] * 10u;
            if (ms > MAX_TXTAIL_MS) {
                ms = MAX_TXTAIL_MS;
            }
            g_txtail_ms = ms;
        }
        break;

    case KISS_CMD_PERSIST:
    case KISS_CMD_SLOTTIME:
    case KISS_CMD_FULLDUPLEX:
    case KISS_CMD_SETHW:
        /* Accepted and ignored: CSMA and multi-mode selection are outside
         * this proof-of-concept (always 1200 AFSK AX.25, no CSMA). */
        break;

    case KISS_CMD_GETVER:
        send_getver();
        break;

    case KISS_CMD_GETALL:
        send_getall();
        break;

    case KISS_CMD_BOOTLOADER:
        if (len == 1u && payload[0] == KISS_BOOTLOADER_MAGIC) {
            board_enter_stock_bootloader();
        }
        break;

    default:
        break;
    }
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
        } else {
            g_urx_drops++;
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

/* 57.6 kHz sample tick: MS clock, TX PTT/DDS/PWM and ADC trigger (the
 * ADC trigger itself is hardware Timer3 compare). */
void __attribute__((interrupt, no_auto_psv)) _T3Interrupt(void)
{
    uint16_t duty = BOARD_PWM_MID;
    int16_t s;

    IFS0bits.T3IF = 0;

    if (++g_ms_div >= 58u) {
        g_ms_div = 0u;
        g_ms_ticks++;
        g_uptime_ms++;
    }

    switch (g_tx_state) {
    case TX_DELAY:
        if (g_tx_count == 0ul) {
            g_tx_state = TX_BITS;
            g_tx_bit_idx = 0u;
            g_tx_bit_phase = 0u;
            g_tx_tone = 1u;
            afsk_mod_init(&g_tx_mod);
        } else {
            g_tx_count--;
        }
        break;

    case TX_BITS:
        if (g_tx_bit_phase == 0u) {
            uint8_t bit;
            if (g_tx_bit_idx >= g_tx_nbits) {
                g_tx_state = TX_TAIL;
                g_tx_count = g_tx_tail_samples;
                break;
            }
            bit = (uint8_t)((g_tx_bits[g_tx_bit_idx >> 3] >>
                             (g_tx_bit_idx & 7u)) & 1u);
            if (bit == 0u) {
                g_tx_tone ^= 1u; /* NRZI: 0 changes tone, 1 holds it */
            }
            g_tx_bit_idx++;
        }
        s = afsk_mod_sample(&g_tx_mod, g_tx_tone);
        duty = (uint16_t)((int16_t)BOARD_PWM_MID +
                          (((int16_t)s * TX_AMPLITUDE) >> 7));
        g_tx_bit_phase++;
        if (g_tx_bit_phase >= AFSK_SAMPLES_PER_BIT) {
            g_tx_bit_phase = 0u;
        }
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

/* ADC conversion complete: one sample at 57.6 kHz -> demodulator -> HDLC. */
void __attribute__((interrupt, no_auto_psv)) _AD1Interrupt(void)
{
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

            /* Claim the next free slot, or a scratch buffer if all are
             * still waiting for the main loop (frame is then dropped). */
            for (k = 0u; k < RX_SLOTS; k++) {
                if (!g_rx_full[k]) {
                    next = k;
                    break;
                }
            }
            g_rx_active = next;
            if (next < RX_SLOTS) {
                hdlc_rx_init(&g_hdlc, g_rx_buf[next], AX25_MAX_FRAME);
            } else {
                hdlc_rx_init(&g_hdlc, g_rx_scratch, AX25_MAX_FRAME);
            }
        }
    }

    g_demod_energy = g_demod.energy_avg;
}

/* ------------------------------------------------------------------ */
/* Main loop service                                                   */
/* ------------------------------------------------------------------ */

static void service_rx_frames(void)
{
    uint8_t i;

    for (i = 0u; i < RX_SLOTS; i++) {
        if (g_rx_full[i]) {
            uint16_t len = g_rx_len[i];
            if (len >= 18u && len <= AX25_MAX_FRAME &&
                ax25_check_frame(g_rx_buf[i], len)) {
                g_rx_packets++;
                pulse_pkt_led();
                (void)kiss_send(KISS_CMD_DATA, g_rx_buf[i],
                                (uint16_t)(len - 2u));
            } else {
                g_rx_crc_errors++;
                pulse_crc_led();
            }
            g_rx_full[i] = 0u;
        }
    }
}

static void service_kiss_rx(void)
{
    uint8_t budget = 64u;
    uint8_t b;

    while (budget-- > 0u && g_urx_tail != g_urx_head) {
        b = g_urx[g_urx_tail];
        g_urx_tail++;
        if (g_urx_tail >= URX_RING_SIZE) {
            g_urx_tail = 0u;
        }
        kiss_rx_byte(&g_kiss, b);
    }
}

static void service_button(void)
{
    uint16_t now = g_ms_ticks;
    uint8_t raw = (uint8_t)(PIN_TESTTX_PORT ? 1u : 0u);

    if (raw != g_btn_last) {
        g_btn_last = raw;
        g_btn_changed_ms = now;
    }
    if (g_btn_last != g_btn_stable &&
        (uint16_t)(now - g_btn_changed_ms) >= 20u) {
        g_btn_stable = g_btn_last;
        if (g_btn_stable) {
            transmit_hello_frame();
        }
    }
}

static void service_leds(void)
{
    uint16_t now = g_ms_ticks;
    int32_t energy = g_demod_energy;

    PIN_PKT_LAT = time_before(now, g_pkt_led_until) ? 1 : 0;
    PIN_CRC_LAT = time_before(now, g_crc_led_until) ? 1 : 0;
    PIN_DCD_LAT = (energy > DCD_ENERGY_THRESHOLD) ? 1 : 0;
    PIN_TXQ_LAT = (g_tx_pending_valid || g_tx_state != TX_IDLE) ? 1 : 0;
}

void app_init(void)
{
    uint16_t i;

    g_urx_head = 0u;
    g_urx_tail = 0u;
    g_urx_drops = 0u;
    g_utx_head = 0u;
    g_utx_tail = 0u;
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
    g_tx_pending_len = 0u;
    g_tx_pending_valid = 0u;
    g_txdelay_ms = DEFAULT_TXDELAY_MS;
    g_txtail_ms = DEFAULT_TXTAIL_MS;

    for (i = 0u; i < RX_SLOTS; i++) {
        g_rx_full[i] = 0u;
        g_rx_len[i] = 0u;
    }
    g_rx_active = 0u;
    afsk_demod_init(&g_demod);
    hdlc_rx_init(&g_hdlc, g_rx_buf[0], AX25_MAX_FRAME);
    g_demod_energy = 0;

    g_tx_packets = 0ul;
    g_rx_packets = 0ul;
    g_rx_crc_errors = 0ul;
    g_tx_dropped = 0ul;
    g_kiss_tx_drops = 0ul;

    /* Alive blink on the PKT LED for the first quarter second. */
    g_pkt_led_until = (uint16_t)(g_ms_ticks + BOOT_BLINK_MS);
    g_crc_led_until = 0u;

    g_btn_last = 0u;
    g_btn_stable = 0u;
    g_btn_changed_ms = 0u;

    kiss_rx_init(&g_kiss, app_kiss_frame, 0);

    /* Unmask the interrupt sources after all state is initialised. */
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

    /* Start a pending transmission as soon as the previous one ends. */
    app_tx_kickoff();

    /* Drain received frames and host bytes. */
    service_rx_frames();
    service_kiss_rx();

    /* Housekeeping. */
    service_button();
    service_leds();
}
