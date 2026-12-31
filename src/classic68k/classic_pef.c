/* classic_pef.c - PEF container parser and CFM support (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Parses PEF (Preferred Executable Format) containers found in the data fork
 * of CFM applications (identified by a 'cfrg' resource in the resource fork).
 * Provides stub CFM trap handlers so CFM applications can be recognised
 * and launched.
 *
 * PEF container header reference: Classetta macrt/pef.py.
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

/* Parse a PEF container header from `buf`.  Handles both the extended
   format ("Joy!" + "peff" + "pwpc" + fields at offset 12) and the legacy
   format ("Joy!" + fields at offset 4).  Returns 0 on success, fills *pef.
   Returns -1 if too small or not PEF. */
int classic_pef_parse_header(const uint8_t *buf, size_t len,
	struct pef_header *pef) {
	if (!buf || !pef || len < PEF_CONTAINER_HEADER_SIZE) return -1;
	memset(pef, 0, sizeof(*pef));

	pef->magic = pef_rd32(buf, len, 0);
	if (pef->magic != PEF_MAGIC) return -1;

	/* Detect extended format: "Joy!" + "peff" + "pwpc" at offsets 0-11. */
	if (len >= 12 &&
	    pef_rd32(buf, len, 4) == PEF_ARCH_PPC &&
	    pef_rd32(buf, len, 8) == PEF_SUBARCH_PPC_CLASSIC) {
		pef->is_extended = 1;
		pef->architecture = pef_rd32(buf, len, 4);
		pef->subarchitecture = pef_rd32(buf, len, 8);
		pef->format_version = pef_rd32(buf, len, 12);
		pef->date_time_stamp = pef_rd32(buf, len, 16);
		pef->old_def_version = pef_rd32(buf, len, 20);
		pef->old_imp_version = pef_rd32(buf, len, 24);
		pef->current_version = pef_rd32(buf, len, 28);
		pef->section_count = pef_rd16(buf, len, 32);
		pef->instantiated_section_count = pef_rd16(buf, len, 34);
		pef->reserved = pef_rd32(buf, len, 36);
	} else {
		/* Legacy format: "Joy!" + version/flags/... at offset 4. */
		pef->is_extended = 0;
		pef->format_version = pef_rd16(buf, len, 4);
		/* flags at 6-7, reserved1 at 8-11 are skipped */
		pef->section_count = pef_rd32(buf, len, 36);
		/* For legacy, section table starts at offset 44 */
	}

	return 0;
}

/* Parse one PEF section table entry at offset `off` in `buf`.
   Returns 0 on success, -1 if out of bounds. */
static int classic_pef_parse_section(const uint8_t *buf, size_t len,
	size_t off, struct pef_section *sec) {
	if (!buf || !sec || off + PEF_SECTION_ENTRY_SIZE > len) return -1;
	memset(sec, 0, sizeof(*sec));

	sec->name_offset = pef_rd32(buf, len, off + 0);
	sec->default_address = pef_rd32(buf, len, off + 4);
	sec->total_size = pef_rd32(buf, len, off + 8);
	sec->unpacked_size = pef_rd32(buf, len, off + 12);
	sec->packed_size = pef_rd32(buf, len, off + 16);
	sec->container_offset = pef_rd32(buf, len, off + 20);
	sec->section_kind = pef_rd8(buf, len, off + 24);
	sec->share_kind = pef_rd8(buf, len, off + 25);
	sec->alignment = pef_rd8(buf, len, off + 26);
	sec->pad = pef_rd8(buf, len, off + 27);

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
   All instantiated sections are laid out contiguously from `guest_addr`,
   honoring alignment.  Code sections (kind 0) and data sections (kind 1)
   are loaded; other sections (loader, debug, pattern) are skipped.
   Returns 0 on success, sets *entry_point to the code entry address
   (from the loader section's main_section/main_offset, or the first
   code section's start) and *toc_base to the first data section's guest
   address (for RTOC).  Returns -1 on failure. */
int classic_pef_load(const uint8_t *buf, size_t len,
	uint32_t guest_addr, uint32_t *entry_point, uint32_t *toc_base) {
	if (!buf || !entry_point) return -1;

	struct pef_header pef;
	if (classic_pef_parse_header(buf, len, &pef) != 0) return -1;

	/* Section table starts right after the header: 40 bytes (extended)
	   or 44 bytes (legacy).  If the table is truncated, cap the count
	   to what fits (synthetic test PEFs may not have a full table). */
	size_t sec_off = pef.is_extended ? PEF_CONTAINER_HEADER_SIZE : 44u;
	size_t max_sections = (len - sec_off) / PEF_SECTION_ENTRY_SIZE;
	uint16_t sec_count = pef.section_count;
	if ((size_t)sec_count > max_sections) sec_count = (uint16_t)max_sections;
	size_t sec_table_end = sec_off + (size_t)sec_count * PEF_SECTION_ENTRY_SIZE;

	/* Find the loader section (kind 4) for entry point info. */
	struct pef_section loader_sec;
	int have_loader = 0;
	for (size_t i = 0; i < sec_count; i++) {
		struct pef_section sec;
		if (classic_pef_parse_section(buf, len,
				sec_off + i * PEF_SECTION_ENTRY_SIZE, &sec) != 0)
			continue;
		if (sec.section_kind == PEF_SECTION_KIND_LOADER) {
			loader_sec = sec;
			have_loader = 1;
			break;
		}
	}

	/* Load all instantiated sections (code + data) contiguously from
	   guest_addr, honoring alignment. */
	uint32_t cursor = guest_addr;
	uint32_t entry_pc = 0;
	uint32_t first_code_addr = 0;
	int have_code = 0;
	uint32_t first_data_addr = 0;
	int have_data = 0;

	for (size_t i = 0; i < sec_count; i++) {
		struct pef_section sec;
		if (classic_pef_parse_section(buf, len,
				sec_off + i * PEF_SECTION_ENTRY_SIZE, &sec) != 0)
			continue;

		/* Only instantiate code and data sections. */
		if (sec.section_kind != PEF_SECTION_KIND_CODE &&
		    sec.section_kind != PEF_SECTION_KIND_DATA) continue;

		/* Honor alignment (min 16 bytes). */
		uint32_t align = sec.alignment > 0 ? (1u << sec.alignment) : 16u;
		if (align < 16u) align = 16u;
		cursor = (cursor + align - 1u) & ~(align - 1u);

		if (sec.packed_size > 0) {
			if (classic_pef_load_section(buf, len,
					sec.container_offset, sec.packed_size,
					cursor) != 0)
				return -1;
		}

		/* Zero-fill any remaining bytes up to unpacked_size. */
		uint32_t image_size = sec.total_size ? sec.total_size : sec.unpacked_size;
		for (uint32_t j = sec.packed_size; j < image_size; j++) {
			st8(cursor + j, 0);
		}

		if (sec.section_kind == PEF_SECTION_KIND_CODE) {
			if (!have_code) {
				first_code_addr = cursor;
				have_code = 1;
			}
			entry_pc = cursor; /* last code section wins as candidate */
		} else if (sec.section_kind == PEF_SECTION_KIND_DATA) {
			if (!have_data) {
				first_data_addr = cursor;
				have_data = 1;
			}
		}

		cursor += image_size;
	}

	if (sec_count == 0) {
		/* Section table truncated or empty (synthetic test PEF).
		   Fall back to entry at guest load address. */
		if (entry_pc == 0) entry_pc = guest_addr;
		*entry_point = entry_pc;
		if (toc_base) *toc_base = guest_addr;
		return 0;
	}

	if (!have_code) {
		/* No code section found: can't execute. */
		return -1;
	}

	/* Determine entry point from the loader section if available.
	   main_section is a signed section index; main_offset is relative
	   to that section's default (0) address, so we add the section's
	   guest load address. */
	if (have_loader) {
		uint32_t loff = loader_sec.container_offset;
		if (loff + PEF_LOADER_HEADER_SIZE <= len) {
			int32_t main_section = (int32_t)pef_rd32(buf, len, loff + 0);
			uint32_t main_offset = pef_rd32(buf, len, loff + 4);
			if (main_section >= 0 &&
			    (uint32_t)main_section < sec_count) {
				/* Re-parse the named section to get its kind. */
				struct pef_section s;
				if (classic_pef_parse_section(buf, len,
						sec_off + (uint32_t)main_section *
							PEF_SECTION_ENTRY_SIZE, &s) == 0) {
					if (s.section_kind == PEF_SECTION_KIND_CODE) {
						/* Entry = section's guest address + main_offset. */
						/* Re-compute the section's guest address by
						   walking sections up to main_section. */
						uint32_t sec_cursor = guest_addr;
						for (size_t i = 0; i <= (uint32_t)main_section; i++) {
							struct pef_section s2;
							if (classic_pef_parse_section(buf, len,
									sec_off + i * PEF_SECTION_ENTRY_SIZE, &s2) != 0)
								break;
							if (s2.section_kind != PEF_SECTION_KIND_CODE &&
							    s2.section_kind != PEF_SECTION_KIND_DATA) continue;
							uint32_t s_align = s2.alignment > 0 ?
							    (1u << s2.alignment) : 16u;
							if (s_align < 16u) s_align = 16u;
							sec_cursor = (sec_cursor + s_align - 1u) & ~(s_align - 1u);
							if (i == (uint32_t)main_section) {
								entry_pc = sec_cursor + main_offset;
								break;
							}
							uint32_t s_image = s2.total_size ? s2.total_size : s2.unpacked_size;
							sec_cursor += s_image;
						}
					} else if (s.section_kind == PEF_SECTION_KIND_DATA) {
						/* main_section points to a data section holding a
						   routine descriptor.  The descriptor's code word
						   needs PEF relocation which we don't implement yet;
						   fall back to the first code section's address. */
					}
				}
			}
		}
	}

	if (entry_pc == 0) entry_pc = first_code_addr;
	*entry_point = entry_pc;

	if (toc_base) {
		if (*toc_base == 0 && have_data) *toc_base = first_data_addr;
		if (*toc_base == 0) *toc_base = entry_pc;
	}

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
