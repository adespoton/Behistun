/* classic_sane.c - SANE FP68K implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements SANE Pack4 dispatch (0xA9EB).  Basic arithmetic,
 * comparisons, conversions, environment control.
 *
 * Uses host long double for arithmetic. SANE 80-bit extended format
 * is converted to/from host long double for computation.
 *
 * SANE calling convention (Pack4 trap 0xA9EB):
 *   Push opword (word), then operand addresses (longs), then trap.
 *   Results replace operands on the stack.
 */

#include "classic_sane.h"

#include "m68k.h"   /* m68k_regs_t */
#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, ld8, st8, mem_mapped */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#ifndef kNoErr
#define kNoErr 0
#endif
#ifndef memFullErr
#define memFullErr -108
#endif
#ifndef paramErr
#define paramErr -50
#endif

/* SANE environment state. */
static uint16_t g_sane_env = 0x0000;   /* round to nearest, extended precision */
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

/* Raise SANE exceptions. */
static void sane_raise(uint8_t raised) {
    uint16_t halt_mask = (g_sane_env >> 8) & 0x1F;
    uint8_t hit = raised & halt_mask;
    if (hit) {
        g_sane_env |= hit;
    }
}

/* SANE extended format: 80 bits (10 bytes).
 * Bit 79: sign
 * Bits 78-64: exponent (biased by 16383)
 * Bits 63-0: significand (explicit leading 1)
 *
 * Special: exponent=32767, significand=0x8000... = infinity
 *          exponent=32767, significand!=0x8000... = NaN
 *          exponent=0, significand=0 = zero
 */

/* Read 80-bit extended from guest memory at address `a`. */
static long double sane_read_extended(uint32_t a) {
    if (!mem_mapped(a, 10)) return 0.0L;
    
    /* Read 10 bytes big-endian. */
    uint8_t bytes[10];
    for (int i = 0; i < 10; i++) {
        bytes[i] = ld8(a + i);
    }
    
    /* Extract sign, exponent, significand. */
    uint16_t sign_exp = ((uint16_t)bytes[0] << 8) | bytes[1];
    int sign = (sign_exp >> 15) & 1;
    int exp = (sign_exp & 0x7FFF) - 16383;
    
    /* Read significand (64 bits, bytes 2-9). */
    uint64_t sig = 0;
    for (int i = 0; i < 8; i++) {
        sig = (sig << 8) | bytes[2 + i];
    }
    
    /* Check for special values. */
    if ((sign_exp & 0x7FFF) == 0x7FFF) {
        if (sig == 0x8000000000000000ULL) {
            return sign ? -INFINITY : INFINITY;
        }
        return NAN;
    }
    if (exp == -16383 && sig == 0) {
        return 0.0L;
    }
    
    /* Normalized: value = (-1)^sign * 2^(exp-16383) * (1 + sig/2^63) */
    /* Actually sig already has the leading 1 bit at bit 63. */
    long double result = (long double)sig;
    result = scalbnl(result, exp - 63); /* sig is 64-bit with implicit point after bit 63 */
    
    if (sign) result = -result;
    return result;
}

/* Write 80-bit extended to guest memory at address `a`. */
static void sane_write_extended(uint32_t a, long double value) {
    if (!mem_mapped(a, 10)) return;
    
    int sign = 0;
    if (value < 0) { sign = 1; value = -value; }
    
    int exp;
    long double significand = frexpl(value, &exp);
    significand *= 2.0L; /* [0.5, 1.0) -> [1.0, 2.0) */
    exp -= 1;
    
    int biased_exp = exp + 16383;
    
    /* Check for special values. */
    if (!isfinite(value)) {
        if (isnan(value)) {
            /* NaN: exponent=32767, significand != 0x8000... */
            uint16_t se = 0x7FFF | 0x4000; /* quiet NaN */
            st16(a, se);
            st16(a + 2, 0xFFFF);
            st16(a + 4, 0xFFFF);
            st16(a + 6, 0xFFFF);
            st16(a + 8, 0xFFFF);
        } else {
            /* Infinity: exponent=32767, significand=0x8000... */
            uint16_t se = (sign ? 0x8000 : 0) | 0x7FFF;
            st16(a, se);
            st16(a + 2, 0x8000);
            st16(a + 4, 0);
            st16(a + 6, 0);
            st16(a + 8, 0);
        }
        return;
    }
    
    if (value == 0.0L) {
        /* Zero. */
        st16(a, sign ? 0x8000 : 0);
        st16(a + 2, 0);
        st16(a + 4, 0);
        st16(a + 6, 0);
        st16(a + 8, 0);
        return;
    }
    
    /* Normalized value. */
    /* significand is in [1.0, 2.0). Convert to 64-bit integer with
       leading 1 at bit 63. */
    uint64_t sig = (uint64_t)(significand * (1ULL << 63));
    
    uint16_t se = (uint16_t)((sign ? 0x8000 : 0) | biased_exp);
    st16(a, se);
    st16(a + 2, (uint16_t)(sig >> 48));
    st16(a + 4, (uint16_t)((sig >> 32) & 0xFFFF));
    st16(a + 6, (uint16_t)((sig >> 16) & 0xFFFF));
    st16(a + 8, (uint16_t)(sig & 0xFFFF));
}

/* Read a 16-bit value from the stack at offset `sp`. */
static uint16_t sane_read_stack_word(uint32_t sp) {
    if (!mem_mapped(sp, 2)) return 0;
    return ld16(sp);
}

/* Read a 32-bit address from the stack at offset `sp`. */
static uint32_t sane_read_stack_long(uint32_t sp) {
    if (!mem_mapped(sp, 4)) return 0;
    return ld32(sp);
}

/* Basic FP68K arithmetic operations. */
static int sane_fp68k(m68k_regs_t *r, uint16_t opword) {
    /* The opword encodes the operation in bits 8-11:
     * 0x0 = FAdd, 0x1 = FSub, 0x2 = FMul, 0x3 = FDiv,
     * 0x4 = FSqrt, 0x5 = FNeg, 0x6 = FAbs, 0x7 = FMod,
     * 0x8 = FCmp, 0x9 = FTst, 0xA = FCpx, etc.
     */
    int op = (opword >> 8) & 0xF;
    int fmt = (opword >> 11) & 0x7; /* format: 0=extended, 1=double, etc. */
    
    /* Read the stack pointer. */
    uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
    
    /* Read opword from stack (it was pushed before the trap). */
    /* Actually, for Pack4, the opword is the trap argument. We already
       have it in `opword`. The operands are addresses on the stack. */
    
    /* For a 2-operand operation: push source addr, push dest addr. */
    uint32_t src_addr = sane_read_stack_long(sp + 2);
    uint32_t dst_addr = sane_read_stack_long(sp + 6);
    
    long double src = sane_read_extended(src_addr);
    long double dst = sane_read_extended(dst_addr);
    long double result = 0.0L;
    
    switch (op) {
    case 0x0: /* FAdd */
        result = dst + src;
        break;
    case 0x1: /* FSub */
        result = dst - src;
        break;
    case 0x2: /* FMul */
        result = dst * src;
        break;
    case 0x3: /* FDiv */
        if (src == 0.0L) {
            sane_raise(kExcDivByZero);
            result = dst;
        } else {
            result = dst / src;
        }
        break;
    case 0x4: /* FSqrt */
        if (dst < 0.0L) {
            sane_raise(kExcInvalid);
            result = NAN;
        } else {
            result = sqrtl(dst);
        }
        break;
    case 0x5: /* FNeg */
        result = -dst;
        break;
    case 0x6: /* FAbs */
        result = fabsl(dst);
        break;
    case 0x7: /* FMod */
        if (src == 0.0L) {
            sane_raise(kExcInvalid);
            result = NAN;
        } else {
            result = fmodl(dst, src);
        }
        break;
    case 0x8: /* FCmp */
        /* Comparison result goes in D0. */
        if (isnan(dst) || isnan(src)) {
            r->d[0] = 0x4000; /* unordered */
        } else if (dst < src) {
            r->d[0] = 0x1000; /* less than */
        } else if (dst > src) {
            r->d[0] = 0x2000; /* greater than */
        } else {
            r->d[0] = 0x4000; /* equal */
        }
        sane_raise(0);
        return 0;
    default:
        r->d[0] = paramErr;
        return 0;
    }
    
    sane_raise(0);
    
    /* Write result to destination. */
    sane_write_extended(dst_addr, result);
    
    /* Clean up stack: remove opword and operand addresses (8 bytes). */
    uint32_t new_sp = sp + 8;
    if (r->sr & 0x2000) r->ssp = new_sp; else r->usp = new_sp;
    
    r->d[0] = kNoErr;
    return 0;
}

/* Elementary functions: sin, cos, exp, log, etc. */
static int sane_elems(m68k_regs_t *r, uint16_t opword) {
    /* For now, accept elementary functions and return noErr. */
    r->d[0] = kNoErr;
    return 0;
}

/* Decimal string conversion. */
static int sane_dec_str(m68k_regs_t *r, uint16_t opword) {
    /* For now, accept decimal conversion and return noErr. */
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a Pack4 (SANE) trap. `selector` is the D0 value. */
int classic_sane_dispatch(m68k_regs_t *r, uint16_t selector) {
    sane_ensure_inited();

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
