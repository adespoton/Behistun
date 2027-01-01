/* classic_edition.c - Edition Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Edition Manager traps: EditionNew, EditionOpen,
 * EditionClose, EditionRead, EditionWrite, EditionScroll,
 * EditionWriteToWindow, EditionGetFormat, EditionSetFormat.
 * All headless stubs returning noErr.
 */

#include "classic_edition.h"

#include "m68k.h"   /* m68k_regs_t */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

#ifndef kNoErr
#define kNoErr 0
#endif

/* Static edition table. */
static int g_edition_inited = 0;

static void edition_ensure_inited(void) {
    if (g_edition_inited) return;
    g_edition_inited = 1;
}

void classic_edition_init(void) {
    edition_ensure_inited();
}

void classic_edition_shutdown(void) {
    g_edition_inited = 0;
}

/* EditionNew: create edition container. */
int classic_edition_edition_new(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionOpen: open edition container. */
int classic_edition_edition_open(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionClose: close edition container. */
int classic_edition_edition_close(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionRead: read edition data. */
int classic_edition_edition_read(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionWrite: write edition data. */
int classic_edition_edition_write(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionScroll: scroll edition window. */
int classic_edition_edition_scroll(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionGetFormat: get edition format. */
int classic_edition_edition_get_format(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* EditionSetFormat: set edition format. */
int classic_edition_edition_set_format(m68k_regs_t *r) {
    (void)r;
    edition_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch an Edition Manager trap. `trap_word` is the A-line trap word. */
int classic_edition_dispatch(m68k_regs_t *r, uint16_t trap_word) {
    edition_ensure_inited();

    switch (trap_word) {
    case 0xA439:   /* EditionNew */
        return classic_edition_edition_new(r);
    case 0xA43A:   /* EditionOpen */
        return classic_edition_edition_open(r);
    case 0xA43B:   /* EditionClose */
        return classic_edition_edition_close(r);
    case 0xA43D:   /* EditionRead */
        return classic_edition_edition_read(r);
    case 0xA43E:   /* EditionWrite */
        return classic_edition_edition_write(r);
    case 0xA43F:   /* EditionScroll */
        return classic_edition_edition_scroll(r);
    case 0xA440:   /* EditionGetFormat */
        return classic_edition_edition_get_format(r);
    case 0xA441:   /* EditionSetFormat */
        return classic_edition_edition_set_format(r);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
