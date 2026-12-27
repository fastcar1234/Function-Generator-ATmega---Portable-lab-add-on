/* ============================================================================
 * pins.h  -  which wire goes where (copied from the main board schematic)
 *
 * The names match the net names on the drawing. If you change the PCB, change
 * this file and nothing else.
 * ========================================================================== */
#ifndef PINS_H
#define PINS_H

#include <avr/io.h>

/* --- U32, the ATmega328PB itself ----------------------------------------- */

/* Port B */
#define PIN_RLY_OUT_CH1   PB0   /* high = output relay RL4 closed (Ch1 on)     */
#define PIN_DDS_FSEL      PB1   /* both DDS chips: low = FREQ0, high = FREQ1   */
#define PIN_DDS_PSEL      PB2   /* both DDS chips: low = PHASE0, high = PHASE1 */
#define PIN_MOSI          PB3   /* net SPI_SDI                                 */
#define PIN_MISO          PB4   /* net SPI_SDO (only U34 talks back)           */
#define PIN_SCK           PB5

/* Port C */
#define PINS_CS_ADDRESS   0x0F  /* PC0..PC3 = CS_A0..CS_A3                     */
/* PC4 / PC5 = SDA_ISO / SCL_ISO, the I2C link to the Pico (hardware TWI0)     */

/* Port D */
#define PIN_ALL_OFF       PD2   /* INT0: the All Off button, low = pressed     */
#define PIN_EXP_INT       PD3   /* INT1: U34 says "a button changed"           */
#define PIN_CYC_CH1       PD4   /* T0: one pulse per wave cycle, channel 1     */
#define PIN_CYC_CH2       PD5   /* T1: one pulse per wave cycle, channel 2     */
#define PIN_DDS_RESET_CH1 PD6   /* OC0A: high = channel 1 wave stopped         */
#define PIN_DDS_RESET_CH2 PD7   /*       high = channel 2 wave stopped         */

/* Port E */
/* PE0 / PE1 = SDA_AT / SCL_AT, the I2C bus to the panel (hardware TWI1)       */
#define PIN_CS_STB_N      PE2   /* low = the selected chip listens             */
#define PIN_RLY_OUT_CH2   PE3   /* high = output relay RL3 closed (Ch2 on)     */

/* --- Chip select numbers (U39 and U40, 74HC138) --------------------------- */
/* Channel 2 is always channel 1 plus 8.                                       */
#define CS_FREQ           0     /* AD9834                                      */
#define CS_LEVEL          1     /* MCP41U83, amplitude                         */
#define CS_SYMMETRY       2     /* MCP4151                                     */
#define CS_PWM            3     /* MCP41U83, duty                              */
#define CS_OFFSET         4     /* MCP41U83, DC offset                         */
#define CS_EXPANDER       5     /* U34, MCP23S17                               */
#define CS_CHANNEL_2      8     /* add this for channel 2                      */

/* --- U34, MCP23S17 on SPI -------------------------------------------------- */
/* Port A */
#define U34A_RLY_WAV_CH1  0x01  /* high = square path (relay RL1 pulled in)    */
#define U34A_RLY_WAV_CH2  0x02
#define U34A_LED_EN_CH1   0x04  /* all lights: LOW = light on                  */
#define U34A_LED_EN_CH2   0x08
#define U34A_LED_ALL_OFF  0x10
#define U34A_LED_LIM_CH1  0x20
#define U34A_LED_LIM_CH2  0x40
#define U34A_BTN_EN_CH2   0x80  /* input                                       */
#define U34A_ALL_LEDS     0x7C
/* Port B: all buttons, low = pressed */
#define U34B_BTN_WAV_CH1  0x01
#define U34B_BTN_WAV_CH2  0x02
#define U34B_BTN_SWEEP    0x04
#define U34B_BTN_LINK     0x08
#define U34B_BTN_SYNC     0x10
#define U34B_BTN_PRESET   0x20
#define U34B_BTN_LOCK     0x40
#define U34B_BTN_EN_CH1   0x80

/* --- U37, MCP23017 on the panel I2C bus ------------------------------------ */
#define U37_ADDRESS       0x27  /* A0, A1 and A2 are all tied to 5 V           */
/* Port A */
#define U37A_LED_WAV_CH1  0x01  /* LOW = light on                              */
#define U37A_LED_SWEEP    0x02
#define U37A_LED_LINK     0x04
#define U37A_LED_SYNC     0x08
#define U37A_LED_WAV_CH2  0x10
#define U37A_LED_PRESET   0x20
#define U37A_LED_LOCK     0x40
#define U37A_ALL_LEDS     0x7F
#define U37A_TTL_SEL      0x80  /* low = TTL output follows Ch1, high = Ch2    */
/* Port B */
#define U37B_RAIL_OK_CH1  0x01  /* inputs, high = the +/-14 V rails are fine   */
#define U37B_RAIL_OK_CH2  0x02
#define U37B_SPARE        0x7C  /* GPB2..GPB6, free for later ideas            */
#define U37B_TTL_OFF      0x80  /* high = TTL output off                       */

/* --- Panel board ------------------------------------------------------------ */
#define MUX_ADDRESS       0x73  /* U1, PCA9543: picks one of the two displays  */
#define OLED_ADDRESS      0x3C  /* both displays, one behind each mux output   */

#endif
