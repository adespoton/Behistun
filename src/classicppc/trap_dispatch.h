#ifndef CLASSICPPC_TRAP_DISPATCH_H
#define CLASSICPPC_TRAP_DISPATCH_H

#include <stdint.h>
#include "ppcx.h"
#include "classicppc.h"
#include "trap_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

/* trap_dispatch.h - dispatches PPC A-line traps according to the trap
 * registry.  The PPC engine calls this when it returns
 * M68K_EVENT_BRIDGE (or the PPC equivalent).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Classification (see classicppc/traps.tsv):
 *   CLASSIC   - served by the classic runtime itself
 *   DARLING   - forwarded to a verified translated 10.6 PPC API
 *   TODO/ABSENT/UNSUPPORTED - deterministic error (unimpErr -4)
 */

struct classicppc_dispatch_ctx {
	cpu_t *cpu;                 /* the PPC CPU registers */
};

/* Result of dispatching a trap. */
enum classicppc_dispatch_result {
	CLASSICPPC_DISPATCH_OK,        /* trap served; resume PPC execution */
	CLASSICPPC_DISPATCH_EXIT,      /* ExitToShell: end the PPC run */
	CLASSICPPC_DISPATCH_ERROR,     /* deterministic error: stop with message */
};

/* Dispatch trap word `trap_word` for the current PPC state.
   Fills *result with the outcome.  The PPC registers are updated in place
   (result in r3). */
int classicppc_dispatch_trap(struct classicppc_dispatch_ctx *ctx,
	uint16_t trap_word, enum classicppc_dispatch_result *result);

/* Serve a CLASSIC trap directly from the classic runtime.
   Returns CLASSICPPC_DISPATCH_*. */
int classicppc_serve_classic_trap(struct classicppc_dispatch_ctx *ctx,
	const struct classicppc_trap_entry *entry,
	enum classicppc_dispatch_result *result);

/* Forward a DARLING trap to a translated 10.6 PPC API via guest_call.
   Returns CLASSICPPC_DISPATCH_*. */
int classicppc_forward_darling_trap(struct classicppc_dispatch_ctx *ctx,
	const struct classicppc_trap_entry *entry,
	enum classicppc_dispatch_result *result);

/* Return unimpErr (-4) in r3 for TODO/ABSENT/UNSUPPORTED traps. */
int classicppc_trap_unimplemented(struct classicppc_dispatch_ctx *ctx,
	uint16_t trap_word, enum classicppc_dispatch_result *result);

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_TRAP_DISPATCH_H */
