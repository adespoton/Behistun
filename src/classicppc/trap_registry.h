#ifndef CLASSICPPC_TRAP_REGISTRY_H
#define CLASSICPPC_TRAP_REGISTRY_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "classicppc.h"

/* trap_registry.h - machine-readable trap classification registry for the
 * classicppc subsystem.
 *
 * Behistun-owned code. Modeled on Darling's trap-status.tsv (a design
 * reference; not copied).  Each trap is classified as:
 *
 *   CLASSIC  - served by the classic runtime itself (Memory Manager,
 *              Segment Loader, low-memory globals, A5 world, jump table)
 *   DARLING  - forwarded through a verified translated 10.6 PPC API
 *   TODO     - exists on the target system but not yet served; a reporting
 *              stub returns unimpErr (-4)
 *   ABSENT   - does not exist on the target system; shares _Unimplemented
 *   UNSUPPORTED - Behistun-specific: deterministic error, no silent fallback
 *
 * The registry is loaded from traps.tsv (tab-separated: word/name/status/note).
 * It is consulted by the trap dispatcher before any 68k/PPC trap is executed.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Trap call statistics, used by tracing mode (Phase 5). */
struct classicppc_trap_stat {
	uint16_t word;          /* trap word */
	const char *name;       /* diagnostic name */
	uint32_t call_count;    /* number of times this trap was called */
	uint32_t first_pc;      /* guest PC of the first call */
};

/* Loads the trap registry from traps.tsv (tab-separated: word/name/status/note).
   Returns 0 on success, -1 if the file cannot be opened or parsed. */
int classicppc_trap_load(const char *path);

/* Returns the number of traps that have been called at least once. */
size_t classicppc_trap_stat_count(void);

/* Fills out with stats for trap index `i`. Returns 0 on success, -1 if out of range. */
int classicppc_trap_stat_at(size_t i, struct classicppc_trap_stat *out);

/* Records that trap `word` was called at guest PC `pc`. */
void classicppc_trap_stat_record(uint16_t word, uint32_t pc);

/* Marks guest low-memory address `a` as read while tracing. Returns 1 if this
   is the first time it has been read (unknown), 0 otherwise. */
int classicppc_trace_unknown_lowmem(uint32_t a);

/* Prints the accumulated trap statistics and unknown low-memory reads to `out`.
   Called at the end of a run when tracing is enabled. */
void classicppc_trace_dump(FILE *out);

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_TRAP_REGISTRY_H */
