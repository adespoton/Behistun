/* trap_dispatch.c - 68k A-line trap dispatcher (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Dispatches traps according to classic68k/traps.tsv:
 *   CLASSIC   -> served by the classic runtime itself
 *   DARLING   -> forwarded to a verified translated 10.6 PPC API
 *   TODO/ABSENT/UNSUPPORTED -> unimpErr (-4) in D0
 *
 * The 68k engine calls classic_dispatch_trap() when it returns
 * M68K_EVENT_BRIDGE.  The trap word's low byte selects the function index
 * (for the initial profile, trap word == function index mapping is direct).
 */
#include "trap_dispatch.h"

#include "ppcx.h"   /* guest_call */
#include "lowmem.h"
#include "a5world.h"
#include "classic.h"   /* classic68k_trace_trap, classic68k_trace_traps */
#include "classic_run.h"   /* classic_load_seg */

#include <stdio.h>
#include <string.h>

/* unimpErr = -4, the classic "not implemented" error. */
#define CLASSIC_UNIMP_ERR 0xFFFFFFFCu

static int trap_index_from_word(uint16_t trap_word) {
	/* For the initial profile: the trap word's low byte is the index into
	   the bridge's PPC function table.  This matches how classic Mac OS
	   maps trap numbers to routine selectors. */
	return trap_word & 0xFFu;
}

int classic_dispatch_trap(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result) {
	if (!ctx || !ctx->m68k || !result) return -1;

	struct classic68k_trap_entry entry;
	int found = classic68k_trap_lookup(trap_word, &entry);

	/* Trace the trap before dispatching (Systemless-compatible format). */
	if (classic68k_trace_traps) {
		classic68k_trace_trap(trap_word, ctx->m68k);
	}

	if (found != 0) {
		/* Not in registry: treat as TODO (not yet served). */
		return classic_trap_unimplemented(ctx, trap_word, result);
	}

	switch (entry.status) {
	case CLASSIC68K_TRAP_CLASSIC:
		return classic_serve_classic_trap(ctx, &entry, result);
	case CLASSIC68K_TRAP_DARLING:
		return classic_forward_darling_trap(ctx, &entry, result);
	default:
		/* TODO, ABSENT, UNSUPPORTED: deterministic error. */
		return classic_trap_unimplemented(ctx, trap_word, result);
	}
}

int classic_serve_classic_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result) {
	*result = CLASSIC_DISPATCH_OK;

	uint16_t word = entry->word;
	m68k_regs_t *r = ctx->m68k;
	struct classic_launch *l = ctx->launch;

	/* Segment Loader traps (CLASSIC). */
	switch (word) {
	case 0xA9F4:   /* ExitToShell: end the 68k run. */
		fprintf(stderr, "[TRAP] ExitToShell pc=$%08x a5=$%08x\n", r->pc, r->a[5]);
		*result = CLASSIC_DISPATCH_EXIT;
		return 0;
	case 0xA9F5:   /* GetAppParms: return empty params (no APPL file). */
		/* D0 = 0 (no error), A0 = 0 (no params pointer). */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9F6:   /* InitUtil: parameter RAM valid, noErr. */
		r->d[0] = 0;
		return 0;
	case 0xA9F0:   /* LoadSeg: load CODE segment by ID (D0 = seg ID). */
		if (l && classic_load_seg(l, (uint16_t)r->d[0], &r->a[0]) == 0) {
			r->d[0] = 0;   /* noErr */
		} else {
			r->d[0] = 0;   /* return NIL handle for now (segment not found) */
		}
		return 0;
	case 0xA9F1:   /* UnloadSeg: stub. */
		r->d[0] = 0;
		return 0;
	}

	/* Clock / parameter RAM traps (CLASSIC: host-owned, no effect). */
	switch (word) {
	case 0xA05C:   /* SetDateTime: no effect. */
	case 0xA05D:   /* WriteParam: no effect. */
	case 0xA05E:   /* FlushCodeCache: no-op on interpreter. */
	case 0xA05F:   /* SwapMMUMode: return current mode (32-bit = 0). */
		r->d[0] = 0;
		return 0;
	}

	/* Queue manipulation (CLASSIC: stub). */
	switch (word) {
	case 0xA02E:   /* Dequeue: return NIL (empty queue). */
	case 0xA02F:   /* Enqueue: no-op. */
		r->d[0] = 0;
		return 0;
	}

	/* Memory Manager traps (CLASSIC: stub over the application zone). */
	switch (word) {
	case 0xA07D:   /* NewPtr: D0 = size; return NIL (not yet implemented). */
	case 0xA07E:   /* DisposePtr: A0 = ptr; no-op. */
	case 0xA060:   /* HLock: A0 = handle; no-op. */
	case 0xA061:   /* HUnlock: A0 = handle; no-op. */
	case 0xA9E2:   /* NewHandle: D0 = size; return NIL. */
	case 0xA9E3:   /* DisposeHandle: A0 = handle; no-op. */
		r->d[0] = 0;
		return 0;
	}

	/* Trap Manager address calls (CLASSIC: read/write trap tables). */
	switch (word) {
	case 0xA015:   /* GetToolTrapAddress: D0 = trap address. */
	case 0xA016:   /* GetTrapAddress */
	case 0xA017:   /* GetOSTrapAddress */
		/* Return the trap's own address as a stub. */
		r->d[0] = (uint32_t)word;
		return 0;
	case 0xA01D:   /* SetToolTrapAddress: no-op. */
	case 0xA01E:   /* SetTrapAddress */
	case 0xA01F:   /* SetOSTrapAddress */
		r->d[0] = 0;
		return 0;
	}

	/* Unrecognized CLASSIC trap: treat as unimplemented. */
	return classic_trap_unimplemented(ctx, word, result);
}

int classic_forward_darling_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result) {
	(void)ctx; (void)entry; (void)result;
	/* No DARLING traps are verified yet for the initial 68000 profile.
	   If one is encountered, treat it as unimplemented (deterministic
	   error rather than silently calling an unverified API). */
	return classic_trap_unimplemented(ctx, entry->word, result);
}

int classic_trap_unimplemented(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result) {
	m68k_regs_t *r = ctx->m68k;
	r->d[0] = CLASSIC_UNIMP_ERR;   /* unimpErr = -4 */
	*result = CLASSIC_DISPATCH_OK;
	fprintf(stderr, "classic68k: trap 0x%04x not served; unimpErr (-4) in D0\n", trap_word);
	return 0;
}
