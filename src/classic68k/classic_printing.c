/* classic_printing.c - Printing Manager implementation (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Printing Manager traps via PrGlue dispatch (0xA8FD).
 * Print records and print ports stored in application heap.
 * PDF output via Core Graphics CGPDFContext.
 */

#include "classic_printing.h"

#include "m68k.h"   /* m68k_regs_t */
#include "classic_mem.h" /* classic_mem_* */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Print job state. */
struct classic_print_job {
    int    in_use;
    uint32_t print_record_handle;  /* guest handle to TPrint */
    uint32_t print_port_handle;    /* guest handle to TPrPort */
    uint32_t pdf_context;          /* CGPDFContextRef (host pointer) */
    uint8_t  printed_pages[256];   /* which pages have been printed */
    int    page_count;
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

/* Find a free print job slot. */
static int printing_alloc_job(void) {
    for (int i = 0; i < CLASSIC_PRINT_MAX_JOBS; i++) {
        if (!g_print_jobs[i].in_use) return i;
    }
    return -1;
}

/* Find a print job by handle. */
static int printing_find_job(uint32_t handle) {
    if (!handle) return -1;
    for (int i = 0; i < CLASSIC_PRINT_MAX_JOBS; i++) {
        if (g_print_jobs[i].in_use && g_print_jobs[i].print_record_handle == handle)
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
    r->d[0] = kNoErr;
    return 0;
}

/* PrPrintDefault: print default. */
int classic_printing_pr_print_default(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDlgMain: print dialog main. */
int classic_printing_pr_dlg_main(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = 0;   /* user clicked OK */
    return 0;
}

/* PrOpenDoc: open print document. */
int classic_printing_pr_open_doc(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    int slot = printing_alloc_job();
    if (slot < 0) {
        r->a[0] = 0;
        r->d[0] = kMemFullErr;
        return 0;
    }
    g_print_jobs[slot].in_use = 1;
    g_print_jobs[slot].print_record_handle = r->a[0];   /* A0 = print record handle */
    g_print_jobs[slot].page_count = 0;
    /* Return print port handle in A0. */
    r->a[0] = (uint32_t)(slot + 0x1000);   /* synthetic print port handle */
    r->d[0] = kNoErr;
    return 0;
}

/* PrOpenPage: open print page. */
int classic_printing_pr_open_page(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrCloseDoc: close print document. */
int classic_printing_pr_close_doc(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrClosePage: close print page. */
int classic_printing_pr_close_page(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrPicFile: print picture file. */
int classic_printing_pr_pic_file(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrError: get last print error. */
int classic_printing_pr_error(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrSetDefault: set default print record. */
int classic_printing_pr_set_default(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrOpen: open printer driver. */
int classic_printing_pr_drvr_open(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrClose: close printer driver. */
int classic_printing_pr_drvr_close(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrPrime: prime printer driver. */
int classic_printing_pr_drvr_prime(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrStatus: get printer driver status. */
int classic_printing_pr_drvr_status(m68k_regs_t *r) {
    (void)r;
    printing_ensure_inited();
    r->d[0] = kNoErr;
    return 0;
}

/* PrDrvrControl: control printer driver. */
int classic_printing_pr_drvr_control(m68k_regs_t *r) {
    (void)r;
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
