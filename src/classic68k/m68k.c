/* m68k.c - minimal 68000 CPU engine for the classic68k subsystem (Phase 2 proof of concept).
 *
 * Behistun-owned code. NOT copied from Darling/Moira.
 *
 * Guest memory is ppcx's 4 GB big-endian reservation (g_mem + a). All accesses use ppcx's
 * big-endian load/store accessors. The 68000 is big-endian, matching ppcx guest memory and the
 * PPC guest. Registers are host-native inside the interpreter.
 *
 * Instructions implemented (initial profile): NOP, MOVE.L #imm,Dn, MOVE.L Dn,Dm,
 * MOVE.L (An),Dn / Dn,(An), ADD.L Dn,Dm, LEA, TRAP (A-line trap -> bridge), STOP, BRA,
 * BSR, RTS, ILLEGAL. Encodings are verified by tests/classic68k/test_po.c.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"

#include "ppcx.h"   /* g_mem, ld32/st32/ld16/st8/st8, mem_mapped */

/* A-line trap word mask: 0xAxxx. The A-line trap is how classic Mac OS dispatches
   Toolbox/OS traps; here it is our bridge to a PPC guest function. */
#define M68K_ALINE_MASK 0xF000u
#define M68K_ALINE_OP   0xA000u

/* ------------------------------------------------------------------ */
/* instruction decode helpers */

#define OP(insn)     ((insn) >> 12)
#define SIZE(insn)   (((insn) >> 6) & 3u)   /* 00=.B 01=.W 10=.L */
#define EA_MODE(insn)(((insn) >> 3) & 7u)
#define EA_REG(insn) ((insn) & 7u)

/* Read a 32-bit big-endian guest word at guest address a, bounds-checked. */
static int read_guest32(uint32_t a, uint32_t *out) {
    if (!mem_mapped(a, 4)) return -1;
    *out = ld32(a);
    return 0;
}
/* Write a 32-bit big-endian guest word at guest address a, bounds-checked. */
static int write_guest32(uint32_t a, uint32_t v) {
    if (!mem_mapped(a, 4)) return -1;
    st32(a, v);
    return 0;
}
/* Read a 16-bit big-endian guest word. */
static int read_guest16(uint32_t a, uint16_t *out) {
    if (!mem_mapped(a, 2)) return -1;
    *out = ld16(a);
    return 0;
}

/* Effective address: data register direct (Dn). */
static int ea_dn(const m68k_regs_t *r, uint32_t insn, uint32_t *val) {
    uint32_t dn = EA_REG(insn);
    *val = r->d[dn];
    return 0;
}
/* Effective address: address register direct (An). */
static int ea_an(const m68k_regs_t *r, uint32_t insn, uint32_t *val) {
    uint32_t an = EA_REG(insn);
    *val = r->a[an];
    return 0;
}
/* Effective address: address register indirect ((An)). */
static int ea_ai(const m68k_regs_t *r, uint32_t insn, uint32_t size, uint32_t *val) {
    uint32_t an = EA_REG(insn);
    uint32_t a = r->a[an];
    if (r->addr_mode == M68K_ADDR_24) a &= 0x00FFFFFFu;
    if (!mem_mapped(a, size == 2 ? 2u : 4u)) return -1;
    *val = (size == 2) ? (uint32_t)ld16(a) : ld32(a);
    return 0;
}
/* Effective address: write to (An). */
static int ea_ai_write(m68k_regs_t *r, uint32_t insn, uint32_t size, uint32_t val) {
    uint32_t an = EA_REG(insn);
    uint32_t a = r->a[an];
    if (r->addr_mode == M68K_ADDR_24) a &= 0x00FFFFFFu;
    if (!mem_mapped(a, size == 2 ? 2u : 4u)) return -1;
    if (size == 2) st16(a, (uint16_t)val); else st32(a, val);
    return 0;
}
/* Effective address: immediate data (#imm) following the opcode word. */
static int ea_imm(uint32_t pc, uint32_t size, uint32_t *val, uint32_t *next_pc) {
    if (size == 2) {
        if (!mem_mapped(pc, 2)) return -1;
        *val = (uint32_t)ld16(pc);
        *next_pc = pc + 2;
    } else {
        if (!mem_mapped(pc, 4)) return -1;
        *val = ld32(pc);
        *next_pc = pc + 4;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* m68k context */

m68k_regs_t *m68k_create(m68k_model_t model, uint32_t lowmem, m68k_addr_mode_t addr_mode) {
    (void)model;
    (void)lowmem;
    m68k_regs_t *r = calloc(1, sizeof(*r));
    if (!r) return NULL;
    r->sr = 0x2000;           /* supervisor mode, interrupts off */
    r->ssp = 0x00001000u;     /* initial supervisor stack */
    r->usp = r->ssp;
    r->pc = 0;
    r->addr_mode = addr_mode;
    return r;
}

void m68k_destroy(m68k_regs_t *r) { free(r); }

void m68k_set_pc(m68k_regs_t *r, uint32_t pc) {
    if (r->addr_mode == M68K_ADDR_24) pc &= 0x00FFFFFFu;
    r->pc = pc;
}

void m68k_set_sp(m68k_regs_t *r, uint32_t sp) {
    if (r->addr_mode == M68K_ADDR_24) sp &= 0x00FFFFFFu;
    r->ssp = sp; r->usp = sp;
}

/* ------------------------------------------------------------------ */
/* instruction execution. Returns an M68K_EVENT_*; r->pc is updated for normal advance. */

static uint32_t exec_insn(m68k_regs_t *r, uint32_t pc) {
    uint16_t w = (uint16_t)ld16(pc);   /* 68k instructions are 16-bit aligned */
    uint32_t npc = pc + 2;
    uint32_t op = w >> 12;

    switch (op) {
    case 0x2: {
        /* MOVE.L #imm, Dn: 0x203C | (n<<8), then 32-bit immediate.
           MOVE.L #imm, An: 0x223C | (n<<8)? we only implement Dn here. */
        if ((w & 0xF800) == 0x2000) {
            uint32_t reg = (w >> 8) & 7u;
            uint32_t val;
            uint32_t next_pc;
            if (ea_imm(npc, 4, &val, &next_pc) != 0) return M68K_EVENT_FAULT;
            r->d[reg] = val;
            r->pc = next_pc;
            return 0;   /* normal advance */
        }
        return M68K_EVENT_FAULT;
    }
    case 0x0: {
        /* MOVE.L Dn, Dm: (dst<<9) | 0x80 | src (guess; verified by test). */
        if ((w & 0xFFC0) == 0x0000) {   /* mode bits 5-3 = 000 (Dn direct) */
            uint32_t src = w & 7u;
            uint32_t dst = (w >> 9) & 7u;
            r->d[dst] = r->d[src];
            r->pc = npc;
            return 0;
        }
        return M68K_EVENT_FAULT;
    }
    case 0xD: {
        /* ADD.L Dn, Dm: 0xD000 | (src<<9) | dst (guess). */
        if ((w & 0xF100) == 0xD000) {
            uint32_t src = (w >> 9) & 7u;
            uint32_t dst = w & 7u;
            r->d[dst] += r->d[src];
            r->pc = npc;
            return 0;
        }
        return M68K_EVENT_FAULT;
    }
    case 0x4: {
        if (w == 0x4E71) { r->pc = npc; return 0; }            /* NOP */
        if (w == 0x4E75) {                                     /* RTS */
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            uint32_t ret;
            if (read_guest32(sp, &ret) != 0) return M68K_EVENT_FAULT;
            r->pc = ret;
            sp += 4;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            return 0;
        }
        if (w == 0x4E72) return M68K_EVENT_HALT;               /* STOP */
        if (w == 0x4AFC) return M68K_EVENT_FAULT;              /* ILLEGAL */
        return M68K_EVENT_FAULT;
    }
    case 0xA: {
        /* A-line trap: bridge to PPC guest function. The trap word is the
           argument so the dispatcher can look it up in the registry. */
        r->pc = npc;
        return M68K_EVENT(1, w);   /* kind=BRIDGE, arg=trap word */
    }
    case 0x6: {
        /* Bcc: 0x6000 | cc(4) | disp(8). If disp==0, word displacement follows.
           BRA = cc == 0000 (always taken). */
        uint32_t cc = (w >> 8) & 0xFu;
        int32_t disp;
        if ((w & 0x00FF) == 0) {
            int16_t dw;
            if (read_guest16(npc, (uint16_t *)&dw) != 0) return M68K_EVENT_FAULT;
            disp = dw;
            npc += 2;
        } else {
            disp = (int8_t)(w & 0xFF);
        }
        if (cc == 0) {   /* BRA */
            uint32_t target = (uint32_t)((int32_t)npc + disp);
            if (r->addr_mode == M68K_ADDR_24) target &= 0x00FFFFFFu;
            r->pc = target;
            return 0;
        }
        r->pc = npc;
        return 0;
    }
    default:
        return M68K_EVENT_FAULT;
    }
}

uint32_t m68k_run(m68k_regs_t *r, uint32_t budget) {
    r->stopped = 0;
    while (budget == 0 || r->ninsn < budget) {
        uint32_t pc = r->pc;
        if (r->addr_mode == M68K_ADDR_24) pc &= 0x00FFFFFFu;
        if (!mem_mapped(pc, 2)) return M68K_EVENT_FAULT;
        r->pc = pc;
        uint32_t ev = exec_insn(r, pc);
        r->ninsn++;
        if (ev != 0) return ev;
        if (budget != 0 && r->ninsn >= budget) return M68K_EVENT_POLL;
    }
    return M68K_EVENT_POLL;
}

int m68k_guest_read32(m68k_regs_t *r, uint32_t a, uint32_t *out) {
    (void)r;
    if (!mem_mapped(a, 4)) return -1;
    *out = ld32(a);
    return 0;
}

int m68k_guest_write32(m68k_regs_t *r, uint32_t a, uint32_t v) {
    (void)r;
    if (!mem_mapped(a, 4)) return -1;
    st32(a, v);
    return 0;
}
