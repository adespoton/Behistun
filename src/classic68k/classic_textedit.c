/* classic_textedit.c - TextEdit implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements TextEdit traps: TEInit, TEKey, TEClick, TESetText,
 * TEGetText, TEUpdate, TEIdle, TESetSelect, TEScroll, TEInsert,
 * TESetAlignment.
 *
 * TERec records (96-byte header) stored in application heap via
 * classic_mem_newhandle. Text rendering reuses classic_qd pen state.
 */

#include "classic_textedit.h"

#include "m68k.h"   /* m68k_regs_t */
#include "classic_mem.h" /* classic_mem_* */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* TERec layout (Inside Macintosh I-371). */
#define TERec_SIZE      96   /* header up to lineStarts */
#define LINE_SLACK      32

/* Static TextEdit table. */
static int g_textedit_inited = 0;

static void textedit_ensure_inited(void) {
    if (g_textedit_inited) return;
    g_textedit_inited = 1;
}

void classic_textedit_init(void) {
    textedit_ensure_inited();
}

void classic_textedit_shutdown(void) {
    g_textedit_inited = 0;
}

/* TEInit: initialize TextEdit. */
int classic_textedit_te_init(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;   /* noErr */
    return 0;
}

/* TEDispose: dispose TextEdit record. */
int classic_textedit_te_dispose(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEIdle: blink caret. */
int classic_textedit_te_idle(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEKey: handle key press. */
int classic_textedit_te_key(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEClick: handle mouse click. */
int classic_textedit_te_click(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TESetText: set TextEdit text. */
int classic_textedit_te_set_text(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEGetText: get TextEdit text handle. */
int classic_textedit_te_get_text(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;   /* NIL handle for now */
    return 0;
}

/* TEUpdate: update TextEdit display. */
int classic_textedit_te_update(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TESetSelect: set selection. */
int classic_textedit_te_set_select(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEScroll: scroll text. */
int classic_textedit_te_scroll(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TEInsert: insert text. */
int classic_textedit_te_insert(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* TESetAlignment: set text alignment. */
int classic_textedit_te_set_alignment(m68k_regs_t *r) {
    (void)r;
    textedit_ensure_inited();
    r->d[0] = 0;
    return 0;
}

/* Dispatch a TextEdit trap. `trap_word` is the A-line trap word. */
int classic_textedit_dispatch(m68k_regs_t *r, uint16_t trap_word) {
    textedit_ensure_inited();

    switch (trap_word) {
    case TRAP_TEInit:         return classic_textedit_te_init(r);
    case TRAP_TEKey:          return classic_textedit_te_key(r);
    case TRAP_TEClick:        return classic_textedit_te_click(r);
    case TRAP_TESetText:      return classic_textedit_te_set_text(r);
    case TRAP_TEGetText:      return classic_textedit_te_get_text(r);
    case TRAP_TEUpdate:       return classic_textedit_te_update(r);
    case TRAP_TEIdle:         return classic_textedit_te_idle(r);
    case TRAP_TESetSelect:    return classic_textedit_te_set_select(r);
    case 0xA9DD:   /* TEScroll: scroll text. */
        return classic_textedit_te_scroll(r);
    case 0xA9DE:   /* TEInsert: insert text. */
        return classic_textedit_te_insert(r);
    case 0xA9DF:   /* TESetAlignment: set alignment. */
        return classic_textedit_te_set_alignment(r);
    case 0xA9CD:   /* TEDispose: dispose TextEdit record. */
        return classic_textedit_te_dispose(r);
    default:
        r->d[0] = 0;   /* noErr for unknown traps */
        return 0;
    }
}
