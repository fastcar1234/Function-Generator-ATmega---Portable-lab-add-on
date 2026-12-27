/* ============================================================================
 * board.c  -  power, faults, the All Off button and the self-test
 * ========================================================================== */
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <util/atomic.h>
#include <util/delay.h>
#include "config.h"
#include "pins.h"
#include "board.h"
#include "burst.h"
#include "channel.h"
#include "clock_tick.h"
#include "expander_spi.h"
#include "hop.h"
#include "panel_bus.h"
#include "storage.h"
#include "sweep.h"

board_state_t g_board_state;
uint16_t      g_faults;
uint8_t       g_reset_cause;
uint16_t      g_test_passed;
uint32_t      g_test_freq_hz[2];

static uint32_t s_since;                       /* when g_board_state changed   */

/* ---------------------------------------------------------------------------
 * ALL OFF BUTTON
 *
 * This is an interrupt: it runs within a few microseconds, no matter what the
 * rest of the program is doing. It uses only pins, no SPI and no I2C, so it
 * works even if a bus hangs.
 * ------------------------------------------------------------------------- */
ISR(INT0_vect)
{
    g_all_off_active = true;
    TCCR0A = 0;                                 /* take the pins back from the */
    TCCR1A = 0;                                 /* burst timers                */
    PORTD |= (1 << PIN_DDS_RESET_CH1) | (1 << PIN_DDS_RESET_CH2);
    PORTB &= (uint8_t)~(1 << PIN_RLY_OUT_CH1);
    PORTE &= (uint8_t)~(1 << PIN_RLY_OUT_CH2);
}

void board_all_off(void)                        /* the same, by software       */
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        g_all_off_active = true;
        TCCR0A = 0;
        TCCR1A = 0;
        PORTD |= (1 << PIN_DDS_RESET_CH1) | (1 << PIN_DDS_RESET_CH2);
        PORTB &= (uint8_t)~(1 << PIN_RLY_OUT_CH1);
        PORTE &= (uint8_t)~(1 << PIN_RLY_OUT_CH2);
    }
}

/* Called by channels_task() soon after. Everything that could start a wave
 * again is switched off here.                                                 */
void board_all_off_cleanup(void)
{
    channel_cut(CH1);
    channel_cut(CH2);
    sweep_stop();
    board_set_options(g_options & (uint8_t)~OPT_TTL_ON);
    g_all_off_active = false;
    g_change_count++;
}

/* ---------------------------------------------------------------------------
 * START
 * ------------------------------------------------------------------------- */
void board_early_init(void)
{
    /* Why did we start? Must be read and cleared before the watchdog is used. */
    g_reset_cause = MCUSR;
    MCUSR = 0;
    wdt_disable();
}

void board_init(void)
{
    /* The coupling capacitors only have to charge after the power was off. A
     * watchdog or programming reset does not discharge them.                  */
    bool was_powered = g_reset_cause != 0 &&
                       !(g_reset_cause & ((1 << PORF) | (1 << BORF)));
    g_board_state = was_powered ? BOARD_RUN : BOARD_WARM_UP;
    s_since = ms_now();
    if (g_reset_cause & (1 << WDRF)) g_faults |= FAULT_WATCHDOG;

    /* All Off button: interrupt when the pin goes low */
    PORTD |= (1 << PIN_ALL_OFF);                                 /* pull-up    */
    EICRA = (EICRA & (uint8_t)~((1 << ISC01) | (1 << ISC00))) | (1 << ISC01);
    EIFR  = (1 << INTF0);
    EIMSK |= (1 << INT0);
}

/* ---------------------------------------------------------------------------
 * OPTIONS (Link, Sync, Lock, TTL)
 * ------------------------------------------------------------------------- */
void board_set_options(uint8_t options)
{
    uint8_t turned_on = options & (uint8_t)~g_options;
    uint8_t moved     = options ^ g_options;
    g_options = options & OPT_ALL;
    u37_set_ttl(g_options & OPT_TTL_ON, g_options & OPT_TTL_CH2);
    if (turned_on & OPT_LINK) settings_changed(MASK_CH1); /* Ch2 copies Ch1    */
    if (moved & OPT_LINK)     sweep_config_changed();     /* one or both sweep */
    if (turned_on & OPT_SYNC) channels_phase_sync();
    g_change_count++;
}

/* ---------------------------------------------------------------------------
 * STANDBY
 *
 * The Pico owns the power switch (U36, pin "Standby"), so it takes two steps:
 *   sleep: Pico sends STANDBY -> we switch off gently -> state becomes
 *          BOARD_STANDBY -> now the Pico may switch the +/-14 V and clock off.
 *   wake:  Pico switches the power on -> sends WAKE -> we wait until the rails
 *          are steady -> state becomes BOARD_RUN.
 * ------------------------------------------------------------------------- */
static void set_state(board_state_t state)
{
    g_board_state = state;
    s_since = ms_now();
    g_change_count++;
}

void board_standby(void)
{
    if (g_board_state == BOARD_STANDBY) return;
    sweep_stop();
    channel_off(CH1);
    channel_off(CH2);
    set_state(BOARD_GOING_TO_STANDBY);
}

void board_wake(void)
{
    if (g_board_state == BOARD_WARM_UP) {
        /* First power-up. We are waiting anyway, but the rails only started
         * now, so make sure that they get their time too.                     */
        if (ms_since(s_since) > WARM_UP_MS - WAKE_SETTLE_MS)
            s_since = ms_now() - (WARM_UP_MS - WAKE_SETTLE_MS);
        return;
    }
    /* Already running with an output on: then the power was never off.         */
    if (g_board_state == BOARD_RUN &&
        (g_ch[CH1].state != CH_OFF || g_ch[CH2].state != CH_OFF)) return;
    set_state(BOARD_WAKING);
}

void board_clear_faults(void)
{
    g_faults = 0;
    g_last_error = ERR_NONE;
    g_change_count++;
}

void board_task(void)
{
    uint32_t time = ms_since(s_since);

    switch (g_board_state) {
    case BOARD_WARM_UP:
        if (time >= WARM_UP_MS) {
            set_state(BOARD_RUN);
            settings_changed(MASK_BOTH);     /* see BOARD_WAKING               */
        }
        break;
    case BOARD_GOING_TO_STANDBY:
        if (g_ch[CH1].state == CH_OFF && g_ch[CH2].state == CH_OFF)
            set_state(BOARD_STANDBY);
        break;
    case BOARD_WAKING:
        if (time >= WAKE_SETTLE_MS) {
            /* The DDS clock was off, and the DDS chips may have missed what we
             * told them in the meantime. Load everything again.               */
            set_state(BOARD_RUN);
            settings_changed(MASK_BOTH);
        }
        break;
    default:
        break;
    }

    /* Watch the +/-14 V rails. The board also has its own interlock (Q15, Q16)
     * that opens the relay. Here the channel is switched off for good, until
     * somebody presses Enable again. Otherwise an overload would make the relay
     * click on and off forever.                                               */
    u37_service();
    if (g_u37_ok) {
        for (uint8_t ch = 0; ch < 2; ch++) {
            if ((g_rails & (1 << ch)) || g_ch[ch].state == CH_WAITING ||
                !channel_is_active(ch)) continue;
            channel_cut(ch);
            g_faults |= (ch == CH1) ? FAULT_RAIL_CH1 : FAULT_RAIL_CH2;
            g_last_error = ERR_RAIL;
        }
        g_faults &= (uint16_t)~FAULT_U37;
    } else {
        g_faults |= FAULT_U37;
    }

    /* U34 moves the sine/square relays and reads the buttons. If it lost its
     * settings (a power dip), set it up again.                                */
    if (u34_is_healthy()) {
        g_faults &= (uint16_t)~FAULT_U34;
    } else {
        g_faults |= FAULT_U34;
        u34_init();
    }
}

/* ---------------------------------------------------------------------------
 * SELF-TEST
 *
 * Both DDS chips make 100 kHz while Level is 0 and the output relays are open,
 * so nothing reaches the connectors. The cycle counters must then see 100 kHz.
 * That checks the 75 MHz clock, the DDS, the filter, U18 and U20 in one go.
 * ------------------------------------------------------------------------- */
#define TEST_WAVE_HZ     100000UL
#define TEST_TIME_MS     50

void board_self_test(void)
{
    g_test_passed = 0;
    if (g_board_state != BOARD_RUN && g_board_state != BOARD_WARM_UP) {
        g_last_error = ERR_STANDBY;                    /* no clock, no test    */
        return;
    }
    if (g_ch[CH1].state != CH_OFF || g_ch[CH2].state != CH_OFF ||
        g_ch[CH1].running || g_ch[CH2].running || sweep_is_running()) {
        g_last_error = ERR_BUSY;                       /* never disturb a user */
        return;
    }

    if (u34_is_healthy()) g_test_passed |= TEST_U34;
    if (u37_init())       g_test_passed |= TEST_U37;
    uint8_t mux_off = 0;
    if (panel_write(MUX_ADDRESS, &mux_off, 1)) g_test_passed |= TEST_MUX;
    if (storage_cal_is_good()) g_test_passed |= TEST_EEPROM;
    u37_service();
    if (g_rails & 1) g_test_passed |= TEST_RAIL_CH1;
    if (g_rails & 2) g_test_passed |= TEST_RAIL_CH2;

    uint32_t word = calc_freq_word(TEST_WAVE_HZ * 100UL);
    for (uint8_t ch = 0; ch < 2; ch++) {
        dds_set_shape(ch, false);
        dds_set_frequency(ch, word, word);
    }
    dds_start(MASK_BOTH);
    _delay_ms(2);
    uint32_t t = ms_now();
    while (ms_now() == t) { }                          /* wait for a fresh tick */
    measure_start();
    t = ms_now();
    while (ms_since(t) < TEST_TIME_MS) wdt_reset();
    measure_stop();
    dds_stop(MASK_BOTH);

    for (uint8_t ch = 0; ch < 2; ch++) {
        g_ch[ch].running = false;
        uint32_t hz = measure_count(ch) * (1000UL / TEST_TIME_MS);
        g_test_freq_hz[ch] = hz;
        if (hz > TEST_WAVE_HZ * 98 / 100 && hz < TEST_WAVE_HZ * 102 / 100)
            g_test_passed |= (ch == CH1) ? TEST_DDS_CH1 : TEST_DDS_CH2;
        channel_write_dds(ch);                          /* put things back     */
    }

    if ((g_test_passed & TEST_MUST_PASS) == TEST_MUST_PASS)
        g_faults &= (uint16_t)~FAULT_SELF_TEST;
    else
        g_faults |= FAULT_SELF_TEST;
    g_change_count++;
}
