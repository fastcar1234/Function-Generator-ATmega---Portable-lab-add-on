/* ============================================================================
 * settings.h  -  the list of everything the generator can be told to do
 *
 * All settings live in one variable, g_set. The buttons, the Pico and the USB
 * console all change the same g_set, so they can never disagree.
 *
 * The order of the items below is ALSO the order of the I2C registers. If you
 * add or move an item, change docs/i2c_registers.md, funcgen.py and
 * REGISTER_MAP_VERSION in version.h too.
 * ========================================================================== */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>
#include <stdbool.h>

#define PACKED __attribute__((packed))   /* "no empty bytes between items"     */

/* The shapes. The numbers are what the Pico sends.                            */
#define WAVE_SINE      0
#define WAVE_TRIANGLE  1
#define WAVE_SQUARE    2     /* always 50 % duty                               */
#define WAVE_PULSE     3     /* square with adjustable duty                    */
#define WAVE_DC        4     /* no wave, only the offset voltage               */
#define WAVE_COUNT     5

/* What one channel should do (16 bytes) */
typedef struct PACKED {
    uint32_t freq_chz;       /* frequency in 0.01 Hz: 100000 = 1000.00 Hz      */
    uint16_t vpp_mv;         /* amplitude in mV peak-to-peak                   */
    int16_t  offset_mv;      /* DC offset in mV, may be negative               */
    uint16_t duty;           /* pulse duty in 0.1 %: 250 = 25.0 %              */
    uint16_t phase;          /* phase in 0.1 degree: 900 = 90.0 degrees        */
    uint8_t  wave;           /* one of WAVE_... above                          */
    uint8_t  spare;
    uint16_t load_ohms;      /* 0 = high impedance, otherwise e.g. 50          */
} channel_settings_t;

/* Sweep: the frequency moves from start to stop by itself (16 bytes) */
#define SWEEP_UP       0     /* start -> stop, then jump back                  */
#define SWEEP_DOWN     1     /* stop -> start, then jump back                  */
#define SWEEP_UP_DOWN  2     /* up and then down again                         */
typedef struct PACKED {
    uint32_t start_chz;      /* 0.01 Hz                                        */
    uint32_t stop_chz;       /* 0.01 Hz                                        */
    uint32_t time_ms;        /* time for one run from start to stop            */
    uint8_t  channels;       /* 1 = Ch1, 2 = Ch2, 3 = both                     */
    uint8_t  logarithmic;    /* 0 = same Hz per second, 1 = same octaves/s     */
    uint8_t  shape;          /* SWEEP_...                                      */
    uint8_t  repeat;         /* 1 = again and again, 0 = once                  */
} sweep_settings_t;

/* Hop: jump between two frequencies (FSK) or two phases (PSK) (32 bytes) */
#define HOP_OFF        0
#define HOP_FSK        1
#define HOP_PSK        2
typedef struct PACKED {
    uint8_t  mode;           /* HOP_...                                        */
    uint8_t  channels;       /* 1 = Ch1, 2 = Ch2, 3 = both                     */
    uint16_t spare;
    uint32_t rate_chz;       /* complete A-B-A rounds per second, in 0.01 Hz   */
    uint32_t freq_b_chz[2];  /* second frequency, per channel, 0.01 Hz         */
    uint16_t phase_b[2];     /* second phase, per channel, 0.1 degree          */
    uint8_t  spare2[12];
} hop_settings_t;

/* Burst: exactly N cycles, then silence (16 bytes) */
typedef struct PACKED {
    uint8_t  channels;       /* 0 = burst off, 1 = Ch1, 2 = Ch2, 3 = both      */
    uint8_t  spare;
    uint16_t cycles;         /* 1 to 65535                                     */
    uint32_t period_ms;      /* start again every ... ms. 0 = only on trigger  */
    uint8_t  spare2[8];
} burst_settings_t;

/* Corrections for one channel (16 bytes) */
typedef struct PACKED {
    uint16_t gain_sine;      /* 1000 = 100.0 %. Sine and triangle.             */
    uint16_t gain_square;    /* 1000 = 100.0 %. Square and pulse.              */
    int16_t  offset_trim_mv; /* added to the offset you ask for                */
    int16_t  duty_trim;      /* added to the duty, 0.1 % steps                 */
    uint16_t duty_span;      /* 1000 = 100.0 %, stretches the duty scale       */
    uint16_t symmetry;       /* 0..256, moves the square up or down            */
    uint8_t  spare[4];
} channel_cal_t;

/* Corrections for the whole board (16 bytes) */
typedef struct PACKED {
    int32_t  clock_trim_ppb; /* DDS clock error, parts per billion             */
    uint8_t  spare[12];
} system_cal_t;

/* Direct control of the digital potentiometers, for testing (8 bytes) */
typedef struct PACKED {
    uint16_t level;          /* 0..1023                                        */
    uint16_t offset;         /* 0..1023                                        */
    uint16_t pwm;            /* 0..1023                                        */
    uint16_t symmetry;       /* 0..256                                         */
} raw_codes_t;

/* Everything together. Register 0x30 is the first byte of this.               */
typedef struct PACKED {
    channel_settings_t ch[2];    /* registers 0x30 and 0x40                    */
    sweep_settings_t   sweep;    /* 0x50                                       */
    hop_settings_t     hop;      /* 0x60                                       */
    burst_settings_t   burst;    /* 0x80                                       */
    channel_cal_t      cal[2];   /* 0x90 and 0xA0                              */
    system_cal_t       sys;      /* 0xB0                                       */
    raw_codes_t        raw[2];   /* 0xC0 and 0xC8                              */
} settings_t;

extern settings_t g_set;

/* On / off options (one bit each) */
#define OPT_LINK       0x01  /* both channels follow each other                */
#define OPT_SYNC       0x02  /* keep the phase between the channels fixed      */
#define OPT_LOCK       0x04  /* panel buttons are ignored (All Off still works)*/
#define OPT_TTL_ON     0x08  /* TTL output on                                  */
#define OPT_TTL_CH2    0x10  /* TTL output follows channel 2 instead of 1      */
#define OPT_ALL        0x1F
extern uint8_t g_options;

/* Goes up by one each time anything changes. The Pico watches it to know when
 * it has to read the settings again (for example after a button press).       */
extern uint8_t g_change_count;

/* Numbers the Pico can read to find out why something was not done.           */
#define ERR_NONE            0
#define ERR_UNKNOWN_COMMAND 1
#define ERR_VALUE_LIMITED   2   /* a value was out of range and was changed    */
#define ERR_STANDBY         3   /* wake the board up first                     */
#define ERR_RAIL            4   /* +/-14 V missing                             */
#define ERR_PRESET_EMPTY    5
#define ERR_BAD_ARGUMENT    6
#define ERR_NOT_POSSIBLE    7   /* two features need the same hardware         */
#define ERR_BUSY            8
extern uint8_t g_last_error;

void settings_load_defaults(void);     /* the values from config.h             */
void settings_load_default_cal(void);
bool settings_check(void);             /* repair impossible values, true if any*/

#endif
