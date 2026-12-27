/* ============================================================================
 * expander_spi.h  -  U34 (MCP23S17): buttons, wave relays, some of the lights
 * ========================================================================== */
#ifndef EXPANDER_SPI_H
#define EXPANDER_SPI_H

#include <stdint.h>
#include <stdbool.h>

bool     u34_init(void);                 /* true = the chip answers            */
bool     u34_is_healthy(void);           /* checks that it kept its settings   */
void     u34_set_relay(uint8_t ch, bool square_path);
void     u34_set_leds(uint8_t lit_mask); /* U34A_LED_... that should be ON     */
uint16_t u34_read_buttons(void);         /* bit = 1: pressed. Port A * 256 + B */
extern bool g_u34_ok;

#endif
