#ifndef CLASSICPPC_CLASSIC_MEM_H
#define CLASSICPPC_CLASSIC_MEM_H

#include <stdint.h>
#include <stddef.h>
#include "ppcx.h"

/* classicppc_mem.h - PPC Memory Manager trap handlers.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements Memory Manager traps (NewPtr, DisposePtr, NewHandle, etc.)
 * for PPC classic applications.  Arguments are read from PPC registers
 * (r3, r4, ...) and results are written to r3.
 *
 * All addresses are guest addresses (uint32 offsets into g_mem + a).
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the Memory Manager over the application heap. */
int classicppc_mem_init(uint32_t heap_start, uint32_t heap_limit);

/* NewPtr: D0 = size; A0 = address or NIL. */
int classicppc_mem_newptr(cpu_t *r, uint32_t size);
/* DisposePtr: A0 = pointer. */
int classicppc_mem_disposptr(cpu_t *r, uint32_t ptr);
/* NewPtrClear: D0 = size; A0 = address or NIL (zero-filled). */
int classicppc_mem_newptrclear(cpu_t *r, uint32_t size);
/* HLock: A0 = handle. */
int classicppc_mem_hlock(cpu_t *r, uint32_t handle);
/* HUnlock: A0 = handle. */
int classicppc_mem_hunlock(cpu_t *r, uint32_t handle);
/* NewHandle: D0 = size; A0 = handle or NIL. */
int classicppc_mem_newhandle(cpu_t *r, uint32_t size);
/* DisposeHandle: A0 = handle. */
int classicppc_mem_disposhandle(cpu_t *r, uint32_t handle);
/* GetHandleSize: A0 = handle; D0 = size. */
int classicppc_mem_gethandlesize(cpu_t *r, uint32_t handle);
/* SetHandleSize: A0 = handle, D0 = new size. */
int classicppc_mem_sethandlesize(cpu_t *r, uint32_t handle, uint32_t size);
/* EmptyHandle: A0 = handle. */
int classicppc_mem_emptyhandle(cpu_t *r, uint32_t handle);

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_CLASSIC_MEM_H */
