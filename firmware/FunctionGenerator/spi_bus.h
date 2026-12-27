/* ============================================================================
 * spi_bus.h  -  talking to the chips on the SPI bus
 *
 * All SPI chips share the same data and clock wires. The two 74HC138 chips
 * (U39, U40) decide which one is listening.
 * ========================================================================== */
#ifndef SPI_BUS_H
#define SPI_BUS_H

#include <stdint.h>

/* The AD9834 reads the data on the other clock edge than the Microchip parts. */
#define SPI_MICROCHIP  3
#define SPI_AD9834     2

void    spi_init(void);
void    spi_select(uint8_t chip_number, uint8_t mode); /* CS_... from pins.h   */
uint8_t spi_transfer(uint8_t value);
void    spi_release(void);

#endif
