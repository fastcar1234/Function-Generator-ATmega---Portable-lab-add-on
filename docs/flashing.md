# Putting the firmware on the board

## What you need

- An ISP programmer, for example a USBasp.
- Header **J10** on the main board: 1 = MISO, 2 = +5 V, 3 = SCK, 4 = MOSI,
  5 = reset, 6 = ground. This is the usual 6-pin ISP layout.

> **Leave switch SW1 open and the PC's serial port closed while you flash.** As the
> board is drawn, SW1 connects the USB chip straight to the reset pin and can hold the
> ATmega in reset. See fault 2 in [circuit_analysis.md](circuit_analysis.md).

> **Ground:** J10 is on the isolated side of the board. A programmer connects that
> side to your PC's ground. That is fine for flashing, but disconnect it before you
> use the isolation for anything that matters.

## The easy way: the finished file

Install `avrdude` (on a PC with Linux: `sudo apt install avrdude`). It must know the
chip name `m328pb`.

**Once, on a new chip.** These "fuses" tell the chip to use the 16 MHz crystal:

```bash
avrdude -c usbasp -p m328pb -B 10 -U lfuse:w:0xFF:m -U hfuse:w:0xD7:m -U efuse:w:0xF4:m
```

**Every time you have a new version:**

```bash
avrdude -c usbasp -p m328pb -U flash:w:firmware/release/FunctionGenerator.hex:i
```

Saved presets and calibration survive, because the fuses protect the EEPROM.

| Fuse | Value | Meaning |
|---|---|---|
| low | 0xFF | 16 MHz crystal, no divide-by-8, longest start-up time |
| high | 0xD7 | Keep the EEPROM when flashing, no bootloader, ISP on |
| extended | 0xF4 | Reset below 4.3 V, clock failure detector off |

## Building it yourself

Needed after any change. On Linux (or WSL on Windows):

```bash
sudo apt install gcc-avr avr-libc binutils-avr avrdude make unzip curl
```

```bash
make -C firmware
```

```bash
make -C firmware flash
```

Another programmer: `make -C firmware flash PROGRAMMER=avrispmkii`. The first build
downloads Microchip's support files for the ATmega328PB (32 MB).

The program uses about 82 % of the flash memory and half of the RAM.

## With the Arduino IDE (not tested)

1. Install **MiniCore** with the board manager.
2. Open `firmware/FunctionGenerator/FunctionGenerator.ino`.
3. Tools: board **ATmega328**, variant **328PB**, clock **External 16 MHz**, BOD
   **4.3 V**, EEPROM **retained**, compiler LTO **enabled**, bootloader **No bootloader**.
4. "Burn Bootloader" once (this only sets the fuses), then "Upload Using Programmer".

## Does it work?

- The displays show `CH1 SINE  OFF` within a second.
- With a serial terminal at 38400 baud on the USB port: type `status` or `test`. (As the
  board is drawn, opening the port restarts the generator. That is harmless.)
- From the Pico: `micropython/example_simple.py`.

Error numbers, faults and states are listed in [i2c_registers.md](i2c_registers.md).
