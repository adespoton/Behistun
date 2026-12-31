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

/* Apply the PEF relocation program to all instantiated sections in guest memory.
   `import_values` supplies the resolved address of each imported symbol (stub OK).
   Returns 0 on success, -1 on failure. */
int pef_relocate_container(const uint8_t *buf, size_t len,
	const struct pef_header *pef,
	const uint32_t *sec_load_addrs,   /* per-section guest load address, or 0 if not loaded */
	const uint32_t *sec_default_addrs, /* per-section default address */
	const uint32_t *sec_sizes,        /* per-section image size */
	int num_sections,
	pef_import_resolve import_resolve);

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
   from `guest_addr` honoring alignment.  Returns 0 on success, sets
   *entry_point to the code entry address and *toc_base to the RTOC
   (data section base) if toc_base is not NULL.  Returns -1 on failure. */
int classic_pef_load(const uint8_t *buf, size_t len,
	uint32_t guest_addr, uint32_t *entry_point, uint32_t *toc_base);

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
