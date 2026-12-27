/* Checks the maths in calc.c on a normal PC. Built and started by run_all.sh  */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "calc.c"            /* the real file from firmware/FunctionGenerator  */
#include "textnum.h"

static int failed, checks;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { failed++; printf("FAILED line %d: ", __LINE__); \
                            printf(__VA_ARGS__); printf("\n"); } } while (0)

static const channel_cal_t cal = { 1000, 1000, 0, 0, 1000, 143, {0} };
static channel_settings_t base(void)
{
    channel_settings_t s = { 100000, 1000, 0, 250, 0, WAVE_SINE, 0, 0 };
    return s;
}

static void test_frequency(void)
{
    calc_set_clock_trim(0);
    for (double f = 1; f <= 15e6; f *= 1.0371) {
        uint32_t chz = (uint32_t)(f * 100 + 0.5);
        double exact = chz / 100.0 * 268435456.0 / 75e6;
        CHECK(fabs(calc_freq_word(chz) - exact) <= 0.52, "%f Hz gives word %u, not %.2f", f, calc_freq_word(chz), exact);
    }
    calc_set_clock_trim(20000);                      /* the clock is 20 ppm fast */
    double exact = 1e7 * 268435456.0 / (75e6 * 1.00002);
    CHECK(fabs(calc_freq_word(1000000000) - exact) < 1.5, "clock trim");
    calc_set_clock_trim(0);
}

/* Compare with the slow but certain way: try every code */
static void test_level(void)
{
    static const int band[4] = { 50, 200, 1000, 5000 };
    double worst[4] = { 0 };
    static const double freqs[] = { 10, 1e3, 49e3, 60e3, 3e5, 1e6, 2.2e6, 5e6, 8e6, 1e7, 1.3e7, 1.5e7 };
    for (unsigned k = 0; k < sizeof freqs / sizeof freqs[0]; k++)
        for (int mv = 5; mv <= 19000; mv += 1 + mv / 23) {
            channel_settings_t s = base(); calc_result_t r;
            s.vpp_mv = mv; s.freq_chz = (uint32_t)(freqs[k] * 100);
            calc_channel(&s, &cal, false, &r);
            float full = HW_DDS_SWING_MV * HW_OUTPUT_GAIN * response(freqs[k] / 1000), best = 1e9; int code = 0;
            for (int c = 0; c <= HW_LEVEL_CODE_MAX; c++) {
                float loss = freqs[k] > LEVEL_IS_FLAT_BELOW_HZ ? sqrtf(level_loss_squared(c, freqs[k])) : 1;
                float v = calc_level_gain(c) / loss * full;
                if (fabsf(v - mv) < best) { best = fabsf(v - mv); code = c; }
            }
            CHECK(abs(r.level_code - code) <= 1, "%g Hz %d mV: code %d, best is %d", freqs[k], mv, r.level_code, code);
            double e = fabs((double)r.actual_vpp_mv - mv) / (double)mv;
            if (freqs[k] < 1e6) for (int b = 0; b < 4; b++) if (mv > band[b] && e > worst[b]) worst[b] = e;
        }
    for (int b = 0; b < 4; b++)
        printf("  size of the amplitude steps: above %d mVpp the nearest step is at most %.1f %% away\n", band[b], worst[b] * 100);
}

static void test_limits(void)
{
    channel_settings_t s = base(); calc_result_t r;
    s.vpp_mv = 15000; s.offset_mv = 5000; calc_channel(&s, &cal, false, &r);
    CHECK(r.limited && fabs((double)r.actual_vpp_mv - 9000) < 120, "wave + offset must fit: %d", r.actual_vpp_mv);
    s = base(); s.vpp_mv = 5000; s.load_ohms = 50; calc_channel(&s, &cal, false, &r);
    CHECK(!r.limited && abs(r.actual_vpp_mv - 5000) < 50, "50 ohm: %d", r.actual_vpp_mv);
    s.vpp_mv = 10000; calc_channel(&s, &cal, false, &r);
    CHECK(r.limited && r.actual_vpp_mv > 8500 && r.actual_vpp_mv < 9000, "50 ohm limit: %d", r.actual_vpp_mv);
    s = base(); s.wave = WAVE_DC; s.offset_mv = -3000; calc_channel(&s, &cal, false, &r);
    CHECK(r.level_code == 0 && abs(r.actual_offset_mv + 3000) < 2, "DC");
    CHECK(calc_offset_zero(&cal) == 456, "zero offset code %d", calc_offset_zero(&cal));
    s = base(); s.wave = WAVE_PULSE; s.duty = 990; calc_channel(&s, &cal, false, &r);
    CHECK(r.duty == (HW_COMPARATOR_ON_14V ? 990 : PULSE_DUTY_MAX_5V) && r.limited == !HW_COMPARATOR_ON_14V, "duty limit %d", r.duty);
    s.duty = 10; s.freq_chz = 100000000; calc_channel(&s, &cal, false, &r);
    CHECK(r.duty == 250 && r.limited, "shortest pulse at 1 MHz: %d", r.duty);
    s.wave = WAVE_SQUARE; calc_channel(&s, &cal, false, &r);
    CHECK(r.duty == 500, "a square is always 50 %%");
    CHECK(abs(r.pwm_code - 512) <= 1, "duty code %d", r.pwm_code);
}

static void test_text(void)
{
    char b[40]; const char *t; int32_t v;
    static const struct { const char *in; int dec; int32_t out; } good[] = {
        {"2.5k", 2, 250000}, {"1", 2, 100}, {"-1.5", 3, -1500}, {"15M", 2, 1500000000}, {"0.01", 2, 1}, {"1.234567k", 2, 123456} };
    for (unsigned i = 0; i < sizeof good / sizeof good[0]; i++) {
        t = good[i].in; v = -1;
        CHECK(read_decimal(&t, good[i].dec, &v) && v / 2 == good[i].out / 2, "%s became %d", good[i].in, (int)v);
    }
    static const struct { uint32_t in; const char *out; } f[] = {
        {100000, "1.000000kHz"}, {1500000000, "15.00000MHz"}, {100, "1.00Hz"}, {123456789, "1.234567MHz"} };
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
        memset(b, 0, sizeof b); put_frequency(b, f[i].in); printf("  %u -> '%s'\n", f[i].in, b);
    }
    *put_decimal(b, -5, 2) = 0; CHECK(!strcmp(b, "-0.05"), "'%s'", b);
}

int main(void)
{
    test_frequency(); test_level(); test_limits(); test_text();
    printf("calc: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
