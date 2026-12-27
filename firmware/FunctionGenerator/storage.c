/* ============================================================================
 * storage.c  -  calibration and presets in the ATmega's EEPROM (1024 bytes)
 *
 *   address   0 ..  63   calibration
 *   address  64 .. 959   8 presets, 112 bytes each
 *
 * Every block starts with a marker and ends with a checksum. If the power goes
 * off in the middle of saving, the checksum is wrong and the block is ignored.
 *
 * Writing one byte takes 3.4 ms. storage_task() writes one byte at a time in
 * the background, so the generator keeps working while it saves.
 * ========================================================================== */
#include <string.h>
#include <avr/eeprom.h>
#include <util/crc16.h>
#include "config.h"
#include "settings.h"
#include "storage.h"
#include "board.h"
#include "burst.h"
#include "channel.h"
#include "hop.h"
#include "sweep.h"

/* Change this when the layout of the saved data changes. Old data is then
 * ignored instead of being misread.                                           */
#define MARKER         0xA1

#define ADDR_CAL       0
#define ADDR_PRESETS   64
#define PRESET_SPACE   112

typedef struct PACKED {
    uint8_t       marker;
    channel_cal_t cal[2];
    system_cal_t  sys;
    uint8_t       checksum;
} cal_block_t;

typedef struct PACKED {
    uint8_t            marker;
    channel_settings_t ch[2];
    sweep_settings_t   sweep;
    hop_settings_t     hop;
    burst_settings_t   burst;
    uint8_t            options;
    uint8_t            checksum;
} preset_block_t;

/* If this line gives an error, a block no longer fits into its space */
typedef char check_size[(sizeof(preset_block_t) <= PRESET_SPACE &&
                         sizeof(cal_block_t) <= ADDR_PRESETS) ? 1 : -1];

uint8_t g_preset;

static union {
    uint8_t        bytes[1];
    cal_block_t    cal;
    preset_block_t preset;
} s_buffer;
static uint16_t s_address;
static uint8_t  s_count;                /* bytes in the buffer                 */
static uint8_t  s_done;                 /* bytes already written               */

static uint8_t checksum(const uint8_t *data, uint8_t count)
{
    uint8_t crc = 0;
    while (count--) crc = _crc_ibutton_update(crc, *data++);
    return crc;
}

static bool load(uint16_t address, uint8_t count)
{
    eeprom_read_block(&s_buffer, (const void *)address, count);
    return s_buffer.bytes[0] == MARKER &&
           checksum(s_buffer.bytes, count - 1) == s_buffer.bytes[count - 1];
}

static void begin_write(uint16_t address, uint8_t count)
{
    s_buffer.bytes[0] = MARKER;
    s_buffer.bytes[count - 1] = checksum(s_buffer.bytes, count - 1);
    s_address = address;
    s_done    = 0;
    s_count   = count;
}

bool storage_is_busy(void)
{
    return s_count != 0;
}

void storage_task(void)
{
    if (s_count == 0 || !eeprom_is_ready()) return;
    /* "update" skips bytes that are already right, which saves wear           */
    eeprom_update_byte((uint8_t *)(s_address + s_done), s_buffer.bytes[s_done]);
    if (++s_done == s_count) { s_count = 0; g_change_count++; }
}

/* --- Calibration ------------------------------------------------------------- */
bool storage_cal_is_good(void)
{
    /* A new chip is full of 0xFF. That is not a fault, just "never saved".    */
    if (storage_is_busy()) return true;
    if (eeprom_read_byte((const uint8_t *)ADDR_CAL) == 0xFF) return true;
    return load(ADDR_CAL, sizeof(cal_block_t));
}

void storage_init(void)
{
    settings_load_default_cal();
    if (load(ADDR_CAL, sizeof(cal_block_t))) {
        memcpy(g_set.cal, s_buffer.cal.cal, sizeof g_set.cal);
        g_set.sys = s_buffer.cal.sys;
    } else if (s_buffer.bytes[0] != 0xFF) {
        g_faults |= FAULT_EEPROM;
    }
}

void storage_save_cal(void)
{
    if (storage_is_busy()) { g_last_error = ERR_BUSY; return; }
    memcpy(s_buffer.cal.cal, g_set.cal, sizeof g_set.cal);
    s_buffer.cal.sys = g_set.sys;
    begin_write(ADDR_CAL, sizeof(cal_block_t));
}

/* --- Presets ------------------------------------------------------------------- */
static uint16_t preset_address(uint8_t number)
{
    return ADDR_PRESETS + (uint16_t)(number - 1) * PRESET_SPACE;
}

bool storage_preset_exists(uint8_t number)
{
    if (number < 1 || number > PRESET_COUNT || storage_is_busy()) return false;
    return load(preset_address(number), sizeof(preset_block_t));
}

bool storage_save_preset(uint8_t number)
{
    if (number < 1 || number > PRESET_COUNT) { g_last_error = ERR_BAD_ARGUMENT; return false; }
    if (storage_is_busy())                   { g_last_error = ERR_BUSY;         return false; }
    preset_block_t *p = &s_buffer.preset;
    memcpy(p->ch, g_set.ch, sizeof p->ch);
    p->sweep   = g_set.sweep;
    p->hop     = g_set.hop;
    p->burst   = g_set.burst;
    p->options = g_options;
    begin_write(preset_address(number), sizeof(preset_block_t));
    g_preset = number;
    return true;
}

bool storage_recall_preset(uint8_t number)
{
    if (number < 1 || number > PRESET_COUNT) { g_last_error = ERR_BAD_ARGUMENT; return false; }
    if (storage_is_busy())                   { g_last_error = ERR_BUSY;         return false; }
    if (!load(preset_address(number), sizeof(preset_block_t))) {
        g_last_error = ERR_PRESET_EMPTY;
        return false;
    }
#if PRESET_RECALL_OUTPUTS_OFF
    channel_off(CH1);
    channel_off(CH2);
#endif
    sweep_stop();
    const preset_block_t *p = &s_buffer.preset;
    memcpy(g_set.ch, p->ch, sizeof g_set.ch);
    g_set.sweep = p->sweep;
    g_set.hop   = p->hop;
    g_set.burst = p->burst;
    /* Lock belongs to the moment, not to the preset. Link must be off while the
     * two channels are loaded, or Ch2 would become a copy of Ch1.             */
    uint8_t options = (p->options & (uint8_t)~OPT_LOCK) | (g_options & OPT_LOCK);
    g_options &= (uint8_t)~OPT_LINK;
    burst_config_changed();
    hop_config_changed();
    g_options |= options & OPT_LINK;
    board_set_options(options);
    g_preset = number;
    return true;
}
