/* classic_run.c - the 68k run loop for a classic CODE application (Phase 3).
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
#include "classic_run.h"

#include "ppcx.h"   /* guest_call, mem_init, mem_mapped, st32, ld32 */
#include "lowmem.h"
#include "classic68k_bridge.h"
#include "classic_mem.h"   /* classic_mem_init */
#include "classic_res.h"   /* classic_res_init */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int classic_launch_prepare(struct classic_launch *l, struct classic_app *app,
	FILE *err) {
	if (!l || !app) return CLASSIC_ERR_FAILURE;
	memset(l, 0, sizeof(*l));
	l->app = *app;

	/* Allocate guest memory for CODE 0. */
	if (!mem_mapped(app->code0_at, app->code0_len)) {
		fprintf(err, "LaunchCFMApp: %s: CODE 0 at 0x%08x is not mapped\n",
			app->path, app->code0_at);
		return CLASSIC_ERR_FAILURE;
	}

	/* Prepare the memory map (A5 world, stack, heap, jump table). */
	if (classic_prepare_memory(app->code0_at, app->jump_table_at,
		app->code0_len, app->a5_world_size, app->stack_size,
		&l->mem) != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot prepare memory map\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}

	/* Install CODE 0 into guest memory. */
	if (classic_install_code0(&l->mem, (const uint8_t *)(uintptr_t)(g_mem + app->code0_at),
		app->code0_len) != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot install CODE 0\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}

	/* Initialize the Memory Manager over the application heap. */
	if (classic_mem_init(l->mem.app_heap_start, l->mem.app_heap_limit) != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot initialize Memory Manager\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}

	/* Store CODE 0 bytes (in guest memory) for segment loading (LoadSeg). */
	l->code0_bytes = (const uint8_t *)(uintptr_t)(g_mem + app->code0_at);
	l->code0_len = app->code0_len;

	/* Map the low-memory block (guest address 0) if not already mapped. */
	if (!mem_mapped(0, 0x1000)) {
		mem_alloc(0, 0x1000, MEM_FIXED);   /* returns 0 on success at addr 0: check mem_mapped instead */
		if (!mem_mapped(0, 0x1000)) {
			fprintf(err, "LaunchCFMApp: %s: cannot map low-memory block\n", app->path);
			return CLASSIC_ERR_FAILURE;
		}
	}

	/* Initialize low-memory globals. */
	classic_lowmem_init(0, l->mem.a5, l->mem.app_heap_limit, l->mem.a5);

	/* Create the 68k CPU (68000, 24-bit addressing). */
	l->m68k = m68k_create(M68K_MODEL_68000, 0, M68K_ADDR_24);
	if (!l->m68k) {
		fprintf(err, "LaunchCFMApp: %s: cannot create 68k CPU\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}
	m68k_set_pc(l->m68k, classic_initial_pc(&l->mem));
	m68k_set_sp(l->m68k, classic_initial_sp(&l->mem));
	/* Set A5 (address register 5 is index 5). */
	l->m68k->a[5] = classic_initial_a5(&l->mem);

	/* Set up the trap dispatch context. */
	l->dispatch.m68k = l->m68k;
	l->dispatch.bridge = NULL;   /* no PPC bridge functions registered yet */
	l->dispatch.cpu = NULL;      /* set by caller before classic_run */
	l->dispatch.lm_base = 0;
	l->dispatch.launch = l;      /* back-pointer for LoadSeg */

	fprintf(stderr, "classic68k: launched %s (A5=0x%08x, PC=0x%08x, SP=0x%08x, heap=0x%08x-0x%08x)\n",
		app->path, l->m68k->a[5], l->m68k->pc, l->m68k->a[7],
		l->mem.app_heap_start, l->mem.app_heap_limit);
	return 0;
}

int classic_run(struct classic_launch *l, FILE *err) {
	if (!l || !l->m68k) return CLASSIC_EXIT_FAILURE;

	uint32_t budget = 50000u;   /* instructions between host polls (like Darling) */
	for (;;) {
		uint32_t ev = m68k_run(l->m68k, budget);
		switch (M68K_EVENT_KIND(ev)) {
		case M68K_EVENT_KIND(M68K_EVENT_BRIDGE): {
			/* A-line trap: dispatch it. */
			enum classic_dispatch_result result;
			if (classic_dispatch_trap(&l->dispatch,
				(uint16_t)M68K_EVENT_ARG(ev), &result) != 0) {
				fprintf(err, "LaunchCFMApp: %s: trap dispatch failed\n", l->app.path);
				if (classic68k_trace_traps) classic68k_trace_dump(stderr);
				return CLASSIC_EXIT_FAILURE;
			}
			if (result == CLASSIC_DISPATCH_EXIT) {
				fprintf(stderr, "classic68k: %s exited cleanly (ExitToShell)\n", l->app.path);
				if (classic68k_trace_traps) classic68k_trace_dump(stderr);
				return 0;
			}
			break;
		}
		case M68K_EVENT_KIND(M68K_EVENT_HALT):
			fprintf(stderr, "classic68k: %s halted (STOP instruction)\n", l->app.path);
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			return 0;
		case M68K_EVENT_KIND(M68K_EVENT_POLL):
			/* Sync the host clock into low memory between slices. */
			classic_lowmem_clock_sync();
			break;
		case M68K_EVENT_KIND(M68K_EVENT_FAULT):
			fprintf(err, "LaunchCFMApp: %s: fault at pc 0x%08x\n", l->app.path, l->m68k->pc);
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			return CLASSIC_EXIT_FAILURE;
		default:
			fprintf(err, "LaunchCFMApp: %s: unknown event kind %u\n", l->app.path,
				M68K_EVENT_KIND(ev));
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			return CLASSIC_EXIT_FAILURE;
		}
	}
}

void classic_launch_free(struct classic_launch *l) {
	if (!l) return;
	if (l->m68k) m68k_destroy(l->m68k);
	l->m68k = NULL;
	classic_free_app(&l->app);
	memset(&l->mem, 0, sizeof(l->mem));
	memset(&l->dispatch, 0, sizeof(l->dispatch));
}

/* Load a CODE segment by ID (LoadSeg trap handler).
   For the initial profile, only CODE 0 is supported: it returns a handle
   (pointer to a master pointer) into CODE 0's memory in guest space.
   Returns 0 on success (fills *handle_out), -1 if not found/unsupported. */
int classic_load_seg(struct classic_launch *l, uint16_t seg_id, uint32_t *handle_out) {
	if (!l || !handle_out) return -1;

	if (seg_id == 0 && l->code0_bytes && l->code0_len > 0) {
		/* Build a handle: allocate a master pointer in the application heap,
		   store the CODE 0 address in it, return the master pointer address. */
		uint32_t block_addr = l->mem.code0_at;   /* CODE 0 lives at code0_at */
		/* Allocate 4 bytes for the master pointer in the heap.  For the
		   initial profile, place it just above the jump table. */
		uint32_t master_ptr_addr = l->mem.globals_at;
		if (!mem_mapped(master_ptr_addr, 4)) return -1;
		st32(master_ptr_addr, block_addr);
		*handle_out = master_ptr_addr;
		fprintf(stderr, "[TRAP] LoadSeg seg=0 -> handle $%08x (CODE 0 at $%08x)\n",
			*handle_out, block_addr);
		return 0;
	}

	/* Segment IDs > 0 are not yet supported. */
	fprintf(stderr, "[TRAP] LoadSeg seg=%u (not yet supported)\n", seg_id);
	return -1;
}
