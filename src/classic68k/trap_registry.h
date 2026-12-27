#ifndef CLASSIC68K_TRAP_REGISTRY_H
#define CLASSIC68K_TRAP_REGISTRY_H

#include <stdint.h>
#include <stddef.h>

/* trap_registry.h - machine-readable trap classification registry for the
 * classic68k subsystem.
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
 * The registry is loaded from traps.tsv (tab-separated: word, name, status,
 * note).  It is consulted by the trap dispatcher before any 68k trap is
 * executed.
 */

#ifdef __cplusplus
extern "C" {
#endif

enum classic68k_trap_status {
	CLASSIC68K_TRAP_CLASSIC = 1,
	CLASSIC68K_TRAP_DARLING = 2,
	CLASSIC68K_TRAP_TODO = 3,
	CLASSIC68K_TRAP_ABSENT = 4,
	CLASSIC68K_TRAP_UNSUPPORTED = 5,
};

struct classic68k_trap_entry {
	uint16_t word;          /* trap word, e.g. 0xA000 */
	const char *name;       /* diagnostic name */
	enum classic68k_trap_status status;
	const char *note;       /* human-readable note */
};

/* Look up trap `word` in the registry.  Returns 0 and fills *out if found,
   -1 if not present (treated as TODO). */
int classic68k_trap_lookup(uint16_t word, struct classic68k_trap_entry *out);

/* Returns the number of entries in the registry. */
size_t classic68k_trap_count(void);

/* Iterate all entries (index 0 .. count-1).  Returns NULL at end. */
const struct classic68k_trap_entry *classic68k_trap_at(size_t index);

/* Path to the registry TSV (set at build time or via CLASSIC68K_TRAPS_TSV). */
extern const char *classic68k_traps_tsv_path;

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_TRAP_REGISTRY_H */
