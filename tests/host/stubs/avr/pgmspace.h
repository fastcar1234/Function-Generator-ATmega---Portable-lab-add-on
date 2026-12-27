/* On a PC there is no separate flash memory, so these do nothing special. */
#include <string.h>
#define PROGMEM
#define PSTR(s) (s)
#define pgm_read_byte(p) (*(const unsigned char *)(p))
