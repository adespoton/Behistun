#ifndef CLASSICPPC_A5WORLD_H
#define CLASSICPPC_A5WORLD_H

#include <stdint.h>
#include <stddef.h>

/* a5world.h - PPC A5 world, jump table, stack, and process partition.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Classic Mac memory model for a PPC CODE application:
 *   - A5 points to the boundary between application globals (positive
 *     offsets) and the jump table / QD globals (negative offsets).
 *   - RTOC (r2) points to the TOC (Table of Contents) for global data.
 *   - The stack grows downward from A7.
 *   - The application heap lies between the zone start and ApplLimit.
 *
 * All addresses are guest addresses.
 */
#include "ppcx.h"

/* classicppc_memory - memory map for a PPC classic application. */
struct classicppc_memory {
	uint32_t code_at;       /* guest address of PEF code section */
	uint32_t code_len;      /* length of PEF code section */
	uint32_t app_heap_start; /* start of application heap */
	uint32_t app_heap_limit; /* ApplLimit - heap cannot grow beyond this */
	uint32_t stack_top;     /* stack grows downward from this address */
	uint32_t a5;            /* A5 boundary (jump table below, globals above) */
	uint32_t toc;           /* RTOC (r2) - Table of Contents */
	uint32_t jump_table_at; /* guest address of jump table */
	uint32_t jump_table_len; /* length of jump table in bytes */
	uint32_t globals_at;    /* guest address of application globals */
	uint32_t code_entry;    /* guest entry point */
};

#ifdef __cplusplus
extern "C" {
#endif

/* Default partition size for an app with no SIZE resource (512 KB). */
#define CLASSICPPC_DEFAULT_PARTITION (512u * 1024u)
/* Default stack size (1 MB). */
#define CLASSICPPC_DEFAULT_STACK (1024u * 1024u)

/* Headroom above the partition for the zone (so SetApplLimit can shrink it). */
#define CLASSICPPC_ZONE_HEADROOM (1024u * 1024u)

/* Prepare the application's memory map given PEF code at `code_at` with
   `code_len` bytes, `heap_size`, and `stack_size`.  Fills *mem with guest
   addresses.  Returns 0 on success, -1 on error. */
int classicppc_prepare_memory(uint32_t code_at, uint32_t code_len,
	uint32_t heap_size, uint32_t stack_size,
	struct classicppc_memory *mem);

/* Returns the initial A5 value for the PPC CPU. */
static inline uint32_t classicppc_initial_a5(const struct classicppc_memory *mem) {
	return mem->a5;
}

/* Returns the initial stack pointer (A7/r1) for the PPC CPU. */
static inline uint32_t classicppc_initial_sp(const struct classicppc_memory *mem) {
	return mem->stack_top;
}

/* Returns the initial PC for the PPC CPU (PEF entry point). */
static inline uint32_t classicppc_initial_pc(const struct classicppc_memory *mem) {
	return mem->code_entry;
}

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_A5WORLD_H */
