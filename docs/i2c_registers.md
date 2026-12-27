# I2C registers (map version 1)

You only need this if you change the firmware or write your own driver. For normal use,
`micropython/funcgen.py` does all of it.

The generator is an I2C slave at address **0x42**, up to 400 kHz. Numbers with more
than one byte start with the lowest byte. The register number goes up by itself, so
you can read or write many bytes in one message.

**Writing:** new settings (0x30 to 0xCF) wait until you send the command APPLY. Then all
of them are used at the same moment.

**Reading:** you never get a number that is half old and half new. When a counter in
0x18 to 0x1A changes, everything else is already up to date.

**Commands:** write two bytes to 0xF0: the argument and the command. They are carried
out one after the other, normally within 20 ms. Up to 7 can wait. More are lost, so
check `command_count`.

## 0x00 Information (read only)

| Register | Size | Meaning |
|---|---|---|
| 0x00 | 1 | Always 0xF6: "this is the function generator" |
| 0x01-0x03 | 3 | Firmware version |
| 0x04 | 1 | Version of this register map |
| 0x05 | 1 | Why it started: bit 0 power, 1 reset pin, 2 brown-out, 3 watchdog |
| 0x06 | 2 | Self-test, 1 = good: bit 0 U34, 1 U37, 2 display switch, 3 EEPROM, 4/5 rails ch 1/2, 6/7 DDS ch 1/2 |
| 0x08, 0x0C | 4 + 4 | Frequency counted in the self-test, ch 1 and ch 2, in Hz (should be 100000) |

## 0x10 Status (read only)

| Register | Size | Meaning |
|---|---|---|
| 0x10 | 1 | State: 0 warming up, 1 ready, 2 going to standby, 3 standby, 4 waking up |
| 0x11 | 1 | Active: bit 0 sweep, 1 hop, 2/3 burst running ch 1/2, 4 saving, 5 raw mode |
| 0x12 | 1 | Outputs: bit 0/1 really on, bit 4/5 wanted on |
| 0x13 | 1 | Options, see below |
| 0x14 | 1 | Limit reached: bit 0 ch 1, bit 1 ch 2 |
| 0x15 | 1 | +/-14 V good: bit 0 ch 1, bit 1 ch 2 |
| 0x16 | 2 | Faults, see below |
| 0x18 | 1 | `change_count`: goes up when anything changed, also from the panel |
| 0x19 | 1 | `apply_count`: goes up after every APPLY |
| 0x1A | 1 | `command_count`: goes up after every command |
| 0x1B | 1 | Last error, see below |
| 0x1C | 1 | Last button |
| 0x1D | 1 | Last preset, 0 = none |
| 0x1E | 2 | Seconds since the start |

## 0x20 What really comes out (read only)

Channel 1 at 0x20, channel 2 at 0x28: frequency (4 bytes, 0.01 Hz), amplitude
(2, mVpp), offset (2, mV, may be negative).

## 0x30 Channel 1, 0x40 Channel 2

| Offset | Size | Setting | Unit |
|---|---|---|---|
| +0 | 4 | Frequency | 0.01 Hz |
| +4 | 2 | Amplitude | mVpp |
| +6 | 2 | Offset | mV, may be negative |
| +8 | 2 | Duty (pulse only) | 0.1 % |
| +10 | 2 | Phase | 0.1 degree |
| +12 | 1 | Shape | 0 sine, 1 triangle, 2 square, 3 pulse, 4 DC |
| +14 | 2 | Load | ohm, 0 = high impedance |

## 0x50 Sweep

| Register | Size | Setting |
|---|---|---|
| 0x50, 0x54 | 4 + 4 | Start and stop frequency, 0.01 Hz |
| 0x58 | 4 | Time from start to stop, ms |
| 0x5C | 1 | Channels: 1, 2 or 3 = both |
| 0x5D | 1 | 1 = logarithmic |
| 0x5E | 1 | 0 up, 1 down, 2 up and down |
| 0x5F | 1 | 1 = repeat |

The frequency changes about every 5 ms, or up to every 11 ms above 50 kHz with both
channels on.

## 0x60 Hop (FSK and PSK)

| Register | Size | Setting |
|---|---|---|
| 0x60 | 1 | 0 off, 1 FSK, 2 PSK |
| 0x61 | 1 | Channels |
| 0x64 | 4 | Rounds per second, 0.01 Hz (0.2 Hz to 5 kHz) |
| 0x68, 0x6C | 4 + 4 | Second frequency ch 1, ch 2, 0.01 Hz |
| 0x70, 0x72 | 2 + 2 | Second phase ch 1, ch 2, 0.1 degree |

## 0x80 Burst

| Register | Size | Setting |
|---|---|---|
| 0x80 | 1 | Channels, 0 = off |
| 0x82 | 2 | Cycles, 1 to 65535 |
| 0x84 | 4 | Time between two starts, ms. 0 = only with BURST_TRIGGER |

## 0x90 / 0xA0 Calibration channel 1 / 2, 0xB0 clock

| Offset | Size | Meaning |
|---|---|---|
| +0, +2 | 2 + 2 | Gain of sine and triangle, gain of square and pulse. 1000 = 100 % |
| +4 | 2 | Offset trim, mV |
| +6, +8 | 2 + 2 | Duty trim (0.1 %) and duty span (1000 = 100 %) |
| +10 | 2 | Symmetry pot, 0 to 256 |
| 0xB0 | 4 | Clock error, parts per billion, may be negative |

## 0xC0 / 0xC8 Digital pots channel 1 / 2

Level, offset, duty, symmetry (2 bytes each). Reading shows the codes in use. Writing
only works in raw mode.

## 0xF0 Argument, 0xF1 Command

| Number | Command | Argument |
|---|---|---|
| 1 | APPLY | |
| 2, 3 | OUTPUT_ON, OUTPUT_OFF | Channels |
| 4 | ALL_OFF | |
| 5, 6 | OPTION_SET, OPTION_CLEAR | Options |
| 7, 8 | SWEEP_START, SWEEP_STOP | |
| 9 | BURST_TRIGGER | |
| 10 | PHASE_SYNC | |
| 11, 12 | PRESET_SAVE, PRESET_RECALL | 1 to 8 |
| 13, 14 | STANDBY, WAKE | |
| 15 | CLEAR_FAULTS | |
| 16 | SELF_TEST | |
| 17, 18 | CAL_SAVE, CAL_DEFAULTS | |
| 19 | RAW_MODE | Channels, 0 = off |
| 20 | LOAD_DEFAULTS | |
| 21 | RESTART | 0xB0 |

**Options:** 0x01 Link, 0x02 Sync, 0x04 Lock, 0x08 TTL on, 0x10 TTL follows channel 2.

**Errors:** 1 unknown command, 2 a value was limited, 3 board is in standby,
4 +/-14 V missing, 5 preset is empty, 6 wrong argument, 7 not possible (sweep, hop and
burst exclude each other), 8 busy.

**Faults:** 0x01 / 0x02 +/-14 V failed ch 1 / 2, 0x04 U34, 0x08 panel (U37), 0x10
calibration in the EEPROM was damaged, 0x20 restarted by the watchdog, 0x40 self-test.

## Two rules for your own driver

- Before switching the power off: send STANDBY, wait for state 3, then set U36 pin GPA6
  high. When switching on: GPA6 low first, then WAKE.
- Set U3 to "do not write into permanent memory" (register 2 = 0x80) before you change
  the brightness, or its memory wears out.
