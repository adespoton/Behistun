#ifndef CLASSIC68K_A5WORLD_H
#define CLASSIC68K_A5WORLD_H

#include <stdint.h>
#include <stddef.h>

/* a5world.h - A5 world, jump table, stack, and process partition for a
 * classic 68000 CODE application (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Classic Mac memory model for a CODE application:
 *   - A5 points to the boundary between the jump table (negative offsets)
 *     and application globals (positive offsets).
 *   - The jump table is a vector of 8-byte entries, one per CODE segment,
 *     each containing a branch to the segment's entry point.
 *   - The stack grows downward from A7.
 *   - The application heap lies between the stack top and ApplLimit.
 *
 * All addresses are guest addresses (uint32 offsets into ppcx's reservation).
 */

#ifdef __cplusplus
extern "C" {
#endif

/* The result of preparing an application's memory: all guest addresses. */
struct classic_memory {
	uint32_t app_heap_start;  /* start of the application heap (zone) */
	uint32_t app_heap_limit;  /* ApplLimit: the heap cannot grow beyond this */
	uint32_t stack_top;       /* initial stack pointer (A7) */
	uint32_t a5;              /* A5: boundary between jump table and globals */
	uint32_t jump_table_at;   /* guest address of the jump table (negative from A5) */
	uint32_t jump_table_len;  /* size of the jump table in bytes */
	uint32_t globals_at;      /* start of application globals (positive from A5) */
	uint32_t code0_at;        /* guest address of CODE 0's start (for install) */
	uint32_t code0_entry;     /* guest address of CODE 0's first executable instruction */
};

/* Prepare the application's memory map given CODE 0 at `code0_at` with
   `jump_table_at` offset (from CODE 0's start), `num_segments` CODE segments,
   and `code_len` bytes.  Fills *mem with guest addresses. Returns 0 on
   success, -1 on error. */
int classic_prepare_memory(uint32_t code0_at, uint32_t jump_table_at,
	uint32_t code_len, uint16_t num_segments,
	uint32_t heap_size, uint32_t stack_size,
	struct classic_memory *mem);

/* Install the jump table and CODE 0 into guest memory at the addresses
   computed by classic_prepare_memory.  `code0_bytes`/`code0_len` are the
   CODE 0 resource bytes. Returns 0 on success. */
int classic_install_code0(const struct classic_memory *mem,
	const uint8_t *code0_bytes, uint32_t code0_len);

/* Returns the initial A5 value for the 68k CPU. */
static inline uint32_t classic_initial_a5(const struct classic_memory *mem) {
	return mem->a5;
}

/* Returns the initial stack pointer (A7) for the 68k CPU. */
static inline uint32_t classic_initial_sp(const struct classic_memory *mem) {
	return mem->stack_top;
}

/* Returns the initial PC for the 68k CPU (CODE 0's entry point). */
static inline uint32_t classic_initial_pc(const struct classic_memory *mem) {
	return mem->code0_entry;
}

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_A5WORLD_H */
