/* classic68k_bridge.c - bridge between 68k execution and translated PPC guest functions.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Uses ppcx's guest_call() to synchronously invoke a translated PPC function from the
 * 68k engine, marshaling 68k registers into PPC argument registers and writing the PPC
 * result back to D0. All data crossing the boundary is host-native u32 values passed by
 * pointer; no raw host casts of guest addresses.
 */
#include "classic68k_bridge.h"

#include "ppcx.h"   /* cpu_t, guest_call */
#include <string.h>

/* Maximum arguments passed in PPC registers r3..r10 (guest_call handles up to 8 in regs). */
#define CLASSIC68K_MAX_ARGS 8

void classic68k_bridge_init(classic68k_bridge_t *b, void *cpu,
                            const classic68k_ppc_fn_t *fns, int nfns,
                            uint32_t scratch, uint32_t scratch_len) {
    memset(b, 0, sizeof(*b));
    b->cpu = cpu;
    b->fns = fns;
    b->nfns = nfns;
    b->scratch = scratch;
    b->scratch_len = scratch_len;
}

int classic68k_bridge_dispatch(classic68k_bridge_t *b, m68k_regs_t *regs, uint16_t trap_word) {
    cpu_t *c = (cpu_t *)b->cpu;
    int index = trap_word & 0xFFu;

    if (index < 0 || index >= b->nfns) return -1;
    const classic68k_ppc_fn_t *fn = &b->fns[index];
    if (!fn->fn) return -1;

    /* Marshal 68k arguments into PPC argument registers r3..r10.
       68k passes args in D0, D1, D2, D3, A0, A1, A2, A3 (first 8). */
    u32 args[CLASSIC68K_MAX_ARGS];
    int n = fn->nargs;
    if (n > CLASSIC68K_MAX_ARGS) n = CLASSIC68K_MAX_ARGS;

    /* Read 68k registers host-native. The 68k engine keeps D/A registers host-native;
       guest memory is big-endian but register values are plain u32. */
    static const int g68k[CLASSIC68K_MAX_ARGS] = { 0, 1, 2, 3, -1, -1, -1, -1 };
    static const int a68k[CLASSIC68K_MAX_ARGS] = { -1, -1, -1, -1, 0, 1, 2, 3 };
    for (int k = 0; k < n; k++) {
        if (g68k[k] >= 0) args[k] = regs->d[g68k[k]];
        else if (a68k[k] >= 0) args[k] = regs->a[a68k[k]];
        else args[k] = 0;
    }

    /* Synchronously invoke the translated PPC guest function.
       guest_call saves the 68k engine's cpu state, runs the PPC function, restores state,
       and returns the PPC function's r3 result. */
    u32 result = guest_call(c, fn->fn, n, args);

    /* Write the PPC result back to 68k D0. */
    regs->d[0] = result;
    return 0;
}
