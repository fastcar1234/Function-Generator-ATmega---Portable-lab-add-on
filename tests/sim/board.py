"""board.py - start the simulated board and talk to it from Python tests."""
import json
import os
import re
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ELF = os.path.join(ROOT, "firmware", "build", "FunctionGenerator.elf")
SIM = os.path.join(ROOT, "tests", "build", "fgsim")

POWER_ON = 1        # reset causes, see MCUSR in the ATmega datasheet
EXTERNAL = 2        # a reset without a power cut: no 12 s warm-up

# Panel buttons: bits of port A * 256 + port B of U34
BUTTON = {"ch1_wave": 0x01, "ch2_wave": 0x02, "sweep": 0x04, "link": 0x08,
          "sync": 0x10, "preset": 0x20, "lock": 0x40, "ch1": 0x80, "ch2": 0x8000}


class Board:
    def __init__(self, cause=EXTERNAL, eeprom="", elf=ELF):
        self.p = subprocess.Popen([SIM, elf, eeprom, str(cause)], text=True,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        line = " "
        while line and line.strip() != "ready":     # simavr prints a few lines first
            line = self.p.stdout.readline()
        assert line, "the simulator did not start"

    def ask(self, text):
        self.p.stdin.write(text + "\n")
        self.p.stdin.flush()
        answer = self.p.stdout.readline().strip()
        if answer in ("CRASH", ""):
            if self.p.poll() is not None or answer == "CRASH":
                raise RuntimeError("the simulated firmware crashed")
        return answer

    def close(self):
        self.p.stdin.close()
        self.p.wait()

    # --- time and things a person does ------------------------------------
    def run(self, ms):
        self.ask("run %f" % ms)

    def press(self, name, ms=80):
        self.ask("buttons %d" % BUTTON[name])
        self.run(ms)
        self.ask("buttons 0")
        self.run(80)

    def console(self, text, ms=60):
        self.ask("uart " + text)
        self.run(ms)
        return self.ask("uartout").replace("~", "\n")

    # --- looking inside ----------------------------------------------------
    def state(self):
        return json.loads(self.ask("state"))

    def log(self):
        rows = []
        for item in self.ask("log").split("|"):
            if item:
                t, text = item.split(" ", 1)
                rows.append((float(t), text))
        return rows

    def scope(self, step_us, count):
        rows = [r.split(",") for r in self.ask("scope %f %d" % (step_us, count)).split()]
        return [float(r[0]) for r in rows], [float(r[1]) for r in rows]

    def oled(self, which):
        """The dots of one display as 32 text lines."""
        raw = bytes.fromhex(self.ask("oled %d" % which))
        return ["".join("#" if raw[(y // 8) * 128 + x] >> (y % 8) & 1 else "."
                        for x in range(128)) for y in range(32)]

    def oled_text(self, which):
        """Read the letters on one display: [top line, big line, bottom line]."""
        with open(os.path.join(ROOT, "firmware", "FunctionGenerator", "font5x7.h")) as f:
            table = f.read().split("{", 1)[1]
        dots = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}\b", table)]
        letters = {tuple(dots[i:i + 5]): chr(32 + i // 5) for i in range(0, len(dots) - 4, 5)}
        rows = self.oled(which)

        def word(top, left, count, size):
            text = ""
            for n in range(count):
                x0 = left + n * 6 * size
                glyph = tuple(sum((rows[top + y * size][x0 + c * size] == "#") << y
                                  for y in range(8)) for c in range(5))
                text += letters.get(glyph, "~")
            return text.rstrip()
        return [word(0, 0, 21, 1), word(8, 4, 10, 2), word(24, 0, 21, 1)]

    # --- the I2C link, as the Pico uses it ------------------------------------
    def write(self, address, data):
        return self.ask("w %d %s" % (address, bytes(data).hex() or "-"))

    def read(self, address, count):
        answer = self.ask("r %d %d" % (address, count))
        if answer in ("nak", "stuck"):
            raise OSError(answer)
        return bytes.fromhex(answer)

    def leds(self):
        """Names of all lights that are on."""
        s = self.state()
        a, b = s["u34"][2], s["u37"][2]
        names = {0x04: "ch1", 0x08: "ch2", 0x10: "all_off", 0x20: "limit1", 0x40: "limit2"}
        names2 = {0x01: "ch1_wave", 0x02: "sweep", 0x04: "link", 0x08: "sync",
                  0x10: "ch2_wave", 0x20: "preset", 0x40: "lock"}
        return {n for bit, n in names.items() if not a & bit} | \
               {n for bit, n in names2.items() if not b & bit}
