#ifndef CLASSIC68K_CLASSIC_ALIAS_H
#define CLASSIC68K_CLASSIC_ALIAS_H

#include <stdint.h>
#include "m68k.h"

/* classic_alias.h - Alias Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Alias Manager traps: FSNewAlias, FSResolveAlias,
 * FSGetAliasInfo, GetAliasSize.
 *
 * Alias records stored in application heap via classic_mem_newhandle.
 * Resolution tries: parent dir + name → file ID → full path.
 */

#define CLASSIC_ALIAS_MAX 16

/* Alias Manager trap words (registered in traps.tsv). */
#define TRAP_FSNewAlias      0xA9B0u   /* FSNewAlias */
#define TRAP_FSResolveAlias  0xA9B1u   /* FSResolveAlias */
#define TRAP_FSGetAliasInfo  0xA9B2u   /* FSGetAliasInfo */
#define TRAP_GetAliasSize    0xA9B3u   /* GetAliasSize */

/* Alias Manager error codes. */
#define kNoErr          0
#define kParamErr       -50
#define kMemFullErr     -108
#define fnfErr          -43   /* file not found */
#define nsvErr          -35   /* no such volume */
#define paramErr        -50

/* Initialize Alias Manager. */
void classic_alias_init(void);

/* Shut down Alias Manager. */
void classic_alias_shutdown(void);

/* Dispatch an Alias Manager trap. `trap_word` is the A-line trap word.
   Returns 0 on success, -1 on error. */
int classic_alias_dispatch(m68k_regs_t *r, uint16_t trap_word);

#endif /* CLASSIC68K_CLASSIC_ALIAS_H */
