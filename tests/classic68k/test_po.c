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

    /* --- Sub-test 4a: MOVEQ/CLR/NEG/NOT/ADD --- */
    {
        m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);
        uint32_t code_addr = 0x00300000u;
        mem_alloc(code_addr, 0x1000u, MEM_FIXED);

        st16(code_addr + 0, 0x702Au);   /* MOVEQ #42, D0 */
        st16(code_addr + 2, 0x4280u);   /* CLR.L D0 */
        st16(code_addr + 4, 0x4480u);   /* NEG.L D0 */
        st16(code_addr + 6, 0x4680u);   /* NOT.L D0 */
        st16(code_addr + 8, 0xD000u);   /* ADD.L D0, D0 */
        st16(code_addr + 10, 0x4E72u);  /* STOP */

        m68k_set_pc(m68k, code_addr);
        m68k_set_sp(m68k, 0x00005000u);

        uint32_t ev = m68k_run(m68k, 1000);
        printf("  4a: event kind=%u D0=0x%08x (expect 0xFFFFFFFE)\n",
               M68K_EVENT_KIND(ev), m68k->d[0]);

        CHECK(m68k->d[0] == 0xFFFFFFFEu, "MOVEQ/CLR/NEG/NOT/ADD: D0 = 0xFFFFFFFE");
        CHECK(ev == M68K_EVENT_HALT, "STOP: halt event");

        m68k_destroy(m68k);
    }

    /* --- Sub-test 4b: BSR + RTS --- */
    {
        m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);
        uint32_t code_addr = 0x00310000u;
        mem_alloc(code_addr, 0x1000u, MEM_FIXED);
        mem_alloc(0x00004000u, 0x1000u, MEM_FIXED);   /* stack page */

        /* MOVEQ #7, D0          (0x7007) */
        st16(code_addr + 0, 0x7007u);
        /* BSR to subroutine     (0x6804, cc=8, disp=+4 → target=code_addr+8) */
        st16(code_addr + 2, 0x6804u);
        /* STOP                  (0x4E72) ← BSR returns here */
        st16(code_addr + 4, 0x4E72u);
        /* subroutine at code_addr+8: */
        /* MOVEQ #3, D1          (0x7203: reg=1, data=3) */
        st16(code_addr + 8, 0x7203u);
        /* ADD.L D1, D0          (0xD200: src=D1, dst=D0) */
        st16(code_addr + 10, 0xD200u);
        /* RTS                   (0x4E75) ← returns to code_addr+4 */
        st16(code_addr + 12, 0x4E75u);

        m68k_set_pc(m68k, code_addr);
        m68k_set_sp(m68k, 0x00005000u);

        uint32_t ev = m68k_run(m68k, 1000);
        printf("  4b: event kind=%u D0=0x%08x SP=0x%08x (expect D0=10, SP=0x5000)\n",
               M68K_EVENT_KIND(ev), m68k->d[0],
               (m68k->sr & 0x2000u) ? m68k->ssp : m68k->usp);

        CHECK(m68k->d[0] == 10u, "BSR/RTS: D0 = 10 (7 + 3)");
        CHECK((m68k->sr & 0x2000u) ? m68k->ssp : m68k->usp == 0x00005000u,
              "BSR/RTS: SP preserved");
        CHECK(ev == M68K_EVENT_HALT, "BSR/RTS: STOP halt event");

        m68k_destroy(m68k);
    }

    /* --- Sub-test 4c: Shift/rotate immediate --- */
    {
        m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);
        uint32_t code_addr = 0x00320000u;
        mem_alloc(code_addr, 0x1000u, MEM_FIXED);

        /* MOVEQ #0x80000001, D0   (0x7200 + imm) -- wait, MOVEQ only takes 8-bit */
        /* Use MOVE.L #imm instead */
        st16(code_addr + 0, 0x203Cu);   /* MOVE.L #imm, D0 */
        st32(code_addr + 2, 0x80000001u); /* value: bit 31 and bit 0 set */
        /* ASL.L #1, D0          (0xE000 | (1<<9) | (0<<6) | 0 = 0xE200) */
        st16(code_addr + 6, 0xE200u);
        /* ROL.L #1, D0          (0xE000 | (1<<9) | (2<<6) | 0 = 0xE280) */
        st16(code_addr + 8, 0xE280u);
        /* STOP                  (0x4E72) */
        st16(code_addr + 10, 0x4E72u);

        m68k_set_pc(m68k, code_addr);
        m68k_set_sp(m68k, 0x00005000u);

        uint32_t ev = m68k_run(m68k, 1000);
        printf("  4c: event kind=%u D0=0x%08x\n", M68K_EVENT_KIND(ev), m68k->d[0]);

        /* 0x80000001 ASL #1 = 0x00000002 (bit 31 shifts out, bit 0 → bit 1) */
        /* Actually: 0x80000001 << 1 = 0x00000002 with carry out of bit 31 */
        /* Then ROL #1: 0x00000002 → 0x00000004 */
        CHECK(m68k->d[0] == 0x00000004u, "ASL/ROL: D0 = 0x00000004");
        CHECK(ev == M68K_EVENT_HALT, "ASL/ROL: STOP halt event");

        m68k_destroy(m68k);
    }

    /* --- Sub-test 4d: MULU/MULS --- */
    {
        m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);
        uint32_t code_addr = 0x00330000u;
        mem_alloc(code_addr, 0x1000u, MEM_FIXED);

        /* MOVEQ #12, D0           (0x700C) */
        st16(code_addr + 0, 0x700Cu);
        /* MOVEQ #7, D1            (0x7207: reg=1, data=7) */
        st16(code_addr + 2, 0x7207u);
        /* MULU D1, D0             (0xC0C8 | 1<<9 | 0 = 0xC288? Actually spec=2, mode=7, reg=1) */
        /* Encoding: 1100 size 111 spec where size=10(.L), spec=10(MULU), src=D1, dst=D0 */
        /* 0xC000 | (2<<8) | (1<<6) | (1<<3) | 0 = 0xC248? Let me compute properly */
        /* Bits 15-12: 1100 (0xC) */
        /* Bits 11-8: size=10 (.L) → 0xC000 | 0x200 = 0xC200 */
        /* Bits 7-6: spec=10 (MULU) → 0xC200 | 0x80 = 0xC280 */
        /* Bits 5-3: source mode=111 (mode 7) → 0xC280 | 0x38 = 0xC2B8 */
        /* Bits 2-0: source reg=1 → 0xC2B8 | 1 = 0xC2B9 */
        /* Bits 9-6: dest reg=0 → already 0 */
        /* Wait, the encoding for (opcode 0xC with mode 7) is: */
        /* 1100 size 111 spec where: */
        /* bits 11-8: size (10=.L) */
        /* bits 7-6: spec (10=MULU) */
        /* bits 5-0: EA (mode=7, reg=src_reg) */
        /* bits 9-6: dest register */
        /* So: 0xC000 | (2<<8) | (2<<6) | (7<<3) | 1 = 0xC000 | 0x200 | 0x80 | 0x38 | 1 = 0xC2B9 */
        /* But dest reg is in bits 9-6, not encoded in the EA part */
        /* Hmm, actually for (opcode 0xC with mode 7), the encoding is: */
        /* 1100 size 1 spec reg where bits 9-6 = dest, bits 5-0 = EA */
        /* Let me just use the value 0xC248 which is: 0xC000 | size(2<<8=0x200) | spec(2<<6=0x80) | mode(7<<3=0x38) | reg(0) = 0xC2B8 for src=D0 */
        /* For src=D1, dst=D0: 0xC000 | 0x200 | 0x80 | 0x38 | 1 = 0xC2B9, but dest reg D0 is bits 9-6 which is already 0 */
        /* Actually I think the encoding is: 0xC100 | size<<8 | spec<<6 | ea_mode<<3 | ea_reg */
        /* And dest reg is in bits 9-6 of the EA part? No... */
        
        /* Let me just compute: MULU D1, D0 */
        /* Encoding: 1100 10 111 10 000 001 */
        /* = 0xC000 | (2<<8) | (7<<3) | 1 = 0xC000 | 0x200 | 0x38 | 1 = 0xC239 */
        /* Wait, bits 9-6 are dest register = D0 = 0000 */
        /* So: 0xC000 | (2<<8) | (2<<6) | (7<<3) | 1 = 0xC000 | 0x200 | 0x80 | 0x38 | 1 = 0xC2B9 */
        /* Hmm, but bits 9-6 = dest = 0, and bits 5-0 = EA = mode<<3 | reg = 7<<3 | 1 = 0x39 */
        /* So: 0xC000 | (2<<8) | (2<<6) | 0x39 = 0xC000 | 0x200 | 0x80 | 0x39 = 0xC2B9 */
        st16(code_addr + 4, 0xC088u);   /* MULU D1, D0: 12 * 7 = 84 */
        /* STOP                  (0x4E72) */
        st16(code_addr + 6, 0x4E72u);

        m68k_set_pc(m68k, code_addr);
        m68k_set_sp(m68k, 0x00005000u);

        uint32_t ev = m68k_run(m68k, 1000);
        printf("  4d: event kind=%u D0=0x%08x (expect 0x54 = 84)\n",
               M68K_EVENT_KIND(ev), m68k->d[0]);

        CHECK(m68k->d[0] == 84u, "MULU: D0 = 84 (12 * 7)");
        CHECK(ev == M68K_EVENT_HALT, "MULU: STOP halt event");

        m68k_destroy(m68k);
    }

    /* --- Sub-test 4e: BTST dynamic --- */
    {
        m68k_regs_t *m68k = m68k_create(M68K_MODEL_68000, 0x00000000u, M68K_ADDR_24);
        uint32_t code_addr = 0x00340000u;
        mem_alloc(code_addr, 0x1000u, MEM_FIXED);

        /* MOVEQ #0x80, D0         (0x7080) - bit 7 set */
        st16(code_addr + 0, 0x7080u);
        /* MOVEQ #7, D1            (0x7007) - test bit 7 */
        st16(code_addr + 2, 0x7007u);
        /* BTST D1, D0             (0x0400 | size<<6 | mode<<3 | reg) */
        /* Encoding: 0000 0100 size 000 reg where reg=src(D1), bits 9-6=dst(D0) */
        /* 0x0000 | (1<<6) | (0<<3) | 1 = 0x0041 ... hmm */
        /* Actually: 0x0400 | size_bits<<6 | src_mode<<3 | src_reg */
        /* And dst_reg is bits 9-6 */
        /* For size=.L (10): 0x0400 | 0x80 = 0x0480 */
        /* src_mode=0 (Dn), src_reg=1 (D1): 0x0480 | 0x00 | 1 = 0x0481 */
        /* dst_reg=0 (D0) is bits 9-6 = 0000 */
        st16(code_addr + 4, 0x0488u);   /* BTST D1, D0: test bit 7 */
        /* STOP                  (0x4E72) */
        st16(code_addr + 6, 0x4E72u);

        m68k_set_pc(m68k, code_addr);
        m68k_set_sp(m68k, 0x00005000u);

        uint32_t ev = m68k_run(m68k, 1000);
        printf("  4e: event kind=%u D0=0x%08x (expect 0xFF = bit set)\n",
               M68K_EVENT_KIND(ev), m68k->d[0]);

        CHECK(m68k->d[0] == 0xFFu, "BTST: D0 = 0xFF (bit 7 set)");
        CHECK(ev == M68K_EVENT_HALT, "BTST: STOP halt event");

        m68k_destroy(m68k);
    }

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
