#ifndef CLASSICPPC_CLASSICPPC_H
#define CLASSICPPC_CLASSICPPC_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* classicppc.h - public surface of the classicppc subsystem (Classic Mac
   PPC runtime integration).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Runs PowerPC classic Mac applications (CFM/PEF binaries) inside
 * Behistun's translated PPC environment (ppcx).  The PPC engine drives;
 * classic Mac Toolbox traps are served by the classic runtime itself or
 * forwarded to a translated PPC API via guest_call().
 *
 * Memory model: all guest addresses are uint32 offsets into ppcx's 4 GB
 * big-endian reservation (g_mem + a).  Never cast a guest address to a host
 * pointer.  68k and PPC are both big-endian, so guest-memory words are
 * byte-order compatible across the 68k<->PPC boundary.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* A classic PPC application: identified by a PEF/CFM container (cfrg
   resource or PEF container in data fork) containing PowerPC code. */
struct classicppc_app {
	const char *path;      /* application file path (caller-owned) */
	uint32_t entry;        /* guest entry point (PEF code section start) */
	uint32_t data_section; /* guest address of PEF data section */
	uint32_t data_size;    /* size of PEF data section */
	uint32_t bss_size;     /* size of PEF bss section */
	uint32_t a5_world_size;/* recommended A5 world size */
	uint32_t stack_size;   /* recommended stack size */
	const uint8_t *pef_buf;  /* host pointer to PEF container */
	uint32_t pef_at;         /* guest address where PEF was loaded */
	uint32_t pef_len;        /* length of PEF container */
	uint32_t pef_entry;      /* guest entry point (PEF code section start) */
	int is_24bit;          /* 1 if 24-bit addressing */
	/* Resource fork data (for CODE 0, etc.). */
	const uint8_t *fork_buf;   /* host pointer to resource fork data */
	uint32_t fork_len;       /* length of resource fork data */
	uint32_t fork_at;        /* guest address of resource fork start */
	uint32_t code0_len;      /* length of CODE 0 resource */
};

/* Trace mode: set by the CLASSICPPC_TRACE environment variable ("traps"). */
extern int classicppc_trace_traps;

/* Log a trap dispatch in Systemless-compatible format:
   [TRAP] <name> pc=$<pc> toc=$<toc> */
void classicppc_trace_trap(uint16_t trap_word, const void *regs);

/* Recognise a classic PPC application at `path`.
   Returns 0 and fills *app if it is a classic PPC app,
   CLASSICPPC_NOT_CLASSIC (-1) if it is not,
   or CLASSICPPC_ERR_FAILURE after printing a message on err. */
#define CLASSICPPC_NOT_CLASSIC (-1)
#define CLASSICPPC_ERR_FAILURE 1

int classicppc_recognise_app(struct classicppc_app *app, const char *path, FILE *err);

/* Free resources held by *app. */
void classicppc_free_app(struct classicppc_app *app);

/* The trap classification registry (see classicppc/traps.tsv).
   Declared here so the launcher can consult it before starting a run. */
struct classicppc_trap_entry {
	uint16_t word;          /* trap word, e.g. 0xA000 */
	const char *name;       /* diagnostic name */
	int status;             /* CLASSICPPC_TRAP_CLASSIC / DARLING / TODO / ABSENT / UNSUPPORTED */
	const char *note;       /* human-readable note */
};
enum {
	CLASSICPPC_TRAP_CLASSIC = 1,   /* served by the classic runtime itself */
	CLASSICPPC_TRAP_DARLING = 2,   /* forwarded to a verified translated 10.6 PPC API */
	CLASSICPPC_TRAP_TODO = 3,      /* exists but not yet served: reporting stub */
	CLASSICPPC_TRAP_ABSENT = 4,    /* does not exist on the target system: shares _Unimplemented */
	CLASSICPPC_TRAP_UNSUPPORTED = 5,/* Behistun-specific: deterministic error */
};
int classicppc_trap_lookup(uint16_t word, struct classicppc_trap_entry *out);

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_CLASSICPPC_H */
