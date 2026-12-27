/* classic_pef.c - PEF container parser and CFM support (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Parses PEF (Preferred Executable Format) containers found in the data fork
 * of CFM applications (identified by a 'cfrg' resource in the resource fork).
 * Provides stub CFM trap handlers so CFM applications can be recognised
 * and launched.
 *
 * All file offsets are host-side offsets into the data fork buffer.
 * All guest addresses are uint32 offsets into g_mem + a.
 */

#include "classic_pef.h"

#include "ppcx.h"   /* g_mem, st32, st16, st8, mem_mapped, mem_alloc */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Read a big-endian 32-bit value at offset o in buf. */
static uint32_t pef_rd32(const uint8_t *buf, size_t len, size_t o) {
	if (o + 4 > len) return 0;
	return ((uint32_t)buf[o] << 24) | ((uint32_t)buf[o + 1] << 16) |
	       ((uint32_t)buf[o + 2] << 8) | (uint32_t)buf[o + 3];
}
/* Read a big-endian 16-bit value at offset o in buf. */
static uint16_t pef_rd16(const uint8_t *buf, size_t len, size_t o) {
	if (o + 2 > len) return 0;
	return (uint16_t)((buf[o] << 8) | buf[o + 1]);
}
/* Read a byte at offset o in buf. */
static uint8_t pef_rd8(const uint8_t *buf, size_t len, size_t o) {
	if (o >= len) return 0;
	return buf[o];
}

/* Fragment kind constants for 'cfrg' resource. */
#define CFRG_KIND_CODE      0x00000000u   /* code fragment */
#define CFRG_KIND_DATA      0x00000001u   /* data fragment */
#define CFRG_KIND_COMPOUND  0x00000002u   /* compound fragment */

/* Parse a 'cfrg' resource buffer.  The cfrg resource contains one or more
   fragment records, each 28 bytes (or more).  We parse the first one. */
int classic_cfrg_parse(const uint8_t *buf, size_t len,
	struct classic_cfrg *cfrg) {
	if (!buf || !cfrg || len < 28) return -1;
	memset(cfrg, 0, sizeof(*cfrg));

	cfrg->fragment_kind = pef_rd32(buf, len, 0);
	cfrg->data_offset   = pef_rd32(buf, len, 4);
	cfrg->data_length   = pef_rd32(buf, len, 8);
	cfrg->reserved1     = pef_rd32(buf, len, 12);
	cfrg->reserved2     = pef_rd32(buf, len, 16);
	cfrg->name_offset   = pef_rd32(buf, len, 24);

	return 0;
}

/* Parse a PEF header from `buf`. */
int classic_pef_parse_header(const uint8_t *buf, size_t len,
	struct pef_header *pef) {
	if (!buf || !pef || len < 64) return -1;
	memset(pef, 0, sizeof(*pef));

	pef->magic = pef_rd32(buf, len, 0);
	if (pef->magic != PEF_MAGIC) return -1;

	pef->version = pef_rd16(buf, len, 4);
	pef->flags = pef_rd16(buf, len, 6);
	pef->reserved1 = pef_rd32(buf, len, 8);
	pef->loader_section_offset = pef_rd32(buf, len, 12);
	pef->loader_section_length = pef_rd32(buf, len, 16);
	pef->stub_section_offset = pef_rd32(buf, len, 20);
	pef->stub_section_length = pef_rd32(buf, len, 24);
	pef->data_section_offset = pef_rd32(buf, len, 28);
	pef->data_section_length = pef_rd32(buf, len, 32);
	pef->section_count = pef_rd32(buf, len, 36);
	pef->section_offset = pef_rd32(buf, len, 40);

	return 0;
}

/* Load a PEF section into guest memory. */
int classic_pef_load_section(const uint8_t *buf, size_t len,
	uint32_t section_off, uint32_t section_len,
	uint32_t guest_addr) {
	if (section_off + section_len > len) return -1;
	if (!mem_mapped(guest_addr, section_len)) {
		if (mem_alloc(guest_addr, section_len, MEM_FIXED) != guest_addr)
			return -1;
	}
	for (uint32_t i = 0; i < section_len; i++) {
		st8(guest_addr + i, buf[section_off + i]);
	}
	return 0;
}

/* Load a PEF container into guest memory.
   Returns 0 on success, sets *entry_point to the guest address of the
   code section's entry point.  Returns -1 on failure. */
int classic_pef_load(const uint8_t *buf, size_t len,
	uint32_t guest_addr, uint32_t *entry_point) {
	if (!buf || !entry_point) return -1;

	struct pef_header pef;
	if (classic_pef_parse_header(buf, len, &pef) != 0) return -1;

	/* Load the loader section if present. */
	if (pef.loader_section_length > 0) {
		if (classic_pef_load_section(buf, len,
			pef.loader_section_offset, pef.loader_section_length,
			guest_addr) != 0) return -1;
	}

	/* Load the stub section if present. */
	if (pef.stub_section_length > 0) {
		uint32_t stub_addr = guest_addr + pef.loader_section_length;
		if (classic_pef_load_section(buf, len,
			pef.stub_section_offset, pef.stub_section_length,
			stub_addr) != 0) return -1;
	}

	/* Load the data section if present. */
	if (pef.data_section_length > 0) {
		uint32_t data_addr = guest_addr + pef.loader_section_length +
		                     pef.stub_section_length;
		if (classic_pef_load_section(buf, len,
			pef.data_section_offset, pef.data_section_length,
			data_addr) != 0) return -1;
	}

	/* The entry point is typically at the start of the loader section,
	   or at guest_addr for a simple PEF.  For now use guest_addr. */
	*entry_point = guest_addr;
	return 0;
}

/* ------------------------------------------------------------------ */
/* CFM trap handlers (stubs for now). */

/* GetDiskFragment (0xAA30): locate and load a code fragment from disk.
   Input:  A0 = pointer to file spec, D0 = options
   Output: D0 = err, A0 = connection ID */
int classic_cfm_getdiskfragment(uint32_t *d0_out, uint32_t *a0_out) {
	(void)d0_out; (void)a0_out;
	/* Stub: return paramErr (-50) since we don't implement disk fragment
	   loading yet. */
	return -50;
}

/* GetMemFragment (0xAA31): locate and load a code fragment from memory.
   Stub: return paramErr (-50). */
int classic_cfm_getmemfragment(uint32_t *d0_out, uint32_t *a0_out) {
	(void)d0_out; (void)a0_out;
	return -50;
}

/* CloseConnection (0xAA34): close a connection to a code fragment.
   Stub: return noErr (0). */
int classic_cfm_closeconnection(uint32_t *d0_out) {
	(void)d0_out;
	return 0;
}

/* FindSymbol (0xAA35): find a symbol in a code fragment.
   Stub: return nilMemFragmentErr or similar. */
int classic_cfm_findsymbol(uint32_t *d0_out, uint32_t *a0_out) {
	(void)d0_out; (void)a0_out;
	return -50;
}

/* CheckForUniversalAddress (0xAA36): check if an address is universal.
   Stub: return false (0). */
int classic_cfm_checkforuniversaladdress(uint32_t *d0_out) {
	(void)d0_out;
	return 0;
}
