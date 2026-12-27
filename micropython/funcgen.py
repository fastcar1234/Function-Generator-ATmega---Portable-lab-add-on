# ============================================================================
#  funcgen.py  -  talk to the two-channel function generator over I2C
#
#  For the Raspberry Pi Pico of the portable lab. Copy this file to the Pico,
#  next to your main program, and use it like this:
#
#      import funcgen
#      fg = funcgen.FunctionGenerator(i2c_main)     # the bus you already have
#      fg.begin()                                   # find it, switch it on
#
#      fg.set_channel(1, wave="sine", frequency=1000, amplitude=2.5)
#      fg.output(1, True)
#
#      while True:                                  # your main loop
#          if fg.service():                         # call this again and again
#              ...something changed, redraw your screen...
#
#  UNITS:  frequency in Hz, amplitude in volts peak-to-peak (Vpp), offset in
#          volts, duty in percent, phase in degrees, times in seconds.
#  CHANNELS:  1, 2 or BOTH.
#
#  GOOD TO KNOW
#    * Nothing here waits for long, so your main loop keeps running.
#    * If the generator is unplugged, nothing crashes. The functions return
#      False, fg.connected is False, and service() keeps looking for it.
#    * The buttons on the generator's own panel change the same settings.
#      service() notices that and updates fg.channels.
#    * After the very first power-up the generator needs 12 seconds before an
#      output can come on. You may call output() earlier, it then waits.
#
#  The register numbers are explained in docs/i2c_registers.md.
# ============================================================================

import struct
from time import sleep_ms, ticks_diff, ticks_ms

VERSION = "0.1.0"

# ----------------------------------------------------------------------------
#  SETTINGS YOU MAY WANT TO CHANGE
# ----------------------------------------------------------------------------
GENERATOR_ADDRESS = 0x42    # ATmega (PICO_I2C_ADDRESS in the firmware's config.h)
EXPANDER_ADDRESS = 0x25     # U36: standby switch, Light and Menu buttons
BRIGHTNESS_ADDRESS = 0x29   # U3: brightness of all panel lights

STATUS_EVERY_MS = 100       # how often service() asks "did anything change?"
BUTTONS_EVERY_MS = 20       # how often service() looks at Light and Menu
RECONNECT_EVERY_MS = 1000   # how often it looks for a missing generator

BRIGHTNESS_AT_START = 60            # percent
BRIGHTNESS_STEPS = (100, 60, 25, 0) # what the Light button steps through

DEBUG = False               # True = print every problem in the Thonny window

# ----------------------------------------------------------------------------
#  NAMES
# ----------------------------------------------------------------------------
BOTH = 3
WAVES = ("sine", "triangle", "square", "pulse", "dc")
SWEEP_SHAPES = ("up", "down", "updown")
BOARD_STATES = ("warming up", "ready", "going to standby", "standby", "waking up")

ERRORS = ("", "unknown command", "a value was too high or too low and was limited",
          "the generator is in standby", "the +/-14 V supply is missing",
          "that preset is empty", "wrong number", "sweep, hop and burst cannot run "
          "at the same time", "busy, try again")
FAULTS = ((0x01, "channel 1: +/-14 V failed"), (0x02, "channel 2: +/-14 V failed"),
          (0x04, "expander U34 does not answer"), (0x08, "panel (U37) does not answer"),
          (0x10, "saved calibration was damaged"), (0x20, "firmware crashed and restarted"),
          (0x40, "self-test failed"))
SELF_TEST = ((0x01, "U34"), (0x02, "U37"), (0x04, "display switch"), (0x08, "EEPROM"),
             (0x10, "rails channel 1"), (0x20, "rails channel 2"),
             (0x40, "DDS channel 1"), (0x80, "DDS channel 2"))

# ----------------------------------------------------------------------------
#  NUMBERS THAT MUST MATCH THE FIRMWARE (do not change them on their own)
# ----------------------------------------------------------------------------
_DEVICE_ID = 0xF6
_MAP_VERSION = 1

_REG_INFO = 0x00
_REG_STATUS = 0x10
_REG_ACTUAL = 0x20
_REG_CHANNEL = (0x30, 0x40)
_REG_SWEEP = 0x50
_REG_HOP = 0x60
_REG_BURST = 0x80
_REG_CAL = (0x90, 0xA0)
_REG_CLOCK_TRIM = 0xB0
_REG_RAW = (0xC0, 0xC8)
_REG_ARGUMENT = 0xF0

_APPLY, _OUTPUT_ON, _OUTPUT_OFF, _ALL_OFF, _OPTION_SET, _OPTION_CLEAR = 1, 2, 3, 4, 5, 6
_SWEEP_START, _SWEEP_STOP, _BURST_TRIGGER, _PHASE_SYNC = 7, 8, 9, 10
_PRESET_SAVE, _PRESET_RECALL, _STANDBY, _WAKE = 11, 12, 13, 14
_CLEAR_FAULTS, _SELF_TEST, _CAL_SAVE, _CAL_DEFAULTS = 15, 16, 17, 18
_RAW_MODE, _LOAD_DEFAULTS, _RESTART = 19, 20, 21

_LINK, _SYNC, _LOCK, _TTL_ON, _TTL_CH2 = 1, 2, 4, 8, 16

# U36 (MCP23017) registers and pins. Port A is the first byte, port B the second.
_IODIRA, _GPPUA, _GPIOA, _OLATA = 0x00, 0x0C, 0x12, 0x14
_BUTTONS = {"light": 0x0001, "menu": 0x0002, "external": 0x0100}
_LIGHTS = {"light": 0x04, "menu": 0x08, "power": 0x10, "impedance": 0x20, "external": 0x80}
_STANDBY_PIN = 0x40         # LOW = power on. Floating or HIGH = standby.


def _hundredths(value):
    """1234.56 -> 123456. In two parts, because the Pico's decimal numbers
    only have about 7 correct digits."""
    whole = int(value)
    return whole * 100 + int(round((value - whole) * 100))


def _hz(hundredths):
    """123456 -> 1234.56, and 100000 -> 1000 (exact)."""
    if hundredths % 100 == 0:
        return hundredths // 100
    return hundredths / 100


def _limit(value, low, high):
    return low if value < low else high if value > high else value


class FunctionGenerator:

    # ========================================================================
    #  STARTING
    # ========================================================================
    def __init__(self, i2c, address=GENERATOR_ADDRESS,
                 expander=EXPANDER_ADDRESS, brightness=BRIGHTNESS_ADDRESS):
        self._i2c = i2c
        self._address = address
        self._expander = expander
        self._brightness = brightness

        self.connected = False      # does the generator answer?
        self.problem = "not started, call begin()"
        self.firmware = ""          # firmware version, for example "0.1.0"

        # What the generator does now. service() keeps these up to date.
        self.state = ""             # one of BOARD_STATES
        self.outputs = [False, False]    # is output 1 / 2 really on?
        self.limited = [False, False]    # did you ask for more than it can do?
        self.options = 0
        self.sweeping = self.hopping = self.bursting = False
        self.faults = 0
        self.preset = 0
        self.channels = [{}, {}]    # settings, see channel()

        # Functions that you can fill in, for example:  fg.on_button = my_function
        # It gets the name ("light", "menu", "external") and True = pressed.
        # Give back True if you handled "light" yourself.
        self.on_button = None

        self._lights = 0            # which lights on U36 are on
        self._power = False         # do we want the power to be on?
        self._pin_on = False        # is the power switch on?
        self._expander_ok = False
        self._buttons = self._buttons_before = 0
        self._brightness_now = BRIGHTNESS_AT_START
        self._changes = None        # change counter at the last look
        self._sent = 0              # commands sent
        self._done = 0              # commands carried out by the generator
        self._uptime = 0
        self._changed = True
        self._t_status = self._t_buttons = self._t_connect = ticks_ms()

    def begin(self, power=True):
        """Find the generator and switch its power on. True = found.
        Harmless if it is missing: service() keeps looking for it."""
        self._power = power
        self._t_connect = ticks_ms()
        just_powered = self._start_expander()
        self.brightness(self._brightness_now)

        info = self._read(_REG_INFO, 16)
        if info is None:
            self.problem = "no answer from address 0x%02X" % self._address
            return False
        if info[0] != _DEVICE_ID:
            return self._lost("another device uses address 0x%02X" % self._address)
        self.firmware = "%d.%d.%d" % (info[1], info[2], info[3])
        if info[4] != _MAP_VERSION:
            return self._lost("funcgen.py and firmware %s do not fit together"
                              % self.firmware)

        status = self._read(_REG_STATUS, 16)
        if status is None:
            return False
        self._sent = self._done = status[10]
        self._changes = None
        self.connected = True
        self.problem = ""
        self._use_status(status)
        if power and (just_powered or "standby" in self.state):
            self._command(_WAKE)
        return True

    def _start_expander(self):
        """Prepare U36. True = the power was off and is on now. If only the Pico
        was restarted, the generator keeps running and nothing is switched."""
        try:
            now = self._i2c.readfrom_mem(self._expander, _IODIRA, 1)[0]
            latch = self._i2c.readfrom_mem(self._expander, _OLATA, 1)[0]
        except OSError:
            self._expander_ok = False
            self._note("expander U36 does not answer")
            return False
        was_on = not (now & _STANDBY_PIN) and not (latch & _STANDBY_PIN)
        self._expander_ok = True
        self._pin_on = self._power or was_on
        self._write_lights()                                    # levels first ...
        # ... then directions: inputs are the two buttons and all of port B
        # except GPB7, which can only be an output on this chip.
        self._write_expander(_IODIRA, 0x03, 0x7F)
        self._write_expander(_GPPUA, 0x03, 0x7F)                # pull-ups
        return self._pin_on and not was_on

    # ========================================================================
    #  THE MOST USED FUNCTIONS
    # ========================================================================
    def set_channel(self, channel, wave=None, frequency=None, amplitude=None,
                    offset=None, duty=None, phase=None, load=None):
        """Change one or more settings at the same moment. Leave out what should
        stay as it is.

            fg.set_channel(1, wave="square", frequency=50000, amplitude=5)

        wave       "sine", "triangle", "square", "pulse" or "dc"
        frequency  Hz
        amplitude  Vpp (volts from the lowest to the highest point)
        offset     volts
        duty       percent, only used by "pulse"
        phase      degrees, 0 to 360
        load       what is connected, in ohms. 0 = high impedance, such as an
                   oscilloscope. With 50, the volts are the volts across 50 ohm.
        """
        ok = True
        for ch in self._each(channel):
            base = _REG_CHANNEL[ch]
            if frequency is not None:
                ok &= self._write(base, struct.pack("<I", _limit(_hundredths(frequency), 1, 4000000000)))
            if amplitude is not None:
                ok &= self._write(base + 4, struct.pack("<H", _limit(int(round(amplitude * 1000)), 0, 65535)))
            if offset is not None:
                ok &= self._write(base + 6, struct.pack("<h", _limit(int(round(offset * 1000)), -32000, 32000)))
            if duty is not None:
                ok &= self._write(base + 8, struct.pack("<H", _limit(int(round(duty * 10)), 0, 1000)))
            if phase is not None:
                ok &= self._write(base + 10, struct.pack("<H", int(round(phase * 10)) % 3600))
            if wave is not None:
                ok &= self._write(base + 12, bytes([self._index(WAVES, wave)]))
            if load is not None:
                ok &= self._write(base + 14, struct.pack("<H", _limit(int(load), 0, 65535)))
        return bool(ok) and self._command(_APPLY)

    # The same, one setting at a time
    def frequency(self, channel, hz):       return self.set_channel(channel, frequency=hz)
    def amplitude(self, channel, vpp):      return self.set_channel(channel, amplitude=vpp)
    def offset(self, channel, volts):       return self.set_channel(channel, offset=volts)
    def duty(self, channel, percent):       return self.set_channel(channel, duty=percent)
    def phase(self, channel, degrees):      return self.set_channel(channel, phase=degrees)
    def wave(self, channel, name):          return self.set_channel(channel, wave=name)
    def load(self, channel, ohms):          return self.set_channel(channel, load=ohms)

    def output(self, channel, on):
        """Switch an output on or off. The relays need about 20 ms."""
        return self._command(_OUTPUT_ON if on else _OUTPUT_OFF, self._mask(channel))

    def all_off(self):
        """Both outputs off at once, also the TTL output."""
        return self._command(_ALL_OFF)

    def channel(self, channel):
        """The settings of channel 1 or 2, as a dictionary with the same names
        as set_channel(). "real_frequency", "real_amplitude" and "real_offset"
        are what the generator makes right now (sweep, limits)."""
        return self.channels[channel - 1]

    # ========================================================================
    #  LINK, SYNC, LOCK, TTL
    # ========================================================================
    def link(self, on):
        """Both channels get the same settings (phase stays separate)."""
        return self._option(_LINK, on)

    def sync(self, on):
        """Keep the phase between the channels fixed."""
        return self._option(_SYNC, on)

    def align_phase(self):
        """Start both waves again at the same moment, once."""
        return self._command(_PHASE_SYNC)

    def lock(self, on):
        """Ignore the generator's own buttons. All Off always works."""
        return self._option(_LOCK, on)

    def ttl(self, on, channel=1):
        """0 V / 5 V square on the TTL connector, with the frequency of a channel."""
        ok = self._option(_TTL_CH2, channel == 2)
        return self._option(_TTL_ON, on) and ok

    def is_linked(self):    return bool(self.options & _LINK)
    def is_synced(self):    return bool(self.options & _SYNC)
    def is_locked(self):    return bool(self.options & _LOCK)
    def is_ttl_on(self):    return bool(self.options & _TTL_ON)

    # ========================================================================
    #  SWEEP, HOP (FSK / PSK), BURST       (only one of the three at a time)
    # ========================================================================
    def sweep(self, start, stop, seconds, channel=1, logarithmic=False,
              shape="up", repeat=True):
        """Move the frequency from start to stop (Hz) in so many seconds.
        shape: "up", "down" or "updown". Stop with sweep_stop()."""
        data = struct.pack("<IIIBBBB", _hundredths(start), _hundredths(stop),
                           int(seconds * 1000), self._mask(channel), bool(logarithmic),
                           self._index(SWEEP_SHAPES, shape), bool(repeat))
        return (self._write(_REG_SWEEP, data) and self._command(_APPLY)
                and self._command(_SWEEP_START))

    def sweep_stop(self):
        return self._command(_SWEEP_STOP)

    def fsk(self, channel, other_frequency, rate):
        """Jump between the channel's frequency and other_frequency, "rate"
        times per second (0.2 to 5000). Stop with hop_stop()."""
        return self._hop(1, channel, rate, _hundredths(other_frequency), None)

    def psk(self, channel, other_phase, rate):
        """Jump between the channel's phase and other_phase (degrees)."""
        return self._hop(2, channel, rate, None, int(round(other_phase * 10)) % 3600)

    def hop_stop(self):
        return self._write(_REG_HOP, b"\x00") and self._command(_APPLY)

    def _hop(self, mode, channel, rate, frequency, phase):
        ok = self._write(_REG_HOP + 4, struct.pack("<I", _hundredths(rate)))
        for ch in self._each(channel):
            if frequency is not None:
                ok &= self._write(_REG_HOP + 8 + 4 * ch, struct.pack("<I", frequency))
            if phase is not None:
                ok &= self._write(_REG_HOP + 16 + 2 * ch, struct.pack("<H", phase))
        return (bool(ok) and self._write(_REG_HOP, bytes([mode, self._mask(channel)]))
                and self._command(_APPLY))

    def burst(self, channel, cycles, every=0):
        """Make exactly so many cycles (1 to 65535), then silence.
        every = seconds between two starts. 0 = only when you call trigger().
        Works up to 1 MHz. Stop with burst_stop()."""
        data = struct.pack("<BBHI", self._mask(channel), 0, _limit(int(cycles), 1, 65535),
                           int(every * 1000))
        return self._write(_REG_BURST, data) and self._command(_APPLY)

    def trigger(self):
        """Start one burst now."""
        return self._command(_BURST_TRIGGER)

    def burst_stop(self):
        return self._write(_REG_BURST, b"\x00") and self._command(_APPLY)

    # ========================================================================
    #  PRESETS (kept in the generator, also without power)
    # ========================================================================
    def save_preset(self, number):          # 1 to 8
        return self._command(_PRESET_SAVE, number)

    def recall_preset(self, number):        # switches both outputs off first
        return self._command(_PRESET_RECALL, number)

    def load_defaults(self):
        return self._command(_LOAD_DEFAULTS)

    # ========================================================================
    #  POWER, LIGHTS AND THE BUTTONS THAT BELONG TO THE PICO
    # ========================================================================
    def standby(self):
        """Switch off gently. service() cuts the power once the outputs are off."""
        self._power = False
        return self._command(_STANDBY)

    def wake(self):
        """Switch on again. The outputs can come on after about 2 seconds."""
        self._power = self._pin_on = True
        self._write_lights()
        return self._command(_WAKE)

    def brightness(self, percent):
        """Brightness of all lights on the panel, 0 to 100."""
        self._brightness_now = _limit(percent, 0, 100)
        code = int(self._brightness_now * 127 / 100)
        try:
            # First: "do not write into the chip's permanent memory", which
            # would wear out.
            self._i2c.writeto_mem(self._brightness, 0x02, b"\x80")
            self._i2c.writeto_mem(self._brightness, 0x00, bytes([code]))
            return True
        except OSError:
            self._note("brightness chip U3 does not answer")
            return False

    def light(self, name, on):
        """One light on the panel: "light", "menu", "power", "impedance" or
        "external" (connector J7)."""
        bit = _LIGHTS[name]
        self._lights = self._lights | bit if on else self._lights & ~bit
        return self._write_lights()

    def button(self, name):
        """Is this button held down? "light", "menu" or "external" (J7)."""
        return bool(self._buttons & _BUTTONS[name])

    # ========================================================================
    #  PROBLEMS AND TESTS
    # ========================================================================
    def ready(self):
        """True when outputs can come on at once."""
        return self.connected and self.state == "ready" and not self._waiting()

    def fault_list(self):
        """All problems in plain words. An empty list is good."""
        words = [text for bit, text in FAULTS if self.faults & bit]
        if self.problem:
            words.insert(0, self.problem)
        return words

    def last_error(self):
        """Why the last command was not done as asked. "" = all is well."""
        self.wait_done()
        status = self._read(_REG_STATUS, 16)
        if status is None:
            return self.problem
        return ERRORS[status[11]] if status[11] < len(ERRORS) else "error %d" % status[11]

    def clear_faults(self):
        return self._command(_CLEAR_FAULTS)

    def self_test(self):
        """Test the generator (both outputs must be off). Takes 0.2 s. Returns
        a dictionary: {"passed": True, "U34": True, ..., "hz": (100000, 100000)}"""
        if not self._command(_SELF_TEST) or not self.wait_done(500):
            return {"passed": False}
        info = self._read(_REG_INFO, 16)
        if info is None or self.last_error():
            return {"passed": False}
        bits, hz1, hz2 = struct.unpack("<HII", info[6:16])
        result = {name: bool(bits & bit) for bit, name in SELF_TEST}
        result["passed"] = bits == 0xFF
        result["hz"] = (hz1, hz2)
        return result

    def restart(self):
        """Restart the generator's processor. Outputs go off."""
        return self._command(_RESTART, 0xB0)

    # ========================================================================
    #  CALIBRATION        (docs/calibration.md explains how, step by step)
    # ========================================================================
    def calibration(self, channel):
        """The six correction numbers of one channel."""
        self.wait_done()                # changes sent just before count too
        data = self._read(_REG_CAL[channel - 1], 12)
        if data is None:
            return None
        names = ("gain_sine", "gain_square", "offset_trim", "duty_trim", "duty_span", "symmetry")
        return dict(zip(names, struct.unpack("<HHhhHH", data)))

    def set_calibration(self, channel, **values):
        """For example set_calibration(1, symmetry=140). Used at once, but only
        kept without power after save_calibration()."""
        cal = self.calibration(channel)
        if cal is None:
            return False
        for name in values:
            if name not in cal:
                raise ValueError("unknown calibration value: " + name)
        cal.update(values)
        data = struct.pack("<HHhhHH", cal["gain_sine"], cal["gain_square"], cal["offset_trim"],
                           cal["duty_trim"], cal["duty_span"], cal["symmetry"])
        return self._write(_REG_CAL[channel - 1], data) and self._command(_APPLY)

    def calibrate_amplitude(self, channel, measured_vpp):
        """Set a wave, measure it, type in what you measured."""
        self.wait_done()
        self.refresh()
        now = self.channel(channel)
        cal = self.calibration(channel)
        if cal is None or not now or not now["real_amplitude"]:
            return False
        name = "gain_square" if now["wave"] in ("square", "pulse") else "gain_sine"
        value = int(round(cal[name] * measured_vpp / now["real_amplitude"]))
        return self.set_calibration(channel, **{name: value})

    def calibrate_offset(self, channel, measured_volts):
        self.wait_done()
        self.refresh()
        cal = self.calibration(channel)
        if cal is None or not self.channel(channel):
            return False
        now = self.channel(channel)
        wrong = measured_volts - now["real_offset"]
        if now["load"]:                       # the trim counts before the 49 ohm
            wrong = wrong * (now["load"] + 49) / now["load"]
        return self.set_calibration(channel, offset_trim=cal["offset_trim"] - int(round(wrong * 1000)))

    def calibrate_clock(self, set_hz, measured_hz):
        """For example calibrate_clock(10000000, 10000085)."""
        self.wait_done()
        data = self._read(_REG_CLOCK_TRIM, 4)
        if data is None:
            return False
        ppb = struct.unpack("<i", data)[0] + int(round((measured_hz - set_hz) / set_hz * 1e9))
        return self._write(_REG_CLOCK_TRIM, struct.pack("<i", ppb)) and self._command(_APPLY)

    def save_calibration(self):
        return self._command(_CAL_SAVE)

    def default_calibration(self):
        return self._command(_CAL_DEFAULTS)

    def raw(self, channel, level, offset, pwm, symmetry):
        """For tests only: send these numbers straight to the four digital pots.
        Ends with raw_stop()."""
        mask = 0
        for ch in self._each(channel):
            mask |= 1 << ch
        ok = self._command(_RAW_MODE, mask)
        for ch in self._each(channel):
            ok &= self._write(_REG_RAW[ch], struct.pack("<HHHH", level, offset, pwm, symmetry))
        return bool(ok) and self._command(_APPLY)

    def raw_stop(self):
        return self._command(_RAW_MODE, 0)

    # ========================================================================
    #  THE BACKGROUND WORK
    # ========================================================================
    def service(self):
        """Call this in every round of your main loop. It returns at once if
        there is nothing to do. True = something changed since the last call."""
        now = ticks_ms()

        if not self.connected:
            if ticks_diff(now, self._t_connect) >= RECONNECT_EVERY_MS:
                self.begin(self._power)
        elif ticks_diff(now, self._t_status) >= STATUS_EVERY_MS:
            self._t_status = now
            self.refresh()

        if self._expander_ok and ticks_diff(now, self._t_buttons) >= BUTTONS_EVERY_MS:
            self._t_buttons = now
            self._read_buttons()

        changed, self._changed = self._changed, False
        return changed

    def refresh(self):
        """Read the status now. service() does this for you."""
        status = self._read(_REG_STATUS, 16)
        if status is None:
            return False
        self._use_status(status)
        return True

    def run_for(self, ms):
        """For small scripts without a main loop: wait, but keep working."""
        start = ticks_ms()
        while ticks_diff(ticks_ms(), start) < ms:
            self.service()
            sleep_ms(5)

    def wait_ready(self, timeout_ms=20000):
        """For small scripts: wait until the outputs can come on."""
        start = ticks_ms()
        while not self.ready():
            if ticks_diff(ticks_ms(), start) > timeout_ms:
                return False
            self.run_for(50)
        return True

    def wait_done(self, timeout_ms=200):
        """Wait until the generator has carried out everything sent so far.
        Normally 5 to 30 ms. You rarely need this."""
        start = ticks_ms()
        while self._waiting():
            if ticks_diff(ticks_ms(), start) > timeout_ms:
                return False
            sleep_ms(3)
            if not self.refresh():
                return False
        return True

    # ------------------------------------------------------------------------
    #  From here on: helpers that you do not call yourself
    # ------------------------------------------------------------------------
    def _use_status(self, s):
        uptime = s[14] | s[15] << 8
        if uptime < self._uptime and self._uptime < 65000:
            # The generator was restarted: its settings are the default ones and
            # its power switch may need a wake-up.
            self._sent = s[10]
            self._changes = None
            self._note("the generator has restarted")
        self._uptime = uptime
        self._done = s[10]

        self.state = BOARD_STATES[s[0]] if s[0] < len(BOARD_STATES) else "?"
        self.sweeping = bool(s[1] & 0x01)
        self.hopping = bool(s[1] & 0x02)
        self.bursting = bool(s[1] & 0x0C)
        self.outputs[0] = bool(s[2] & 0x01)
        self.outputs[1] = bool(s[2] & 0x02)
        self.options = s[3]
        self.limited[0] = bool(s[4] & 1)
        self.limited[1] = bool(s[4] & 2)
        self.faults = s[6] | s[7] << 8
        self.preset = s[13]

        if s[8] != self._changes:                       # something is different
            if self._read_channels():
                self._changes = s[8]
                self._changed = True
        elif self.sweeping:
            self._read_actual()

        # Power off only after the generator says that it is asleep
        if self._pin_on and not self._power and self.state == "standby":
            self._pin_on = False
            self._write_lights()

    def _read_channels(self):
        for ch in (0, 1):
            data = self._read(_REG_CHANNEL[ch], 16)
            if data is None:
                return False
            hz, vpp, volts, duty, phase, wave, _, load = struct.unpack("<IHhHHBBH", data)
            c = self.channels[ch]
            c["wave"] = WAVES[wave] if wave < len(WAVES) else "?"
            c["frequency"] = _hz(hz)
            c["amplitude"] = vpp / 1000
            c["offset"] = volts / 1000
            c["duty"] = duty / 10
            c["phase"] = phase / 10
            c["load"] = load
        # The "50 ohm" light on the panel follows the settings
        loaded = any(c["load"] for c in self.channels)
        if loaded != bool(self._lights & _LIGHTS["impedance"]):
            self.light("impedance", loaded)
        return self._read_actual()

    def _read_actual(self):
        data = self._read(_REG_ACTUAL, 16)
        if data is None:
            return False
        for ch in (0, 1):
            hz, vpp, volts = struct.unpack("<IHh", data[ch * 8:ch * 8 + 8])
            c = self.channels[ch]
            c["real_frequency"] = _hz(hz)
            c["real_amplitude"] = vpp / 1000
            c["real_offset"] = volts / 1000
        return True

    def _read_buttons(self):
        try:
            data = self._i2c.readfrom_mem(self._expander, _GPIOA, 2)
        except OSError:
            self._expander_ok = False
            self._note("expander U36 does not answer")
            return
        now = ~(data[0] | data[1] << 8) & 0x0103            # pressed = low
        steady = now == self._buttons_before
        self._buttons_before = now
        if not steady or now == self._buttons:              # two equal readings
            return
        moved = now ^ self._buttons
        self._buttons = now
        for name in _BUTTONS:
            bit = _BUTTONS[name]
            if moved & bit:
                pressed = bool(now & bit)
                handled = self.on_button(name, pressed) if self.on_button else False
                if name == "light" and pressed and not handled:
                    self._next_brightness()
                self._changed = True

    def _next_brightness(self):
        for step in BRIGHTNESS_STEPS:
            if step < self._brightness_now:
                return self.brightness(step)
        return self.brightness(BRIGHTNESS_STEPS[0])

    def _write_lights(self):
        """Lights are on when their pin is LOW. The power switch is in the same
        byte: LOW = on."""
        a = ~self._lights & 0xFF & ~_STANDBY_PIN
        if not self._pin_on:
            a |= _STANDBY_PIN
        return self._write_expander(_OLATA, a, 0x00)

    def _write_expander(self, register, a, b):
        if not self._expander_ok:
            return False
        try:
            self._i2c.writeto_mem(self._expander, register, bytes([a, b]))
            return True
        except OSError:
            self._expander_ok = False
            self._note("expander U36 does not answer")
            return False

    def _option(self, bit, on):
        return self._command(_OPTION_SET if on else _OPTION_CLEAR, bit)

    def _waiting(self):
        """How many commands has the generator not carried out yet?"""
        count = (self._sent - self._done) & 0xFF
        if count > 8:                       # impossible: it was restarted
            self._sent = self._done
            return 0
        return count

    def _command(self, number, argument=0):
        # The generator can remember 7 commands. If you are faster than it is,
        # wait a moment.
        if self._waiting() >= 6 and not self.wait_done(200):
            self._sent = self._done
        if not self._write(_REG_ARGUMENT, bytes([argument, number])):
            return False
        self._sent = (self._sent + 1) & 0xFF
        return True

    def _write(self, register, data):
        try:
            self._i2c.writeto_mem(self._address, register, data)
            return True
        except OSError:
            return self._lost("no answer from address 0x%02X" % self._address)

    def _read(self, register, count):
        try:
            return self._i2c.readfrom_mem(self._address, register, count)
        except OSError:
            self._lost("no answer from address 0x%02X" % self._address)
            return None

    def _lost(self, why):
        if self.connected or self.problem != why:
            self._changed = True
            self._note(why)
        self.connected = False
        self.problem = why
        self.outputs[0] = self.outputs[1] = False
        return False

    def _note(self, text):
        if DEBUG:
            print("function generator:", text)

    @staticmethod
    def _index(names, name):
        if name not in names:
            raise ValueError('"%s" is not one of %s' % (name, names))
        return names.index(name)

    @staticmethod
    def _mask(channel):
        if channel not in (1, 2, BOTH):
            raise ValueError("channel must be 1, 2 or funcgen.BOTH")
        return channel

    @staticmethod
    def _each(channel):
        return (0, 1) if channel == BOTH else (FunctionGenerator._mask(channel) - 1,)
