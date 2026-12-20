/* GPU renderer: the whole Lucky & Wild screen is composed in one fragment shader.
 * It follows exactly the same rules as the CPU renderer in video.c (layer order,
 * priorities, ROZ/road/sprite resampling), reading ROMs and video RAM from integer
 * textures.  Output goes to a texture of the internal resolution. */
#include "lw.h"
#include "gpu_frame.h"
#include "gl_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *vs_src =
"#version 330 core\n"
"const vec2 pos[4] = vec2[4](vec2(-1.0,-1.0), vec2(1.0,-1.0), vec2(-1.0,1.0), vec2(1.0,1.0));\n"
"void main() { gl_Position = vec4(pos[gl_VertexID], 0.0, 1.0); }\n";

static const char *fs_src =
"#version 330 core\n"
"out vec4 frag;\n"
"uniform int S;\n"
"uniform usampler2D tChr, tChrMask, tRoz, tRozMask, tSpr, tC123, tRozV, tRoad, tClut;\n"
"uniform sampler2D tPal;\n"
"uniform isampler2D tLine, tTiles, tLineList;\n"
"uniform usampler2D tIdx;\n"
"const int BLACK = 0x2000;\n"
"uint f8(usampler2D t, int i)  { return texelFetch(t, ivec2(i & 4095, i >> 12), 0).r; }\n"
"ivec4 L(int yn, int t) { return texelFetch(tLine, ivec2(t, yn), 0); }\n"
"\n"
"bool c123(int xn, ivec4 P, out int pen) {\n"
"  int tx = xn + P.z;\n"
"  int rowbase = P.w & 0xffff, py = (P.w >> 16) & 7; bool wrap = (P.w & 0x100000) != 0;\n"
"  if (wrap) tx &= 511;\n"
"  int code = int(f8(tC123, rowbase + (tx >> 3)));\n"
"  int px = tx & 7;\n"
"  if ((f8(tChrMask, code * 8 + py) & (0x80u >> uint(px))) == 0u) return false;\n"
"  int t = (code & 0x07ff) | (((code >> 14) & 1) << 11) | (((code >> 15) & 1) << 12)\n"
"        | (((code >> 11) & 1) << 13) | (((code >> 12) & 1) << 14) | (((code >> 13) & 1) << 15);\n"
"  pen = P.y + int(f8(tChr, (t * 64 + py * 8 + px) & 0x3fffff));\n"
"  return true;\n"
"}\n"
"\n"
"bool road(int Xo, int yn, ivec4 A, ivec4 B, int clx0, int clx1, out int pen) {\n"
"  int sx0 = A.z, num = A.w;\n"
"  int X0 = max(sx0 * S, clx0), X1 = min((sx0 + num) * S - 1, clx1);\n"
"  if (Xo < X0 || Xo > X1) return false;\n"
"  int d = Xo - sx0 * S;\n"
"  int dsx = B.y;\n"
"  int fxd = (d / S) * dsx + ((d % S) * dsx) / S;\n"
"  int sx = (fxd >> 16) & 1023;\n"
"  int sy = B.x;\n"
"  int te = int(f8(tRoad, ((sy >> 4) & 511) * 64 + (sx >> 4)));\n"
"  int w = int(f8(tRoad, 0x8000 + (te & 0x3ff) * 32 + (sy & 15) * 2 + ((sx & 15) >> 3)));\n"
"  int b = 7 - (sx & 7);\n"
"  int pix = (((w >> (8 + b)) & 1) << 1) | ((w >> b) & 1);\n"
"  pen = 0xf00 | int(texelFetch(tClut, ivec2(((te >> 10) * 4 + pix) & 0xff, 0), 0).r);\n"
"  return true;\n"
"}\n"
"\n"
"bool roz(int xn, int fx, int yn, int fy, int yn_line, int w, out int pen) {\n"
"  int base = 9 + w * 4;\n"
"  ivec4 A = L(yn_line, base), B = L(yn_line, base + 1), C = L(yn_line, base + 2), D = L(yn_line, base + 3);\n"
"  bool wrap = (A.y & 1) != 0, scan = (A.y & 2) != 0;\n"
"  int size = A.z, color = A.w, left = B.y, top = B.z;\n"
"  int startx = C.x, starty = C.y, incxx = C.z, incxy = C.w, incyx = D.x, incyy = D.y;\n"
"  int cx = startx + xn * incxx + (fx * incxx + fy * incyx) / S;\n"
"  int cy = starty + xn * incxy + (fx * incxy + fy * incyy) / S;\n"
"  if (!scan) { cx += yn * incyx; cy += yn * incyy; }\n"
"  int ix = cx >> 16, iy = cy >> 16;\n"
"  int xpos, ypos;\n"
"  if (wrap) {\n"
"    if (scan) { xpos = ix & 0xfff; ypos = iy & 0xfff; }\n"
"    else { xpos = ((ix & (size - 1)) + left) & 0xfff; ypos = ((iy & (size - 1)) + top) & 0xfff; }\n"
"  } else {\n"
"    int wx = ix & 0xfff, wy = iy & 0xfff, x1 = left + size, y1 = top + size;\n"
"    bool inx = x1 <= 0x1000 ? (wx >= left && wx < x1) : (wx >= left || wx < x1 - 0x1000);\n"
"    bool iny = y1 <= 0x1000 ? (wy >= top && wy < y1) : (wy >= top || wy < y1 - 0x1000);\n"
"    if (!inx || !iny) return false;\n"
"    xpos = wx; ypos = wy;\n"
"  }\n"
"  int col = xpos >> 4, row = ypos >> 4;\n"
"  int ti = ((col & 0x80) << 8) | ((row & 0xff) << 7) | (col & 0x7f);\n"
"  int code = int(f8(tRozV, ti & 0x7fff)) & 0x3fff;\n"
"  int px = xpos & 15, py = ypos & 15;\n"
"  if ((f8(tRozMask, code * 32 + py * 2 + (px >> 3)) & (0x80u >> uint(px & 7))) == 0u) return false;\n"
"  int mangle = (code & 0x1ff) | (((code >> 12) & 1) << 9) | (((code >> 13) & 1) << 10);\n"
"  int sel = (code >> 9) & 7;\n"
"  if (sel == 0) mangle += 0x1c00; else if (sel == 1) mangle |= 0x0800;\n"
"  pen = color + int(f8(tRoz, ((mangle & 0x3fff) * 256 + py * 16 + px) & 0x3fffff));\n"
"  return true;\n"
"}\n"
"\n"
"ivec4 tile(int t, int f) { int i = t * 4 + f; return texelFetch(tTiles, ivec2(i & 4095, i >> 12), 0); }\n"
"\n"
"void main() {\n"
"  int Xo = int(gl_FragCoord.x), Yo = int(gl_FragCoord.y);\n"
"  int xn = Xo / S, fx = Xo % S, yn = Yo / S, fy = Yo % S;\n"
"  ivec4 clip = L(yn, 0);\n"
"  int pen = BLACK, pri = 0;\n"
"  if (clip.z != 0 && xn >= clip.x && xn <= clip.y) {\n"
"    int clx0 = clip.x * S, clx1 = (clip.y + 1) * S - 1;\n"
"    ivec4 lay[6];\n"
"    for (int i = 0; i < 6; i++) lay[i] = L(yn, 1 + i);\n"
"    ivec4 RA = L(yn, 7), RB = L(yn, 8);\n"
"    ivec4 Z1 = L(yn, 13), Z0 = L(yn, 9);\n"
"    ivec4 Z1b = L(yn, 14), Z0b = L(yn, 10);\n"
"    for (int p = 0; p < 16; p++) {\n"
"      if ((p & 1) == 0) {\n"
"        for (int i = 0; i < 6; i++) if (lay[i].x == p / 2) { int c; if (c123(xn, lay[i], c)) { pen = c; pri = p; } }\n"
"      }\n"
"      if (RA.x != 0 && RA.y == p) { int c; if (road(Xo, yn, RA, RB, clx0, clx1, c)) { pen = c; pri = p; } }\n"
"      if (Z1.x != 0 && Z1b.x == p) { int c; if (roz(xn, fx, yn, fy, yn, 1, c)) { pen = c; pri = p; } }\n"
"      if (Z0.x != 0 && Z0b.x == p) { int c; if (roz(xn, fx, yn, fy, yn, 0, c)) { pen = c; pri = p; } }\n"
"    }\n"
"    /* sprites: last opaque tile in list order wins */\n"
"    ivec2 ll = texelFetch(tLineList, ivec2(yn, 0), 0).xy;\n"
"    int spr = -1;\n"
"    for (int k = 0; k < ll.y; k++) {\n"
"      int ix = ll.x + k;\n"
"      int t = int(texelFetch(tIdx, ivec2(ix & 4095, ix >> 12), 0).r);\n"
"      ivec4 a = tile(t, 0), b = tile(t, 1), c = tile(t, 2), d = tile(t, 3);\n"
"      int oy = Yo - a.y * S;\n"
"      if (oy < 0 || oy >= a.w * S) continue;\n"
"      if (yn < d.z || yn > d.w) continue;\n"
"      int X0 = max(max(a.x * S, d.x * S), clx0), X1 = min(min((a.x + a.z) * S - 1, (d.y + 1) * S - 1), clx1);\n"
"      if (Xo < X0 || Xo > X1) continue;\n"
"      int srow = ((oy / S) * b.y + ((oy % S) * b.y) / S) >> 16;\n"
"      if (c.z != 0) srow = 15 - srow;\n"
"      if (srow < 0 || srow > 15) continue;\n"
"      int ox = Xo - a.x * S;\n"
"      int scol = (((ox / S) * b.x + ((ox % S) * b.x) / S) >> 16) & 15;\n"
"      if (c.y != 0) scol = 15 - scol;\n"
"      int v = int(f8(tSpr, b.z * 256 + srow * 16 + scol));\n"
"      if (v != 255) spr = (c.x << 12) | ((b.w + v) & 0xfff);\n"
"    }\n"
"    if (spr >= 0) {\n"
"      int srcpri = spr >> 12, col = spr & 0xfff;\n"
"      if (pri <= srcpri && (col & 0xff) != 0xff) {\n"
"        if (col == 0xffe) pen |= 0x800; else pen = col;\n"
"      }\n"
"    }\n"
"  }\n"
"  if (pen >= BLACK) pen = BLACK;\n"
"  frag = texelFetch(tPal, ivec2(pen & 4095, pen >> 12), 0);\n"
"}\n";

static GLuint prog, vao, fbo, out_tex;
static GLuint t_chr, t_chrmask, t_roz, t_rozmask, t_spr, t_c123, t_rozv, t_road, t_clut, t_pal, t_line, t_tiles, t_linelist, t_idx;
static int out_w, out_h, cur_scale;
static char gpu_err[512];

const char *lw_gpu_error(void) { return gpu_err; }

static GLuint mk_tex(GLint ifmt, int w, int h, GLenum fmt, GLenum type, const void *data)
{
    GLuint t; glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, data);
    return t;
}

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glGetShaderInfoLog(s, sizeof gpu_err, NULL, gpu_err); return 0; }
    return s;
}

int lw_gpu_init(const lw_roms *r)
{
    gpu_err[0] = 0;
    GLuint vs = compile(GL_VERTEX_SHADER, vs_src), fs = compile(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) return 0;
    prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { glGetProgramInfoLog(prog, sizeof gpu_err, NULL, gpu_err); return 0; }
    glGenVertexArrays(1, &vao);
    /* ROM data (4096-wide integer textures, linear index i -> (i & 4095, i >> 12)) */
    t_chr = mk_tex(GL_R8UI, 4096, 1024, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->chr);
    t_chrmask = mk_tex(GL_R8UI, 4096, 128, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->chrmask);
    t_roz = mk_tex(GL_R8UI, 4096, 1024, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->roz);
    t_rozmask = mk_tex(GL_R8UI, 4096, 128, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->rozmask);
    t_spr = mk_tex(GL_R8UI, 4096, 1024, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->spr);
    t_clut = mk_tex(GL_R8UI, 256, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE, r->roadclut);
    /* per-frame data */
    t_c123 = mk_tex(GL_R16UI, 4096, 8, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    t_rozv = mk_tex(GL_R16UI, 4096, 8, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    t_road = mk_tex(GL_R16UI, 4096, 16, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    t_pal = mk_tex(GL_RGBA8, 4096, 3, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    t_line = mk_tex(GL_RGBA32I, LW_GPU_LINE_INTS / 4, LW_VIS_H, GL_RGBA_INTEGER, GL_INT, NULL);
    t_tiles = mk_tex(GL_RGBA32I, 4096, LW_GPU_MAX_TILES * 4 / 4096, GL_RGBA_INTEGER, GL_INT, NULL);
    t_linelist = mk_tex(GL_RG32I, LW_VIS_H, 1, GL_RG_INTEGER, GL_INT, NULL);
    t_idx = mk_tex(GL_R16UI, 4096, LW_GPU_MAX_IDX / 4096, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    glGenFramebuffers(1, &fbo);
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) { snprintf(gpu_err, sizeof gpu_err, "OpenGL error 0x%x while creating textures", e); return 0; }
    return 1;
}

static void ensure_target(int scale)
{
    int w = LW_VIS_W * scale, h = LW_VIS_H * scale;
    if (out_tex && w == out_w && h == out_h) return;
    if (out_tex) glDeleteTextures(1, &out_tex);
    out_tex = mk_tex(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    out_w = w; out_h = h;
}

static void upload(GLuint t, int w, int h, GLenum fmt, GLenum type, const void *data)
{
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, fmt, type, data);
}

/* Render one frame; returns the output texture (row 0 = top line of the screen at the
   bottom of the texture, i.e. GL convention; draw it with flipped V). */
unsigned lw_gpu_render(const lw_gpu_frame *f, int scale)
{
    ensure_target(scale);
    cur_scale = scale;
    upload(t_c123, 4096, 8, GL_RED_INTEGER, GL_UNSIGNED_SHORT, f->c123_vram);
    upload(t_rozv, 4096, 8, GL_RED_INTEGER, GL_UNSIGNED_SHORT, f->roz_vram);
    upload(t_road, 4096, 16, GL_RED_INTEGER, GL_UNSIGNED_SHORT, f->road);
    static u32 pal[4096 * 3];
    memcpy(pal, f->palette, sizeof f->palette);
    upload(t_pal, 4096, 3, GL_BGRA, GL_UNSIGNED_BYTE, pal);
    upload(t_line, LW_GPU_LINE_INTS / 4, LW_VIS_H, GL_RGBA_INTEGER, GL_INT, f->line);
    int trows = (f->ntiles * 4 + 4095) / 4096;
    if (trows > 0) upload(t_tiles, 4096, trows, GL_RGBA_INTEGER, GL_INT, f->tiles);
    upload(t_linelist, LW_VIS_H, 1, GL_RG_INTEGER, GL_INT, f->line_list);
    int nidx = f->line_list[LW_VIS_H - 1][0] + f->line_list[LW_VIS_H - 1][1];
    int irows = (nidx + 4095) / 4096;
    if (irows > 0) upload(t_idx, 4096, irows, GL_RED_INTEGER, GL_UNSIGNED_SHORT, f->idx);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, out_w, out_h);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(prog);
    struct { GLuint t; const char *n; } binds[] = {
        { t_chr, "tChr" }, { t_chrmask, "tChrMask" }, { t_roz, "tRoz" }, { t_rozmask, "tRozMask" }, { t_spr, "tSpr" },
        { t_c123, "tC123" }, { t_rozv, "tRozV" }, { t_road, "tRoad" }, { t_clut, "tClut" }, { t_pal, "tPal" },
        { t_line, "tLine" }, { t_tiles, "tTiles" }, { t_linelist, "tLineList" }, { t_idx, "tIdx" } };
    for (int i = 0; i < (int)(sizeof binds / sizeof binds[0]); i++) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, binds[i].t);
        glUniform1i(glGetUniformLocation(prog, binds[i].n), i);
    }
    glUniform1i(glGetUniformLocation(prog, "S"), scale);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    return out_tex;
}

void lw_gpu_size(int *w, int *h) { *w = out_w; *h = out_h; }

/* read back for testing (top line first, ARGB) */
void lw_gpu_readback(u32 *dst)
{
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    u32 *tmp = malloc((size_t)out_w * out_h * 4);
    glReadPixels(0, 0, out_w, out_h, GL_BGRA, GL_UNSIGNED_BYTE, tmp);
    for (int y = 0; y < out_h; y++) memcpy(dst + (size_t)y * out_w, tmp + (size_t)y * out_w, (size_t)out_w * 4);
    free(tmp);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
