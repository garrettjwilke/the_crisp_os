/*
 *  MC68000 code generator for TinyCC (the crisp OS)
 *
 *  Pure MC68000 ISA, big-endian, 2-byte max struct alignment, matching the
 *  m68k-elf-gcc ABI used by Crisp OS's crt0.S, libcrisp.a, and libgcc.a:
 *    - Args pushed right-to-left on stack (%sp), caller cleanup
 *    - Return values: int/ptr in %d0 (ptr also mirrored in %a0),
 *      64-bit long long and double in %d0:%d1 (high in %d0, low in %d1),
 *      float in %d0, large struct via hidden pointer in %a0
 *    - Caller-saved: %d0-%d1, %a0-%a1
 *    - Callee-saved: %d2-%d7, %a2-%a5, frame pointer %a6
 *    - TCC allocatable registers:
 *        RC_INT:   TREG_D0..TREG_D3 -> hardware %d0..%d3
 *        RC_FLOAT: TREG_F0 (%d4:%d5), TREG_F1 (%d6:%d7) (soft-float via libgcc)
 *      %a0 and %a1 are permanently reserved as scratch address registers.
 */

#ifdef TARGET_DEFS_ONLY

#define NB_REGS 6

/* Register classes (general -> specific) */
#define RC_INT    0x0001
#define RC_FLOAT  0x0002
#define RC_D0     0x0004
#define RC_D1     0x0008
#define RC_D2     0x0010
#define RC_D3     0x0020
#define RC_F0     0x0040
#define RC_F1     0x0080

#define RC_IRET   RC_D0
#define RC_IRE2   RC_D1
#define RC_FRET   RC_F0

enum {
    TREG_D0 = 0,
    TREG_D1 = 1,
    TREG_D2 = 2,
    TREG_D3 = 3,
    TREG_F0 = 4, /* %d4 (float / double hi), %d5 (double lo) */
    TREG_F1 = 5, /* %d6 (float / double hi), %d7 (double lo) */
};

#define REG_IRET  TREG_D0
#define REG_IRE2  TREG_D1
#define REG_FRET  TREG_F0

/* Evaluate function arguments right-to-left (C stack order) */
#define INVERT_FUNC_PARAMS

/* Pointer, long double, and alignment matching m68k-elf-gcc -m68000 */
#define PTR_SIZE      4
#define LDOUBLE_SIZE  8
#define LDOUBLE_ALIGN 2
#define MAX_ALIGN     2

#else /* !TARGET_DEFS_ONLY */

#define USING_GLOBALS
#include "tcc.h"

ST_DATA const char * const target_machine_defs =
    "__m68k__\0"
    "__mc68000__\0"
    "__MC68000__\0"
    "__CRISP__\0"
    "__BIG_ENDIAN__\0"
    ;

ST_DATA const int reg_classes[NB_REGS] = {
    RC_INT   | RC_D0,
    RC_INT   | RC_D1,
    RC_INT   | RC_D2,
    RC_INT   | RC_D3,
    RC_FLOAT | RC_F0,
    RC_FLOAT | RC_F1,
};

/* Function codegen state */
static int func_sub_sp_offset;  /* byte offset of prologue link/frame patch */
static int func_movem_offset;   /* byte offset of prologue movem.l patch */
static int func_epilog_loc;     /* saved-regs offset from %a6 */
static int func_used_regs;      /* bitmask of TREG_* used in current function */
static int func_ret_sret_off;   /* local offset holding hidden struct-ret ptr (%a0) */
static int func_has_sret;       /* 1 if current function returns struct via %a0 */

/* Map virtual float reg to hardware data register pair (hi, lo) */
static inline int freg_hi(int r) { return (r == TREG_F0) ? 4 : 6; }
static inline int freg_lo(int r) { return (r == TREG_F0) ? 5 : 7; }

/* Emit 16-bit big-endian instruction word */
ST_FUNC void o(unsigned int c)
{
    int ind1 = ind + 2;
    if (nocode_wanted)
        return;
    if (ind1 > cur_text_section->data_allocated)
        section_realloc(cur_text_section, ind1);
    cur_text_section->data[ind]     = (unsigned char)(c >> 8);
    cur_text_section->data[ind + 1] = (unsigned char)(c & 0xFF);
    ind = ind1;
}

ST_FUNC void gen_fill_nops(int bytes)
{
    while (bytes >= 2) {
        o(0x4E71); /* nop */
        bytes -= 2;
    }
}

static void ol(uint32_t c)
{
    o((unsigned int)(c >> 16));
    o((unsigned int)(c & 0xFFFF));
}

/* Emit a 32-bit absolute address with R_68K_32 relocation */
static void o_sym32(Sym *sym, int addend)
{
    if (!nocode_wanted)
        greloca(cur_text_section, sym, ind, R_68K_32, addend);
    ol(0);
}

static void mark_reg_used(int r)
{
    if (r >= 0 && r < NB_REGS)
        func_used_regs |= (1 << r);
}

/* ---- Low-level MC68000 instruction helpers ---- */

/* move.l #imm32, %dn */
static void emit_mov_imm_d(int d, int32_t imm)
{
    mark_reg_used(d);
    if (imm >= -128 && imm <= 127) {
        o(0x7000 | (d << 9) | (imm & 0xFF)); /* moveq #imm8, %dn */
    } else {
        o(0x203C | (d << 9));
        ol((uint32_t)imm);
    }
}

/* movea.l #imm32, %an */
static void emit_mov_imm_a(int a, int32_t imm)
{
    o(0x207C | (a << 9));
    ol((uint32_t)imm);
}

/* adda.l #imm32, %an */
static void emit_add_imm_a(int a, int32_t imm)
{
    if (imm == 0)
        return;
    if (imm >= 1 && imm <= 8) {
        o(0x5088 | ((imm & 7) << 9) | a); /* addq.l #imm, %an */
    } else if (imm >= -8 && imm <= -1) {
        o(0x5188 | (((-imm) & 7) << 9) | a); /* subq.l #-imm, %an */
    } else if (imm >= -32768 && imm <= 32767) {
        o(0xD0FC | (a << 9)); /* adda.w #imm16, %an */
        o((uint16_t)imm);
    } else {
        o(0xD1FC | (a << 9)); /* adda.l #imm32, %an */
        ol((uint32_t)imm);
    }
}

/* Load effective address (base_a + off) into dst_a (dst_a may equal base_a) */
static void emit_lea_disp(int dst_a, int base_a, int32_t off)
{
    if (off == 0) {
        if (dst_a != base_a)
            o(0x2048 | (dst_a << 9) | base_a); /* movea.l %base_a, %dst_a */
    } else if (off >= -32768 && off <= 32767) {
        o(0x41E8 | (dst_a << 9) | base_a); /* lea off(%base_a), %dst_a */
        o((uint16_t)off);
    } else {
        if (dst_a != base_a)
            o(0x2048 | (dst_a << 9) | base_a);
        emit_add_imm_a(dst_a, off);
    }
}

/* lea sym+off, %an (absolute 32-bit with R_68K_32) */
static void emit_lea_sym(int dst_a, Sym *sym, int32_t off)
{
    o(0x41F9 | (dst_a << 9)); /* lea (abs32).l, %an */
    o_sym32(sym, off);
}

/* jsr sym (absolute 32-bit with R_68K_32) */
static void emit_jsr_sym(Sym *sym, int32_t off)
{
    o(0x4EB9); /* jsr (abs32).l */
    o_sym32(sym, off);
}

/* Call a libgcc helper by token (e.g. TOK___mulsi3) */
static void emit_jsr_helper(int tok)
{
    Sym *sym = external_helper_sym(tok);
    emit_jsr_sym(sym, 0);
}

/* ---- Jump chain management ---- */
/*
 * Intra-function jump chains store (next ? next - func_ind : 0) in the
 * 16-bit displacement slot of bra.w / bcc.w. Since func_ind is the start
 * of the current function and prologue is >= 4 bytes, any valid branch
 * site in the function has (site - func_ind) > 0 and < 65535.
 */

ST_FUNC void gsym_addr(int t, int a)
{
    while (t) {
        unsigned char *ptr = cur_text_section->data + t;
        uint16_t raw = read16be(ptr + 2);
        int next = raw ? (func_ind + (int)raw) : 0;
        int32_t disp = (int32_t)(a - (t + 2));
        if (disp < -32768 || disp > 32767)
            tcc_error("m68k branch displacement out of range (%d)", (int)disp);
        write16be(ptr + 2, (uint16_t)disp);
        t = next;
    }
}

/* Emit a 4-byte branch instruction (bra.w or bcc.w) chained to t */
static int emit_branch_chain(uint16_t opcode, int t)
{
    int pos;
    uint16_t enc;
    if (nocode_wanted)
        return t;
    pos = ind;
    enc = t ? (uint16_t)(t - func_ind) : 0;
    o(opcode);
    o(enc);
    return pos;
}

ST_FUNC int gjmp(int t)
{
    return emit_branch_chain(0x6000, t); /* bra.w */
}

ST_FUNC void gjmp_addr(int a)
{
    int32_t disp;
    if (nocode_wanted)
        return;
    disp = (int32_t)(a - (ind + 2));
    if (disp >= -32768 && disp <= 32767) {
        o(0x6000); /* bra.w disp */
        o((uint16_t)disp);
    } else {
        /* Fallback for huge functions: jmp (abs32).l with section-relative reloc */
        tcc_error("m68k backward branch out of range (%d)", (int)disp);
    }
}

/* Map TCC comparison token (TOK_EQ..TOK_UGT) to MC68000 condition code */
static int tok_to_cc(int op)
{
    switch (op) {
    case TOK_EQ:  return 0x7; /* EQ */
    case TOK_NE:  return 0x6; /* NE */
    case TOK_LT:  return 0xD; /* LT */
    case TOK_GE:  return 0xC; /* GE */
    case TOK_LE:  return 0xF; /* LE */
    case TOK_GT:  return 0xE; /* GT */
    case TOK_ULT: return 0x5; /* CS / LO */
    case TOK_UGE: return 0x4; /* CC / HS */
    case TOK_ULE: return 0x3; /* LS */
    case TOK_UGT: return 0x2; /* HI */
    default:
        tcc_error("m68k: unexpected condition op 0x%x", op);
        return 0x7;
    }
}

ST_FUNC int gjmp_cond(int op, int t)
{
    int cc = tok_to_cc(op);
    return emit_branch_chain((uint16_t)(0x6000 | (cc << 8)), t); /* bcc.w */
}

ST_FUNC int gjmp_append(int n, int t)
{
    if (n) {
        int n1 = n;
        for (;;) {
            unsigned char *p = cur_text_section->data + n1;
            uint16_t raw = read16be(p + 2);
            if (!raw) {
                write16be(p + 2, t ? (uint16_t)(t - func_ind) : 0);
                break;
            }
            n1 = func_ind + (int)raw;
        }
        return n;
    }
    return t;
}

/* ---- Load & Store ---- */

/* Compute effective address of lvalue sv into address register dst_a (%a0 or %a1) */
static void load_lval_addr(int dst_a, SValue *sv)
{
    int fr = sv->r;
    int v = fr & VT_VALMASK;
    int32_t fc = (int32_t)sv->c.i;

    if (v == VT_LOCAL) {
        emit_lea_disp(dst_a, 6, fc); /* %a6 + fc */
    } else if (v == VT_LLOCAL) {
        /* Spilled pointer to lvalue lives at %a6 + fc */
        emit_lea_disp(dst_a, 6, fc);
        o(0x2050 | (dst_a << 9) | dst_a); /* movea.l (%dst_a), %dst_a */
    } else if (v == VT_CONST) {
        if (fr & VT_SYM) {
            emit_lea_sym(dst_a, sv->sym, fc);
        } else {
            emit_mov_imm_a(dst_a, fc);
        }
    } else if (v < VT_CONST) {
        /* Address is in integer data register v */
        o(0x2040 | (dst_a << 9) | v); /* movea.l %dv, %dst_a */
    } else {
        tcc_error("m68k: unsupported lvalue base %d", v);
    }
}

/* Load value sv into register r */
ST_FUNC void load(int r, SValue *sv)
{
    int fr = sv->r;
    int ft = sv->type.t;
    int bt = ft & VT_BTYPE;
    int v = fr & VT_VALMASK;
    int32_t fc = (int32_t)sv->c.i;

    mark_reg_used(r);

    if (fr & VT_LVAL) {
        /* Compute address into %a0 (or use %a6 directly for small local disp) */
        int use_a6 = (v == VT_LOCAL && fc >= -32768 && fc <= 32767 &&
                      ((bt != VT_DOUBLE && bt != VT_LDOUBLE) || fc <= 32763));
        int base_a = use_a6 ? 6 : 0;
        if (!use_a6)
            load_lval_addr(0, sv);

        if (r >= TREG_F0) {
            int dhi = freg_hi(r), dlo = freg_lo(r);
            if (bt == VT_FLOAT) {
                if (use_a6) {
                    o(0x2028 | (dhi << 9) | 6);
                    o((uint16_t)fc);
                } else {
                    o(0x2010 | (dhi << 9) | 0); /* move.l (%a0), %dhi */
                }
            } else {
                /* double / long double (8 bytes, big-endian: hi at +0, lo at +4) */
                if (use_a6) {
                    o(0x2028 | (dhi << 9) | 6); o((uint16_t)fc);
                    o(0x2028 | (dlo << 9) | 6); o((uint16_t)(fc + 4));
                } else {
                    o(0x2010 | (dhi << 9) | 0);
                    o(0x2028 | (dlo << 9) | 0); o(4);
                }
            }
            return;
        }

        /* Integer load into data register r */
        if (bt == VT_BYTE || bt == VT_BOOL) {
            if (use_a6) {
                o(0x1028 | (r << 9) | 6); o((uint16_t)fc); /* move.b fc(%a6), %dr */
            } else {
                o(0x1010 | (r << 9) | base_a); /* move.b (%a0), %dr */
            }
            if ((ft & VT_UNSIGNED) || bt == VT_BOOL) {
                o(0x0280 | r); ol(0x000000FFU); /* andi.l #0xFF, %dr */
            } else {
                o(0x4880 | r); /* ext.w %dr */
                o(0x48C0 | r); /* ext.l %dr */
            }
        } else if (bt == VT_SHORT) {
            if (use_a6) {
                o(0x3028 | (r << 9) | 6); o((uint16_t)fc); /* move.w fc(%a6), %dr */
            } else {
                o(0x3010 | (r << 9) | base_a); /* move.w (%a0), %dr */
            }
            if (ft & VT_UNSIGNED) {
                o(0x0280 | r); ol(0x0000FFFFU); /* andi.l #0xFFFF, %dr */
            } else {
                o(0x48C0 | r); /* ext.l %dr */
            }
        } else {
            /* 32-bit int / ptr / float-in-int */
            if (use_a6) {
                o(0x2028 | (r << 9) | 6); o((uint16_t)fc); /* move.l fc(%a6), %dr */
            } else {
                o(0x2010 | (r << 9) | base_a); /* move.l (%a0), %dr */
            }
        }
        return;
    }

    /* Non-lvalue loads */
    if (v == VT_CONST) {
        if (fr & VT_SYM) {
            emit_lea_sym(0, sv->sym, fc);   /* lea sym+fc, %a0 */
            o(0x2008 | (r << 9) | 0);       /* move.l %a0, %dr */
        } else if (r >= TREG_F0) {
            /* Shouldn't normally happen since float consts go to .rodata,
               but handle gracefully if passed directly */
            int dhi = freg_hi(r), dlo = freg_lo(r);
            if (bt == VT_FLOAT) {
                union { float f; uint32_t u; } u;
                u.f = sv->c.f;
                emit_mov_imm_d(dhi, (int32_t)u.u);
            } else {
                union { double d; uint64_t u; } u;
                u.d = sv->c.d;
                emit_mov_imm_d(dhi, (int32_t)(u.u >> 32));
                emit_mov_imm_d(dlo, (int32_t)(u.u & 0xFFFFFFFFU));
            }
        } else {
            emit_mov_imm_d(r, fc);
        }
    } else if (v == VT_LOCAL) {
        emit_lea_disp(0, 6, fc);     /* lea fc(%a6), %a0 */
        o(0x2008 | (r << 9) | 0);    /* move.l %a0, %dr */
    } else if (v == VT_CMP) {
        int cc = tok_to_cc((int)sv->c.i);
        o(0x50C0 | (cc << 8) | r);   /* scc %dr (low byte = 0xFF or 0x00) */
        o(0x0280 | r); ol(1);        /* andi.l #1, %dr -> 1 or 0 */
    } else if (v == VT_JMP || v == VT_JMPI) {
        int t = v & 1;
        emit_mov_imm_d(r, t);
        o(0x6000); o(2);             /* bra.w +2 (skip next 2-byte moveq) */
        gsym((int)sv->c.i);
        emit_mov_imm_d(r, t ^ 1);    /* moveq #(t^1), %dr (always 2 bytes!) */
    } else if (v != r) {
        /* Register-to-register move */
        if (r >= TREG_F0 && v >= TREG_F0) {
            o(0x2000 | (freg_hi(r) << 9) | freg_hi(v));
            o(0x2000 | (freg_lo(r) << 9) | freg_lo(v));
        } else if (r < TREG_F0 && v < TREG_F0) {
            o(0x2000 | (r << 9) | v); /* move.l %dv, %dr */
        } else {
            tcc_error("m68k: invalid reg-to-reg move %d -> %d", v, r);
        }
    }
}

/* Store register r into lvalue v */
ST_FUNC void store(int r, SValue *sv)
{
    int fr = sv->r;
    int ft = sv->type.t;
    int bt = ft & VT_BTYPE;
    int v = fr & VT_VALMASK;
    int32_t fc = (int32_t)sv->c.i;

    int use_a6 = (v == VT_LOCAL && fc >= -32768 && fc <= 32767 &&
                  ((bt != VT_DOUBLE && bt != VT_LDOUBLE) || fc <= 32763));
    int base_a = use_a6 ? 6 : 0;
    if (!use_a6)
        load_lval_addr(0, sv);

    if (r >= TREG_F0) {
        int dhi = freg_hi(r), dlo = freg_lo(r);
        if (bt == VT_FLOAT) {
            if (use_a6) {
                o(0x2140 | (6 << 9) | dhi); o((uint16_t)fc);
            } else {
                o(0x2080 | (0 << 9) | dhi); /* move.l %dhi, (%a0) */
            }
        } else {
            if (use_a6) {
                o(0x2140 | (6 << 9) | dhi); o((uint16_t)fc);
                o(0x2140 | (6 << 9) | dlo); o((uint16_t)(fc + 4));
            } else {
                o(0x2080 | (0 << 9) | dhi);
                o(0x2140 | (0 << 9) | dlo); o(4);
            }
        }
        return;
    }

    if (bt == VT_BYTE || bt == VT_BOOL) {
        if (use_a6) {
            o(0x1140 | (6 << 9) | r); o((uint16_t)fc); /* move.b %dr, fc(%a6) */
        } else {
            o(0x1080 | (base_a << 9) | r); /* move.b %dr, (%a0) */
        }
    } else if (bt == VT_SHORT) {
        if (use_a6) {
            o(0x3140 | (6 << 9) | r); o((uint16_t)fc); /* move.w %dr, fc(%a6) */
        } else {
            o(0x3080 | (base_a << 9) | r); /* move.w %dr, (%a0) */
        }
    } else {
        if (use_a6) {
            o(0x2140 | (6 << 9) | r); o((uint16_t)fc); /* move.l %dr, fc(%a6) */
        } else {
            o(0x2080 | (base_a << 9) | r); /* move.l %dr, (%a0) */
        }
    }
}

/* ---- Function Call, Prologue, Epilogue ---- */

/* Struct return: return 0 so TCC allocates a caller buffer and passes its ptr.
 * Note: we pass the hidden pointer in %a0 to match m68k-elf-gcc! */
ST_FUNC int gfunc_sret(CType *vt, int variadic, CType *ret, int *ret_align, int *regsize)
{
    (void)vt; (void)variadic; (void)ret; (void)regsize;
    *ret_align = 2;
    return 0;
}

/* Emit a call to the function at vtop[0], with nb_args arguments above it */
ST_FUNC void gfunc_call(int nb_args)
{
    int i, args_size = 0;
    int r, align, size;
    CType *ret_type;
    int has_sret = 0;

    /* Check if the last argument (first in C order because of INVERT_FUNC_PARAMS)
       is a hidden struct-return pointer */
    ret_type = &vtop[-nb_args].type.ref->type;
    if ((ret_type->t & VT_BTYPE) == VT_STRUCT) {
        has_sret = 1;
    }

    /* Push arguments right-to-left (vtop[0] is rightmost arg because INVERT_FUNC_PARAMS) */
    for (i = 0; i < nb_args; i++) {
        int bt = vtop->type.t & VT_BTYPE;

        /* If this is the hidden struct-return pointer (last iteration), save it
           for %a0 after all other args are pushed instead of pushing on stack */
        if (has_sret && i == nb_args - 1) {
            /* Keep it on vstack for a moment; we'll load into %a0 right before jsr */
            break;
        }

        if (bt == VT_STRUCT) {
            size = type_size(&vtop->type, &align);
            /* Align pushed struct size to 4 bytes on stack (matching m68k-elf-gcc) */
            int push_sz = (size + 3) & ~3;
            emit_add_imm_a(7, -push_sz); /* suba.l #push_sz, %sp */
            /* Copy struct from source address to (%sp) */
            vtop->r &= ~VT_LVAL;
            r = gv(RC_INT);
            o(0x2040 | (0 << 9) | r);    /* movea.l %dr, %a0 (src) */
            o(0x2048 | (1 << 9) | 7);    /* movea.l %sp, %a1 (dst) */
            {
                int rem = size;
                while (rem >= 4) {
                    o(0x22D8); /* move.l (%a0)+, (%a1)+ */
                    rem -= 4;
                }
                while (rem >= 2) {
                    o(0x32D8); /* move.w (%a0)+, (%a1)+ */
                    rem -= 2;
                }
                if (rem == 1) {
                    o(0x12D8); /* move.b (%a0)+, (%a1)+ */
                }
            }
            args_size += push_sz;
        } else if (bt == VT_DOUBLE || bt == VT_LDOUBLE) {
            r = gv(RC_FLOAT);
            /* Push low word first, then high word (big-endian on stack: hi at 0(%sp), lo at 4(%sp)) */
            o(0x2F00 | freg_lo(r)); /* move.l %dlo, -(%sp) */
            o(0x2F00 | freg_hi(r)); /* move.l %dhi, -(%sp) */
            args_size += 8;
        } else if (bt == VT_FLOAT) {
            r = gv(RC_FLOAT);
            o(0x2F00 | freg_hi(r)); /* move.l %dhi, -(%sp) */
            args_size += 4;
        } else if (bt == VT_LLONG) {
            lexpand();
            /* vtop[-1] = low word, vtop[0] = high word.
               Push low word first, then high word so big-endian hi is at 0(%sp)! */
            vswap();
            r = gv(RC_INT);
            o(0x2F00 | r); /* move.l %d_lo, -(%sp) */
            vpop();
            r = gv(RC_INT);
            o(0x2F00 | r); /* move.l %d_hi, -(%sp) */
            args_size += 8;
        } else {
            r = gv(RC_INT);
            o(0x2F00 | r); /* move.l %dr, -(%sp) */
            args_size += 4;
        }
        vpop();
    }

    /* Save any live caller-saved registers across the call */
    save_regs(0);

    /* If struct return, load hidden destination pointer into %a0 (and pop it) */
    if (has_sret) {
        r = gv(RC_INT);
        o(0x2040 | (0 << 9) | r); /* movea.l %dr, %a0 */
        vpop();
    }

    /* Call function at vtop[0] */
    if ((vtop->r & (VT_VALMASK | VT_LVAL)) == VT_CONST && (vtop->r & VT_SYM)) {
        emit_jsr_sym(vtop->sym, (int32_t)vtop->c.i);
    } else {
        /* Indirect call: preserve %a0 if has_sret! Use %a1 for target! */
        r = gv(RC_INT);
        o(0x2040 | (1 << 9) | r); /* movea.l %dr, %a1 */
        o(0x4E91);                /* jsr (%a1) */
    }

    /* Clean up arguments from stack */
    if (args_size)
        emit_add_imm_a(7, args_size);

    /* Fix up return value registers to match TCC's internal convention */
    {
        int rbt = ret_type->t & VT_BTYPE;
        if (rbt == VT_LLONG) {
            /* m68k-elf-gcc returns hi in %d0, lo in %d1;
               TCC expects lo in REG_IRET (%d0), hi in REG_IRE2 (%d1) */
            o(0xC141); /* exg %d0, %d1 */
        } else if (rbt == VT_FLOAT) {
            mark_reg_used(TREG_F0);
            o(0x2000 | (freg_hi(TREG_F0) << 9) | 0); /* move.l %d0, %d4 */
        } else if (rbt == VT_DOUBLE || rbt == VT_LDOUBLE) {
            mark_reg_used(TREG_F0);
            o(0x2000 | (freg_hi(TREG_F0) << 9) | 0); /* move.l %d0, %d4 */
            o(0x2000 | (freg_lo(TREG_F0) << 9) | 1); /* move.l %d1, %d5 */
        }
    }

    vpop();
}

ST_FUNC void gfunc_prolog(Sym *func_sym)
{
    CType *func_type = &func_sym->type;
    Sym *sym = func_type->ref;
    int addr = 8; /* +0(%a6)=saved %a6, +4(%a6)=return PC, +8(%a6)=first arg */
    int size, align;

    func_vt = sym->type;
    func_var = (sym->f.func_type == FUNC_ELLIPSIS);
    func_used_regs = 0;
    func_has_sret = 0;
    loc = 0;

    /* Reserve 12 bytes for prologue:
     *   [0..5]  link %a6, #0 + suba.l #frame_size, %sp (or link %a6, #-frame + nop nop)
     *   [6..11] movem.l <mask>, (%sp) (4 bytes) + nop (2 bytes)
     * Patched in gfunc_epilog once exact frame size and used regs are known.
     */
    func_sub_sp_offset = ind;
    o(0x4E56); o(0);       /* link %a6, #0 */
    o(0x4E71); o(0x4E71);  /* placeholder for suba.l #imm32, %sp (or nops) */
    o(0x4E71);             /* 10 bytes total so far */
    func_movem_offset = ind;
    o(0x4E71); o(0x4E71);  /* 4 bytes placeholder for movem.l <mask>, (%sp) */

    /* If returning a struct, hidden destination pointer arrived in %a0.
       Save it into a local slot and bind func_vc to that slot. */
    if ((func_vt.t & VT_BTYPE) == VT_STRUCT) {
        func_has_sret = 1;
        loc = (loc - 4) & ~3;
        func_ret_sret_off = loc;
        func_vc = loc;
        o(0x2D48); o((uint16_t)loc); /* move.l %a0, loc(%a6) */
    }

    /* Bind incoming parameters on stack starting at +8(%a6) */
    while ((sym = sym->next) != NULL) {
        CType *type = &sym->type;
        size = type_size(type, &align);
        /* m68k-elf-gcc promotes/pads each stack arg to a multiple of 4 bytes;
           for 1-byte and 2-byte scalar args in big-endian, the value sits at
           the low bytes of the 4-byte stack slot! */
        int slot_size = (size + 3) & ~3;
        int param_addr = addr;
        int bt = type->t & VT_BTYPE;
        if (bt == VT_BYTE || bt == VT_BOOL)
            param_addr += 3;
        else if (bt == VT_SHORT)
            param_addr += 2;
        sym_push(sym->v & ~SYM_FIELD, type, VT_LOCAL | VT_LVAL, param_addr);
        addr += slot_size;
    }
    func_epilog_loc = addr;
}

ST_FUNC void gfunc_epilog(void)
{
    uint16_t save_mask = 0;
    int nb_saved = 0;
    int frame_size;
    int save_off;
    int rbt = func_vt.t & VT_BTYPE;

    /* Move return value to m68k-elf-gcc ABI registers */
    if (rbt == VT_LLONG) {
        /* TCC placed lo in %d0, hi in %d1; m68k-elf-gcc expects hi in %d0, lo in %d1 */
        o(0xC141); /* exg %d0, %d1 */
    } else if (rbt == VT_FLOAT) {
        o(0x2000 | (0 << 9) | freg_hi(TREG_F0)); /* move.l %d4, %d0 */
    } else if (rbt == VT_DOUBLE || rbt == VT_LDOUBLE) {
        o(0x2000 | (0 << 9) | freg_hi(TREG_F0)); /* move.l %d4, %d0 */
        o(0x2000 | (1 << 9) | freg_lo(TREG_F0)); /* move.l %d5, %d1 */
    } else if (rbt == VT_PTR) {
        /* Mirror pointer return into %a0 as well as %d0 */
        o(0x2040 | (0 << 9) | 0); /* movea.l %d0, %a0 */
    } else if (func_has_sret) {
        /* Return hidden struct pointer in %d0 (and %a0) */
        o(0x202E); o((uint16_t)func_ret_sret_off); /* move.l off(%a6), %d0 */
        o(0x2040 | (0 << 9) | 0);                  /* movea.l %d0, %a0 */
    }

    /* Compute callee-saved register mask (bit 0=D0 .. bit 7=D7) */
    if (func_used_regs & (1 << TREG_D2)) { save_mask |= (1 << 2); nb_saved++; }
    if (func_used_regs & (1 << TREG_D3)) { save_mask |= (1 << 3); nb_saved++; }
    if (func_used_regs & (1 << TREG_F0)) { save_mask |= (1 << 4) | (1 << 5); nb_saved += 2; }
    if (func_used_regs & (1 << TREG_F1)) { save_mask |= (1 << 6) | (1 << 7); nb_saved += 2; }

    /* Align locals to 4 bytes and place saved registers right below locals */
    frame_size = (-loc + 3) & ~3;
    save_off = -(frame_size + nb_saved * 4);
    frame_size += nb_saved * 4;

    /* Restore callee-saved registers from save_off(%a6) (safe even with VLAs!) */
    if (save_mask) {
        if (save_off >= -32768) {
            o(0x4CEE); o(save_mask); o((uint16_t)save_off); /* movem.l save_off(%a6), <mask> */
        } else {
            emit_lea_disp(0, 6, save_off);
            o(0x4CD0); o(save_mask); /* movem.l (%a0), <mask> */
        }
    }

    o(0x4E5E); /* unlk %a6 */
    o(0x4E75); /* rts */

    /* Patch prologue frame allocation and movem.l */
    if (!nocode_wanted) {
        unsigned char *p = cur_text_section->data + func_sub_sp_offset;
        if (frame_size <= 32768) {
            /* link %a6, #-frame_size ; nop ; nop ; nop */
            write16be(p + 0, 0x4E56);
            write16be(p + 2, (uint16_t)(-frame_size));
            write16be(p + 4, 0x4E71);
            write16be(p + 6, 0x4E71);
            write16be(p + 8, 0x4E71);
        } else {
            /* link %a6, #0 ; suba.l #frame_size, %sp */
            write16be(p + 0, 0x4E56);
            write16be(p + 2, 0x0000);
            write16be(p + 4, 0x9FFC); /* suba.l #imm32, %sp */
            write32be(p + 6, (uint32_t)frame_size);
        }
        if (save_mask) {
            unsigned char *mp = cur_text_section->data + func_movem_offset;
            write16be(mp + 0, 0x48D7); /* movem.l <mask>, (%sp) */
            write16be(mp + 2, save_mask);
        }
    }
}

/* ---- Integer Operations ---- */

/* Call a 2-argument 32-bit libgcc helper (e.g. __mulsi3, __divsi3) */
static void gen_int_helper2(int tok)
{
    int r, fr;
    gv2(RC_INT, RC_INT);
    r  = vtop[-1].r;
    fr = vtop[0].r;
    vtop--;
    save_regs(1); /* save everything except vtop (which we're replacing) */
    o(0x2F00 | fr); /* push arg2 (rhs) */
    o(0x2F00 | r);  /* push arg1 (lhs) */
    emit_jsr_helper(tok);
    emit_add_imm_a(7, 8);
    vtop->r = TREG_D0;
}

ST_FUNC void gen_opi(int op)
{
    int r, fr, c;

    switch (op) {
    case '+':
    case TOK_ADDC1:
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap();
            r = gv(RC_INT);
            vswap();
            vtop--;
            if (op == '+' && c == 0)
                return;
            if (op == '+' && c >= 1 && c <= 8) {
                o(0x5080 | ((c & 7) << 9) | r); /* addq.l #c, %dr */
            } else if (op == '+' && c >= -8 && c <= -1) {
                o(0x5180 | (((-c) & 7) << 9) | r); /* subq.l #-c, %dr */
            } else {
                o(0x0680 | r); ol((uint32_t)c); /* addi.l #c, %dr (sets X!) */
            }
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0xD080 | (r << 9) | fr); /* add.l %dfr, %dr (sets X!) */
        }
        break;

    case TOK_ADDC2:
        gv2(RC_INT, RC_INT);
        r = vtop[-1].r; fr = vtop[0].r; vtop--;
        o(0xD180 | (r << 9) | fr); /* addx.l %dfr, %dr */
        break;

    case '-':
    case TOK_SUBC1:
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap();
            r = gv(RC_INT);
            vswap();
            vtop--;
            if (op == '-' && c == 0)
                return;
            if (op == '-' && c >= 1 && c <= 8) {
                o(0x5180 | ((c & 7) << 9) | r); /* subq.l #c, %dr */
            } else {
                o(0x0480 | r); ol((uint32_t)c); /* subi.l #c, %dr (sets X!) */
            }
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0x9080 | (r << 9) | fr); /* sub.l %dfr, %dr (sets X!) */
        }
        break;

    case TOK_SUBC2:
        gv2(RC_INT, RC_INT);
        r = vtop[-1].r; fr = vtop[0].r; vtop--;
        o(0x9180 | (r << 9) | fr); /* subx.l %dfr, %dr */
        break;

    case '&':
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap(); r = gv(RC_INT); vswap(); vtop--;
            o(0x0280 | r); ol((uint32_t)c); /* andi.l #c, %dr */
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0xC080 | (r << 9) | fr); /* and.l %dfr, %dr */
        }
        break;

    case '|':
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap(); r = gv(RC_INT); vswap(); vtop--;
            o(0x0080 | r); ol((uint32_t)c); /* ori.l #c, %dr */
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0x8080 | (r << 9) | fr); /* or.l %dfr, %dr */
        }
        break;

    case '^':
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap(); r = gv(RC_INT); vswap(); vtop--;
            o(0x0A80 | r); ol((uint32_t)c); /* eori.l #c, %dr */
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0xB180 | (fr << 9) | r); /* eor.l %dfr, %dr */
        }
        break;

    case TOK_SHL:
    case TOK_SHR:
    case TOK_SAR:
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i & 31;
            vswap(); r = gv(RC_INT); vswap(); vtop--;
            while (c > 0) {
                int step = c > 8 ? 8 : c;
                uint16_t cnt = (uint16_t)((step & 7) << 9);
                if (op == TOK_SHL)
                    o(0xE188 | cnt | r); /* lsl.l #step, %dr */
                else if (op == TOK_SHR)
                    o(0xE088 | cnt | r); /* lsr.l #step, %dr */
                else
                    o(0xE080 | cnt | r); /* asr.l #step, %dr */
                c -= step;
            }
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            /* Mask shift count to 0..31? 68000 shifts mod 64, C allows UB >= 32 */
            if (op == TOK_SHL)
                o(0xE1A8 | (fr << 9) | r); /* lsl.l %dfr, %dr */
            else if (op == TOK_SHR)
                o(0xE0A8 | (fr << 9) | r); /* lsr.l %dfr, %dr */
            else
                o(0xE0A0 | (fr << 9) | r); /* asr.l %dfr, %dr */
        }
        break;

    case '*':
        gen_int_helper2(TOK___mulsi3);
        break;

    case '/':
    case TOK_PDIV:
        gen_int_helper2(TOK___divsi3);
        break;

    case TOK_UDIV:
        gen_int_helper2(TOK___udivsi3);
        break;

    case '%':
        gen_int_helper2(TOK___modsi3);
        break;

    case TOK_UMOD:
        gen_int_helper2(TOK___umodsi3);
        break;

    case TOK_UMULL:
        /* 32x32 -> 64 unsigned multiply via __muldi3((uint64_t)a, (uint64_t)b) */
        gv2(RC_INT, RC_INT);
        r  = vtop[-1].r;
        fr = vtop[0].r;
        vtop--;
        save_regs(1);
        save_reg(TREG_D0);
        save_reg(TREG_D1);
        /* Push (uint64_t)fr (lo then hi=0), then (uint64_t)r (lo then hi=0) */
        o(0x2F00 | fr); /* move.l %dfr, -(%sp) */
        o(0x42A7);      /* clr.l -(%sp) */
        o(0x2F00 | r);  /* move.l %dr, -(%sp) */
        o(0x42A7);      /* clr.l -(%sp) */
        emit_jsr_helper(TOK___muldi3);
        emit_add_imm_a(7, 16);
        o(0xC141);      /* exg %d0, %d1 -> %d0=lo, %d1=hi */
        vtop->r  = TREG_D0;
        vtop->r2 = TREG_D1;
        break;

    default:
        /* Comparisons: TOK_EQ, TOK_NE, TOK_LT, TOK_GE, TOK_LE, TOK_GT,
           TOK_ULT, TOK_UGE, TOK_ULE, TOK_UGT */
        if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
            c = (int)vtop->c.i;
            vswap(); r = gv(RC_INT); vswap(); vtop--;
            if (c == 0) {
                o(0x4A80 | r); /* tst.l %dr */
            } else {
                o(0x0C80 | r); ol((uint32_t)c); /* cmpi.l #c, %dr */
            }
        } else {
            gv2(RC_INT, RC_INT);
            r = vtop[-1].r; fr = vtop[0].r; vtop--;
            o(0xB080 | (r << 9) | fr); /* cmp.l %dfr, %dr (computes %dr - %dfr) */
        }
        vset_VT_CMP(op);
        break;
    }
}

/* ---- Soft-Float Operations via libgcc ---- */

ST_FUNC void gen_opf(int op)
{
    int is_double = ((vtop->type.t & VT_BTYPE) != VT_FLOAT);
    int r, fr, tok;

    gv2(RC_FLOAT, RC_FLOAT);
    r  = vtop[-1].r;
    fr = vtop[0].r;
    vtop--;
    save_regs(1);

    /* Push arg2 (fr) then arg1 (r) */
    if (is_double) {
        o(0x2F00 | freg_lo(fr));
        o(0x2F00 | freg_hi(fr));
        o(0x2F00 | freg_lo(r));
        o(0x2F00 | freg_hi(r));
    } else {
        o(0x2F00 | freg_hi(fr));
        o(0x2F00 | freg_hi(r));
    }

    switch (op) {
    case '+': tok = is_double ? TOK___adddf3 : TOK___addsf3; break;
    case '-': tok = is_double ? TOK___subdf3 : TOK___subsf3; break;
    case '*': tok = is_double ? TOK___muldf3 : TOK___mulsf3; break;
    case '/': tok = is_double ? TOK___divdf3 : TOK___divsf3; break;
    case TOK_EQ: tok = is_double ? TOK___eqdf2 : TOK___eqsf2; break;
    case TOK_NE: tok = is_double ? TOK___nedf2 : TOK___nesf2; break;
    case TOK_LT: tok = is_double ? TOK___ltdf2 : TOK___ltsf2; break;
    case TOK_LE: tok = is_double ? TOK___ledf2 : TOK___lesf2; break;
    case TOK_GT: tok = is_double ? TOK___gtdf2 : TOK___gtsf2; break;
    case TOK_GE: tok = is_double ? TOK___gedf2 : TOK___gesf2; break;
    default:
        tcc_error("m68k: unsupported float op 0x%x", op);
        return;
    }

    emit_jsr_helper(tok);
    emit_add_imm_a(7, is_double ? 16 : 8);

    if (op >= TOK_ULT && op <= TOK_GT) {
        /* libgcc __cmp*2 returns:
           __eq*2: 0 if ==; __ne*2: !=0 if !=;
           __lt*2: <0 if <; __le*2: <=0 if <=;
           __gt*2: >0 if >; __ge*2: >=0 if >= */
        o(0x4A80 | 0); /* tst.l %d0 */
        vset_VT_CMP(op);
    } else {
        mark_reg_used(TREG_F0);
        o(0x2000 | (freg_hi(TREG_F0) << 9) | 0); /* move.l %d0, %d4 */
        if (is_double)
            o(0x2000 | (freg_lo(TREG_F0) << 9) | 1); /* move.l %d1, %d5 */
        vtop->r = TREG_F0;
    }
}

/* ---- Type Conversions ---- */

ST_FUNC void gen_cvt_itof(int t)
{
    int is_double = ((t & VT_BTYPE) != VT_FLOAT);
    int sbt = vtop->type.t & VT_BTYPE;
    int is_unsigned = (vtop->type.t & VT_UNSIGNED) != 0;
    int tok;

    if (sbt == VT_LLONG) {
        int rlo, rhi;
        lexpand();
        vswap();
        rlo = gv(RC_INT);
        vpop();
        rhi = gv(RC_INT);
        save_regs(1);
        o(0x2F00 | rlo);
        o(0x2F00 | rhi);
        if (is_unsigned)
            tok = is_double ? TOK___floatundidf : TOK___floatundisf;
        else
            tok = is_double ? TOK___floatdidf : TOK___floatdisf;
        emit_jsr_helper(tok);
        emit_add_imm_a(7, 8);
    } else {
        int r = gv(RC_INT);
        save_regs(1);
        o(0x2F00 | r);
        if (is_unsigned)
            tok = is_double ? TOK___floatunsidf : TOK___floatunsisf;
        else
            tok = is_double ? TOK___floatsidf : TOK___floatsisf;
        emit_jsr_helper(tok);
        emit_add_imm_a(7, 4);
    }

    mark_reg_used(TREG_F0);
    o(0x2000 | (freg_hi(TREG_F0) << 9) | 0);
    if (is_double)
        o(0x2000 | (freg_lo(TREG_F0) << 9) | 1);
    vtop->r = TREG_F0;
}

ST_FUNC void gen_cvt_ftoi(int t)
{
    int is_double = ((vtop->type.t & VT_BTYPE) != VT_FLOAT);
    int dbt = t & VT_BTYPE;
    int is_unsigned = (t & VT_UNSIGNED) != 0;
    int r = gv(RC_FLOAT);
    int tok;

    save_regs(1);
    if (is_double) {
        o(0x2F00 | freg_lo(r));
        o(0x2F00 | freg_hi(r));
    } else {
        o(0x2F00 | freg_hi(r));
    }

    if (dbt == VT_LLONG) {
        if (is_unsigned)
            tok = is_double ? TOK___fixunsdfdi : TOK___fixunssfdi;
        else
            tok = is_double ? TOK___fixdfdi : TOK___fixsfdi;
    } else if (is_unsigned) {
        tok = is_double ? TOK___fixunsdfsi : TOK___fixunssfsi;
    } else {
        tok = is_double ? TOK___fixdfsi : TOK___fixsfsi;
    }

    emit_jsr_helper(tok);
    emit_add_imm_a(7, is_double ? 8 : 4);

    if (dbt == VT_LLONG) {
        o(0xC141); /* exg %d0, %d1 */
        vtop->r  = TREG_D0;
        vtop->r2 = TREG_D1;
    } else {
        vtop->r = TREG_D0;
    }
}

ST_FUNC void gen_cvt_ftof(int t)
{
    int src_double = ((vtop->type.t & VT_BTYPE) != VT_FLOAT);
    int dst_double = ((t & VT_BTYPE) != VT_FLOAT);
    if (src_double == dst_double)
        return;

    int r = gv(RC_FLOAT);
    save_regs(1);
    if (src_double) {
        o(0x2F00 | freg_lo(r));
        o(0x2F00 | freg_hi(r));
        emit_jsr_helper(TOK___truncdfsf2);
        emit_add_imm_a(7, 8);
    } else {
        o(0x2F00 | freg_hi(r));
        emit_jsr_helper(TOK___extendsfdf2);
        emit_add_imm_a(7, 4);
    }

    mark_reg_used(TREG_F0);
    o(0x2000 | (freg_hi(TREG_F0) << 9) | 0);
    if (dst_double)
        o(0x2000 | (freg_lo(TREG_F0) << 9) | 1);
    vtop->r = TREG_F0;
}

/* ---- Computed goto & VLA support ---- */

ST_FUNC void ggoto(void)
{
    int r = gv(RC_INT);
    o(0x2040 | (0 << 9) | r); /* movea.l %dr, %a0 */
    o(0x4ED0);                /* jmp (%a0) */
    vpop();
}

ST_FUNC void gen_vla_sp_save(int addr)
{
    /* move.l %sp, addr(%a6) */
    if (addr >= -32768 && addr <= 32767) {
        o(0x2D4F); o((uint16_t)addr);
    } else {
        emit_lea_disp(0, 6, addr);
        o(0x208F); /* move.l %sp, (%a0) */
    }
}

ST_FUNC void gen_vla_sp_restore(int addr)
{
    /* movea.l addr(%a6), %sp */
    if (addr >= -32768 && addr <= 32767) {
        o(0x2E6E); o((uint16_t)addr);
    } else {
        emit_lea_disp(0, 6, addr);
        o(0x2E50); /* movea.l (%a0), %sp */
    }
}

ST_FUNC void gen_vla_alloc(CType *type, int align)
{
    int r;
    (void)type; (void)align;
    r = gv(RC_INT);
    /* Align size up to 4 bytes: addq.l #3, %dr ; andi.l #-4, %dr */
    o(0x5680 | r);         /* addq.l #3, %dr */
    o(0x0280 | r); ol(0xFFFFFFFCU); /* andi.l #-4, %dr */
    o(0x9FC0 | r);         /* suba.l %dr, %sp */
    o(0x2008 | (r << 9) | 7); /* move.l %sp, %dr */
}

#endif /* !TARGET_DEFS_ONLY */
