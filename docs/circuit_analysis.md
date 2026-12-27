# Does the circuit work? An analysis of the drawing

This is about the main board and control panel drawings that came with the firmware
request. Parts, pins and connections were read from the drawings. One analog channel
was simulated with ngspice. Repeat it with:

```bash
python3 simulation/simulate.py
```

**Answer: yes, the principle holds up.** The signal path, the digital control and the
isolation all make sense, and the two channels are the same. **Two faults need fixing**
before you rely on the board, and one part value is worth changing.

## How a channel makes its signal

```text
AD9834 --> filter --> U18 --+--------------(sine, triangle)----> relay --> Level pot --> output --> 49 ohm --> BNC
75 MHz                      |                                      ^       + U16         stage       + relay
                            +--> comparator U13 --> Symmetry ------+                       ^
                                      ^             (square, pulse)                        |
                                      +-- Duty pot                                    Offset pot
```

1. The AD9834 makes a small sine or triangle.
2. U18 makes it larger: 2.78 Vpp around 2.5 V.
3. For square and pulse, the AD9834 makes a triangle. The comparator compares it with
   the voltage of the Duty pot. This is the idea from the original DDS design.
4. The Level pot sets the gain. U16 and U17 with four transistors make up to 19 Vpp.
5. The Offset pot adds a DC voltage at the output stage.

## Must fix

### 1. Comparators U13 and U24: pin 8 must go to +14 V, not +5 V

The LT1011 needs at least one input to be about 1.5 V below its supply. With 5 V that is
3.5 V, but the triangle goes up to 3.9 V and the Duty pot up to 4 V. Above about **86 %
duty** both inputs are too high, and the output can stick.

- *Until it is fixed:* the firmware stops at 85 %.
- *After the change:* set `HW_COMPARATOR_ON_14V` to `1` in `config.h`. The duty can then
  go up to 99 %.

### 2. SW1 and the reset line

SW1 sits **across** C165. When closed, the PC's serial port holds the ATmega in reset for
as long as the port is open. When open, opening the port restarts a running generator.
Put SW1 **in series** with C165, then both positions do what they should. Firmware cannot
help here.

## Worth changing

### 3. R82 and R119: 200 ohm instead of 510, and fit 22 pF at C87 and C122

The Level pot has about 90 pF of its own capacitance. Together with R82 it is a filter
that removes high frequencies. The loss also depends on the pot's position.
Simulated output **without** correction:

| R82 | Set to | 1 kHz | 1 MHz | 5 MHz | 10 MHz | 15 MHz |
|---|---|---|---|---|---|---|
| 510 (drawn) | 19 Vpp | 19.0 | 18.9 | 16.2 | 11.3 | 6.4 |
| 510 (drawn) | 10 Vpp | 10.0 | 9.8 | 7.1 | 4.4 | 2.5 |
| **200 + 22 pF** | 19 Vpp | 19.0 | 18.9 | 18.3 | 16.5 | 12.2 |
| **200 + 22 pF** | 10 Vpp | 10.0 | 10.0 | 9.4 | 8.3 | 6.2 |

The firmware knows this loss and turns the Level pot up to make up for it, as long as
there is gain left. The Limit light comes on when there is not. After the change, set
`HW_R82_OHMS` to `200` in `config.h`.

### 4. R80 and R117: to ground instead of +5 V

In sine mode the comparator is not used, but R80 makes its output sit low. Then 38 mA
runs through R81 (120 ohm) all the time: 0.18 W in a 0.25 W part. With R80 to ground, the
output rests high and this current is zero.

### 5. Smaller points

- **L1 and L2 have no value on the drawing**, only the type "WE-RFH 1008A". The
  simulation uses 2.7 uH. Please check that this is what you order.
- **C22, C37, C51, C64** (10 uF at the regulators): lose much of their value at 14 V. Add
  22 uF next to each one.
- **PS1** is not regulated and can reach about 15 V with a light load, close to the
  limits of U1 and U3. A regulated type (for example SPBW03F-12) is safer.
- **Panel I2C:** the 10k pull-ups are too weak for 400 kHz. The firmware uses 100 kHz.
  With 2.2k you may raise `PANEL_I2C_HZ`.
- **U31 (ISO1640):** side 2 is made for long, busy buses. Turning the chip around would
  suit the Pico side better.
- **D1 "Power Good"** cannot light: nothing feeds it.
- **J5, J6 and J7** use the same connector. A wrong plug fits, so mark them clearly.
- Use C0G types for the small filter capacitors.

## Things the firmware takes care of

| What the circuit does | What the firmware does |
|---|---|
| C99 and C134 (1800 uF) charge slowly after power-up. The output is off by 5.2 V after 4 s, 0.5 V after 8 s, and 0.01 V after 12 s | Outputs wait 12 seconds |
| The +/-14 V supplies need about 2 s after standby | Waits 2 seconds after waking up |
| The Level pot is very uneven: code 500 gives 1.6 Vpp, 900 gives 6.1, 1000 gives 18.3 | Calculates the right code. Formula and simulation agree within 1 % |
| Amplitude steps are fine above 1 Vpp (nearest step within 0.8 %) but coarse below 0.2 Vpp (up to 13 % at 50 mVpp) | Shows the **real** amplitude on the display. For tiny signals use an attenuator |
| The output clips at about 9.5 V, or 8.9 V in front of the 49 ohm when loaded with 50 ohm | Limits offset plus half the amplitude to 9.5 V or 8.8 V |
| The sine arrives upside down at the output, the square does not | Corrects the phase of every shape |
| The square's duty falls at high frequency (50 % becomes about 47.5 % at 1 MHz) | Nothing yet. Square and pulse are limited to 1 MHz |
| A supply fault opens the output relay, then the supply recovers and it closes again, over and over | Switches the channel off until you press Enable |
| If both I2C buses hang, the outputs could stay on | All Off is an interrupt that uses only pins |

## How far can you trust this?

- The op amps, comparator and transistors in the simulation are general models, not the
  makers' own. Voltages, gain and duty should be close. Stability, distortion and the
  exact behaviour above 10 MHz can only be measured on a real board.
- Only one analog channel was simulated here. The supplies and the digital part were
  checked by reading the drawing.
- No real board was tested.
