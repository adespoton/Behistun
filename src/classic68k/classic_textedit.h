#ifndef CLASSIC68K_CLASSIC_TEXTEDIT_H
#define CLASSIC68K_CLASSIC_TEXTEDIT_H

#include <stdint.h>
#include "m68k.h"

/* classic_textedit.h - TextEdit for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements TextEdit traps (TEInit at 0xA9CC, TEKey at 0xA9D7, etc.).
 * TERec records (96-byte header) stored in application heap via
 * classic_mem_newhandle / classic_mem_disposhandle.
 * Text rendering reuses classic_qd pen state + classic_carbon_draw_flush().
 */

#define CLASSIC_TEXTEDIT_MAX 32

/* TextEdit trap words. */
#define TRAP_TEInit     0xA9CCu
#define TRAP_TEKey      0xA9D7u
#define TRAP_TEClick    0xA9D8u
#define TRAP_TESetText  0xA9CFu
#define TRAP_TEGetText  0xA9CBu
#define TRAP_TEUpdate   0xA9D0u   /* actually 0xA9D6 per Classetta */
#define TRAP_TEIdle     0xA9D6u
#define TRAP_TESetSelect 0xA9DBu

/* Initialize TextEdit. */
void classic_textedit_init(void);

/* Shut down TextEdit. */
void classic_textedit_shutdown(void);

/* Dispatch a TextEdit trap. `trap_word` is the A-line trap word.
   Returns 0 on success, -1 on error. */
int classic_textedit_dispatch(m68k_regs_t *r, uint16_t trap_word);

#endif /* CLASSIC68K_CLASSIC_TEXTEDIT_H */
