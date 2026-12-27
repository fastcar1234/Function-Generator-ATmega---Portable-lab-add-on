# Runs inside MicroPython, see run.py. The I2C bus below is not real: messages to
# the ATmega go to the simulated board, U36 and U3 are imitated here.
import json
import sys
import time

import funcgen

def ask(text):
    print("@" + text)
    return sys.stdin.readline().strip()

# --- A clock that only moves when the simulated board moves ---------------------
clock = [0]
def sleep(ms):
    clock[0] += ms
    ask("run %d" % ms)
funcgen.ticks_ms = lambda: clock[0]
funcgen.sleep_ms = sleep


class FakeBus:
    def __init__(self):
        self.u36 = bytearray(0x16)
        self.u36[0] = self.u36[1] = 0xFF
        self.pressed = 0
        self.wiper = self.control = None
        self.missing = set()
        self.messages = 0
        self.power = None
        self.update_power()

    def update_power(self):                       # GPA6 low = clock and rails on
        on = not (self.u36[0] & 0x40) and not (self.u36[0x14] & 0x40)
        if on != self.power:
            self.power = on
            ask("clock %d 0" % on); ask("rail 0 %d" % on); ask("rail 1 %d" % on)

    def writeto_mem(self, address, register, data):
        self.messages += 1
        if address in self.missing: raise OSError(5)
        if address == 0x25:
            for i, v in enumerate(data): self.u36[register + i] = v
            self.update_power()
        elif address == 0x29:
            if register == 0: assert self.control == 0x80, "would wear out U3"; self.wiper = data[0]
            else: self.control = data[0]
        elif ask("w %d %02x%s" % (address, register, "".join("%02x" % b for b in data))) != "ok":
            raise OSError(5)

    def readfrom_mem(self, address, register, count):
        self.messages += 1
        if address in self.missing: raise OSError(5)
        if address == 0x25:
            if register == 0x12:
                word = ~self.pressed & 0xFFFF
                return bytes([word & 0xFF, word >> 8])[:count]
            return bytes(self.u36[register:register + count])
        if ask("w %d %02x" % (address, register)) != "ok": raise OSError(5)
        text = ask("r %d %d" % (address, count))
        if text in ("nak", "stuck"): raise OSError(5)
        return bytes(int(text[i:i + 2], 16) for i in range(0, len(text), 2))

def state():
    return json.loads(ask("state"))

def near(a, b, tol):
    assert abs(a - b) <= tol, "%s is not %s" % (a, b)

def start(cold=False):
    ask("new cold" if cold else "new")
    bus = FakeBus()
    sleep(300)
    fg = funcgen.FunctionGenerator(bus)
    return bus, fg


def test_cold_start():
    bus, fg = start(cold=True)
    assert fg.begin() and fg.connected and fg.firmware == "0.1.0" and bus.power
    assert fg.state == "warming up"
    fg.set_channel(1, wave="sine", frequency=1000, amplitude=2.5)
    fg.output(1, True)
    assert fg.wait_ready() and 11000 < clock[0] < 14000
    fg.run_for(300)
    assert fg.outputs == [True, False] and state()["ch"][0]["out"] == 1
    assert fg.fault_list() == [], fg.fault_list()

def ready():
    bus, fg = start()
    assert fg.begin() and fg.wait_ready(3000)
    fg.run_for(200); fg.service()
    return bus, fg

def test_settings():
    bus, fg = ready()
    fg.set_channel(1, wave="pulse", frequency=2500.25, amplitude=3.3, offset=-1.5, duty=30, phase=90, load=50)
    fg.set_channel(2, wave="triangle", frequency=123456)
    fg.run_for(200)
    c = fg.channel(1)
    assert c["wave"] == "pulse" and c["load"] == 50
    for name, value in (("frequency", 2500.25), ("amplitude", 3.3), ("offset", -1.5), ("duty", 30), ("phase", 90)):
        near(c[name], value, 0.001)
    near(c["real_amplitude"], 3.3, 0.05)
    assert fg.channel(2)["frequency"] == 123456 and fg.channel(2)["wave"] == "triangle"
    assert not bus.u36[0x14] & 0x20, "50 ohm light"
    fg.frequency(1, 14999999); fg.wave(1, "sine"); fg.run_for(150)
    near(state()["ch"][0]["f0"] * 75e6 / 2 ** 28, 14999999, 0.2) if fg.channel(1)["frequency"] == 14999999 else None
    fg.set_channel(1, wave="sine", frequency=14999999); fg.run_for(150)
    assert fg.channel(1)["frequency"] == 14999999
    fg.frequency(1, 99e6); assert "limited" in fg.last_error()
    for wrong in (lambda: fg.wave(1, "banana"), lambda: fg.output(3.5, True), lambda: fg.output(0, True)):
        try: wrong()
        except ValueError: pass
        else: assert False, "a wrong name must give a clear error"

def test_change_is_reported():
    bus, fg = ready()
    for _ in range(50): assert not fg.service(); sleep(5)
    ask("buttons 1"); sleep(80); ask("buttons 0"); sleep(80)      # Waveform Ch1 on the panel
    seen = False
    for _ in range(50): seen = fg.service() or seen; sleep(5)
    assert seen and fg.channel(1)["wave"] == "triangle"

def test_options_and_modes():
    bus, fg = ready()
    fg.output(funcgen.BOTH, True); fg.link(True); fg.sync(True); fg.ttl(True, 2); fg.lock(True); fg.run_for(200)
    assert fg.is_linked() and fg.is_synced() and fg.is_ttl_on() and fg.is_locked() and fg.outputs == [True, True]
    fg.link(False); fg.sweep(100, 1000, 1.0, 1, logarithmic=True); fg.run_for(500)
    assert fg.sweeping; near(fg.channel(1)["real_frequency"], 316, 90)
    fg.fsk(1, 2000, 10); assert "same time" in fg.last_error()
    fg.sweep_stop(); fg.fsk(1, 2000, 10); fg.run_for(200); assert fg.hopping
    fg.psk(1, 180, 50); fg.run_for(200); assert fg.hopping
    fg.hop_stop(); fg.burst(1, 5); fg.run_for(100); ask("log")
    fg.trigger(); fg.run_for(100)
    text = [t for t in ask("log").split("|") if "STOP ch1" in t]
    assert len(text) == 1 and 5 <= float(text[0].split("turns=")[1].split()[0]) < 5.4, text
    fg.burst_stop(); fg.all_off(); fg.run_for(150); assert fg.outputs == [False, False] and not fg.is_ttl_on()

def test_many_commands():
    bus, fg = ready()
    for i in range(40): assert fg.frequency(1, 1000 + i)
    fg.wait_done(); fg.refresh(); assert fg.channel(1)["frequency"] == 1039
    for i in range(300): fg.phase(2, i)                            # the counter goes round
    fg.wait_done(); fg.refresh(); near(fg.channel(2)["phase"], 299, 0.01)

def test_presets_and_calibration():
    bus, fg = ready()
    fg.set_channel(1, frequency=4321, amplitude=5); fg.save_preset(2); fg.run_for(800)
    fg.load_defaults(); fg.run_for(200); assert fg.channel(1)["frequency"] == 1000
    fg.recall_preset(2); fg.run_for(200); assert fg.channel(1)["frequency"] == 4321 and fg.preset == 2
    fg.recall_preset(7); assert "empty" in fg.last_error()
    fg.output(1, True); fg.run_for(100)
    before = state()["ch"][0]
    real = fg.channel(1)["real_amplitude"]
    assert fg.calibrate_amplitude(1, real * 1.05)                  # it was 5 % too big
    near(fg.calibration(1)["gain_sine"], 1050, 1); fg.wait_done()
    assert state()["ch"][0]["level"] < before["level"]
    assert fg.calibrate_offset(1, 0.2); near(fg.calibration(1)["offset_trim"], -200, 2)
    assert fg.calibrate_clock(10000000, 10000100)
    fg.wait_done(); near(state()["ch"][0]["f0"] * 75e6 * 1.00001 / 2 ** 28, 4321, 0.15)
    fg.default_calibration(); fg.wait_done(); fg.run_for(50); assert fg.calibration(1)["gain_sine"] == 1000

def test_self_test():
    bus, fg = ready()
    r = fg.self_test(); assert r["passed"] and abs(r["hz"][0] - 100000) < 50, r
    fg.output(1, True); fg.run_for(100); assert not fg.self_test()["passed"]

def test_standby():
    bus, fg = ready(); fg.output(1, True); fg.run_for(100)
    fg.standby(); fg.service(); assert bus.power, "power off too early"
    fg.run_for(400); assert not bus.power and fg.state == "standby" and state()["ch"][0]["out"] == 0
    fg.output(1, True); assert "standby" in fg.last_error()
    fg.wake(); fg.output(1, True); assert bus.power; fg.run_for(500); assert not fg.outputs[0]
    fg.run_for(2000); assert fg.outputs[0] and fg.fault_list() == [], fg.fault_list()

def test_only_the_pico_restarts():
    bus, fg = ready(); fg.output(1, True); fg.frequency(1, 777); fg.run_for(200); ask("log")
    again = funcgen.FunctionGenerator(bus); assert again.begin()
    again.run_for(300)
    assert again.outputs[0] and again.channel(1)["frequency"] == 777
    assert not any("OUT" in t for t in ask("log").split("|")), "the output must stay on"

def test_generator_restarts():
    bus, fg = ready(); fg.output(1, True); fg.frequency(1, 777); fg.run_for(1500)
    fg.restart(); fg.run_for(4000)
    assert fg.connected and fg.outputs == [False, False] and fg.channel(1)["frequency"] == 1000
    assert "restarted" in fg.fault_list()[0]; fg.clear_faults(); fg.output(1, True); fg.run_for(300)
    assert fg.outputs[0] and fg.fault_list() == []

def test_missing():
    bus, fg = start(); bus.missing = {0x42, 0x25, 0x29}
    assert not fg.begin() and not fg.connected and not fg.output(1, True) and not fg.self_test()["passed"]
    assert fg.frequency(1, 5) is False and fg.calibration(1) is None
    before = bus.messages
    for _ in range(200): fg.service(); sleep(5)
    assert bus.messages - before < 20, "must not flood the bus while it is missing"
    bus.missing = set(); fg.run_for(3500); assert fg.connected and fg.ready() and bus.power, fg.state
    bus.missing = {0x42}; seen = False
    for _ in range(60): seen = fg.service() or seen; sleep(5)
    assert seen and not fg.connected and "no answer" in fg.fault_list()[0]

def test_panel_buttons_and_lights():
    bus, fg = ready(); near(bus.wiper, 60 * 1.27, 1)
    heard = []
    fg.on_button = lambda name, pressed: heard.append((name, pressed))
    for mask in (1, 2, 0x100):
        bus.pressed = mask; fg.run_for(60); bus.pressed = 0; fg.run_for(60)
    assert heard == [(n, p) for n in ("light", "menu", "external") for p in (True, False)], heard
    near(bus.wiper, 25 * 1.27, 1)                                    # one step darker
    fg.light("menu", True); assert not bus.u36[0x14] & 8 and bus.power
    fg.light("menu", False); assert bus.u36[0x14] & 8 and bus.power

def test_bus_load():
    bus, fg = ready(); before = bus.messages
    for _ in range(1000): fg.service(); sleep(1)
    print("  in one second service() sends %d short messages" % (bus.messages - before))
    assert bus.messages - before < 80


class StopHere(Exception):
    pass

def test_the_examples():
    """Runs both example files as they are, with a made-up "machine" module."""
    bus, _ = start()
    bus.scan = lambda: [0x25, 0x29, 0x42]
    class Machine:
        Pin = staticmethod(lambda number: number)
        I2C = staticmethod(lambda *a, **k: bus)
    sys.modules["machine"] = Machine
    folder = funcgen.__file__[:funcgen.__file__.rfind("/") + 1]
    with open(folder + "example_simple.py") as f: exec(f.read(), {"__name__": "example"})
    rounds = [0]
    def stop_after_a_while(ms):
        sleep(ms); rounds[0] += 1
        if rounds[0] > 300: raise StopHere
    class Utime: sleep_ms = staticmethod(stop_after_a_while)
    sys.modules["utime"] = Utime
    try:
        with open(folder + "example_master_loop.py") as f: exec(f.read(), {"__name__": "example"})
    except StopHere: pass
    assert rounds[0] > 300


for name in sorted(n for n in globals() if n.startswith("test_")):
    clock[0] = 0
    globals()[name]()
    s = state()
    assert s["errors"] == 0, ask("log")
    print("%-35s ok" % name)
print("all driver tests passed")
