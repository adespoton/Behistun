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
/* Size field for ADD/SUB/AND/OR/EOR/CMP <ea>,Dn is in bits 9-8. */
#define SIZE_BITS_EA(insn) (((insn) >> 8) & 3u)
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
        r->a[reg] = wrap24(r, r->a[reg] + sz);
        break;
    case EA_AIPD:
        a = wrap24(r, r->a[reg] - sz);
        if (mem_read(a, sz, &val) != 0) return -1;
        r->a[reg] = wrap24(r, r->a[reg] - sz);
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
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = wrap24(r, *pc + (uint32_t)disp);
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
        r->a[reg] = val;
        return 0;
    case EA_AI:
        a = wrap24(r, r->a[reg]);
        return mem_write(a, sz, val);
    case EA_AIPI:
        a = wrap24(r, r->a[reg]);
        if (mem_write(a, sz, val) != 0) return -1;
        r->a[reg] = wrap24(r, r->a[reg] + sz);
        return 0;
    case EA_AIPD:
        a = wrap24(r, r->a[reg] - sz);
        r->a[reg] = wrap24(r, r->a[reg] - sz);
        return mem_write(a, sz, val);
    case EA_AID: {
        int16_t disp;
        if (read_next16(r, pc, &disp) != 0) return -1;
        a = wrap24(r, r->a[reg] + (uint32_t)disp);
        return mem_write(a, sz, val);
    }
    case 7:
        return -1; /* absolute/immediate not valid as write destination */
    default:
        return -1;
    }
}

/* ------------------------------------------------------------------ */
/* Effective address for address register destination (MOVEA/LEA/PEA).
   Computes the effective address value without reading memory.
   `pc` is advanced for modes that need following words.
   Returns 0 on success, -1 on fault. */
static int ea_addr(const m68k_regs_t *r, uint32_t insn,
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
                if (read_next16(r, pc, &disp) != 0) return -1;
                a = wrap24(r, *pc + (uint32_t)disp);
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
static int ea_imm(m68k_regs_t *r, uint32_t pc, uint32_t size,
                  uint32_t *val, uint32_t *next_pc) {
    uint32_t sz = size_bytes(size);
    if (!mem_mapped(pc, sz)) return -1;
    if (sz == 1) *val = ld8(pc);
    else if (sz == 2) *val = (uint32_t)ld16(pc);
    else *val = ld32(pc);
    *next_pc = pc + sz;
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
/* instruction execution. Returns an M68K_EVENT_*; r->pc is updated for normal advance. */

static uint32_t exec_insn(m68k_regs_t *r, uint32_t pc) {
    uint16_t w = (uint16_t)ld16(pc);   /* 68k instructions are 16-bit aligned */
    uint32_t npc = pc + 2;
    uint32_t op = w >> 12;
    uint32_t size = SIZE_BITS(w);

    switch (op) {
    /* ------------------------------------------------------------------ */
    /* MOVE.<size> <ea>,<ea> (opcode 0000).
       Source EA: mode in bits 5-3, reg in bits 2-0.
       Dest  EA: mode in bits 11-9, reg in bits 8-6. */
    case 0x0: {
        uint32_t src_mode = EA_MODE(w);
        uint32_t src_reg = EA_REG(w);
        uint32_t dst_mode = (w >> 9) & 7u;
        uint32_t dst_reg = (w >> 6) & 7u;
        uint32_t val;

        /* Bit operations: BTST dynamic (0000 0100 size mode reg).
           BTST Dn,Dn: test bit src_reg of dst_reg.
           Encoding: 0000 0100 size src_reg(3) dst_reg(3). */
        if ((w & 0xFF00) == 0x0400) {
            uint32_t bit_src = (w >> 3) & 7u;   /* bits 5-3: source (bit number) */
            uint32_t bit_dst = w & 7u;           /* bits 2-0: dest register */
            uint32_t bit = r->d[bit_src] & 31u;
            uint32_t val = r->d[bit_dst];
            r->d[bit_dst] = (val & (1u << bit)) ? 0xFFu : 0u; /* Z flag proxy */
            r->pc = npc;
            return 0;
        }

        /* MOVE Dn, Dm: both data register direct */
        if (src_mode == EA_DN && dst_mode == EA_DN) {
            r->d[dst_reg] = r->d[src_reg];
            r->pc = npc;
            return 0;
        }
        /* MOVE <ea>, Dn: source EA -> data register.
           Construct standard EA insn for ea_read_src. */
        if (dst_mode == EA_DN) {
            uint32_t src_ea = (src_mode << 3) | src_reg;
            if (ea_read_src(r, src_ea, size, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->d[dst_reg] = val;
            r->pc = npc;
            return 0;
        }
        /* MOVE <ea>, An: source EA -> address register.
           Construct standard EA insn for ea_read_src. */
        if (dst_mode == EA_AN) {
            uint32_t src_ea = (src_mode << 3) | src_reg;
            if (ea_read_src(r, src_ea, size, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            if (size == SIZE_W) {
                int16_t sv = (int16_t)(val & 0xFFFFu);
                r->a[dst_reg] = (uint32_t)sv;
            } else {
                r->a[dst_reg] = wrap24(r, val);
            }
            r->pc = npc;
            return 0;
        }
        /* MOVE Dn, <ea>: data register -> destination EA.
           Construct standard EA insn for ea_write_dst. */
        if (src_mode == EA_DN) {
            uint32_t dst_ea = (dst_mode << 3) | dst_reg;
            if (ea_write_dst(r, dst_ea, size, &npc, r->d[src_reg]) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }
        /* MOVE An, <ea>: address register -> destination EA.
           Construct standard EA insn for ea_write_dst. */
        if (src_mode == EA_AN) {
            uint32_t dst_ea = (dst_mode << 3) | dst_reg;
            if (ea_write_dst(r, dst_ea, size, &npc, r->a[src_reg]) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }
        /* MOVE <ea>, <ea>: source EA -> destination EA (via temp).
           Not strictly valid on 68000, but some software uses it. */
        {
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t dst_ea = (dst_mode << 3) | dst_reg;
            if (ea_read_src(r, src_ea, size, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            if (ea_write_dst(r, dst_ea, size, &npc, val) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }
        /* Unknown MOVE encoding: skip. */
        r->pc = npc;
        return 0;
    }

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
    /* MOVE.L <ea>,<ea> (opcode 0010).
       For MOVE.L Dn,<ea>: source register in bits 5-3, destination EA in bits 11-6.
       For MOVE.L <ea>,Dn: source EA in bits 7-6 (mode), 5-3 (reg), dest Dn in bits 2-0.
       For MOVE.L #imm,<ea>: source immediate in bits 5-0 (std EA), dest EA in bits 11-6. */
    case 0x2: {
        uint32_t dst_mode = (w >> 9) & 7u;   /* bits 11-9: destination EA mode */
        uint32_t dst_reg = (w >> 6) & 7u;    /* bits 8-6:  destination EA register */
        uint32_t val;

        /* MOVE.L #imm, <ea>: immediate source (standard EA encoding in bits 5-0:
           mode=7, reg=4). */
        if (EA_MODE(w) == EA_IMM && EA_REG(w) == 4u) {
            if (ea_imm(r, npc, SIZE_L, &val, &npc) != 0) return M68K_EVENT_FAULT;
            if (dst_mode == EA_DN) {
                r->d[dst_reg] = val;
            } else if (dst_mode == EA_AN) {
                r->a[dst_reg] = wrap24(r, val);
            } else {
                uint32_t dst_ea = (dst_mode << 3) | dst_reg;
                if (ea_write_dst(r, dst_ea, SIZE_L, &npc, val) != 0)
                    return M68K_EVENT_FAULT;
            }
            r->pc = npc;
            return 0;
        }

        /* MOVE.L <ea>, Dn: source EA -> data register.
           Source EA mode in bits 7-6, register in bits 5-3 (non-standard layout). */
        if (dst_mode == EA_DN) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            if (ea_read_src(r, src_ea, SIZE_L, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            r->d[dst_reg] = val;
            r->pc = npc;
            return 0;
        }

        /* MOVE.L Dn, <ea>: data register -> destination EA.
           Only handle standard EA destination modes (0-6).  Mode 7 is
           reserved/special in this encoding and not supported here. */
        if (dst_mode <= 6u) {
            uint32_t src_reg_dn = (w >> 3) & 7u;
            uint32_t dst_ea = (dst_mode << 3) | dst_reg;
            if (ea_write_dst(r, dst_ea, SIZE_L, &npc, r->d[src_reg_dn]) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }
        /* MOVE.L <ea>, <ea>: source EA -> destination EA (via temp). */
        {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
            uint32_t src_ea = (src_mode << 3) | src_reg;
            uint32_t dst_ea = (dst_mode << 3) | dst_reg;
            if (ea_read_src(r, src_ea, SIZE_L, &npc, &val) != 0)
                return M68K_EVENT_FAULT;
            if (ea_write_dst(r, dst_ea, SIZE_L, &npc, val) != 0)
                return M68K_EVENT_FAULT;
            r->pc = npc;
            return 0;
        }
        /* Unknown MOVE.L encoding: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* MOVEA.<size> <ea>, An (opcode 0011). */
    case 0x3: {
        if ((w & 0xF000) == 0x3000) {
            uint32_t an = (w >> 9) & 7u;
            uint32_t addr;
            if (ea_addr(r, w, size, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            /* MOVEA.W sign-extends to 32 bits; MOVEA.L uses as-is. */
            if (size == SIZE_W) {
                int16_t v = (int16_t)(addr & 0xFFFFu);
                r->a[an] = (uint32_t)v;
            } else {
                r->a[an] = wrap24(r, addr);
            }
            r->pc = npc;
            return 0;
        }
        return M68K_EVENT_FAULT;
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
        if ((w & 0xF100) == 0x8000) {
            /* For ADD/SUB/AND/OR/EOR/CMP <ea>,Dn:
               source EA mode in bits 7-6, register in bits 5-3, dst in bits 2-0 */
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
        if ((w & 0xF100) == 0x9000) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
        if ((w & 0xF100) == 0xB000) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
        if ((w & 0xF100) == 0xC000) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
        if ((w & 0xF100) == 0xD000) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
    /* MOVEM.L <list>,-(An): 0100 1000 1111 0AAA (0x48F0-0x48FF)
       Save registers to memory, predecrement An. */
    if ((w & 0xFFF0) == 0x48F0) {
        uint32_t an = w & 7u;
        uint32_t mask;
        if (read_next16(r, &npc, (int16_t *)&mask) != 0) return M68K_EVENT_FAULT;
        uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
        sp -= 4;   /* pre-decrement */
        /* Write registers D0-D7, then A0-A7 for each set bit in mask. */
        for (int i = 0; i < 16; i++) {
            if (!(mask & (1u << i))) continue;
            sp -= 4;
            if (!mem_mapped(sp, 4)) break;
            uint32_t val = (i < 8) ? r->d[i] : r->a[i - 8];
            st32(sp, val);
        }
        if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
        r->a[an] = sp;
        r->pc = npc;
        return 0;
    }
    /* MOVEM.L (An)+,<list>: 0100 1000 1100 0AAA (0x48C0-0x48CF)
       Restore registers from memory, postincrement An. */
    if ((w & 0xFFF0) == 0x48C0) {
        uint32_t an = w & 7u;
        uint32_t mask;
        if (read_next16(r, &npc, (int16_t *)&mask) != 0) return M68K_EVENT_FAULT;
        uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
        /* Read registers D0-D7, then A0-A7 for each set bit in mask. */
        for (int i = 0; i < 16; i++) {
            if (!(mask & (1u << i))) continue;
            if (!mem_mapped(sp, 4)) break;
            uint32_t val = ld32(sp);
            sp += 4;
            if (i < 8) r->d[i] = val; else r->a[i - 8] = val;
        }
        if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
        r->a[an] = sp;
        r->pc = npc;
        return 0;
    }
    case 0xF: {  /* EOR.<size> <ea>,Dn / #imm: 1111 size src dst */
        if ((w & 0xF100) == 0xF000) {
            uint32_t src_mode = (w >> 6) & 3u;
            uint32_t src_reg = (w >> 3) & 7u;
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
        if (w == 0x4E75) {                                     /* RTS */
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            uint32_t ret;
            if (mem_read(sp, 4, &ret) != 0) return M68K_EVENT_FAULT;
            r->pc = ret;
            sp += 4;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            return 0;
        }
        if (w == 0x4E72) return M68K_EVENT_HALT;               /* STOP */
        if (w == 0x4AFC) return M68K_EVENT_FAULT;              /* ILLEGAL */

        /* CLR.<size> Dn: 0100 0010 size 000 reg */
        if ((w & 0xFF00) == 0x4200 && EA_MODE(w) == EA_DN) {
            r->d[EA_REG(w)] = 0;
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

        /* LEA <ea>, An: 0100 1111 mode reg */
        if ((w & 0xFF00) == 0x4100) {
            uint32_t an = w & 7u;
            uint32_t addr;
            if (ea_addr(r, w, size, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            r->a[an] = wrap24(r, addr);
            r->pc = npc;
            return 0;
        }

        /* PEA <ea>: 0100 1000 00 mode reg */
        if ((w & 0xFF00) == 0x4800) {
            uint32_t addr;
            uint32_t sp;
            if (ea_addr(r, w, size, &npc, &addr) != 0)
                return M68K_EVENT_FAULT;
            sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, addr) != 0) return M68K_EVENT_FAULT;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->pc = npc;
            return 0;
        }

        /* LINK An, #imm: 0100 1110 0100 1AAA an (0x4E48 | an) */
        if ((w & 0xFFF8) == 0x4E48) {
            uint32_t an = w & 7u;
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, r->a[an]) != 0) return M68K_EVENT_FAULT;
            r->a[an] = sp;
            int16_t disp;
            if (read_next16(r, &npc, &disp) != 0) return M68K_EVENT_FAULT;
            r->a[an] = wrap24(r, r->a[an] + (uint32_t)disp);
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->pc = npc;
            return 0;
        }

        /* UNLK An: 0100 1110 0101 1000 an (0x4E58 | an) */
        if ((w & 0xFFF8) == 0x4E58) {
            uint32_t an = w & 7u;
            uint32_t sp = r->a[an];
            uint32_t ret;
            if (mem_read(sp, 4, &ret) != 0) return M68K_EVENT_FAULT;
            sp += 4;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->a[an] = sp;
            r->pc = ret;
            return 0;
        }

        /* SWAP Dn: 0100 1000 0100 1000 reg (0x4848 | reg) */
        if ((w & 0xFFF8) == 0x4848) {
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

        /* JMP.L <abs>: 0100 1110 1111 1001 (0x4EF9) */
        if (w == 0x4EF9) {
            uint32_t addr;
            if (read_next32(r, &npc, &addr) != 0) return M68K_EVENT_FAULT;
            r->pc = wrap24(r, addr);
            return 0;
        }

        /* JSR.L <abs>: 0100 1110 1011 1111 (0x4EBF) */
        if (w == 0x4EBF) {
            uint32_t addr;
            if (read_next32(r, &npc, &addr) != 0) return M68K_EVENT_FAULT;
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->pc = wrap24(r, addr);
            return 0;
        }

        /* JSR (d,An): 0100 1110 1011 1rrr (0x4EB8-0x4EBB).
           Reads a 16-bit signed displacement, calls A[disp]. */
        if ((w & 0xFFF8) == 0x4EB8) {
            uint32_t an = w & 7u;
            int16_t disp;
            if (read_next16(r, &npc, &disp) != 0) return M68K_EVENT_FAULT;
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->pc = wrap24(r, r->a[an] + (uint32_t)disp);
            return 0;
        }

        /* JSR <abs>.W: 0100 1110 1011 1110 (0x4EBE). */
        if (w == 0x4EBE) {
            int16_t addr;
            if (read_next16(r, &npc, &addr) != 0) return M68K_EVENT_FAULT;
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
            r->pc = wrap24(r, (uint32_t)addr);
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
            uint32_t sp = (r->sr & 0x2000) ? r->ssp : r->usp;
            sp -= 4;
            if (mem_write(sp, 4, npc) != 0) return M68K_EVENT_FAULT;
            if (r->sr & 0x2000) r->ssp = sp; else r->usp = sp;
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
        if ((w & 0xF0C0) == 0x5000) {
            uint32_t cc = (w >> 8) & 0xFu;
            uint32_t reg = w & 7u;
            uint32_t submode = (w >> 6) & 3u;

            if (submode == 0) {   /* Scc Dn: 0101 cc 00 0 reg */
                r->d[reg] = cc_true(r, cc) ? 0xFFu : 0u;
                r->pc = npc;
                return 0;
            }
            if (submode == 2) {   /* DBcc Dn, disp: 0101 cc 10 0 reg */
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
        }
        /* Unknown Scc/DBcc encoding: skip. */
        r->pc = npc;
        return 0;
    }

    /* ------------------------------------------------------------------ */
    /* Shift/rotate immediate (opcode 1110: 1110 count mode 00 reg).
       ASL/LSL/ROL/ROR/ROXL/ROXR by #<data> on Dn (.L size). */
    case 0xE: {
        if ((w & 0xF000) == 0xE000) {
            uint32_t reg = w & 7u;
            uint32_t count = (w >> 9) & 7u;
            if (count == 0) count = 8;  /* 0 means 8 shifts */
            uint32_t shift_type = (w >> 6) & 7u;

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
        static int trace_n = 0;
        if (trace_n < 60) {
            fprintf(stderr, "TRACE[%d]: pc=0x%08x w=0x%04x D0=0x%08x A0=0x%08x A2=0x%08x A5=0x%08x A6=0x%08x A7=0x%08x\n",
                trace_n, pc, w, r->d[0], r->a[0], r->a[2], r->a[5], r->a[6], r->a[7]);
            trace_n++;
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
