/* ============================================================================
 * clock_tick.h  -  the stopwatch: how many milliseconds since power-up?
 *
 * Use it like this, and never wait in a loop:
 *
 *     uint32_t start = ms_now();
 *     ...
 *     if (ms_since(start) >= 500) { half a second has passed }
 * ========================================================================== */
#ifndef CLOCK_TICK_H
#define CLOCK_TICK_H

#include <stdint.h>

void     clock_tick_init(void);         /* starts Timer 2, 1000 ticks/second   */
uint32_t ms_now(void);
uint32_t ms_since(uint32_t start);

#endif
