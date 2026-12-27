/* ============================================================================
 * config.h  -  EVERY SETTING YOU ARE LIKELY TO CHANGE IS IN THIS FILE
 *
 * How to use it
 *   1. Change a number below.
 *   2. Build and flash again (docs/flashing.md shows how).
 *   3. If something stops working, put the old number back.
 *
 * Units are always written next to the number:
 *   mV = millivolt (1000 mV = 1 V)      ms = millisecond (1000 ms = 1 s)
 *   Vpp = volt peak-to-peak, from the lowest to the highest point of the wave
 *
 * "1" means yes / on.   "0" means no / off.
 * ========================================================================== */
#ifndef CONFIG_H
#define CONFIG_H

/* ############################################################################
 * PART 1 - WHAT IS SOLDERED ON YOUR BOARD
 * These must match the real parts, otherwise the amplitude will be wrong.
 * ######################################################################### */

/* R82 (channel 1) and R119 (channel 2), in ohms.
 *   510 = the value on the drawing.
 *   200 = the recommended change. It keeps much more amplitude above 2 MHz.
 *         If you fit 200, also fit C87 and C122 (22 pF, "DNI" on the drawing). */
#define HW_R82_OHMS              510

/* U13 and U24 (LT1011) pin 8.
 *   0 = pin 8 on +5 V, as on the drawing. Pulses above about 85 % then stick
 *       high, so the firmware stops at PULSE_DUTY_MAX_5V.
 *   1 = you moved pin 8 to the +14 V rail. Duty can go up to 99 %.           */
#define HW_COMPARATOR_ON_14V     0

/* ############################################################################
 * PART 2 - WHAT THE GENERATOR DOES WHEN YOU SWITCH IT ON
 * The outputs are ALWAYS off after power-up. These are only the settings that
 * are ready and waiting when you press Enable.
 * ######################################################################### */

#define DEFAULT_FREQ_HZ          1000      /* 1000 Hz = 1 kHz                 */
#define DEFAULT_VPP_MV           1000      /* 1000 mV = 1 Vpp                 */
#define DEFAULT_OFFSET_MV        0         /* no DC offset                    */
#define DEFAULT_DUTY_PERCENT     25        /* used by the PULSE shape         */
#define DEFAULT_PHASE_DEG        0
#define DEFAULT_WAVE             WAVE_SINE /* WAVE_SINE, WAVE_TRIANGLE,
                                              WAVE_SQUARE, WAVE_PULSE, WAVE_DC */
/* What you connect to the output, in ohms. 0 means "high impedance", for
 * example an oscilloscope. With 50, the voltages you set are the voltages you
 * get ACROSS a 50 ohm load.                                                  */
#define DEFAULT_LOAD_OHMS        0

/* Load a saved preset at power-up? 0 = no, 1 to 8 = that preset number.       */
#define PRESET_AT_POWER_UP       0

/* ############################################################################
 * PART 3 - LIMITS (the CH1/CH2 LIMIT light comes on when one of these acts)
 * ######################################################################### */

#define FREQ_MIN_HUNDREDTHS      28UL         /* 28 = 0.28 Hz, one DDS step */
#define FREQ_MAX_SINE_HZ         15000000UL   /* 15 MHz                       */
#define FREQ_MAX_TRIANGLE_HZ     1000000UL    /* corners get round above this */
#define FREQ_MAX_SQUARE_HZ       1000000UL    /* limited by the LT1011        */

/* Highest voltage the output stage can reach, measured from 0 V to the peak,
 * with offset and wave added together. The simulation of the drawn circuit
 * starts to clip just above these numbers.                                   */
#define PEAK_MAX_HIGH_Z_MV       9500    /* nothing or a scope connected      */
#define PEAK_MAX_LOADED_MV       8800    /* a heavy load such as 50 ohm.
                                            Counted before the output resistor,
                                            so a 50 ohm load sees half of it.  */
#define LOAD_IS_HEAVY_BELOW_OHMS 1000

#define PULSE_DUTY_MIN           10      /* in 0.1 % steps: 10  = 1 %         */
#define PULSE_DUTY_MAX           990     /*                 990 = 99 %        */
#define PULSE_DUTY_MAX_5V        850     /* used if HW_COMPARATOR_ON_14V = 0  */
#define PULSE_MIN_WIDTH_NS       250     /* the comparator cannot make a
                                            shorter pulse than about this     */

/* ############################################################################
 * PART 4 - PANEL BUTTONS
 * ######################################################################### */

#define BUTTON_LONG_PRESS_MS     1000    /* hold Preset this long to SAVE     */

/* The Waveform button steps through the shapes. How many of them?
 *   3 = sine, triangle, square      4 = sine, triangle, square, pulse        */
#define WAVE_BUTTON_SHAPES       4

/* LINK: which settings does channel 2 copy from channel 1 (and back)?         */
#define LINK_COPIES_FREQUENCY    1
#define LINK_COPIES_WAVE         1
#define LINK_COPIES_AMPLITUDE    1
#define LINK_COPIES_OFFSET       1
#define LINK_COPIES_DUTY         1
/* Phase is never copied: linked channels with 90 degrees between them is one
 * of the best uses of LINK.                                                  */

/* Turn both outputs off when a preset is recalled? 1 is the safe choice: the
 * new preset may have a much higher voltage than the old one.                */
#define PRESET_RECALL_OUTPUTS_OFF 1

/* ############################################################################
 * PART 5 - SWEEP, HOP (FSK / PSK) AND BURST: values used after power-up
 * ######################################################################### */

#define SWEEP_START_HZ           100UL
#define SWEEP_STOP_HZ            10000UL
#define SWEEP_TIME_MS            5000UL
#define SWEEP_STEP_MS            5       /* time between two frequency steps  */

#define HOP_RATE_HZ              10
#define HOP_FREQ_B_HZ            2000UL
#define HOP_PHASE_B_DEG          180

#define BURST_CYCLES             10
#define BURST_PERIOD_MS          100     /* 0 = only when you trigger it      */
#define BURST_MAX_FREQ_HZ        1000000UL
/* Square bursts use at most this duty, so the line rests LOW between bursts. */
#define BURST_SQUARE_DUTY_MAX    450     /* 450 = 45.0 %                      */

/* ############################################################################
 * PART 6 - TIMING
 * ######################################################################### */

#define WAVE_RELAY_SETTLE_MS     10      /* RL1 / RL2: sine <-> square path   */
#define OUTPUT_RELAY_SETTLE_MS   5       /* RL3 / RL4: output on / off        */
#define OUTPUT_OFF_SETTLE_MS     25      /* time for the offset to reach 0 V
                                            before the output relay opens     */

/* C99 and C134 (1800 uF) charge slowly after the 5 V supply comes up. Until
 * they are full, the output has a large DC error, so the outputs wait.        */
#define WARM_UP_MS               12000UL

/* After standby the +/-14 V rails need about 2 s to reach their full value.   */
#define WAKE_SETTLE_MS           2000

/* How long to wait for "rail OK" when you switch an output on.                */
#define RAIL_WAIT_MS             1000

/* ############################################################################
 * PART 7 - COMMUNICATION
 * ######################################################################### */

#define PICO_I2C_ADDRESS         0x42    /* our address, as the Pico sees it  */

/* Speed of the panel bus (displays and lights). The board has 10k pull-ups,
 * which are too weak for 400 kHz. Fit 2.2k before you raise this.            */
#define PANEL_I2C_HZ             100000UL

/* USB serial console, for testing without a Pico. Set your terminal the same. */
#define CONSOLE_BAUD             38400UL

/* ############################################################################
 * PART 8 - START VALUES FOR CALIBRATION
 * A board that was calibrated uses the numbers saved in its EEPROM instead.
 * See docs/calibration.md.
 * ######################################################################### */

#define CAL_GAIN_SINE            1000    /* 1000 = 100.0 %                    */
#define CAL_GAIN_SQUARE          1000
#define CAL_OFFSET_TRIM_MV       0
#define CAL_DUTY_TRIM            0       /* 0.1 % steps                       */
#define CAL_DUTY_SPAN            1000    /* 1000 = 100.0 %                    */
#define CAL_SYMMETRY_CODE        143     /* 0..256, centres the square wave   */
#define CAL_CLOCK_TRIM_PPB       0L      /* 1000 ppb = 1 ppm                  */

/* ############################################################################
 * PART 9 - NUMBERS THAT FOLLOW FROM THE SCHEMATIC
 * Only change these if you change that part of the circuit.
 * docs/circuit_analysis.md explains where each one comes from.
 * ######################################################################### */

#define HW_DDS_CLOCK_HZ          75000000UL   /* Y1                           */

#define HW_DDS_SWING_MV          2776.0f /* Vpp at U18 for sine and triangle  */
#define HW_SQUARE_SWING_MV       3160.0f /* Vpp of the square after R85       */

/* Level control: U14 (20k pot), R82, R92 and U16 */
#define HW_LEVEL_POT_OHMS        20000.0f
#define HW_LEVEL_WIPER_OHMS      19.0f
#define HW_LEVEL_FEEDBACK_OHMS   820.0f  /* R92                               */
#define HW_LEVEL_POT_PF          90.0f   /* capacitance of the pot's A pin    */
#if HW_R82_OHMS < 463
#define HW_LEVEL_CODE_MAX        1000    /* keeps the wiper below 3 mA        */
#else
#define HW_LEVEL_CODE_MAX        1023
#endif

/* Output stage: U17 with R93 (220) and R83 (1.8k) */
#define HW_OUTPUT_GAIN           8.1818f /* 1800 / 220                        */
#define HW_OUTPUT_OHMS           49.0f   /* R95 (10) + the 39 ohm at the BNC  */

/* Offset control: volts at the output = code * MV_PER_CODE - AT_CODE_0 */
#define HW_OFFSET_MV_PER_CODE    44.8769f    /* 5000 / 1023 * 9.1818          */
#define HW_OFFSET_MV_AT_CODE_0   20454.5f    /* 2500 * 8.1818                 */

/* Duty control: pot code = CODE_AT_0 + duty(0..1) * CODES_FOR_100            */
#define HW_PWM_CODE_AT_0         34.4f
#define HW_PWM_CODES_FOR_100     954.3f

/* What is left of the amplitude at high frequency after the effect of R82 and
 * the Level pot is taken out (the firmware calculates that part itself).
 * { frequency in kHz, 1000 = no change }   From the circuit simulation.       */
#if HW_R82_OHMS >= 463
#define HW_RESPONSE_TABLE  { 0,1000}, { 5000,1008}, { 7000,1010}, \
                           {10000,1000}, {12000, 970}, {15000, 850}
#else
#define HW_RESPONSE_TABLE  { 0,1000}, { 3000,1021}, { 5000,1055}, { 7000,1102}, \
                           {10000,1181}, {12000,1215}, {15000,1161}
#endif

/* Phase corrections, so "0 degrees" means "starts to rise at 0 V" for every
 * shape. The sine is turned upside down once by the amplifiers, so it needs
 * 180 degrees. Check with a scope: sine on one channel, square on the other.  */
#define HW_PHASE_FIX_SINE_DEG     180
#define HW_PHASE_FIX_TRIANGLE_DEG 270

#endif
