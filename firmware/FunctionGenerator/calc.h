/* ============================================================================
 * calc.h  -  the maths: from "1 kHz, 5 Vpp" to numbers for the chips
 *
 * Nothing in calc.c touches a pin, so the same file also runs on a normal PC.
 * That is how the tests check it (tests/host).
 * ========================================================================== */
#ifndef CALC_H
#define CALC_H

#include "settings.h"

/* The result: one number for every chip in the channel */
typedef struct {
    uint32_t freq_word;        /* AD9834 frequency register (28 bit)           */
    uint16_t phase_word;       /* AD9834 phase register (12 bit)               */
    uint16_t duty;             /* the duty really used, 0.1 % steps            */
    uint16_t level_code;       /* U14 / U23, 0..1023                           */
    uint16_t offset_code;      /* U19 / U29, 0..1023                           */
    uint16_t pwm_code;         /* U15 / U25, 0..1023                           */
    uint16_t symmetry_code;    /* J2 / J3,   0..256                            */
    bool     triangle_mode;    /* DDS makes a triangle instead of a sine       */
    bool     square_path;      /* relay RL1 / RL2: use the comparator          */
    bool     limited;          /* you asked for more than the board can do     */
    uint16_t actual_vpp_mv;    /* what you really get, at the load             */
    int16_t  actual_offset_mv;
} calc_result_t;

/* Up to here the Level code does not depend on the frequency */
#define LEVEL_IS_FLAT_BELOW_HZ 50000UL

/* Call once at start-up and whenever the clock trim changes */
void calc_set_clock_trim(int32_t trim_ppb);

uint32_t calc_freq_word(uint32_t freq_chz);
uint16_t calc_phase_word(const channel_settings_t *s, uint16_t phase, uint16_t duty);

/* Work out everything for one channel. burst = true if it makes bursts.       */
void calc_channel(const channel_settings_t *s, const channel_cal_t *cal,
                  bool burst, calc_result_t *r);

/* Only the amplitude part, used while the frequency sweeps */
void calc_level(const channel_settings_t *s, const channel_cal_t *cal,
                uint32_t freq_chz, calc_result_t *r);

/* Offset code that gives 0 V at the output (used while an output is off)      */
uint16_t calc_offset_zero(const channel_cal_t *cal);

/* The amplitude formula itself: volts out per volt in, for one Level code     */
float calc_level_gain(uint16_t code);

#endif
