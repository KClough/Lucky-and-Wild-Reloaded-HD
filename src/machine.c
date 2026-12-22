/* Lucky & Wild machine: 68000 memory maps, C148 interrupt controllers, scheduling.
 * Address maps follow MAME namcos2.cpp (master_luckywld_am / slave_luckywld_am).
 */
#include "lw.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

lw_machine *g_lw;

static void (*line_cb)(lw_machine *m, int line);
void lw_set_line_callback(void (*cb)(lw_machine *m, int line)) { line_cb = cb; }

/* ------------------------------------------------------------------ */
/* IRQ helpers                                                         */
/* ------------------------------------------------------------------ */
void lw_cpu68k_irq_changed(int cpu);   /* cpu68k.c */

static void irq_set(lw_machine *m, int cpu, int level, bool hold)
{
    if (level == 0) return;
    m->irq_lines[cpu] |= (1 << level);
    if (hold) m->irq_hold[cpu] |= (1 << level); else m->irq_hold[cpu] &= ~(1 << level);
    lw_cpu68k_irq_changed(cpu);
}
static void irq_clear(lw_machine *m, int cpu, int level)
{
    if (level == 0) return;
    m->irq_lines[cpu] &= ~(1 << level);
    m->irq_hold[cpu] &= ~(1 << level);
    lw_cpu68k_irq_changed(cpu);
}

/* called from the CPU core on interrupt acknowledge */
void lw_irq_acked(int cpu, int level)
{
    lw_machine *m = g_lw;
    if (m->irq_hold[cpu] & (1 << level)) {
        m->irq_lines[cpu] &= ~(1 << level);
        m->irq_hold[cpu] &= ~(1 << level);
    }
}

int lw_irq_level(int cpu)
{
    u8 l = g_lw->irq_lines[cpu];
    for (int i = 7; i > 0; i--) if (l & (1 << i)) return i;
    return 0;
}

int lw_posirq_line(lw_machine *m) { return (m->v.c116_regs[5] - 32) & 0xff; }

/* ------------------------------------------------------------------ */
/* C148                                                                */
/* ------------------------------------------------------------------ */
#ifdef __3DS__
volatile bool lw_snd_reset_wanted;
#endif
static void c148_write(lw_machine *m, int cpu, u32 off, u16 data, u16 mask)
{
    c148_t *c = &m->intc[cpu];
    u32 region = off & 0x3e000;
    bool byte_reg = (region >= 0x04000 && region < 0x10000) || region >= 0x20000;
    if (byte_reg && !(mask & 0x00ff)) return;
    u8 d = data & 7;
    switch (off & 0x3e000) {
    case 0x04000: c->bus_reg = d; break;
    case 0x06000: irq_clear(m, cpu, c->lv_cpu); c->lv_cpu = d; break;
    case 0x08000: irq_clear(m, cpu, c->lv_ex);  c->lv_ex = d; break;
    case 0x0a000: irq_clear(m, cpu, c->lv_pos); c->lv_pos = d; break;
    case 0x0c000: irq_clear(m, cpu, c->lv_sci); c->lv_sci = d; break;
    case 0x0e000: irq_clear(m, cpu, c->lv_vbl); c->lv_vbl = d; break;
    case 0x10000: /* assert CPU irq on the other C148 */
        irq_set(m, cpu ^ 1, m->intc[cpu ^ 1].lv_cpu, false);
        break;
    case 0x16000: irq_clear(m, cpu, c->lv_cpu); break;
    case 0x18000: irq_clear(m, cpu, c->lv_ex); break;
    case 0x1a000: irq_clear(m, cpu, c->lv_pos); break;
    case 0x1c000: irq_clear(m, cpu, c->lv_sci); break;
    case 0x1e000: irq_clear(m, cpu, c->lv_vbl); break;
    case 0x22000: /* sound CPU reset (master only) */
        if (cpu == 0) {
            bool run = data & 1;
#ifdef MAC3DS
            { static int on = -1; if (on < 0) on = getenv("RSTDBG") != NULL; if (on) printf("sndrst f %u run %d was %d\n", (unsigned)m->frame, run, m->sound_reset); }
#endif
#ifdef __3DS__   /* the sound board runs on another core: it resets itself (n3ds/main.c) */
            if (run && m->sound_reset) { lw_snd_reset_wanted = true; __sync_synchronize(); m->sound_reset = false; } else
#endif
            if (run && m->sound_reset) { m->sound_reset = false; lw_sound_reset(m); m->sound_reset = false; }
            else if (!run) m->sound_reset = true;
            if (run) lw_cpu68k_yield();
        }
        break;
    case 0x24000: /* slave 68000 & I/O MCU reset (master only) */
        if (cpu == 0) {
            bool run = data & 1;
            if (run && m->slave_reset) {
                m->slave_reset = false;
                lw_cpu68k_reset(1);
                lw_mcu_reset(m);
            } else if (!run) m->slave_reset = true;
            if (run) lw_cpu68k_yield();
        }
        break;
    default: break;
    }
}

static u16 c148_read(lw_machine *m, int cpu, u32 off)
{
    c148_t *c = &m->intc[cpu];
    switch (off & 0x3e000) {
    case 0x04000: return c->bus_reg;
    case 0x06000: return c->lv_cpu;
    case 0x08000: return c->lv_ex;
    case 0x0a000: return c->lv_pos;
    case 0x0c000: return c->lv_sci;
    case 0x0e000: return c->lv_vbl;
    case 0x16000: irq_clear(m, cpu, c->lv_cpu); return 0;
    case 0x18000: irq_clear(m, cpu, c->lv_ex); return 0;
    case 0x1a000: irq_clear(m, cpu, c->lv_pos); return 0;
    case 0x1c000: irq_clear(m, cpu, c->lv_sci); return 0;
    case 0x1e000: irq_clear(m, cpu, c->lv_vbl); return 0;
    case 0x20000: return 7;   /* EEPROM ready */
    default: return 0;
    }
}

/* ------------------------------------------------------------------ */
/* DPRAM shared by 68000s, 6809 and MCU                                */
/* ------------------------------------------------------------------ */
u8 lw_dpram_read(lw_machine *m, int off) { return m->dpram[off & 0x7ff]; }
void lw_dpram_write(lw_machine *m, int off, u8 data) { m->dpram[off & 0x7ff] = data; }

/* ------------------------------------------------------------------ */
/* C116 palette / clip / raster                                        */
/* ------------------------------------------------------------------ */
static u8 c116_read(lw_machine *m, u32 offset)
{
    if ((offset & 0x1800) == 0x1800) {
        offset &= 0x180f;
        if (offset > 0x180b) return 0xff;
        int reg = (offset & 0xf) >> 1;
        return (offset & 1) ? (m->v.c116_regs[reg] & 0xff) : (m->v.c116_regs[reg] >> 8);
    }
    int idx = ((offset & 0x6000) >> 2) | (offset & 0x7ff);
    switch (offset & 0x1800) {
    case 0x0000: return m->v.pal_r[idx];
    case 0x0800: return m->v.pal_g[idx];
    default:     return m->v.pal_b[idx];
    }
}

/* What the CPUs changed since the renderer last looked (n3ds/video_3ds.c). */
#ifdef __3DS__
extern u64 lw_pal_dirty[32];               /* per bank of 256: a bit for every 4 entries */
extern u32 lw_c123_dirty[0x8000 / 32], lw_roz_dirty[0x8000 / 32], lw_roadmap_dirty[512 / 32];
extern u8 lw_c123_any, lw_roz_any, lw_road_any; /* road: 1 = map, 2 = tiles */
#define SETWORD(bits, any, o) ((bits)[(o) >> 5] |= 1u << ((o) & 31), (any) = 1)
extern u32 lw_bfroz_dirty[0x10000 / 32];   /* Burning Force ROZ map (256x256 cells) */
#define lw_bf_roz_dirty(o) SETWORD(lw_bfroz_dirty, lw_roz_any, o)
#define PAL_SET(p, i, d) do { if ((p)[i] != (d)) { (p)[i] = (d); lw_pal_dirty[(i) >> 8] |= 1ull << (((i) & 255) >> 2); } } while (0)
static inline void road_dirty(u32 o) { if (o < 0x8000) { lw_roadmap_dirty[o >> 11] |= 1u << ((o >> 6) & 31); lw_road_any |= 1; } else if (o < 0xfd00) lw_road_any |= 2; }
#define COMBINE_D(dst, mark) do { u16 *_p = &(dst), _n = (u16)((*_p & ~mask) | (data & mask)); if (_n != *_p) { *_p = _n; mark; } } while (0)
#else
#define PAL_SET(p, i, d) ((p)[i] = (d))
#define COMBINE_D(dst, mark) COMBINE(dst)
#endif
static void c116_write(lw_machine *m, u32 offset, u8 data)
{
    if ((offset & 0x1800) == 0x1800) {
        int reg = (offset & 0xf) >> 1;
        if (offset & 1) m->v.c116_regs[reg] = (m->v.c116_regs[reg] & 0xff00) | data;
        else            m->v.c116_regs[reg] = (m->v.c116_regs[reg] & 0x00ff) | (data << 8);
        return;
    }
    int idx = ((offset & 0x6000) >> 2) | (offset & 0x7ff);
    switch (offset & 0x1800) {
    case 0x0000: PAL_SET(m->v.pal_r, idx, data); break;
    case 0x0800: PAL_SET(m->v.pal_g, idx, data); break;
    default:     PAL_SET(m->v.pal_b, idx, data); break;
    }
}

/* ------------------------------------------------------------------ */
/* 68000 bus                                                           */
/* ------------------------------------------------------------------ */
static inline u16 rd16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static inline void wr16(u8 *p, u16 v) { p[0] = v >> 8; p[1] = (u8)v; }

static u32 key_rs = 1;          /* the key chip's noise: the same numbers on every computer, so test runs compare */
u16 lw_key_noise(void) { key_rs = key_rs * 1103515245u + 12345u; return (key_rs >> 16) & 0x7fff; }

/* word read; byte reads are derived from it (no read side effects depend on width here) */
#if 0 /* BFDBG: reads of unknown addresses (Burning Force bring-up) */
#include <stdio.h>
#include "m68k.h"
#endif
u16 lw_m68k_read16(int cpu, u32 a)
{
    lw_machine *m = g_lw;
    a &= 0xfffffe;
#if 0 /* BFDBG: reads of unknown addresses (Burning Force bring-up) */
    if (a >= 0x400000 && (a < 0xc80000 || a >= 0xca0000)) { static int n; static u32 lr; if ((a >> 12) != lr && n++ < 300) fprintf(stderr, "R%d %06x pc %06x\n", cpu, a, m68k_get_reg(NULL, M68K_REG_PPC)); lr = a >> 12; }
#endif
    switch (a >> 20) {
    case 0x0:
        if (a < 0x40000) return rd16((cpu ? m->rom->slave : m->rom->master) + a);
        if (a >= 0x100000) {
            if (cpu == 0) { if (a < 0x110000) return rd16(m->ram_master + (a & 0xffff)); }
            else if (a < 0x140000) return rd16(m->ram_slave + (a - 0x100000));
            if (a >= 0x180000 && a < 0x184000 && cpu == 0) return m->nvram[(a - 0x180000) >> 1];
            if (a >= 0x1c0000) return c148_read(m, cpu, a - 0x1c0000);
        }
        break;
    case 0x1:
        if (cpu == 0) { if (a < 0x110000) return rd16(m->ram_master + (a & 0xffff)); }
        else if (a < 0x140000) return rd16(m->ram_slave + (a - 0x100000));
        if (cpu == 0 && a >= 0x180000 && a < 0x184000) return m->nvram[(a - 0x180000) >> 1];
        if (a >= 0x1c0000) return c148_read(m, cpu, a - 0x1c0000);
        break;
    case 0x2: case 0x3:
        return rd16(m->rom->data + (a - 0x200000));
    case 0x4:
        if (a < 0x420000) return m->v.c123_vram[(a & 0xffff) >> 1];
        if (a < 0x420040) return m->v.c123_ctrl[(a & 0x3f) >> 1];
        if (a >= 0x440000 && a < 0x450000) return c116_read(m, (a & 0xffff) >> 1);
        if (a >= 0x460000 && a < 0x470000) return m->dpram[((a & 0xfff) >> 1)];
        if (a >= 0x480000 && a < 0x484000) return rd16(m->c139_ram + (a & 0x3fff));
        if (a >= 0x4a0000 && a < 0x4a0010) return m->c139_regs[(a & 0xf) >> 1];
        break;
    case 0x8:
        if (a < 0x8141ff) return m->v.spriteram[(a & 0x1ffff) >> 1];
        break;
    case 0x9:
        if (a < 0x900008) return m->v.spr_position[(a & 7) >> 1];
        break;
    case 0xa:
        if (LW_SG) { if (a < 0xa00010) return a == 0xa00008 ? 0x15a : lw_key_noise(); break; }   /* C346 key chip */
        if (a < 0xa20000) return m->v.road[(a & 0x1ffff) >> 1];
        break;
    case 0xc:
        if (LW_BF) {
            if (a < 0xc04000) return m->v.spriteram[(a & 0x3fff) >> 1];
            if (a == 0xc40000) return m->v.gfx_ctrl;
            if (a >= 0xc80000 && a < 0xca0000) return m->v.road[(a - 0xc80000) >> 1];
            if (a >= 0xcc0000 && a < 0xcc0010) return m->v.roz_ctrl[(a & 0xf) >> 1];
            break;
        }
        if (a < 0xc10000) return m->v.roz_vram[(a & 0xffff) >> 1];
        break;
    case 0xd:
        if (LW_BF) { if (a < 0xd00010) return ((a & 0xf) >> 1) == 1 ? 0xbd : lw_key_noise(); break; }   /* key chip */
        if (a < 0xd00020) return m->v.roz_ctrl[(a & 0x1f) >> 1];
        break;
    case 0xf:
        if (a < 0xf00008) return lw_key_noise();   /* key chip: Lucky & Wild just wants noise */
        break;
    }
    m->unmapped_count++;
    return 0;
}

u8 lw_m68k_read8(int cpu, u32 a)
{
    u16 w = lw_m68k_read16(cpu, a & ~1);
    return (a & 1) ? (u8)w : (u8)(w >> 8);
}

/* mask: 0xffff word, 0xff00 high byte (even addr), 0x00ff low byte (odd addr) */
static void write_bus(int cpu, u32 a, u16 data, u16 mask)
{
    lw_machine *m = g_lw;
    a &= 0xfffffe;
#define COMBINE(dst) (dst) = (u16)(((dst) & ~mask) | (data & mask))
    switch (a >> 20) {
    case 0x0: case 0x1:
        if (a < 0x100000) return;  /* ROM */
        if (cpu == 0 && a < 0x110000) {
            u8 *p = m->ram_master + (a & 0xffff);
            if (mask & 0xff00) p[0] = data >> 8;
            if (mask & 0x00ff) p[1] = (u8)data;
            return;
        }
        if (cpu == 1 && a < 0x140000) {
            u8 *p = m->ram_slave + (a - 0x100000);
            if (mask & 0xff00) p[0] = data >> 8;
            if (mask & 0x00ff) p[1] = (u8)data;
            return;
        }
        if (cpu == 0 && a >= 0x180000 && a < 0x184000) {
            if (mask & 0x00ff) m->nvram[(a - 0x180000) >> 1] = (u8)data;
            return;
        }
        if (a >= 0x1c0000) {
            /* C148 is 8-bit on D0-D7 for level regs; ack/assert regions take any access */
            c148_write(m, cpu, a - 0x1c0000, data, mask);
            return;
        }
        break;
    case 0x4:
        if (a < 0x420000) { u32 o = (a & 0xffff) >> 1; COMBINE_D(m->v.c123_vram[o], SETWORD(lw_c123_dirty, lw_c123_any, o)); return; }
        if (a < 0x420040) { COMBINE(m->v.c123_ctrl[(a & 0x3f) >> 1]); return; }
        if (a >= 0x440000 && a < 0x450000) { if (mask & 0x00ff) c116_write(m, (a & 0xffff) >> 1, (u8)data); return; }
        if (a >= 0x460000 && a < 0x470000) { if (mask & 0x00ff) m->dpram[(a & 0xfff) >> 1] = (u8)data; return; }
        if (a >= 0x480000 && a < 0x484000) {
            u8 *p = m->c139_ram + (a & 0x3fff);
            if (mask & 0xff00) p[0] = data >> 8;
            if (mask & 0x00ff) p[1] = (u8)data;
            return;
        }
        if (a >= 0x4a0000 && a < 0x4a0010) { COMBINE(m->c139_regs[(a & 0xf) >> 1]); return; }
        break;
    case 0x8:
        if (a < 0x8141ff) {
            u32 off = (a & 0x1ffff) >> 1;
            COMBINE(m->v.spriteram[off]);
            if (off >= 0x10000 / 2 && off < 0x12000 / 2) COMBINE(m->v.spriteram[off - 0x10000 / 2]);
            else if (off >= 0x14000 / 2 && off < 0x14400 / 2) COMBINE(m->v.spriteram[off - 0x12000 / 2]);
            return;
        }
        if (a == 0x818000 || a == 0x81a000) return;
        break;
    case 0x9:
        if (a < 0x900008) { COMBINE(m->v.spr_position[(a & 7) >> 1]); return; }
        break;
    case 0xa:
        if (LW_SG) { if (a < 0xa00010) return; break; }
        if (a < 0xa20000) { u32 o = (a & 0x1ffff) >> 1; COMBINE_D(m->v.road[o], road_dirty(o)); return; }
        break;
    case 0xc:
        if (LW_BF) {
            if (a < 0xc04000) { COMBINE(m->v.spriteram[(a & 0x3fff) >> 1]); return; }
            if (a == 0xc40000) { COMBINE(m->v.gfx_ctrl); return; }
            if (a >= 0xc80000 && a < 0xca0000) { u32 o = (a - 0xc80000) >> 1; COMBINE_D(m->v.road[o], lw_bf_roz_dirty(o)); return; }
            if (a >= 0xcc0000 && a < 0xcc0010) { COMBINE(m->v.roz_ctrl[(a & 0xf) >> 1]); return; }
            break;
        }
        if (a < 0xc10000) { u32 o = (a & 0xffff) >> 1; COMBINE_D(m->v.roz_vram[o], SETWORD(lw_roz_dirty, lw_roz_any, o)); return; }
        break;
    case 0xd:
        if (LW_BF) { if (a < 0xd00010) return; break; }
        if (a < 0xd00020) { COMBINE(m->v.roz_ctrl[(a & 0x1f) >> 1]); return; }
        break;
    case 0xf:
        if (a < 0xf00008) return;
        break;
    }
#undef COMBINE
    m->unmapped_count++;
}

void lw_m68k_write16(int cpu, u32 a, u16 d) { write_bus(cpu, a, d, 0xffff); }
void lw_m68k_write8(int cpu, u32 a, u8 d)
{
    if (a & 1) write_bus(cpu, a, d, 0x00ff);
    else write_bus(cpu, a, (u16)(d << 8), 0xff00);
}

/* fast instruction fetch for the CPU cores */
const u8 *lw_m68k_rom(int cpu) { return cpu ? g_lw->rom->slave : g_lw->rom->master; }

/* ------------------------------------------------------------------ */
/* init / reset / frame                                                */
/* ------------------------------------------------------------------ */
void lw_machine_init(lw_machine *m, lw_roms *r)
{
    memset(m, 0, sizeof *m);
    m->rom = r;
    g_lw = m;
    memcpy(m->nvram, r->nvdefault, sizeof m->nvram);
    /* default inputs: everything released, analog at rest */
    m->in.an[0] = 0x00;
    m->in.an[1] = m->in.an[2] = m->in.an[3] = m->in.an[4] = 0x80;
    m->in.an[5] = 0x80; m->in.an[6] = 0x00; m->in.an[7] = 0x00;
    m->in.mcub = 0xff; m->in.mcuc = 0xff; m->in.mcuh = 0xff;
    m->in.dsw = 0xff;
    if (LW_BF) memset(m->in.an, 0xff, sizeof m->in.an);   /* analog ports unused, pulled high */
    lw_cpu68k_init();
    lw_sound_init(m);
    lw_mcu_init(m);
}

void lw_machine_reset(lw_machine *m)
{
    memset(m->intc, 0, sizeof m->intc);
    memset(m->irq_lines, 0, sizeof m->irq_lines);
    memset(m->irq_hold, 0, sizeof m->irq_hold);
    m->slave_reset = true;
    m->sound_reset = true;
    m->scanline = 0;
    lw_cpu68k_reset(0);
    lw_cpu68k_reset(1);
    lw_sound_reset(m);
    lw_mcu_reset(m);
}

/* Run one video frame, scanline by scanline. */
void lw_run_frame(lw_machine *m)
{
    for (int line = 0; line < LW_LINES_PER_FRAME; line++) {
        m->scanline = line;

        if (line == 200) lw_mcu_vblank_irq(m);
        if (line == 240) {
            irq_set(m, 0, m->intc[0].lv_vbl, true);
            irq_set(m, 1, m->intc[1].lv_vbl, true);
        }
        if (line == 0 && m->video_enabled) lw_video_begin_frame(m);
        if (line == lw_posirq_line(m)) {
            /* video catches up to this line (Burning Force: to the line before, MAME update_to_line_before_posirq) */
            if (m->video_enabled) lw_video_render_lines(m, 0, LW_BF ? line : line + 1);
            irq_set(m, 0, m->intc[0].lv_pos, false);
            irq_set(m, 1, m->intc[1].lv_pos, false);
        }
        if (line == LW_VIS_H && m->video_enabled) lw_video_vblank(m);
        if (line_cb) line_cb(m, line);

        /* interleave the two 68000s in a few slices per line */
        const int slices = 2;
        for (int s = 0; s < slices; s++) {
            int c = LW_M68K_CYCLES_PER_LINE / slices;
            lw_cpu68k_run(0, c);
            if (!m->slave_reset) lw_cpu68k_run(1, c);
        }
#ifndef __3DS__
        if (!m->sound_reset) lw_sound_run_line(m);
#endif
        if (!m->slave_reset) lw_mcu_run_line(m);
    }
#ifndef __3DS__
    lw_sound_frame_end(m);
#endif
    m->frame++;
}
