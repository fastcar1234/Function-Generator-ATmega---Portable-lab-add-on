/* ============================================================================
 * spi_bus.c
 * ========================================================================== */
#include <avr/io.h>
#include "pins.h"
#include "spi_bus.h"

/* 16 MHz / 4 = 4 MHz clock. Both modes keep the clock line high when idle, so
 * changing the mode never makes a false clock pulse.                          */
#define SPI_BASE  ((1 << SPE) | (1 << MSTR) | (1 << CPOL))

void spi_init(void)
{
    /* The strobe must be high (nobody selected) before it becomes an output.  */
    PORTE |= (1 << PIN_CS_STB_N);
    DDRE  |= (1 << PIN_CS_STB_N);

    PORTC &= (uint8_t)~PINS_CS_ADDRESS;
    DDRC  |= PINS_CS_ADDRESS;

    PORTB |= (1 << PIN_SCK) | (1 << PIN_MISO);          /* MISO: pull-up       */
    DDRB  |= (1 << PIN_SCK) | (1 << PIN_MOSI);
    DDRB  &= (uint8_t)~(1 << PIN_MISO);

    /* PB2 is the SPI hardware's "SS" pin. It must be an output, otherwise the
     * ATmega can drop out of master mode. main.c sets it up as DDS_PSEL.      */
    SPCR0 = SPI_BASE | (1 << CPHA);
    SPSR0 = 0;
}

void spi_select(uint8_t chip_number, uint8_t mode)
{
    if (mode == SPI_AD9834) SPCR0 = SPI_BASE;               /* mode 2          */
    else                    SPCR0 = SPI_BASE | (1 << CPHA); /* mode 3          */

    /* Set the address first, strobe second. The other way round would wake up
     * wrong chips for a moment.                                               */
    PORTC = (PORTC & (uint8_t)~PINS_CS_ADDRESS) | (chip_number & PINS_CS_ADDRESS);
    __asm__ __volatile__("nop\n\tnop\n\t");
    PORTE &= (uint8_t)~(1 << PIN_CS_STB_N);
}

uint8_t spi_transfer(uint8_t value)
{
    SPDR0 = value;
    while (!(SPSR0 & (1 << SPIF))) { }         /* 2 microseconds               */
    return SPDR0;
}

void spi_release(void)
{
    __asm__ __volatile__("nop\n\t");
    PORTE |= (1 << PIN_CS_STB_N);
}
