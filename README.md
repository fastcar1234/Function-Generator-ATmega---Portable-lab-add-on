# This Code was composed by CLAUDE AI Opus 5.6


# Two-channel function generator for the portable lab

Firmware for the ATmega328PB on the generator board, and a MicroPython module
that lets the lab's Raspberry Pi Pico control it over I2C.

**Status: version 0.1.0.** Everything here was tested on a *simulated* board. It
has not run on real hardware yet. See "What is not tested" below.

| Folder | What is in it |
|---|---|
| `firmware/FunctionGenerator/` | The ATmega program. **All settings are in `config.h`.** |
| `firmware/release/` | The finished `.hex` file, ready to flash |
| `micropython/funcgen.py` | The module for the Pico |
| `micropython/example_*.py` | A first test, and how to add it to the main program |
| `docs/` | Flashing, I2C registers, calibration, circuit analysis |
| `simulation/` | Circuit simulation of an analog channel (ngspice) |
| `tests/` | Automatic tests |

## Quick start

1. Flash the ATmega: [docs/flashing.md](docs/flashing.md)
2. Copy `micropython/funcgen.py` and `micropython/example_simple.py` to the Pico.
3. Run `example_simple.py` from Thonny.
4. Add the module to the main program: copy the four marked steps from
   `micropython/example_master_loop.py`.

```python
import funcgen

generator = funcgen.FunctionGenerator(i2c_main)
generator.begin()

generator.set_channel(1, wave="sine", frequency=1000, amplitude=2.5)
generator.output(1, True)

while True:
    generator.service()     # call this in every round of your loop
```

The generator uses I2C addresses 0x42 (ATmega), 0x25 (U36) and 0x29 (U3). None of
them is used by the lab program version 0.6.0.

**The board needs the Pico to switch on.** The clock and the +/-14 V supplies only
run while U36 pulls the Standby line low, and only the Pico can do that. To test
the board without a Pico, connect the Standby line
(U36 pin 27) to the ground next to it (U36 pin 10).

## Features

Everything below is done in firmware.

| Feature | Details |
|---|---|
| Shapes | Sine, triangle, square, pulse, DC |
| Frequency | Sine 0.28 Hz to 15 MHz in 0.28 Hz steps; triangle, square and pulse to 1 MHz |
| Amplitude | Up to 19 Vpp (high impedance) or 8.8 Vpp (50 ohm). More gain at high frequency to make up for losses |
| Offset, duty, phase | +/-9.5 V, 1 to 85 % (99 % after a small board change), 0 to 360 degrees |
| Load setting | High impedance, 50 ohm or any other value: the voltage you set is the voltage at the load |
| Safe switching | Relays only move while the output is silent |
| All Off button | Hardware interrupt, outputs off within 30 microseconds (relay time not included) |
| Sweep | Linear or logarithmic; up, down, up-down; once or repeating. Two sweeping channels keep their phase |
| Link and Sync | Both channels follow each other; fixed phase between them |
| Burst | Exactly 1 to 65535 cycles, up to 1 MHz, by trigger or repeating |
| FSK and PSK | Jump between two frequencies or phases, 0.2 to 5000 times per second |
| TTL output | On/off, follows channel 1 or 2, also while the normal output is off |
| Presets | 8, kept without power. Short press = next, long press = save |
| Lock | Panel buttons ignored. All Off still works |
| Displays and lights | Shape, frequency, real amplitude and offset, state, limit warning |
| Protection | A channel whose +/-14 V supply fails stays off until you switch it on again. Watchdog, brown-out reset |
| Warm-up | Outputs wait 12 seconds after power-up, until the coupling capacitors are charged |
| Standby and wake | Together with the Pico, outputs off first |
| Self-test | Checks chips, supplies, clock and both DDS channels without sending anything to the outputs |
| Calibration | Gain, offset, duty, symmetry and clock, kept without power |
| USB console | Type commands on a PC, 38400 baud. Type `help` |
| Pico side | Light button = brightness, Menu button = your own function, 50 ohm light, external button and light on J7 |

Only one of sweep, FSK/PSK and burst can run at a time, because they use the same
pins and timers.

## Changing something

1. Most things are a number in `config.h`. The comments explain each one.
2. Run `tests/run_all.sh`. It takes about 20 seconds and needs no hardware.
3. Raise the number in `version.h` and `funcgen.py`, and add a line to
   `CHANGELOG.md`.
4. `make -C firmware release` puts the new `.hex` file in `firmware/release/`.
5. If you add or move an I2C register, also raise `REGISTER_MAP_VERSION` in
   `version.h` and `_MAP_VERSION` in `funcgen.py`. The Pico then refuses to work
   with a firmware that does not fit, instead of doing something strange.

Where to look: `buttons.c` (what a button does), `display.c` (what the displays
show), `leds.c` (what the lights mean), `calc.c` (the maths), `main.c` (the list of
jobs, and how to add your own).

## What is not tested

The simulation runs the real firmware file and checks every message to every chip.
It cannot check the board itself. Please check these on the first real board:

- Output amplitude, offset and duty with a scope, then calibrate.
- "0 degrees" on all shapes: sine on one channel, square on the other, Sync on.
- A burst of 1 cycle at 1 MHz.
- The way up of the displays (`display.c`, line with `0xA1, 0xC8`).
- Building with the Arduino IDE. The normal build uses `make`.

## Credits

Based on "DDS" by Sylvain Bissonnette (2004-2008): the idea of small timed jobs, the
way the DDS chip is programmed, and making a square wave from the DDS triangle and a
comparator. The code itself was written new for this board.
