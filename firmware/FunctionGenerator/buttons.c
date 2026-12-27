/* ============================================================================
 * buttons.c
 *
 * To change what a button does, change button_pressed() below.
 *
 * (The All Off button is not here. It has its own interrupt in board.c. The
 * Light and Menu buttons go to the Pico, not to this chip.)
 * ========================================================================== */
#include <avr/io.h>
#include <avr/interrupt.h>
#include "config.h"
#include "pins.h"
#include "buttons.h"
#include "board.h"
#include "channel.h"
#include "clock_tick.h"
#include "expander_spi.h"
#include "leds.h"
#include "storage.h"
#include "sweep.h"

uint8_t g_last_button;

static volatile bool s_changed = true;

/* U34 pulls this line low as soon as any button moves */
ISR(INT1_vect)
{
    s_changed = true;
}

void buttons_init(void)
{
    EICRA = (EICRA & (uint8_t)~((1 << ISC11) | (1 << ISC10))) | (1 << ISC11);
    EIFR  = (1 << INTF1);
    EIMSK |= (1 << INT1);
}

static void toggle_channel(uint8_t ch)
{
    if (channel_is_active(ch)) channel_off(ch);
    else                       channel_on(ch);
}

static void next_wave(uint8_t ch)
{
    uint8_t w = g_set.ch[ch].wave + 1;
    if (w >= WAVE_BUTTON_SHAPES) w = 0;
    g_set.ch[ch].wave = w;
    settings_changed(ch == CH1 ? MASK_CH1 : MASK_CH2);
}

/* Short press on Preset: go to the next preset that is not empty */
static void next_preset(void)
{
    uint8_t n = g_preset;
    for (uint8_t tries = 0; tries < PRESET_COUNT; tries++) {
        if (++n > PRESET_COUNT) n = 1;
        if (storage_preset_exists(n)) {
            storage_recall_preset(n);
            leds_flash_preset();
            return;
        }
    }
    g_last_error = ERR_PRESET_EMPTY;
}

/* Long press on Preset: save into the present preset (number 1 the first time)*/
static void save_preset(void)
{
    if (storage_save_preset(g_preset ? g_preset : 1)) leds_flash_preset();
}

static void button_pressed(uint8_t button)
{
    g_last_button = button;
    g_change_count++;

    if ((g_options & OPT_LOCK) && button != BTN_LOCK) return;

    switch (button) {
    case BTN_EN_CH1:  toggle_channel(CH1);                       break;
    case BTN_EN_CH2:  toggle_channel(CH2);                       break;
    case BTN_WAV_CH1: next_wave(CH1);                            break;
    case BTN_WAV_CH2: next_wave(CH2);                            break;
    case BTN_SWEEP:
        if (sweep_is_running()) sweep_stop(); else sweep_start();
        break;
    case BTN_LINK:    board_set_options(g_options ^ OPT_LINK);   break;
    case BTN_SYNC:    board_set_options(g_options ^ OPT_SYNC);   break;
    case BTN_LOCK:    board_set_options(g_options ^ OPT_LOCK);   break;
    default:                                                     break;
    }
}

/* Which button belongs to which bit of u34_read_buttons()? */
static const struct { uint16_t bit; uint8_t button; } s_map[] = {
    { U34B_BTN_EN_CH1,                  BTN_EN_CH1  },
    { (uint16_t)U34A_BTN_EN_CH2 << 8,   BTN_EN_CH2  },
    { U34B_BTN_WAV_CH1,                 BTN_WAV_CH1 },
    { U34B_BTN_WAV_CH2,                 BTN_WAV_CH2 },
    { U34B_BTN_SWEEP,                   BTN_SWEEP   },
    { U34B_BTN_LINK,                    BTN_LINK    },
    { U34B_BTN_SYNC,                    BTN_SYNC    },
    { U34B_BTN_LOCK,                    BTN_LOCK    },
};

void buttons_task(void)
{
    static uint16_t last_read, stable;
    static uint32_t preset_since;
    static bool     preset_waiting;
    static uint8_t  poll;

    /* Read when the interrupt line says so, and now and then anyway, in case
     * an interrupt was missed.                                                */
    bool read = s_changed || last_read != stable || preset_waiting || ++poll >= 5;
    if (!read) return;
    poll = 0;
    s_changed = false;

    /* A button counts only when two readings, 10 ms apart, agree. That removes
     * the last bit of contact bounce.                                         */
    uint16_t now = u34_read_buttons();
    bool steady = (now == last_read);
    last_read = now;

    if (steady && now != stable) {
        uint16_t new_presses = now & (uint16_t)~stable;
        stable = now;
        for (uint8_t i = 0; i < sizeof s_map / sizeof s_map[0]; i++)
            if (new_presses & s_map[i].bit) button_pressed(s_map[i].button);

        if (new_presses & U34B_BTN_PRESET) {
            button_pressed(BTN_PRESET);
            if (!(g_options & OPT_LOCK)) { preset_waiting = true; preset_since = ms_now(); }
        }
    }

    /* Preset does two things: short press = recall, long press = save */
    if (preset_waiting) {
        if (ms_since(preset_since) >= BUTTON_LONG_PRESS_MS) {
            preset_waiting = false;
            save_preset();
        } else if (!(stable & U34B_BTN_PRESET)) {
            preset_waiting = false;
            next_preset();
        }
    }
}
