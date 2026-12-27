#ifndef CLASSIC68K_CLASSIC_PEF_H
#define CLASSIC68K_CLASSIC_PEF_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* classic_pef.h - PEF (Preferred Executable Format) container parser and
 * Code Fragment Manager (CFM) support (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * PEF is the native executable format of PowerPC Mac OS (and CFM-68K
 * applications).  A classic Mac OS application with a 'cfrg' resource in its
 * resource fork is a CFM application: its code lives in the data fork as a
 * PEF container rather than as CODE resources.
 *
 * This module parses the 'cfrg' resource to locate the PEF container in the
 * data fork, parses the PEF header to find the code section, and provides
 * stub CFM trap handlers so CFM applications can be recognised and launched.
 *
 * All file offsets are host-side offsets into the data fork buffer.
 * All guest addresses are uint32 offsets into g_mem + a.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* PEF magic number: "Joy!" (0x4A6F7921 big-endian). */
#define PEF_MAGIC 0x4A6F7921u

/* PEF header (first 64 bytes are fixed). */
struct pef_header {
	uint32_t magic;            /* 0x4A6F7921 ("Joy!") */
	uint16_t version;          /* PEF format version */
	uint16_t flags;            /* header flags */
	uint32_t reserved1;        /* reserved */
	uint32_t loader_section_offset;  /* offset to loader section */
	uint32_t loader_section_length;  /* loader section length */
	uint32_t stub_section_offset;    /* offset to stub section */
	uint32_t stub_section_length;    /* stub section length */
	uint32_t data_section_offset;    /* offset to data section */
	uint32_t data_section_length;    /* data section length */
	uint32_t section_count;      /* number of sections (after header) */
	uint32_t section_offset;     /* offset to section table */
};

/* PEF section (in the section table). */
struct pef_section {
	uint32_t offset;    /* section offset from file start */
	uint32_t length;    /* section length in bytes */
	uint32_t reserved;  /* reserved */
};

/* 'cfrg' resource fragment record (simplified). */
struct classic_cfrg {
	uint32_t fragment_kind;    /* fragment kind (e.g. kCodeFragment) */
	uint32_t data_offset;      /* offset in data fork to PEF container */
	uint32_t data_length;      /* length of PEF container */
	uint32_t reserved1;
	uint32_t reserved2;
	uint32_t name_offset;      /* offset to fragment name (Pascal string) */
};

/* Parse a 'cfrg' resource buffer.  Returns 0 on success, fills *cfrg.
   Returns -1 if the buffer is too small or malformed. */
int classic_cfrg_parse(const uint8_t *buf, size_t len,
	struct classic_cfrg *cfrg);

/* Parse a PEF header from `buf` (length `len`).  Returns 0 on success,
   fills *pef.  Returns -1 if the buffer is too small or not a PEF file. */
int classic_pef_parse_header(const uint8_t *buf, size_t len,
	struct pef_header *pef);

/* Read a PEF section from `buf` into guest memory at `guest_addr`.
   Returns 0 on success, -1 if the section is not mapped or out of bounds. */
int classic_pef_load_section(const uint8_t *buf, size_t len,
	uint32_t section_off, uint32_t section_len,
	uint32_t guest_addr);

/* Load a PEF container (from data fork buffer) into guest memory at
   `guest_addr`.  Returns 0 on success, sets *entry_point to the code
   section's entry offset (relative to guest_addr).  Returns -1 on failure. */
int classic_pef_load(const uint8_t *buf, size_t len,
	uint32_t guest_addr, uint32_t *entry_point);

/* CFM trap handlers (declared in trap_dispatch.c). */

/* GetDiskFragment (0xAA30): locate and load a code fragment from disk. */
int classic_cfm_getdiskfragment(uint32_t *d0_out, uint32_t *a0_out);

/* GetMemFragment (0xAA31): locate and load a code fragment from memory. */
int classic_cfm_getmemfragment(uint32_t *d0_out, uint32_t *a0_out);

/* CloseConnection (0xAA34): close a connection to a code fragment. */
int classic_cfm_closeconnection(uint32_t *d0_out);

/* FindSymbol (0xAA35): find a symbol in a code fragment. */
int classic_cfm_findsymbol(uint32_t *d0_out, uint32_t *a0_out);

/* CheckForUniversalAddress (0xAA36): check if an address is universal. */
int classic_cfm_checkforuniversaladdress(uint32_t *d0_out);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_PEF_H */
