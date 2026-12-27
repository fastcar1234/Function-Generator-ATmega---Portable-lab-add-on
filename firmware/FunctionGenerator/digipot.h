/* ============================================================================
 * digipot.h  -  the electronic knobs: Level, Offset, Duty and Symmetry
 * ========================================================================== */
#ifndef DIGIPOT_H
#define DIGIPOT_H

#include <stdint.h>

void pot_set_level(uint8_t ch, uint16_t code);      /* 0..1023                 */
void pot_set_offset(uint8_t ch, uint16_t code);     /* 0..1023                 */
void pot_set_pwm(uint8_t ch, uint16_t code);        /* 0..1023                 */
void pot_set_symmetry(uint8_t ch, uint16_t code);   /* 0..256                  */

#endif
