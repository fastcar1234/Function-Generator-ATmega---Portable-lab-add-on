/* ============================================================================
 * panel_bus.h  -  the I2C bus to the front panel, and U37 that sits on it
 *
 * The ATmega is the master of this bus (SDA_AT / SCL_AT). It has nothing to do
 * with the I2C link to the Pico.
 * ========================================================================== */
#ifndef PANEL_BUS_H
#define PANEL_BUS_H

#include <stdint.h>
#include <stdbool.h>

void panel_bus_init(void);

/* Send some bytes to one chip. Returns false if the chip does not answer.     */
bool panel_write(uint8_t address, const uint8_t *data, uint8_t count);

/* The same in three steps, for long messages */
bool panel_begin(uint8_t address);
bool panel_put(uint8_t value);
void panel_end(void);

/* U37 (MCP23017): lights, rail monitor and the TTL output switches            */
bool u37_init(void);
void u37_service(void);                   /* call every 20 ms                  */
void u37_set_leds(uint8_t lit_mask);      /* U37A_LED_... that should be ON    */
void u37_set_ttl(bool on, bool channel_2);
extern bool    g_u37_ok;
extern uint8_t g_rails;                   /* bit 0 = Ch1 rails OK, bit 1 = Ch2 */

#endif
