/* classicppc_run.c - the PPC run loop for a classic PowerPC application
   (Phase 3+).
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
#include "classicppc_run.h"
#include "classic_ppc.h"
#include "classic_mem.h"
#include "classic_res.h"
#include "classic_qd.h"
#include "classic_carbon.h"
#include "lowmem.h"
#include "a5world.h"
#include "trap_dispatch.h"
#include "trap_registry.h"
#include "resource_fork.h"
#include "classic_pef.h"
#include "ppcx.h"

#include <stdio.h>
#include <string.h>

/* Instruction budget between host polls (like Darling). */
#define CLASSICPPC_BUDGET 50000u
/* Fault skip limit: skip at most this many faults at the same PC. */
#define CLASSICPPC_FAULT_LIMIT 50u
/* Instruction timeout: instructions without a trap before we assume stuck. */
#define CLASSICPPC_INSTRUCTION_TIMEOUT 200000u

static uint32_t g_instructions_since_trap = 0;

/* Run a slice of up to `budget` instructions on the PPC engine.  Returns an
   event kind (CPU_EVENT_*) and stores the trap word in *arg if the event is
   a bridge (A-line trap). */
static uint32_t classicppc_run_slice(cpu_t *c, uint32_t budget, uint32_t *arg) {
    for (uint32_t i = 0; i < budget; i++) {
        cpu_step(c);
        if (c->stop) {
            c->stop = 0;
            if (c->trap_word) {
                *arg = c->trap_word;
                c->trap_word = 0;
                return CPU_EVENT_BRIDGE;
            }
            return CPU_EVENT_HALT;
        }
    }
    return 0; /* budget exhausted, no event */
}

int classicppc_launch_prepare(struct classicppc_launch *l,
	struct classicppc_app *app,
	void *cpu, FILE *err)
{
	if (!l || !app) return CLASSICPPC_ERR_FAILURE;
	memset(l, 0, sizeof(*l));
	l->app = *app;
	l->app.pef_buf = app->pef_buf;

	/* Load the trap registry so trap dispatch can look up trap words. */
	if (classicppc_trap_load("build/traps.tsv") != 0 &&
	    classicppc_trap_load("traps.tsv") != 0) {
		fprintf(err, "classicppc: %s: cannot load trap registry\n",
			app->path);
		return CLASSICPPC_ERR_FAILURE;
	}

	/* CFM/PEF application: load the PEF container into guest memory. */
	if (!app->pef_buf || app->pef_len == 0) {
		fprintf(err, "classicppc: %s: no PEF container\n", app->path);
		return CLASSICPPC_ERR_FAILURE;
	}

	/* The PEF container starts at offset 0 of pef_buf (the data fork).
	   pef_at is a guest load address for standalone PEF files, or a
	   cfrg.data_offset hint for CFM apps — either way, the PEF magic
	   ("Joy!peffpwpc") is at offset 0 of pef_buf. */
	uint8_t *pef_buf = app->pef_buf;
	uint32_t pef_len = app->pef_len;

	/* Default PEF load address: 0x00200000 (classic Mac CODE 0 address). */
	uint32_t pef_load_addr = 0x00200000u;
	uint32_t toc_base = 0;   /* RTOC from PEF data section */
	if (!mem_mapped(pef_load_addr, pef_len)) {
		if (mem_alloc(pef_load_addr, pef_len, MEM_FIXED) != pef_load_addr) {
			fprintf(err, "classicppc: %s: cannot map PEF load address\n",
				app->path);
			return CLASSICPPC_ERR_FAILURE;
		}
	}
	if (classic_pef_load(pef_buf, pef_len,
		pef_load_addr, &app->pef_entry, &toc_base) != 0) {
		fprintf(err, "classicppc: %s: cannot load PEF container\n",
			app->path);
		return CLASSICPPC_ERR_FAILURE;
	}
	app->pef_at = pef_load_addr;

	/* Prepare the memory map over the PEF code section. */
	if (classicppc_prepare_memory(app->pef_entry, app->pef_len,
		app->a5_world_size, app->stack_size,
		&l->mem) != 0) {
		fprintf(err, "classicppc: %s: cannot prepare memory map\n",
			app->path);
		return CLASSICPPC_ERR_FAILURE;
	}

	/* Override RTOC (TOC base) from PEF data section if available. */
	if (toc_base != 0) l->mem.toc = toc_base;

	/* Store PEF info for reference. */
	l->app.pef_at = pef_load_addr;

	/* Initialize the Memory Manager over the application heap. */
	if (classic_mem_init(l->mem.app_heap_start, l->mem.app_heap_limit) != 0) {
		fprintf(err, "classicppc: %s: cannot initialize Memory Manager\n",
			app->path);
		return CLASSICPPC_ERR_FAILURE;
	}

	/* Map the application heap so direct memory access works. */
	uint32_t heap_pg_start = l->mem.app_heap_start & 0xFFFFF000u;
	uint32_t heap_pg_end = (l->mem.app_heap_limit + 0xFFFu) & ~0xFFFu;
	for (uint32_t pg = heap_pg_start; pg < heap_pg_end; pg += 0x1000u) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
				fprintf(err, "classicppc: %s: cannot map application heap\n",
					app->path);
				return CLASSICPPC_ERR_FAILURE;
			}
		}
	}

	/* Store PEF bytes pointer for segment loading. */
	l->code_bytes = (const uint8_t *)(uintptr_t)(g_mem + app->pef_at);
	l->code_len = app->pef_len;

	/* Map the low-memory block (guest address 0) if not already mapped. */
	if (!mem_mapped(0, 0x4000)) {
		mem_alloc(0, 0x4000, MEM_FIXED);
		if (!mem_mapped(0, 0x4000)) {
			fprintf(err, "classicppc: %s: cannot map low-memory block\n",
				app->path);
			return CLASSICPPC_ERR_FAILURE;
		}
	}

	/* Map a large region below PEF entry so software can jump to addresses
	   below PEF without faulting. */
	for (uint32_t pg = 0x0; pg < 0x00900000; pg += 0x1000) {
		if (!mem_mapped(pg, 0x1000)) {
			if (mem_alloc(pg, 0x1000, MEM_FIXED) != pg) {
				fprintf(stderr, "classicppc: %s: cannot map page 0x%08x\n",
					app->path, pg);
				return CLASSICPPC_ERR_FAILURE;
			}
		}
	}

	/* Map the top 4 KiB page so that a stack pointer of 0 still lands in
	   mapped memory. */
	{
		uint32_t top = mem_alloc(0xFFFFF000u, 0x1000u, MEM_FIXED);
		if (top != 0xFFFFF000u) {
			fprintf(stderr, "classicppc: %s: cannot map top page (got 0x%08x)\n",
				app->path, top);
		}
	}

	/* Map the stack region (full-descending) with headroom on both sides. */
	uint32_t stack_pg_bot = (l->mem.stack_top - 0x10000u) & 0xFFFFF000u;
	uint32_t stack_pg_top = (l->mem.stack_top + 0x4000u) & 0xFFFFF000u;
	for (uint32_t pg = stack_pg_bot; pg <= stack_pg_top; pg += 0x1000) {
		if (!mem_mapped(pg, 0x1000u)) {
			if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
				fprintf(err, "classicppc: %s: cannot map stack page 0x%08x\n",
					app->path, pg);
				return CLASSICPPC_ERR_FAILURE;
			}
		}
	}

	/* Initialize low-memory globals. */
	classic_lowmem_init(0, l->mem.a5, l->mem.app_heap_limit, l->mem.a5);

	/* Initialize the Resource Manager with the resource fork data. */
	classic_res_init(l->app.fork_at, l->app.fork_len, l->app.fork_buf);

	/* Create the PPC CPU. PPC apps use 32-bit addressing. */
	l->cpu = calloc(1, sizeof(cpu_t));
	if (!l->cpu) {
		fprintf(err, "classicppc: %s: cannot create PPC CPU\n", app->path);
		return CLASSICPPC_ERR_FAILURE;
	}
	/* Set PC to PEF entry point. */
	l->cpu->pc = app->pef_entry;
	/* Set stack pointer. */
	l->cpu->gpr[1] = classicppc_initial_sp(&l->mem);
	/* Set A5 (PPC uses r4 for A5 conventionally). */
	l->cpu->gpr[4] = classicppc_initial_a5(&l->mem);
	/* Set RTOC (r2) to PEF TOC base (data section). */
	l->cpu->gpr[2] = l->mem.toc;
	/* Set A4 to A5; many PPC apps use r4 as a base register at startup. */
	l->cpu->gpr[3] = l->cpu->gpr[4];

	/* Set up the trap dispatch context. */
	l->dispatch.cpu = l->cpu;

	fprintf(stderr, "classicppc: launched %s (A5=0x%08x, PC=0x%08x, SP=0x%08x, heap=0x%08x-0x%08x)\n",
		app->path, l->cpu->gpr[4], l->cpu->pc, l->cpu->gpr[1],
		l->mem.app_heap_start, l->mem.app_heap_limit);

	return 0;
}

int classicppc_run(struct classicppc_launch *l, FILE *err) {
	if (!l || !l->cpu) return CLASSICPPC_EXIT_FAILURE;

	/* Reset the instruction timeout counter for a fresh run. */
	g_instructions_since_trap = 0;

	/* Initialize the Carbon front end before running the PPC code. */
	if (classic_carbon_init() != 0) {
		fprintf(err, "classicppc: %s: cannot initialize Carbon front end\n",
			l->app.path);
		return CLASSICPPC_EXIT_FAILURE;
	}

	uint32_t budget = CLASSICPPC_BUDGET;
	for (;;) {
		uint32_t trap_word = 0;
		uint32_t ev = classicppc_run_slice(l->cpu, budget, &trap_word);
		switch (ev) {
		case CPU_EVENT_BRIDGE: {
			/* A-line trap: dispatch it. */
			enum classicppc_dispatch_result result;
			if (classicppc_dispatch_trap(&l->dispatch,
				trap_word, &result) != 0) {
				fprintf(err, "classicppc: %s: trap dispatch failed\n",
					l->app.path);
				if (classicppc_trace_traps) classicppc_trace_dump(stderr);
				return CLASSICPPC_EXIT_FAILURE;
			}
			if (result == CLASSICPPC_DISPATCH_EXIT) {
				fprintf(stderr, "classicppc: %s exited cleanly (ExitToShell)\n",
					l->app.path);
				if (classicppc_trace_traps) classicppc_trace_dump(stderr);
				classic_carbon_shutdown();
				return 0;
			}
			/* Reset instruction counter on trap: app is making progress. */
			g_instructions_since_trap = 0;
			break;
		}
		case CPU_EVENT_HALT:
			fprintf(stderr, "classicppc: %s halted\n", l->app.path);
			if (classicppc_trace_traps) classicppc_trace_dump(stderr);
			classic_carbon_shutdown();
			return 0;
		case 0: /* budget exhausted - poll for events */
			/* Sync the host clock into low memory between slices. */
			classic_lowmem_clock_sync();
			/* Poll Carbon events (window updates, key presses, Command-Q). */
			if (classic_carbon_poll() != 0) {
				fprintf(stderr, "classicppc: %s quit via Command-Q\n",
					l->app.path);
				classic_carbon_shutdown();
				return 0;
			}
			/* Instruction timeout. */
			g_instructions_since_trap += budget;
			if (g_instructions_since_trap >= CLASSICPPC_INSTRUCTION_TIMEOUT) {
				fprintf(stderr, "classicppc: %s instruction timeout\n",
					l->app.path);
				classic_carbon_shutdown();
				return 0;
			}
			break;
		default:
			fprintf(err, "classicppc: %s: unknown event kind %u\n", l->app.path, ev);
			classic_carbon_shutdown();
			return CLASSICPPC_EXIT_FAILURE;
		}
	}
}

void classicppc_launch_free(struct classicppc_launch *l) {
	if (!l) return;
	if (l->cpu) free(l->cpu);
	l->cpu = NULL;
	classic_carbon_shutdown();
	classicppc_free_app(&l->app);
	classic_res_shutdown();
	classic_qd_shutdown();
	memset(&l->mem, 0, sizeof(l->mem));
	memset(&l->dispatch, 0, sizeof(l->dispatch));
}

int classicppc_load_seg(struct classicppc_launch *l, uint16_t seg_id,
	uint32_t *handle_out)
{
	if (!l || !handle_out) return -1;

	/* PEF segments are already loaded; return the code section base. */
	*handle_out = l->app.pef_at;
	fprintf(stderr, "[TRAP] LoadSeg seg=%d -> $%08x\n",
		seg_id, *handle_out);
	return 0;
}
