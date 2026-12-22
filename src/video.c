/* Lucky & Wild video: C123 tilemaps, C169 ROZ, C45 road, C355 sprites, C116 palette.
 * Layer behaviour follows MAME (namco_c123tmap.cpp, namco_c169roz.cpp, namco_c45road.cpp,
 * namco_c355spr.cpp, namcos2_v.cpp; BSD-3-Clause).
 *
 * Everything is rendered straight into an output buffer at native*scale.  At scale 1 the
 * result matches the arcade pixel for pixel; at higher scales the tilemaps stay sharp
 * pixel art while the road, ROZ layer and zoomed sprites are resampled at the higher
 * resolution, which removes their stair-stepping.
 */
#include "lw.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define BLACK_PEN 0x2000

static int S = 1;              /* scale factor */
static int OW, OH;             /* output size */
static u32 *frame;             /* ARGB output */
static int last_line;          /* next native line to render */
static int threads_wanted = 1;

/* ---------------- sprites (latched at vblank) ---------------- */
typedef struct {
    s16 x, y, w, h;            /* native screen rectangle */
    u32 dx, dy;                /* 16.16 source step per native pixel */
    u16 code;
    u16 pal;                   /* color * 256 */
    u8 pri, flipx, flipy;
    s16 cx0, cx1, cy0, cy1;    /* clip (native, inclusive) */
} spr_tile;

#define MAX_TILES 8192
static spr_tile tiles[MAX_TILES];
static int ntiles;
/* per native line: list of tile indices, in draw order */
static u16 *line_tiles[LW_VIS_H];
static int line_count[LW_VIS_H], line_cap[LW_VIS_H];

static inline s32 sext(s32 v, int bits) { s32 m = 1 << (bits - 1); v &= (1 << bits) - 1; return (v ^ m) - m; }

static void add_line_tile(int line, int idx)
{
    if (line_count[line] == line_cap[line]) {
        line_cap[line] = line_cap[line] ? line_cap[line] * 2 : 64;
        line_tiles[line] = realloc(line_tiles[line], sizeof(u16) * line_cap[line]);
    }
    line_tiles[line][line_count[line]++] = (u16)idx;
}

/* sprite RAM and position registers as latched at the last vblank */
static u16 spr_latch[0x10000], spr_latch_pos[4];

int lw_hide_crosshair;

static void build_sprites(lw_machine *m)
{
    (void)m;
    const u16 *ram = spr_latch;
    const u16 *table = ram;               /* 0x0000 */
    const u16 *list = ram + 0x2000 / 2;
    const u16 *clipt = ram + 0x2400 / 2;
    const u16 *format = ram + 0x4000 / 2;
    const u16 *tilet = ram + 0x8000 / 2;
    ntiles = 0;
    memset(line_count, 0, sizeof line_count);

    int xscroll = sext(spr_latch_pos[1], 9) + 0x26;
    int yscroll = sext(spr_latch_pos[0], 9) + 0x19;

    for (int i = 0; i < 256; i++) {
        u16 which = list[i];
        int s = which & 0xff;
        const u16 *e = &table[s * 8];
        u16 palette = e[6];
        int pri = (palette >> 4) & 0xf;
        int fmt = e[0] & 0x7ff;
        /* gun crosshairs (found by moving the guns): formats 0/1 (Lucky/Wild) and the
           small 0x98-0x9b variants, always drawn with palette word 0x05d0 */
        if (lw_hide_crosshair && palette == 0x05d0 && (fmt <= 1 || (fmt >= 0x98 && fmt <= 0x9b))) {
            if (which & 0x100) break;
            continue;
        }
        u16 offset = e[1];
        int hpos = e[2], vpos = e[3];
        u16 hsize = e[4], vsize = e[5];
        hpos -= xscroll; vpos -= yscroll;
        int ce = (palette >> 8) & 0xf;
        int cx0 = clipt[ce * 4 + 0] - xscroll, cx1 = clipt[ce * 4 + 1] - xscroll;
        int cy0 = clipt[ce * 4 + 2] - yscroll, cy1 = clipt[ce * 4 + 3] - yscroll;
        hpos = sext(hpos & 0x7ff, 11);
        vpos = sext(vpos & 0x7ff, 11);
        int tile_index = format[fmt * 4 + 0];
        u16 f = format[fmt * 4 + 1];
        int dx = format[fmt * 4 + 2] & 0x1ff, dy = format[fmt * 4 + 3] & 0x1ff;
        int num_cols = (f >> 4) & 0xf, num_rows = f & 0xf;
        if (!num_cols) num_cols = 16;
        if (!num_rows) num_rows = 16;
        bool flipx = hsize & 0x8000, flipy = vsize & 0x8000;
        hsize &= 0x3ff; vsize &= 0x3ff;
        if (hsize && vsize) {
            u32 zoomx = ((u32)hsize << 16) / (num_cols * 16);
            s32 dxz = (s32)(((dx & 0xff) * zoomx + 0x8000) >> 16); if (dx & 0x100) dxz = -dxz;
            hpos += flipx ? dxz : -dxz;
            u32 zoomy = ((u32)vsize << 16) / (num_rows * 16);
            s32 dyz = (s32)(((dy & 0xff) * zoomy + 0x8000) >> 16); if (dy & 0x100) dyz = -dyz;
            vpos += flipy ? dyz : -dyz;

            u32 src_h_rem = num_rows * 16, scr_h_rem = vsize;
            int y = vpos;
            for (int row = 0; row < num_rows; row++) {
                int th = (int)(16 * scr_h_rem / src_h_rem);
                u32 zy = (scr_h_rem << 16) / src_h_rem;
                if (flipy) y -= th;
                u32 src_w_rem = num_cols * 16, scr_w_rem = hsize;
                int x = hpos;
                for (int col = 0; col < num_cols; col++) {
                    int tw = (int)(16 * scr_w_rem / src_w_rem);
                    u32 zx = (scr_w_rem << 16) / src_w_rem;
                    if (flipx) x -= tw;
                    u16 t = tilet[tile_index++ & 0x7fff];
                    if (!(t & 0x8000) && ntiles < MAX_TILES) {
                        int sw = (int)((zx * 16 + 0x8000) >> 16);
                        int sh = (int)((zy * 16 + 0x8000) >> 16);
                        if (sw > 0 && sh > 0) {
                            spr_tile *st = &tiles[ntiles];
                            st->x = (s16)x; st->y = (s16)y; st->w = (s16)sw; st->h = (s16)sh;
                            st->dx = (16u << 16) / sw; st->dy = (16u << 16) / sh;
                            st->code = (u16)(t + offset);
                            st->pal = (u16)((palette & 15) * 256);
                            st->pri = (u8)pri; st->flipx = flipx; st->flipy = flipy;
                            st->cx0 = (s16)cx0; st->cx1 = (s16)cx1; st->cy0 = (s16)cy0; st->cy1 = (s16)cy1;
                            int ly0 = y < cy0 ? cy0 : y, ly1 = y + sh - 1 > cy1 ? cy1 : y + sh - 1;
                            if (ly0 < 0) ly0 = 0;
                            if (ly1 > LW_VIS_H - 1) ly1 = LW_VIS_H - 1;
                            for (int l = ly0; l <= ly1; l++) add_line_tile(l, ntiles);
                            ntiles++;
                        }
                    }
                    if (!flipx) x += tw;
                    scr_w_rem -= tw; src_w_rem -= 16;
                }
                if (!flipy) y += th;
                scr_h_rem -= th; src_h_rem -= 16;
            }
        }
        if (which & 0x100) break;
    }
}

/* ---------------- per-line compositing ---------------- */
typedef struct {
    u16 *pen; u8 *pri; u16 *spr;
    u16 c123[6][LW_VIS_W];      /* native-resolution tilemap pens, 0xffff = transparent */
} rowbuf;

/* tilemap pens for one native line (tilemaps are pixel art: no resampling needed) */
static void c123_line(lw_machine *m, rowbuf *rb, int yn, int xn0, int xn1, u8 *layer_pri)
{
    const u16 *ctrl = m->v.c123_ctrl;
    const u8 *chr = m->rom->chr, *mask = m->rom->chrmask;
    for (int i = 0; i < 6; i++) {
        u16 c = ctrl[0x10 + i];
        layer_pri[i] = (c & 8) ? 0xff : (u8)(c & 7);
        if (c & 8) continue;
        u16 *out = rb->c123[i];
        int palbase = 0x1000 + ((ctrl[0x18 + i] & 7) << 8);
        int ty, base, cols, sx_add;
        if (i < 4) {
            static const int adj[4] = { 4, 2, 1, 0 };
            int scrollx = ctrl[i * 4 + 1] & 0x1ff, scrolly = ctrl[i * 4 + 3] & 0x1ff;
            ty = (yn + scrolly + 24) & 511;
            base = i * 0x1000; cols = 64;
            sx_add = scrollx + 44 + adj[i];
        } else {
            ty = yn; base = (i == 4 ? 0x4000 : 0x4400) + 8; cols = 36; sx_add = 0;
        }
        const u16 *vram = m->v.c123_vram + base + (ty >> 3) * cols;
        int py = ty & 7;
        for (int xn = xn0; xn <= xn1; xn++) {
            int tx = xn + sx_add;
            if (i < 4) tx &= 511;
            u16 code = vram[tx >> 3];
            int px = tx & 7;
            if (!(mask[code * 8 + py] & (0x80 >> px))) { out[xn] = 0xffff; continue; }
            /* bitswap<16>(code, 13,12,11,15,14,10..0) */
            int t = (code & 0x07ff) | (((code >> 14) & 1) << 11) | (((code >> 15) & 1) << 12)
                  | (((code >> 11) & 1) << 13) | (((code >> 12) & 1) << 14) | (((code >> 13) & 1) << 15);
            out[xn] = (u16)(palbase + chr[(t * 64 + py * 8 + px) & 0x3fffff]);
        }
    }
}

static inline int roz_pixel(lw_machine *m, u32 xpos, u32 ypos, u8 *out)
{
    int col = xpos >> 4, row = ypos >> 4;
    int ti = ((col & 0x80) << 8) | ((row & 0xff) << 7) | (col & 0x7f);
    u16 code = m->v.roz_vram[ti & 0x7fff] & 0x3fff;
    int px = xpos & 15, py = ypos & 15;
    if (!(m->rom->rozmask[code * 32 + py * 2 + (px >> 3)] & (0x80 >> (px & 7)))) return 0;
    int mangle = (code & 0x1ff) | (((code >> 12) & 1) << 9) | (((code >> 13) & 1) << 10);
    switch ((code >> 9) & 7) {
    case 0: mangle += 0x1c00; break;
    case 1: mangle |= 0x0800; break;
    default: break;
    }
    *out = m->rom->roz[((mangle & 0x3fff) * 256 + py * 16 + px) & 0x3fffff];
    return 1;
}

typedef struct {
    int wrap, size, color, priority, left, top, scanline, enabled;
    s64 startx, starty, incxx, incxy, incyx, incyy;
} roz_params;

static void roz_unpack(const u16 *src, roz_params *p)
{
    const int xoff = 36, yoff = 3;
    u16 t = src[1];
    p->wrap = !(t & 0x0800);
    p->size = 512 << ((t & 0x0300) >> 8);
    p->color = (t & 0xf) * 256;
    p->priority = (t & 0xf0) >> 4;
    s32 v;
    t = src[2]; p->left = (t & 0x7000) >> 3; v = (t & 0x8000) ? (s16)(t | 0xf000) : (t & 0x0fff); p->incxx = v;
    t = src[3]; p->top = (t & 0x7000) >> 3;  v = (t & 0x8000) ? (s16)(t | 0xf000) : (t & 0x0fff); p->incxy = v;
    t = src[4]; v = (t & 0x8000) ? (s16)(t | 0xf000) : (t & 0x0fff); p->incyx = v;
    t = src[5]; v = (t & 0x8000) ? (s16)(t | 0xf000) : (t & 0x0fff); p->incyy = v;
    p->startx = (s64)(s16)src[6] << 4;
    p->starty = (s64)(s16)src[7] << 4;
    p->startx += xoff * p->incxx + yoff * p->incyx;
    p->starty += xoff * p->incxy + yoff * p->incyy;
    p->startx <<= 8; p->starty <<= 8;
    p->incxx <<= 8; p->incxy <<= 8; p->incyx <<= 8; p->incyy <<= 8;
}

/* 16 extra fraction bits so stepping by inc/S stays exact enough at any scale */
#define FX 16
static void draw_roz_row(lw_machine *m, rowbuf *rb, int Y, const roz_params *p, int prival, int clx0, int clx1)
{
    s64 bx = p->startx * S + (p->scanline ? (s64)(Y % S) * p->incyx : (s64)Y * p->incyx);
    s64 by = p->starty * S + (p->scanline ? (s64)(Y % S) * p->incyy : (s64)Y * p->incyy);
    s64 cx = ((bx + (s64)clx0 * p->incxx) << FX) / S;
    s64 cy = ((by + (s64)clx0 * p->incxy) << FX) / S;
    s64 sxx = (p->incxx << FX) / S, sxy = (p->incxy << FX) / S;
    u32 size_mask = (u32)p->size - 1;
    u16 *pen = rb->pen; u8 *pri = rb->pri;
    for (int X = clx0; X <= clx1; X++, cx += sxx, cy += sxy) {
        s32 ix = (s32)(cx >> (FX + 16)), iy = (s32)(cy >> (FX + 16));
        u32 xpos, ypos;
        if (p->wrap) {
            if (p->scanline) { xpos = (u32)ix & 0xfff; ypos = (u32)iy & 0xfff; }
            else { xpos = (((u32)ix & size_mask) + p->left) & 0xfff; ypos = (((u32)iy & size_mask) + p->top) & 0xfff; }
        } else {
            u32 wx = (u32)ix & 0xfff, wy = (u32)iy & 0xfff;
            u32 x1 = p->left + p->size, y1 = p->top + p->size;
            bool inx = x1 <= 0x1000 ? (wx >= (u32)p->left && wx < x1) : (wx >= (u32)p->left || wx < x1 - 0x1000);
            bool iny = y1 <= 0x1000 ? (wy >= (u32)p->top && wy < y1) : (wy >= (u32)p->top || wy < y1 - 0x1000);
            if (!inx || !iny) continue;
            xpos = wx; ypos = wy;
        }
        u8 pix;
        if (roz_pixel(m, xpos, ypos, &pix)) { pen[X] = (u16)(pix + p->color); pri[X] = (u8)prival; }
    }
}

static void roz_line_params(lw_machine *m, int yn, roz_params out[2])
{
    bool scanline_mode = m->v.roz_ctrl[0] == 0x8000;
    for (int which = 1; which >= 0; which--) {
        roz_params *p = &out[which];
        p->enabled = 0;
        const u16 *src = &m->v.roz_ctrl[which * 8];
        if (src[1] & 0x8000) continue;
        if (which == 1 && scanline_mode) {
            int offs = (yn >> 3) * 0x100 + (yn & 7) * 0x10 + 0xe080;
            const u16 *ls = &m->v.roz_vram[(offs / 2) & 0x7fff];
            if (ls[1] & 0x8000) continue;
            roz_unpack(ls, p); p->scanline = 1;
        } else { roz_unpack(src, p); p->scanline = 0; }
        p->enabled = 1;
    }
}

typedef struct { int enabled, pri, sx0, numpixels; u32 sourcey, dsourcex; } road_line;

static void road_line_params(lw_machine *m, int yn, road_line *r)
{
    const u16 *line = &m->v.road[0xfd00];
    r->enabled = 0;
    int screenx = line[yn + 15];
    u32 zoomx = line[0x200 + yn + 15] & 0x3ff;
    if (!zoomx) return;
    u32 dsourcex = (1024u << 16) / zoomx;
    if (!dsourcex) return;
    r->pri = (screenx & 0xf000) >> 12;
    r->sourcey = (line[0x100 + yn + 15] + line[0x1ff]) & 8191;
    r->dsourcex = dsourcex;
    r->sx0 = sext(screenx & 0xfff, 12) - 72;
    r->numpixels = (int)((44u * 16 << 16) / dsourcex);
    r->enabled = 1;
}

static void draw_road_row(lw_machine *m, rowbuf *rb, const road_line *r, int clx0, int clx1)
{
    int X0 = r->sx0 * S, X1 = (r->sx0 + r->numpixels) * S - 1;
    if (X0 < clx0) X0 = clx0;
    if (X1 > clx1) X1 = clx1;
    if (X0 > X1) return;
    const u16 *tmap = m->v.road + ((r->sourcey >> 4) & 511) * 64;
    const u16 *tiles = m->v.road + 0x8000 + (r->sourcey & 15) * 2;
    const u8 *clut = m->rom->roadclut;
    s64 acc = ((s64)(X0 - r->sx0 * S) * r->dsourcex << 8) / S, step = ((s64)r->dsourcex << 8) / S;
    for (int X = X0; X <= X1; X++, acc += step) {
        u32 sx = (u32)(acc >> 24) & 1023;
        u16 te = tmap[sx >> 4];
        u16 w = tiles[(te & 0x3ff) * 32 + ((sx & 15) >> 3)];
        int b = 7 - (sx & 7);
        int pix = (((w >> (8 + b)) & 1) << 1) | ((w >> b) & 1);
        rb->pen[X] = (u16)(0xf00 | clut[((te >> 10) * 4 + pix) & 0xff]);
        rb->pri[X] = (u8)r->pri;
    }
}

static void draw_sprites_row(lw_machine *m, rowbuf *rb, int Y, int clx0, int clx1)
{
    int yn = Y / S;
    u16 *spr = rb->spr;
    for (int X = clx0; X <= clx1; X++) spr[X] = 0xffff;
    int n = line_count[yn];
    if (!n) return;
    const u8 *gfx = m->rom->spr;
    for (int k = 0; k < n; k++) {
        const spr_tile *t = &tiles[line_tiles[yn][k]];
        s64 oy = (s64)Y - (s64)t->y * S;
        if (oy < 0 || oy >= (s64)t->h * S) continue;
        if (yn < t->cy0 || yn > t->cy1) continue;
        int srow = (int)((oy * t->dy / S) >> 16);
        if (t->flipy) srow = 15 - srow;
        if (srow < 0 || srow > 15) continue;
        const u8 *src = gfx + ((u32)(t->code & 0x3fff) * 256) + srow * 16;
        int X0 = t->x * S, X1 = (t->x + t->w) * S - 1;
        int cl0 = t->cx0 * S, cl1 = (t->cx1 + 1) * S - 1;
        if (X0 < cl0) X0 = cl0;
        if (X1 > cl1) X1 = cl1;
        if (X0 < clx0) X0 = clx0;
        if (X1 > clx1) X1 = clx1;
        if (X0 > X1) continue;
        u16 col = (u16)((t->pri << 12) | t->pal);
        s64 acc = ((s64)(X0 - t->x * S) * t->dx << 8) / S, step = ((s64)t->dx << 8) / S;
        if (!t->flipx) {
            for (int X = X0; X <= X1; X++, acc += step) {
                u8 c = src[(acc >> 24) & 15];
                if (c != 0xff) spr[X] = (u16)(col + c) | (u16)(t->pri << 12);
            }
        } else {
            for (int X = X0; X <= X1; X++, acc += step) {
                u8 c = src[15 - ((acc >> 24) & 15)];
                if (c != 0xff) spr[X] = (u16)(col + c) | (u16)(t->pri << 12);
            }
        }
    }
}

static u32 palette_rgb[0x2001];

/* draw order item */
typedef struct { u8 kind, idx, pri; } layer_item;  /* kind 0 c123, 1 road, 2 roz */


/* ---------------- Burning Force: standard System 2 video (MAME namcos2_sprite.cpp, namcos2_roz.cpp) ---------------- */
typedef struct { int sx, sy, sizex, sizey, w, flipx, pri; u16 lutbank, pal; const u8 *gfx; } bf_sprite;
static bf_sprite bf_spr[128];
static int bf_nspr;

/* sprites as the hardware sees them right now (MAME draws them at every partial update) */
static void bf_build_sprites(lw_machine *m)
{
    const u16 *ram = m->v.spriteram + (m->v.gfx_ctrl & 0xf) * 512;
    bf_nspr = 0;
    for (int i = 0; i < 128; i++) {
        const u16 *w = ram + i * 4;
        int sizey = (w[0] >> 10) & 0x3f, sizex = (w[3] >> 10) & 0x3f;
        if (!sizey || !sizex) continue;
        bf_sprite *s = &bf_spr[bf_nspr++];
        u32 sprn = (w[1] >> 2) & 0xfff;
        bool is32 = (w[0] >> 9) & 1;
        s->pri = w[3] & 7;
        s->pal = (u16)(((w[3] >> 4) & 0xf) * 256);
        s->sy = (0x1ff - (w[0] & 0x1ff)) - 0x50 + 0x02;
        s->sx = (w[2] & 0x7ff) - 0x50 + 0x07;
        s->flipx = (w[1] >> 14) & 1;
        s->sizex = sizex; s->sizey = sizey;
        s->lutbank = (u16)(((w[1] >> 15) & 1 ? 0x1000 : 0) | sizey);
        s->w = is32 ? 32 : 16;
        s->gfx = m->rom->spr + (sprn % 2048) * 1024;
        if (!is32) s->gfx += (w[1] & 1 ? 16 : 0) + (w[1] & 2 ? 16 * 32 : 0);
    }
}

static void bf_sprites_row(lw_machine *m, u16 *spr, int yn, int clx0, int clx1)
{
    for (int X = clx0; X <= clx1; X++) spr[X] = 0xffff;
    const u8 *lut = m->rom->scalelut;
    for (int k = 0; k < bf_nspr; k++) {
        const bf_sprite *s = &bf_spr[k];
        int y = (yn - s->sy) & 0x1ff;
        if (y > s->sizey) continue;
        int dy = lut[s->lutbank | (y << 6)];
        if (dy > 0x1f) continue;
        if (s->w < 32) dy >>= 1;
        const u8 *src = s->gfx + dy * 32;
        int xor_ = s->flipx ? s->w - 1 : 0;
        int xx = s->sx & 0x7ff, siz = 0, offs = 0;
        u16 col = (u16)(s->pri << 12);
        for (int x = s->w << 1; x > 0; x--) {
            if (xx >= clx0 && xx <= clx1) {
                u8 c = src[(offs >> 1) ^ xor_];
                if (c != 0xff) spr[xx] = col | ((s->pal + c) & 0xfff);
            }
            offs++;
            siz += 1 + s->sizex;
            if (siz >= 0x40) { xx = (xx + (siz >> 6)) & 0x7ff; siz &= 0x3f; }
        }
    }
}

static void bf_roz_row(lw_machine *m, u16 *pen, u8 *pri, int yn, int prival, int clx0, int clx1)
{
    const u16 *c = m->v.roz_ctrl;
    s32 incxx = (s16)c[0], incxy = (s16)c[1], incyx = (s16)c[2], incyy = (s16)c[3];
    s32 startx = (s16)c[4], starty = (s16)c[5];
    u32 size = 2048; int wrap = 1;
    switch (c[7]) {
    case 0x4488: case 0x44cc: wrap = 0; break;
    case 0x44ee: wrap = 0; size = 256; break;
    }
    startx <<= 4; starty <<= 4;
    startx += 38 * incxx; starty += 38 * incxy;
    u32 sx = (u32)(startx << 8) + (u32)(clx0 * (incxx << 8)) + (u32)(yn * (incyx << 8));
    u32 sy = (u32)(starty << 8) + (u32)(clx0 * (incxy << 8)) + (u32)(yn * (incyy << 8));
    u32 dxx = (u32)(incxx << 8), dxy = (u32)(incxy << 8);
    u16 color = m->v.gfx_ctrl & 0x0f00;
    const u16 *map = m->v.road;
    const u8 *gfx = m->rom->roz;
    for (int X = clx0; X <= clx1; X++, sx += dxx, sy += dxy) {
        u32 xpos = sx >> 16, ypos = sy >> 16;
        if (wrap) { xpos &= size - 1; ypos &= size - 1; }
        else if (xpos >= size || ypos >= size) continue;
        u16 tile = map[(ypos >> 3) * 256 + (xpos >> 3)];
        u8 p = gfx[((u32)tile * 64 + (ypos & 7) * 8 + (xpos & 7)) & 0x3fffff];
        if (p == 0xff) continue;
        pen[X] = (u16)(p + color); pri[X] = (u8)prival;
    }
}

static void render_line_bf(lw_machine *m, int yn, int Y0, int Y1, rowbuf *rb)
{
    int cminx = m->v.c116_regs[0] - 0x4a, cmaxx = m->v.c116_regs[1] - 0x4a - 1;
    int cminy = m->v.c116_regs[2] - 0x21, cmaxy = m->v.c116_regs[3] - 0x21 - 1;
    if (cminx < 0) cminx = 0;
    if (cmaxx > LW_VIS_W - 1) cmaxx = LW_VIS_W - 1;
    u16 *pen = rb->pen; u8 *pri = rb->pri; u16 *spr = rb->spr;
    for (int X = 0; X < LW_VIS_W; X++) { pen[X] = BLACK_PEN; pri[X] = 0; }
    if (yn >= cminy && yn <= cmaxy && cminx <= cmaxx) {
        u8 c123_pri[6];
        c123_line(m, rb, yn, cminx, cmaxx, c123_pri);
        int rozpri = (m->v.gfx_ctrl & 0x7000) >> 12;
        for (int p = 0; p < 8; p++) {
            for (int i = 0; i < 6; i++) {
                if (c123_pri[i] != p) continue;
#ifndef __3DS__
                { static int lm = -1; if (lm < 0) lm = getenv("LMASK") ? (int)strtol(getenv("LMASK"), 0, 16) : 0x3f; if (!(lm >> i & 1)) continue; }
#endif
                const u16 *src = rb->c123[i];
                for (int X = cminx; X <= cmaxx; X++) if (src[X] != 0xffff) { pen[X] = src[X]; pri[X] = (u8)p; }
            }
            if (rozpri == p) bf_roz_row(m, pen, pri, yn, p, cminx, cmaxx);
        }
        bf_sprites_row(m, spr, yn, cminx, cmaxx);
        for (int X = cminx; X <= cmaxx; X++) {
            u16 sv = spr[X];
            if (sv == 0xffff) continue;
            int sp = sv >> 12; u16 c = sv & 0xfff;
            if (pri[X] <= sp && (c & 0xff) != 0xff) {
                if (c == 0xffe) pen[X] = (pen[X] & 0x1000) ? pen[X] | 0x800 : BLACK_PEN;
                else pen[X] = c;
                pri[X] = (u8)sp;
            }
        }
    }
    for (int Y = Y0; Y < Y1; Y++) {
        u32 *out = frame + (size_t)Y * OW;
        for (int X = 0; X < OW; X++) { u16 pn = pen[X / S]; out[X] = palette_rgb[pn >= BLACK_PEN ? BLACK_PEN : pn]; }
    }
}

static void render_line(lw_machine *m, int yn, int Y0, int Y1, rowbuf *rb)
{
    if (LW_BF) { render_line_bf(m, yn, Y0, Y1, rb); return; }
    int cminx = m->v.c116_regs[0] - 0x4a, cmaxx = m->v.c116_regs[1] - 0x4a - 1;
    int cminy = m->v.c116_regs[2] - 0x21, cmaxy = m->v.c116_regs[3] - 0x21 - 1;
    if (cminx < 0) cminx = 0;
    if (cmaxx > LW_VIS_W - 1) cmaxx = LW_VIS_W - 1;
    bool visible = yn >= cminy && yn <= cmaxy && cminx <= cmaxx;
    u32 black = palette_rgb[BLACK_PEN];
    if (!visible) {
        for (int Y = Y0; Y < Y1; Y++) { u32 *out = frame + (size_t)Y * OW; for (int X = 0; X < OW; X++) out[X] = black; }
        return;
    }
    int clx0 = cminx * S, clx1 = (cmaxx + 1) * S - 1;

    /* per-line state */
    u8 c123_pri[6];
    c123_line(m, rb, yn, cminx, cmaxx, c123_pri);
    road_line road; road_line_params(m, yn, &road);
    roz_params roz[2]; roz_line_params(m, yn, roz);

    layer_item items[16]; int ni = 0;
    for (int pri = 0; pri < 16; pri++) {
        if (LW_SG) { if (pri < 8) for (int i = 0; i < 6; i++) if (c123_pri[i] == pri) items[ni++] = (layer_item){ 0, (u8)i, (u8)pri }; continue; }
        if (!(pri & 1)) for (int i = 0; i < 6; i++) if (c123_pri[i] == pri / 2) items[ni++] = (layer_item){ 0, (u8)i, (u8)pri };
        if (road.enabled && road.pri == pri) items[ni++] = (layer_item){ 1, 0, (u8)pri };
        for (int w = 1; w >= 0; w--) if (roz[w].enabled && roz[w].priority == pri) items[ni++] = (layer_item){ 2, (u8)w, (u8)pri };
    }

    for (int Y = Y0; Y < Y1; Y++) {
        u16 *pen = rb->pen; u8 *pri = rb->pri;
        for (int X = 0; X < OW; X++) { pen[X] = BLACK_PEN; pri[X] = 0; }
        for (int k = 0; k < ni; k++) {
            layer_item *it = &items[k];
            if (it->kind == 0) {
                const u16 *src = rb->c123[it->idx];
                for (int xn = cminx; xn <= cmaxx; xn++) {
                    u16 v = src[xn];
                    if (v == 0xffff) continue;
                    int X = xn * S;
                    for (int s = 0; s < S; s++) { pen[X + s] = v; pri[X + s] = it->pri; }
                }
            } else if (it->kind == 1) draw_road_row(m, rb, &road, clx0, clx1);
            else draw_roz_row(m, rb, Y, &roz[it->idx], it->pri, clx0, clx1);
        }
        draw_sprites_row(m, rb, Y, clx0, clx1);
        u16 *spr = rb->spr;
        for (int X = clx0; X <= clx1; X++) {
            u16 s = spr[X];
            if (s == 0xffff) continue;
            int srcpri = s >> 12;
            u16 c = s & 0xfff;
            if (pri[X] <= srcpri && (c & 0xff) != 0xff) {
                if (c == 0xffe) pen[X] |= 0x800;
                else pen[X] = c;
                pri[X] = (u8)srcpri;
            }
        }
        u32 *out = frame + (size_t)Y * OW;
        for (int X = 0; X < OW; X++) { u16 pn = pen[X]; out[X] = palette_rgb[pn >= BLACK_PEN ? BLACK_PEN : pn]; }
    }
}

/* ---------------- threading ---------------- */
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

typedef struct { lw_machine *m; int y0, y1; rowbuf rb; } job_t;   /* y0..y1 native lines */
static void render_native_lines(lw_machine *m, int y0, int y1, rowbuf *rb)
{
    for (int yn = y0; yn < y1; yn++) render_line(m, yn, yn * S, (yn + 1) * S, rb);
}

#define MAX_THREADS 16
static job_t jobs[MAX_THREADS];
static int nthreads = 1;
#ifdef _WIN32
static HANDLE th[MAX_THREADS], ev_go[MAX_THREADS], ev_done[MAX_THREADS];
static volatile LONG quit_threads;
static DWORD WINAPI worker(LPVOID arg)
{
    int i = (int)(intptr_t)arg;
    for (;;) {
        WaitForSingleObject(ev_go[i], INFINITE);
        if (quit_threads) return 0;
        render_native_lines(jobs[i].m, jobs[i].y0, jobs[i].y1, &jobs[i].rb);
        SetEvent(ev_done[i]);
    }
}
#else
static pthread_t th[MAX_THREADS];
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv_go = PTHREAD_COND_INITIALIZER, cv_done = PTHREAD_COND_INITIALIZER;
static int gen, pending;
static void *worker(void *arg)
{
    int i = (int)(intptr_t)arg, seen = 0;
    for (;;) {
        pthread_mutex_lock(&mtx);
        while (gen == seen) pthread_cond_wait(&cv_go, &mtx);
        seen = gen;
        pthread_mutex_unlock(&mtx);
        render_native_lines(jobs[i].m, jobs[i].y0, jobs[i].y1, &jobs[i].rb);
        pthread_mutex_lock(&mtx);
        if (--pending == 0) pthread_cond_signal(&cv_done);
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}
#endif

static void alloc_rowbufs(void)
{
    for (int i = 0; i < MAX_THREADS; i++) {
        free(jobs[i].rb.pen); free(jobs[i].rb.pri); free(jobs[i].rb.spr);
        if (!jobs[i].rb.c123[0]) {}
        jobs[i].rb.pen = calloc(OW, sizeof(u16));
        jobs[i].rb.pri = calloc(OW, 1);
        jobs[i].rb.spr = calloc(OW, sizeof(u16));
    }
}

void lw_video_set_threads(int n)
{
    if (n < 1) n = 1;
    if (n > MAX_THREADS) n = MAX_THREADS;
    threads_wanted = n;
}

static void start_threads(void)
{
    static bool started;
    if (started) return;
    started = true;
    nthreads = threads_wanted;
    for (int i = 1; i < nthreads; i++) {
#ifdef _WIN32
        ev_go[i] = CreateEvent(NULL, FALSE, FALSE, NULL);
        ev_done[i] = CreateEvent(NULL, FALSE, FALSE, NULL);
        th[i] = CreateThread(NULL, 0, worker, (LPVOID)(intptr_t)i, 0, NULL);
#else
        pthread_create(&th[i], NULL, worker, (void *)(intptr_t)i);
#endif
    }
}

static void render_rows_parallel(lw_machine *m, int Y0, int Y1)
{
    int rows = Y1 - Y0;
    if (rows <= 0) return;
    int n = nthreads;
    if (rows < n * 2) n = rows < 2 ? 1 : rows / 2;
    if (n < 1) n = 1;
    for (int i = 0; i < n; i++) {
        jobs[i].m = m;
        jobs[i].y0 = Y0 + rows * i / n;
        jobs[i].y1 = Y0 + rows * (i + 1) / n;
    }
    if (n == 1) { render_native_lines(m, Y0, Y1, &jobs[0].rb); return; }
#ifdef _WIN32
    for (int i = 1; i < n; i++) SetEvent(ev_go[i]);
    render_native_lines(m, jobs[0].y0, jobs[0].y1, &jobs[0].rb);
    for (int i = 1; i < n; i++) WaitForSingleObject(ev_done[i], INFINITE);
#else
    /* threads 1..n-1 work; any extra threads get an empty range */
    for (int i = n; i < nthreads; i++) { jobs[i].y0 = jobs[i].y1 = 0; }
    pthread_mutex_lock(&mtx);
    pending = nthreads - 1; gen++;
    pthread_cond_broadcast(&cv_go);
    pthread_mutex_unlock(&mtx);
    render_native_lines(m, jobs[0].y0, jobs[0].y1, &jobs[0].rb);
    pthread_mutex_lock(&mtx);
    while (pending) pthread_cond_wait(&cv_done, &mtx);
    pthread_mutex_unlock(&mtx);
#endif
}

/* ---------------- GPU renderer support ----------------
 * In GPU mode the CPU only gathers what the shader needs: per-line register state
 * (captured at the same moments the CPU renderer would draw), and at vblank a copy of
 * video RAM, the palette and the sprite tile list that was live during the frame. */
#include "gpu_frame.h"
static int gpu_mode;
static lw_gpu_frame gpu_cur, gpu_done;
static bool gpu_have_frame;

void lw_video_set_gpu(int on) { gpu_mode = on; }
int lw_video_gpu(void) { return gpu_mode; }

static void gpu_capture_line(lw_machine *m, int yn)
{
    s32 *L = gpu_cur.line[yn];
    memset(L, 0, sizeof(s32) * LW_GPU_LINE_INTS);
    int cminx = m->v.c116_regs[0] - 0x4a, cmaxx = m->v.c116_regs[1] - 0x4a - 1;
    int cminy = m->v.c116_regs[2] - 0x21, cmaxy = m->v.c116_regs[3] - 0x21 - 1;
    if (cminx < 0) cminx = 0;
    if (cmaxx > LW_VIS_W - 1) cmaxx = LW_VIS_W - 1;
    bool visible = yn >= cminy && yn <= cmaxy && cminx <= cmaxx;
    L[0] = cminx; L[1] = cmaxx; L[2] = visible;
    const u16 *ctrl = m->v.c123_ctrl;
    for (int i = 0; i < 6; i++) {
        s32 *T = &L[4 + i * 4];
        u16 c = ctrl[0x10 + i];
        if (c & 8) { T[0] = 255; continue; }
        T[0] = c & 7;
        T[1] = 0x1000 + ((ctrl[0x18 + i] & 7) << 8);
        int ty, base, cols, sx_add;
        if (i < 4) {
            static const int adj[4] = { 4, 2, 1, 0 };
            ty = (yn + (ctrl[i * 4 + 3] & 0x1ff) + 24) & 511;
            base = i * 0x1000; cols = 64; sx_add = (ctrl[i * 4 + 1] & 0x1ff) + 44 + adj[i];
        } else { ty = yn; base = (i == 4 ? 0x4000 : 0x4400) + 8; cols = 36; sx_add = 0; }
        T[2] = sx_add;
        T[3] = (base + (ty >> 3) * cols) | ((ty & 7) << 16) | ((i < 4) << 20);
    }
    road_line road; road_line_params(m, yn, &road);
    s32 *R = &L[28];
    R[0] = road.enabled; R[1] = road.pri; R[2] = road.sx0; R[3] = road.numpixels;
    R[4] = (s32)road.sourcey; R[5] = (s32)road.dsourcex;
    roz_params roz[2]; roz_line_params(m, yn, roz);
    for (int w = 0; w < 2; w++) {
        s32 *Z = &L[36 + w * 16];
        roz_params *p = &roz[w];
        Z[0] = p->enabled; Z[1] = p->wrap | (p->scanline << 1); Z[2] = p->size; Z[3] = p->color;
        Z[4] = p->priority; Z[5] = p->left; Z[6] = p->top;
        Z[8] = (s32)p->startx; Z[9] = (s32)p->starty; Z[10] = (s32)p->incxx; Z[11] = (s32)p->incxy;
        Z[12] = (s32)p->incyx; Z[13] = (s32)p->incyy;
    }
}

static void gpu_vblank(lw_machine *m)
{
    /* sprite list that was drawn during this frame */
    gpu_cur.ntiles = ntiles;
    int nidx = 0;
    for (int t = 0; t < ntiles; t++) {
        const spr_tile *st = &tiles[t];
        s32 *T = gpu_cur.tiles[t];
        T[0] = st->x; T[1] = st->y; T[2] = st->w; T[3] = st->h;
        T[4] = (s32)st->dx; T[5] = (s32)st->dy; T[6] = st->code & 0x3fff; T[7] = st->pal;
        T[8] = st->pri; T[9] = st->flipx; T[10] = st->flipy; T[11] = 0;
        T[12] = st->cx0; T[13] = st->cx1; T[14] = st->cy0; T[15] = st->cy1;
    }
    for (int y = 0; y < LW_VIS_H; y++) {
        gpu_cur.line_list[y][0] = nidx;
        int n = line_count[y];
        if (nidx + n > LW_GPU_MAX_IDX) n = LW_GPU_MAX_IDX - nidx;
        for (int k = 0; k < n; k++) gpu_cur.idx[nidx++] = line_tiles[y][k];
        gpu_cur.line_list[y][1] = n;
    }
    memcpy(gpu_cur.c123_vram, m->v.c123_vram, sizeof gpu_cur.c123_vram);
    memcpy(gpu_cur.roz_vram, m->v.roz_vram, sizeof gpu_cur.roz_vram);
    memcpy(gpu_cur.road, m->v.road, sizeof gpu_cur.road);
    for (int i = 0; i < 0x2000; i++) gpu_cur.palette[i] = palette_rgb[i];
    gpu_cur.palette[0x2000] = 0xff000000u;
    gpu_done = gpu_cur;
    gpu_have_frame = true;
}

const lw_gpu_frame *lw_video_gpu_frame(void) { return gpu_have_frame ? &gpu_done : NULL; }

/* ---------------- public ---------------- */
void lw_video_init(void)
{
    lw_video_set_scale(1);
}

void lw_video_set_scale(int scale)
{
    if (scale < 1) scale = 1;
    if (scale > 10) scale = 10;
    S = scale;
    OW = LW_VIS_W * S; OH = LW_VIS_H * S;
    free(frame);
    frame = calloc((size_t)OW * OH, 4);
    alloc_rowbufs();
}

int lw_video_scale(void) { return S; }

static void update_palette(lw_machine *m)
{
    for (int i = 0; i < 0x2000; i++)
        palette_rgb[i] = 0xff000000u | (u32)m->v.pal_r[i] << 16 | (u32)m->v.pal_g[i] << 8 | m->v.pal_b[i];
    palette_rgb[BLACK_PEN] = 0xff000000u;
}

void lw_video_begin_frame(lw_machine *m)
{
    (void)m;
    last_line = 0;
    start_threads();
}

void lw_video_render_lines(lw_machine *m, int y0, int y1)
{
    (void)y0;
    if (y1 > LW_VIS_H) y1 = LW_VIS_H;
    if (y1 <= last_line) return;
    update_palette(m);
    if (LW_BF) bf_build_sprites(m);
#ifndef __3DS__
    { static int on = -1; if (on < 0) on = getenv("BANDS") ? atoi(getenv("BANDS")) : 0;
      if (on && m->frame % on == 0) { const u16 *c = m->v.roz_ctrl; printf("f%llu %3d-%3d gfx %04x roz %04x %04x %04x %04x %04x %04x %04x %04x clip %x %x %x %x\n", (unsigned long long)m->frame, last_line, y1, m->v.gfx_ctrl, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], m->v.c116_regs[0], m->v.c116_regs[1], m->v.c116_regs[2], m->v.c116_regs[3]); const u16 *t = m->v.c123_ctrl; for (int i = 0; i < 6; i++) printf("   L%d pri %d%s bank %d sx %03x sy %03x\n", i, t[0x10+i]&7, t[0x10+i]&8?"off":"", t[0x18+i]&7, i<4?t[i*4+1]&0x1ff:0, i<4?t[i*4+3]&0x1ff:0); } }
#endif
    if (gpu_mode) { for (int y = last_line; y < y1; y++) gpu_capture_line(m, y); }
    else render_rows_parallel(m, last_line, y1);
    last_line = y1;
}

void lw_video_vblank(lw_machine *m)
{
    lw_video_render_lines(m, last_line, LW_VIS_H);
    if (gpu_mode) gpu_vblank(m);
    memcpy(spr_latch, m->v.spriteram, sizeof spr_latch);
    memcpy(spr_latch_pos, m->v.spr_position, sizeof spr_latch_pos);
    build_sprites(m);
}

void lw_video_state(lw_ser *s, lw_machine *m)
{
    LW_SER(s, spr_latch); LW_SER(s, spr_latch_pos);
    if (!s->saving && !s->error) build_sprites(m);
}

const u32 *lw_video_frame(int *w, int *h) { *w = OW; *h = OH; return frame; }
