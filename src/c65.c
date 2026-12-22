/* Namco C65 I/O MCU: Hitachi HD63705Z0 (6805 family) with the Namco internal ROM and the game's external ROM.
 * CPU core written for this project; behaviour, memory map and timing follow MAME m6805.cpp, 6805ops.hxx,
 * hd6305.cpp and namco65.cpp (BSD-3-Clause, K.Wilkins, David Haywood and others). */
#include "lw.h"
#include <string.h>

enum { CF = 1, ZF = 2, NF = 4, IF = 8, HF = 16 };
enum { I_IRQ1 = 1, I_ADC = 0x80 };

typedef struct {
    u8 a, x, cc; u16 s, pc;
    int icount;
    u16 pending;
    u8 an_ctrl, an_data, an_done;
} c65_t;
static c65_t c;

static const u8 cyc[256] = {
5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,
5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,
3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,
5,0,0,5,5,0,5,5,5,5,5,0,5,4,0,5,
2,0,11,2,2,0,2,2,2,2,2,0,2,2,0,2,
2,0,0,2,2,0,2,2,2,2,2,0,2,2,0,2,
6,0,0,6,6,0,6,6,6,6,6,0,6,5,0,6,
5,0,0,5,5,0,5,5,5,5,5,0,5,4,0,5,
9,6,0,11,0,0,0,0,0,0,0,0,0,2,4,4,
0,0,0,0,0,0,0,2,1,1,2,2,2,1,0,2,
2,2,2,2,2,2,2,0,2,2,2,2,0,6,2,0,
3,3,3,3,3,3,3,3,3,3,3,3,2,6,3,3,
4,4,4,4,4,4,4,4,4,4,4,4,3,7,4,4,
5,5,5,5,5,5,5,5,5,5,5,5,4,7,5,5,
4,4,4,4,4,4,4,4,4,4,4,4,3,6,4,4,
3,3,3,3,3,3,3,4,3,3,3,3,2,6,3,4
};

static u8 rd(u16 a)
{
    lw_machine *m = g_lw;
    if (a >= 0x8000) return m->rom->mcu[a - 0x8000];
    if (a < 0x40) {
        switch (a) {
        case 0x01: return m->in.mcub;
        case 0x02: return m->in.mcuc;
        case 0x03: { u8 d = 0; for (int i = 0; i < 8; i++) if (m->in.an[i] > 0x7f) d |= 1 << i; return d; }
        case 0x07: return m->in.mcuh;
        case 0x10: { if (c.an_done == 2) c.an_done = 1; return (c.an_done ? 0x80 : 0) | (c.an_ctrl & 0x3f); }
        case 0x11: if (c.an_done == 1) c.an_done = 0; return c.an_data;
        case 0x00: return 0;
        }
        return m->mcu_ram[a];
    }
    if (a < 0x1c0) return m->mcu_ram[a];
    if (a < 0x2000) return m->rom->mcu_int[a];
    if (a == 0x2000) return m->in.dsw;
    if (a >= 0x3000 && a <= 0x3003) return 0xff;
    if (a >= 0x5000 && a < 0x5800) return m->dpram[a & 0x7ff];
    return 0;
}
static void wr(u16 a, u8 v)
{
    lw_machine *m = g_lw;
    if (a < 0x1c0) {
        if (a == 0x10) {
            c.an_ctrl = v;
            if (v & 0x40) { c.an_done = 2; c.an_data = m->in.an[(v >> 2) & 7]; if (v & 0x20) c.pending |= I_ADC; }
            return;
        }
        if (a == 0x03 || a == 0x11) return;
        m->mcu_ram[a] = v; return;
    }
    if (a >= 0x5000 && a < 0x5800) m->dpram[a & 0x7ff] = v;
}

static inline u8 imm(void) { return rd(c.pc++); }
static inline u16 imm16(void) { u16 h = imm(); return (u16)(h << 8 | imm()); }
static inline u16 rd16(u16 a) { return (u16)(rd(a) << 8 | rd(a + 1)); }
static inline void push(u8 v) { wr(c.s, v); if (--c.s < 0x100) c.s = 0x17f; }
static inline u8 pull(void) { if (++c.s > 0x17f) c.s = 0x100; return rd(c.s); }
static inline void pushw(u16 v) { push(v & 0xff); push(v >> 8); }
static inline u16 pullw(void) { u16 h = pull(); return (u16)(h << 8 | pull()); }
static inline void nz(u8 v) { c.cc &= ~(NF | ZF); if (!v) c.cc |= ZF; if (v & 0x80) c.cc |= NF; }
static inline void nzc(u16 r) { c.cc &= ~(NF | ZF | CF); if (!(r & 0xff)) c.cc |= ZF; if (r & 0x80) c.cc |= NF; if (r & 0x100) c.cc |= CF; }

static void irq(void)
{
    pushw(c.pc); push(c.x); push(c.a); push(c.cc); c.cc |= IF;
    if (c.pending & I_IRQ1) { c.pending &= ~I_IRQ1; c.pc = rd16(0x1ff8); }
    else { c.pending &= ~I_ADC; c.pc = rd16(0x1fea); }
    c.icount -= 11;
}

/* read-modify-write group: 0x30 direct, 0x40 A, 0x50 X, 0x60 ix1, 0x70 ix */
static u8 rmw(int op, u8 t)
{
    u16 r;
    switch (op) {
    case 0x0: r = (u16)-t; nzc(r); return (u8)r;                         /* neg */
    case 0x3: t = ~t; nz(t); c.cc |= CF; return t;                         /* com */
    case 0x4: c.cc &= ~(NF | ZF | CF); c.cc |= t & 1; t >>= 1; if (!t) c.cc |= ZF; return t;   /* lsr */
    case 0x6: { u8 r8 = (u8)((c.cc & CF) << 7 | t >> 1); c.cc &= ~(NF | ZF | CF); c.cc |= t & 1; nz(r8); return r8; }   /* ror */
    case 0x7: { u8 r8 = (u8)((t >> 1) | (t & 0x80)); c.cc &= ~(NF | ZF | CF); c.cc |= t & 1; nz(r8); return r8; }    /* asr */
    case 0x8: r = (u16)(t << 1); nzc(r); return (u8)r;                    /* lsl */
    case 0x9: r = (u16)(t << 1 | (c.cc & CF)); nzc(r); return (u8)r;      /* rol */
    case 0xa: t--; nz(t); return t;                                        /* dec */
    case 0xc: t++; nz(t); return t;                                        /* inc */
    case 0xd: nz(t); return t;                                             /* tst */
    case 0xf: c.cc &= ~(NF | ZF); c.cc |= ZF; return 0;                    /* clr */
    }
    return t;
}

static void step(void)
{
    u8 op = imm(); c.icount -= cyc[op] ? cyc[op] : 2;
    int hi = op >> 4, lo = op & 15;
    switch (hi) {
    case 0x0: { u8 r = rd(imm()); s8 d = (s8)imm(); bool set = (r >> (lo >> 1)) & 1; bool want = !(lo & 1);
                if (set) c.cc |= CF; else c.cc &= ~CF; if (set == want) c.pc += d; return; }
    case 0x1: { u8 a = imm(); u8 t = rd(a); u8 b = 1 << (lo >> 1); wr(a, lo & 1 ? t & ~b : t | b); return; }
    case 0x2: { s8 d = (s8)imm(); bool t;
        switch (lo >> 1) {
        case 0: t = true; break; case 1: t = !(c.cc & (CF | ZF)); break; case 2: t = !(c.cc & CF); break; case 3: t = !(c.cc & ZF); break;
        case 4: t = !(c.cc & HF); break; case 5: t = !(c.cc & NF); break; case 6: t = !(c.cc & IF); break; default: t = false; break;   /* BIL: the IRQ pin is never low */
        }
        if (t == !(lo & 1)) c.pc += d; return; }
    case 0x3: case 0x6: case 0x7: {
        u16 a = hi == 3 ? imm() : hi == 6 ? (u16)(imm() + c.x) : c.x;
        if (lo == 1 || lo == 2 || lo == 5 || lo == 0xb || lo == 0xe) return;
        u8 r = rmw(lo, rd(a)); if (lo != 0xd) wr(a, r); return; }
    case 0x4: if (lo == 2) { u16 r = (u16)c.a * c.x; c.cc &= ~(HF | CF); c.x = r >> 8; c.a = (u8)r; return; }
              c.a = rmw(lo, c.a); return;
    case 0x5: c.x = rmw(lo, c.x); return;
    case 0x8: switch (lo) {
        case 0: c.cc = pull(); c.a = pull(); c.x = pull(); c.pc = pullw(); return;
        case 1: c.pc = pullw(); return;
        case 3: pushw(c.pc); push(c.x); push(c.a); push(c.cc); c.cc |= IF; c.pc = rd16(0x1ffa); return;
        } return;
    case 0x9: switch (lo) {
        case 7: c.x = c.a; return; case 8: c.cc &= ~CF; return; case 9: c.cc |= CF; return;
        case 0xa: c.cc &= ~IF; return; case 0xb: c.cc |= IF; return; case 0xc: c.s = 0x17f; return;
        case 0xf: c.a = c.x; return;
        } return;
    }
    /* 0xa-0xf: register/memory group */
    u16 ea = 0;
    switch (hi) {
    case 0xa: if (lo == 0xd) { s8 d = (s8)imm(); pushw(c.pc); c.pc += d; return; } ea = c.pc++; break;
    case 0xb: ea = imm(); break;
    case 0xc: ea = imm16(); break;
    case 0xd: ea = (u16)(imm16() + c.x); break;
    case 0xe: ea = (u16)(imm() + c.x); break;
    case 0xf: ea = c.x; break;
    }
    u16 t, r;
    switch (lo) {
    case 0x0: t = rd(ea); r = c.a - t; nzc(r); c.a = (u8)r; return;
    case 0x1: t = rd(ea); r = c.a - t; nzc(r); return;
    case 0x2: t = rd(ea); r = c.a - t - (c.cc & CF); nzc(r); c.a = (u8)r; return;
    case 0x3: t = rd(ea); r = c.x - t; nzc(r); return;
    case 0x4: c.a &= rd(ea); nz(c.a); return;
    case 0x5: nz(c.a & rd(ea)); return;
    case 0x6: c.a = rd(ea); nz(c.a); return;
    case 0x7: nz(c.a); wr(ea, c.a); return;
    case 0x8: c.a ^= rd(ea); nz(c.a); return;
    case 0x9: t = rd(ea); r = c.a + t + (c.cc & CF); c.cc &= ~HF; c.cc |= (c.a ^ t ^ r) & HF; nzc(r); c.a = (u8)r; return;
    case 0xa: c.a |= rd(ea); nz(c.a); return;
    case 0xb: t = rd(ea); r = c.a + t; c.cc &= ~HF; c.cc |= (c.a ^ t ^ r) & HF; nzc(r); c.a = (u8)r; return;
    case 0xc: c.pc = ea; return;
    case 0xd: pushw(c.pc); c.pc = ea; return;
    case 0xe: c.x = rd(ea); nz(c.x); return;
    case 0xf: nz(c.x); wr(ea, c.x); return;
    }
}

void lw_c65_reset(lw_machine *m)
{
    (void)m; memset(&c, 0, sizeof c);
    c.s = 0x17f; c.cc = IF; c.an_data = 0xaa;
    c.pc = rd16(0x1ffe);
}
void lw_c65_irq(void) { c.pending |= I_IRQ1; }
void lw_c65_run_line(lw_machine *m)
{
    (void)m;
    c.icount += LW_C65_CYCLES_PER_LINE;
    while (c.icount > 0) {
        if (c.pending && !(c.cc & IF)) { irq(); continue; }
        step();
    }
}
void lw_c65_state(lw_ser *s) { LW_SER(s, c); }
