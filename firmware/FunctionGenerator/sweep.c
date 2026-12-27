/* ============================================================================
 * sweep.c
 *
 * The position in the sweep is always calculated from the clock, not by adding
 * steps. If the program is busy for a few milliseconds, the sweep skips a step
 * but never becomes slower.
 * ========================================================================== */
#include <math.h>
#include "config.h"
#include "settings.h"
#include "sweep.h"
#include "channel.h"
#include "clock_tick.h"

static uint8_t  s_channels;          /* 0 = no sweep, 1 = Ch1, 2 = Ch2, 3 = both */
static uint32_t s_start_time;

bool sweep_is_running(void)
{
    return s_channels != 0;
}

uint8_t sweep_channels(void)
{
    return s_channels;
}

void sweep_start(void)
{
    if (g_set.hop.mode != HOP_OFF || g_set.burst.channels != 0) {
        g_last_error = ERR_NOT_POSSIBLE;        /* one special mode at a time  */
        return;
    }
    sweep_stop();                               /* if one was already running  */
    s_channels   = (g_options & OPT_LINK) ? MASK_BOTH : g_set.sweep.channels;
    s_start_time = ms_now();
    g_change_count++;
}

void sweep_stop(void)
{
    if (!s_channels) return;
    /* Go back to the set frequency, both chips in the same instant. End on
     * register A, where everything else expects the chips to be.              */
    do {
        for (uint8_t ch = 0; ch < 2; ch++)
            if (s_channels & (1 << ch))
                dds_prepare_frequency(ch, calc_freq_word(g_set.ch[ch].freq_chz));
        dds_use_prepared();
    } while (dds_uses_b());
    uint8_t mask = s_channels;
    s_channels = 0;
    settings_changed(mask);                     /* also the right amplitude    */
}

void sweep_config_changed(void)
{
    if (s_channels) sweep_start();              /* start again, with new values*/
}

/* Frequency at a position between 0.0 (start) and 1.0 (stop), in 0.01 Hz */
static uint32_t frequency_at(float position)
{
    const sweep_settings_t *w = &g_set.sweep;
    float a = w->start_chz, b = w->stop_chz;
    if (w->logarithmic) return (uint32_t)(a * expf(logf(b / a) * position) + 0.5f);
    return (uint32_t)(a + (b - a) * position + 0.5f);
}

static uint32_t limit_for(uint8_t wave, uint32_t freq)
{
    uint32_t most = FREQ_MAX_SINE_HZ;
    if (wave == WAVE_TRIANGLE)                     most = FREQ_MAX_TRIANGLE_HZ;
    if (wave == WAVE_SQUARE || wave == WAVE_PULSE) most = FREQ_MAX_SQUARE_HZ;
    return freq > most * 100UL ? most * 100UL : freq;
}

void sweep_task(void)
{
    if (!s_channels) return;

    const sweep_settings_t *w = &g_set.sweep;
    uint32_t time   = ms_since(s_start_time);
    uint32_t length = w->time_ms;
    if (w->shape == SWEEP_UP_DOWN) length *= 2;

    if (time >= length) {
        if (!w->repeat) { sweep_stop(); return; }
        s_start_time += time / length * length;
        time %= length;
    }

    float position = (float)time / w->time_ms;             /* 0..1, or 0..2    */
    if (w->shape == SWEEP_DOWN) position = 1.0f - position;
    if (position > 1.0f)        position = 2.0f - position;
    uint32_t freq = frequency_at(position);

    /* Load the next frequency into both chips, then switch both over in the same
     * instant. That way two sweeping channels keep their phase.               */
    for (uint8_t ch = 0; ch < 2; ch++)
        if (s_channels & (1 << ch))
            dds_prepare_frequency(ch, calc_freq_word(limit_for(g_set.ch[ch].wave, freq)));
    dds_use_prepared();

    for (uint8_t ch = 0; ch < 2; ch++)
        if (s_channels & (1 << ch))
            channel_sweep_level(ch, limit_for(g_set.ch[ch].wave, freq));
}
