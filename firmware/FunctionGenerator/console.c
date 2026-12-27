/* ============================================================================
 * console.c  -  a small command line on the USB port
 *
 * Open the port with any serial terminal (speed: see CONSOLE_BAUD), type "help"
 * and press Enter. Turn on "local echo" in the terminal to see what you type.
 *
 *   1 f 2.5k        channel 1, frequency 2.5 kHz
 *   1 v 3.3         channel 1, 3.3 Vpp
 *   2 w square      channel 2, square wave
 *   1 on            channel 1 output on
 * ========================================================================== */
#include <string.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include "config.h"
#include "version.h"
#include "console.h"
#include "board.h"
#include "burst.h"
#include "channel.h"
#include "hop.h"
#include "panel_bus.h"
#include "storage.h"
#include "sweep.h"
#include "textnum.h"

#define LINE_SIZE  40
static volatile char    s_line[LINE_SIZE];
static volatile uint8_t s_length;
static volatile bool    s_line_ready;

ISR(USART0_RX_vect)
{
    char c = UDR0;
    if (s_line_ready) return;                       /* still working on the last*/
    if (c == '\r' || c == '\n') {
        if (s_length) { s_line[s_length] = 0; s_line_ready = true; }
    } else if (c == 8 || c == 127) {                /* backspace               */
        if (s_length) s_length--;
    } else if (s_length < LINE_SIZE - 1) {
        s_line[s_length++] = c;
    }
}

/* --- Sending: a waiting line that the interrupt empties ----------------------- */
#define TX_SIZE 64                                  /* must be 32, 64 or 128   */
static volatile uint8_t s_tx[TX_SIZE], s_tx_in, s_tx_out;

ISR(USART0_UDRE_vect)
{
    if (s_tx_in == s_tx_out) { UCSR0B &= (uint8_t)~(1 << UDRIE0); return; }
    UDR0 = s_tx[s_tx_out];
    s_tx_out = (s_tx_out + 1) & (TX_SIZE - 1);
}

static bool tx_full(void)
{
    return ((s_tx_in + 1) & (TX_SIZE - 1)) == s_tx_out;
}

static void print_char(char c)
{
    while (tx_full()) { }
    s_tx[s_tx_in] = c;
    s_tx_in = (s_tx_in + 1) & (TX_SIZE - 1);
    UCSR0B |= (1 << UDRIE0);
}

static void print(const char *flash_text)
{
    char c;
    while ((c = pgm_read_byte(flash_text++)) != 0) print_char(c);
}

static void print_value(int32_t value, uint8_t decimals)
{
    char b[14], *end = put_decimal(b, value, decimals);
    for (char *p = b; p < end; p++) print_char(*p);
}

void console_init(void)
{
    UBRR0  = (uint16_t)((F_CPU / 8 + CONSOLE_BAUD / 2) / CONSOLE_BAUD - 1);
    UCSR0A = (1 << U2X0);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);         /* 8 data bits, no parity  */
    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);
    print(PSTR("\r\nFunction generator " FW_VERSION_TEXT "  type help\r\n"));
}

/* --- Printing the state --------------------------------------------------------- */
static void print_status(void)
{
    for (uint8_t ch = 0; ch < 2; ch++) {
        const channel_settings_t *s = &g_set.ch[ch];
        print(PSTR("CH"));    print_value(ch + 1, 0);
        print(g_ch[ch].state == CH_ON ? PSTR(" ON  w=")
              : channel_is_active(ch) ? PSTR(" ... w=") : PSTR(" off w="));
        print_value(s->wave, 0);
        print(PSTR(" f="));   print_value(g_ch[ch].live_freq_chz, 2);
        print(PSTR(" v="));   print_value(g_ch[ch].out.actual_vpp_mv, 3);
        print(PSTR(" o="));   print_value(g_ch[ch].out.actual_offset_mv, 3);
        print(PSTR(" d="));   print_value(s->duty, 1);
        print(PSTR(" p="));   print_value(s->phase, 1);
        print(PSTR(" load=")); print_value(s->load_ohms, 0);
        if (g_ch[ch].out.limited) print(PSTR(" LIMIT"));
        print(PSTR("\r\n"));
    }
    print(PSTR("state="));    print_value(g_board_state, 0);
    print(PSTR(" rails="));   print_value(g_rails, 0);
    print(PSTR(" faults="));  print_value(g_faults, 0);
    print(PSTR(" error="));   print_value(g_last_error, 0);
    print(PSTR(" options=")); print_value(g_options, 0);
    print(PSTR("\r\n"));
}

static void print_help(void)
{
    print(PSTR("1 f 2.5k   frequency in Hz (k and M allowed)\r\n"
               "1 v 3.3    amplitude in Vpp\r\n"
               "1 o -1.5   offset in V\r\n"
               "1 d 25     duty in %\r\n"
               "1 p 90     phase in degrees\r\n"
               "1 l 50     load in ohm, 0 = high impedance\r\n"
               "1 w sine   sine, triangle, square, pulse, dc\r\n"
               "1 on / 1 off    (2 = channel 2)\r\n"));
    print(PSTR("off  status  test  sweep  link  sync  ttl\r\n"
               "save 1  load 1  standby  wake  clear\r\n"));
}

/* --- Understanding a line --------------------------------------------------------- */
static bool word_is(const char **t, const char *flash_word)
{
    uint8_t n = strlen_P(flash_word);
    if (strncmp_P(*t, flash_word, n) != 0) return false;
    if ((*t)[n] != 0 && (*t)[n] != ' ') return false;
    *t += n;
    while (**t == ' ') (*t)++;
    return true;
}

static bool channel_command(uint8_t ch, const char *t)
{
    channel_settings_t *s = &g_set.ch[ch];
    int32_t v;

    if (word_is(&t, PSTR("on")))  { channel_on(ch);  return true; }
    if (word_is(&t, PSTR("off"))) { channel_off(ch); return true; }

    if (word_is(&t, PSTR("w"))) {
        if      (*t == 's' && t[1] == 'i') s->wave = WAVE_SINE;
        else if (*t == 't')                s->wave = WAVE_TRIANGLE;
        else if (*t == 's')                s->wave = WAVE_SQUARE;
        else if (*t == 'p')                s->wave = WAVE_PULSE;
        else if (*t == 'd')                s->wave = WAVE_DC;
        else return false;
    }
    else if (word_is(&t, PSTR("f")) && read_decimal(&t, 2, &v) && v > 0)  s->freq_chz  = v;
    else if (word_is(&t, PSTR("v")) && read_decimal(&t, 3, &v) && v >= 0) s->vpp_mv    = v > 60000 ? 60000 : v;
    else if (word_is(&t, PSTR("o")) && read_decimal(&t, 3, &v))           s->offset_mv = v > 30000 ? 30000 : v < -30000 ? -30000 : v;
    else if (word_is(&t, PSTR("d")) && read_decimal(&t, 1, &v) && v >= 0) s->duty      = v > 1000 ? 1000 : v;
    else if (word_is(&t, PSTR("p")) && read_decimal(&t, 1, &v) && v >= 0) s->phase     = v % 3600;
    else if (word_is(&t, PSTR("l")) && read_decimal(&t, 0, &v) && v >= 0) s->load_ohms = v > 65535 ? 65535 : v;
    else return false;

    settings_changed(ch == CH1 ? MASK_CH1 : MASK_CH2);
    return true;
}

static bool run_line(const char *t)
{
    int32_t v = 1;
    if ((*t == '1' || *t == '2') && t[1] == ' ') return channel_command(*t - '1', t + 2);

    if (word_is(&t, PSTR("help")))    { print_help(); return true; }
    if (word_is(&t, PSTR("status")))  { print_status(); return true; }
    if (word_is(&t, PSTR("off")))     { board_all_off(); return true; }
    if (word_is(&t, PSTR("sweep")))   { if (sweep_is_running()) sweep_stop(); else sweep_start(); return true; }
    if (word_is(&t, PSTR("link")))    { board_set_options(g_options ^ OPT_LINK); return true; }
    if (word_is(&t, PSTR("sync")))    { board_set_options(g_options ^ OPT_SYNC); return true; }
    if (word_is(&t, PSTR("ttl")))     { board_set_options(g_options ^ OPT_TTL_ON); return true; }
    if (word_is(&t, PSTR("standby"))) { board_standby(); return true; }
    if (word_is(&t, PSTR("wake")))    { board_wake(); return true; }
    if (word_is(&t, PSTR("clear")))   { board_clear_faults(); return true; }
    if (word_is(&t, PSTR("save")))    { read_decimal(&t, 0, &v); return storage_save_preset(v); }
    if (word_is(&t, PSTR("load")))    { read_decimal(&t, 0, &v); return storage_recall_preset(v); }
    if (word_is(&t, PSTR("test"))) {
        board_self_test();
        print(PSTR("passed="));   print_value(g_test_passed, 0);
        print(PSTR(" ch1="));     print_value(g_test_freq_hz[0], 0);
        print(PSTR("Hz ch2="));   print_value(g_test_freq_hz[1], 0);
        print(PSTR("Hz (should be 100000)\r\n"));
        return true;
    }
    return false;
}

void console_task(void)
{
    if (!s_line_ready) return;
    print(run_line((const char *)s_line) ? PSTR("ok\r\n") : PSTR("? type help\r\n"));
    s_length = 0;
    s_line_ready = false;
}
