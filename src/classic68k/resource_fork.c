/* resource_fork.c - classic Mac resource fork parser (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements the resource fork layout described in Inside Macintosh:
 * Resource Manager.  Works on a memory buffer; the caller reads the fork
 * from disk (or synthesizes it).
 */
#include "resource_fork.h"

#include <stdio.h>
#include <string.h>

/* Read a big-endian 16-bit value at offset o in buf. */
static uint16_t rd16(const uint8_t *buf, size_t len, size_t o) {
	if (o + 2 > len) return 0;
	return (uint16_t)((buf[o] << 8) | buf[o + 1]);
}
/* Read a big-endian 32-bit value at offset o in buf. */
static uint32_t rd32(const uint8_t *buf, size_t len, size_t o) {
	if (o + 4 > len) return 0;
	return ((uint32_t)buf[o] << 24) | ((uint32_t)buf[o + 1] << 16) |
	       ((uint32_t)buf[o + 2] << 8) | (uint32_t)buf[o + 3];
}

/* Walk the resource fork map looking for a resource of type/id.
   Returns 0 on success (fills out), -1 if not found, -2 on malformed input. */
static int walk_map(const uint8_t *buf, size_t len, size_t map_off,
	uint32_t type, int16_t id, struct classic_resource *out, FILE *err) {
	fprintf(stderr, "walk_map: map_off=0x%zx len=0x%zx\n", map_off, len);
	fflush(stderr);
	(void)err;
	/* Map header layout (Inside Macintosh: Resource Manager):
	   +0x00: u32 data offset (offset from fork start to data area)
	   +0x04: u32 map self offset (offset from fork start to this map)
	   +0x08: u32 next map (0 = none)
	   +0x0C: u16 file reference number
	   +0x0E: u16 map attributes
	   +0x10: u16 type list offset (from map start)
	   +0x12: u16 name list offset (from map start) */
	if (map_off + 0x14 > len) return -2;
	/* The data offset at map+0x00 is the offset from fork start to the
	   data area (same value as the fork header at offset 0).  Read it
	   from the fork header so synthetic forks that don't initialise
	   map+0x00 still work via the header. */
	uint32_t data_off = rd32(buf, len, 0);   /* offset from fork start to data area */
	if (data_off == 0) data_off = rd32(buf, len, map_off);   /* fallback: map header */
	fprintf(stderr, "walk_map: data_off=0x%08x\n", data_off);
	fflush(stderr);
	uint16_t type_list_off = rd16(buf, len, map_off + 0x10);
	fprintf(stderr, "walk_map: type_list_off=0x%04x\n", type_list_off);
	fflush(stderr);
	if (type_list_off == 0 || map_off + type_list_off + 2 > len) return -2;

	uint16_t ntypes = rd16(buf, len, map_off + type_list_off) + 1;
	/* The type list data starts at map_off + type_list_off (including the
	   ntypes-1 count). ref_list_offset in each type entry is relative to
	   the start of the type list data. */
	size_t type_list_data = map_off + type_list_off;
	size_t p = type_list_data + 2;   /* skip ntypes-1 */

	for (uint16_t t = 0; t < ntypes; t++) {
		if (p + 8 > len) return -2;
		uint32_t ttype = rd32(buf, len, p);
		uint16_t nres = rd16(buf, len, p + 4) + 1;
		uint16_t ref_list_off = rd16(buf, len, p + 6);
		p += 8;

		if (ttype != type) continue;

		/* ref_list_offset is relative to the start of the type list data. */
		size_t refs = type_list_data + ref_list_off;
		for (uint16_t r = 0; r < nres; r++) {
			if (refs + 12 > len) return -2;
			int16_t rid = (int16_t)rd16(buf, len, refs);
			/* Standard Mac resource reference entry:
			   +0: ID (2 bytes)
			   +2: name offset (2 bytes)
			   +4: attributes (1 byte)
			   +5: data offset (3 bytes, offset from data area start)
			   +8: handle (4 bytes) */
			uint32_t res_data_off = ((uint32_t)buf[refs + 5] << 16)
			                      | ((uint32_t)buf[refs + 6] << 8)
			                      | (uint32_t)buf[refs + 7];
			if (rid == id) {
				out->type = type;
				out->id = id;
				/* Absolute offset = data area start (fork start + data_off)
				   plus the resource's data offset within the data area. */
				out->data_offset = data_off + res_data_off;
				out->data_length = 0xFFFFFFFFu;   /* sentinel: unknown */
				return 0;
			}
			refs += 12;
		}
	}
	return -1;
}

int classic_resource_fork_find(const uint8_t *buf, size_t len, uint32_t type,
	int16_t id, struct classic_resource *out, FILE *err) {
	if (!buf || !out) return -2;
	if (len < 16) return -2;
	/* The resource fork header at offset 0 contains:
	   +0x00: u32 data offset
	   +0x04: u32 map offset
	   +0x08: u32 data length
	   +0x0C: u32 map length */
	uint32_t map_off = rd32(buf, len, 4);
	if (map_off == 0 || map_off >= len) map_off = 0x100;   /* fall back to traditional */
	return walk_map(buf, len, map_off, type, id, out, err);
}

int classic_resource_fork_has_cfrg(const uint8_t *buf, size_t len, FILE *err) {
	struct classic_resource r;
	int rc = classic_resource_fork_find(buf, len, CLASSIC_RES_CFRG, 0, &r, err);
	if (rc == 0) return 1;
	if (rc == -1) return 0;
	return -1;
}

/* Count the number of resources of a given type in the resource fork.
   Returns the count, or -1 on malformed input. */
int classic_resource_fork_count_type(const uint8_t *buf, size_t len, uint32_t type,
	FILE *err) {
	if (!buf || len < 16) return -1;
	uint32_t map_off = rd32(buf, len, 4);
	if (map_off == 0 || map_off >= len) map_off = 0x100;
	if (map_off + 0x14 > len) return -1;
	uint16_t type_list_off = rd16(buf, len, map_off + 0x10);
	if (type_list_off == 0) return 0;
	size_t type_list_data = map_off + type_list_off;
	if (type_list_data + 2 > len) return -1;
	uint16_t ntypes = rd16(buf, len, type_list_data) + 1;
	size_t p = type_list_data + 2;
	int count = 0;
	for (uint16_t t = 0; t < ntypes; t++) {
		if (p + 8 > len) return -1;
		uint32_t ttype = rd32(buf, len, p);
		uint16_t nres = rd16(buf, len, p + 4) + 1;
		p += 8;
		if (ttype == type) count += nres;
	}
	return count;
}
