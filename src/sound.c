/* Sound board: 6809 + YM2151 + C140, mixed to 48 kHz stereo.
 * C140 behaviour follows MAME's c140.cpp (BSD-3-Clause, R. Belmont, cam900, superctr).
 */
#include "lw.h"
#include "m6809.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>

void lw_ym_init(void);
void lw_ym_write(int offset, u8 data);
u8   lw_ym_read(int offset);
void lw_ym_generate(s32 *l, s32 *r);

float g_sound_volume = 1.0f;
static double frame_samples;
void lw_sound_set_frame_samples(double n) { frame_samples = n; }

static m6809 cpu;
static bool ym_keyed;               /* a key-on was written: before that the YM2151 is silent */
static long dbg_irq, dbg_firq, dbg_idle, dbg_total, dbg_ymw, dbg_c140w;
static s64 irq_acc;                 /* periodic IRQ timing, 6809 cycles */
#define SND_IRQ_PERIOD (2048000 / 120)

/* ---- C140 ---- */
typedef struct {
    s32 ptoffset, pos, key, lastdt, prevdt, dltdt;
    s32 bank, mode, sample_start, sample_end, sample_loop;
} c140_voice;
static c140_voice voi[24];
static s16 pcmtbl[256];
static s32 c140_timer_left;        /* C140 clocks until INT1, <0 stopped */

/* ---- output buffers at native rates ---- */
#define BUF 8192
static float c140_l[BUF], c140_r[BUF]; static int c140_n;
static float ym_l[BUF], ym_r[BUF];     static int ym_n;
static double c140_acc, ym_acc;          /* fractional samples per line */
#define YM_RATE (3579545.0 / 64.0)
#define OUT_RATE 48000.0

/* ring buffer of 48 kHz output */
#define RING (48000)
static s16 ring[RING * 2];
static int ring_w, ring_r, ring_count;
static double rs_c140_pos, rs_ym_pos;   /* resampler phases */
static float c140_prev_l, c140_prev_r, ym_prev_l, ym_prev_r;
static double frac;                     /* fractional output samples carried between frames */

static u16 voice_word(u32 offset)
{
    const u16 *reg = g_lw->rom->voice;
    int romsel = (offset >> 21) & 1;
    bool lsb_en = !((offset >> 20) & 1);
    offset &= 0x7ffff;
    u16 ret = reg[(romsel << 19) | offset] & 0xff00;
    if (lsb_en) {
        u8 lsb = reg[offset] & 0xff;   /* voice0 ROM is not populated */
        bool lsb_swap = !((offset >> 19) & 1);
        if (lsb_swap) lsb <<= 4;
        ret |= lsb & 0xf0;
    }
    return ret;
}

static void c140_render(int samples, float *outl, float *outr)
{
    static s32 lmix[64], rmix[64];
    memset(lmix, 0, sizeof(s32) * samples);
    memset(rmix, 0, sizeof(s32) * samples);
    u8 *R = g_lw->c140_reg;
    for (int i = 0; i < 24; i++) {
        c140_voice *v = &voi[i];
        u8 *vr = &R[i * 16];
        if (!v->key) continue;
        u16 freq = (u16)(vr[2] << 8 | vr[3]);
        if (!freq) continue;
        int delta = (int)((float)freq * 2.0f);
        int lvol = (vr[1] * 32) / 24, rvol = (vr[0] * 32) / 24;
        int st = v->sample_start, ed = v->sample_end, sz = ed - st;
        int base = (v->bank << 16) + st;
        int offset = v->ptoffset, pos = v->pos;
        s32 lastdt = v->lastdt, prevdt = v->prevdt, dltdt = v->dltdt;
        for (int j = 0; j < samples; j++) {
            offset += delta;
            int cnt = (offset >> 16) & 0x7fff;
            offset &= 0xffff;
            pos += cnt;
            if (pos >= sz) {
                if (v->mode & 0x10) pos = v->sample_loop - st;
                else { v->key = 0; break; }
            }
            if (cnt) {
                u16 s = voice_word((u32)(base + pos)) & 0xfff0;
                prevdt = lastdt;
                lastdt = ((v->mode & 0x08) ? pcmtbl[(s >> 8) & 0xff] : (s16)s) >> 4;
                dltdt = lastdt - prevdt;
            }
            s32 dt = ((dltdt * offset) >> 16) + prevdt;
            lmix[j] += (dt * lvol) >> 9;
            rmix[j] += (dt * rvol) >> 9;
        }
        v->ptoffset = offset; v->pos = pos; v->lastdt = lastdt; v->prevdt = prevdt; v->dltdt = dltdt;
    }
    for (int j = 0; j < samples; j++) {
        s32 l = lmix[j], r = rmix[j];
        if (l > 4095) l = 4095; if (l < -4096) l = -4096;
        if (r > 4095) r = 4095; if (r < -4096) r = -4096;
        outl[j] = l / 4096.0f * 0.75f;
        outr[j] = r / 4096.0f * 0.75f;
    }
}

static void c140_timer_tick(int clocks)
{
    if (c140_timer_left < 0) return;
    c140_timer_left -= clocks;
    if (c140_timer_left <= 0) { c140_timer_left = -1; g_lw->c140_int1 = true; }
}

static u8 c140_read(int off)
{
    off &= 0x1ff;
    u8 d = g_lw->c140_reg[off];
    if ((off & 0xf) == 5 && off < 0x180) d = (voi[off >> 4].key ? 0x40 : 0) | (g_lw->c140_reg[off] & 0x3f);
    else if (off == 0x1f8) d++;
    return d;
}

static void c140_write(int off, u8 data)
{
    off &= 0x1ff;
    u8 *R = g_lw->c140_reg;
    R[off] = data;
    if (off < 0x180) {
        c140_voice *v = &voi[off >> 4];
        if ((off & 0xf) == 5) {
            if ((data & 0x80) || ((data & 0x40) && v->key)) {
                u8 *vr = &R[off & 0x1f0];
                v->key = 1; v->ptoffset = 0; v->pos = 0;
                v->lastdt = v->prevdt = v->dltdt = 0;
                v->bank = vr[4]; v->mode = data;
                v->sample_loop = vr[10] << 8 | vr[11];
                v->sample_start = vr[6] << 8 | vr[7];
                v->sample_end = vr[8] << 8 | vr[9];
            } else v->key = 0;
        }
    } else if (off == 0x1fa) {
        g_lw->c140_int1 = false;
        if (R[0x1fe] & 1) c140_timer_left = (R[0x1f8] + 1) * 2;
    } else if (off == 0x1fe) {
        if (data & 1) { if (c140_timer_left < 0) g_lw->c140_int1 = true; }
        else { g_lw->c140_int1 = false; c140_timer_left = -1; }
    }
}

/* ---- 6809 bus ---- */
static u8 snd_rd(void *u, u16 a)
{
    (void)u;
    lw_machine *m = g_lw;
    if (a < 0x4000) return m->rom->audio[(m->snd_bank * 0x4000 + a) & 0x1ffff];
    if (a < 0x5000) return (a <= 0x4001) ? lw_ym_read(a & 1) : 0;
    if (a < 0x7000) return c140_read(a & 0x1ff);
    if (a < 0x8000) return m->dpram[a & 0x7ff];
    if (a < 0xa000) return m->snd_ram[a & 0x1fff];
    if (a < 0xc000) return 0;
    return m->rom->audio[a - 0xc000];
}

static void snd_wr(void *u, u16 a, u8 v)
{
    (void)u;
    lw_machine *m = g_lw;
    if (a < 0x4000) return;
    if (a < 0x5000) { if (a <= 0x4001) { lw_ym_write(a & 1, v); dbg_ymw++;
        static u8 addr; if (!(a & 1)) addr = v; else if (addr == 8 && (v & 0x78)) ym_keyed = true;
        static int ymlog = -1; if (ymlog < 0) ymlog = getenv("LW_YMLOG") != NULL;
        if (ymlog && (addr == 8 || (addr >= 0x28 && addr < 0x38))) fprintf(stderr, "%llu %02x %02x\n", (unsigned long long)g_lw->frame, addr, v); } return; }
    if (a < 0x7000) { c140_write(a & 0x1ff, v); dbg_c140w++; return; }
    if (a < 0x8000) { m->dpram[a & 0x7ff] = v; return; }
    if (a < 0xa000) { m->snd_ram[a & 0x1fff] = v; return; }
    if (a < 0xc000) return;
    if (a <= 0xc001) { m->snd_bank = (v >> 4) & 7; return; }
}

static void snd_irq_ack(void *u) { (void)u; cpu.irq_line = false; dbg_irq++; }
static void snd_firq_ack(void *u) { (void)u; dbg_firq++; }
void lw_sound_debug(void) { printf("cc=%02x pc=%04x ", cpu.cc, cpu.pc); printf("snd: irq %ld firq %ld idle %ld/%ld ymw %ld c140w %ld timerreg %02x en %02x\n", dbg_irq, dbg_firq, dbg_idle, dbg_total, dbg_ymw, dbg_c140w, g_lw->c140_reg[0x1f8], g_lw->c140_reg[0x1fe]); dbg_irq=dbg_firq=dbg_idle=dbg_total=dbg_ymw=dbg_c140w=0; }

void lw_sound_init(lw_machine *m)
{
    (void)m;
    for (int i = 0; i < 256; i++) {
        int j = (s8)i;
        s8 s1 = j & 7;
        s8 s2 = abs(j >> 3) & 31;
        int t = (0x80 << s1) & 0xff00;
        t += s2 << (s1 ? s1 + 3 : 4);
        if (j < 0) t = -t;
        pcmtbl[i] = (s16)t;
    }
    lw_ym_init();
    cpu.rd = snd_rd; cpu.wr = snd_wr; cpu.irq_ack = snd_irq_ack; cpu.firq_ack = snd_firq_ack; cpu.user = NULL;
}

#ifdef SNDHIST
u32 lw_snd_hist[65536];
#endif
void lw_sound_reset(lw_machine *m)
{
    m->snd_bank = 0;
    memset(voi, 0, sizeof voi);
    memset(m->c140_reg, 0, sizeof m->c140_reg);
    c140_timer_left = -1;
    m->c140_int1 = false;
    cpu.irq_line = cpu.firq_line = false;
    irq_acc = 0;
    lw_ym_init();
    m6809_reset(&cpu);
}

void lw_sound_run_line(lw_machine *m)
{
    /* CPU in two halves so the 120 Hz IRQ and C140 timer land close to time */
    for (int h = 0; h < 2; h++) {
        int cyc = LW_M6809_CYCLES_PER_LINE / 2;
        irq_acc += cyc;
        if (irq_acc >= SND_IRQ_PERIOD) { irq_acc -= SND_IRQ_PERIOD; cpu.irq_line = true; }
        cpu.firq_line = m->c140_int1;
        int used = m6809_run(&cpu, cyc); dbg_total += cyc; if (cpu.sync || cpu.cwai) dbg_idle += cyc - used;
    }
    /* audio for this line */
    static int no_c140 = -1; if (no_c140 < 0) no_c140 = getenv("LW_NOC140") != NULL;
    double line_time = 1.0 / (LW_FPS * LW_LINES_PER_FRAME);
    c140_acc += LW_C140_RATE * line_time;
    int n = (int)c140_acc; c140_acc -= n;
    if (n > 0 && c140_n + n < BUF) {
        c140_render(n, c140_l + c140_n, c140_r + c140_n);
        if (no_c140) for (int q = 0; q < n; q++) c140_l[c140_n + q] = c140_r[c140_n + q] = 0;
        c140_n += n;
        c140_timer_tick(n);
    }
    ym_acc += YM_RATE * line_time;
    int k = (int)ym_acc; ym_acc -= k;
    for (int i = 0; i < k && ym_n < BUF; i++) {
        s32 l = 0, r = 0;
#ifdef LW_IDLE_SKIP
        if (ym_keyed)
#endif
            lw_ym_generate(&l, &r);
        ym_l[ym_n] = l / 32768.0f * 0.80f; ym_r[ym_n] = r / 32768.0f * 0.80f; ym_n++;
    }
}

static void ring_put(float l, float r)
{
    l *= g_sound_volume; r *= g_sound_volume;
    if (l > 1) l = 1; if (l < -1) l = -1; if (r > 1) r = 1; if (r < -1) r = -1;
    if (ring_count >= RING) { ring_r = (ring_r + 1) % RING; ring_count--; }
    ring[ring_w * 2] = (s16)(l * 32767); ring[ring_w * 2 + 1] = (s16)(r * 32767);
    ring_w = (ring_w + 1) % RING; ring_count++;
}

/* Resample both chips to 48 kHz once a frame. */
/* Rumble from the sound effects: the C140 carries the game's sound effects and
 * voices; big hits, crashes and explosions are the loud, bass-heavy moments, so a
 * low-passed loudness of the C140 output, compared with its own recent average,
 * gives a rumble strength that follows the action without knowing the game's RAM. */
static float rum_lp, rum_env, rum_avg, rum_level, rum_last_e;
float lw_sound_rumble_e(void) { return rum_last_e; }
static void rumble_measure(void)
{
    float e = 0;
    for (int i = 0; i < c140_n; i++) {
        float x = (c140_l[i] + c140_r[i]) * 0.5f;
        rum_lp += (x - rum_lp) * 0.02f;           /* ~70 Hz low-pass at 21.3 kHz */
        e += rum_lp * rum_lp;
    }
    e = c140_n ? sqrtf(e / c140_n) : 0;
    rum_avg += (e - rum_avg) * 0.02f;            /* background level (kept for tuning) */
    /* measured over whole games: median ~0.015, top 1% above ~0.045, crashes ~0.1 */
    float lvl = (e - 0.028f) / 0.06f;
    if (lvl < 0) lvl = 0;
    if (lvl > 1) lvl = 1;
    rum_env = lvl > rum_env ? lvl : rum_env * 0.80f;   /* quick attack, fast decay */
    rum_level = rum_env; rum_last_e = e;
}
float lw_sound_rumble(void) { return rum_level; }
float lw_sound_rumble_raw(void) { return rum_avg; }

void lw_sound_frame_end(lw_machine *m)
{
    (void)m;
    rumble_measure();
    double want = frame_samples > 0 ? frame_samples : OUT_RATE / LW_FPS;
    int out = (int)want;
    frac += want - out;
    if (frac >= 1) { out++; frac -= 1; }
    double c140_step = (double)c140_n / out, ym_step = (double)ym_n / out;
    for (int i = 0; i < out; i++) {
        double cp = i * c140_step, yp = i * ym_step;
        int ci = (int)cp, yi = (int)yp;
        float cf = (float)(cp - ci), yf = (float)(yp - yi);
        float cl0 = ci == 0 ? c140_prev_l : c140_l[ci - 1], cr0 = ci == 0 ? c140_prev_r : c140_r[ci - 1];
        float cl1 = ci < c140_n ? c140_l[ci] : cl0, cr1 = ci < c140_n ? c140_r[ci] : cr0;
        float yl0 = yi == 0 ? ym_prev_l : ym_l[yi - 1], yr0 = yi == 0 ? ym_prev_r : ym_r[yi - 1];
        float yl1 = yi < ym_n ? ym_l[yi] : yl0, yr1 = yi < ym_n ? ym_r[yi] : yr0;
        float l = cl0 + (cl1 - cl0) * cf + yl0 + (yl1 - yl0) * yf;
        float r = cr0 + (cr1 - cr0) * cf + yr0 + (yr1 - yr0) * yf;
        ring_put(l, r);
    }
    if (c140_n) { c140_prev_l = c140_l[c140_n - 1]; c140_prev_r = c140_r[c140_n - 1]; }
    if (ym_n) { ym_prev_l = ym_l[ym_n - 1]; ym_prev_r = ym_r[ym_n - 1]; }
    c140_n = 0; ym_n = 0;
    (void)rs_c140_pos; (void)rs_ym_pos;
}

int lw_sound_pull(s16 *dst, int frames)
{
    int n = frames < ring_count ? frames : ring_count;
    for (int i = 0; i < n; i++) {
        dst[i * 2] = ring[ring_r * 2]; dst[i * 2 + 1] = ring[ring_r * 2 + 1];
        ring_r = (ring_r + 1) % RING;
    }
    ring_count -= n;
    for (int i = n; i < frames; i++) dst[i * 2] = dst[i * 2 + 1] = 0;
    return n;
}

int lw_sound_buffered(void) { return ring_count; }

void lw_sound_state(lw_ser *s)
{
    /* 6809 registers (the callbacks stay as they are) */
    m6809 c = cpu;
    LW_SER(s, c.pc); LW_SER(s, c.x); LW_SER(s, c.y); LW_SER(s, c.u); LW_SER(s, c.s);
    LW_SER(s, c.a); LW_SER(s, c.b); LW_SER(s, c.dp); LW_SER(s, c.cc);
    LW_SER(s, c.irq_line); LW_SER(s, c.firq_line); LW_SER(s, c.nmi_pending); LW_SER(s, c.nmi_armed);
    LW_SER(s, c.cwai); LW_SER(s, c.sync); LW_SER(s, c.icount);
    LW_SER(s, irq_acc); LW_SER(s, voi); LW_SER(s, c140_timer_left);
    LW_SER(s, c140_acc); LW_SER(s, ym_acc); LW_SER(s, frac);
    LW_SER(s, c140_prev_l); LW_SER(s, c140_prev_r); LW_SER(s, ym_prev_l); LW_SER(s, ym_prev_r);
    if (!s->saving && !s->error) {
        cpu = c; ym_keyed = true;
        /* start the output fresh: no stale audio from before the load */
        c140_n = ym_n = 0; ring_w = ring_r = ring_count = 0;
    }
}
