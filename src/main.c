/* Lucky & Wild Reloaded HD - SDL2 frontend */
#include "lw.h"
#include "input.h"
#include "font.h"
#include "devices.h"
#include <SDL.h>
#ifdef _WIN32
#include <SDL_syswm.h>
#include <windows.h>
#include <commdlg.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <stdarg.h>
#include "gpu_frame.h"
#include "gl_api.h"
int lw_gpu_init(const lw_roms *r);
extern int lw_recomp_enabled;
int lw_recomp_available(void);
unsigned lw_gpu_render(const lw_gpu_frame *f, int scale);
const char *lw_gpu_error(void);
int glp_init(void); void glp_begin(int w, int h); void glp_fill(int x, int y, int w, int h, u32 argb);
void glp_rect_outline(int x, int y, int w, int h, u32 argb); void glp_text(int x, int y, int scale, u32 rgb, const char *s);
void glp_game(unsigned tex, int x, int y, int w, int h, bool flip_v, bool smooth, float scan);
void glp_game_crt(unsigned tex, int x, int y, int w, int h, int crt);
extern int lw_hide_crosshair;
unsigned glp_upload(const u32 *argb, int w, int h);

void lw_video_set_threads(int n);
int  lw_video_scale(void);
int  lw_sound_buffered(void);
void lw_sound_set_frame_samples(double n);
bool lw_mcu_present(void);
#ifdef _WIN32
void rawgun_init(void *hwnd);
void rawgun_message(void *hwnd, unsigned msg, Uint64 wp, Sint64 lp);
int  rawgun_get(int player, int *sx, int *sy, bool *trigger);  /* screen coords; returns 1 if assigned */
void rawgun_reset_assignments(void);
int  rawgun_count(void);
#endif

/* ================================================================== */
/* settings                                                            */
/* ================================================================== */
typedef struct {
    int internal_scale;     /* 0 = auto */
    int fullscreen;
    int window_scale;       /* window size multiple of 288x224 (4:3 corrected) */
    int aspect;             /* 0 = 4:3 arcade monitor, 1 = square pixels, 2 = stretch */
    int scanlines;          /* 0..100 % */
    int smooth;             /* linear filtering for the final scale */
    int vsync;
    int volume;             /* 0..100 */
    int mute_unfocused;
    int pause_unfocused;
    int gun_mode;           /* 0 = mouse, 1 = two Sinden/absolute guns (raw input) */
    int sinden_border;      /* 0 = off, else thickness in tenths of a percent of screen height */
    int show_cursor;
    int drugs_message;
    double steer_speed;
    int show_fps;
    int renderer;           /* 0 = GPU (OpenGL), 1 = CPU */
    int game_speed;         /* 0 = match display refresh (smooth), 1 = exact arcade 60.61 Hz */
    int fps_cap;            /* display rate: 0 = VSync, 1 = 60, 2 = 120, 3 = 144, 4 = unlimited */
    int free_play;          /* keep credits topped up automatically */
    int hide_crosshair;     /* don't draw the game's crosshairs (for light guns) */
    int crt;                /* 0 off, 1 CRT flat, 2 CRT curved (OpenGL) */
    int state_slot;         /* save state slot 1-9 */
    char rom_path[1024];
} settings_t;

static settings_t cfg = {
    .internal_scale = 0, .fullscreen = 0, .window_scale = 3, .aspect = 0, .scanlines = 0,
    .smooth = 0, .vsync = 1, .volume = 100, .mute_unfocused = 1, .pause_unfocused = 0,
    .gun_mode = 0, .sinden_border = 0, .show_cursor = 0, .drugs_message = 1, .steer_speed = 3.0,
    .show_fps = 0, .renderer = 0, .game_speed = 0, .fps_cap = 0, .free_play = 0, .hide_crosshair = 0, .crt = 0, .state_slot = 1, .rom_path = ""
};

static char base_dir[1024];
static void path_in_base(char *out, size_t n, const char *name) { snprintf(out, n, "%s%s", base_dir, name); }

static void trim(char *s)
{
    char *p = s; while (*p && isspace((unsigned char)*p)) p++;
    memmove(s, p, strlen(p) + 1);
    size_t l = strlen(s); while (l && isspace((unsigned char)s[l - 1])) s[--l] = 0;
}

static void load_settings(void)
{
    char p[1100]; path_in_base(p, sizeof p, "LuckyWild.ini");
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[1200];
    bool new_format = false, have_cap = false;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='); if (!eq || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        *eq = 0; char *k = line, *v = eq + 1; trim(k); trim(v);
#define I(name) if (!strcmp(k, #name)) cfg.name = atoi(v);
        I(internal_scale) I(fullscreen) I(window_scale) I(aspect) I(scanlines) I(smooth) I(vsync) I(volume)
        I(mute_unfocused) I(pause_unfocused) I(gun_mode) I(sinden_border) I(show_cursor) I(drugs_message) I(show_fps) I(renderer) I(game_speed) I(fps_cap) I(free_play) I(state_slot) I(hide_crosshair) I(crt)
#undef I
        if (!strcmp(k, "renderer")) new_format = true;
        if (!strcmp(k, "fps_cap")) have_cap = true;
        if (!strcmp(k, "steer_speed")) cfg.steer_speed = atof(v);
        if (!strcmp(k, "rom_path")) snprintf(cfg.rom_path, sizeof cfg.rom_path, "%s", v);
        dev_load_kv(k, v);
    }
    fclose(f);
    if (!have_cap) cfg.fps_cap = cfg.vsync ? 0 : 4;
    if (!new_format) cfg.smooth = 0;   /* settings from the first test build: switch to the new Sharp default */
}

static void save_settings(void)
{
    char p[1100]; path_in_base(p, sizeof p, "LuckyWild.ini");
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "; Lucky & Wild Reloaded HD settings (most can be changed in game with F1)\n");
    fprintf(f, "[video]\n");
    fprintf(f, "; internal_scale: 0 = auto (matches your screen), 1-10 = 288x224 times that\n");
    fprintf(f, "internal_scale=%d\nfullscreen=%d\nwindow_scale=%d\n", cfg.internal_scale, cfg.fullscreen, cfg.window_scale);
    fprintf(f, "; aspect: 0 = 4:3 like the arcade monitor, 1 = square pixels, 2 = stretch\n");
    fprintf(f, "aspect=%d\nscanlines=%d\nsmooth=%d\nvsync=%d\nshow_fps=%d\n", cfg.aspect, cfg.scanlines, cfg.smooth, cfg.vsync, cfg.show_fps);
    fprintf(f, "; crt: 0 = off, 1 = CRT (flat), 2 = CRT (curved; light guns aim best with flat)\ncrt=%d\n", cfg.crt);
    fprintf(f, "; renderer: 0 = GPU (OpenGL), 1 = CPU\nrenderer=%d\n; game_speed: 0 = match the display refresh (smoothest), 1 = exact arcade speed 60.61 Hz\ngame_speed=%d\n; fps_cap (display frame rate): 0 = VSync, 1 = 60, 2 = 120, 3 = 144, 4 = unlimited. The game itself always runs at 60.61 Hz\nfps_cap=%d\n", cfg.renderer, cfg.game_speed, cfg.fps_cap);
    fprintf(f, "[audio]\nvolume=%d\nmute_unfocused=%d\npause_unfocused=%d\n", cfg.volume, cfg.mute_unfocused, cfg.pause_unfocused);
    fprintf(f, "[guns]\n; gun_mode: 0 = mouse / one Sinden gun, 1 = two Sinden guns (each gun is its own device)\n");
    fprintf(f, "gun_mode=%d\nsinden_border=%d\nshow_cursor=%d\n; hide_crosshair: 1 = the game draws no crosshairs (aim with the light gun alone)\nhide_crosshair=%d\n", cfg.gun_mode, cfg.sinden_border, cfg.show_cursor, cfg.hide_crosshair);
    fprintf(f, "[game]\n; free_play: 1 = a credit is added automatically, just press Start\nfree_play=%d\nstate_slot=%d\ndrugs_message=%d\nsteer_speed=%.2f\nrom_path=%s\n", cfg.free_play, cfg.state_slot, cfg.drugs_message, cfg.steer_speed, cfg.rom_path);
    dev_save(f);
    fclose(f);
}

/* ================================================================== */
/* controls (controls.ini, SDL key names)                              */
/* ================================================================== */
enum {
    A_STEER_LEFT, A_STEER_RIGHT, A_GAS, A_BRAKE, A_P1_FIRE, A_P2_FIRE, A_START1, A_START2,
    A_COIN1, A_COIN2, A_SERVICE_COIN, A_TEST, A_P2_LEFT, A_P2_RIGHT, A_P2_UP, A_P2_DOWN, A_COUNT
};
static const char *action_names[A_COUNT] = {
    "steer_left", "steer_right", "gas", "brake", "p1_fire", "p2_fire", "start1", "start2",
    "coin1", "coin2", "service_coin", "test_mode_toggle", "p2_aim_left", "p2_aim_right", "p2_aim_up", "p2_aim_down"
};
static const char *action_defaults[A_COUNT] = {
    "Left,A", "Right,D", "Up,W", "Down,S", "Space", "Right Ctrl", "1,Return", "2",
    "5,C", "6", "F4", "F2", "J", "L", "I", "K"
};
#define MAX_BIND 4
static SDL_Scancode binds[A_COUNT][MAX_BIND];

static void parse_binds(int a, const char *list)
{
    for (int i = 0; i < MAX_BIND; i++) binds[a][i] = SDL_SCANCODE_UNKNOWN;
    char buf[256]; snprintf(buf, sizeof buf, "%s", list);
    int n = 0;
    for (char *tok = strtok(buf, ","); tok && n < MAX_BIND; tok = strtok(NULL, ",")) {
        trim(tok);
        SDL_Scancode sc = SDL_GetScancodeFromName(tok);
        if (sc != SDL_SCANCODE_UNKNOWN) binds[a][n++] = sc;
    }
}

static void load_controls(void)
{
    for (int a = 0; a < A_COUNT; a++) parse_binds(a, action_defaults[a]);
    char p[1100]; path_in_base(p, sizeof p, "controls.ini");
    FILE *f = fopen(p, "r");
    if (!f) {
        f = fopen(p, "w");
        if (f) {
            fprintf(f, "; Lucky & Wild keyboard controls. Use key names, up to 4 per action, separated by commas.\n");
            fprintf(f, "; Examples of names: A, Left, Right Ctrl, Left Shift, Space, Return, Keypad 5, F4\n");
            fprintf(f, "; The mouse always aims player 1's gun (left button fires). See CONTROLS.md.\n");
            for (int a = 0; a < A_COUNT; a++) fprintf(f, "%s=%s\n", action_names[a], action_defaults[a]);
            fclose(f);
        }
        return;
    }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='); if (!eq || line[0] == ';' || line[0] == '#') continue;
        *eq = 0; char *k = line, *v = eq + 1; trim(k); trim(v);
        for (int a = 0; a < A_COUNT; a++) if (!strcmp(k, action_names[a])) parse_binds(a, v);
    }
    fclose(f);
}

static bool action_down(const Uint8 *ks, int a)
{
    for (int i = 0; i < MAX_BIND; i++) if (binds[a][i] != SDL_SCANCODE_UNKNOWN && ks[binds[a][i]]) return true;
    return false;
}

/* ================================================================== */
/* globals                                                             */
/* ================================================================== */
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex, *scan_tex, *font_tex;
static int tex_w, tex_h, scan_tex_h;
static lw_roms roms;
static lw_machine machine;
static lw_controls ctl;
static bool menu_open, paused, focused = true, quit;
static char osd_text[128]; static Uint32 osd_until;
static SDL_Rect game_rect;
static int auto_scale = 4;
static double fps_measured, fps_display = 60, fps_game = 60;
static bool use_gl, gpu_ok;
static SDL_GLContext glctx;
static unsigned gpu_tex;

static void out_size(int *w, int *h)
{
    if (use_gl) SDL_GL_GetDrawableSize(win, w, h); else SDL_GetRendererOutputSize(ren, w, h);
}

static void osd(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(osd_text, sizeof osd_text, fmt, ap); va_end(ap);
    osd_until = SDL_GetTicks() + 2500;
}

static void error_box(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Lucky & Wild", msg, NULL);
}

/* ================================================================== */
/* ROM discovery                                                        */
/* ================================================================== */
static bool file_exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) { fclose(f); return true; } return false; }

static bool ask_for_zip(char *out, size_t n)
{
#ifdef _WIN32
    OPENFILENAMEA ofn; char buf[1024] = "luckywld.zip";
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFilter = "Lucky & Wild ROM set (luckywld.zip)\0luckywld.zip;*.zip\0All files\0*.*\0";
    ofn.lpstrFile = buf; ofn.nMaxFile = sizeof buf;
    ofn.lpstrTitle = "Find your Lucky & Wild ROM set (luckywld.zip)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameA(&ofn)) { snprintf(out, n, "%s", buf); return true; }
#else
    (void)out; (void)n;
#endif
    return false;
}

static bool find_roms(char *zip, size_t zn, char *mcu, size_t mn)
{
    char p[1100];
    path_in_base(p, sizeof p, "luckywld.zip");
    if (file_exists(p)) snprintf(zip, zn, "%s", p);
    else {
        path_in_base(p, sizeof p, "roms/luckywld.zip");
        if (file_exists(p)) snprintf(zip, zn, "%s", p);
        else if (cfg.rom_path[0] && file_exists(cfg.rom_path)) snprintf(zip, zn, "%s", cfg.rom_path);
        else {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Lucky & Wild",
                "Lucky & Wild needs your MAME ROM set, luckywld.zip.\n\nPick it in the next window. "
                "namcoc68.zip (the I/O chip ROM) must be in the same folder.", NULL);
            if (!ask_for_zip(zip, zn)) return false;
            snprintf(cfg.rom_path, sizeof cfg.rom_path, "%s", zip);
        }
    }
    /* namcoc68.zip next to luckywld.zip, or next to the exe */
    snprintf(p, sizeof p, "%s", zip);
    char *slash = strrchr(p, '\\'); char *s2 = strrchr(p, '/'); if (s2 > slash) slash = s2;
    if (slash) snprintf(slash + 1, sizeof p - (slash + 1 - p), "namcoc68.zip"); else snprintf(p, sizeof p, "namcoc68.zip");
    if (file_exists(p)) snprintf(mcu, mn, "%s", p);
    else { path_in_base(p, sizeof p, "namcoc68.zip"); snprintf(mcu, mn, "%s", p); }
    return true;
}

/* ================================================================== */
/* NVRAM                                                                */
/* ================================================================== */
static void nvram_path(char *p, size_t n) { path_in_base(p, n, "nvram/luckywld.nv"); }
static void load_nvram(void)
{
    char p[1100]; nvram_path(p, sizeof p);
    FILE *f = fopen(p, "rb"); if (!f) return;
    u8 buf[0x2000];
    if (fread(buf, 1, sizeof buf, f) == sizeof buf) memcpy(machine.nvram, buf, sizeof buf);
    fclose(f);
}
static void save_nvram(void)
{
    char d[1100]; path_in_base(d, sizeof d, "nvram");
#ifdef _WIN32
    CreateDirectoryA(d, NULL);
#else
    char cmd[1200]; snprintf(cmd, sizeof cmd, "mkdir -p '%s'", d); if (system(cmd)) {}
#endif
    char p[1100]; nvram_path(p, sizeof p);
    FILE *f = fopen(p, "wb"); if (!f) return;
    fwrite(machine.nvram, 1, sizeof machine.nvram, f); fclose(f);
}

/* ================================================================== */
/* save states (states/slotN.lws)                                       */
/* ================================================================== */
static void make_dir(const char *name)
{
    char d[1100]; path_in_base(d, sizeof d, name);
#ifdef _WIN32
    CreateDirectoryA(d, NULL);
#else
    char cmd[1200]; snprintf(cmd, sizeof cmd, "mkdir -p '%s'", d); if (system(cmd)) {}
#endif
}
static void state_path(char *p, size_t n, int slot, bool tmp)
{
    char name[64]; snprintf(name, sizeof name, "states/slot%d.lws%s", slot, tmp ? ".tmp" : "");
    path_in_base(p, n, name);
}
static bool state_exists(int slot) { char p[1100]; state_path(p, sizeof p, slot, false); FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static bool new_frame, step_one;
static void save_state(void)
{
    u8 *buf; size_t len;
    if (!lw_state_save(&machine, &buf, &len)) { osd("Could not save state"); return; }
    make_dir("states");
    char p[1100], t[1100]; state_path(p, sizeof p, cfg.state_slot, false); state_path(t, sizeof t, cfg.state_slot, true);
    FILE *f = fopen(t, "wb");
    bool ok = f && fwrite(buf, 1, len, f) == len;
    if (f) ok = (fclose(f) == 0) && ok;
    free(buf);
    if (ok) {
#ifdef _WIN32
        ok = MoveFileExA(t, p, MOVEFILE_REPLACE_EXISTING) != 0;
#else
        ok = rename(t, p) == 0;
#endif
    }
    if (ok) osd("Saved state to slot %d", cfg.state_slot); else { remove(t); osd("Could not write the save state file"); }
}
static void load_state(void)
{
    char p[1100]; state_path(p, sizeof p, cfg.state_slot, false);
    FILE *f = fopen(p, "rb");
    if (!f) { osd("Slot %d is empty", cfg.state_slot); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *buf = n > 0 ? malloc((size_t)n) : NULL;
    bool ok = buf && fread(buf, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (ok) ok = lw_state_load(&machine, buf, (size_t)n);
    free(buf);
    if (ok) { ctl.fp_phase = 0; new_frame = true; step_one = true; osd("Loaded state from slot %d", cfg.state_slot); }
    else osd("Slot %d is from a different version and can't be loaded", cfg.state_slot);
}
static void next_slot(int dir)
{
    cfg.state_slot = (cfg.state_slot - 1 + 9 + dir) % 9 + 1;
    osd("State slot %d%s", cfg.state_slot, state_exists(cfg.state_slot) ? "" : " (empty)");
}

/* ================================================================== */
/* video helpers                                                        */
/* ================================================================== */
static int effective_scale(void)
{
    if (cfg.internal_scale > 0) return cfg.internal_scale;
    return auto_scale;
}

static void update_auto_scale(void)
{
    int w, h; out_size(&w, &h);
    int s = (h + LW_VIS_H - 1) / LW_VIS_H;        /* enough lines to cover the window */
    if (s < 2) s = 2;
    if (s > 10) s = 10;
    auto_scale = s;
}

static void ensure_texture(void)
{
    int s = effective_scale();
    if (lw_video_scale() != s) lw_video_set_scale(s);
    if (use_gl) return;
    int w, h; lw_video_frame(&w, &h);
    if (tex && w == tex_w && h == tex_h) return;
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    tex_w = w; tex_h = h;
}

static void make_scanline_texture(void)
{
    if (scan_tex) SDL_DestroyTexture(scan_tex);
    scan_tex_h = LW_VIS_H * 4;
    scan_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, scan_tex_h);
    u32 px[LW_VIS_H * 4];
    /* each arcade line: bright, bright, dim, dim (darkening falls between lines) */
    for (int i = 0; i < scan_tex_h; i++) {
        int ph = i & 3;
        u8 a = ph == 3 ? 255 : ph == 2 ? 110 : 0;
        px[i] = (u32)a << 24;
    }
    SDL_UpdateTexture(scan_tex, NULL, px, 4);
    SDL_SetTextureBlendMode(scan_tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(scan_tex, SDL_ScaleModeLinear);
}

static void make_font_texture(void)
{
    int gw = 9, gh = 16;
    u32 *px = calloc(95 * gw * gh, 4);
    for (int c = 0; c < 95; c++)
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++)
                if (font9x16[c][y] & (1 << (8 - x))) px[y * 95 * gw + c * gw + x] = 0xffffffff;
    font_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 95 * gw, gh);
    SDL_UpdateTexture(font_tex, NULL, px, 95 * gw * 4);
    SDL_SetTextureBlendMode(font_tex, SDL_BLENDMODE_BLEND);
    free(px);
}

static void draw_text_sdl(int x, int y, int scale, u32 rgb, const char *s)
{
    SDL_SetTextureColorMod(font_tex, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
    for (; *s; s++) {
        int c = (unsigned char)*s; if (c < 32 || c > 126) c = '?';
        SDL_Rect src = { (c - 32) * 9, 0, 9, 16 }, dst = { x, y, 9 * scale, 16 * scale };
        SDL_RenderCopy(ren, font_tex, &src, &dst);
        x += 9 * scale;
    }
}

static void draw_text(int x, int y, int scale, u32 rgb, const char *s)
{
    if (use_gl) glp_text(x, y, scale, rgb, s); else draw_text_sdl(x, y, scale, rgb, s);
}
static void fill_rect(int x, int y, int w, int h, u32 argb)
{
    if (use_gl) { glp_fill(x, y, w, h, argb); return; }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, (argb >> 16) & 255, (argb >> 8) & 255, argb & 255, argb >> 24);
    SDL_Rect r = { x, y, w, h }; SDL_RenderFillRect(ren, &r);
}
static void outline_rect(int x, int y, int w, int h, u32 argb)
{
    if (use_gl) { glp_rect_outline(x, y, w, h, argb); return; }
    SDL_SetRenderDrawColor(ren, (argb >> 16) & 255, (argb >> 8) & 255, argb & 255, argb >> 24);
    SDL_Rect r = { x, y, w, h }; SDL_RenderDrawRect(ren, &r);
}

static void compute_game_rect(void)
{
    int w, h; out_size(&w, &h);
    int bx = 0, by = 0;
    if (cfg.sinden_border > 0) {
        int b = (int)(h * cfg.sinden_border / 1000.0 + 0.5); if (b < 2) b = 2;
        bx = by = b;
    }
    int aw = w - 2 * bx, ah = h - 2 * by;
    double ar = cfg.aspect == 0 ? 4.0 / 3.0 : cfg.aspect == 1 ? (double)LW_VIS_W / LW_VIS_H : (double)aw / ah;
    int gw = aw, gh = (int)(aw / ar + 0.5);
    if (gh > ah) { gh = ah; gw = (int)(ah * ar + 0.5); }
    game_rect.x = (w - gw) / 2; game_rect.y = (h - gh) / 2; game_rect.w = gw; game_rect.h = gh;
}

static void window_size_for_scale(int s, int *w, int *h)
{
    *h = LW_VIS_H * s;
    *w = cfg.aspect == 1 ? LW_VIS_W * s : (*h * 4 + 2) / 3;
}

static void set_fullscreen(int on)
{
    cfg.fullscreen = on;
    SDL_SetWindowFullscreen(win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    if (!on) {
        int w, h; window_size_for_scale(cfg.window_scale, &w, &h);
        SDL_SetWindowSize(win, w, h);
        SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

static void apply_cursor(void)
{
    bool show = cfg.show_cursor || menu_open;
    SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE);
}

/* ================================================================== */
/* menu                                                                 */
/* ================================================================== */
enum { M_RENDER, M_CORE, M_RES, M_FULL, M_WIN, M_ASPECT, M_SMOOTH, M_SCAN, M_CRT, M_VSYNC, M_SPEED, M_FPS, M_VOL, M_MUTE, M_PAUSE,
       M_GUNMODE, M_BORDER, M_CURSOR, M_CROSSHAIR, M_ASSIGN, M_AIM, M_AIMSPD, M_PADMAP, M_RUMBLE, M_WHEEL, M_WHEELSENS, M_FFB, M_STEER, M_FREEPLAY, M_DRUGS, M_SLOT, M_SAVE, M_LOAD, M_TEST, M_RESET, M_QUIT, M_COUNT };
static int menu_sel;

static void menu_label(int i, char *out, size_t n)
{
    int s = effective_scale();
    switch (i) {
    case M_RENDER: snprintf(out, n, "Renderer              %s", cfg.renderer == 0 ? (gpu_ok ? "GPU (OpenGL)" : "GPU (not available)") : "CPU"); break;
    case M_CORE: snprintf(out, n, "68000 code            %s", !lw_recomp_available() ? "Interpreted (not in this build)" : lw_recomp_enabled ? "Recompiled (native C)" : "Interpreted (Musashi)"); break;
    case M_SPEED: snprintf(out, n, "Game speed            %s", cfg.game_speed ? "Exact arcade (60.61 Hz)" : "Match display (smooth)"); break;
    case M_RES:
        if (cfg.internal_scale == 0) snprintf(out, n, "Internal resolution   Auto (%dx = %dx%d)", s, LW_VIS_W * s, LW_VIS_H * s);
        else snprintf(out, n, "Internal resolution   %dx = %dx%d", s, LW_VIS_W * s, LW_VIS_H * s);
        break;
    case M_FULL: snprintf(out, n, "Fullscreen            %s", cfg.fullscreen ? "On (borderless)" : "Off"); break;
    case M_WIN: { int w, h; window_size_for_scale(cfg.window_scale, &w, &h); snprintf(out, n, "Window size           %dx%d", w, h); break; }
    case M_ASPECT: snprintf(out, n, "Aspect ratio          %s", cfg.aspect == 0 ? "4:3 (arcade monitor)" : cfg.aspect == 1 ? "Square pixels" : "Stretch to fill"); break;
    case M_SMOOTH: snprintf(out, n, "Final scaling         %s", cfg.smooth ? "Smooth" : "Sharp (nearest)"); break;
    case M_SCAN: snprintf(out, n, "Scanlines             %s%d%%", cfg.scanlines ? "" : "Off ", cfg.scanlines); break;
    case M_VSYNC: { static const char *c[5] = { "VSync (monitor rate)", "60 fps", "120 fps", "144 fps", "Unlimited" };
        snprintf(out, n, "Display frame rate    %s", c[cfg.fps_cap % 5]); break; }
    case M_CRT: snprintf(out, n, "CRT effect            %s", !use_gl ? "Off (needs OpenGL)" : cfg.crt == 1 ? "On (flat screen)" : cfg.crt == 2 ? "On (curved screen)" : "Off"); break;
    case M_CROSSHAIR: snprintf(out, n, "Crosshairs            %s", cfg.hide_crosshair ? "Hidden (light gun)" : "Shown"); break;
    case M_PADMAP: { char f2[64]; pad_map_describe(PA_FIRE, f2, sizeof f2);
        snprintf(out, n, "Controller buttons    Fire: %.24s  (Enter remap)", f2); break; }
    case M_RUMBLE: snprintf(out, n, "Controller rumble     %s", dcfg.rumble == 0 ? "Off" : dcfg.rumble == 1 ? "Light" : "Strong"); break;
    case M_FFB: snprintf(out, n, "Wheel force feedback  %s", dcfg.wheel_ffb == 0 ? "Off" : dcfg.wheel_ffb == 1 ? "Light" : dcfg.wheel_ffb == 2 ? "Medium" : "Strong"); break;
    case M_FPS: snprintf(out, n, "Show FPS              %s", cfg.show_fps ? "On" : "Off"); break;
    case M_VOL: snprintf(out, n, "Volume                %d%%", cfg.volume); break;
    case M_MUTE: snprintf(out, n, "Mute when unfocused   %s", cfg.mute_unfocused ? "On" : "Off"); break;
    case M_PAUSE: snprintf(out, n, "Pause when unfocused  %s", cfg.pause_unfocused ? "On" : "Off"); break;
    case M_GUNMODE: snprintf(out, n, "Gun mode              %s", cfg.gun_mode ? "Two Sinden guns" : "Mouse / one Sinden gun"); break;
    case M_BORDER: snprintf(out, n, "Sinden border         %s", cfg.sinden_border ? (cfg.sinden_border <= 10 ? "Thin" : cfg.sinden_border <= 20 ? "Medium" : "Thick") : "Off"); break;
    case M_CURSOR: snprintf(out, n, "Windows cursor        %s", cfg.show_cursor ? "Shown" : "Hidden"); break;
#ifdef _WIN32
    case M_ASSIGN: snprintf(out, n, "Re-assign Sinden guns (%d found)", rawgun_count()); break;
#else
    case M_ASSIGN: snprintf(out, n, "Re-assign Sinden guns"); break;
#endif
    case M_AIM: snprintf(out, n, "Controller aiming     %s", dcfg.aim_mode ? "Stick position = crosshair" : "Stick moves crosshair"); break;
    case M_AIMSPD: snprintf(out, n, "Controller aim speed  %.2f", dcfg.aim_speed); break;
    case M_WHEEL: if (dcfg.wheel_guid[0]) snprintf(out, n, "Racing wheel          %.30s%s  (Enter: set up again, Left: remove)", dcfg.wheel_name, dev_wheel_connected() ? "" : " - not connected");
                  else snprintf(out, n, "Racing wheel          Not set up  (Enter: set up)"); break;
    case M_WHEELSENS: snprintf(out, n, "Wheel sensitivity     %.2f", dcfg.wheel_sens); break;
    case M_STEER: snprintf(out, n, "Keyboard steering     %.1f", cfg.steer_speed); break;
    case M_DRUGS: snprintf(out, n, "\"Winners Don't Use Drugs\" %s", cfg.drugs_message ? "Shown" : "Hidden"); break;
    case M_FREEPLAY: snprintf(out, n, "Free play             %s", cfg.free_play ? "On (just press Start)" : "Off (insert coins)"); break;
    case M_SLOT: snprintf(out, n, "Save state slot       %d%s", cfg.state_slot, state_exists(cfg.state_slot) ? "" : " (empty)"); break;
    case M_SAVE: snprintf(out, n, "Save state            (F5)"); break;
    case M_LOAD: snprintf(out, n, "Load state            (F7)"); break;
    case M_TEST: snprintf(out, n, "Service / test mode   %s", ctl.test_mode ? "On" : "Off"); break;
    case M_RESET: snprintf(out, n, "Reset game"); break;
    case M_QUIT: snprintf(out, n, "Quit"); break;
    }
}

static void game_reset(void)
{
    lw_machine_reset(&machine);
    osd("Game reset");
}

static void menu_change(int i, int dir)
{
    switch (i) {
    case M_RENDER: cfg.renderer = !cfg.renderer; lw_video_set_gpu(cfg.renderer == 0 && gpu_ok); break;
    case M_SPEED: cfg.game_speed = !cfg.game_speed; break;
    case M_CORE: lw_recomp_enabled = !lw_recomp_enabled; osd("68000 code: %s", lw_recomp_enabled ? "recompiled" : "interpreted"); break;
    case M_RES: cfg.internal_scale += dir; if (cfg.internal_scale < 0) cfg.internal_scale = 10; if (cfg.internal_scale > 10) cfg.internal_scale = 0; break;
    case M_FULL: set_fullscreen(!cfg.fullscreen); break;
    case M_WIN: cfg.window_scale += dir; if (cfg.window_scale < 1) cfg.window_scale = 1; if (cfg.window_scale > 9) cfg.window_scale = 9; if (!cfg.fullscreen) set_fullscreen(0); break;
    case M_ASPECT: cfg.aspect = (cfg.aspect + 3 + dir) % 3; break;
    case M_SMOOTH: cfg.smooth = !cfg.smooth; break;
    case M_SCAN: cfg.scanlines += dir * 10; if (cfg.scanlines < 0) cfg.scanlines = 100; if (cfg.scanlines > 100) cfg.scanlines = 0; break;
    case M_VSYNC: cfg.fps_cap = (cfg.fps_cap + 5 + dir) % 5; cfg.vsync = cfg.fps_cap == 0;
        if (use_gl) SDL_GL_SetSwapInterval(cfg.vsync); else SDL_RenderSetVSync(ren, cfg.vsync); break;
    case M_FPS: cfg.show_fps = !cfg.show_fps; break;
    case M_CRT: cfg.crt = (cfg.crt + 3 + dir) % 3; break;
    case M_CROSSHAIR: cfg.hide_crosshair = !cfg.hide_crosshair; lw_hide_crosshair = cfg.hide_crosshair; break;
    case M_PADMAP: if (dir < 0) { map_reset_defaults(); osd("Controller buttons back to defaults"); }
                   else { map_start(); if (map_active()) { menu_open = false; apply_cursor(); } else osd("No controller connected"); } break;
    case M_RUMBLE: dcfg.rumble = (dcfg.rumble + 3 + dir) % 3; break;
    case M_FFB: dcfg.wheel_ffb = (dcfg.wheel_ffb + 4 + dir) % 4; break;
    case M_VOL: cfg.volume += dir * 10; if (cfg.volume < 0) cfg.volume = 0; if (cfg.volume > 100) cfg.volume = 100; break;
    case M_MUTE: cfg.mute_unfocused = !cfg.mute_unfocused; break;
    case M_PAUSE: cfg.pause_unfocused = !cfg.pause_unfocused; break;
    case M_GUNMODE: cfg.gun_mode = !cfg.gun_mode; break;
    case M_BORDER: { static const int steps[4] = { 0, 10, 20, 35 }; int k = 0; for (int j = 0; j < 4; j++) if (steps[j] == cfg.sinden_border) k = j;
        k = (k + 4 + dir) % 4; cfg.sinden_border = steps[k]; break; }
    case M_CURSOR: cfg.show_cursor = !cfg.show_cursor; break;
#ifdef _WIN32
    case M_ASSIGN: rawgun_reset_assignments(); osd("Pull the trigger on Lucky's gun first, then Wild's"); break;
#endif
    case M_AIM: dcfg.aim_mode = !dcfg.aim_mode; break;
    case M_AIMSPD: dcfg.aim_speed += dir * 0.25; if (dcfg.aim_speed < 0.25) dcfg.aim_speed = 0.25; if (dcfg.aim_speed > 3) dcfg.aim_speed = 3; break;
    case M_WHEEL: if (dir < 0) { wiz_clear(); osd("Racing wheel setup removed"); } else { menu_open = false; apply_cursor(); wiz_start(); } break;
    case M_WHEELSENS: dcfg.wheel_sens += dir * 0.25; if (dcfg.wheel_sens < 0.5) dcfg.wheel_sens = 0.5; if (dcfg.wheel_sens > 4) dcfg.wheel_sens = 4; break;
    case M_STEER: cfg.steer_speed += dir * 0.5; if (cfg.steer_speed < 1) cfg.steer_speed = 1; if (cfg.steer_speed > 8) cfg.steer_speed = 8; break;
    case M_DRUGS: cfg.drugs_message = !cfg.drugs_message; break;
    case M_FREEPLAY: cfg.free_play = !cfg.free_play; break;
    case M_SLOT: cfg.state_slot = (cfg.state_slot - 1 + 9 + dir) % 9 + 1; break;
    case M_SAVE: save_state(); menu_open = false; apply_cursor(); break;
    case M_LOAD: load_state(); menu_open = false; apply_cursor(); break;
    case M_TEST: ctl.test_mode = !ctl.test_mode; break;
    case M_RESET: game_reset(); menu_open = false; break;
    case M_QUIT: quit = true; break;
    }
    save_settings();
}

static void draw_menu(void)
{
    int w, h; out_size(&w, &h);
    /* largest text size that fits; scroll the list if even the smallest does not */
    int sc = 3;
    while (sc > 1 && ((M_COUNT + 4) * 17 * sc > h * 0.94 || 64 * 9 * sc > w * 0.96)) sc--;
    int lh = 17 * sc, mw = 64 * 9 * sc;
    if (mw > w - 8) mw = w - 8;
    int rows = M_COUNT;
    int max_rows = (int)(h * 0.94) / lh - 4;
    if (max_rows < 3) max_rows = 3;
    if (rows > max_rows) rows = max_rows;
    static int first;
    if (menu_sel < first) first = menu_sel;
    if (menu_sel >= first + rows) first = menu_sel - rows + 1;
    if (first > M_COUNT - rows) first = M_COUNT - rows;
    if (first < 0) first = 0;
    int mh = (rows + 4) * lh;
    int x0 = (w - mw) / 2, y0 = (h - mh) / 2;
    fill_rect(x0 - 12 * sc, y0 - 8 * sc, mw + 24 * sc, mh + 16 * sc, 0xd7000000);
    outline_rect(x0 - 12 * sc, y0 - 8 * sc, mw + 24 * sc, mh + 16 * sc, 0xffffc828);
    draw_text(x0, y0, sc, 0xffc828, "LUCKY & WILD RELOADED HD  -  OPTIONS");
    for (int r = 0; r < rows; r++) {
        int i = first + r;
        char lab[160]; menu_label(i, lab, sizeof lab);
        int y = y0 + (r + 2) * lh;
        if (i == menu_sel) fill_rect(x0 - 4 * sc, y - 1 * sc, mw + 8 * sc, lh, 0x46ffc828);
        draw_text(x0, y, sc, i == menu_sel ? 0xffffff : 0xb8b8b8, lab);
    }
    if (first > 0) draw_text(x0 + mw - 9 * sc, y0 + 1 * lh, sc, 0xffc828, "^");
    if (first + rows < M_COUNT) draw_text(x0 + mw - 9 * sc, y0 + (rows + 2) * lh, sc, 0xffc828, "v");
    draw_text(x0, y0 + (rows + 2) * lh + 4 * sc, sc, 0x88aaff, "Up/Down select   Left/Right change   F1/Esc close");
}

/* ================================================================== */
/* audio                                                                */
/* ================================================================== */
static SDL_AudioDeviceID audio_dev;
static double audio_ratio = 1.0;

static void audio_open(void)
{
    SDL_AudioSpec want = { 0 }, have;
    want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_dev) SDL_PauseAudioDevice(audio_dev, 0);
}

static double frame_interval_est = 1.0 / LW_FPS;   /* real seconds per emulated frame */
static double queue_ema = -1;

static void audio_push(void)
{
    if (!audio_dev) { s16 tmp[4096 * 2]; while (lw_sound_pull(tmp, 4096) > 0) {} return; }
    static s16 buf[8192 * 2];
    int n;
    while ((n = lw_sound_pull(buf, 8192)) > 0) SDL_QueueAudio(audio_dev, buf, (Uint32)(n * 4));
    /* The game's audio is generated at a constant rate that matches how fast frames are
       really shown; only a very slow, tiny correction absorbs clock drift so the pitch
       never wobbles. */
    double queued = SDL_GetQueuedAudioSize(audio_dev) / 4.0;
    double target = 48000.0 * 0.06;                     /* ~60 ms of audio queued */
    if (queued > 48000.0 * 0.5) { SDL_ClearQueuedAudio(audio_dev); queued = 0; queue_ema = -1; }
    if (queue_ema < 0) queue_ema = queued;
    queue_ema += (queued - queue_ema) * 0.01;
    double err = (target - queue_ema) / target;
    audio_ratio = 1.0 + err * 0.004;
    if (audio_ratio < 0.995) audio_ratio = 0.995;
    if (audio_ratio > 1.005) audio_ratio = 1.005;
    lw_sound_set_frame_samples(48000.0 * frame_interval_est * audio_ratio);
}

/* ================================================================== */
/* input gathering                                                      */
/* ================================================================== */
static bool window_to_native(int wx, int wy, double *nx, double *ny)
{
    int ww, wh, ow, oh;
    SDL_GetWindowSize(win, &ww, &wh);
    out_size(&ow, &oh);
    double px = wx * (double)ow / ww, py = wy * (double)oh / wh;
    *nx = (px - game_rect.x) / game_rect.w * LW_VIS_W;
    *ny = (py - game_rect.y) / game_rect.h * LW_VIS_H;
    return *nx >= 0 && *nx < LW_VIS_W && *ny >= 0 && *ny < LW_VIS_H;
}

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static void gather_input(double dt)
{
    const Uint8 *ks = SDL_GetKeyboardState(NULL);
    bool blocked = menu_open || wiz_active() || map_active();
    ctl.steer_left = !blocked && action_down(ks, A_STEER_LEFT);
    ctl.steer_right = !blocked && action_down(ks, A_STEER_RIGHT);
    ctl.gas = !blocked && action_down(ks, A_GAS);
    ctl.brake = !blocked && action_down(ks, A_BRAKE);
    ctl.start1 = !blocked && action_down(ks, A_START1);
    ctl.start2 = !blocked && action_down(ks, A_START2);
    ctl.coin1 = !blocked && action_down(ks, A_COIN1);
    ctl.coin2 = !blocked && action_down(ks, A_COIN2);
    ctl.service_coin = !blocked && action_down(ks, A_SERVICE_COIN);
    ctl.steer_speed = cfg.steer_speed;
    ctl.drugs_message = cfg.drugs_message;
    ctl.free_play = cfg.free_play;
    ctl.analog_steer_active = ctl.analog_gas_active = ctl.analog_brake_active = false;

    int ymin, ymax; lw_gun_screen_range(&ymin, &ymax);

    /* P1 gun: mouse (a single Sinden in mouse mode moves this cursor too) */
    int mx, my; Uint32 mb = SDL_GetMouseState(&mx, &my);
    double nx, ny;
    bool inside = window_to_native(mx, my, &nx, &ny);
    ctl.gun[0].valid = true;
    ctl.gun[0].x = clampd(nx, 0, LW_VIS_W - 1);
    ctl.gun[0].y = clampd(ny, ymin, ymax);
    ctl.gun[0].trigger = !blocked && (((mb & SDL_BUTTON_LMASK) && (inside || cfg.fullscreen)) || action_down(ks, A_P1_FIRE));

    { static int lmx = -1, lmy = -1; if (mx != lmx || my != lmy) { if (lmx >= 0) dev_mouse_moved(); lmx = mx; lmy = my; } }
    /* P2 gun: keyboard aiming by default */
    static double p2x = 200, p2y = 120;
    if (!blocked) {
        double sp = 220 * dt;
        if (action_down(ks, A_P2_LEFT)) p2x -= sp;
        if (action_down(ks, A_P2_RIGHT)) p2x += sp;
        if (action_down(ks, A_P2_UP)) p2y -= sp;
        if (action_down(ks, A_P2_DOWN)) p2y += sp;
    }
    p2x = clampd(p2x, 0, LW_VIS_W - 1); p2y = clampd(p2y, ymin, ymax);
    ctl.gun[1].valid = true; ctl.gun[1].x = p2x; ctl.gun[1].y = p2y;
    ctl.gun[1].trigger = !blocked && action_down(ks, A_P2_FIRE);

    /* controllers and racing wheel */
    dev_apply(&ctl, dt, blocked || wiz_active(), ymin, ymax);

#ifdef _WIN32
    /* two Sinden guns: each one is its own absolute-positioning device */
    if (cfg.gun_mode == 1) {
        for (int p = 0; p < 2; p++) {
            int sx, sy; bool trig;
            if (rawgun_get(p, &sx, &sy, &trig)) {
                POINT pt = { sx, sy };
                SDL_SysWMinfo info; SDL_VERSION(&info.version);
                if (SDL_GetWindowWMInfo(win, &info)) ScreenToClient(info.info.win.window, &pt);
                double gx, gy;
                window_to_native(pt.x, pt.y, &gx, &gy);
                ctl.gun[p].x = clampd(gx, 0, LW_VIS_W - 1);
                ctl.gun[p].y = clampd(gy, ymin, ymax);
                ctl.gun[p].trigger = !blocked && (trig || (p == 1 && action_down(ks, A_P2_FIRE)));
                if (p == 0) ctl.gun[0].trigger = ctl.gun[0].trigger || (!blocked && action_down(ks, A_P1_FIRE));
            }
        }
    }
#endif
}

/* ================================================================== */
/* frame presentation                                                   */
/* ================================================================== */
static void draw_overlays(int h)
{
    int sc = h >= 1400 ? 3 : h >= 800 ? 2 : 1;
    if (menu_open) draw_menu();
    if (wiz_active()) {
        const char *ln[8]; char bufs[6][160]; int n = wiz_lines(ln, bufs);
        char live[200]; wiz_live(live, sizeof live);
        int w2 = game_rect.w - 40 * sc, x0 = game_rect.x + 20 * sc, y0 = game_rect.y + game_rect.h / 3;
        fill_rect(x0 - 10 * sc, y0 - 10 * sc, w2 + 20 * sc, (n + 2) * 20 * sc + 20 * sc, 0xe0000000);
        outline_rect(x0 - 10 * sc, y0 - 10 * sc, w2 + 20 * sc, (n + 2) * 20 * sc + 20 * sc, 0xffffc828);
        for (int i = 0; i < n; i++) draw_text(x0, y0 + i * 20 * sc, sc, i == 0 ? 0xffc828 : 0xffffff, ln[i]);
        if (live[0]) draw_text(x0, y0 + (n + 1) * 20 * sc, sc, 0x88aaff, live);
    }
    if (map_active()) {
        char l1[160], l2[160]; map_text(l1, sizeof l1, l2, sizeof l2);
        int x0 = game_rect.x + 20 * sc, y0 = game_rect.y + game_rect.h / 3, w2 = game_rect.w - 40 * sc;
        fill_rect(x0 - 10 * sc, y0 - 10 * sc, w2 + 20 * sc, 60 * sc, 0xe0000000);
        outline_rect(x0 - 10 * sc, y0 - 10 * sc, w2 + 20 * sc, 60 * sc, 0xffffc828);
        draw_text(x0, y0, sc, 0xffc828, l1);
        draw_text(x0, y0 + 22 * sc, sc, 0xffffff, l2);
    }
    if (paused && !menu_open) draw_text(game_rect.x + 10 * sc, game_rect.y + 10 * sc, sc, 0xffffff, "PAUSED  (P to resume)");
    if (osd_text[0] && SDL_GetTicks() < osd_until) draw_text(game_rect.x + 10 * sc, game_rect.y + game_rect.h - 26 * sc, sc, 0xffffaa, osd_text);
    if (cfg.show_fps) {
        char b[128]; snprintf(b, sizeof b, "game %.1f fps  display %.0f fps  %dx %s  %s", fps_game, fps_display, effective_scale(), lw_video_gpu() ? "GPU" : "CPU", lw_recomp_available() && lw_recomp_enabled ? "68k:recomp" : "68k:interp");
        draw_text(game_rect.x + game_rect.w - (int)strlen(b) * 9 * sc - 8 * sc, game_rect.y + 6 * sc, sc, 0x80ff80, b);
    }
}

static void present(void)
{
    compute_game_rect();
    int w, h; out_size(&w, &h);
    int t = cfg.sinden_border > 0 ? (int)(h * cfg.sinden_border / 1000.0 + 0.5) : 0;
    if (cfg.sinden_border > 0 && t < 2) t = 2;
    if (use_gl) {
        int s = effective_scale();
        if (lw_video_scale() != s) lw_video_set_scale(s);
        unsigned tex_id; bool flip = false;
        if (lw_video_gpu()) {
            const lw_gpu_frame *gf = lw_video_gpu_frame();
            if (gf && (new_frame || !gpu_tex)) gpu_tex = lw_gpu_render(gf, s);
            tex_id = gpu_tex; flip = false;
        } else {
            static unsigned cpu_tex_id; static int last_w;
            int fw, fh; const u32 *f = lw_video_frame(&fw, &fh);
            if (new_frame || !cpu_tex_id || fw != last_w) { cpu_tex_id = glp_upload(f, fw, fh); last_w = fw; }
            tex_id = cpu_tex_id;
        }
        new_frame = false;
        glp_begin(w, h);
        if (t) glp_fill(game_rect.x - t, game_rect.y - t, game_rect.w + 2 * t, game_rect.h + 2 * t, 0xffffffff);
        if (tex_id && cfg.crt) glp_game_crt(tex_id, game_rect.x, game_rect.y, game_rect.w, game_rect.h, cfg.crt);
        else if (tex_id) glp_game(tex_id, game_rect.x, game_rect.y, game_rect.w, game_rect.h, flip, cfg.smooth, cfg.scanlines / 100.0f);
        draw_overlays(h);
        SDL_GL_SwapWindow(win);
        return;
    }
    int fw, fh; const u32 *f = lw_video_frame(&fw, &fh);
    if (fw != tex_w || fh != tex_h) ensure_texture();
    SDL_UpdateTexture(tex, NULL, f, fw * 4);
    SDL_SetTextureScaleMode(tex, cfg.smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255); SDL_RenderClear(ren);
    if (t) {
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
        SDL_Rect r = { game_rect.x - t, game_rect.y - t, game_rect.w + 2 * t, game_rect.h + 2 * t };
        SDL_RenderFillRect(ren, &r);
    }
    SDL_RenderCopy(ren, tex, NULL, &game_rect);
    if (cfg.scanlines > 0) {
        SDL_SetTextureAlphaMod(scan_tex, (Uint8)(cfg.scanlines * 255 / 100));
        SDL_RenderCopy(ren, scan_tex, NULL, &game_rect);
    }
    draw_overlays(h);
    SDL_RenderPresent(ren);
}

#ifdef _WIN32
static void SDLCALL win_msg_hook(void *ud, void *hwnd, unsigned int msg, Uint64 wp, Sint64 lp)
{
    (void)ud;
    if (msg == WM_INPUT) rawgun_message(hwnd, msg, wp, lp);
}
#endif

/* ================================================================== */
int main(int argc, char **argv)
{
    (void)argc;
    /* base directory = folder of the exe */
    char *bp = SDL_GetBasePath();
    if (bp) { snprintf(base_dir, sizeof base_dir, "%s", bp); SDL_free(bp); }
    /* --data=<folder>: keep settings, saves and ROMs there (used by RecompLauncher) */
    for (int i = 1; i < argc; i++) if (!strncmp(argv[i], "--data=", 7)) {
        snprintf(base_dir, sizeof base_dir, "%s", argv[i] + 7);
        size_t l = strlen(base_dir);
        if (l && base_dir[l - 1] != '/' && base_dir[l - 1] != '\\') snprintf(base_dir + l, sizeof base_dir - l, "%s", "/");
    }
    load_settings();
    load_controls();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-scale") && i + 1 < argc) cfg.internal_scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-window")) cfg.fullscreen = 0;
        else if (!strcmp(argv[i], "-fullscreen")) cfg.fullscreen = 1;
    }

    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        error_box(SDL_GetError()); return 1;
    }

    cfg.vsync = cfg.fps_cap == 0;
    char zip[1100], mcu[1100];
    if (!find_roms(zip, sizeof zip, mcu, sizeof mcu)) { SDL_Quit(); return 1; }
    char err[256];
    if (!lw_load_roms(&roms, zip, mcu, err, sizeof err)) {
        char msg[512]; snprintf(msg, sizeof msg, "Could not load the ROMs from\n%s\n\n%s", zip, err);
        error_box(msg); cfg.rom_path[0] = 0; save_settings(); return 1;
    }
    if (!roms.have_mcu) {
        error_box("namcoc68.zip (MAME's Namco C68 I/O chip ROM, c68.bin) was not found.\n\n"
                  "Put it in the same folder as luckywld.zip or next to this program.");
        return 1;
    }
    save_settings();

    int ww, wh; window_size_for_scale(cfg.window_scale, &ww, &wh);
    /* the window always starts windowed; fullscreen is applied once everything is set up */
    Uint32 wflags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    /* OpenGL 3.3 first (needed for the GPU renderer); SDL's own renderer as a fallback */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    win = SDL_CreateWindow("Lucky & Wild Reloaded HD", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, wh, wflags | SDL_WINDOW_OPENGL);
    if (win) glctx = SDL_GL_CreateContext(win);
    if (win && glctx && lwgl_load(SDL_GL_GetProcAddress) && glp_init()) {
        use_gl = true;
        SDL_GL_SetSwapInterval(cfg.vsync ? 1 : 0);
        gpu_ok = lw_gpu_init(&roms) != 0;
        if (!gpu_ok) fprintf(stderr, "GPU renderer unavailable: %s\n", lw_gpu_error());
    } else {
        if (glctx) SDL_GL_DeleteContext(glctx);
        if (win) SDL_DestroyWindow(win);
        glctx = NULL;
        win = SDL_CreateWindow("Lucky & Wild Reloaded HD", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, wh, wflags);
        if (!win) { error_box(SDL_GetError()); return 1; }
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | (cfg.vsync ? SDL_RENDERER_PRESENTVSYNC : 0));
        if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
        if (!ren) { error_box(SDL_GetError()); return 1; }
        make_font_texture();
        make_scanline_texture();
    }
    SDL_SetWindowMinimumSize(win, LW_VIS_W, LW_VIS_H);
#ifdef _WIN32
    {
        SDL_SysWMinfo info; SDL_VERSION(&info.version);
        if (SDL_GetWindowWMInfo(win, &info)) rawgun_init(info.info.win.window);
        SDL_SetWindowsMessageHook(win_msg_hook, NULL);
    }
#endif

    int cores = SDL_GetCPUCount();
    lw_video_set_threads(cores > 2 ? cores - 1 : 1);
    lw_machine_init(&machine, &roms);
    load_nvram();
    lw_video_init();
    lw_video_set_gpu(cfg.renderer == 0 && gpu_ok);
    update_auto_scale();
    ensure_texture();
    lw_machine_reset(&machine);
    machine.video_enabled = true;
    audio_open();
    apply_cursor();

    lw_hide_crosshair = cfg.hide_crosshair;
    dev_init();
    if (cfg.fullscreen) set_fullscreen(1);
    { SDL_Event ev; while (SDL_PollEvent(&ev)) {} }

    SDL_DisplayMode dm; int refresh = 60;
    if (SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(win), &dm) == 0 && dm.refresh_rate) refresh = dm.refresh_rate;

    Uint64 freq = SDL_GetPerformanceFrequency(), last = SDL_GetPerformanceCounter();
    double acc = 0, fps_t = 0; int fps_n = 0;
    const double frame_time = 1.0 / LW_FPS;
    osd("F1 options   F5/F7 save/load state   Alt+Enter fullscreen   Esc quit");

    while (!quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: quit = true; break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) focused = true;
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) focused = false;
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) { update_auto_scale(); ensure_texture(); }
                break;
            case SDL_JOYDEVICEADDED:
            case SDL_JOYDEVICEREMOVED:
                dev_event(&e, osd);
                break;
            case SDL_KEYDOWN: {
                SDL_Keycode k = e.key.keysym.sym;
                bool alt = e.key.keysym.mod & KMOD_ALT;
                if ((k == SDLK_RETURN && alt) || k == SDLK_F11) { if (!e.key.repeat) set_fullscreen(!cfg.fullscreen); save_settings(); break; }
                if (map_active()) {
                    if (k == SDLK_ESCAPE) { map_update(2); osd("Controller remap cancelled"); }
                    break;
                }
                if (wiz_active()) {
                    if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) wiz_update(1);
                    else if (k == SDLK_ESCAPE) wiz_update(2);
                    if (!wiz_active()) save_settings();
                    break;
                }
                if (menu_open) {
                    if (k == SDLK_ESCAPE || k == SDLK_F1) { menu_open = false; apply_cursor(); }
                    else if (k == SDLK_UP) menu_sel = (menu_sel + M_COUNT - 1) % M_COUNT;
                    else if (k == SDLK_DOWN) menu_sel = (menu_sel + 1) % M_COUNT;
                    else if (k == SDLK_LEFT) menu_change(menu_sel, -1);
                    else if (k == SDLK_RIGHT || k == SDLK_RETURN || k == SDLK_SPACE) menu_change(menu_sel, +1);
                    break;
                }
                if (k == SDLK_ESCAPE) quit = true;
                else if (k == SDLK_F1) { menu_open = true; apply_cursor(); }
                else if (k == SDLK_p || k == SDLK_PAUSE) paused = !paused;
                else if (k == SDLK_F3) game_reset();
                else if (k == SDLK_F5 && !e.key.repeat) save_state();
                else if (k == SDLK_F7 && !e.key.repeat) load_state();
                else if (k == SDLK_F6 && !e.key.repeat) { next_slot((e.key.keysym.mod & KMOD_SHIFT) ? -1 : 1); save_settings(); }
                else if (!e.key.repeat) {
                    for (int i = 0; i < MAX_BIND; i++) if (binds[A_TEST][i] == e.key.keysym.scancode) {
                        ctl.test_mode = !ctl.test_mode; osd("Service / test mode %s", ctl.test_mode ? "ON" : "OFF");
                    }
                }
                break;
            }
            default: break;
            }
        }

        if (wiz_active()) { wiz_update(0); if (!wiz_active()) save_settings(); }
        if (map_active()) { map_update(0); if (!map_active()) { save_settings(); osd("Controller buttons saved"); } }
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = (double)(now - last) / freq; last = now;
        if (dt > 0.25) dt = 0.25;

        bool run = !paused && !menu_open && !(cfg.pause_unfocused && !focused);
        g_sound_volume = (cfg.mute_unfocused && !focused) ? 0.0f : cfg.volume / 100.0f;

        int frames_to_run = 0;
        bool lockstep = cfg.game_speed == 0 && cfg.fps_cap == 0 && refresh >= 59 && refresh <= 62;
        if (lockstep) frames_to_run = 1;
        else {
            acc += dt;
            while (acc >= frame_time && frames_to_run < 4) { acc -= frame_time; frames_to_run++; }
            if (acc > frame_time * 4) acc = 0;
        }
        if (run) step_one = false;
        if (run) {
            for (int i = 0; i < frames_to_run; i++) {
                gather_input(frame_time);
                lw_input_apply(&machine, &ctl, frame_time);
                lw_run_frame(&machine);
                new_frame = true;
            }
            if (frames_to_run) dev_rumble(&ctl, lw_sound_rumble(), focused);
        } else {
            gather_input(dt);
            /* a state loaded while paused: show its picture (one frame, so the
               screen is drawn from the loaded state) */
            if (step_one) { lw_input_apply(&machine, &ctl, frame_time); lw_run_frame(&machine); new_frame = true; step_one = false; }
            static Uint32 last_stop; if (SDL_GetTicks() - last_stop > 200) { dev_rumble_stop(); last_stop = SDL_GetTicks(); }
        }
        /* how much real time one emulated frame takes, for the audio rate */
        if (lockstep) {
            static double ema = 0;
            if (dt > 0.005 && dt < 0.05) ema = ema ? ema + (dt - ema) * 0.02 : dt;
            frame_interval_est = ema ? ema : 1.0 / refresh;
        } else frame_interval_est = 1.0 / LW_FPS;
        audio_push();
        present();

        fps_t += dt; fps_n += run ? frames_to_run : 0;
        if (fps_t >= 0.5) { fps_measured = fps_n / fps_t; fps_t = 0; fps_n = 0; }
        /* steady readouts: rates smoothed over about two seconds */
        if (dt > 0) {
            double a = dt / 2.0; if (a > 1) a = 1;
            fps_display += (1.0 / dt - fps_display) * a;
            fps_game += ((run ? frames_to_run : 0) / dt - fps_game) * a;
        }
        /* display frame rate cap */
        if (cfg.fps_cap >= 1 && cfg.fps_cap <= 3) {
            static const double caps[4] = { 0, 60.0, 120.0, 144.0 };
            static Uint64 next_present;
            Uint64 interval = (Uint64)(freq / caps[cfg.fps_cap]);
            Uint64 t = SDL_GetPerformanceCounter();
            if (!next_present || t > next_present + interval * 4) next_present = t;
            next_present += interval;
            for (;;) {
                t = SDL_GetPerformanceCounter();
                if (t >= next_present) break;
                double left = (double)(next_present - t) / freq;
                if (left > 0.002) SDL_Delay((Uint32)((left - 0.0015) * 1000));
            }
        }
    }

    dev_rumble_stop();
    save_nvram();
    save_settings();
    if (audio_dev) SDL_CloseAudioDevice(audio_dev);
    SDL_Quit();
    return 0;
}
