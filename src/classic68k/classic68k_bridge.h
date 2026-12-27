#ifndef CLASSIC68K_BRIDGE_H
#define CLASSIC68K_BRIDGE_H

#include <stdint.h>
#include "m68k.h"

/* classic68k bridge: connects 68k execution (running under ppcx's translated guest) to
 * translated PPC guest functions via ppcx's guest_call().
 *
 * Design (see docs/classic68k/ADR.md, option A):
 *   - The 68k engine drives; PPC framework code is callee.
 *   - When 68k code hits an A-line trap, the bridge marshals 68k registers (D0-D3, A0-A3)
 *     into PPC argument registers (r3-r6), calls guest_call(c, ppc_fn, ...), and writes
 *     the PPC result (r3) back to D0.
 *   - All data crossing the boundary is copied through ppcx guest memory; no raw host
 *   casts of guest addresses. 68k and PPC are both big-endian, so guest-memory words are
 *   byte-order compatible across the boundary.
 *
 * The bridge is deliberately narrow: it exposes one function, classic68k_bridge_dispatch,
 * which the 68k run loop calls when it returns M68K_EVENT_BRIDGE. It is not an unbounded
 * "run arbitrary guest code" interface.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* A registered PPC guest function entry: name + guest address + number of args. */
typedef struct {
    const char *name;   /* diagnostic name */
    uint32_t fn;        /* guest address of the PPC function */
    int nargs;          /* number of 32-bit arguments (0-8) */
} classic68k_ppc_fn_t;

/* The bridge context: holds the ppcx cpu and the registered PPC function table. */
typedef struct {
    void *cpu;          /* ppcx cpu_t * (opaque here; ppcx.h defines cpu_t) */
    const classic68k_ppc_fn_t *fns;
    int nfns;
    /* Scratch guest memory for marshaling arguments (allocated by the caller). */
    uint32_t scratch;
    uint32_t scratch_len;
} classic68k_bridge_t;

/* Initialize the bridge. `cpu` is the ppcx cpu_t *. `scratch`/`scratch_len` describe
   a pre-allocated guest-memory region used to marshal arguments. */
void classic68k_bridge_init(classic68k_bridge_t *b, void *cpu,
                            const classic68k_ppc_fn_t *fns, int nfns,
                            uint32_t scratch, uint32_t scratch_len);

/* Dispatch a bridge event from the 68k engine. `regs` are the 68k registers (updated
   with the result in D0). `trap_word` is the A-line trap word that triggered the bridge;
   its low 8 bits select the registered PPC function index (index = trap_word & 0xFF).
   Returns 0 on success, -1 on error (the 68k run should stop). */
int classic68k_bridge_dispatch(classic68k_bridge_t *b, m68k_regs_t *regs, uint16_t trap_word);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_BRIDGE_H */
