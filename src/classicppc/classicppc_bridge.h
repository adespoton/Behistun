#ifndef CLASSICPPC_BRIDGE_H
#define CLASSICPPC_BRIDGE_H

#include <stdint.h>

/* classicppc_bridge.h - PPC to 68k trap bridge (refactor).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * When PPC code executes an A-line trap that the PPC dispatcher doesn't
 * handle, this bridge maps PPC registers to 68k registers, calls the
 * shared 68k trap dispatcher (classic_dispatch_trap), and maps results
 * back to PPC registers.  This lets us maintain trap implementations in
 * one place (the 68k dispatcher) rather than duplicating them for PPC.
 *
 * Register mapping (classic Mac OS calling convention):
 *   PPC gpr[3]  -> 68k d[0]  (result / arg 1)
 *   PPC gpr[4]  -> 68k d[1]  (arg 2)   / A5
 *   PPC gpr[5]  -> 68k d[2]  (arg 3)
 *   PPC gpr[6]  -> 68k d[3]  (arg 4)
 *   PPC gpr[7]  -> 68k a[0]  (arg 5 / ptr)
 *   PPC gpr[8]  -> 68k a[1]  (arg 6 / ptr)
 *   PPC gpr[9]  -> 68k a[2]  (arg 7 / ptr)
 *   PPC gpr[10] -> 68k a[3]  (arg 8 / ptr)
 *
 * After dispatch:
 *   68k d[0] -> PPC gpr[3] (result)
 *   68k a[0] -> PPC gpr[7] (handle/pointer result)
 *   68k a[5] -> PPC gpr[4] (A5)
 */

#ifdef __cplusplus
extern "C" {
#endif

/* Dispatch a PPC A-line trap through the 68k trap dispatcher.
 *
 * `ppc_cpu` is the PPC CPU whose registers hold the trap arguments.
 * `trap_word` is the A-line trap word.  `*result` receives the dispatch
 * outcome (CLASSICPPC_DISPATCH_OK / EXIT / ERROR).
 *
 * Returns 0 on success, -1 on error.  PPC registers are updated in place
 * with the trap's results.
 */
int classicppc_bridge_to_68k(void *ppc_cpu,
                             uint16_t trap_word,
                             int *result);

#ifdef __cplusplus
}
#endif

#endif /* CLASSICPPC_BRIDGE_H */
