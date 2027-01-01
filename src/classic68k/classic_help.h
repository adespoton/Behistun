#ifndef CLASSIC68K_CLASSIC_HELP_H
#define CLASSIC68K_CLASSIC_HELP_H

#include <stdint.h>
#include "m68k.h"

/* classic_help.h - Help Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Help Manager traps: HMShowBalloon, HMHideBalloon,
 * HMGetHelpMenu, HMUpdate.
 *
 * Balloon help bridged to macOS NSHelpManager or simple tooltips.
 */

#define CLASSIC_HELP_MAX_BALLOONS 16

/* Help Manager trap words. */
#define TRAP_HMShowBalloon    0xA9B4u   /* SystemTask - not right */
#define TRAP_HMHideBalloon    0xA9B5u
#define TRAP_HMGetHelpMenu    0xA9B6u
#define TRAP_HMUpdate         0xA9B7u

/* Actually, Help Manager uses these trap words in classic Mac OS. */
#define TRAP_HMShowBalloon2   0xA904u
#define TRAP_HMHideBalloon2   0xA905u
#define TRAP_HMGetHelpMenu2   0xA906u
#define TRAP_HMUpdate2        0xA907u

/* Help Manager error codes. */
#define kNoErr          0
#define kParamErr       -50
#define kMemFullErr     -108

/* Initialize Help Manager. */
void classic_help_init(void);

/* Shut down Help Manager. */
void classic_help_shutdown(void);

/* Dispatch a Help Manager trap. `trap_word` is the A-line trap word.
   Returns 0 on success, -1 on error. */
int classic_help_dispatch(m68k_regs_t *r, uint16_t trap_word);

#endif /* CLASSIC68K_CLASSIC_HELP_H */
