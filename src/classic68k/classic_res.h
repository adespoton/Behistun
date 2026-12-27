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
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the resource manager with the resource fork data (guest
   memory address and length). */
void classic_res_init(uint32_t fork_at, uint32_t fork_len);

/* Resource Manager traps.  Each takes the 68k registers and updates them
   in place (result in D0, etc.).  Returns 0 on success. */
int classic_res_getresource(m68k_regs_t *r, uint32_t type, int16_t id);
int classic_res_releaseresource(m68k_regs_t *r, uint32_t handle);
int classic_res_homeresfile(m68k_regs_t *r, uint32_t handle);
int classic_res_curresfile(m68k_regs_t *r);
int classic_res_countresources(m68k_regs_t *r, uint32_t type);

/* Debug helper. */
void classic_res_dump(FILE *out);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_RES_H */
