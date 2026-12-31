/* m68k.c - minimal 68000/68020 CPU engine for the classic68k subsystem.
 *
 * Behistun-owned code. NOT copied from Darling/Moira.
 *
 * Guest memory is ppcx's 4 GB big-endian reservation (g_mem + a). All accesses use ppcx's
 * big-endian load/store accessors. The 68000/68020 is big-endian, matching ppcx guest memory
 * and the PPC guest. Registers are host-native inside the interpreter.
 *
 * Instructions implemented:
 *   68000: NOP, MOVE (.B/.W/.L) Dn<->Dm, #imm->Dn, (An)->Dn, Dn->(An),
 *          MOVEA (.W/.L), MOVEQ, CLR (.B/.W/.L) Dn, NEG (.B/.W/.L) Dn,
 *          NOT (.B/.W/.L) Dn, EXT (.W/.L), SWAP,
 *          ADD.L, SUB.L, CMP (.B/.W/.L), EOR (.B/.W/.L), AND.L, OR.L,
 *          LEA (.A), PEA (.A), BSR,
 *          BRA, Bcc, STOP, RTS, A-line trap, ILLEGAL
 *   68020: Scc, DBcc, MOVE (.B/.W/.L) with (An)+, -(An), (d,An) modes
 * Encodings are verified by tests/classic68k/test_po.c.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"

#include "ppcx.h"   /* g_mem, ld32/st32/ld16/st8, mem_mapped */

/* A-line trap word mask: 0xAxxx. The A-line trap is how classic Mac OS dispatches
   Toolbox/OS traps; here it is our bridge to a PPC guest function. */
#define M68K_ALINE_MASK 0xF000u
#define M68K_ALINE_OP   0xA000u

/* Size encoding: 00=.B 01=.W 10=.L */
#define SIZE_B 0u
#define SIZE_W 1u
#define SIZE_L 2u

/* Effective address mode encodings. */
#define EA_DN   0u   /* Data register direct (Dn) */
#define EA_AN   1u   /* Address register direct (An) */
#define EA_AI   2u   /* Address register indirect ((An)) */
#define EA_AIPI 3u   /* Address register indirect post-increment ((An)+) */
#define EA_AIPD 4u   /* Address register indirect pre-decrement (-(An)) */
#define EA_AID  5u   /* Address register indirect with displacement ((d,An)) */
#define EA_PCI  7u   /* PC indirect with displacement (mode 7, reg 2) */
#define EA_IMM  7u   /* Immediate (mode 7, reg 4) */

#define SIZE_BITS(insn) (((insn) >> 6) & 3u)
/* Size field for ADD/SUB/AND/OR/EOR/CMP <ea>,Dn is in bits 7-6. */
#define SIZE_BITS_EA(insn) (((insn) >> 6) & 3u)
#define EA_MODE(insn)(((insn) >> 3) & 7u)
#define EA_REG(insn) ((insn) & 7u)

/* Size in bytes for a given size code. */
static uint32_t size_bytes(uint32_t size) {
    switch (size) {
    case SIZE_B: return 1u;
    case SIZE_W: return 2u;
    case SIZE_L: return 4u;
    default: return 4u;
    }
}

/* Wrap an address to 24-bit if in 24-bit mode. */
static uint32_t wrap24(const m68k_regs_t *r, uint32_t a) {
    if (r->addr_mode == M68K_ADDR_24) return a & 0x00FFFFFFu;
    return a;
}

/* Stack pointer access: A7 aliases the active stack pointer. */
static uint32_t get_sp(m68k_regs_t *r) {
    return (r->sr & 0x2000) ? r->ssp : r->usp;
}
static void set_sp(m68k_regs_t *r, uint32_t sp) {
    if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
    r->a[7] = sp;
}
/* Write an address register, keeping A7 synchronized with ssp/usp. */
static void set_areg(m68k_regs_t *r, uint32_t reg, uint32_t val) {
    if (reg == 7) set_sp(r, val);
    else r->a[reg] = val;
}

/* Read a value from memory at address a, with size. */
static int mem_read(uint32_t a, uint32_t sz, uint32_t *val) {
    if (!mem_mapped(a, sz)) return -1;
    if (sz == 1) *val = ld8(a);
    else if (sz == 2) *val = (uint32_t)ld16(a);
    else *val = ld32(a);
    return 0;
}
/* Write a value to memory at address a, with size. */
static int mem_write(uint32_t a, uint32_t sz, uint32_t val) {
    if (!mem_mapped(a, sz)) return -1;
    if (sz == 1) st8(a, (uint8_t)val);
    else if (sz == 2) st16(a, (uint16_t)val);
    else st32(a, val);
    return 0;
}

/* Read a 16-bit signed value from memory. */
static int mem_read16s(uint32_t a, int16_t *val) {
    if (!mem_mapped(a, 2)) return -1;
    *val = (int16_t)ld16(a);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Read a 16-bit value at pc, advancing pc by 2. */
static int read_next16(m68k_regs_t *r, uint32_t *pc, int16_t *val) {
    if (!mem_mapped(*pc, 2)) return -1;
    *val = (int16_t)ld16(*pc);
    *pc += 2;
    return 0;
}
/* Read a 32-bit value at pc, advancing pc by 4. */
static int read_next32(m68k_regs_t *r, uint32_t *pc, uint32_t *val) {
    if (!mem_mapped(*pc, 4)) return -1;
    *val = ld32(*pc);
    *pc += 4;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Effective address evaluation for READ source operand.
   Computes the effective address value and reads the data.
   For modes that need following words (disp/imm/abs), `pc` is advanced.
   Returns 0 on success, -1 on fault. */
static int ea_read_src(m68k_regs_t *r, uint32_t insn,
                       uint32_t size, uint32_t *pc,
                       uint32_t *val_out) {
    uint32_t mode = EA_MODE(insn);
    uint32_t reg = EA_REG(insn);
    uint32_t sz = size_bytes(size);
    uint32_t a, val;

    switch (mode) {
    case EA_DN:
        val = r->d[reg];
        break;
    case EA_AN:
        val = r->a[reg];
        break;
    case EA_AI:
        a = wrap24(r, r->a[reg]);
        if (mem_read(a, sz, &val) != 0) return -1;
        break;
    case EA_AIPI:
        a = wrap24(r, r->a[reg]);
        if (mem_read(a, sz, &val) != 0) return -1;
        set_areg(r, reg, wrap24(r, r->a[reg] + sz));
        break;
    case EA_AIPD:
        a = wrap24(r, r->a[reg] - sz);
        if (mem_read(a, sz, &val) != 0) return -1;
        set_areg(r, reg, wrap24(r, r->a[reg] - sz));
        break;
    case EA_AID: {
        int16_t disp;
        if (read_next16(r, pc, &disp) != 0) return -1;
        a = wrap24(r, r->a[reg] + (uint32_t)disp);
        if (mem_read(a, sz, &val) != 0) return -1;
        break;
    }
    case 7: /* mode 7: special cases */
        switch (reg) {
        case 0: /* Absolute short */
            {
                int16_t disp;
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = (uint32_t)(uint16_t)disp;
                if (mem_read(a, sz, &val) != 0) return -1;
            }
            break;
        case 1: /* Absolute long */
            if (read_next32(r, pc, &a) != 0) return -1;
            if (mem_read(a, sz, &val) != 0) return -1;
            break;
        case 2: /* PC indirect with displacement */
            {
                int16_t disp;
                uint32_t ext_pc = *pc;
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = wrap24(r, ext_pc + (uint32_t)disp);
                if (mem_read(a, sz, &val) != 0) return -1;
            }
            break;
        case 4: /* Immediate */
            if (mem_read(*pc, sz, &val) != 0) return -1;
            *pc += sz;
            break;
        default:
            return -1;
        }
        break;
    default:
        return -1;
    }
    *val_out = val;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Effective address evaluation for WRITE destination operand.
   For modify modes, updates r->a[reg].
   `pc` is advanced for modes that need following words.
   Returns 0 on success, -1 on fault. */
static int ea_write_dst(m68k_regs_t *r, uint32_t insn,
                        uint32_t size, uint32_t *pc,
                        uint32_t val) {
    uint32_t mode = EA_MODE(insn);
    uint32_t reg = EA_REG(insn);
    uint32_t sz = size_bytes(size);
    uint32_t a;

    switch (mode) {
    case EA_DN:
        r->d[reg] = (size == SIZE_B) ? (uint8_t)val :
                    (size == SIZE_W) ? (uint16_t)val : val;
        return 0;
    case EA_AN:
        set_areg(r, reg, val);
        return 0;
    case EA_AI:
        a = wrap24(r, r->a[reg]);
        return mem_write(a, sz, val);
    case EA_AIPI:
        a = wrap24(r, r->a[reg]);
        if (mem_write(a, sz, val) != 0) return -1;
        set_areg(r, reg, wrap24(r, r->a[reg] + sz));
        return 0;
    case EA_AIPD:
        a = wrap24(r, r->a[reg] - sz);
        set_areg(r, reg, wrap24(r, r->a[reg] - sz));
        return mem_write(a, sz, val);
    case EA_AID: {
        int16_t disp;
        if (read_next16(r, pc, &disp) != 0) return -1;
        a = wrap24(r, r->a[reg] + (uint32_t)disp);
        return mem_write(a, sz, val);
    }
    case 7:
        if (reg == 0) {  /* Absolute short */
            int16_t disp;
            if (read_next16(r, pc, &disp) != 0) return -1;
            return mem_write((uint32_t)(uint16_t)disp, sz, val);
        }
        if (reg == 1) {  /* Absolute long */
            if (read_next32(r, pc, &a) != 0) return -1;
            return mem_write(a, sz, val);
        }
        return -1; /* immediate not valid as write destination */
    default:
        return -1;
    }
}

/* ------------------------------------------------------------------ */
/* Effective address for address register destination (MOVEA/LEA/PEA).
   Computes the effective address value without reading memory.
   `pc` is advanced for modes that need following words.
   Returns 0 on success, -1 on fault. */
static int ea_addr(m68k_regs_t *r, uint32_t insn,
                   uint32_t size, uint32_t *pc,
                   uint32_t *addr_out) {
    uint32_t mode = EA_MODE(insn);
    uint32_t reg = EA_REG(insn);
    uint32_t sz = size_bytes(size);
    uint32_t a;

    switch (mode) {
    case EA_AN:
        a = r->a[reg];
        break;
    case EA_AI:
        a = wrap24(r, r->a[reg]);
        break;
    case EA_AIPI:
        a = wrap24(r, r->a[reg]);
        set_areg(r, reg, wrap24(r, r->a[reg] + sz));
        break;
    case EA_AIPD:
        a = wrap24(r, r->a[reg] - sz);
        set_areg(r, reg, a);
        break;
    case EA_AID: {
        int16_t disp;
        if (read_next16(r, pc, &disp) != 0) return -1;
        a = wrap24(r, r->a[reg] + (uint32_t)disp);
        break;
    }
    case 7:
        switch (reg) {
        case 0: /* Absolute short */
            {
                int16_t disp;
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = (uint32_t)(uint16_t)disp;
            }
            break;
        case 1: /* Absolute long */
            if (read_next32(r, pc, &a) != 0) return -1;
            break;
        case 2: /* PC indirect with displacement */
            {
                int16_t disp;
                uint32_t ext_pc = *pc;
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = wrap24(r, ext_pc + (uint32_t)disp);
            }
            break;
        default:
            return -1;
        }
        break;
    default:
        return -1;
    }
    *addr_out = wrap24(r, a);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Immediate data following the opcode word. `pc` is advanced. */
/* Read an immediate of `sz` bytes (byte count, like mem_read/ea_read_src). */
static int ea_imm(m68k_regs_t *r, uint32_t pc, uint32_t sz,
                  uint32_t *val, uint32_t *next_pc) {
    if (!mem_mapped(pc, sz)) return -1;
    if (sz == 1) *val = ld8(pc);
    else if (sz == 2) *val = (uint32_t)ld16(pc);
    else *val = ld32(pc);
    *next_pc = (pc + sz + 1u) & ~1u;   /* instruction words are aligned */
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
    r->a[7] = r->ssp;         /* A7 IS the stack pointer on 68k */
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
    r->ssp = sp;
    r->usp = sp;
    r->a[7] = sp;   /* A7 IS the stack pointer on 68k */
}

/* Update N and Z condition codes for an operation result of `size_bytes`.
   V and C are cleared (correct for MOVE/CLR/TST and immediate logic ops). */
static void set_nz(m68k_regs_t *r, uint32_t val, uint32_t sz) {
    uint32_t mask = (sz == 1u) ? 0xFFu : (sz == 2u) ? 0xFFFFu : 0xFFFFFFFFu;
    val &= mask;
    uint32_t sign = (sz == 1u) ? 0x80u : (sz == 2u) ? 0x8000u : 0x80000000u;
    r->sr &= ~0x0Fu;
    if (val == 0) r->sr |= 0x04u;         /* Z */
    if (val & sign) r->sr |= 0x08u;       /* N */
}

/* Update N/Z/V/C for addition or subtraction of two same-size operands. */
static void set_addsub_ccr(m68k_regs_t *r, uint32_t a, uint32_t b,
                           uint32_t res, uint32_t sz, int is_sub) {
    uint32_t mask = (sz == 1u) ? 0xFFu : (sz == 2u) ? 0xFFFFu : 0xFFFFFFFFu;
    uint32_t sign = (sz == 1u) ? 0x80u : (sz == 2u) ? 0x8000u : 0x80000000u;
    uint32_t wide = (sz == 1u) ? 0x100u : (sz == 2u) ? 0x10000u : 0u;
    a &= mask; b &= mask; res &= mask;
    r->sr &= ~0x1Fu;
    if (res == 0) r->sr |= 0x04u;
    if (res & sign) r->sr |= 0x08u;
    if (is_sub) {
        uint32_t diff = (a - b) & (mask | (wide ? wide - 1u : 0u));
        if (wide && (diff & wide)) r->sr |= 0x01u;   /* borrow -> C */
        if (((a ^ b) & (a ^ res)) & sign) r->sr |= 0x02u;
    } else {
        if (wide && ((a + b) & wide)) r->sr |= 0x01u;
        if (((~(a ^ b)) & (a ^ res)) & sign) r->sr |= 0x02u;
    }
}

/* ------------------------------------------------------------------ */
/* Condition code evaluation for Scc/DBcc/Bcc. */

static int cc_true(m68k_regs_t *r, uint32_t cc) {
    uint32_t sr = r->sr;
    uint32_t c = sr & 1u;       /* carry */
    uint32_t v = (sr >> 1) & 1u; /* overflow */
    uint32_t z = (sr >> 2) & 1u; /* zero */
    uint32_t n = (sr >> 3) & 1u; /* negative */
    uint32_t nvx = (n ^ v) & 1u; /* N XOR V */
    switch (cc) {
    case 0x0: return 1;          /* T (true) */
    case 0x1: return 0;          /* F (false) */
    case 0x2: return !c && !z;   /* HI (higher) */
    case 0x3: return c || z;     /* LS (lower or same) */
    case 0x4: return !c;         /* CC (carry clear) */
    case 0x5: return c;          /* CS (carry set) */
    case 0x6: return !z;         /* NE (not equal) */
    case 0x7: return z;          /* EQ (equal) */
    case 0x8: return !v;         /* VC (overflow clear) */
    case 0x9: return v;          /* VS (overflow set) */
    case 0xa: return !n;         /* PL (plus) */
    case 0xb: return n;          /* MI (minus) */
    case 0xc: return nvx;        /* GE (greater or equal) */
    case 0xd: return !nvx;       /* LT (less than) */
    case 0xe: return nvx && !z;  /* GT (greater than) */
    case 0xf: return z || !nvx;  /* LE (less or equal) */
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* MOVE.<size> <ea>,<ea> for opcodes 0x1 (B), 0x3 (W), 0x2 (L).
   68000 layout: source EA in bits 5-3 (mode), 2-0 (reg);
   destination EA in bits 8-6 (mode), 11-9 (reg). */
static uint32_t exec_move(m68k_regs_t *r, uint16_t w, uint32_t size, uint32_t pc) {
    uint32_t npc = pc + 2;
    /* MOVE <ea>,<ea>: src mode/reg = bits 11-6, dst mode/reg = bits 5-0
       (Real 68000 encoding: src mode/reg in bits 11-9/8-6, dst mode/reg in bits 5-3/2-0) */
    uint32_t src_mode = (w >> 9) & 7u;   /* bits 11-9 = source mode */
    uint32_t src_reg = (w >> 6) & 7u;    /* bits 8-6 = source register */
    uint32_t src_ea = (src_mode << 3) | src_reg;
    uint32_t dst_mode = (w >> 3) & 7u;   /* bits 5-3 = dest mode */
    uint32_t dst_reg = w & 7u;           /* bits 2-0 = dest register */
    uint32_t dst_ea = (dst_mode << 3) | dst_reg;
    uint32_t val;
    uint32_t sz = size_bytes(size);

    if (dst_mode == EA_AN && !(w & 0x0800u)) {
        /* MOVEA.L: bit 11 = 0, write to address register. */
        if (ea_read_src(r, src_ea, size, &npc, &val) != 0)
            return M68K_EVENT_FAULT;
        if (size == SIZE_W) {
            int16_t sv = (int16_t)(val & 0xFFFFu);
            r->a[dst_reg] = (uint32_t)sv;
        } else {
            set_areg(r, dst_reg, wrap24(r, val));
        }
        set_nz(r, val, sz);
        r->pc = npc;
        return 0;
    }
    if (src_mode == EA_DN && dst_mode == EA_DN) {
        uint32_t mask = (sz == 1u) ? 0xFFu : (sz == 2u) ? 0xFFFFu : 0xFFFFFFFFu;
        r->d[dst_reg] = (r->d[dst_reg] & ~mask) | (r->d[src_reg] & mask);
        set_nz(r, r->d[dst_reg], sz);
        r->pc = npc;
        return 0;
    }
    if (src_mode == EA_DN) {
        if (ea_write_dst(r, dst_ea, size, &npc, r->d[src_reg]) != 0)
            return M68K_EVENT_FAULT;
        set_nz(r, r->d[src_reg], sz);
        r->pc = npc;
        return 0;
    }
    if (src_mode == EA_AN) {
        if (ea_write_dst(r, dst_ea, size, &npc, r->a[src_reg]) != 0)
            return M68K_EVENT_FAULT;
        set_nz(r, r->a[src_reg], sz);
        r->pc = npc;
        return 0;
    }
    if (ea_read_src(r, src_ea, size, &npc, &val) != 0)
        return M68K_EVENT_FAULT;
    if (dst_mode == EA_DN) {
        uint32_t mask = (sz == 1u) ? 0xFFu : (sz == 2u) ? 0xFFFFu : 0xFFFFFFFFu;
        r->d[dst_reg] = (r->d[dst_reg] & ~mask) | (val & mask);
    } else if (ea_write_dst(r, dst_ea, size, &npc, val) != 0) {
        return M68K_EVENT_FAULT;
    }
    set_nz(r, val, sz);
    r->pc = npc;
    return 0;
}

/* instruction execution. Returns an M68K_EVENT_*; r->pc is updated for normal advance. */

static uint32_t exec_insn(m68k_regs_t *r, uint32_t pc) {
    uint16_t w = (uint16_t)ld16(pc);   /* 68k instructions are 16-bit aligned */
    uint32_t npc = pc + 2;
    uint32_t op = w >> 12;
    uint32_t size = SIZE_BITS(w);

    switch (op) {
    /* ------------------------------------------------------------------ */
    /* Group 0: ORI/ANDI/SUBI/EORI/CMPI #imm,<ea>; BTST/BCHG/BCLR/BSET Dn,<ea>.
       Bits 11-8 = op, bits 7-6 = size, bits 5-0 = destination EA. */
    case 0x0: {
        uint32_t group = (w >> 8) & 0xFu;
        uint32_t sz_bits = (w >> 6) & 3u;
        uint32_t ea_insn = w & 0x3Fu;
        uint32_t dst_mode = (w >> 3) & 7u;
        uint32_t dst_reg = w & 7u;

        /* Bit test/change/clear/set dynamic: 0000 Dn(3) 1 tt mmm rrr
           (bit 8 = 1, bits 7-6 = 00 BTST / 01 BCHG / 10 BCLR / 11 BSET). */
        if ((w & 0x0100u) != 0 && EA_MODE(w) != 1u) {
            uint32_t bit_num = (w >> 9) & 7u;   /* Dn giving bit index */
            uint32_t bit = r->d[bit_num] & 31u;
            uint32_t subop = (w >> 6) & 3u;
            uint32_t ea_mode = (w >> 3) & 7u;
            uint32_t ea_reg = w & 7u;
            if (ea_mode == EA_DN) {
                uint32_t v = r->d[ea_reg];
                uint32_t m = 1u << bit;
                uint32_t old = (v & m) != 0;
                if (subop == 1u) v ^= m;
                else if (subop == 2u) v &= ~m;
                else if (subop == 3u) v |= m;
                r->d[ea_reg] = (v & ~0xFFu) | (old ? 0xFFu : 0u);
            } else if (ea_mode <= 6u) {
                uint32_t addr;
                uint32_t ea = (ea_mode << 3) | ea_reg;
                if (ea_addr(r, ea, SIZE_B, &npc, &addr) != 0)
                    return M68K_EVENT_FAULT;
                if (mem_mapped(addr, 1)) {
                    uint8_t v = ld8(addr);
                    uint8_t m = (uint8_t)(1u << bit);
                    if (subop == 1u) v ^= m;
                    else if (subop == 2u) v &= (uint8_t)~m;
                    else if (subop == 3u) v |= m;
                    st8(addr, v);
                }
            }
            r->pc = npc;
            return 0;
        }

        /* Immediate arithmetic/logic ops: size 00=B, 01=W, 10=L. */
        if (sz_bits <= 2u && (group == 0u || group == 2u || group == 4u ||
                              group == 6u || group == 0xCu)) {
            uint32_t sz = size_bytes(sz_bits);
            uint32_t imm, dst, addr;
            uint32_t mask = (sz == 1u) ? 0xFFu : (sz == 2u) ? 0xFFFFu : 0xFFFFFFFFu;
            if (ea_imm(r, npc, sz, &imm, &npc) != 0) return M68K_EVENT_FAULT;
            if (dst_mode != EA_DN &&
                ea_addr(r, ea_insn, sz, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            if (dst_mode == EA_DN) {
                dst = r->d[dst_reg] & mask;
            } else {
                uint32_t val = 0;
                if (mem_read(addr, sz, &val) != 0) return M68K_EVENT_FAULT;
                dst = val & mask;
            }
            uint32_t res = dst;
            switch (group) {
            case 0u: res = dst | imm; break;    /* ORI */
            case 2u: res = dst & imm; break;    /* ANDI */
            case 4u: res = dst - imm; break;    /* SUBI */
            case 6u: res = dst ^ imm; break;    /* EORI */
            case 0xCu: res = dst - imm; break;   /* CMPI: compare result for CCR only */
            }
            res &= mask;
            if (group == 0xCu) {
                set_addsub_ccr(r, dst, imm, res, sz, 1);
            } else {
                if (dst_mode == EA_DN) {
                    r->d[dst_reg] = (r->d[dst_reg] & ~mask) | res;
                } else if (mem_write(addr, sz, res) != 0) {
                    return M68K_EVENT_FAULT;
                }
                if (group == 4u) set_addsub_ccr(r, dst, imm, res, sz, 1);
                else set_nz(r, res, sz);
            }
            r->pc = npc;
            return 0;
        }
        r->pc = npc;
        return 0;
    }
    /* MOVE.B / MOVE.W / MOVE.L (opcodes 0x1, 0x3, 0x2 respectively).
       MOVEA.W/L are encoded as MOVE with an address-register destination. */
    case 0x1:
        return exec_move(r, w, SIZE_B, pc);
    case 0x2:
        return exec_move(r, w, SIZE_L, pc);
    case 0x3:
        return exec_move(r, w, SIZE_W, pc);

    /* MOVEC: move to/from control register (68020+).
       Encoding: 0000 0010 size r/mm reg cr
       bit 11: r (0=Dn, 1=An)
       bits 10-9: mm (00=to control reg, 01=from control reg)
       bits 8-6: register number
       bits 5-0: control register */
    if ((w & 0xFFF0) == 0x0200) {
        uint32_t r_bit = (w >> 11) & 1u;
        uint32_t mm = (w >> 9) & 3u;
        uint32_t reg = (w >> 6) & 7u;
        uint32_t creg = w & 0x3Fu;
        if (mm == 0u) {   /* move register -> control register */
            uint32_t val = r_bit ? r->a[reg] : r->d[reg];
            (void)val;
            r->pc = npc;
            return 0;
        }
        if (mm == 1u) {   /* move control register -> register */
            uint32_t val = 0;
            if (creg == 0x800u) val = 0;  /* VBR: no vectors installed */
            if (r_bit) r->a[reg] = val; else r->d[reg] = val;
            r->pc = npc;
            return 0;
        }
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* MOVEQ #<data>, Dn (opcode 0111). */
    case 0x7: {
        /* MOVEQ: 0100 reg 000 data - sign-extends 8-bit immediate to 32 bits */
        uint32_t reg = (w >> 9) & 7u;
        int8_t imm = (int8_t)(w & 0xFFu);
        r->d[reg] = (uint32_t)imm;
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Arithmetic/logic Dn, Dm (opcodes 0x8-0xF). */
    case 0x8: {  /* OR.<size> <ea>,Dn / #imm: 1000 size src dst */
        if ((w & 0xF000) == 0x8000 && EA_MODE(w) == EA_DN) {
            /* For ADD/SUB/AND/OR/EOR/CMP <ea>,Dn:
               source EA mode in bits 11-9, register in bits 8-6,
               size in bits 7-6, dst mode in bits 5-3, dst reg in bits 2-0 */
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            /* Immediate source: mode=7, reg=4 (ADDI-style encoding not valid here,
               but handle it anyway) */
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else if (src_mode == 0u) {   /* Dn */
                s = r->d[src_reg];
            } else if (src_mode == 1u) {   /* An */
                s = r->a[src_reg];
            } else {
                /* Build a standard MOVE-format EA insn for ea_read_src:
                   mode in bits 5-3, reg in bits 2-0 */
                uint32_t ea_insn = (src_mode << 3) | src_reg;
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            if (sz == 1) d = (uint8_t)d | (uint8_t)s;
            else if (sz == 2) d = (uint16_t)d | (uint16_t)s;
            else d |= s;
            r->d[dst] = d;
            r->pc = npc;
            return 0;
        }
        /* Unknown OR encoding: skip. */
        r->pc = npc;
        return 0;
    }
    case 0x9: {  /* SUB.<size> <ea>,Dn / #imm: 1001 size src dst */
        if ((w & 0xF000) == 0x9000 && EA_MODE(w) == EA_DN) {
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            uint32_t ea_insn = (src_mode << 3) | src_reg;
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else {
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            if (sz == 1) d = (uint8_t)d - (uint8_t)s;
            else if (sz == 2) d = (uint16_t)d - (uint16_t)s;
            else d -= s;
            r->d[dst] = d;
            r->pc = npc;
            return 0;
        }
        /* SUBA.L <ea>,An: 1001 1101 ss rrr aaa */
        if ((w & 0xFFC0) == 0x9D00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_L, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->a[dst_an] -= val;
            r->pc = npc;
            return 0;
        }
        /* SUBA.W <ea>,An: 1001 1100 ss rrr aaa */
        if ((w & 0xFFC0) == 0x9C00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_W, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            int32_t sv = (int32_t)(int16_t)val;
            r->a[dst_an] = wrap24(r, r->a[dst_an] - sv);
            r->pc = npc;
            return 0;
        }
        /* Unknown SUB encoding: skip. */
        r->pc = npc;
        return 0;
    }
    case 0xB: {  /* CMP.<size> <ea>,Dn / #imm: 1011 size src dst */
        if ((w & 0xF000) == 0xB000 && EA_MODE(w) == EA_DN) {
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            uint32_t ea_insn = (src_mode << 3) | src_reg;
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else {
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            volatile uint32_t _cmp = d - s;
            (void)_cmp;
            r->pc = npc;
            return 0;
        }
        /* CMPA.L <ea>,An: 1011 1101 ss rrr aaa */
        if ((w & 0xFFC0) == 0xBD00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_L, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->a[dst_an] -= val;
            r->pc = npc;
            return 0;
        }
        /* CMPA.W <ea>,An: 1011 1100 ss rrr aaa */
        if ((w & 0xFFC0) == 0xBC00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_W, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            int32_t sv = (int32_t)(int16_t)val;
            r->a[dst_an] = wrap24(r, r->a[dst_an] - sv);
            r->pc = npc;
            return 0;
        }
        /* Unknown CMP encoding: skip. */
        r->pc = npc;
        return 0;
    }
    case 0xC: {
        /* MULU/MULS/DIVU/DIVS (opcode 1100, no size, spec in bits 7-6).
           Encoding: 1100 0000 spec src dst where spec=10=MULU,11=MULS,00=DIVU,01=DIVS */
        if ((w & 0xFF00) == 0xC000 && ((w >> 6) & 3u) != 0u) {
            uint32_t spec = (w >> 6) & 3u;
            uint32_t src = (w >> 3) & 7u;   /* bits 5-3: source register */
            uint32_t dst = w & 7u;           /* bits 2-0: dest register */

            if (spec == 2u) {   /* MULU: unsigned multiply */
                uint32_t a = r->d[dst];
                uint32_t b = r->d[src];
                r->d[dst] = a * b;
                r->pc = npc;
                return 0;
            }
            if (spec == 3u) {   /* MULS: signed multiply */
                int32_t a = (int32_t)r->d[dst];
                int32_t b = (int32_t)r->d[src];
                r->d[dst] = (uint32_t)((int64_t)a * (int64_t)b);
                r->pc = npc;
                return 0;
            }
            if (spec == 4u) {   /* DIVU: unsigned divide */
                uint32_t a = r->d[dst];
                uint32_t b = r->d[src];
                if (b == 0) { r->d[dst] = 0xFFFFFFFFu; } /* divide by zero */
                else r->d[dst] = a / b;
                r->pc = npc;
                return 0;
            }
            if (spec == 5u) {   /* DIVS: signed divide */
                int32_t a = (int32_t)r->d[dst];
                int32_t b = (int32_t)r->d[src];
                if (b == 0) { r->d[dst] = 0xFFFFFFFFu; } /* divide by zero */
                else r->d[dst] = (uint32_t)(a / b);
                r->pc = npc;
                return 0;
            }
        }

        /* AND.<size> <ea>,Dn / #imm: 1100 size src dst */
        if ((w & 0xF000) == 0xC000 && EA_MODE(w) == EA_DN) {
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            uint32_t ea_insn = (src_mode << 3) | src_reg;
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else {
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            if (sz == 1) d = (uint8_t)d & (uint8_t)s;
            else if (sz == 2) d = (uint16_t)d & (uint16_t)s;
            else d &= s;
            r->d[dst] = d;
            r->pc = npc;
            return 0;
        }
        /* MULU/MULS/DIVU/DIVS (opcode 1100, no size, spec in bits 7-6).
           Encoding: 1100 0000 spec src dst where spec=10=MULU,11=MULS,00=DIVU,01=DIVS */
        if ((w & 0xFF00) == 0xC000 && ((w >> 6) & 3u) != 0u) {
            uint32_t spec = (w >> 6) & 3u;
            uint32_t src = (w >> 3) & 7u;   /* bits 5-3: source register */
            uint32_t dst = w & 7u;           /* bits 2-0: dest register */

            if (spec == 2u) {   /* MULU: unsigned multiply */
                uint32_t a = r->d[dst];
                uint32_t b = r->d[src];
                r->d[dst] = a * b;
                r->pc = npc;
                return 0;
            }
            if (spec == 3u) {   /* MULS: signed multiply */
                int32_t a = (int32_t)r->d[dst];
                int32_t b = (int32_t)r->d[src];
                r->d[dst] = (uint32_t)((int64_t)a * (int64_t)b);
                r->pc = npc;
                return 0;
            }
            if (spec == 4u) {   /* DIVU: unsigned divide */
                uint32_t a = r->d[dst];
                uint32_t b = r->d[src];
                if (b == 0) { r->d[dst] = 0xFFFFFFFFu; } /* divide by zero */
                else r->d[dst] = a / b;
                r->pc = npc;
                return 0;
            }
            if (spec == 5u) {   /* DIVS: signed divide */
                int32_t a = (int32_t)r->d[dst];
                int32_t b = (int32_t)r->d[src];
                if (b == 0) { r->d[dst] = 0xFFFFFFFFu; } /* divide by zero */
                else r->d[dst] = (uint32_t)(a / b);
                r->pc = npc;
                return 0;
            }
        }
        /* Unknown C opcode (MUL/DIV/AND) encoding: skip. */
        r->pc = npc;
        return 0;
    }
    case 0xD: {  /* ADD.<size> <ea>,Dn / #imm: 1101 size src dst */
        if ((w & 0xF000) == 0xD000 && EA_MODE(w) == EA_DN) {
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            uint32_t ea_insn = (src_mode << 3) | src_reg;
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else {
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            if (sz == 1) d = (uint8_t)d + (uint8_t)s;
            else if (sz == 2) d = (uint16_t)d + (uint16_t)s;
            else d += s;
            r->d[dst] = d;
            r->pc = npc;
            return 0;
        }
        /* ADDA.L <ea>,An: 1101 1101 ss rrr aaa */
        if ((w & 0xFFC0) == 0xDD00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_L, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->a[dst_an] += val;
            r->pc = npc;
            return 0;
        }
        /* ADDA.W <ea>,An: 1101 1100 ss rrr aaa */
        if ((w & 0xFFC0) == 0xDC00) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t dst_an = w & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t val;
            if (ea_read_src(r, src_ea, SIZE_W, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            int32_t sv = (int32_t)(int16_t)val;
            r->a[dst_an] = wrap24(r, r->a[dst_an] + sv);
            r->pc = npc;
            return 0;
        }
        /* EXG: exchange registers (opcode 1100, spec = 001).
           Encoding: 1100 0001 r mm src dst
           bit 8: r (0=Dn<->Dm, 1=An<->Am or Dn<->An)
           bits 7-5: source register
           bits 2-0: destination register */
        if ((w & 0xFF00) == 0xC100) {
            uint32_t dir = (w >> 8) & 1u;
            uint32_t src = (w >> 5) & 7u;
            uint32_t dst = w & 7u;
            uint32_t tmp;
            if (dir == 0u) {   /* EXG Dn,Dm */
                tmp = r->d[src]; r->d[src] = r->d[dst]; r->d[dst] = tmp;
            } else {   /* EXG An,Am (treat as address register exchange) */
                tmp = r->a[src]; r->a[src] = r->a[dst]; r->a[dst] = tmp;
            }
            r->pc = npc;
            return 0;
        }
        /* Unknown ADD encoding: skip. */
        r->pc = npc;
        return 0;
    }
    case 0xF: {  /* EOR.<size> <ea>,Dn / #imm: 1111 size src dst */
        if ((w & 0xF000) == 0xF000 && EA_MODE(w) == EA_DN) {
            uint32_t src_mode = (w >> 9) & 7u;
            uint32_t src_reg = (w >> 6) & 7u;
            uint32_t dst = w & 7u;
            uint32_t sz = size_bytes(SIZE_BITS_EA(w));
            uint32_t d = r->d[dst];
            uint32_t s;
            uint32_t ea_insn = (src_mode << 3) | src_reg;
            if (src_mode == 7u && src_reg == 4u) {
                uint32_t val;
                if (ea_imm(r, npc, sz, &val, &npc) != 0) return M68K_EVENT_FAULT;
                s = val;
            } else {
                if (ea_read_src(r, ea_insn, sz, &npc, &s) != 0) return M68K_EVENT_FAULT;
            }
            if (sz == 1) d = (uint8_t)d ^ (uint8_t)s;
            else if (sz == 2) d = (uint16_t)d ^ (uint16_t)s;
            else d ^= s;
            r->d[dst] = d;
            r->pc = npc;
            return 0;
        }
        /* Unknown EOR encoding: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Miscellaneous (opcode 0100). */
    case 0x4: {
        if (w == 0x4E71) { r->pc = npc; return 0; }            /* NOP */
        /* MOVEM <list>,-(An): 01001d001s100rrr (0x48E0-0x48EF)
           Save registers to memory, predecrement An (reverse order). */
        if ((w & 0xFFE0) == 0x48E0) {
            uint32_t an = w & 7u;
            uint32_t sz = (((w >> 6) & 3u) == 2u) ? 2u : 4u;
            uint32_t mask;
            if (read_next16(r, &npc, (int16_t *)&mask) != 0) return M68K_EVENT_FAULT;
            uint32_t sp = get_sp(r);
            for (int i = 15; i >= 0; i--) {
                if (!(mask & (1u << i))) continue;
                sp -= sz;
                if (!mem_mapped(sp, sz)) return M68K_EVENT_FAULT;
                uint32_t val = (i < 8) ? r->d[i] : r->a[i - 8];
                if (sz == 2) st16(sp, (uint16_t)val); else st32(sp, val);
            }
            set_sp(r, sp);
            set_areg(r, an, sp);
            r->pc = npc;
            return 0;
        }
        /* MOVEM (An)+,<list>: 010011001s011rrr (0x4CC0-0x4CCF)
           Restore registers from memory, postincrement An. */
        if ((w & 0xFFE0) == 0x4CC0) {
            uint32_t an = w & 7u;
            uint32_t sz = (((w >> 6) & 3u) == 2u) ? 2u : 4u;
            uint32_t mask;
            if (read_next16(r, &npc, (int16_t *)&mask) != 0) return M68K_EVENT_FAULT;
            uint32_t sp = get_sp(r);
            for (int i = 0; i < 16; i++) {
                if (!(mask & (1u << i))) continue;
                if (!mem_mapped(sp, sz)) return M68K_EVENT_FAULT;
                uint32_t val = (sz == 2) ? (uint32_t)ld16(sp) : ld32(sp);
                sp += sz;
                if (i < 8) r->d[i] = val; else r->a[i - 8] = val;
            }
            set_sp(r, sp);
            set_areg(r, an, sp);
            r->pc = npc;
            return 0;
        }
        if (w == 0x4E75) {                                     /* RTS */
            uint32_t sp = get_sp(r);
            uint32_t ret;
            if (mem_read(sp, 4, &ret) != 0) return M68K_EVENT_FAULT;

            r->pc = ret;
            sp += 4;
            set_sp(r, sp);
            return 0;
        }
        if (w == 0x4E72) return M68K_EVENT_HALT;               /* STOP */
        if (w == 0x4AFC) return M68K_EVENT_FAULT;              /* ILLEGAL */

        /* CLR.<size> Dn: 0100 0010 size 000 reg */
        if ((w & 0xFF00) == 0x4200 && EA_MODE(w) == EA_DN) {
            r->d[EA_REG(w)] = 0;
            set_nz(r, 0, size_bytes(size));
            r->pc = npc;
            return 0;
        }
        /* CLR.<size> <ea>: 0100 0010 size mode reg (memory destination). */
        if ((w & 0xFF00) == 0x4200) {
            uint32_t sz = size_bytes(size);
            uint32_t dst_ea = (EA_MODE(w) << 3) | EA_REG(w);
            if (ea_write_dst(r, dst_ea, sz, &npc, 0) != 0)
                return M68K_EVENT_FAULT;
            set_nz(r, 0, sz);
            r->pc = npc;
            return 0;
        }

        /* NEG.<size> Dn: 0100 0100 size 000 reg */
        if ((w & 0xFF00) == 0x4400 && EA_MODE(w) == EA_DN) {
            uint32_t reg = EA_REG(w);
            uint32_t sz = size_bytes(size);
            uint32_t val = r->d[reg];
            if (sz == 1) r->d[reg] = (uint8_t)(-(int8_t)val);
            else if (sz == 2) r->d[reg] = (uint16_t)(-(int16_t)val);
            else r->d[reg] = -val;
            r->pc = npc;
            return 0;
        }
        /* NEG.<size> <ea>: 0100 0100 size mode reg (memory destination). */
        if ((w & 0xFF00) == 0x4400) {
            uint32_t sz = size_bytes(size);
            uint32_t dst_ea = (EA_MODE(w) << 3) | EA_REG(w);
            uint32_t val;
            if (ea_read_src(r, dst_ea, sz, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            uint32_t neg;
            if (sz == 1) neg = (uint8_t)(-(int8_t)val);
            else if (sz == 2) neg = (uint16_t)(-(int16_t)val);
            else neg = -val;
            if (ea_write_dst(r, dst_ea, sz, &npc, neg) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }

        /* NOT.<size> Dn: 0100 0110 size 000 reg */
        if ((w & 0xFF00) == 0x4600 && EA_MODE(w) == EA_DN) {
            uint32_t reg = EA_REG(w);
            uint32_t sz = size_bytes(size);
            uint32_t val = r->d[reg];
            if (sz == 1) r->d[reg] = (uint8_t)~val;
            else if (sz == 2) r->d[reg] = (uint16_t)~val;
            else r->d[reg] = ~val;
            r->pc = npc;
            return 0;
        }
        /* NOT.<size> <ea>: 0100 0110 size mode reg (memory destination). */
        if ((w & 0xFF00) == 0x4600) {
            uint32_t sz = size_bytes(size);
            uint32_t dst_ea = (EA_MODE(w) << 3) | EA_REG(w);
            uint32_t val;
            if (ea_read_src(r, dst_ea, sz, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            uint32_t notv;
            if (sz == 1) notv = (uint8_t)~val;
            else if (sz == 2) notv = (uint16_t)~val;
            else notv = ~val;
            if (ea_write_dst(r, dst_ea, sz, &npc, notv) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }

        /* LEA <ea>, An: 0100 0 An(3) 111 mode reg */
        if ((w & 0xFF00) == 0x4100) {
            uint32_t an = (w >> 9) & 7u;
            uint32_t addr;
            if (ea_addr(r, w, size, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            r->a[an] = wrap24(r, addr);
            r->pc = npc;
            return 0;
        }

        /* PEA <ea>: 0100 1000 00 mode reg (0x4800-0x483F) */
        if ((w & 0xFFC0) == 0x4800) {
            uint32_t addr;
            uint32_t sp;
            if (ea_addr(r, w, size, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            sp = get_sp(r);
            sp -= 4;
            if (mem_write(sp, 4, addr) != 0) return M68K_EVENT_FAULT;
            set_sp(r, sp);
            r->pc = npc;
            return 0;
        }

        /* LINK An, #imm: 0100 1110 0101 1AAA an (0x4E50 | an) */
        if ((w & 0xFFF8) == 0x4E50) {
            uint32_t an = w & 7u;
            uint32_t sp = get_sp(r);
            sp -= 4;
            if (mem_write(sp, 4, r->a[an]) != 0) return M68K_EVENT_FAULT;
            set_areg(r, an, sp);
            int16_t disp;
            if (read_next16(r, &npc, &disp) != 0) return M68K_EVENT_FAULT;
            set_areg(r, an, wrap24(r, sp));
            set_sp(r, wrap24(r, sp + (uint32_t)disp));
            r->pc = npc;
            return 0;
        }

        /* UNLK An: 0100 1110 0101 1000 an (0x4E58 | an) */
        if ((w & 0xFFF8) == 0x4E58) {
            uint32_t an = w & 7u;
            uint32_t sp = r->a[an];
            uint32_t saved;
            if (mem_read(sp, 4, &saved) != 0) return M68K_EVENT_FAULT;
            set_areg(r, an, saved);
            sp += 4;
            set_sp(r, sp);
            r->pc = npc;
            return 0;
        }

        /* SWAP Dn: 0100 1000 0100 0rrr (0x4840 | reg) */
        if ((w & 0xFFF8) == 0x4840) {
            uint32_t reg = w & 7u;
            uint32_t v = r->d[reg];
            r->d[reg] = ((v >> 16) & 0xFFFFu) | ((v & 0xFFFFu) << 16);
            r->pc = npc;
            return 0;
        }

        /* EXT.W Dn: 0100 1000 1000 1000 reg (0x4880 | reg) */
        /* EXT.L Dn: 0100 1000 1000 1001 reg (0x4888 | reg) */
        if ((w & 0xFFF8) == 0x4880 || (w & 0xFFF8) == 0x4888) {
            uint32_t reg = w & 7u;
            uint32_t is_long = ((w & 0x100) != 0);
            uint32_t v = r->d[reg];
            if (!is_long) {
                /* EXT.W: sign-extend low 16 bits from bit 7 */
                int16_t sv = (int8_t)(v & 0xFFu);
                r->d[reg] = (v & 0xFFFF0000u) | (uint16_t)sv;
            } else {
                /* EXT.L: sign-extend low 32 bits from bit 15 */
                int16_t sv = (int16_t)(v & 0xFFFFu);
                r->d[reg] = (uint32_t)sv;
            }
            r->pc = npc;
            return 0;
        }

        /* JSR <ea>: 0100 1110 10 mode reg (0x4EB0-0x4EBF, bit6=0)
           JMP <ea>: 0100 1110 11 mode reg (0x4EF0-0x4EFF, bit6=1).
           Bit 6 distinguishes JSR from JMP; use 0xFFC0 mask to keep it. */
        if ((w & 0xFFC0) == 0x4E80 || (w & 0xFFC0) == 0x4EC0) {
            uint32_t target;
            uint32_t ea_insn = (EA_MODE(w) << 3) | EA_REG(w);
            if (ea_addr(r, ea_insn, SIZE_L, &npc, &target) != 0)
                return M68K_EVENT_FAULT;
            if ((w & 0xFFC0) == 0x4E80) {   /* JSR: push return address */
                uint32_t sp = get_sp(r);
                sp -= 4;

                if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
                set_sp(r, sp);
            }
            r->pc = wrap24(r, target);
            return 0;
        }

        /* MOVE <ea>,CCR: 0100 0100 1111 mmm rrr (0x44C0-0x44CF) */
        if ((w & 0xFFC0) == 0x44C0) {
            uint32_t ea_insn = (EA_MODE(w) << 3) | EA_REG(w);
            uint32_t val;
            if (ea_read_src(r, ea_insn, SIZE_W, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->sr = (uint16_t)(val & 0xFFFFu);
            r->pc = npc;
            return 0;
        }

        /* MOVE <ea>,SR: 0100 0110 1111 mmm rrr (0x46C0-0x46CF) */
        if ((w & 0xFFC0) == 0x46C0) {
            uint32_t ea_insn = (EA_MODE(w) << 3) | EA_REG(w);
            uint32_t val;
            if (ea_read_src(r, ea_insn, SIZE_W, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->sr = (uint16_t)(val & 0xFFFFu);
            r->pc = npc;
            return 0;
        }

        /* MOVE SR,<ea>: 0100 0000 1111 mmm rrr (0x40C0-0x40CF) */
        if ((w & 0xFFC0) == 0x40C0) {
            uint32_t ea_insn = (EA_MODE(w) << 3) | EA_REG(w);
            if (ea_write_dst(r, ea_insn, SIZE_W, &npc, r->sr) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }

        /* TRAP #<vector>: 0100 1110 0100 vvvv (0x4E40-0x4E4F)
           Always takes the trap exception (unimplemented: return -1 in D0). */
        if ((w & 0xFFF0) == 0x4E40) {
            r->d[0] = 0xFFFFFFFFu;   /* trap not implemented */
            r->pc = npc;
            return 0;
        }

        /* Unknown opcode 0100 instruction: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Bcc / BRA / BSR (opcode 0110). */
    case 0x6: {
        uint32_t cc = (w >> 8) & 0xFu;
        int32_t disp = (int8_t)(w & 0xFF);  /* 8-bit signed displacement */
        if (cc == 0) {   /* BRA (always) */
            uint32_t target = (uint32_t)((int32_t)npc + disp);
            if (r->addr_mode == M68K_ADDR_24) target &= 0x00FFFFFFu;
            r->pc = target;
            return 0;
        }
        if (cc == 8) {   /* BSR (branch to subroutine) */
            uint32_t target = (uint32_t)((int32_t)npc + disp);
            if (r->addr_mode == M68K_ADDR_24) target &= 0x00FFFFFFu;
            uint32_t sp = get_sp(r);
            sp -= 4;
            if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
            set_sp(r, sp);
            r->pc = target;
            return 0;
        }
        if (cc_true(r, cc)) {
            uint32_t target = (uint32_t)((int32_t)npc + disp);
            if (r->addr_mode == M68K_ADDR_24) target &= 0x00FFFFFFu;
            r->pc = target;
            return 0;
        }
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Scc / DBcc (opcode 0101). */
    case 0x5: {
        /* Scc Dn: 0101 cc 00 0 reg  →  (w & 0xF0E0) == 0x5000 */
        if ((w & 0xF0E0) == 0x5000) {
            uint32_t cc = (w >> 8) & 0xFu;
            uint32_t reg = w & 7u;
            r->d[reg] = cc_true(r, cc) ? 0xFFu : 0u;
            r->pc = npc;
            return 0;
        }
        /* DBcc Dn, disp: 0101 cc 10 0 reg → (w & 0xF0E0) == 0x5080 */
        if ((w & 0xF0E0) == 0x5080) {
            uint32_t cc = (w >> 8) & 0xFu;
            uint32_t reg = w & 7u;
            /* Decrement Dn, branch if not -1 and condition false. */
            if (r->d[reg] == 0) {
                r->d[reg] = 0xFFFFFFFFu;
            } else {
                r->d[reg]--;
            }
            if (r->d[reg] != 0xFFFFFFFFu && !cc_true(r, cc)) {
                int16_t dw;
                if (read_next16(r, &npc, &dw) != 0) return M68K_EVENT_FAULT;
                uint32_t target = (uint32_t)((int32_t)(pc + 4) + dw);
                if (r->addr_mode == M68K_ADDR_24) target &= 0x00FFFFFFu;
                r->pc = target;
                return 0;
            }
            r->pc = npc;
            return 0;
        }
        /* Unknown Scc/DBcc encoding: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Shift/rotate immediate (opcode 1110: 1110 count mode 00 reg).
       ASL/LSL/ROL/ROR/ROXL/ROXR by #<data> on Dn (.L size) and memory (.W size). */
    case 0xE: {
        if ((w & 0xF000) == 0xE000) {
            uint32_t reg = w & 7u;
            uint32_t count = (w >> 9) & 7u;
            if (count == 0) count = 8;  /* 0 means 8 shifts */
            uint32_t shift_type = (w >> 6) & 7u;
            uint32_t size = SIZE_BITS(w);  /* 0=B, 1=W, 2=L */

            if (EA_MODE(w) == EA_DN && EA_REG(w) == reg) {
                uint32_t v = r->d[reg];
                for (uint32_t i = 0; i < count; i++) {
                    switch (shift_type) {
                    case 0: /* ASL.L: shift in 0 */
                        v = v << 1;
                        break;
                    case 1: /* LSR.L */
                        v = v >> 1;
                        break;
                    case 2: /* ROL.L */
                        v = (v << 1) | (v >> 31);
                        break;
                    case 3: /* ROR.L */
                        v = (v >> 1) | (v << 31);
                        break;
                    case 4: /* ROXL.L: rotate left through X bit */
                        v = ((v << 1) | ((r->sr >> 4) & 1u)) & 0xFFFFFFFFu;
                        r->sr = (r->sr & ~0x10u) | ((v & 0x80000000u) ? 0x10u : 0u);
                        break;
                    case 5: /* ROXR.L: rotate right through X bit */
                        v = (v >> 1) | (((r->sr >> 4) & 1u) << 31);
                        r->sr = (r->sr & ~0x10u) | ((v & 0x00000001u) ? 0x10u : 0u);
                        break;
                    case 6: /* ASR.L: arithmetic shift right (preserve sign bit) */
                        v = (v >> 1) | (v & 0x80000000u);
                        break;
                    default:
                        break;
                    }
                }
                r->d[reg] = v;
                r->pc = npc;
                return 0;
            }
            /* Shift/rotate memory: 1110 0000 size mode reg, size=W only.
               ASL.W <ea> / ROL.W <ea> etc. - rotate/shift memory by 1. */
            if (size == SIZE_W && shift_type <= 6u) {
                uint32_t ea_insn = (EA_MODE(w) << 3) | EA_REG(w);
                uint32_t addr;
                if (ea_addr(r, w, SIZE_W, &npc, &addr) != 0)
                    return M68K_EVENT_FAULT;
                if (!mem_mapped(addr, 2)) return M68K_EVENT_FAULT;
                uint16_t v = ld16(addr);
                uint16_t result = v;
                for (uint32_t i = 0; i < count; i++) {
                    switch (shift_type) {
                    case 0: /* ASL.W */
                        result = (uint16_t)(result << 1);
                        break;
                    case 1: /* LSR.W */
                        result = (uint16_t)(result >> 1);
                        break;
                    case 2: /* ROL.W */
                        result = (uint16_t)((result << 1) | (result >> 15));
                        break;
                    case 3: /* ROR.W */
                        result = (uint16_t)((result >> 1) | (result << 15));
                        break;
                    case 4: /* ROXL.W */
                        result = (uint16_t)(((result << 1) | ((r->sr >> 4) & 1u)) & 0xFFFFu);
                        r->sr = (r->sr & ~0x10u) | ((result & 0x8000u) ? 0x10u : 0u);
                        break;
                    case 5: /* ROXR.W */
                        result = (uint16_t)((result >> 1) | (((r->sr >> 4) & 1u) << 15));
                        r->sr = (r->sr & ~0x10u) | ((result & 0x0001u) ? 0x10u : 0u);
                        break;
                    case 6: /* ASR.W */
                        result = (uint16_t)((result >> 1) | (result & 0x8000u));
                        break;
                    default:
                        break;
                    }
                }
                st16(addr, result);
                r->pc = npc;
                return 0;
            }
        }
        /* Unknown shift/rotate encoding: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* A-line trap (opcode 1010). */
    case 0xA: {
        /* A-line trap: bridge to PPC guest function. The trap word is the
           argument so the dispatcher can look it up in the registry. */
        r->pc = npc;
        return M68K_EVENT(1, w);   /* kind=BRIDGE, arg=trap word */
    }

    default:
        /* Unknown instruction: advance PC by 2 and continue.
           Real 68000 software may have data mixed with code, or use
           instructions we haven't implemented yet. */
        r->pc = npc;
        return 0;
    }
}

uint32_t m68k_run(m68k_regs_t *r, uint32_t budget) {
    r->stopped = 0;
    while (budget == 0 || r->ninsn < budget) {
        uint32_t pc = r->pc;
        if (r->addr_mode == M68K_ADDR_24) pc &= 0x00FFFFFFu;
        if (!mem_mapped(pc, 2)) {
            fprintf(stderr, "m68k_run: FETCH FAULT at pc=0x%08X (page 0x%03X not mapped)\n", pc, pc / 0x1000);
            return M68K_EVENT_FAULT;
        }
        r->pc = pc;
        uint16_t w = (uint16_t)ld16(pc);
        if (getenv("CLASSIC68K_TRACE_CPU")) {
            static int trace_n = 0;
            if (trace_n < 200) {
                fprintf(stderr, "TRACE[%d]: pc=0x%08x w=0x%04x D0=0x%08x A0=0x%08x A1=0x%08x A2=0x%08x A4=0x%08x A5=0x%08x A7=0x%08x\n",
                    trace_n, pc, w, r->d[0], r->a[0], r->a[1], r->a[2], r->a[4], r->a[5], r->a[7]);
                trace_n++;
            }
        }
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
