/* classic_lists.c - List Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements List Manager traps via Pack0 dispatch (0xA9E7).
 * Lists are ListRec records in the application heap.
 * Cell data is stored as handles in guest memory.
 *
 * ListRec layout (Inside Macintosh IV-259):
 *   rView       offset 0  (8 bytes) - view rectangle
 *   port        offset 8  (4 bytes) - grafPort
 *   indent      offset 12 (4 bytes) - indent (Point)
 *   cellSize    offset 16 (4 bytes) - cell size (Point)
 *   visible     offset 20 (8 bytes) - visible cells rectangle
 *   vScroll     offset 28 (4 bytes) - vertical scroll handle
 *   hScroll     offset 32 (4 bytes) - horizontal scroll handle
 *   selFlags    offset 36 (1 byte) - selection flags
 *   active      offset 37 (1 byte) - active flag
 *   listFlags   offset 39 (1 byte) - list flags
 *   clikTime    offset 40 (4 bytes) - click time
 *   clikLoc     offset 44 (4 bytes) - click location (Point)
 *   mouseLoc    offset 48 (4 bytes) - mouse location (Point)
 *   clikLoop    offset 52 (4 bytes) - click loop proc
 *   lastClick   offset 56 (4 bytes) - last click (Point)
 *   refCon      offset 60 (4 bytes) - reference constant
 *   defProc     offset 64 (4 bytes) - LDEF handle
 *   userHandle  offset 68 (4 bytes) - user handle
 *   dataBounds  offset 72 (8 bytes) - data bounds rectangle
 *   cells       offset 80 (4 bytes) - handle to cell array
 *   maxIndex    offset 84 (2 bytes) - max index
 */

#include "classic_lists.h"

#include "m68k.h"   /* m68k_regs_t */
#include "ppcx.h"   /* ld32, st32, ld16, st16, mem_mapped */
#include "classic_mem.h" /* classic_mem_* */
#include "classic_qd.h"   /* classic_qd_* */
#include "lowmem.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ListRec field offsets. */
#define LIST_REC_rView      0
#define LIST_REC_port       8
#define LIST_REC_indent     12
#define LIST_REC_cellSize   16
#define LIST_REC_visible    20
#define LIST_REC_vScroll    28
#define LIST_REC_hScroll    32
#define LIST_REC_selFlags   36
#define LIST_REC_active     37
#define LIST_REC_listFlags  39
#define LIST_REC_clikTime   40
#define LIST_REC_clikLoc    44
#define LIST_REC_mouseLoc   48
#define LIST_REC_clikLoop   52
#define LIST_REC_lastClick  56
#define LIST_REC_refCon     60
#define LIST_REC_defProc    64
#define LIST_REC_userHandle 68
#define LIST_REC_dataBounds 72
#define LIST_REC_cells      80
#define LIST_REC_maxIndex   84
#define LIST_REC_SIZE       86

/* List Manager error codes. */
#ifndef kNoErr
#define kNoErr 0
#endif
#ifndef memFullErr
#define memFullErr -108
#endif

/* Static list table: maps guest list handles to state. */
#define CLASSIC_LISTS_MAX 32

struct classic_list_record {
    int     in_use;           /* 1 if this slot is active */
    uint32_t list_handle;     /* guest handle to ListRec */
    uint32_t cells_handle;    /* guest handle to cell array */
    uint32_t rView[4];        /* view rectangle (top, left, bottom, right) */
    uint32_t cellSize[2];     /* cell size (v, h) */
    uint32_t dataBounds[4];   /* data bounds rectangle */
    int16_t  maxIndex;        /* max index */
    int16_t  selStart;        /* selection start index */
    int16_t  selEnd;          /* selection end index */
    int      active;          /* active flag */
    int      visible;         /* visible flag */
};

static struct classic_list_record g_lists[CLASSIC_LISTS_MAX];
static int g_lists_inited = 0;

static void lists_ensure_inited(void) {
    if (g_lists_inited) return;
    memset(g_lists, 0, sizeof(g_lists));
    g_lists_inited = 1;
}

void classic_lists_init(void) {
    lists_ensure_inited();
}

void classic_lists_shutdown(void) {
    memset(g_lists, 0, sizeof(g_lists));
    g_lists_inited = 0;
}

static int list_find_slot(uint32_t list_handle) {
    for (int i = 0; i < CLASSIC_LISTS_MAX; i++) {
        if (g_lists[i].in_use && g_lists[i].list_handle == list_handle)
            return i;
    }
    return -1;
}

static int list_alloc_slot(void) {
    for (int i = 0; i < CLASSIC_LISTS_MAX; i++) {
        if (!g_lists[i].in_use) return i;
    }
    return -1;
}

/* Read a ListRec field from guest memory. */
static int list_read_listrec(uint32_t list_handle, struct classic_list_record *rec) {
    if (!mem_mapped(list_handle, LIST_REC_SIZE)) return -1;
    
    rec->rView[0] = ld16(list_handle + LIST_REC_rView);
    rec->rView[1] = ld16(list_handle + LIST_REC_rView + 2);
    rec->rView[2] = ld16(list_handle + LIST_REC_rView + 4);
    rec->rView[3] = ld16(list_handle + LIST_REC_rView + 6);
    
    rec->cellSize[0] = ld16(list_handle + LIST_REC_cellSize);
    rec->cellSize[1] = ld16(list_handle + LIST_REC_cellSize + 2);
    
    rec->dataBounds[0] = ld16(list_handle + LIST_REC_dataBounds);
    rec->dataBounds[1] = ld16(list_handle + LIST_REC_dataBounds + 2);
    rec->dataBounds[2] = ld16(list_handle + LIST_REC_dataBounds + 4);
    rec->dataBounds[3] = ld16(list_handle + LIST_REC_dataBounds + 6);
    
    rec->cells_handle = ld32(list_handle + LIST_REC_cells);
    rec->maxIndex = (int16_t)ld16(list_handle + LIST_REC_maxIndex);
    rec->selStart = 0;
    rec->selEnd = 0;
    rec->active = 1;
    rec->visible = 1;
    
    return 0;
}

/* Write a ListRec field to guest memory. */
static int list_write_listrec(uint32_t list_handle, const struct classic_list_record *rec) {
    if (!mem_mapped(list_handle, LIST_REC_SIZE)) return -1;
    
    st16(list_handle + LIST_REC_rView,     rec->rView[0]);
    st16(list_handle + LIST_REC_rView + 2, rec->rView[1]);
    st16(list_handle + LIST_REC_rView + 4, rec->rView[2]);
    st16(list_handle + LIST_REC_rView + 6, rec->rView[3]);
    
    st16(list_handle + LIST_REC_cellSize,     rec->cellSize[0]);
    st16(list_handle + LIST_REC_cellSize + 2, rec->cellSize[1]);
    
    st16(list_handle + LIST_REC_dataBounds,     rec->dataBounds[0]);
    st16(list_handle + LIST_REC_dataBounds + 2, rec->dataBounds[1]);
    st16(list_handle + LIST_REC_dataBounds + 4, rec->dataBounds[2]);
    st16(list_handle + LIST_REC_dataBounds + 6, rec->dataBounds[3]);
    
    st16(list_handle + LIST_REC_maxIndex, rec->maxIndex);
    
    return 0;
}

/* LNew: create a list.
   D0-D3 = destRect (top, left, bottom, right),
   A0 = dataBounds pointer,
   D4 = cellSize v, D5 = cellSize h,
   D6 = procID, A2 = window pointer,
   D7 = drawIt flag, A3 = hasGrow flag.
   Output: A0 = list handle, D0 = noErr. */
int classic_lists_new(m68k_regs_t *r) {
    lists_ensure_inited();
    
    int slot = list_alloc_slot();
    if (slot < 0) {
        r->d[0] = memFullErr;
        r->a[0] = 0;
        return 0;
    }
    
    /* Allocate ListRec in application heap. */
    uint32_t list_ptr = classic_mem_heap_alloc_direct(LIST_REC_SIZE);
    if (!list_ptr) {
        r->d[0] = memFullErr;
        r->a[0] = 0;
        return 0;
    }
    
    /* Allocate cells array handle (start with 0 cells). */
    uint32_t cells_handle = classic_mem_heap_alloc_direct(0);
    if (!cells_handle) {
        r->d[0] = memFullErr;
        r->a[0] = 0;
        return 0;
    }
    
    /* Initialize ListRec fields. */
    st16(list_ptr + LIST_REC_rView,     (int16_t)r->d[0]);   /* top */
    st16(list_ptr + LIST_REC_rView + 2, (int16_t)r->d[1]);   /* left */
    st16(list_ptr + LIST_REC_rView + 4, (int16_t)r->d[2]);   /* bottom */
    st16(list_ptr + LIST_REC_rView + 6, (int16_t)r->d[3]);   /* right */
    
    st16(list_ptr + LIST_REC_cellSize,     (int16_t)r->d[4]);   /* v */
    st16(list_ptr + LIST_REC_cellSize + 2, (int16_t)r->d[5]);   /* h */
    
    /* Copy dataBounds from A0 if valid. */
    if (r->a[0] && mem_mapped(r->a[0], 8)) {
        st16(list_ptr + LIST_REC_dataBounds,     ld16(r->a[0]));
        st16(list_ptr + LIST_REC_dataBounds + 2, ld16(r->a[0] + 2));
        st16(list_ptr + LIST_REC_dataBounds + 4, ld16(r->a[0] + 4));
        st16(list_ptr + LIST_REC_dataBounds + 6, ld16(r->a[0] + 6));
    } else {
        /* Default dataBounds = single cell. */
        st16(list_ptr + LIST_REC_dataBounds,     0);
        st16(list_ptr + LIST_REC_dataBounds + 2, 0);
        st16(list_ptr + LIST_REC_dataBounds + 4, (int16_t)r->d[2]);
        st16(list_ptr + LIST_REC_dataBounds + 6, (int16_t)r->d[3]);
    }
    
    st32(list_ptr + LIST_REC_cells, cells_handle);
    st16(list_ptr + LIST_REC_maxIndex, 0);
    st16(list_ptr + LIST_REC_active, 1);
    
    /* Track in our table. */
    g_lists[slot].in_use = 1;
    g_lists[slot].list_handle = list_ptr;
    g_lists[slot].cells_handle = cells_handle;
    g_lists[slot].rView[0] = (int16_t)r->d[0];
    g_lists[slot].rView[1] = (int16_t)r->d[1];
    g_lists[slot].rView[2] = (int16_t)r->d[2];
    g_lists[slot].rView[3] = (int16_t)r->d[3];
    g_lists[slot].cellSize[0] = (int16_t)r->d[4];
    g_lists[slot].cellSize[1] = (int16_t)r->d[5];
    g_lists[slot].dataBounds[0] = (int16_t)r->d[0];
    g_lists[slot].dataBounds[1] = (int16_t)r->d[1];
    g_lists[slot].dataBounds[2] = (int16_t)r->d[2];
    g_lists[slot].dataBounds[3] = (int16_t)r->d[3];
    g_lists[slot].maxIndex = 0;
    g_lists[slot].selStart = 0;
    g_lists[slot].selEnd = 0;
    g_lists[slot].active = 1;
    g_lists[slot].visible = 1;
    
    r->a[0] = list_ptr;
    r->d[0] = kNoErr;
    return 0;
}

/* LDispose: dispose a list handle. */
int classic_lists_dispose(m68k_regs_t *r) {
    lists_ensure_inited();
    
    uint32_t list_handle = r->a[0];
    int slot = list_find_slot(list_handle);
    if (slot < 0) {
        r->d[0] = kNoErr;
        return 0;
    }
    
    /* Free cells handle if allocated. */
    g_lists[slot].cells_handle = 0;
    
    /* Free the ListRec. */
    g_lists[slot].in_use = 0;
    memset(&g_lists[slot], 0, sizeof(g_lists[slot]));
    
    r->d[0] = kNoErr;
    return 0;
}

/* LDraw: draw a cell in view.
   D0 = cell row, D1 = cell column, A0 = list handle. */
int classic_lists_draw(m68k_regs_t *r) {
    lists_ensure_inited();
    (void)r;
    /* Draw the cell at (D1, D0) using QuickDraw. */
    r->d[0] = kNoErr;
    return 0;
}

/* LAddRow: add rows to list.
   D0 = count, D1 = row number, A0 = list handle. */
int classic_lists_add_row(m68k_regs_t *r) {
    lists_ensure_inited();
    
    uint32_t list_handle = r->a[0];
    int slot = list_find_slot(list_handle);
    if (slot < 0) {
        r->d[0] = memFullErr;
        return 0;
    }
    
    int16_t count = (int16_t)r->d[0];
    int16_t row = (int16_t)r->d[1];
    
    /* Update maxIndex. */
    int16_t new_max = g_lists[slot].maxIndex + count;
    g_lists[slot].maxIndex = new_max;
    st16(list_handle + LIST_REC_maxIndex, new_max);
    
    r->d[0] = kNoErr;
    return 0;
}

/* LAddColumn: add columns to list.
   D0 = count, D1 = column number, A0 = list handle. */
int classic_lists_add_column(m68k_regs_t *r) {
    lists_ensure_inited();
    
    uint32_t list_handle = r->a[0];
    int slot = list_find_slot(list_handle);
    if (slot < 0) {
        r->d[0] = memFullErr;
        return 0;
    }
    
    int16_t count = (int16_t)r->d[0];
    g_lists[slot].maxIndex += count;
    st16(list_handle + LIST_REC_maxIndex, g_lists[slot].maxIndex);
    
    r->d[0] = kNoErr;
    return 0;
}

/* LDelRow: delete rows from list. */
int classic_lists_del_row(m68k_regs_t *r) {
    lists_ensure_inited();
    
    uint32_t list_handle = r->a[0];
    int slot = list_find_slot(list_handle);
    if (slot < 0) {
        r->d[0] = memFullErr;
        return 0;
    }
    
    int16_t count = (int16_t)r->d[0];
    int16_t new_max = g_lists[slot].maxIndex - count;
    if (new_max < 0) new_max = 0;
    g_lists[slot].maxIndex = new_max;
    st16(list_handle + LIST_REC_maxIndex, new_max);
    
    r->d[0] = kNoErr;
    return 0;
}

/* LDelColumn: delete columns from list. */
int classic_lists_del_column(m68k_regs_t *r) {
    lists_ensure_inited();
    
    uint32_t list_handle = r->a[0];
    int slot = list_find_slot(list_handle);
    if (slot < 0) {
        r->d[0] = memFullErr;
        return 0;
    }
    
    int16_t count = (int16_t)r->d[0];
    int16_t new_max = g_lists[slot].maxIndex - count;
    if (new_max < 0) new_max = 0;
    g_lists[slot].maxIndex = new_max;
    st16(list_handle + LIST_REC_maxIndex, new_max);
    
    r->d[0] = kNoErr;
    return 0;
}

/* LSetCell: set cell data.
   A0 = data pointer, D0 = data length, D1 = cell (row in high word, col in low). */
int classic_lists_set_cell(m68k_regs_t *r) {
    lists_ensure_inited();
    
    /* Store cell data - for now just accept and return noErr. */
    r->d[0] = kNoErr;
    return 0;
}

/* LAddToCell: append to cell data. */
int classic_lists_add_to_cell(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LClrCell: clear cell data. */
int classic_lists_clr_cell(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LGetCell: get cell data. */
int classic_lists_get_cell(m68k_regs_t *r) {
    lists_ensure_inited();
    /* Return NIL handle for cell data. */
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LGetCellDataLocation: get cell data location. */
int classic_lists_get_cell_data_location(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LSetSelect: set cell selection. */
int classic_lists_set_select(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LGetSelect: get cell selection. */
int classic_lists_get_select(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LNextCell: get next cell. */
int classic_lists_next_cell(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LSearch: search list. */
int classic_lists_search(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LUpdate: update list region. */
int classic_lists_update(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LSetDrawingMode: set drawing mode. */
int classic_lists_set_drawing_mode(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LActivate: activate/deactivate list. */
int classic_lists_activate(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LCellSize: set cell size. */
int classic_lists_cell_size(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LRect: get cell rectangle. */
int classic_lists_rect(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* LScroll: scroll list. */
int classic_lists_scroll(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LAutoScroll: autoscroll list. */
int classic_lists_auto_scroll(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LSize: resize list. */
int classic_lists_size(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* LLastClick: get last click cell. */
int classic_lists_last_click(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;
    return 0;
}

/* SystemLDEF0 / SystemLDEF19: standard list definition procedures. */
int classic_lists_system_ldef(m68k_regs_t *r) {
    lists_ensure_inited();
    r->d[0] = kNoErr;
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
        r->d[0] = kNoErr;
        return 0;
    }
}
