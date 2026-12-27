/* ============================================================================
 * burst.c  -  exactly N cycles, counted by the ATmega's hardware
 *
 * U20 and U30 turn every wave cycle into one pulse on CYC_CH1 / CYC_CH2. Those
 * pulses clock Timer 0 (channel 1) and Timer 1 (channel 2). When a timer has
 * counted far enough, it moves a pin BY ITSELF, without waiting for software:
 *
 *   Ch1: Timer 0 pulls DDS_Reset_Ch1 high          -> the wave stops.
 *   Ch2: Timer 1 pulls DDS_FSEL high. Register FREQ1 of channel 2 holds the
 *        frequency 0, so the wave freezes. A moment later the interrupt pulls
 *        DDS_Reset_Ch2 high and FSEL goes low again.
 *
 * Timer 0 only counts to 256. For more cycles it goes round several times and
 * the interrupt counts the rounds ("laps"). The start value is chosen so that
 * the last lap always ends at the highest number, which leaves the software
 * plenty of time to get ready for it.
 * ========================================================================== */
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/atomic.h>
#include "config.h"
#include "pins.h"
#include "settings.h"
#include "burst.h"
#include "channel.h"
#include "clock_tick.h"
#include "sweep.h"

static volatile uint16_t s_laps[2];     /* full rounds still to go             */
static volatile uint8_t  s_running;     /* bit 0 = Ch1, bit 1 = Ch2            */
static volatile bool     s_measuring;
static uint32_t          s_last_start;

/* What a timer does with its pin when it reaches the end */
#define T0_PIN_FREE   0
#define T0_PIN_LOW    (1 << COM0A1)
#define T0_PIN_HIGH   ((1 << COM0A1) | (1 << COM0A0))
#define T1_PIN_FREE   0
#define T1_PIN_LOW    (1 << COM1A1)
#define T1_PIN_HIGH   ((1 << COM1A1) | (1 << COM1A0))

/* Clock source: rising edges on the T0 / T1 pin */
#define T0_COUNT_PIN  ((1 << CS02) | (1 << CS01) | (1 << CS00))
#define T1_COUNT_PIN  ((1 << CS12) | (1 << CS11) | (1 << CS10))

/* --- Timer 0 went past 255 --------------------------------------------------- */
ISR(TIMER0_OVF_vect)
{
    if (s_measuring) { s_laps[0]++; return; }
    if (s_laps[0] == 0) {                        /* that was the last cycle    */
        PORTD |= (1 << PIN_DDS_RESET_CH1);       /* keep it stopped ...        */
        TCCR0A = T0_PIN_FREE;                    /* ... and free the pin       */
        TCCR0B = 0;
        s_running &= (uint8_t)~MASK_CH1;
    } else if (--s_laps[0] == 0) {
        TCCR0A = T0_PIN_HIGH;                    /* stop at the end of this lap*/
    }
}

/* --- Timer 1 went past 65535 ------------------------------------------------- */
ISR(TIMER1_OVF_vect)
{
    if (s_measuring) { s_laps[1]++; return; }
    if (s_laps[1] == 0) {
        PORTD |= (1 << PIN_DDS_RESET_CH2);
        TCCR1A = T1_PIN_FREE;                    /* FSEL back to low (PORTB)   */
        TCCR1B = 0;
        s_running &= (uint8_t)~MASK_CH2;
    } else if (--s_laps[1] == 0) {
        TCCR1A = T1_PIN_HIGH;
    }
}

void burst_abort(uint8_t mask)
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if ((mask & MASK_CH1) && (s_running & MASK_CH1)) {
            PORTD |= (1 << PIN_DDS_RESET_CH1);
            TCCR0A = T0_PIN_FREE;
            TCCR0B = 0;
        }
        if ((mask & MASK_CH2) && (s_running & MASK_CH2)) {
            PORTD |= (1 << PIN_DDS_RESET_CH2);
            TCCR1A = T1_PIN_FREE;
            TCCR1B = 0;
        }
        s_running &= (uint8_t)~mask;
    }
}

uint8_t burst_running(void)
{
    return s_running;
}

/* How many pulses will the counter see? If the pulse line rests low, the start
 * of the first cycle already gives a pulse, so there is one more.             */
static uint32_t pulses_needed(uint8_t cyc_pin)
{
    uint32_t n = g_set.burst.cycles;
    if (!(PIND & (1 << cyc_pin))) n++;
    return n;
}

/* A timer ignores the first pulse after its counter was written, as far as
 * moving the pin is concerned (datasheet: "Compare Match Blocking by TCNT0
 * Write"). That only hurts when ONE pulse is needed. The cure: write a lower
 * number and take the last steps with the processor clock.                    */
static void timer0_set(uint8_t value)
{
    if (value < 255) { TCNT0 = value; return; }
    TCNT0 = 253;
    while (TCNT0 < 255) { TCCR0B = (1 << CS00); TCCR0B = 0; }   /* one step    */
}

static void timer1_set(uint16_t value)
{
    if (value < 65535U) { TCNT1 = value; return; }
    TCNT1 = 65533U;
    while (TCNT1 < 65535U) { TCCR1B = (1 << CS10); TCCR1B = 0; }
}

static void fire_ch1(void)
{
    uint32_t n = pulses_needed(PIN_CYC_CH1) - 1;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (!g_all_off_active) {
            TCCR0B = 0;
            s_laps[0] = n / 256;
            OCR0A  = 255;
            timer0_set(255 - (uint8_t)(n % 256));
            TIFR0  = (1 << TOV0) | (1 << OCF0A);
            TIMSK0 = (1 << TOIE0);
            s_running |= MASK_CH1;
            uint8_t next = (s_laps[0] == 0) ? T0_PIN_HIGH : T0_PIN_LOW;
            TCCR0B = T0_COUNT_PIN;
            TCCR0A = T0_PIN_LOW;
            /* The next two lines belong together. The first lets the timer pull
             * the pin low, which starts the wave. The second arms the stop. At
             * 1 MHz one cycle is only 16 processor steps, so nothing slow may
             * come between them.                                              */
            TCCR0B = T0_COUNT_PIN | (1 << FOC0A);
            TCCR0A = next;
        }
    }
}

static void fire_ch2(void)
{
    uint32_t n = pulses_needed(PIN_CYC_CH2) - 1;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (!g_all_off_active) {
            TCCR1B = 0;
            s_laps[1] = n / 65536UL;
            OCR1A  = 65535U;
            timer1_set(65535U - (uint16_t)(n % 65536UL));
            TIFR1  = (1 << TOV1) | (1 << OCF1A);
            TIMSK1 = (1 << TOIE1);
            s_running |= MASK_CH2;
            TCCR1A = T1_PIN_LOW;
            TCCR1C = (1 << FOC1A);                        /* FSEL = low        */
            if (s_laps[1] == 0) TCCR1A = T1_PIN_HIGH;     /* arm the stop      */
            TCCR1B = T1_COUNT_PIN;
            PORTD &= (uint8_t)~(1 << PIN_DDS_RESET_CH2);  /* start the wave    */
        }
    }
}

void burst_trigger(void)
{
    uint8_t mask = g_set.burst.channels;
    s_last_start = ms_now();
    if ((mask & MASK_CH1) && g_ch[CH1].state == CH_ON && !(s_running & MASK_CH1)) fire_ch1();
    if ((mask & MASK_CH2) && g_ch[CH2].state == CH_ON && !(s_running & MASK_CH2)) fire_ch2();
}

void burst_config_changed(void)
{
    if (g_set.burst.channels != 0 &&
        (g_set.hop.mode != HOP_OFF || sweep_is_running())) {
        g_set.burst.channels = 0;                /* one special mode at a time */
        g_last_error = ERR_NOT_POSSIBLE;
    }
    burst_abort(MASK_BOTH);
    s_last_start = ms_now();
    settings_changed(MASK_BOTH);
}

void burst_task(void)
{
    if (g_set.burst.channels == 0 || g_set.burst.period_ms == 0) return;
    if (s_running) return;                        /* still busy with the last  */
    if (ms_since(s_last_start) >= g_set.burst.period_ms) burst_trigger();
}

/* --- Frequency counter for the self-test ------------------------------------- */
void measure_start(void)
{
    burst_abort(MASK_BOTH);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        s_measuring = true;
        s_laps[0] = s_laps[1] = 0;
        TCCR0A = 0;
        TCCR1A = 0;
        TCNT0  = 0;
        TCNT1  = 0;
        TIFR0  = (1 << TOV0);
        TIFR1  = (1 << TOV1);
        TIMSK0 = (1 << TOIE0);
        TIMSK1 = (1 << TOIE1);
        TCCR0B = T0_COUNT_PIN;
        TCCR1B = T1_COUNT_PIN;
    }
}

uint32_t measure_count(uint8_t ch)
{
    return ch == CH1 ? s_laps[0] * 256UL + TCNT0 : s_laps[1] * 65536UL + TCNT1;
}

void measure_stop(void)
{
    /* Stop the clocks first; a last overflow is still counted before
     * s_measuring goes false.                                                 */
    TCCR0B = 0;
    TCCR1B = 0;
    __asm__ __volatile__("nop\n\tnop\n\tnop\n\tnop\n\t");
    s_measuring = false;
}
