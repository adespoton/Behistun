/* lowmem.c - classic Mac low-memory globals (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements read/write access to low-memory globals through ppcx's
 * big-endian ld32/st32 accessors on g_mem + a.
 */
#include "lowmem.h"

#include "ppcx.h"   /* g_mem, ld32, st32, mem_mapped */

#include <stdint.h>
#include <time.h>

void classic_lowmem_init(uint32_t lm_base, uint32_t zone,
	uint32_t appl_limit, uint32_t a5) {
	(void)lm_base;
	if (!mem_mapped(LM_TheZone, 4)) return;
	st32(LM_TheZone, zone);
	st32(LM_ApplZone, zone);
	st32(LM_SysZone, zone);   /* system zone = app zone in our simplified model */
	st32(LM_ApplLimit, appl_limit);
	st32(LM_CurrentA5, a5);
	/* Ticks and Time are synced by classic_lowmem_clock_sync(). */
}

int classic_lowmem_read32(uint32_t offset, uint32_t *out) {
	if (!mem_mapped(offset, 4)) return -1;
	*out = ld32(offset);
	return 0;
}

int classic_lowmem_write32(uint32_t offset, uint32_t v) {
	if (!mem_mapped(offset, 4)) return -1;
	st32(offset, v);
	return 0;
}

void classic_lowmem_clock_sync(void) {
	if (!mem_mapped(LM_Ticks, 4) || !mem_mapped(LM_Time, 4)) return;
	time_t now = time(NULL);
	/* Ticks: 1/60 s since boot.  We don't know boot time, so use a
	   fixed offset plus a monotonic-ish value.  For determinism, base
	   it on wall-clock seconds (coarse but sufficient for tests). */
	uint32_t ticks = (uint32_t)((uint64_t)now * 60u % 0x100000000ull);
	uint32_t secs = (uint32_t)now;   /* seconds since 1970; Mac epoch offset not applied */
	st32(LM_Ticks, ticks);
	st32(LM_Time, secs + 2082844800u);   /* 1970 -> 1904 delta */
}

void classic_LMSetMemErr(int16_t err) {
	if (mem_mapped(LM_MemErr, 2)) st32(LM_MemErr, (uint32_t)err);
}

int16_t classic_LMGetMemErr(void) {
	if (!mem_mapped(LM_MemErr, 2)) return 0;
	return (int16_t)ld32(LM_MemErr);
}
