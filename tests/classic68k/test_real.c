/* test_real.c - run real classic Mac software via the classic68k subsystem.
 *
 * Usage: test_real <app-path>
 *   Loads the app at `app-path` (must be a classic 68k CODE-resource app
 *   or CFM app), launches it, runs until ExitToShell or fault.
 *
 * All code is Behistun-owned; no Apple binaries are included.
 */

#include "classic.h"
#include "classic_run.h"
#include "classic68k_bridge.h"
#include "resource_fork.h"

#include "ppcx.h"   /* mem_init, mem_alloc, mem_mapped, st32 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* g_exe_path stub for ppx lib. */
char g_exe_path[1024] = { 0 };

/* sr.o stubs. */
void *srh_file = 0;
void *srh_live = 0;
void *srh_speak = 0;
void *srh_speaking = 0;
void *srh_status = 0;
void *srh_stop = 0;
void *srh_stop_speech = 0;

/* Default CODE 0 size when the resource fork doesn't store an explicit
   length (classic Mac resource forks don't store per-resource lengths). */
#define DEFAULT_CODE0_SIZE 0x00010000u   /* 64 KiB */

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <app-path>\n", argv[0]);
        return 2;
    }
    const char *path = argv[1];

    setvbuf(stderr, NULL, _IONBF, 0);

    mem_init();

    struct classic_app app;
    memset(&app, 0, sizeof(app));

    int rc = classic_recognise_app(&app, path, stderr);
    if (rc == CLASSIC_NOT_CLASSIC) {
        fprintf(stderr, "%s: not a classic CODE/CFM application\n", path);
        return 1;
    }
    if (rc == CLASSIC_ERR_FAILURE) {
        fprintf(stderr, "%s: recognition failure\n", path);
        return 1;
    }
    fprintf(stderr, "Recognised %s: %s (code0_at=0x%08x code0_len=%u cfm=%d)\n",
        path, rc == CLASSIC_IS_CFM ? "CFM" : "CODE",
        app.code0_at, app.code0_len, app.is_cfm);

    if (!app.is_cfm) {
        /* CODE app: extract CODE 0 from the resource fork buffer and copy
           it into guest memory at a known address. */
        uint32_t code0_size = app.code0_len;
        if (code0_size == 0 || code0_size == 0xFFFFFFFFu) {
            code0_size = DEFAULT_CODE0_SIZE;
            fprintf(stderr, "%s: CODE 0 length unknown, using default %u bytes\n",
                path, code0_size);
        }
        const uint8_t *code0_data = app.fork_buf + app.code0_at;
        uint32_t guest_addr = 0x00200000u;
        if (mem_alloc(guest_addr, code0_size, MEM_FIXED) != guest_addr) {
            fprintf(stderr, "%s: cannot map guest memory for CODE 0\n", path);
            classic_free_app(&app);
            return 1;
        }
        memcpy((uint8_t *)(uintptr_t)(g_mem + guest_addr), code0_data, code0_size);
        app.code0_at = guest_addr;
        app.code0_len = code0_size;
        fprintf(stderr, "%s: CODE 0 copied to guest 0x%08x (len=%u)\n",
            path, guest_addr, code0_size);
    }

    struct classic_launch l;
    memset(&l, 0, sizeof(l));

    /* Bridge with no PPC functions registered (headless run, only CLASSIC traps). */
    classic68k_ppc_fn_t empty_fns[1];
    empty_fns[0].name = "none";
    empty_fns[0].fn = 0;
    empty_fns[0].nargs = 0;
    classic68k_bridge_t bridge;
    classic68k_bridge_init(&bridge, NULL, empty_fns, 1, 0x00600000u, 0x1000u);

    if (classic_launch_prepare(&l, &app, &bridge, NULL, stderr) != 0) {
        fprintf(stderr, "%s: launch prepare failed\n", path);
        classic_free_app(&app);
        return 1;
    }

    l.dispatch.bridge = &bridge;
    l.dispatch.cpu = NULL;

    /* Map a large region below CODE 0 so software can jump to addresses
       below CODE 0 without faulting. Map 2MB from 0x0-0x200000. */
    if (!mem_mapped(0x0, 0x200000)) {
        if (mem_alloc(0, 0x200000, MEM_FIXED) != 0) {
            fprintf(stderr, "%s: cannot map low-memory region\n", path);
            classic_launch_free(&l);
            classic_free_app(&app);
            return 1;
        }
    }

    /* Map the application heap so direct memory access works. */
    if (l.mem.app_heap_limit > l.mem.app_heap_start) {
        uint32_t heap_pg_start = l.mem.app_heap_start & 0xFFFFF000u;
        uint32_t heap_pg_end = (l.mem.app_heap_limit + 0xFFFu) & 0xFFFFF000u;
        for (uint32_t pg = heap_pg_start; pg < heap_pg_end; pg += 0x1000u) {
            if (!mem_mapped(pg, 0x1000u)) {
                if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
                    fprintf(stderr, "%s: cannot map application heap page 0x%08x\n", path, pg);
                    classic_launch_free(&l);
                    classic_free_app(&app);
                    return 1;
                }
            }
        }
    }
    /* Map stack pages below stack_top (full-descending stack). */
    if (l.mem.stack_top > 0x4000u) {
        uint32_t stack_page_top = l.mem.stack_top & 0xFFFFF000u;
        uint32_t stack_page_bot = (l.mem.stack_top - 0x4000u) & 0xFFFFF000u;
        for (uint32_t pg = stack_page_bot; pg <= stack_page_top; pg += 0x1000u) {
            if (!mem_mapped(pg, 0x1000u)) {
                if (mem_alloc(pg, 0x1000u, MEM_FIXED) != pg) {
                    fprintf(stderr, "%s: cannot map stack page 0x%08x\n", path, pg);
                    classic_launch_free(&l);
                    classic_free_app(&app);
                    return 1;
                }
            }
        }
    }

    /* Boot CODE apps through the CODE 0 jump table / LoadSeg protocol. */
    if (!app.is_cfm && classic_boot_code_app(&l) != 0) {
        fprintf(stderr, "%s: cannot boot CODE jump table\n", path);
        classic_launch_free(&l);
        classic_free_app(&app);
        return 1;
    }

    fprintf(stderr, "%s: launching run loop...\n", path);
    fflush(stderr);
    int runrc = classic_run(&l, stderr);
    fprintf(stderr, "%s: run returned %d\n", path, runrc);

    classic_launch_free(&l);
    classic_free_app(&app);
    return runrc == 0 ? 0 : 1;
}
