/* ============================================================================
 * board.h  -  things that concern the whole board: power, faults, All Off
 * ========================================================================== */
#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    BOARD_WARM_UP = 0,          /* just switched on, C99 / C134 are charging   */
    BOARD_RUN = 1,              /* normal                                      */
    BOARD_GOING_TO_STANDBY = 2, /* switching the outputs off                   */
    BOARD_STANDBY = 3,          /* the Pico may now switch off the +/-14 V     */
    BOARD_WAKING = 4            /* the +/-14 V rails are coming up             */
} board_state_t;

extern board_state_t g_board_state;

/* Faults: one bit each. They stay until cleared or until the next attempt.    */
#define FAULT_RAIL_CH1    0x0001   /* +/-14 V of Ch1 dropped, output was cut   */
#define FAULT_RAIL_CH2    0x0002
#define FAULT_U34         0x0004   /* button/relay chip does not answer        */
#define FAULT_U37         0x0008   /* light/rail chip does not answer          */
#define FAULT_EEPROM      0x0010   /* saved calibration was damaged            */
#define FAULT_WATCHDOG    0x0020   /* the program hung and was restarted       */
#define FAULT_SELF_TEST   0x0040   /* last self-test failed                    */
extern uint16_t g_faults;

extern uint8_t  g_reset_cause;     /* why did the chip start? (MCUSR)          */

/* Self-test results: one bit for each part that PASSED                        */
#define TEST_U34          0x0001
#define TEST_U37          0x0002
#define TEST_MUX          0x0004
#define TEST_DDS_CH1      0x0008
#define TEST_DDS_CH2      0x0010
#define TEST_EEPROM       0x0020
#define TEST_RAIL_CH1     0x0040
#define TEST_RAIL_CH2     0x0080
#define TEST_MUST_PASS    0x003F   /* rails may be off, so they do not count   */
extern uint16_t g_test_passed;
extern uint32_t g_test_freq_hz[2]; /* measured with a 100 kHz wave             */

void board_early_init(void);       /* very first thing after power-up          */
void board_init(void);
void board_task(void);             /* call every 20 ms                         */

void board_all_off(void);
void board_all_off_cleanup(void);
void board_set_options(uint8_t options);
void board_standby(void);
void board_wake(void);
void board_clear_faults(void);
void board_self_test(void);        /* takes about 0.2 s, outputs must be off   */

#endif
