/* classic_res.c - classic Resource Manager (Phase 5).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements GetResource, ReleaseResource, HomeResFile, CurResFile, and
 * related Resource Manager traps.  Resources are read from the application's
 * resource fork, which is mapped into guest memory at launch time.
 *
 * A resource handle is a master pointer (like Memory Manager handles) that
 * points to the resource data in guest memory.  Resources are not purgeable
 * and are never released automatically; ReleaseResource marks them as
 * released so the handle can be reused.
 *
 * All addresses are guest addresses.
 */
#include "classic_res.h"

#include "ppcx.h"   /* g_mem, st32, ld32, st16, ld16, st8, mem_mapped */
#include "classic_mem.h" /* classic_mem_heap_alloc_direct, classic_mem_heap_free_direct */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Maximum number of tracked resources. */
#define CLASSIC_RES_MAX 4096

/* Resource record. */
struct classic_res_entry {
	int in_use;            /* 1 if this record is active */
	uint32_t type;         /* resource type FourCC */
	int16_t id;            /* resource ID */
	uint32_t handle;       /* handle (master pointer address) to the resource data */
	uint32_t data_addr;    /* guest address of the resource data copy */
	uint32_t data_len;     /* length of the resource data in bytes */
	int loaded;            /* 1 if data has been loaded into guest memory */
	int released;          /* 1 if ReleaseResource has been called */
	uint16_t attributes;   /* resource attributes (resPreload, resLocked, etc.) */
};

static struct classic_res_entry g_resources[CLASSIC_RES_MAX];
static int g_res_inited = 0;

/* The application's resource fork data (guest memory address + length). */
static uint32_t g_res_fork_at = 0;
static uint8_t *g_res_fork_buf = 0;
static uint32_t g_res_fork_len = 0;

/* The current resource file refnum (simulated: always 1 for the app's fork). */
static int16_t g_cur_res_file = 1;

/* Initialize the resource manager with the resource fork data. */
void classic_res_init(uint32_t fork_at, uint32_t fork_len, const uint8_t *fork_buf) {
    memset(g_resources, 0, sizeof g_resources);
    g_res_fork_at = fork_at;
    g_res_fork_buf = fork_buf;
    g_res_fork_len = fork_len;
    g_cur_res_file = 1;
    g_res_inited = 1;
}

/* Shut down the resource manager: reset static state and drop the host
   pointer to the resource fork buffer.  Does not free `fork_buf` itself
   (caller retains ownership).  Call before freeing a fork buffer that was
   passed to classic_res_init, to avoid a dangling pointer. */
void classic_res_shutdown(void) {
    memset(g_resources, 0, sizeof g_resources);
    g_res_fork_at = 0;
    g_res_fork_buf = NULL;
    g_res_fork_len = 0;
    g_cur_res_file = 1;
    g_res_inited = 0;
}

/* Forward declarations. */
static int classic_res_alloc_index(void) {
    for (int i = 0; i < CLASSIC_RES_MAX; i++) {
        if (!g_resources[i].in_use) return i;
    }
    return -1;
}

static int classic_res_find(uint32_t type, int16_t id) {
    for (int i = 0; i < CLASSIC_RES_MAX; i++) {
        if (g_resources[i].in_use && g_resources[i].type == type && g_resources[i].id == id) return i;
    }
    return -1;
}

/* Read a big-endian 32-bit value from the resource fork at offset `off`. */
static uint32_t classic_res_rd32(const uint8_t *buf, size_t len, uint32_t off) {
    if (off + 4 > len) return 0;
    return ((uint32_t)buf[off] << 24) | ((uint32_t)buf[off + 1] << 16) |
           ((uint32_t)buf[off + 2] << 8) | (uint32_t)buf[off + 3];
}

/* Read a big-endian 16-bit value from the resource fork at offset `off`. */
static uint16_t classic_res_rd16(const uint8_t *buf, size_t len, uint32_t off) {
    if (off + 2 > len) return 0;
    return (uint16_t)((buf[off] << 8) | buf[off + 1]);
}

/* Read a byte from the resource fork at offset `off`. */
static uint8_t classic_res_rd8(const uint8_t *buf, size_t len, uint32_t off) {
    if (off >= len) return 0;
    return buf[off];
}

/* Parse the resource fork map starting at `map_off`.  Looks for a resource
   of `type` with `id`.  If found, copies the data into guest memory and
   creates a resource record.  Returns index or -1. */
static int classic_res_parse_map(const uint8_t *buf, size_t len, uint32_t map_off,
	uint32_t type, int16_t id) {
	/* Map header layout (Inside Macintosh: Resource Manager):
	   +0x00: u32 copy of data offset (offset from fork start to data area)
	   +0x04: u32 copy of map offset
	   +0x08: u32 copy of data length
	   +0x0C: u32 copy of map length
	   +0x10: u32 next map handle
	   +0x14: u16 file reference number
	   +0x16: u16 map attributes
	   +0x18: u16 type list offset (from map start)
	   +0x1A: u16 name list offset (from map start) */
	if (map_off + 0x1C > len) return -1;
	uint32_t data_off = classic_res_rd32(buf, len, 0);
	uint16_t type_list_off = classic_res_rd16(buf, len, map_off + 0x18);
	if (type_list_off == 0) return -1;

	/* Type list data starts at map_off + type_list_off (includes ntypes-1 count).
	   ref_list_offset in type entries is relative to the start of type list data. */
	size_t type_list_data = map_off + type_list_off;
	if (type_list_data + 2 > len) return -1;
	uint16_t ntypes = classic_res_rd16(buf, len, type_list_data) + 1;
	size_t tp = type_list_data + 2;   /* skip ntypes-1 */

	for (uint16_t t = 0; t < ntypes; t++) {
		if (tp + 8 > len) return -1;
		uint32_t ttype = classic_res_rd32(buf, len, tp);
		uint16_t nres = classic_res_rd16(buf, len, tp + 4) + 1;
		uint16_t ref_list_off = classic_res_rd16(buf, len, tp + 6);
		tp += 8;

		if (ttype != type) continue;

		/* ref_list_offset is relative to the start of type list data. */
		size_t rp = type_list_data + ref_list_off;
		for (uint16_t r = 0; r < nres; r++) {
			if (rp + 12 > len) return -1;
			int16_t rid = (int16_t)classic_res_rd16(buf, len, rp);
			/* ref list entry: ID(2) name(2) attrs(1) data_offset(3) handle(4) */
			uint32_t res_data_off = ((uint32_t)classic_res_rd8(buf, len, rp + 5) << 16)
			                      | ((uint32_t)classic_res_rd8(buf, len, rp + 6) << 8)
			                      | (uint32_t)classic_res_rd8(buf, len, rp + 7);
			if (rid == id) {
				/* The data offset is relative to the data area.
				   Absolute offset = data_off (from fork start) + res_data_off. */
				uint32_t abs_data_off = data_off + res_data_off;
				if (abs_data_off + 4 > len) return -1;
				uint32_t data_len = classic_res_rd32(buf, len, abs_data_off);
				uint32_t data_start = abs_data_off + 4;

				/* Allocate a proper relocatable handle (master pointer). */
				uint32_t handle = 0, copy_addr = 0;
				if (classic_mem_newhandle_direct(data_len, &handle, &copy_addr) != 0)
					return -1;

				/* Copy the resource data byte by byte (big-endian preserved). */
				if (!mem_mapped(copy_addr, data_len)) return -1;
				for (uint32_t k = 0; k < data_len; k++) {
					st8(copy_addr + k, classic_res_rd8(buf, len, data_start + k));
				}

				int ri = classic_res_alloc_index();
				if (ri < 0) return -1;

				g_resources[ri].in_use = 1;
				g_resources[ri].type = type;
				g_resources[ri].id = id;
				g_resources[ri].handle = handle;
				g_resources[ri].data_addr = copy_addr;
				g_resources[ri].data_len = data_len;
				g_resources[ri].loaded = 1;
				g_resources[ri].released = 0;
				g_resources[ri].attributes = classic_res_rd8(buf, len, rp + 4);

				return ri;
			}
			rp += 12;
		}
	}
	return -1;
}

/* GetResource (0xA9A0): load a resource by type and ID.
 *   Input:  D0 = resource type (FourCC), D1 = resource ID
 *   Output: D0 = 0 (noErr), A0 = handle to resource data or NIL
 */
int classic_res_getresource(m68k_regs_t *r, uint32_t type, int16_t id) {
	if (!g_res_inited) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	int idx = classic_res_find(type, id);
	if (idx >= 0 && g_resources[idx].loaded && !g_resources[idx].released) {
		r->d[0] = 0;
		r->a[0] = g_resources[idx].handle;
		return 0;
	}
	idx = classic_res_parse_map(g_res_fork_buf, g_res_fork_len, g_res_fork_at, type, id);
	if (idx < 0) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	r->d[0] = 0;
	r->a[0] = g_resources[idx].handle;
	return 0;
}

/* ReleaseResource (0xA9A6): release a resource handle.
 *   Input:  A0 = handle to resource
 *   Output: D0 = 0 (noErr)
 */
int classic_res_releaseresource(m68k_regs_t *r, uint32_t handle) {
	for (int i = 0; i < CLASSIC_RES_MAX; i++) {
		if (g_resources[i].in_use && g_resources[i].handle == handle) {
			g_resources[i].released = 1;
			break;
		}
	}
	r->d[0] = 0;
	return 0;
}

/* HomeResFile (0xA9A8): return the file refnum of the resource's file.
 *   Input:  A0 = handle to resource
 *   Output: D0 = file refnum
 */
int classic_res_homeresfile(m68k_regs_t *r, uint32_t handle) {
	(void)handle;
	r->d[0] = g_cur_res_file;
	return 0;
}

/* CurResFile (0xA9AF): return the current resource file refnum.
 *   Output: D0 = current file refnum
 */
int classic_res_curresfile(m68k_regs_t *r) {
	r->d[0] = g_cur_res_file;
	return 0;
}

/* CountResources (0xA9A3): count resources of a type.
 *   Input:  D0 = resource type
 *   Output: D0 = count
 */
int classic_res_countresources(m68k_regs_t *r, uint32_t type) {
	uint16_t count = 0;
	for (int i = 0; i < CLASSIC_RES_MAX; i++) {
		if (g_resources[i].in_use && g_resources[i].type == type) count++;
	}
	r->d[0] = count;
	return 0;
}

/* Count unique resource types among all loaded resources. */
int classic_res_count_types(void) {
	uint16_t count = 0;
	uint32_t seen[CLASSIC_RES_MAX];
	int nseen = 0;
	for (int i = 0; i < CLASSIC_RES_MAX; i++) {
		if (!g_resources[i].in_use) continue;
		int dup = 0;
		for (int j = 0; j < nseen; j++) {
			if (seen[j] == g_resources[i].type) { dup = 1; break; }
		}
		if (!dup) {
			if (nseen < CLASSIC_RES_MAX) seen[nseen] = g_resources[i].type;
			nseen++;
			count++;
		}
	}
	return count;
}

/* Resource fork accessors (for File Manager). */
uint32_t classic_res_fork_data(void) {
	return g_res_fork_at;
}

uint32_t classic_res_fork_len(void) {
	return g_res_fork_len;
}

const uint8_t *classic_res_fork_buf(void) {
	return g_res_fork_buf;
}

/* GetNamedResource (0xA9A2): load resource by type and name.
   Input:  D0 = resource type (FourCC), A0 = pointer to Pascal name string.
   Output: D0 = noErr, A0 = handle to resource data or NIL.
 */
int classic_res_getnamedresource(m68k_regs_t *r, uint32_t type, uint32_t name_ptr) {
	if (!g_res_inited || !name_ptr || !mem_mapped(name_ptr, 1)) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* Read Pascal name from guest memory. */
	uint8_t name_len = ld8(name_ptr);
	if (name_len > 255) name_len = 255;
	if (name_len == 0 || !mem_mapped(name_ptr + 1, name_len)) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	char name_buf[256] = {0};
	for (uint8_t i = 0; i < name_len; i++)
		name_buf[i] = (char)ld8(name_ptr + 1 + i);

	/* Parse resource map to find matching type and name. */
	if (!g_res_fork_buf || g_res_fork_len == 0) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* Read map header. */
	uint32_t data_off = classic_res_rd32(g_res_fork_buf, g_res_fork_len, 0);
	uint16_t type_list_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, 0x18);
	if (type_list_off == 0) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	uint16_t name_list_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, 0x1A);
	size_t type_list_data = g_res_fork_at + type_list_off;
	if (type_list_data + 2 > g_res_fork_at + g_res_fork_len) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	uint16_t ntypes = classic_res_rd16(g_res_fork_buf, g_res_fork_len, type_list_data) + 1;
	size_t tp = type_list_data + 2;

	for (uint16_t t = 0; t < ntypes; t++) {
		if (tp + 8 > g_res_fork_at + g_res_fork_len) return -1;
		uint32_t ttype = classic_res_rd32(g_res_fork_buf, g_res_fork_len, tp);
		uint16_t nres = classic_res_rd16(g_res_fork_buf, g_res_fork_len, tp + 4) + 1;
		uint16_t ref_list_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, tp + 6);
		tp += 8;

		if (ttype != type) continue;

		size_t rp = g_res_fork_at + type_list_off + ref_list_off;
		for (uint16_t r_idx = 0; r_idx < nres; r_idx++) {
			if (rp + 12 > g_res_fork_at + g_res_fork_len) break;
			int16_t rid = (int16_t)classic_res_rd16(g_res_fork_buf, g_res_fork_len, rp);
			uint16_t name_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, rp + 2);
			uint8_t attrs = classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 4);
			uint32_t res_data_off = ((uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 5) << 16)
			                      | ((uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 6) << 8)
			                      | (uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 7);
			rp += 12;

			/* Read resource name from name list. */
			if (name_off == 0 || name_off == 0xFFFF) continue;
			size_t name_list_data = g_res_fork_at + name_list_off;
			size_t res_name_pos = name_list_data + name_off;
			if (res_name_pos + 1 > g_res_fork_at + g_res_fork_len) continue;
			uint8_t res_name_len = classic_res_rd8(g_res_fork_buf, g_res_fork_len, res_name_pos);
			if (res_name_len != name_len) continue;
			if (res_name_pos + 1 + res_name_len > g_res_fork_at + g_res_fork_len) continue;

			int match = 1;
			for (uint8_t i = 0; i < res_name_len; i++) {
				char c = (char)classic_res_rd8(g_res_fork_buf, g_res_fork_len, res_name_pos + 1 + i);
				if (c != name_buf[i]) { match = 0; break; }
			}
			if (!match) continue;

			/* Found matching resource - load it. */
			uint32_t abs_data_off = g_res_fork_at + data_off + res_data_off;
			if (abs_data_off + 4 > g_res_fork_at + g_res_fork_len) continue;
			uint32_t data_len = classic_res_rd32(g_res_fork_buf, g_res_fork_len, abs_data_off);
			uint32_t data_start = abs_data_off + 4;

			uint32_t handle = 0, copy_addr = 0;
			if (classic_mem_newhandle_direct(data_len, &handle, &copy_addr) != 0)
				continue;
			if (!mem_mapped(copy_addr, data_len)) continue;
			for (uint32_t k = 0; k < data_len; k++)
				st8(copy_addr + k, classic_res_rd8(g_res_fork_buf, g_res_fork_len, data_start + k));

			int ri = classic_res_alloc_index();
			if (ri < 0) continue;

			g_resources[ri].in_use = 1;
			g_resources[ri].type = type;
			g_resources[ri].id = rid;
			g_resources[ri].handle = handle;
			g_resources[ri].data_addr = copy_addr;
			g_resources[ri].data_len = data_len;
			g_resources[ri].loaded = 1;
			g_resources[ri].released = 0;
			g_resources[ri].attributes = attrs;

			r->d[0] = 0;
			r->a[0] = handle;
			return 0;
		}
	}

	r->d[0] = 0;
	r->a[0] = 0;
	return 0;
}

/* GetIndResource (0xA9A4): load nth resource of given type.
   Input:  D0 = resource type (FourCC), D1 = index (0-based).
   Output: D0 = noErr, A0 = handle to resource data or NIL.
 */
int classic_res_getindresource(m68k_regs_t *r, uint32_t type, uint16_t index) {
	if (!g_res_inited || !g_res_fork_buf || g_res_fork_len == 0) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* Parse resource map to find nth resource of given type. */
	uint32_t data_off = classic_res_rd32(g_res_fork_buf, g_res_fork_len, 0);
	uint16_t type_list_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, 0x18);
	if (type_list_off == 0) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	size_t type_list_data = g_res_fork_at + type_list_off;
	if (type_list_data + 2 > g_res_fork_at + g_res_fork_len) {
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	uint16_t ntypes = classic_res_rd16(g_res_fork_buf, g_res_fork_len, type_list_data) + 1;
	size_t tp = type_list_data + 2;

	uint16_t found = 0;
	for (uint16_t t = 0; t < ntypes; t++) {
		if (tp + 8 > g_res_fork_at + g_res_fork_len) break;
		uint32_t ttype = classic_res_rd32(g_res_fork_buf, g_res_fork_len, tp);
		uint16_t nres = classic_res_rd16(g_res_fork_buf, g_res_fork_len, tp + 4) + 1;
		uint16_t ref_list_off = classic_res_rd16(g_res_fork_buf, g_res_fork_len, tp + 6);
		tp += 8;

		if (ttype != type) continue;

		size_t rp = g_res_fork_at + type_list_off + ref_list_off;
		for (uint16_t r_idx = 0; r_idx < nres; r_idx++) {
			if (rp + 12 > g_res_fork_at + g_res_fork_len) break;
			int16_t rid = (int16_t)classic_res_rd16(g_res_fork_buf, g_res_fork_len, rp);
			uint32_t res_data_off = ((uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 5) << 16)
			                      | ((uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 6) << 8)
			                      | ((uint32_t)classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp + 7));
			rp += 12;

			if (found == index) {
				/* Found the nth resource - load it. */
				uint32_t abs_data_off = g_res_fork_at + data_off + res_data_off;
				if (abs_data_off + 4 > g_res_fork_at + g_res_fork_len) {
					r->d[0] = 0;
					r->a[0] = 0;
					return 0;
				}
				uint32_t data_len = classic_res_rd32(g_res_fork_buf, g_res_fork_len, abs_data_off);
				uint32_t data_start = abs_data_off + 4;

				uint32_t handle = 0, copy_addr = 0;
				if (classic_mem_newhandle_direct(data_len, &handle, &copy_addr) != 0) {
					r->d[0] = 0;
					r->a[0] = 0;
					return 0;
				}
				if (!mem_mapped(copy_addr, data_len)) {
					r->d[0] = 0;
					r->a[0] = 0;
					return 0;
				}
				for (uint32_t k = 0; k < data_len; k++)
					st8(copy_addr + k, classic_res_rd8(g_res_fork_buf, g_res_fork_len, data_start + k));

				int ri = classic_res_alloc_index();
				if (ri < 0) {
					r->d[0] = 0;
					r->a[0] = 0;
					return 0;
				}

				g_resources[ri].in_use = 1;
				g_resources[ri].type = type;
				g_resources[ri].id = rid;
				g_resources[ri].handle = handle;
				g_resources[ri].data_addr = copy_addr;
				g_resources[ri].data_len = data_len;
				g_resources[ri].loaded = 1;
				g_resources[ri].released = 0;
				g_resources[ri].attributes = classic_res_rd8(g_res_fork_buf, g_res_fork_len, rp - 12 + 4);

				r->d[0] = 0;
				r->a[0] = handle;
				return 0;
			}
			found++;
		}
	}

	r->d[0] = 0;
	r->a[0] = 0;
	return 0;
}

/* Dump all resources (for debugging/tracing). */
void classic_res_dump(FILE *out) {
	if (!out) out = stderr;
	fprintf(out, "classic68k: resources:\n");
	int any = 0;
	for (int i = 0; i < CLASSIC_RES_MAX; i++) {
		if (g_resources[i].in_use) {
			fprintf(out, "classic68k:   type='%c%c%c%c' id=%d handle=$%08x data=$%08x len=%u%s\n",
				(char)((g_resources[i].type >> 24) & 0xFF),
				(char)((g_resources[i].type >> 16) & 0xFF),
				(char)((g_resources[i].type >> 8) & 0xFF),
				(char)((g_resources[i].type & 0xFF)),
				g_resources[i].id,
				g_resources[i].handle,
				g_resources[i].data_addr,
				g_resources[i].data_len,
				g_resources[i].released ? " (released)" : "");
			any = 1;
		}
	}
	if (!any) fprintf(out, "classic68k:   (none)\n");
}
