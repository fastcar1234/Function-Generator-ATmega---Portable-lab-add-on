/* ============================================================================
 * pico_link.c  -  I2C slave on TWI0
 *
 * How writing works
 *   The Pico writes new settings into a waiting room (s_waiting). Nothing
 *   changes yet. When it sends the command APPLY, all of them are used at the
 *   same moment. Only the bytes that were really written are taken over, so a
 *   button press on the panel in the meantime is not undone.
 *
 * How reading works
 *   The interrupt answers from a copy (s_image). The main program refreshes
 *   that copy only while the bus is quiet, so the Pico can never read a number
 *   that is half old and half new.
 * ========================================================================== */
#include <stddef.h>
#include <string.h>
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <util/atomic.h>
#include "config.h"
#include "version.h"
#include "settings.h"
#include "pico_link.h"
#include "board.h"
#include "burst.h"
#include "buttons.h"
#include "channel.h"
#include "clock_tick.h"
#include "hop.h"
#include "panel_bus.h"
#include "storage.h"
#include "sweep.h"

#define SETTINGS_SIZE  (REG_IMAGE_END - REG_SETTINGS)               /* 160     */
typedef char check_settings[(sizeof(settings_t) == SETTINGS_SIZE) ? 1 : -1];

static uint8_t          s_image[REG_IMAGE_END];
static uint8_t          s_waiting[SETTINGS_SIZE];
static volatile uint8_t s_written[SETTINGS_SIZE / 8];   /* one bit per byte    */
static volatile bool    s_bus_busy;
static volatile bool    s_bus_moved;                    /* something happened  */

/* Commands wait here until the main program has time for them */
#define QUEUE_SIZE 8
static volatile uint8_t s_queue_cmd[QUEUE_SIZE], s_queue_arg[QUEUE_SIZE];
static volatile uint8_t s_queue_in, s_queue_out;
static volatile uint8_t s_argument;

static uint8_t s_apply_count, s_command_count;

/* --- The interrupt: one call per byte on the bus ------------------------------ */
#define TW_START_WRITE   0x60    /* the Pico wants to write to us              */
#define TW_GOT_BYTE      0x80
#define TW_STOP          0xA0    /* end of message, or a repeated start        */
#define TW_START_READ    0xA8    /* the Pico wants to read from us             */
#define TW_SENT_BYTE     0xB8
#define TW_BUS_ERROR     0x00

ISR(TWI0_vect)
{
    static uint8_t reg;                 /* the register we are at              */
    static bool    first;               /* the next byte is a register number  */
    uint8_t control = (1 << TWEN) | (1 << TWIE) | (1 << TWINT) | (1 << TWEA);
    s_bus_moved = true;

    switch (TWSR0 & 0xF8) {
    case TW_START_WRITE:
        s_bus_busy = true;
        first = true;
        break;

    case TW_GOT_BYTE: {
        uint8_t value = TWDR0;
        if (first) { reg = value; first = false; break; }
        if (reg >= REG_SETTINGS && reg < REG_IMAGE_END) {
            uint8_t i = reg - REG_SETTINGS;
            s_waiting[i] = value;
            s_written[i >> 3] |= (uint8_t)(1 << (i & 7));
        } else if (reg == REG_ARGUMENT) {
            s_argument = value;
        } else if (reg == REG_COMMAND) {
            uint8_t next = (s_queue_in + 1) % QUEUE_SIZE;
            if (next != s_queue_out) {
                s_queue_cmd[s_queue_in] = value;
                s_queue_arg[s_queue_in] = s_argument;
                s_queue_in = next;
            }
        }
        reg++;
        break;
    }

    case TW_START_READ:
        s_bus_busy = true;
        /* fall through */
    case TW_SENT_BYTE:
        TWDR0 = (reg < REG_IMAGE_END) ? s_image[reg] : 0xFF;
        reg++;
        break;

    case TW_BUS_ERROR:                  /* noise on the wires: let go          */
        control |= (1 << TWSTO);
        s_bus_busy = false;
        break;

    default:                            /* stop, or the Pico has read enough   */
        s_bus_busy = false;
        break;
    }
    TWCR0 = control;
}

void pico_link_init(void)
{
    PORTC &= (uint8_t)~((1 << PC4) | (1 << PC5));     /* the board has pull-ups */
    DDRC  &= (uint8_t)~((1 << PC4) | (1 << PC5));
    TWAR0 = PICO_I2C_ADDRESS << 1;
    TWCR0 = (1 << TWEN) | (1 << TWIE) | (1 << TWEA) | (1 << TWINT);
}

/* --- Refreshing the copy that the Pico reads ------------------------------------ */
static void put_u16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void put_u32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static bool publish(uint8_t reg, const uint8_t *data)          /* 16 bytes     */
{
    bool done = false;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (!s_bus_busy) { memcpy(&s_image[reg], data, 16); done = true; }
    }
    return done;
}

static uint8_t outputs_bits(void)
{
    uint8_t bits = 0;
    for (uint8_t ch = 0; ch < 2; ch++) {
        if (g_ch[ch].state == CH_ON)  bits |= 0x01 << ch;      /* really on    */
        if (channel_is_active(ch))    bits |= 0x10 << ch;      /* wanted       */
    }
    return bits;
}

/* The blocks are refreshed one after the other, the status block last. Its
 * counters are the ones from BEFORE the round started. So when the Pico sees a
 * new counter value, everything else is already up to date.                   */
#define BLOCK_COUNT  (REG_IMAGE_END / 16)
#define BLOCK_STATUS (REG_STATUS / 16)

static void refresh(void)
{
    static uint8_t step;
    static uint8_t change_count, apply_count, command_count;
    uint8_t b[16];
    bool    done;
    memset(b, 0, sizeof b);

    if (step == 0) {
        change_count  = g_change_count;
        apply_count   = s_apply_count;
        command_count = s_command_count;
    }
    uint8_t block = (step + BLOCK_STATUS + 1) % BLOCK_COUNT;

    if (block == REG_INFO / 16) {
        b[0] = DEVICE_ID;
        b[1] = FW_VERSION_MAJOR;
        b[2] = FW_VERSION_MINOR;
        b[3] = FW_VERSION_PATCH;
        b[4] = REGISTER_MAP_VERSION;
        b[5] = g_reset_cause;
        put_u16(&b[6], g_test_passed);
        put_u32(&b[8], g_test_freq_hz[CH1]);
        put_u32(&b[12], g_test_freq_hz[CH2]);
        done = publish(REG_INFO, b);
    } else if (block == BLOCK_STATUS) {
        b[0] = g_board_state;
        b[1] = (sweep_is_running()            ? 0x01 : 0) |
               (g_set.hop.mode != HOP_OFF     ? 0x02 : 0) |
               (burst_running() << 2) |                        /* 0x04, 0x08   */
               (storage_is_busy()             ? 0x10 : 0) |
               (g_raw_mask                    ? 0x20 : 0);
        b[2] = outputs_bits();
        b[3] = g_options;
        b[4] = (g_ch[CH1].out.limited ? 1 : 0) | (g_ch[CH2].out.limited ? 2 : 0);
        b[5] = g_rails;
        put_u16(&b[6], g_faults);
        b[8]  = change_count;
        b[9]  = apply_count;
        b[10] = command_count;
        b[11] = g_last_error;
        b[12] = g_last_button;
        b[13] = g_preset;
        put_u16(&b[14], (uint16_t)(ms_now() / 1000));
        done = publish(REG_STATUS, b);
    } else if (block == REG_ACTUAL / 16) {
        for (uint8_t ch = 0; ch < 2; ch++) {
            uint8_t *p = &b[ch * 8];
            put_u32(p, g_ch[ch].live_freq_chz);
            put_u16(p + 4, g_ch[ch].out.actual_vpp_mv);
            put_u16(p + 6, (uint16_t)g_ch[ch].out.actual_offset_mv);
        }
        done = publish(REG_ACTUAL, b);
    } else {
        uint8_t offset = block * 16 - REG_SETTINGS;
        done = publish(block * 16, (const uint8_t *)&g_set + offset);
    }
    if (done && ++step >= BLOCK_COUNT) step = 0;
}

/* --- APPLY ------------------------------------------------------------------------ */
#define TOUCHED(member) \
    (changed & (1u << (offsetof(settings_t, member) / 16)))

static void apply(void)
{
    uint16_t changed = 0;                    /* one bit per block of 16 bytes  */
    uint8_t *live = (uint8_t *)&g_set;

    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        for (uint8_t group = 0; group < sizeof s_written; group++) {
            uint8_t bits = s_written[group];
            if (!bits) continue;
            s_written[group] = 0;
            changed |= 1u << (group / 2);
            for (uint8_t i = 0; i < 8; i++)
                if (bits & (1 << i)) live[group * 8 + i] = s_waiting[group * 8 + i];
        }
    }

    uint8_t channels = 0;
    if (TOUCHED(ch[0]) || TOUCHED(cal[0]) || TOUCHED(raw)) channels |= MASK_CH1;
    if (TOUCHED(ch[1]) || TOUCHED(cal[1]) || TOUCHED(raw)) channels |= MASK_CH2;
    if (TOUCHED(sys)) {
        settings_check();
        calc_set_clock_trim(g_set.sys.clock_trim_ppb);
        channels = MASK_BOTH;
    }

    if (channels || TOUCHED(sweep)) settings_changed(channels);
    if (TOUCHED(sweep)) sweep_config_changed();
    if (TOUCHED(burst)) burst_config_changed();
    if (TOUCHED(hop) || (changed & (1u << (offsetof(settings_t, hop) / 16 + 1))))
        hop_config_changed();
    s_apply_count++;
}

/* --- Commands ------------------------------------------------------------------------ */
static void run_command(uint8_t cmd, uint8_t arg)
{
    if (cmd != CMD_CLEAR_FAULTS) g_last_error = ERR_NONE;

    switch (cmd) {
    case CMD_APPLY:         apply();                                        break;
    case CMD_OUTPUT_ON:
        if (arg & MASK_CH1) channel_on(CH1);
        if (arg & MASK_CH2) channel_on(CH2);
        break;
    case CMD_OUTPUT_OFF:
        if (arg & MASK_CH1) channel_off(CH1);
        if (arg & MASK_CH2) channel_off(CH2);
        break;
    case CMD_ALL_OFF:       board_all_off();                                break;
    case CMD_OPTION_SET:    board_set_options(g_options | arg);             break;
    case CMD_OPTION_CLEAR:  board_set_options(g_options & (uint8_t)~arg);   break;
    case CMD_SWEEP_START:   sweep_start();                                  break;
    case CMD_SWEEP_STOP:    sweep_stop();                                   break;
    case CMD_BURST_TRIGGER: burst_trigger();                                break;
    case CMD_PHASE_SYNC:    channels_phase_sync();                          break;
    case CMD_PRESET_SAVE:   storage_save_preset(arg);                       break;
    case CMD_PRESET_RECALL: storage_recall_preset(arg);                     break;
    case CMD_STANDBY:       board_standby();                                break;
    case CMD_WAKE:          board_wake();                                   break;
    case CMD_CLEAR_FAULTS:  board_clear_faults();                           break;
    case CMD_SELF_TEST:     board_self_test();                              break;
    case CMD_CAL_SAVE:      storage_save_cal();                             break;
    case CMD_CAL_DEFAULTS:
        settings_load_default_cal();
        calc_set_clock_trim(g_set.sys.clock_trim_ppb);
        settings_changed(MASK_BOTH);
        break;
    case CMD_RAW_MODE:
        g_raw_mask = arg & MASK_BOTH;
        settings_changed(MASK_BOTH);
        break;
    case CMD_LOAD_DEFAULTS:
        sweep_stop();
        settings_load_defaults();
        burst_config_changed();
        hop_config_changed();
        break;
    case CMD_RESTART:
        if (arg != 0xB0) { g_last_error = ERR_BAD_ARGUMENT; break; }
        board_all_off();
        for (;;) { }                    /* the watchdog restarts the chip      */
    default:
        g_last_error = ERR_UNKNOWN_COMMAND;
        break;
    }
    s_command_count++;
}

/* If the Pico is reset in the middle of a message, the message never ends.
 * After 100 ms without any movement, start the bus hardware again.            */
static void free_stuck_bus(void)
{
    static uint32_t quiet_since;
    if (!s_bus_busy || s_bus_moved) {
        s_bus_moved = false;
        quiet_since = ms_now();
    } else if (ms_since(quiet_since) > 100) {
        TWCR0 = 0;
        s_bus_busy = false;
        pico_link_init();
    }
}

void pico_link_task(void)
{
    free_stuck_bus();

    /* Only between two messages: the Pico may still be writing.               */
    if (!s_bus_busy && s_queue_in != s_queue_out) {
        uint8_t cmd = s_queue_cmd[s_queue_out];
        uint8_t arg = s_queue_arg[s_queue_out];
        s_queue_out = (s_queue_out + 1) % QUEUE_SIZE;
        run_command(cmd, arg);
    }
    refresh();
}
