/* ============================================================================
 * storage.h  -  things that must survive a power cut (EEPROM)
 * ========================================================================== */
#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>
#include <stdbool.h>

#define PRESET_COUNT  8

void storage_init(void);                  /* loads the calibration             */
void storage_task(void);                  /* call every 1 ms                   */
bool storage_is_busy(void);

void storage_save_cal(void);
bool storage_cal_is_good(void);

bool storage_save_preset(uint8_t number);     /* 1..8                          */
bool storage_recall_preset(uint8_t number);   /* 1..8, false if it is empty    */
bool storage_preset_exists(uint8_t number);

extern uint8_t g_preset;                  /* last preset used, 0 = none        */

#endif
