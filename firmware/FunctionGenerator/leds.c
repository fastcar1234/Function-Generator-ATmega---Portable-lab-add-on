/* ============================================================================
 * leds.c
 *
 *   Enable    on = output on          blinking = waiting (warm-up or power)
 *   Waveform  off = sine or DC        blinking = triangle     on = square/pulse
 *   Limit     on = you asked for more than the board can do
 *             blinking = the +/-14 V supply of this channel failed
 *   All Off   on = both outputs are off
 *   Sweep, Link, Sync, Lock: on = active
 *   Preset    flashes when a preset was loaded or saved
 * ========================================================================== */
#include "config.h"
#include "pins.h"
#include "leds.h"
#include "board.h"
#include "channel.h"
#include "clock_tick.h"
#include "expander_spi.h"
#include "panel_bus.h"
#include "sweep.h"

static uint32_t s_flash_start;
static bool     s_flash;

void leds_flash_preset(void)
{
    s_flash = true;
    s_flash_start = ms_now();
}

void leds_task(void)
{
    uint32_t now  = ms_now();
    bool     slow = (now >> 9) & 1;              /* changes every 0.5 s        */
    bool     fast = (now >> 7) & 1;              /* changes every 0.13 s       */
    uint8_t  a = 0, b = 0;                       /* lights on U34 and U37      */

    if (g_board_state != BOARD_STANDBY) {
        static const uint8_t enable[2] = { U34A_LED_EN_CH1,  U34A_LED_EN_CH2  };
        static const uint8_t limit[2]  = { U34A_LED_LIM_CH1, U34A_LED_LIM_CH2 };
        static const uint8_t wave[2]   = { U37A_LED_WAV_CH1, U37A_LED_WAV_CH2 };
        static const uint16_t rail[2]  = { FAULT_RAIL_CH1,   FAULT_RAIL_CH2   };

        for (uint8_t ch = 0; ch < 2; ch++) {
            channel_state_t st = g_ch[ch].state;
            if (st == CH_WAITING ? slow : channel_is_active(ch)) a |= enable[ch];

            if (g_faults & rail[ch] ? fast : g_ch[ch].out.limited) a |= limit[ch];

            uint8_t w = g_set.ch[ch].wave;
            if (w == WAVE_SQUARE || w == WAVE_PULSE || (w == WAVE_TRIANGLE && slow))
                b |= wave[ch];
        }
        if (!channel_is_active(CH1) && !channel_is_active(CH2)) a |= U34A_LED_ALL_OFF;
        if (sweep_is_running())   b |= U37A_LED_SWEEP;
        if (g_options & OPT_LINK) b |= U37A_LED_LINK;
        if (g_options & OPT_SYNC) b |= U37A_LED_SYNC;
        if (g_options & OPT_LOCK) b |= U37A_LED_LOCK;
        if (s_flash) {
            if (now - s_flash_start > 600) s_flash = false;
            else if (fast)                 b |= U37A_LED_PRESET;
        }
    }
    u34_set_leds(a);
    u37_set_leds(b);
}
