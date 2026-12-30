/* a5world.c - A5 world, jump table, stack, and process partition (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Classic Mac memory model for a CODE application:
 *   - A5 points to the boundary between the jump table (negative offsets)
 *     and application globals (positive offsets).
 *   - The jump table is a vector of 8-byte entries.
 *   - The stack grows downward from A7.
 *   - The application heap lies between the zone start and ApplLimit.
 *
 * All addresses are guest addresses.
 */
#include "a5world.h"
#include "ppcx.h"   /* mem_alloc, mem_mapped, st32 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Default partition size for an app with no SIZE resource (512 KB). */
#define CLASSIC_DEFAULT_PARTITION (512u * 1024u)
/* Default stack size (1 MB). */
#define CLASSIC_DEFAULT_STACK (1024u * 1024u)
/* Jump table entry size (8 bytes: a 6-byte absolute long jump + 2 bytes). */
#define CLASSIC_JUMP_ENTRY 8u
/* Minimum jump table: one entry for segment 0 itself. */
#define CLASSIC_MIN_JUMP_TABLE (1u * CLASSIC_JUMP_ENTRY)

/* Headroom above the partition for the zone (so SetApplLimit can shrink it). */
#define CLASSIC_ZONE_HEADROOM (1024u * 1024u)

int classic_prepare_memory(uint32_t code0_at, uint32_t jump_table_at,
	uint32_t code_len, uint16_t num_segments,
	uint32_t heap_size, uint32_t stack_size,
	struct classic_memory *mem) {
	if (!mem || code_len < CLASSIC_MIN_JUMP_TABLE) return -1;

	if (heap_size == 0) heap_size = CLASSIC_DEFAULT_PARTITION;
	if (stack_size == 0) stack_size = CLASSIC_DEFAULT_STACK;

	/* The jump table lives at the start of CODE 0.  Its length is derived
	   from the jump table offset stored in CODE 0's first longword
	   (passed in as jump_table_at, which is the offset value, not a guest
	   address).  The jump table offset already accounts for all CODE
	   segments - it is the offset from CODE 0 start to the first
	   executable instruction.  If jump_table_at looks like a guest address
	   (>= code0_at, e.g. from synthetic tests), fall back to the default
	   minimum. */
	uint32_t jump_table_len = CLASSIC_MIN_JUMP_TABLE;
	if (jump_table_at > 0 && jump_table_at < code0_at) {
		jump_table_len = jump_table_at;
	}

	/* A5 is the boundary of the A5 world: jump table and QuickDraw
	   globals below it, application globals above it. */
	uint32_t a5 = code0_at + code_len;

	/* Reserve 48 KiB above A5 for application globals (including QuickDraw
	   globals) so Memory Manager bump allocations never overwrite them. */
	uint32_t globals_reserve = 0xC000u;
	uint32_t heap_start = (a5 + globals_reserve + 0xFFFu) & ~0xFFFu;

	/* ApplLimit: the heap cannot grow beyond this. */
	uint32_t heap_limit = heap_start + heap_size + CLASSIC_ZONE_HEADROOM;

	/* Stack grows downward from this address.  Place it above the heap
	   limit (toward higher addresses). */
	uint32_t stack_top = heap_limit;   /* full-descending stack; first push goes below this */

	/* CODE 0's first executable instruction: after the jump table. */
	uint32_t code0_entry = code0_at + jump_table_len;

	memset(mem, 0, sizeof(*mem));
	mem->code0_at = code0_at;
	mem->app_heap_start = heap_start;
	mem->app_heap_limit = heap_limit;
	mem->stack_top = stack_top;
	mem->a5 = a5;
	mem->jump_table_at = code0_at;   /* jump table is at CODE 0's start */
	mem->jump_table_len = jump_table_len;
	mem->globals_at = a5;
	mem->code0_entry = code0_entry;

	/* Sanity: all addresses must be below 16 MiB for 24-bit addressing. */
	if (heap_limit > 0x01000000u || stack_top > 0x01000000u) return -1;
	return 0;
}

int classic_install_code0(const struct classic_memory *mem,
	const uint8_t *code0_bytes, uint32_t code0_len) {
	if (!mem || !code0_bytes || code0_len == 0) return -1;
	if (!mem_mapped(mem->code0_at, code0_len)) return -1;

	/* Copy CODE 0 into guest memory (big-endian bytes, already in correct
	   order since the resource fork stores them big-endian). */
	memcpy((void *)(uintptr_t)(g_mem + mem->code0_at), code0_bytes, code0_len);
	return 0;
}
