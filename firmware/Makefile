# ============================================================================
# Builds the firmware without the Arduino IDE.
#
#   make            build -> build/FunctionGenerator.hex
#   make flash      send it to the board with an ISP programmer on J10
#   make fuses      only needed once, on a new chip, BEFORE the first "make flash"
#   make release    put the finished .hex file into release/
#   make clean
#
# Needs avr-gcc and avrdude. avr-gcc does not know the ATmega328PB on its own,
# so "make" downloads Microchip's support files the first time (32 MB).
# ============================================================================

PROGRAMMER ?= usbasp
SRC_DIR     = FunctionGenerator
BUILD       = build
PACK_NAME   = Microchip.ATmega_DFP.2.0.2.atpack
PACK_URL    = https://packs.download.microchip.com/$(PACK_NAME)
PACK       ?= pack

CC      = avr-gcc
MCU     = atmega328pb
CFLAGS  = -mmcu=$(MCU) -B $(PACK)/gcc/dev/$(MCU) -isystem $(PACK)/include \
          -DF_CPU=16000000UL -std=gnu99 -Os -flto -Wall -Wextra \
          -mcall-prologues -mrelax -fno-inline-small-functions \
          -ffunction-sections -fdata-sections -fshort-enums $(EXTRA)
SOURCES = $(wildcard $(SRC_DIR)/*.c)
HEADERS = $(wildcard $(SRC_DIR)/*.h)
HEX     = $(BUILD)/FunctionGenerator.hex
ELF     = $(BUILD)/FunctionGenerator.elf

all: $(HEX)

$(PACK)/include/avr/iom328pb.h:
	mkdir -p $(PACK)
	curl -fL -o $(PACK)/pack.zip $(PACK_URL)
	cd $(PACK) && unzip -q -o pack.zip 'gcc/dev/$(MCU)/*' 'include/avr/iom328pb.h'
	rm $(PACK)/pack.zip
	touch $@

$(ELF): $(SOURCES) $(HEADERS) $(PACK)/include/avr/iom328pb.h Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SOURCES) -Wl,--gc-sections -lm -o $@
	avr-size $@

$(HEX): $(ELF)
	avr-objcopy -O ihex -R .eeprom $< $@

flash: $(HEX)
	avrdude -c $(PROGRAMMER) -p m328pb -U flash:w:$(HEX):i

# low  0xFF  16 MHz crystal, no divide-by-8, longest start-up time
# high 0xD7  keep the EEPROM (calibration, presets) when flashing, no bootloader
# ext  0xF4  reset below 4.3 V, clock failure detector off
# -B 10 = slow programming, because a new chip runs at only 1 MHz.
fuses:
	avrdude -c $(PROGRAMMER) -p m328pb -B 10 -U lfuse:w:0xFF:m -U hfuse:w:0xD7:m -U efuse:w:0xF4:m

release: $(HEX)
	mkdir -p release
	cp $(HEX) release/FunctionGenerator.hex

clean:
	rm -rf $(BUILD)

.PHONY: all flash fuses release clean
