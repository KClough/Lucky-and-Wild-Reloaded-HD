/* OpenGL presentation: game image (from the CPU or GPU renderer), scanlines, Sinden
 * border, menu rectangles and text. */
#include "lw.h"
#include "gl_api.h"
#include "font.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const char *vs =
"#version 330 core\n"
"uniform vec4 uRect;   /* x,y,w,h in pixels, origin top-left */\n"
"uniform vec4 uUV;     /* u0,v0,u1,v1 */\n"
"uniform vec4 uView;\n"
"out vec2 vUV;\n"
"const vec2 c[4] = vec2[4](vec2(0.0,0.0), vec2(1.0,0.0), vec2(0.0,1.0), vec2(1.0,1.0));\n"
"void main() {\n"
"  vec2 p = uRect.xy + c[gl_VertexID] * uRect.zw;\n"
"  gl_Position = vec4(p.x / uView.x * 2.0 - 1.0, 1.0 - p.y / uView.y * 2.0, 0.0, 1.0);\n"
"  vUV = mix(uUV.xy, uUV.zw, c[gl_VertexID]);\n"
"}\n";

static const char *fs =
"#version 330 core\n"
"in vec2 vUV; out vec4 frag;\n"
"uniform sampler2D uTex; uniform int uMode; uniform vec4 uColor;\n"
"uniform float uScan; uniform float uLines; uniform float uCurve; uniform float uMask; uniform vec2 uSrc;\n"
"vec3 lin(vec3 c) { return c * c * (c * 0.4 + 0.6); }\n"   /* cheap ~2.4 gamma */
"vec3 row(vec2 uv) {\n"                               /* one scanline, softened sideways */
"  float dx = 0.45 / uSrc.x;\n"
"  return lin(texture(uTex, uv).rgb) * 0.5 + (lin(texture(uTex, uv - vec2(dx, 0.0)).rgb) + lin(texture(uTex, uv + vec2(dx, 0.0)).rgb)) * 0.25;\n"
"}\n"
"vec3 crt(vec2 uv) {\n"
"  if (uCurve > 0.0) {\n"
"    vec2 c = uv * 2.0 - 1.0;\n"
"    c *= 1.0 + uCurve * vec2(c.y * c.y, c.x * c.x);\n"
"    if (abs(c.x) > 1.0 || abs(c.y) > 1.0) return vec3(0.0);\n"
"    uv = c * 0.5 + 0.5;\n"
"  }\n"
"  float ly = uv.y * uSrc.y - 0.5;\n"
"  float l0 = floor(ly), f = ly - l0;\n"
"  vec3 a = row(vec2(uv.x, (l0 + 0.5) / uSrc.y));\n"
"  vec3 b = row(vec2(uv.x, min(l0 + 1.5, uSrc.y - 0.5) / uSrc.y));\n"
"  /* the beam widens on bright lines, as on a real tube */\n"
"  vec3 wa = mix(vec3(0.24), vec3(0.42), sqrt(a)), wb = mix(vec3(0.24), vec3(0.42), sqrt(b));\n"
"  vec3 col = a * exp(-f * f / (2.0 * wa * wa)) + b * exp(-(1.0 - f) * (1.0 - f) / (2.0 * wb * wb));\n"
"  if (uMask > 0.0) {\n"                            /* aperture grille: R, G, B stripes */
"    int m = int(mod(gl_FragCoord.x, 3.0));\n"
"    vec3 mk = vec3(1.0 - 0.32 * uMask); mk[m] = 1.0 + 0.18 * uMask;\n"
"    col *= mk;\n"
"  }\n"
"  col *= 1.35;\n"
"  if (uCurve > 0.0) { vec2 v = uv * (1.0 - uv); col *= clamp(pow(v.x * v.y * 18.0, 0.18), 0.0, 1.0); }\n"
"  return pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2));\n"
"}\n"
"void main() {\n"
"  if (uMode == 2) { frag = uColor; return; }\n"
"  vec4 t = texture(uTex, vUV);\n"
"  if (uMode == 1) { frag = vec4(uColor.rgb, uColor.a * t.r); return; }\n"
"  if (uMode == 3) { frag = vec4(crt(vUV), 1.0); return; }\n"
"  vec3 c = t.rgb;\n"
"  if (uScan > 0.0) {\n"
"    float ph = fract(vUV.y * uLines);\n"
"    float dark = ph >= 0.75 ? 1.0 : ph >= 0.5 ? 110.0 / 255.0 : 0.0;\n"
"    c *= 1.0 - dark * uScan;\n"
"  }\n"
"  frag = vec4(c, 1.0);\n"
"}\n";

static GLuint prog, vao, font_tex, cpu_tex;
static int cpu_w, cpu_h, view_w, view_h;
static GLint u_rect, u_uv, u_view, u_mode, u_color, u_scan, u_lines, u_tex, u_curve, u_mask, u_src;

static GLuint sh(GLenum t, const char *src)
{
    GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, NULL); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); return ok ? s : 0;
}

int glp_init(void)
{
    GLuint v = sh(GL_VERTEX_SHADER, vs), f = sh(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    prog = glCreateProgram(); glAttachShader(prog, v); glAttachShader(prog, f); glLinkProgram(prog);
    GLint ok; glGetProgramiv(prog, GL_LINK_STATUS, &ok); if (!ok) return 0;
    glGenVertexArrays(1, &vao);
    u_rect = glGetUniformLocation(prog, "uRect"); u_uv = glGetUniformLocation(prog, "uUV");
    u_view = glGetUniformLocation(prog, "uView"); u_mode = glGetUniformLocation(prog, "uMode");
    u_color = glGetUniformLocation(prog, "uColor"); u_scan = glGetUniformLocation(prog, "uScan");
    u_lines = glGetUniformLocation(prog, "uLines"); u_tex = glGetUniformLocation(prog, "uTex");
    u_curve = glGetUniformLocation(prog, "uCurve"); u_mask = glGetUniformLocation(prog, "uMask"); u_src = glGetUniformLocation(prog, "uSrc");
    /* font atlas */
    int gw = 9, gh = 16;
    u8 *px = calloc(95 * gw * gh, 1);
    for (int c = 0; c < 95; c++)
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++)
                if (font9x16[c][y] & (1 << (8 - x))) px[y * 95 * gw + c * gw + x] = 255;
    glGenTextures(1, &font_tex); glBindTexture(GL_TEXTURE_2D, font_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 95 * gw, gh, 0, GL_RED, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    free(px);
    return glGetError() == GL_NO_ERROR;
}

void glp_begin(int w, int h)
{
    view_w = w; view_h = h;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glBindVertexArray(vao);
    glUniform4f(glGetUniformLocation(prog, "uView"), (float)w, (float)h, 0, 0);
    { GLint l = u_view; (void)l; }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(u_tex, 0);
}

static void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1)
{
    glUniform4f(u_rect, x, y, w, h);
    glUniform4f(u_uv, u0, v0, u1, v1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void glp_fill(int x, int y, int w, int h, u32 argb)
{
    glUniform1i(u_mode, 2);
    glUniform4f(u_color, ((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, (argb >> 24) / 255.f);
    quad((float)x, (float)y, (float)w, (float)h, 0, 0, 1, 1);
}

void glp_rect_outline(int x, int y, int w, int h, u32 argb)
{
    glp_fill(x, y, w, 1, argb); glp_fill(x, y + h - 1, w, 1, argb);
    glp_fill(x, y, 1, h, argb); glp_fill(x + w - 1, y, 1, h, argb);
}

void glp_text(int x, int y, int scale, u32 rgb, const char *s)
{
    glBindTexture(GL_TEXTURE_2D, font_tex);
    glUniform1i(u_mode, 1);
    glUniform4f(u_color, ((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, 1);
    float aw = 95 * 9;
    for (; *s; s++) {
        int c = (unsigned char)*s; if (c < 32 || c > 126) c = '?';
        quad((float)x, (float)y, 9.f * scale, 16.f * scale, (c - 32) * 9 / aw, 0, (c - 32 + 1) * 9 / aw, 1);
        x += 9 * scale;
    }
}

/* draw a game image texture; flip_v for GPU (GL bottom-up) output */
void glp_game(unsigned tex, int x, int y, int w, int h, bool flip_v, bool smooth, float scan)
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(u_mode, 0);
    glUniform1f(u_scan, scan);
    glUniform1f(u_lines, (float)LW_VIS_H);
    glDisable(GL_BLEND);
    if (flip_v) quad((float)x, (float)y, (float)w, (float)h, 0, 1, 1, 0);
    else quad((float)x, (float)y, (float)w, (float)h, 0, 0, 1, 1);
    glEnable(GL_BLEND);
    /* scanline phase must follow screen V regardless of flip: shader uses vUV.y; for the
       flipped case the lines are mirrored, which is symmetric enough for 224 lines */
}

/* CRT look: crt 1 = flat, 2 = curved screen */
void glp_game_crt(unsigned tex, int x, int y, int w, int h, int crt)
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glUniform1i(u_mode, 3);
    glUniform1f(u_curve, crt == 2 ? 0.045f : 0.0f);
    /* the phosphor mask needs at least 3 screen pixels per arcade pixel to look right */
    glUniform1f(u_mask, w >= LW_VIS_W * 3 ? 1.0f : w >= LW_VIS_W * 2 ? 0.5f : 0.0f);
    glUniform2f(u_src, (float)LW_VIS_W, (float)LW_VIS_H);
    glDisable(GL_BLEND);
    quad((float)x, (float)y, (float)w, (float)h, 0, 0, 1, 1);
    glEnable(GL_BLEND);
}

/* upload a CPU-rendered frame */
unsigned glp_upload(const u32 *argb, int w, int h)
{
    if (!cpu_tex || w != cpu_w || h != cpu_h) {
        if (cpu_tex) glDeleteTextures(1, &cpu_tex);
        glGenTextures(1, &cpu_tex); glBindTexture(GL_TEXTURE_2D, cpu_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        cpu_w = w; cpu_h = h;
    }
    glBindTexture(GL_TEXTURE_2D, cpu_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, argb);
    return cpu_tex;
}
