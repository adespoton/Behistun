#ifndef CLASSIC68K_CLASSIC_LISTS_H
#define CLASSIC68K_CLASSIC_LISTS_H

#include <stdint.h>
#include "m68k.h"

/* classic_lists.h - List Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements List Manager traps (Pack0 dispatch at 0xA9E7).
 * Lists are stored as ListRec records in the application heap via
 * classic_mem_newhandle / classic_mem_disposhandle.
 *
 * Pack0 dispatch: D0 = selector (0-63), other args in registers/stack.
 */

#define CLASSIC_LISTS_MAX 32

/* List Manager trap selectors (Pack0). */
enum {
    kLNew        = 0x44,
    kLDispose    = 0x28,
    kLDraw       = 0x30,
    kLAddRow     = 0x08,
    kLAddColumn  = 0x0C,
    kLDelRow     = 0x10,
    kLDelColumn  = 0x14,
    kLSetCell    = 0x58,
    kLAddToCell  = 0x5C,
    kLClrCell    = 0x54,
    kLGetCell    = 0x38,
    kLGetCellDataLocation = 0x34,
    kLSetSelect  = 0x40,
    kLGetSelect  = 0x18,   /* was 0x44 - conflict with kLNew */
    kLNextCell   = 0x48,
    kLSearch     = 0x4C,
    kLUpdate     = 0x66,
    kLSetDrawingMode = 0x68,
    kLActivate   = 0x6A,
    kLCellSize   = 0x6C,
    kLRect       = 0x6E,
    kLScroll     = 0x50,
    kLAutoScroll = 0x74,
    kLSize       = 0x60,
    kLLastClick  = 0x78,
    kLSystemLDEF0 = 0x00,
    kLSystemLDEF19 = 0x06,
};

/* Initialize List Manager. */
void classic_lists_init(void);

/* Shut down List Manager. */
void classic_lists_shutdown(void);

/* Dispatch a Pack0 (List Manager) trap. `selector` is the D0 value.
   Returns 0 on success, -1 on error. */
int classic_lists_dispatch(m68k_regs_t *r, uint16_t selector);

#endif /* CLASSIC68K_CLASSIC_LISTS_H */
