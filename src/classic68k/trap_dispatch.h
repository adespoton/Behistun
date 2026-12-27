#ifndef CLASSIC68K_TRAP_DISPATCH_H
#define CLASSIC68K_TRAP_DISPATCH_H

#include <stdint.h>
#include "m68k.h"
#include "classic68k_bridge.h"
#include "trap_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

/* trap_dispatch.h - dispatches 68k A-line traps according to the trap
 * registry.  The 68k engine calls this when it returns M68K_EVENT_BRIDGE.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Classification (see classic68k/traps.tsv):
 *   CLASSIC   - served by the classic runtime itself
 *   DARLING   - forwarded to a verified translated 10.6 PPC API
 *   TODO/ABSENT/UNSUPPORTED - deterministic error (unimpErr -4)
 */

struct classic_dispatch_ctx {
	m68k_regs_t *m68k;          /* the 68k CPU registers */
	classic68k_bridge_t *bridge;/* the PPC bridge (for DARLING traps) */
	void *cpu;                  /* ppcx cpu_t * (for guest_call) */
	uint32_t lm_base;           /* guest address of low-memory block (normally 0) */
	struct classic_launch *launch; /* back-pointer to the launch (for LoadSeg) */
};

/* Result of dispatching a trap. */
enum classic_dispatch_result {
	CLASSIC_DISPATCH_OK,        /* trap served; resume 68k execution */
	CLASSIC_DISPATCH_EXIT,      /* ExitToShell: end the 68k run */
	CLASSIC_DISPATCH_ERROR,     /* deterministic error: stop with message */
};

/* Dispatch trap word `trap_word` for the current 68k state.
   Fills *result with the outcome.  The 68k registers are updated in place
   (result in D0). */
int classic_dispatch_trap(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result);

/* Serve a CLASSIC trap directly from the classic runtime.
   Returns CLASSIC_DISPATCH_*. */
int classic_serve_classic_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result);

/* Forward a DARLING trap to a translated 10.6 PPC API via guest_call.
   Returns CLASSIC_DISPATCH_*. */
int classic_forward_darling_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result);

/* Return unimpErr (-4) in D0 for TODO/ABSENT/UNSUPPORTED traps. */
int classic_trap_unimplemented(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_TRAP_DISPATCH_H */
