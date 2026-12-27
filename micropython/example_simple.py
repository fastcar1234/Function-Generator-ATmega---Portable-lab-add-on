# ============================================================================
#  example_simple.py  -  the first test with the function generator
#
#  Copy funcgen.py and this file to the Pico, open this one in Thonny, press Run.
#  Connect an oscilloscope to channel 1.
# ============================================================================

from machine import I2C, Pin
import funcgen

# The same bus as I2C0 in the lab's main program
i2c = I2C(0, sda=Pin(16), scl=Pin(17), freq=400000)

fg = funcgen.FunctionGenerator(i2c)

if not fg.begin():
    print("Not found:", fg.fault_list())
    print("Devices on this bus:", [hex(a) for a in i2c.scan()])
    raise SystemExit

print("Found, firmware", fg.firmware)
print("Waiting until it is ready (12 seconds after the first power-up) ...")
fg.wait_ready()

print("Self-test:", fg.self_test())

# 1 kHz sine, 2 volts from top to bottom
fg.set_channel(1, wave="sine", frequency=1000, amplitude=2)
fg.output(1, True)
fg.run_for(3000)

# The same as a square wave with 5 V, from 0 V to 5 V
fg.set_channel(1, wave="square", amplitude=5, offset=2.5)
fg.run_for(3000)

# Move from 100 Hz to 10 kHz in 2 seconds, again and again
fg.set_channel(1, wave="sine", amplitude=2, offset=0)
fg.sweep(100, 10000, 2, logarithmic=True)
fg.run_for(6000)
fg.sweep_stop()
fg.run_for(200)

print("What it does now:", fg.channel(1))
print("Problems:", fg.fault_list() or "none")

fg.all_off()
print("Done")
