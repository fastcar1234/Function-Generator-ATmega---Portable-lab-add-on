/* ============================================================================
 * calc.c  -  the maths
 *
 * The signal path, from left to right:
 *
 *   DDS -> filter -> U18 -> [Level pot, U16] -> [U17 + transistors] -> BNC
 *                     |            ^                   ^
 *                     +-> comparator (square)          +-- Offset pot
 *                              ^
 *                              +-- Duty (PWM) pot
 * ========================================================================== */
#include <math.h>
#include "config.h"
#include "calc.h"

/* ---------------------------------------------------------------------------
 * FREQUENCY
 *
 * The AD9834 adds the "frequency word" to a 28-bit counter at every tick of
 * the 75 MHz clock, so:   word = frequency * 2^28 / clock
 *
 * One step is 0.28 Hz. A division of such big numbers is slow, so it is done
 * once here and the result is used as a multiplication later on.
 * ------------------------------------------------------------------------- */
static uint32_t s_freq_factor;               /* = 2^64 / (clock in 0.01 Hz)   */

void calc_set_clock_trim(int32_t trim_ppb)
{
    int64_t clock_chz = (int64_t)HW_DDS_CLOCK_HZ * 100;
    clock_chz += clock_chz / 1000000 * trim_ppb / 1000;
    s_freq_factor = (uint32_t)(0xFFFFFFFFFFFFFFFFULL / (uint64_t)clock_chz);
}

uint32_t calc_freq_word(uint32_t freq_chz)
{
    uint64_t big = (uint64_t)freq_chz * s_freq_factor;
    return (uint32_t)((big + (1ULL << 35)) >> 36);     /* + half = round       */
}

/* ---------------------------------------------------------------------------
 * PHASE
 *
 * 0 degrees must mean the same thing for every shape: the output starts to
 * rise at that moment. Each shape needs its own correction for that.
 * ------------------------------------------------------------------------- */
uint16_t calc_phase_word(const channel_settings_t *s, uint16_t phase, uint16_t duty)
{
    uint32_t tenths = phase;                 /* 3600 = one full circle         */

    switch (s->wave) {
    case WAVE_SINE:
    case WAVE_DC:
        tenths += HW_PHASE_FIX_SINE_DEG * 10UL;
        break;
    case WAVE_TRIANGLE:
        tenths += HW_PHASE_FIX_TRIANGLE_DEG * 10UL;
        break;
    default:
        /* The pulse sits in the middle of the DDS triangle, so its rising edge
         * moves when the duty changes: 90 degrees at 50 %, 135 at 25 %.       */
        tenths += (uint32_t)(1000 - duty) * 18 / 10 +
                  (HW_PHASE_FIX_TRIANGLE_DEG - 270) * 10UL;
        break;
    }
    tenths %= 3600;
    return (uint16_t)((tenths * 4096 + 1800) / 3600) & 0x0FFF;
}

/* ---------------------------------------------------------------------------
 * AMPLITUDE
 *
 * The Level pot sits partly in front of U16 and partly in its feedback:
 *
 *   signal --[R82]--[pot, upper part]--+--[pot, lower part]--- U16 output
 *                                      |
 *                                 wiper, 19 ohm
 *                                      |
 *                                 U16 "-" input --[R92]--- U16 output
 *
 * Turning the pot up makes the first part smaller and the second one bigger,
 * so the gain rises slowly at first and very fast near the end.
 * ------------------------------------------------------------------------- */
#define POT        HW_LEVEL_POT_OHMS
#define WIPER      HW_LEVEL_WIPER_OHMS
#define FEEDBACK   HW_LEVEL_FEEDBACK_OHMS

float calc_level_gain(uint16_t code)
{
    if (code == 0) return 0.0f;
    float lower = POT * code / 1023.0f;                 /* wiper to output     */
    float input = (float)HW_R82_OHMS + (POT - lower);   /* signal to wiper     */
    return 1.0f / ((input + WIPER) / FEEDBACK +
                   input / lower * (1.0f + WIPER / FEEDBACK));
}

/* The same formula the other way round: which code gives this gain? (Rounded
 * down.) With L = lower part of the pot and T = R82 + the whole pot it becomes
 *   L*L/FEEDBACK + b*L - T*k = 0
 * and that has the well-known solution with a square root.                    */
static uint16_t calc_level_code(float gain)
{
    if (gain <= 0.0f) return 0;
    const float T = (float)HW_R82_OHMS + POT;
    const float k = 1.0f + WIPER / FEEDBACK;
    float b     = 1.0f / gain - (T + WIPER) / FEEDBACK + k;
    float lower = (sqrtf(b * b + 4.0f * T * k / FEEDBACK) - b) * (FEEDBACK / 2.0f);
    float code  = lower * (1023.0f / POT);
    return code > HW_LEVEL_CODE_MAX ? HW_LEVEL_CODE_MAX : (uint16_t)code;
}

/* The pot's own capacitance (about 90 pF) steals some of the high frequencies.
 * How much depends on the code. This returns (loss)^2: 1 = none, 4 = half the
 * amplitude is left. Working with squares avoids a slow square root.          */
static float level_loss_squared(uint16_t code, float freq_hz)
{
    float upper  = POT * (1023 - code) / 1023.0f;
    float source = HW_R82_OHMS * upper / (HW_R82_OHMS + upper);
    float x = freq_hz * source * (6.2832f * HW_LEVEL_POT_PF * 1e-12f);
    return 1.0f + x * x;
}

/* Look up a value in HW_RESPONSE_TABLE, with a straight line in between       */
static float response(float freq_khz)
{
    static const uint16_t table[][2] = { HW_RESPONSE_TABLE };
    const uint8_t last = sizeof(table) / sizeof(table[0]) - 1;

    for (uint8_t i = 0; i < last; i++) {
        if (freq_khz <= table[i + 1][0]) {
            float f0 = table[i][0], f1 = table[i + 1][0];
            float g0 = table[i][1], g1 = table[i + 1][1];
            return (g0 + (g1 - g0) * (freq_khz - f0) / (f1 - f0)) / 1000.0f;
        }
    }
    return table[last][1] / 1000.0f;
}

static bool is_square(uint8_t wave)
{
    return wave == WAVE_SQUARE || wave == WAVE_PULSE;
}

/* A 50 ohm load makes a voltage divider with the generator's own 49 ohm, so
 * the generator has to make about twice the voltage. This is that factor.     */
static float load_factor(const channel_settings_t *s)
{
    if (s->load_ohms == 0) return 1.0f;
    return (s->load_ohms + HW_OUTPUT_OHMS) / s->load_ohms;
}

static float peak_limit(const channel_settings_t *s)
{
    if (s->load_ohms != 0 && s->load_ohms < LOAD_IS_HEAVY_BELOW_OHMS)
        return PEAK_MAX_LOADED_MV;
    return PEAK_MAX_HIGH_Z_MV;
}

static float limited_offset(const channel_settings_t *s, float factor, bool *limited)
{
    float offset = s->offset_mv * factor;
    float peak   = peak_limit(s);
    if (offset >  peak) { offset =  peak; *limited = true; }
    if (offset < -peak) { offset = -peak; *limited = true; }
    return offset;
}

void calc_level(const channel_settings_t *s, const channel_cal_t *cal,
                uint32_t freq_chz, calc_result_t *r)
{
    float factor  = load_factor(s);
    bool  limited = false;

    if (s->wave == WAVE_DC) {                /* no wave at all                 */
        r->level_code = 0;
        r->actual_vpp_mv = 0;
        return;
    }

    /* 1. The wave must fit between the offset and the highest voltage.        */
    float offset = limited_offset(s, factor, &limited);
    float room   = 2.0f * (peak_limit(s) - fabsf(offset));
    float want   = s->vpp_mv * factor;
    if (want > room) { want = room; limited = true; }

    /* 2. Which gain does the Level stage need for that?                       */
    bool  square = is_square(s->wave);
    float freq   = freq_chz / 100.0f;
    float full;                              /* output Vpp if Level gain was 1 */
    if (square) full = HW_SQUARE_SWING_MV * cal->gain_square / 1000.0f;
    else        full = HW_DDS_SWING_MV    * cal->gain_sine   / 1000.0f
                       * response(freq / 1000.0f);
    full *= HW_OUTPUT_GAIN;
    float gain = want / full;

    /* 3. Find the code. At high frequency the pot steals some amplitude, and
     *    how much depends on the code we are looking for. So: find a code, see
     *    how much it steals, ask for that much more, and look again until the
     *    code stays the same (usually after 2 to 4 rounds). A square is not boosted,
     *    only its edges have high frequencies in them.                        */
    bool     boost = !square && freq > LEVEL_IS_FLAT_BELOW_HZ;
    uint16_t code  = calc_level_code(gain);
    if (boost) {
        for (uint8_t round = 0; round < 30; round++) {
            uint16_t next = calc_level_code(gain * sqrtf(level_loss_squared(code, freq)));
            if (next + 1 >= code && next <= code + 1) {        /* found        */
                if (next < code) code = next;
                break;
            }
            /* Above 10 MHz the answer can jump up and down around the right
             * value. Going only half way each time stops that.                */
            code = (round < 3) ? next : (code + next) / 2;
        }
    }

    /* 4. The next code up may be closer. */
    float g0 = calc_level_gain(code), loss0 = 1.0f;
    if (boost) loss0 = sqrtf(level_loss_squared(code, freq));
    if (code < HW_LEVEL_CODE_MAX) {
        float g1 = calc_level_gain(code + 1), loss1 = 1.0f;
        if (boost) loss1 = sqrtf(level_loss_squared(code + 1, freq));
        if (g1 / loss1 - gain < gain - g0 / loss0) {
            code++; g0 = g1; loss0 = loss1;
        }
    }

    /* 5. Did we get there? At high frequency the gain can run out.            */
    float actual = g0 / loss0 * full;
    if (actual < want * 0.985f && want - actual > 30.0f) limited = true;

    r->level_code    = code;
    r->actual_vpp_mv = (uint16_t)(actual / factor + 0.5f);
    r->limited       = limited;
}

/* ---------------------------------------------------------------------------
 * EVERYTHING FOR ONE CHANNEL
 * ------------------------------------------------------------------------- */
static uint16_t to_code(float value, uint16_t highest)
{
    if (value < 0.0f)    return 0;
    if (value > highest) return highest;
    return (uint16_t)(value + 0.5f);
}

static uint16_t offset_to_code(float mv, const channel_cal_t *cal)
{
    return to_code((mv + cal->offset_trim_mv + HW_OFFSET_MV_AT_CODE_0)
                   / HW_OFFSET_MV_PER_CODE, 1023);
}

uint16_t calc_offset_zero(const channel_cal_t *cal)
{
    return offset_to_code(0.0f, cal);
}

void calc_channel(const channel_settings_t *s, const channel_cal_t *cal,
                  bool burst, calc_result_t *r)
{
    bool  limited = false;
    float factor  = load_factor(s);

    r->limited       = false;
    r->freq_word     = calc_freq_word(s->freq_chz);
    r->square_path   = is_square(s->wave);
    r->triangle_mode = r->square_path || s->wave == WAVE_TRIANGLE;

    /* --- duty --- */
    uint16_t duty = (s->wave == WAVE_PULSE) ? s->duty : 500;
    if (r->square_path) {
#if HW_COMPARATOR_ON_14V
        uint16_t highest = PULSE_DUTY_MAX;
#else
        uint16_t highest = PULSE_DUTY_MAX_5V;
#endif
        /* Shortest possible pulse, as a part of one period (0.1 % steps):
         * width[ns] * frequency[0.01 Hz] / 10^8                               */
        uint32_t shortest = (uint32_t)PULSE_MIN_WIDTH_NS *
                            (s->freq_chz / 1000) / 100000UL;
        uint16_t lowest = PULSE_DUTY_MIN;
        if (shortest > 500) shortest = 500;
        if (lowest  < shortest)        lowest  = shortest;
        if (highest > 1000 - shortest) highest = 1000 - shortest;
        if (duty < lowest)  { duty = lowest;  limited = true; }
        if (duty > highest) { duty = highest; limited = true; }
        /* A square burst has to rest LOW, which needs a duty below 50 %.      */
        if (burst && duty > BURST_SQUARE_DUTY_MAX) duty = BURST_SQUARE_DUTY_MAX;
    }
    r->duty = duty;
    float d = ((float)duty + cal->duty_trim - 500.0f) *
              (cal->duty_span / 1000.0f) / 1000.0f + 0.5f;
    r->pwm_code      = to_code(HW_PWM_CODE_AT_0 + d * HW_PWM_CODES_FOR_100, 1023);
    r->symmetry_code = cal->symmetry;

    /* --- phase --- */
    if (burst) {
        /* A burst always starts at the point where the cycle counter starts   */
        channel_settings_t tmp = *s;
        if (tmp.wave != WAVE_SINE) tmp.wave = WAVE_TRIANGLE;
        r->phase_word = calc_phase_word(&tmp, 0, 500);
    } else {
        r->phase_word = calc_phase_word(s, s->phase, duty);
    }

    /* --- amplitude --- */
    calc_level(s, cal, s->freq_chz, r);

    /* --- offset --- */
    float offset = limited_offset(s, factor, &limited);
    r->offset_code = offset_to_code(offset, cal);
    r->actual_offset_mv = (int16_t)(offset / factor + (offset < 0 ? -0.5f : 0.5f));

    if (limited) r->limited = true;
}
