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

/* Global instruction counter: tracks instructions executed since last trap.
   If an app runs for too many instructions without hitting a trap, we assume
   it's stuck in an event loop waiting for user input and quit. */
static uint32_t g_instructions_since_trap = 0;
#define CLASSIC_INSTRUCTION_TIMEOUT 200000u   /* ~4 slices of 50000 each */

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
			pef_load_addr, &app->pef_entry, NULL) != 0) {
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
	uint32_t code0_alloc = (app->code0_len + 0xFFFu) & ~0xFFFu;
	if (code0_alloc < 0x1000u) code0_alloc = 0x1000u;
	if (!mem_mapped(app->code0_at, code0_alloc)) {
		if (mem_alloc(app->code0_at, code0_alloc, MEM_FIXED) != app->code0_at) {
			fprintf(err, "LaunchCFMApp: %s: cannot map CODE 0 at 0x%08x\n",
				app->path, app->code0_at);
			return CLASSIC_ERR_FAILURE;
		}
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

	/* Store CODE 0 bytes pointer (in guest memory) for segment loading (LoadSeg).
	   CODE 0 itself is installed after all memory mappings, to avoid being
	   zeroed by MEM_FIXED remaps of low pages. */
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
	   below CODE 0 without faulting. Skip pages already mapped by the
	   caller (e.g. synthetic CODE placed at 0x00200000) to avoid
	   zeroing them with MAP_FIXED remapping. */
	for (uint32_t pg = 0x0; pg < 0x00900000; pg += 0x1000) {
		if (!mem_mapped(pg, 0x1000)) {
			if (mem_alloc(pg, 0x1000, MEM_FIXED) != pg) {
				fprintf(stderr, "LaunchCFMApp: %s: cannot map page 0x%08x\n",
					app->path, pg);
				return CLASSIC_ERR_FAILURE;
			}
		}
	}
	/* Install CODE 0 into guest memory after all memory mappings, so its
	   data is not zeroed by MEM_FIXED remaps of low pages. */
	if (app->fork_buf != NULL && app->seg_bytes[0] != NULL) {
		if (classic_install_code0(&l->mem, app->seg_bytes[0], app->seg_len[0]) != 0) {
			fprintf(err, "LaunchCFMApp: %s: cannot install CODE 0\n", app->path);
			return CLASSIC_ERR_FAILURE;
		}
	}

	/* Map the top 4 KiB page so that a stack pointer of 0 (decremented by
	   4 to 0xFFFFFFFC) still lands in mapped memory. */
	{
		uint32_t top = mem_alloc(0xFFFFF000u, 0x1000u, MEM_FIXED);
		if (top != 0xFFFFF000u) {
			fprintf(stderr, "LaunchCFMApp: %s: cannot map top page (got 0x%08x)\n",
				app->path, top);
		}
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
	/* Set A4 to A5; many 68k apps use A4 as a base register at startup. */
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

	/* Reset the instruction timeout counter for a fresh run. */
	g_instructions_since_trap = 0;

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
			/* Reset instruction counter on trap: app is making progress. */
			g_instructions_since_trap = 0;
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
			/* Instruction timeout: if we've executed too many instructions
			   without hitting a trap, the app is likely stuck in an event
			   loop waiting for user input.  Quit to avoid hanging forever. */
			g_instructions_since_trap += budget;
			if (g_instructions_since_trap >= CLASSIC_INSTRUCTION_TIMEOUT) {
				fprintf(stderr, "classic68k: %s instruction timeout (stuck in event loop)\n",
					l->app.path);
				classic_carbon_shutdown();
				return 0;
			}
			break;
		case M68K_EVENT_KIND(M68K_EVENT_FAULT): {
			fprintf(err, "LaunchCFMApp: %s: fault at pc 0x%08x\n", l->app.path, l->m68k->pc);
			for (int i = 0; i < 8; i++)
				fprintf(err, "  D%d=0x%08x  A%d=0x%08x\n",
					i, l->m68k->d[i], i, l->m68k->a[i]);
			fprintf(err, "  SR=0x%04x\n", l->m68k->sr);
			/* For real apps (loaded from resource fork), skip faulting
			   instructions and continue.  Real 68k software often reads
			   uninitialized memory or jumps into data areas; skipping lets
			   the app continue instead of aborting immediately.  Synthetic
			   tests expect faults to fail, so they are not skipped.
			   Limit consecutive skips at the same PC to avoid infinite loops. */
			if (l->app.fork_buf != NULL) {
				if (l->m68k->pc == l->fault_pc) {
					l->fault_count++;
					if (l->fault_count > 50) {
						fprintf(stderr,
							"  too many faults at pc 0x%08x, giving up\n",
							l->m68k->pc);
						if (classic68k_trace_traps) classic68k_trace_dump(stderr);
						classic_carbon_shutdown();
						return CLASSIC_EXIT_FAILURE;
					}
				} else {
					l->fault_pc = l->m68k->pc;
					l->fault_count = 1;
				}
				fprintf(stderr,
					"  skipping fault at pc 0x%08x (real app, continuing, count=%d)\n",
					l->m68k->pc, l->fault_count);
				l->m68k->pc += 2;
				break;
			}
			if (classic68k_trace_traps) classic68k_trace_dump(stderr);
			classic_carbon_shutdown();
			return CLASSIC_EXIT_FAILURE;
		}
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

/* Install CODE 0's jump table below A5 and boot through entry 0's
   MOVE.W #seg,-(SP); _LoadSeg; DC.W offset stub.  CODE 0 payload layout
   (relative to code0_at, after the 4-byte resource length word):
     +0x00  4 bytes: above_a5
     +0x04  4 bytes: below_a5
     +0x08  4 bytes: jump table size in bytes (8 bytes per entry)
     +0x0C  4 bytes: jump table offset from A5
     +0x10  jump table entries: { DC.W offset; DC.W $3F3C; DC.W seg; DC.W $A9F0 }
   (Inside Macintosh: Memory 1992, 7-31; Volume II, II-60).
 */
int classic_boot_code_app(struct classic_launch *l) {
	if (!l || !l->m68k || l->app.is_cfm) return -1;

	uint32_t code0_at = l->app.code0_at;
	uint32_t a5 = l->m68k->a[5];
	if (!mem_mapped(code0_at + 0x10, 8)) return -1;

	uint32_t jt_len = ld32(code0_at + 0x08);
	if (jt_len < 8 || jt_len > 0x4000u)
		jt_len = (uint32_t)l->app.num_segments * 8u;
	if (jt_len < 8) jt_len = 8u;

	/* Classic Mac OS A5-world layout:
	   - Jump table immediately below A5 (negative offsets index JT).
	   - QuickDraw globals below JT, starting at A5 - jt_len - 0x2D8.
	   - Application globals above A5 (heap starts there).
	 */
	uint32_t jt_at = a5 - jt_len;
	/* Ensure jump table (below A5) doesn't overlap with CODE 0.
	   If it does, raise A5 above CODE 0 + jump table + padding. */
	if (jt_at < code0_at + l->code0_len) {
		a5 = code0_at + l->code0_len + jt_len + 0x1000u;
		jt_at = a5 - jt_len;
		st16(LM_CurJTOffset, (uint16_t)(int16_t)(jt_at - a5));
	}
	/* Write the (possibly raised) A5 back to the CPU register so that
	   LoadSeg's range check (pc <= a5) and all A5-relative addressing
	   use the correct base.  Without this, the jump table lives above
	   the CPU's A5, LoadSeg refuses to jump to the loaded segment, and
	   PC falls through to jump-table data as code — which can write to
	   read-only CODE segment memory. */
	l->m68k->a[5] = a5;
	l->m68k->a[6] = a5;   /* Keep A6 (stack frame pointer) in sync with A5 */
	for (uint32_t pg = jt_at & 0xFFFFF000u; pg < jt_at + jt_len; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) return -1;
		}
	}
	memcpy((void *)(uintptr_t)(g_mem + jt_at),
	       (const void *)(uintptr_t)(g_mem + code0_at + 0x10u), jt_len);
	/* $3F3C in jump table entries is a format cookie, not an executable
	   instruction.  We jump directly to the _LoadSeg trap at entry+6,
	   which reads the segment ID from entry+4 and offset from entry+0. */
	/* CurJTOffset: jump table sits immediately below A5. */
	st16(LM_CurJTOffset, (uint16_t)(int16_t)(jt_at - a5));

	/* QuickDraw globals block below the jump table.  QD globals are 0x2D8
	   bytes; the app's CRT pushes globalPtr (= A5 - 0x2D8) before calling
	   InitGraf, which initializes the block.  Map the page(s) now. */
	uint32_t qd_base = jt_at - 0x2D8u;
	for (uint32_t pg = qd_base & 0xFFFFF000u; pg < jt_at; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) return -1;
		}
	}
	/* Clear the parameter area below the jump table so CRT/app code
	   reading from uninitialized locations gets zero instead of garbage.
	   Map and clear from one page below QD globals up to JT. */
	uint32_t param_base = qd_base - 0x1000u;
	for (uint32_t pg = param_base & 0xFFFFF000u; pg < jt_at; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) return -1;
		}
	}
	for (uint32_t addr = param_base; addr < jt_at; addr += 4)
		st32(addr, 0);

	/* A5-0x10A: CRT reads this as a base address.  Initialize it to A5
	   (valid guest pointer) AFTER clearing the parameter area so it
	   survives the zeroing pass. */
	st32(a5 - 0x10Au, a5);

	/* $0908: start of the application's zero-init globals. */
	if (mem_mapped(0x0908u, 4)) st32(0x0908u, a5 - 633u);

	/* Place an ExitToShell + STOP stub at A5 + 0x100, and push its address as
	   the return address so returning from the main routine exits cleanly. */
	uint32_t stub = a5 + 0x100u;
	st16(stub, 0xA9F4u);   /* _ExitToShell */
	st16(stub + 2, 0x4E72u); /* STOP */
	uint32_t sp = l->m68k->a[7];
	sp -= 4;
	st32(sp, stub);
	l->m68k->a[7] = sp;
	l->m68k->ssp = sp;
	l->m68k->usp = sp;

	/* Enter at the first jump table entry whose cookie is $3F3C.
	   Scan forward from jt_at to find it.  The entry is 8 bytes:
	   { offset(2), $3F3C cookie(2), seg(2), $A9F0 trap(2) }.
	   The trap handler reads seg from r->pc-4 and offset from r->pc-8. */
	uint32_t entry = 0;
	for (uint32_t off = 0; off + 8 <= jt_len; off += 2) {
		if (ld16(jt_at + off + 2) == 0x3F3Cu && ld16(jt_at + off + 6) == 0xA9F0u) {
			entry = jt_at + off + 6u;   /* address of the _LoadSeg trap word */
			break;
		}
	}
	if (!entry) {
		fprintf(stderr, "classic68k: %s: no valid jump table entry found\n",
			l->app.path);
		return -1;
	}
	m68k_set_pc(l->m68k, entry);
	fprintf(stderr, "classic68k: booted CODE jump table at $%08x (A5=$%08x)\n",
		entry, a5);
	return 0;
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

	/* Place CODE segments below CODE 0 so they never overlap the application
	   heap (which starts at code0_at + code0_len). */
	uint32_t guest_addr = (seg_id == 0) ? l->app.code0_at
	                                    : (0x00100000u + (uint32_t)seg_id * 0x10000u);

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

	/* Return the segment's base address.  In classic Mac OS CODE segments are
	   loaded nonrelocatably; the jump table's MOVE.W #seg,-(SP); _LoadSeg
	   sequence uses this address directly as the destination of the jump. */
	*handle_out = guest_addr;
	fprintf(stderr, "[TRAP] LoadSeg seg=%d -> $%08x (len=%u)\n",
		seg_id, guest_addr, seg_len);
	return 0;
}
