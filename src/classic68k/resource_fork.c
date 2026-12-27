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
	/* Map header: data offset at +0, map self-offset at +2, type list at +0x0C */
	if (map_off + 0x10 > len) return -2;
	uint32_t data_off = rd32(buf, len, map_off);   /* offset to data area, from map */
	fprintf(stderr, "walk_map: data_off=0x%08x\n", data_off);
	fflush(stderr);
	uint16_t type_list_off = (uint16_t)(rd32(buf, len, map_off + 0x0C) & 0xFFFFu);
	fprintf(stderr, "walk_map: type_list_off=0x%04x\n", type_list_off);
	fflush(stderr);
	if (type_list_off == 0 || map_off + type_list_off + 2 > len) return -2;

	uint16_t ntypes = rd16(buf, len, map_off + type_list_off) + 1;
	size_t p = map_off + type_list_off + 2;

	for (uint16_t t = 0; t < ntypes; t++) {
		if (p + 8 > len) return -2;
		uint32_t ttype = rd32(buf, len, p);
		uint16_t nres = rd16(buf, len, p + 4) + 1;
		uint16_t ref_list_off = rd16(buf, len, p + 6);
		p += 8;

		if (ttype != type) continue;

		size_t refs = map_off + ref_list_off;
		for (uint16_t r = 0; r < nres; r++) {
			if (refs + 12 > len) return -2;
			int16_t rid = (int16_t)rd16(buf, len, refs);
			uint32_t res_data_off = rd32(buf, len, refs + 6);
			if (rid == id) {
				out->type = type;
				out->id = id;
				/* Absolute offset = map + data_area_offset + resource_data_offset. */
				out->data_offset = map_off + data_off + res_data_off;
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
	if (len < 0x100) return -2;
	/* The resource map traditionally starts at offset 0x100 in the fork. */
	return walk_map(buf, len, 0x100, type, id, out, err);
}

int classic_resource_fork_has_cfrg(const uint8_t *buf, size_t len, FILE *err) {
	struct classic_resource r;
	int rc = classic_resource_fork_find(buf, len, CLASSIC_RES_CFRG, 0, &r, err);
	if (rc == 0) return 1;
	if (rc == -1) return 0;
	return -1;
}
