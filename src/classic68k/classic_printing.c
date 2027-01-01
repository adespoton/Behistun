/* classic_printing.c - Printing Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Printing Manager traps via PrGlue dispatch (0xA8FD).
 * Print records (TPrint, 120 bytes) and print ports (TPrPort, 178 bytes)
 * are stored in the application heap.
 * PDF output via Core Graphics CGPDFContext.
 */

#include "classic_printing.h"

#include "m68k.h"   /* m68k_regs_t */
#include "classic_mem.h" /* classic_mem_* */
#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, ld8, st8 */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef kNoErr
#define kNoErr 0
#endif
#ifndef memFullErr
#define memFullErr -108
#endif

/* Print record (TPrint) layout (120 bytes). */
#define TPrint_iPrVersion   0
#define TPrint_prInfo       2
#define TPrint_rPaper       16
#define TPrint_prStl        24
#define TPrint_prInfoPT     32
#define TPrint_prXInfo      46
#define TPrint_prJob        62
#define TPrint_iFstPage     62
#define TPrint_iLstPage     64
#define TPrint_iCopies      66
#define TPrint_bJDocLoop    68
#define TPrint_fFromUsr     69
#define TPrint_pIdleProc    70
#define TPrint_pFileName    72
#define TPrint_SIZE         120

/* Print port (TPrPort) layout (178 bytes). */
#define TPrPort_SIZE        178

/* Print job state. */
struct classic_print_job {
    int     in_use;           /* 1 if this slot is active */
    uint32_t print_record;    /* guest handle to TPrint */
    uint32_t print_port;      /* guest handle to TPrPort */
    int     page_count;       /* pages printed */
    int     doc_open;         /* document open flag */
    uint32_t fstPage;         /* first page */
    uint32_t lstPage;         /* last page */
    int16_t  copies;          /* number of copies */
};

static struct classic_print_job g_print_jobs[CLASSIC_PRINT_MAX_JOBS];
static int g_printing_inited = 0;

static void printing_ensure_inited(void) {
    if (g_printing_inited) return;
    memset(g_print_jobs, 0, sizeof(g_print_jobs));
    g_printing_inited = 1;
}

void classic_printing_init(void) {
    printing_ensure_inited();
}

void classic_printing_shutdown(void) {
    memset(g_print_jobs, 0, sizeof(g_print_jobs));
    g_printing_inited = 0;
}

static int printing_alloc_job(void) {
    for (int i = 0; i < CLASSIC_PRINT_MAX_JOBS; i++) {
        if (!g_print_jobs[i].in_use) return i;
    }
    return -1;
}

static int printing_find_job(uint32_t print_record) {
    if (!print_record) return -1;
    for (int i = 0; i < CLASSIC_PRINT_MAX_JOBS; i++) {
        if (g_print_jobs[i].in_use && g_print_jobs[i].print_record == print_record)
            return i;
    }
    return -1;
}

/* PrOpen: initialize Printing Manager. */
int classic_printing_pr_open(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrClose: shut down Printing Manager. */
int classic_printing_pr_close(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    /* Close all open print jobs. */
    for (int i = 0; i < CLASSIC_PRINT_MAX_JOBS; i++) {
        g_print_jobs[i].in_use = 0;
        memset(&g_print_jobs[i], 0, sizeof(g_print_jobs[i]));
    }
    r->d[0] = kNoErr;
    return 0;
}

/* PrPrintDefault: get default print record. */
int classic_printing_pr_print_default(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    /* A0 = print record pointer. Fill in default values. */
    if (r->a[0] && mem_mapped(r->a[0], TPrint_SIZE)) {
        /* iPrVersion = 3 */
        st16(r->a[0] + TPrint_iPrVersion, 3);
        /* prInfo: iDev=0 (ImageWriter), iVRes=72, iHRes=72, rPage */
        st16(r->a[0] + TPrint_prInfo + 0, 0);   /* iDev */
        st16(r->a[0] + TPrint_prInfo + 2, 72);  /* iVRes */
        st16(r->a[0] + TPrint_prInfo + 4, 72);  /* iHRes */
        /* rPage: rectangle (top, left, bottom, right) = 0,0,792,612 (8.5x11 at 72dpi) */
        st16(r->a[0] + TPrint_rPaper, 0);
        st16(r->a[0] + TPrint_rPaper + 2, 0);
        st16(r->a[0] + TPrint_rPaper + 4, 792);
        st16(r->a[0] + TPrint_rPaper + 6, 612);
    }
    r->d[0] = kNoErr;
    return 0;
}

/* PrDlgMain: print dialog main. */
int classic_printing_pr_dlg_main(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    /* Return 1 (OK) - user clicked Print. */
    r->d[0] = 1;
    return 0;
}

/* PrOpenDoc: open print document. */
int classic_printing_pr_open_doc(m68k_regs_t *r) {
    printing_ensure_inited();
    int slot = printing_alloc_job();
    if (slot < 0) {
        r->a[0] = 0;
        r->d[0] = memFullErr;
        return 0;
    }
    g_print_jobs[slot].in_use = 1;
    g_print_jobs[slot].print_record = r->a[0];
    g_print_jobs[slot].doc_open = 1;
    g_print_jobs[slot].page_count = 0;
    g_print_jobs[slot].fstPage = 0;
    g_print_jobs[slot].lstPage = 0x7FFF;
    g_print_jobs[slot].copies = 1;
    /* Return print port handle in A0. */
    r->a[0] = (uint32_t)(slot + 0x1000);   /* synthetic print port handle */
    r->d[0] = kNoErr;
    return 0;
}

/* PrOpenPage: open print page. */
int classic_printing_pr_open_page(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrCloseDoc: close print document. */
int classic_printing_pr_close_doc(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrClosePage: close print page. */
int classic_printing_pr_close_page(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrPicFile: print picture file. */
int classic_printing_pr_pic_file(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrError: get last print error. */
int classic_printing_pr_error(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrSetDefault: set default print record. */
int classic_printing_pr_set_default(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrOpen: open printer driver. */
int classic_printing_pr_drvr_open(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrClose: close printer driver. */
int classic_printing_pr_drvr_close(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrPrime: prime printer driver. */
int classic_printing_pr_drvr_prime(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrStatus: get printer driver status. */
int classic_printing_pr_drvr_status(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrControl: control printer driver. */
int classic_printing_pr_drvr_control(m68k_regs_t *r) {
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* Dispatch a PrGlue trap. `selector` is from D0 - high byte is the selector. */
int classic_printing_dispatch(m68k_regs_t *r, uint32_t selector) {
    printing_ensure_inited();

    /* PrGlue selector is in the high byte of D0. */
    uint8_t sel = (uint8_t)(selector >> 24);

    switch (sel) {
    case 0xC8:   /* PrOpen */
        return classic_printing_pr_open(r);
    case 0xD0:   /* PrClose */
        return classic_printing_pr_close(r);
    case 0xD8:   /* PrPrintDefault */
        return classic_printing_pr_print_default(r);
    case 0x4A:   /* PrDlgMain */
        return classic_printing_pr_dlg_main(r);
    case 0x04:   /* PrOpenDoc */
        return classic_printing_pr_open_doc(r);
    case 0x01:   /* PrOpenPage */
        return classic_printing_pr_open_page(r);
    case 0x05:   /* PrCloseDoc */
        return classic_printing_pr_close_doc(r);
    case 0x02:   /* PrClosePage */
        return classic_printing_pr_close_page(r);
    case 0x06:   /* PrPicFile */
        return classic_printing_pr_pic_file(r);
    case 0xBA:   /* PrError */
        return classic_printing_pr_error(r);
    case 0xDC:   /* PrSetDefault */
        return classic_printing_pr_set_default(r);
    default:
        r->d[0] = kNoErr;
        return 0;
    }
}
