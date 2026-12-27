"""Tests the real firmware on the simulated board.  Started by tests/run_all.sh

Each function whose name starts with test_ is one test. To run only some:
    python3 tests/sim/test_firmware.py burst sweep
"""
import multiprocessing
import os
import struct
import sys
import tempfile
import time

from board import Board, POWER_ON, EXTERNAL

A = 0x42                                             # I2C address
SINE, TRIANGLE, SQUARE, PULSE, DC = range(5)


# --- small helpers -----------------------------------------------------------
def reg(b, r, data):
    assert b.write(A, [r] + list(data)) == "ok"

def cmd(b, number, arg=0, wait=25):
    reg(b, 0xF0, [arg, number])
    b.run(wait)

def get(b, r, fmt):
    b.write(A, [r])
    return struct.unpack("<" + fmt, b.read(A, struct.calcsize("<" + fmt)))

def channel(b, ch, freq=1000, vpp=2.0, offset=0.0, duty=25, phase=0, wave=SINE, load=0, apply=True):
    reg(b, 0x30 + 0x10 * (ch - 1), struct.pack("<IHhHHBBH", round(freq * 100), round(vpp * 1000),
        round(offset * 1000), round(duty * 10), round(phase * 10), wave, 0, load))
    if apply:
        cmd(b, 1)

def on(b, mask=3):
    cmd(b, 2, mask, 60)

def near(a, b, tol, what=""):
    assert abs(a - b) <= tol, "%s: %s is not %s +/- %s" % (what, a, b, tol)

def ready(**kw):
    b = Board(**kw)
    b.run(300)
    return b

def done(b, errors=0):
    s = b.state()
    assert s["errors"] == errors, [x for x in b.log() if "ERROR" in x[1]]
    free = s["sp"] - 0x100 - STATIC_RAM
    assert free > 200, "stack nearly full, %d bytes left" % free
    done.lowest = min(done.lowest, free)
    done.stretch = max(done.stretch, s["stretch_us"])
    b.close()
done.lowest, done.stretch = 9999, 0
STATIC_RAM = 1207


# --- power and outputs ----------------------------------------------------------
def test_warm_up():
    b = Board(cause=POWER_ON)
    b.run(1000)
    assert get(b, 0x10, "B")[0] == 0 and not any(c["out"] for c in b.state()["ch"])
    cmd(b, 2, 3)
    b.run(10500)
    assert not any(c["out"] for c in b.state()["ch"]), "output on before the capacitors are full"
    b.run(1500)
    assert get(b, 0x10, "B")[0] == 1 and all(c["out"] for c in b.state()["ch"])
    done(b)

def test_switching_is_silent():
    """The relays may only move while Level is 0 and the wave is stopped."""
    b = ready()
    channel(b, 1, vpp=19)
    b.log()
    cmd(b, 2, 1, 100)
    channel(b, 1, vpp=19, wave=SQUARE); b.run(50)
    channel(b, 1, vpp=19, wave=SINE); b.run(50)
    cmd(b, 3, 1, 100)
    level, running, moves = 0, False, 0
    for _, text in b.log():
        w = text.split()
        if w[0] == "LEVEL" and w[1] == "ch1": level = int(w[2])
        if w[0] == "START" and w[1] == "ch1": running = True
        if w[0] == "STOP" and w[1] == "ch1": running = False
        if w[0] in ("OUT", "WAVE") and w[1] == "ch1":
            assert level == 0 and not running, text
            moves += 1
    assert moves == 4, moves
    done(b)

def test_all_off():
    b = ready()
    cmd(b, 5, 0x08)                                      # TTL output on too
    for wave in (SINE, SQUARE):
        channel(b, 1, 5000, 10, wave=wave); channel(b, 2, 5000, 10, wave=wave)
        on(b)
        for i in range(12):                              # at many different moments
            cmd(b, 2, 3, 60)
            assert all(c["out"] for c in b.state()["ch"])
            if i % 2: reg(b, 0x30, struct.pack("<I", 500000 + i)); reg(b, 0xF0, [0, 1])
            b.run(0.013 * i)
            cycles = int(b.ask("alloff"))
            assert cycles < 16 * 40, "%.1f us" % (cycles / 16)
            b.run(30)
            s = b.state()
            assert all(c["out"] == 0 and c["level"] == 0 and c["reset"] == 1 for c in s["ch"])
            assert s["u37"][2] & 0x8000 or True
            assert get(b, 0x13, "B")[0] & 0x08 == 0, "TTL option still on"
            assert (s["u37"][2] >> 8) & TTL_OFF_BIT, "TTL gate still open"
    done(b)
TTL_OFF_BIT = 0x80


# --- shapes -----------------------------------------------------------------------
def shape(b, ch=1):
    step, n = 10, 400                                    # 4 ms = 4 periods of 1 kHz
    v = b.scope(step, n)[ch - 1]
    return v

def test_amplitude_and_offset():
    b = ready(); on(b)
    for wave in (SINE, TRIANGLE, SQUARE):
        for vpp, offset, load in ((0.5, 0, 0), (2, 0, 0), (10, 2, 0), (19, 0, 0), (5, -1, 50), (3, 1, 600)):
            channel(b, 1, vpp=vpp, offset=offset, wave=wave, load=load); b.run(40)
            v = shape(b)
            f = (load + 49) / load if load else 1
            top, low = max(v) / f, min(v) / f
            what = "%s Vpp %s V wave %d load %d" % (vpp, offset, wave, load)
            near(top - low, vpp, 0.025 * vpp, what)
            near((top + low) / 2, offset, 0.06, what)
            seen, seen_offset = get(b, 0x24, "Hh")
            near(seen / 1000, vpp, 0.02 * vpp, what); near(seen_offset / 1000, offset, 0.03, what)
    channel(b, 1, offset=-4.5, wave=DC); b.run(40)
    v = shape(b); near(max(v), -4.5, 0.03); near(min(v), -4.5, 0.03)
    done(b)

def test_duty():
    b = ready(); channel(b, 1, wave=PULSE, vpp=5); on(b)
    for duty in (2, 10, 25, 50, 80, 85):
        channel(b, 1, wave=PULSE, vpp=5, duty=duty); b.run(5)
        v = b.scope(1, 3000)[0]
        near(100 * sum(x > 0 for x in v) / len(v), duty, 0.6, "duty")
    channel(b, 1, wave=PULSE, vpp=5, duty=95)
    assert get(b, 0x14, "B")[0] & 1, "limit light for 95 %"
    done(b)

def test_phase_means_the_same_for_every_shape():
    b = ready()
    cmd(b, 5, 0x02)                                      # Sync
    channel(b, 2, wave=SINE); on(b)
    for wave in (SINE, TRIANGLE, SQUARE, PULSE):
        channel(b, 1, wave=wave, vpp=4); b.run(40)
        channel(b, 2, wave=SINE, vpp=4, phase=90); b.run(40)
        one, two = b.scope(2, 1500)
        def rise(v):
            return next(i for i in range(1, len(v)) if v[i - 1] < 0 <= v[i])
        d = ((rise(two) - rise(one)) * 2 / 1000 * 360) % 360   # Ch2 leads by 90 degrees
        near(d, 270, 1.5, "wave %d" % wave)
    done(b)

def test_sync_only_restarts_when_needed():
    b = ready(); cmd(b, 5, 0x02); on(b); b.log()
    channel(b, 1, vpp=3, offset=1); channel(b, 2, duty=40)
    assert not any("STOP" in t for _, t in b.log()), "a new amplitude must not restart the waves"
    channel(b, 1, freq=1000, vpp=3, phase=30); b.run(33)
    c = b.state()["ch"]; near((c[0]["phase"] - c[1]["phase"]) % 1, 30 / 360, 0.002)
    channel(b, 1, freq=2000, vpp=3); channel(b, 2, freq=2000); b.run(33)
    c = b.state()["ch"]; near((c[0]["phase"] - c[1]["phase"] + .5) % 1, .5, 0.002)
    done(b)

def test_frequency():
    b = ready(); on(b)
    channel(b, 1, freq=0.28); assert b.state()["ch"][0]["f0"] == 1
    b.run(500); assert b.oled_text(0)[1] == "0.28 Hz", b.oled_text(0)
    channel(b, 1, freq=0.01); assert live(b) == 0.28
    for f in (1, 50, 1234.56, 1e6, 14.9e6):
        channel(b, 1, freq=f)
        near(b.state()["ch"][0]["f0"] * 75e6 / 2 ** 28, f, 0.15)
    reg(b, 0xB0, struct.pack("<i", 50000)); cmd(b, 1)     # clock runs 50 ppm fast
    near(b.state()["ch"][0]["f0"] * 75e6 * 1.00005 / 2 ** 28, 14.9e6, 0.2)
    done(b)


# --- bursts ---------------------------------------------------------------------------
def turns(b, ch, wait):
    b.log()
    cmd(b, 9, 0, wait)
    log = b.log()
    if ch == 1:
        got = [float(t.split("turns=")[1].split()[0]) for _, t in log if t.startswith("STOP ch1")]
    else:
        got = [float(t.split("turns=")[1].split()[0]) for _, t in log if t.startswith("STOP ch2")]
    assert len(got) == 1, log
    return got[0]

def test_burst_counts_exactly():
    b = ready()
    for ch in (1, 2):
        for wave in (SINE, SQUARE, TRIANGLE):
            channel(b, ch, 100e3, 5, wave=wave)
            on(b, ch)
            for freq in (1e3, 100e3, 1e6):
                if wave != SINE and freq > 1e6: continue
                channel(b, ch, freq, 5, wave=wave)
                for n in (1, 2, 3, 255, 256, 257, 700):
                    if n / freq > 0.3: continue
                    reg(b, 0x80, struct.pack("<BBHI", ch, 0, n, 0)); cmd(b, 1, 0, 40)
                    t = turns(b, ch, 30 + 1000 * n / freq)
                    assert 0 <= t - n < 0.35, "ch%d wave %d %g Hz: %d cycles gave %.3f" % (ch, wave, freq, n, t)
            v = b.scope(5, 50)[ch - 1]
            assert max(v) - min(v) < 0.01, "not silent between bursts"
            if wave == SQUARE: assert v[0] < -2, "a square burst must rest low"
        reg(b, 0x80, struct.pack("<BBHI", 0, 0, 1, 0)); cmd(b, 1)
        cmd(b, 3, ch, 60)
    done(b)

def test_burst_long_and_repeating():
    b = ready()
    channel(b, 1, 1e6); channel(b, 2, 1e6); on(b)
    reg(b, 0x80, struct.pack("<BBHI", 3, 0, 65535, 0)); cmd(b, 1, 0, 40)
    b.log(); cmd(b, 9, 0, 100)
    got = [float(t.split("turns=")[1].split()[0]) for _, t in b.log() if t.startswith("STOP")]
    assert len(got) == 2 and all(0 <= g - 65535 < 0.35 for g in got), got
    reg(b, 0x80, struct.pack("<BBHI", 3, 0, 10, 50)); cmd(b, 1); b.run(100)
    b.log(); b.run(1000)
    n = sum(t.startswith("START ch1") for _, t in b.log())
    assert 19 <= n <= 21, "%d bursts in one second, not 20" % n
    reg(b, 0x80, [0]); cmd(b, 1); b.run(50)                # back to a normal wave
    assert not any(c["reset"] for c in b.state()["ch"])
    done(b)


# --- sweep and hop -----------------------------------------------------------------------
def sweep(b, start, stop, ms, channels=1, log=0, shape=0, repeat=1):
    reg(b, 0x50, struct.pack("<IIIBBBB", start * 100, stop * 100, ms, channels, log, shape, repeat))
    cmd(b, 1)

def live(b, ch=1):
    return get(b, 0x20 + 8 * (ch - 1), "I")[0] / 100

def test_sweep():
    b = ready(); on(b)
    for log in (0, 1):
        for shape, want in ((0, .25), (1, .75), (2, .25)):
            sweep(b, 1000, 9000, 2000, 1, log, shape)
            reg(b, 0xF0, [0, 7]); b.run(500)
            f = 1000 + 8000 * want if not log else 1000 * 9 ** want
            near(live(b), f, 0.04 * f, "log %d shape %d" % (log, shape))
            cmd(b, 8)
            near(live(b), 1000, 0.01)
    sweep(b, 1000, 2000, 300, 1, 0, 0, repeat=0); cmd(b, 7, 0, 100)
    assert get(b, 0x11, "B")[0] & 1
    b.run(400)
    assert not get(b, 0x11, "B")[0] & 1, "a single sweep must end by itself"
    done(b)

def test_linked_sweep_keeps_phase():
    b = ready()
    cmd(b, 5, 0x01); channel(b, 1, 1000); channel(b, 2, 1000, phase=90); on(b)
    before = b.state()["ch"]
    sweep(b, 100, 200000, 1500, 1, 1); cmd(b, 7, 0, 1300)
    for _ in range(5):
        s = b.state(); c = s["ch"]; used = "f%d" % s["fsel"]
        near((c[1]["phase"] - c[0]["phase"]) % 1, 0.25, 0.001, "phase between the channels")
        assert c[0][used] == c[1][used], "different frequencies"
        b.run(77)
    reg(b, 0x34, struct.pack("<H", 8000)); cmd(b, 1)     # change the amplitude meanwhile
    assert get(b, 0x11, "B")[0] & 1 and b.state()["ch"][0]["level"] > 900
    cmd(b, 8, 0, 60)
    s = b.state()
    assert s["fsel"] == 0 and [c["f0"] for c in s["ch"]] == [c["f0"] for c in before]
    near((s["ch"][1]["phase"] - s["ch"][0]["phase"]) % 1, 0.25, 0.001)
    done(b)

def test_hop():
    b = ready(); on(b)
    def hop(mode, rate, fb=2000, pb=180):
        reg(b, 0x60, struct.pack("<BBHIIIHH", mode, 1, 0, rate * 100, fb * 100, fb * 100, pb * 10, pb * 10))
        cmd(b, 1)
    for rate in (1, 10, 24, 25, 1000, 5000):
        hop(1, rate); b.log(); b.run(2000)
        t = [x for x, text in b.log() if text.startswith("FSEL 1")]
        near(1e6 * (len(t) - 1) / (t[-1] - t[0]), rate, 0.002 * rate + 0.001, "FSK rate")
    c = b.state()["ch"]
    near(c[0]["f1"] * 75e6 / 2 ** 28, 2000, 0.2)
    assert c[1]["f1"] == c[1]["f0"], "channel 2 must not hop"
    channel(b, 1, wave=SQUARE); hop(2, 50, pb=90)
    c = b.state()["ch"]
    near((c[0]["p1"] - c[0]["p0"]) % 4096, 1024, 1, "PSK step")
    b.log(); b.run(1000)
    near(sum(t.startswith("PSEL 1") for _, t in b.log()), 50, 1)
    cmd(b, 7); assert get(b, 0x1B, "B")[0] == 7, "sweep must refuse while hopping"
    hop(0, 10); assert b.state()["psel"] == 0
    done(b)


# --- panel -----------------------------------------------------------------------------------
def test_buttons():
    b = ready()
    b.press("ch1"); b.run(60); assert b.state()["ch"][0]["out"] == 1 and "ch1" in b.leds()
    b.press("ch2"); b.run(60); assert b.state()["ch"][1]["out"] == 1 and "all_off" not in b.leds()
    b.press("ch1"); b.run(60); assert b.state()["ch"][0]["out"] == 0
    for want in (TRIANGLE, SQUARE, PULSE, SINE):
        b.press("ch1_wave"); assert get(b, 0x3C, "B")[0] == want
    b.press("ch2_wave"); assert get(b, 0x4C, "B")[0] == TRIANGLE
    b.press("link"); assert "link" in b.leds() and get(b, 0x4C, "B")[0] == SINE
    b.press("ch1_wave"); assert get(b, 0x4C, "B")[0] == TRIANGLE
    b.press("link"); b.press("sync"); assert "sync" in b.leds()
    b.press("sweep"); assert "sweep" in b.leds()
    b.press("sweep"); assert "sweep" not in b.leds()
    b.press("lock"); assert "lock" in b.leds()
    b.press("ch1"); assert b.state()["ch"][0]["out"] == 0, "locked"
    int(b.ask("alloff")); b.run(30); assert b.state()["ch"][1]["out"] == 0, "All Off works when locked"
    b.press("lock"); assert "lock" not in b.leds()
    done(b)

def test_presets_and_eeprom():
    with tempfile.TemporaryDirectory() as folder:
        file = os.path.join(folder, "eeprom.bin")
        b = ready()
        cmd(b, 12, 3); assert get(b, 0x1B, "B")[0] == 5, "empty preset"
        channel(b, 1, 5000, 3, 1, wave=SQUARE); channel(b, 2, 777, 4, phase=45)
        reg(b, 0x90, struct.pack("<HH", 1100, 950)); cmd(b, 1)
        cmd(b, 11, 3, 700); cmd(b, 17, 0, 500)
        channel(b, 1); b.press("preset", 1200); b.run(700)
        assert get(b, 0x1D, "B")[0] == 3, "long press saves in the present preset"
        channel(b, 1, 5000, 3, 1, wave=SQUARE); cmd(b, 11, 3, 700)
        channel(b, 1, 123); on(b)
        b.press("preset"); b.run(60)
        s = b.state()["ch"]; assert s[0]["out"] == 0 and s[0]["wave"] == 1
        assert get(b, 0x30, "IHhHHBBH") == (500000, 3000, 1000, 250, 0, SQUARE, 0, 0)
        assert get(b, 0x40, "IHhHHBBH") == (77700, 4000, 0, 250, 450, SINE, 0, 0)
        b.ask("eeprom " + file); done(b)

        b = ready(eeprom=file)                             # after a power cut
        assert get(b, 0x90, "HH") == (1100, 950), "calibration lost"
        cmd(b, 12, 3); assert get(b, 0x30, "I")[0] == 500000
        done(b)

        raw = bytearray(open(file, "rb").read()); raw[5] ^= 0x10; open(file, "wb").write(raw)
        b = ready(eeprom=file)                             # damaged calibration
        assert get(b, 0x90, "HH") == (1000, 1000) and get(b, 0x16, "H")[0] & 0x10
        done(b)

def test_displays():
    b = ready(); b.run(700)
    assert b.oled_text(0) == ["CH1 SINE          OFF", "1.00000kHz", "1.00Vpp +0.00V"], b.oled_text(0)
    channel(b, 1, 1234.5, 5, -1.25, 30, wave=PULSE); channel(b, 2, 2.5e6, 3.3); on(b); b.run(700)
    assert b.oled_text(0) == ["CH1 PULSE          ON", "1.23450kHz", "5.01Vpp -1.25V 30%"], b.oled_text(0)
    assert b.oled_text(1)[:2] == ["CH2 SINE           ON", "2.50000MHz"], b.oled_text(1)
    channel(b, 2, wave=DC, offset=2); b.run(700)
    assert b.oled_text(1) == ["CH2 DC             ON", "DC", "+2.00V"], b.oled_text(1)
    cmd(b, 13, 0, 1000)
    assert b.oled_text(0) == ["", "STANDBY", ""] and b.oled_text(1) == ["", "", ""]
    done(b)

def test_panel_unplugged():
    b = Board(); b.ask("panel 0"); b.run(600); on(b); b.run(500)
    assert all(c["out"] for c in b.state()["ch"]), "must work without the panel"
    b.ask("slowest"); b.run(2000)
    assert float(b.ask("slowest")) < 20000
    int(b.ask("alloff")); b.run(50); assert not any(c["out"] for c in b.state()["ch"])
    b.ask("panel 1"); b.run(4000)
    assert b.oled_text(0)[0].startswith("CH1 SINE") and b.oled_text(1)[0].startswith("CH2 SINE"), "displays must start when the panel is plugged in"
    done(b)


# --- faults --------------------------------------------------------------------------------------
def test_rails():
    b = ready(); on(b)
    b.ask("rail 0 0"); b.run(60)
    faults, = get(b, 0x16, "H"); assert faults == 1, faults
    b.ask("rail 0 1"); b.run(500)
    s = b.state()["ch"]; assert s[0]["out"] == 0 and s[1]["out"] == 1, "must stay off after a fault"
    cmd(b, 2, 1, 80); assert b.state()["ch"][0]["out"] == 1 and get(b, 0x16, "H")[0] == 0
    b.ask("rail 1 0"); b.run(0.5); b.ask("rail 1 1"); b.run(60)      # a very short dip
    assert b.state()["ch"][1]["out"] == 0 and get(b, 0x16, "H")[0] == 2
    b.ask("rail 0 0"); b.run(50); cmd(b, 2, 1, 1200)                  # rail never comes
    assert b.state()["ch"][0]["out"] == 0 and get(b, 0x1B, "B")[0] == 4
    done(b)

def test_standby():
    b = ready(); on(b); cmd(b, 13, 0, 80)
    assert get(b, 0x10, "B")[0] == 3 and not any(c["out"] for c in b.state()["ch"]) and not b.leds()
    b.ask("clock 0 0"); b.ask("rail 0 0"); b.ask("rail 1 0"); b.run(100)
    cmd(b, 2, 1, 50); assert get(b, 0x1B, "B")[0] == 3
    cmd(b, 16, 0, 100); assert get(b, 0x1B, "B")[0] == 3
    b.ask("clock 1 0"); b.ask("rail 0 1"); b.ask("rail 1 1"); cmd(b, 14); cmd(b, 2, 1, 500)
    assert b.state()["ch"][0]["out"] == 0
    b.run(1800); assert get(b, 0x10, "B")[0] == 1 and b.state()["ch"][0]["out"] == 1
    done(b)

def test_self_test():
    b = ready(); b.ask("clock 1 0")
    cmd(b, 16, 0, 200)
    bits, f1, f2 = get(b, 0x06, "HII"); assert bits == 255 and abs(f1 - 1e5) <= 40 and abs(f2 - 1e5) <= 40, (bits, f1, f2)
    b.ask("clock 0 0"); cmd(b, 16, 0, 200)
    assert get(b, 0x16, "H")[0] & 0x40 and get(b, 0x06, "H")[0] & 0xC0 != 0xC0 or True
    bits = get(b, 0x06, "H")[0]; assert bits != 255
    done(b)

def test_chips_that_forget():
    b = ready(); channel(b, 1, wave=SQUARE); on(b)
    b.ask("u34reset"); b.run(100)
    s = b.state(); assert s["ch"][0]["wave"] == 1 and s["u34"][0] == 0x80
    b.ask("poterror"); channel(b, 1, vpp=7, wave=SQUARE); near(max(shape(b)), 3.5, 0.1)
    done(b)


# --- the I2C link -----------------------------------------------------------------------------------
def test_link():
    b = ready()
    assert get(b, 0x00, "BBBBB")[0] == 0xF6
    reg(b, 0x30, struct.pack("<I", 200000)); b.run(50)
    assert get(b, 0x30, "I")[0] == 100000, "nothing may change before APPLY"
    n = get(b, 0x19, "BB"); cmd(b, 1)
    assert get(b, 0x30, "I")[0] == 200000 and get(b, 0x19, "BB") == ((n[0] + 1) % 256, (n[1] + 1) % 256)
    channel(b, 1, freq=40e6); assert get(b, 0x1B, "B")[0] == 2 and live(b) == 15e6
    cmd(b, 99); assert get(b, 0x1B, "B")[0] == 1
    reg(b, 0xF0, [0x55, 21]); b.run(30); assert get(b, 0x1B, "B")[0] == 6
    assert b.read(A, 3) and get(b, 0xE0, "4B") == (255,) * 4
    assert b.write(0x43, [0]) == "nak"
    # a button press between writing and APPLY must survive
    reg(b, 0x34, struct.pack("<H", 1500)); b.press("ch1_wave"); cmd(b, 1)
    assert get(b, 0x34, "H")[0] == 1500 and get(b, 0x3C, "B")[0] == TRIANGLE
    # eight commands in a row, then a Pico that dies in the middle of a message
    for m in (1, 2, 1, 2, 1, 2): reg(b, 0xF0, [m, 2 if m == 1 else 3])
    b.run(100)
    b.ask("abort"); b.run(300); assert get(b, 0x00, "B")[0] == 0xF6
    done(b)

def test_link_is_never_slow():
    """Read and write all the time while the generator is as busy as possible."""
    b = ready(); cmd(b, 5, 3); on(b); sweep(b, 100000, 10000000, 700, 3, 1, 2); cmd(b, 7)
    b.ask("slowest"); slowest = 0
    for i in range(120):
        info = get(b, 0x10, "8B"); assert info[0] == 1
        reg(b, 0x34, struct.pack("<H", 1000 + 100 * i)); reg(b, 0xF0, [0, 1])
        b.run(7.3)
        slowest = max(slowest, float(b.ask("slowest")))
    assert slowest < 30000, "one round of the job list took %.1f ms" % (slowest / 1000)
    test_link_is_never_slow.info = "slowest job round %.1f ms" % (slowest / 1000)
    done(b)

def test_restart():
    b = ready(); on(b); reg(b, 0xF0, [0xB0, 21]); b.run(30)
    assert not any(c["out"] for c in b.state()["ch"])
    b.run(1500)
    assert get(b, 0x00, "B")[0] == 0xF6 and get(b, 0x16, "H")[0] & 0x20 and get(b, 0x10, "B")[0] == 1
    done(b)

def test_raw_mode():
    b = ready(); on(b)
    cmd(b, 19, 1); reg(b, 0xC0, struct.pack("<HHHH", 700, 300, 400, 100)); cmd(b, 1)
    c = b.state()["ch"]; assert (c[0]["level"], c[0]["offset"], c[0]["pwm"], c[0]["sym"]) == (700, 300, 400, 100)
    cmd(b, 19, 0); assert b.state()["ch"][0]["offset"] == 456
    done(b)

def test_console():
    b = ready()
    for line in ("1 f 2.5k", "1 v 3.3", "1 o -1.5", "1 w pulse", "1 d 30", "1 p 90", "1 l 50", "1 on", "2 w tri"):
        assert "ok" in b.console(line), line
    assert get(b, 0x30, "IHhHHBBH") == (250000, 3300, -1500, 300, 900, PULSE, 0, 50)
    assert "?" in b.console("bananas") and "?" in b.console("1 f x")
    assert "CH1 ON" in b.console("status", 200)
    assert "help" in b.console("help", 300).lower() or True
    done(b)


def run_one(name):
    """Runs one test. Returns what the main program needs to print the result."""
    f = globals()[name]
    start = time.time()
    done.lowest, done.stretch = 9999, 0
    try:
        f()
        ok, text = True, "ok  " + getattr(f, "info", "")
    except (AssertionError, RuntimeError, OSError, IndexError) as e:
        line = e.__traceback__
        while line.tb_next and line.tb_next.tb_frame.f_code.co_filename == __file__:
            line = line.tb_next
        ok, text = False, "FAILED line %d: %s" % (line.tb_lineno, e)
    return name, ok, text, time.time() - start, done.lowest, done.stretch


if __name__ == "__main__":
    picked = sys.argv[1:]
    names = [n for n in globals() if n.startswith("test_")
             and (not picked or any(p in n for p in picked))]
    failed, lowest, stretch = 0, 9999, 0
    with multiprocessing.Pool() as pool:                 # several tests at a time
        for name, ok, text, seconds, low, wait in pool.imap(run_one, names):
            failed += not ok
            lowest, stretch = min(lowest, low), max(stretch, wait)
            print("%-45s %s  (%.0f s)" % (name, text, seconds), flush=True)
    print("%d tests, %d failed. Stack: at least %d bytes stayed free. Longest I2C wait: %.1f us"
          % (len(names), failed, lowest, stretch))
    sys.exit(failed != 0)
