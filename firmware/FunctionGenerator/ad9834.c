/* ============================================================================
 * ad9834.c  -  driver for the AD9834 DDS chips
 *
 * Every message is 16 bits. The first bits say where it goes:
 *   00......  control register       01......  FREQ0      10......  FREQ1
 *   110.....  PHASE0                 111.....  PHASE1
 *
 * The original project (DDS.c by Sylvain Bissonnette) did it in the same way
 * with an AD9833: low 14 bits first, then high 14 bits, "+ 0x4000" for FREQ0.
 * ========================================================================== */
#include <avr/io.h>
#include <util/atomic.h>
#include "ad9834.h"
#include "pins.h"
#include "spi_bus.h"

/* Control bits */
#define CTRL_B28       0x2000   /* a frequency comes as two 14-bit halves      */
#define CTRL_PIN       0x0200   /* RESET, FSELECT and PSELECT are pins         */
#define CTRL_TRIANGLE  0x0002   /* skip the sine table                         */

#define ADDR_FREQ0     0x4000
#define ADDR_FREQ1     0x8000
#define ADDR_PHASE0    0xC000
#define ADDR_PHASE1    0xE000

volatile bool g_all_off_active;

static void dds_write(uint16_t value)
{
    spi_transfer(value >> 8);
    spi_transfer((uint8_t)value);
}

static void dds_select(uint8_t ch)
{
    spi_select(CS_FREQ + (ch == CH2 ? CS_CHANNEL_2 : 0), SPI_AD9834);
}

void dds_init_pins(void)
{
    /* RESET high = wave stopped. Set the level first, then make it an output. */
    PORTD |= (1 << PIN_DDS_RESET_CH1) | (1 << PIN_DDS_RESET_CH2);
    DDRD  |= (1 << PIN_DDS_RESET_CH1) | (1 << PIN_DDS_RESET_CH2);
    PORTB &= (uint8_t)~((1 << PIN_DDS_FSEL) | (1 << PIN_DDS_PSEL));
    DDRB  |= (1 << PIN_DDS_FSEL) | (1 << PIN_DDS_PSEL);
}

void dds_set_shape(uint8_t ch, bool triangle)
{
    dds_select(ch);
    dds_write(CTRL_B28 | CTRL_PIN | (triangle ? CTRL_TRIANGLE : 0));
    spi_release();
}

void dds_set_frequency(uint8_t ch, uint32_t word0, uint32_t word1)
{
    /* The datasheet does not allow writing the same frequency register twice
     * in a row. Always writing FREQ1 and then FREQ0 keeps that rule.          */
    dds_select(ch);
    dds_write(ADDR_FREQ1 | (uint16_t)(word1 & 0x3FFF));
    dds_write(ADDR_FREQ1 | (uint16_t)((word1 >> 14) & 0x3FFF));
    dds_write(ADDR_FREQ0 | (uint16_t)(word0 & 0x3FFF));
    dds_write(ADDR_FREQ0 | (uint16_t)((word0 >> 14) & 0x3FFF));
    spi_release();
}

/* For the sweep. The two chips share the FSEL pin, so they can change frequency
 * at exactly the same moment:
 *   1. dds_prepare_frequency()  loads the register that is NOT used now
 *   2. dds_use_prepared()       flips the pin, both chips switch over
 * A chip that was not prepared has the same value in both registers and does
 * not notice anything.                                                        */
static bool s_use_b;

void dds_prepare_frequency(uint8_t ch, uint32_t word)
{
    uint16_t address = s_use_b ? ADDR_FREQ0 : ADDR_FREQ1;
    dds_select(ch);
    dds_write(address | (uint16_t)(word & 0x3FFF));
    dds_write(address | (uint16_t)((word >> 14) & 0x3FFF));
    spi_release();
}

void dds_use_prepared(void)
{
    s_use_b = !s_use_b;
    if (s_use_b) PORTB |= (1 << PIN_DDS_FSEL);
    else         PORTB &= (uint8_t)~(1 << PIN_DDS_FSEL);
}

bool dds_uses_b(void)
{
    return s_use_b;
}

void dds_set_phase(uint8_t ch, uint16_t word0, uint16_t word1)
{
    dds_select(ch);
    dds_write(ADDR_PHASE1 | (word1 & 0x0FFF));
    dds_write(ADDR_PHASE0 | (word0 & 0x0FFF));
    spi_release();
}

static uint8_t reset_pins(uint8_t mask)
{
    uint8_t pins = 0;
    if (mask & MASK_CH1) pins |= (1 << PIN_DDS_RESET_CH1);
    if (mask & MASK_CH2) pins |= (1 << PIN_DDS_RESET_CH2);
    return pins;
}

void dds_stop(uint8_t mask)
{
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { PORTD |= reset_pins(mask); }
}

void dds_start(uint8_t mask)
{
    uint8_t pins = reset_pins(mask);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
        if (!g_all_off_active) PORTD &= (uint8_t)~pins;
    }
}
