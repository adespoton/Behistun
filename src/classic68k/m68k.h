#ifndef CLASSIC68K_M68K_H
#define CLASSIC68K_M68K_H

#include <stdint.h>
#include <stddef.h>

/* Minimal 68000 CPU engine for the classic68k subsystem.
 *
 * Design notes (see docs/classic68k/ADR.md):
 *   - Guest memory is Behistun/ppcx's 4 GB big-endian reservation (g_mem + a).
 *   - All guest accesses go through ppcx's big-endian ld32/st32/ld16/st16/ld8/st8
 *     accessors (declared in translator/src/ppcx.h). Never cast a guest address to a
 *     host pointer.
 *   - The 68000 is big-endian, matching ppcx's guest memory and the PPC guest.
 *   - Registers are kept host-native (little-endian ARM64) inside the interpreter;
 *     only the guest-visible byte order (big-endian) matters for memory.
 *
 * This is Behistun-owned code written for the Phase 2 proof of concept. It is NOT
 * copied from Darling/Moira (Moira's license could not be verified from the checked-out
 * submodule, which is empty). A Moira-based engine may replace this in Phase 3 once its
 * license is confirmed and a ppcx memory-model adapter is written.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Addressing mode: 24 (classic 68000, 16 MiB limit) or 32 (4 GB). */
typedef enum {
    M68K_ADDR_24 = 24,
    M68K_ADDR_32 = 32,
} m68k_addr_mode_t;

/* The 68000 register set plus a small amount of execution context, stored host-native.
   The interpreter keeps the addressing mode, instruction budget counter and stop flag
   here so the public functions can operate on a single pointer. */
typedef struct {
    uint32_t d[8];          /* data registers */
    uint32_t a[8];          /* address registers */
    uint32_t pc;            /* program counter */
    uint16_t sr;            /* status register */
    uint32_t usp;           /* user stack pointer */
    uint32_t ssp;           /* supervisor stack pointer */
    m68k_addr_mode_t addr_mode;  /* 24 or 32 bit addressing */
    uint32_t ninsn;         /* instructions executed */
    int stopped;            /* run is over */
} m68k_regs_t;

/* CPU model. */
typedef enum {
    M68K_MODEL_68000 = 0,   /* Motorola 68000 (initial profile) */
    M68K_MODEL_68020 = 1,   /* Motorola 68020 (32-bit, more instructions) */
} m68k_model_t;

/* Event returned by m68k_run. Kind in the top byte, argument in the low 24 bits. */
#define M68K_EVENT(kind, arg) (((uint32_t)(kind) << 24) | ((uint32_t)(arg) & 0xFFFFFFu))
#define M68K_EVENT_KIND(event)  ((event) >> 24)
#define M68K_EVENT_ARG(event)   ((event) & 0xFFFFFFu)

enum {
    /* The 68k executed an A-line trap (opcode 0xAxxx): bridge to a PPC guest function. */
    M68K_EVENT_BRIDGE = M68K_EVENT(1, 0),
    /* The 68k executed a STOP / HALT: the run is over. */
    M68K_EVENT_HALT   = M68K_EVENT(2, 0),
    /* The 68k faulted on an unmapped or out-of-bounds guest address. */
    M68K_EVENT_FAULT  = M68K_EVENT(3, 0),
    /* Instruction budget exhausted: poll the host. */
    M68K_EVENT_POLL   = M68K_EVENT(4, 0),
};

/* Creates a 68k CPU context. `lowmem` is the guest address of the 64 KiB low-memory
   block (guest redirects accesses below 0x10000 here). `addr_mode` picks 24 or 32 bit. */
m68k_regs_t *m68k_create(m68k_model_t model, uint32_t lowmem, m68k_addr_mode_t addr_mode);
void m68k_destroy(m68k_regs_t *r);

/* Sets the initial program counter and stack pointer. */
void m68k_set_pc(m68k_regs_t *r, uint32_t pc);
void m68k_set_sp(m68k_regs_t *r, uint32_t sp);

/* Runs 68k code until an event. `budget` = max instructions (0 = unlimited). Returns
   an M68K_EVENT_*; registers are left in `r` for inspection. */
uint32_t m68k_run(m68k_regs_t *r, uint32_t budget);

/* Guest-memory access helpers used by the bridge: read/write a big-endian 32-bit
   guest word at guest address `a`. Returns 0 on success, -1 if the address is not
   mapped / out of bounds. */
int m68k_guest_read32(m68k_regs_t *r, uint32_t a, uint32_t *out);
int m68k_guest_write32(m68k_regs_t *r, uint32_t a, uint32_t v);

/* 24-bit address wrapping: the 68000 ignores the top byte of an address. */
static inline uint32_t m68k_wrap24(m68k_regs_t *r, uint32_t a) {
    (void)r;
    return a & 0x00FFFFFFu;
}

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_M68K_H */
