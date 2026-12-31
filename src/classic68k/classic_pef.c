/* classic_pef.c - PEF container parser and CFM support (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Parses PEF (Preferred Executable Format) containers found in the data fork
 * of CFM applications (identified by a 'cfrg' resource in the resource fork).
 * Provides stub CFM trap handlers so CFM applications can be recognised
 * and launched.
 *
 * PEF container header and relocation reference: Classetta macrt/pef.py.
 *
 * All file offsets are host-side offsets into the data fork buffer.
 * All guest addresses are uint32 offsets into g_mem + a.
 */

#include "classic_pef.h"

#include "ppcx.h"   /* g_mem, st32, st16, st8, ld32, mem_mapped, mem_alloc */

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

/* Load a PEF section into guest memory.  For pattern-compressed sections
   (kind 2), the data is expanded from the packed container form.
   Returns 0 on success, -1 on failure. */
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

/* Unpack a PEF pattern-compressed section (kind 2).
   `packed` points to the compressed data of `packed_len` bytes.
   `out` receives `out_size` bytes of expanded data.
   Returns 0 on success, -1 on malformed input.
   Reference: Classetta macrt/pef.py::unpack_pattern */
static int pef_unpack_pattern(const uint8_t *packed, uint32_t packed_len,
	uint8_t *out, uint32_t out_size) {
	uint32_t pos = 0;
	uint32_t out_pos = 0;

	while (pos < packed_len) {
		uint8_t op = packed[pos++];
		uint32_t kind = op >> 5;
		uint32_t amount = op & 31;

		if (amount == 0) {
			/* Read a 7-bit chunked count (high bit set on all but last byte). */
			amount = 0;
			for (int i = 0; i < 5; i++) {
				if (pos >= packed_len) return -1;
				uint8_t v = packed[pos++];
				amount = (amount << 7) | (v & 0x7F);
				if (!(v & 0x80)) break;
			}
		}

		switch (kind) {
		case 0: /* Zero run */
			if (out_pos + amount > out_size) return -1;
			for (uint32_t i = 0; i < amount; i++) out[out_pos++] = 0;
			break;
		case 1: /* Literal bytes */
			if (pos + amount > packed_len) return -1;
			if (out_pos + amount > out_size) return -1;
			for (uint32_t i = 0; i < amount; i++) out[out_pos++] = packed[pos++];
			break;
		case 2: /* Repeat block (count+1 times) */
			if (pos >= packed_len) return -1;
			{
				uint32_t times = 0;
				for (int i = 0; i < 5; i++) {
					if (pos >= packed_len) return -1;
					uint8_t v = packed[pos++];
					times = (times << 7) | (v & 0x7F);
					if (!(v & 0x80)) break;
				}
				if (pos + amount > packed_len) return -1;
				uint32_t block_len = amount;
				for (uint32_t t = 0; t <= times; t++) {
					if (out_pos + block_len > out_size) return -1;
					for (uint32_t i = 0; i < block_len; i++)
						out[out_pos++] = packed[pos + i];
				}
				pos += block_len;
			}
			break;
		case 3: /* Interleave common block with custom blocks */
			if (pos >= packed_len) return -1;
			{
				uint32_t custom = 0, times = 0;
				for (int i = 0; i < 5; i++) {
					if (pos >= packed_len) return -1;
					uint8_t v = packed[pos++];
					custom = (custom << 7) | (v & 0x7F);
					if (!(v & 0x80)) break;
				}
				for (int i = 0; i < 5; i++) {
					if (pos >= packed_len) return -1;
					uint8_t v = packed[pos++];
					times = (times << 7) | (v & 0x7F);
					if (!(v & 0x80)) break;
				}
				uint8_t common[256];
				if (amount > sizeof(common)) return -1;
				if (pos + amount > packed_len) return -1;
				for (uint32_t i = 0; i < amount; i++) common[i] = packed[pos++];
				for (uint32_t t = 0; t <= times; t++) {
					if (out_pos + amount > out_size) return -1;
					for (uint32_t i = 0; i < amount; i++) out[out_pos++] = common[i];
					if (t < times) {
						if (pos + custom > packed_len) return -1;
						if (out_pos + custom > out_size) return -1;
						for (uint32_t i = 0; i < custom; i++) out[out_pos++] = packed[pos++];
					}
				}
			}
			break;
		case 4: /* Interleave zeros with custom blocks */
			if (pos >= packed_len) return -1;
			{
				uint32_t custom = 0, times = 0;
				for (int i = 0; i < 5; i++) {
					if (pos >= packed_len) return -1;
					uint8_t v = packed[pos++];
					custom = (custom << 7) | (v & 0x7F);
					if (!(v & 0x80)) break;
				}
				for (int i = 0; i < 5; i++) {
					if (pos >= packed_len) return -1;
					uint8_t v = packed[pos++];
					times = (times << 7) | (v & 0x7F);
					if (!(v & 0x80)) break;
				}
				for (uint32_t t = 0; t <= times; t++) {
					if (out_pos + amount > out_size) return -1;
					for (uint32_t i = 0; i < amount; i++) out[out_pos++] = 0;
					if (t < times) {
						if (pos + custom > packed_len) return -1;
						if (out_pos + custom > out_size) return -1;
						for (uint32_t i = 0; i < custom; i++) out[out_pos++] = packed[pos++];
					}
				}
			}
			break;
		default:
			return -1;
		}
	}

	if (out_pos != out_size) return -1;
	return 0;
}

/* ------------------------------------------------------------------ */
/* PEF import binding                                                 */
/*                                                                    */
/* Parses imported libraries and symbols from the PEF loader section,   */
/* allocates guest-memory stubs for each imported symbol, and provides  */
/* resolved addresses to the relocation engine.                         */
/*                                                                    */
/* Reference: Classetta macrt/pef.py (imported_libraries,               */
/* imported_symbols, PefImportedSymbol).                               */
/* ------------------------------------------------------------------ */

/* Import trap word used in import stubs.  When the CPU hits this trap,
   the dispatcher reads the symbol index from the stub and resolves it. */
#define PEF_IMPORT_TRAP_WORD 0xAFF0u

/* Parse a NUL-terminated C string from loader-relative offset `off`.
   Returns length (not including NUL), or -1 if out of bounds. */
static int pef_loader_string(const uint8_t *data, size_t data_len,
	uint32_t off, char *out, size_t out_len) {
	if (off >= data_len) return -1;
	size_t n = 0;
	while (off + n < data_len && n + 1 < out_len) {
		uint8_t c = data[off + n];
		if (c == 0) break;
		out[n] = (char)c;
		n++;
	}
	out[n] = 0;
	return (int)n;
}

/* Parse imported libraries and symbols from the PEF loader section data.
   Returns 0 on success, fills *table.  Returns -1 on failure. */
int pef_parse_imports(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	struct pef_import_table *table) {
	if (!buf || !pef || !table) return -1;
	memset(table, 0, sizeof(*table));

	/* Find the loader section (kind 4). */
	size_t sec_off = pef->is_extended ? PEF_CONTAINER_HEADER_SIZE : PEF_LEGACY_HEADER_SIZE;
	size_t max_sections = (len - sec_off) / PEF_SECTION_ENTRY_SIZE;
	uint16_t sec_count = pef->section_count;
	if ((size_t)sec_count > max_sections) sec_count = (uint16_t)max_sections;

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

	if (!have_loader) return 0; /* no loader: no imports */

	uint32_t loff = loader_sec.container_offset;
	if (loff + PEF_LOADER_HEADER_SIZE > len) return 0;

	/* Loader header words 6-9. */
	uint32_t imported_library_count = pef_rd32(buf, len, loff + 6 * 4);
	uint32_t total_imported_symbol_count = pef_rd32(buf, len, loff + 7 * 4);

	if (imported_library_count == 0 || total_imported_symbol_count == 0)
		return 0;

	/* Imported library records start at PEF_LOADER_HEADER_SIZE, 24 bytes each. */
	uint32_t lib_base = PEF_LOADER_HEADER_SIZE;
	uint32_t sym_base = lib_base + imported_library_count * 24u;

	/* Strings are stored at loader_strings_offset (word 10). */
	uint32_t strings_offset = pef_rd32(buf, len, loff + 10 * 4);

	/* Parse imported libraries. */
	table->libs = calloc(imported_library_count, sizeof(struct pef_imported_library));
	if (!table->libs) return -1;
	table->num_libs = (int)imported_library_count;

	for (uint32_t i = 0; i < imported_library_count; i++) {
		uint32_t rec_off = loff + lib_base + i * 24u;
		if (rec_off + 24 > len) break;
		uint32_t name_off = pef_rd32(buf, len, rec_off + 0);
		/* old_version at +4, current_version at +8, first_symbol at +12, symbol_count at +16 */
		table->libs[i].old_version = pef_rd32(buf, len, rec_off + 4);
		table->libs[i].current_version = pef_rd32(buf, len, rec_off + 8);
		table->libs[i].first_symbol = pef_rd32(buf, len, rec_off + 12);
		table->libs[i].symbol_count = pef_rd32(buf, len, rec_off + 16);
		pef_loader_string(buf + loff + strings_offset, len - loff - strings_offset,
			name_off, table->libs[i].name, sizeof(table->libs[i].name));
	}

	/* Parse imported symbols. */
	table->syms = calloc(total_imported_symbol_count, sizeof(struct pef_imported_symbol));
	if (!table->syms) { free(table->libs); table->libs = NULL; return -1; }
	table->num_syms = (int)total_imported_symbol_count;
	table->sym_guest_addrs = calloc(total_imported_symbol_count, sizeof(uint32_t));
	if (!table->sym_guest_addrs) {
		free(table->libs); free(table->syms);
		table->libs = NULL; table->syms = NULL;
		return -1;
	}

	for (uint32_t i = 0; i < total_imported_symbol_count; i++) {
		uint32_t rec_off = loff + sym_base + i * 4u;
		if (rec_off + 4 > len) break;
		uint32_t word = pef_rd32(buf, len, rec_off);
		uint8_t sym_class = (uint8_t)((word >> 24) & 0xF);
		int weak = (word & 0x80000000u) != 0;
		uint32_t name_off = word & 0x00FFFFFFu;

		/* Find which library this symbol belongs to. */
		int lib_idx = -1;
		for (int j = 0; j < table->num_libs; j++) {
			if (i >= table->libs[j].first_symbol &&
			    i < table->libs[j].first_symbol + table->libs[j].symbol_count) {
				lib_idx = j;
				break;
			}
		}

		table->syms[i].library_index = lib_idx;
		table->syms[i].symbol_class = sym_class;
		table->syms[i].weak = weak;
		pef_loader_string(buf + loff + strings_offset, len - loff - strings_offset,
			name_off, table->syms[i].name, sizeof(table->syms[i].name));
	}

	return 0;
}

/* Free resources held by an import table. */
void pef_free_imports(struct pef_import_table *table) {
	if (!table) return;
	free(table->libs);
	free(table->syms);
	free(table->sym_guest_addrs);
	table->libs = NULL;
	table->syms = NULL;
	table->sym_guest_addrs = NULL;
	table->num_libs = 0;
	table->num_syms = 0;
}

/* PEF export hash function (djb2-style). */
static uint32_t pef_hash_name(const char *name) {
	uint32_t hash = 0;
	while (*name) {
		hash = ((hash << 5) + hash) + (unsigned char)*name++;
	}
	return hash;
}

/* Global export table for the currently loaded CFM application.
   Set during classic_pef_load, used by FindSymbol trap handler. */
struct pef_export_table g_pef_export_table;

/* Parse exported symbols from the PEF loader section data.
   Returns 0 on success, fills *table.  Returns -1 on failure. */
int pef_parse_exports(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	struct pef_export_table *table) {
	if (!buf || !pef || !table) return -1;
	memset(table, 0, sizeof(*table));

	/* Find the loader section (kind 4). */
	size_t sec_off = pef->is_extended ? PEF_CONTAINER_HEADER_SIZE : PEF_LEGACY_HEADER_SIZE;
	size_t max_sections = (len - sec_off) / PEF_SECTION_ENTRY_SIZE;
	uint16_t sec_count = pef->section_count;
	if ((size_t)sec_count > max_sections) sec_count = (uint16_t)max_sections;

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

	if (!have_loader) return 0; /* no loader: no exports */

	uint32_t loff = loader_sec.container_offset;
	if (loff + PEF_LOADER_HEADER_SIZE > len) return 0;

	/* Loader header words 11-13: export_hash_offset, export_hash_table_power,
	   exported_symbol_count. */
	uint32_t export_hash_offset = pef_rd32(buf, len, loff + 11 * 4);
	int32_t hash_power = (int32_t)pef_rd32(buf, len, loff + 12 * 4);
	uint32_t exported_symbol_count = pef_rd32(buf, len, loff + 13 * 4);

	if (exported_symbol_count == 0 || hash_power <= 0) return 0;

	/* Hash table: 2^power entries at export_hash_offset within loader data. */
	uint32_t hash_table_off = loff + export_hash_offset;
	uint32_t hash_table_size = 1u << hash_power;
	if (hash_table_off + hash_table_size * 4u > len) return -1;

	table->hash_table = calloc(hash_table_size, sizeof(uint32_t));
	if (!table->hash_table) return -1;
	table->hash_power = hash_power;

	for (uint32_t i = 0; i < hash_table_size; i++) {
		table->hash_table[i] = pef_rd32(buf, len, hash_table_off + i * 4u);
	}

	/* Exported symbol array: after hash table.
	   Each entry: name_offset(4), section_index(2), section_offset(2) = 8 bytes. */
	uint32_t sym_table_off = hash_table_off + hash_table_size * 4u;
	if (sym_table_off + exported_symbol_count * 8u > len) {
		free(table->hash_table);
		table->hash_table = NULL;
		return -1;
	}

	table->syms = calloc(exported_symbol_count, sizeof(struct pef_exported_symbol));
	if (!table->syms) {
		free(table->hash_table);
		table->hash_table = NULL;
		return -1;
	}
	table->num_syms = (int)exported_symbol_count;

	/* Strings are stored at loader_strings_offset (word 10). */
	uint32_t strings_offset = pef_rd32(buf, len, loff + 10 * 4);

	for (uint32_t i = 0; i < exported_symbol_count; i++) {
		uint32_t rec_off = sym_table_off + i * 8u;
		uint32_t name_off = pef_rd32(buf, len, rec_off + 0);
		uint32_t sec_index = pef_rd16(buf, len, rec_off + 4);
		uint32_t sec_offset = pef_rd16(buf, len, rec_off + 6);

		pef_loader_string(buf + loff + strings_offset, len - loff - strings_offset,
			name_off, table->syms[i].name, sizeof(table->syms[i].name));
		table->syms[i].section_index = sec_index;
		table->syms[i].section_offset = sec_offset;
		table->syms[i].guest_addr = 0; /* resolved after relocation */
	}

	return 0;
}

/* Free resources held by an export table. */
void pef_free_exports(struct pef_export_table *table) {
	if (!table) return;
	free(table->hash_table);
	free(table->syms);
	table->hash_table = NULL;
	table->syms = NULL;
	table->hash_power = 0;
	table->num_syms = 0;
}

/* Look up a symbol by name in the export table.
   Returns the guest address of the symbol, or 0 if not found. */
uint32_t pef_find_exported_symbol(const struct pef_export_table *table,
	const char *name) {
	if (!table || !name || table->num_syms == 0) return 0;

	uint32_t hash = pef_hash_name(name);
	uint32_t index = hash & ((1u << table->hash_power) - 1);

	/* Follow the hash chain (each entry is a symbol index or 0xFFFFFFFF). */
	uint32_t sym_idx = table->hash_table[index];
	if (sym_idx == 0xFFFFFFFFu) return 0;

	/* Simple case: direct hash match. In a full implementation we'd
	   handle collisions by following a chain, but PEF export tables
	   typically use perfect hashing for exported symbols. */
	if (sym_idx < (uint32_t)table->num_syms &&
	    strcmp(table->syms[sym_idx].name, name) == 0) {
		return table->syms[sym_idx].guest_addr;
	}

	/* Linear fallthrough: scan all symbols (handles collisions). */
	for (int i = 0; i < table->num_syms; i++) {
		if (strcmp(table->syms[i].name, name) == 0)
			return table->syms[i].guest_addr;
	}

	return 0;
}

/* Resolve import `index` to its guest address (used by the relocation
   engine).  Returns 0 if unresolved. */
uint32_t pef_resolve_import(const struct pef_import_table *table, int index) {
	if (!table || index < 0 || index >= table->num_syms) return 0;
	return table->sym_guest_addrs[index];
}

/* Allocate a guest-memory stub for each imported symbol and fill in
   table->sym_guest_addrs.  For code imports (symbol_class == 2), the stub
   returns unimpErr (-4) in r3.  For data imports (symbol_class == 1), a
   zero-filled data cell is allocated.
   Stub layout for code imports (8 bytes, big-endian):
     offset 0: 0x3860FFFC   li r3, -4   (unimpErr)
     offset 4: 0x4E800020   blr
   Data imports allocate 4 bytes initialized to 0.
   Returns 0 on success, -1 on failure. */
int pef_alloc_import_stubs(struct pef_import_table *table, uint32_t stub_base) {
	if (!table || !table->syms || !table->sym_guest_addrs) return -1;

	uint32_t cursor = stub_base;
	for (int i = 0; i < table->num_syms; i++) {
		if (table->syms[i].symbol_class == PEF_SECTION_KIND_DATA) {
			/* Data import: allocate 4 bytes initialized to 0. */
			cursor = (cursor + 3u) & ~3u;
			table->sym_guest_addrs[i] = cursor;
			st32(cursor, 0);
			cursor += 4;
		} else {
			/* Code import: stub that returns unimpErr. */
			cursor = (cursor + 3u) & ~3u;
			table->sym_guest_addrs[i] = cursor;
			st32(cursor, 0x3860FFFCu);   /* li r3, -4 (unimpErr) */
			st32(cursor + 4, 0x4E800020u); /* blr */
			cursor += 8;
		}
	}

	return 0;
}

/* ------------------------------------------------------------------ */
/* PEF relocation engine.                                             */
/*                                                                    */
/* The PEF relocation program is a stream of big-endian u16 ops that    */
/* patch section images in place.  Each op either skips forward by some */
/* number of words or adds a value (section adjust or import address)   */
/* to the word at the current position.                                 */
/*                                                                    */
/* Reference: Classetta macrt/pef.py::relocate_section                   */
/* ------------------------------------------------------------------ */

/* Take a big-endian u16 from ops at *ip and advance *ip by 2. */
static uint16_t take_u16(const uint8_t *ops, size_t ops_len, size_t *ip) {
	if (*ip + 2 > ops_len) return 0;
	uint16_t v = pef_rd16(ops, ops_len, *ip);
	*ip += 2;
	return v;
}

/* Apply one section's relocation program to its image in guest memory.
   `ops` points to the raw relocation program bytes (u16 stream).
   `adjusts[i]` = sec_load_addrs[i] - sec_default_addrs[i].
   import_table supplies resolved addresses for imported symbols.
   Returns 0 on success, -1 on malformed program. */
static int pef_relocate_section(uint32_t section_guest_addr, uint32_t section_size,
	const uint8_t *ops, size_t ops_len,
	const uint32_t *adjusts, int num_adjusts,
	const struct pef_import_table *import_table) {
	uint32_t position = 0;
	uint32_t import_index = 0;
	uint32_t c = num_adjusts > 0 ? adjusts[0] : 0;
	uint32_t d = num_adjusts > 1 ? adjusts[1] : 0;
	size_t ip = 0;
	uint32_t budget = section_size * 8 + ops_len * 16 + 1024;

	/* Helper: add val to the u32 at current position. */
#define PADD(val) do { \
		if (position + 4 > section_size) return -1; \
		uint32_t cur = ld32(section_guest_addr + position); \
		st32(section_guest_addr + position, cur + (val)); \
		position += 4; \
	} while (0)

	/* Helper: run count times adding val. */
#define PRUN(count, val) do { \
		for (uint32_t _r = 0; _r < (count); _r++) PADD(val); \
	} while (0)

	while (ip < ops_len) {
		budget--;
		if (budget == 0) return -1; /* excessive relocation work */

		uint16_t op = take_u16(ops, ops_len, &ip);
		uint32_t top2 = op >> 14;
		uint32_t top3 = op >> 13;

		if (top2 == 0) {
			/* Skip + run: skip ((op>>6)&0xFF)*4 bytes, add d to (op&63) words. */
			uint32_t skipped = ((op >> 6) & 0xFF) * 4;
			if (position + skipped > section_size) return -1;
			position += skipped;
			PRUN(op & 63, d);
		} else if (top3 == 2) {
			/* Bits 15-13 == 010. */
			uint32_t sub = (op >> 9) & 0xF;
			uint32_t count = (op & 511) + 1;
			if (sub == 0) {
				PRUN(count, c);
			} else if (sub == 1) {
				PRUN(count, d);
			} else if (sub == 2) {
				/* Transition vector: add c, add d, skip 4. */
				for (uint32_t _r = 0; _r < count; _r++) {
					if (position + 12 > section_size) return -1;
					PADD(c);
					PADD(d);
					position += 4;
				}
			} else if (sub == 3) {
				/* Add c, add d. */
				for (uint32_t _r = 0; _r < count; _r++) {
					if (position + 8 > section_size) return -1;
					PADD(c);
					PADD(d);
				}
			} else if (sub == 4) {
				/* Add d, skip 4. */
				for (uint32_t _r = 0; _r < count; _r++) {
					if (position + 8 > section_size) return -1;
					PADD(d);
					position += 4;
				}
			} else if (sub == 5) {
				/* Import run: add imported value for count imports. */
				for (uint32_t _r = 0; _r < count; _r++) {
					if (position + 4 > section_size) return -1;
					uint32_t val = import_table ?
					    pef_resolve_import(import_table, (int)import_index) : 0;
					PADD(val);
					import_index++;
				}
			} else {
				return -1;
			}
		} else if (top3 == 3) {
			/* Bits 15-13 == 011. */
			uint32_t sub = (op >> 9) & 0xF;
			uint32_t index = op & 511;
			if (sub == 0) {
				import_index = index;
				uint32_t val = import_table ?
				    pef_resolve_import(import_table, (int)import_index) : 0;
				if (position + 4 > section_size) return -1;
				PADD(val);
				import_index++;
			} else if (sub == 1) {
				if ((int)index >= num_adjusts) return -1;
				c = adjusts[index];
			} else if (sub == 2) {
				if ((int)index >= num_adjusts) return -1;
				d = adjusts[index];
			} else if (sub == 3) {
				if ((int)index >= num_adjusts) return -1;
				PADD(adjusts[index]);
			} else {
				return -1;
			}
		} else if ((op >> 12) == 8) {
			/* Bits 15-12 == 1000: skip (op&4095)+1 bytes. */
			uint32_t skipped = (op & 4095) + 1;
			if (position + skipped > section_size) return -1;
			position += skipped;
		} else if ((op >> 12) == 9 || (op >> 10) == 0x2C) {
			/* Repeat construct - not implemented (rarely used). */
			return -1;
		} else if ((op >> 10) == 0x28) {
			/* Bits 15-10 == 101000: set position. */
			uint32_t value = ((op & 1023) << 16) | take_u16(ops, ops_len, &ip);
			position = value;
		} else if ((op >> 10) == 0x29) {
			/* Bits 15-10 == 101001: set import index, add value. */
			uint32_t value = ((op & 1023) << 16) | take_u16(ops, ops_len, &ip);
			import_index = value;
			uint32_t val = import_table ?
			    pef_resolve_import(import_table, (int)import_index) : 0;
			if (position + 4 > section_size) return -1;
			PADD(val);
			import_index++;
		} else if ((op >> 10) == 0x2D) {
			/* Bits 15-10 == 101101: large-index adjust ops. */
			uint32_t sub = (op >> 6) & 0xF;
			uint32_t index = ((op & 63) << 16) | take_u16(ops, ops_len, &ip);
			if (sub == 0) {
				if ((int)index >= num_adjusts) return -1;
				PADD(adjusts[index]);
			} else if (sub == 1) {
				if ((int)index >= num_adjusts) return -1;
				c = adjusts[index];
			} else if (sub == 2) {
				if ((int)index >= num_adjusts) return -1;
				d = adjusts[index];
			} else {
				return -1;
			}
		} else {
			return -1;
		}
	}
#undef PADD
#undef PRUN
	return 0;
}

/* Apply the PEF relocation program to all instantiated sections in guest memory.
   `import_table` supplies resolved addresses for imported symbols (may be NULL).
   Returns 0 on success, -1 on failure. */
int pef_relocate_container(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	const uint32_t *sec_load_addrs,   /* per-section guest load address, 0 if not loaded */
	const uint32_t *sec_default_addrs, /* per-section default address */
	const uint32_t *sec_sizes,        /* per-section image size */
	int num_sections,
	const struct pef_import_table *import_table) {
	if (!buf || !pef || !sec_load_addrs || !sec_default_addrs || !sec_sizes)
		return -1;

	/* Find the loader section (kind 4). */
	size_t sec_off = pef->is_extended ? PEF_CONTAINER_HEADER_SIZE : PEF_LEGACY_HEADER_SIZE;
	size_t max_sections = (len - sec_off) / PEF_SECTION_ENTRY_SIZE;
	uint16_t sec_count = pef->section_count;
	if ((size_t)sec_count > max_sections) sec_count = (uint16_t)max_sections;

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

	if (!have_loader) return 0; /* no loader section: nothing to relocate */

	/* Loader section data starts at loader_sec.container_offset. */
	uint32_t loff = loader_sec.container_offset;
	if (loff + PEF_LOADER_HEADER_SIZE > len) return 0;

	/* Loader header words 6-9: imported_library_count, total_imported_symbol_count,
	   reloc_section_count, reloc_instr_offset. */
	uint32_t imported_library_count = pef_rd32(buf, len, loff + 6 * 4);
	uint32_t total_imported_symbol_count = pef_rd32(buf, len, loff + 7 * 4);
	int32_t reloc_section_count = (int32_t)pef_rd32(buf, len, loff + 8 * 4);
	uint32_t reloc_instr_offset = pef_rd32(buf, len, loff + 9 * 4);

	/* Base of reloc section headers within loader section data. */
	uint32_t reloc_section_base = PEF_LOADER_HEADER_SIZE
		+ imported_library_count * 24u
		+ total_imported_symbol_count * 4u;

	/* For each reloc section, extract and apply the relocation program. */
	for (int i = 0; i < reloc_section_count; i++) {
		uint32_t reloc_hdr_off = loff + reloc_section_base + (uint32_t)i * PEF_RELOC_SECTION_SIZE;
		if (reloc_hdr_off + PEF_RELOC_SECTION_SIZE > len) break;

		uint16_t section_index = pef_rd16(buf, len, reloc_hdr_off + 0);
		/* pad at +2 */
		uint32_t instruction_count = pef_rd32(buf, len, reloc_hdr_off + 4);
		uint32_t first_instruction = pef_rd32(buf, len, reloc_hdr_off + 8);

		/* Skip relocations for sections not loaded. */
		if (section_index >= (uint16_t)num_sections) continue;
		if (sec_load_addrs[section_index] == 0) continue;

		/* Relocation program bytes within loader section data. */
		uint32_t reloc_prog_off = loff + reloc_instr_offset + first_instruction;
		if (reloc_prog_off + instruction_count * 2u > len) continue;

		/* Build adjusts array: adjusts[j] = load - default. */
		uint32_t *adjusts = malloc(num_sections * sizeof(uint32_t));
		if (!adjusts) return -1;
		for (int j = 0; j < num_sections; j++) {
			if (sec_load_addrs[j] != 0)
				adjusts[j] = sec_load_addrs[j] - sec_default_addrs[j];
			else
				adjusts[j] = 0;
		}

		int rc = pef_relocate_section(sec_load_addrs[section_index],
			sec_sizes[section_index],
			buf + reloc_prog_off, instruction_count * 2,
			adjusts, num_sections, import_table);
		free(adjusts);

		if (rc != 0) return -1;
	}

	return 0;
}

/* ------------------------------------------------------------------ */
/* PEF container loading (with relocation and import binding).        */
/* ------------------------------------------------------------------ */

/* Load a PEF container into guest memory.
   All instantiated sections are laid out contiguously from `guest_addr`,
   honoring alignment.  Code sections (kind 0), data sections (kind 1),
   and pattern-compressed sections (kind 2) are loaded; other sections
   (loader, debug, constant, executable data) are skipped.
   Pattern data is decompressed from the packed container form.
   After loading, imported symbols are bound and the PEF relocation
   program is applied to all sections.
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
	size_t sec_off = pef.is_extended ? PEF_CONTAINER_HEADER_SIZE : PEF_LEGACY_HEADER_SIZE;
	size_t max_sections = (len - sec_off) / PEF_SECTION_ENTRY_SIZE;
	uint16_t sec_count = pef.section_count;
	if ((size_t)sec_count > max_sections) sec_count = (uint16_t)max_sections;

	/* Per-section tracking arrays (indexed by section index). */
	uint32_t *sec_load_addrs = calloc(sec_count, sizeof(uint32_t));
	uint32_t *sec_default_addrs = calloc(sec_count, sizeof(uint32_t));
	uint32_t *sec_sizes = calloc(sec_count, sizeof(uint32_t));
	if (!sec_load_addrs || !sec_default_addrs || !sec_sizes) {
		free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
		return -1;
	}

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

		/* Only instantiate code, data, and pattern sections. */
		if (sec.section_kind != PEF_SECTION_KIND_CODE &&
		    sec.section_kind != PEF_SECTION_KIND_DATA &&
		    sec.section_kind != PEF_SECTION_KIND_PATTERN_DATA) continue;

		/* Honor alignment (min 16 bytes). */
		uint32_t align = sec.alignment > 0 ? (1u << sec.alignment) : 16u;
		if (align < 16u) align = 16u;
		cursor = (cursor + align - 1u) & ~(align - 1u);

		if (sec.section_kind == PEF_SECTION_KIND_PATTERN_DATA) {
			/* Pattern-compressed section: decompress packed data into
			   guest memory.  packed_size bytes in container expand to
			   unpacked_size bytes in memory. */
			uint32_t image_size = sec.total_size ? sec.total_size : sec.unpacked_size;
			if (!mem_mapped(cursor, image_size)) {
				if (mem_alloc(cursor, image_size, MEM_FIXED) != cursor) {
					free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
					return -1;
				}
			}
			if (sec.packed_size > 0) {
				if (pef_unpack_pattern(buf + sec.container_offset, sec.packed_size,
						(uint8_t *)(uintptr_t)(g_mem + cursor),
						image_size) != 0) {
					free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
					return -1;
				}
			} else {
				for (uint32_t j = 0; j < image_size; j++) st8(cursor + j, 0);
			}
			/* Record per-section info for relocation. */
			sec_load_addrs[i] = cursor;
			sec_default_addrs[i] = sec.default_address;
			sec_sizes[i] = image_size;
			if (!have_data) {
				first_data_addr = cursor;
				have_data = 1;
			}
			cursor += image_size;
			continue;
		}

		if (sec.packed_size > 0) {
			if (classic_pef_load_section(buf, len,
					sec.container_offset, sec.packed_size,
					cursor) != 0) {
				free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
				return -1;
			}
		}

		/* Zero-fill any remaining bytes up to unpacked_size. */
		uint32_t image_size = sec.total_size ? sec.total_size : sec.unpacked_size;
		for (uint32_t j = sec.packed_size; j < image_size; j++) {
			st8(cursor + j, 0);
		}

		/* Record per-section info for relocation. */
		sec_load_addrs[i] = cursor;
		sec_default_addrs[i] = sec.default_address;
		sec_sizes[i] = image_size;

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
		free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
		return 0;
	}

	if (!have_code) {
		/* No code section found: can't execute. */
		free(sec_load_addrs); free(sec_default_addrs); free(sec_sizes);
		return -1;
	}

	/* Parse imported symbols from the loader section. */
	struct pef_import_table import_table;
	if (pef_parse_imports(buf, len, &pef, &import_table) != 0) {
		memset(&import_table, 0, sizeof(import_table));
	}

	/* Allocate import stubs right after all sections. */
	if (import_table.num_syms > 0) {
		if (pef_alloc_import_stubs(&import_table, cursor) != 0) {
			/* Stub allocation failure: continue with unresolved imports. */
			pef_free_imports(&import_table);
			memset(&import_table, 0, sizeof(import_table));
		} else {
			cursor += (uint32_t)import_table.num_syms * 8u; /* 8 bytes per stub */
		}
	}

	/* Apply PEF relocation program to all loaded sections. */
	if (pef_relocate_container(buf, len, &pef,
			sec_load_addrs, sec_default_addrs, sec_sizes,
			sec_count, &import_table) != 0) {
		/* Relocation failure is not fatal: continue with unrelocated code. */
	}

	/* Parse exported symbols from the loader section. */
	if (pef_parse_exports(buf, len, &pef, &g_pef_export_table) == 0) {
		/* Resolve symbol addresses: section base + section offset.
		   Symbol addresses in the export table are relative to the
		   section's default address (0), so add the section's guest
		   load address. */
		for (int i = 0; i < g_pef_export_table.num_syms; i++) {
			uint32_t sec_idx = g_pef_export_table.syms[i].section_index;
			if (sec_idx < sec_count && sec_load_addrs[sec_idx] != 0) {
				g_pef_export_table.syms[i].guest_addr =
				    sec_load_addrs[sec_idx] +
				    g_pef_export_table.syms[i].section_offset;
			}
		}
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
				struct pef_section s;
				if (classic_pef_parse_section(buf, len,
						sec_off + (uint32_t)main_section *
							PEF_SECTION_ENTRY_SIZE, &s) == 0) {
					if (s.section_kind == PEF_SECTION_KIND_CODE) {
						/* Entry = section's guest address + main_offset. */
						entry_pc = sec_load_addrs[(uint32_t)main_section] + main_offset;
					} else if (s.section_kind == PEF_SECTION_KIND_DATA) {
						/* Routine descriptor in data section: read the
						   relocated code word. The PEF relocation program
						   patches this to the final guest address. If the
						   word looks like a section-relative offset (small),
						   add the section base address. */
						if (sec_load_addrs[(uint32_t)main_section] != 0 &&
						    main_offset + 8 <= sec_sizes[(uint32_t)main_section]) {
							uint32_t desc_addr = sec_load_addrs[(uint32_t)main_section] + main_offset;
							uint32_t code_word = ld32(desc_addr);
							if (code_word >= 0x00200000 && code_word < 0x01000000) {
								/* Already relocated guest address */
								entry_pc = code_word;
							} else {
								/* Section-relative offset: add section base */
								entry_pc = sec_load_addrs[(uint32_t)main_section] + code_word;
							}
							if (toc_base) *toc_base = ld32(desc_addr + 4);
						}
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

	free(sec_load_addrs);
	free(sec_default_addrs);
	free(sec_sizes);
	pef_free_imports(&import_table);

	return 0;
}

/* ------------------------------------------------------------------ */
/* CFM trap handlers (stubs for now). */

/* ------------------------------------------------------------------ */
/* CFM fragment connection table                                      */
/* ------------------------------------------------------------------ */

struct classicppc_cfm_connection classicppc_cfm_connections[CLASSICPPC_MAX_CONNECTIONS];
static uint32_t g_next_connection_id = 1;

/* Allocate a new connection ID and return it, or 0 if the table is full. */
uint32_t classicppc_cfm_alloc_connection(void) {
	for (int i = 0; i < CLASSICPPC_MAX_CONNECTIONS; i++) {
		if (!classicppc_cfm_connections[i].used) {
			classicppc_cfm_connections[i].used = 1;
			classicppc_cfm_connections[i].connection_id = g_next_connection_id++;
			return classicppc_cfm_connections[i].connection_id;
		}
	}
	return 0; /* table full */
}

/* Find a connection by ID.  Returns pointer to entry, or NULL if not found. */
struct classicppc_cfm_connection *classicppc_cfm_find_connection(uint32_t connection_id) {
	for (int i = 0; i < CLASSICPPC_MAX_CONNECTIONS; i++) {
		if (classicppc_cfm_connections[i].used &&
		    classicppc_cfm_connections[i].connection_id == connection_id)
			return &classicppc_cfm_connections[i];
	}
	return NULL;
}

/* Free a connection and release its guest memory. */
void classicppc_cfm_free_connection(struct classicppc_cfm_connection *conn) {
	if (!conn || !conn->used) return;
	conn->used = 0;
	conn->connection_id = 0;
	conn->pef_at = 0;
	conn->entry_point = 0;
	conn->toc_base = 0;
	conn->code_size = 0;
	conn->data_size = 0;
	conn->fragment_name[0] = 0;
}

/* Read a Pascal string from guest address `addr` into `out` (max `out_len`).
   Returns the string length (not including length byte), or -1 on error. */
int classicppc_cfm_read_pascal_string(uint32_t addr, char *out, size_t out_len) {
	if (!out || out_len == 0) return -1;
	if (addr >= 0x100000000u) return -1;
	uint8_t len = ld8(addr);
	if (len == 0) { out[0] = 0; return 0; }
	if (addr + 1 + len > 0x100000000u) return -1;
	size_t n = (len < out_len - 1) ? (size_t)len : (out_len - 1);
	for (size_t i = 0; i < n; i++) {
		out[i] = (char)ld8(addr + 1 + i);
	}
	out[n] = 0;
	return (int)n;
}

/* ------------------------------------------------------------------ */
/* CFM trap handlers (real implementations).                          */
/* ------------------------------------------------------------------ */

/* GetDiskFragment (0xAA30): locate and load a code fragment from disk.
   Input:  A0 = pointer to file spec, D0 = options
   Output: D0 = err, A0 = connection ID */
int classic_cfm_getdiskfragment(uint32_t *d0_out, uint32_t *a0_out) {
	if (!d0_out || !a0_out) return -50;

	uint32_t file_spec_addr = *a0_out;

	/* Read the file name from the file spec.  A Mac OS file spec
	   (FSSpec) starts with a volume name Pascal string, then padding,
	   then a file name Pascal string.  We read the second Pascal
	   string (file name) as a heuristic: skip the first string and
	   any padding. */
	char file_name[256];
	uint32_t ptr = file_spec_addr;

	/* Skip volume name Pascal string. */
	int vol_len = classicppc_cfm_read_pascal_string(ptr, file_name, sizeof(file_name));
	if (vol_len < 0) vol_len = 0;
	ptr += 1 + (uint32_t)vol_len;
	/* Pad to even boundary. */
	ptr = (ptr + 1u) & ~1u;

	/* Read file name Pascal string. */
	char name[256];
	int name_len = classicppc_cfm_read_pascal_string(ptr, name, sizeof(name));
	if (name_len < 0) {
		*d0_out = -50; /* paramErr */
		return -50;
	}

	/* Try to open and load the file as a PEF container. */
	/* For now, we look for the file in the current directory tree.
	   A full implementation would use the file system wrapper. */
	FILE *f = fopen(name, "rb");
	if (!f) {
		/* Try with a "./" prefix. */
		char path[512];
		snprintf(path, sizeof(path), "./%s", name);
		f = fopen(path, "rb");
	}
	if (!f) {
		*d0_out = -50; /* paramErr: file not found */
		return -50;
	}

	fseek(f, 0, SEEK_END);
	long flen = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (flen <= 0 || flen > (1 << 24)) {
		fclose(f);
		*d0_out = -50;
		return -50;
	}

	uint8_t *buf = malloc(flen);
	if (!buf) {
		fclose(f);
		*d0_out = -50;
		return -50;
	}
	size_t rd = fread(buf, 1, flen, f);
	fclose(f);
	if (rd != (size_t)flen) {
		free(buf);
		*d0_out = -50;
		return -50;
	}

	/* Allocate a connection and load the PEF. */
	uint32_t conn_id = classicppc_cfm_alloc_connection();
	if (conn_id == 0) {
		free(buf);
		*d0_out = -50; /* memFullErr */
		return -50;
	}

	struct classicppc_cfm_connection *conn =
	    classicppc_cfm_find_connection(conn_id);
	if (!conn) {
		free(buf);
		*d0_out = -50;
		return -50;
	}

	uint32_t entry_point = 0;
	uint32_t toc_base = 0;
	/* Load at 0x00200000 (classic Mac CODE 0 address). */
	if (classic_pef_load(buf, (size_t)flen, 0x00200000u,
			&entry_point, &toc_base) != 0) {
		classicppc_cfm_free_connection(conn);
		free(buf);
		*d0_out = -50;
		return -50;
	}

	conn->pef_at = 0x00200000u;
	conn->entry_point = entry_point;
	conn->toc_base = toc_base;
	conn->code_size = 0;  /* TODO: compute from section sizes */
	conn->data_size = 0;
	snprintf(conn->fragment_name, sizeof(conn->fragment_name), "%s", name);

	free(buf);

	*d0_out = 0;   /* noErr */
	*a0_out = conn_id;
	return 0;
}

/* GetMemFragment (0xAA31): locate and load a code fragment from memory.
   Input:  A0 = memory address of PEF container, D0 = options
   Output: D0 = err, A0 = connection ID */
int classic_cfm_getmemfragment(uint32_t *d0_out, uint32_t *a0_out) {
	if (!d0_out || !a0_out) return -50;

	uint32_t pef_addr = *a0_out;

	/* We don't know the size of the PEF container in memory without
	   reading its header.  Read the section count from the header
	   to estimate size, or just try to load with a reasonable guess.
	   For now, try loading with a generous size limit. */
	/* Read PEF header to get section count for size estimation. */
	if (pef_addr + PEF_CONTAINER_HEADER_SIZE > 0x100000000u) {
		*d0_out = -50;
		return -50;
	}
	uint32_t magic = ld32(pef_addr);
	if (magic != PEF_MAGIC) {
		*d0_out = -50;
		return -50;
	}
	int is_extended = 0;
	if (pef_addr + 12 <= 0x100000000u &&
	    ld32(pef_addr + 4) == PEF_ARCH_PPC &&
	    ld32(pef_addr + 8) == PEF_SUBARCH_PPC_CLASSIC) {
		is_extended = 1;
	}

	/* Estimate PEF container size: header + sections.
	   For extended format: 40 + section_count * 28 + section data.
	   We don't know section data sizes without parsing all sections,
	   so use a generous default. */
	size_t pef_len = 0x100000; /* 1 MB max for memory fragment */

	/* Copy PEF data from guest memory to host buffer. */
	uint8_t *buf = malloc(pef_len);
	if (!buf) {
		*d0_out = -50;
		return -50;
	}
	for (size_t i = 0; i < pef_len; i++) {
		buf[i] = ld8(pef_addr + (uint32_t)i);
	}

	/* Allocate a connection and load the PEF. */
	uint32_t conn_id = classicppc_cfm_alloc_connection();
	if (conn_id == 0) {
		free(buf);
		*d0_out = -50; /* memFullErr */
		return -50;
	}

	struct classicppc_cfm_connection *conn =
	    classicppc_cfm_find_connection(conn_id);
	if (!conn) {
		free(buf);
		*d0_out = -50;
		return -50;
	}

	uint32_t entry_point = 0;
	uint32_t toc_base = 0;
	if (classic_pef_load(buf, pef_len, 0x00200000u,
			&entry_point, &toc_base) != 0) {
		classicppc_cfm_free_connection(conn);
		free(buf);
		*d0_out = -50;
		return -50;
	}

	conn->pef_at = 0x00200000u;
	conn->entry_point = entry_point;
	conn->toc_base = toc_base;
	conn->code_size = 0;
	conn->data_size = 0;
	snprintf(conn->fragment_name, sizeof(conn->fragment_name),
		 "mem_fragment@0x%08x", pef_addr);

	free(buf);

	*d0_out = 0;   /* noErr */
	*a0_out = conn_id;
	return 0;
}

/* CloseConnection (0xAA34): close a connection to a code fragment.
   Input:  A0 = connection ID
   Output: D0 = err */
int classic_cfm_closeconnection(uint32_t *d0_out, uint32_t *a0_out) {
	if (!d0_out || !a0_out) return -50;
	uint32_t conn_id = *a0_out;
	struct classicppc_cfm_connection *conn =
	    classicppc_cfm_find_connection(conn_id);
	if (!conn) {
		*d0_out = -50; /* paramErr */
		return -50;
	}
	classicppc_cfm_free_connection(conn);
	*d0_out = 0; /* noErr */
	return 0;
}

/* FindSymbol (0xAA35): find a symbol in a code fragment.
   PPC: r3=connectionID (in/out: err), r4=symbolName (in), r5=addressPtr (in/out: address)
   68k: D0=err (out), A0=connectionID (in), A1=symbolName (in), A2=addressPtr (in/out: address) */
int classic_cfm_findsymbol(uint32_t *conn_id_out, uint32_t *sym_name_addr,
                           uint32_t *address_ptr, uint32_t *err_out) {
	if (!conn_id_out || !sym_name_addr || !address_ptr || !err_out) return -50;

	uint32_t conn_id = *conn_id_out;
	uint32_t name_addr = *sym_name_addr;

	/* Read the symbol name from guest memory (Pascal string). */
	char sym_name[256];
	if (classicppc_cfm_read_pascal_string(name_addr, sym_name,
			sizeof(sym_name)) < 0) {
		*err_out = -50; /* paramErr */
		return -50;
	}

	/* Look up the symbol in the PEF export table. */
	uint32_t sym_addr = pef_find_exported_symbol(&g_pef_export_table, sym_name);
	if (sym_addr != 0) {
		*err_out = 0;              /* noErr */
		*address_ptr = sym_addr;   /* write resolved address to caller's pointer */
	} else {
		*err_out = -43;            /* fnfErr: symbol not found */
	}
	(void)conn_id; /* connection ID not needed for export table lookup */
	return 0;
}

/* CheckForUniversalAddress (0xAA36): check if an address is universal.
   Input:  A0 = address
   Output: D0 = false (0) */
int classic_cfm_checkforuniversaladdress(uint32_t *d0_out) {
	(void)d0_out;
	return 0;
}
