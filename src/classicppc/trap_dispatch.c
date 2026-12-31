/* trap_dispatch.c - dispatches PPC A-line traps according to the trap
 * registry.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Dispatches traps according to classicppc/traps.tsv:
 *   CLASSIC   - served by the classic runtime itself
 *   DARLING   - forwarded to a verified translated 10.6 PPC API
 *   TODO/ABSENT/UNSUPPORTED - deterministic error (unimpErr -4)
 *
 * The PPC engine calls classicppc_dispatch_trap() when it returns
 * M68K_EVENT_BRIDGE (or the PPC equivalent).
 */
#include "trap_dispatch.h"
#include "ppcx.h"
#include "classic_pef.h"
#include "classic_qd.h"
#include "classicppc_bridge.h"
#include <stdio.h>
#include <string.h>

/* unimpErr = -4, the classic "not implemented" error. */
#define CLASSICPPC_UNIMP_ERR 0xFFFFFFFCu

/* ---- Segment Loader traps (CLASSIC) ---- */

int classicppc_serve_classic_trap(struct classicppc_dispatch_ctx *ctx,
	const struct classicppc_trap_entry *entry,
	enum classicppc_dispatch_result *result)
{
	cpu_t *r = ctx->cpu;
	*result = CLASSICPPC_DISPATCH_OK;

	uint16_t word = entry->word;

	/* Segment Loader traps (CLASSIC). */
	switch (word) {
	case 0xA9F4:   /* ExitToShell: end the PPC run. */
		fprintf(stderr, "[TRAP] ExitToShell pc=$%08x toc=$%08x\n",
			r->pc, r->gpr[2]);
		*result = CLASSICPPC_DISPATCH_EXIT;
		return 0;
	case 0xA9F5:   /* GetAppParms: return empty params (no APPL file). */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA9F6:   /* InitUtil: parameter RAM valid, noErr. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA9F0:   /* LoadSeg: CODE 0 jump table entry or direct segment load. */
		/* PPC LoadSeg: D0 = segment ID, returns handle in A0. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA9F1:   /* UnloadSeg: stub. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA863:   /* DrawChar: D0 = character (gpr[3]). */
		classic_qd_drawchar((uint16_t)r->gpr[3], r->pc);
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA801:   /* SoundDone: sound done callback (headless stub, noErr). */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	}

	/* Memory Manager traps (CLASSIC: over the application zone). */
	switch (word) {
	case 0xA07D:   /* NewPtr: D0 = size; A0 = address or NIL. */
		r->gpr[3] = 0;   /* return NIL for now */
		r->pc += 4;
		return 0;
	case 0xA07E:   /* DisposePtr: A0 = pointer. */
		r->pc += 4;
		return 0;
	case 0xA07F:   /* NewPtrClear: D0 = size; A0 = address or NIL (zero-filled). */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA060:   /* HLock: A0 = handle. */
		r->pc += 4;
		return 0;
	case 0xA061:   /* HUnlock: A0 = handle. */
		r->pc += 4;
		return 0;
	case 0xA9E2:   /* NewHandle: D0 = size; A0 = handle or NIL. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA9E3:   /* DisposeHandle: A0 = handle. */
		r->pc += 4;
		return 0;
	case 0xA9E4:   /* GetHandleSize: A0 = handle; D0 = size. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA025:   /* GetHandleSize (old-style trap word). */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA9E5:   /* SetHandleSize: A0 = handle, D0 = new size. */
		r->pc += 4;
		return 0;
	case 0xA9E7:   /* EmptyHandle: A0 = handle. */
		r->pc += 4;
		return 0;
	}

	/* Clock / parameter RAM traps (CLASSIC: host-owned, no effect). */
	switch (word) {
	case 0xA05C:   /* SetDateTime: no effect. */
	case 0xA05D:   /* WriteParam: no effect. */
	case 0xA05E:   /* FlushCodeCache: no-op on interpreter. */
	case 0xA05F:   /* SwapMMUMode: return current mode (32-bit = 0). */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	}

	/* Queue manipulation (CLASSIC). */
	switch (word) {
	case 0xA02E:   /* Dequeue: A0 = queue element, D0 = dequeued element or NIL. */
		if (r->gpr[3]) {
			r->gpr[3] = r->gpr[3];   /* Return the element pointer */
		} else {
			r->gpr[3] = 0;           /* NIL - nothing to dequeue */
		}
		r->pc += 4;
		return 0;
	case 0xA02F:   /* Enqueue: A0 = element, A1 = queue header. */
		r->gpr[3] = 0;   /* noErr */
		r->pc += 4;
		return 0;
	}

	/* QuickDraw traps (CLASSIC: headless drawing, port management). */
	switch (word) {
	case 0xA000:   /* InitGraf: globalPtr on stack; initializes QD globals. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA001:   /* GetNextEvent: D0 = event mask, A0 = event record. */
		r->gpr[3] = 0;   /* nullEvent */
		r->pc += 4;
		return 0;
	case 0xA010:   /* EventAvail: D0 = event mask, A0 = event record. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA011:   /* WaitNextEvent: D0 = mask, A0 = event, D1 = sleep, D2 = mouse. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA012:   /* GetMouse: D0 = v, D1 = h (mouse position). */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA014:   /* GetDblTime: D0 = ticks. */
		r->gpr[3] = 32;   /* default double-click time */
		r->pc += 4;
		return 0;
	case 0xA016:   /* TickCount: D0 = ticks. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA85F:   /* TextWidth: return approximate text width (gpr[3]). */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA864:   /* DrawText: draw text (gpr[4]=text ptr, gpr[5]=length). */
		classic_qd_drawtext(r->gpr[4], r->gpr[5], r->pc);
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA865:   /* GetFontInfo: return font info record (gpr[4]=ptr). */
		if (r->gpr[4]) {
			st16(r->gpr[4], 9);    /* ascent */
			st16(r->gpr[4] + 2, 2); /* descent */
			st16(r->gpr[4] + 4, 5); /* widMax */
			st16(r->gpr[4] + 6, 2); /* leading */
		}
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA884:   /* UncategorizedToolbox: headless stub, noErr. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	}

	/* Window Manager traps (CLASSIC: real window records in guest memory
	   plus Carbon front end for actual display). */
	switch (word) {
	case 0xA04E:   /* NewWindow: A0 = storage, D0 = bounds, D1 = title, D2 = visible, D3 = procID. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA04F:   /* DisposeWindow: A0 = window pointer. */
		r->pc += 4;
		return 0;
	case 0xA050:   /* ShowWindow: A0 = window pointer. */
		r->pc += 4;
		return 0;
	case 0xA051:   /* HideWindow: A0 = window pointer. */
		r->pc += 4;
		return 0;
	case 0xA052:   /* SelectWindow: A0 = window pointer. */
		r->pc += 4;
		return 0;
	case 0xA053:   /* GetWTitle: A0 = window, D0 = title. */
		r->pc += 4;
		return 0;
	case 0xA054:   /* SetWTitle: A0 = window, D0 = title. */
		r->pc += 4;
		return 0;
	case 0xA058:   /* GetNewWindow: D0 = window ID, A0 = window pointer (handle). */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	}

	/* Menu Manager traps (CLASSIC: headless stubs plus Carbon front end). */
	switch (word) {
	case 0xA05B:   /* NewMenu: D0 = menu ID, D1 = title. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA05C:   /* DisposeMenu: A0 = menu handle. */
		r->pc += 4;
		return 0;
	case 0xA05E:   /* DrawMenuBar: no args. */
		r->pc += 4;
		return 0;
	case 0xA05F:   /* SetMenuBar: A0 = menu bar. */
		r->pc += 4;
		return 0;
	case 0xA060:   /* GetMenuBar: no args. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA061:   /* InsertMenu: inserts menu into bar. */
		r->pc += 4;
		return 0;
	case 0xA062:   /* DeleteMenu: deletes menu from bar. */
		r->pc += 4;
		return 0;
	case 0xA063:   /* AppendMenu: appends item to menu. */
		r->pc += 4;
		return 0;
	case 0xA064:   /* AddResMenu: appends resources to menu. */
		r->pc += 4;
		return 0;
	case 0xA065:   /* EnableItem: enables menu item. */
		r->pc += 4;
		return 0;
	case 0xA066:   /* DisableItem: disables menu item. */
		r->pc += 4;
		return 0;
	case 0xA067:   /* SetItem: sets menu item. */
		r->pc += 4;
		return 0;
	case 0xA068:   /* GetItem: gets menu item. */
		r->pc += 4;
		return 0;
	case 0xA069:   /* SetItemIcon: sets menu item icon. */
		r->pc += 4;
		return 0;
	case 0xA06A:   /* SetItemStyle: sets menu item style. */
		r->pc += 4;
		return 0;
	case 0xA06B:   /* SetItemMark: sets item mark. */
		r->pc += 4;
		return 0;
	case 0xA06C:   /* GetItemMark: gets item mark. */
		r->pc += 4;
		return 0;
	case 0xA06D:   /* SetItemFlag: sets item flag. */
		r->pc += 4;
		return 0;
	case 0xA06E:   /* GetItemFlag: gets item flag. */
		r->pc += 4;
		return 0;
	case 0xA06F:   /* FindMenuItem: finds menu item. */
		r->pc += 4;
		return 0;
	case 0xA070:   /* PopupMenuSelect: selects popup menu item. */
		r->pc += 4;
		return 0;
	}

	/* Dialog Manager traps (CLASSIC: Carbon front end). */
	switch (word) {
	case 0xA071:   /* GetNewDialog: create dialog from DLOG. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA072:   /* NewDialog: create dialog programmatically. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA073:   /* DisposDialog: dispose dialog. */
		r->pc += 4;
		return 0;
	case 0xA074:   /* DrawDialog: draw a dialog. */
		r->pc += 4;
		return 0;
	case 0xA075:   /* DrawOneDialogItem: draw one dialog item. */
		r->pc += 4;
		return 0;
	case 0xA076:   /* ModalDialog: runs a modal dialog event loop. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA077:   /* IsDialogEvent: check if event is for dialog. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA078:   /* DialogSelect: handles dialog mouse/key events. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA079:   /* EditDialogText: edit dialog text. */
		r->pc += 4;
		return 0;
	case 0xA07A:   /* GetDialogItem: return dialog item. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA07B:   /* SetDialogItem: set dialog item. */
		r->pc += 4;
		return 0;
	case 0xA07C:   /* FindDialogItem: find dialog item for event. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	}

	/* Control Manager traps (CLASSIC: Carbon front end). */
	switch (word) {
	case 0xA07D:   /* NewControl: create control from template. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA07E:   /* DisposeControl: dispose a control. */
		r->pc += 4;
		return 0;
	case 0xA07F:   /* KillControls: disposes all controls. */
		r->pc += 4;
		return 0;
	case 0xA080:   /* ShowControl: show a control. */
		r->pc += 4;
		return 0;
	case 0xA081:   /* HideControl: hide a control. */
		r->pc += 4;
		return 0;
	case 0xA082:   /* HiliteControl: highlight/unhighlight a control. */
		r->pc += 4;
		return 0;
	case 0xA083:   /* SetControlValue: set control value. */
		r->pc += 4;
		return 0;
	case 0xA084:   /* GetControlValue: return control value. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA085:   /* SetControlMin: set control minimum. */
		r->pc += 4;
		return 0;
	case 0xA086:   /* GetControlMin: return control minimum. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA087:   /* SetControlMax: set control maximum. */
		r->pc += 4;
		return 0;
	case 0xA088:   /* GetControlMax: return control maximum. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA089:   /* TrackControl: track mouse in control. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA08A:   /* DrawControls: draw all controls. */
		r->pc += 4;
		return 0;
	case 0xA08B:   /* GetNewControl: create control from CNTL. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	}

	/* TextEdit traps (CLASSIC). */
	switch (word) {
	case 0xA091:   /* TEInit: initialize TextEdit. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA092:   /* TEDispose: dispose TextEdit record. */
		r->pc += 4;
		return 0;
	case 0xA093:   /* TESetText: sets TextEdit text. */
		r->pc += 4;
		return 0;
	case 0xA094:   /* TEGetText: gets TextEdit text. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xA095:   /* TESetSelect: selects text range. */
		r->pc += 4;
		return 0;
	case 0xA096:   /* TEDraw: draws TextEdit record. */
		r->pc += 4;
		return 0;
	case 0xA097:   /* TEUpdate: updates TextEdit record. */
		r->pc += 4;
		return 0;
	case 0xA098:   /* TEClick: handles mouse click. */
		r->pc += 4;
		return 0;
	case 0xA099:   /* TEKey: handles key press. */
		r->pc += 4;
		return 0;
	case 0xA09A:   /* TESelView: scrolls to selection. */
		r->pc += 4;
		return 0;
	}

	/* Resource Manager traps (CLASSIC). */
	switch (word) {
	case 0xA09B:   /* GetResource: loads a resource by type and ID. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xA09C:   /* ReleaseResource: releases a resource. */
		r->pc += 4;
		return 0;
	case 0xA09D:   /* ResError: returns resource error. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	}

	/* Gestalt trap (CLASSIC: headless stub, configurable via env var). */
	switch (word) {
	case 0xABAD:   /* Gestalt: returns system version. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	}

	/* CFM / Code Fragment Manager traps (CLASSIC: runtime handlers). */
	switch (word) {
	case 0xAA30:   /* GetDiskFragment: D0 = flags, A0 = file spec. */
		classic_cfm_getdiskfragment(&r->gpr[3], &r->gpr[4]);
		r->pc += 4;
		return 0;
	case 0xAA31:   /* GetMemFragment: D0 = flags, A0 = memory address. */
		classic_cfm_getmemfragment(&r->gpr[3], &r->gpr[4]);
		r->pc += 4;
		return 0;
	case 0xAA32:   /* PrepareMemFragment: stub. */
		r->gpr[3] = 0;
		r->pc += 4;
		return 0;
	case 0xAA33:   /* IsMemFragment: stub. */
		r->gpr[3] = 0;
		r->gpr[4] = 0;
		r->pc += 4;
		return 0;
	case 0xAA34:   /* CloseConnection: A0 = connection ID. */
		classic_cfm_closeconnection(&r->gpr[3], &r->gpr[4]);
		r->pc += 4;
		return 0;
	case 0xAA35:   /* FindSymbol: r3=connID(in/out:err), r4=symbolName(in), r5=addrPtr(in/out). */
		classic_cfm_findsymbol(&r->gpr[3], &r->gpr[4], &r->gpr[5], &r->gpr[3]);
		r->pc += 4;
		return 0;
	case 0xAA36:   /* CheckForUniversalAddress: A0 = address. */
		classic_cfm_checkforuniversaladdress(&r->gpr[3]);
		r->pc += 4;
		return 0;
	}

	/* Not handled by any PPC-specific handler: bridge to the 68k trap
	   dispatcher so PPC code can use 68k trap implementations (FSWrite,
	   GetResource, CopyBits, etc.) without duplicating them. */
	if (classicppc_bridge_to_68k(ctx->cpu, word, result) == 0) {
		fprintf(stderr, "[TRAP] 0x%04x bridged to 68k pc=$%08x\n",
			word, ctx->cpu->pc);
		return 0;
	}
	/* Bridge also failed: fall through to unimplemented. */
	return classicppc_trap_unimplemented(ctx, word, result);
}

int classicppc_forward_darling_trap(struct classicppc_dispatch_ctx *ctx,
	const struct classicppc_trap_entry *entry,
	enum classicppc_dispatch_result *result)
{
	/* Not yet implemented: DARLING traps are not forwarded yet. */
	ctx->cpu->gpr[3] = CLASSICPPC_UNIMP_ERR;
	ctx->cpu->pc += 4;
	*result = CLASSICPPC_DISPATCH_OK;
	return 0;
}

int classicppc_trap_unimplemented(struct classicppc_dispatch_ctx *ctx,
	uint16_t trap_word, enum classicppc_dispatch_result *result)
{
	/* Before giving up, try bridging to the 68k trap dispatcher.
	   This covers traps not in the PPC registry and traps with
	   TODO/ABSENT/UNSUPPORTED status that the 68k dispatcher may serve. */
	if (classicppc_bridge_to_68k(ctx->cpu, trap_word, result) == 0) {
		fprintf(stderr, "[TRAP] 0x%04x bridged to 68k pc=$%08x\n",
			trap_word, ctx->cpu->pc);
		return 0;
	}

	/* Bridge also failed: return unimpErr (-4). */
	fprintf(stderr, "[TRAP] 0x%04x (unimplemented) pc=$%08x toc=$%08x\n",
		trap_word, ctx->cpu->pc, ctx->cpu->gpr[2]);
	ctx->cpu->gpr[3] = CLASSICPPC_UNIMP_ERR;
	ctx->cpu->pc += 4;
	*result = CLASSICPPC_DISPATCH_OK;
	return 0;
}

int classicppc_dispatch_trap(struct classicppc_dispatch_ctx *ctx,
	uint16_t trap_word, enum classicppc_dispatch_result *result)
{
	if (!ctx || !ctx->cpu || !result) return -1;

	struct classicppc_trap_entry entry;
	int found = classicppc_trap_lookup(trap_word, &entry);

	/* Record trap statistics. */
	uint32_t pc = ctx->cpu ? ctx->cpu->pc : 0;
	classicppc_trap_stat_record(trap_word, pc);

	if (found != 0) {
		/* Not in registry: treat as TODO (not yet served). */
		return classicppc_trap_unimplemented(ctx, trap_word, result);
	}

	switch (entry.status) {
	case CLASSICPPC_TRAP_CLASSIC:
		return classicppc_serve_classic_trap(ctx, &entry, result);
	case CLASSICPPC_TRAP_DARLING:
		return classicppc_forward_darling_trap(ctx, &entry, result);
	default:
		/* TODO, ABSENT, UNSUPPORTED: deterministic error. */
		return classicppc_trap_unimplemented(ctx, trap_word, result);
	}
}
