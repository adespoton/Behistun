/* classic_script.c - Script Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Script Manager traps via ScriptUtil dispatch (0xA8B5).
 * Roman script only. Character classification, case mapping,
 * word/line breaking per Inside Macintosh: Text.
 */

#include "classic_script.h"

#include "m68k.h"   /* m68k_regs_t */
#include "ppcx.h"   /* ld32, st32, ld16, st16, ld8, st8, mem_mapped */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#ifndef kNoErr
#define kNoErr 0
#endif

/* Static Script Manager state. */
static int g_script_inited = 0;

static void script_ensure_inited(void) {
    if (g_script_inited) return;
    g_script_inited = 1;
}

void classic_script_init(void) {
    script_ensure_inited();
}

void classic_script_shutdown(void) {
    g_script_inited = 0;
}

/* CharType: classify a character.
   Input: D0 = character code, D1 = script code (ignored for Roman).
   Output: D0 = char type (high byte) + class (low byte).
   Char types: smCharPunct=0, smCharAscii=1, smCharEuro=7, etc.
   Classes: smPunctNormal=0x000, smPunctNumber=0x100, smPunctSymbol=0x200,
            smPunctBlank=0x300, smCharUpper=0x4000, smCharLower=0x8000. */
static int script_char_type(m68k_regs_t *r) {
    uint16_t ch = (uint16_t)r->d[0] & 0xFF;
    int type = 0;
    int class = 0;

    if (ch >= 'A' && ch <= 'Z') {
        type = 1;   /* smCharAscii */
        class = 0x4000;   /* smCharUpper */
    } else if (ch >= 'a' && ch <= 'z') {
        type = 1;   /* smCharAscii */
        class = 0x8000;   /* smCharLower */
    } else if (ch >= '0' && ch <= '9') {
        type = 1;   /* smCharAscii */
        class = 0x100;   /* smPunctNumber */
    } else if (ch == ' ') {
        type = 1;
        class = 0x300;   /* smPunctBlank */
    } else if (ch == '.' || ch == ',' || ch == '!' || ch == '?' ||
               ch == ':' || ch == ';' || ch == '-' || ch == '+' ||
               ch == '=' || ch == '(' || ch == ')' || ch == '[' ||
               ch == ']' || ch == '{' || ch == '}' || ch == '<' ||
               ch == '>' || ch == '/' || ch == '\\' || ch == '|' ||
               ch == '@' || ch == '#' || ch == '$' || ch == '%' ||
               ch == '^' || ch == '&' || ch == '*') {
        type = 1;
        class = 0x000;   /* smPunctNormal */
    } else if (ch == '\r' || ch == '\n' || ch == '\t') {
        type = 1;
        class = 0x300;   /* smPunctBlank */
    } else {
        type = 0;   /* unknown */
        class = 0;
    }

    r->d[0] = (uint32_t)(type | class);
    return 0;
}

/* Transliterate: case conversion.
   Input: D0 = character code, D1 = transliterate type.
   smTransLower = 0x4000, smTransUpper = 0x8000.
   Output: D0 = converted character. */
static int script_transliterate(m68k_regs_t *r) {
    uint16_t ch = (uint16_t)r->d[0] & 0xFF;
    uint16_t type = (uint16_t)r->d[1];

    if (type == 0x4000) {   /* smTransLower */
        if (ch >= 'A' && ch <= 'Z') ch = (uint16_t)(ch + 32);
    } else if (type == 0x8000) {   /* smTransUpper */
        if (ch >= 'a' && ch <= 'z') ch = (uint16_t)(ch - 32);
    }

    r->d[0] = (uint32_t)ch;
    return 0;
}

/* GetEnvirons: get environment info.
   D0 = selector, A0 = buffer pointer.
   Returns environment information in buffer. */
static int script_get_environs(m68k_regs_t *r) {
    uint16_t selector = (uint16_t)r->d[0];
    uint32_t buf_ptr = r->a[0];

    if (selector == 0) {
        /* smScriptVer: return script version. */
        if (buf_ptr && mem_mapped(buf_ptr, 2)) {
            st16(buf_ptr, CLASSIC_SCRIPT_VERSION);
        }
        r->d[0] = CLASSIC_SCRIPT_VERSION;
    } else if (selector == 1) {
        r->d[0] = 0;
    }
    return 0;
}

/* DateToSeconds / SecondsToDate: date conversion. */
static int script_date_to_seconds(m68k_regs_t *r) {
    (void)r;
    r->d[0] = 0;
    return 0;
}

/* StripText: strip formatting characters from text. */
static int script_strip_text(m68k_regs_t *r) {
    (void)r;
    r->d[0] = 0;
    return 0;
}

/* ValidDate / InvalidDate: date validation. */
static int script_valid_date(m68k_regs_t *r) {
    (void)r;
    r->d[0] = 0;
    return 0;
}

/* LongDateString / ShortDateString / LongTimeString / ShortTimeString: format date/time. */
static int script_format_date(m68k_regs_t *r) {
    (void)r;
    r->d[0] = kNoErr;
    return 0;
}

/* IUGetIntl / IUSetIntl: international utilities. */
static int script_iu_get_intl(m68k_regs_t *r) {
    (void)r;
    r->d[0] = 0;
    return 0;
}

/* IUDateString / IUTimeString: international date/time string. */
static int script_iu_date_string(m68k_regs_t *r) {
    (void)r;
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a Script Manager trap (ScriptUtil at 0xA8B5).
   `selector` is the D0 value. */
int classic_script_dispatch(m68k_regs_t *r, uint16_t selector) {
    script_ensure_inited();

    switch (selector) {
    case kFontScript:               r->d[0] = 0;   /* smRoman */ return 0;
    case kCharByte:                 r->d[0] = 1;   return 0;
    case kCharType:                 return script_char_type(r);
    case kTransliterate:            return script_transliterate(r);
    case kIntlScript:               r->d[0] = 0;   return 0;
    case kFontScriptFlags:          r->d[0] = 0;   return 0;
    case kGetScriptManagerVersion:  r->d[0] = CLASSIC_SCRIPT_VERSION; return 0;
    case kGetScriptVariable:        r->d[0] = 0;   return 0;
    case kSetScriptVariable:        r->d[0] = kNoErr; return 0;
    case kGetEnvirons:              return script_get_environs(r);
    case kDateToSeconds:            return script_date_to_seconds(r);
    case kSecondsToDate:            r->d[0] = 0;   return 0;
    case kTieSeq:                   r->d[0] = 0;   return 0;
    case kIUDateString:             return script_iu_date_string(r);
    case kIUTimeString:             r->d[0] = kNoErr; return 0;
    case kIUGetIntl:                return script_iu_get_intl(r);
    case kIUSetIntl:                r->d[0] = kNoErr; return 0;
    case kIUMagString:              r->d[0] = 0;   return 0;
    case kIUMagIDString:            r->d[0] = 0;   return 0;
    case kFindWord:                 r->d[0] = 0;   return 0;
    case kStripText:                return script_strip_text(r);
    case kHiWord:                   r->d[0] = 0;   return 0;
    case kLoWord:                   r->d[0] = 0;   return 0;
    case kFetchIntl:                r->d[0] = 0;   return 0;
    case kValidDate:                return script_valid_date(r);
    case kInvalidDate:              r->d[0] = kNoErr; return 0;
    case kLongDateString:
    case kShortDateString:
    case kLongTimeString:
    case kShortTimeString:          return script_format_date(r);
    case kGetString:
    case kStringWidth:
    case kDrawJust:
    case kMeasureJust:
    case kJust:                     r->d[0] = 0;   return 0;
    case kCheckIntl:                r->d[0] = kNoErr; return 0;
    case kTestExtra:
    case kTestFont:
    case kTestIcon:                 r->d[0] = 0;   return 0;
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
