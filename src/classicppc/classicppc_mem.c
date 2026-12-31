/* classicppc_mem.c - PPC Memory Manager trap handlers.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements Memory Manager traps (NewPtr, DisposePtr, NewHandle, etc.)
 * for PPC classic applications.  Arguments are read from PPC registers
 * (r3, r4, ...) and results are written to r3.
 *
 * All addresses are guest addresses (uint32 offsets into g_mem + a).
 */
#include "classicppc_mem.h"
#include "classic_mem.h"
#include "m68k.h"
#include "ppcx.h"

#include <stdint.h>
#include <string.h>

/* Helper: call a 68k-style Memory Manager trap from PPC.
   Creates a temporary m68k_regs_t, sets D0 from PPC r3, calls the 68k
   function, then writes A0 back to PPC r3. */
#define CALL_MEM68K(fn, r)                                         \
    do {                                                           \
        m68k_regs_t tmp;                                           \
        memset(&tmp, 0, sizeof tmp);                               \
        tmp.d[0] = r->gpr[3];                                      \
        fn(&tmp, r->gpr[3]);                                       \
        r->gpr[3] = tmp.a[0];                                      \
    } while (0)

int classicppc_mem_init(uint32_t heap_start, uint32_t heap_limit) {
    return classic_mem_init(heap_start, heap_limit);
}

int classicppc_mem_newptr(cpu_t *r, uint32_t size) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.d[0] = size;
    classic_mem_newptr(&tmp, size);
    r->gpr[3] = tmp.a[0];
    return 0;
}

int classicppc_mem_disposptr(cpu_t *r, uint32_t ptr) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = ptr;
    classic_mem_disposptr(&tmp, ptr);
    r->gpr[3] = 0;
    return 0;
}

int classicppc_mem_newptrclear(cpu_t *r, uint32_t size) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.d[0] = size;
    classic_mem_newptrclear(&tmp, size);
    r->gpr[3] = tmp.a[0];
    return 0;
}

int classicppc_mem_hlock(cpu_t *r, uint32_t handle) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    classic_mem_hlock(&tmp, handle);
    r->gpr[3] = 0;
    return 0;
}

int classicppc_mem_hunlock(cpu_t *r, uint32_t handle) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    classic_mem_hunlock(&tmp, handle);
    r->gpr[3] = 0;
    return 0;
}

int classicppc_mem_newhandle(cpu_t *r, uint32_t size) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.d[0] = size;
    classic_mem_newhandle(&tmp, size);
    r->gpr[3] = tmp.a[0];
    return 0;
}

int classicppc_mem_disposhandle(cpu_t *r, uint32_t handle) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    classic_mem_disposhandle(&tmp, handle);
    r->gpr[3] = 0;
    return 0;
}

int classicppc_mem_gethandlesize(cpu_t *r, uint32_t handle) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    classic_mem_gethandlesize(&tmp, handle);
    r->gpr[3] = tmp.d[0];
    return 0;
}

int classicppc_mem_sethandlesize(cpu_t *r, uint32_t handle, uint32_t size) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    tmp.d[0] = size;
    classic_mem_sethandlesize(&tmp, handle, size);
    r->gpr[3] = 0;
    return 0;
}

int classicppc_mem_emptyhandle(cpu_t *r, uint32_t handle) {
    m68k_regs_t tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.a[0] = handle;
    classic_mem_emptyhandle(&tmp, handle);
    r->gpr[3] = 0;
    return 0;
}
