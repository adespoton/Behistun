#ifndef CLASSIC68K_CLASSIC_RUN_H
#define CLASSIC68K_CLASSIC_RUN_H

#include <stdint.h>
#include <stddef.h>
#include "m68k.h"
#include "classic.h"
#include "a5world.h"
#include "trap_dispatch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* classic_run.h - the 68k run loop for a classic CODE application (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Runs the prepared application on the 68k engine until ExitToShell, a
 * return from the entry point, an unserved trap error, or a fault.
 *
 * Sources: Inside Macintosh: Processes (the application starts at the first
 * jump-table entry; a return from it is an exit); Segment Manager (CODE 0);
 * Operating System Utilities, Trap Manager (trap words, the A-line vector).
 */

struct classic_launch {
	struct classic_app app;
	struct classic_memory mem;
	struct classic_dispatch_ctx dispatch;
	m68k_regs_t *m68k;
	/* CODE resources for segment loading (LoadSeg). code0 holds the CODE 0
	   resource bytes that were installed into guest memory. Additional CODE
	   resources (IDs > 0) can be added here as the resource fork is parsed. */
	const uint8_t *code0_bytes;
	uint32_t code0_len;
};

/* Prepare to run `app`: install CODE 0, set up memory, low memory, and the
   68k CPU.  `bridge` (optional) provides PPC functions for DARLING trap
   forwarding; `cpu` is the ppcx cpu_t for guest_call.  Returns 0 on success,
   CLASSIC_ERR_FAILURE after a message on err. */
int classic_launch_prepare(struct classic_launch *l, struct classic_app *app,
	classic68k_bridge_t *bridge, void *cpu, FILE *err);

/* Run the application until ExitToShell, a fault, or an error.
   Returns the application's exit code (0 for clean ExitToShell) or
   CLASSIC_EXIT_FAILURE. */
int classic_run(struct classic_launch *l, FILE *err);

void classic_launch_free(struct classic_launch *l);

/* Load a CODE segment by ID (LoadSeg trap handler).  Returns a guest handle
   address in *handle_out, or -1 if the segment is not found / not supported.
   The caller sets D0 to the segment ID before calling. */
int classic_load_seg(struct classic_launch *l, uint16_t seg_id, uint32_t *handle_out);

#define CLASSIC_EXIT_FAILURE 1

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_RUN_H */
