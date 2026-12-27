/* ============================================================================
 * ad9834.h  -  the two DDS chips that make the waves (U11 and U21)
 * ========================================================================== */
#ifndef AD9834_H
#define AD9834_H

#include <stdint.h>
#include <stdbool.h>

#define CH1        0
#define CH2        1
#define MASK_CH1   1        /* used where one or both channels can be chosen   */
#define MASK_CH2   2
#define MASK_BOTH  3

void dds_init_pins(void);                         /* waves stopped             */

void dds_set_shape(uint8_t ch, bool triangle);
/* Two frequencies per chip. Normally both are the same. Hop (FSK) uses two
 * different ones, and a Ch2 burst uses 0 for the second one.                  */
void dds_set_frequency(uint8_t ch, uint32_t word0, uint32_t word1);
void dds_prepare_frequency(uint8_t ch, uint32_t word);
void dds_use_prepared(void);
bool dds_uses_b(void);
void dds_set_phase(uint8_t ch, uint16_t word0, uint16_t word1);

/* Stop = output rests at the middle voltage. mask = MASK_CH1, MASK_CH2 or
 * MASK_BOTH. Starting both with one call starts them at the same moment.      */
void dds_stop(uint8_t mask);
void dds_start(uint8_t mask);

/* The All Off button sets this. While it is true nothing can start.           */
extern volatile bool g_all_off_active;

#endif
