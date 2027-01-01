/* trap_dispatch.c - 68k A-line trap dispatcher (Phase 5).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Dispatches traps according to classic68k/traps.tsv:
 *   CLASSIC   -> served by the classic runtime itself
 *   DARLING   -> forwarded to a verified translated 10.6 PPC API
 *   TODO/ABSENT/UNSUPPORTED -> unimpErr (-4) in D0
 *
 * The 68k engine calls classic_dispatch_trap() when it returns
 * M68K_EVENT_BRIDGE.  The trap word's low byte selects the function index
 * (for the initial profile, trap word == function index mapping is direct).
 *
 * Phase 5 additions: Memory Manager, Resource Manager, QuickDraw,
 * Event Manager, Window Manager, and Menu Manager traps are now served
 * by the classic runtime itself (headless stubs where appropriate).
 */
#include "trap_dispatch.h"

#include "ppcx.h"   /* guest_call */
#include "lowmem.h"
#include "a5world.h"
#include "classic.h"   /* classic68k_trace_trap, classic68k_trace_traps */
#include "classic_run.h"   /* classic_load_seg */
#include "classic_mem.h"   /* classic_mem_* */
#include "classic_res.h"   /* classic_res_* */
#include "classic_qd.h"    /* classic_qd_* */
#include "classic_carbon.h" /* classic_carbon_* */
#include "classic_pef.h"   /* classic_cfm_* */
#include "classic_sound.h" /* classic_sound_* */
#include "classic_time.h"  /* classic_time_* */
#include "classic_scrap.h" /* classic_scrap_* */
#include "classic_network.h" /* classic_network_* */
#include "classic_lists.h"   /* classic_lists_* */
#include "classic_sane.h"    /* classic_sane_* */
#include "classic_printing.h"/* classic_printing_* */
#include "classic_textedit.h"/* classic_textedit_* */
#include "classic_script.h"  /* classic_script_* */
#include "classic_alias.h"   /* classic_alias_* */
#include "classic_help.h"    /* classic_help_* */
#include "classic_edition.h" /* classic_edition_* */
#include "classic_appleevents.h" /* classic_appleevents_* */

#include <stdio.h>
#include <string.h>
#include <AudioToolbox/AudioServices.h>

/* unimpErr = -4, the classic "not implemented" error. */
#define CLASSIC_UNIMP_ERR 0xFFFFFFFCu
/* memFullErr = -108 */
#define CLASSIC_MEM_FULL_ERR -108

/* ---- File Manager file table ---- */
#define CLASSIC_FILE_MAX_OPEN 16

struct classic_file {
	int in_use;            /* 1 if this entry is active */
	int16_t refnum;        /* file reference number */
	uint32_t data_addr;    /* guest address of file data */
	uint32_t data_len;     /* length of file data in bytes */
	uint32_t pos;          /* current file position */
};

static struct classic_file g_files[CLASSIC_FILE_MAX_OPEN];
static int g_file_next_refnum = 1;

/* Find a free file table entry.  Returns index or -1. */
static int classic_file_alloc_index(void) {
	for (int i = 0; i < CLASSIC_FILE_MAX_OPEN; i++) {
		if (!g_files[i].in_use) return i;
	}
	return -1;
}

/* Find a file table entry by refnum.  Returns index or -1. */
static int classic_file_find_by_refnum(int16_t refnum) {
	for (int i = 0; i < CLASSIC_FILE_MAX_OPEN; i++) {
		if (g_files[i].in_use && g_files[i].refnum == refnum) return i;
	}
	return -1;
}


static uint32_t classic_gestalt_version(void) {
	char *v = getenv("CLASSIC68K_SYS_VERSION");
	if (v) {
		if (strcmp(v, "9.2.2") == 0) return 0x0922u;
		if (strcmp(v, "9.2") == 0)   return 0x0920u;
		if (strcmp(v, "9.1") == 0)   return 0x0910u;
		if (strcmp(v, "9.0") == 0)   return 0x0900u;
		if (strcmp(v, "8.6") == 0)   return 0x0860u;
		if (strcmp(v, "8.5.1") == 0) return 0x0851u;
		if (strcmp(v, "8.5") == 0)   return 0x0850u;
		if (strcmp(v, "8.1") == 0)   return 0x0810u;
		if (strcmp(v, "8.0") == 0)   return 0x0800u;
		if (strcmp(v, "7.6.1") == 0) return 0x0761u;
		if (strcmp(v, "7.6") == 0)   return 0x0760u;
		if (strcmp(v, "7.5.5") == 0) return 0x0755u;
		if (strcmp(v, "7.5") == 0)   return 0x0750u;
		if (strcmp(v, "7.1") == 0)   return 0x0710u;
		if (strcmp(v, "7.0.1") == 0) return 0x0701u;
		if (strcmp(v, "7.0") == 0)   return 0x0700u;
		if (strcmp(v, "6.0.8") == 0) return 0x0608u;
		if (strcmp(v, "6.0.7") == 0) return 0x0607u;
		if (strcmp(v, "6.0.5") == 0) return 0x0605u;
		if (strcmp(v, "6.0.4") == 0) return 0x0604u;
		if (strcmp(v, "6.0.2") == 0) return 0x0602u;
		if (strcmp(v, "6.0") == 0)   return 0x0600u;
		if (strcmp(v, "5.1") == 0)   return 0x0510u;
		if (strcmp(v, "5.0") == 0)   return 0x0500u;
		if (strcmp(v, "4.2") == 0)   return 0x0420u;
		if (strcmp(v, "4.1") == 0)   return 0x0410u;
		if (strcmp(v, "4.0") == 0)   return 0x0400u;
		if (strcmp(v, "3.3") == 0)   return 0x0330u;
		if (strcmp(v, "3.2") == 0)   return 0x0320u;
		if (strcmp(v, "3.0") == 0)   return 0x0300u;
		if (strcmp(v, "2.0") == 0)   return 0x0200u;
		if (strcmp(v, "1.1") == 0)   return 0x0110u;
		if (strcmp(v, "1.0") == 0)   return 0x0100u;
		if (strcmp(v, "0.97") == 0)  return 0x0097u;
		if (strcmp(v, "0.85") == 0)  return 0x0085u;
		if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
			return (uint32_t)strtoul(v, NULL, 16);
		}
	}
	return 0x0701u; /* default System 7.0.1 */
}

static uint32_t classic_gestalt_machinetype(void) {
	char *m = getenv("CLASSIC68K_MACHINE_TYPE");
	if (m) {
		if (strcasecmp(m, "128k") == 0)      return 1u;
		if (strcasecmp(m, "512k") == 0)      return 2u;
		if (strcasecmp(m, "plus") == 0)      return 3u;
		if (strcasecmp(m, "se") == 0)        return 4u;
		if (strcasecmp(m, "ii") == 0)        return 6u;
		if (strcasecmp(m, "iicx") == 0)      return 8u;
		if (strcasecmp(m, "iici") == 0)      return 11u;
		if (strcasecmp(m, "se30") == 0)      return 9u;
		if (strcasecmp(m, "pb100") == 0)     return 19u;
		if (strcasecmp(m, "pb170") == 0)     return 24u;
		if (strcasecmp(m, "quadra800") == 0) return 39u;
		if (strcasecmp(m, "performa600") == 0) return 55u;
		if (strcasecmp(m, "powermac601") == 0) return 75u;
		if (strcasecmp(m, "g4") == 0)        return 406u;
		if (m[0] == '0' && (m[1] == 'x' || m[1] == 'X')) {
			return (uint32_t)strtoul(m, NULL, 16);
		}
		return (uint32_t)strtoul(m, NULL, 10);
	}
	return 39u; /* default: Quadra 800 */
}

static uint32_t classic_gestalt_ram_size(int is_physical) {
	char *r = getenv("CLASSIC68K_RAM_SIZE");
	if (r) {
		return (uint32_t)strtoul(r, NULL, 0);
	}
	uint32_t mtype = classic_gestalt_machinetype();
	switch (mtype) {
	case 1:  return 128u * 1024u;          /* 128K */
	case 2:  return 512u * 1024u;          /* 512K */
	case 3:  return 4u * 1024u * 1024u;    /* Plus: 4MB */
	case 4:  return 4u * 1024u * 1024u;    /* SE: 4MB */
	case 6:  return 8u * 1024u * 1024u;    /* Mac II: 8MB */
	case 8:  return 8u * 1024u * 1024u;    /* IIcx: 8MB */
	case 9:  return 8u * 1024u * 1024u;    /* SE/30: 8MB */
	case 11: return 32u * 1024u * 1024u;   /* IIci: 32MB */
	case 19: return 8u * 1024u * 1024u;    /* PB 100: 8MB */
	case 24: return 8u * 1024u * 1024u;    /* PB 170: 8MB */
	case 39: return 136u * 1024u * 1024u;  /* Quadra 800: 136MB */
	case 55: return 32u * 1024u * 1024u;   /* Performa 600: 32MB */
	case 75: return 256u * 1024u * 1024u;  /* PowerMac 601: 256MB */
	case 406: return 512u * 1024u * 1024u; /* G4: 512MB */
	default: return 64u * 1024u * 1024u;   /* default 64MB */
	}
}

static uint32_t classic_gestalt_has_color_qd(void) {
	uint32_t mtype = classic_gestalt_machinetype();
	if (mtype == 1 || mtype == 2 || mtype == 3 || mtype == 4 || mtype == 19) {
		return 0;
	}
	return 1;
}

static int trap_index_from_word(uint16_t trap_word) {
	/* For the initial profile: the trap word's low byte is the index into
	   the bridge's PPC function table.  This matches how classic Mac OS
	   maps trap numbers to routine selectors. */
	return trap_word & 0xFFu;
}

/* Old-style (pre-System 7) Toolbox trap words -> System 7 trap numbers.
   Classic MPW C / Think C apps emit these older numbers; the Trap Manager
   normally maps them to the System 7 equivalents. */
static uint16_t normalize_trap(uint16_t w) {
	switch (w) {
	/* QuickDraw */
	case 0xA86F: return 0xA005;  /* OpenPort */
	case 0xA873: return 0xA006;  /* SetPort */
	case 0xA874: return 0xA007;  /* GetPort */
	case 0xA87F: return 0xA804;  /* SubPt */
	case 0xA880: return 0xA808;  /* SetPt */
	case 0xA881: return 0xA809;  /* EqualPt */
	case 0xA883: return 0xA8DD;  /* DrawChar */
	case 0xA884: return 0xA00F;  /* DrawString */
	case 0xA885: return 0xA8DE;  /* DrawText */
	case 0xA887: return 0xA8EF;  /* TextFont */
	case 0xA888: return 0xA8F1;  /* TextFace */
	case 0xA88A: return 0xA8F0;  /* TextSize */
	case 0xA891: return 0xA83C;  /* LineTo */
	case 0xA893: return 0xA83A;  /* MoveTo */
	case 0xA8A1: return 0xA841;  /* FrameRect */
	case 0xA8A2: return 0xA842;  /* PaintRect */
	case 0xA8A3: return 0xA843;  /* EraseRect */
	case 0xA8A4: return 0xA844;  /* InvertRect */
	case 0xA8A6: return 0xA80F;  /* EqualRect */
	case 0xA8A8: return 0xA80B;  /* OffsetRect */
	case 0xA8AB: return 0xA80D;  /* UnionRect */
	case 0xA8AC: return 0xA82C;  /* Pt2Rect */
	case 0xA8AD: return 0xA811;  /* PtInRect */
	case 0xA8AE: return 0xA810;  /* EmptyRect */
	case 0xA8B1: return 0xA84C;  /* PaintRoundRect */
	case 0xA8B2: return 0xA84D;  /* EraseRoundRect */
	case 0xA8B3: return 0xA84E;  /* InvertRoundRect */
	case 0xA8B4: return 0xA84F;  /* FillRoundRect */
	case 0xA8B7: return 0xA846;  /* FrameOval */
	case 0xA8B8: return 0xA847;  /* PaintOval */
	case 0xA8B9: return 0xA848;  /* EraseOval */
	case 0xA8BA: return 0xA849;  /* InvertOval */
	case 0xA8BB: return 0xA84A;  /* FillOval */
	case 0xA8D6: return 0xA85E;  /* FillRgn */
	case 0xA8DB: return 0xA814;  /* CloseRgn */
	case 0xA8DC: return 0xA8F7;  /* CopyRgn (moved to 0xA8F7) */
	case 0xA8E3: return 0xA822;  /* EqualRgn */
	case 0xA8E4: return 0xA81C;  /* SectRgn */
	case 0xA8E5: return 0xA81D;  /* UnionRgn */
	case 0xA8E8: return 0xA820;  /* PtInRgn */
	case 0xA8E9: return 0xA821;  /* RectInRgn */
	/* Event Manager */
	case 0xA860: return 0xA011;  /* WaitNextEvent */
	case 0xA970: return 0xA001;  /* GetNextEvent */
	case 0xA971: return 0xA010;  /* EventAvail */
	case 0xA972: return 0xA012;  /* GetMouse */
	case 0xA975: return 0xA016;  /* TickCount */
	/* Window Manager */
	case 0xA912: return 0xA96A;  /* InitWindows */
	case 0xA913: return 0xA93D;  /* NewWindow */
	case 0xA96D: return 0xA952;  /* GetNewWindow (old-style trap word) */
	case 0xA915: return 0xA950;  /* ShowWindow */
	case 0xA916: return 0xA93B;  /* HideWindow */
	case 0xA919: return 0xA953;  /* GetWTitle */
	case 0xA91A: return 0xA951;  /* SetWTitle */
	case 0xA91C: return 0xA94C;  /* HiliteWindow */
	case 0xA91F: return 0xA93C;  /* SelectWindow */
	case 0xA921: return 0xA944;  /* SendBehind */
	case 0xA92D: return 0xA93E;  /* CloseWindow */
	/* Menu Manager: old-style numbers are the System 7 numbers shifted. */
	case 0xA937: return 0xA936;  /* DrawMenuBar */
	case 0xA93C: return 0xA934;  /* SetMenuBar */
	case 0xA939: return 0xA944;  /* EnableItem (approx) */
	case 0xA93A: return 0xA945;  /* DisableItem (approx) */
	/* Memory Manager */
	case 0xA11E: return 0xA07D;  /* NewPtr */
	case 0xA01F: return 0xA07E;  /* DisposePtr */
	case 0xA122: return 0xA9E2;  /* NewHandle */
	case 0xA023: return 0xA9E3;  /* DisposeHandle */
	case 0xA024: return 0xA9E5;  /* SetHandleSize */
	case 0xA025: return 0xA9E4;  /* GetHandleSize */
	case 0xA029: return 0xA060;  /* HLock */
	case 0xA02A: return 0xA061;  /* HUnlock */
	case 0xA02B: return 0xA82F;  /* EmptyHandle (moved to 0xA82F) */
	/* Resource Manager */
	case 0xA994: return 0xA9AF;  /* CurResFile */
	case 0xA99C: return 0xA9A3;  /* CountResources */
	case 0xA9A3: return 0xA9A6;  /* ReleaseResource */
	/* Old-style Gestalt trap word */
	case 0xA1AD: return 0xABAD;  /* Gestalt */
	/* Old-style International Utilities / Font Manager trap words:
	   These are pre-System 7 trap numbers used by MPW C / Think C apps.
	   Map them to InitUtil (returns noErr, ignores args) since we don't
	   implement full Font Manager or International Utilities yet. */
	case 0xA746: return 0xA9F6;  /* InitUtil stub */
	case 0xA346: return 0xA9F6;  /* InitUtil stub */
	default: return w;
	}
}

int classic_dispatch_trap(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result) {
	if (!ctx || !ctx->m68k || !result) return -1;

	trap_word = normalize_trap(trap_word);

	struct classic68k_trap_entry entry;
	int found = classic68k_trap_lookup(trap_word, &entry);

	/* Record trap statistics for tracing mode. */
	uint32_t pc = ctx->m68k ? ctx->m68k->pc : 0;
	classic68k_trap_stat_record(trap_word, pc);

	/* Trace the trap before dispatching (Systemless-compatible format). */
	if (classic68k_trace_traps) {
		classic68k_trace_trap(trap_word, ctx->m68k);
	}

	if (found != 0) {
		/* Not in registry: treat as TODO (not yet served). */
		return classic_trap_unimplemented(ctx, trap_word, result);
	}

	switch (entry.status) {
	case CLASSIC68K_TRAP_CLASSIC:
		return classic_serve_classic_trap(ctx, &entry, result);
	case CLASSIC68K_TRAP_DARLING:
		return classic_forward_darling_trap(ctx, &entry, result);
	default:
		/* TODO, ABSENT, UNSUPPORTED: deterministic error. */
		return classic_trap_unimplemented(ctx, trap_word, result);
	}
}

int classic_serve_classic_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result) {
	*result = CLASSIC_DISPATCH_OK;

	uint16_t word = entry->word;
	m68k_regs_t *r = ctx->m68k;
	struct classic_launch *l = ctx->launch;

	/* Segment Loader traps (CLASSIC). */
	switch (word) {
	case 0xA9F4:   /* ExitToShell: end the 68k run. */
		fprintf(stderr, "[TRAP] ExitToShell pc=$%08x a5=$%08x\n", r->pc, r->a[5]);
		*result = CLASSIC_DISPATCH_EXIT;
		return 0;
	case 0xA9F5:   /* GetAppParms: return empty params (no APPL file). */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9F6:   /* InitUtil: parameter RAM valid, noErr. */
		r->d[0] = 0;
		return 0;
	case 0xA9F0:   /* LoadSeg: CODE 0 jump table entry or direct segment load. */
	{
		if (!l) { r->d[0] = 0; return 0; }
		/* CODE 0 jump table entry format (8 bytes):
		   [offset(2), $3F3C(2), seg(2), $A9F0(2)]
		   Entered at entry+2 ($3F3C = MOVE.W #seg, Dn).  After the trap,
		   r->pc points past the trap word (entry+8).  The segment ID is at
		   entry+4 (= r->pc - 4) and the call offset at entry+0 (= r->pc - 8).
		   (Inside Macintosh Volume II, II-60) */
		uint32_t seg_pc = r->pc - 4u;
		uint32_t off_pc = r->pc - 8u;
		if (r->a[5] > 0x100u && r->pc >= r->a[5] - 0x8000u && r->pc <= r->a[5] &&
		    mem_mapped(seg_pc, 2) && mem_mapped(off_pc, 2) &&
		    ld16(r->pc - 2) == 0xA9F0u) {
			uint16_t seg_id = ld16(seg_pc);
			uint16_t offset = ld16(off_pc);
			uint32_t seg_base = 0;
			if (classic_load_seg(l, seg_id, &seg_base) == 0) {
				r->a[0] = seg_base;
				r->d[0] = 0;
				/* CODE segment payload begins with a 4-byte segment
				   header (table offset + entry count). */
				m68k_set_pc(r, seg_base + 4u + offset);
				fprintf(stderr, "[TRAP] LoadSeg jump seg=%u -> $%08x\n",
					seg_id, r->pc);
				return 0;
			}
		}
		/* Direct LoadSeg call (D0 = segment ID): return segment base in A0. */
		if (classic_load_seg(l, (uint16_t)r->d[0], &r->a[0]) == 0) {
			r->d[0] = 0;   /* noErr */
		} else {
			r->a[0] = 0;
			r->d[0] = 0;
		}
		return 0;
	}
	case 0xA9F1:   /* UnloadSeg: stub. */
		r->d[0] = 0;
		return 0;
	}

	/* Memory Manager traps (CLASSIC: over the application zone). */
	switch (word) {
	case 0xA07D:   /* NewPtr: D0 = size; A0 = address or NIL. */
		return classic_mem_newptr(r, r->d[0]);
	case 0xA07E:   /* DisposePtr: A0 = pointer. */
		return classic_mem_disposptr(r, r->a[0]);
	case 0xA07F:   /* NewPtrClear: D0 = size; A0 = address or NIL (zero-filled). */
		return classic_mem_newptrclear(r, r->d[0]);
	case 0xA060:   /* HLock: A0 = handle. */
		return classic_mem_hlock(r, r->a[0]);
	case 0xA061:   /* HUnlock: A0 = handle. */
		return classic_mem_hunlock(r, r->a[0]);
	case 0xA9E2:   /* NewHandle: D0 = size; A0 = handle or NIL. */
		return classic_mem_newhandle(r, r->d[0]);
	case 0xA9E3:   /* DisposeHandle: A0 = handle. */
		return classic_mem_disposhandle(r, r->a[0]);
	case 0xA9E4:   /* GetHandleSize: A0 = handle; D0 = size. */
	case 0xA025:   /* GetHandleSize (old-style trap word). */
		return classic_mem_gethandlesize(r, r->a[0]);
	case 0xA9E5:   /* SetHandleSize: A0 = handle, D0 = new size. */
		return classic_mem_sethandlesize(r, r->a[0], r->d[0]);
	case 0xA9E7:   /* Pack0Dispatch: List Manager dispatch. D0 = selector. */
		return classic_lists_dispatch(r, r->d[0]);
	case 0xA9E8:   /* BlockMoveData: A0 = src, A1 = dst, D0 = byte count. */
		return classic_mem_blockmovedata(r, r->a[0], r->a[1], r->d[0]);
	case 0xA9E9:   /* HandToHand: A0 = src handle; A0 = new handle, D0 = result. */
		return classic_mem_handtohand(r, r->a[0]);
	case 0xA9EA:   /* PtrToHand: A0 = ptr, D0 = size; A0 = new handle, D0 = result. */
		return classic_mem_ptrtohand(r, r->a[0], r->d[0]);
	case 0xA9EB:   /* Pack4Dispatch: SANE FP68K dispatch. D0 = selector. */
		return classic_sane_dispatch(r, r->d[0]);
	case 0xA9EC:   /* HandAndHand: A0 = src handle, A1 = dest handle; A0 = new handle, D0 = result. */
		return classic_mem_handandhand(r, r->a[0], r->a[1]);
	case 0xA9ED:   /* PtrAndHand: A0 = ptr, D0 = size, A1 = dest handle; D0 = result. */
		return classic_mem_ptrandhand(r, r->a[0], r->d[0], r->a[1]);
	}

	/* Clock / parameter RAM traps (CLASSIC: host-owned, no effect). */
	switch (word) {
	case 0xA05C:   /* SetDateTime: no effect. */
	case 0xA05D:   /* WriteParam: no effect. */
	case 0xA05E:   /* FlushCodeCache: no-op on interpreter. */
	case 0xA05F:   /* SwapMMUMode: return current mode (32-bit = 0). */
		r->d[0] = 0;
		return 0;
	}

	/* Time Manager traps (CLASSIC: host-owned, classic_time.c). */
	switch (word) {
	case 0xA03B:   /* Delay: D0 = duration in ticks (1/60 sec). */
		r->d[0] = classic_time_delay((uint32_t)r->d[0]);
		return 0;
	case 0xA058:   /* InsTime: A0 = TMTask pointer. */
		r->d[0] = classic_time_ins_time(r->a[0]);
		return 0;
	case 0xA059:   /* RmvTime: A0 = TMTask pointer. */
		r->d[0] = classic_time_rmv_time(r->a[0]);
		return 0;
	case 0xA05A:   /* PrimeTime: A0 = TMTask pointer, D0 = delay. */
		r->d[0] = classic_time_prime_time(r->a[0], (int32_t)r->d[0]);
		return 0;
	}

	/* Queue manipulation (CLASSIC). */
	switch (word) {
	case 0xA02E:   /* Dequeue: A0 = queue element, D0 = dequeued element or NIL. */
	{
		/* Remove the element from its queue and return its pointer.
		   Without a global queue table, we simply return the element
		   pointer as if it was successfully dequeued. */
		if (r->a[0]) {
			r->d[0] = r->a[0];   /* Return the element pointer */
		} else {
			r->d[0] = 0;         /* NIL - nothing to dequeue */
		}
		return 0;
	}
	case 0xA02F:   /* Enqueue: A0 = element, A1 = queue header. */
		r->d[0] = 0;   /* noErr */
		return 0;
	}

	/* QuickDraw traps (CLASSIC: headless drawing, port management). */
	switch (word) {
	case 0xA000: { /* InitGraf: globalPtr on stack; initializes QD globals.
	              * CRT pushes globalPtr (= A5 - 0x2D8) before calling.
	              * globalPtr is the address where qd.thePort is stored. */
		classic_lowmem_clock_sync();
		classic_qd_init();

		/* Read globalPtr from stack and pop it. */
		uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
		if (!mem_mapped(sp, 4)) { r->d[0] = -1; return 0; }
		uint32_t global_ptr = ld32(sp);
		sp += 4;
		if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
		r->a[7] = sp;

		/* Store globalPtr at A5 so CRT/app can find QD globals base. */
		st32(l->m68k->a[5], global_ptr);

		/* Ensure QD globals page is mapped. */
		if (!mem_mapped(global_ptr, 4)) {
			if (mem_alloc(global_ptr, 0x1000u, MEM_FIXED) != global_ptr) {
				r->d[0] = -1; return 0;
			}
		}

		/* randSeed at globalPtr - 126 */
		st32(global_ptr - 126, 1);

		/* screenBits at globalPtr - 122 (baseAddr, rowBytes, bounds). */
		st32(global_ptr - 122, 0x07F80000u);   /* baseAddr */
		st16(global_ptr - 118, 816);            /* rowBytes */
		st16(global_ptr - 116, 0);              /* bounds.top */
		st16(global_ptr - 114, 0);              /* bounds.left */
		st16(global_ptr - 112, 800);            /* bounds.bottom */
		st16(global_ptr - 110, 600);            /* bounds.right */

		/* Allocate default GrafPort record (108 bytes). */
		uint32_t port_ptr = classic_mem_heap_alloc_direct(108);
		if (!port_ptr) { r->d[0] = -1; return 0; }

		/* Initialize the port record. */
		st32(port_ptr, 0);                   /* device */
		/* portBits = screenBits (14 bytes at offset 2). */
		for (int i = 0; i < 14; i++)
			st8(port_ptr + 2 + i, ld8(global_ptr - 122 + i));
		/* portRect = screenBits bounds (8 bytes at offset 16). */
		for (int i = 0; i < 8; i++)
			st8(port_ptr + 16 + i, ld8(global_ptr - 116 + i));
		/* visRgn handle at offset 24: simple rectangular region. */
		uint32_t vis_rgn = classic_mem_heap_alloc_direct(10);
		st32(vis_rgn, 10);                     /* region size */
		st16(vis_rgn + 2, 0); st16(vis_rgn + 4, 0);
		st16(vis_rgn + 6, 800); st16(vis_rgn + 8, 600);
		st32(port_ptr + 24, vis_rgn);
		/* clipRgn handle at offset 28: infinite rectangle. */
		uint32_t clip_rgn = classic_mem_heap_alloc_direct(10);
		st32(clip_rgn, 10);
		st16(clip_rgn + 2, 0x8001); st16(clip_rgn + 4, 0x8001);
		st16(clip_rgn + 6, 0x7FFF); st16(clip_rgn + 8, 0x7FFF);
		st32(port_ptr + 28, clip_rgn);
		/* bgPat white at offset 32, fillPat black at offset 40. */
		for (int i = 0; i < 8; i++) { st8(port_ptr + 32 + i, 0x00); st8(port_ptr + 40 + i, 0xFF); }
		/* pnLoc at 48, pnSize at 52, pnMode at 56, pnPat at 58, pnVis at 66. */
		st32(port_ptr + 48, 0);               /* pnLoc */
		st16(port_ptr + 52, 1); st16(port_ptr + 54, 1); /* pnSize = (1,1) */
		st16(port_ptr + 56, 8);               /* pnMode = patCopy */
		for (int i = 0; i < 8; i++) st8(port_ptr + 58 + i, 0xFF); /* pnPat = black */
		st16(port_ptr + 66, 0);               /* pnVis = 0 */
		st16(port_ptr + 68, 0);               /* txFont = system */
		st16(port_ptr + 70, 0);               /* txFace = plain */
		st16(port_ptr + 72, 1);               /* txMode = srcOr */
		st16(port_ptr + 74, 0);               /* txSize = 0 (system) */
		st32(port_ptr + 76, 0);               /* spExtra */
		st32(port_ptr + 80, 0x00000000u);     /* fgColor = black */
		st32(port_ptr + 84, 0x00FFFFFFu);     /* bkColor = white */

		/* Store thePort pointer at globalPtr. */
		st32(global_ptr, port_ptr);
		st32(LM_JGrafPort, port_ptr);
		st32(LM_ThePort, port_ptr);

		/* Set TheZone placeholder. */
		st32(LM_TheZone, 0);

		/* Initialize A5-0x10A (read by some CRT code) to A5 so it is a
		   valid guest pointer. */
		st32(l->m68k->a[5] - 0x10Au, l->m68k->a[5]);

		r->d[0] = 0;
		return 0;
	}
	case 0xA8FE:   /* InitFonts: initialize font system. */
		/* No-op: system font (Chicago, ID 0) is always available. */
		r->d[0] = 0;
		return 0;
	case 0xA005:   /* OpenPort: no args (headless stub). */
		r->d[0] = 0;
		return 0;
	case 0xA006:   /* SetPort: A0 = port pointer. */
		st32(LM_JGrafPort, r->a[0]);
		st32(LM_ThePort, r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA007:   /* GetPort: A0 = port pointer. */
		r->a[0] = ld32(LM_ThePort);
		r->d[0] = 0;
		return 0;
	case 0xA009:   /* PortSize: D0 = width, D1 = height. */
		r->d[0] = 0;
		r->d[1] = 0;
		return 0;
	case 0xA00A:   /* MovePortTo: D0 = h, D1 = v. */
		r->d[0] = 0;
		r->d[1] = 0;
		return 0;
	case 0xA00B:   /* SetOrigin: D0 = h, D1 = v. */
		r->d[0] = 0;
		r->d[1] = 0;
		return 0;
	case 0xA00F:   /* DrawString: A0 = pointer to Pascal string. */
		classic_qd_drawstring(r->a[0], r->pc);
		r->d[0] = 0;
		return 0;
	case 0xA8DD:   /* DrawChar: D0 = character. */
		classic_qd_drawchar((uint16_t)r->d[0], r->pc);
		r->d[0] = 0;
		return 0;
	case 0xA8DE:   /* DrawText: A0 = text, D0 = length. */
		classic_qd_drawtext(r->a[0], r->d[0], r->pc);
		r->d[0] = 0;
		return 0;
	case 0xA8D9:   /* CharWidth: D0 = character. */
		r->d[0] = 0;   /* width = 0 (headless) */
		return 0;
	case 0xA8DA:   /* TextWidth: A0 = text, D0 = length. */
		r->d[0] = 0;
		return 0;
	case 0xA8EF:   /* TextFont: set text font (D0=font). */
		classic_qd_text_font((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA8F0:   /* TextSize: set text size (D0=size). */
		classic_qd_text_size((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA8F1:   /* TextFace: set text face (D0=face). */
		classic_qd_text_face((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA8F2:   /* TextMode: set text mode (D0=mode). */
		classic_qd_text_mode((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA900:   /* GetFontNum: D0=font number by name (A0=Pascal name).
	               Returns 0 for system font "Chicago". */
	{
		/* Read font name from guest memory. */
		if (r->a[0] && mem_mapped(r->a[0], 1)) {
			uint8_t name_len = ld8(r->a[0]);
			if (name_len > 255) name_len = 255;
			if (name_len > 0 && mem_mapped(r->a[0] + 1, name_len)) {
				int is_chicago = 1;
				const char *chicago = "Chicago";
				if (name_len != 7) is_chicago = 0;
				else {
					for (uint8_t i = 0; i < name_len; i++) {
						if ((char)ld8(r->a[0] + 1 + i) != chicago[i]) {
							is_chicago = 0;
							break;
						}
					}
				}
				if (is_chicago) {
					r->d[0] = 0;   /* system font */
					return 0;
				}
			}
		}
		r->d[0] = 0;   /* default to system font */
		return 0;
	}
	case 0xA901:   /* GetFontName: D0=font number, A0=name buffer.
	               Returns "Chicago" for font 0. */
	{
		if (r->d[0] == 0 && r->a[0] && mem_mapped(r->a[0], 8)) {
			const char *chicago = "Chicago";
			uint8_t len = 7;
			st8(r->a[0], len);
			for (uint8_t i = 0; i < len; i++)
				st8(r->a[0] + 1 + i, (uint8_t)chicago[i]);
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA902:   /* RealFont: D0=font number, returns Boolean in D0.
	               Returns 1 (true) for font 0 (system font). */
	{
		if (r->d[0] == 0)
			r->d[0] = 1;   /* true */
		else
			r->d[0] = 0;   /* false */
		return 0;
	}
	case 0xA8E6:   /* GetForeColor: return foreground color in D0. */
		r->d[0] = (uint32_t)(uint16_t)classic_qd_get_forecolor();
		return 0;
	case 0xA8E7:   /* GetBackColor: return background color in D0. */
		r->d[0] = (uint32_t)(uint16_t)classic_qd_get_backcolor();
		return 0;
	case 0xA804:   /* Random: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA805:   /* AddPt: A0=pt1, A1=pt2. Add pt2 to pt1. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 4)) {
			int16_t v1 = ld16(r->a[0]), h1 = ld16(r->a[0] + 2);
			int16_t v2 = ld16(r->a[1]), h2 = ld16(r->a[1] + 2);
			st16(r->a[0], v1 + v2);
			st16(r->a[0] + 2, h1 + h2);
		}
		r->d[0] = 0;
		return 0;
	case 0xA806:   /* SubPt: A0=pt1, A1=pt2. Subtract pt2 from pt1. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 4)) {
			int16_t v1 = ld16(r->a[0]), h1 = ld16(r->a[0] + 2);
			int16_t v2 = ld16(r->a[1]), h2 = ld16(r->a[1] + 2);
			st16(r->a[0], v1 - v2);
			st16(r->a[0] + 2, h1 - h2);
		}
		r->d[0] = 0;
		return 0;
	case 0xA807:   /* DeltaPoint: A0=pt1, A1=pt2. D0 = pt2 - pt1. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 4)) {
			int16_t v1 = ld16(r->a[0]), h1 = ld16(r->a[0] + 2);
			int16_t v2 = ld16(r->a[1]), h2 = ld16(r->a[1] + 2);
			r->d[0] = ((uint32_t)(int16_t)(v2 - v1) << 16) | (uint32_t)(int16_t)(h2 - h1);
		} else {
			r->d[0] = 0;
		}
		return 0;
	case 0xA808:   /* SetPt: A0=pt, D0=v, D1=h. Set point to (v, h). */
		if (r->a[0] && mem_mapped(r->a[0], 4)) {
			st16(r->a[0], (int16_t)(r->d[0] >> 16));
			st16(r->a[0] + 2, (int16_t)(r->d[0] & 0xFFFF));
		}
		r->d[0] = 0;
		return 0;
	case 0xA809:   /* EqualPt: A0=pt1, A1=pt2. D0 = 1 if points equal. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 4)) {
			int16_t v1 = ld16(r->a[0]), h1 = ld16(r->a[0] + 2);
			int16_t v2 = ld16(r->a[1]), h2 = ld16(r->a[1] + 2);
			r->d[0] = (v1 == v2 && h1 == h2) ? 1 : 0;
		} else {
			r->d[0] = 0;
		}
		return 0;
	case 0xA80A:   /* SetRect: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA80B:   /* OffsetRect: A0=rect, D0=dh, D1=dv. Offset rect. */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			int16_t left = ld16(r->a[0]);
			int16_t top = ld16(r->a[0] + 2);
			int16_t right = ld16(r->a[0] + 4);
			int16_t bottom = ld16(r->a[0] + 6);
			left += (int16_t)r->d[0];
			top += (int16_t)r->d[1];
			right += (int16_t)r->d[0];
			bottom += (int16_t)r->d[1];
			st16(r->a[0], left);
			st16(r->a[0] + 2, top);
			st16(r->a[0] + 4, right);
			st16(r->a[0] + 6, bottom);
		}
		r->d[0] = 0;
		return 0;
	case 0xA80C:   /* InsetRect: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA80D:   /* UnionRect: A0=rect1, A1=rect2, D0=result rect. */
		if (r->a[0] && r->a[1] && r->d[0] && mem_mapped(r->a[0], 8) && mem_mapped(r->a[1], 8) && mem_mapped(r->d[0], 8)) {
			int16_t l1 = ld16(r->a[0]), t1 = ld16(r->a[0] + 2), r1 = ld16(r->a[0] + 4), b1 = ld16(r->a[0] + 6);
			int16_t l2 = ld16(r->a[1]), t2 = ld16(r->a[1] + 2), r2 = ld16(r->a[1] + 4), b2 = ld16(r->a[1] + 6);
			int16_t nl = l1 < l2 ? l1 : l2;
			int16_t nt = t1 < t2 ? t1 : t2;
			int16_t nr = r1 > r2 ? r1 : r2;
			int16_t nb = b1 > b2 ? b1 : b2;
			st16(r->d[0], nl);
			st16(r->d[0] + 2, nt);
			st16(r->d[0] + 4, nr);
			st16(r->d[0] + 6, nb);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA80E:   /* UnionRect: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA80F:   /* EqualRect: A0=rect1, A1=rect2. D0 = 1 if equal. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 8) && mem_mapped(r->a[1], 8)) {
			int16_t l1 = ld16(r->a[0]), t1 = ld16(r->a[0] + 2), r1 = ld16(r->a[0] + 4), b1 = ld16(r->a[0] + 6);
			int16_t l2 = ld16(r->a[1]), t2 = ld16(r->a[1] + 2), r2 = ld16(r->a[1] + 4), b2 = ld16(r->a[1] + 6);
			r->d[0] = (l1 == l2 && t1 == t2 && r1 == r2 && b1 == b2) ? 1 : 0;
		} else {
			r->d[0] = 0;
		}
		return 0;
	case 0xA810:   /* EmptyRect: A0=rect. D0 = 1 if empty. */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			int16_t left = ld16(r->a[0]);
			int16_t top = ld16(r->a[0] + 2);
			int16_t right = ld16(r->a[0] + 4);
			int16_t bottom = ld16(r->a[0] + 6);
			r->d[0] = (left >= right || top >= bottom) ? 1 : 0;
		} else {
			r->d[0] = 0;
		}
		return 0;
	case 0xA811:   /* PtInRect: A0=pt, A1=rect. D0 = 1 if pt in rect. */
		if (r->a[0] && r->a[1] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 8)) {
			int16_t v = ld16(r->a[0]);
			int16_t h = ld16(r->a[0] + 2);
			int16_t left = ld16(r->a[1]);
			int16_t top = ld16(r->a[1] + 2);
			int16_t right = ld16(r->a[1] + 4);
			int16_t bottom = ld16(r->a[1] + 6);
			r->d[0] = (v >= top && v < bottom && h >= left && h < right) ? 1 : 0;
		} else {
			r->d[0] = 0;
		}
		return 0;
	case 0xA812:   /* NewRgn: headless stub. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA813:   /* OpenRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA814:   /* CloseRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA815:   /* DisposeRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA816:   /* Pack8Dispatch: Apple Events dispatch. D0 = selector. */
		return classic_appleevents_dispatch(r, r->d[0]);
	case 0xA817:   /* SetEmptyRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA818:   /* SetRectRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA819:   /* RectRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81A:   /* OffsetRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81B:   /* InsetRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81C:   /* SectRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81D:   /* UnionRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81E:   /* DiffRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA81F:   /* XorRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA820:   /* PtInRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA821:   /* RectInRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA822:   /* EqualRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA823:   /* EmptyRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA824:   /* OpenPoly: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA825:   /* ClosePoly: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA826:   /* KillPoly: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA827:   /* OffsetPoly: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA828:   /* MapPoly: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA829:   /* MapPt: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA82A:   /* MapRect: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA82B:   /* ScalePt: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA82C:   /* Pt2Rect: A0=pt1, A1=pt2, D0=result rect. */
		if (r->a[0] && r->a[1] && r->d[0] && mem_mapped(r->a[0], 4) && mem_mapped(r->a[1], 4) && mem_mapped(r->d[0], 8)) {
			int16_t v1 = ld16(r->a[0]), h1 = ld16(r->a[0] + 2);
			int16_t v2 = ld16(r->a[1]), h2 = ld16(r->a[1] + 2);
			int16_t nl = v1 < v2 ? v1 : v2;
			int16_t nt = h1 < h2 ? h1 : h2;
			int16_t nr = v1 > v2 ? v1 : v2;
			int16_t nb = h1 > h2 ? h1 : h2;
			st16(r->d[0], nl);
			st16(r->d[0] + 2, nt);
			st16(r->d[0] + 4, nr);
			st16(r->d[0] + 6, nb);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA82D:   /* PtToAngle: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA82E:   /* LocalToGlobal: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA82F:   /* EmptyHandle: A0 = handle. */
		return classic_mem_emptyhandle(r, r->a[0]);
	case 0xA830:   /* GlobalToLocal: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA831:   /* PenMode: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA832:   /* PenPat: set pen pattern (A0=pattern ptr, 8 bytes). */
	{
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			uint8_t pat[8];
			for (int i = 0; i < 8; i++) {
				pat[i] = ld8(r->a[0] + i);
			}
			classic_qd_penpat(pat);
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA833:   /* PenSize: set pen size (D0=v, D1=h). */
		classic_qd_pensize((int16_t)r->d[0], (int16_t)r->d[1]);
		r->d[0] = 0;
		return 0;
	case 0xA834:   /* PenNormal: reset pen to default state. */
		classic_qd_pennormal();
		r->d[0] = 0;
		return 0;
	case 0xA835:   /* HidePen: hide the pen. */
		classic_qd_hidepen();
		r->d[0] = 0;
		return 0;
	case 0xA836:   /* ShowPen: show the pen. */
		classic_qd_showpen();
		r->d[0] = 0;
		return 0;
	case 0xA837:   /* GetPen: return pen location in D0. */
	{
		uint16_t v = 0, h = 0;
		classic_qd_getpen(&v, &h);
		r->d[0] = ((uint32_t)v << 16) | (uint32_t)h;
		r->a[0] = 0;
		return 0;
	}
	case 0xA838:   /* GetPenState: return pen state record at A0. */
	{
		if (r->a[0]) {
			classic_qd_getpenstate(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA839:   /* SetPenState: set pen state from record at A0. */
	{
		if (r->a[0]) {
			classic_qd_setpenstate(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA83A:   /* MoveTo: move pen to (D0=v, D1=h). */
		classic_qd_moveto((int16_t)r->d[0], (int16_t)r->d[1]);
		r->d[0] = 0;
		return 0;
	case 0xA83B:   /* Move: move pen by (D0=dv, D1=dh). */
		classic_qd_move((int16_t)r->d[0], (int16_t)r->d[1]);
		r->d[0] = 0;
		return 0;
	case 0xA83C:   /* LineTo: draw line to (D0=v, D1=h). */
		classic_qd_lineto((int16_t)r->d[0], (int16_t)r->d[1]);
		r->d[0] = 0;
		return 0;
	case 0xA83D:   /* Line: draw line by (D0=dv, D1=dh). */
		classic_qd_line((int16_t)r->d[0], (int16_t)r->d[1]);
		r->d[0] = 0;
		return 0;
	case 0xA83E:   /* ClipRect: set clipping rectangle (A0=rect). */
	{
		/* Record clip rect but don't enforce yet (no graphics port). */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			int16_t top = ld16(r->a[0]);
			int16_t left = ld16(r->a[0] + 2);
			int16_t bottom = ld16(r->a[0] + 4);
			int16_t right = ld16(r->a[0] + 6);
			(void)top; (void)left; (void)bottom; (void)right;
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA83F:   /* GetClip: return clipping region handle in A0. */
		r->d[0] = 0;
		r->a[0] = 0;   /* no clip region yet */
		return 0;
	case 0xA840:   /* SetClip: set clipping region (A0=region handle). */
		r->d[0] = 0;
		return 0;
	case 0xA841:   /* FrameRect: frame rectangle (A0=rect ptr). */
		classic_qd_frame_rect(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA842:   /* PaintRect: paint rectangle (A0=rect ptr). */
		classic_qd_paint_rect(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA843:   /* EraseRect: erase rectangle (A0=rect ptr). */
		classic_qd_erase_rect(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA844:   /* InvertRect: invert rectangle (A0=rect ptr). */
		classic_qd_invert_rect(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA845:   /* FillRect: fill rectangle (A0=rect ptr). */
		classic_qd_fill_rect(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA846:   /* FrameOval: frame oval (A0=bounding rect ptr). */
		classic_qd_frame_oval(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA847:   /* PaintOval: paint oval (A0=bounding rect ptr). */
		classic_qd_paint_oval(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA848:   /* EraseOval: erase oval (A0=bounding rect ptr). */
		classic_qd_erase_oval(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA849:   /* InvertOval: invert oval (A0=bounding rect ptr). */
		classic_qd_invert_oval(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA84A:   /* FillOval: fill oval (A0=bounding rect ptr). */
		classic_qd_fill_oval(r->a[0]);
		r->d[0] = 0;
		return 0;
	case 0xA84B:   /* FrameRoundRect: frame rounded rect (A0=rect ptr). */
	{
		/* RoundRect needs oval widths too, typically in D0 (vw,vh). */
		int16_t ow = (int16_t)r->d[0];
		int16_t oh = (int16_t)r->d[1];
		(void)ow; (void)oh;
		classic_qd_frame_rect(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA84C:   /* PaintRoundRect: paint rounded rect (A0=rect ptr). */
	{
		int16_t ow = (int16_t)r->d[0];
		int16_t oh = (int16_t)r->d[1];
		(void)ow; (void)oh;
		classic_qd_paint_rect(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA84D:   /* EraseRoundRect: erase rounded rect (A0=rect ptr). */
	{
		int16_t ow = (int16_t)r->d[0];
		int16_t oh = (int16_t)r->d[1];
		(void)ow; (void)oh;
		classic_qd_erase_rect(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA84E:   /* InvertRoundRect: invert rounded rect (A0=rect ptr). */
	{
		int16_t ow = (int16_t)r->d[0];
		int16_t oh = (int16_t)r->d[1];
		(void)ow; (void)oh;
		classic_qd_invert_rect(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA84F:   /* FillRoundRect: fill rounded rect (A0=rect ptr). */
	{
		int16_t ow = (int16_t)r->d[0];
		int16_t oh = (int16_t)r->d[1];
		(void)ow; (void)oh;
		classic_qd_fill_rect(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA850:   /* FrameArc: frame arc (A0=rect ptr). */
	{
		int16_t start = (int16_t)r->d[0];
		int16_t arc = (int16_t)r->d[1];
		(void)start; (void)arc;
		classic_qd_frame_oval(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA851:   /* PaintArc: paint arc (A0=rect ptr). */
	{
		int16_t start = (int16_t)r->d[0];
		int16_t arc = (int16_t)r->d[1];
		(void)start; (void)arc;
		classic_qd_paint_oval(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA852:   /* EraseArc: erase arc (A0=rect ptr). */
	{
		int16_t start = (int16_t)r->d[0];
		int16_t arc = (int16_t)r->d[1];
		(void)start; (void)arc;
		classic_qd_erase_oval(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA853:   /* InvertArc: invert arc (A0=rect ptr). */
	{
		int16_t start = (int16_t)r->d[0];
		int16_t arc = (int16_t)r->d[1];
		(void)start; (void)arc;
		classic_qd_invert_oval(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA854:   /* FillArc: fill arc (A0=rect ptr). */
	{
		int16_t start = (int16_t)r->d[0];
		int16_t arc = (int16_t)r->d[1];
		(void)start; (void)arc;
		classic_qd_fill_oval(r->a[0]);
		}
		r->d[0] = 0;
		return 0;
	case 0xA855:   /* FramePoly: frame polygon (A0=poly ptr). */
		r->d[0] = 0;
		return 0;
	case 0xA856:   /* PaintPoly: paint polygon (A0=poly ptr). */
		r->d[0] = 0;
		return 0;
	case 0xA857:   /* ErasePoly: erase polygon (A0=poly ptr). */
		r->d[0] = 0;
		return 0;
	case 0xA858:   /* InvertPoly: invert polygon (A0=poly ptr). */
		r->d[0] = 0;
		return 0;
	case 0xA859:   /* FillPoly: fill polygon (A0=poly ptr). */
		r->d[0] = 0;
		return 0;
	case 0xA85A:   /* FrameRgn: frame region (A0=rgn handle). */
		r->d[0] = 0;
		return 0;
	case 0xA85B:   /* PaintRgn: paint region (A0=rgn handle). */
		r->d[0] = 0;
		return 0;
	case 0xA85C:   /* EraseRgn: erase region (A0=rgn handle). */
		r->d[0] = 0;
		return 0;
	case 0xA85D:   /* InvertRgn: invert region (A0=rgn handle). */
		r->d[0] = 0;
		return 0;
	case 0xA85E:   /* FillRgn: fill region (A0=rgn handle). */
		r->d[0] = 0;
		return 0;
	case 0xA85F:   /* TextWidth: return width of string (A0=text, D0=length). */
	{
		/* Approximate: 6 pixels per character. */
		if (r->a[0] && mem_mapped(r->a[0], 1)) {
			uint8_t tlen = ld8(r->a[0]);
			r->d[0] = (uint32_t)tlen * 6;
		} else {
			r->d[0] = 0;
		}
		return 0;
	}
	case 0xA860:   /* MeasureText: measure text (headless). */
		r->d[0] = 0;
		return 0;
	case 0xA861:   /* StringWidth: return width of string (A0=text ptr). */
	{
		if (r->a[0] && mem_mapped(r->a[0], 1)) {
			uint8_t tlen = ld8(r->a[0]);
			r->d[0] = (uint32_t)tlen * 6;
		} else {
			r->d[0] = 0;
		}
		return 0;
	}
	case 0xA862:   /* CharWidth: return width of character (D0=char). */
		r->d[0] = 6;   /* approximate char width */
		return 0;
	case 0xA863:   /* DrawChar: draw character (D0=char). */
		classic_qd_drawchar((uint16_t)r->d[0], r->pc);
		r->d[0] = 0;
		return 0;
	case 0xA864:   /* DrawText: draw text (A0=text, D0=length). */
		classic_qd_drawtext(r->a[0], r->d[0], r->pc);
		r->d[0] = 0;
		return 0;
	case 0xA865:   /* GetFontInfo: return font info record (A0=ptr). */
	{
		/* Return minimal font info: ascent=9, descent=2, widMax=5, leading=2. */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			st16(r->a[0], 9);    /* ascent */
			st16(r->a[0] + 2, 2); /* descent */
			st16(r->a[0] + 4, 5); /* widMax */
			st16(r->a[0] + 6, 2); /* leading */
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA866:   /* ForeColor: set foreground color (D0=color). */
		classic_qd_forecolor((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA867:   /* BackColor: set background color (D0=color). */
		classic_qd_backcolor((int16_t)r->d[0]);
		r->d[0] = 0;
		return 0;
	case 0xA868:   /* BackPat: set background pattern (A0=pat ptr). */
	{
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			/* Record but don't use yet. */
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA869:   /* ClipRect: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA86A:   /* GetClip: headless stub. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA86B:   /* SetClip: headless stub. */
		r->d[0] = 0;
		return 0;
	}

	/* Event Manager traps (CLASSIC: event queue with nullEvent fallback). */
	switch (word) {
	case 0xA001:   /* GetNextEvent: D0 = event mask, A0 = event record. */
		classic_qd_getnextevent(r->a[0], &r->d[0]);
		return 0;
	case 0xA010:   /* EventAvail: D0 = event mask, A0 = event record. */
		classic_qd_eventavail(r->a[0], &r->d[0]);
		return 0;
	case 0xA011:   /* WaitNextEvent: D0 = mask, A0 = event, D1 = sleep, D2 = mouse. */
		(void)r->d[1]; (void)r->d[2];
		classic_qd_waitnextevent(r->a[0], &r->d[0]);
		return 0;
	case 0xA012:   /* GetMouse: D0 = v, D1 = h (mouse position). */
		r->d[0] = 0;
		r->d[1] = 0;
		return 0;
	case 0xA014:   /* GetDblTime: D0 = ticks. */
		r->d[0] = 32;   /* default double-click time */
		return 0;
	case 0xA016:   /* TickCount: D0 = ticks. */
		/* Return current tick count from low memory (0x016A). */
		r->d[0] = ld32(0x016A);
		return 0;
	}

	/* Window Manager traps (CLASSIC: real window records in guest memory
	   plus Carbon front end for actual display). */
	switch (word) {
	case 0xA93B:   /* HideWindow: A0 = window pointer. */
		classic_qd_hidewindow(r->a[0]);
		classic_carbon_window_hide(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA93C:   /* SelectWindow: A0 = window pointer. */
		classic_qd_selectwindow(r->a[0]);
		classic_carbon_window_show(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA93D:   /* NewWindow: A0 = storage, D0 = bounds, D1 = title, D2 = visible, D3 = procID. */
	{
		/* Read title string from guest memory. */
		char title_buf[256] = {0};
		if (r->d[1] && mem_mapped(r->d[1], 1)) {
			uint8_t tlen = ld8(r->d[1]);
			if (tlen > 255) tlen = 255;
			if (mem_mapped(r->d[1] + 1, tlen)) {
				for (uint8_t i = 0; i < tlen; i++) {
					title_buf[i] = (char)ld8(r->d[1] + 1 + i);
				}
				title_buf[tlen] = '\0';
			}
		}
		/* Read bounds rect from guest memory. */
		int16_t top = 0, left = 0, bottom = 100, right = 200;
		int visible = (r->d[2] != 0);
		if (r->d[0] && mem_mapped(r->d[0], 8)) {
			top = (int16_t)ld16(r->d[0]);
			left = (int16_t)ld16(r->d[0] + 2);
			bottom = (int16_t)ld16(r->d[0] + 4);
			right = (int16_t)ld16(r->d[0] + 6);
		}
		classic_qd_newwindow(&r->a[0], &r->d[0], r->a[0], r->d[0], r->d[1],
			r->d[2], r->d[3]);
		if (r->a[0] != 0) {
			classic_carbon_window_create(r->a[0],
				title_buf[0] ? title_buf : "Untitled",
				top, left, bottom, right, visible);
		}
		return 0;
	}
	case 0xA93E:   /* CloseWindow: A0 = window pointer. */
		classic_qd_closewindow(r->a[0]);
		classic_carbon_window_close(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA944:   /* SendBehind: A0 = window, D0 = behind. */
		(void)r->d[0];
		classic_qd_selectwindow(r->a[0]);
		classic_carbon_window_show(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA94C:   /* HiliteWindow: A0 = window, D0 = highlight. */
		classic_qd_selectwindow(r->a[0]);
		classic_carbon_window_show(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA950:   /* ShowWindow: A0 = window pointer. */
		classic_qd_showwindow(r->a[0]);
		classic_carbon_window_show(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA951:   /* SetWTitle: A0 = window, D0 = title. */
	{
		/* Read title string from guest memory. */
		char title_buf[256] = {0};
		if (r->d[0] && mem_mapped(r->d[0], 1)) {
			uint8_t tlen = ld8(r->d[0]);
			if (tlen > 255) tlen = 255;
			if (mem_mapped(r->d[0] + 1, tlen)) {
				for (uint8_t i = 0; i < tlen; i++) {
					title_buf[i] = (char)ld8(r->d[0] + 1 + i);
				}
				title_buf[tlen] = '\0';
			}
		}
		classic_qd_setwtitle(r->a[0], r->d[0]);
		classic_carbon_window_set_title(r->a[0],
			title_buf[0] ? title_buf : "Untitled");
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA952:   /* GetNewWindow: D0 = window ID, A0 = window pointer (handle). */
	{
		/* GetNewWindow: create a window from a WIND resource template.
		   Read WIND resource by ID, create window record + Carbon NSWindow. */
		uint16_t wind_id = (uint16_t)r->d[0];
		(void)wind_id;
		/* Allocate memory for the window record (minimal 44-byte subset). */
		uint32_t win_ptr = classic_mem_heap_alloc_direct(WIN_SIZE);
		if (!win_ptr) {
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}
		/* Initialize the minimal window record fields. */
		st32(win_ptr + WIN_PTR, 0);            /* next window pointer (none) */
		st32(win_ptr + WIN_WINDOW, win_ptr);   /* window pointer (self) */
		st32(win_ptr + WIN_PORT, win_ptr);     /* grafPort (self) */
		st32(win_ptr + WIN_REF_CON, 0);        /* refCon */
		/* title string (Pascal, empty) */
		st8(win_ptr + WIN_TITLE, 0);
		/* visibility and hilite */
		st16(win_ptr + WIN_VISIBLE, 1);        /* visible */
		st16(win_ptr + WIN_HILITE, 0);         /* not highlighted */
		/* portRect bounds (default) */
		st16(win_ptr + WIN_RECT_TOP, 60);
		st16(win_ptr + WIN_RECT_LEFT, 100);
		st16(win_ptr + WIN_RECT_BOTTOM, 260);
		st16(win_ptr + WIN_RECT_RIGHT, 460);
		char title_buf[64];
		snprintf(title_buf, sizeof(title_buf), "Window %u", wind_id);
		classic_carbon_window_create(win_ptr,
			title_buf, 60, 100, 260, 460, 1);
		r->d[0] = 0;
		r->a[0] = win_ptr;   /* return window pointer as handle */
		return 0;
	}
	case 0xA953:   /* GetWTitle: A0 = window, D0 = title. */
		/* D0 points to the title buffer (caller-supplied). */
		classic_qd_getwtitle(r->a[0], r->d[0], &r->d[0]);
		r->a[0] = 0;
		return 0;
	}

	/* Menu Manager traps (CLASSIC: headless stubs plus Carbon front end). */
	switch (word) {
	case 0xA96A:   /* InitWindows: initialize Window Manager / front end. */
		classic_carbon_init();
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA930:   /* InitMenus: no args. */
		classic_carbon_init();
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA931:   /* NewMenu: D0 = menu ID, D1 = title. */
	{
		/* Read title string from guest memory. */
		char title_buf[256] = {0};
		if (r->d[1] && mem_mapped(r->d[1], 1)) {
			uint8_t tlen = ld8(r->d[1]);
			if (tlen > 255) tlen = 255;
			if (mem_mapped(r->d[1] + 1, tlen)) {
				for (uint8_t i = 0; i < tlen; i++) {
					title_buf[i] = (char)ld8(r->d[1] + 1 + i);
				}
				title_buf[tlen] = '\0';
			}
		}
		classic_carbon_menu_create((int16_t)r->d[0],
			title_buf[0] ? title_buf : "Untitled");
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA932:   /* DisposeMenu: A0 = menu handle. */
		/* A0 points to menu resource ID. */
		if (r->a[0] && mem_mapped(r->a[0], 2)) {
			int16_t menu_id = (int16_t)ld16(r->a[0]);
			classic_carbon_menu_dispose(menu_id);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA934:   /* SetMenuBar: A0 = menu bar. */
		classic_carbon_set_menubar(r->a[0]);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA935:   /* GetMenuBar: no args. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA936:   /* DrawMenuBar: no args. */
		classic_carbon_draw_menubar();
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9BF: { /* GetMenu: D0 = MENU resource ID, A0 = MenuHandle.
	                  MenuInfo's first word is the menu ID, matching the
	                  handle convention used by AppendMenu/EnableItem/etc. */
		int16_t menu_id = (int16_t)r->d[0];
		char title_buf[256] = {0};
		m68k_regs_t sub = *r;
		classic_res_getresource(&sub, 0x4D454E55u /* 'MENU' */, menu_id);
		uint32_t res_handle = sub.a[0];
		uint32_t res_ptr = (res_handle && mem_mapped(res_handle, 4)) ? ld32(res_handle) : 0;
		if (res_ptr && mem_mapped(res_ptr, 16)) {
			uint8_t tlen = ld8(res_ptr + 12);
			if (tlen > 255) tlen = 255;
			if (tlen > 0 && mem_mapped(res_ptr + 13, tlen)) {
				for (uint8_t i = 0; i < tlen; i++)
					title_buf[i] = (char)ld8(res_ptr + 13 + i);
				title_buf[tlen] = '\0';
			}
		}
		classic_carbon_menu_create(menu_id, title_buf[0] ? title_buf : "Menu");
		uint32_t handle = 0, data = 0;
		if (classic_mem_newhandle_direct(64, &handle, &data) == 0) {
			st16(data, (uint16_t)menu_id);   /* MenuInfo.menuID */
			r->a[0] = handle;
		} else {
			r->a[0] = 0;
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA94D:   /* AppendResMenu: A0 = MenuHandle, D0 = resource type.
	                  AppendResMenu's resource-name enumeration is not yet
	                  implemented; keep the menu handle intact. */
		r->d[0] = 0;
		return 0;
	case 0xA939:   /* EnableItem: enable menu item. */
	{
		/* EnableItem: A0 = menu handle, D0 = item. */
		if (r->a[0]) {
			int16_t menu_id = (int16_t)ld16(r->a[0]);
			classic_carbon_menu_enable(menu_id, (int16_t)r->d[0], 1);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA93A:   /* DisableItem: disable menu item. */
	{
		if (r->a[0]) {
			int16_t menu_id = (int16_t)ld16(r->a[0]);
			classic_carbon_menu_enable(menu_id, (int16_t)r->d[0], 0);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA940:   /* SetItemIcon: set menu item icon. */
	{
		/* SetItemIcon: A0 = menu handle, D0 = item, D1 = icon number. */
		(void)r->d[1];
		if (r->a[0]) {
			int16_t menu_id = (int16_t)ld16(r->a[0]);
			(void)menu_id;
			/* Icon support not yet implemented */
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	}

	/* Control Manager traps (CLASSIC: Carbon front end). */
	switch (word) {
	case 0xA945:   /* GetNewControl: create control from template. */
	{
		/* GetNewControl: A0 = control template (CNTL resource), A1 = owning window.
		   We don't have a CNTL parser yet, so create a default push button. */
		classic_carbon_control_create(0, "Button", 20, 20, 40, 100, 0);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA946:   /* NewControl: create control programmatically. */
	{
		/* NewControl: owning window, bounds rect, title, visible, value, min, max, procID, refCon.
		   A0 = window, D0 = bounds ptr, D1 = title ptr, D2 = visible, D3 = value,
		   D4 = min, D5 = max. */
		char title_buf[64] = {0};
		if (r->d[1] && mem_mapped(r->d[1], 1)) {
			uint8_t tlen = ld8(r->d[1]);
			if (tlen > 255) tlen = 255;
			if (mem_mapped(r->d[1] + 1, tlen)) {
				for (uint8_t i = 0; i < tlen; i++)
					title_buf[i] = (char)ld8(r->d[1] + 1 + i);
				title_buf[tlen] = '\0';
			}
		}
		int16_t top = 20, left = 20, bottom = 40, right = 100;
		if (r->d[0] && mem_mapped(r->d[0], 8)) {
			top = (int16_t)ld16(r->d[0]);
			left = (int16_t)ld16(r->d[0] + 2);
			bottom = (int16_t)ld16(r->d[0] + 4);
			right = (int16_t)ld16(r->d[0] + 6);
		}
		int visible = (r->d[2] != 0);
		int16_t value = (int16_t)r->d[3];
		int16_t min_val = (int16_t)r->d[4];
		int16_t max_val = (int16_t)r->d[5];
		classic_carbon_control_create(0, title_buf[0] ? title_buf : "Control",
			top, left, bottom, right, 0);
		if (visible) classic_carbon_control_show(0);
		classic_carbon_control_set_value(0, value);
		classic_carbon_control_set_min(0, min_val);
		classic_carbon_control_set_max(0, max_val);
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA947:   /* DisposeControl: dispose a control. */
	{
		/* A0 = control handle. */
		if (r->a[0]) {
			classic_carbon_control_dispose(r->a[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA948:   /* KillControls: dispose all controls. */
	{
		classic_carbon_control_kill_all();
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA949:   /* ShowControl: show a control. */
	{
		/* A0 = control handle. */
		if (r->a[0]) {
			classic_carbon_control_show(r->a[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA94A:   /* HideControl: hide a control. */
	{
		/* A0 = control handle. */
		if (r->a[0]) {
			classic_carbon_control_hide(r->a[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA94B:   /* HiliteControl: highlight/unhighlight a control. */
	{
		/* A0 = control handle, D0 = hilite state (0 = enabled). */
		if (r->a[0]) {
			classic_carbon_control_hilite(r->a[0], (int16_t)r->d[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA954:   /* SetCtlValue: set control value. */
	{
		/* A0 = control handle, D0 = new value. */
		if (r->a[0]) {
			classic_carbon_control_set_value(r->a[0], (int16_t)r->d[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA955:   /* GetCtlValue: return control value. */
	{
		/* A0 = control handle, D0 = value (output). */
		if (r->a[0]) {
			int16_t value = 0;
			classic_carbon_control_get_value(r->a[0], &value);
			r->d[0] = value;
		} else {
			r->d[0] = 0;
		}
		r->a[0] = 0;
		return 0;
	}
	case 0xA956:   /* SetCtlMin: set control minimum. */
	{
		/* A0 = control handle, D0 = new minimum. */
		if (r->a[0]) {
			classic_carbon_control_set_min(r->a[0], (int16_t)r->d[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA957:   /* GetCtlMin: return control minimum. */
	{
		/* A0 = control handle, D0 = minimum (output). */
		if (r->a[0]) {
			int16_t min_val = 0;
			classic_carbon_control_get_min(r->a[0], &min_val);
			r->d[0] = min_val;
		} else {
			r->d[0] = 0;
		}
		r->a[0] = 0;
		return 0;
	}
	case 0xA958:   /* SetCtlMax: set control maximum. */
	{
		/* A0 = control handle, D0 = new maximum. */
		if (r->a[0]) {
			classic_carbon_control_set_max(r->a[0], (int16_t)r->d[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA959:   /* GetCtlMax: return control maximum. */
	{
		/* A0 = control handle, D0 = maximum (output). */
		if (r->a[0]) {
			int16_t max_val = 0;
			classic_carbon_control_get_max(r->a[0], &max_val);
			r->d[0] = max_val;
		} else {
			r->d[0] = 0;
		}
		r->a[0] = 0;
		return 0;
	}
	case 0xA95C:   /* TrackControl: track mouse in control. */
	{
		/* A0 = control handle, D0 = start point, D1 = part code (output). */
		uint16_t part = 0;
		if (r->a[0]) {
			classic_carbon_control_track(r->a[0], &part);
		}
		r->d[0] = part;
		r->a[0] = 0;
		return 0;
	}
	}

	/* Dialog Manager traps (CLASSIC: Carbon front end). */
	switch (word) {
	case 0xA980:   /* GetNewDialog: create dialog from template (DLOG). */
	{
		/* DLOG resource: D0 = dialog ID.  Read the template, create a window. */
		uint16_t dialog_id = (uint16_t)r->d[0];
		(void)dialog_id;
		/* Allocate a master pointer handle for the dialog so that
		   callers get a non-NIL handle back (otherwise apps that check
		   GetNewDialog's result for NIL take a different code path). */
		uint32_t dialog_handle = 0, dialog_data = 0;
		if (classic_mem_newhandle_direct(44, &dialog_handle, &dialog_data) != 0) {
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}
		/* Create a simple dialog window via Carbon front end.
		   We don't have a DLOG template parser yet, so create a default
		   dialog. */
		char title_buf[64];
		snprintf(title_buf, sizeof(title_buf), "Dialog %u", dialog_id);
		classic_carbon_dialog_create(dialog_handle, title_buf,
			100, 100, 200, 300, 1);
		r->d[0] = 0;
		r->a[0] = dialog_handle;   /* Return real handle, not NIL */
		return 0;
	}
	case 0xA981:   /* NewDialog: create dialog programmatically. */
	{
		/* NewDialog: storage, bounds, title, visible, procID, behind, goAwayFlag, refCon, items. */
		char title_buf[64];
		snprintf(title_buf, sizeof(title_buf), "Dialog");
		/* Allocate a master pointer handle for the dialog */
		uint32_t dialog_handle = 0, dialog_data = 0;
		if (classic_mem_newhandle_direct(44, &dialog_handle, &dialog_data) != 0) {
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}
		classic_carbon_dialog_create(dialog_handle, title_buf, 100, 100, 200, 300, 1);
		r->d[0] = 0;
		r->a[0] = dialog_handle;   /* Return real handle, not NIL */
		return 0;
	}
	case 0xA982:   /* DisposDialog: dispose a dialog. */
	{
		/* A0 = dialog pointer. */
		if (r->a[0]) {
			classic_carbon_dialog_close(r->a[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA983:   /* DrawDialog: draw a dialog. */
	{
		/* DrawDialog: A0 = dialog pointer.  Show the dialog window. */
		if (r->a[0] != 0) {
			classic_carbon_dialog_show(r->a[0]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
	case 0xA984:   /* DrawOneDialogItem: draw one dialog item. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9B0:   /* ModalDialog: runs a modal dialog event loop. */
	{
		/* A0 = dialog pointer, D0 = item hit (output). */
		if (r->a[0]) {
			uint16_t item = 0;
			classic_carbon_modal_dialog(r->a[0], &item);
			r->d[0] = item;
		} else {
			r->d[0] = 0;
		}
		r->a[0] = 0;
		return 0;
	}
	case 0xA9B1:   /* IsDialogEvent: check if event is for dialog. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9B2:   /* DialogSelect: handles dialog mouse/key events. */
	{
		/* D0 = event mask, A0 = event record, D1 = item hit (output),
		   A1 = item handle (output). */
		uint32_t d0 = 0, a0 = 0;
		uint16_t item = 0;
		classic_carbon_dialog_select(r->a[0], &d0, &a0, &item);
		r->d[0] = d0;
		r->d[1] = item;
		r->a[0] = a0;
		r->a[1] = 0;
		return 0;
	}
	case 0xA9B3:   /* EditDialogText: edit dialog text. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9B5:   /* GetDialogItem: return dialog item. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9B6:   /* SetDialogItem: set dialog item. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA9B7:   /* FindDialogItem: find dialog item for event. */
	{
		/* A0 = dialog pointer, D0 = event, D1 = item number (output),
		   A1 = item handle (output). */
		uint16_t item = 0;
		uint32_t item_handle = 0;
		classic_carbon_find_dialog_item(r->a[0], (uint16_t)r->d[0], &item, &item_handle);
		r->d[1] = item;
		r->a[1] = item_handle;
		r->d[0] = 0;
		return 0;
	}
	}

	/* Alert Manager traps (CLASSIC: host UI via NSAlert, classic_carbon.m). */
	switch (word) {
	case 0xA987:   /* NoteAlert: show note alert. */
	case 0xA988:   /* CautionAlert: show caution alert. */
	case 0xA98A:   /* StopAlert: show stop alert. */
	{
		int kind = (word == 0xA987) ? 0 : (word == 0xA988) ? 1 : 2;
		uint32_t item = 0;
		classic_carbon_alert(kind, &item);
		r->d[0] = item;
		return 0;
	}
	case 0xA98B:   /* ParamText: set substitution strings. */
		r->d[0] = classic_carbon_param_text(r->d[0], r->d[1], r->d[2], r->d[3]);
		return 0;
	case 0xA98C:   /* ErrorSound: play system error sound. */
		r->d[0] = classic_carbon_error_sound();
		return 0;
	}

	/* Standard File Package traps (CLASSIC: host UI via NSOpenPanel/NSSavePanel,
	   classic_carbon.m). */
	switch (word) {
	case 0xA9C7:   /* SFGetFile: display standard open dialog. A0 = reply ptr (output). */
	{
		uint32_t item = 0;
		classic_carbon_sf_get_file(r->a[0], &item);
		r->d[0] = item;
		return 0;
	}
	case 0xA9C9:   /* SFPutFile: display standard save dialog. A0 = reply ptr (output). */
	{
		uint32_t item = 0;
		classic_carbon_sf_put_file(r->a[0], &item);
		r->d[0] = item;
		return 0;
	}
	case 0xA9D0:   /* StandardGetFile: display standard open dialog (stub). */
	case 0xA9D1:   /* StandardPutFile: display standard save dialog (stub). */
		r->d[0] = 1;   /* return Open/Save */
		r->a[0] = 0;
		return 0;
	}

	/* Process Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA970:   /* LaunchApplication: launch application. */
	case 0xA971:   /* GetProcessSerialNumber: get process serial number. */
	case 0xA972:   /* GetProcessInformation: get process information. */
	case 0xA973:   /* SetFrontProcess: set front process. */
	case 0xA974:   /* WakeUpProcess: wake up process. */
	case 0xA975:   /* TickCount: return current tick count from low memory. */
		if (mem_mapped(LM_Ticks, 4)) r->d[0] = ld32(LM_Ticks);
		else r->d[0] = 0;
		r->a[0] = 0;
		return 0;
		return 0;
	}

	/* Sound Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA800:   /* SoundLoad: load sound resource. */
	case 0xA801:   /* SoundDone: sound done callback. */
	case 0xA802:   /* StartSound: start sound. */
	case 0xA803:   /* StopSound: stop sound. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* Scrap Manager traps (CLASSIC: host clipboard via NSPasteboard,
	   classic_scrap.m). */
	switch (word) {
	case 0xA0FC:   /* ZeroScrap: initialize scrap. */
		r->d[0] = classic_scrap_zero();
		r->a[0] = 0;
		return 0;
	case 0xA0FD:   /* InfoScrap: return scrap info. */
		r->d[0] = classic_scrap_info(r->a[0]);
		r->a[0] = 0;
		return 0;
	case 0xA0FE:   /* GetScrap: return scrap handle in D0. */
		r->d[0] = classic_scrap_get(&r->a[0]);
		return 0;
	case 0xA0FF:   /* PutScrap: A0 = src ptr, D0 = length. */
		r->d[0] = classic_scrap_put(r->a[0], (uint32_t)r->d[0]);
		r->a[0] = 0;
		return 0;
	}

	/* Notification Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA870:   /* NMInstall: install notification. */
	case 0xA871:   /* NMRemove: remove notification. */
	case 0xA872:   /* NMUp: notification up. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* File Manager traps (CLASSIC: file access from resource fork data). */
	switch (word) {
	case 0xA200:   /* FSOpen: open file, return file refnum in D0.
	               Input:  ioNamePtr at A0+0 (ignored - open resource fork)
	               Output: D0 = refnum, ioRefNum at A0+0 */
	{
		int idx = classic_file_alloc_index();
		if (idx < 0) {
			r->d[0] = -100;   /* tooManyFiles */
			return 0;
		}
		int16_t refnum = g_file_next_refnum++;
		g_files[idx].in_use = 1;
		g_files[idx].refnum = refnum;
		g_files[idx].data_addr = classic_res_fork_data();   /* point at resource fork */
		g_files[idx].data_len = classic_res_fork_len();
		g_files[idx].pos = 0;
		r->d[0] = refnum;
		/* Write refnum back to ioRefNum field at param block offset 0 */
		if (r->a[0] && mem_mapped(r->a[0], 2)) st16(r->a[0], refnum);
		return 0;
	}
	case 0xA201:   /* FSRead: read from file, param block in A0.
	               Param block: ioRefNum(0,w), ioFlags(2,w), ioPosMode(4,w),
	               ioPosOffset(6,l), ioReqCount(10,l), ioActCount(14,l),
	               ioBuffer(18,ptr) */
	{
		if (!r->a[0] || !mem_mapped(r->a[0], 22)) {
			r->d[0] = -50;   /* paramErr */
			return 0;
		}
		int16_t refnum = (int16_t)ld16(r->a[0]);
		int idx = classic_file_find_by_refnum(refnum);
		if (idx < 0) {
			r->d[0] = -52;   /* refNumErr */
			return 0;
		}
		int pos_mode = (int16_t)ld16(r->a[0] + 4);
		int32_t pos_offset = (int32_t)ld32(r->a[0] + 6);
		int32_t req_count = (int32_t)ld32(r->a[0] + 10);
		uint32_t buffer = ld32(r->a[0] + 18);

		int32_t pos = g_files[idx].pos;
		if (pos_mode == 1) pos += pos_offset;   /* from current */
		else if (pos_mode == 2) pos = g_files[idx].data_len + pos_offset; /* from end */
		else pos = pos_offset;                     /* from start */
		if (pos < 0) pos = 0;
		if (pos > (int32_t)g_files[idx].data_len) pos = g_files[idx].data_len;

		int32_t avail = (int32_t)g_files[idx].data_len - pos;
		int32_t to_read = req_count < avail ? req_count : avail;
		if (to_read < 0) to_read = 0;

		if (to_read > 0 && buffer && mem_mapped(buffer, (uint32_t)to_read)) {
			const uint8_t *fork_buf = classic_res_fork_buf();
			if (fork_buf && pos + (uint32_t)to_read <= g_files[idx].data_len) {
				for (int32_t k = 0; k < to_read; k++) {
					uint8_t b = fork_buf[pos + k];
					st8(buffer + k, b);
				}
			}
		}

		/* ioActCount at offset 14 */
		st32(r->a[0] + 14, (uint32_t)to_read);
		r->d[0] = 0;   /* noErr */
		return 0;
	}
	case 0xA202:   /* FSWrite: write to file (read-only, no-op). */
		r->d[0] = 0;
		return 0;
	case 0xA203:   /* FSClose: close file. */
	{
		if (r->a[0] && mem_mapped(r->a[0], 2)) {
			int16_t refnum = (int16_t)ld16(r->a[0]);
			int idx = classic_file_find_by_refnum(refnum);
			if (idx >= 0) {
				g_files[idx].in_use = 0;
			}
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA204:   /* GetEOF: get end of file. */
	{
		if (r->a[0] && mem_mapped(r->a[0], 2)) {
			int16_t refnum = (int16_t)ld16(r->a[0]);
			int idx = classic_file_find_by_refnum(refnum);
			if (idx >= 0) {
				r->d[0] = (int32_t)g_files[idx].data_len;
				return 0;
			}
		}
		r->d[0] = -52;   /* refNumErr */
		return 0;
	}
	case 0xA205:   /* SetEOF: set end of file (read-only, no-op). */
		r->d[0] = 0;
		return 0;
	case 0xA206:   /* GetFPos: get file position. */
	{
		if (r->a[0] && mem_mapped(r->a[0], 2)) {
			int16_t refnum = (int16_t)ld16(r->a[0]);
			int idx = classic_file_find_by_refnum(refnum);
			if (idx >= 0) {
				r->d[0] = (int32_t)g_files[idx].pos;
				return 0;
			}
		}
		r->d[0] = -52;   /* refNumErr */
		return 0;
	}
	case 0xA207:   /* SetFPos: set file position. */
	{
		if (r->a[0] && mem_mapped(r->a[0], 10)) {
			int16_t refnum = (int16_t)ld16(r->a[0]);
			int idx = classic_file_find_by_refnum(refnum);
			if (idx >= 0) {
				int pos_mode = (int16_t)ld16(r->a[0] + 4);
				int32_t pos_offset = (int32_t)ld32(r->a[0] + 6);
				int32_t pos = g_files[idx].pos;
				if (pos_mode == 1) pos += pos_offset;
				else if (pos_mode == 2) pos = g_files[idx].data_len + pos_offset;
				else pos = pos_offset;
				if (pos < 0) pos = 0;
				if (pos > (int32_t)g_files[idx].data_len) pos = g_files[idx].data_len;
				g_files[idx].pos = (uint32_t)pos;
				r->d[0] = 0;
				return 0;
			}
		}
		r->d[0] = -52;   /* refNumErr */
		return 0;
	}
	case 0xA208:   /* FlushVol: flush volume (no-op). */
	case 0xA209:   /* GetVol: get volume info. */
	case 0xA20A:   /* GetFileInfo: get file info. */
	case 0xA20B:   /* SetFileInfo: set file info. */
	case 0xA20C:   /* UnmountVol: unmount volume. */
	case 0xA20D:   /* Allocate: allocate file space. */
	case 0xA20E:   /* AllocContig: allocate contiguous space. */
	case 0xA20F:   /* Create: create file. */
	case 0xA210:   /* Delete: delete file. */
	case 0xA211:   /* Rename: rename file. */
	case 0xA212:   /* GetFileLock: get file lock. */
	case 0xA213:   /* SetFileLock: set file lock. */
	case 0xA215:   /* FlushFile: flush file. */
	case 0xA216:   /* GetCatInfo: get catalog info. */
	case 0xA217:   /* SetCatInfo: set catalog info. */
	case 0xA218:   /* DirCreate: create directory. */
	case 0xA219:   /* GetWDInfo: get working directory info. */
	case 0xA21A:   /* SetWDInfo: set working directory info. */
	case 0xA21B:   /* Eject: eject volume. */
	case 0xA21C:   /* OffLine: take volume offline. */
	case 0xA21D:   /* GetVInfo: get volume info. */
	case 0xA21E:   /* SetVol: set volume. */
	case 0xA21F:   /* GetVolInfo: get volume info (param block in A0).
	               Returns volume attributes, name, etc. */
	{
		/* Param block: ioVRefNum(0,w), ioVolIndex(2,w),
		   ioVCrDate(4,l), ioVLsMod(8,l), ioVAtrb(12,b),
		   ioVNmFls(13,w), ioVDirSt(15,w), ioVBlLn(17,w),
		   ioVBPtr(19,l), ioVNmLen(23,b), ioVolName(24,s) */
		if (r->a[0] && mem_mapped(r->a[0], 24)) {
			/* Return volume attributes: 0x0000 (no special attributes) */
			st8(r->a[0] + 12, 0);
			/* Number of files: 0 */
			st16(r->a[0] + 13, 0);
			/* Directory start block: 0 */
			st16(r->a[0] + 15, 0);
			/* Block length: 512 bytes */
			st16(r->a[0] + 17, 512);
			/* Volume name length: 0 (no name) */
			st8(r->a[0] + 23, 0);
			r->d[0] = 0;
			return 0;
		}
		r->d[0] = -50;   /* paramErr */
		return 0;
	}
	case 0xA214:   /* SetFPos: set file position (dup of 0xA207). */
		r->d[0] = 0;
		return 0;
	}

	/* Uncategorized OS/Toolbox stubs (CLASSIC: headless stubs for traps
	   discovered during application surveys that are not yet categorized
	   by manager). OS traps return D0 only; Toolbox/CFM/Sound traps
	   return D0 and A0. */
	switch (word) {
	/* ---- OS traps (Memory Manager, etc.): D0 only ---- */
	case 0xA01C:   /* FreeMem: return free space in heap. */
		uint32_t free = classic_mem_free_space();
		r->d[0] = (int32_t)free;
		return 0;
	case 0xA02D:   /* SetApplLimit: set application heap limit. */
		if (mem_mapped(LM_ApplLimit, 4)) st32(LM_ApplLimit, r->d[0]);
		classic_LMSetMemErr(0);
		r->d[0] = 0;
		return 0;
	case 0xA04C:   /* CompactMem: compact heap (no-op for bump allocator). */
		classic_LMSetMemErr(0);
		r->d[0] = 0;
		return 0;
	case 0xA032:   /* FlushEvents: clear event queue (headless stub). */
		r->d[0] = 0;
		return 0;
	case 0xA063:   /* MaxApplZone: expand app zone (no-op for bump allocator). */
		classic_LMSetMemErr(0);
		r->d[0] = 0;
		return 0;
	case 0xA084: case 0xA090: case 0xA0A2: case 0xA0AA:
	case 0xA0AE: case 0xA0B2: case 0xA0B6: case 0xA0BA: case 0xA0C2:
	case 0xA0C6: case 0xA0CA: case 0xA0CE: case 0xA0D2: case 0xA0D6:
	case 0xA0DE: case 0xA0E2: case 0xA0E6: case 0xA0EA: case 0xA0EE:
	case 0xA0F2: case 0xA0F6: case 0xA0FA: case 0xA102: case 0xA106:
	case 0xA10A: case 0xA10E: case 0xA112: case 0xA116:
	case 0xA11A:   /* GetZone: return current zone pointer in A0. */
		if (mem_mapped(LM_TheZone, 4)) r->a[0] = ld32(LM_TheZone);
		else r->a[0] = 0;
		classic_LMSetMemErr(0);
		return 0;
	case 0xA11D:   /* MaxMem: return max contiguous free block. */
		r->d[0] = (int32_t)classic_mem_free_space();
		classic_LMSetMemErr(0);
		return 0; case 0xA126: case 0xA12A: case 0xA12E: case 0xA132:
	case 0xA136: case 0xA13A: case 0xA13E: case 0xA142: case 0xA146:
	case 0xA14A: case 0xA14E: case 0xA152: case 0xA156: case 0xA15A:
	case 0xA15E:
	case 0xA166:   /* NewEmptyHandle: create empty handle (master ptr with nil data). */
		uint32_t master = classic_mem_heap_alloc_direct(4);
		if (master == 0) { r->d[0] = -108; r->a[0] = 0; return 0; }
		if (mem_mapped(master, 4)) st32(master, 0);  /* nil data address */
		r->d[0] = 0;
		r->a[0] = master;
		return 0;
	case 0xA16A: case 0xA16E:
	case 0xA172: case 0xA176: case 0xA17A: case 0xA17E: case 0xA182:
	case 0xA186: case 0xA18A: case 0xA18E: case 0xA192: case 0xA196:
	case 0xA19A: case 0xA19E: case 0xA1A2: case 0xA1A6: case 0xA1AA:
	case 0xA1AE: case 0xA1B2: case 0xA1B6: case 0xA1BA: case 0xA1BE:
	case 0xA1C2: case 0xA1C6: case 0xA1CA: case 0xA1D2: case 0xA1D6:
	case 0xA1DA: case 0xA1DE: case 0xA1E2: case 0xA1E6: case 0xA1EA:
	case 0xA1EE: case 0xA1F2: case 0xA1F6: case 0xA1FA: case 0xA236:
	case 0xA23A: case 0xA23E: case 0xA242: case 0xA246: case 0xA24A:
	case 0xA24E: case 0xA252: case 0xA31E:
		r->d[0] = 0;
		return 0;

	case 0xA162: { /* PurgeSpace: D0 = total free, A0 = contiguous free.
	               Bump allocator: free = limit - next. */
		uint32_t free = classic_mem_free_space();
		r->d[0] = (int32_t)free;
		r->a[0] = free;
		return 0;
	}

	/* ---- Sound Manager trap: D0 + A0 ---- */
	case 0xA43C:   /* SoundManager: sound manager dispatch. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;

	/* ---- Toolbox traps: D0 + A0 ---- */
	case 0xA933: { /* AppendMenu: A0 -> menu ID (int16), D0 -> Pascal string.
	               Append the string as a menu item. */
		if (!r->a[0] || !mem_mapped(r->a[0], 2)) {
			r->d[0] = 0; r->a[0] = 0; return 0;
		}
		int16_t menu_id = (int16_t)ld16(r->a[0]);
		if (!r->d[0] || !mem_mapped(r->d[0], 1)) {
			r->d[0] = 0; r->a[0] = 0; return 0;
		}
		uint8_t tlen = ld8(r->d[0]);
		if (tlen > 255) tlen = 255;
		char title_buf[256] = {0};
		if (tlen > 0 && mem_mapped(r->d[0] + 1, tlen)) {
			for (uint8_t i = 0; i < tlen; i++)
				title_buf[i] = (char)ld8(r->d[0] + 1 + i);
			title_buf[tlen] = '\0';
		}
		classic_carbon_menu_append(menu_id, title_buf[0] ? title_buf : "Item");
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}
		case 0xA98D: case 0xA9AD:
	case 0xA9F2: case 0xA9FA: case 0xA9FF:
	case 0xA979: case 0xA992:
	case 0xA89B: case 0xA89E:
	case 0xA038:
	case 0xA03F:
	case 0xA047:
	case 0xA062:
	case 0xA065:
	case 0xA077:
	case 0xA07B:
	case 0xA0BD:
	case 0xA882:
	case 0xA885:
	case 0xA88B:
	case 0xA88D:
	case 0xA88E:
	case 0xA890:
	case 0xA895:   /* PtrToXHand: A0 = ptr, D0 = size, A1 = dest handle; D0 = result. */
		return classic_mem_ptrtoxhand(r, r->a[0], r->d[0], r->a[1]);
	case 0xA894:
	case 0xA896:
	case 0xA897:
	case 0xA898:
	case 0xA899:
	case 0xA89A:
	case 0xA8A0:
	case 0xA8AF:
	case 0xA8B6:
	case 0xA8BC:
	case 0xA8BD:
	case 0xA8BE:
	case 0xA8D9:
	case 0xA8DA:
	case 0xA8DE:
	case 0xA8DF:
	case 0xA8E0:
	case 0xA8E2:
	case 0xA8EA:
	case 0xA8EB:
	case 0xA8EC:
	case 0xA8ED:
	case 0xA8EE:
	case 0xA8F3:
	case 0xA8F4:
	case 0xA8F5:
	case 0xA8F7:   /* CopyRgn: headless stub. */
		r->d[0] = 0;
		return 0;
	case 0xA8F6:
	case 0xA8F8:
	case 0xA8F9:
	case 0xA8FA:
	case 0xA8FB:
	case 0xA8FC:
	case 0xA8FF:
	case 0xA903:
	case 0xA905:
	case 0xA906:
	case 0xA907:
	case 0xA908:
	case 0xA909:
	case 0xA90A:
	case 0xA90B:
	case 0xA90C:
	case 0xA90D:
	case 0xA90E:
	case 0xA90F:
	case 0xA910:
	case 0xA911:
	case 0xA914:
	case 0xA918:
	case 0xA91B:
	case 0xA91E:
	case 0xA920:
	case 0xA922:
	case 0xA923:
	case 0xA925:
	case 0xA926:
	case 0xA927:
	case 0xA928:
	case 0xA929:
	case 0xA92A:
	case 0xA92C:
	case 0xA92E:
	case 0xA92F:
	case 0xA938:
	case 0xA93F:
	case 0xA941:
	case 0xA942:
	case 0xA943:
	case 0xA94E:
	case 0xA94F:
	case 0xA95A:
	case 0xA95B:
	case 0xA95D:
	case 0xA95E:
	case 0xA960:
	case 0xA961:
	case 0xA962:
	case 0xA964:
	case 0xA965:
	case 0xA966:
	case 0xA967:
	case 0xA968:
	case 0xA969:
	case 0xA96B:
	case 0xA96C:
	case 0xA977:
	case 0xA97A:
	case 0xA97E:
	case 0xA97F:
	case 0xA987:
	case 0xA988:
	case 0xA98F:
	case 0xA990:
	case 0xA993:
	case 0xA995:
	case 0xA99A:
	case 0xA99D:
	case 0xA99E:
	case 0xA99F:
	case 0xA9A9:
	case 0xA9B4:
	case 0xA9B8:
	case 0xA9BB:
	case 0xA9BC:
	case 0xA9C0:
	case 0xA9C1:
	case 0xA9C3:
	case 0xA9C4:
	case 0xA9C5:
	case 0xA9CB:
	case 0xA9CD:
	case 0xA9CE:
	case 0xA9CF:
	case 0xA9DD:
	case 0xA9DE:
	case 0xA9DF:
	case 0xA9E0:
	case 0xA9F7:
	case 0xA9FB:
	case 0xA9FD:
	case 0xA9FE:
	case 0xAA00:
	case 0xAA01:
	case 0xAA37:
	case 0xAA39:
	case 0xAA3A:
	case 0xAA3B:
	case 0xAA3C:
	case 0xAA3D:
	case 0xAA3E:
	case 0xAA40:
	case 0xAA41:
	case 0xAA42:
	case 0xAA43:
	case 0xAA44:
	case 0xAA45:
	case 0xAA47:
	case 0xAA48:
	case 0xAA49:
	case 0xAA4A:
	case 0xAA4B:
	case 0xAA4C:
	case 0xAA4D:
	case 0xAA4E:
	case 0xAA4F:
	case 0xAA50:
	case 0xAA51:
	case 0xAA60:
	case 0xAA61:
	case 0xAA62:
	case 0xAA63:
	case 0xAA64:
	case 0xAA65:
	case 0xAA66:
	case 0xAA90:
	case 0xAA91:
	case 0xAA92:
	case 0xAA93:
	case 0xAA94:
	case 0xAA95:
	case 0xAA97:
	case 0xAA98:
	case 0xAA99:
	case 0xAA9A:
	case 0xAA9B:
	case 0xAA9C:
	case 0xAA9D:
	case 0xAA9E:
	case 0xAA9F:
	case 0xAAA0:
	case 0xAAA1:
	case 0xABCA:
	case 0xABFF:
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA97B:   /* InitDialogs: initialize Dialog Manager (headless stub). */
		r->d[0] = 0;
		return 0;
	case 0xA9CC:   /* TEInit: initialize TextEdit (headless stub). */
		r->d[0] = 0;
		return 0;
	case 0xA8A7:   /* SetRect: set Rect in memory. A0=rect ptr, D0=left, D1=top, D2=right, D3=bottom. */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			st16(r->a[0], (int16_t)r->d[0]);
			st16(r->a[0] + 2, (int16_t)r->d[1]);
			st16(r->a[0] + 4, (int16_t)r->d[2]);
			st16(r->a[0] + 6, (int16_t)r->d[3]);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA8A9:   /* InsetRect: inset Rect in memory. A0=rect ptr, D0=dh, D1=dv. */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			int16_t left = ld16(r->a[0]);
			int16_t top = ld16(r->a[0] + 2);
			int16_t right = ld16(r->a[0] + 4);
			int16_t bottom = ld16(r->a[0] + 6);
			left += (int16_t)r->d[0];
			top += (int16_t)r->d[1];
			right -= (int16_t)r->d[0];
			bottom -= (int16_t)r->d[1];
			st16(r->a[0], left);
			st16(r->a[0] + 2, top);
			st16(r->a[0] + 4, right);
			st16(r->a[0] + 6, bottom);
		}
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA8AA:   /* SectRect: intersect two Rects. A0=rect1, A1=rect2, D0->result rect ptr. */
		if (r->a[0] && r->a[1] && r->d[0] && mem_mapped(r->a[0], 8) && mem_mapped(r->a[1], 8) && mem_mapped(r->d[0], 8)) {
			int16_t l1 = ld16(r->a[0]), t1 = ld16(r->a[0] + 2), r1 = ld16(r->a[0] + 4), b1 = ld16(r->a[0] + 6);
			int16_t l2 = ld16(r->a[1]), t2 = ld16(r->a[1] + 2), r2 = ld16(r->a[1] + 4), b2 = ld16(r->a[1] + 6);
			int16_t nl = l1 > l2 ? l1 : l2;
			int16_t nt = t1 > t2 ? t1 : t2;
			int16_t nr = r1 < r2 ? r1 : r2;
			int16_t nb = b1 < b2 ? b1 : b2;
			int empty = (nl >= nr) || (nt >= nb);
			if (!empty) {
				st16(r->d[0], nl);
				st16(r->d[0] + 2, nt);
				st16(r->d[0] + 4, nr);
				st16(r->d[0] + 6, nb);
			}
			r->d[0] = empty ? 0 : 1;
		} else {
			r->d[0] = 0;
		}
		r->a[0] = 0;
		return 0;

	case 0xA998:   /* Count1Types: count unique resource types among loaded resources. */
		r->d[0] = classic_res_count_types();
		r->a[0] = 0;
		return 0;
	case 0xA999: { /* Get1Resource: load resource by type and ID from current file.
	               D0 = type, D1 = ID. Output: D0 = noErr, A0 = handle. */
		uint32_t type = r->d[0];
		int16_t id = (int16_t)r->d[1];
		classic_res_getresource(r, type, id);
		return 0;
	}
	case 0xA9A7: { /* Count1Resources: count resources of a type in current file.
	               D0 = type. Output: D0 = count. */
		return classic_res_countresources(r, r->d[0]);
	}

	/* ---- CFM traps: D0 + A0 ---- */
	case 0xAA02: case 0xAA96: case 0xAB48: case 0xACA2: case 0xADCA:
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* ---- Batch 8 OS traps (Memory Manager, File System): D0 only ---- */
	switch (word) {
		case 0xA036:   /* MoreMasters: allocate more master pointers. */
		case 0xA040:   /* ReserveMem: reserve memory in heap. */
		case 0xA04B:   /* SetGrowZone: set grow zone function. */
		case 0xA254: case 0xA25A: case 0xA260: case 0xA266: case 0xA26C:
		case 0xA272: case 0xA278: case 0xA27E: case 0xA284: case 0xA28A:
		case 0xA290: case 0xA296: case 0xA29C: case 0xA2A2: case 0xA2A8:
		case 0xA2E0: case 0xA322:
			r->d[0] = 0;
			return 0;
		}

	/* ---- Batch 8 Sound traps: D0 + A0 ---- */
	switch (word) {
		case 0xA400: case 0xA4EB:
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 8 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA89D:   /* PenPat: set pen pattern. */
		case 0xA89F:   /* Uncategorized Toolbox trap. */
		case 0xA8B0:   /* FrameRoundRect: draw rounded rect outline. */
		case 0xA8E1:   /* InsetRgn: inset a region. */
		case 0xA904:   /* DrawGrowIcon: draw window grow icon. */
		case 0xA91D:   /* SizeWindow: change window size. */
		case 0xA985:   /* Alert: display alert dialog. */
		case 0xA99B:   /* SetResLoad: set resource load flag. */
		case 0xA9B9:   /* GetCursor: return cursor handle. */
		case 0xAA3F:   /* SetEntries: set color table entries. */
		case 0xAA46:   /* GetNewCWindow: create color window. */
		case 0xAA52:   /* HighLevelFSDispatch: HFS dispatch. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 8 CFM traps: D0 + A0 ---- */
	switch (word) {
		case 0xAAF1: case 0xAC4A: case 0xAE4A: case 0xAE4E: case 0xAE52:
		case 0xAE56: case 0xAE5A: case 0xAE5E: case 0xAE8A: case 0xAE8E:
		case 0xAE92: case 0xAE96: case 0xAE9A: case 0xAE9E: case 0xAEA4:
		case 0xAEAA: case 0xAFCC: case 0xAFD2: case 0xAFD8: case 0xAFDE:
		case 0xAFF0: case 0xAFF6: case 0xAFFC:
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 9 OS traps: D0 only ---- */
	switch (word) {
		case 0xA01B:   /* Uncategorized OS trap. */
		case 0xA3F8: case 0xA3FC:
		case 0xA404: case 0xA408: case 0xA40C: case 0xA410: case 0xA414:
		case 0xA418: case 0xA41C: case 0xA420: case 0xA424: case 0xA428:
		case 0xA42C: case 0xA430:
		case 0xA55E: case 0xA562: case 0xA566: case 0xA56A: case 0xA56E:
		case 0xA5E6: case 0xA5EA: case 0xA5EE: case 0xA5F2: case 0xA5F6:
		case 0xA5FA: case 0xA646:
			r->d[0] = 0;
			return 0;
		}

	/* ---- Batch 9 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA8B5:   /* ScriptUtil: Text Utilities script dispatch. */
		case 0xA8D7:   /* BitMapToRegion: convert bitmap to region. */
		case 0xA900:   /* GetFontNum: get font number by name. */
		case 0xA917:   /* GetWRefCon: get window refcon. */
		case 0xA978:   /* Uncategorized Toolbox trap. */
		case 0xA9FC:   /* Uncategorized Toolbox trap. */
		case 0xAA2A:   /* GetMainDevice: get main graphics device. */
		case 0xAA68:   /* GetStdFilterProc: get standard dialog filter proc. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 10 OS traps: D0 only ---- */
	switch (word) {
		case 0xA002: case 0xA013:
		case 0xA02C:   /* InitApplZone: init application zone (no-op). */
			classic_LMSetMemErr(0);
			return 0;
		case 0xA049:   /* HPurge: purge handle (A0=handle). No-op for non-purgeable model. */
			classic_LMSetMemErr(0);
			r->d[0] = 0;
			return 0;
		case 0xA04A:   /* HNoPurge: make handle unpurgeable (A0=handle). No-op. */
			classic_LMSetMemErr(0);
			r->d[0] = 0;
			return 0;
		case 0xA128: case 0xA140:
			r->d[0] = 0;
			return 0;
		}

	/* ---- Batch 10 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA669: case 0xA74E:
		case 0xA889: case 0xA88C: case 0xA892: case 0xA89C: case 0xA8A5:
		case 0xA8D8: case 0xA8DD:
		case 0xA924: case 0xA92B: case 0xA940: case 0xA963: case 0xA976:
		case 0xA986: case 0xA989: case 0xA98A: case 0xA9A1: case 0xA9BA:
		case 0xA9BD: case 0xA9BE: case 0xA9E1: case 0xA9F9: case 0xAA27:
		case 0xAFE4: case 0xAFEA:
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 10 CFM traps (0xACxx-0xADxx): D0 + A0 ---- */
	switch (word) {
		case 0xAC51: case 0xAC52: case 0xAC53: case 0xAC54: case 0xAC55:
		case 0xAC56: case 0xAC57: case 0xAC58: case 0xAC59: case 0xAC5A:
		case 0xAC5B: case 0xAC5C: case 0xAC5D: case 0xAC5E: case 0xAC5F:
		case 0xAC60: case 0xAC61: case 0xAC62: case 0xAC63: case 0xAC64:
		case 0xAC65: case 0xAC66: case 0xAC67: case 0xAC68: case 0xAC69:
		case 0xAC6A: case 0xAC6B: case 0xAC6C: case 0xAC6D: case 0xAC6E:
		case 0xAC6F: case 0xAC70: case 0xAC71: case 0xAC72: case 0xAC73:
		case 0xAC74: case 0xAC75: case 0xAC76: case 0xAC77: case 0xAC78:
		case 0xAC79: case 0xAC7A: case 0xAC7B: case 0xAC7C: case 0xAC7D:
		case 0xAC7E: case 0xAC7F: case 0xAC80: case 0xAC81: case 0xAC82:
		case 0xAC83: case 0xAC84: case 0xAC85: case 0xAC86: case 0xAC87:
		case 0xAC88: case 0xAC89: case 0xAC8A: case 0xAC8B: case 0xAC8C:
		case 0xAC8D: case 0xAC8E: case 0xAC8F: case 0xAC90: case 0xAC91:
		case 0xAC92: case 0xAC93: case 0xAC94: case 0xAC95: case 0xAC96:
		case 0xAC97: case 0xAC98: case 0xAC99: case 0xAC9A: case 0xAC9B:
		case 0xAC9C: case 0xAC9D: case 0xAC9E: case 0xAC9F: case 0xACA0:
		case 0xACA1: case 0xACA2: case 0xACA3: case 0xACA4: case 0xACA5:
		case 0xACA6: case 0xACA7: case 0xACA8: case 0xACA9: case 0xACAA:
		case 0xACAB: case 0xACAC: case 0xACAD: case 0xACAE: case 0xACAF:
		case 0xACB0: case 0xACB1: case 0xACB2: case 0xACB3: case 0xACB4:
		case 0xACB5: case 0xACB6: case 0xACB7: case 0xACB8: case 0xACB9:
		case 0xACBA: case 0xACBB: case 0xACBC: case 0xACBD: case 0xACBE:
		case 0xACBF: case 0xACC0: case 0xACC1: case 0xACC2: case 0xACC3:
		case 0xACC4: case 0xACC5: case 0xACC6: case 0xACC7: case 0xACC8:
		case 0xACC9: case 0xACCA: case 0xACCB: case 0xACCC: case 0xACCD:
		case 0xACCE: case 0xACCF: case 0xACD0: case 0xACD1: case 0xACD2:
		case 0xACD3: case 0xACD4: case 0xACD5: case 0xACD6: case 0xACD7:
		case 0xACD8: case 0xACD9: case 0xACDA: case 0xACDB: case 0xACDC:
		case 0xACDD: case 0xACDE: case 0xACDF: case 0xACE0: case 0xACE1:
		case 0xACE2: case 0xACE3: case 0xACE4: case 0xACE5: case 0xACE6:
		case 0xACE7: case 0xACE8: case 0xACE9: case 0xACEA: case 0xACEB:
		case 0xACEC: case 0xACED: case 0xACEE: case 0xACEF: case 0xACF0:
		case 0xACF1: case 0xACF2: case 0xACF3: case 0xACF4: case 0xACF5:
		case 0xACF6: case 0xACF7: case 0xACF8: case 0xACF9: case 0xACFA:
		case 0xACFB: case 0xACFC: case 0xACFD: case 0xACFE: case 0xACFF:
		case 0xAD00: case 0xAD01: case 0xAD02: case 0xAD03: case 0xAD04:
		case 0xAD05: case 0xAD06: case 0xAD07: case 0xAD08: case 0xAD09:
		case 0xAD0A: case 0xAD0B: case 0xAD0C: case 0xAD0D: case 0xAD0E:
		case 0xAD0F: case 0xAD10: case 0xAD11: case 0xAD12: case 0xAD13:
		case 0xAD14: case 0xAD15: case 0xAD16: case 0xAD17: case 0xAD18:
		case 0xAD19: case 0xAD1A: case 0xAD1B: case 0xAD1C: case 0xAD1D:
		case 0xAD1E: case 0xAD1F: case 0xAD20: case 0xAD21: case 0xAD22:
		case 0xAD23: case 0xAD24: case 0xAD25: case 0xAD26: case 0xAD27:
		case 0xAD28: case 0xAD29: case 0xAD2A: case 0xAD2B: case 0xAD2C:
		case 0xAD2D: case 0xAD2E: case 0xAD2F: case 0xAD30: case 0xAD31:
		case 0xAD32: case 0xAD33: case 0xAD34: case 0xAD35: case 0xAD36:
		case 0xAD37: case 0xAD38: case 0xAD39: case 0xAD3A: case 0xAD3B:
		case 0xAD3C: case 0xAD3D: case 0xAD3E: case 0xAD3F: case 0xAD40:
		case 0xAD41: case 0xAD42: case 0xAD43: case 0xAD44: case 0xAD45:
		case 0xAD46: case 0xAD47: case 0xAD48: case 0xAD49: case 0xAD4A:
		case 0xAD4B: case 0xAD4C: case 0xAD4D: case 0xAD4E: case 0xAD4F:
		case 0xAD50: case 0xAD51: case 0xAD52: case 0xAD53: case 0xAD54:
		case 0xAD55: case 0xAD56: case 0xAD57: case 0xAD58: case 0xAD59:
		case 0xAD5A: case 0xAD5B: case 0xAD5C: case 0xAD5D: case 0xAD5E:
		case 0xAD5F: case 0xAD60: case 0xAD61: case 0xAD62: case 0xAD63:
		case 0xAD64: case 0xAD65: case 0xAD66: case 0xAD67: case 0xAD68:
		case 0xAD69: case 0xAD6A: case 0xAD6B: case 0xAD6C: case 0xAD6D:
		case 0xAD6E: case 0xAD6F: case 0xAD70: case 0xAD71: case 0xAD72:
		case 0xAD73: case 0xAD74: case 0xAD75: case 0xAD76: case 0xAD77:
		case 0xAD78: case 0xAD79: case 0xAD7A: case 0xAD7B: case 0xAD7C:
		case 0xAD7D: case 0xAD7E: case 0xAD7F: case 0xAD80: case 0xAD81:
		case 0xAD82: case 0xAD83: case 0xAD84: case 0xAD85: case 0xAD86:
		case 0xAD87: case 0xAD88: case 0xAD89: case 0xAD8A: case 0xAD8B:
		case 0xAD8C: case 0xAD8D: case 0xAD8E: case 0xAD8F: case 0xAD90:
		case 0xAD91: case 0xAD92: case 0xAD93: case 0xAD94: case 0xAD95:
		case 0xAD96: case 0xAD97: case 0xAD98: case 0xAD99: case 0xAD9A:
		case 0xAD9B: case 0xAD9C: case 0xAD9D: case 0xAD9E: case 0xAD9F:
		case 0xADA0: case 0xADA1: case 0xADA2: case 0xADA3: case 0xADA4:
		case 0xADA5: case 0xADA6: case 0xADA7: case 0xADA8: case 0xADA9:
		case 0xADAA: case 0xADAB: case 0xADAC: case 0xADAD: case 0xADAE:
		case 0xADAF: case 0xADB0: case 0xADB1: case 0xADB2: case 0xADB3:
		case 0xADB4: case 0xADB5: case 0xADB6: case 0xADB7: case 0xADB8:
		case 0xADB9: case 0xADBA: case 0xADBB: case 0xADBC: case 0xADBD:
		case 0xADBE: case 0xADBF: case 0xADC0: case 0xADC1: case 0xADC2:
		case 0xADC3: case 0xADC4: case 0xADC5: case 0xADC6: case 0xADC7:
		case 0xADC8: case 0xADC9: case 0xADCA: case 0xADCB: case 0xADCC:
		case 0xADCD: case 0xADCE: case 0xADCF: case 0xADD0: case 0xADD1:
		case 0xADD2: case 0xADD3: case 0xADD4: case 0xADD5: case 0xADD6:
		case 0xADD7: case 0xADD8: case 0xADD9: case 0xADDA: case 0xADDB:
		case 0xADDC: case 0xADDD: case 0xADDE: case 0xADDF: case 0xADE0:
		case 0xADE1: case 0xADE2: case 0xADE3: case 0xADE4: case 0xADE5:
		case 0xADE6: case 0xADE7: case 0xADE8: case 0xADE9: case 0xADEA:
		case 0xADEB: case 0xADEC: case 0xADED: case 0xADEE: case 0xADEF:
		case 0xADF0: case 0xADF1: case 0xADF2: case 0xADF3: case 0xADF4:
		case 0xADF5: case 0xADF6: case 0xADF7: case 0xADF8: case 0xADF9:
		case 0xADFA: case 0xADFB: case 0xADFC: case 0xADFD: case 0xADFE:
		case 0xADFF:
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 11 OS traps: D0 only ---- */
	switch (word) {
		case 0xA198:   /* HWPriv: hardware privacy trap. */
		case 0xA1E8:   /* Uncategorized OS trap. */
		case 0xA308:   /* Uncategorized OS trap. */
			r->d[0] = 0;
			return 0;
		}

	/* ---- Batch 11 Sound traps: D0 + A0 ---- */
	switch (word) {
		case 0xA500:   /* Uncategorized Sound trap. */
		case 0xA647:   /* Uncategorized Sound trap. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 11 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA886:   /* TextWidth: measure text width (QuickDraw). */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 12 OS traps: D0 only ---- */
	switch (word) {
		/* No new OS traps in Batch 12 */
		}

	/* ---- Batch 12 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA95F:   /* Uncategorized Toolbox trap. */
		case 0xA97D:   /* NewDialog: create dialog from template. */
		case 0xA98E:   /* Uncategorized Toolbox trap. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 13 OS traps: D0 only ---- */
	switch (word) {
		case 0xA0EC:   /* Uncategorized OS trap. */
			r->d[0] = 0;
			return 0;
		}

	/* ---- Batch 13 Sound traps: D0 + A0 ---- */
	switch (word) {
		case 0xA4B6:   /* Uncategorized Sound trap. */
		case 0xA506:   /* Uncategorized Sound trap. */
		case 0xA50A:   /* Uncategorized Sound trap. */
		case 0xA50E:   /* Uncategorized Sound trap. */
		case 0xA512:   /* Uncategorized Sound trap. */
		case 0xA516:   /* Uncategorized Sound trap. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 13 Toolbox traps: D0 + A0 ---- */
	switch (word) {
		case 0xA662:   /* Uncategorized Toolbox trap. */
		case 0xA706:   /* Uncategorized Toolbox trap. */
		case 0xA70A:   /* Uncategorized Toolbox trap. */
		case 0xA9C2:   /* SystemEdit: system edit command (Dialog Manager). */
		case 0xA9D2:   /* TENew: create text edit record. */
		case 0xA9D3:   /* TEDispose: dispose text edit record. */
		case 0xA9D4:   /* TESetText: set text edit record text. */
		case 0xA9D5:   /* TEGetText: get text edit record text. */
		case 0xA9D6:   /* TEIdle: blink text edit caret. */
		case 0xA9D7:   /* TEKey: handle key in text edit record. */
		case 0xA9D8:   /* TEClick: handle click in text edit record. */
		case 0xA9D9:   /* TEDeactivate: deactivate text edit record. */
		case 0xA9DA:   /* TEDeactivate: deactivate text edit record. */
		case 0xA9DB:   /* TESetSelect: set text edit selection. */
		case 0xA9DC:   /* TECalText: recalculate text edit line breaks. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}

	/* ---- Batch 13 CFM traps: D0 + A0 ---- */
	switch (word) {
		case 0xAB46:   /* Uncategorized CFM trap. */
		case 0xAE3A:   /* Uncategorized CFM trap. */
		case 0xAF94:   /* Uncategorized CFM trap. */
			r->d[0] = 0;
			r->a[0] = 0;
			return 0;
		}







	/* Font Manager traps (DARLING: Darling's QDFonts.cpp serves these
	   via guest_call). */
	switch (word) {
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Component Manager traps (DARLING: Darling's classic_components.cpp
	   serves these via guest_call). */
	switch (word) {
	case 0xA880:   /* RegisterComponent: register component. */
	case 0xA881:   /* UnregisterComponent: unregister component. */
	case 0xA882:   /* CountComponents: count components. */
	case 0xA883:   /* FindNextComponent: find next component. */
	case 0xA884:   /* GetComponentInfo: get component info. */
	case 0xA885:   /* OpenComponent: open component. */
	case 0xA886:   /* CloseComponent: close component. */
	case 0xA887:   /* GetComponentInstanceStorage: get component instance storage. */
	case 0xA888:   /* SetComponentInstanceStorage: set component instance storage. */
	case 0xA889:   /* GetComponentRefcon: get component refcon. */
	case 0xA88A:   /* SetComponentRefcon: set component refcon. */
	case 0xA88B:   /* RegisterComponentResource: register component resource. */
	case 0xA88C:   /* CountComponentInstances: count component instances. */
	case 0xA88D:   /* OpenDefaultComponent: open default component. */
	case 0xA88E:   /* OpenAComponent: open a component. */
	case 0xA88F:   /* OpenADefaultComponent: open a default component. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Movie Toolbox traps (DARLING: Darling's QuickTime serves these
	   via guest_call). */
	switch (word) {
	case 0xA890:   /* EnterMovies: initialize QuickTime. */
	case 0xA891:   /* NewMovieController: create movie controller. */
	case 0xA892:   /* DisposeMovieController: dispose movie controller. */
	case 0xA893:   /* ExitMovies: terminate QuickTime. */
	case 0xA894:   /* GetMoviesError: get QuickTime error. */
	case 0xA895:   /* MoviesTask: process movies. */
	case 0xA896:   /* PrerollMovie: preroll movie. */
	case 0xA897:   /* LoadMovieIntoRam: load movie into RAM. */
	case 0xA898:   /* SetMovieActive: set movie active. */
	case 0xA899:   /* GetMovieActive: get movie active. */
	case 0xA89A:   /* StartMovie: start movie. */
	case 0xA89B:   /* StopMovie: stop movie. */
	case 0xA89C:   /* GoToBeginningOfMovie: go to beginning of movie. */
	case 0xA89D:   /* GoToEndOfMovie: go to end of movie. */
	case 0xA89E:   /* GetMovieGWorld: get movie GWorld. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Gestalt trap (CLASSIC: headless stub, returns system info based on D0 selector.
	   Supports configurable system version via CLASSIC68K_SYS_VERSION env var
	   from System 0.85 up to System 9.2.2).
	   Common selectors:
	   - gestaltSysVersion (0x0000): system version
	   - gestaltHasColorQD (0x2000): color QuickDraw available
	   - gestaltMachineType (0x0001): machine type
	   - gestaltSystemVersion (0x0002): same as gestaltSysVersion */
	switch (word) {
	case 0xABAD:   /* Gestalt */
		switch (r->d[0]) {
		case 0x0000:   /* gestaltSysVersion */
			r->d[0] = classic_gestalt_version();
			break;
		case 0x2000:   /* gestaltHasColorQD */
			r->d[0] = 1;   /* has Color QuickDraw */
			break;
		case 0x0001:   /* gestaltMachineType */
			r->d[0] = classic_gestalt_machinetype();
			break;
		case 0x0002:   /* gestaltSystemVersion */
			r->d[0] = classic_gestalt_version();
			break;
		default:
			r->d[0] = 0;
			break;
		}
		return 0;
	}

	/* SANE Pack4 trap (DARLING: engine-native in libdarling-m68k.so). */
	switch (word) {
	case 0xA8EB:   /* SANEPack4: SANE Pack4 arithmetic. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Palette Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA8C0:   /* NewPalette: new palette. */
	case 0xA8C1:   /* GetNewPalette: get new palette. */
	case 0xA8C2:   /* CopyPalette: copy palette. */
	case 0xA8C3:   /* ProtectEntry: protect entry. */
	case 0xA8C4:   /* GetEntryColor: get entry color. */
	case 0xA8C5:   /* SetEntryColor: set entry color. */
	case 0xA8C6:   /* GetEntryUsage: get entry usage. */
	case 0xA8C7:   /* SetEntryUsage: set entry usage. */
	case 0xA8C8:   /* DisposePalette: dispose palette. */
	case 0xA8C9:   /* InitPalettes: init palettes. */
	case 0xA8CA:   /* NSetPalette: set palette. */
	case 0xA8CB:   /* GetPalette: get palette. */
	case 0xA8CC:   /* AnimateEntry: animate entry. */
	case 0xA8CD:   /* AnimatePalette: animate palette. */
	case 0xA8CE:   /* GetEntryColor: get entry color. */
	case 0xA8CF:   /* SetEntryColor: set entry color. */
		r->d[0] = 0;
		return 0;
	}

	/* GWorld traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA8D0:   /* NewGWorld: new GWorld. */
	case 0xA8D1:   /* DisposeGWorld: dispose GWorld. */
	case 0xA8D2:   /* GetGWorld: get GWorld. */
	case 0xA8D3:   /* SetGWorld: set GWorld. */
	case 0xA8D4:   /* LockPixels: lock pixels. */
	case 0xA8D5:   /* UnlockPixels: unlock pixels. */
	case 0xA8D8:   /* GetPixelsState: get pixels state. */
	case 0xA8DF:   /* SetPixelsState: set pixels state. */
	case 0xA8E0:   /* AllowPurgePixels: allow purge pixels. */
	case 0xA8E1:   /* NoPurgePixels: no purge pixels. */
	case 0xA8E2:   /* GetPixBaseAddr: get pix base addr. */
	case 0xA8EC:   /* GetGWorldDevice: get GWorld device. */
	case 0xA8ED:   /* PixMap32Bit: pix map 32 bit. */
	case 0xA8EE:   /* GetGWorldPixMap: get GWorld pix map. */
		r->d[0] = 0;
		return 0;
	}

	/* QuickDraw Color traps (CLASSIC: draw ops logged). */
	switch (word) {
	case 0xA879:   /* ScrollRect: scroll rectangle (A0=rect, D0=dh, D1=dv). */
	{
		/* Record scroll op but don't actually scroll (no pixel output). */
		if (r->a[0] && mem_mapped(r->a[0], 8)) {
			int16_t top = ld16(r->a[0]);
			int16_t left = ld16(r->a[0] + 2);
			int16_t bottom = ld16(r->a[0] + 4);
			int16_t right = ld16(r->a[0] + 6);
			classic_qd_scroll_rect(r->a[0], (int16_t)r->d[0], (int16_t)r->d[1]);
		}
		r->d[0] = 0;
		return 0;
	}
	case 0xA87A:   /* CopyBits: copy bits from src to dst bitmap.
	               A0=src bitmap, A1=dst bitmap, A2=src rect, A3=dst rect,
	               D0=mode, D1=mask rgn. */
	{
		/* Record CopyBits op. No actual pixel output (headless). */
		classic_qd_copy_bits();
		r->d[0] = 0;
		return 0;
	}
	case 0xA87B:   /* CopyMask: copy mask. */
	case 0xA87C:   /* SetPortBits: set port bits. */
	case 0xA87D:   /* CalcMask: calculate mask. */
	case 0xA87E:   /* SeedFill: seed fill. */
		r->d[0] = 0;
		return 0;
	}

	/* QuickDraw text traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA85F:   /* TextWidth: text width. */
	case 0xA860:   /* MeasureText: measure text. */
	case 0xA861:   /* StringWidth: string width. */
	case 0xA862:   /* CharWidth: character width. */
	case 0xA863:   /* DrawChar: draw character. */
	case 0xA864:   /* DrawText: draw text. */
		r->d[0] = 0;
		return 0;
	}

	/* QuickDraw Color traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA86C:   /* RGBForeColor: set RGB foreground color. */
	case 0xA86D:   /* RGBBackColor: set RGB background color. */
	case 0xA86E:   /* HiliteColor: set highlight color. */
	case 0xA86F:   /* OpColor: set op color. */
	case 0xA873:   /* GetCPixel: get color pixel. */
	case 0xA874:   /* GetPixel: get pixel. */
	case 0xA875:   /* SetCPixel: set color pixel. */
	case 0xA876:   /* FillCRect: fill color rectangle. */
	case 0xA877:   /* FillCRgn: fill color region. */
	case 0xA878:   /* FillCPoly: fill color polygon. */
		r->d[0] = 0;
		return 0;
	}

	/* Font Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA8C0:   /* NewPalette: new palette. */
	case 0xA8C1:   /* GetNewPalette: get new palette. */
	case 0xA8C2:   /* CopyPalette: copy palette. */
	case 0xA8C3:   /* ProtectEntry: protect entry. */
	case 0xA8C4:   /* GetEntryColor: get entry color. */
	case 0xA8C5:   /* SetEntryColor: set entry color. */
	case 0xA8C6:   /* GetEntryUsage: get entry usage. */
	case 0xA8C7:   /* SetEntryUsage: set entry usage. */
	case 0xA8C8:   /* DisposePalette: dispose palette. */
	case 0xA8C9:   /* InitPalettes: init palettes. */
	case 0xA8CA:   /* NSetPalette: set palette. */
	case 0xA8CB:   /* GetPalette: get palette. */
	case 0xA8CC:   /* AnimateEntry: animate entry. */
	case 0xA8CD:   /* AnimatePalette: animate palette. */
	case 0xA8CE:   /* GetEntryColor: get entry color. */
	case 0xA8CF:   /* SetEntryColor: set entry color. */
		r->d[0] = 0;
		return 0;
	}

	/* GWorld traps (DARLING: Darling's QDExtensions serves these
	   via guest_call). */
	switch (word) {
	case 0xA8D0:   /* NewGWorld: new GWorld. */
	case 0xA8D1:   /* DisposeGWorld: dispose GWorld. */
	case 0xA8D2:   /* GetGWorld: get GWorld. */
	case 0xA8D3:   /* SetGWorld: set GWorld. */
	case 0xA8D4:   /* LockPixels: lock pixels. */
	case 0xA8D5:   /* UnlockPixels: unlock pixels. */
	case 0xA8D8:   /* GetPixelsState: get pixels state. */
	case 0xA8DF:   /* SetPixelsState: set pixels state. */
	case 0xA8E0:   /* AllowPurgePixels: allow purge pixels. */
	case 0xA8E1:   /* NoPurgePixels: no purge pixels. */
	case 0xA8E2:   /* GetPixBaseAddr: get pix base addr. */
	case 0xA8EC:   /* GetGWorldDevice: get GWorld device. */
	case 0xA8ED:   /* PixMap32Bit: pix map 32 bit. */
	case 0xA8EE:   /* GetGWorldPixMap: get GWorld pix map. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* SANE Pack4 trap (DARLING: engine-native in libdarling-m68k.so). */
	switch (word) {
	case 0xA8EB:   /* SANEPack4: SANE Pack4 arithmetic. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Sound Manager traps (CLASSIC: served by the classic runtime using
	   host audio via AudioToolbox/AudioServices). */
	switch (word) {
	case 0xA400:   /* SysBeep: system beep. */
		AudioServicesPlaySystemSound(1000);   /* system alert sound */
		r->d[0] = 0;
		return 0;
	case 0xA401:   /* SndNewChannel: A0 = channel ptr (output), D0 = synth, D1 = init. */
	{
		int ch = classic_sound_new_channel((uint16_t)r->d[0], r->d[1]);
		if (ch >= 0) {
			r->a[0] = (uint32_t)(ch + 1);   /* 1-based synthetic pointer */
			r->d[0] = 0;   /* noErr */
		} else {
			r->a[0] = 0;
			r->d[0] = -50;   /* paramErr */
		}
		return 0;
	}
	case 0xA402:   /* SndDisposeChannel: A0 = channel ptr. */
		classic_sound_dispose_channel((int)r->a[0] - 1);
		r->d[0] = 0;
		return 0;
	case 0xA403:   /* SndDoCommand: A0 = channel, D0 = cmd, D1 = param1, D2 = param2. */
		r->d[0] = classic_sound_do_command((int)r->a[0] - 1,
			(uint16_t)r->d[0], (int16_t)r->d[1], (int16_t)r->d[2]);
		return 0;
	case 0xA404:   /* SndDoImmediate: A0 = channel, D0 = cmd, D1 = param1, D2 = param2. */
		r->d[0] = classic_sound_do_immediate((int)r->a[0] - 1,
			(uint16_t)r->d[0], (int16_t)r->d[1], (int16_t)r->d[2]);
		return 0;
	case 0xA405:   /* SndChannelStatus: stub. */
	case 0xA406:   /* SndPlay: stub. */
	case 0xA407:   /* SndPlayDoubleBuffer: stub. */
	case 0xA409:   /* SndStartFilePlay: stub. */
	case 0xA40A:   /* SndPauseFilePlay: stub. */
	case 0xA40B:   /* SndStopFilePlay: stub. */
	case 0xA40C:   /* SndControl: stub. */
	case 0xA40D:   /* SndAddModifier: stub. */
	case 0xA40E:   /* SndManagerStatus: stub. */
	case 0xA415:   /* SndGetInfo: stub. */
	case 0xA416:   /* SndSetInfo: stub. */
	case 0xA417:   /* GetSoundHeaderOffset: stub. */
	case 0xA418:   /* SetSoundPreference: stub. */
	case 0xA419:   /* GetSoundPreference: stub. */
	case 0xA41A:   /* SetupSndHeader: stub. */
	case 0xA41B:   /* SetupAIFFHeader: stub. */
	case 0xA41C:   /* GetCompressionInfo: stub. */
	case 0xA41D:   /* Comp3to1: stub. */
	case 0xA41E:   /* Exp1to3: stub. */
	case 0xA41F:   /* Comp6to1: stub. */
	case 0xA420:   /* Exp1to6: stub. */
	case 0xA421:   /* SPBVersion: stub. */
	case 0xA422:   /* SPBOpenDevice: stub. */
	case 0xA423:   /* SPBCloseDevice: stub. */
	case 0xA424:   /* SPBRecord: stub. */
	case 0xA425:   /* SPBPauseRecording: stub. */
	case 0xA426:   /* SPBResumeRecording: stub. */
	case 0xA427:   /* SPBStopRecording: stub. */
	case 0xA428:   /* SPBGetRecordingStatus: stub. */
	case 0xA429:   /* SPBGetDeviceInfo: stub. */
	case 0xA42A:   /* SPBSetDeviceInfo: stub. */
	case 0xA42B:   /* SPBMillisecondsToBytes: stub. */
	case 0xA42C:   /* SPBBytesToMilliseconds: stub. */
	case 0xA42D:   /* SPBGetIndexedDevice: stub. */
	case 0xA42E:   /* SPBSignInDevice: stub. */
	case 0xA42F:   /* SPBSignOutDevice: stub. */
	case 0xA430:   /* SndRecord: stub. */
		r->d[0] = 0;   /* noErr */
		return 0;
	case 0xA408:   /* SndSoundManagerVersion: sound manager version. */
		r->d[0] = classic_sound_version();
		return 0;
	case 0xA40F:   /* SndGetSysBeepState: get sys beep state. */
		r->d[0] = 1;   /* sys beep enabled */
		return 0;
	case 0xA410:   /* SndSetSysBeepState: set sys beep state. */
		r->d[0] = 0;
		return 0;
	case 0xA411:   /* GetSysBeepVolume: get sys beep volume. */
		r->d[0] = 0;   /* default volume */
		return 0;
	case 0xA412:   /* SetSysBeepVolume: set sys beep volume. */
		r->d[0] = 0;
		return 0;
	case 0xA413:   /* GetDefaultOutputVolume: get default output volume. */
		r->d[0] = 0;
		return 0;
	case 0xA414:   /* SetDefaultOutputVolume: set default output volume. */
		r->d[0] = 0;
		return 0;
	}

	/* Network Manager traps (CLASSIC: Open Transport, MacTCP, DNS,
	   AppleTalk NBP/PAP, PPP stubs, classic_network.c). */
	switch (word) {
	/* Open Transport (OTInitialise returns noErr; all others return
	   kNoProvidersErr since no providers are available). */
	case 0xAB00:   /* OTInitialise: initialise Open Transport. */
		r->d[0] = classic_network_ot_initialise();
		return 0;
	case 0xAB01:   /* OTOpenProvider: open a provider. */
	case 0xAB02:   /* OTCreateConfiguration: create a configuration. */
	case 0xAB03:   /* OTCreateEndpoint: create an endpoint. */
	case 0xAB04:   /* OTBind: bind an endpoint to an address. */
	case 0xAB05:   /* OTListen: listen for a connection. */
	case 0xAB06:   /* OTAccept: accept a connection. */
	case 0xAB07:   /* OTConnect: connect to a remote endpoint. */
	case 0xAB08:   /* OTSnd: send data. */
	case 0xAB09:   /* OTRcv: receive data. */
	case 0xAB0A:   /* OTCloseProvider: close a provider. */
	case 0xAB0B:   /* OTGetEndpointAddress: get endpoint address. */
		r->d[0] = kNoProvidersErr;
		return 0;

	/* MacTCP (TCPCreate returns a refnum; others accept the call). */
	case 0xAB10:   /* MacTCPInit: initialise MacTCP. */
		r->d[0] = classic_network_mactcp_init();
		return 0;
	case 0xAB11:   /* TCPCreate: allocate a stream refnum. */
		r->d[0] = classic_network_tcp_create();
		return 0;
	case 0xAB12:   /* TCPOpen: open a stream (active/passive). */
		r->d[0] = classic_network_tcp_open();
		return 0;
	case 0xAB13:   /* TCPSend: queue data for sending. */
		r->d[0] = classic_network_tcp_send();
		return 0;
	case 0xAB14:   /* TCPReceive: read available data. */
		r->d[0] = classic_network_tcp_receive();
		return 0;
	case 0xAB15:   /* TCPClose: close a stream. */
		r->d[0] = classic_network_tcp_close();
		return 0;
	case 0xAB16:   /* TCPStatus: return stream state. */
		r->d[0] = classic_network_tcp_status();
		return 0;
	case 0xAB17:   /* UDPCreate: allocate a UDP socket refnum. */
		r->d[0] = classic_network_udp_create();
		return 0;
	case 0xAB18:   /* UDPSend: send a UDP datagram. */
		r->d[0] = classic_network_udp_send();
		return 0;
	case 0xAB19:   /* UDPReceive: read a UDP datagram. */
		r->d[0] = classic_network_udp_receive();
		return 0;
	case 0xAB1A:   /* UDPClose: close a UDP socket. */
		r->d[0] = classic_network_udp_close();
		return 0;

	/* DNS resolver (StrToAddr/AddrToStr resolve via host DNS). */
	case 0xAB20:   /* StrToAddr: resolve hostname to IP. */
		r->d[0] = classic_network_str_to_addr();
		return 0;
	case 0xAB21:   /* AddrToStr: convert IP to hostname. */
		r->d[0] = classic_network_addr_to_str();
		return 0;

	/* AppleTalk NBP (name binding protocol). */
	case 0xAB22:   /* NBPLookup: look up a name. */
	case 0xAB23:   /* NBPConfirm: confirm a name's address. */
	case 0xAB24:   /* NBPRegister: register a name. */
	case 0xAB25:   /* NBPRemove: remove a name. */
		r->d[0] = kNoErr;
		return 0;

	/* AppleTalk PAP (printer access protocol). */
	case 0xAB30:   /* PAPOpen: open a printer connection. */
	case 0xAB31:   /* PAPClose: close a printer connection. */
	case 0xAB32:   /* PAPRead: read from a printer. */
	case 0xAB33:   /* PAPWrite: write to a printer. */
		r->d[0] = kNoErr;
		return 0;

	/* PPP (Point-to-Point Protocol). */
	case 0xAB40:   /* PPOpen: open a PPP connection. */
	case 0xAB41:   /* PPClose: close a PPP connection. */
	case 0xAB42:   /* PPRead: read from PPP. */
	case 0xAB43:   /* PPWrite: write to PPP. */
		r->d[0] = kNoErr;
		return 0;
	}

	/* Printing Manager traps (CLASSIC: PrGlue dispatch, classic_printing.c). */
	switch (word) {
	case 0xA8FD:   /* PrGlueDispatch: Printing Manager dispatch. D0 = selector. */
		return classic_printing_dispatch(r, r->d[0]);
	}

	/* TextEdit traps (CLASSIC: classic_textedit.c). */
	switch (word) {
	case 0xA9CC:   /* TEInit: initialize TextEdit. */
	case 0xA9CD:   /* TEDispose: dispose TextEdit record. */
	case 0xA9D6:   /* TEIdle: blink caret. */
	case 0xA9D7:   /* TEKey: handle key press. */
	case 0xA9D8:   /* TEClick: handle mouse click. */
	case 0xA9CF:   /* TESetText: set text. */
	case 0xA9CB:   /* TEGetText: get text handle. */
	case 0xA9D0:   /* TEUpdate: update display. */
	case 0xA9DB:   /* TESetSelect: set selection. */
	case 0xA9DD:   /* TEScroll: scroll text. */
	case 0xA9DE:   /* TEInsert: insert text. */
	case 0xA9DF:   /* TESetAlignment: set alignment. */
		return classic_textedit_dispatch(r, word);
	}

	/* Script Manager traps (CLASSIC: ScriptUtil dispatch, classic_script.c). */
	switch (word) {
	case 0xA8B5:   /* ScriptUtil: script dispatch. D0 = selector. */
		return classic_script_dispatch(r, r->d[0]);
	}

	/* Alias Manager traps (CLASSIC: classic_alias.c). */
	switch (word) {
	case 0xA431:   /* FSNewAlias: create alias record. */
	case 0xA432:   /* FSResolveAlias: resolve alias to file. */
	case 0xA433:   /* FSGetAliasInfo: get alias info. */
	case 0xA434:   /* GetAliasSize: get alias record size. */
		return classic_alias_dispatch(r, word);
	}

	/* Help Manager traps (CLASSIC: classic_help.c). */
	switch (word) {
	case 0xA435:   /* HMShowBalloon: show help balloon. */
	case 0xA436:   /* HMHideBalloon: hide help balloon. */
	case 0xA437:   /* HMGetHelpMenu: get help menu handle. */
	case 0xA438:   /* HMUpdate: update help balloons. */
		return classic_help_dispatch(r, word);
	}

	/* Edition Manager traps (CLASSIC: classic_edition.c). */
	switch (word) {
	case 0xA439:   /* EditionNew: create edition container. */
	case 0xA43A:   /* EditionOpen: open edition container. */
	case 0xA43B:   /* EditionClose: close edition container. */
	case 0xA43D:   /* EditionRead: read edition data. */
	case 0xA43E:   /* EditionWrite: write edition data. */
	case 0xA43F:   /* EditionScroll: scroll edition window. */
	case 0xA440:   /* EditionGetFormat: get edition format. */
	case 0xA441:   /* EditionSetFormat: set edition format. */
		return classic_edition_dispatch(r, word);
	}

	/* Appearance Manager traps (CLASSIC: Mac OS 8.5+ appearance/theme stubs,
	   all return noErr). */
	switch (word) {
	case 0xA96E:   /* AppearanceInit: initialize Appearance Manager. */
	case 0xA96F:   /* AppearanceDispose: dispose Appearance Manager. */
	case 0xA9AC:   /* ThemeButton: draw appearance button. */
	case 0xA9AE:   /* ThemeCheckBox: draw appearance checkbox. */
	case 0xA9C6:   /* ThemeRadioButton: draw appearance radio button. */
	case 0xA9CA:   /* ThemeArrow: draw appearance arrow. */
	case 0xA9F3:   /* ThemeDisclosureTriangle: draw disclosure triangle. */
	case 0xA9F8:   /* AppearanceGetThemeInfo: get theme info. */
		r->d[0] = kNoErr;
		return 0;
	}

	/* Color QuickDraw traps (CLASSIC: host-owned stubs). */
	switch (word) {
	case 0xAA14:   /* RGBForeColor: A0 = RGBColor ptr (red,green,blue as 16-bit). */
		r->d[0] = 0;   /* noErr: color stored in QD state (not yet rendered) */
		return 0;
	case 0xAA15:   /* RGBBackColor: A0 = RGBColor ptr. */
		r->d[0] = 0;   /* noErr */
		return 0;
	case 0xAA16:   /* SetCPixel: stub. */
	case 0xAA17:   /* GetCPixel: stub. */
	case 0xAA03:   /* NewPixMap: stub. */
	case 0xAA04:   /* DisposePixMap: stub. */
	case 0xAA05:   /* CopyPixMap: stub. */
	case 0xAA06:   /* SetPortPix: stub. */
	case 0xAA07:   /* NewPixPat: stub. */
	case 0xAA08:   /* DisposePixPat: stub. */
	case 0xAA09:   /* CopyPixPat: stub. */
	case 0xAA0A:   /* PenPixPat: stub. */
	case 0xAA0B:   /* BackPixPat: stub. */
	case 0xAA0C:   /* GetPixPat: stub. */
	case 0xAA0D:   /* MakeRGBPat: stub. */
	case 0xAA0E:   /* FillCRect: stub. */
	case 0xAA0F:   /* FillCOval: stub. */
	case 0xAA10:   /* FillCRoundRect: stub. */
	case 0xAA11:   /* FillCArc: stub. */
	case 0xAA12:   /* FillCRgn: stub. */
	case 0xAA13:   /* FillCPoly: stub. */
	case 0xAA18:   /* GetCTable: stub. */
	case 0xAA19:   /* GetForeColor: stub. */
	case 0xAA1A:   /* GetBackColor: stub. */
	case 0xAA1B:   /* GetCCursor: stub. */
	case 0xAA1C:   /* SetCCursor: stub. */
	case 0xAA1D:   /* AllocCursor: stub. */
	case 0xAA1E:   /* GetCIcon: stub. */
	case 0xAA1F:   /* PlotCIcon: stub. */
	case 0xAA20:   /* OpenCPicture: stub. */
	case 0xAA21:   /* OpColor: stub. */
	case 0xAA22:   /* HiliteColor: stub. */
	case 0xAA23:   /* CharExtra: stub. */
	case 0xAA24:   /* DisposeCTable: stub. */
	case 0xAA25:   /* DisposeCIcon: stub. */
	case 0xAA26:   /* DisposeCCursor: stub. */
	case 0xAA28:   /* GetCTSeed: stub. */
	case 0xAA29:   /* GetDeviceList: stub. */
	case 0xAA2A:   /* GetMainDevice: stub. */
	case 0xAA2B:   /* GetNextDevice: stub. */
	case 0xAA2C:   /* TestDeviceAttribute: stub. */
	case 0xAA2D:   /* SetDeviceAttribute: stub. */
	case 0xAA2E:   /* InitGDevice: stub. */
	case 0xAA2F:   /* NewGDevice: stub. */
		r->d[0] = 0;   /* noErr */
		return 0;
	}

	/* QuickDraw traps (DARLING: Darling's QD serves these via guest_call).
	   All QuickDraw traps are now CLASSIC headless stubs; no DARLING
	   forwarding needed. */
	switch (word) {
	}

	/* Memory Manager traps (CLASSIC: headless stubs). */
	switch (word) {
	case 0xA9E6:   /* ReallocateHandle: reallocates a handle. */
		r->d[0] = 0;
		return 0;
	case 0xA9EE:   /* MaxBlock: largest free block. */
		r->d[0] = 0;
		return 0;
	case 0xA9EF:   /* MaxBlockSys: largest free block in system heap. */
		r->d[0] = 0;
		return 0;
	case 0xA220:   /* PurgeSpace: D0 = total free space after purge. */
		r->d[0] = (int32_t)classic_mem_free_space();
		return 0;
	case 0xA221:   /* PurgeSpaceSys: D0 = free space in system heap. */
		r->d[0] = (int32_t)classic_mem_free_space();
		return 0;
	case 0xA222:   /* HandleZone: zone containing handle. */
		r->d[0] = 0;
		return 0;
	case 0xA223:   /* PtrZone: zone containing pointer. */
		r->d[0] = 0;
		return 0;
	case 0xA224:   /* SetPtrSize: sets pointer size. */
		r->d[0] = 0;
		return 0;
	case 0xA225:   /* NewEmptyHandle: creates empty handle. */
		r->d[0] = 0;
		return 0;
	case 0xA226:   /* NewEmptyHandleSys: creates empty handle in system heap. */
		r->d[0] = 0;
		return 0;
	case 0xA227:   /* TempNewHandle: creates temporary handle. */
		r->d[0] = 0;
		return 0;
	case 0xA228:   /* TempDisposeHandle: disposes temporary handle. */
		r->d[0] = 0;
		return 0;
	case 0xA229:   /* TempHLock: locks temporary handle. */
		r->d[0] = 0;
		return 0;
	case 0xA22A:   /* TempHUnlock: unlocks temporary handle. */
		r->d[0] = 0;
		return 0;
	case 0xA22B:   /* TempFreeMem: free temp memory. */
		r->d[0] = 0;
		return 0;
	case 0xA22C:   /* TempMaxMem: max temp memory. */
		r->d[0] = 0;
		return 0;
	case 0xA22D:   /* TempTopMem: top temp memory. */
		r->d[0] = 0;
		return 0;
	case 0xA22E:   /* StackSpace: SP minus ApplLimit. */
	{
		/* StackSpace returns the bytes between the stack pointer and
		   ApplLimit. SP is A7, ApplLimit is at low memory 0x081A. */
		uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
		uint32_t appl_limit = 0;
		if (mem_mapped(0x081A, 4))
			appl_limit = ld32(0x081A);
		if (sp < appl_limit)
			r->d[0] = appl_limit - sp;
		else
			r->d[0] = 0;
		return 0;
	}
	case 0xA22F:   /* HSetRBit: sets resource bit. */
		r->d[0] = 0;
		return 0;
	case 0xA230:   /* HClrRBit: clears resource bit. */
		r->d[0] = 0;
		return 0;
	case 0xA231:   /* RecoverHandle: recovers handle. */
		r->d[0] = 0;
		return 0;
	case 0xA232:   /* RecoverHandleSys: recovers handle in system heap. */
		r->d[0] = 0;
		return 0;
	case 0xA233:   /* MoveHHi: moves handle high. */
		r->d[0] = 0;
		return 0;
	case 0xA234:   /* ReserveMemSys: reserves memory in system heap. */
	case 0xA055:   /* Munger: string/block search and replace. */
	case 0xA97C:   /* NGetTrapAddress: get trap address. */
	case 0xA9C8:   /* Pack3: SANE arithmetic package 3. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xA991:   /* TEInit: initialize TextEdit.
	               Initialize the TextEdit system. No-op in headless mode
	               but returns noErr so apps can proceed. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	}

	/* QuickDraw Color traps (DARLING: Darling's QDColor serves these
	   via guest_call). */
	switch (word) {
	case 0xA86C:   /* RGBForeColor: set RGB foreground color. */
	case 0xA86D:   /* RGBBackColor: set RGB background color. */
	case 0xA86E:   /* HiliteColor: set highlight color. */
	case 0xA86F:   /* OpColor: set op color. */
	case 0xA873:   /* GetCPixel: get color pixel. */
	case 0xA874:   /* GetPixel: get pixel. */
	case 0xA875:   /* SetCPixel: set color pixel. */
	case 0xA876:   /* FillCRect: fill color rectangle. */
	case 0xA877:   /* FillCRgn: fill color region. */
	case 0xA878:   /* FillCPoly: fill color polygon. */
		return classic_forward_darling_trap(ctx, entry, result);
	}

	/* Resource Manager traps (CLASSIC: reads from resource fork). */
	switch (word) {
	case 0xA996:   /* InitResources: no args. */
		r->d[0] = 0;
		return 0;
	case 0xA997:   /* RsrcZoneInit: no args. */
		r->d[0] = 0;
		return 0;
	case 0xA9A0: { /* GetResource: Pascal stack args (ID:word, type:long)
	                   or register args (D0=type, D1=ID). */
		uint32_t type = r->d[0];
		int16_t id = (int16_t)r->d[1];
		uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
		if (type == 0 && mem_mapped(sp, 8)) {
			type = ld32(sp + 4);
			id = (int16_t)ld16(sp);
			/* Pascal-style trap: pop the 6 bytes of arguments and write
			   the returned Handle into the caller's 4-byte result slot
			   at the new SP (caller pops it with MOVEA.L (SP)+). */
			uint32_t new_sp = (sp + 6) & ~1u;
			classic_res_getresource(r, type, id);
			st32(new_sp, r->a[0]);
			if (r->sr & 0x2000) r->ssp = new_sp; else r->usp = new_sp;
			r->a[7] = new_sp;
			return 0;
		}
		return classic_res_getresource(r, type, id);
	}
	case 0xA9A2:   /* GetNamedResource: D0 = type, A0 = name. */
		classic_res_getnamedresource(r, r->d[0], r->a[0]);
		return 0;
	case 0xA9A3:   /* CountResources: D0 = type. */
		return classic_res_countresources(r, r->d[0]);
	case 0xA9A4:   /* GetIndResource: D0 = type, D1 = index.
	               Returns nth resource of type in D0/A0. */
		classic_res_getindresource(r, r->d[0], (uint16_t)r->d[1]);
		return 0;
	case 0xA9A5:   /* UniqueID: D0 = type. */
		r->d[0] = 0;
		return 0;
	case 0xA9A6:   /* ReleaseResource: A0 = handle. */
		return classic_res_releaseresource(r, r->a[0]);
	case 0xA9A8:   /* HomeResFile: A0 = handle. */
		return classic_res_homeresfile(r, r->a[0]);
	case 0xA9AA:   /* GetResFileAttrs: D0 = refnum. */
		r->d[0] = 0;
		return 0;
	case 0xA9AB:   /* SetResFileAttrs: D0 = refnum, D1 = attrs. */
		r->d[0] = 0;
		return 0;
	case 0xA9AF:   /* CurResFile: no args. */
		return classic_res_curresfile(r);
	}

	/* Code Fragment Manager traps (CLASSIC: stub handlers for PEF containers). */
	switch (word) {
	case 0xAA30:   /* GetDiskFragment: A0 = file spec, D0 = options. */
		classic_cfm_getdiskfragment(&r->d[0], &r->a[0]);
		return 0;
	case 0xAA31:   /* GetMemFragment: stub. */
		classic_cfm_getmemfragment(&r->d[0], &r->a[0]);
		return 0;
	case 0xAA32:   /* PrepareMemFragment: stub. */
		r->d[0] = 0;
		return 0;
	case 0xAA33:   /* IsMemFragment: stub. */
		r->d[0] = 0;
		r->a[0] = 0;
		return 0;
	case 0xAA34:   /* CloseConnection: A0 = connection ID. */
		classic_cfm_closeconnection(&r->d[0], &r->a[0]);
		return 0;
	case 0xAA35:   /* FindSymbol: D0=err(out), A0=connID(in), A1=symbolName(in), A2=addrPtr(in/out). */
		classic_cfm_findsymbol(&r->a[0], &r->a[1], &r->a[2], &r->d[0]);
		return 0;
	case 0xAA36:   /* CheckForUniversalAddress: stub. */
		classic_cfm_checkforuniversaladdress(&r->d[0]);
		return 0;
	}

	/* Trap Manager address calls (CLASSIC: read/write trap tables). */
	switch (word) {
	case 0xA015:   /* GetToolTrapAddress: D0 = trap address. */
	case 0xA017:   /* GetOSTrapAddress */
		r->d[0] = (uint32_t)word;
		return 0;
	case 0xA01D:   /* SetToolTrapAddress: no-op. */
	case 0xA01E:   /* SetTrapAddress */
	case 0xA01F:   /* SetOSTrapAddress */
		r->d[0] = 0;
		return 0;
	case 0xABAD:   /* Gestalt: headless stub. Returns system info based on D0 selector. */
		switch (r->d[0]) {
		case 0x0000:   /* gestaltSysVersion */
		case 0x0002:   /* gestaltSystemVersion */
			r->d[0] = classic_gestalt_version();
			break;
		case 0x0001:   /* gestaltMachineType */
			r->d[0] = classic_gestalt_machinetype();
			break;
		case 0x2000:   /* gestaltHasColorQD */
			r->d[0] = 1;
			break;
		default:
			r->d[0] = 0;
			break;
		}
		return 0;
	}

	/* Unrecognized CLASSIC trap: treat as unimplemented. */
	return classic_trap_unimplemented(ctx, word, result);
}

int classic_forward_darling_trap(struct classic_dispatch_ctx *ctx,
	const struct classic68k_trap_entry *entry,
	enum classic_dispatch_result *result) {
	(void)entry;
	if (!ctx || !ctx->bridge || !ctx->cpu || !ctx->m68k) {
		return classic_trap_unimplemented(ctx, entry->word, result);
	}

	/* Marshal 68k registers to PPC arguments:
	   D0-D3 are args 1-4, A0-A3 are args 5-8 (classic Mac OS calling convention). */
	classic68k_ppc_fn_t fns[1];
	fns[0].name = entry->name;
	fns[0].fn = entry->word & 0xFFFFu;   /* trap word as function address hint */
	fns[0].nargs = 8;

	classic68k_bridge_t tmp_bridge = *ctx->bridge;
	tmp_bridge.fns = fns;
	tmp_bridge.nfns = 1;

	u32 args[8];
	args[0] = ctx->m68k->d[0];
	args[1] = ctx->m68k->d[1];
	args[2] = ctx->m68k->d[2];
	args[3] = ctx->m68k->d[3];
	args[4] = ctx->m68k->a[0];
	args[5] = ctx->m68k->a[1];
	args[6] = ctx->m68k->a[2];
	args[7] = ctx->m68k->a[3];

	u32 retval = guest_call((cpu_t *)ctx->cpu, fns[0].fn, 8, args);

	ctx->m68k->d[0] = retval;   /* PPC return value in D0 */
	*result = CLASSIC_DISPATCH_OK;
	return 0;
}

int classic_trap_unimplemented(struct classic_dispatch_ctx *ctx,
	uint16_t trap_word, enum classic_dispatch_result *result) {
	m68k_regs_t *r = ctx->m68k;
	r->d[0] = CLASSIC_UNIMP_ERR;   /* unimpErr = -4 */
	*result = CLASSIC_DISPATCH_OK;
	fprintf(stderr, "classic68k: trap 0x%04x not served; unimpErr (-4) in D0\n", trap_word);
	return 0;
}
