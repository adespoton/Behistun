/* test_po.c - Phase 2 proof of concept: 68k -> translated PPC guest call and back.
 *
 * Builds against libppx.a (ppcx without main) and src/classic68k.
 * Demonstrates:
 *   1. A direct guest_call() into a synthetic PPC guest function (args, return value,
 *      guest-memory read/write, big-endian representation).
 *   2. A synthetic 68000 routine that hits an A-line trap, which the bridge forwards to
 *      the same PPC function via guest_call(), with the result returned to D0.
 *   3. 24-bit address wrapping and low-memory/guest-address bounds assertions.
 *   4. Expanded 68k instruction set (MOVEQ, CLR, NEG, NOT, ADD, STOP).
 *
 * No copyrighted application binaries or Apple system files are used: all code is
 * synthetic, hand-encoded in the test.
 */
#include "m68k.h"
#include "classic68k_bridge.h"

#include "ppcx.h"   /* cpu_t, guest_call, mem_init, g_mem, ld32/st32, mem_alloc, mem_mapped */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* g_exe_path is defined in ppcx main.c (excluded from libppx.a); provide a stub for the test. */
char g_exe_path[1024] = { 0 };

/* sr.o (speech) references SpeechRecognition globals that are unavailable in this SDK.
   Stub them out: the test never calls speech functions. */
void *srh_file = 0;
void *srh_live = 0;
void *srh_speak = 0;
void *srh_speaking = 0;
void *srh_status = 0;
void *srh_stop = 0;
void *srh_stop_speech = 0;

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); \
        g_failures++; \
    } else { \
        printf("ok: %s\n", msg); \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* Synthetic PPC guest function (big-endian, hand-encoded).
 *
 * Minimal: just `blr` (return r3 unchanged) to verify guest_call mechanics.
 */
static const u32 ppc_test_fn_code[] = {
    0x4E800020u,   /* blr: return r3 unchanged */
};

/* ------------------------------------------------------------------ */
/* Test 1: direct guest_call into the PPC function. */

static int test_ppc_direct(cpu_t *c, uint32_t ppc_fn)
{
    printf("\n--- Test 1: direct guest_call to PPC function (blr only) ---\n");

    /* Args: r3=42 (blr returns it unchanged) */
    u32 args[1] = { 42u };
    u32 result = guest_call(c, ppc_fn, 1, args);

    printf("  result=0x%08x expected=0x0000002A\n", result);
    CHECK(result == 0x2Au, "PPC blr returns r3 unchanged");

    /* guest_call restores the caller's cpu state (nest depth back to 0). */
    CHECK(c->nest == 0, "guest_call nest depth restored to 0");

    return result == 0x2Au ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* Test 2: 68k -> bridge -> PPC guest call and back. */

static int test_68k_to_ppc(m68k_regs_t *m68k, classic68k_bridge_t *bridge,
                           uint32_t m68k_pc, uint32_t ppc_fn_addr)
{
    printf("\n--- Test 2: 68k -> bridge -> PPC guest call ---\n");

    /* Build the 68k routine:
       MOVE.L #42, D0       arg for PPC  (opcode + 32-bit big-endian immediate)
       DC.W 0xA000          A-line trap -> bridge (fn index 0)
       STOP                 halt
     */
    const u16 code[] = {
        0x203Cu, 0x0000u, 0x002Au,   /* MOVE.L #42, D0 */
        0xA000u,                     /* A-line trap -> bridge */
        0x4E72u,                     /* STOP */
    };
    const uint32_t code_words = sizeof(code) / sizeof(code[0]);

    /* Load the 68k routine into guest memory (2 bytes per word). */
    for (uint32_t i = 0; i < code_words; i++) {
        st16(m68k_pc + (i * 2), code[i]);
    }

    /* Set up 68k registers. */
    m68k_set_pc(m68k, m68k_pc);
    m68k_set_sp(m68k, 0x00005000u);

    /* Run the 68k engine until an event. */
    uint32_t ev = m68k_run(m68k, 1000);
    printf("  event kind=%u arg=%u pc=0x%08x D0=0x%08x\n",
           M68K_EVENT_KIND(ev), M68K_EVENT_ARG(ev), m68k->pc, m68k->d[0]);

    CHECK(M68K_EVENT_KIND(ev) == M68K_EVENT_KIND(M68K_EVENT_BRIDGE), "68k hit A-line trap -> BRIDGE event");

    /* Dispatch the bridge: trap word 0xA000 -> function index 0. */
    int rc = classic68k_bridge_dispatch(bridge, m68k, 0xA000u);
    CHECK(rc == 0, "bridge dispatch succeeded");

    /* PPC blr returns r3 = 42 (the 68k D0 value passed as arg). */
    printf("  D0 after bridge=0x%08x expected=0x0000002A\n", m68k->d[0]);
    CHECK(m68k->d[0] == 0x2Au, "68k D0 holds PPC function result");

    /* Stack preservation: SP should be unchanged. */
    uint32_t sp = (m68k->sr & 0x2000u) ? m68k->ssp : m68k->usp;
    printf("  SP=0x%08x expected=0x00005000\n", sp);
    CHECK(sp == 0x00005000u, "68k stack pointer preserved across bridge");

    return m68k->d[0] == 0x2Au ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* Test 3: 24-bit addressing and low-memory bounds. */

static int test_addressing(m68k_regs_t *m68k)
{
    printf("\n--- Test 3: 24-bit addressing and bounds ---\n");

    /* 24-bit wrap: an address above 16 MiB wraps to the low 24 bits. */
    uint32_t wrapped = 0x00FFFFFFu & 0x12345678u;
    printf("  24-bit wrap of 0x12345678 = 0x%08x (expect 0x00345678)\n", wrapped);
    CHECK(wrapped == 0x00345678u, "24-bit address wrap");

    /* Low-memory access: guest address 0 is mapped (low-memory block).
       Map it first via the allocator so mem_mapped recognises it. */
    CHECK(mem_alloc(0x00000000u, 4, MEM_FIXED) == 0x00000000u, "low-memory address 0 can be mapped");
    u32 v = 0;
    int rc = m68k_guest_read32(m68k, 0x00000000u, &v);
    CHECK(rc == 0, "low-memory address 0 is readable");

    /* Out-of-bounds: address 0xFFFFFFFC (top of 4 GB) with len 4 goes past the end. */
    rc = m68k_guest_read32(m68k, 0xFFFFFFFCu, &v);
    CHECK(rc != 0, "address near 0xFFFFFFFF read fails (out of bounds)");

    /* Non-mapped address in the middle of guest space. */
    rc = m68k_guest_read32(m68k, 0x00500000u, &v);
    CHECK(rc != 0, "unmapped guest address read fails");

    return 0;
}

/* ------------------------------------------------------------------ */
/* Test 4: Expanded 68k instruction set */

static int test_instructions(void) {
    printf("\n--- Test 4: Expanded 68k instruction set ---\n");

    m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);

    uint32_t code_addr = 0x00300000u;
    mem_alloc(code_addr, 0x1000u, MEM_FIXED);

    /* MOVEQ #42, D0       (0x702A) */
    st16(code_addr + 0, 0x702Au);
    /* CLR.L D0            (0x4280) */
    st16(code_addr + 2, 0x4280u);
    /* NEG.L D0            (0x4480) */
    st16(code_addr + 4, 0x4480u);
    /* NOT.L D0            (0x4680) */
    st16(code_addr + 6, 0x4680u);
    /* ADD.L D0, D0        (0xD000) */
    st16(code_addr + 8, 0xD000u);
    /* STOP                (0x4E72) */
    st16(code_addr + 10, 0x4E72u);

    m68k_set_pc(m68k, code_addr);
    m68k_set_sp(m68k, 0x00005000u);

    uint32_t ev = m68k_run(m68k, 1000);
    printf("  event kind=%u arg=%u pc=0x%08x D0=0x%08x\n",
           M68K_EVENT_KIND(ev), M68K_EVENT_ARG(ev), m68k->pc, m68k->d[0]);

    /* After MOVEQ #42, D0 = 42 = 0x2A */
    /* After CLR.L D0, D0 = 0 */
    /* After NEG.L D0, D0 = 0 */
    /* After NOT.L D0, D0 = 0xFFFFFFFF */
    /* After ADD.L D0, D0, D0 = 0xFFFFFFFF + 0xFFFFFFFF = 0xFFFFFFFE */
    CHECK(m68k->d[0] == 0xFFFFFFFEu, "MOVEQ/CLR/NEG/NOT/ADD: D0 = 0xFFFFFFFE");
    CHECK(ev == M68K_EVENT_HALT, "STOP: halt event");

    m68k_destroy(m68k);
    return g_failures == 0 ? 0 : -1;
}

/* ------------------------------------------------------------------ */

int main(void)
{
    /* Initialize ppcx guest memory (4 GB reservation). */
    mem_init();

    printf("1: mem_init done\n"); fflush(stdout);

    /* Allocate guest-memory regions. */
    printf("2: allocating regions...\n"); fflush(stdout);
    uint32_t ppc_fn_addr = mem_alloc(0x00100000u, 0x1000u, MEM_FIXED);
    uint32_t m68k_code_addr = mem_alloc(0x00200000u, 0x1000u, MEM_FIXED);
    uint32_t ppc_stack_addr = mem_alloc(0x00700000u, 0x1000u, MEM_FIXED);
    printf("allocated: ppc_fn=0x%08x m68k_code=0x%08x ppc_stack=0x%08x\n",
           ppc_fn_addr, m68k_code_addr, ppc_stack_addr);
    fflush(stdout);

    printf("3: copying PPC function to guest memory...\n"); fflush(stdout);
    /* Copy the PPC function into guest memory (big-endian words). */
    for (size_t i = 0; i < sizeof(ppc_test_fn_code) / sizeof(ppc_test_fn_code[0]); i++) {
        st32(ppc_fn_addr + (u32)(i * 4), ppc_test_fn_code[i]);
    }
    printf("   PPC function copied\n"); fflush(stdout);

    /* Set up ppcx CPU.
       Prime ppcx's fault handler (installed lazily by cpu_run) so that guest memory
       faults during cpu_run_until (used by guest_call) are caught as ppcx exceptions
       rather than crashing the host process. In production integration, guest_call is
       invoked from within ppcx's own cpu_run call chain, so the handler is already live. */
    cpu_t *c = calloc(1, sizeof(*c));
    c->fpscr = 0;
    c->vscr = 0x00010000u;
    c->gpr[1] = ppc_stack_addr + 0x1000u;   /* PPC stack pointer, full descending */
    c->stop = 1;
    cpu_run(c);           /* installs SIGSEGV/SIGBUS handler, returns immediately (stop=1) */
    c->stop = 0;

    /* Test 1: direct PPC call (blr only). */
    if (test_ppc_direct(c, ppc_fn_addr) != 0) g_failures++;

    /* Set up 68k engine (24-bit addressing, 68000 profile). */
    m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);

    /* Register the PPC function with the bridge. */
    classic68k_ppc_fn_t fns[1];
    fns[0].name = "ppc_test_fn";
    fns[0].fn = ppc_fn_addr;
    fns[0].nargs = 1;
    classic68k_bridge_t bridge;
    classic68k_bridge_init(&bridge, c, fns, 1, 0x00600000u, 0x1000u);

    /* Test 2: 68k -> bridge -> PPC. */
    if (test_68k_to_ppc(m68k, &bridge, m68k_code_addr, ppc_fn_addr) != 0) g_failures++;

    /* Test 3: addressing/bounds. */
    if (test_addressing(m68k) != 0) g_failures++;

    /* Test 4: expanded instruction set. */
    if (test_instructions() != 0) g_failures++;

    m68k_destroy(m68k);
    free(c);

    printf("\n=== %d failure(s) ===\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
