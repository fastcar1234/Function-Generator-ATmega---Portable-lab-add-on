/* ============================================================================
 * console.h  -  type commands over USB, for testing without a Pico
 * ========================================================================== */
#ifndef CONSOLE_H
#define CONSOLE_H

void console_init(void);
void console_task(void);        /* call every 5 ms                             */

#endif
