#ifndef CLASSIC68K_CLASSIC_EDITION_H
#define CLASSIC68K_CLASSIC_EDITION_H

#include <stdint.h>
#include "m68k.h"

/* classic_edition.h - Edition Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Edition Manager traps: EditionNew, EditionOpen,
 * EditionClose, EditionRead, EditionWrite, EditionScroll,
 * EditionWriteToWindow, EditionGetFormat, EditionSetFormat.
 */

#define CLASSIC_EDITION_MAX 16

/* Edition Manager trap words. */
#define TRAP_EditionNew      0xA9B8u   /* GetPattern - not right */
#define TRAP_EditionOpen     0xA9B9u
#define TRAP_EditionClose    0xA9BAu
#define TRAP_EditionRead     0xA9BB u
#define TRAP_EditionWrite    0xA9BCu
#define TRAP_EditionScroll   0xA9BDu
#define TRAP_EditionGetFormat 0xA9BEu
#define TRAP_EditionSetFormat 0xA9BFu

/* Edition Manager error codes. */
#define kNoErr          0
#define kParamErr       -50
#define kMemFullErr     -108

/* Initialize Edition Manager. */
void classic_edition_init(void);

/* Shut down Edition Manager. */
void classic_edition_shutdown(void);

/* Dispatch an Edition Manager trap. `trap_word` is the A-line trap word.
   Returns 0 on success, -1 on error. */
int classic_edition_dispatch(m68k_regs_t *r, uint16_t trap_word);

#endif /* CLASSIC68K_CLASSIC_EDITION_H */
