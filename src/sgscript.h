/* Scripted play for System 2 gun games, the same on the Mac (bench/sgbench.c) and the 3DS (n3ds/main.c "play"):
   0 = attract only, 1 = coin + start + aim around, 2 = also player 2, 3 = test mode, 4 = a bot that aims at sprites and
   keeps continuing, 5 = the bot for two players. Inputs go straight into m->in (the hardware's terms). */
#ifndef SGSCRIPT_H
#define SGSCRIPT_H
static unsigned rng = 1;
static unsigned rnd(void) { rng = rng * 1103515245 + 12345; return (rng >> 16) & 0x7fff; }
typedef struct { int x, y, w, h, fmt, pal, pri, cols, rows; } spr;
static int sprites(lw_machine *m, spr *o);
/* script: 0 = attract only; 1 = coin, start, aim around and fire; 2 = also player 2; 3 = test mode wander */
static int gx[2] = { 128, 128 }, gy[2] = { 128, 128 }, tx[2], ty[2];
static void script(lw_machine *m, int f, int mode)
{
    m->in.mcuc = 0xff; m->in.mcub = 0xff; m->in.mcuh = 0xff; m->in.dsw = 0xff;
    if (mode == 0) return;
    if (LW_BF) {      /* Burning Force: stick (B: L 02 D 08 U 20, H: R 80) and buttons (H: 20 shot, 08 second) */
        if (mode == 3) { m->in.dsw &= ~0x80; if (f % 50 < 4) m->in.mcub &= ~0x20; if (f % 70 > 60) m->in.mcuh &= ~0x20; return; }
        if (f >= 400 && f < 420) m->in.mcub &= ~0x80;     /* blank NVRAM: the settings screen waits for START */
        if (f < 1500 || mode == 7) return;     /* 7: attract only (after the settings screen) */
        int ph = (f - 1500) % (mode >= 4 ? 200 : 1800);
        if (ph < 5) m->in.mcuc &= ~0x20;
        if (ph >= 60 && ph < 65) m->in.mcub &= ~0x80;
        static int dir;
        if (f % 30 == 0) dir = rnd() % 9;
        int dx = dir % 3 - 1, dy = dir / 3 - 1;
        if (dx < 0) m->in.mcub &= ~0x02; if (dx > 0) m->in.mcuh &= ~0x80;
        if (dy < 0) m->in.mcub &= ~0x20; if (dy > 0) m->in.mcub &= ~0x08;
        if ((f / 4) % 3 == 0) m->in.mcuh &= ~0x20;
        if (f % 300 < 3) m->in.mcuh &= ~0x08;
        return;
    }
    if (mode == 3) { m->in.dsw &= ~0x80; if (f % 50 < 4) m->in.mcub &= ~0x80; if (f % 70 > 60) m->in.mcuh &= ~0x20; if (f % 230 < 4) m->in.mcub &= ~0x40; return; }
    int ph = f % 1800;
    if (ph >= 60 && ph < 65) m->in.mcuc &= ~0x20;
    if (mode == 2 && ph >= 80 && ph < 85) m->in.mcuc &= ~0x20;
    if (ph >= 120 && ph < 125) m->in.mcub &= ~0x80;
    if (mode == 2 && ph >= 140 && ph < 145) m->in.mcub &= ~0x40;
    if (mode >= 4) { if (f % 200 < 4) m->in.mcuc &= ~0x20; if (f % 200 >= 100 && f % 200 < 104) m->in.mcub &= ~0x80; }
    if (mode == 5) { if (f % 200 >= 20 && f % 200 < 24) m->in.mcuc &= ~0x20; if (f % 200 >= 140 && f % 200 < 144) m->in.mcub &= ~0x40; if ((f / 5) % 3 == 0) m->in.mcuh &= ~0x10; if (f % 400 < 3) m->in.mcuh &= ~0x04; }
    for (int p = 0; p < 2; p++) {
        if (f % 24 == p * 12) {     /* aim at something: a sprite that isn't the sight or the HUD */
            spr o[256]; int n = sprites(m, o), k = 0, pick[256];
            for (int i = 0; i < n; i++) if (o[i].fmt != 0x67 && o[i].fmt != 0x113 && o[i].w >= 16 && o[i].w < 160 && o[i].y > 0 && o[i].y + o[i].h < 200 && o[i].x > 0 && o[i].x + o[i].w < 288) pick[k++] = i;
            int sx, sy;
            if (k && rnd() % 5) { spr *q = &o[pick[rnd() % k]]; sx = q->x + q->w / 2; sy = q->y + q->h / 2; } else { sx = 10 + rnd() % 268; sy = 10 + rnd() % 200; }
            tx[p] = 128 + (sx - 145) * 100 / 109; ty[p] = 128 + (sy - 112) * 100 / 85;
            if (tx[p] < 0) tx[p] = 0; if (tx[p] > 255) tx[p] = 255; if (ty[p] < 0) ty[p] = 0; if (ty[p] > 255) ty[p] = 255;
        }
        gx[p] += (tx[p] - gx[p]) / 3; gy[p] += (ty[p] - gy[p]) / 3;
    }
    m->in.an[4] = gx[0]; m->in.an[6] = gy[0]; m->in.an[5] = gx[1]; m->in.an[7] = gy[1];
    if ((f / 4) % 3 == 0) m->in.mcuh &= ~0x20;
    if (mode == 2 && (f / 5) % 3 == 0) m->in.mcuh &= ~0x10;
    if (f % 300 < 3) m->in.mcuh &= ~0x08;
}
static inline s32 sg_sext(s32 v, int bits) { s32 k = 1 << (bits - 1); v &= (1 << bits) - 1; return (v ^ k) - k; }
static int sprites(lw_machine *m, spr *o)      /* the C355 list as drawn (as n3ds/video_3ds.c latches it) */
{
    if (LW_BF) {    /* Burning Force: 128 entries; fmt = tile, cols/rows = size x/y codes, w/h = drawn size */
        const u16 *ram = m->v.spriteram + (m->v.gfx_ctrl & 0xf) * 512; int n = 0;
        for (int i = 0; i < 128; i++) {
            const u16 *w = ram + i * 4; int sy = (w[0] >> 10) & 0x3f, sx = (w[3] >> 10) & 0x3f; if (!sy || !sx) continue;
            int W = (w[0] >> 9 & 1) ? 32 : 16;
            int x = (w[2] & 0x7ff) - 0x50 + 0x07, y = (0x1ff - (w[0] & 0x1ff)) - 0x50 + 0x02;
            o[n++] = (spr){ sg_sext(x, 11), sg_sext(y, 9), 2 * W * (sx + 1) / 64, sy + 1, (w[1] >> 2) & 0xfff, (w[3] >> 4) & 15, w[3] & 7, sx, sy };
        }
        return n;
    }
    const u16 *ram = m->v.spriteram, *list = ram + 0x1000, *format = ram + 0x2000; int n = 0;
    int xs = sg_sext(m->v.spr_position[1], 9) + 0x26, ys = sg_sext(m->v.spr_position[0], 9) + 0x19;
    for (int i = 0; i < 256; i++) {
        u16 which = list[i]; const u16 *e = &ram[(which & 0xff) * 8];
        u32 hs = e[4] & 0x3ff, vs = e[5] & 0x3ff; int fmt = e[0] & 0x7ff;
        if (hs && vs) {
            const u16 *f = &format[fmt * 4];
            int cols = (f[1] >> 4 & 15) ? (f[1] >> 4 & 15) : 16, rows = (f[1] & 15) ? (f[1] & 15) : 16;
            int flipx = e[4] >> 15, flipy = e[5] >> 15;
            int x = sg_sext((e[2] - xs) & 0x7ff, 11), y = sg_sext((e[3] - ys) & 0x7ff, 11);
            u32 zxm = (hs << 16) / (cols * 16), zym = (vs << 16) / (rows * 16);
            int dx = (int)(((f[2] & 0xff) * zxm + 0x8000) >> 16), dy = (int)(((f[3] & 0xff) * zym + 0x8000) >> 16);
            if (f[2] & 0x100) dx = -dx; if (f[3] & 0x100) dy = -dy;
            x += flipx ? dx : -dx; y += flipy ? dy : -dy; if (flipx) x -= hs; if (flipy) y -= vs;
            o[n++] = (spr){ x, y, (int)hs, (int)vs, fmt, e[6] & 0xfff, e[6] >> 4 & 15, cols, rows };
        }
        if (which & 0x100) break;
    }
    return n;
}
#endif
