#ifndef CLASSIC68K_LOWMEM_H
#define CLASSIC68K_LOWMEM_H

#include <stdint.h>

/* lowmem.h - classic Mac low-memory globals (Phase 3).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Low-memory globals live at guest addresses 0x0000-0x0FFF (and beyond).
 * The 68k CPU reads them by absolute address; VBR=0 so exception vectors
 * are also at 0.  This module owns the globals the classic runtime manages
 * directly: zone pointers, ApplLimit, Ticks/Time, and CurrentA5.
 *
 * All access goes through ppcx's big-endian ld32/st32 accessors on
 * g_mem + a.  Never cast a guest address to a host pointer.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Offsets of the low-memory globals the classic runtime manages directly. */
enum {
	/* TheZone: handle to the current zone (application zone while running an app). */
	LM_TheZone = 0x0824u,
	/* ApplZone: pointer to the application zone. */
	LM_ApplZone = 0x0828u,
	/* SysZone: pointer to the system zone. */
	LM_SysZone = 0x082Cu,
	/* ApplLimit: the heap cannot grow beyond this address. */
	LM_ApplLimit = 0x081Au,
	/* CurrentA5: the application's A5 value (Inside Macintosh: Memory 1-77). */
	LM_CurrentA5 = 0x0904u,
	/* CurJTOffset: byte offset from A5 to the jump table (IM: II-62). */
	LM_CurJTOffset = 0x0934u,
	/* thePort: pointer to the current GrafPort. */
	LM_ThePort = 0x09DAu,
	/* MemErr: result code of the last Memory Manager call. */
	LM_MemErr = 0x00A0u,
	/* ResErr: result code of the last Resource Manager call. */
	LM_ResErr = 0x00A6u,
	/* Ticks: 1/60-second tick count since boot. */
	LM_Ticks = 0x016Au,
	/* Time: seconds since midnight, Jan 1, 1904. */
	LM_Time = 0x020Cu,
	/* JGrafPort: handle to the current graphics port. */
	LM_JGrafPort = 0x0120u,
};

/* Initialize low-memory globals for a classic application.
   `lm_base` is the guest address of the low-memory block (normally 0).
   `zone` is the guest address of the application zone record.
   `appl_limit` is the ApplLimit value. `a5` is the application's A5. */
void classic_lowmem_init(uint32_t lm_base, uint32_t zone,
	uint32_t appl_limit, uint32_t a5);

/* Read a 32-bit low-memory global.  Returns 0 on success, -1 if unmapped. */
int classic_lowmem_read32(uint32_t offset, uint32_t *out);

/* Write a 32-bit low-memory global.  Returns 0 on success, -1 if unmapped. */
int classic_lowmem_write32(uint32_t offset, uint32_t v);

/* Sync Ticks and Time from the host clock.  Call before each 68k run slice. */
void classic_lowmem_clock_sync(void);

/* Set the MemErr low-memory global (0x00A0). */
void classic_LMSetMemErr(int16_t err);

/* Get the MemErr low-memory global (0x00A0). */
int16_t classic_LMGetMemErr(void);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_LOWMEM_H */
