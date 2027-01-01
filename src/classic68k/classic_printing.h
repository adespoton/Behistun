#ifndef CLASSIC68K_CLASSIC_PRINTING_H
#define CLASSIC68K_CLASSIC_PRINTING_H

#include <stdint.h>
#include "m68k.h"

/* classic_printing.h - Printing Manager for classic Mac 68k runtime.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Printing Manager traps (PrGlue dispatch at 0xA8FD).
 * Print records (TPrint, 120 bytes) and print ports (TPrPort, 178 bytes)
 * are stored in the application heap via classic_mem_newhandle.
 *
 * Output: Core Graphics PDF context via print_to_pdf() helper.
 */

#define CLASSIC_PRINT_MAX_JOBS 16

/* PrGlue dispatch selectors. */
enum {
    kPrOpen          = 0xC8,
    kPrClose         = 0xD0,
    kPrPrintDefault  = 0xD8,
    kPrDlgMain       = 0x4A,
    kPrOpenDoc       = 0x04,
    kPrOpenPage      = 0x01,
    kPrCloseDoc      = 0x05,   /* was 0x04 - conflict with kPrOpenDoc */
    kPrClosePage     = 0x02,   /* was 0x01 - conflict with kPrOpenPage */
    kPrPicFile       = 0x06,
    kPrError         = 0xBA,
    kPrSetDefault    = 0xDC,   /* was 0xD8 - conflict with kPrPrintDefault */
    kPrDrvrOpen      = 0x01,
    kPrDrvrClose     = 0x02,
    kPrDrvrPrime     = 0x03,
    kPrDrvrStatus    = 0x04,
    kPrDrvrControl   = 0x05,
};

/* Printing Manager error codes. */
#define kNoErr          0
#define kParamErr       -50
#define kMemFullErr     -108
#define kNoPrintersErr  -1795
#define kPrinterNotFoundErr -1796

/* Initialize Printing Manager. */
void classic_printing_init(void);

/* Shut down Printing Manager. */
void classic_printing_shutdown(void);

/* Dispatch a PrGlue trap. `selector` is the D0 high word.
   Returns 0 on success, -1 on error. */
int classic_printing_dispatch(m68k_regs_t *r, uint32_t selector);

#endif /* CLASSIC68K_CLASSIC_PRINTING_H */
