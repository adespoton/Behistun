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
#include "classic_qd.h"    /* classic_qd_shutdown */
#include "classic_carbon.h" /* classic_carbon_init/poll/shutdown */
#include "classic_pef.h"   /* classic_pef_load */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int classic_launch_prepare(struct classic_launch *l, struct classic_app *app,
	classic68k_bridge_t *bridge, void *cpu, FILE *err) {
	if (!l || !app) return CLASSIC_ERR_FAILURE;
	memset(l, 0, sizeof(*l));
	l->app = *app;
	l->app.fork_buf = app->fork_buf;

	/* CFM/PEF application: load the PEF container into guest memory
	   instead of CODE 0. */
	if (app->is_cfm) {
		uint32_t pef_load_addr = 0x00200000u;   /* default PEF load address */
		if (!mem_mapped(pef_load_addr, app->pef_len)) {
			if (mem_alloc(pef_load_addr, app->pef_len, MEM_FIXED) != pef_load_addr) {
				fprintf(err, "LaunchCFMApp: %s: cannot map PEF load address\n",
					app->path);
				return CLASSIC_ERR_FAILURE;
			}
		}
		if (classic_pef_load(app->pef_buf, app->pef_len,
			pef_load_addr, &app->pef_entry) != 0) {
			fprintf(err, "LaunchCFMApp: %s: cannot load PEF container\n",
				app->path);
			return CLASSIC_ERR_FAILURE;
		}
		app->pef_at = pef_load_addr;

		/* Prepare the memory map over the PEF code section. */
		if (classic_prepare_memory(app->pef_entry, app->pef_entry,
			app->pef_len, 0,
			app->a5_world_size, app->stack_size,
			&l->mem) != 0) {
			fprintf(err, "LaunchCFMApp: %s: cannot prepare memory map\n", app->path);
			return CLASSIC_ERR_FAILURE;
		}

		/* Store PEF info for reference. */
		l->code0_bytes = (const uint8_t *)(uintptr_t)(g_mem + app->pef_at);
		l->code0_len = app->pef_len;

		goto skip_code0;
	}

	/* Allocate guest memory for CODE 0. */
	if (!mem_mapped(app->code0_at, app->code0_len)) {
		fprintf(err, "LaunchCFMApp: %s: CODE 0 at 0x%08x is not mapped\n",
			app->path, app->code0_at);
		return CLASSIC_ERR_FAILURE;
	}

	/* Prepare the memory map (A5 world, stack, heap, jump table). */
	if (classic_prepare_memory(app->code0_at, app->jump_table_at,
		app->code0_len, app->num_segments,
		app->a5_world_size, app->stack_size,
		&l->mem) != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot prepare memory map\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}

skip_code0:
	/* Initialize the Memory Manager over the application heap. */
	if (classic_mem_init(l->mem.app_heap_start, l->mem.app_heap_limit) != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot initialize Memory Manager\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}

	/* Map the application heap so direct memory access (e.g. through A5/A6)
	   works before any Memory Manager allocation. */
	uint32_t heap_pg_start = l->mem.app_heap_start & 0xFFFFF000u;
	uint32_t heap_pg_end = (l->mem.app_heap_limit + 0xFFFu) & 0xFFFFF000u;
	for (uint32_t pg = heap_pg_start; pg < heap_pg_end; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
				fprintf(err, "LaunchCFMApp: %s: cannot map application heap\n", app->path);
				return CLASSIC_ERR_FAILURE;
			}
		}
	}

	/* Store CODE 0 bytes (in guest memory) for segment loading (LoadSeg). */
	l->code0_bytes = (const uint8_t *)(uintptr_t)(g_mem + app->code0_at);
	l->code0_len = app->code0_len;

	/* Map the low-memory block (guest address 0) if not already mapped. */
	if (!mem_mapped(0, 0x4000)) {
		mem_alloc(0, 0x4000, MEM_FIXED);   /* returns 0 on success at addr 0: check mem_mapped instead */
		if (!mem_mapped(0, 0x4000)) {
			fprintf(err, "LaunchCFMApp: %s: cannot map low-memory block\n", app->path);
			return CLASSIC_ERR_FAILURE;
		}
	}
	/* Map a large region below CODE 0 so software can jump to addresses
	   below CODE 0 without faulting. Map 2MB from 0x0-0x200000. */
	if (!mem_mapped(0x0, 0x200000)) {
		if (mem_alloc(0x0, 0x200000, MEM_FIXED) != 0x0) {
			fprintf(stderr, "LaunchCFMApp: %s: cannot map low-memory region\n", app->path);
			return CLASSIC_ERR_FAILURE;
		}
	}
	/* Map a large region below CODE 0 so software can jump to addresses
	   below CODE 0 without faulting. Map 2MB from 0x0-0x200000. */
	if (!mem_mapped(0x0, 0x200000)) {
		mem_alloc(0x0, 0x200000, MEM_FIXED);
	}

	/* Map the stack region (full-descending) with headroom on both sides so
	   positive displacements from SP also land in mapped memory. */
	uint32_t stack_pg_bot = (l->mem.stack_top - 0x10000u) & 0xFFFFF000u;
	uint32_t stack_pg_top = (l->mem.stack_top + 0x4000u) & 0xFFFFF000u;
	for (uint32_t pg = stack_pg_bot; pg <= stack_pg_top; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
				fprintf(err, "LaunchCFMApp: %s: cannot map stack page 0x%08x\n", app->path, pg);
				return CLASSIC_ERR_FAILURE;
			}
		}
	}

	/* Initialize low-memory globals. */
	classic_lowmem_init(0, l->mem.a5, l->mem.app_heap_limit, l->mem.a5);

	/* Initialize the Resource Manager with the resource fork data. */
	classic_res_init(l->app.fork_at, l->app.fork_len, l->app.fork_buf);

	/* Create the 68k CPU. CFM/PEF apps use 32-bit addressing; CODE apps use 24-bit. */
	l->m68k = m68k_create(M68K_MODEL_68000, 0,
		app->is_cfm ? M68K_ADDR_32 : M68K_ADDR_24);
	if (!l->m68k) {
		fprintf(err, "LaunchCFMApp: %s: cannot create 68k CPU\n", app->path);
		return CLASSIC_ERR_FAILURE;
	}
	if (app->is_cfm) {
		/* CFM/PEF: entry point is the PEF code section start. */
		m68k_set_pc(l->m68k, app->pef_entry);
	} else {
		m68k_set_pc(l->m68k, classic_initial_pc(&l->mem));
	}
	m68k_set_sp(l->m68k, classic_initial_sp(&l->mem));
	/* Set A5 (address register 5 is index 5). */
	l->m68k->a[5] = classic_initial_a5(&l->mem);
	/* Set A2 to the application code base (conventional Mac startup value;
	   used by JSR (d,A2) indirect calls through the jump table). */
	if (!app->is_cfm) {
		l->m68k->a[2] = app->code0_at;
	}
	/* Set A6 to A5 (stack frame pointer; applications use LINK/UNLK with A6). */
	l->m68k->a[6] = l->m68k->a[5];
	/* Set A4 to A5 as well; many 68k apps use A4 as a scratch/base register
	   at startup and expect it to point to application globals or code. */
	l->m68k->a[4] = l->m68k->a[5];

	/* Set up the trap dispatch context. */
	l->dispatch.m68k = l->m68k;
	l->dispatch.bridge = bridge;   /* PPC bridge for DARLING trap forwarding */
	l->dispatch.cpu = cpu;         /* ppcx cpu_t for guest_call */
	l->dispatch.lm_base = 0;
	l->dispatch.launch = l;      /* back-pointer for LoadSeg */

	fprintf(stderr, "classic68k: launched %s (A5=0x%08x, PC=0x%08x, SP=0x%08x, heap=0x%08x-0x%08x)\n",
		app->path, l->m68k->a[5], l->m68k->pc, l->m68k->a[7],
		l->mem.app_heap_start, l->mem.app_heap_limit);

	return 0;
}

int classic_run(struct classic_launch *l, FILE *err) {
	if (!l || !l->m68k) return CLASSIC_EXIT_FAILURE;

	/* Initialize the Carbon front end before running the 68k code. */
	if (classic_carbon_init() != 0) {
		fprintf(err, "LaunchCFMApp: %s: cannot initialize Carbon front end\n", l->app.path);
		return CLASSIC_EXIT_FAILURE;
	}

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
				classic_carbon_shutdown();
				return 0;
			}
			break;
		}
		case M68K_EVENT_KIND(M68K_EVENT_HALT):
			fprintf(stderr, "classic68k: %s halted (STOP instruction)\n", l->app.path);
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			classic_carbon_shutdown();
			return 0;
		case M68K_EVENT_KIND(M68K_EVENT_POLL):
			/* Sync the host clock into low memory between slices. */
			classic_lowmem_clock_sync();
			/* Poll Carbon events (window updates, key presses, Command-Q). */
			if (classic_carbon_poll() != 0) {
				/* Command-Q requested: quit the application. */
				fprintf(stderr, "classic68k: %s quit via Command-Q\n", l->app.path);
				classic_carbon_shutdown();
				return 0;
			}
			break;
		case M68K_EVENT_KIND(M68K_EVENT_FAULT):
			fprintf(err, "LaunchCFMApp: %s: fault at pc 0x%08x\n", l->app.path, l->m68k->pc);
			for (int i = 0; i < 8; i++)
				fprintf(err, "  D%d=0x%08x  A%d=0x%08x\n",
					i, l->m68k->d[i], i, l->m68k->a[i]);
			fprintf(err, "  SR=0x%04x\n", l->m68k->sr);
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			classic_carbon_shutdown();
			return CLASSIC_EXIT_FAILURE;
		default:
			fprintf(err, "LaunchCFMApp: %s: unknown event kind %u\n", l->app.path,
				M68K_EVENT_KIND(ev));
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			classic_carbon_shutdown();
			return CLASSIC_EXIT_FAILURE;
		}
	}
}

void classic_launch_free(struct classic_launch *l) {
	if (!l) return;
	if (l->m68k) m68k_destroy(l->m68k);
	l->m68k = NULL;
	classic_carbon_shutdown();   /* shut down Carbon front end */
	classic_free_app(&l->app);
	classic_res_shutdown();   /* drop g_res_fork_buf (now freed by classic_free_app) */
	classic_qd_shutdown();    /* reset QD/window/event state */
	memset(&l->mem, 0, sizeof(l->mem));
	memset(&l->dispatch, 0, sizeof(l->dispatch));
}

/* Load a CODE segment by ID (LoadSeg trap handler).
   Loads the CODE segment from the resource fork buffer into guest memory
   and returns a handle (master pointer address) to it.  Returns 0 on
   success (fills *handle_out), -1 if not found/unsupported. */
int classic_load_seg(struct classic_launch *l, uint16_t seg_id, uint32_t *handle_out) {
	if (!l || !handle_out) return -1;

	/* Check if this CODE segment is available in the resource fork buffer. */
	if (seg_id >= l->app.num_segments || !l->app.seg_bytes[seg_id]) {
		/* Segment IDs > available range are not yet supported. */
		fprintf(stderr, "[TRAP] LoadSeg seg=%u (not yet supported)\n", seg_id);
		return -1;
	}

	const uint8_t *seg_bytes = l->app.seg_bytes[seg_id];
	uint32_t seg_len = l->app.seg_len[seg_id];

	/* Handle unknown length sentinel (0xFFFFFFFF from resource fork). */
	if (seg_len == 0 || seg_len == 0xFFFFFFFFu) seg_len = 0x00010000u;   /* 64 KiB default */

	/* Find where to place this CODE segment in guest memory.
	   For the initial profile, place CODE segments at contiguous addresses
	   starting at CODE 0's guest address. */
	uint32_t guest_addr = l->app.code0_at + (uint32_t)seg_id * 0x10000u;

	/* Ensure the target pages are mapped. */
	uint32_t alloc_len = (seg_len + 0xFFF) & ~0xFFF;
	if (!mem_mapped(guest_addr, alloc_len)) {
		if (mem_alloc(guest_addr, alloc_len, MEM_FIXED) != guest_addr) {
			fprintf(stderr, "LaunchCFMApp: %s: cannot map CODE %d at 0x%08x\n",
				l->app.path, seg_id, guest_addr);
			return -1;
		}
	}

	/* Copy CODE segment into guest memory (big-endian bytes, already in
	   correct order since the resource fork stores them big-endian). */
	memcpy((void *)(uintptr_t)(g_mem + guest_addr), seg_bytes, seg_len);

	/* Build a handle: allocate a master pointer in the application heap,
	   store the CODE segment address in it, return the master pointer
	   address. */
	uint32_t master_ptr_addr = l->mem.globals_at + (uint32_t)seg_id * 4u;
	if (!mem_mapped(master_ptr_addr, 4)) {
		if (mem_alloc(master_ptr_addr, 4, MEM_FIXED) != master_ptr_addr) {
			fprintf(stderr, "LaunchCFMApp: %s: cannot map master pointer at 0x%08x\n",
				l->app.path, master_ptr_addr);
			return -1;
		}
	}
	st32(master_ptr_addr, guest_addr);
	*handle_out = master_ptr_addr;
	fprintf(stderr, "[TRAP] LoadSeg seg=%d -> handle $%08x (CODE at $%08x, len=%u)\n",
		seg_id, *handle_out, guest_addr, seg_len);
	return 0;
}
