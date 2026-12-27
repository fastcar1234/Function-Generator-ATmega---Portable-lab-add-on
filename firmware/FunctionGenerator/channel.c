/* ============================================================================
 * channel.c  -  one output channel
 *
 * Switching ON                          Switching OFF
 *   1. wave stopped, Level = 0            1. wave stopped, Level = 0, offset 0 V
 *   2. sine/square relay moves            2. wait until the output is quiet
 *   3. output relay closes (silent)       3. output relay opens
 *   4. wave starts, Level and offset up
 *
 * This way the relay contacts never switch a signal, and nothing connected to
 * the output sees a spike. No step waits in a loop: channels_task() looks at
 * the clock every millisecond and does the next step when its time has come.
 * ========================================================================== */
#include <util/atomic.h>
#include "config.h"
#include "pins.h"
#include "channel.h"
#include "board.h"
#include "burst.h"
#include "clock_tick.h"
#include "digipot.h"
#include "expander_spi.h"
#include "panel_bus.h"
#include "sweep.h"

channel_t g_ch[2];
uint8_t   g_raw_mask;

/* --- Output relay ------------------------------------------------------------ */
static void output_relay(uint8_t ch, bool closed)
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (g_all_off_active) closed = false;     /* the red button wins       */
        if (ch == CH1) {
            if (closed) PORTB |= (1 << PIN_RLY_OUT_CH1);
            else        PORTB &= (uint8_t)~(1 << PIN_RLY_OUT_CH1);
        } else {
            if (closed) PORTE |= (1 << PIN_RLY_OUT_CH2);
            else        PORTE &= (uint8_t)~(1 << PIN_RLY_OUT_CH2);
        }
    }
}

/* --- Small helpers ------------------------------------------------------------- */
static uint8_t mask_of(uint8_t ch)          { return ch == CH1 ? MASK_CH1 : MASK_CH2; }
static bool    is_burst(uint8_t ch)         { return g_set.burst.channels & mask_of(ch); }
static bool    is_dc(uint8_t ch)            { return g_set.ch[ch].wave == WAVE_DC; }

static void enter(uint8_t ch, channel_state_t state)
{
    g_ch[ch].state = state;
    g_ch[ch].since = ms_now();
}

static void wave_stop(uint8_t ch)
{
    burst_abort(mask_of(ch));
    dds_stop(mask_of(ch));
    g_ch[ch].running = false;
}

/* Silent: no wave, 0 V */
static void mute(uint8_t ch)
{
    wave_stop(ch);
    pot_set_level(ch, 0);
}

static void move_wave_relay(uint8_t ch)
{
    g_ch[ch].relay_square = g_ch[ch].out.square_path;
    u34_set_relay(ch, g_ch[ch].relay_square);
}

/* --- Sending numbers to the chips -------------------------------------------- */
static bool is_swept(uint8_t ch)            { return sweep_channels() & mask_of(ch); }

void channel_write_dds(uint8_t ch)
{
    const channel_settings_t *s = &g_set.ch[ch];
    const hop_settings_t     *h = &g_set.hop;
    calc_result_t            *r = &g_ch[ch].out;

    /* The second set of registers is a copy of the first, except when Hop or
     * a Ch2 burst needs it.                                                   */
    uint32_t freq_b  = r->freq_word;
    uint16_t phase_b = r->phase_word;
    if (h->channels & mask_of(ch)) {
        if (h->mode == HOP_FSK) freq_b  = calc_freq_word(h->freq_b_chz[ch]);
        if (h->mode == HOP_PSK) phase_b = calc_phase_word(s, h->phase_b[ch], r->duty);
    }
    if (ch == CH2 && is_burst(CH2)) freq_b = 0;

    dds_set_shape(ch, r->triangle_mode);
    dds_set_phase(ch, r->phase_word, phase_b);
    if (is_swept(ch)) return;               /* sweep.c sets the frequency now  */
    dds_set_frequency(ch, r->freq_word, freq_b);
    g_ch[ch].live_freq_chz = s->freq_chz;
}

static void write_knobs(uint8_t ch, bool silent)
{
    calc_result_t *r = &g_ch[ch].out;
    pot_set_pwm(ch, r->pwm_code);
    pot_set_symmetry(ch, r->symmetry_code);
    pot_set_offset(ch, silent ? calc_offset_zero(&g_set.cal[ch]) : r->offset_code);
    pot_set_level(ch, silent ? 0 : r->level_code);
}

/* --- Starting the wave --------------------------------------------------------- */
static bool can_run(uint8_t ch)
{
    return g_ch[ch].state == CH_ON && !is_dc(ch) && !is_burst(ch);
}

void channels_phase_sync(void)
{
    /* Stop both, then let both go in the same clock cycle. Both DDS chips use
     * the same 75 MHz clock, so after this they stay in step.                 */
    uint8_t mask = 0;
    for (uint8_t ch = 0; ch < 2; ch++) if (can_run(ch)) mask |= mask_of(ch);
    if (!mask) return;
    dds_stop(mask);
    dds_start(mask);
    for (uint8_t ch = 0; ch < 2; ch++) if (mask & mask_of(ch)) g_ch[ch].running = true;
}

static void wave_start(uint8_t ch)
{
    if (!can_run(ch)) return;            /* DC: no wave. Burst: burst.c does it*/
    if ((g_options & (OPT_SYNC | OPT_LINK)) && can_run(!ch)) {
        channels_phase_sync();
    } else {
        dds_start(mask_of(ch));
        g_ch[ch].running = true;
    }
}

/* --- New settings ---------------------------------------------------------------- */
static bool s_wave_moved;            /* frequency, phase or shape is different */

static void channel_apply(uint8_t ch)
{
    channel_t     *c      = &g_ch[ch];
    raw_codes_t   *raw    = &g_set.raw[ch];
    calc_result_t  before = c->out;

    calc_channel(&g_set.ch[ch], &g_set.cal[ch], is_burst(ch), &c->out);
    if (c->out.freq_word     != before.freq_word  ||
        c->out.phase_word    != before.phase_word ||
        c->out.triangle_mode != before.triangle_mode) s_wave_moved = true;
    if (is_swept(ch))
        calc_level(&g_set.ch[ch], &g_set.cal[ch], c->live_freq_chz, &c->out);
    c->level_freq_chz = is_swept(ch) ? c->live_freq_chz : g_set.ch[ch].freq_chz;

    if (g_raw_mask & mask_of(ch)) {      /* test mode: use the codes directly  */
        c->out.level_code    = raw->level;
        c->out.offset_code   = raw->offset;
        c->out.pwm_code      = raw->pwm;
        c->out.symmetry_code = raw->symmetry;
    } else {                             /* show the codes in the registers    */
        raw->level    = c->out.level_code;
        raw->offset   = c->out.offset_code;
        raw->pwm      = c->out.pwm_code;
        raw->symmetry = c->out.symmetry_code;
    }

    switch (c->state) {
    case CH_ON:
        if (c->out.square_path != c->relay_square) {
            mute(ch);
            move_wave_relay(ch);
            channel_write_dds(ch);
            write_knobs(ch, true);
            enter(ch, CH_SWITCHING);
        } else {
            if (is_dc(ch) || is_burst(ch)) { if (c->running) wave_stop(ch); }
            channel_write_dds(ch);
            write_knobs(ch, false);
            if (!c->running) wave_start(ch);
        }
        break;

    case CH_WAVE_RELAY:
    case CH_OUT_RELAY:
    case CH_SWITCHING:
        if (c->out.square_path != c->relay_square) {
            move_wave_relay(ch);
            c->since = ms_now();                    /* give it the full time   */
        }
        channel_write_dds(ch);
        write_knobs(ch, true);
        break;

    default:                                        /* off                     */
        move_wave_relay(ch);
        channel_write_dds(ch);
        write_knobs(ch, true);
        break;
    }
}

static void copy_linked(uint8_t from)
{
    const channel_settings_t *a = &g_set.ch[from];
    channel_settings_t       *b = &g_set.ch[!from];
#if LINK_COPIES_FREQUENCY
    b->freq_chz = a->freq_chz;
#endif
#if LINK_COPIES_WAVE
    b->wave = a->wave;
#endif
#if LINK_COPIES_AMPLITUDE
    b->vpp_mv = a->vpp_mv;
    b->load_ohms = a->load_ohms;
#endif
#if LINK_COPIES_OFFSET
    b->offset_mv = a->offset_mv;
#endif
#if LINK_COPIES_DUTY
    b->duty = a->duty;
#endif
}

void settings_changed(uint8_t mask)
{
    if (g_options & OPT_LINK) {
        if (mask == MASK_CH2) copy_linked(CH2);
        else if (mask)        copy_linked(CH1);
        if (mask) mask = MASK_BOTH;
    }
    settings_check();

    s_wave_moved = false;
    for (uint8_t ch = 0; ch < 2; ch++) if (mask & mask_of(ch)) channel_apply(ch);

    /* A new frequency arrives in the two chips at slightly different moments,
     * so line the waves up again. (Not for a new amplitude or offset: that
     * would make a small jump in the wave for nothing.)                       */
    if (s_wave_moved && (g_options & (OPT_SYNC | OPT_LINK)) && can_run(CH1) && can_run(CH2))
        channels_phase_sync();
    g_change_count++;
}

void channel_sweep_level(uint8_t ch, uint32_t freq_chz)
{
    channel_t *c = &g_ch[ch];
    c->live_freq_chz = freq_chz;
    if (c->state != CH_ON || (g_raw_mask & mask_of(ch))) return;
    /* Below 50 kHz the amplitude does not depend on the frequency. Skipping the
     * slow calculation keeps low sweeps smooth.                               */
    const uint32_t flat = LEVEL_IS_FLAT_BELOW_HZ * 100UL;
    if (freq_chz < flat && c->level_freq_chz < flat) return;
    c->level_freq_chz = freq_chz;
    uint16_t before = c->out.level_code;           /* keep the amplitude flat  */
    calc_level(&g_set.ch[ch], &g_set.cal[ch], freq_chz, &c->out);
    if (c->out.level_code != before) pot_set_level(ch, c->out.level_code);
}

/* --- On and off ---------------------------------------------------------------------- */
bool channel_is_active(uint8_t ch)
{
    return g_ch[ch].state != CH_OFF && g_ch[ch].state != CH_STOPPING;
}

void channel_on(uint8_t ch)
{
    if (g_board_state == BOARD_STANDBY || g_board_state == BOARD_GOING_TO_STANDBY) {
        g_last_error = ERR_STANDBY;
        return;
    }
    if (channel_is_active(ch)) return;
    g_faults &= (uint16_t)~(ch == CH1 ? FAULT_RAIL_CH1 : FAULT_RAIL_CH2);
    output_relay(ch, false);
    enter(ch, CH_WAITING);
    g_change_count++;
}

void channel_off(uint8_t ch)
{
    if (!channel_is_active(ch)) return;
    mute(ch);
    pot_set_offset(ch, calc_offset_zero(&g_set.cal[ch]));
    enter(ch, CH_STOPPING);
    g_change_count++;
}

void channel_cut(uint8_t ch)
{
    output_relay(ch, false);
    mute(ch);
    write_knobs(ch, true);
    if (g_ch[ch].state != CH_OFF) g_change_count++;
    enter(ch, CH_OFF);
}

/* The TTL output can be used while the normal output is off. The DDS then runs
 * with Level at 0 and the output relay open.                                  */
static void run_for_ttl(uint8_t ch)
{
    bool wanted = (g_options & OPT_TTL_ON) && g_board_state == BOARD_RUN &&
                  ((g_options & OPT_TTL_CH2) ? CH2 : CH1) == ch && !is_dc(ch);
    if (wanted == g_ch[ch].running) return;
    if (wanted) { dds_start(mask_of(ch)); g_ch[ch].running = true; }
    else          wave_stop(ch);
}

void channels_init(void)
{
    /* Both output relays open. Level first, then switch the pin to output.    */
    PORTB &= (uint8_t)~(1 << PIN_RLY_OUT_CH1);
    DDRB  |= (1 << PIN_RLY_OUT_CH1);
    PORTE &= (uint8_t)~(1 << PIN_RLY_OUT_CH2);
    DDRE  |= (1 << PIN_RLY_OUT_CH2);
}

void channels_task(void)
{
    if (g_all_off_active) {
        /* The interrupt has already stopped the waves and opened the relays.
         * Now bring the software to the same state.                           */
        board_all_off_cleanup();
    }

    for (uint8_t ch = 0; ch < 2; ch++) {
        channel_t *c    = &g_ch[ch];
        uint32_t   time = ms_since(c->since);

        switch (c->state) {
        case CH_OFF:
            run_for_ttl(ch);
            break;

        case CH_WAITING:
            if (g_board_state != BOARD_RUN) { c->since = ms_now(); break; }
            if (g_u37_ok && !(g_rails & mask_of(ch))) {
                if (time >= RAIL_WAIT_MS) {
                    g_faults |= (ch == CH1) ? FAULT_RAIL_CH1 : FAULT_RAIL_CH2;
                    g_last_error = ERR_RAIL;
                    channel_cut(ch);
                }
                break;
            }
            mute(ch);
            write_knobs(ch, true);
            move_wave_relay(ch);
            enter(ch, CH_WAVE_RELAY);
            break;

        case CH_WAVE_RELAY:
            if (time < WAVE_RELAY_SETTLE_MS) break;
            output_relay(ch, true);
            enter(ch, CH_OUT_RELAY);
            break;

        case CH_OUT_RELAY:
            if (time < OUTPUT_RELAY_SETTLE_MS) break;
            enter(ch, CH_ON);
            write_knobs(ch, false);
            wave_start(ch);
            g_change_count++;
            break;

        case CH_SWITCHING:
            if (time < WAVE_RELAY_SETTLE_MS) break;
            enter(ch, CH_ON);
            write_knobs(ch, false);
            wave_start(ch);
            break;

        case CH_STOPPING:
            if (time < OUTPUT_OFF_SETTLE_MS) break;
            output_relay(ch, false);
            enter(ch, CH_OFF);
            g_change_count++;
            break;

        case CH_ON:
            break;
        }
    }
}
