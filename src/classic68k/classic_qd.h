#ifndef CLASSIC68K_CLASSIC_QD_H
#define CLASSIC68K_CLASSIC_QD_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

/* classic_qd.h - QuickDraw, Window Manager, and Event Manager vertical slice
 * (Phase 5+).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Implements functional (headless) QuickDraw drawing, window management,
 * and event handling.  Window records live in guest memory; drawing
 * operations are recorded (no actual pixel output); events are posted to a
 * guest-memory event queue and consumed by GetNextEvent/WaitNextEvent.
 *
 * All addresses are guest addresses (uint32 offsets into g_mem + a).
 */

#ifdef __cplusplus
extern "C" {
#endif

/* QuickDraw globals offsets (from Inside Macintosh: QuickDraw globals). */
#define QD_GRAPHICS_PORT   0x0120u   /* JGrafPort: pointer to current GrafPort */
#define QD_WHITE           0x00A8u   /* White color */
#define QD_BLACK           0x00AAu   /* Black color */
#define QD_RANDOM_SEED     0x0160u   /* RandSeed */

/* Event record offsets (16 bytes). */
#define EVT_WHAT           0u        /* event code (2 bytes) */
#define EVT_MESSAGE        2u        /* message (4 bytes) */
#define EVT_WHEN           6u        /* ticks (4 bytes) */
#define EVT_WHERE          10u       /* mouse location (4 bytes: v then h) */
#define EVT_MODIFIERS      14u       /* modifier keys (2 bytes) */
#define EVT_RECORD_SIZE    16u

/* Event codes. */
#define EVT_NULL           0u
#define EVT_MOUSE_DOWN     1u
#define EVT_MOUSE_UP       2u
#define EVT_KEY_DOWN       3u
#define EVT_KEY_UP         4u
#define EVT_AUTO_KEY       5u
#define EVT_UPDATE_EVT     6u
#define EVT_DISK_EVT       7u
#define EVT_ACTIVATE_EVT   8u

/* Window record offsets (simplified, headless).  A real WindowRecord is 156
   bytes; we use a minimal subset sufficient for headless operation. */
#define WIN_PTR            0u        /* next window pointer (4 bytes) */
#define WIN_WINDOW         4u        /* window pointer (self, 4 bytes) */
#define WIN_PORT           8u        /* grafPort (4 bytes) */
#define WIN_REF_CON        12u       /* reference constant (4 bytes) */
#define WIN_TITLE          16u       /* title string (Pascal, variable) */
#define WIN_VISIBLE        32u       /* visVisible flag bit (2 bytes at offset) */
#define WIN_HILITE         34u       /* highlight state (2 bytes) */
#define WIN_RECT_TOP       36u       /* portRect top (2 bytes) */
#define WIN_RECT_LEFT      38u       /* portRect left (2 bytes) */
#define WIN_RECT_BOTTOM    40u       /* portRect bottom (2 bytes) */
#define WIN_RECT_RIGHT     42u       /* portRect right (2 bytes) */
#define WIN_SIZE           44u       /* minimal window record size */

/* The front (active) window pointer, stored in low memory. */
#define WM_FRONT_WINDOW    0x0198u   /* WMgrPort: pointer to front window */

/* QuickDraw drawing operation record (headless log). */
struct classic_qd_draw_op {
	uint32_t type;   /* 0=DrawString, 1=DrawText, 2=DrawChar, 3=FrameRect,
	                  4=PaintRect, 5=EraseRect, 6=InvertRect, 7=FillRect,
	                  8=FrameOval, 9=PaintOval, 10=EraseOval, 11=InvertOval,
	                  12=FillOval, 13=LineTo, 14=MoveTo,
	                  15=FrameRoundRect, 16=PaintRoundRect, 17=EraseRoundRect,
	                  18=InvertRoundRect, 19=FillRoundRect,
	                  20=FrameArc, 21=PaintArc, 22=EraseArc, 23=InvertArc,
	                  24=FillArc,
	                  25=FramePoly, 26=PaintPoly, 27=ErasePoly, 28=InvertPoly,
	                  29=FillPoly,
	                  30=FrameRgn, 31=PaintRgn, 32=EraseRgn, 33=InvertRgn,
	                  34=FillRgn, 35=CopyRgn */
	char   text[256];
	uint32_t len;
	uint32_t pc;     /* trap PC for tracing */
	int16_t  rect[4]; /* rectangle for shape operations */
	int16_t  pt[2];   /* point for point operations */
};

/* QuickDraw pen state. */
struct classic_qd_pen_state {
	int16_t  loc_v;   /* pen vertical location */
	int16_t  loc_h;   /* pen horizontal location */
	int16_t  size_v;  /* pen size vertical */
	int16_t  size_h;  /* pen size horizontal */
	int16_t  mode;    /* pen mode (pattern transfer mode) */
	uint8_t  pat[8];  /* pen pattern (8 bytes) */
	int      visible; /* pen visibility (1 = visible, 0 = hidden) */
};

/* QuickDraw graphics state. */
struct classic_qd_graf_state {
	int16_t  fg_color;   /* foreground color */
	int16_t  bg_color;   /* background color */
	int16_t  txt_font;   /* text font */
	int16_t  txt_size;   /* text size */
	int16_t  txt_face;   /* text face (style) */
	int16_t  txt_mode;   /* text mode */
	int16_t  clip_rect[4]; /* clip rectangle (top, left, bottom, right) */
};

/* Maximum tracked windows and drawing operations. */
#define CLASSIC_QD_MAX_WINDOWS 64
#define CLASSIC_QD_MAX_DRAW_OPS 4096

/* Initialize the QuickDraw/Window/Event subsystem.  Returns 0 on success. */
int classic_qd_init(void);

/* Shut down: free all window records and clear drawing log. */
void classic_qd_shutdown(void);

/* ---- QuickDraw pen and graphics state ---- */

/* Get pen location.  Returns v in D0 low word, h in D0 high word. */
int classic_qd_getpen(uint16_t *v_out, uint16_t *h_out);

/* Set pen location. */
int classic_qd_setpen(int16_t v, int16_t h);

/* Move pen to absolute location. */
int classic_qd_moveto(int16_t v, int16_t h);

/* Move pen by delta. */
int classic_qd_move(int16_t dv, int16_t dh);

/* Draw line to absolute location. */
int classic_qd_lineto(int16_t v, int16_t h);

/* Draw line by delta. */
int classic_qd_line(int16_t dv, int16_t dh);

/* Set pen size. */
int classic_qd_pensize(int16_t v, int16_t h);

/* Set pen mode. */
int classic_qd_penmode(int16_t mode);

/* Set pen pattern. */
int classic_qd_penpat(const uint8_t *pat);

/* Set pen normal (default size, mode, pattern). */
int classic_qd_pennormal(void);

/* Hide pen. */
int classic_qd_hidepen(void);

/* Show pen. */
int classic_qd_showpen(void);

/* Get pen state (size, mode, pattern, location). */
int classic_qd_getpenstate(uint32_t state_ptr);

/* Set pen state. */
int classic_qd_setpenstate(uint32_t state_ptr);

/* Set foreground color. */
int classic_qd_forecolor(int16_t color);

/* Set background color. */
int classic_qd_backcolor(int16_t color);

/* Get foreground color. */
int16_t classic_qd_get_forecolor(void);

/* Get background color. */
int16_t classic_qd_get_backcolor(void);

/* Set text font. */
int classic_qd_text_font(int16_t font);

/* Set text size. */
int classic_qd_text_size(int16_t size);

/* Set text face (style). */
int classic_qd_text_face(int16_t face);

/* Set text mode. */
int classic_qd_text_mode(int16_t mode);

/* ---- QuickDraw clipping ---- */

/* Set the clip rectangle (top, left, bottom, right). */
int classic_qd_cliprect(int16_t top, int16_t left, int16_t bottom, int16_t right);

/* Get the clip rectangle. */
void classic_qd_getclip(int16_t *top, int16_t *left, int16_t *bottom, int16_t *right);

/* ---- QuickDraw shape drawing ---- */

/* Frame rectangle.  A0 = rect ptr. */
int classic_qd_frame_rect(uint32_t rect_ptr);

/* Paint rectangle.  A0 = rect ptr. */
int classic_qd_paint_rect(uint32_t rect_ptr);

/* Erase rectangle.  A0 = rect ptr. */
int classic_qd_erase_rect(uint32_t rect_ptr);

/* Invert rectangle.  A0 = rect ptr. */
int classic_qd_invert_rect(uint32_t rect_ptr);

/* Fill rectangle.  A0 = rect ptr. */
int classic_qd_fill_rect(uint32_t rect_ptr);

/* Frame oval.  A0 = rect ptr (bounding rect). */
int classic_qd_frame_oval(uint32_t rect_ptr);

/* Paint oval.  A0 = rect ptr (bounding rect). */
int classic_qd_paint_oval(uint32_t rect_ptr);

/* Erase oval.  A0 = rect ptr (bounding rect). */
int classic_qd_erase_oval(uint32_t rect_ptr);

/* Invert oval.  A0 = rect ptr (bounding rect). */
int classic_qd_invert_oval(uint32_t rect_ptr);

/* Fill oval.  A0 = rect ptr (bounding rect). */
int classic_qd_fill_oval(uint32_t rect_ptr);

/* Frame rounded rectangle.  A0 = rect ptr, D0 = oval width, D1 = oval height. */
int classic_qd_frame_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h);

/* Paint rounded rectangle.  A0 = rect ptr, D0 = oval width, D1 = oval height. */
int classic_qd_paint_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h);

/* Erase rounded rectangle.  A0 = rect ptr, D0 = oval width, D1 = oval height. */
int classic_qd_erase_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h);

/* Invert rounded rectangle.  A0 = rect ptr, D0 = oval width, D1 = oval height. */
int classic_qd_invert_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h);

/* Fill rounded rectangle.  A0 = rect ptr, D0 = oval width, D1 = oval height. */
int classic_qd_fill_round_rect(uint32_t rect_ptr, int16_t oval_w, int16_t oval_h);

/* Frame arc.  A0 = bounding rect, D0 = start angle, D1 = arc angle. */
int classic_qd_frame_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle);

/* Paint arc.  A0 = bounding rect, D0 = start angle, D1 = arc angle. */
int classic_qd_paint_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle);

/* Erase arc.  A0 = bounding rect, D0 = start angle, D1 = arc angle. */
int classic_qd_erase_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle);

/* Invert arc.  A0 = bounding rect, D0 = start angle, D1 = arc angle. */
int classic_qd_invert_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle);

/* Fill arc.  A0 = bounding rect, D0 = start angle, D1 = arc angle. */
int classic_qd_fill_arc(uint32_t rect_ptr, int16_t start_angle, int16_t arc_angle);

/* Frame polygon.  A0 = poly handle. */
int classic_qd_frame_poly(uint32_t poly_handle);

/* Paint polygon.  A0 = poly handle. */
int classic_qd_paint_poly(uint32_t poly_handle);

/* Erase polygon.  A0 = poly handle. */
int classic_qd_erase_poly(uint32_t poly_handle);

/* Invert polygon.  A0 = poly handle. */
int classic_qd_invert_poly(uint32_t poly_handle);

/* Fill polygon.  A0 = poly handle. */
int classic_qd_fill_poly(uint32_t poly_handle);

/* Frame region.  A0 = region handle. */
int classic_qd_frame_rgn(uint32_t rgn_handle);

/* Paint region.  A0 = region handle. */
int classic_qd_paint_rgn(uint32_t rgn_handle);

/* Erase region.  A0 = region handle. */
int classic_qd_erase_rgn(uint32_t rgn_handle);

/* Invert region.  A0 = region handle. */
int classic_qd_invert_rgn(uint32_t rgn_handle);

/* Fill region.  A0 = region handle. */
int classic_qd_fill_rgn(uint32_t rgn_handle);

/* Copy region.  A0 = source region handle, D0 = dest region handle. */
int classic_qd_copy_rgn(uint32_t src_rgn, uint32_t dst_rgn);

/* ScrollRect: scroll rectangle (A0=rect, D0=dh, D1=dv). */
int classic_qd_scroll_rect(uint32_t rect_ptr, int16_t dh, int16_t dv);

/* CopyBits: copy bits (recorded as draw op, no pixel output). */
int classic_qd_copy_bits(void);

/* ---- Public accessors ---- */

/* Return the front window pointer (0 if none). */
uint32_t classic_qd_front_window(void);

/* Return pen location (v in low word, h in high word). */
uint32_t classic_qd_pen_location(void);

/* Return pen size (v in low word, h in high word). */
uint32_t classic_qd_pen_size(void);

/* DrawString (0xA00F): draw a Pascal string at the current pen location. */
int classic_qd_drawstring(uint32_t str_ptr, uint32_t pc);

/* DrawText (0xA8DE): draw text with length. */
int classic_qd_drawtext(uint32_t text_ptr, uint32_t length, uint32_t pc);

/* DrawChar (0xA8DD): draw a single character. */
int classic_qd_drawchar(uint16_t ch, uint32_t pc);

/* ---- Window Manager ---- */

/* NewWindow (0xA93D): create a window record in guest memory.
   Input:  A0 = storage (0 = allocate from heap), D0 = bounds rect pointer,
           D1 = title pointer, D2 = visible flag, D3 = procID.
   Output: A0 = window pointer or NIL, D0 = noErr. */
int classic_qd_newwindow(uint32_t *a0_out, uint32_t *d0_out,
	uint32_t storage, uint32_t bounds_ptr, uint32_t title_ptr,
	uint32_t visible, uint32_t proc_id);

/* ShowWindow (0xA950): make a window visible. */
int classic_qd_showwindow(uint32_t window_ptr);

/* HideWindow (0xA93B): hide a window. */
int classic_qd_hidewindow(uint32_t window_ptr);

/* SelectWindow (0xA93C): make a window the active/front window. */
int classic_qd_selectwindow(uint32_t window_ptr);

/* CloseWindow (0xA93E): dispose a window record. */
int classic_qd_closewindow(uint32_t window_ptr);

/* GetWTitle (0xA953): copy window title to guest buffer. */
int classic_qd_getwtitle(uint32_t window_ptr, uint32_t title_buf, uint32_t *d0_out);

/* SetWTitle (0xA951): set window title from guest buffer. */
int classic_qd_setwtitle(uint32_t window_ptr, uint32_t title_ptr);

/* ---- Event Manager ---- */

/* GetNextEvent (0xA001): return next event from queue (or nullEvent). */
int classic_qd_getnextevent(uint32_t event_ptr, uint32_t *d0_out);

/* WaitNextEvent (0xA011): wait for event (returns nullEvent immediately). */
int classic_qd_waitnextevent(uint32_t event_ptr, uint32_t *d0_out);

/* EventAvail (0xA010): check for event without removing. */
int classic_qd_eventavail(uint32_t event_ptr, uint32_t *d0_out);

/* Post an event to the event queue (internal, used by tests and traps). */
int classic_qd_post_event(uint16_t what, uint32_t message, uint32_t when,
	uint32_t where, uint16_t modifiers);

/* Dump windows, events, and drawing log (for debugging/tracing). */
void classic_qd_dump(FILE *out);

/* ---- Drawing flush (GPU rendering to host windows) ---- */

/* Return the number of pending draw ops in the headless log. */
uint32_t classic_qd_draw_op_count(void);

/* Copy the i-th pending draw op into *out. Returns 0 on success. */
int classic_qd_draw_op_at(uint32_t i, struct classic_qd_draw_op *out);

/* Clear all pending draw ops after they have been rendered. */
void classic_qd_draw_ops_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* CLASSIC68K_CLASSIC_QD_H */
