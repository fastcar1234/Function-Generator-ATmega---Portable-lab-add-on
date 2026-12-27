/* ============================================================================
 * pico_link.h  -  the I2C link to the Raspberry Pi Pico
 *
 * To the Pico this board looks like one I2C chip at address 0x42 with 256
 * registers. docs/i2c_registers.md lists them all.
 * ========================================================================== */
#ifndef PICO_LINK_H
#define PICO_LINK_H

#include <stdint.h>

/* Register addresses */
#define REG_INFO        0x00     /* who am I, versions, self-test result       */
#define REG_STATUS      0x10     /* what is happening now                      */
#define REG_ACTUAL      0x20     /* the values that really come out            */
#define REG_SETTINGS    0x30     /* g_set, 160 bytes, can be written           */
#define REG_IMAGE_END   0xD0
#define REG_ARGUMENT    0xF0     /* write the argument first ...               */
#define REG_COMMAND     0xF1     /* ... then the command. It runs at once.     */

/* Commands */
#define CMD_APPLY            1   /* use the settings that were just written    */
#define CMD_OUTPUT_ON        2   /* argument: 1 = Ch1, 2 = Ch2, 3 = both       */
#define CMD_OUTPUT_OFF       3   /*           "                                */
#define CMD_ALL_OFF          4
#define CMD_OPTION_SET       5   /* argument: OPT_... bits to switch on        */
#define CMD_OPTION_CLEAR     6   /*           OPT_... bits to switch off       */
#define CMD_SWEEP_START      7
#define CMD_SWEEP_STOP       8
#define CMD_BURST_TRIGGER    9
#define CMD_PHASE_SYNC      10
#define CMD_PRESET_SAVE     11   /* argument: 1..8                             */
#define CMD_PRESET_RECALL   12   /* argument: 1..8                             */
#define CMD_STANDBY         13
#define CMD_WAKE            14
#define CMD_CLEAR_FAULTS    15
#define CMD_SELF_TEST       16
#define CMD_CAL_SAVE        17
#define CMD_CAL_DEFAULTS    18
#define CMD_RAW_MODE        19   /* argument: channels under direct control    */
#define CMD_LOAD_DEFAULTS   20   /* all settings back to config.h              */
#define CMD_RESTART         21   /* argument must be 0xB0, against accidents   */

void pico_link_init(void);
void pico_link_task(void);       /* call as often as possible                  */

#endif
