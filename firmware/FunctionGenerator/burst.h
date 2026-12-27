/* ============================================================================
 * burst.h  -  exactly N cycles, then silence
 * ========================================================================== */
#ifndef BURST_H
#define BURST_H

#include <stdint.h>
#include <stdbool.h>

void burst_config_changed(void);      /* the burst settings are new            */
void burst_trigger(void);             /* fire one burst now                    */
void burst_task(void);                /* call every 1 ms                       */
void burst_abort(uint8_t mask);       /* stop counting                         */
uint8_t burst_running(void);          /* bit 0 = Ch1, bit 1 = Ch2              */

/* Count the cycles of both channels for a short time (used by the self-test).
 * The result is the measured frequency in Hz.                                 */
void measure_start(void);
void measure_stop(void);
uint32_t measure_count(uint8_t ch);

#endif
