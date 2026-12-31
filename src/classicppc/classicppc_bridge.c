/* classicppc_bridge.c - PPC to 68k trap bridge (refactor).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * When PPC code executes an A-line trap that the PPC dispatcher doesn't
 * handle, this bridge maps PPC registers to 68k registers, calls the
 * shared 68k trap dispatcher (classic_dispatch_trap), and maps results
 * back to PPC registers.  This lets us maintain trap implementations in
 * one place (the 68k dispatcher) rather than duplicating them for PPC.
 *
 * Design notes:
 *   - The 68k dispatcher operates on m68k_regs_t (host-native registers).
   * PPC and 68k are both big-endian, so guest memory is byte-order
     compatible across the boundary.
   * PPC gpr[3..6] map to 68k d[0..3]; PPC gpr[7..10] map to 68k a[0..3].
   * PPC gpr[4] (A5 convention) also maps to 68k a[5].
   * After dispatch, 68k d[0] (result) maps back to PPC gpr[3].
   * The PPC PC is advanced by 4 (skip past the trap word), matching what
     PPC trap handlers do directly.
 */

#include "classicppc_bridge.h"

/* classic68k headers: m68k_regs_t, classic_dispatch_ctx, classic_launch,
   classic_dispatch_trap, trap result enums. */
#include "m68k.h"
#include "trap_dispatch.h"
#include "classic_run.h"

#include <stdlib.h>
#include <string.h>

/* PPC gpr index -> 68k register mapping. */
enum {
    PPC_TO_D0 = 3,   /* arg/result 1 */
    PPC_TO_D1 = 4,   /* arg 2 / A5 */
    PPC_TO_D2 = 5,   /* arg 3 */
    PPC_TO_D3 = 6,   /* arg 4 */
    PPC_TO_A0 = 7,   /* arg 5 / pointer */
    PPC_TO_A1 = 8,   /* arg 6 / pointer */
    PPC_TO_A2 = 9,   /* arg 7 / pointer */
    PPC_TO_A3 = 10,  /* arg 8 / pointer */
    PPC_TO_A5 = 4,   /* A5 lives in PPC r4 */
};

/* Map classic68k dispatch result to classicppc dispatch result. */
static int classicppc_result_from_classic(enum classic_dispatch_result res) {
    switch (res) {
    case CLASSIC_DISPATCH_OK:   return CLASSICPPC_DISPATCH_OK;
    case CLASSIC_DISPATCH_EXIT: return CLASSICPPC_DISPATCH_EXIT;
    case CLASSIC_DISPATCH_ERROR: return CLASSICPPC_DISPATCH_ERROR;
    default:                    return CLASSICPPC_DISPATCH_ERROR;
    }
}

int classicppc_bridge_to_68k(void *ppc_cpu_void,
                             uint16_t trap_word,
                             int *result) {
    if (!ppc_cpu_void || !result) return -1;

    cpu_t *ppc = (cpu_t *)ppc_cpu_void;

    /* Create a temporary 68k CPU context for trap dispatch. */
    m68k_regs_t *m68k = calloc(1, sizeof(m68k_regs_t));
    if (!m68k) return -1;

    /* Map PPC registers to 68k registers. */
    m68k->d[0] = ppc->gpr[PPC_TO_D0];
    m68k->d[1] = ppc->gpr[PPC_TO_D1];
    m68k->d[2] = ppc->gpr[PPC_TO_D2];
    m68k->d[3] = ppc->gpr[PPC_TO_D3];
    m68k->a[0] = ppc->gpr[PPC_TO_A0];
    m68k->a[1] = ppc->gpr[PPC_TO_A1];
    m68k->a[2] = ppc->gpr[PPC_TO_A2];
    m68k->a[3] = ppc->gpr[PPC_TO_A3];
    m68k->a[5] = ppc->gpr[PPC_TO_A5];   /* A5 from PPC r4 */
    m68k->pc = ppc->pc;                  /* PC for return-address computation */
    m68k->addr_mode = M68K_ADDR_32;      /* PPC apps use 32-bit addressing */
    m68k->stopped = 0;

    /* Minimal launch context for the 68k dispatcher.
       LoadSeg checks if (!l) and returns gracefully.
       InitGraf uses l->m68k->a[5] which we set above. */
    struct classic_launch launch;
    memset(&launch, 0, sizeof(launch));
    launch.m68k = m68k;

    /* Dispatch context for the 68k trap dispatcher.
       bridge=NULL: no DARLING forwarding from the PPC side.
       cpu=ppc: only used if a DARLING trap needs guest_call (won't happen). */
    struct classic_dispatch_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.m68k = m68k;
    ctx.bridge = NULL;
    ctx.cpu = ppc;
    ctx.lm_base = 0;
    ctx.launch = &launch;

    enum classic_dispatch_result res;
    int rc = classic_dispatch_trap(&ctx, trap_word, &res);

    /* Map 68k results back to PPC registers. */
    ppc->gpr[3] = m68k->d[0];   /* result in r3 */
    ppc->gpr[7] = m68k->a[0];   /* handle/pointer result in r7 */
    ppc->gpr[4] = m68k->a[5];   /* update A5 if changed */

    /* Advance PC past the trap word (4 bytes), matching PPC trap handlers. */
    ppc->pc += 4;

    free(m68k);

    if (rc != 0) return -1;

    *result = classicppc_result_from_classic(res);
    return 0;
}
