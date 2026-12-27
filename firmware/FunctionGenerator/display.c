/* ============================================================================
 * display.c  -  two SSD1306 displays, 128 x 32 dots
 *
 *     +---------------------+
 *     |CH1 SINE           ON|   small letters, 21 per line
 *     |                     |
 *     | 1 . 0 0 0 0 0 k H z |   big letters, 10 per line
 *     |                     |
 *     |10.00Vpp  +0.00V     |   small letters
 *     +---------------------+
 *
 * Sending a whole picture would keep the program busy for 50 ms. So each call
 * sends only a few letters, and only letters that have changed.
 * ========================================================================== */
#include <string.h>
#include <avr/pgmspace.h>
#include "config.h"
#include "pins.h"
#include "version.h"
#include "display.h"
#include "board.h"
#include "channel.h"
#include "clock_tick.h"
#include "font5x7.h"
#include "panel_bus.h"
#include "sweep.h"
#include "textnum.h"

#define SMALL_LETTERS  21
#define BIG_LETTERS    10
#define ROWS           3            /* top line, big line, bottom line         */

/* How much may be sent in one call? A small letter counts as 1 (it takes about
 * 1.2 ms), a big one as 3. More = the picture changes faster, but every other
 * job has to wait longer.                                                     */
#define WORK_PER_CALL  3

/* What each display shows now, so that only the differences are sent          */
static char     s_shown[2][ROWS][SMALL_LETTERS];
static bool     s_ready[2];
static bool     s_tried[2];             /* false = never looked for it yet     */
static uint32_t s_last_try[2];
#define TRY_AGAIN_MS 1000

static const uint8_t setup_commands[] PROGMEM = {
    0xAE,               /* display off                                         */
    0xD5, 0x80,         /* clock                                               */
    0xA8, 31,           /* 32 lines                                            */
    0xD3, 0,            /* no vertical shift                                   */
    0x40,               /* start at line 0                                     */
    0x8D, 0x14,         /* use the built-in voltage booster                    */
    0x20, 0x02,         /* page addressing                                     */
    0xA1, 0xC8,         /* turn the picture 180 degrees: use A0, C0 instead if
                           it is upside down on your panel                     */
    0xDA, 0x02,         /* wiring of a 128 x 32 display                        */
    0x81, 0x8F,         /* brightness, 0x00 to 0xFF                            */
    0xD9, 0xF1,
    0xDB, 0x40,
    0xA4, 0xA6,         /* show the memory, not inverted                       */
    0xAF,               /* display on                                          */
};

static bool choose(uint8_t which)
{
    uint8_t mux = 1 << which;
    return panel_write(MUX_ADDRESS, &mux, 1);
}

static bool place(uint8_t page, uint8_t column)
{
    uint8_t msg[4] = { 0x00, 0xB0 | page, column & 0x0F, 0x10 | (column >> 4) };
    return panel_write(OLED_ADDRESS, msg, sizeof msg);
}

/* Clears one display. This takes 50 ms, but it happens only once.             */
static bool setup(uint8_t which)
{
    if (!choose(which) || !panel_begin(OLED_ADDRESS)) return false;
    bool ok = panel_put(0x00);
    for (uint8_t i = 0; i < sizeof setup_commands; i++)
        ok = ok && panel_put(pgm_read_byte(&setup_commands[i]));
    panel_end();
    for (uint8_t page = 0; page < 4 && ok; page++) {
        ok = place(page, 0) && panel_begin(OLED_ADDRESS) && panel_put(0x40);
        for (uint8_t i = 0; i < 128; i++) ok = ok && panel_put(0);
        panel_end();
    }
    memset(s_shown[which], ' ', sizeof s_shown[which]);
    return ok;
}

static uint8_t column_of(char letter, uint8_t column)
{
    if (letter < ' ' || letter > FONT_LAST) letter = '?';
    if (column >= 5) return 0;                         /* gap between letters  */
    return pgm_read_byte(&font5x7[(uint8_t)(letter - ' ') * 5 + column]);
}

/* 0b1011 -> 0b11001111: every dot becomes two dots                            */
static uint8_t stretch(uint8_t four_bits)
{
    uint8_t out = 0;
    for (uint8_t i = 0; i < 4; i++)
        if (four_bits & (1 << i)) out |= 3 << (i * 2);
    return out;
}

static bool draw_small(uint8_t page, uint8_t position, char letter)
{
    if (!place(page, position * 6) || !panel_begin(OLED_ADDRESS)) return false;
    bool ok = panel_put(0x40);
    for (uint8_t c = 0; c < 6; c++) ok = ok && panel_put(column_of(letter, c));
    panel_end();
    return ok;
}

static bool draw_big(uint8_t page, uint8_t position, char letter)
{
    for (uint8_t half = 0; half < 2; half++) {
        if (!place(page + half, 4 + position * 12) || !panel_begin(OLED_ADDRESS)) return false;
        bool ok = panel_put(0x40);
        for (uint8_t c = 0; c < 6; c++) {
            uint8_t dots = column_of(letter, c);
            dots = stretch(half ? dots >> 4 : dots & 0x0F);
            ok = ok && panel_put(dots) && panel_put(dots);
        }
        panel_end();
        if (!ok) return false;
    }
    return true;
}

/* --- What to show --------------------------------------------------------------- */
static const char *wave_name(uint8_t wave)
{
    switch (wave) {
    case WAVE_SINE:     return PSTR("SINE");
    case WAVE_TRIANGLE: return PSTR("TRIANGLE");
    case WAVE_SQUARE:   return PSTR("SQUARE");
    case WAVE_PULSE:    return PSTR("PULSE");
    default:            return PSTR("DC");
    }
}

static const char *state_name(uint8_t ch)
{
    if (g_faults & (ch == CH1 ? FAULT_RAIL_CH1 : FAULT_RAIL_CH2)) return PSTR("POWER!");
    switch (g_ch[ch].state) {
    case CH_OFF:
    case CH_STOPPING: return PSTR("   OFF");
    case CH_WAITING:  return PSTR("  WAIT");
    default:          break;
    }
    if (g_ch[ch].out.limited)      return PSTR(" LIMIT");
    if (g_set.burst.channels & (1 << ch)) return PSTR(" BURST");
    if (sweep_is_running() && (g_set.sweep.channels & (1 << ch))) return PSTR(" SWEEP");
    if (g_set.hop.mode != HOP_OFF && (g_set.hop.channels & (1 << ch))) return PSTR("   HOP");
    return PSTR("    ON");
}

/* Millivolts as "10.00" or, below 1 V, still "0.50" */
static char *put_volts(char *p, int32_t mv)
{
    mv += (mv < 0) ? -5 : 5;
    return put_decimal(p, mv / 10, 2);
}

static void make_line(uint8_t ch, uint8_t row, char *line)
{
    memset(line, ' ', SMALL_LETTERS + 6);
    char *p = line;

    if (g_board_state == BOARD_STANDBY) {
        if (row == 1 && ch == CH1) put_text(line, PSTR("STANDBY"));
        return;
    }
    switch (row) {
    case 0:
        p = put_text(p, ch == CH1 ? PSTR("CH1 ") : PSTR("CH2 "));
        put_text(p, wave_name(g_set.ch[ch].wave));
        put_text(line + SMALL_LETTERS - 6, state_name(ch));
        break;
    case 1:
        if (g_set.ch[ch].wave == WAVE_DC) put_text(p, PSTR("DC"));
        else                              put_frequency(p, g_ch[ch].live_freq_chz);
        break;
    default:
        if (g_set.ch[ch].wave != WAVE_DC) {
            p = put_volts(p, g_ch[ch].out.actual_vpp_mv);
            p = put_text(p, PSTR("Vpp "));
        }
        if (g_ch[ch].out.actual_offset_mv >= 0) *p++ = '+';
        p = put_volts(p, g_ch[ch].out.actual_offset_mv);
        *p++ = 'V';
        if (g_set.ch[ch].wave == WAVE_PULSE) {
            *p++ = ' ';
            p = put_decimal(p, g_set.ch[ch].duty / 10, 0);
            *p++ = '%';
        }
        break;
    }
}

void display_task(void)
{
    static uint8_t which, row;
    char line[SMALL_LETTERS + 6];

    if (!s_ready[which]) {
        /* Not there yet. Try again once per second, the panel may be plugged in
         * later.                                                              */
        if (!s_tried[which] || ms_since(s_last_try[which]) >= TRY_AGAIN_MS) {
            s_tried[which]    = true;
            s_last_try[which] = ms_now();
            s_ready[which]    = setup(which);
        }
        if (!s_ready[which]) which = !which;
        return;
    }

    make_line(which, row, line);
    uint8_t letters = (row == 1) ? BIG_LETTERS : SMALL_LETTERS;
    uint8_t sent = 0;
    for (uint8_t i = 0; i < letters; i++) {
        if (line[i] == s_shown[which][row][i]) continue;
        if (sent >= WORK_PER_CALL) return;             /* the rest comes later */
        if (sent == 0 && !choose(which)) { s_ready[which] = false; return; }
        bool ok = (row == 1) ? draw_big(1, i, line[i])
                             : draw_small(row == 0 ? 0 : 3, i, line[i]);
        if (!ok) { s_ready[which] = false; return; }
        s_shown[which][row][i] = line[i];
        sent += (row == 1) ? 3 : 1;
    }

    if (++row >= ROWS) { row = 0; which = !which; }
}
