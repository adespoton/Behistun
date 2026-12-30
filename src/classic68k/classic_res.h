#ifndef CLASSIC68K_CLASSIC_RES_H
#define CLASSIC68K_CLASSIC_RES_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "m68k.h"

/* classic_res.h - classic Resource Manager (Phase 5).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements GetResource, ReleaseResource, HomeResFile, CurResFile,
 * CountResources over the application's resource fork.
 *
 * All addresses are guest addresses.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the resource manager with the resource fork data (guest
   memory address and length).  `fork_buf` is the host pointer to the
   resource fork data (for reading), `fork_len` is its length. */
void classic_res_init(uint32_t fork_at, uint32_t fork_len, const uint8_t *fork_buf);

/* Shut down the resource manager: reset static state and drop the host
   pointer to the resource fork buffer.  Does not free `fork_buf` itself
   (caller retains ownership).  Call before freeing a fork buffer that was
   passed to classic_res_init, to avoid a dangling pointer. */
void classic_res_shutdown(void);

/* Resource Manager traps.  Each takes the 68k registers and updates them
   in place (result in D0, etc.).  Returns 0 on success. */
int classic_res_getresource(m68k_regs_t *r, uint32_t type, int16_t id);
int classic_res_releaseresource(m68k_regs_t *r, uint32_t handle);
int classic_res_homeresfile(m68k_regs_t *r, uint32_t handle);
int classic_res_curresfile(m68k_regs_t *r);
int classic_res_countresources(m68k_regs_t *r, uint32_t type);

/* Count unique resource types among all loaded resources. */
int classic_res_count_types(void);

/* Resource fork accessors (for File Manager).  Return the host pointer
   and guest address of the application's resource fork data. */
uint32_t classic_res_fork_data(void);
uint32_t classic_res_fork_len(void);
const uint8_t *classic_res_fork_buf(void);

/* Read a big-endian 32-bit value from buffer at offset off.  Used by
   resource_fork.c to read resource data lengths from map entries. */
uint32_t classic_res_rd32(const uint8_t *buf, size_t len, uint32_t off);

/* GetNamedResource (0xA9A2): load resource by type and name. */
int classic_res_getnamedresource(m68k_regs_t *r, uint32_t type, uint32_t name_ptr);

/* GetIndResource (0xA9A4): load nth resource of given type. */
int classic_res_getindresource(m68k_regs_t *r, uint32_t type, uint16_t index);

/* Debug helper. */
void classic_res_dump(FILE *out);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_RES_H */
