/* ============================================================================
 * hop.c
 *
 * Each DDS chip holds two frequencies (A and B) and two phases (A and B). The
 * pins DDS_FSEL and DDS_PSEL choose which one is used. Timer 3 flips the pin.
 *
 * The two pins go to BOTH chips. A channel that should not hop simply gets the
 * same value in A and B (channel.c does that).
 * ========================================================================== */
#include <avr/io.h>
#include <avr/interrupt.h>
#include "config.h"
#include "pins.h"
#include "settings.h"
#include "hop.h"
#include "channel.h"
#include "sweep.h"

static volatile uint8_t s_pin;

ISR(TIMER3_COMPA_vect)
{
    PINB = s_pin;                    /* writing a 1 to PINx flips the pin      */
}

void hop_config_changed(void)
{
    hop_settings_t *h = &g_set.hop;

    if (h->mode != HOP_OFF && (g_set.burst.channels != 0 || sweep_is_running())) {
        h->mode = HOP_OFF;                       /* one special mode at a time */
        g_last_error = ERR_NOT_POSSIBLE;
    }

    TCCR3B = 0;                                             /* timer stopped   */
    TIMSK3 = 0;
    if (!sweep_is_running()) {              /* (the sweep uses FSEL itself)    */
        PORTB &= (uint8_t)~(1 << PIN_DDS_FSEL);             /* back to A       */
        PORTB &= (uint8_t)~(1 << PIN_DDS_PSEL);
    }
    settings_changed(MASK_BOTH);                            /* load A and B    */
    if (h->mode == HOP_OFF) return;

    s_pin = (h->mode == HOP_FSK) ? (1 << PIN_DDS_FSEL) : (1 << PIN_DDS_PSEL);

    /* The pin flips twice per round. The timer counts to 65536 at most, so slow
     * rates need a slower timer clock.                                        */
    uint32_t flips_per_100s = h->rate_chz * 2;
    uint32_t count;
    uint8_t  clock_bits;
    if (flips_per_100s >= 5000) {                           /* from 25 Hz up   */
        count = (F_CPU / 8 * 100UL + flips_per_100s / 2) / flips_per_100s;
        clock_bits = (1 << CS31);                           /* 16 MHz / 8      */
    } else {
        count = (F_CPU / 1024 * 100UL + flips_per_100s / 2) / flips_per_100s;
        clock_bits = (1 << CS32) | (1 << CS30);             /* 16 MHz / 1024   */
    }
    if (count > 65536UL) count = 65536UL;

    TCCR3A = 0;
    TCNT3  = 0;
    OCR3A  = (uint16_t)(count - 1);
    TIFR3  = (1 << OCF3A);
    TIMSK3 = (1 << OCIE3A);
    TCCR3B = (1 << WGM32) | clock_bits;                     /* count to OCR3A  */
}
