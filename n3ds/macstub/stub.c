/* Software stand-in for citro3d on the Mac: draws n3ds/video_3ds.c's quads the way its shader and PICA settings do. */
#include "citro3d.h"
#include <string.h>
#include <math.h>
#include <time.h>
u64 svcGetSystemTick(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)((t.tv_sec * 1e9 + t.tv_nsec) * 0.268111856); }
u32 stub_eye[2][800 * 240]; int stub_w = 800, stub_eyes = 1; double stub_px;
static u8 depthb[800 * 240]; static int cur_eye, depth_write, sc0, sc1; static float eye_x; static C3D_Tex *tex; static C3D_BufInfo bi;
bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR f) { t->width = w; t->height = h; t->fmt = f; t->data = calloc(1, (size_t)w * h * (f == GPU_RGBA8 ? 4 : 2)); t->wrap = 0; return t->data != NULL; }
void C3D_TexDelete(C3D_Tex *t) { free(t->data); t->data = NULL; }
void C3D_TexSetWrap(C3D_Tex *t, int a, int b) { (void)b; t->wrap = a == GPU_REPEAT; }
C3D_RenderTarget *C3D_RenderTargetCreate(int w, int h, int c, int d) { (void)c; (void)d; C3D_RenderTarget *t = calloc(1, sizeof *t); t->frameBuf.width = w; t->frameBuf.height = h; return t; }
void C3D_RenderTargetSetOutput(C3D_RenderTarget *t, gfxScreen_t s, gfx3dSide_t e, u32 f) { (void)s; (void)f; t->eye = e; }
float C3D_GetDrawingTime(void) { return 0; }
C3D_BufInfo *C3D_GetBufInfo(void) { return &bi; }
void C3D_RenderTargetClear(C3D_RenderTarget *t, int m, u32 c, u32 d) { (void)t; (void)m; (void)c; (void)d; }
void C3D_FrameDrawOn(C3D_RenderTarget *t)      /* every view is drawn at 400 columns here */
{
    cur_eye = t->eye; stub_w = 400; stub_eyes = t->eye ? 2 : 1;
    memset(stub_eye[cur_eye], 0, sizeof stub_eye[0]); memset(depthb, 0, sizeof depthb); sc0 = 0; sc1 = stub_w;
}
void C3D_SetScissor(int m, int a, int b, int c, int d) { (void)m; (void)a; (void)c; sc0 = stub_w * b / (d + b); sc1 = stub_w * d / (d + b); }
void C3D_FVUnifSet(int t, int id, float x, float y, float z, float w) { (void)t; (void)id; (void)y; (void)z; (void)w; eye_x = x; }
void C3D_DepthTest(bool on, int f, int w) { (void)on; (void)f; depth_write = w == GPU_WRITE_ALL; }
void C3D_TexBind(int unit, C3D_Tex *t) { (void)unit; tex = t; }
void C3D_FrameEnd(int f) { (void)f; }
static const u8 zx[8] = { 0, 1, 4, 5, 16, 17, 20, 21 }, zy[8] = { 0, 2, 8, 10, 32, 34, 40, 42 };
static u32 texel(int x, int y)
{
    int w = tex->width, h = tex->height;
    if (tex->wrap) { x &= w - 1; y &= h - 1; } else { if (x < 0) x = 0; if (x >= w) x = w - 1; if (y < 0) y = 0; if (y >= h) y = h - 1; }
    u32 at = ((h / 8 - 1 - (y >> 3)) * (w / 8) + (x >> 3)) * 64 + zx[x & 7] + zy[7 - (y & 7)];
    if (tex->fmt == GPU_RGBA8) return ((u32 *)tex->data)[at];
    u16 v = ((u16 *)tex->data)[at]; u32 r = v >> 11 & 31, g = v >> 6 & 31, b = v >> 1 & 31;
    return (r << 3 | r >> 2) << 24 | (g << 3 | g >> 2) << 16 | (b << 3 | b >> 2) << 8 | (v & 1 ? 255 : 0);
}
typedef struct { float x, y, z, u, v, d; } vert;
void C3D_DrawElements(int prim, int count, int type, const void *idx)
{
    (void)prim; (void)type; const u16 *ix = idx; const vert *vb = bi.p; u32 *o = stub_eye[cur_eye]; int W = stub_w;
    for (int q = 0; q < count / 6; q++) {
        const vert *v = &vb[ix[q * 6]];      /* corners 0 1 2 3: top-left, top-right, bottom-left, bottom-right */
        float sx[4], sy[4]; for (int k = 0; k < 4; k++) { sx[k] = (v[k].x + eye_x * v[k].d + 1) * 0.5f * W; sy[k] = (1 - v[k].y) * 0.5f * 240; }
        int x0 = (int)ceilf(fminf(sx[0], sx[2]) - 0.5f), x1 = (int)ceilf(fmaxf(sx[1], sx[3]) - 0.5f), y0 = (int)ceilf(sy[0] - 0.5f), y1 = (int)ceilf(sy[2] - 0.5f);
        if (x0 < sc0) x0 = sc0; if (x1 > sc1) x1 = sc1; if (y0 < 0) y0 = 0; if (y1 > 240) y1 = 240;
        u8 dz = (u8)lroundf(-v[0].z * 17);
        for (int y = y0; y < y1; y++) {
            float ty = (y + 0.5f - sy[0]) / (sy[2] - sy[0]);
            float xl = sx[0] + (sx[2] - sx[0]) * ty, xr = sx[1] + (sx[3] - sx[1]) * ty;
            float ul = v[0].u + (v[2].u - v[0].u) * ty, ur = v[1].u + (v[3].u - v[1].u) * ty, vl = v[0].v + (v[2].v - v[0].v) * ty, vr = v[1].v + (v[3].v - v[1].v) * ty;
            for (int x = x0; x < x1; x++) {
                float tx = (x + 0.5f - xl) / (xr - xl); if (tx < 0 || tx >= 1) continue;
                float u = ul + (ur - ul) * tx, vv = vl + (vr - vl) * tx;
                if (dz < depthb[y * W + x]) continue;
                u32 c = texel((int)floorf(u * tex->width), (int)floorf(vv * tex->height)); u32 a = c & 255; if (!a) continue;
                u32 *p = &o[y * W + x];
                if (a == 255) *p = c; else { u32 d = *p; u32 r = ((c >> 24) * a + (d >> 24) * (255 - a)) / 255, g = ((c >> 16 & 255) * a + (d >> 16 & 255) * (255 - a)) / 255, b = ((c >> 8 & 255) * a + (d >> 8 & 255) * (255 - a)) / 255; *p = r << 24 | g << 16 | b << 8 | 255; }
                if (depth_write) depthb[y * W + x] = dz;
                stub_px += 1;
            }
        }
    }
}
