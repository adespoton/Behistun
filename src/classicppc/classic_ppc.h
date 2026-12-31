#ifndef CLASSICPPC_CLASSIC_PPC_H
#define CLASSICPPC_CLASSIC_PPC_H

#include <stdint.h>
#include "ppcx.h"
#include "classicppc.h"
#include "a5world.h"

#ifdef __cplusplus
extern "C" {
#endif

/* classic_ppc.h - PPC-specific functions for classicppc.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Provides PPC-specific functionality: PEF loading, A5 world setup,
 * trap dispatch for PPC, and mixed-mode (68k <-> PPC) support.
 */

/* Install PEF code into guest memory.  `pef_bytes`/`pef_len` are the PEF
   code section bytes already in guest memory.  Returns 0 on success. */
int classicppc_install_pef(const struct classicppc_memory *mem,
	const uint8_t *pef_bytes, uint32_t pef_len);

/* Return the entry point for a PEF application. */
uint32_t classicppc_pef_entry_point(const uint8_t *pef_buf, uint32_t pef_len);

/* Call a PPC function via guest_call.  `fn_addr` is the guest address of
   the function, `nargs` is the number of arguments, `args` is the array
   of argument values.  Returns r3. */
uint32_t classicppc_guest_call(cpu_t *cpu, u32 fn_addr, int nargs,
	const u32 *args);

/* Convert a guest address to a host pointer for PPC code. */
static inline void *ppc_guest_ptr(u32 a) {
	return GPTR(a);
}

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_CLASSIC_PPC_H */
