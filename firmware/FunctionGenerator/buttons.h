/* ============================================================================
 * buttons.h  -  the front panel buttons and what they do
 * ========================================================================== */
#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdint.h>

/* The Pico can read which button was used last */
#define BTN_NONE     0
#define BTN_WAV_CH1  1
#define BTN_WAV_CH2  2
#define BTN_SWEEP    3
#define BTN_LINK     4
#define BTN_SYNC     5
#define BTN_PRESET   6
#define BTN_LOCK     7
#define BTN_EN_CH1   8
#define BTN_EN_CH2   9
extern uint8_t g_last_button;

void buttons_init(void);
void buttons_task(void);        /* call every 10 ms                            */

#endif
