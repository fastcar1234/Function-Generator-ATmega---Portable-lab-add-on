/* ============================================================================
 * expander_spi.c  -  driver for U34 (MCP23S17)
 * ========================================================================== */
#include "expander_spi.h"
#include "pins.h"
#include "spi_bus.h"

#define OPCODE_WRITE  0x40       /* the chip's address pins are all at ground  */
#define OPCODE_READ   0x41

/* Register numbers (with IOCON.BANK = 0) */
#define REG_IODIRA    0x00       /* 1 = input, 0 = output                      */
#define REG_IODIRB    0x01
#define REG_GPINTENA  0x04       /* which pins may raise the interrupt line    */
#define REG_IOCON     0x0A
#define REG_GPIOA     0x12
#define REG_OLATA     0x14       /* the output pins                            */

#define IOCON_MIRROR  0x40       /* both ports share the INTA pin              */

bool g_u34_ok;
static uint8_t s_out = U34A_ALL_LEDS;    /* lights off, both relays on "sine"  */

static void write2(uint8_t reg, uint8_t a, uint8_t b)
{
    spi_select(CS_EXPANDER, SPI_MICROCHIP);
    spi_transfer(OPCODE_WRITE);
    spi_transfer(reg);
    spi_transfer(a);
    spi_transfer(b);
    spi_release();
}

static void write1(uint8_t reg, uint8_t value)
{
    spi_select(CS_EXPANDER, SPI_MICROCHIP);
    spi_transfer(OPCODE_WRITE);
    spi_transfer(reg);
    spi_transfer(value);
    spi_release();
}

static uint16_t read2(uint8_t reg)
{
    spi_select(CS_EXPANDER, SPI_MICROCHIP);
    spi_transfer(OPCODE_READ);
    spi_transfer(reg);
    uint8_t a = spi_transfer(0);
    uint8_t b = spi_transfer(0);
    spi_release();
    return ((uint16_t)a << 8) | b;
}

bool u34_is_healthy(void)
{
    /* After a power dip the chip forgets everything and all pins are inputs.  */
    g_u34_ok = read2(REG_IODIRA) == (((uint16_t)U34A_BTN_EN_CH2 << 8) | 0xFF);
    return g_u34_ok;
}

bool u34_init(void)
{
    write1(REG_IOCON, IOCON_MIRROR);
    write1(REG_OLATA, s_out);                 /* levels first ...              */
    write2(REG_IODIRA, U34A_BTN_EN_CH2, 0xFF);/* ... then switch to output     */
    write2(REG_GPINTENA, U34A_BTN_EN_CH2, 0xFF);
    return u34_is_healthy();
}

static void set_outputs(uint8_t value)
{
    if (value == s_out) return;
    s_out = value;
    write1(REG_OLATA, s_out);
}

void u34_set_relay(uint8_t ch, bool square_path)
{
    uint8_t bit = ch ? U34A_RLY_WAV_CH2 : U34A_RLY_WAV_CH1;
    set_outputs(square_path ? (s_out | bit) : (s_out & (uint8_t)~bit));
}

void u34_set_leds(uint8_t lit_mask)
{
    set_outputs((s_out & (uint8_t)~U34A_ALL_LEDS) |
                (U34A_ALL_LEDS & (uint8_t)~lit_mask));
}

uint16_t u34_read_buttons(void)
{
    if (!g_u34_ok) return 0;
    /* Pressed = low, so turn all bits around. Reading also clears the
     * interrupt line.                                                         */
    return (uint16_t)~read2(REG_GPIOA) & (((uint16_t)U34A_BTN_EN_CH2 << 8) | 0xFF);
}
