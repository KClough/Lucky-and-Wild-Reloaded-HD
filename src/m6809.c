/* Motorola 6809 interpreter (written for this project). */
#include "m6809.h"
#include <string.h>

#define CC_E 0x80
#define CC_F 0x40
#define CC_H 0x20
#define CC_I 0x10
#define CC_N 0x08
#define CC_Z 0x04
#define CC_V 0x02
#define CC_C 0x01

#define RD(a) (c->rd(c->user, (u16)(a)))
#define WR(a,v) (c->wr(c->user, (u16)(a), (u8)(v)))
#define D_REG ((u16)((c->a << 8) | c->b))
#define SET_D(v) do { u16 _v = (u16)(v); c->a = _v >> 8; c->b = (u8)_v; } while (0)

static inline u8 fetch(m6809 *c) { return RD(c->pc++); }
static inline u16 fetch16(m6809 *c) { u16 h = fetch(c); return (u16)(h << 8 | fetch(c)); }
static inline u16 rd16(m6809 *c, u16 a) { return (u16)(RD(a) << 8 | RD((u16)(a + 1))); }
static inline void wr16(m6809 *c, u16 a, u16 v) { WR(a, v >> 8); WR((u16)(a + 1), v); }

static inline void push8s(m6809 *c, u8 v) { WR(--c->s, v); }
static inline void push16s(m6809 *c, u16 v) { WR(--c->s, v); WR(--c->s, v >> 8); }
static inline u8 pull8s(m6809 *c) { return RD(c->s++); }
static inline u16 pull16s(m6809 *c) { u16 h = RD(c->s++); return (u16)(h << 8 | RD(c->s++)); }
static inline void push8u(m6809 *c, u8 v) { WR(--c->u, v); }
static inline void push16u(m6809 *c, u16 v) { WR(--c->u, v); WR(--c->u, v >> 8); }
static inline u8 pull8u(m6809 *c) { return RD(c->u++); }
static inline u16 pull16u(m6809 *c) { u16 h = RD(c->u++); return (u16)(h << 8 | RD(c->u++)); }

static inline void nz8(m6809 *c, u8 r) { c->cc &= ~(CC_N | CC_Z); if (r & 0x80) c->cc |= CC_N; if (!r) c->cc |= CC_Z; }
static inline void nz16(m6809 *c, u16 r) { c->cc &= ~(CC_N | CC_Z); if (r & 0x8000) c->cc |= CC_N; if (!r) c->cc |= CC_Z; }

/* ---- arithmetic helpers ---- */
static u8 op_add8(m6809 *c, u8 a, u8 b, int carry)
{
    unsigned r = a + b + carry;
    c->cc &= ~(CC_H | CC_N | CC_Z | CC_V | CC_C);
    if ((a ^ b ^ r) & 0x10) c->cc |= CC_H;
    if (r & 0x100) c->cc |= CC_C;
    if ((~(a ^ b) & (a ^ r)) & 0x80) c->cc |= CC_V;
    nz8(c, (u8)r);
    return (u8)r;
}
static u8 op_sub8(m6809 *c, u8 a, u8 b, int borrow)
{
    unsigned r = a - b - borrow;
    c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x100) c->cc |= CC_C;
    if (((a ^ b) & (a ^ r)) & 0x80) c->cc |= CC_V;
    nz8(c, (u8)r);
    return (u8)r;
}
static u16 op_add16(m6809 *c, u16 a, u16 b)
{
    u32 r = (u32)a + b;
    c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x10000) c->cc |= CC_C;
    if ((~(a ^ b) & (a ^ r)) & 0x8000) c->cc |= CC_V;
    nz16(c, (u16)r);
    return (u16)r;
}
static u16 op_sub16(m6809 *c, u16 a, u16 b)
{
    u32 r = (u32)a - b;
    c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x10000) c->cc |= CC_C;
    if (((a ^ b) & (a ^ r)) & 0x8000) c->cc |= CC_V;
    nz16(c, (u16)r);
    return (u16)r;
}
static u8 op_logic(m6809 *c, u8 r) { c->cc &= ~CC_V; nz8(c, r); return r; }

/* read-modify-write ops shared by memory/A/B forms; op = low nibble of opcode */
static u8 rmw(m6809 *c, int op, u8 v)
{
    u8 r;
    switch (op) {
    case 0x0: r = op_sub8(c, 0, v, 0); return r;                         /* NEG */
    case 0x3: r = (u8)~v; c->cc &= ~CC_V; c->cc |= CC_C; nz8(c, r); return r; /* COM */
    case 0x4: c->cc = (c->cc & ~CC_C) | (v & 1); r = v >> 1; nz8(c, r); return r; /* LSR */
    case 0x6: { u8 cin = c->cc & CC_C; c->cc = (c->cc & ~CC_C) | (v & 1); r = (u8)((v >> 1) | (cin << 7)); nz8(c, r); return r; } /* ROR */
    case 0x7: c->cc = (c->cc & ~CC_C) | (v & 1); r = (u8)((v >> 1) | (v & 0x80)); nz8(c, r); return r; /* ASR */
    case 0x8: c->cc &= ~(CC_C | CC_V); if (v & 0x80) c->cc |= CC_C; r = (u8)(v << 1);
              if ((v ^ r) & 0x80) c->cc |= CC_V; nz8(c, r); return r;    /* ASL */
    case 0x9: { u8 cin = c->cc & CC_C; c->cc &= ~(CC_C | CC_V); if (v & 0x80) c->cc |= CC_C; r = (u8)((v << 1) | cin);
              if ((v ^ r) & 0x80) c->cc |= CC_V; nz8(c, r); return r; } /* ROL */
    case 0xa: r = v - 1; c->cc &= ~CC_V; if (v == 0x80) c->cc |= CC_V; nz8(c, r); return r; /* DEC */
    case 0xc: r = v + 1; c->cc &= ~CC_V; if (v == 0x7f) c->cc |= CC_V; nz8(c, r); return r; /* INC */
    case 0xd: c->cc &= ~CC_V; nz8(c, v); return v;                      /* TST */
    case 0xf: c->cc &= ~(CC_N | CC_V | CC_C); c->cc |= CC_Z; return 0; /* CLR */
    default: return v;
    }
}

/* ---- addressing ---- */
static u16 *idxreg(m6809 *c, int r)
{
    switch (r & 3) { case 0: return &c->x; case 1: return &c->y; case 2: return &c->u; default: return &c->s; }
}

static u16 ea_indexed(m6809 *c)
{
    u8 pb = fetch(c);
    u16 *r = idxreg(c, pb >> 5);
    u16 ea;
    if (!(pb & 0x80)) {
        int off = pb & 0x1f; if (off & 0x10) off -= 0x20;
        c->icount -= 1;
        return (u16)(*r + off);
    }
    switch (pb & 0x0f) {
    case 0x0: ea = *r; *r += 1; c->icount -= 2; break;
    case 0x1: ea = *r; *r += 2; c->icount -= 3; break;
    case 0x2: *r -= 1; ea = *r; c->icount -= 2; break;
    case 0x3: *r -= 2; ea = *r; c->icount -= 3; break;
    case 0x4: ea = *r; break;
    case 0x5: ea = (u16)(*r + (s8)c->b); c->icount -= 1; break;
    case 0x6: ea = (u16)(*r + (s8)c->a); c->icount -= 1; break;
    case 0x8: { s8 o = (s8)fetch(c); ea = (u16)(*r + o); c->icount -= 1; break; }
    case 0x9: { u16 o = fetch16(c); ea = (u16)(*r + o); c->icount -= 4; break; }
    case 0xb: ea = (u16)(*r + D_REG); c->icount -= 4; break;
    case 0xc: { s8 o = (s8)fetch(c); ea = (u16)(c->pc + o); c->icount -= 1; break; }
    case 0xd: { u16 o = fetch16(c); ea = (u16)(c->pc + o); c->icount -= 5; break; }
    case 0xf: ea = fetch16(c); c->icount -= 2; break;
    default: ea = *r; break;
    }
    if (pb & 0x10) { ea = rd16(c, ea); c->icount -= 3; }
    return ea;
}

static inline u16 ea_direct(m6809 *c) { return (u16)(c->dp << 8 | fetch(c)); }
static inline u16 ea_extended(m6809 *c) { return fetch16(c); }

/* ---- register transfer ---- */
static u16 get_reg(m6809 *c, int r)
{
    switch (r) {
    case 0: return D_REG; case 1: return c->x; case 2: return c->y; case 3: return c->u;
    case 4: return c->s; case 5: return c->pc;
    case 8: return 0xff00 | c->a; case 9: return 0xff00 | c->b;
    case 10: return 0xff00 | c->cc; case 11: return 0xff00 | c->dp;
    default: return 0xffff;
    }
}
static void set_reg(m6809 *c, int r, u16 v)
{
    switch (r) {
    case 0: SET_D(v); break; case 1: c->x = v; break; case 2: c->y = v; break; case 3: c->u = v; break;
    case 4: c->s = v; c->nmi_armed = true; break; case 5: c->pc = v; break;
    case 8: c->a = (u8)v; break; case 9: c->b = (u8)v; break;
    case 10: c->cc = (u8)v; break; case 11: c->dp = (u8)v; break;
    default: break;
    }
}

/* ---- interrupts ---- */
static void push_all(m6809 *c)
{
    push16s(c, c->pc); push16s(c, c->u); push16s(c, c->y); push16s(c, c->x);
    push8s(c, c->dp); push8s(c, c->b); push8s(c, c->a); push8s(c, c->cc);
}

static int check_irq(m6809 *c)
{
    if (c->nmi_pending && c->nmi_armed) {
        c->nmi_pending = false;
        if (!c->cwai) { c->cc |= CC_E; push_all(c); }
        c->cwai = false; c->sync = false;
        c->cc |= CC_I | CC_F;
        c->pc = rd16(c, 0xfffc);
        return 19;
    }
    if (c->firq_line && !(c->cc & CC_F)) {
        c->sync = false;
        if (c->cwai) { c->cwai = false; }
        else {
            c->cc &= ~CC_E;
            push16s(c, c->pc); push8s(c, c->cc);
        }
        c->cc |= CC_I | CC_F;
        c->pc = rd16(c, 0xfff6);
        if (c->firq_ack) c->firq_ack(c->user);
        return 10;
    }
    if (c->irq_line && !(c->cc & CC_I)) {
        c->sync = false;
        if (c->cwai) { c->cwai = false; }
        else { c->cc |= CC_E; push_all(c); }
        c->cc |= CC_I;
        c->pc = rd16(c, 0xfff8);
        if (c->irq_ack) c->irq_ack(c->user);
        return 19;
    }
    if (c->sync && (c->irq_line || c->firq_line)) c->sync = false;  /* masked interrupt releases SYNC */
    return 0;
}

void m6809_reset(m6809 *c)
{
    c->a = c->b = 0; c->x = c->y = c->u = c->s = 0; c->dp = 0;
    c->cc = CC_I | CC_F;
    c->cwai = c->sync = false;
    c->nmi_armed = false; c->nmi_pending = false;
    c->pc = rd16(c, 0xfffe);
}

static void branch(m6809 *c, bool cond)
{
    s8 o = (s8)fetch(c);
    if (cond) c->pc = (u16)(c->pc + o);
}
static void lbranch(m6809 *c, bool cond)
{
    u16 o = fetch16(c);
    if (cond) { c->pc = (u16)(c->pc + o); c->icount -= 1; }
}

static bool cond(m6809 *c, int code)
{
    u8 cc = c->cc;
    bool n = cc & CC_N, z = cc & CC_Z, v = cc & CC_V, cy = cc & CC_C;
    switch (code & 0xf) {
    case 0x0: return true;           case 0x1: return false;
    case 0x2: return !(cy || z);     case 0x3: return cy || z;
    case 0x4: return !cy;            case 0x5: return cy;
    case 0x6: return !z;             case 0x7: return z;
    case 0x8: return !v;             case 0x9: return v;
    case 0xa: return !n;             case 0xb: return n;
    case 0xc: return n == v;         case 0xd: return n != v;
    case 0xe: return !z && (n == v); default: return z || (n != v);
    }
}

/* fetch the 8-bit operand for opcode groups 8x..Fx */
static u16 ea_for(m6809 *c, int mode)
{
    switch (mode) { case 1: return ea_direct(c); case 2: return ea_indexed(c); default: return ea_extended(c); }
}

static void exec_page2(m6809 *c, u8 op)
{
    int mode = (op >> 4) & 3;    /* 0 imm,1 dir,2 idx,3 ext for 8x-Fx */
    if (op >= 0x21 && op <= 0x2f) { lbranch(c, cond(c, op)); c->icount -= 5; return; }
    if (op == 0x3f) { /* SWI2 */
        c->cc |= CC_E; push_all(c); c->pc = rd16(c, 0xfff4); c->icount -= 20; return;
    }
    static const int cyc[4] = { 5, 7, 7, 8 };
    switch (op & 0xcf) {
    case 0x83: { /* CMPD */
        u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode));
        op_sub16(c, D_REG, v); c->icount -= cyc[mode]; return; }
    case 0x8c: { /* CMPY */
        u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode));
        op_sub16(c, c->y, v); c->icount -= cyc[mode]; return; }
    case 0x8e: { /* LDY */
        u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode));
        c->y = v; nz16(c, v); c->cc &= ~CC_V; c->icount -= cyc[mode] - 1; return; }
    case 0x8f: { /* STY */
        if (mode == 0) break;
        u16 ea = ea_for(c, mode); wr16(c, ea, c->y); nz16(c, c->y); c->cc &= ~CC_V; c->icount -= cyc[mode] - 1; return; }
    case 0xce: { /* LDS */
        u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode));
        c->s = v; nz16(c, v); c->cc &= ~CC_V; c->nmi_armed = true; c->icount -= cyc[mode] - 1; return; }
    case 0xcf: { /* STS */
        if (mode == 0) break;
        u16 ea = ea_for(c, mode); wr16(c, ea, c->s); nz16(c, c->s); c->cc &= ~CC_V; c->icount -= cyc[mode] - 1; return; }
    }
    c->icount -= 2; /* illegal */
}

static void exec_page3(m6809 *c, u8 op)
{
    int mode = (op >> 4) & 3;
    if (op == 0x3f) { c->cc |= CC_E; push_all(c); c->pc = rd16(c, 0xfff2); c->icount -= 20; return; }
    static const int cyc[4] = { 5, 7, 7, 8 };
    switch (op & 0xcf) {
    case 0x83: { u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); op_sub16(c, c->u, v); c->icount -= cyc[mode]; return; }
    case 0x8c: { u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); op_sub16(c, c->s, v); c->icount -= cyc[mode]; return; }
    }
    c->icount -= 2;
}

static void exec_one(m6809 *c)
{
    u8 op = fetch(c);
    int hi = op >> 4;

    if (hi == 0x0 || hi == 0x6 || hi == 0x7) {   /* memory RMW / JMP */
        u16 ea = hi == 0x0 ? ea_direct(c) : hi == 0x6 ? ea_indexed(c) : ea_extended(c);
        int lo = op & 0xf;
        c->icount -= hi == 0x0 ? 6 : hi == 0x6 ? 6 : 7;
        if (lo == 0xe) { c->pc = ea; c->icount += 3; return; }  /* JMP */
        if (lo == 0xd) { rmw(c, 0xd, RD(ea)); c->icount += 0; return; }
        if (lo == 0xf) { WR(ea, rmw(c, 0xf, 0)); return; }
        if (lo == 1 || lo == 2 || lo == 5 || lo == 0xb) return;  /* illegal */
        WR(ea, rmw(c, lo, RD(ea)));
        return;
    }
    if (hi == 0x4) { int lo = op & 0xf; if (lo != 1 && lo != 2 && lo != 5 && lo != 0xb && lo != 0xe) c->a = rmw(c, lo, c->a); c->icount -= 2; return; }
    if (hi == 0x5) { int lo = op & 0xf; if (lo != 1 && lo != 2 && lo != 5 && lo != 0xb && lo != 0xe) c->b = rmw(c, lo, c->b); c->icount -= 2; return; }
    if (hi == 0x2) { branch(c, cond(c, op)); c->icount -= 3; return; }

    if (hi >= 0x8) {
        int mode = hi & 3;           /* 0 imm, 1 dir, 2 idx, 3 ext */
        bool isB = hi >= 0xc;
        u8 *acc = isB ? &c->b : &c->a;
        int lo = op & 0xf;
        static const int c8[4] = { 2, 4, 4, 5 };
        static const int c16[4] = { 4, 6, 6, 7 };
        u16 ea = 0;
        /* 16-bit ops and special cases first */
        switch (op) {
        case 0x83: case 0x93: case 0xa3: case 0xb3: { /* SUBD */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); SET_D(op_sub16(c, D_REG, v)); c->icount -= c16[mode]; return; }
        case 0xc3: case 0xd3: case 0xe3: case 0xf3: { /* ADDD */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); SET_D(op_add16(c, D_REG, v)); c->icount -= c16[mode]; return; }
        case 0x8c: case 0x9c: case 0xac: case 0xbc: { /* CMPX */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); op_sub16(c, c->x, v); c->icount -= c16[mode]; return; }
        case 0x8d: { s8 o = (s8)fetch(c); push16s(c, c->pc); c->pc = (u16)(c->pc + o); c->icount -= 7; return; } /* BSR */
        case 0x9d: case 0xad: case 0xbd: { ea = ea_for(c, mode); push16s(c, c->pc); c->pc = ea; c->icount -= mode == 3 ? 8 : 7; return; } /* JSR */
        case 0x8e: case 0x9e: case 0xae: case 0xbe: { /* LDX */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); c->x = v; nz16(c, v); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; }
        case 0x9f: case 0xaf: case 0xbf: { ea = ea_for(c, mode); wr16(c, ea, c->x); nz16(c, c->x); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; } /* STX */
        case 0xcc: case 0xdc: case 0xec: case 0xfc: { /* LDD */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); SET_D(v); nz16(c, v); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; }
        case 0xdd: case 0xed: case 0xfd: { ea = ea_for(c, mode); wr16(c, ea, D_REG); nz16(c, D_REG); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; } /* STD */
        case 0xce: case 0xde: case 0xee: case 0xfe: { /* LDU */
            u16 v = mode == 0 ? fetch16(c) : rd16(c, ea_for(c, mode)); c->u = v; nz16(c, v); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; }
        case 0xdf: case 0xef: case 0xff: { ea = ea_for(c, mode); wr16(c, ea, c->u); nz16(c, c->u); c->cc &= ~CC_V; c->icount -= c16[mode] - 1; return; } /* STU */
        case 0x87: case 0xc7: case 0x8f: case 0xcd: case 0xcf: c->icount -= 2; return; /* illegal imm stores */
        }
        if (lo == 0x7) { /* STA/STB */
            ea = ea_for(c, mode); WR(ea, *acc); nz8(c, *acc); c->cc &= ~CC_V; c->icount -= c8[mode]; return;
        }
        u8 v;
        if (mode == 0) v = fetch(c); else v = RD(ea_for(c, mode));
        c->icount -= c8[mode];
        switch (lo) {
        case 0x0: *acc = op_sub8(c, *acc, v, 0); break;
        case 0x1: op_sub8(c, *acc, v, 0); break;
        case 0x2: *acc = op_sub8(c, *acc, v, c->cc & CC_C); break;
        case 0x4: *acc = op_logic(c, *acc & v); break;
        case 0x5: op_logic(c, *acc & v); break;
        case 0x6: *acc = op_logic(c, v); break;
        case 0x8: *acc = op_logic(c, *acc ^ v); break;
        case 0x9: *acc = op_add8(c, *acc, v, c->cc & CC_C); break;
        case 0xa: *acc = op_logic(c, *acc | v); break;
        case 0xb: *acc = op_add8(c, *acc, v, 0); break;
        default: break;
        }
        return;
    }

    switch (op) {
    case 0x10: exec_page2(c, fetch(c)); return;
    case 0x11: exec_page3(c, fetch(c)); return;
    case 0x12: c->icount -= 2; return;                     /* NOP */
    case 0x13: c->sync = true; c->icount -= 4; return;     /* SYNC */
    case 0x16: { u16 o = fetch16(c); c->pc = (u16)(c->pc + o); c->icount -= 5; return; }
    case 0x17: { u16 o = fetch16(c); push16s(c, c->pc); c->pc = (u16)(c->pc + o); c->icount -= 9; return; }
    case 0x19: { /* DAA */
        u8 a = c->a, cf = 0, lsn = a & 0x0f, msn = a & 0xf0;
        if (lsn > 9 || (c->cc & CC_H)) cf |= 0x06;
        if (msn > 0x80 && lsn > 9) cf |= 0x60;
        if (msn > 0x90 || (c->cc & CC_C)) cf |= 0x60;
        unsigned r = a + cf;
        c->cc &= ~(CC_V | CC_N | CC_Z);
        if (r & 0x100) c->cc |= CC_C;
        c->a = (u8)r; nz8(c, c->a); c->icount -= 2; return; }
    case 0x1a: c->cc |= fetch(c); c->icount -= 3; return;
    case 0x1c: c->cc &= fetch(c); c->icount -= 3; return;
    case 0x1d: c->a = (c->b & 0x80) ? 0xff : 0; nz16(c, D_REG); c->cc &= ~CC_V; c->icount -= 2; return; /* SEX */
    case 0x1e: { u8 pb = fetch(c); int r1 = pb >> 4, r2 = pb & 0xf;
        u16 v1 = get_reg(c, r1), v2 = get_reg(c, r2);
        if ((r1 ^ r2) & 8) { /* mixed sizes: 8-bit side gets low byte, 16-bit gets FF|byte */ }
        set_reg(c, r1, v2); set_reg(c, r2, v1); c->icount -= 8; return; }
    case 0x1f: { u8 pb = fetch(c); set_reg(c, pb & 0xf, get_reg(c, pb >> 4)); c->icount -= 6; return; }
    case 0x30: c->x = ea_indexed(c); c->cc &= ~CC_Z; if (!c->x) c->cc |= CC_Z; c->icount -= 4; return;
    case 0x31: c->y = ea_indexed(c); c->cc &= ~CC_Z; if (!c->y) c->cc |= CC_Z; c->icount -= 4; return;
    case 0x32: c->s = ea_indexed(c); c->nmi_armed = true; c->icount -= 4; return;
    case 0x33: c->u = ea_indexed(c); c->icount -= 4; return;
    case 0x34: { u8 m = fetch(c); c->icount -= 5;
        if (m & 0x80) { push16s(c, c->pc); c->icount -= 2; }
        if (m & 0x40) { push16s(c, c->u); c->icount -= 2; }
        if (m & 0x20) { push16s(c, c->y); c->icount -= 2; }
        if (m & 0x10) { push16s(c, c->x); c->icount -= 2; }
        if (m & 0x08) { push8s(c, c->dp); c->icount -= 1; }
        if (m & 0x04) { push8s(c, c->b); c->icount -= 1; }
        if (m & 0x02) { push8s(c, c->a); c->icount -= 1; }
        if (m & 0x01) { push8s(c, c->cc); c->icount -= 1; }
        return; }
    case 0x35: { u8 m = fetch(c); c->icount -= 5;
        if (m & 0x01) { c->cc = pull8s(c); c->icount -= 1; }
        if (m & 0x02) { c->a = pull8s(c); c->icount -= 1; }
        if (m & 0x04) { c->b = pull8s(c); c->icount -= 1; }
        if (m & 0x08) { c->dp = pull8s(c); c->icount -= 1; }
        if (m & 0x10) { c->x = pull16s(c); c->icount -= 2; }
        if (m & 0x20) { c->y = pull16s(c); c->icount -= 2; }
        if (m & 0x40) { c->u = pull16s(c); c->icount -= 2; }
        if (m & 0x80) { c->pc = pull16s(c); c->icount -= 2; }
        return; }
    case 0x36: { u8 m = fetch(c); c->icount -= 5;
        if (m & 0x80) push16u(c, c->pc);
        if (m & 0x40) push16u(c, c->s);
        if (m & 0x20) push16u(c, c->y);
        if (m & 0x10) push16u(c, c->x);
        if (m & 0x08) push8u(c, c->dp);
        if (m & 0x04) push8u(c, c->b);
        if (m & 0x02) push8u(c, c->a);
        if (m & 0x01) push8u(c, c->cc);
        return; }
    case 0x37: { u8 m = fetch(c); c->icount -= 5;
        if (m & 0x01) c->cc = pull8u(c);
        if (m & 0x02) c->a = pull8u(c);
        if (m & 0x04) c->b = pull8u(c);
        if (m & 0x08) c->dp = pull8u(c);
        if (m & 0x10) c->x = pull16u(c);
        if (m & 0x20) c->y = pull16u(c);
        if (m & 0x40) c->s = pull16u(c);
        if (m & 0x80) c->pc = pull16u(c);
        return; }
    case 0x39: c->pc = pull16s(c); c->icount -= 5; return;
    case 0x3a: c->x = (u16)(c->x + c->b); c->icount -= 3; return;
    case 0x3b: /* RTI */
        c->cc = pull8s(c);
        if (c->cc & CC_E) {
            c->a = pull8s(c); c->b = pull8s(c); c->dp = pull8s(c);
            c->x = pull16s(c); c->y = pull16s(c); c->u = pull16s(c);
            c->icount -= 15;
        } else c->icount -= 6;
        c->pc = pull16s(c);
        return;
    case 0x3c: /* CWAI */
        c->cc &= fetch(c); c->cc |= CC_E; push_all(c); c->cwai = true; c->icount -= 20; return;
    case 0x3d: { u16 r = (u16)(c->a * c->b); SET_D(r); c->cc &= ~(CC_Z | CC_C);
        if (!r) c->cc |= CC_Z; if (r & 0x80) c->cc |= CC_C; c->icount -= 11; return; }
    case 0x3f: c->cc |= CC_E; push_all(c); c->cc |= CC_I | CC_F; c->pc = rd16(c, 0xfffa); c->icount -= 19; return;
    default: c->icount -= 2; return;   /* illegal */
    }
}

int m6809_run(m6809 *c, int cycles)
{
    c->icount = cycles;
    while (c->icount > 0) {
        int t = check_irq(c);
        if (t) { c->icount -= t; continue; }
        if (c->cwai || c->sync) { c->icount = 0; break; }
#ifdef LW_IDLE_SKIP
        if ((c->pc >= 0xc000 || c->pc < 0x4000) && RD(c->pc) == 0x20 && RD((u16)(c->pc + 1)) == 0xfe) c->icount = (c->icount - 1) % 3 + 1;   /* a wait: BRA to itself, 3 cycles */
#endif
#ifdef SNDHIST
        { extern u32 lw_snd_hist[65536]; lw_snd_hist[c->pc]++; }
#endif
        exec_one(c);
    }
    return cycles - c->icount;
}
