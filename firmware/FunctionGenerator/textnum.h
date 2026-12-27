/* ============================================================================
 * textnum.h  -  numbers to text and text to numbers
 *
 * The usual printf() would work too, but it needs several kilobytes of memory.
 * ========================================================================== */
#ifndef TEXTNUM_H
#define TEXTNUM_H

#include <stdint.h>
#include <stdbool.h>

/* Each function writes to *p and returns the place where the next text goes.
 * None of them adds the zero at the end.                                      */
char *put_text(char *p, const char *flash_text);           /* use with PSTR()  */
char *put_number(char *p, uint32_t value);
char *put_decimal(char *p, int32_t value, uint8_t decimals); /* 1234,2 = 12.34 */
char *put_frequency(char *p, uint32_t freq_chz);           /* always 10 letters*/

/* "1.5k" with decimals = 2 gives 150000. Understands k and M at the end.
 * Moves *text behind the number. Returns false if there is no number.         */
bool read_decimal(const char **text, uint8_t decimals, int32_t *value);

#endif
