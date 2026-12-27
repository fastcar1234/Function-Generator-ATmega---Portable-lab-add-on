/* ============================================================================
 * fgsim.c  -  a simulated function generator board
 *
 * It runs the REAL firmware file (FunctionGenerator.elf), instruction by
 * instruction, on a simulated ATmega (simavr). Around it are small models of
 * every chip that the ATmega talks to: both AD9834, all digital pots, U34, U37,
 * the display multiplexer, both displays and the cycle counters.
 *
 * simavr does not know the ATmega328PB, only the older ATmega328P. The parts
 * that are different or missing are modelled here: port E, TWI0 as a slave,
 * TWI1 as a master, Timer 3, and Timer 0/1 counting pulses from a pin.
 *
 * tests/sim/board.py starts this program and talks to it with text lines. You
 * do not need to use it directly.
 *
 * Build:  see tests/run_all.sh
 * ========================================================================== */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <simavr/sim_avr.h>
#include <simavr/sim_elf.h>
#include <simavr/sim_irq.h>
#include <simavr/sim_cycle_timers.h>
#include <simavr/sim_interrupts.h>
#include <simavr/avr_ioport.h>
#include <simavr/avr_uart.h>
#include <simavr/avr_eeprom.h>

#define F_CPU     16000000ULL
#define TURN      (1ULL << 28)                 /* one wave cycle in the DDS    */

static avr_t *avr;

/* Register addresses of the ATmega328PB (data space) */
enum { A_PINB=0x23, A_PORTB=0x25, A_PORTC=0x28, A_DDRD=0x2A, A_PORTD=0x2B,
       A_PINE=0x2C, A_DDRE=0x2D, A_PORTE=0x2E,
       A_TIFR0=0x35, A_TIFR1=0x36, A_TIFR3=0x38,
       A_TCCR0A=0x44, A_TCCR0B=0x45, A_TCNT0=0x46, A_OCR0A=0x47,
       A_SPCR0=0x4C, A_SPSR0=0x4D, A_SPDR0=0x4E, A_MCUSR=0x54,
       A_TIMSK0=0x6E, A_TIMSK1=0x6F, A_TIMSK3=0x71,
       A_TCCR1A=0x80, A_TCCR1B=0x81, A_TCCR1C=0x82, A_TCNT1L=0x84, A_TCNT1H=0x85,
       A_OCR1AL=0x88, A_OCR1AH=0x89,
       A_TCCR3A=0x90, A_TCCR3B=0x91, A_TCNT3L=0x94, A_OCR3AL=0x98, A_OCR3AH=0x99,
       A_TWBR0=0xB8, A_TWSR0=0xB9, A_TWAR0=0xBA, A_TWDR0=0xBB, A_TWCR0=0xBC,
       A_TWBR1=0xD8, A_TWSR1=0xD9, A_TWDR1=0xDB, A_TWCR1=0xDC };

#define D(a) (avr->data[a])
static void hook_w(uint16_t a, avr_io_write_t f) { avr->io[a - 32].w.c = f; avr->io[a - 32].w.param = 0; }
static void hook_r(uint16_t a, avr_io_read_t f)  { avr->io[a - 32].r.c = f; avr->io[a - 32].r.param = 0; }

/* ---- event log ------------------------------------------------------------- */
static char  *logbuf; static size_t loglen, logcap;
static void note(const char *fmt, ...)
{
    char b[200]; va_list ap; va_start(ap, fmt);
    int n = snprintf(b, sizeof b, "%.3f ", avr->cycle / 16.0);
    n += vsnprintf(b + n, sizeof b - n, fmt, ap); va_end(ap);
    if (loglen + n + 2 > logcap) { logcap = (logcap + n + 2) * 2; logbuf = realloc(logbuf, logcap); }
    memcpy(logbuf + loglen, b, n); loglen += n; logbuf[loglen++] = '|'; logbuf[loglen] = 0;
}
static int errors;
static void bad(const char *what) { errors++; note("ERROR %s", what); }

/* ---- the DDS chips and the cycle comparators ------------------------------- */
typedef struct {
    uint16_t ctrl; uint32_t freq[2]; uint16_t phase[2];
    uint16_t lsb[2]; int have_lsb[2]; int last_full;          /* last register */
    uint64_t acc16;                /* phase counter, in 1/16 counts            */
    double   turns;                /* cycles since the last start              */
    uint64_t last;                 /* cycle of the last update                 */
    int reset, cyc;                /* cyc = level of the CYC pin               */
    int rises;                     /* low-to-high steps not yet counted        */
} dds_t;
static dds_t dds[2];
static int clock_on = 1;           /* the 75 MHz oscillator                    */
static double clock_error;         /* ppm                                      */
static int fsel, psel;
#define HYST 0.02

static double phase_now(dds_t *d) { return fmod((d->acc16 / 16.0 + d->phase[psel] * 65536.0) / TURN, 1.0); }

/* phase where the comparator goes high / low */
static void thresholds(dds_t *d, double *h, double *l)
{
    if (d->ctrl & 2) { *h = (3 + HYST) / 4; *l = (1 + HYST) / 4; }
    else { double a = asin(HYST) / (2 * M_PI); *h = 0.5 + a; *l = a; }
}
static double dac(dds_t *d)                                    /* -1 .. +1     */
{
    if (d->reset) return 0;
    double p = phase_now(d);
    if (d->ctrl & 2) return p < 0.5 ? -1 + 4 * p : 3 - 4 * p;
    return sin(2 * M_PI * p);
}
static double speed(dds_t *d)                          /* turns per AVR cycle  */
{
    if (d->reset || !clock_on) return 0;
    return d->freq[fsel] / (double)TURN * 75.0 / 16.0 * (1 + clock_error * 1e-6);
}
static void dds_update(int ch)
{
    dds_t *d = &dds[ch];
    uint64_t dt = avr->cycle - d->last; d->last = avr->cycle;
    if (d->reset) { d->acc16 = 0; return; }
    if (!dt || !clock_on) return;
    double p0 = phase_now(d), move = speed(d) * dt, h, l;
    thresholds(d, &h, &l);
    double to_h = fmod(h - p0 + 1, 1.0), to_l = fmod(l - p0 + 1, 1.0);
    if (to_h <= 0) to_h = 1;
    if (to_l <= 0) to_l = 1;
    if (move >= to_h || move >= to_l) {              /* which came last?       */
        double last_h = move >= to_h ? to_h + floor(move - to_h) : -1;
        double last_l = move >= to_l ? to_l + floor(move - to_l) : -1;
        if (last_h >= 0 && (!d->cyc || (last_l >= 0 && last_l < last_h))) d->rises++;
        d->cyc = last_h > last_l;
    }
    d->turns += move;
    d->acc16 += (uint64_t)llround(d->freq[fsel] * 75.0 * dt * (1 + clock_error * 1e-6));
    d->acc16 &= TURN * 16 - 1;
}

/* ---- Timer 0 / 1 counting edges on a pin ----------------------------------- */
typedef struct { uint32_t tcnt, top; int blocked, oc; avr_int_vector_t ovf; } cnt_t;
static cnt_t cnt[2];
static int counting(int ch) { return (D(ch ? A_TCCR1B : A_TCCR0B) & 7) == 7; }
static int com(int ch)      { return D(ch ? A_TCCR1A : A_TCCR0A) >> 6; }
static void pins_update(void);

static avr_cycle_count_t edge_cb(avr_t *a, avr_cycle_count_t when, void *param);
static void edge_schedule(int ch)
{
    avr_cycle_timer_cancel(avr, edge_cb, &cnt[ch]);
    dds_t *d = &dds[ch];
    if (!counting(ch)) return;
    if (d->rises) { avr_cycle_timer_register(avr, 1, edge_cb, &cnt[ch]); return; }
    if (speed(d) <= 0) return;
    double h, l; thresholds(d, &h, &l);
    double to = fmod(h - phase_now(d) + 1, 1.0);
    if (to <= 1e-9) to += 1;
    double cycles = ceil(to / speed(d));
    if (cycles < 1) cycles = 1;
    if (cycles < 1e12) avr_cycle_timer_register(avr, (avr_cycle_count_t)cycles, edge_cb, &cnt[ch]);
}
static avr_cycle_count_t edge_cb(avr_t *a, avr_cycle_count_t when, void *param)
{
    (void)a; (void)when;
    int ch = (cnt_t *)param == &cnt[1];
    cnt_t *c = &cnt[ch];
    uint32_t ocr = ch ? D(A_OCR1AL) | D(A_OCR1AH) << 8 : D(A_OCR0A);
    dds_update(ch);
    if (!dds[ch].rises) { edge_schedule(ch); return 0; }
    dds[ch].rises = 0;
    if (c->tcnt == ocr && !c->blocked) {
        if (com(ch) == 2) c->oc = 0;
        if (com(ch) == 3) c->oc = 1;
    }
    c->blocked = 0;
    if (c->tcnt >= c->top) { c->tcnt = 0; avr_raise_interrupt(avr, &c->ovf); }
    else c->tcnt++;
    pins_update();
    edge_schedule(ch);
    return 0;
}

/* ---- relays, reset lines ---------------------------------------------------- */
static int out_relay[2], rails[2] = {1, 1};
static int nominal_out(int ch) { return ch ? (D(A_PORTE) >> 3) & 1 : D(A_PORTB) & 1; }

static void pins_update(void)
{
    dds_update(0); dds_update(1);
    int ddrd = D(A_DDRD), pd = D(A_PORTD);
    int r0 = !(ddrd & 0x40) ? 1 : com(0) ? cnt[0].oc : (pd >> 6) & 1;
    int r1 = !(ddrd & 0x80) ? 1 : (pd >> 7) & 1;
    int fs = com(1) ? cnt[1].oc : (D(A_PORTB) >> 1) & 1;
    int ps = (D(A_PORTB) >> 2) & 1;
    int r[2] = { r0, r1 };
    if (fs != fsel) { fsel = fs; note("FSEL %d ch1phase=%.4f ch2turns=%.4f", fs, phase_now(&dds[0]), dds[1].turns); }
    if (ps != psel) { psel = ps; note("PSEL %d", ps); }
    for (int ch = 0; ch < 2; ch++) {
        dds_t *d = &dds[ch];
        if (r[ch] != d->reset) {
            if (r[ch]) note("STOP ch%d turns=%.4f relay=%d", ch + 1, d->turns, out_relay[ch]);
            d->reset = r[ch]; d->acc16 = 0; d->turns = 0;
            if (!r[ch]) note("START ch%d phase=%.4f relay=%d", ch + 1, phase_now(d), out_relay[ch]);
        }
        int relay = nominal_out(ch) && rails[ch];                /* interlock  */
        if (relay != out_relay[ch]) { out_relay[ch] = relay; note("OUT ch%d %d", ch + 1, relay); }
        edge_schedule(ch);
    }
}

/* ---- SPI chips --------------------------------------------------------------- */
typedef struct { int level, offset, pwm, sym; int err; } pots_t;
static pots_t pots[2] = {{512, 512, 512, 128, 0}, {512, 512, 512, 128, 0}};
static uint8_t frame[64]; static int nframe, cs = -1; static uint8_t frame_mode;
static uint8_t u34[0x16]; static uint16_t buttons;    /* port A * 256 + port B, 1 = pressed */
static avr_irq_t *pd3, *pd2;
static uint8_t spi_rx;
static int pots_in_error;          /* test: the chips saw a damaged message    */

static uint16_t u34_pins(void)
{
    uint8_t a = (u34[0x14] & ~u34[0]) | (u34[0] & (0x7F | (buttons & 0x8000 ? 0 : 0x80)));
    uint8_t b = (u34[0x15] & ~u34[1]) | (u34[1] & (uint8_t)~buttons);
    return a << 8 | b;
}
static uint16_t u34_seen = 0xFFFF; static int u34_int;
static void u34_check(void)
{
    uint16_t now = u34_pins(), en = u34[4] << 8 | u34[5];
    if ((now ^ u34_seen) & en) u34_int = 1;
    avr_raise_irq(pd3, !u34_int);
}
static uint8_t u34_read(int reg)
{
    if (reg == 0x12 || reg == 0x13) {
        uint16_t p = u34_pins(); u34_seen = p; u34_int = 0; avr_raise_irq(pd3, 1);
        return reg == 0x12 ? p >> 8 : p & 0xFF;
    }
    return reg < 0x16 ? u34[reg] : 0;
}

static int relay_wave[2];
static void frame_done(void)
{
    int ch = cs >= 8, chip = cs & 7;
    int want = chip == 0 ? 2 : 3;
    if (!nframe) return;
    if (frame_mode != want) bad("wrong SPI mode");
    if (chip == 0) {
        if (nframe & 1) bad("AD9834 frame length");
        dds_update(ch);
        dds_t *d = &dds[ch];
        for (int i = 0; i + 1 < nframe; i += 2) {
            uint16_t w = frame[i] << 8 | frame[i + 1];
            int top = w >> 14;
            if (top == 0) {
                d->ctrl = w; d->have_lsb[0] = d->have_lsb[1] = 0;
                if (w & 0xDD) bad("AD9834 control bits that must be 0");
                if ((w & 0x2200) != 0x2200) bad("AD9834 control: B28 and PIN expected");
            } else if (top == 3) {
                d->phase[(w >> 13) & 1] = w & 0xFFF;
            } else {
                int r = top == 2;
                if (!d->have_lsb[r]) { d->lsb[r] = w & 0x3FFF; d->have_lsb[r] = 1; }
                else {
                    d->have_lsb[r] = 0;
                    if (d->last_full == r + 1) bad("same frequency register twice in a row");
                    d->last_full = r + 1;
                    d->freq[r] = (uint32_t)(w & 0x3FFF) << 14 | d->lsb[r];
                }
            }
        }
        edge_schedule(ch);
    } else if (chip == 1 || chip == 3 || chip == 4) {
        if (nframe != 3) { bad("MCP41U83 needs 24 bits"); return; }
        int cmd = frame[0] & 7, addr = frame[0] >> 3, v = (frame[1] & 3) << 8 | frame[2];
        if (cmd == 6 || cmd == 7) { if (addr == 8) pots_in_error &= ~(1 << cs); return; }
        if (cmd > 1) { bad("MCP41U83 unknown command"); return; }
        if (addr == 3) { bad("MCP41U83 permanent memory written"); return; }
        if (addr != 1) { bad("MCP41U83 wrong address"); return; }
        if (pots_in_error & (1 << cs)) { bad("MCP41U83 ignored a write (CMDERR)"); return; }
        int *p = chip == 1 ? &pots[ch].level : chip == 3 ? &pots[ch].pwm : &pots[ch].offset;
        if (chip == 1 && *p != v) note("LEVEL ch%d %d relay=%d", ch + 1, v, out_relay[ch]);
        if (chip == 4 && *p != v) note("OFFSET ch%d %d relay=%d", ch + 1, v, out_relay[ch]);
        *p = v;
    } else if (chip == 2) {
        if (nframe != 2) { bad("MCP4151 needs 16 bits"); return; }
        if (frame[0] & 0xFC) { bad("MCP4151 command"); return; }
        pots[ch].sym = (frame[0] & 1) << 8 | frame[1];
    } else if (cs == 5) {
        u34_check();
    } else bad("chip select to nowhere");
}

/* One byte has been sent. The return value is what comes back from the chip.  */
static uint8_t spi_byte(uint8_t v)
{
    uint8_t answer = 0xFF;
    if (cs < 0) { bad("SPI byte without chip select"); return answer; }
    if (nframe < 64) frame[nframe] = v;
    nframe++;
    if (cs == 5) {
        if (nframe == 1 && (v & 0xFE) != 0x40) bad("MCP23S17 opcode");
        if (nframe >= 3) {
            int reg = frame[1] + nframe - 3;
            if (frame[0] & 1) answer = u34_read(reg);
            else if (reg < 0x16) {
                if (reg == 0x12) reg = 0x14;
                if (reg == 0x13) reg = 0x15;
                if (reg == 0x0B) reg = 0x0A;
                u34[reg] = v;
                for (int ch = 0; ch < 2; ch++) {
                    int on = !(u34[0] & (1 << ch)) && (u34[0x14] & (1 << ch));
                    if (on != relay_wave[ch]) { relay_wave[ch] = on; note("WAVE ch%d %d level=%d", ch + 1, on, pots[ch].level); }
                }
            }
        }
    }
    return answer;
}
/* simavr has its own SPI, but it always takes 100 us per byte. This one has the
 * right speed.                                                                */
static avr_cycle_count_t spi_done(avr_t *a, avr_cycle_count_t when, void *p)
{ (void)a; (void)when; (void)p; spi_rx = spi_byte(D(A_SPDR0)); D(A_SPSR0) |= 0x80; return 0; }
static void spdr_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    static const int div[8] = { 4, 16, 64, 128, 2, 8, 32, 64 };
    (void)p; D(addr) = v; D(A_SPSR0) &= 0x7F;
    if ((D(A_SPCR0) & 0x50) != 0x50) { bad("SPI is not a master"); return; }
    avr_cycle_timer_register(a, 8 * div[(D(A_SPCR0) & 3) | (D(A_SPSR0) & 1) << 2], spi_done, 0);
}
static uint8_t spdr_r(avr_t *a, avr_io_addr_t addr, void *p) { (void)a; (void)addr; (void)p; D(A_SPSR0) &= 0x7F; return spi_rx; }

static void strobe_changed(void)
{
    int sel = (D(A_DDRE) & 4) && !(D(A_PORTE) & 4) ? D(A_PORTC) & 15 : -1;
    if (sel == cs) return;
    if (cs >= 0 && sel >= 0) bad("chip select address changed while active");
    if (cs >= 0) frame_done();
    cs = sel; nframe = 0;
    frame_mode = (D(A_SPCR0) >> 2) & 3;
}

/* ---- port E -------------------------------------------------------------------- */
static void porte_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{ (void)a; (void)p; D(addr) = v; strobe_changed(); pins_update(); }
static uint8_t pine_r(avr_t *a, avr_io_addr_t addr, void *p)
{ (void)a; (void)addr; (void)p; return 0x03 | (D(A_PORTE) & D(A_DDRE)); }
static void port_changed(struct avr_irq_t *irq, uint32_t v, void *p)
{ (void)irq; (void)v; (void)p; strobe_changed(); pins_update(); }

/* ---- Timer 0 / 1 registers ------------------------------------------------------- */
static void tccr_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)a; (void)p;
    dds_update(0); dds_update(1);
    static uint64_t since;
    for (int ch = 0; ch < 2; ch++) {
        if (!counting(ch)) dds[ch].rises = 0;
        if ((D(ch ? A_TCCR1B : A_TCCR0B) & 7) == 1) {           /* processor clock */
            cnt[ch].tcnt = (cnt[ch].tcnt + (avr->cycle - since)) & cnt[ch].top; cnt[ch].blocked = 0;
        }
    }
    since = avr->cycle;
    if (addr == A_TCCR0B && (v & 0x80)) { if (com(0) == 2) cnt[0].oc = 0; if (com(0) == 3) cnt[0].oc = 1; v &= 0x3F; }
    if (addr == A_TCCR1C && (v & 0x80)) { if (com(1) == 2) cnt[1].oc = 0; if (com(1) == 3) cnt[1].oc = 1; v &= 0x3F; }
    D(addr) = v;
    pins_update();
}
static void tcnt_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)a; (void)p; D(addr) = v;
    if (addr == A_TCNT0) { cnt[0].tcnt = v; cnt[0].blocked = 1; }
    if (addr == A_TCNT1L) { cnt[1].tcnt = v | D(A_TCNT1H) << 8; cnt[1].blocked = 1; }
}
static uint8_t tcnt_r(avr_t *a, avr_io_addr_t addr, void *p)
{
    (void)a; (void)p;
    if (addr == A_TCNT0) return cnt[0].tcnt;
    if (addr == A_TCNT1L) { D(A_TCNT1H) = cnt[1].tcnt >> 8; return cnt[1].tcnt; }
    return D(A_TCNT1H);
}
static void plain_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p) { (void)a; (void)p; D(addr) = v; }
static uint8_t plain_r(avr_t *a, avr_io_addr_t addr, void *p) { (void)a; (void)p; return D(addr); }
static void tifr_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)a; (void)p;
    int t = addr == A_TIFR1;
    if (addr != A_TIFR3 && (v & 1) && (D(addr) & 1)) avr_clear_interrupt(avr, &cnt[t].ovf);
    D(addr) &= ~v;
}

/* ---- Timer 3 ------------------------------------------------------------------------ */
static avr_int_vector_t t3_vec;
static avr_cycle_count_t t3_cb(avr_t *a, avr_cycle_count_t when, void *p)
{
    (void)a; (void)p;
    static const int div[8] = {0, 1, 8, 64, 256, 1024, 0, 0};
    uint64_t period = (uint64_t)((D(A_OCR3AL) | D(A_OCR3AH) << 8) + 1) * div[D(A_TCCR3B) & 7];
    avr_raise_interrupt(avr, &t3_vec);
    return period ? when + period : 0;
}
static void tccr3b_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)p;
    static const int div[8] = {0, 1, 8, 64, 256, 1024, 0, 0};
    D(addr) = v;
    avr_cycle_timer_cancel(a, t3_cb, 0);
    if (v & 7) avr_cycle_timer_register(a, (uint64_t)((D(A_OCR3AL) | D(A_OCR3AH) << 8) + 1) * div[v & 7], t3_cb, 0);
}

/* ---- TWI0: the Pico's side -------------------------------------------------------------- */
static avr_int_vector_t twi0_vec;
static int twi0_waiting;                       /* TWINT is set, clock is held  */
static uint64_t worst_stretch;
static void twcr0_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)a; (void)p;
    if (v & 0x80) {
        if (twi0_waiting) avr_clear_interrupt(avr, &twi0_vec);
        twi0_waiting = 0; D(addr) = v & 0x7F;
    } else D(addr) = (D(addr) & 0x80) | (v & 0x7F);
}
static int sp_min = 0x8FF;                     /* deepest point of the stack   */
static uint64_t loop_last, loop_worst;         /* time for one round of main() */
static void run_cycles(uint64_t n)
{
    uint64_t end = avr->cycle + n;
    while (avr->cycle < end) {
        int sp = D(0x5D) | D(0x5E) << 8;
        if (sp > 0x100 && sp < sp_min) sp_min = sp;
        if (avr->flash[avr->pc] == 0xA8 && avr->flash[avr->pc + 1] == 0x95) {   /* "wdr" */
            if (loop_last && avr->cycle - loop_last > loop_worst) loop_worst = avr->cycle - loop_last;
            loop_last = avr->cycle;
        }
        int s = avr_run(avr);
        if (s == cpu_Done || s == cpu_Crashed) { printf("CRASH\n"); fflush(stdout); exit(1); }
    }
}
static int twi0_event(uint8_t status)
{
    uint64_t start = avr->cycle;
    D(A_TWSR0) = status; D(A_TWCR0) |= 0x80; twi0_waiting = 1;
    avr_raise_interrupt(avr, &twi0_vec);
    while (twi0_waiting) {
        run_cycles(1);
        if (avr->cycle - start > F_CPU / 20) return 0;         /* 50 ms        */
    }
    if (avr->cycle - start > worst_stretch) worst_stretch = avr->cycle - start;
    return 1;
}
#define BYTE_TIME 360                                          /* 400 kHz      */
static int slave_ready(int address)
{
    run_cycles(BYTE_TIME);
    return (D(A_TWCR0) & 0x44) == 0x44 && D(A_TWAR0) >> 1 == address;
}
static int i2c_write(int address, const uint8_t *b, int n, int stop)
{
    if (!slave_ready(address)) return 0;
    if (!twi0_event(0x60)) return -1;
    for (int i = 0; i < n; i++) { run_cycles(BYTE_TIME); D(A_TWDR0) = b[i]; if (!twi0_event(0x80)) return -1; }
    run_cycles(40);
    if (stop >= 0 && !twi0_event(0xA0)) return -1;
    return 1;
}
static int i2c_read(int address, uint8_t *b, int n)
{
    if (!slave_ready(address)) return 0;
    if (!twi0_event(0xA8)) return -1;
    for (int i = 0; i < n; i++) {
        b[i] = D(A_TWDR0); run_cycles(BYTE_TIME);
        if (!twi0_event(i == n - 1 ? 0xC0 : 0xB8)) return -1;
    }
    return 1;
}

/* ---- TWI1: the panel ----------------------------------------------------------------------- */
static int panel = 1;                                          /* plugged in   */
static uint8_t u37[0x16], mux_sel, oled_ram[2][8][128];
static int oled_page[2], oled_col[2], oled_on[2];
static uint8_t u37_seen;
static uint8_t u37_portb(void) { return (u37[0x15] & ~u37[1]) | (u37[1] & ((rails[0] ? 1 : 0) | (rails[1] ? 2 : 0) | 0xFC)); }
static void u37_check(void)
{
    uint8_t now = u37_portb(), diff = (now ^ u37_seen) & u37[5];
    if (diff && !u37[0x0F]) { u37[0x0F] = diff; u37[0x11] = now; }
    if (!diff) return;
}
static int t1_addr, t1_busy, t1_dir, t1_n, t1_reg, t1_ctl;     /* bus state    */
static int t1_who(int a)                                       /* does it ACK? */
{
    if (!panel && a != 0x27) return 0;
    return a == 0x27 || a == 0x73 || (a == 0x3C && (mux_sel & 3));
}
static void t1_put(uint8_t v)
{
    if (t1_addr == 0x27) {
        if (t1_n == 0) t1_reg = v;
        else { int r = t1_reg++; if (r == 0x12 || r == 0x13) r += 2;
               if (r < 0x16) u37[r] = v;
               if (r == 0x05 || r == 0x01) u37_seen = u37_portb(); }
    } else if (t1_addr == 0x73) mux_sel = v & 3;
    else for (int o = 0; o < 2; o++) if (mux_sel & (1 << o)) {
        if (t1_n == 0) { t1_ctl = v; continue; }
        if (t1_ctl == 0x40) { oled_ram[o][oled_page[o]][oled_col[o]] = v; oled_col[o] = (oled_col[o] + 1) & 127; }
        else {                                       /* only what the driver uses */
            static int skip[2];
            if (skip[o]) { skip[o]--; continue; }
            if (v == 0xAE) oled_on[o] = 0;
            else if (v == 0xAF) oled_on[o] = 1;
            else if (v == 0xD5 || v == 0xA8 || v == 0xD3 || v == 0x8D || v == 0x20 || v == 0xDA || v == 0x81 || v == 0xD9 || v == 0xDB) skip[o] = 1;
            else if (v >= 0xB0 && v <= 0xB7) oled_page[o] = v & 7;
            else if (v < 0x10) oled_col[o] = (oled_col[o] & 0xF0) | v;
            else if (v < 0x20) oled_col[o] = ((v & 7) << 4) | (oled_col[o] & 0x0F);
        }
    }
    t1_n++;
}
static uint8_t t1_get(void)
{
    if (t1_addr != 0x27) return 0xFF;
    int r = t1_reg++;
    if (r == 0x13) { uint8_t v = u37_portb(); u37_seen = v; u37[0x0F] = 0; return v; }
    if (r == 0x12) return u37[0x14];
    if (r == 0x11) { uint8_t v = u37[0x11]; u37[0x0F] = 0; u37_seen = u37_portb(); return v; }
    return r < 0x16 ? u37[r] : 0;
}
static avr_cycle_count_t t1_done(avr_t *a, avr_cycle_count_t when, void *p)
{
    (void)a; (void)when; (void)p;
    uint8_t c = D(A_TWCR1), st;
    if (c & 0x20) { st = t1_busy ? 0x10 : 0x08; t1_busy = 1; }
    else if (t1_busy == 1) {
        uint8_t v = D(A_TWDR1); t1_addr = v >> 1; t1_dir = v & 1; t1_n = 0;
        int ack = t1_who(t1_addr);
        st = t1_dir ? (ack ? 0x40 : 0x48) : (ack ? 0x18 : 0x20); t1_busy = 2;
    } else if (!t1_dir) { t1_put(D(A_TWDR1)); st = 0x28; }
    else { D(A_TWDR1) = t1_get(); st = (c & 0x40) ? 0x50 : 0x58; }
    D(A_TWSR1) = st; D(A_TWCR1) |= 0x80;
    return 0;
}
static void twcr1_w(avr_t *a, avr_io_addr_t addr, uint8_t v, void *p)
{
    (void)p;
    if (!(v & 0x04)) { D(addr) = v & 0x7F; t1_busy = 0; return; }
    if (!(v & 0x80)) { D(addr) = (D(addr) & 0x80) | v; return; }
    D(addr) = v & 0x7F;
    if (v & 0x10) { t1_busy = 0; D(addr) &= ~0x10; return; }         /* stop   */
    if (v & 0x20 && t1_busy) t1_busy = 1;
    int bit = 16 + 2 * D(A_TWBR1);
    avr_cycle_timer_register(a, (v & 0x20) ? bit : 9 * bit, t1_done, 0);
}

/* ---- UART ------------------------------------------------------------------------------------ */
static char uart_buf[65536]; static int uart_n;
static void uart_out(struct avr_irq_t *irq, uint32_t v, void *p)
{ (void)irq; (void)p; if (uart_n < 65535) uart_buf[uart_n++] = v == '\n' ? '~' : v == '\r' ? ' ' : v; uart_buf[uart_n] = 0; }

/* ---- start ------------------------------------------------------------------------------------- */
static elf_firmware_t fw;
static void setup(const char *elf, const char *eeprom, int cause)
{
    memset(&fw, 0, sizeof fw);
    if (elf_read_firmware(elf, &fw)) { fprintf(stderr, "cannot read %s\n", elf); exit(1); }
    avr = avr_make_mcu_by_name("atmega328p");
    avr_init(avr);
    avr->log = LOG_ERROR;
    avr->frequency = F_CPU;
    fw.frequency = F_CPU;
    avr_load_firmware(avr, &fw);

    /* start values of the outside world */
    for (int ch = 0; ch < 2; ch++) { dds[ch].reset = 1; cnt[ch].top = ch ? 65535 : 255; }
    dds[1].cyc = 1;
    u34[0] = u34[1] = 0xFF; u37[0] = u37[1] = 0xFF;
    memset(oled_ram, 0xA5, sizeof oled_ram);

    cnt[0].ovf = (avr_int_vector_t){ .vector = 16, .enable = AVR_IO_REGBIT(A_TIMSK0, 0), .raised = AVR_IO_REGBIT(A_TIFR0, 0) };
    cnt[1].ovf = (avr_int_vector_t){ .vector = 13, .enable = AVR_IO_REGBIT(A_TIMSK1, 0), .raised = AVR_IO_REGBIT(A_TIFR1, 0) };
    t3_vec     = (avr_int_vector_t){ .vector = 33, .enable = AVR_IO_REGBIT(A_TIMSK3, 1), .raised = AVR_IO_REGBIT(A_TIFR3, 1) };
    twi0_vec   = (avr_int_vector_t){ .vector = 24, .enable = AVR_IO_REGBIT(A_TWCR0, 0), .raised = AVR_IO_REGBIT(A_TWCR0, 7), .raise_sticky = 1 };
    avr_register_vector(avr, &cnt[0].ovf); avr_register_vector(avr, &cnt[1].ovf);
    avr_register_vector(avr, &t3_vec);     avr_register_vector(avr, &twi0_vec);

    hook_w(A_PORTE, porte_w); hook_w(A_DDRE, porte_w); hook_r(A_PINE, pine_r);
    uint16_t tc[] = { A_TCCR0A, A_TCCR0B, A_TCCR1A, A_TCCR1B, A_TCCR1C };
    for (unsigned i = 0; i < 5; i++) { hook_w(tc[i], tccr_w); hook_r(tc[i], plain_r); }
    uint16_t cn[] = { A_TCNT0, A_TCNT1L, A_TCNT1H };
    for (unsigned i = 0; i < 3; i++) { hook_w(cn[i], tcnt_w); hook_r(cn[i], tcnt_r); }
    uint16_t pl[] = { A_OCR0A, A_OCR1AL, A_OCR1AH, A_TIMSK0, A_TIMSK1, A_TIMSK3, A_OCR3AL, A_OCR3AH, A_TCCR3A,
                      A_TWSR0, A_TWAR0, A_TWDR0, A_TWBR0, A_TWSR1, A_TWDR1, A_TWBR1 };
    for (unsigned i = 0; i < sizeof pl / 2; i++) { hook_w(pl[i], plain_w); hook_r(pl[i], plain_r); }
    hook_w(A_TIFR0, tifr_w); hook_w(A_TIFR1, tifr_w); hook_w(A_TIFR3, tifr_w);
    hook_w(A_TCCR3B, tccr3b_w);
    hook_w(A_TWCR0, twcr0_w); hook_r(A_TWCR0, plain_r);
    hook_w(A_TWCR1, twcr1_w); hook_r(A_TWCR1, plain_r);

    hook_w(A_SPDR0, spdr_w); hook_r(A_SPDR0, spdr_r);
    hook_w(A_SPSR0, plain_w); hook_r(A_SPSR0, plain_r);
    hook_w(A_SPCR0, plain_w); hook_r(A_SPCR0, plain_r);
    pd2 = avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ('D'), 2);
    pd3 = avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ('D'), 3);
    avr_raise_irq(pd2, 1); avr_raise_irq(pd3, 1);
    char ports[] = "BCD";
    for (int i = 0; i < 3; i++) {
        avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ(ports[i]), IOPORT_IRQ_REG_PORT), port_changed, 0);
        avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ(ports[i]), IOPORT_IRQ_DIRECTION_ALL), port_changed, 0);
    }
    uint32_t f = 0;
    avr_ioctl(avr, AVR_IOCTL_UART_SET_FLAGS('0'), &f);
    avr_irq_register_notify(avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT), uart_out, 0);

    uint8_t ee[1024]; memset(ee, 0xFF, sizeof ee);
    FILE *e = eeprom[0] ? fopen(eeprom, "rb") : 0;
    if (e) { if (fread(ee, 1, 1024, e) != 1024) fprintf(stderr, "short eeprom file\n"); fclose(e); }
    avr_eeprom_desc_t desc = { .ee = ee, .offset = 0, .size = 1024 };
    avr_ioctl(avr, AVR_IOCTL_EEPROM_SET, &desc);
    D(A_MCUSR) = cause;
}

static void cyc_pin_sync(void)
{
    for (int ch = 0; ch < 2; ch++) {
        dds_update(ch);
        avr_raise_irq(avr_io_getirq(avr, AVR_IOCTL_IOPORT_GETIRQ('D'), 4 + ch), dds[ch].cyc);
    }
}
static uint8_t pind_r(avr_t *a, avr_io_addr_t addr, void *p);
static avr_io_read_t old_pind; static void *old_pind_p;
static uint8_t pind_r(avr_t *a, avr_io_addr_t addr, void *p)
{ (void)p; cyc_pin_sync(); return old_pind ? old_pind(a, addr, old_pind_p) : D(addr); }

static int hexbytes(const char *s, uint8_t *b)
{
    int n = 0; unsigned v;
    while (sscanf(s, "%2x", &v) == 1) { b[n++] = v; s += 2; }
    return n;
}
/* Volts at the output connector: high impedance, ideal parts, low frequency.
 * Three amplifiers turn the sine upside down three times. The comparator output
 * passes only two of them.                                                    */
static double volts(int ch)
{
    pots_t *q = &pots[ch];
    double lower = 20000.0 * q->level / 1023, input = 510 + 20000 - lower;
    double g = q->level ? 1 / ((input + 19) / 820 + input / lower * (1 + 19.0 / 820)) : 0;
    double offset = 5.0 * q->offset / 1023 * 9.1818 - 20.4545;
    double u18 = -1.388 * dac(&dds[ch]);                    /* around 2.5 V    */
    if (relay_wave[ch]) {
        double threshold = 1.012 + 2.976 * q->pwm / 1023 - 2.5;
        return (u18 < threshold ? 1.58 : -1.58) * g * 8.1818 + offset;
    }
    return u18 * g * 8.1818 + offset;
}

int main(int argc, char **argv)
{
    static char line[8192]; static uint8_t b[4096];
    if (argc < 2) { fprintf(stderr, "usage: fgsim firmware.elf [eeprom.bin] [reset cause]\n"); return 1; }
    setup(argv[1], argc > 2 ? argv[2] : "", argc > 3 ? atoi(argv[3]) : 1);
    old_pind = avr->io[0x29 - 32].r.c; old_pind_p = avr->io[0x29 - 32].r.param;
    hook_r(0x29, pind_r);
    printf("ready\n"); fflush(stdout);

    while (fgets(line, sizeof line, stdin)) {
        char cmd[32] = "", s[4096] = ""; int x = 0, y = 0, z = 0; double f = 0;
        sscanf(line, "%31s", cmd);
        if (!strcmp(cmd, "run")) { sscanf(line, "%*s %lf", &f); run_cycles((uint64_t)(f * 16000)); printf("ok\n"); }
        else if (!strcmp(cmd, "w")) {                 /* w <address> <hex> <stop> */
            sscanf(line, "%*s %d %4095s %d", &x, s, &y);
            int n = hexbytes(s[0] == '-' ? "" : s, b), r = i2c_write(x, b, n, 0);
            printf(r > 0 ? "ok\n" : r ? "stuck\n" : "nak\n");
        } else if (!strcmp(cmd, "r")) {               /* r <address> <count>      */
            sscanf(line, "%*s %d %d", &x, &y);
            int r = i2c_read(x, b, y);
            if (r <= 0) printf(r ? "stuck\n" : "nak\n");
            else { for (int i = 0; i < y; i++) printf("%02x", b[i]); printf("\n"); }
        } else if (!strcmp(cmd, "abort")) {           /* the Pico dies in a write */
            uint8_t q[2] = { 0x30, 0x11 }; i2c_write(0x42, q, 2, -1); printf("ok\n");
        } else if (!strcmp(cmd, "buttons")) {         /* mask of pressed buttons  */
            sscanf(line, "%*s %i", &x); buttons = x; u34_check(); printf("ok\n");
        } else if (!strcmp(cmd, "alloff")) {          /* time to react, in cycles */
            uint64_t t = avr->cycle; avr_raise_irq(pd2, 0);
            while ((nominal_out(0) || nominal_out(1) || !dds[0].reset || !dds[1].reset) && avr->cycle - t < 160000) run_cycles(1);
            uint64_t took = avr->cycle - t; run_cycles(16000); avr_raise_irq(pd2, 1);
            printf("%llu\n", (unsigned long long)took);
        } else if (!strcmp(cmd, "rail")) {
            sscanf(line, "%*s %d %d", &x, &y); rails[x] = y; pins_update(); u37_check(); printf("ok\n");
        } else if (!strcmp(cmd, "clock")) { sscanf(line, "%*s %d %lf", &x, &f); pins_update(); clock_on = x; clock_error = f; pins_update(); printf("ok\n"); }
        else if (!strcmp(cmd, "panel")) { sscanf(line, "%*s %d", &panel); if (!panel) mux_sel = 0; printf("ok\n"); }
        else if (!strcmp(cmd, "slowest")) { printf("%.1f\n", loop_worst / 16.0); loop_worst = 0; }
        else if (!strcmp(cmd, "poterror")) { pots_in_error = 0xFFFF; printf("ok\n"); }
        else if (!strcmp(cmd, "u34reset")) { memset(u34, 0, sizeof u34); u34[0] = u34[1] = 0xFF; relay_wave[0] = relay_wave[1] = 0; printf("ok\n"); }
        else if (!strcmp(cmd, "uart")) {              /* uart <text>              */
            avr_irq_t *in = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
            char *p = line + 5; p[strcspn(p, "\n")] = 0;
            uart_n = 0; uart_buf[0] = 0;
            for (; *p; p++) { avr_raise_irq(in, *p); run_cycles(5000); }
            avr_raise_irq(in, '\r'); printf("ok\n");
        } else if (!strcmp(cmd, "uartout")) { printf("%s\n", uart_buf); uart_n = 0; uart_buf[0] = 0; }
        else if (!strcmp(cmd, "log")) { printf("%s\n", logbuf ? logbuf : ""); loglen = 0; if (logbuf) logbuf[0] = 0; }
        else if (!strcmp(cmd, "oled")) {
            sscanf(line, "%*s %d", &x);
            for (int p = 0; p < 4; p++) for (int c = 0; c < 128; c++) printf("%02x", oled_ram[x][p][c]);
            printf("\n");
        } else if (!strcmp(cmd, "scope")) {           /* scope <step us> <count>  */
            sscanf(line, "%*s %lf %d", &f, &z);
            uint64_t t = avr->cycle;
            for (int i = 1; i <= z; i++) {
                dds_update(0); dds_update(1); printf("%.4f,%.4f ", volts(0), volts(1));
                uint64_t next = t + (uint64_t)(f * 16 * i);
                if (next > avr->cycle) run_cycles(next - avr->cycle);
            }
            printf("\n");
        } else if (!strcmp(cmd, "eeprom")) {          /* eeprom <file>            */
            sscanf(line, "%*s %4095s", s);
            avr_eeprom_desc_t d = { .ee = 0, .offset = 0, .size = 1024 };
            avr_ioctl(avr, AVR_IOCTL_EEPROM_GET, &d);
            FILE *e = fopen(s, "wb"); if (e) { fwrite(d.ee, 1, 1024, e); fclose(e); } printf("ok\n");
        } else if (!strcmp(cmd, "peek")) { sscanf(line, "%*s %i", &x); printf("%d\n", D(x)); }
        else if (!strcmp(cmd, "state")) {
            pins_update();
            printf("{\"us\":%.1f,\"errors\":%d,\"fsel\":%d,\"psel\":%d,\"u34\":[%d,%d,%d],\"u37\":[%d,%d,%d],\"stretch_us\":%.1f,\"sp\":%d,\"ch\":[",
                   avr->cycle / 16.0, errors, fsel, psel, u34[0], u34[1], u34[0x14], u37[0], u37[1], u37[0x14] | u37[0x15] << 8,
                   worst_stretch / 16.0, sp_min);
            for (int ch = 0; ch < 2; ch++)
                printf("%s{\"ctrl\":%d,\"f0\":%u,\"f1\":%u,\"p0\":%d,\"p1\":%d,\"reset\":%d,\"level\":%d,\"offset\":%d,\"pwm\":%d,\"sym\":%d,\"wave\":%d,\"out\":%d,\"phase\":%.6f}",
                       ch ? "," : "", dds[ch].ctrl, dds[ch].freq[0], dds[ch].freq[1], dds[ch].phase[0], dds[ch].phase[1],
                       dds[ch].reset, pots[ch].level, pots[ch].offset, pots[ch].pwm, pots[ch].sym, relay_wave[ch], out_relay[ch], phase_now(&dds[ch]));
            printf("]}\n");
        } else printf("unknown\n");
        fflush(stdout);
    }
    return 0;
}
