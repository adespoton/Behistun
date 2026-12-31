/* classic_scrap.m - Scrap Manager implementation using NSPasteboard (Phase 6).
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classetta.
 *
 * Implements Scrap Manager traps using NSPasteboard for host clipboard
 * integration.  Scrap data is stored in a static buffer and mirrored to
 * the host general pasteboard.
 */

#import <Cocoa/Cocoa.h>

#include "classic_scrap.h"

#include "ppcx.h"   /* g_mem, ld32, st32, ld16, st16, mem_mapped, memcpy to guest */

#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Static scrap buffer. */
static uint8_t g_scrap_buf[CLASSIC_SCRAP_MAX_SIZE];
static uint32_t g_scrap_size = 0;
static int g_scrap_inited = 0;

/* Synthetic scrap handle: a fixed guest address pointing into low memory. */
#define SCRAP_HANDLE_GUEST_ADDR 0x00201000u

void classic_scrap_init(void) {
    if (g_scrap_inited) return;
    memset(g_scrap_buf, 0, sizeof(g_scrap_buf));
    g_scrap_size = 0;
    g_scrap_inited = 1;
}

void classic_scrap_shutdown(void) {
    memset(g_scrap_buf, 0, sizeof(g_scrap_buf));
    g_scrap_size = 0;
    g_scrap_inited = 0;
}

int classic_scrap_zero(void) {
    if (!g_scrap_inited) classic_scrap_init();
    g_scrap_size = 0;
    memset(g_scrap_buf, 0, sizeof(g_scrap_buf));
    /* Clear the host pasteboard too. */
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    return 0;   /* noErr */
}

int classic_scrap_info(uint32_t info_ptr) {
    if (!g_scrap_inited) classic_scrap_init();
    if (!mem_mapped(info_ptr, 20)) return -1;
    /* ScrapInfo record: scrapSize(4), scrapHandle(4), scrapCount(4),
       scrapState(4), scrapName(4) */
    st32(info_ptr, g_scrap_size);                    /* scrapSize */
    st32(info_ptr + 4, SCRAP_HANDLE_GUEST_ADDR);     /* scrapHandle */
    st32(info_ptr + 8, 0);                           /* scrapCount */
    st32(info_ptr + 12, 0);                          /* scrapState */
    st32(info_ptr + 16, 0);                          /* scrapName */
    return 0;   /* noErr */
}

int classic_scrap_get(uint32_t *handle_out) {
    if (!g_scrap_inited) classic_scrap_init();
    if (!handle_out) return -1;
    /* Return synthetic handle pointing to scrap data in guest memory. */
    *handle_out = SCRAP_HANDLE_GUEST_ADDR;
    return 0;   /* noErr */
}

int classic_scrap_put(uint32_t src_ptr, uint32_t length) {
    if (!g_scrap_inited) classic_scrap_init();
    if (!src_ptr || length == 0 || length > CLASSIC_SCRAP_MAX_SIZE) return -1;
    if (!mem_mapped(src_ptr, length)) return -1;

    /* Copy data from guest memory to static buffer. */
    for (uint32_t i = 0; i < length; i++) {
        g_scrap_buf[i] = ld8(src_ptr + i);
    }
    g_scrap_size = length;

    /* Mirror to host pasteboard as a string (UTF-8). */
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    [pb clearContents];
    NSString *str = [[NSString alloc] initWithBytes:g_scrap_buf
                                             length:g_scrap_size
                                           encoding:NSUTF8StringEncoding];
    if (str) {
        [pb setString:str forType:NSPasteboardTypeString];
    }

    return 0;   /* noErr */
}
