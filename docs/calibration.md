# Calibration

Every part is a little different from its value on paper. Calibration measures the
real board once and stores the corrections in the generator. You need an oscilloscope
or a good multimeter. Let the board warm up for ten minutes first.

Do this from the Thonny console on the Pico. For channel 2, change every `1` to `2`.

```python
from machine import I2C, Pin
import funcgen
fg = funcgen.FunctionGenerator(I2C(0, sda=Pin(16), scl=Pin(17), freq=400000))
fg.begin(); fg.wait_ready()
```

**1. Offset.** Ask for 0 V DC, measure, and type in what you measured (in volts):

```python
fg.set_channel(1, wave="dc", offset=0, load=0); fg.output(1, True)
fg.calibrate_offset(1, 0.035)
```

**2. Amplitude of sine and triangle.** Measure volts peak-to-peak (a multimeter shows
RMS: multiply that by 2.828):

```python
fg.set_channel(1, wave="sine", frequency=1000, amplitude=10)
fg.calibrate_amplitude(1, 10.4)
```

**3. Amplitude of square and pulse.** The same with a square:

```python
fg.set_channel(1, wave="square", frequency=1000, amplitude=10)
fg.calibrate_amplitude(1, 9.7)
```

**4. Middle of the square.** The top and bottom of the square should be equally far
from 0 V. A higher number moves the wave up, by about 0.2 % of Vpp per step:

```python
fg.set_channel(1, wave="square", amplitude=10, offset=0)
fg.set_calibration(1, symmetry=140)
```

**5. Duty.** Look at a pulse of 50 %. If the scope shows 51.2 %, the trim is -12
(steps of 0.1 %). Then check 10 % and 80 %. If they are too far apart, make
`duty_span` a little smaller than 1000, otherwise larger:

```python
fg.set_channel(1, wave="pulse", duty=50)
fg.set_calibration(1, duty_trim=-12, duty_span=995)
```

**6. Clock (one value for both channels).** Only if you have a frequency counter that
is better than the generator:

```python
fg.set_channel(1, wave="sine", frequency=10000000)
fg.calibrate_clock(10000000, 10000085)
```

**7. Save.** Without this, everything is lost when the power goes off:

```python
fg.save_calibration()
```

`fg.calibration(1)` shows the present values. `fg.default_calibration()` goes back to
the values from `config.h`.
