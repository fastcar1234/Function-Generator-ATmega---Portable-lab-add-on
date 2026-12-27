/* ============================================================================
 * channel.h  -  one output channel: switching on, switching off, new settings
 * ========================================================================== */
#ifndef CHANNEL_H
#define CHANNEL_H

#include "ad9834.h"
#include "calc.h"

/* What a channel is doing right now */
typedef enum {
    CH_OFF,           /* relay open, wave stopped                              */
    CH_WAITING,       /* wants to go on, waits for warm-up or the +/-14 V rails*/
    CH_WAVE_RELAY,    /* sine/square relay is moving                           */
    CH_OUT_RELAY,     /* output relay is closing, output still silent          */
    CH_ON,            /* working                                               */
    CH_SWITCHING,     /* on, but silent while the sine/square relay moves      */
    CH_STOPPING       /* silent, relay opens in a moment                       */
} channel_state_t;

typedef struct {
    channel_state_t state;
    uint32_t        since;          /* ms_now() when this state began          */
    calc_result_t   out;            /* the numbers sent to the chips           */
    uint32_t        live_freq_chz;  /* frequency right now (moves in a sweep)  */
    uint32_t        level_freq_chz; /* frequency that the Level code is for    */
    bool            relay_square;   /* where RL1 / RL2 is                      */
    bool            running;        /* the DDS is making a wave                */
} channel_t;

extern channel_t g_ch[2];
extern uint8_t   g_raw_mask;        /* channels under direct control (tests)   */

void channels_init(void);
void channels_task(void);                     /* call every 1 ms               */

void channel_on(uint8_t ch);
void channel_off(uint8_t ch);
bool channel_is_active(uint8_t ch);           /* on, or on its way to on       */
void channel_cut(uint8_t ch);                 /* off at once, no gentle stop   */

/* Tell the hardware that g_set has changed. mask = which channels.            */
void settings_changed(uint8_t mask);

/* Used by the sweep: keep the amplitude the same at a new frequency           */
void channel_sweep_level(uint8_t ch, uint32_t freq_chz);
void channels_phase_sync(void);
void channel_write_dds(uint8_t ch);

#endif
