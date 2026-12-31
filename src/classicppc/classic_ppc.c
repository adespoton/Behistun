/* classic_ppc.c - PPC-specific functions for classicppc.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Provides PPC-specific functionality: PEF loading, A5 world setup,
 * trap dispatch for PPC, and mixed-mode (68k <-> PPC) support.
 */
#include "classic_ppc.h"
#include "classic_mem.h"
#include "ppcx.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

int classicppc_install_pef(const struct classicppc_memory *mem,
	const uint8_t *pef_bytes, uint32_t pef_len)
{
	if (!mem || !pef_bytes || pef_len == 0) return -1;
	if (!mem_mapped(mem->code_at, pef_len)) return -1;

	/* Copy PEF code into guest memory (big-endian bytes, already in correct
	   order since PEF stores them big-endian). */
	memcpy((void *)(uintptr_t)(g_mem + mem->code_at), pef_bytes, pef_len);
	return 0;
}

uint32_t classicppc_pef_entry_point(const uint8_t *pef_buf, uint32_t pef_len)
{
	/* PEF entry point is stored in the PEF header.  For now, return
	   the code section start (the loader fills this in). */
	(void)pef_buf; (void)pef_len;
	return 0x00200000u;   /* default PEF entry point */
}

uint32_t classicppc_guest_call(cpu_t *cpu, u32 fn_addr, int nargs,
	const u32 *args)
{
	/* Use ppx's guest_call to call a PPC function from the classic runtime. */
	return guest_call(cpu, fn_addr, nargs, args);
}
