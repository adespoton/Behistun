/* a5world.c - PPC A5 world, jump table, stack, and process partition.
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
#include "a5world.h"
#include "ppcx.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int classicppc_prepare_memory(uint32_t code_at, uint32_t code_len,
	uint32_t heap_size, uint32_t stack_size,
	struct classicppc_memory *mem)
{
	if (!mem || code_len < 4) return -1;

	if (heap_size == 0) heap_size = CLASSICPPC_DEFAULT_PARTITION;
	if (stack_size == 0) stack_size = CLASSICPPC_DEFAULT_STACK;

	/* A5 is the boundary of the A5 world: application globals above it,
	   jump table and QuickDraw globals below it. */
	uint32_t a5 = code_at + code_len;

	/* Reserve 48 KiB above A5 for application globals. */
	uint32_t globals_reserve = 0xC000u;
	uint32_t heap_start = (a5 + globals_reserve + 0xFFFu) & ~0xFFFu;

	/* ApplLimit: the heap cannot grow beyond this. */
	uint32_t heap_limit = heap_start + heap_size + CLASSICPPC_ZONE_HEADROOM;

	/* Stack grows downward from this address. */
	uint32_t stack_top = heap_limit;

	/* PEF code entry point. */
	uint32_t code_entry = code_at;

	memset(mem, 0, sizeof(*mem));
	mem->code_at = code_at;
	mem->code_len = code_len;
	mem->app_heap_start = heap_start;
	mem->app_heap_limit = heap_limit;
	mem->stack_top = stack_top;
	mem->a5 = a5;
	mem->toc = a5;   /* RTOC = A5 for PPC */
	mem->jump_table_at = code_at;   /* jump table is at CODE start */
	mem->jump_table_len = 8u;   /* minimum: one entry for segment 0 */
	mem->globals_at = a5;
	mem->code_entry = code_entry;

	/* Sanity: all addresses must be below 16 MiB for 24-bit addressing. */
	if (heap_limit > 0x01000000u || stack_top > 0x01000000u) return -1;
	return 0;
}
