# ============================================================================
#  example_master_loop.py  -  how to add the generator to the lab's main program
#
#  The four steps marked >>> are everything you need to copy.
# ============================================================================

from machine import I2C, Pin
import utime

# >>> STEP 1: with the other imports at the top
import funcgen

i2c_main = I2C(0, sda=Pin(16), scl=Pin(17), freq=400000)     # you already have this

# >>> STEP 2: after the I2C buses were made
# Nothing bad happens if the generator is not plugged in.
generator = funcgen.FunctionGenerator(i2c_main)
generator.begin()


# >>> STEP 3: what should the Menu button on the generator's panel do?
def generator_button(name, pressed):
    if name == "menu" and pressed:
        print("open the generator page here")
        return True             # "I handled it"
    return False                # the Light button then changes the brightness

generator.on_button = generator_button


def draw_generator_page():
    """One line of text per channel. Replace print() by your own display."""
    if not generator.connected:
        print("Generator:", generator.problem)
        return
    for number in (1, 2):
        c = generator.channel(number)
        print("CH%d %-3s %-8s %s Hz  %.2f Vpp  %+.2f V" % (
            number, "ON" if generator.outputs[number - 1] else "off",
            c["wave"], c["real_frequency"], c["real_amplitude"], c["real_offset"]))


# When one of your encoders is turned, call for example:
#     generator.frequency(1, 2500)
#     generator.amplitude(1, 3.3)
#     generator.output(1, True)

while True:
    # ... encoders, buttons, meters, as before ...

    # >>> STEP 4: once in every round of the main loop
    if generator.service():         # True = something changed
        draw_generator_page()

    utime.sleep_ms(1)
