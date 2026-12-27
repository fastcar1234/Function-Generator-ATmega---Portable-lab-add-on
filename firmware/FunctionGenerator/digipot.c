/* ============================================================================
 * digipot.c  -  drivers for the MCP41U83 (Level, Offset, Duty) and the
 *               MCP4151 (Symmetry)
 *
 * Only the "volatile" wiper is written. It is lost at power-off, but it can be
 * written as often as you like. The chip's permanent memory is good for only
 * 1,000 writes, so this firmware never touches it. Calibration and presets are
 * kept in the ATmega's own EEPROM.
 * ========================================================================== */
#include "digipot.h"
#include "pins.h"
#include "spi_bus.h"

#define CMD_WRITE_WIPER   0x08     /* address 01h, "write"                     */
#define CMD_READ_STATUS   0x46     /* address 08h, "read"                      */

static uint8_t chip(uint8_t base, uint8_t ch)
{
    return base + (ch ? CS_CHANNEL_2 : 0);
}

/* The MCP41U83 wants exactly 24 bits: command, 2 high bits, 8 low bits.       */
static void mcp41u83_write(uint8_t cs, uint16_t code)
{
    /* If the chip ever saw a damaged message it ignores everything until its
     * status is read. Reading it first (the answer is not wired to us) makes
     * sure that a glitch can never lock up a knob.                            */
    spi_select(cs, SPI_MICROCHIP);
    spi_transfer(CMD_READ_STATUS);
    spi_transfer(0);
    spi_transfer(0);
    spi_release();

    spi_select(cs, SPI_MICROCHIP);
    spi_transfer(CMD_WRITE_WIPER);
    spi_transfer((code >> 8) & 0x03);
    spi_transfer((uint8_t)code);
    spi_release();
}

void pot_set_level(uint8_t ch, uint16_t code)  { mcp41u83_write(chip(CS_LEVEL, ch),  code); }
void pot_set_offset(uint8_t ch, uint16_t code) { mcp41u83_write(chip(CS_OFFSET, ch), code); }
void pot_set_pwm(uint8_t ch, uint16_t code)    { mcp41u83_write(chip(CS_PWM, ch),    code); }

/* The MCP4151 wants 16 bits: 4 address bits, 2 command bits, 10 data bits.
 * Address 0 and command "write" are both zero.                                */
void pot_set_symmetry(uint8_t ch, uint16_t code)
{
    if (code > 256) code = 256;
    spi_select(chip(CS_SYMMETRY, ch), SPI_MICROCHIP);
    spi_transfer((code >> 8) & 0x03);
    spi_transfer((uint8_t)code);
    spi_release();
}
