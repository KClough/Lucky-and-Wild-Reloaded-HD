/* Namco C68 I/O MCU: Mitsubishi M37450 (M740 family, 6502 superset).
 * CPU core written for this project; port wiring follows MAME namco68.cpp and
 * m3745x.cpp (BSD-3-Clause, R. Belmont, David Haywood, K.Wilkins, Olivier Galibert).
 */
#include "lw.h"
#include <string.h>

#define F_C 0x01
#define F_Z 0x02
#define F_I 0x04
#define F_D 0x08
#define F_B 0x10
#define F_T 0x20
#define F_V 0x40
#define F_N 0x80

typedef struct {
    u8 a, x, y, p, sp_lo;
    u16 pc;
    int icount;
    bool wait;
    /* M37450 peripherals */
    u8 ports[4], ddrs[4];
    u8 intreq1, intreq2, intctrl1, intctrl2;
    u8 adctrl;
    int adc_timer;    /* cycles until ADC completes, <0 idle */
} m740_t;

static m740_t mc;
static bool mcu_present;
static int fake_countdown = -1;   /* debug only: LW_FAKEMCU */
#include <stdlib.h>

/* ------------------------------------------------------------------ */
/* bus                                                                 */
/* ------------------------------------------------------------------ */
static u8 port_in(int idx)
{
    lw_machine *m = g_lw;
    switch (idx) {
    case 0: { /* P3: coins/test/service, nibble-swapped */
        u8 v = m->in.mcuc;
        return (u8)((v >> 4) | (v << 4));
    }
    case 2: { /* P5: muxed player inputs */
        u16 ret = (u16)(m->in.mcuh << 8 | m->in.mcub);
        static const int mux1[8] = { 6, 8, 10, 12, 4, 2, 0, 14 };
        static const int mux0[8] = { 7, 9, 11, 13, 5, 3, 1, 15 };
        const int *t = m->player_mux ? mux1 : mux0;
        u8 r = 0;
        for (int i = 0; i < 8; i++) if (ret & (1 << t[i])) r |= 0x80 >> i;
        return r;
    }
    default: return 0;
    }
}
static u8 read_port(int idx)
{
    u8 in = port_in(idx);
    in &= (u8)~mc.ddrs[idx];
    in |= mc.ports[idx] & mc.ddrs[idx];
    return in;
}
static void send_port(int idx, u8 data)
{
    if (idx == 0) g_lw->player_mux = (data & 0x80) != 0;
}

static u8 rd(u16 a)
{
    lw_machine *m = g_lw;
    if (a >= 0x8000) return m->rom->mcu[a - 0x8000];
    if (a < 0xc0) return m->mcu_ram[a];
    if (a >= 0x100 && a < 0x200) return m->mcu_ram[a];
    if (a >= 0xd6 && a <= 0xdd) {
        switch (a - 0xd6) {
        case 0: return read_port(0); case 1: return mc.ddrs[0];
        case 2: return read_port(1);
        case 4: return read_port(2); case 5: return mc.ddrs[2];
        case 6: return read_port(3); case 7: return mc.ddrs[3];
        }
        return 0xff;
    }
    if (a == 0xe2) { mc.intreq2 &= ~0x20; return m->in.an[mc.adctrl & 7]; }
    if (a == 0xe3) return mc.adctrl;
    if (a >= 0xfc && a <= 0xff) {
        switch (a & 3) { case 0: return mc.intreq1; case 1: return mc.intreq2; case 2: return mc.intctrl1; default: return mc.intctrl2; }
    }
    if (a == 0x2000) return m->in.dsw;
    if (a >= 0x3000 && a <= 0x3003) return 0xff;
    if (a >= 0x5000 && a < 0x5800) return m->dpram[a & 0x7ff];
    if (a >= 0x6000 && a < 0x7000) { mc.intreq1 &= ~0x04; return 0; }  /* VBL ack */
    return 0;
}

static void wr(u16 a, u8 v)
{
    lw_machine *m = g_lw;
    if (a < 0xc0) { m->mcu_ram[a] = v; return; }
    if (a >= 0x100 && a < 0x200) { m->mcu_ram[a] = v; return; }
    if (a >= 0xd6 && a <= 0xdd) {
        switch (a - 0xd6) {
        case 0: send_port(0, v & mc.ddrs[0]); mc.ports[0] = v; break;
        case 1: send_port(0, mc.ports[0] & v); mc.ddrs[0] = v; break;
        case 2: mc.ports[1] = v; break;
        case 4: mc.ports[2] = v; break;
        case 5: mc.ddrs[2] = v; break;
        case 6: mc.ports[3] = v; break;
        case 7: mc.ddrs[3] = v; break;
        }
        return;
    }
    if (a == 0xe3) { mc.adctrl = v; if (!(v & 0x08)) mc.adc_timer = 50; return; }
    if (a >= 0xfc && a <= 0xff) {
        switch (a & 3) { case 0: mc.intreq1 = v; break; case 1: mc.intreq2 = v; break; case 2: mc.intctrl1 = v; break; default: mc.intctrl2 = v; break; }
        return;
    }
    if (a >= 0x5000 && a < 0x5800) { m->dpram[a & 0x7ff] = v; return; }
}

/* ------------------------------------------------------------------ */
/* CPU core                                                            */
/* ------------------------------------------------------------------ */
#define SP (0x100 | mc.sp_lo)
static inline void push(u8 v) { wr(SP, v); mc.sp_lo--; }
static inline u8 pull(void) { mc.sp_lo++; return rd(SP); }
static inline u8 fetch(void) { return rd(mc.pc++); }
static inline u16 fetch16(void) { u8 l = fetch(); return (u16)(l | fetch() << 8); }
static inline void nz(u8 v) { mc.p &= ~(F_N | F_Z); if (!v) mc.p |= F_Z; if (v & 0x80) mc.p |= F_N; }

/* pending interrupt vector, 0 if none */
static u16 irq_vector(void)
{
    u16 all = (u16)(((mc.intreq1 & mc.intctrl1) << 8) | (mc.intreq2 & mc.intctrl2));
    static const int lines[16] = { -1,-1,-1,11,12,13,-1,-1, -1,-1,2,3,4,-1,-1,-1 };
    int best = 99;
    for (int i = 0; i < 16; i++) if ((all & (1 << i)) && lines[i] >= 0 && lines[i] < best) best = lines[i];
    if (best == 99) return 0;
    return (u16)(0xfffc - 2 * best);
}

static u8 adc_nd(u8 a, u8 v)
{
    u16 sum = a + v + (mc.p & F_C ? 1 : 0);
    mc.p &= ~(F_N | F_V | F_Z | F_C);
    if (!(u8)sum) mc.p |= F_Z; else if (sum & 0x80) mc.p |= F_N;
    if (~(a ^ v) & (a ^ sum) & 0x80) mc.p |= F_V;
    if (sum & 0xff00) mc.p |= F_C;
    return (u8)sum;
}
static u8 adc_d(u8 a, u8 v)
{
    u8 c = mc.p & F_C ? 1 : 0;
    mc.p &= ~(F_N | F_V | F_Z | F_C);
    u8 al = (a & 15) + (v & 15) + c;
    if (al > 9) al += 6;
    u8 ah = (a >> 4) + (v >> 4) + (al > 15);
    if (!(u8)(a + v + c)) mc.p |= F_Z; else if (ah & 8) mc.p |= F_N;
    if (~(a ^ v) & (a ^ (ah << 4)) & 0x80) mc.p |= F_V;
    if (ah > 9) ah += 6;
    if (ah > 15) mc.p |= F_C;
    return (u8)((ah << 4) | (al & 15));
}
static u8 sbc_nd(u8 a, u8 v)
{
    u16 diff = a - v - (mc.p & F_C ? 0 : 1);
    mc.p &= ~(F_N | F_V | F_Z | F_C);
    if (!(u8)diff) mc.p |= F_Z; else if (diff & 0x80) mc.p |= F_N;
    if ((a ^ v) & (a ^ diff) & 0x80) mc.p |= F_V;
    if (!(diff & 0xff00)) mc.p |= F_C;
    return (u8)diff;
}
static u8 sbc_d(u8 a, u8 v)
{
    u8 c = mc.p & F_C ? 0 : 1;
    mc.p &= ~(F_N | F_V | F_Z | F_C);
    u16 diff = a - v - c;
    u8 al = (a & 15) - (v & 15) - c;
    if ((s8)al < 0) al -= 6;
    u8 ah = (a >> 4) - (v >> 4) - ((s8)al < 0);
    if (!(u8)diff) mc.p |= F_Z; else if (diff & 0x80) mc.p |= F_N;
    if ((a ^ v) & (a ^ diff) & 0x80) mc.p |= F_V;
    if (!(diff & 0xff00)) mc.p |= F_C;
    if ((s8)ah < 0) ah -= 6;
    return (u8)((ah << 4) | (al & 15));
}
static void cmp(u8 r, u8 v)
{
    u16 d = r - v;
    mc.p &= ~(F_N | F_Z | F_C);
    if (!(u8)d) mc.p |= F_Z;
    if (d & 0x80) mc.p |= F_N;
    if (!(d & 0xff00)) mc.p |= F_C;
}

/* effective addresses */
static u16 ea_zpg(void) { return fetch(); }
static u16 ea_zpx(void) { return (u8)(fetch() + mc.x); }
static u16 ea_zpy(void) { return (u8)(fetch() + mc.y); }
static u16 ea_abs(void) { return fetch16(); }
static u16 ea_abx(void) { return (u16)(fetch16() + mc.x); }
static u16 ea_aby(void) { return (u16)(fetch16() + mc.y); }
static u16 ea_idx(void) { u8 z = (u8)(fetch() + mc.x); return (u16)(rd(z) | rd((u8)(z + 1)) << 8); }
static u16 ea_idy(void) { u8 z = fetch(); return (u16)((rd(z) | rd((u8)(z + 1)) << 8) + mc.y); }

static void branch(bool c)
{
    s8 o = (s8)fetch();
    if (c) { mc.pc = (u16)(mc.pc + o); mc.icount -= 2; }
}

/* ALU group (ORA/AND/EOR/ADC/LDA/CMP/SBC) with T-mode: when T set, operate on (X) in zero page */
static void alu(int op, u8 v)
{
    bool t = mc.p & F_T;
    u8 dst = t ? rd(mc.x) : mc.a;
    u8 r = dst;
    switch (op) {
    case 0: r = dst | v; nz(r); break;
    case 1: r = dst & v; nz(r); break;
    case 2: r = dst ^ v; nz(r); break;
    case 3: r = (mc.p & F_D) ? adc_d(dst, v) : adc_nd(dst, v); break;
    case 5: r = v; nz(r); break;
    case 6: cmp(dst, v); return;
    case 7: r = (mc.p & F_D) ? sbc_d(dst, v) : sbc_nd(dst, v); break;
    }
    if (t) wr(mc.x, r); else mc.a = r;
}

static u8 shift(int kind, u8 v)
{
    u8 r;
    switch (kind) {
    case 0: mc.p = (mc.p & ~F_C) | (v >> 7); r = (u8)(v << 1); break;                 /* ASL */
    case 1: { u8 c = mc.p & F_C; mc.p = (mc.p & ~F_C) | (v >> 7); r = (u8)((v << 1) | c); break; } /* ROL */
    case 2: mc.p = (mc.p & ~F_C) | (v & 1); r = v >> 1; break;                          /* LSR */
    default: { u8 c = mc.p & F_C; mc.p = (mc.p & ~F_C) | (v & 1); r = (u8)((v >> 1) | (c << 7)); break; } /* ROR */
    }
    nz(r);
    return r;
}

static void take_irq(u16 vec)
{
    push(mc.pc >> 8); push((u8)mc.pc); push(mc.p & ~F_B);
    mc.p |= F_I;
    mc.pc = (u16)(rd(vec) | rd(vec + 1) << 8);
    mc.wait = false;
    mc.icount -= 7;
}

static void step(void)
{
    u8 op = fetch();
    int lo = op & 0x1f, hi = op >> 5;   /* hi selects the row pair */

    /* 740 bit ops: column 3 (bbs/bbc A), 7 (bbs/bbc zp), b (seb/clb A), f (seb/clb zp) */
    switch (op & 0x0f) {
    case 0x3: { int bit = op >> 5; bool set = !(op & 0x10);
        bool b = (mc.a >> bit) & 1; branch(set ? b : !b); mc.icount -= 4; return; }
    case 0x7: { int bit = op >> 5; bool set = !(op & 0x10);
        u8 v = rd(fetch()); bool b = (v >> bit) & 1; branch(set ? b : !b); mc.icount -= 5; return; }
    case 0xb: { int bit = op >> 5;
        if (op & 0x10) mc.a &= (u8)~(1 << bit); else mc.a |= (u8)(1 << bit); mc.icount -= 2; return; }
    case 0xf: { int bit = op >> 5; u16 z = fetch(); u8 v = rd(z);
        if (op & 0x10) v &= (u8)~(1 << bit); else v |= (u8)(1 << bit); wr(z, v); mc.icount -= 5; return; }
    }
    (void)lo; (void)hi;

    switch (op) {
    /* ---- ALU group, column 1/5/9/d ---- */
    case 0x01: case 0x21: case 0x41: case 0x61: case 0xa1: case 0xc1: case 0xe1: alu(op >> 5, rd(ea_idx())); mc.icount -= 6; return;
    case 0x11: case 0x31: case 0x51: case 0x71: case 0xb1: case 0xd1: case 0xf1: alu(op >> 5, rd(ea_idy())); mc.icount -= 5; return;
    case 0x05: case 0x25: case 0x45: case 0x65: case 0xa5: case 0xc5: case 0xe5: alu(op >> 5, rd(ea_zpg())); mc.icount -= 3; return;
    case 0x15: case 0x35: case 0x55: case 0x75: case 0xb5: case 0xd5: case 0xf5: alu(op >> 5, rd(ea_zpx())); mc.icount -= 4; return;
    case 0x09: case 0x29: case 0x49: case 0x69: case 0xa9: case 0xc9: case 0xe9: alu(op >> 5, fetch()); mc.icount -= 2; return;
    case 0x19: case 0x39: case 0x59: case 0x79: case 0xb9: case 0xd9: case 0xf9: alu(op >> 5, rd(ea_aby())); mc.icount -= 4; return;
    case 0x0d: case 0x2d: case 0x4d: case 0x6d: case 0xad: case 0xcd: case 0xed: alu(op >> 5, rd(ea_abs())); mc.icount -= 4; return;
    case 0x1d: case 0x3d: case 0x5d: case 0x7d: case 0xbd: case 0xdd: case 0xfd: alu(op >> 5, rd(ea_abx())); mc.icount -= 4; return;
    /* STA */
    case 0x81: wr(ea_idx(), mc.a); mc.icount -= 6; return;
    case 0x91: wr(ea_idy(), mc.a); mc.icount -= 6; return;
    case 0x85: wr(ea_zpg(), mc.a); mc.icount -= 3; return;
    case 0x95: wr(ea_zpx(), mc.a); mc.icount -= 4; return;
    case 0x99: wr(ea_aby(), mc.a); mc.icount -= 5; return;
    case 0x8d: wr(ea_abs(), mc.a); mc.icount -= 4; return;
    case 0x9d: wr(ea_abx(), mc.a); mc.icount -= 5; return;
    /* STX/STY */
    case 0x86: wr(ea_zpg(), mc.x); mc.icount -= 3; return;
    case 0x96: wr(ea_zpy(), mc.x); mc.icount -= 4; return;
    case 0x8e: wr(ea_abs(), mc.x); mc.icount -= 4; return;
    case 0x84: wr(ea_zpg(), mc.y); mc.icount -= 3; return;
    case 0x94: wr(ea_zpx(), mc.y); mc.icount -= 4; return;
    case 0x8c: wr(ea_abs(), mc.y); mc.icount -= 4; return;
    /* LDX/LDY */
    case 0xa2: mc.x = fetch(); nz(mc.x); mc.icount -= 2; return;
    case 0xa6: mc.x = rd(ea_zpg()); nz(mc.x); mc.icount -= 3; return;
    case 0xb6: mc.x = rd(ea_zpy()); nz(mc.x); mc.icount -= 4; return;
    case 0xae: mc.x = rd(ea_abs()); nz(mc.x); mc.icount -= 4; return;
    case 0xbe: mc.x = rd(ea_aby()); nz(mc.x); mc.icount -= 4; return;
    case 0xa0: mc.y = fetch(); nz(mc.y); mc.icount -= 2; return;
    case 0xa4: mc.y = rd(ea_zpg()); nz(mc.y); mc.icount -= 3; return;
    case 0xb4: mc.y = rd(ea_zpx()); nz(mc.y); mc.icount -= 4; return;
    case 0xac: mc.y = rd(ea_abs()); nz(mc.y); mc.icount -= 4; return;
    case 0xbc: mc.y = rd(ea_abx()); nz(mc.y); mc.icount -= 4; return;
    /* compares */
    case 0xe0: cmp(mc.x, fetch()); mc.icount -= 2; return;
    case 0xe4: cmp(mc.x, rd(ea_zpg())); mc.icount -= 3; return;
    case 0xec: cmp(mc.x, rd(ea_abs())); mc.icount -= 4; return;
    case 0xc0: cmp(mc.y, fetch()); mc.icount -= 2; return;
    case 0xc4: cmp(mc.y, rd(ea_zpg())); mc.icount -= 3; return;
    case 0xcc: cmp(mc.y, rd(ea_abs())); mc.icount -= 4; return;
    /* BIT */
    case 0x24: case 0x2c: { u8 v = rd(op == 0x24 ? ea_zpg() : ea_abs());
        mc.p &= ~(F_N | F_V | F_Z); mc.p |= v & (F_N | F_V); if (!(mc.a & v)) mc.p |= F_Z; mc.icount -= 3; return; }
    /* shifts on memory / acc: ASL 06/0e/16/1e/0a, ROL 26.., LSR 46.., ROR 66.. */
    case 0x0a: case 0x2a: case 0x4a: case 0x6a: mc.a = shift(op >> 5, mc.a); mc.icount -= 2; return;
    case 0x06: case 0x26: case 0x46: case 0x66: { u16 e = ea_zpg(); wr(e, shift(op >> 5, rd(e))); mc.icount -= 5; return; }
    case 0x16: case 0x36: case 0x56: case 0x76: { u16 e = ea_zpx(); wr(e, shift(op >> 5, rd(e))); mc.icount -= 6; return; }
    case 0x0e: case 0x2e: case 0x4e: case 0x6e: { u16 e = ea_abs(); wr(e, shift(op >> 5, rd(e))); mc.icount -= 6; return; }
    case 0x1e: case 0x3e: case 0x5e: case 0x7e: { u16 e = ea_abx(); wr(e, shift(op >> 5, rd(e))); mc.icount -= 7; return; }
    /* INC/DEC memory */
    case 0xc6: case 0xd6: case 0xce: case 0xde: case 0xe6: case 0xf6: case 0xee: case 0xfe: {
        u16 e = (op & 0x18) == 0x00 ? ea_zpg() : (op & 0x18) == 0x10 ? ea_zpx() : (op & 0x18) == 0x08 ? ea_abs() : ea_abx();
        u8 v = rd(e); v = (op >= 0xe0) ? v + 1 : v - 1; nz(v); wr(e, v); mc.icount -= 5; return; }
    /* register ops */
    case 0xe8: mc.x++; nz(mc.x); mc.icount -= 2; return;
    case 0xca: mc.x--; nz(mc.x); mc.icount -= 2; return;
    case 0xc8: mc.y++; nz(mc.y); mc.icount -= 2; return;
    case 0x88: mc.y--; nz(mc.y); mc.icount -= 2; return;
    case 0x1a: mc.a--; nz(mc.a); mc.icount -= 2; return;   /* DEC A */
    case 0x3a: mc.a++; nz(mc.a); mc.icount -= 2; return;   /* INC A */
    case 0xaa: mc.x = mc.a; nz(mc.x); mc.icount -= 2; return;
    case 0x8a: mc.a = mc.x; nz(mc.a); mc.icount -= 2; return;
    case 0xa8: mc.y = mc.a; nz(mc.y); mc.icount -= 2; return;
    case 0x98: mc.a = mc.y; nz(mc.a); mc.icount -= 2; return;
    case 0xba: mc.x = mc.sp_lo; nz(mc.x); mc.icount -= 2; return;
    case 0x9a: mc.sp_lo = mc.x; mc.icount -= 2; return;
    /* flags */
    case 0x18: mc.p &= ~F_C; mc.icount -= 2; return;
    case 0x38: mc.p |= F_C; mc.icount -= 2; return;
    case 0x58: mc.p &= ~F_I; mc.icount -= 2; return;
    case 0x78: mc.p |= F_I; mc.icount -= 2; return;
    case 0xb8: mc.p &= ~F_V; mc.icount -= 2; return;
    case 0xd8: mc.p &= ~F_D; mc.icount -= 2; return;
    case 0xf8: mc.p |= F_D; mc.icount -= 2; return;
    case 0x32: mc.p |= F_T; mc.icount -= 2; return;   /* SET */
    case 0x12: mc.p &= ~F_T; mc.icount -= 2; return;  /* CLT */
    /* stack */
    case 0x48: push(mc.a); mc.icount -= 3; return;
    case 0x68: mc.a = pull(); nz(mc.a); mc.icount -= 4; return;
    case 0x08: push(mc.p | F_B); mc.icount -= 3; return;
    case 0x28: mc.p = pull() & ~F_B; mc.icount -= 4; return;
    /* branches */
    case 0x10: branch(!(mc.p & F_N)); mc.icount -= 2; return;
    case 0x30: branch(mc.p & F_N); mc.icount -= 2; return;
    case 0x50: branch(!(mc.p & F_V)); mc.icount -= 2; return;
    case 0x70: branch(mc.p & F_V); mc.icount -= 2; return;
    case 0x90: branch(!(mc.p & F_C)); mc.icount -= 2; return;
    case 0xb0: branch(mc.p & F_C); mc.icount -= 2; return;
    case 0xd0: branch(!(mc.p & F_Z)); mc.icount -= 2; return;
    case 0xf0: branch(mc.p & F_Z); mc.icount -= 2; return;
    case 0x80: branch(true); mc.icount -= 2; return;   /* BRA */
    /* jumps */
    case 0x4c: mc.pc = fetch16(); mc.icount -= 3; return;
    case 0x6c: { u16 a = fetch16(); mc.pc = (u16)(rd(a) | rd((u16)((a & 0xff00) | ((a + 1) & 0xff))) << 8); mc.icount -= 5; return; }
    case 0xb2: { u8 z = fetch(); mc.pc = (u16)(rd(z) | rd((u8)(z + 1)) << 8); mc.icount -= 4; return; } /* JMP (zp) */
    case 0x20: { u16 t = fetch16(); u16 r = (u16)(mc.pc - 1); push(r >> 8); push((u8)r); mc.pc = t; mc.icount -= 6; return; }
    case 0x02: { u8 z = fetch(); u16 r = (u16)(mc.pc - 1); push(r >> 8); push((u8)r);
        mc.pc = (u16)(rd(z) | rd((u8)(z + 1)) << 8); mc.icount -= 7; return; }          /* JSR (zp) */
    case 0x22: { u8 l = fetch(); u16 r = (u16)(mc.pc - 1); push(r >> 8); push((u8)r); mc.pc = 0xff00 | l; mc.icount -= 5; return; } /* JSR \$FFxx */
    case 0x60: { u8 l = pull(); u8 h = pull(); mc.pc = (u16)((h << 8 | l) + 1); mc.icount -= 6; return; }
    case 0x40: { mc.p = pull() & ~F_B; u8 l = pull(); u8 h = pull(); mc.pc = (u16)(h << 8 | l); mc.icount -= 6; return; }
    case 0x00: { /* BRK */
        mc.pc++;
        push(mc.pc >> 8); push((u8)mc.pc); push(mc.p | F_B);
        u16 v = irq_vector(); if (!v) v = 0xfff4;
        mc.p |= F_I; mc.pc = (u16)(rd(v) | rd(v + 1) << 8); mc.icount -= 7; return; }
    /* 740 specials */
    case 0x3c: { u8 imm = fetch(); u8 z = fetch(); wr(z, imm); mc.icount -= 4; return; }  /* LDM #,zp */
    case 0x44: { u8 z = fetch(); u8 v = (u8)~rd(z); nz(v); wr(z, v); mc.icount -= 5; return; } /* COM zp */
    case 0x64: { u8 z = fetch(); nz(rd(z)); mc.icount -= 3; return; }                  /* TST zp */
    case 0x82: { u8 z = fetch(); u8 v = rd(z); wr(z, (u8)((v << 4) | (v >> 4))); mc.icount -= 8; return; } /* RRF */
    case 0xc2: mc.wait = true; mc.icount -= 2; return;   /* WIT */
    case 0x42: mc.wait = true; mc.icount -= 2; return;   /* STP: treat like WIT */
    /* NOPs of various sizes */
    case 0xea: case 0x5a: case 0x7a: case 0xda: case 0xfa: mc.icount -= 2; return;
    case 0x89: case 0xe2: fetch(); mc.icount -= 2; return;
    case 0x04: case 0x14: case 0x34: case 0x54: case 0x74: case 0xd4: case 0xf4: fetch(); mc.icount -= 3; return;
    case 0x0c: case 0x1c: case 0x5c: case 0x7c: case 0xdc: case 0xfc: fetch16(); mc.icount -= 4; return;
    default: mc.icount -= 2; return;
    }
}

/* ------------------------------------------------------------------ */
void lw_mcu_init(lw_machine *m)
{
    memset(&mc, 0, sizeof mc);
    mcu_present = m->rom->have_mcu;
}

void lw_mcu_reset(lw_machine *m)
{
    if (LW_C65) { if (mcu_present) lw_c65_reset(m); return; }
    memset(&mc, 0, sizeof mc);
    mc.sp_lo = 0xff;
    mc.p = F_I;
    mc.adc_timer = -1;
    m->player_mux = false;
    if (mcu_present) mc.pc = (u16)(rd(0xfffe) | rd(0xffff) << 8);
    else if (getenv("LW_FAKEMCU")) { m->dpram[0x3a] = 0; fake_countdown = 400; }
}

void lw_mcu_vblank_irq(lw_machine *m)
{
    (void)m;
    if (LW_C65) { lw_c65_irq(); return; }
    mc.intreq1 |= 0x04;
}

void lw_mcu_run_line(lw_machine *m)
{
    (void)m;
    if (!mcu_present) {
        if (fake_countdown > 0 && --fake_countdown == 0) g_lw->dpram[0x3a] = 0xa6;
        return;
    }
    if (LW_C65) { lw_c65_run_line(m); return; }
    mc.icount += LW_MCU_CYCLES_PER_LINE;
    while (mc.icount > 0) {
        if (mc.adc_timer >= 0) {
            /* ADC conversion timing is coarse: complete when its time runs out */
            if (mc.adc_timer <= 0) { mc.adc_timer = -1; mc.adctrl |= 0x08; mc.intreq2 |= 0x20; }
        }
        u16 vec = irq_vector();
        if (vec && !(mc.p & F_I)) { take_irq(vec); continue; }
        if (vec && mc.wait) mc.wait = false;
        if (mc.wait) { mc.icount = 0; break; }
#ifdef LW_IDLE_SKIP
        /* its main loop (LDA $31, BEQ, 7 cycles) waits for an interrupt: skip whole rounds */
        if (!vec && mc.pc == 0x81ea && mc.adc_timer < 0 && !(mc.p & F_T) && !m->mcu_ram[0x31]) mc.icount -= (mc.icount - 1) / 7 * 7;
#endif
        int before = mc.icount;
        step();
        if (mc.adc_timer > 0) { mc.adc_timer -= before - mc.icount; if (mc.adc_timer <= 0) mc.adc_timer = 0; }
    }
}

bool lw_mcu_present(void) { return mcu_present; }

void lw_mcu_state(lw_ser *s) { LW_SER(s, mc); lw_c65_state(s); }
