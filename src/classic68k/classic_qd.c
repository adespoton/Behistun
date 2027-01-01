/* classic_qd.c - QuickDraw / Window Manager / Event Manager vertical slice
 * (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements functional headless QuickDraw, window, and event handling:
 *   - Window records are allocated in the application heap and linked into
 *     a window chain.  The front window pointer lives in low memory.
 *   - Drawing operations (DrawString/DrawText/DrawChar) are recorded in a
 *     headless log (no actual pixel output).
 *   - Events are posted to a guest-memory event queue and consumed by
 *     GetNextEvent/WaitNextEvent/EventAvail.
 *
 * All addresses are guest addresses (uint32 offsets into g_mem + a).
 */

#include "classic_qd.h"

#include "ppcx.h"   /* g_mem, st32/st16/st8, ld32/ld16/ld8, mem_mapped, mem_alloc */
#include "classic_mem.h" /* classic_mem_newhandle, classic_mem_disposhandle,
                            classic_mem_resolve_handle */
#include "lowmem.h"   /* classic_LMSetWMgrPort (or direct st32 to lowmem) */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Window records in guest memory. */

/* The window chain: array of window descriptors tracked by the runtime.
   Each entry maps a guest window pointer to its record's guest address. */
struct classic_qd_window {
	uint32_t guest_ptr;   /* guest address handed to the caller (windowPtr) */
	int in_use;           /* 1 if this slot is active */
	int visible;          /* visVisible flag */
	int highlighted;      /* highlight state */
	uint32_t rect_top, rect_left, rect_bottom, rect_right;
	uint8_t  title_len;   /* Pascal string length byte */
	char   title[256];    /* window title (null-terminated C string) */
};

/* Static window table. */
static struct classic_qd_window g_windows[CLASSIC_QD_MAX_WINDOWS];
static int g_qd_inited = 0;

/* Front window guest pointer (mirrors WMgrPort low-memory global). */
static uint32_t g_front_window = 0;

/* ------------------------------------------------------------------ */
/* QuickDraw pen and graphics state (stored in runtime memory). */

/* Default pen pattern: all black (0xFF x 8). */
static uint8_t g_pen_pat[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static struct classic_qd_pen_state g_pen = {
	0, 0,   /* loc_v, loc_h = (0,0) */
	1, 1,   /* size_v, size_h = (1,1) */
	0,      /* mode = srcOr */
	{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, /* pat = all black */
	1       /* visible = 1 */
};

static struct classic_qd_graf_state g_graf = {
	0,   /* fg_color = black */
	1,   /* bg_color = white */
	0,   /* txt_font = system font */
	0,   /* txt_size = 0 (system) */
	0,   /* txt_face = plain */
	0,   /* txt_mode = srcOr */
	{0, 0, 32767, 32767}, /* clip_rect: full coordinate plane */
};

/* ------------------------------------------------------------------ */
/* Event queue in guest memory. */

/* Simple circular event queue stored in guest memory.  Each event record
   is EVT_RECORD_SIZE (16) bytes.  We store the queue base and head/tail
   indices in static state (guest memory addresses are allocated once). */
#define CLASSIC_QD_MAX_EVENTS 64
static uint32_t g_event_queue_base = 0;  /* guest address of event buffer */
static uint32_t g_event_head = 0;        /* index of next event to consume */
static uint32_t g_event_tail = 0;        /* index of next free slot */
static uint32_t g_event_count = 0;       /* number of events in queue */
static int g_event_queue_allocated = 0;

/* Tick counter (simple incrementing counter). */
static uint32_t g_ticks = 0;

/* ------------------------------------------------------------------ */
/* Drawing log (headless). */

struct classic_qd_draw_op g_draw_ops[CLASSIC_QD_MAX_DRAW_OPS];
static uint32_t g_n_draw_ops = 0;

/* ------------------------------------------------------------------ */
/* Helpers. */

static int qd_window_slot_by_ptr(uint32_t ptr) {
	for (int i = 0; i < CLASSIC_QD_MAX_WINDOWS; i++) {
		if (g_windows[i].in_use && g_windows[i].guest_ptr == ptr) return i;
	}
	return -1;
}

static int qd_window_free_slot(void) {
	for (int i = 0; i < CLASSIC_QD_MAX_WINDOWS; i++) {
		if (!g_windows[i].in_use) return i;
	}
	return -1;
}

/* Write a 16-bit big-endian value to low memory. */
static void qd_lm_st16(uint32_t off, uint16_t v) {
	if (mem_mapped(off, 2)) st16(off, v);
}

/* Write a 32-bit big-endian value to low memory. */
static void qd_lm_st32(uint32_t off, uint32_t v) {
	if (mem_mapped(off, 4)) st32(off, v);
}

/* Read a 16-bit big-endian value from low memory. */
static uint16_t qd_lm_ld16(uint32_t off) {
	if (mem_mapped(off, 2)) return ld16(off);
	return 0;
}

/* Read a 32-bit big-endian value from low memory. */
static uint32_t qd_lm_ld32(uint32_t off) {
	if (mem_mapped(off, 4)) return ld32(off);
	return 0;
}

/* Allocate event queue buffer in guest memory if not already allocated. */
static int qd_ensure_event_queue(void) {
	if (g_event_queue_allocated) return 0;
	if (!mem_mapped(0x00200000u, CLASSIC_QD_MAX_EVENTS * EVT_RECORD_SIZE)) {
		if (mem_alloc(0x00200000u, CLASSIC_QD_MAX_EVENTS * EVT_RECORD_SIZE,
			MEM_FIXED) != 0x00200000u) return -1;
	}
	g_event_queue_base = 0x00200000u;
	g_event_queue_allocated = 1;
	return 0;
}

/* Post an event into the guest event queue. */
static int qd_queue_event(uint16_t what, uint32_t message, uint32_t when,
	uint32_t where, uint16_t modifiers) {
	if (!g_event_queue_allocated && qd_ensure_event_queue() != 0) return -1;
	if (g_event_count >= CLASSIC_QD_MAX_EVENTS) return -1;
	uint32_t slot = g_event_queue_base + g_event_tail * EVT_RECORD_SIZE;
	st16(slot + EVT_WHAT, what);
	st32(slot + EVT_MESSAGE, message);
	st32(slot + EVT_WHEN, when);
	st32(slot + EVT_WHERE, where);
	st16(slot + EVT_MODIFIERS, modifiers);
	g_event_tail = (g_event_tail + 1) % CLASSIC_QD_MAX_EVENTS;
	g_event_count++;
	return 0;
}

/* Consume the next event from the queue, copying it to guest memory at
   `event_ptr`.  Returns 0 if an event was copied, 1 if the queue is empty
   (caller should fabricate a nullEvent). */
static int qd_dequeue_event(uint32_t event_ptr) {
	if (g_event_count == 0) return 1;
	uint32_t slot = g_event_queue_base + g_event_head * EVT_RECORD_SIZE;
	uint16_t what = ld16(slot + EVT_WHAT);
	uint32_t message = ld32(slot + EVT_MESSAGE);
	uint32_t when = ld32(slot + EVT_WHEN);
	uint32_t where = ld32(slot + EVT_WHERE);
	uint16_t modifiers = ld16(slot + EVT_MODIFIERS);
	st16(event_ptr + EVT_WHAT, what);
	st32(event_ptr + EVT_MESSAGE, message);
	st32(event_ptr + EVT_WHEN, when);
	st32(event_ptr + EVT_WHERE, where);
	st16(event_ptr + EVT_MODIFIERS, modifiers);
	g_event_head = (g_event_head + 1) % CLASSIC_QD_MAX_EVENTS;
	g_event_count--;
	return 0;
}

/* ------------------------------------------------------------------ */
/* Initialization. */

int classic_qd_init(void) {
	if (g_qd_inited) return 0;
	memset(g_windows, 0, sizeof g_windows);
	g_front_window = 0;
	g_event_queue_base = 0;
	g_event_head = 0;
	g_event_tail = 0;
	g_event_count = 0;
	g_event_queue_allocated = 0;
	g_ticks = 0;
	g_n_draw_ops = 0;
	/* Reset pen state to defaults. */
	g_pen.loc_v = 0; g_pen.loc_h = 0;
	g_pen.size_v = 1; g_pen.size_h = 1;
	g_pen.mode = 0;
	memcpy(g_pen.pat, g_pen_pat, 8);
	g_pen.visible = 1;
	/* Reset graphics state to defaults. */
	g_graf.fg_color = 0;   /* black */
	g_graf.bg_color = 1;   /* white */
	g_graf.txt_font = 0;
	g_graf.txt_size = 0;
	g_graf.txt_face = 0;
	g_graf.txt_mode = 0;
	g_qd_inited = 1;
	return 0;
}

void classic_qd_shutdown(void) {
	memset(g_windows, 0, sizeof g_windows);
	g_front_window = 0;
	g_event_queue_base = 0;
	g_event_head = 0;
	g_event_tail = 0;
	g_event_count = 0;
	g_event_queue_allocated = 0;
	g_ticks = 0;
	g_n_draw_ops = 0;
	g_qd_inited = 0;
}

/* ------------------------------------------------------------------ */
/* Window Manager. */

int classic_qd_newwindow(uint32_t *a0_out, uint32_t *d0_out,
	uint32_t storage, uint32_t bounds_ptr, uint32_t title_ptr,
	uint32_t visible, uint32_t proc_id) {
	(void)proc_id;
	int slot = qd_window_free_slot();
	if (slot < 0) {
		*a0_out = 0;
		*d0_out = -1;   /* no more window slots */
		return 0;
	}

	/* Allocate the window record in the application heap (via handle). */
	m68k_regs_t dummy;
	memset(&dummy, 0, sizeof(dummy));
	dummy.d[0] = WIN_SIZE;
	if (classic_mem_newhandle(&dummy, WIN_SIZE) != 0) {
		*a0_out = 0;
		*d0_out = -1;   /* memFullErr */
		return 0;
	}
	uint32_t wr_handle = dummy.a[0];   /* master pointer (handle) */
	uint32_t wr_data;
	if (classic_mem_resolve_handle(wr_handle, &wr_data) != 0) {
		*a0_out = 0;
		*d0_out = -1;
		return 0;
	}
	/* The handle itself is what we hand to the caller as windowPtr. */
	uint32_t window_ptr = wr_handle;

	/* Fill in the window record. */
	if (bounds_ptr && mem_mapped(bounds_ptr, 8)) {
		/* bounds_ptr points to a Rect { top, left, bottom, right } */
		g_windows[slot].rect_top    = ld16(bounds_ptr + 0);
		g_windows[slot].rect_left   = ld16(bounds_ptr + 2);
		g_windows[slot].rect_bottom = ld16(bounds_ptr + 4);
		g_windows[slot].rect_right  = ld16(bounds_ptr + 6);
		st16(wr_data + WIN_RECT_TOP,    g_windows[slot].rect_top);
		st16(wr_data + WIN_RECT_LEFT,   g_windows[slot].rect_left);
		st16(wr_data + WIN_RECT_BOTTOM, g_windows[slot].rect_bottom);
		st16(wr_data + WIN_RECT_RIGHT,  g_windows[slot].rect_right);
	}

	/* Copy title (Pascal string). */
	if (title_ptr && mem_mapped(title_ptr, 1)) {
		g_windows[slot].title_len = ld8(title_ptr);
		if (g_windows[slot].title_len > 255) g_windows[slot].title_len = 255;
		if (mem_mapped(title_ptr + 1, g_windows[slot].title_len)) {
			for (uint8_t i = 0; i < g_windows[slot].title_len; i++) {
				g_windows[slot].title[i] = (char)ld8(title_ptr + 1 + i);
			}
			g_windows[slot].title[g_windows[slot].title_len] = '\0';
			st8(wr_data + WIN_TITLE, g_windows[slot].title_len);
			for (uint8_t i = 0; i < g_windows[slot].title_len; i++) {
				st8(wr_data + WIN_TITLE + 1 + i, ld8(title_ptr + 1 + i));
			}
		}
	}

	g_windows[slot].in_use = 1;
	g_windows[slot].guest_ptr = window_ptr;
	g_windows[slot].visible = (visible != 0);
	g_windows[slot].highlighted = 0;

	/* Link into window chain: new window becomes front. */
	uint32_t old_front = g_front_window;
	g_windows[slot].highlighted = 0;   /* front window is highlighted */
	qd_lm_st32(WM_FRONT_WINDOW, window_ptr);
	g_front_window = window_ptr;

	/* Store window chain link (next window = previous front). */
	st32(wr_data + WIN_PTR, old_front);
	st32(wr_data + WIN_WINDOW, window_ptr);   /* self-pointer */
	st32(wr_data + WIN_REF_CON, 0);

	*a0_out = window_ptr;
	*d0_out = 0;   /* noErr */
	return 0;
}

int classic_qd_showwindow(uint32_t window_ptr) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) return -1;
	g_windows[slot].visible = 1;
	uint32_t wr_data;
	if (classic_mem_resolve_handle(window_ptr, &wr_data) == 0 &&
	    mem_mapped(wr_data + WIN_VISIBLE, 4)) {
		st32(wr_data + WIN_VISIBLE, 1);
	}
	return 0;
}

int classic_qd_hidewindow(uint32_t window_ptr) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) return -1;
	g_windows[slot].visible = 0;
	uint32_t wr_data;
	if (classic_mem_resolve_handle(window_ptr, &wr_data) == 0 &&
	    mem_mapped(wr_data + WIN_VISIBLE, 4)) {
		st32(wr_data + WIN_VISIBLE, 0);
	}
	return 0;
}

int classic_qd_selectwindow(uint32_t window_ptr) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) return -1;
	/* Unhighlight old front window. */
	if (g_front_window != 0 && g_front_window != window_ptr) {
		int old = qd_window_slot_by_ptr(g_front_window);
		if (old >= 0) {
			g_windows[old].highlighted = 0;
			st32(g_windows[old].guest_ptr + WIN_HILITE, 0);
		}
	}
	/* Highlight new front window. */
	g_windows[slot].highlighted = 1;
	st32(window_ptr + WIN_HILITE, 1);
	qd_lm_st32(WM_FRONT_WINDOW, window_ptr);
	g_front_window = window_ptr;
	return 0;
}

int classic_qd_closewindow(uint32_t window_ptr) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) return -1;
	/* If this was the front window, clear front pointer. */
	if (g_front_window == window_ptr) {
		uint32_t next_front = 0;
		/* Find next visible window in chain. */
		for (int i = 0; i < CLASSIC_QD_MAX_WINDOWS; i++) {
			if (g_windows[i].in_use && i != slot && g_windows[i].visible) {
				next_front = g_windows[i].guest_ptr;
				break;
			}
		}
		qd_lm_st32(WM_FRONT_WINDOW, next_front);
		g_front_window = next_front;
	}
	g_windows[slot].in_use = 0;
	/* Dispose the handle (the windowPtr IS the handle). */
	m68k_regs_t dummy;
	memset(&dummy, 0, sizeof(dummy));
	dummy.a[0] = window_ptr;
	classic_mem_disposhandle(&dummy, window_ptr);
	return 0;
}

int classic_qd_getwtitle(uint32_t window_ptr, uint32_t title_buf, uint32_t *d0_out) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) { *d0_out = -1; return 0; }
	uint8_t tlen = g_windows[slot].title_len;
	if (mem_mapped(title_buf, tlen + 1)) {
		st8(title_buf, tlen);
		for (uint8_t i = 0; i < tlen; i++) {
			st8(title_buf + 1 + i, (uint8_t)g_windows[slot].title[i]);
		}
	}
	*d0_out = 0;
	return 0;
}

int classic_qd_setwtitle(uint32_t window_ptr, uint32_t title_ptr) {
	int slot = qd_window_slot_by_ptr(window_ptr);
	if (slot < 0) return -1;
	if (!mem_mapped(title_ptr, 1)) return -1;
	g_windows[slot].title_len = ld8(title_ptr);
	if (g_windows[slot].title_len > 255) g_windows[slot].title_len = 255;
	if (mem_mapped(title_ptr + 1, g_windows[slot].title_len)) {
		for (uint8_t i = 0; i < g_windows[slot].title_len; i++) {
			g_windows[slot].title[i] = (char)ld8(title_ptr + 1 + i);
		}
		g_windows[slot].title[g_windows[slot].title_len] = '\0';
		st8(window_ptr + WIN_TITLE, g_windows[slot].title_len);
		for (uint8_t i = 0; i < g_windows[slot].title_len; i++) {
			st8(window_ptr + WIN_TITLE + 1 + i, ld8(title_ptr + 1 + i));
		}
	}
	return 0;
}

uint32_t classic_qd_front_window(void) {
	return g_front_window;
}

/* ------------------------------------------------------------------ */
/* Event Manager. */

int classic_qd_getnextevent(uint32_t event_ptr, uint32_t *d0_out) {
	if (!g_qd_inited) { *d0_out = EVT_NULL; return 0; }
	int rc = qd_dequeue_event(event_ptr);
	if (rc == 0) {
		/* An event was copied; return its code in D0. */
		uint16_t what = ld16(event_ptr + EVT_WHAT);
		*d0_out = what;
	} else {
		/* Queue empty: return nullEvent. */
		st16(event_ptr + EVT_WHAT, EVT_NULL);
		st32(event_ptr + EVT_MESSAGE, 0);
		st32(event_ptr + EVT_WHEN, g_ticks);
		st32(event_ptr + EVT_WHERE, 0);
		st16(event_ptr + EVT_MODIFIERS, 0);
		*d0_out = EVT_NULL;
	}
	return 0;
}

int classic_qd_waitnextevent(uint32_t event_ptr, uint32_t *d0_out) {
	/* Headless: no actual waiting; return nullEvent immediately. */
	return classic_qd_getnextevent(event_ptr, d0_out);
}

int classic_qd_eventavail(uint32_t event_ptr, uint32_t *d0_out) {
	if (!g_qd_inited) { *d0_out = EVT_NULL; return 0; }
	if (g_event_count == 0) {
		*d0_out = EVT_NULL;
		return 0;
	}
	/* Peek at head without removing. */
	uint32_t slot = g_event_queue_base + g_event_head * EVT_RECORD_SIZE;
	uint16_t what = ld16(slot + EVT_WHAT);
	st16(event_ptr + EVT_WHAT, what);
	st32(event_ptr + EVT_MESSAGE, ld32(slot + EVT_MESSAGE));
	st32(event_ptr + EVT_WHEN, ld32(slot + EVT_WHEN));
	st32(event_ptr + EVT_WHERE, ld32(slot + EVT_WHERE));
	st16(event_ptr + EVT_MODIFIERS, ld16(slot + EVT_MODIFIERS));
	*d0_out = what;
	return 0;
}

int classic_qd_post_event(uint16_t what, uint32_t message, uint32_t when,
	uint32_t where, uint16_t modifiers) {
	if (!g_qd_inited) return -1;
	return qd_queue_event(what, message, when, where, modifiers);
}

/* ------------------------------------------------------------------ */
/* QuickDraw drawing. */

int classic_qd_drawstring(uint32_t str_ptr, uint32_t pc) {
	if (!g_qd_inited || !mem_mapped(str_ptr, 1)) return -1;
	uint8_t tlen = ld8(str_ptr);
	if (tlen > 255) tlen = 255;
	if (g_n_draw_ops >= CLASSIC_QD_MAX_DRAW_OPS) return 0;
	if (mem_mapped(str_ptr + 1, tlen)) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 0;
		op->len = tlen;
		op->pc = pc;
		memset(op->text, 0, sizeof(op->text));
		for (uint8_t i = 0; i < tlen; i++) {
			op->text[i] = (char)ld8(str_ptr + 1 + i);
		}
	}
	return 0;
}

int classic_qd_drawtext(uint32_t text_ptr, uint32_t length, uint32_t pc) {
	if (!g_qd_inited || !mem_mapped(text_ptr, length > 255 ? 255 : length))
		return -1;
	if (g_n_draw_ops >= CLASSIC_QD_MAX_DRAW_OPS) return 0;
	uint32_t len = length > 255 ? 255 : length;
	struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
	op->type = 1;
	op->len = len;
	op->pc = pc;
	memset(op->text, 0, sizeof(op->text));
	for (uint32_t i = 0; i < len; i++) {
		op->text[i] = (char)ld8(text_ptr + i);
	}
	return 0;
}

int classic_qd_drawchar(uint16_t ch, uint32_t pc) {
	if (!g_qd_inited) return -1;
	if (g_n_draw_ops >= CLASSIC_QD_MAX_DRAW_OPS) return 0;
	struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
	op->type = 2;
	op->len = 1;
	op->pc = pc;
	op->text[0] = (char)(ch & 0xFF);
	return 0;
}

/* ------------------------------------------------------------------ */
/* QuickDraw pen state. */

int classic_qd_getpen(uint16_t *v_out, uint16_t *h_out) {
	if (!g_qd_inited) return -1;
	if (v_out) *v_out = g_pen.loc_v;
	if (h_out) *h_out = g_pen.loc_h;
	return 0;
}

int classic_qd_setpen(int16_t v, int16_t h) {
	if (!g_qd_inited) return -1;
	g_pen.loc_v = v;
	g_pen.loc_h = h;
	return 0;
}

int classic_qd_moveto(int16_t v, int16_t h) {
	if (!g_qd_inited) return -1;
	g_pen.loc_v = v;
	g_pen.loc_h = h;
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 14; /* MoveTo */
		op->pt[0] = v;
		op->pt[1] = h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_move(int16_t dv, int16_t dh) {
	if (!g_qd_inited) return -1;
	g_pen.loc_v += dv;
	g_pen.loc_h += dh;
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 14; /* MoveTo (after move) */
		op->pt[0] = g_pen.loc_v;
		op->pt[1] = g_pen.loc_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_lineto(int16_t v, int16_t h) {
	if (!g_qd_inited) return -1;
	/* Record line from current pen to new location. */
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 13; /* LineTo */
		op->pt[0] = g_pen.loc_v;
		op->pt[1] = g_pen.loc_h;
		op->rect[0] = v;   /* target v */
		op->rect[1] = h;   /* target h */
		op->pc = 0;
	}
	g_pen.loc_v = v;
	g_pen.loc_h = h;
	return 0;
}

int classic_qd_line(int16_t dv, int16_t dh) {
	return classic_qd_lineto(g_pen.loc_v + dv, g_pen.loc_h + dh);
}

int classic_qd_pensize(int16_t v, int16_t h) {
	if (!g_qd_inited) return -1;
	g_pen.size_v = v;
	g_pen.size_h = h;
	return 0;
}

int classic_qd_penmode(int16_t mode) {
	if (!g_qd_inited) return -1;
	g_pen.mode = mode;
	return 0;
}

int classic_qd_penpat(const uint8_t *pat) {
	if (!g_qd_inited || !pat) return -1;
	memcpy(g_pen.pat, pat, 8);
	return 0;
}

int classic_qd_pennormal(void) {
	if (!g_qd_inited) return -1;
	g_pen.size_v = 1;
	g_pen.size_h = 1;
	g_pen.mode = 0;
	memcpy(g_pen.pat, g_pen_pat, 8);
	return 0;
}

int classic_qd_hidepen(void) {
	if (!g_qd_inited) return -1;
	g_pen.visible = 0;
	return 0;
}

int classic_qd_showpen(void) {
	if (!g_qd_inited) return -1;
	g_pen.visible = 1;
	return 0;
}

int classic_qd_getpenstate(uint32_t state_ptr) {
	if (!g_qd_inited || !mem_mapped(state_ptr, 8)) return -1;
	/* PenState record: size (4 bytes: v,h), mode (2 bytes), pat (8 bytes) */
	st16(state_ptr, g_pen.size_v);
	st16(state_ptr + 2, g_pen.size_h);
	st16(state_ptr + 4, g_pen.mode);
	for (int i = 0; i < 8; i++) {
		st8(state_ptr + 6 + i, g_pen.pat[i]);
	}
	return 0;
}

int classic_qd_setpenstate(uint32_t state_ptr) {
	if (!g_qd_inited || !mem_mapped(state_ptr, 8)) return -1;
	g_pen.size_v = ld16(state_ptr);
	g_pen.size_h = ld16(state_ptr + 2);
	g_pen.mode = ld16(state_ptr + 4);
	for (int i = 0; i < 8; i++) {
		g_pen.pat[i] = ld8(state_ptr + 6 + i);
	}
	return 0;
}

int classic_qd_forecolor(int16_t color) {
	if (!g_qd_inited) return -1;
	g_graf.fg_color = color;
	return 0;
}

int classic_qd_backcolor(int16_t color) {
	if (!g_qd_inited) return -1;
	g_graf.bg_color = color;
	return 0;
}

int16_t classic_qd_get_forecolor(void) {
	return g_graf.fg_color;
}

int16_t classic_qd_get_backcolor(void) {
	return g_graf.bg_color;
}

int classic_qd_text_font(int16_t font) {
	if (!g_qd_inited) return -1;
	g_graf.txt_font = font;
	return 0;
}

int classic_qd_text_size(int16_t size) {
	if (!g_qd_inited) return -1;
	g_graf.txt_size = size;
	return 0;
}

int classic_qd_text_face(int16_t face) {
	if (!g_qd_inited) return -1;
	g_graf.txt_face = face;
	return 0;
}

int classic_qd_text_mode(int16_t mode) {
	if (!g_qd_inited) return -1;
	g_graf.txt_mode = mode;
	return 0;
}

int classic_qd_cliprect(int16_t top, int16_t left, int16_t bottom, int16_t right) {
	if (!g_qd_inited) return -1;
	g_graf.clip_rect[0] = top;
	g_graf.clip_rect[1] = left;
	g_graf.clip_rect[2] = bottom;
	g_graf.clip_rect[3] = right;
	return 0;
}

void classic_qd_getclip(int16_t *top, int16_t *left, int16_t *bottom, int16_t *right) {
	if (!g_qd_inited) return;
	if (top) *top = g_graf.clip_rect[0];
	if (left) *left = g_graf.clip_rect[1];
	if (bottom) *bottom = g_graf.clip_rect[2];
	if (right) *right = g_graf.clip_rect[3];
}

/* ------------------------------------------------------------------ */
/* QuickDraw shape drawing. */

static void qd_read_rect(uint32_t rect_ptr, int16_t rect[4]) {
	if (rect_ptr && mem_mapped(rect_ptr, 8)) {
		rect[0] = ld16(rect_ptr);     /* top */
		rect[1] = ld16(rect_ptr + 2); /* left */
		rect[2] = ld16(rect_ptr + 4); /* bottom */
		rect[3] = ld16(rect_ptr + 6); /* right */
	} else {
		rect[0] = rect[1] = rect[2] = rect[3] = 0;
	}
}

int classic_qd_frame_rect(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 3; /* FrameRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_rect(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 4; /* PaintRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_rect(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 5; /* EraseRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_rect(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 6; /* InvertRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_rect(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 7; /* FillRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_frame_oval(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 8; /* FrameOval */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_oval(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 9; /* PaintOval */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_oval(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 10; /* EraseOval */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_oval(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 11; /* InvertOval */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_oval(uint32_t rect_ptr) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 12; /* FillOval */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_frame_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 15; /* FrameRoundRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = oval_w;
		op->pt[1] = oval_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 16; /* PaintRoundRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = oval_w;
		op->pt[1] = oval_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 17; /* EraseRoundRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = oval_w;
		op->pt[1] = oval_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 18; /* InvertRoundRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = oval_w;
		op->pt[1] = oval_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 19; /* FillRoundRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = oval_w;
		op->pt[1] = oval_h;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_frame_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 20; /* FrameArc */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = start_angle;
		op->pt[1] = arc_angle;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 21; /* PaintArc */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = start_angle;
		op->pt[1] = arc_angle;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 22; /* EraseArc */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = start_angle;
		op->pt[1] = arc_angle;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 23; /* InvertArc */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = start_angle;
		op->pt[1] = arc_angle;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 24; /* FillArc */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = start_angle;
		op->pt[1] = arc_angle;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_frame_poly(uint32_t poly_handle) {
	if (!g_qd_inited) return -1;
	if (!mem_mapped(poly_handle, 8)) return -1;
	int16_t rect[4];
	qd_read_rect(poly_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 25; /* FramePoly */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_poly(uint32_t poly_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(poly_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 26; /* PaintPoly */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_poly(uint32_t poly_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(poly_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 27; /* ErasePoly */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_poly(uint32_t poly_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(poly_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 28; /* InvertPoly */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_poly(uint32_t poly_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(poly_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 29; /* FillPoly */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_frame_rgn(uint32_t rgn_handle) {
	if (!g_qd_inited) return -1;
	if (!mem_mapped(rgn_handle, 8)) return -1;
	int16_t rect[4];
	qd_read_rect(rgn_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 30; /* FrameRgn */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_paint_rgn(uint32_t rgn_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rgn_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 31; /* PaintRgn */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_erase_rgn(uint32_t rgn_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rgn_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 32; /* EraseRgn */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_invert_rgn(uint32_t rgn_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rgn_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 33; /* InvertRgn */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_fill_rgn(uint32_t rgn_handle) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rgn_handle, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 34; /* FillRgn */
		memcpy(op->rect, rect, sizeof(rect));
		op->pc = 0;
	}
	return 0;
}

int classic_qd_copy_rgn(uint32_t src_rgn, uint32_t dst_rgn) {
	if (!g_qd_inited) return -1;
	if (!mem_mapped(src_rgn, 8) || !mem_mapped(dst_rgn, 8)) return -1;
	/* Copy region data from src to dst */
	uint16_t rgn_size = ld16(src_rgn);
	if (!mem_mapped(src_rgn, rgn_size) || !mem_mapped(dst_rgn, rgn_size)) return -1;
	memcpy((void *)(uintptr_t)(g_mem + dst_rgn), (void *)(uintptr_t)(g_mem + src_rgn), rgn_size);
	return 0;
}


int classic_qd_scroll_rect(uint32_t rect_ptr, int16_t dh, int16_t dv) {
	if (!g_qd_inited) return -1;
	int16_t rect[4];
	qd_read_rect(rect_ptr, rect);
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 15; /* ScrollRect */
		memcpy(op->rect, rect, sizeof(rect));
		op->pt[0] = dh;
		op->pt[1] = dv;
		op->pc = 0;
	}
	return 0;
}

int classic_qd_copy_bits(void) {
	if (!g_qd_inited) return -1;
	if (g_n_draw_ops < CLASSIC_QD_MAX_DRAW_OPS) {
		struct classic_qd_draw_op *op = &g_draw_ops[g_n_draw_ops++];
		op->type = 16; /* CopyBits */
		op->pc = 0;
		op->len = 0;
		op->text[0] = '\0';
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Public accessors. */

uint32_t classic_qd_pen_location(void) {
	return ((uint32_t)(uint16_t)g_pen.loc_v << 16) | (uint32_t)(uint16_t)g_pen.loc_h;
}

uint32_t classic_qd_pen_size(void) {
	return ((uint32_t)(uint16_t)g_pen.size_v << 16) | (uint32_t)(uint16_t)g_pen.size_h;
}

void classic_qd_dump(FILE *out) {
	if (!out) out = stderr;
	fprintf(out, "classic68k: quickdraw/windows/events:\n");
	fprintf(out, "classic68k:   front window = $%08x\n", g_front_window);
	int any = 0;
	for (int i = 0; i < CLASSIC_QD_MAX_WINDOWS; i++) {
		if (g_windows[i].in_use) {
			fprintf(out, "classic68k:   window $%08x visible=%d hilite=%d "
				"rect=(%d,%d,%d,%d) title='%s'\n",
				g_windows[i].guest_ptr, g_windows[i].visible,
				g_windows[i].highlighted,
				g_windows[i].rect_top, g_windows[i].rect_left,
				g_windows[i].rect_bottom, g_windows[i].rect_right,
				g_windows[i].title);
			any = 1;
		}
	}
	if (!any) fprintf(out, "classic68k:   (no windows)\n");
	fprintf(out, "classic68k:   event queue: %u/%u events\n",
		g_event_count, CLASSIC_QD_MAX_EVENTS);
	fprintf(out, "classic68k:   ticks = %u\n", g_ticks);
	fprintf(out, "classic68k:   drawing ops = %u\n", g_n_draw_ops);
	for (uint32_t i = 0; i < g_n_draw_ops; i++) {
		fprintf(out, "classic68k:     draw op %u: type=%u len=%u pc=$%08x text='%s'\n",
			i, g_draw_ops[i].type, g_draw_ops[i].len, g_draw_ops[i].pc,
			g_draw_ops[i].text);
	}
}

/* Return the number of pending draw ops in the headless log. */
uint32_t classic_qd_draw_op_count(void) {
	return g_n_draw_ops;
}

/* Copy the i-th pending draw op into *out. Returns 0 on success. */
int classic_qd_draw_op_at(uint32_t i, struct classic_qd_draw_op *out) {
	if (!out || i >= g_n_draw_ops) return -1;
	*out = g_draw_ops[i];
	return 0;
}

/* Clear all pending draw ops after they have been rendered. */
void classic_qd_draw_ops_clear(void) {
	g_n_draw_ops = 0;
}
