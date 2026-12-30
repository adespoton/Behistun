#ifndef CLASSIC68K_CLASSIC_H
#define CLASSIC68K_CLASSIC_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "m68k.h"

/* classic.h - public surface of the classic68k subsystem (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * This file declares the top-level entry points for running a pure 68000
 * CODE-resource classic Mac application inside Behistun's translated PPC
 * environment.  The 68k engine drives; translated PPC framework code is
 * callee via the classic68k bridge (see docs/classic68k/ADR.md, option A).
 *
 * Memory model: all guest addresses are uint32 offsets into ppcx's 4 GB
 * big-endian reservation (g_mem + a).  Never cast a guest address to a host
 * pointer.  68k and PPC are both big-endian, so guest-memory words are
 * byte-order compatible across the 68k<->PPC boundary.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* A classic application: identified by a CODE 0 resource in its resource fork
   and (for the initial profile) no cfrg/PEF container. */
struct classic_app {
	const char *path;      /* application file path (caller-owned) */
	uint32_t code0_at;     /* guest address of CODE 0 bytes (CODE apps) */
	uint32_t code0_len;    /* length of CODE 0 */
	uint32_t code0_fork_offset; /* offset within resource fork to CODE 0 data */
	uint16_t jump_table_at;/* jump table offset from CODE 0 start (jtoff), or
	                           guest address for synthetic tests */
	uint16_t num_segments; /* number of CODE segments (for jump table size) */
	uint32_t a5_world_size;/* recommended A5 world size (from SIZE resource, else default) */
	uint32_t stack_size;   /* recommended stack size (from SIZE resource, else default) */
	int is_24bit;          /* 1 if the app runs with 24-bit addressing */
	const uint8_t *fork_buf; /* host pointer to resource fork data */
	uint32_t fork_at;      /* guest address of resource fork start */
	uint32_t fork_len;     /* length of resource fork data */
	/* CFM/PEF support: set when the app is a CFM application (cfrg present). */
	const uint8_t *pef_buf;  /* host pointer to PEF container (data fork) */
	uint32_t pef_at;         /* guest address where PEF was loaded */
	uint32_t pef_len;        /* length of PEF container */
	uint32_t pef_entry;      /* guest entry point (code section start) */
	int is_cfm;              /* 1 if this is a CFM/PEF application */
	/* CODE segment table: indexed by segment ID.  seg_bytes[i] is the
	   host pointer to CODE segment i's data in the resource fork buffer;
	   seg_len[i] is its length.  Both are valid for i < num_segments. */
	const uint8_t *seg_bytes[32];  /* CODE segment data pointers (host) */
	uint32_t seg_len[32];          /* CODE segment lengths (bytes) */
};

/* Trace mode: set by the CLASSIC68K_TRACE environment variable ("traps"). */
extern int classic68k_trace_traps;

/* Log a trap dispatch in Systemless-compatible format:
   [TRAP] <name> pc=$<pc> a5=$<a5> */
void classic68k_trace_trap(uint16_t trap_word, const m68k_regs_t *r);

/* Recognise a classic CODE application at `path`.
   Returns 0 and fills *app if it is a classic CODE app,
   CLASSIC_IS_CFM (2) if it is a CFM/PEF application,
   CLASSIC_NOT_CLASSIC (-1) if it is not (no CODE 0 and no cfrg),
   or CLASSIC_ERR_FAILURE after printing a message on err. */
#define CLASSIC_NOT_CLASSIC (-1)
#define CLASSIC_ERR_FAILURE 1
#define CLASSIC_IS_CFM 2

int classic_recognise_app(struct classic_app *app, const char *path, FILE *err);

/* Free resources held by *app. */
void classic_free_app(struct classic_app *app);

/* The trap classification registry (see classic68k/trap_registry.h).
   Declared here so the launcher can consult it before starting a run. */
struct classic_trap_entry {
	uint16_t word;          /* trap word, e.g. 0xA000 */
	const char *name;       /* diagnostic name (Multiversal-style) */
	int status;             /* CLASSIC_TRAP_CLASSIC / DARLING / TODO / ABSENT / UNSUPPORTED */
	const char *note;       /* human-readable note */
};
int classic_trap_lookup(uint16_t word, struct classic_trap_entry *out);

enum {
	CLASSIC_TRAP_CLASSIC = 1,   /* served by the classic runtime itself */
	CLASSIC_TRAP_DARLING = 2,   /* forwarded to a verified translated 10.6 PPC API */
	CLASSIC_TRAP_TODO = 3,      /* exists but not yet served: reporting stub */
	CLASSIC_TRAP_ABSENT = 4,    /* does not exist on the target system: shares _Unimplemented */
	CLASSIC_TRAP_UNSUPPORTED = 5,/* Behistun-specific: deterministic error */
};

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_H */
