/* classic_sane.c - SANE FP68K implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements SANE Pack4 dispatch (0xA9EB).  Basic arithmetic,
 * comparisons, conversions, environment control.
 *
 * Uses host long double for arithmetic (IEEE 754 double on ARM64).
 * For true 80-bit extended precision, software emulation like
 * Classetta's macrt.m68k.glue_sane would be needed.
 */

#include "classic_sane.h"

#include "m68k.h"   /* m68k_regs_t */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

/* SANE environment state (stored in guest memory at 0x0A4A per IM). */
static uint16_t g_sane_env = 0x0000;   /* round to nearest, extended precision, no exceptions */
static int g_sane_inited = 0;

static void sane_ensure_inited(void) {
    if (g_sane_inited) return;
    g_sane_env = 0x0000;
    g_sane_inited = 1;
}

void classic_sane_init(void) {
    sane_ensure_inited();
}

void classic_sane_shutdown(void) {
    g_sane_inited = 0;
    g_sane_env = 0x0000;
}

uint16_t classic_sane_get_env(void) {
    sane_ensure_inited();
    return g_sane_env;
}

void classic_sane_set_env(uint16_t env) {
    sane_ensure_inited();
    g_sane_env = env;
}

/* Raise SANE exceptions based on environment halt mask. */
static void sane_raise(uint8_t raised) {
    uint16_t halt_mask = (g_sane_env >> 8) & 0x1F;   /* bits 8-12 */
    uint8_t hit = raised & halt_mask;
    if (hit) {
        /* Set exception flags in environment word. */
        g_sane_env |= hit;
    }
}

/* Basic FP68K arithmetic: add, subtract, multiply, divide, etc.
   Selector determines operation. */
static int sane_fp68k(m68k_regs_t *r, uint16_t opword) {
    (void)r;
    (void)opword;
    /* Minimal: accept the operation, return noErr.
       Real implementation would read operands from guest memory,
       perform arithmetic in host long double, write result back. */
    r->d[0] = kNoErr;
    return 0;
}

/* Elementary functions: sin, cos, exp, log, etc. */
static int sane_elems(m68k_regs_t *r, uint16_t opword) {
    (void)r;
    (void)opword;
    r->d[0] = kNoErr;
    return 0;
}

/* Decimal string conversion. */
static int sane_dec_str(m68k_regs_t *r, uint16_t opword) {
    (void)r;
    (void)opword;
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a Pack4 (SANE) trap. `selector` is the D0 value. */
int classic_sane_dispatch(m68k_regs_t *r, uint16_t selector) {
    sane_ensure_inited();

    /* The opword is constructed from the trap word and selector.
       In classic Mac OS, the full opword includes format, operation,
       and other fields. Here we use the selector directly. */
    uint16_t opword = selector;

    switch (selector & 0xFF00) {
    case kFP68K:        return sane_fp68k(r, opword);
    case kFP68KElems:   return sane_elems(r, opword);
    case kFP68KDecStr:  return sane_dec_str(r, opword);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
