#!/bin/sh
# Runs every test. Nothing needs to be connected: the board is simulated.
#
#   sudo apt install gcc-avr avr-libc binutils-avr gcc make python3 \
#                    libsimavr-dev libelf-dev micropython
#   tests/run_all.sh
set -e
cd "$(dirname "$0")/.."
SRC=firmware/FunctionGenerator
mkdir -p tests/build

echo "== 1. Build the firmware (settings as in config.h)"
make -s -C firmware

echo "== 2. Build it with the recommended board changes (200 ohm, comparator on +14 V)"
rm -rf tests/build/changed && cp -r $SRC tests/build/changed
sed -i 's/^\(#define HW_R82_OHMS  *\)[0-9]*/\1200/
        s/^\(#define HW_COMPARATOR_ON_14V  *\)[0-9]/\11/' tests/build/changed/config.h
make -s -C firmware SRC_DIR=../tests/build/changed BUILD=../tests/build/changed_out

echo "== 3. The maths, on this computer"
for dir in $SRC tests/build/changed; do
    gcc -O1 -Wall -Wextra -DF_CPU=16000000UL -I tests/host/stubs -I $dir \
        -o tests/build/test_calc tests/host/test_calc.c $dir/textnum.c -lm
    ./tests/build/test_calc
done

gcc -O2 -Wall -Wextra -o tests/build/fgsim tests/sim/fgsim.c -lsimavr -lelf -lm

# These two do not depend on each other, so they run at the same time
python3 tests/micropython/run.py > tests/build/driver.log 2>&1 &
driver=$!

echo "== 4. The real firmware on a simulated board"
firmware_ok=0
python3 tests/sim/test_firmware.py || firmware_ok=1

echo "== 5. The MicroPython driver, talking to the real firmware"
driver_ok=0
wait $driver || driver_ok=1
cat tests/build/driver.log

if [ $firmware_ok = 0 ] && [ $driver_ok = 0 ]; then
    echo "== ALL TESTS PASSED"
else
    echo "== SOMETHING FAILED, see above"
    exit 1
fi
