/* ============================================================================
 * version.h  -  which firmware is this?
 *
 * Change these numbers every time you flash a new version, and add a line to
 * CHANGELOG.md. The Pico can read them, and the displays show them at start-up,
 * so you always know what is running on the board.
 *
 *   MAJOR  : big change, old Pico code will not work any more
 *   MINOR  : new feature
 *   PATCH  : bug fix or changed setting
 * ========================================================================== */
#ifndef VERSION_H
#define VERSION_H

#define FW_VERSION_MAJOR  0
#define FW_VERSION_MINOR  1
#define FW_VERSION_PATCH  0
#define FW_VERSION_TEXT   "0.1.0"

/* Changes only when the I2C register map changes (see docs/i2c_registers.md).
 * The Pico script checks it and warns you if the two do not match.           */
#define REGISTER_MAP_VERSION  1

/* The Pico reads this byte first, to be sure it is talking to THIS board.    */
#define DEVICE_ID  0xF6

#endif
