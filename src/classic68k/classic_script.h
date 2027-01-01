#ifndef CLASSIC68K_CLASSIC_SCRIPT_H
#define CLASSIC68K_CLASSIC_SCRIPT_H

#include <stdint.h>
#include "m68k.h"

/* classic_script.h - Script Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Script Manager traps via ScriptUtil dispatch (0xA8B5).
 * Roman script only (matches Classetta's macrt.toolbox.script model).
 * Character classification, case mapping, word/line breaking.
 */

#define CLASSIC_SCRIPT_VERSION 0x0700   /* Script Manager 7.0 */

/* Script Manager trap word. */
#define TRAP_ScriptUtil 0xA8B5u

/* Script Manager selectors (D0). */
enum {
    kFontScript      = 0x00,
    kCharByte        = 0x01,
    kCharType        = 0x02,
    kTransliterate   = 0x03,
    kIntlScript      = 0x04,
    kFontScriptFlags = 0x05,
    kGetScriptManagerVersion = 0x06,
    kGetScriptVariable = 0x07,
    kSetScriptVariable = 0x08,
    kGetEnvirons       = 0x09,
    kDateToSeconds   = 0x0A,
    kSecondsToDate   = 0x0B,
    kTieSeq          = 0x0C,
    kIUDateString    = 0x0D,
    kIUTimeString    = 0x0E,
    kIUGetIntl       = 0x0F,
    kIUSetIntl       = 0x10,
    kIUMagString     = 0x11,
    kIUMagIDString   = 0x12,
    kFindWord        = 0x13,
    kStripText       = 0x14,
    kHiWord          = 0x15,
    kLoWord          = 0x16,
    kFetchIntl       = 0x17,
    kValidDate       = 0x18,
    kInvalidDate     = 0x19,
    kLongDateString  = 0x1A,
    kShortDateString = 0x1B,
    kLongTimeString  = 0x1C,
    kShortTimeString = 0x1D,
    kGetString       = 0x1E,
    kStringWidth     = 0x1F,
    kDrawJust        = 0x20,
    kMeasureJust     = 0x21,
    kJust            = 0x22,
    kCheckIntl       = 0x23,
    kTestExtra       = 0x24,
    kTestFont        = 0x25,
    kTestIcon        = 0x26,
};

/* Initialize Script Manager. */
void classic_script_init(void);

/* Shut down Script Manager. */
void classic_script_shutdown(void);

/* Dispatch a Script Manager trap (ScriptUtil at 0xA8B5).
   Returns 0 on success, -1 on error. */
int classic_script_dispatch(m68k_regs_t *r, uint16_t selector);

#endif /* CLASSIC68K_CLASSIC_SCRIPT_H */
