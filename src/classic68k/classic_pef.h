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

/* PEF magic number: "Joy!" (0x4A6F7921 big-endian), followed by
   "peff" (architecture) and "pwpc" (subarchitecture). */
#define PEF_MAGIC 0x4A6F7921u
#define PEF_ARCH_PPC 0x70656666u     /* "peff" */
#define PEF_SUBARCH_PPC_CLASSIC 0x70777063u  /* "pwpc" */

/* PEF container header: 40 bytes (extended) or 44 bytes (legacy).
   Extended format:
     offset 0:   magic     "Joy!"           (4 bytes)
     offset 4:   architecture "peff"        (4 bytes)
     offset 8:   subarch   "pwpc"           (4 bytes)
     offset 12:  format_version             (uint32)
     offset 16:  date_time_stamp            (uint32)
     offset 20:  old_def_version            (uint32)
     offset 24:  old_imp_version            (uint32)
     offset 28:  current_version            (uint32)
     offset 32:  section_count              (uint16)
     offset 34:  instantiated_section_count (uint16)
     offset 36:  reserved                   (uint32)
   Legacy format (original PEF):
     offset 0:   magic     "Joy!"           (4 bytes)
     offset 4:   version                       (uint16)
     offset 6:   flags                         (uint16)
     offset 8:   reserved1                     (uint32)
     offset 12:  loader_section_offset         (uint32)
     offset 16:  loader_section_length         (uint32)
     offset 20:  stub_section_offset           (uint32)
     offset 24:  stub_section_length           (uint32)
     offset 28:  data_section_offset           (uint32)
     offset 32:  data_section_length           (uint32)
     offset 36:  section_count                 (uint32)
     offset 40:  section_offset                (uint32)
   Section table starts at offset 40 (extended) or 44 (legacy), 28 bytes per entry. */
struct pef_header {
	uint32_t magic;            /* 0x4A6F7921 ("Joy!") */
	uint32_t architecture;     /* 0x70656666 ("peff") - extended only */
	uint32_t subarchitecture;  /* 0x70777063 ("pwpc") - extended only */
	uint32_t format_version;
	uint32_t date_time_stamp;
	uint32_t old_def_version;
	uint32_t old_imp_version;
	uint32_t current_version;
	uint16_t section_count;
	uint16_t instantiated_section_count;
	uint32_t reserved;
	uint8_t  is_extended;      /* 1 = extended header, 0 = legacy */
};

/* PEF section table entry: 28 bytes each. */
struct pef_section {
	uint32_t name_offset;      /* section name offset in loader strings */
	uint32_t default_address;  /* preferred load address (0 = relocatable) */
	uint32_t total_size;       /* total memory size */
	uint32_t unpacked_size;    /* unpacked content size */
	uint32_t packed_size;      /* packed content size in container */
	uint32_t container_offset; /* offset of section data in container */
	uint8_t  section_kind;     /* 0=code,1=data,2=pattern,3=const,4=loader,5=debug,6=exec_data */
	uint8_t  share_kind;
	uint8_t  alignment;
	uint8_t  pad;
};

/* Section kind constants. */
#define PEF_SECTION_KIND_CODE             0u
#define PEF_SECTION_KIND_DATA             1u
#define PEF_SECTION_KIND_PATTERN_DATA     2u
#define PEF_SECTION_KIND_CONSTANT         3u
#define PEF_SECTION_KIND_LOADER           4u
#define PEF_SECTION_KIND_DEBUG            5u
#define PEF_SECTION_KIND_EXECUTABLE_DATA  6u

#define PEF_CONTAINER_HEADER_SIZE 40u
#define PEF_LEGACY_HEADER_SIZE    44u
#define PEF_SECTION_ENTRY_SIZE    28u
#define PEF_LOADER_HEADER_SIZE    56u
#define PEF_RELOC_SECTION_SIZE    12u   /* reloc section header: u16 + pad2 + u32 + u32 */

/* PEF relocation section header (12 bytes). */
struct pef_reloc_section {
	uint16_t section_index;   /* section being relocated */
	uint16_t pad;             /* padding */
	uint32_t instruction_count;  /* number of u16 relocation ops */
	uint32_t first_instruction;  /* byte offset into reloc program */
};

/* Callback type: resolve import `index` to a guest address.
   Returns 0 for unresolved imports (stub). */
typedef uint32_t (*pef_import_resolve)(int index);

/* One imported library record from the PEF loader section (24 bytes). */
struct pef_imported_library {
	char    name[64];       /* library name (NUL-terminated) */
	uint32_t old_version;
	uint32_t current_version;
	uint32_t first_symbol;   /* index of first symbol from this lib */
	uint32_t symbol_count;   /* number of symbols from this lib */
};

/* One imported symbol from the PEF loader section (4 bytes each). */
struct pef_imported_symbol {
	int     library_index;   /* index into imported_libraries array */
	char    name[256];       /* symbol name (NUL-terminated) */
	uint8_t symbol_class;    /* bits 24-27 of the word: 1=data, 2=code/text */
	int     weak;            /* bit 31: weak import */
	uint32_t guest_addr;     /* resolved guest address (stub or data) */
};

/* Import binding context: holds parsed imported libraries/symbols and
   guest addresses for each resolved import. */
struct pef_import_table {
	struct pef_imported_library *libs;
	int     num_libs;
	struct pef_imported_symbol *syms;
	int     num_syms;
	uint32_t *sym_guest_addrs;  /* per-symbol guest address, or 0 if unresolved */
};

/* Parse imported libraries and symbols from the PEF loader section data.
   Returns 0 on success, fills *table.  Returns -1 on failure. */
int pef_parse_imports(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	struct pef_import_table *table);

/* Free resources held by an import table. */
void pef_free_imports(struct pef_import_table *table);

/* Allocate a guest-memory stub for each imported symbol and fill in
   table->sym_guest_addrs.  Stubs trap to the host with the symbol name.
   Returns 0 on success, -1 on failure. */
int pef_alloc_import_stubs(struct pef_import_table *table, uint32_t stub_base);

/* Resolve import `index` to its guest address (used by the relocation
   engine).  Returns 0 if unresolved. */
uint32_t pef_resolve_import(const struct pef_import_table *table, int index);

/* One exported symbol from the PEF loader section. */
struct pef_exported_symbol {
	char    name[256];       /* symbol name (NUL-terminated) */
	uint32_t section_index;   /* section index (0-based) */
	uint32_t section_offset;  /* offset within section */
	uint32_t guest_addr;      /* resolved guest address (after relocation) */
};

/* Export table: hash table + symbol array parsed from the PEF loader
   section.  Used by FindSymbol to resolve symbol names to addresses. */
struct pef_export_table {
	uint32_t *hash_table;     /* 2^power entries, 0xFFFFFFFF = empty */
	int      hash_power;      /* log2 of table size */
	struct pef_exported_symbol *syms;
	int      num_syms;
};

/* Parse exported symbols from the PEF loader section data.
   Returns 0 on success, fills *table.  Returns -1 on failure. */
int pef_parse_exports(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	struct pef_export_table *table);

/* Free resources held by an export table. */
void pef_free_exports(struct pef_export_table *table);

/* Look up a symbol by name in the export table.
   Returns the guest address of the symbol, or 0 if not found. */
uint32_t pef_find_exported_symbol(const struct pef_export_table *table,
	const char *name);

/* Global export table for the currently loaded CFM application.
   Set during classic_pef_load, used by FindSymbol trap handler. */
extern struct pef_export_table g_pef_export_table;

/* Apply the PEF relocation program to all instantiated sections in guest memory.
   `import_table` supplies resolved addresses for imported symbols.
   Returns 0 on success, -1 on failure. */
int pef_relocate_container(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	const uint32_t *sec_load_addrs,   /* per-section guest load address, or 0 if not loaded */
	const uint32_t *sec_default_addrs, /* per-section default address */
	const uint32_t *sec_sizes,        /* per-section image size */
	int num_sections,
	const struct pef_import_table *import_table);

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
   `guest_addr`.  All instantiated sections are laid out contiguously
   from `guest_addr` honoring alignment.  Code sections (kind 0), data
   sections (kind 1), and pattern-compressed sections (kind 2) are
   loaded.  Returns 0 on success, sets *entry_point to the code entry
   address and *toc_base to the RTOC (data section base) if toc_base
   is not NULL.  Returns -1 on failure. */
int classic_pef_load(const uint8_t *buf, size_t len,
	uint32_t guest_addr, uint32_t *entry_point, uint32_t *toc_base);

/* CFM trap handlers (declared in trap_dispatch.c). */

/* GetDiskFragment (0xAA30): locate and load a code fragment from disk. */
int classic_cfm_getdiskfragment(uint32_t *d0_out, uint32_t *a0_out);

/* GetMemFragment (0xAA31): locate and load a code fragment from memory. */
int classic_cfm_getmemfragment(uint32_t *d0_out, uint32_t *a0_out);

/* CloseConnection (0xAA34): close a connection to a code fragment. */
int classic_cfm_closeconnection(uint32_t *d0_out, uint32_t *a0_out);

/* FindSymbol (0xAA35): find a symbol in a code fragment.
   PPC: r3=connID(in/out:err), r4=symbolName(in), r5=addressPtr(in/out:address)
   68k: D0=err(out), A0=connID(in), A1=symbolName(in), A2=addressPtr(in/out:address) */
int classic_cfm_findsymbol(uint32_t *conn_id_out, uint32_t *sym_name_addr,
                           uint32_t *address_ptr, uint32_t *err_out);

/* CheckForUniversalAddress (0xAA36): check if an address is universal. */
int classic_cfm_checkforuniversaladdress(uint32_t *d0_out);

/* Maximum number of simultaneous CFM fragment connections. */
#define CLASSICPPC_MAX_CONNECTIONS 16

/* One CFM fragment connection.  Tracks a PEF container loaded into
   guest memory via GetDiskFragment/GetMemFragment. */
struct classicppc_cfm_connection {
	uint32_t connection_id;   /* unique connection ID (1-based) */
	uint32_t pef_at;          /* guest address where PEF was loaded */
	uint32_t entry_point;     /* guest code entry point */
	uint32_t toc_base;        /* RTOC base (data section) */
	uint32_t code_size;       /* size of code section in bytes */
	uint32_t data_size;       /* size of data section in bytes */
	char   fragment_name[256];/* fragment name (from PEF) */
	int    used;              /* slot is in use */
};

/* Global fragment connection table.  Accessed by the CFM trap handlers. */
extern struct classicppc_cfm_connection classicppc_cfm_connections[CLASSICPPC_MAX_CONNECTIONS];

/* Allocate a new connection ID and return it, or 0 if the table is full. */
uint32_t classicppc_cfm_alloc_connection(void);

/* Find a connection by ID.  Returns pointer to entry, or NULL if not found. */
struct classicppc_cfm_connection *classicppc_cfm_find_connection(uint32_t connection_id);

/* Free a connection and release its guest memory. */
void classicppc_cfm_free_connection(struct classicppc_cfm_connection *conn);

/* Read a Pascal string from guest address `addr` into `out` (max `out_len`).
   Returns the string length (not including length byte), or -1 on error. */
int classicppc_cfm_read_pascal_string(uint32_t addr, char *out, size_t out_len);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_PEF_H */
