/* ============================================================================
 * sweep.h  -  the frequency moves from start to stop by itself
 * ========================================================================== */
#ifndef SWEEP_H
#define SWEEP_H

#include <stdint.h>
#include <stdbool.h>

void sweep_start(void);
void sweep_stop(void);
void sweep_task(void);          /* call every SWEEP_STEP_MS                    */
bool sweep_is_running(void);
uint8_t sweep_channels(void);   /* channels that are sweeping right now        */
void sweep_config_changed(void);

#endif
