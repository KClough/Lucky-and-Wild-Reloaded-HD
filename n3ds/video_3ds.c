/* Lucky & Wild video on the New 3DS (citro3d). The same chips and the same calls as src/video.c.
 *
 * The CPU only collects register state per band of lines and keeps textures up to date:
 *   tile layers  one 512x512 texture each; a tile is redone when its map word or its colours change
 *   ROZ          pages of 256x256 out of the 2048x4096 map
 *   road         a cache of source rows (704x1 each); one quad per screen line
 *   sprites      one texture and one quad per sprite (the arcade: up to 256 tiles)
 * Stereo: every corner has a depth d, 0 = at the screen (the car's inside), 1 = infinitely far; the shader moves it
 *   by the eye's shift times d. The road has its own 1/z in each line, sprites get theirs from spr_scale.h.
 * Priorities: every layer writes its priority as depth; sprites are tested against it. */
#include "video_3ds.h"
#include "lw_shbin.h"
#include "spr_scale.h"
#include <3ds.h>
#include <citro3d.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

u64 lw_pal_dirty[32];
u32 lw_c123_dirty[0x8000 / 32], lw_roz_dirty[0x8000 / 32], lw_roadmap_dirty[512 / 32];
u8 lw_c123_any, lw_roz_any, lw_road_any;
int lw_hide_crosshair;
bool lwv_skip;
FILE *lwv_dump;
lwv_stats lwv;
bool lwv_half, lwv_notrim; float lwv_sprfill;
float lwv_slider, lwv_strength = 1;
bool lwv_sight; float lwv_sight_x, lwv_sight_y;
bool lwv_exact;      /* a game pixel to a screen pixel (two across in 2D), with a border; else stretched to 320x240 */


static inline s32 sext(s32 v, int bits) { s32 m = 1 << (bits - 1); v &= (1 << bits) - 1; return (v ^ m) - m; }

/* ---------------- textures: where texel (x, y) lives. Row 0 is stored last, so v runs downwards ---------------- */
static const u8 zx[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }, zy[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };
static inline u32 blockat(u32 bx, u32 by, u32 bw, u32 bh) { return ((bh - 1 - by) * bw + bx) * 64; }   /* in 8x8 blocks */
static void cell_order(u8 *z) { for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) z[y * 8 + x] = zx[x] + zy[7 - y]; }
static C3D_Tex sighttex; static bool sight_made;
static void make_sight(void)        /* a ring with four ticks, light with a dark edge; the same any way up */
{
    if (!C3D_TexInit(&sighttex, 32, 32, GPU_RGBA8)) return;
    C3D_TexSetFilter(&sighttex, GPU_LINEAR, GPU_LINEAR); C3D_TexSetWrap(&sighttex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    u32 *o = (u32 *)sighttex.data;
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        float dx = x - 15.5f, dy = y - 15.5f, r = sqrtf(dx * dx + dy * dy), ax = fabsf(dx), ay = fabsf(dy);
        bool ring = fabsf(r - 9.5f) < 1.1f, tick = (ax < 1.1f && ay > 4 && ay < 15) || (ay < 1.1f && ax > 4 && ax < 15);
        bool edge = fabsf(r - 9.5f) < 2.2f || (ax < 2.2f && ay > 3 && ay < 16) || (ay < 2.2f && ax > 3 && ax < 16);
        u32 c = ring || tick ? 0x60ff60ff : edge ? 0x000000c0 : 0;          /* RGBA */
        o[((3 - (y >> 3)) * 4 + (x >> 3)) * 64 + zx[x & 7] + zy[7 - (y & 7)]] = c;
    }
#ifndef MAC3DS
    GSPGPU_FlushDataCache(sighttex.data, 32 * 32 * 4);
#endif
    sight_made = true;
}
static u8 zc[64];

/* ---------------- colours ---------------- */
static u16 pal16[0x2000];           /* RGBA5551 */
static u32 pal32[0x2000];           /* RGBA8 */
static u64 changed[32]; static bool any_changed;
static void take_palette(lw_machine *m, bool all)
{
    any_changed = false;
    for (int b = 0; b < 32; b++) {
        u64 d = all ? ~0ull : lw_pal_dirty[b], c = 0; lw_pal_dirty[b] = 0; changed[b] = 0;
        if (!d) continue;
        for (int g = 0; g < 64; g++) {
            if (!(d >> g & 1)) continue;
            for (int i = b * 256 + g * 4, e = i + 4; i < e; i++) {
                u32 R = m->v.pal_r[i], G = m->v.pal_g[i], B = m->v.pal_b[i];
                u16 v = (u16)((R >> 3) << 11 | (G >> 3) << 6 | (B >> 3) << 1 | 1);
                pal32[i] = R << 24 | G << 16 | B << 8 | 255;
                if (v != pal16[i]) { pal16[i] = v; c |= 1ull << g; }
            }
        }
        changed[b] = c; any_changed |= c != 0;
    }
#ifdef MAC3DS
    { static int on = -1; if (on < 0) on = getenv("PALDBG") != NULL; if (on && any_changed) { printf("pal:"); for (int b = 0; b < 32; b++) if (changed[b]) printf(" %d:%016llx", b, (unsigned long long)changed[b]); u32 h = 0; for (int k = 0; k < 72; k++) h = h * 31 + pal16[0x1100 + k]; printf(" h %08x\n", h); if (getenv("PALDUMP")) { for (int k = 0; k < 72; k++) printf("%04x%c", pal16[0x1100 + k], k % 24 == 23 ? 10 : 32); } } }
#endif
}

/* ---------------- what a picture is made from, collected while the board runs ---------------- */
typedef struct { int enabled, pri, sx0, n; u32 sy, dsx; } road_line;
typedef struct { int y0, y1; u16 c123[0x20], roz[0x10], clip[4], gfx; } band;
static u16 bf_lsx[4][LW_VIS_H];     /* Burning Force: x scroll of the scrolling tile layers, line by line (its water) */
u32 lw_bfroz_dirty[0x10000 / 32];
static band bands[40]; static int nbands;
static road_line road[LW_VIS_H];
static int last_line;

typedef struct { s16 x, y, w, h, cx0, cx1, cy0, cy1; u8 cols, rows, pri, pal, flipx, flipy; bool cross; u16 codes, fmt; u32 hash; float zoom, d; } sprite;
#define MAXCODES 16384
static sprite latch[2][256]; static int nlatch[2]; static u16 codes[2][MAXCODES]; static int cur;   /* cur = drawn next */
static int margin;     /* pixels drawn past the picture's sides, for the eyes' shift */

/* Steel Gunner: the game's own aiming mark (format 0x00c, colours 0x0031) shows only while firing, 4 frames late and
   flickering 2 on, 2 off. The user's choice: the game's mark while it shows it; between bursts the same sprite of ours. */
static struct { u16 e1, hs, vs; } sgmark = { 0, 28, 28 }; static int sgmark_gap = 99;     /* frames since the game drew its mark */
#define SGMARK_HOLD 3       /* longer than its 2-frame flicker gap: ours never fills in the blinks */
static void latch_sprites(lw_machine *m)
{
    const u16 *ram = m->v.spriteram, *list = ram + 0x1000, *clipt = ram + 0x1200, *format = ram + 0x2000, *tilet = ram + 0x4000;
    cur ^= 1;
    int n = 0, nc = 0;
    int xs = sext(m->v.spr_position[1], 9) + 0x26, ys = sext(m->v.spr_position[0], 9) + 0x19;
    for (int i = 0; i < 256; i++) {
        u16 which = list[i]; const u16 *e = &ram[(which & 0xff) * 8];
        u16 pal = e[6]; int fmt = e[0] & 0x7ff;
        u32 hs = e[4] & 0x3ff, vs = e[5] & 0x3ff;
        bool cross = LW_SG ? (fmt == 0x67 || fmt == 0x113) && (pal & 15) == 6 : pal == 0x05d0 && (fmt <= 1 || (fmt >= 0x98 && fmt <= 0x9b));
        bool mark = lwv_sight && fmt == 0x00c && pal == 0x0031;      /* the game's mark: drawn as it is, nearest */
        if (mark && hs && vs) { sgmark.e1 = e[1]; sgmark.hs = hs; sgmark.vs = vs; sgmark_gap = 0; }
        if (hs && vs && !(cross && lw_hide_crosshair)) {
            const u16 *f = &format[fmt * 4];
            int cols = (f[1] >> 4 & 15) ? (f[1] >> 4 & 15) : 16, rows = (f[1] & 15) ? (f[1] & 15) : 16;
            sprite *s = &latch[cur][n];
            s->flipx = e[4] >> 15; s->flipy = e[5] >> 15;
            int x = sext((e[2] - xs) & 0x7ff, 11), y = sext((e[3] - ys) & 0x7ff, 11);
            u32 zxm = (hs << 16) / (cols * 16), zym = (vs << 16) / (rows * 16);
            int dx = (int)(((f[2] & 0xff) * zxm + 0x8000) >> 16), dy = (int)(((f[3] & 0xff) * zym + 0x8000) >> 16);
            if (f[2] & 0x100) dx = -dx; if (f[3] & 0x100) dy = -dy;
            x += s->flipx ? dx : -dx; y += s->flipy ? dy : -dy;
            if (s->flipx) x -= hs; if (s->flipy) y -= vs;
            s->x = x; s->y = y; s->w = hs; s->h = vs;
            const u16 *c = &clipt[(pal >> 8 & 15) * 4];
            int c0 = c[0] - xs, c1 = c[1] - xs, c2 = c[2] - ys, c3 = c[3] - ys;
            s->cx0 = c0 < 0 ? 0 : c0; s->cx1 = c1 > 287 ? 287 : c1; s->cy0 = c2 < 0 ? 0 : c2; s->cy1 = c3 > 223 ? 223 : c3;
            if (s->cx0 <= 0) s->cx0 = -margin; if (s->cx1 >= 287) s->cx1 = 287 + margin;
            if (x <= s->cx1 && x + (int)hs > s->cx0 && y <= s->cy1 && y + (int)vs > s->cy0 && nc + cols * rows <= MAXCODES) {
                u32 h = 2166136261u ^ (cols << 8 | rows << 4 | (pal & 15)); bool some = false; u16 *o = &codes[cur][nc];
                for (int k = 0; k < cols * rows; k++) {
                    u16 t = tilet[(f[0] + k) & 0x7fff]; t = t & 0x8000 ? 0xffff : (u16)((t + e[1]) & 0x3fff);
                    o[k] = t; h = (h ^ t) * 16777619u; some |= t != 0xffff;
                }
                if (some) { s->cols = cols; s->rows = rows; s->pri = pal >> 4 & 15; s->pal = pal & 15; s->codes = nc; s->hash = h; s->zoom = hs / (cols * 16.0f); s->fmt = mark ? 0xfff : fmt; if (mark) s->pri = 15; s->cross = cross; nc += cols * rows; n++; }
            }
        }
        if (which & 0x100) break;
    }
    if (sgmark_gap < 99) sgmark_gap++;
    if (lwv_sight && sgmark_gap > SGMARK_HOLD && n < 256) {        /* not firing: our sight, the game's mark centred on the aim */
        const u16 *f = &format[0x00c * 4];
        int cols = (f[1] >> 4 & 15) ? (f[1] >> 4 & 15) : 16, rows = (f[1] & 15) ? (f[1] & 15) : 16;
        if (nc + cols * rows <= MAXCODES) {
            sprite *s = &latch[cur][n]; u16 *o = &codes[cur][nc]; u32 h = 2166136261u ^ (cols << 8 | rows << 4 | 1); bool some = false;
            for (int k = 0; k < cols * rows; k++) { u16 t = tilet[(f[0] + k) & 0x7fff]; t = t & 0x8000 ? 0xffff : (u16)((t + sgmark.e1) & 0x3fff); o[k] = t; h = (h ^ t) * 16777619u; some |= t != 0xffff; }
            s->w = sgmark.hs; s->h = sgmark.vs; s->x = (int)floorf(lwv_sight_x - s->w * 0.5f + 0.5f); s->y = (int)floorf(lwv_sight_y - s->h * 0.5f + 0.5f);
            s->flipx = s->flipy = 0; s->cx0 = -margin; s->cx1 = 287 + margin; s->cy0 = 0; s->cy1 = 223;
            if (some) { s->cols = cols; s->rows = rows; s->pri = 15; s->pal = 1; s->codes = nc; s->hash = h; s->zoom = s->w / (cols * 16.0f); s->fmt = 0xfff; s->cross = false; nc += cols * rows; n++; }
        }
    }
    nlatch[cur] = n;
}

void lw_video_begin_frame(lw_machine *m) { (void)m; last_line = 0; nbands = 0; }

void lw_video_render_lines(lw_machine *m, int y0, int y1)
{
    (void)y0;
    if (y1 > LW_VIS_H) y1 = LW_VIS_H;
    if (y1 <= last_line) return;
    if (!lwv_skip) {
        band *b = &bands[nbands ? nbands - 1 : 0];
        u16 cc[0x20]; memcpy(cc, m->v.c123_ctrl, 64);
        if (LW_BF) for (int i = 0; i < 4; i++) { for (int y = last_line; y < y1; y++) bf_lsx[i][y] = cc[i * 4 + 1] & 0x1ff; cc[i * 4 + 1] = 0; }   /* line scroll: kept apart */
        if (!nbands || (nbands < 40 && (memcmp(b->c123, cc, 64) || memcmp(b->roz, m->v.roz_ctrl, 32) || memcmp(b->clip, m->v.c116_regs, 8) || b->gfx != m->v.gfx_ctrl))) {
            b = &bands[nbands++]; b->y0 = last_line;
            memcpy(b->c123, cc, 64); memcpy(b->roz, m->v.roz_ctrl, 32); memcpy(b->clip, m->v.c116_regs, 8); b->gfx = m->v.gfx_ctrl;
        }
        b->y1 = y1;
        if (LW_BF) { for (int y = last_line; y < y1; y++) road[y].enabled = 0; last_line = y1; return; }
        const u16 *line = &m->v.road[0xfd00];
        for (int y = last_line; y < y1; y++) {
            road_line *r = &road[y]; u32 z = line[0x200 + y + 15] & 0x3ff; int sx = line[y + 15];
            r->enabled = z != 0; if (!z) continue;
            r->dsx = (1024u << 16) / z; r->pri = sx >> 12; r->sy = (line[0x100 + y + 15] + line[0x1ff]) & 8191;
            r->sx0 = sext(sx & 0xfff, 12) - 72; r->n = (int)((44u * 16 << 16) / r->dsx);
        }
    }
    last_line = y1;
}

/* ---------------- drawing ---------------- */
typedef struct { float x, y, z, u, v, d; } vert;
#define MAXQ 6000
static vert *vb[2], *vp; static int nq, slot; static u16 *ib;
typedef struct { C3D_Tex *tex; int first, count; bool sprite; } batch;
static batch batches[2048]; static int nb;
static DVLB_s *dvlb; static shaderProgram_s prog; static int u_eye; static C3D_AttrInfo attr;

static float layer_d;       /* depth of what is not a sprite or a road line */
static void quad(C3D_Tex *t, bool spr, float x0, float y0, float x1, float y1, int pri, float ua, float va, float ub, float vb_, float d)
{
    if (nq >= MAXQ) { lwv.lost++; return; }
    if (!nb || batches[nb - 1].tex != t || batches[nb - 1].sprite != spr) {
        if (nb == 2048) { lwv.lost++; return; }
        batches[nb++] = (batch){ t, nq, 0, spr };
    }
    batches[nb - 1].count++; lwv.fill += (x1 - x0) * (y1 - y0) / (288 * 224); if (spr) lwv_sprfill += (x1 - x0) * (y1 - y0) / (288 * 224);
    if (lwv_exact) { x0 = x0 / 200 - 0.72f; x1 = x1 / 200 - 0.72f; y0 = 1 - (y0 + 8) / 120; y1 = 1 - (y1 + 8) / 120; }
    else { const float kx = 320.0f / 288 / 200, ky = 240.0f / 224 / 120; x0 = x0 * kx - 0.8f; x1 = x1 * kx - 0.8f; y0 = 1 - y0 * ky; y1 = 1 - y1 * ky; }
    float z = -(pri + 1) / 17.0f; vert *v = vp + nq++ * 4;
    v[0] = (vert){ x0, y0, z, ua, va, d }; v[1] = (vert){ x1, y0, z, ub, va, d };
    v[2] = (vert){ x0, y1, z, ua, vb_, d }; v[3] = (vert){ x1, y1, z, ub, vb_, d };
}
/* texture coordinates given per corner row: (ua,va)-(ub,vb) along the top, moved by (du,dv) at the bottom */
static void skewed(C3D_Tex *t, float x0, float y0, float x1, int pri, float ua, float va, float ub, float vb_, float du, float dv)
{
    int n = nq; quad(t, false, x0, y0, x1, y0 + 1, pri, ua, va, ub, vb_, layer_d); if (nq == n) return;
    vert *v = vp + n * 4; v[0].v = va; v[1].v = vb_; v[2].u = ua + du; v[2].v = va + dv; v[3].u = ub + du; v[3].v = vb_ + dv;
}

/* ---- tile layers ---- */
typedef struct { C3D_Tex tex; int bank; u64 used[4096]; u32 stale[128]; u8 solid[4096]; u8 *pens; u16 pcode[4096]; u8 pok[4096]; } tilelayer;     /* pens: a solid cell's pens in the GPU's order, to follow colour changes fast */     /* used = 0: nothing to see in the cell; solid: no holes */
static tilelayer *tl[12];     /* i + 6: the same layer in a second set of colours, made when a picture needs one */
static inline void layer_place(int i, int cell, int *bx, int *by) { if (i < 4) { *bx = cell & 63; *by = cell >> 6; } else { *bx = cell % 36; *by = cell / 36; } }
static void take_c123_dirty(void)
{
    if (!lw_c123_any) return;
    lw_c123_any = 0;
    for (int w = 0; w < 0x8000 / 32; w++) {
        u32 b = lw_c123_dirty[w]; if (!b) continue; lw_c123_dirty[w] = 0;
        while (b) {
            int o = w * 32 + __builtin_ctz(b); b &= b - 1;
            if (o < 0x4000) { for (int i = o >> 12; i < 12; i += 6) if (tl[i]) tl[i]->stale[(o & 0xfff) >> 5] |= 1u << (o & 31); }
            else for (int i = 4; i < 6; i++) { int c = o - (i == 4 ? 0x4008 : 0x4408); if (c >= 0 && c < 36 * 28) for (int k = i; k < 12; k += 6) if (tl[k]) tl[k]->stale[c >> 5] |= 1u << (c & 31); }
        }
    }
}
#ifdef MAC3DS
int dbg_real[12], dbg_all[12];
#endif
static u32 dup_gen[65536], dup_now; static u16 dup_at[65536];     /* within one refresh: a tile already made is copied, not made again */
static void decode_c123(lw_machine *m, tilelayer *L, int i, int cell)
{
    const u16 *pal = &pal16[0x1000 + (L->bank << 8)];
    u16 code = m->v.c123_vram[(i < 4 ? i * 0x1000 : i == 4 ? 0x4008 : 0x4408) + cell];
#ifdef MAC3DS
    dbg_all[i]++;
#endif
    if (dup_gen[code] == dup_now) {         /* an 8x8 block is 64 pixels in a row in the GPU's order */
        int c0 = dup_at[code], ax, ay, bx, by; layer_place(i, c0, &ax, &ay); layer_place(i, cell, &bx, &by); int h = i < 4 ? 64 : 32;
        memcpy((u16 *)L->tex.data + blockat(bx, by, 64, h), (u16 *)L->tex.data + blockat(ax, ay, 64, h), 128);
        L->used[cell] = L->used[c0]; L->solid[cell] = L->solid[c0]; lwv.cells++; return;
    }
    if (L->pens && L->pok[cell] && L->pcode[cell] == code) {      /* only its colours changed (the water's turn every frame) */
        const u8 *pe = L->pens + cell * 64; u32 *o = (u32 *)((u16 *)L->tex.data + blockat(cell & 63, cell >> 6, 64, 64));
        for (int k = 0; k < 32; k++, pe += 2) o[k] = pal[pe[0]] | (u32)pal[pe[1]] << 16;
        lwv.cells++; return;
    }
    dup_gen[code] = dup_now; dup_at[code] = (u16)cell;
#ifdef MAC3DS
    dbg_real[i]++;
#endif
    int t = (code & 0x07ff) | (code >> 14 & 1) << 11 | (code >> 15 & 1) << 12 | (code >> 11 & 1) << 13 | (code >> 12 & 1) << 14 | (code >> 13 & 1) << 15;
    const u8 *mask = &m->rom->chrmask[code * 8], *src = &m->rom->chr[(t * 64) & 0x3fffff];
    int bx, by; layer_place(i, cell, &bx, &by);
    u16 *o = (u16 *)L->tex.data + blockat(bx, by, 64, i < 4 ? 64 : 32);
    u64 used = 0; const u8 *z = zc; u8 all = 0xff;
    const u8 *s0 = src;
    for (int y = 0; y < 8; y++) { u32 k = mask[y]; all &= k; for (int x = 0; x < 8; x++, src++, z++) if (k & (0x80 >> x)) { o[*z] = pal[*src]; used |= 1ull << (*src >> 2); } else o[*z] = 0; }
    L->used[cell] = used; L->solid[cell] = all == 0xff; lwv.cells++;
    if (i < 4 && L->pens) { L->pok[cell] = all == 0xff; L->pcode[cell] = code; if (all == 0xff) { u8 *pe = L->pens + cell * 64; for (int k = 0; k < 64; k++) pe[zc[k]] = s0[k]; } }
}
static bool new_layer(int i)
{
    tilelayer *L = calloc(1, sizeof *L); if (!L) return false;
    if (!C3D_TexInit(&L->tex, 512, i % 6 < 4 ? 512 : 256, GPU_RGBA5551)) { free(L); return false; }
    if (i % 6 < 4) L->pens = malloc(4096 * 64);      /* (none: the slow way) */
    memset(L->stale, 0xff, sizeof L->stale); C3D_TexSetFilter(&L->tex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&L->tex, GPU_REPEAT, GPU_REPEAT);
    tl[i] = L; return true;
}
static u64 deadline;      /* colour changes stop being followed after this in one picture: it goes on in the next */
static void refresh_layer(lw_machine *m, tilelayer *L, int i, int bank, u64 rows)
{
    int n = i < 4 ? 4096 : 36 * 28;
    if (bank != L->bank) { L->bank = bank; memset(L->stale, 0xff, sizeof L->stale); }
    dup_now++;
    for (int w = 0; w < (n + 31) / 32; w++) {
        u32 b = L->stale[w]; if (!b) continue;
        if (i < 4 && !(rows >> (w >> 1) & 1)) continue;
        if (w * 32 + 32 > n) b &= (1u << (n & 31)) - 1;
        if (i < 4 && svcGetSystemTick() > deadline) { lwv.stale++; return; }
        L->stale[w] = 0;
        while (b) { int c = w * 32 + __builtin_ctz(b); b &= b - 1; decode_c123(m, L, i, c); }
    }
}

/* ---- ROZ pages ---- */
typedef struct { C3D_Tex tex; int key; u32 used_at; u64 used[256]; u16 stale[16]; } rozpage;      /* key = page | colour << 8 */
#define ROZPAGES 48       /* 128 KB each, made when first needed; the desert shows 42 */
static rozpage *rp[ROZPAGES]; static u32 picture; static bool remake = true;
static inline int roz_cell(int page, int c) { return (((page >> 3) * 16 + (c >> 4)) << 7) | ((page & 7) * 16 + (c & 15)); }
static void take_roz_dirty(void)
{
    if (!lw_roz_any) return;
    lw_roz_any = 0;
    for (int w = 0; w < 0x8000 / 32; w++) {
        u32 b = lw_roz_dirty[w]; if (!b) continue; lw_roz_dirty[w] = 0;
        int row = w >> 2, col = (w & 3) * 32;
        for (int h = 0; h < 2; h++, b >>= 16, col += 16) if (b & 0xffff) {
            int page = (row >> 4) * 8 + (col >> 4);
            for (int i = 0; i < ROZPAGES; i++) if (rp[i] && (rp[i]->key & 255) == page) rp[i]->stale[row & 15] |= (u16)b;
        }
    }
}
static void take_roz_dirty_bf(void)
{
    if (!lw_roz_any) return;
    lw_roz_any = 0;
    for (int w = 0; w < 0x10000 / 32; w++) {
        u32 b = lw_bfroz_dirty[w]; if (!b) continue; lw_bfroz_dirty[w] = 0;
        int row = w >> 3, page = (row >> 5) * 8 + (w & 7); u16 m16 = 0;
        for (int k = 0; k < 16; k++) if (b >> (k * 2) & 3) m16 |= 1 << k;
        for (int i = 0; i < ROZPAGES; i++) if (rp[i] && (rp[i]->key & 255) == page) rp[i]->stale[(row & 31) >> 1] |= m16;
    }
}
/* Burning Force: 2048x2048 map of 8x8 tiles, 8x8 pages; a cell of a page is 2x2 tiles, pen 0xff is clear */
static void decode_roz_bf(lw_machine *m, rozpage *p, int c)
{
    int page = p->key & 127, row = (page >> 3) * 32 + (c >> 4) * 2, col = (page & 7) * 32 + (c & 15) * 2;
    const u16 *pal = &pal16[(p->key >> 8) << 8]; u64 used = 0;
    for (int q = 0; q < 4; q++) {
        u16 tile = m->v.road[(row + (q >> 1)) * 256 + col + (q & 1)];
        const u8 *src = &m->rom->roz[((u32)tile * 64) & 0x3fffff];
        u16 *o = (u16 *)p->tex.data + blockat((c & 15) * 2 + (q & 1), (c >> 4) * 2 + (q >> 1), 32, 32); const u8 *z = zc;
        for (int i = 0; i < 64; i++, z++) { u8 v = src[i]; if (v != 0xff) { o[*z] = pal[v]; used |= 1ull << (v >> 2); } else o[*z] = 0; }
    }
    p->used[c] = used; lwv.cells += 4;
}
static void decode_roz(lw_machine *m, rozpage *p, int c)
{
    if (LW_BF) { decode_roz_bf(m, p, c); return; }
    u16 code = m->v.roz_vram[roz_cell(p->key & 127, c)] & 0x3fff; const u16 *pal = &pal16[(p->key >> 8) << 8];
    int g = (code & 0x1ff) | (code >> 12 & 1) << 9 | (code >> 13 & 1) << 10;
    switch (code >> 9 & 7) { case 0: g += 0x1c00; break; case 1: g |= 0x800; break; default: break; }
    const u8 *src = &m->rom->roz[((g & 0x3fff) * 256) & 0x3fffff], *mask = &m->rom->rozmask[code * 32]; u64 used = 0;
    for (int q = 0; q < 4; q++) {
        u16 *o = (u16 *)p->tex.data + blockat((c & 15) * 2 + (q & 1), (c >> 4) * 2 + (q >> 1), 32, 32); const u8 *z = zc;
        for (int y = 0; y < 8; y++) { const u8 *s = src + ((q >> 1) * 8 + y) * 16 + (q & 1) * 8; u32 k = mask[((q >> 1) * 8 + y) * 2 + (q & 1)];
            for (int x = 0; x < 8; x++, z++) if (k & (0x80 >> x)) { o[*z] = pal[s[x]]; used |= 1ull << (s[x] >> 2); } else o[*z] = 0; }
    }
    p->used[c] = used; lwv.cells += 4;
}
/* bring the cells of p in this part of it (in pixels) up to date: only what the picture shows is made */
static bool roz_need(lw_machine *m, rozpage *p, float u0, float v0, float u1, float v1)
{
    if (u0 > u1) { float t = u0; u0 = u1; u1 = t; } if (v0 > v1) { float t = v0; v0 = v1; v1 = t; }
    int c0 = (int)floorf((u0 - 1) / 16), c1 = (int)floorf((u1 + 1) / 16), r0 = (int)floorf((v0 - 1) / 16), r1 = (int)floorf((v1 + 1) / 16);
    if (c0 < 0) c0 = 0; if (r0 < 0) r0 = 0; if (c1 > 15) c1 = 15; if (r1 > 15) r1 = 15; if (c0 > c1) return false; bool some = false;
    u32 mask = ((2u << c1) - 1) & ~((1u << c0) - 1);
    for (int r = r0; r <= r1; r++) { u32 b = p->stale[r] & mask; p->stale[r] &= ~mask; while (b) { int x = __builtin_ctz(b); b &= b - 1; decode_roz(m, p, r * 16 + x); } for (int c = c0; c <= c1; c++) some |= p->used[r * 16 + c] != 0; }
    return some || lwv_notrim;        /* false: all of it is empty */
}
static rozpage *roz_page(lw_machine *m, int page, int colour)
{
    int key = page | colour << 8, old = -1; static rozpage *recent;
    if (recent && recent->key == key && recent->used_at == picture) return recent;
    rozpage *p = NULL;
    for (int i = 0; i < ROZPAGES && !p; i++) if (rp[i] && rp[i]->key == key) p = rp[i];
    if (!p) {
        for (int i = 0; i < ROZPAGES; i++) { if (!rp[i]) { old = i; break; } if (rp[i]->used_at != picture && (old < 0 || rp[i]->used_at < rp[old]->used_at)) old = i; }
        if (old < 0) { lwv.lost++; lwv.why = 0x2000 | colour << 8 | page; return NULL; }
        if (!rp[old]) {
            rp[old] = calloc(1, sizeof(rozpage));
            if (!rp[old] || !C3D_TexInit(&rp[old]->tex, 256, 256, GPU_RGBA5551)) { free(rp[old]); rp[old] = NULL; lwv.lost++; lwv.why = 0x3000; return NULL; }
            C3D_TexSetFilter(&rp[old]->tex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&rp[old]->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        }
        p = rp[old]; p->key = key; memset(p->stale, 0xff, sizeof p->stale);
    }
    p->used_at = picture;
    return recent = p;
}
typedef struct { bool wrap, scan; int size, colour, pri, left, top; float sx, sy, xx, xy, yx, yy; } rozp;
static void roz_unpack(const u16 *s, rozp *p)
{
    int v[4]; for (int i = 0; i < 4; i++) { u16 t = s[2 + i]; v[i] = t & 0x8000 ? (s16)(t | 0xf000) : t & 0xfff; }
    p->wrap = !(s[1] & 0x800); p->size = 512 << (s[1] >> 8 & 3); p->colour = s[1] & 15; p->pri = s[1] >> 4 & 15;
    p->left = (s[2] & 0x7000) >> 3; p->top = (s[3] & 0x7000) >> 3;
    p->sx = (((s16)s[6] * 16) + 36 * v[0] + 3 * v[2]) / 256.0f; p->sy = (((s16)s[7] * 16) + 36 * v[1] + 3 * v[3]) / 256.0f;
    p->xx = v[0] / 256.0f; p->xy = v[1] / 256.0f; p->yx = v[2] / 256.0f; p->yy = v[3] / 256.0f;
}
/* the page of the map behind unwrapped page (px, py), or -1 */
static void roz_unpack_bf(const u16 *c, u16 gfx, rozp *p)
{
    int v[4]; for (int i = 0; i < 4; i++) v[i] = (s16)c[i];
    p->wrap = true; p->size = 2048;
    if (c[7] == 0x4488 || c[7] == 0x44cc) p->wrap = false; else if (c[7] == 0x44ee) { p->wrap = false; p->size = 256; }
    p->colour = gfx >> 8 & 15; p->pri = gfx >> 12 & 7; p->left = p->top = 0; p->scan = false;
    p->sx = ((s16)c[4] * 16 + 38 * v[0]) / 256.0f; p->sy = ((s16)c[5] * 16 + 38 * v[1]) / 256.0f;
    p->xx = v[0] / 256.0f; p->xy = v[1] / 256.0f; p->yx = v[2] / 256.0f; p->yy = v[3] / 256.0f;
}
static int roz_find(const rozp *p, int px, int py)
{
    if (LW_BF) { int n = p->size / 256; if (p->wrap) { px &= n - 1; py &= n - 1; } else if (px < 0 || py < 0 || px >= n || py >= n) return -1; return py * 8 + px; }
    if (p->wrap && !p->scan) { int k = p->size / 256 - 1; px = (px & k) + p->left / 256; py = (py & k) + p->top / 256; }
    px &= 15; py &= 15;
    if (!p->wrap) { int n = p->size / 256; if (((px - p->left / 256) & 15) >= n || ((py - p->top / 256) & 15) >= n) return -1; }
    return py * 8 + (px & 7);
}
static void draw_roz(lw_machine *m, const rozp *p, int y0, int y1, int yo, int cx0, int cx1)   /* line y uses p at y - yo */
{
    if (p->xy == 0 && p->yx == 0 && p->xx > 0 && p->yy > 0 && !p->scan) {
        float v0 = p->sy + (y0 - yo) * p->yy, v1 = p->sy + (y1 - yo) * p->yy, u0 = p->sx + cx0 * p->xx, u1 = p->sx + cx1 * p->xx;
        for (float v = v0; v < v1;) {
            int py = (int)floorf(v / 256); float ve = (py + 1) * 256.0f; if (ve > v1) ve = v1;
            for (float u = u0; u < u1;) {
                int px = (int)floorf(u / 256); float ue = (px + 1) * 256.0f; if (ue > u1) ue = u1;
                int k = roz_find(p, px, py); rozpage *g = k < 0 ? NULL : roz_page(m, k, p->colour);
                if (g && roz_need(m, g, u - px * 256, v - py * 256, ue - px * 256, ve - py * 256)) quad(&g->tex, false, (u - p->sx) / p->xx, (v - p->sy) / p->yy + yo, (ue - p->sx) / p->xx, (ve - p->sy) / p->yy + yo, p->pri, u / 256 - px, v / 256 - py, ue / 256 - px, ve / 256 - py, layer_d);
                u = ue;
            }
            v = ve;
        }
        return;
    }
    for (int y = y0; y < y1; y++) {
        float su = p->sx + (y - yo) * p->yx, sv = p->sy + (y - yo) * p->yy, x = cx0;
        for (int guard = 0; x < cx1 && guard < 64; guard++) {
            float u = su + x * p->xx, v = sv + x * p->xy, uh = u + p->xx * 0.01f + p->yx * 0.5f, vh = v + p->xy * 0.01f + p->yy * 0.5f; /* page by the line's middle */
            int px = (int)floorf(uh / 256), py = (int)floorf(vh / 256); float e = cx1;
            if (p->xx) { float t = x + ((p->xx > 0 ? px + 1 : px) * 256.0f - (uh - p->xx * 0.01f)) / p->xx; if (t < e) e = t; }
            if (p->xy) { float t = x + ((p->xy > 0 ? py + 1 : py) * 256.0f - (vh - p->xy * 0.01f)) / p->xy; if (t < e) e = t; }
            if (e < x + 0.02f) e = x + 0.02f;
            int k = roz_find(p, px, py); rozpage *g = k < 0 ? NULL : roz_page(m, k, p->colour);
            if (g) {
                float a0 = u - px * 256, a1 = su + e * p->xx - px * 256, b0 = v - py * 256, b1 = sv + e * p->xy - py * 256;
                float al = a0 < a1 ? a0 : a1, ah = a0 < a1 ? a1 : a0, bl = b0 < b1 ? b0 : b1, bh = b0 < b1 ? b1 : b0;
                if (p->yx < 0) al += p->yx; else ah += p->yx; if (p->yy < 0) bl += p->yy; else bh += p->yy;
                if (!roz_need(m, g, al, bl, ah, bh)) g = NULL;
            }
            if (g) skewed(&g->tex, x, y, e, p->pri, u / 256 - px, v / 256 - py, (su + e * p->xx) / 256 - px, (sv + e * p->xy) / 256 - py, p->yx / 256, p->yy / 256);
            x = e;
        }
    }
}

/* ---- layers, without their empty and hidden cells ---- */
typedef struct { tilelayer *L; int key, pri, x0, x1, y0, y1, sx, sy, layer, adj; bool far, wide, lines; float d; } layerpart;       /* key orders what is drawn: priority, then turn */
static u8 cover[2][28][36];        /* the highest key of a solid cell there: [0] at the screen, [1] infinitely far */
static u8 roadcover[224];
static inline int cell_at(const layerpart *q, int x, int y) { return q->wide ? (((y + q->sy) & 511) >> 3) * 64 + (((x + q->sx) & 511) >> 3) : (y >> 3) * 36 + (x >> 3); }
static void covers(const layerpart *q)
{
    for (int r = (q->y0 + 7) / 8; r * 8 + 8 <= q->y1; r++) for (int c = (q->x0 < 0 ? 0 : q->x0 + 7) / 8; c < 36 && c * 8 + 8 <= q->x1; c++) {
        const u8 *o = q->L->solid; int x = c * 8, y = r * 8;
        if (o[cell_at(q, x, y)] && o[cell_at(q, x + 7, y)] && o[cell_at(q, x, y + 7)] && o[cell_at(q, x + 7, y + 7)] && cover[q->far][r][c] < q->key) cover[q->far][r][c] = q->key;
    }
}
/* is this box, moved by up to pad to the sides, all behind solid cells? */
static bool hidden(int g, int x0, int y0, int x1, int y1, int key, int pad)
{
    if (lwv_notrim) return false;
    x0 -= pad; x1 += pad; if (x0 < 0) x0 = 0; if (x1 > 288) x1 = 288; if (x0 >= x1) return false;
    for (int r = y0 >> 3; r <= (y1 - 1) >> 3; r++) for (int c = x0 >> 3; c <= (x1 - 1) >> 3; c++) if (cover[g][r][c] <= key) return false;
    return true;
}
static bool row_hidden(int y, int key) { return hidden(0, 0, y, 288, y + 1, key, 0); }
typedef struct { s16 a, b; } run;
static void put_runs(const layerpart *q, const run *r, int n, int y0, int y1)
{
    float vh = q->wide ? 512 : 256;
    for (int i = 0; i < n; i++) quad(&q->L->tex, false, r[i].a, y0, r[i].b, y1, q->pri, (r[i].a + q->sx) / 512.0f, (y0 + q->sy) / vh, (r[i].b + q->sx) / 512.0f, (y1 + q->sy) / vh, q->d);
}
static void draw_layer(const layerpart *q)
{
    run now[48], was[48]; int nwas = 0, from = q->y0, end = q->y0;
    for (int y = q->y0; y < q->y1;) {
        int e = y + 8 - ((y + q->sy) & 7), n = 0; if (e > q->y1) e = q->y1;
        int ya = y, yb = e; while (ya < yb && roadcover[ya] > q->key) ya++; while (yb > ya && roadcover[yb - 1] > q->key) yb--;
        if (ya < yb) for (int x = q->x0; x < q->x1;) {
            int xe = x + 8 - ((x + q->sx) & 7); if (xe > q->x1) xe = q->x1;
            bool on = (lwv_notrim || q->L->used[cell_at(q, x < 0 && !q->wide ? 0 : x, y)]) && !hidden(0, x, ya, xe, yb, q->key, q->far ? margin : 0) && !(q->far && x >= 0 && xe <= 288 && hidden(1, x, ya, xe, yb, q->key, LW_SG ? 2 : 0));
            if (on) { if (n && now[n - 1].b == x) now[n - 1].b = xe; else if (n < 48) now[n++] = (run){ x, xe }; else now[n - 1].b = xe; }
            x = xe;
        }
        if (n != nwas || ya != end || memcmp(now, was, n * sizeof *now)) { put_runs(q, was, nwas, from, end); from = ya; memcpy(was, now, n * sizeof *now); nwas = n; }
        end = yb; y = e;
    }
    put_runs(q, was, nwas, from, end);
}

/* ---- road rows ---- */
#define ROWS 512
static C3D_Tex roadtex; static s16 row_slot[8192]; static s16 slot_row[ROWS]; static u32 slot_used[ROWS]; static int slot_next;
static u64 roadpens;
static void take_road_dirty(void)
{
    if (any_changed && (changed[15] & roadpens)) lw_road_any |= 2;
    if (!lw_road_any) return;
    if (lw_road_any & 2) for (int i = 0; i < ROWS; i++) { if (slot_row[i] >= 0) row_slot[slot_row[i]] = -1; slot_row[i] = -1; }
    else for (int r = 0; r < 512; r++) if (lw_roadmap_dirty[r >> 5] >> (r & 31) & 1)
        for (int y = r * 16; y < r * 16 + 16; y++) if (row_slot[y] >= 0) { slot_row[row_slot[y]] = -1; row_slot[y] = -1; }
    memset(lw_roadmap_dirty, 0, sizeof lw_roadmap_dirty); lw_road_any = 0;
}
static int road_row(lw_machine *m, int sy)
{
    int s = row_slot[sy];
    if (s >= 0) { slot_used[s] = picture; return s; }
    do { s = slot_next; slot_next = (slot_next + 1) % ROWS; } while (slot_used[s] == picture && slot_row[s] >= 0);
    if (slot_row[s] >= 0) row_slot[slot_row[s]] = -1;
    slot_row[s] = sy; row_slot[sy] = s; slot_used[s] = picture; lwv.roadrows++;
    const u16 *map = m->v.road + ((sy >> 4) & 511) * 64, *tiles = m->v.road + 0x8000 + (sy & 15) * 2; const u8 *clut = m->rom->roadclut;
    u16 *o = (u16 *)roadtex.data + blockat(0, s >> 3, 128, ROWS / 8) + zy[7 - (s & 7)];
    for (int c = 0; c < 44; c++) {
        u16 te = map[c]; const u16 *t = tiles + (te & 0x3ff) * 32; const u8 *cl = &clut[(te >> 10) * 4]; u16 k[4];
        for (int i = 0; i < 4; i++) k[i] = pal16[0xf00 | cl[i]];
        for (int h = 0; h < 2; h++, o += 64) { u32 w = t[h]; for (int x = 0; x < 8; x++) { int b = 7 - x; o[zx[x]] = k[(w >> (8 + b) & 1) << 1 | (w >> b & 1)]; } }
    }
    return s;
}

/* ---- sprites ---- */
typedef struct { bool on; C3D_Tex tex; u32 hash; u32 used_at; u64 pens; int bytes, pal; bool stale; } sprtex;
#define SPRTEX 512
#define SPRBYTES (15 * 1024 * 1024)
static sprtex st[SPRTEX]; static int sprbytes;
static int pot(int n) { int p = 8; while (p < n) p *= 2; return p; }
static void decode_sprite(lw_machine *m, sprtex *t, const sprite *s, const u16 *code)
{
    const int bw = t->tex.width / 8, bh = t->tex.height / 8; const bool deep = t->tex.fmt == GPU_RGBA8; u64 pens = 0;
    u16 pl[256]; u32 pd[256];
    if (deep) { memcpy(pd, &pal32[t->pal << 8], 1024); pd[255] = 0; pd[254] = 128; }   /* pen 0xfe of bank 15 is the shadow */
    else { memcpy(pl, &pal16[t->pal << 8], 512); pl[255] = 0; }
    for (int by = 0; by < s->rows * 2; by++) for (int bx = 0; bx < s->cols * 2; bx++) {
        int c = code[(by >> 1) * s->cols + (bx >> 1)]; u32 at = blockat(bx, by, bw, bh); const u8 *z = zc;
        if (c == 0xffff) { if (deep) memset((u32 *)t->tex.data + at, 0, 256); else memset((u16 *)t->tex.data + at, 0, 128); continue; }
        const u8 *src = &m->rom->spr[c * 256 + (by & 1) * 128 + (bx & 1) * 8];
        if (deep) { u32 *o = (u32 *)t->tex.data + at; for (int y = 0; y < 8; y++, src += 16) for (int x = 0; x < 8; x++, z++) { o[*z] = pd[src[x]]; pens |= 1ull << (src[x] >> 2); } }
        else { u16 *o = (u16 *)t->tex.data + at; for (int y = 0; y < 8; y++, src += 16) for (int x = 0; x < 8; x++, z++) { o[*z] = pl[src[x]]; pens |= 1ull << (src[x] >> 2); } }
    }
    t->pens = pens; t->stale = false;
}
static bool drop_oldest(void)
{
    int o = -1; for (int i = 0; i < SPRTEX; i++) if (st[i].on && st[i].used_at != picture && (o < 0 || st[i].used_at < st[o].used_at)) o = i;
    if (o < 0) return false;
    C3D_TexDelete(&st[o].tex); st[o].on = false; sprbytes -= st[o].bytes; lwv.evicted++; return true;
}
static sprtex *sprite_texture(lw_machine *m, const sprite *s, const u16 *code)
{
    int freeat = -1; sprtex *t = NULL;
    for (int k = 0, i = s->hash % SPRTEX; k < SPRTEX; k++, i = (i + 1) % SPRTEX) { if (st[i].on && st[i].hash == s->hash) { t = &st[i]; break; } if (!st[i].on && freeat < 0) freeat = i; }
    if (!t) {
        if (freeat < 0) { if (!drop_oldest()) { lwv.lost++; return NULL; } for (freeat = 0; st[freeat].on; freeat++) ; }
        t = &st[freeat]; int w = pot(s->cols * 16), h = pot(s->rows * 16); bool deep = s->pal == 15; t->bytes = w * h * (deep ? 4 : 2);
        while (sprbytes + t->bytes > SPRBYTES || !C3D_TexInit(&t->tex, w, h, deep ? GPU_RGBA8 : GPU_RGBA5551)) if (!drop_oldest()) { lwv.lost++; return NULL; }
        C3D_TexSetFilter(&t->tex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        t->on = true; t->hash = s->hash; t->pal = s->pal; sprbytes += t->bytes; lwv.built++;
        decode_sprite(m, t, s, code);
    } else if (t->stale) { if (svcGetSystemTick() < deadline) { decode_sprite(m, t, s, code); lwv.built++; } else lwv.stale++; }
    t->used_at = picture;
    return t;
}
/* which 8x8 quarters of each 16x16 sprite tile are all transparent (pen 0xff): bit q = quarter q */
static u8 *sprempty;
static void sprite_empties(lw_machine *m)
{
    sprempty = malloc(0x4000);
    for (int c = 0; c < 0x4000; c++) {
        u8 e = 0; const u8 *t = &m->rom->spr[c * 256];
        for (int q = 0; q < 4; q++) { bool all = true; for (int y = 0; y < 8 && all; y++) for (int x = 0; x < 8; x++) if (t[((q >> 1) * 8 + y) * 16 + (q & 1) * 8 + x] != 0xff) { all = false; break; } e |= all << q; }
        sprempty[c] = e;
    }
}
/* part [a0,a1) x [b0,b1) of the sprite's art, in texels, clipped to the window */
static void sprite_part(const sprite *s, sprtex *t, float a0, float a1, float b0, float b1, int cx0, int cx1, int cy0, int cy1)
{
    float zx = s->w / (s->cols * 16.0f), zy = s->h / (s->rows * 16.0f), x0, x1, y0, y1;
    if (!s->flipx) { x0 = s->x + a0 * zx; x1 = s->x + a1 * zx; } else { x0 = s->x + s->w - a1 * zx; x1 = s->x + s->w - a0 * zx; }
    if (!s->flipy) { y0 = s->y + b0 * zy; y1 = s->y + b1 * zy; } else { y0 = s->y + s->h - b1 * zy; y1 = s->y + s->h - b0 * zy; }
    if (x0 >= cx1 || x1 <= cx0 || y0 >= cy1 || y1 <= cy0) return;
    float ua = a0 / t->tex.width, ub = a1 / t->tex.width, va = b0 / t->tex.height, vb_ = b1 / t->tex.height;
    if (s->flipx) { float q = ua; ua = ub; ub = q; } if (s->flipy) { float q = va; va = vb_; vb_ = q; }
    float du = (ub - ua) / (x1 - x0), dv = (vb_ - va) / (y1 - y0);
    if (x0 < cx0) { ua += (cx0 - x0) * du; x0 = cx0; } if (x1 > cx1) { ub -= (x1 - cx1) * du; x1 = cx1; }
    if (y0 < cy0) { va += (cy0 - y0) * dv; y0 = cy0; } if (y1 > cy1) { vb_ -= (y1 - cy1) * dv; y1 = cy1; }
    quad(&t->tex, true, x0, y0, x1, y1, s->pri, ua, va, ub, vb_, s->d);
}
static void draw_sprite(lw_machine *m, const sprite *s, const u16 *code, int cx0, int cx1, int cy0, int cy1)
{
    if (s->cx0 > cx0) cx0 = s->cx0; if (s->cx1 + 1 < cx1) cx1 = s->cx1 + 1; if (s->cy0 > cy0) cy0 = s->cy0; if (s->cy1 + 1 < cy1) cy1 = s->cy1 + 1;
    { int y = s->y + s->h; if (y < cy1) cy1 = y; while (cy1 > cy0 && cy1 <= 224 && row_hidden(cy1 - 1, s->pri * 16 + 15)) cy1 = (cy1 - 1) & ~7; if (cy1 <= cy0) return; }
    float x0 = s->x, x1 = s->x + s->w, y0 = s->y, y1 = s->y + s->h;
    if (x0 >= cx1 || x1 <= cx0 || y0 >= cy1 || y1 <= cy0) return;
    sprtex *t = sprite_texture(m, s, code); if (!t) return;
    lwv.sprites++;
    if (lwv_notrim) { sprite_part(s, t, 0, s->cols * 16, 0, s->rows * 16, cx0, cx1, cy0, cy1); return; }
    /* only the 8x8 cells with something in them: runs along each row, rows with the same runs joined */
    if (!sprempty) sprite_empties(m);
    const int W = s->cols * 2, H = s->rows * 2; run now[32], was[32]; int nwas = 0, from = 0;
    for (int r = 0; r <= H; r++) {
        int n = 0;
        if (r < H) for (int c = 0; c < W; c++) {
            u16 k = code[(r >> 1) * s->cols + (c >> 1)];
            bool on = k != 0xffff && !(sprempty[k & 0x3fff] >> ((r & 1) * 2 + (c & 1)) & 1);
            if (on) { if (n && now[n - 1].b == c) now[n - 1].b = c + 1; else if (n < 32) now[n++] = (run){ c, c + 1 }; else now[n - 1].b = c + 1; }
        }
        if (r == H || n != nwas || memcmp(now, was, n * sizeof *now)) {
            for (int i = 0; i < nwas; i++) sprite_part(s, t, was[i].a * 8, was[i].b * 8, from * 8, r * 8, cx0, cx1, cy0, cy1);
            from = r; memcpy(was, now, n * sizeof *now); nwas = n;
        }
    }
}

/* ---- depth ---- */
static float depth(float s) { return s >= 1 ? 0 : s <= 0 ? 1 : 1 - s; }     /* s = 1/z, 1 where the road meets the dashboard */
static void sprite_depths(sprite *q, int n, bool drive)
{
    static float cross_d = 0.5f; float v[256]; int w[256], len[256], k = 0, who[256], nw = 0;
    for (int i = 0; i < n; i++) q[i].d = 0;
    if (!drive) return;
    for (int i = 0; i < n; i++) if (q[i].pri < 11) {
        if (q[i].cy1 < 60) { q[i].d = depth(q[i].zoom / 2); continue; }      /* in the mirror */
        who[nw++] = i;
    }
    /* the list runs from far to near: known sprites give 1/z, pooled where they contradict the order; others follow */
    for (int j = 0; j < nw; j++) {
        const sprite *p = &q[who[j]]; int c = spr_scale[p->fmt]; float s = c ? p->zoom * 1000 / c : -1;
        if (s < 0) for (int e = 1; e < 4 && s < 0; e++) for (int g = -1; g < 2; g += 2) {       /* a piece of the same thing */
            int o = j + g * e; if (o >= 0 && o < nw && spr_scale[q[who[o]].fmt] && fabsf(q[who[o]].zoom - p->zoom) < 0.02f * p->zoom) { s = q[who[o]].zoom * 1000 / spr_scale[q[who[o]].fmt]; break; }
        }
        if (s < 0) { if (k) len[k - 1]++; else { v[k] = -1; w[k] = 0; len[k++] = 1; } continue; }
        if (s > 1.2f) s = 1.2f;
        if (k == 1 && !w[0]) { v[0] = s; w[0] = 1; len[0]++; continue; }
        v[k] = s; w[k] = 1; len[k++] = 1;
        while (k > 1 && v[k - 2] > v[k - 1]) { v[k - 2] = (v[k - 2] * w[k - 2] + v[k - 1] * w[k - 1]) / (w[k - 2] + w[k - 1]); w[k - 2] += w[k - 1]; len[k - 2] += len[k - 1]; k--; }
    }
    for (int g = 0, j = 0; g < k; g++) for (int e = 0; e < len[g]; e++, j++) q[who[j]].d = depth(v[g] < 0 ? 0.3f : v[g]);
    /* the sight lies on what it points at, else both eyes could not see the two together */
    for (int i = 0; i < n; i++) if (q[i].cross) {
        int cx = q[i].x + q[i].w / 2, cy = q[i].y + q[i].h / 2; float d = 1; if (cy >= 0 && cy < 224 && road[cy].enabled && road[cy].pri) d = depth(65536.0f * 1024 / road[cy].dsx / 1024);
        for (int j = n - 1; j >= 0; j--) { const sprite *p = &q[j]; if (p->cross || p->pri > 12 || p->cy1 < 60) continue; int ix = p->w / 6, iy = p->h / 6; if (cx >= p->x + ix && cx < p->x + p->w - ix && cy >= p->y + iy && cy < p->y + p->h - iy) { if (p->d < d) d = p->d; break; } }
        cross_d += (d - cross_d) * 0.25f; break;
    }
    for (int i = 0; i < n; i++) if (q[i].cross) q[i].d = cross_d;
}

/* Steel Gunner: the game scales its sprites as 1/z (zoom 1 at the same distance for every art format, measured in
   bench/st*.txt), so 1/z = zoom / 2 puts zoom 2 at the screen. Scenery layers: far city 1, nearer scenery 0.85. */
#define SG_NEAR 0.85f
static float sg_layer_d(int pri) { return pri <= 1 ? 1.0f : pri < 5 ? SG_NEAR : 0; }
static void sprite_depths_sg(sprite *q, int n, bool on)
{
    static float cross_d = 0.5f;
    for (int i = 0; i < n; i++) { float d = 1 - q[i].zoom / 2; q[i].d = !on ? 0 : d < 0 ? 0 : d > SG_NEAR ? SG_NEAR : d; }
    if (!on) return;
    /* the inner ring is a sight only where the outer one is */
    for (int i = 0; i < n; i++) if (q[i].cross && q[i].fmt == 0x113) {
        bool with = false; int cx = q[i].x + q[i].w / 2, cy = q[i].y + q[i].h / 2;
        for (int j = 0; j < n && !with; j++) if (q[j].cross && q[j].fmt == 0x67 && abs(q[j].x + q[j].w / 2 - cx) < 8 && abs(q[j].y + q[j].h / 2 - cy) < 8) with = true;
        q[i].cross = with;
    }
    /* the sight lies on what it points at, else both eyes could not see the two together */
    for (int i = 0; i < n; i++) if (q[i].cross) {
        int cx = q[i].x + q[i].w / 2, cy = q[i].y + q[i].h / 2; float d = SG_NEAR;
        for (int j = n - 1; j >= 0; j--) { const sprite *p = &q[j]; if (p->cross) continue; int ix = p->w / 6, iy = p->h / 6; if (cx >= p->x + ix && cx < p->x + p->w - ix && cy >= p->y + iy && cy < p->y + p->h - iy) { d = p->d; break; } }
        cross_d += (d - cross_d) * 0.25f; break;
    }
    for (int i = 0; i < n; i++) if (q[i].cross) q[i].d = cross_d;
}

/* ---------------- Burning Force ---------------- */
/* its water is a tile layer moved line by line; things on it shrink as (y - 58) / 166 (measured: bench) */
static float bf_ground_d(float y) { float s = (y - 58) / 166.0f; return s >= 1 ? 0 : s <= 0 ? 1 : 1 - s; }
static void draw_layer_lines(const layerpart *q)
{
    for (int y = q->y0; y < q->y1; y++) {
        if (row_hidden(y, q->key)) continue;
        int sx = (bf_lsx[q->layer][y] + 44 + q->adj) & 511; float v = (float)(y + q->sy);
        quad(&q->L->tex, false, q->x0, y, q->x1, y + 1, q->pri, (q->x0 + sx) / 512.0f, v / 512, (q->x1 + sx) / 512.0f, (v + 1) / 512, q->far ? bf_ground_d(y + 0.5f) : 0);
    }
}
/* sprites: art of 32x32 (or a quarter of it), each colour of each kept in one 1024x1024 atlas of 32x32 slots */
#define BFSLOTS 1024
static C3D_Tex bfatlas; static bool bfatlas_ok;
static s16 bf_slot_of[2048 * 16]; static u16 bf_key[BFSLOTS]; static u32 bf_used[BFSLOTS]; static u64 bf_pens[BFSLOTS]; static bool bf_stale[BFSLOTS]; static int bf_hand;
typedef struct { float x0, x1, zoom, d; s16 y0, y1; u16 key; u8 w, qx, qy, flipx, flipy, pri; bool known; } bfspr;
static bfspr bfs[128]; static int nbfs;
#include "bf_scale.h"
static void bf_decode(lw_machine *m, int s)
{
    u16 key = bf_key[s]; int col = key >> 11; const u8 *src = &m->rom->spr[(key & 2047) * 1024]; const u32 *pal = &pal32[col << 8]; u64 pens = 0;
    for (int by = 0; by < 4; by++) for (int bx = 0; bx < 4; bx++) {
        u32 *o = (u32 *)bfatlas.data + blockat((s & 31) * 4 + bx, (s >> 5) * 4 + by, 128, 128); const u8 *z = zc;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++, z++) {
            u8 p = src[(by * 8 + y) * 32 + bx * 8 + x];
            o[*z] = p == 0xff ? 0 : p == 0xfe && col == 15 ? 0x00000080 : pal[p];      /* pen 0xfe of colour 15: shadow */
            pens |= 1ull << (p >> 2);
        }
    }
    bf_pens[s] = pens; bf_stale[s] = false; lwv.built++;
}
static int bf_slot(lw_machine *m, u16 key)
{
    int s = bf_slot_of[key];
    if (s < 0) {
        for (int k = 0; k < BFSLOTS && s < 0; k++) { int c = bf_hand; bf_hand = (bf_hand + 1) % BFSLOTS; if (bf_used[c] != picture) s = c; }
        if (s < 0) { lwv.lost++; return -1; }
        if (bf_key[s] != 0xffff) bf_slot_of[bf_key[s]] = -1;
        bf_key[s] = key; bf_slot_of[key] = (s16)s; bf_decode(m, s);
    } else if (bf_stale[s]) bf_decode(m, s);
    bf_used[s] = picture;
    return s;
}
static void latch_bf(lw_machine *m)
{
    const u16 *ram = m->v.spriteram + (m->v.gfx_ctrl & 0xf) * 512; nbfs = 0;
    for (int i = 0; i < 128; i++) {
        const u16 *w = ram + i * 4; int sizey = w[0] >> 10 & 0x3f, sizex = w[3] >> 10 & 0x3f; if (!sizey || !sizex) continue;
        bool is32 = w[0] >> 9 & 1; int W = is32 ? 32 : 16;
        float x0 = (w[2] & 0x7ff) - 0x50 + 0x07, x1 = x0 + W * (1 + sizex) / 32.0f; int y0 = (0x1ff - (w[0] & 0x1ff)) - 0x50 + 0x02, y1 = y0 + sizey + 1;
        if (x0 >= 288 + margin || x1 <= -margin || y0 >= 224 || y1 <= 0) continue;
        bfspr *s = &bfs[nbfs++]; int code = (w[1] >> 2 & 0xfff) % 2048;
        s->x0 = x0; s->x1 = x1; s->y0 = y0; s->y1 = y1; s->w = W; s->key = (u16)(code | (w[3] >> 4 & 15) << 11);
        s->qx = is32 ? 0 : (w[1] & 1) * 16; s->qy = is32 ? 0 : (w[1] & 2) * 8; s->flipx = w[1] >> 14 & 1; s->flipy = w[1] >> 15 & 1; s->pri = w[3] & 7;
        s->zoom = (1 + sizex) / 32.0f; s->known = bf_scale[code] != 0;
        float zs = s->known ? bf_scale[code] / 1000.0f : 1.3f;     /* zoom at the screen: measured on the water, else a middling one */
        s->d = 1 - s->zoom / zs; if (s->d < 0) s->d = 0; if (s->d > 1) s->d = 1;
    }
    /* pieces of one thing (same zoom, touching) take the depth of a piece that is known */
    for (int i = 0; i < nbfs; i++) if (!bfs[i].known) for (int j = 0; j < nbfs; j++) {
        const bfspr *a = &bfs[i], *b = &bfs[j];
        if (b->known && fabsf(a->zoom - b->zoom) < 0.001f && a->x0 <= b->x1 + 1 && b->x0 <= a->x1 + 1 && a->y0 <= b->y1 + 1 && b->y0 <= a->y1 + 1) { bfs[i].d = b->d; break; }
    }
}
static void draw_bf_sprites(lw_machine *m, int cx0, int cx1, int cy0, int cy1, bool drive)
{
    if (!bfatlas_ok) {
        if (!C3D_TexInit(&bfatlas, 1024, 1024, GPU_RGBA8)) { lwv.lost++; return; }
        C3D_TexSetFilter(&bfatlas, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&bfatlas, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        memset(bf_slot_of, 0xff, sizeof bf_slot_of); memset(bf_key, 0xff, sizeof bf_key); memset(bf_used, 0xff, sizeof bf_used); bfatlas_ok = true;
    }
    for (int i = 0; i < nbfs; i++) {
        const bfspr *s = &bfs[i];
        float x0 = s->x0, x1 = s->x1, y0 = s->y0, y1 = s->y1;
        if (x0 >= cx1 || x1 <= cx0 || y0 >= cy1 || y1 <= cy0) continue;
        int k = bf_slot(m, s->key); if (k < 0) continue;
        float ua = ((k & 31) * 32 + s->qx) / 1024.0f, ub = ua + s->w / 1024.0f, va = ((k >> 5) * 32 + s->qy) / 1024.0f, vb_ = va + s->w / 1024.0f;
        if (s->flipx) { float q = ua; ua = ub; ub = q; } if (s->flipy) { float q = va; va = vb_; vb_ = q; }
        float du = (ub - ua) / (x1 - x0), dv = (vb_ - va) / (y1 - y0);
        if (x0 < cx0) { ua += (cx0 - x0) * du; x0 = cx0; } if (x1 > cx1) { ub -= (x1 - cx1) * du; x1 = cx1; }
        if (y0 < cy0) { va += (cy0 - y0) * dv; y0 = cy0; } if (y1 > cy1) { vb_ -= (y1 - cy1) * dv; y1 = cy1; }
        quad(&bfatlas, true, x0, y0, x1, y1, s->pri, ua, va, ub, vb_, drive ? s->d : 0); lwv.sprites++;
    }
}

static void picture_of(lw_machine *m)
{
    if (!roadpens) for (int i = 0; i < 256; i++) roadpens |= 1ull << (m->rom->roadclut[i] >> 2);
    take_palette(m, remake); remake = false;
    take_c123_dirty(); if (LW_BF) take_roz_dirty_bf(); else take_roz_dirty(); take_road_dirty();
    if (any_changed) {
        for (int i = 0; i < SPRTEX; i++) if (st[i].on && (changed[st[i].pal] & st[i].pens)) st[i].stale = true;
        if (bfatlas_ok) for (int i = 0; i < BFSLOTS; i++) if (bf_key[i] != 0xffff && (changed[bf_key[i] >> 11] & bf_pens[i])) bf_stale[i] = true;
        for (int i = 0; i < 12; i++) if (tl[i]) { u64 c = changed[16 + tl[i]->bank]; if (c) for (int k = 0; k < (i % 6 < 4 ? 4096 : 1008); k++) if (tl[i]->used[k] & c) tl[i]->stale[k >> 5] |= 1u << (k & 31); }
        for (int i = 0; i < ROZPAGES; i++) if (rp[i]) { u64 c = changed[rp[i]->key >> 8]; if (c) for (int k = 0; k < 256; k++) if (rp[i]->used[k] & c) rp[i]->stale[k >> 4] |= 1u << (k & 15); }
    }
    static const u8 adj[4] = { 4, 2, 1, 0 };
    int ux0 = 288, ux1 = 0, uy0 = 224, uy1 = 0;     /* the clip window over all bands, for the sprites */
    struct { int cx0, cx1, y0, y1; } win[40];
    for (int k = 0; k < nbands; k++) {
        const band *b = &bands[k]; int x0 = b->clip[0] - 0x4a, x1 = b->clip[1] - 0x4a, y0 = b->clip[2] - 0x21, y1 = b->clip[3] - 0x21;
        if (x0 < 0) x0 = 0; if (x1 > 288) x1 = 288; if (y0 < b->y0) y0 = b->y0; if (y1 > b->y1) y1 = b->y1;
        win[k].cx0 = x0; win[k].cx1 = x1; win[k].y0 = y0; win[k].y1 = y1 > y0 && x1 > x0 ? y1 : y0;
        if (win[k].y1 > y0) { if (x0 < ux0) ux0 = x0; if (x1 > ux1) ux1 = x1; if (y0 < uy0) uy0 = y0; if (y1 > uy1) uy1 = y1; }
    }
    bool drive = false; int far0[40], far1[40]; { int n = 0; for (int y = 60; y < 224; y++) n += road[y].enabled && road[y].pri && road[y].dsx < (1024u << 16) / 60; drive = margin && (n >= 8 || LW_SG || LW_BF); }
    for (int k = 0; k < nbands; k++) { far0[k] = win[k].cx0 <= 0 && drive ? -margin : win[k].cx0; far1[k] = win[k].cx1 >= 288 && drive ? 288 + margin : win[k].cx1; }
    if (drive) { if (ux0 <= 0) ux0 = -margin; if (ux1 >= 288) ux1 = 288 + margin; }
    /* depth decides between layers; at equal depth the later one wins: tile layers, road, ROZ 1, ROZ 0 */
    static tilelayer *ofs[6][8];
    for (int i = 0; i < 6; i++) {
        u64 rows[8] = { 0 }; u32 banks = 0; tilelayer **of = ofs[i]; memset(of, 0, sizeof ofs[i]);
        for (int k = 0; k < nbands; k++) {
            const u16 *c = bands[k].c123; if ((c[0x10 + i] & 8) || win[k].y1 <= win[k].y0) continue;
            int bk = c[0x18 + i] & 7; banks |= 1u << bk;
            if (i < 4) for (int y = win[k].y0; y < win[k].y1 + 7; y += 8) { int t = ((y > win[k].y1 - 1 ? win[k].y1 - 1 : y) + (c[i * 4 + 3] & 0x1ff) + 24) & 511; rows[bk] |= 1ull << (t >> 3); }
        }
        if (!banks) continue;
        if ((banks & (banks - 1)) && !tl[i + 6]) new_layer(i + 6);
        bool taken[2] = { false, !tl[i + 6] };
        for (int pass = 0; pass < 2; pass++) for (int bk = 0; bk < 8; bk++) {      /* first those already in their colours */
            if (!(banks >> bk & 1) || of[bk]) continue;
            for (int h = 0; h < 2 && !of[bk]; h++) if (!taken[h] && (pass || tl[i + h * 6]->bank == bk)) { taken[h] = true; of[bk] = tl[i + h * 6]; }
            if (of[bk]) refresh_layer(m, of[bk], i, bk, rows[bk]); else if (pass) { of[bk] = tl[i]; lwv.lost++; lwv.why = i << 8 | banks | 0x1000; }
        }
    }
    /* what hides what, in cells of 8x8: the console's GPU has no time for pixels that are not seen */
    memset(cover, 0, sizeof cover); memset(roadcover, 0, sizeof roadcover);
    static layerpart part[6][40];
    for (int i = 0; i < 6; i++) for (int k = 0; k < nbands; k++) {
        const u16 *c = bands[k].c123; layerpart *q = &part[i][k]; q->L = NULL; if ((c[0x10 + i] & 8) || win[k].y1 <= win[k].y0) continue;
        q->L = ofs[i][c[0x18 + i] & 7]; q->pri = (c[0x10 + i] & 7) * (LW_SG || LW_BF ? 1 : 2); q->key = q->pri * 16 + i; q->far = drive && q->pri < (LW_SG || LW_BF ? 5 : 10);
        q->d = !q->far ? 0 : LW_SG ? sg_layer_d(q->pri) : 1;
        q->x0 = q->far ? far0[k] : win[k].cx0; q->x1 = q->far ? far1[k] : win[k].cx1; q->y0 = win[k].y0; q->y1 = win[k].y1;
        q->wide = i < 4; q->sx = i < 4 ? ((c[i * 4 + 1] & 0x1ff) + 44 + adj[i]) & 511 : 0; q->sy = i < 4 ? ((c[i * 4 + 3] & 0x1ff) + 24) & 511 : 0;
        q->layer = i; q->adj = i < 4 ? adj[i] : 0; q->lines = false;
        if (LW_BF && i < 4) {      /* its x scroll is kept line by line */
            for (int y = q->y0 + 1; y < q->y1; y++) if (bf_lsx[i][y] != bf_lsx[i][q->y0]) { q->lines = true; break; }
            if (q->y1 > q->y0) q->sx = (bf_lsx[i][q->y0] + 44 + adj[i]) & 511;
        }
        if (!q->lines) covers(q);
    }
    for (int k = 0; k < nbands; k++) for (int y = win[k].y0; y < win[k].y1; y++) {
        const road_line *r = &road[y]; if (r->enabled && r->sx0 <= far0[k] && r->sx0 + r->n >= far1[k]) roadcover[y] = lwv_notrim ? 0 : r->pri * 16 + 6;
    }
    for (int i = 0; i < 6; i++) for (int k = 0; k < nbands; k++) if (part[i][k].L) { if (part[i][k].lines) draw_layer_lines(&part[i][k]); else draw_layer(&part[i][k]); }
    for (int k = 0; k < nbands; k++) for (int y = win[k].y0; y < win[k].y1; y++) {
        const road_line *r = &road[y]; if (!r->enabled) continue;
        int x0 = r->sx0, x1 = r->sx0 + r->n; if (x0 < far0[k]) x0 = far0[k]; if (x1 > far1[k]) x1 = far1[k]; if (x0 >= x1 || row_hidden(y, r->pri * 16 + 6)) continue;
        float v = (road_row(m, r->sy) + 0.5f) / ROWS, s = r->dsx / (65536.0f * 1024);
        quad(&roadtex, false, x0, y, x1, y + 1, r->pri, (x0 - r->sx0) * s, v, (x1 - r->sx0) * s, v, drive ? depth(s * 1024 > 0 ? 1 / (s * 1024) : 0) : 0);
    }
    if (LW_BF) for (int k = 0; k < nbands; k++) {        /* one ROZ plane; as ground it comes in thin bands, each at its own distance */
        if (win[k].y1 <= win[k].y0) continue;
        rozp p; roz_unpack_bf(bands[k].roz, bands[k].gfx, &p); bool far = drive && p.pri < 5;
        layer_d = !far ? 0 : bands[k].y1 - bands[k].y0 < 32 ? bf_ground_d((win[k].y0 + win[k].y1) * 0.5f) : 1;
        draw_roz(m, &p, win[k].y0, win[k].y1, 0, far ? far0[k] : win[k].cx0, far ? far1[k] : win[k].cx1); layer_d = 0;
    }
    for (int w = 1; w >= 0 && !LW_SG && !LW_BF; w--) for (int k = 0; k < nbands; k++) {
        if (win[k].y1 <= win[k].y0) continue;
        const u16 *c = bands[k].roz, *s = &c[w * 8]; rozp p; if (s[1] & 0x8000) continue;
        if (w == 1 && c[0] == 0x8000) for (int y = win[k].y0; y < win[k].y1; y++) {
            const u16 *ls = &m->v.roz_vram[(((y >> 3) * 0x100 + (y & 7) * 0x10 + 0xe080) / 2) & 0x7fff]; if (ls[1] & 0x8000) continue;
            roz_unpack(ls, &p); p.scan = true; layer_d = 0; draw_roz(m, &p, y, y + 1, y, win[k].cx0, win[k].cx1);
        } else {        /* the desert's rocks: a map that grows as they come nearer */
            roz_unpack(s, &p); p.scan = false; bool far = drive && p.pri < 10; layer_d = far ? depth(0.5f / (p.xx > 0.1f ? p.xx : 0.1f)) : 0;
            int yb = win[k].y1; while (yb > win[k].y0 && row_hidden(yb - 1, p.pri * 16 + 8 - w)) yb--;
            draw_roz(m, &p, win[k].y0, yb, 0, far ? far0[k] : win[k].cx0, far ? far1[k] : win[k].cx1); layer_d = 0;
        }
    }
    if (lwv_dump) {
        for (int k = 0; k < nbands; k++) {
            const band *b = &bands[k]; fprintf(lwv_dump, "band %d-%d clip %d-%d |", win[k].y0, win[k].y1, win[k].cx0, win[k].cx1);
            for (int i = 0; i < 6; i++) if (!(b->c123[0x10 + i] & 8)) fprintf(lwv_dump, " T%d:%d", i, (b->c123[0x10 + i] & 7) * 2);
            for (int w = 0; w < 2; w++) { rozp q; roz_unpack(&b->roz[w * 8], &q); if (!(b->roz[w * 8 + 1] & 0x8000)) fprintf(lwv_dump, " R%d:%d %s xx %.2f xy %.2f yx %.2f yy %.2f", w, q.pri, w && b->roz[0] == 0x8000 ? "scan" : "", q.xx, q.xy, q.yx, q.yy); }
            int n = 0, z0 = 0, z1 = 0, pr = 0; for (int y = win[k].y0; y < win[k].y1; y++) if (road[y].enabled) { int z = (1024u << 16) / road[y].dsx; if (!n++) z0 = z; z1 = z; pr |= 1 << road[y].pri; }
            fprintf(lwv_dump, " road %d z %d-%d pri mask %x\n", n, z0, z1, pr);
        }
    }
    if (LW_BF) { draw_bf_sprites(m, ux0, ux1, uy0, uy1, drive); return; }
    int l = cur; /* (latched at the last vblank) */
    if (LW_SG) sprite_depths_sg(latch[l], nlatch[l], drive); else sprite_depths(latch[l], nlatch[l], drive);
    for (int i = 0; i < nlatch[l]; i++) if (latch[l][i].fmt == 0xfff) latch[l][i].d = 0;      /* our sight: nearest of all */
    if (lwv_dump) for (int i = 0; i < nlatch[l]; i++) fprintf(lwv_dump, "  %03x pri %d x %d w %d zoom %.3f d %.3f%s\n", latch[l][i].fmt, latch[l][i].pri, latch[l][i].x, latch[l][i].w, latch[l][i].zoom, latch[l][i].d, latch[l][i].cross ? " cross" : "");
    for (int i = 0; i < nlatch[l]; i++) draw_sprite(m, &latch[l][i], &codes[l][latch[l][i].codes], ux0, ux1, uy0, uy1);

}

/* ---- the screen: 0 = one eye at 800x480, 1 = two at 800x480 (each averaged down to 400x240), 2 = two at 400x480 ---- */
static C3D_RenderTarget *targets[2]; static int view = -1, slow; static float shift;
static void set_view(int v)
{
    if (v == view) return;
    C3D_FrameSync(); for (int e = 0; e < 2; e++) if (targets[e]) { C3D_RenderTargetDelete(targets[e]); targets[e] = NULL; }
    if (v) gfxSet3D(true); else gfxSetWide(true);      /* one mode or the other: each call ends the other */
    for (int e = 0; e < (v ? 2 : 1); e++) {
        targets[e] = C3D_RenderTargetCreate(480, v == 2 ? 400 : 800, GPU_RB_RGBA8, GPU_RB_DEPTH16); if (!targets[e]) { lwv.lost++; continue; }
        C3D_RenderTargetSetOutput(targets[e], GFX_TOP, e ? GFX_RIGHT : GFX_LEFT, GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_SCALING(v == 1 ? GX_TRANSFER_SCALE_XY : GX_TRANSFER_SCALE_X));
    }
    view = v; lwv.view = v;
}
static void pick_view(void)
{
    shift = lwv_slider * lwv_strength * 7;                   /* pixels of 400 that an eye moves what is infinitely far */
    margin = lwv_slider > 0.02f ? (int)ceilf(shift * (lwv_exact ? 1 : 0.9f)) + 1 : 0;
    if (!margin) { set_view(0); return; }
    if (view <= 0) { set_view(lwv_half ? 2 : 1); slow = 0; return; }
    /* pictures late for a third of a second: half the columns, until the slider has been down */
    if (view == 1) { slow = C3D_GetDrawingTime() > 15.5f ? slow + 1 : slow ? slow - 1 : 0; if (slow > 20 || lwv_half) set_view(2); }
}
static void submit(void)
{
    C3D_BindProgram(&prog); C3D_SetAttrInfo(&attr);
    C3D_BufInfo *bi = C3D_GetBufInfo(); BufInfo_Init(bi); BufInfo_Add(bi, vb[slot], sizeof(vert), 2, 0x10);
    C3D_CullFace(GPU_CULL_NONE);
    for (int i = 0; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
    C3D_TexEnvSrc(C3D_GetTexEnv(0), C3D_Both, GPU_TEXTURE0, 0, 0); C3D_TexEnvFunc(C3D_GetTexEnv(0), C3D_Both, GPU_REPLACE);
    C3D_AlphaTest(true, GPU_GREATER, 0);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO);
    for (int e = 0; e < 2; e++) if (targets[e]) {
        C3D_RenderTargetClear(targets[e], C3D_CLEAR_ALL, 0x000000ff, 0); C3D_FrameDrawOn(targets[e]);
        int h = targets[e]->frameBuf.height; int side = lwv_exact ? h * 56 / 400 : h / 10; if (view) C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, side, 480, h - side);      /* the picture's sides */
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_eye, view ? (e ? shift : -shift) / 200 : 0, 0, 0, 0); int spr = -1;
        for (int i = 0; i < nb; i++) {
            const batch *b = &batches[i];
            if (b->sprite != spr) C3D_DepthTest(true, GPU_GEQUAL, (spr = b->sprite) ? GPU_WRITE_COLOR : GPU_WRITE_ALL);
            C3D_TexBind(0, b->tex);
            C3D_DrawElements(GPU_TRIANGLES, b->count * 6, C3D_UNSIGNED_SHORT, ib + b->first * 6);
        }
    }
}

void lw_video_vblank(lw_machine *m)
{
    lw_video_render_lines(m, last_line, LW_VIS_H);
    if (LW_BF) latch_bf(m);     /* no buffer: the board draws them from the RAM as it is */
    if (!lwv_skip && nbands) {
        pick_view();
        u64 w0 = svcGetSystemTick(); C3D_FrameBegin(0); lwv.wait += svcGetSystemTick() - w0; lwv.fill = 0;      /* the GPU has finished with every texture and buffer */
        u64 t = svcGetSystemTick(); deadline = t + (u64)(CPU_TICKS_PER_MSEC * 6);
        picture++; slot ^= 1; vp = vb[slot]; nq = nb = 0;
        lwv.sprites = lwv.built = lwv.evicted = lwv.cells = lwv.roadrows = lwv.stale = 0;
        picture_of(m);
        lwv.decode += svcGetSystemTick() - t; t = svcGetSystemTick();
#ifdef MAC3DS
        { extern int dbg_real[12], dbg_all[12]; static int on = -1; if (on < 0) on = getenv("CELLDBG") != NULL; if (on) { printf("cells"); for (int i = 0; i < 6; i++) printf(" L%d %d/%d", i, dbg_real[i], dbg_all[i]); printf(" banks"); for (int i = 0; i < 6; i++) printf(" %d", tl[i] ? tl[i]->bank : -1); printf("\n"); } memset(dbg_real, 0, sizeof dbg_real); memset(dbg_all, 0, sizeof dbg_all); }
#endif
        submit(); C3D_FrameEnd(0);
        lwv.build += svcGetSystemTick() - t; lwv.quads = nq; lwv.batches = nb; lwv.tex_kb = sprbytes / 1024;
    }
    if (!LW_BF) latch_sprites(m);
}

/* the same part as src/video.c's: sprite RAM and position as latched. Loading makes every texture again. */
void lw_video_state(lw_ser *s, lw_machine *m)
{
    if (LW_BF) { if (!s->saving) { remake = true; lw_c123_any = lw_roz_any = 1; memset(lw_c123_dirty, 0xff, sizeof lw_c123_dirty); memset(lw_bfroz_dirty, 0xff, sizeof lw_bfroz_dirty); } return; }
    /* latch_sprites reads the live RAM: put the saved latch there for the moment */
    if (s->saving) { lw_ser_bytes(s, m->v.spriteram, sizeof m->v.spriteram); lw_ser_bytes(s, m->v.spr_position, sizeof m->v.spr_position); return; }
    static u16 ram[sizeof m->v.spriteram / 2], pos[sizeof m->v.spr_position / 2];
    memcpy(ram, m->v.spriteram, sizeof ram); memcpy(pos, m->v.spr_position, sizeof pos);
    lw_ser_bytes(s, m->v.spriteram, sizeof ram); lw_ser_bytes(s, m->v.spr_position, sizeof pos);
    latch_sprites(m);
    memcpy(m->v.spriteram, ram, sizeof ram); memcpy(m->v.spr_position, pos, sizeof pos);
    remake = true; lw_c123_any = lw_roz_any = 1; lw_road_any = 3;
    memset(lw_c123_dirty, 0xff, sizeof lw_c123_dirty); memset(lw_roz_dirty, 0xff, sizeof lw_roz_dirty);
}

void lwv_open(void)
{
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4);
    set_view(0);
    dvlb = DVLB_ParseFile((u32 *)lw_shbin, lw_shbin_size); shaderProgramInit(&prog); shaderProgramSetVsh(&prog, &dvlb->DVLE[0]);
    u_eye = shaderInstanceGetUniformLocation(prog.vertexShader, "eye");
    AttrInfo_Init(&attr); AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3); AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 3);
    for (int i = 0; i < 2; i++) vb[i] = linearAlloc(MAXQ * 4 * sizeof(vert));
    ib = linearAlloc(MAXQ * 12);
    for (int i = 0; i < MAXQ; i++) { static const u8 q[6] = { 0, 2, 1, 1, 2, 3 }; for (int k = 0; k < 6; k++) ib[i * 6 + k] = i * 4 + q[k]; }
    cell_order(zc);
    for (int i = 0; i < 6; i++) new_layer(i);
    C3D_TexInit(&roadtex, 1024, ROWS, GPU_RGBA5551); C3D_TexSetFilter(&roadtex, GPU_NEAREST, GPU_NEAREST); C3D_TexSetWrap(&roadtex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    memset(row_slot, 0xff, sizeof row_slot); memset(slot_row, 0xff, sizeof slot_row);
}
void lwv_close(void) { C3D_Fini(); }      /* no C3D_FrameSync: when HOME closes the app while it is suspended no vblank comes, and it waited for ever */
