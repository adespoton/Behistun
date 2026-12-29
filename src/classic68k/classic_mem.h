#ifndef CLASSIC68K_CLASSIC_MEM_H
#define CLASSIC68K_CLASSIC_MEM_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#include "m68k.h"

/* classic_mem.h - classic Memory Manager (Phase 5).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements NewPtr/DisposePtr/NewHandle/DisposeHandle/HLock/HUnlock over
 * the application heap partition.  All addresses are guest addresses.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the memory manager with the application heap bounds.
   Returns 0 on success. */
int classic_mem_init(uint32_t heap_start, uint32_t heap_limit);

/* Low-level heap allocation (bypasses the trap interface).  Used by the
   Resource Manager and other subsystems that need to allocate memory
   without a CPU context.  Returns the guest address or 0 on failure. */
uint32_t classic_mem_heap_alloc_direct(uint32_t size);

/* Mark a direct allocation as free (bump allocator: no-op). */
void classic_mem_heap_free_direct(uint32_t addr);

/* Allocate a relocatable handle (master pointer + data block) without a CPU
   context.  Used by the Resource Manager.  Returns 0 on success. */
int classic_mem_newhandle_direct(uint32_t size, uint32_t *handle_out,
                                 uint32_t *data_out);

/* Memory Manager traps.  Each takes the 68k registers and updates them
   in place (result in D0, etc.).  Returns 0 on success. */
int classic_mem_newptr(m68k_regs_t *r, uint32_t size);
int classic_mem_disposptr(m68k_regs_t *r, uint32_t ptr);
int classic_mem_newhandle(m68k_regs_t *r, uint32_t size);
int classic_mem_disposhandle(m68k_regs_t *r, uint32_t handle);
int classic_mem_hlock(m68k_regs_t *r, uint32_t handle);
int classic_mem_hunlock(m68k_regs_t *r, uint32_t handle);

/* Additional Memory Manager traps (CLASSIC implementations). */
int classic_mem_newptrclear(m68k_regs_t *r, uint32_t size);
int classic_mem_gethandlesize(m68k_regs_t *r, uint32_t handle);
int classic_mem_sethandlesize(m68k_regs_t *r, uint32_t handle, uint32_t size);
int classic_mem_emptyhandle(m68k_regs_t *r, uint32_t handle);
int classic_mem_blockmovedata(m68k_regs_t *r, uint32_t src, uint32_t dst, uint32_t size);

/* Handle-to-handle and pointer-to-handle Memory Manager traps. */
int classic_mem_handtohand(m68k_regs_t *r, uint32_t src_handle);
int classic_mem_ptrtohand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size);
int classic_mem_ptrtoxhand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size, uint32_t dst_handle);
int classic_mem_handandhand(m68k_regs_t *r, uint32_t src_handle, uint32_t dst_handle);
int classic_mem_ptrandhand(m68k_regs_t *r, uint32_t src_ptr, uint32_t size, uint32_t dst_handle);

/* Resolve a handle to its data address.  Returns 0 on success, -1 if
   the handle is invalid.  *data_out is set to 0 for a NIL handle. */
int classic_mem_resolve_handle(uint32_t handle, uint32_t *data_out);

/* Debug helpers. */
uint32_t classic_mem_alloc_size(uint32_t addr);
void classic_mem_dump(FILE *out);

/* Return total free bytes in the application heap (bump allocator). */
uint32_t classic_mem_free_space(void);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_MEM_H */
