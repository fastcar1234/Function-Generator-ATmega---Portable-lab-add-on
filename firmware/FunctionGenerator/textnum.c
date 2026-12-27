/* ============================================================================
 * textnum.c
 * ========================================================================== */
#include <avr/pgmspace.h>
#include "textnum.h"

char *put_text(char *p, const char *flash_text)
{
    char c;
    while ((c = pgm_read_byte(flash_text++)) != 0) *p++ = c;
    return p;
}

char *put_number(char *p, uint32_t value)
{
    char    digits[10];
    uint8_t n = 0;
    do { digits[n++] = '0' + value % 10; value /= 10; } while (value);
    while (n) *p++ = digits[--n];
    return p;
}

char *put_decimal(char *p, int32_t value, uint8_t decimals)
{
    if (value < 0) { *p++ = '-'; value = -value; }
    uint32_t one = 1;
    for (uint8_t i = 0; i < decimals; i++) one *= 10;
    p = put_number(p, (uint32_t)value / one);
    if (!decimals) return p;
    *p++ = '.';
    uint32_t rest = (uint32_t)value % one;
    while (one > 1) {
        one /= 10;
        *p++ = '0' + rest / one;
        rest %= one;
    }
    return p;
}

/* Shows 6 digits, for example "1.00000kHz", "250.000kHz" or "12.50 Hz" */
char *put_frequency(char *p, uint32_t f)
{
    char *start = p;
    if (f < 100000UL) {                          /* below 1000 Hz              */
        p = put_decimal(p, f, 2);
        *p++ = ' ';
        *p++ = 'H'; *p++ = 'z';
    } else {
        char     unit = 'k';
        uint32_t value = f;                      /* 0.01 Hz = 5 decimals of kHz*/
        uint8_t  decimals = 5;
        if (f >= 100000000UL) { unit = 'M'; value = f / 1000; }   /* 10 Hz     */
        while (value >= 1000000UL) { value = (value + 5) / 10; decimals--; }
        p = put_decimal(p, value, decimals);
        *p++ = unit;
        *p++ = 'H'; *p++ = 'z';
    }
    while (p < start + 10) *p++ = ' ';
    return p;
}

bool read_decimal(const char **text, uint8_t decimals, int32_t *value)
{
    const char *t = *text;
    while (*t == ' ') t++;
    bool minus = (*t == '-');
    if (*t == '-' || *t == '+') t++;

    uint64_t v = 0;
    uint8_t  places = 0;
    bool     point = false, any = false;
    for (; (*t >= '0' && *t <= '9') || (*t == '.' && !point); t++) {
        if (*t == '.') { point = true; continue; }
        any = true;
        if (point && places >= 9) continue;
        if (v < 100000000000ULL) v = v * 10 + (uint8_t)(*t - '0');
        if (point) places++;
    }
    if (!any) return false;

    int8_t shift = (int8_t)decimals - (int8_t)places;
    if (*t == 'k' || *t == 'K') { shift += 3; t++; }
    if (*t == 'm' || *t == 'M') { shift += 6; t++; }
    while (shift > 0) { v *= 10; shift--; }
    while (shift < 0) { v /= 10; shift++; }
    if (v > 2147483647ULL) v = 2147483647ULL;
    *value = minus ? -(int32_t)v : (int32_t)v;
    *text = t;
    return true;
}
