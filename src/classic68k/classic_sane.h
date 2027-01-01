#ifndef CLASSIC68K_CLASSIC_SANE_H
#define CLASSIC68K_CLASSIC_SANE_H

#include <stdint.h>
#include "m68k.h"

/* classic_sane.h - SANE FP68K (Standard Apple Numerics Environment) for
 * classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements SANE Pack4 dispatch (0xA9EB).  D0 = selector, other args
 * per Inside Macintosh / Apple Numerics Manual.
 *
 * Minimal implementation: basic arithmetic, comparisons, conversions,
 * environment control.  Follows Classetta's macrt.m68k.glue_sane model
 * with exact integer significand + exponent arithmetic.
 */

#define CLASSIC_SANE_MAX_EXP 16383
#define CLASSIC_SANE_MIN_EXP -16383

/* SANE result codes. */
#define kNoErr       0
#define kOpErr      -175
#define kNilErr     -176
#define kMemFullErr -108

/* SANE exception flags (environment word bits 8-12). */
#define kExcInvalid   (1 << 0)
#define kExcUnderflow (1 << 1)
#define kExcOverflow  (1 << 2)
#define kExcDivByZero (1 << 3)
#define kExcInexact   (1 << 4)

/* Rounding directions (environment word bits 13-14). */
#define kRoundToNearest 0
#define kRoundUpward    1
#define kRoundDownward  2
#define kRoundTowardZero 3

/* SANE formats (opword bits 11-13). */
#define kFmtExtended 0
#define kFmtDouble   1
#define kFmtSingle   2
#define kFmtComp     4
#define kFmtLong     5
#define kFmtComp16   6

/* Pack4 (SANE) trap selectors. */
enum {
    kFP68K        = 0x00,
    kFP68KElems   = 0x01,
    kFP68KDecStr  = 0x02,
};

/* Initialize SANE environment. */
void classic_sane_init(void);

/* Shut down SANE environment. */
void classic_sane_shutdown(void);

/* Dispatch a Pack4 (SANE) trap. `selector` is the D0 value.
   Returns 0 on success, -1 on error. */
int classic_sane_dispatch(m68k_regs_t *r, uint16_t selector);

/* Get current SANE environment word. */
uint16_t classic_sane_get_env(void);

/* Set SANE environment word. */
void classic_sane_set_env(uint16_t env);

#endif /* CLASSIC68K_CLASSIC_SANE_H */
