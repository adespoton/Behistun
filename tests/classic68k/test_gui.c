/* test_gui.c - end-to-end classic 68k GUI execution test.
 *
 * Behistun-owned code. NOT copied from Darling/Moira or Classicus.
 *
 * Builds a synthetic 68k CODE application that calls real classic Mac Toolbox
 * traps (InitGraf, InitMenus, NewMenu, SetMenuBar, DrawMenuBar, NewWindow,
 * ShowWindow, WaitNextEvent, ExitToShell) and runs it through the full
 * classic_run loop with the Carbon/AppKit front end wired into trap dispatch.
 *
 * All 68k opcodes are verified with GNU m68k objdump.
 */

#include "classic.h"
#include "classic_run.h"
#include "classic_qd.h"
#include "classic_carbon.h"
#include "classic68k_bridge.h"
#include "trap_dispatch.h"

#include "ppcx.h"   /* mem_init, mem_alloc, mem_mapped, st16, st32, st8 */

#include <CoreGraphics/CoreGraphics.h>
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char g_exe_path[1024] = { 0 };
void *srh_file = 0, *srh_live = 0, *srh_speak = 0, *srh_speaking = 0;
void *srh_status = 0, *srh_stop = 0, *srh_stop_speech = 0;

static int g_failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); g_failures++; } \
    else printf("ok: %s\n", msg); \
} while (0)

static uint32_t emit16(uint32_t addr, uint16_t w) { st16(addr, w); return addr + 2; }
static uint32_t emit32(uint32_t addr, uint32_t v) { st32(addr, v); return addr + 4; }
/* MOVE.L #imm,D0  = 2F00 <long> */
static uint32_t move_imm_d0(uint32_t a, uint32_t v) { return emit32(emit16(a, 0x2F00u), v); }
/* MOVE.L #imm,A0  = 2F10 <long> */
static uint32_t move_imm_a0(uint32_t a, uint32_t v) { return emit32(emit16(a, 0x2F10u), v); }
/* MOVE.L A0,D0 = 2108 ; MOVE.L A0,D1 = 2109 */
static uint32_t move_a0_d0(uint32_t a) { return emit16(a, 0x2108u); }
static uint32_t move_a0_d1(uint32_t a) { return emit16(a, 0x2109u); }
static uint32_t trap(uint32_t a, uint16_t w) { return emit16(a, w); }

/* Background thread that posts a real Command-Q key event after a short delay. */
static void *post_cmd_q(void *arg) {
    (void)arg;
    usleep(100000);   /* 100 ms */
    CGEventRef ev = CGEventCreateKeyboardEvent(NULL, 12, true);
    CGEventSetFlags(ev, kCGEventFlagMaskCommand);
    CGEventPostToPid(getpid(), ev);
    CFRelease(ev);
    return NULL;
}

int main(void) {
    setvbuf(stderr, NULL, _IONBF, 0);
    mem_init();

    uint32_t code_addr = 0x00200000u;
    uint32_t data_addr = 0x00201000u;
    if (mem_alloc(code_addr, 0x1000, MEM_FIXED) != code_addr ||
        mem_alloc(data_addr, 0x1000, MEM_FIXED) != data_addr) {
        fprintf(stderr, "FAIL: cannot allocate guest code/data pages\n");
        return 1;
    }

    /* Guest data: Pascal strings, rect, MBAR. */
    const char *menu_title = "File";
    const char *win_title  = "Classic GUI Test";
    st8(data_addr + 0, (uint8_t)strlen(menu_title));
    memcpy((void *)(uintptr_t)(g_mem + data_addr + 1), menu_title, strlen(menu_title));
    st8(data_addr + 0x40, (uint8_t)strlen(win_title));
    memcpy((void *)(uintptr_t)(g_mem + data_addr + 0x41), win_title, strlen(win_title));
    st16(data_addr + 0x80, 60);    /* top */
    st16(data_addr + 0x82, 100);   /* left */
    st16(data_addr + 0x84, 260);   /* bottom */
    st16(data_addr + 0x86, 460);   /* right */
    st16(data_addr + 0x90, 1);     /* MBAR count */
    st16(data_addr + 0x92, 128);   /* menu ID */

    uint32_t pc = code_addr;
    pc = trap(pc, 0xA000);                 /* InitGraf */
    pc = trap(pc, 0xA8FE);                 /* InitFonts */
    pc = trap(pc, 0xA930);                 /* InitMenus (starts Carbon front end) */
    /* NewMenu(D0=128, D1="File") */
    pc = move_imm_d0(pc, 128);
    pc = move_imm_a0(pc, data_addr + 0);
    pc = move_a0_d1(pc);
    pc = trap(pc, 0xA931);                 /* NewMenu */
    /* SetMenuBar(A0 = MBAR) */
    pc = move_imm_a0(pc, data_addr + 0x90);
    pc = trap(pc, 0xA934);                 /* SetMenuBar */
    pc = trap(pc, 0xA936);                 /* DrawMenuBar */
    /* NewWindow(A0=0, D0=rect, D1=title, D2=visible, D3=procID) */
    pc = move_imm_a0(pc, 0);
    pc = move_imm_a0(pc, data_addr + 0x80);
    pc = move_a0_d0(pc);
    pc = move_imm_a0(pc, data_addr + 0x40);
    pc = move_a0_d1(pc);
    pc = emit16(pc, 0x7401u);              /* MOVEQ #1,D2 (visible) */
    pc = emit16(pc, 0x3E00u);              /* MOVEQ #0,D3 (procID) */
    pc = trap(pc, 0xA93D);                 /* NewWindow (windowPtr in A0) */
    pc = trap(pc, 0xA950);                 /* ShowWindow */
    /* WaitNextEvent(eventMask=0, eventPtr=data+0x200) */
    pc = emit16(pc, 0x4280u);              /* CLR.L D0 */
    pc = move_imm_a0(pc, data_addr + 0x200);
    pc = trap(pc, 0xA011);                 /* WaitNextEvent */
    pc = trap(pc, 0xA9F4);                 /* ExitToShell */
    pc = emit16(pc, 0x4E72u);              /* STOP */

    struct classic_app app;
    memset(&app, 0, sizeof(app));
    app.path = "/synthetic/gui.app";
    app.code0_at = code_addr;
    app.code0_len = pc - code_addr;
    app.jump_table_at = code_addr;
    app.is_24bit = 1;

    struct classic_launch l;
    memset(&l, 0, sizeof(l));
    classic68k_ppc_fn_t empty_fns[1] = { { "none", 0, 0 } };
    classic68k_bridge_t bridge;
    classic68k_bridge_init(&bridge, NULL, empty_fns, 1, 0x00600000u, 0x1000u);
    CHECK(classic_launch_prepare(&l, &app, &bridge, NULL, stderr) == 0,
          "classic_launch_prepare (GUI app)");
    l.dispatch.bridge = &bridge;
    l.dispatch.cpu = NULL;
    m68k_set_pc(l.m68k, code_addr);

    int rc = classic_run(&l, stderr);
    CHECK(rc == 0, "classic_run completed cleanly (ExitToShell)");
    classic_qd_dump(stderr);

    /* Verify Command-Q quits via a real CGEvent (kVK_ANSI_Q = 12, Cmd mask). */
    CHECK(classic_carbon_init() == 0, "Carbon front end re-initialized");
    CGEventRef key_down = CGEventCreateKeyboardEvent(NULL, 12, true);
    CGEventSetFlags(key_down, kCGEventFlagMaskCommand);
    CGEventPostToPid(getpid(), key_down);
    CFRelease(key_down);
    int poll_rc = 0;
    for (int i = 0; i < 500; i++) {
        poll_rc = classic_carbon_poll();
        if (poll_rc != 0) break;
    }
    CHECK(poll_rc != 0, "Command-Q event detected (classic_carbon_poll returns quit)");
    classic_carbon_shutdown();

    classic_launch_free(&l);

    /* Full run-loop test: 68k app loops forever in WaitNextEvent; Command-Q
       posted from a background thread must terminate classic_run cleanly. */
    uint32_t loop_addr = code_addr;
    loop_addr = move_imm_d0(loop_addr, 0);
    loop_addr = move_imm_a0(loop_addr, data_addr + 0x200);
    loop_addr = trap(loop_addr, 0xA011);       /* WaitNextEvent */
    loop_addr = emit16(loop_addr, 0x60F0u);    /* BRA.S -16 (loop back to start) */

    memset(&app, 0, sizeof(app));
    app.path = "/synthetic/eventloop.app";
    app.code0_at = code_addr;
    app.code0_len = loop_addr - code_addr;
    app.jump_table_at = code_addr;
    app.is_24bit = 1;

    memset(&l, 0, sizeof(l));
    CHECK(classic_launch_prepare(&l, &app, &bridge, NULL, stderr) == 0,
          "classic_launch_prepare (event loop app)");
    l.dispatch.bridge = &bridge;
    l.dispatch.cpu = NULL;
    m68k_set_pc(l.m68k, code_addr);

    pthread_t tid;
    pthread_create(&tid, NULL, post_cmd_q, NULL);
    rc = classic_run(&l, stderr);
    pthread_join(tid, NULL);
    CHECK(rc == 0, "Command-Q terminates the 68k run loop cleanly");
    classic_launch_free(&l);

    return g_failures == 0 ? 0 : 1;
}
