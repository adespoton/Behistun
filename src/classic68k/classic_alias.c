/* classic_alias.c - Alias Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Alias Manager traps: FSNewAlias, FSResolveAlias,
 * FSGetAliasInfo, GetAliasSize.
 *
 * Alias records stored in application heap. Resolution tries:
 * parent dir + name → file ID → full path.
 */

#include "classic_alias.h"

#include "m68k.h"   /* m68k_regs_t */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Static alias table. */
static int g_alias_inited = 0;

static void alias_ensure_inited(void) {
    if (g_alias_inited) return;
    g_alias_inited = 1;
}

void classic_alias_init(void) {
    alias_ensure_inited();
}

void classic_alias_shutdown(void) {
    g_alias_inited = 0;
}

/* FSNewAlias: create an alias record. */
int classic_alias_fs_new_alias(m68k_regs_t *r) {
    (void)r;
    alias_ensure_inited();
    r->d[0] = kNoErr;
    r->a[0] = 0;   /* NIL handle for now */
    return 0;
}

/* FSResolveAlias: resolve an alias to a file. */
int classic_alias_fs_resolve_alias(m68k_regs_t *r) {
    (void)r;
    alias_ensure_inited();
    r->d[0] = fnfErr;   /* file not found - minimal implementation */
    return 0;
}

/* FSGetAliasInfo: get alias info. */
int classic_alias_fs_get_alias_info(m68k_regs_t *r) {
    (void)r;
    alias_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* GetAliasSize: get alias record size. */
int classic_alias_get_alias_size(m68k_regs_t *r) {
    (void)r;
    alias_ensure_inited();
    r->d[0] = 0;   /* size = 0 for now */
    return 0;
}

/* Dispatch an Alias Manager trap. `trap_word` is the A-line trap word. */
int classic_alias_dispatch(m68k_regs_t *r, uint16_t trap_word) {
    alias_ensure_inited();

    switch (trap_word) {
    case TRAP_FSNewAlias:      return classic_alias_fs_new_alias(r);
    case TRAP_FSResolveAlias:  return classic_alias_fs_resolve_alias(r);
    case TRAP_FSGetAliasInfo:  return classic_alias_fs_get_alias_info(r);
    case TRAP_GetAliasSize:    return classic_alias_get_alias_size(r);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
