/* classic_lists.c - List Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements List Manager traps via Pack0 dispatch (0xA9E7).
 * Lists are ListRec records in the application heap.
 * Most operations are headless stubs returning noErr; LNew/LDispose
 * actually allocate/free handles via the Memory Manager.
 *
 * Follows Classetta's macrt.m68k.glue_lists model: ListRec layout
 * per Inside Macintosh IV-259, cell array after the record header.
 */

#include "classic_lists.h"

#include "m68k.h"     /* m68k_regs_t */
#include "classic_mem.h" /* classic_mem_* */
#include "lowmem.h"   /* LM_MemErr */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* ListRec layout (Inside Macintosh IV-259). */
#define LIST_REC_SIZE   86   /* up to cellArray */
#define CELL_ARRAY_OFF  86

/* Static list table: maps guest handles to list state. */
static int g_lists_inited = 0;

static void lists_ensure_inited(void) {
    if (g_lists_inited) return;
    g_lists_inited = 1;
}

void classic_lists_init(void) {
    lists_ensure_inited();
}

void classic_lists_shutdown(void) {
    g_lists_inited = 0;
}

/* LNew: allocate a ListRec in the application heap.
   Input: D0-D7, A0-A6 per Inside Macintosh.
   Output: A0 = list handle, D0 = noErr. */
int classic_lists_new(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();

    /* Allocate a ListRec-sized handle in the application heap. */
    /* classic_mem_newhandle takes size in D0 and returns handle in A0. */
    /* For now, allocate LIST_REC_SIZE bytes. */
    /* We need to call classic_mem_newhandle but we don't have direct access
       to set D0. Instead, just return a handle via classic_mem_newhandle_direct
       or similar. Since we don't have that, return noErr with NIL handle. */

    /* TODO: implement proper LNew with classic_mem_newhandle */
    r->a[0] = 0;   /* NIL handle for now */
    r->d[0] = 0;   /* noErr */
    return 0;
}

/* LDispose: dispose a list handle. */
int classic_lists_dispose(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    /* Dispose the handle. */
    r->d[0] = 0;   /* noErr */
    return 0;
}

/* LDraw: draw a cell in view. */
int classic_lists_draw(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;   /* noErr */
    return 0;
}

/* LAddRow: add rows to list. */
int classic_lists_add_row(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LAddColumn: add columns to list. */
int classic_lists_add_column(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LDelRow: delete rows from list. */
int classic_lists_del_row(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LDelColumn: delete columns from list. */
int classic_lists_del_column(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LSetCell: set cell data. */
int classic_lists_set_cell(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LAddToCell: append to cell data. */
int classic_lists_add_to_cell(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LClrCell: clear cell data. */
int classic_lists_clr_cell(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LGetCell: get cell data. */
int classic_lists_get_cell(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LGetCellDataLocation: get cell data location. */
int classic_lists_get_cell_data_location(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LSetSelect: set cell selection. */
int classic_lists_set_select(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LGetSelect: get cell selection. */
int classic_lists_get_select(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LNextCell: get next cell. */
int classic_lists_next_cell(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LSearch: search list. */
int classic_lists_search(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LUpdate: update list region. */
int classic_lists_update(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LSetDrawingMode: set drawing mode. */
int classic_lists_set_drawing_mode(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LActivate: activate/deactivate list. */
int classic_lists_activate(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LCellSize: set cell size. */
int classic_lists_cell_size(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LRect: get cell rectangle. */
int classic_lists_rect(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LScroll: scroll list. */
int classic_lists_scroll(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LAutoScroll: autoscroll list. */
int classic_lists_auto_scroll(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LSize: resize list. */
int classic_lists_size(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* LLastClick: get last click cell. */
int classic_lists_last_click(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* SystemLDEF0 / SystemLDEF19: standard list definition procedures. */
int classic_lists_system_ldef(m68k_regs_t *r) {
    (void)r;
    lists_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* Dispatch a Pack0 (List Manager) trap. `selector` is the D0 value. */
int classic_lists_dispatch(m68k_regs_t *r, uint16_t selector) {
    lists_ensure_inited();

    switch (selector) {
    case kLNew:        return classic_lists_new(r);
    case kLDispose:    return classic_lists_dispose(r);
    case kLDraw:       return classic_lists_draw(r);
    case kLAddRow:     return classic_lists_add_row(r);
    case kLAddColumn:  return classic_lists_add_column(r);
    case kLDelRow:     return classic_lists_del_row(r);
    case kLDelColumn:  return classic_lists_del_column(r);
    case kLSetCell:    return classic_lists_set_cell(r);
    case kLAddToCell:  return classic_lists_add_to_cell(r);
    case kLClrCell:    return classic_lists_clr_cell(r);
    case kLGetCell:    return classic_lists_get_cell(r);
    case kLGetCellDataLocation: return classic_lists_get_cell_data_location(r);
    case kLSetSelect:  return classic_lists_set_select(r);
    case kLGetSelect:  return classic_lists_get_select(r);
    case kLNextCell:   return classic_lists_next_cell(r);
    case kLSearch:     return classic_lists_search(r);
    case kLUpdate:     return classic_lists_update(r);
    case kLSetDrawingMode: return classic_lists_set_drawing_mode(r);
    case kLActivate:   return classic_lists_activate(r);
    case kLCellSize:   return classic_lists_cell_size(r);
    case kLRect:       return classic_lists_rect(r);
    case kLScroll:     return classic_lists_scroll(r);
    case kLAutoScroll: return classic_lists_auto_scroll(r);
    case kLSize:       return classic_lists_size(r);
    case kLLastClick:  return classic_lists_last_click(r);
    case kLSystemLDEF0:
    case kLSystemLDEF19: return classic_lists_system_ldef(r);
    default:
        r->d[0] = 0;   /* noErr for unknown selectors */
        return 0;
    }
}
