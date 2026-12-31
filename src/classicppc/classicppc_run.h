#ifndef CLASSICPPC_CLASSICPPC_RUN_H
#define CLASSICPPC_CLASSICPPC_RUN_H

#include <stdint.h>
#include <stddef.h>
#include "ppcx.h"
#include "classicppc.h"
#include "a5world.h"
#include "trap_dispatch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* classicppc_run.h - the PPC run loop for a classic PowerPC application.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Runs the prepared application on the PPC engine until ExitToShell, a
 * return from the entry point, an unserved trap error, or a fault.
 *
 * Sources: Inside Macintosh: Processes (the application starts at its PEF
 * entry point; a return from it is an exit); Segment Loader (CODE 0);
 * Operating System Utilities, Trap Manager (trap words, the A-line vector).
 */

struct classicppc_launch {
	struct classicppc_app app;
	struct classicppc_memory mem;  /* A5 world / memory map */
	cpu_t *cpu;                 /* PPC CPU */
	struct classicppc_dispatch_ctx dispatch;
	/* PEF code section bytes for segment loading (LoadSeg). */
	const uint8_t *code_bytes;
	uint32_t code_len;
	/* Fault skipping for real apps: track consecutive faults at the same PC
	   to avoid infinite loops when an app repeatedly faults at one address. */
	uint32_t fault_pc;
	uint32_t fault_count;
};

/* Prepare to run `app`: install PEF code, set up memory, low memory, and the
   PPC CPU.  `cpu` is the ppcx cpu_t for guest_call.  Returns 0 on success,
   CLASSICPPC_ERR_FAILURE after a message on err. */
int classicppc_launch_prepare(struct classicppc_launch *l,
	struct classicppc_app *app,
	void *cpu, FILE *err);

/* Run the application until ExitToShell, a fault, or an error.
   Returns the application's exit code (0 for clean ExitToShell) or
   CLASSICPPC_EXIT_FAILURE. */
int classicppc_run(struct classicppc_launch *l, FILE *err);

void classicppc_launch_free(struct classicppc_launch *l);

/* Load a PEF code segment by ID (LoadSeg trap handler). */
int classicppc_load_seg(struct classicppc_launch *l, uint16_t seg_id,
	uint32_t *handle_out);

#define CLASSICPPC_EXIT_FAILURE 1

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_CLASSICPPC_RUN_H */
