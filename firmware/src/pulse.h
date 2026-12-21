#ifndef NINO_PULSE_H
#define NINO_PULSE_H

#include <stdint.h>

/* Main-loop one-shot. Delay + duration must be below half a tick cycle
 * and the loop must poll at least once per half cycle. Equal endpoints
 * mean disarmed, so both the start and the end may wrap through zero. */
typedef struct {
    uint16_t start;
    uint16_t end;
} pulse_t;

static inline void pulse_arm(pulse_t *p, uint16_t now, uint16_t delay,
                             uint16_t duration)
{
    p->start = (uint16_t)(now + delay);
    p->end = (uint16_t)(p->start + duration);
}

static inline uint8_t pulse_poll(pulse_t *p, uint16_t now)
{
    if (p->start == p->end) {
        return 0u;
    }
    if ((uint16_t)(now - p->end) < 0x8000u) {
        p->start = p->end;
        return 0u;
    }
    return (uint8_t)((uint16_t)(now - p->start) < 0x8000u);
}

#endif
