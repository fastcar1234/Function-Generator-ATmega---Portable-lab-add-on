/* ============================================================================
 * clock_tick.c  -  1 ms tick made with Timer 2
 * ========================================================================== */
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/atomic.h>
#include "clock_tick.h"

static volatile uint32_t s_ms;

ISR(TIMER2_COMPA_vect)
{
    s_ms++;
}

void clock_tick_init(void)
{
    TCCR2A = (1 << WGM21);              /* count up to OCR2A, then start again */
    OCR2A  = 249;                       /* 16 MHz / 64 / 250 = 1000 per second */
    TCCR2B = (1 << CS22);               /* clock divided by 64                 */
    TIMSK2 = (1 << OCIE2A);
}

uint32_t ms_now(void)
{
    uint32_t copy;
    /* The interrupt could change s_ms while we read its 4 bytes, so interrupts
     * are off for a moment.                                                   */
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { copy = s_ms; }
    return copy;
}

uint32_t ms_since(uint32_t start)
{
    return ms_now() - start;
}
