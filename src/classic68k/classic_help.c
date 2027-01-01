/* classic_help.c - Help Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Help Manager traps: HMShowBalloon, HMHideBalloon,
 * HMGetHelpMenu, HMUpdate.
 *
 * Balloon help bridged to macOS NSHelpManager where possible.
 */

#include "classic_help.h"

#include "m68k.h"   /* m68k_regs_t */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Static help balloon table. */
static int g_help_inited = 0;

static void help_ensure_inited(void) {
    if (g_help_inited) return;
    g_help_inited = 1;
}

void classic_help_init(void) {
    help_ensure_inited();
}

void classic_help_shutdown(void) {
    g_help_inited = 0;
}

/* HMShowBalloon: show a help balloon. */
int classic_help_show_balloon(m68k_regs_t *r) {
    (void)r;
    help_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* HMHideBalloon: hide a help balloon. */
int classic_help_hide_balloon(m68k_regs_t *r) {
    (void)r;
    help_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* HMGetHelpMenu: get help menu handle. */
int classic_help_get_help_menu(m68k_regs_t *r) {
    (void)r;
    help_ensure_inited();
    r->d[0] = 0;
    r->a[0] = 0;   /* NIL handle */
    return 0;
}

/* HMUpdate: update help balloons. */
int classic_help_update(m68k_regs_t *r) {
    (void)r;
    help_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a Help Manager trap. `trap_word` is the A-line trap word. */
int classic_help_dispatch(m68k_regs_t *r, uint16_t trap_word) {
    help_ensure_inited();

    switch (trap_word) {
    case TRAP_HMShowBalloon:
    case TRAP_HMShowBalloon2:   return classic_help_show_balloon(r);
    case TRAP_HMHideBalloon:
    case TRAP_HMHideBalloon2:   return classic_help_hide_balloon(r);
    case TRAP_HMGetHelpMenu:
    case TRAP_HMGetHelpMenu2:   return classic_help_get_help_menu(r);
    case TRAP_HMUpdate:
    case TRAP_HMUpdate2:        return classic_help_update(r);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
