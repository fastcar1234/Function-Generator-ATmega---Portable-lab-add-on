/* ============================================================================
 * settings.c  -  start values, and the check that keeps every value sensible
 * ========================================================================== */
#include <string.h>
#include "config.h"
#include "settings.h"

settings_t g_set;
uint8_t    g_options;
uint8_t    g_change_count;
uint8_t    g_last_error;

void settings_load_default_cal(void)
{
    for (uint8_t ch = 0; ch < 2; ch++) {
        channel_cal_t *cal = &g_set.cal[ch];
        cal->gain_sine      = CAL_GAIN_SINE;
        cal->gain_square    = CAL_GAIN_SQUARE;
        cal->offset_trim_mv = CAL_OFFSET_TRIM_MV;
        cal->duty_trim      = CAL_DUTY_TRIM;
        cal->duty_span      = CAL_DUTY_SPAN;
        cal->symmetry       = CAL_SYMMETRY_CODE;
    }
    g_set.sys.clock_trim_ppb = CAL_CLOCK_TRIM_PPB;
}

void settings_load_defaults(void)
{
    for (uint8_t ch = 0; ch < 2; ch++) {
        channel_settings_t *s = &g_set.ch[ch];
        s->freq_chz  = DEFAULT_FREQ_HZ * 100UL;
        s->vpp_mv    = DEFAULT_VPP_MV;
        s->offset_mv = DEFAULT_OFFSET_MV;
        s->duty      = DEFAULT_DUTY_PERCENT * 10;
        s->phase     = DEFAULT_PHASE_DEG * 10;
        s->wave      = DEFAULT_WAVE;
        s->load_ohms = DEFAULT_LOAD_OHMS;
        g_set.hop.freq_b_chz[ch] = HOP_FREQ_B_HZ * 100UL;
        g_set.hop.phase_b[ch]    = HOP_PHASE_B_DEG * 10;
    }
    g_set.sweep.start_chz   = SWEEP_START_HZ * 100UL;
    g_set.sweep.stop_chz    = SWEEP_STOP_HZ * 100UL;
    g_set.sweep.time_ms     = SWEEP_TIME_MS;
    g_set.sweep.channels    = 1;
    g_set.sweep.logarithmic = 1;
    g_set.sweep.shape       = SWEEP_UP;
    g_set.sweep.repeat      = 1;

    g_set.hop.mode     = HOP_OFF;
    g_set.hop.channels = 1;
    g_set.hop.rate_chz = HOP_RATE_HZ * 100UL;

    g_set.burst.channels  = 0;
    g_set.burst.cycles    = BURST_CYCLES;
    g_set.burst.period_ms = BURST_PERIOD_MS;
}

/* --- Checking -------------------------------------------------------------- *
 * Each helper pulls a value back into its range and remembers that it had to. */
static bool s_changed;

__attribute__((noinline)) static uint32_t limit_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    if (v < lo) { s_changed = true; return lo; }
    if (v > hi) { s_changed = true; return hi; }
    return v;
}

__attribute__((noinline)) static int16_t limit_i16(int16_t v, int16_t lo, int16_t hi)
{
    if (v < lo) { s_changed = true; return lo; }
    if (v > hi) { s_changed = true; return hi; }
    return v;
}

static uint32_t highest_freq_chz(uint8_t wave)
{
    if (wave == WAVE_SINE)     return FREQ_MAX_SINE_HZ * 100UL;
    if (wave == WAVE_TRIANGLE) return FREQ_MAX_TRIANGLE_HZ * 100UL;
    if (wave == WAVE_DC)       return FREQ_MAX_SINE_HZ * 100UL;
    return FREQ_MAX_SQUARE_HZ * 100UL;
}

bool settings_check(void)
{
    s_changed = false;

    for (uint8_t ch = 0; ch < 2; ch++) {
        channel_settings_t *s = &g_set.ch[ch];
        channel_cal_t      *c = &g_set.cal[ch];

        s->wave      = limit_u32(s->wave, 0, WAVE_COUNT - 1);
        s->freq_chz  = limit_u32(s->freq_chz, FREQ_MIN_HUNDREDTHS,
                                 highest_freq_chz(s->wave));
        if (g_set.burst.channels & (1 << ch))      /* the counter's own limit */
            s->freq_chz = limit_u32(s->freq_chz, 0, BURST_MAX_FREQ_HZ * 100UL);
        s->vpp_mv    = limit_u32(s->vpp_mv, 0, 2UL * PEAK_MAX_HIGH_Z_MV);
        s->offset_mv = limit_i16(s->offset_mv, -PEAK_MAX_HIGH_Z_MV,
                                 PEAK_MAX_HIGH_Z_MV);
        s->duty      = limit_u32(s->duty, PULSE_DUTY_MIN, PULSE_DUTY_MAX);
        if (s->phase >= 3600) s->phase %= 3600;         /* 370 deg = 10 deg   */
        if (s->load_ohms) s->load_ohms = limit_u32(s->load_ohms, 10, 65535UL);

        g_set.hop.freq_b_chz[ch] = limit_u32(g_set.hop.freq_b_chz[ch],
                         FREQ_MIN_HUNDREDTHS, highest_freq_chz(s->wave));
        if (g_set.hop.phase_b[ch] >= 3600) g_set.hop.phase_b[ch] %= 3600;

        c->gain_sine      = limit_u32(c->gain_sine,   500, 2000);
        c->gain_square    = limit_u32(c->gain_square, 500, 2000);
        c->offset_trim_mv = limit_i16(c->offset_trim_mv, -3000, 3000);
        c->duty_trim      = limit_i16(c->duty_trim, -200, 200);
        c->duty_span      = limit_u32(c->duty_span, 800, 1200);
        c->symmetry       = limit_u32(c->symmetry, 0, 256);

        g_set.raw[ch].level    = limit_u32(g_set.raw[ch].level,  0, HW_LEVEL_CODE_MAX);
        g_set.raw[ch].offset   = limit_u32(g_set.raw[ch].offset, 0, 1023);
        g_set.raw[ch].pwm      = limit_u32(g_set.raw[ch].pwm,    0, 1023);
        g_set.raw[ch].symmetry = limit_u32(g_set.raw[ch].symmetry, 0, 256);
    }

    sweep_settings_t *w = &g_set.sweep;
    w->start_chz = limit_u32(w->start_chz, FREQ_MIN_HUNDREDTHS, FREQ_MAX_SINE_HZ * 100UL);
    w->stop_chz  = limit_u32(w->stop_chz,  FREQ_MIN_HUNDREDTHS, FREQ_MAX_SINE_HZ * 100UL);
    w->time_ms   = limit_u32(w->time_ms, 20, 3600000UL);      /* up to 1 hour */
    w->channels  = limit_u32(w->channels, 1, 3);
    w->shape     = limit_u32(w->shape, 0, SWEEP_UP_DOWN);

    hop_settings_t *h = &g_set.hop;
    h->mode     = limit_u32(h->mode, 0, HOP_PSK);
    h->channels = limit_u32(h->channels, 1, 3);
    h->rate_chz = limit_u32(h->rate_chz, 20, 500000UL);       /* 0.2 Hz..5 kHz */

    burst_settings_t *b = &g_set.burst;
    b->channels  = limit_u32(b->channels, 0, 3);
    b->cycles    = limit_u32(b->cycles, 1, 65535UL);
    b->period_ms = limit_u32(b->period_ms, 0, 3600000UL);

    g_set.sys.clock_trim_ppb = (int32_t)limit_u32(
        (uint32_t)(g_set.sys.clock_trim_ppb + 200000L), 0, 400000UL) - 200000L;

    if (s_changed) g_last_error = ERR_VALUE_LIMITED;
    return s_changed;
}
