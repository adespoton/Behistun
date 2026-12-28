#ifndef CLASSIC68K_RESOURCE_FORK_H
#define CLASSIC68K_RESOURCE_FORK_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* resource_fork.h - parse a classic Mac resource fork buffer to find CODE
 * resources, in particular CODE 0 (the main code segment of a classic
 * application).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * The parser works on a memory buffer (the caller is responsible for reading
 * the resource fork from disk, e.g. via macOS's O_FORK / FSGetCatalogInfo /
 * fr_* APIs, or by generating a synthetic fixture in memory).  It never casts
 * a guest address to a host pointer; all addresses are uint32 offsets into the
 * caller's buffer.
 *
 * Resource fork layout (Inside Macintosh, Resource Manager):
 *   The fork consists of resource data followed by a resource map.
 *   The map header contains offsets (relative to the start of the map) to the
 *   type list and name list.  Each type lists its resources; each resource
 *   reference holds a 16-bit ID, attributes, and a 32-bit offset into the data
 *   area.  CODE 0 (ID 0) is the main code segment of a classic application.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* A located resource within a resource fork buffer. */
struct classic_resource {
	uint32_t type;          /* FourCC, e.g. 'CODE' = 0x434F4445 */
	int16_t id;             /* resource ID */
	uint32_t data_offset;   /* offset into the buffer where the data starts */
	uint32_t data_length;   /* length of the data in bytes */
};

/* The FourCC constants we care about. */
#define CLASSIC_RES_CODE 0x434F4445u   /* 'CODE' */
#define CLASSIC_RES_CFRG 0x63667267u   /* 'cfrg' */
#define CLASSIC_RES_SIZE 0x53495A45u   /* 'SIZE' */

/* Parse `buf` (length `len`) as a resource fork and return the CODE resource
   with the given `id`, or NULL if not found.  The returned struct points into
   `buf`; the caller must keep `buf` alive.  Returns -1 with a message on err
   if the buffer is malformed. */
int classic_resource_fork_find(const uint8_t *buf, size_t len, uint32_t type,
	int16_t id, struct classic_resource *out, FILE *err);

/* Convenience: locate CODE 0.  Returns 0 on success, -1 if CODE 0 is absent. */
static inline int classic_resource_fork_find_code0(const uint8_t *buf, size_t len,
	struct classic_resource *out, FILE *err)
{
	return classic_resource_fork_find(buf, len, CLASSIC_RES_CODE, 0, out, err);
}

/* Returns 1 if the buffer's resource fork contains a cfrg resource (i.e. the
   file is a PEF/CFM application and should NOT be treated as a classic CODE
   app), 0 otherwise, -1 on error. */
int classic_resource_fork_has_cfrg(const uint8_t *buf, size_t len, FILE *err);

/* Count the number of resources of `type` in the resource fork.  Returns the
   count, or -1 on malformed input. */
int classic_resource_fork_count_type(const uint8_t *buf, size_t len, uint32_t type,
	FILE *err);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_RESOURCE_FORK_H */
