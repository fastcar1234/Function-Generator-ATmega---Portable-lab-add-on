/* ============================================================================
 *  PORTABLE LAB - TWO-CHANNEL FUNCTION GENERATOR
 *  Firmware for the ATmega328PB on the main board (U32), 16 MHz
 *
 *  Based on "DDS.c" and "TaskManager.c" by Sylvain Bissonnette (2004-2008).
 *  The idea of small jobs that run at fixed times, the way the DDS chip is
 *  programmed and the triangle-into-comparator trick for square waves come
 *  from there. The rest is new, because this board has different hardware.
 *
 *  WHERE TO LOOK
 *    config.h     all settings, start here
 *    buttons.c    what each button does
 *    display.c    what the displays show
 *    leds.c       what the lights mean
 *    channel.c    switching the outputs on and off safely
 *    calc.c       the maths
 *    pico_link.c  the I2C link to the Raspberry Pi Pico
 *
 *  HOW THE PROGRAM WORKS
 *    main() prepares everything and then runs forever round the job list below.
 *    Every job is short and never waits. That is why the generator can sweep,
 *    read buttons, draw on displays and talk to the Pico "at the same time".
 *
 *  TO ADD YOUR OWN JOB
 *    1. Write a function  void my_job(void)  that does a little and returns.
 *    2. Add a line to the job list, with the time between two runs.
 * ========================================================================== */
#include <avr/interrupt.h>
#include <avr/io.h>
#include <avr/wdt.h>
#include "config.h"
#include "board.h"
#include "burst.h"
#include "buttons.h"
#include "channel.h"
#include "clock_tick.h"
#include "console.h"
#include "display.h"
#include "expander_spi.h"
#include "hop.h"
#include "leds.h"
#include "panel_bus.h"
#include "pico_link.h"
#include "spi_bus.h"
#include "storage.h"
#include "sweep.h"

#if F_CPU != 16000000UL
#error "The board has a 16 MHz crystal. Set F_CPU to 16000000 (Arduino: Clock = External 16 MHz)."
#endif
#ifndef __AVR_ATmega328PB__
#error "Wrong chip selected. This board has an ATmega328PB (with the B)."
#endif

/* --- The job list -------------------------------------------------------------- */
typedef struct {
    void   (*job)(void);
    uint8_t  every_ms;          /* time between two runs, 0 = always           */
    uint32_t last;
} job_t;

static job_t s_jobs[] = {
    { pico_link_task,  0,             0 },
    { channels_task,   1,             0 },
    { burst_task,      1,             0 },
    { storage_task,    1,             0 },
    { sweep_task,      SWEEP_STEP_MS, 0 },
    { console_task,    5,             0 },
    { buttons_task,    10,            0 },
    { display_task,    10,            0 },
    { board_task,      20,            0 },
    { leds_task,       50,            0 },
};

static void setup_hardware(void)
{
    /* The order matters: first make sure that nothing can come out, then start
     * the rest.                                                               */
    dds_init_pins();                    /* waves stopped                       */
    channels_init();                    /* output relays open                  */
    spi_init();
    clock_tick_init();
    board_init();
    panel_bus_init();
    sei();                              /* interrupts on                       */

    u34_init();
    u37_init();
    buttons_init();
    console_init();

    storage_init();                     /* calibration from the EEPROM         */
    settings_load_defaults();
    calc_set_clock_trim(g_set.sys.clock_trim_ppb);
    settings_changed(MASK_BOTH);        /* send everything to the chips        */
#if PRESET_AT_POWER_UP
    storage_recall_preset(PRESET_AT_POWER_UP);
#endif
    g_last_error = ERR_NONE;

    pico_link_init();                   /* from now on the Pico can find us    */
}

int main(void)
{
    board_early_init();
    wdt_enable(WDTO_1S);                /* restart the chip if it ever hangs   */
    setup_hardware();

    for (;;) {
        wdt_reset();                    /* "I am still alive"                  */
        for (uint8_t i = 0; i < sizeof s_jobs / sizeof s_jobs[0]; i++) {
            uint32_t now = ms_now();
            if (now - s_jobs[i].last < s_jobs[i].every_ms) continue;
            s_jobs[i].last = now;
            s_jobs[i].job();
        }
    }
}
