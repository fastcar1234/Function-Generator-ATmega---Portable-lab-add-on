/* ============================================================================
 * panel_bus.c  -  I2C master on TWI1, and the driver for U37 (MCP23017)
 * ========================================================================== */
#include <avr/io.h>
#include <util/delay.h>
#include "config.h"
#include "panel_bus.h"
#include "pins.h"

#define PIN_SDA  PE0
#define PIN_SCL  PE1

/* The TWI hardware reports what happened as a number */
#define ST_START      0x08
#define ST_RESTART    0x10
#define ST_ADDR_W_ACK 0x18
#define ST_DATA_ACK   0x28
#define ST_ADDR_R_ACK 0x40
#define ST_DATA_NACK  0x58

bool    g_u37_ok;
uint8_t g_rails;

/* If the panel was unplugged in the middle of a message, a chip may still hold
 * the data line low. Up to 9 clock pulses make it let go.                     */
static void unlock_bus(void)
{
    TWCR1 = 0;
    /* One bit per line on purpose: the chip does each of these in a single step.
     * PORTE also holds the Ch2 output relay, and the All Off interrupt must be
     * able to change it at any moment.                                        */
    PORTE &= (uint8_t)~(1 << PIN_SDA);
    PORTE &= (uint8_t)~(1 << PIN_SCL);
    for (uint8_t i = 0; i < 9 && !(PINE & (1 << PIN_SDA)); i++) {
        DDRE |= (1 << PIN_SCL);
        _delay_us(5);
        DDRE &= (uint8_t)~(1 << PIN_SCL);
        _delay_us(5);
    }
    TWCR1 = (1 << TWEN);
}

void panel_bus_init(void)
{
    DDRE &= (uint8_t)~((1 << PIN_SDA) | (1 << PIN_SCL));
    TWSR1 = 0;
    TWBR1 = (uint8_t)((F_CPU / PANEL_I2C_HZ - 16) / 2);
    unlock_bus();
}

/* Start one bus action and wait until it is done. Gives up after 1 ms, so a
 * missing or broken panel can never freeze the generator.                     */
static uint8_t action(uint8_t control)
{
    TWCR1 = control | (1 << TWINT) | (1 << TWEN);
    for (uint8_t tries = 200; tries != 0; tries--) {
        if (TWCR1 & (1 << TWINT)) return TWSR1 & 0xF8;
        _delay_us(5);
    }
    return 0xFF;
}

void panel_end(void)
{
    TWCR1 = (1 << TWINT) | (1 << TWEN) | (1 << TWSTO);
    for (uint8_t tries = 200; tries != 0 && (TWCR1 & (1 << TWSTO)); tries--)
        _delay_us(1);
}

static bool start(uint8_t address_byte, uint8_t expected)
{
    uint8_t status = action(1 << TWSTA);
    if (status != ST_START && status != ST_RESTART) { unlock_bus(); return false; }
    TWDR1 = address_byte;
    if (action(0) != expected) { panel_end(); return false; }
    return true;
}

bool panel_begin(uint8_t address)
{
    return start(address << 1, ST_ADDR_W_ACK);
}

bool panel_put(uint8_t value)
{
    TWDR1 = value;
    return action(0) == ST_DATA_ACK;
}

bool panel_write(uint8_t address, const uint8_t *data, uint8_t count)
{
    if (!panel_begin(address)) return false;
    bool ok = true;
    while (count-- && ok) ok = panel_put(*data++);
    panel_end();
    return ok;
}

/* --- U37 --------------------------------------------------------------------- */
#define REG_IODIRA    0x00
#define REG_GPINTENB  0x05
#define REG_GPPUB     0x0D
#define REG_INTFB     0x0F      /* "this pin has changed since the last read"  */
#define REG_OLATA     0x14

static uint8_t s_out_a = U37A_ALL_LEDS;          /* lights off, TTL source Ch1 */
static uint8_t s_out_b = U37B_TTL_OFF;           /* TTL off                    */
static uint8_t s_retry;

static bool u37_write_outputs(void)
{
    uint8_t msg[3] = { REG_OLATA, s_out_a, s_out_b };
    return panel_write(U37_ADDRESS, msg, sizeof msg);
}

/* Read some registers that follow each other */
static bool u37_read(uint8_t reg, uint8_t *data, uint8_t count)
{
    if (!panel_begin(U37_ADDRESS)) return false;
    bool ok = panel_put(reg) && start((U37_ADDRESS << 1) | 1, ST_ADDR_R_ACK);
    while (ok && count) {
        count--;
        /* Answer "more please" (TWEA) after every byte except the last one    */
        uint8_t status = action(count ? (1 << TWEA) : 0);
        if (!count && status != ST_DATA_NACK) ok = false;
        *data++ = TWDR1;
    }
    panel_end();
    return ok;
}

bool u37_init(void)
{
    static const uint8_t direction[] = { REG_IODIRA, 0x00,
                                         U37B_RAIL_OK_CH1 | U37B_RAIL_OK_CH2 | U37B_SPARE };
    static const uint8_t pullups[]   = { REG_GPPUB, U37B_SPARE };
    static const uint8_t watch[]     = { REG_GPINTENB, U37B_RAIL_OK_CH1 | U37B_RAIL_OK_CH2 };

    g_u37_ok = u37_write_outputs()           /* levels first, then direction   */
            && panel_write(U37_ADDRESS, direction, sizeof direction)
            && panel_write(U37_ADDRESS, pullups, sizeof pullups)
            && panel_write(U37_ADDRESS, watch, sizeof watch);
    if (!g_u37_ok) g_rails = 0;
    return g_u37_ok;
}

void u37_service(void)
{
    if (!g_u37_ok) {                          /* look again once per second    */
        if (++s_retry >= 50) { s_retry = 0; u37_init(); }
        return;
    }
    /* INTF (what changed), then INTCAPA, INTCAPB, GPIOA, GPIOB                */
    uint8_t r[5];
    if (!u37_read(REG_INTFB, r, sizeof r)) { g_u37_ok = false; g_rails = 0; return; }

    uint8_t now = r[4] & 0x03;
    /* A dip that is already over still shows up in INTF + INTCAPB. Report it
     * as "not OK" this time.                                                  */
    uint8_t dipped = r[0] & (uint8_t)~r[2] & 0x03;
    g_rails = now & (uint8_t)~dipped;
}

void u37_set_leds(uint8_t lit_mask)
{
    uint8_t value = (s_out_a & U37A_TTL_SEL) | (U37A_ALL_LEDS & (uint8_t)~lit_mask);
    if (value == s_out_a) return;
    s_out_a = value;
    if (g_u37_ok && !u37_write_outputs()) g_u37_ok = false;
}

void u37_set_ttl(bool on, bool channel_2)
{
    uint8_t a = channel_2 ? (s_out_a | U37A_TTL_SEL) : (s_out_a & (uint8_t)~U37A_TTL_SEL);
    uint8_t b = on ? 0 : U37B_TTL_OFF;
    if (a == s_out_a && b == s_out_b) return;
    s_out_a = a;
    s_out_b = b;
    if (g_u37_ok && !u37_write_outputs()) g_u37_ok = false;
}
