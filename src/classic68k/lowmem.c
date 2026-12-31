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
	/* TickCount advances at 60 Hz on a real Mac (VIA1 VBL timer), driven by
	   wall-clock time, not by emulated instruction count.  Software that
	   busy-waits on TickCount waits real time; software that uses
	   instruction-counting delay loops runs at interpreter speed naturally.
	   We advance (not set) so Ticks stays monotonic and app writes survive
	   between syncs. */
	static uint64_t last_ns = 0;
	static uint32_t ticks = 0;

	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	uint64_t now_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;

	if (last_ns == 0) {
		last_ns = now_ns;
		ticks = ld32(LM_Ticks);   /* preserve any guest-written value */
	} else {
		uint64_t elapsed_ns = now_ns - last_ns;
		last_ns = now_ns;
		/* 60 ticks per second. */
		ticks += (uint32_t)(elapsed_ns * 60ull / 1000000000ull);
	}

	st32(LM_Ticks, ticks);

	time_t now = time(NULL);
	/* Time: seconds since midnight, Jan 1, 1904.  1970 -> 1904 delta =
	   2082844800 seconds (70 years incl. 17 leap days). */
	st32(LM_Time, (uint32_t)now + 2082844800u);
}

void classic_LMSetMemErr(int16_t err) {
	if (mem_mapped(LM_MemErr, 2)) st32(LM_MemErr, (uint32_t)err);
}

int16_t classic_LMGetMemErr(void) {
	if (!mem_mapped(LM_MemErr, 2)) return 0;
	return (int16_t)ld32(LM_MemErr);
}
