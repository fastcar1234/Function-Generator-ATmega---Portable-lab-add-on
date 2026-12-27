"""Circuit simulation of one analog channel (sheet "Ch1 Analog"), with ngspice.

    sudo apt install ngspice
    python3 simulation/simulate.py              all tests, about a minute
    python3 simulation/simulate.py level clip   only some of them

Every test prints a table. The results are explained in docs/circuit_analysis.md.
To try another part value, change it in CIRCUIT below, or in DEFAULTS.

What this can NOT tell you: the op amps and the comparator are simple general
models (models.lib), not the makers' models. So do not trust it for stability,
distortion or the exact behaviour above about 10 MHz.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))

CIRCUIT = '''* Channel 1 of the function generator, parts as on the drawing
.include models.lib
.options method=gear reltol=1e-3 abstol=1e-10 vntol=1e-5 itl4=200
VP5 P5 0 DC 5
VP14 P14 0 DC {RAIL}
VN14 N14 0 DC -{RAIL}
R75 P5 VCC2 510
R77 VCC2 0 510
C78 VCC2 0 22u
C79 VCC2 0 0.1u
* AD9834 DAC current 0..3.18 mA, midscale 1.59 mA
{SRC}
R88 F1 0 200
C88 F1 0 22p
L1 F1 F2a 2.7u
RL1 F2a F2 2
C95 F2 0 82p
L2 F2 F3a 2.7u
RL2 F3a F3 2
C100 F3 0 22p
R103 F3 0 330
C99 N1 F3 1800u {IC99}
C101 N1 0 47p
R102 N1 U18N 510
R99 U18N U18O {R99}
XU18 VCC2 U18N P5 0 U18O OPAMP params: gbw=200e6 sr=360e6 vhd=0.1 vld=0.1 cmh=1.5
* sine/square relay RL1
{RELAY}
R80 P5 CMPN 47k
R87 P5 PA 6.8k
XPWM PA PB CMPP DPOT params: rab=20k code={PWM} nsteps=1023 rw=19 cw=20p
R89 PB 0 6.8k
C82 CMPP 0 1u
XU13 CMPP CMPN CMPO 0 CMP311
R81 P5 CMPO 120
R85 CMPO SYM 82
XSYM P5 0 SYMW DPOT params: rab=10k code={SYM} nsteps=256 rw=75 cw=20p
XU12 SYMW SYMB P5 0 SYMB OPAMP params: gbw=200e6 sr=360e6 vhd=0.1 vld=0.1 cmh=1.5
R79 SYMB SYM 300
R82 LVLIN LVA {R82}
XLVL LVA U16O U16N DPOT params: rab=20k code={LVL} nsteps=1023 rw=19 cw=150p
* capacitance of the pot's outer pins (MCP41U83 datasheet)
CPA LVA 0 90p
CPB U16O 0 90p
R92 U16N U16O 820
C89 U16N U16O 10p
XU16 VCC2 U16N P5 0 U16O OPAMP params: gbw=200e6 sr=360e6 vhd=0.1 vld=0.1 cmh=1.5
XOFS P5 0 U17P DPOT params: rab=20k code={OFS} nsteps=1023 rw=19 cw=20p
C96 U17P 0 1u
R93 U16O U17N 220
{C87}
R83 OUTX U17N 1.8k
XU17 U17P U17N P14 N14 U17O OPAMP params: gbw=200e6 sr=4100e6 vhd=1.7 vld=1.7 rout=10
R86 P14 BU 2.2k
R104 BL N14 2.2k
D11 BU DA D1N4148
D12 DA DB D1N4148
D13 DB U17O D1N4148
Q6 BU U17O BL Q2N3904
R101 U17O BL 500
C94 BU BL 10u
C93 BU BL 0.1u
Q4 P14 BU E4 BCX56
Q5 P14 E4 E3 BCX56
R91 E4 E3 47
R94 E3 OUTX 2
Q8 N14 BL E2 BCX53
Q7 N14 E2 E1 BCX53
R98 E2 E1 47
R96 E1 OUTX 2
R95 OUTX CHOUT 10
RBNC CHOUT BNC 39
RLOAD BNC 0 {RL}
CLOAD BNC 0 15p
{ANA}
.end
'''

SINE_PATH   = "RSI U18O LVLIN 0.1"
SQUARE_PATH = "RSQ1 SYM LVLIN 0.1\nRSQ2 U18O CMPN 0.1"
C87_FITTED  = "C87 U16O U17N 22p"

DEFAULTS = dict(SRC="IDDS 0 F1 SIN(1.522m 1.522m 1000)", IC99="", R99="4.7k", RELAY=SINE_PATH,
                PWM=511, SYM=143, R82=510, LVL=900, OFS=456, C87="", RL="1e6", RAIL=14.0, ANA="")


def run(names, **values):
    """Simulate once and return the numbers called "names"."""
    text = CIRCUIT
    for name, value in dict(DEFAULTS, **values).items():
        text = text.replace("{%s}" % name, str(value))
    with tempfile.TemporaryDirectory() as folder:
        with open(os.path.join(HERE, "models.lib")) as f, open(os.path.join(folder, "models.lib"), "w") as g:
            g.write(f.read())
        with open(os.path.join(folder, "c.cir"), "w") as f:
            f.write(text)
        out = subprocess.run(["ngspice", "-b", "c.cir"], cwd=folder, text=True, timeout=300,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
    result = []
    for name in names:
        m = re.search(r"^%s\s*=\s*([-+\d.eE]+)" % name, out, re.M)
        result.append(float(m.group(1)) if m else float("nan"))
    return result


def many(function, jobs):
    """Several simulations at the same time."""
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        return list(pool.map(lambda job: function(*job), jobs))


def gain(code, r82=510):                              # the formula used in calc.c
    lower = 20e3 * code / 1023
    into = r82 + 20e3 - lower
    return 1 / ((into + 19) / 820 + into / lower * (1 + 19 / 820)) if code else 0


def code_for(vpp, r82=510):
    return min(range(1024), key=lambda c: abs(gain(c, r82) * 2.776 * 8.1818 - vpp))


def sine(freq, **values):
    """Vpp and middle voltage at the BNC for a sine"""
    t = 1 / freq
    window = "from=%g to=%g" % (9 * t, 12 * t)
    high, low = run(("vmx", "vmn"), SRC="IDDS 0 F1 SIN(1.522m 1.522m %g)" % freq, ANA=
        ".tran %g %g 0 %g\n.meas tran vmx max v(bnc) %s\n.meas tran vmn min v(bnc) %s"
        % (t / 100, 12 * t, t / 100, window, window), **values)
    return high - low, (high + low) / 2, high, low


def square(freq, **values):
    """Highest and lowest voltage and duty (%) of the square"""
    t = 1 / freq
    ana = ".tran %g %g 0 %g\n" % (t / 1000, 8 * t, t / 1000)
    ana += ".meas tran vmx max v(bnc) from=%g to=%g\n.meas tran vmn min v(bnc) from=%g to=%g\n" % ((5 * t, 8 * t) * 2)
    for i, name in ((4, "a"), (5, "b")):
        ana += ".meas tran r%s when v(bnc)=0 rise=%d\n.meas tran f%s when v(bnc)=0 fall=%d\n" % (name, i, name, i)
    source = "BDDS 0 F1 I = 1.522e-3*(1+0.63662*asin(0.99999999*sin(6.283185307*%g*time)))" % freq
    high, low, ra, rb, fa, fb = run(("vmx", "vmn", "ra", "rb", "fa", "fb"), SRC=source,
                                    RELAY=SQUARE_PATH, ANA=ana, **values)
    fall = next((f for f in (fa, fb) if ra < f < rb), float("nan"))
    return high, low, 100 * (fall - ra) / (rb - ra)


# --- the tests -----------------------------------------------------------------
def level():
    print("Level pot, 1 kHz sine:   code   simulated Vpp   formula in calc.c")
    codes = (100, 300, 500, 700, 800, 900, 950, 1000)
    for c, r in zip(codes, many(lambda c: sine(1e3, LVL=c), [(c,) for c in codes])):
        print("                        %5d   %13.2f   %17.2f" % (c, r[0], gain(c) * 2.776 * 8.1818))


def response():
    print("Vpp against frequency, WITHOUT the correction that the firmware adds")
    freqs = (1e3, 1e6, 2e6, 5e6, 10e6, 15e6)
    print("  R82   Vpp set " + "".join("%9g MHz" % (f / 1e6) for f in freqs))
    for r82, c87 in ((510, ""), (200, C87_FITTED)):
        for vpp in (19, 10, 2):
            r = many(lambda f: sine(f, R82=r82, C87=c87, LVL=code_for(vpp, r82)), [(f,) for f in freqs])
            print("  %3d   %7g " % (r82, vpp) + "".join("%13.2f" % x[0] for x in r))


def duty():
    print("Duty pot, 1 kHz:   code   duty")
    codes = (100, 256, 511, 767, 850, 920, 1000)
    for c, r in zip(codes, many(lambda c: square(1e3, PWM=c), [(c,) for c in codes])):
        print("                  %5d   %s" % (c, "stuck high" if r[2] != r[2] else "%.1f %%" % r[2]))
    print("Square against frequency (code 511):")
    freqs = (1e3, 1e5, 1e6, 2e6)
    for f, r in zip(freqs, many(lambda f: square(f), [(f,) for f in freqs])):
        print("      %6g kHz   %6.2f V .. %5.2f V   duty %.1f %%" % (f / 1e3, r[1], r[0], r[2]))


def symmetry():
    print("Symmetry pot:   code   middle of the square wave")
    codes = (64, 128, 143, 151, 180)
    for c, r in zip(codes, many(lambda c: square(1e3, SYM=c), [(c,) for c in codes])):
        print("               %5d   %+.3f V" % (c, (r[0] + r[1]) / 2))


def clip():
    print("Clipping, 1 kHz sine, voltages in front of the 49 ohm output resistor")
    jobs = [(rail, load, off, vpp) for rail in (14, 13) for load in (1e6, 50)
            for off, vpp in ((0, 17), (0, 19), (0, 21), (6, 8))]
    def one(rail, load, off, vpp):
        k = 1 if load > 1e3 else (load + 49) / load
        r = sine(1e3, RAIL=rail, RL=load, LVL=code_for(vpp), OFS=round((off + 20.4545) / 0.0448769))
        return "  rails %d V  load %-7g  %2d Vpp %+d V  ->  %.2f V .. %.2f V" % (rail, load, vpp, off, r[3] * k, r[2] * k)
    print("\n".join(many(one, jobs)))


def warm_up():
    print("Error at the output after power-up, while C99 (1800 uF) charges")
    times = (4, 6, 8, 10, 12, 24)
    ana = ".tran 5m 25 0 20m uic\n" + "".join(".meas tran b%d find v(bnc) at=%d\n" % (t, t) for t in times)
    r = run(["b%d" % t for t in times], SRC="IDDS 0 F1 DC 1.522m", IC99="IC=0", ANA=ana)
    print("  " + "   ".join("%d s: %+.2f V" % (t, v - r[-1]) for t, v in zip(times, r)))


TESTS = (level, response, duty, symmetry, clip, warm_up)

if __name__ == "__main__":
    for test in TESTS:
        if not sys.argv[1:] or test.__name__ in sys.argv[1:]:
            test()
            print(flush=True)
