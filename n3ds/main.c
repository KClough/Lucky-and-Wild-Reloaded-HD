/* Lucky & Wild on the New 3DS: both 68000s, the I/O chip and the picture on the main core, the sound board on core 2.
 * Needs sdmc:/3ds/GAME/GAME.zip and namcoc68.zip (MAME sets). Settings the game keeps: GAME.nv there.
 * Test runs: test.txt there: "frames <n>", "shot <n>", "pace" (real time, else flat out), "inline" (sound on the
 * main core, line by line as on the PC), "play" (coin, start, gas and fire by script), "skip <n>" (draw nothing before),
 * "stereo <percent>" (the slider), "flip <n>" (2D, 3D and 3D with half the columns in turn), "states <n>". */
#include "lw.h"
#include "input.h"
#include "video_3ds.h"
#include <3ds.h>
#include <stdarg.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

u32 __stacksize__ = 1 << 20;
#ifndef GAME            /* n3ds/build.sh sets these for each game */
#define GAME "luckywld"
#define TITLE "LUCKY & WILD"
#define MCUZIP "namcoc68.zip"
#endif
#define DIR "sdmc:/3ds/" GAME "/"
#include "sgscript.h"
#define RATE 32000
#define SCREEN_HZ (268111856.0 / 4481136.0)      /* 59.83 */
extern volatile bool lw_snd_reset_wanted;
extern u64 lw_recomp_interp_count[2];
void lw_sound_set_frame_samples(double n);

static FILE *lg;
static void say(const char *f, ...) { va_list a; va_start(a, f); char b[400]; vsnprintf(b, sizeof b, f, a); va_end(a); if (lg) { fputs(b, lg); fflush(lg); } }
static double ms(u64 t) { return (double)t / CPU_TICKS_PER_MSEC; }

/* ---------------- sound: a frame of the 6809, C140 and YM2151 at a time, on core 2 ---------------- */
#define NBUF 10
#define BUFLEN 1024
#define AHEAD 3
static LightSemaphore go, done; static Thread th; static volatile bool stop; static bool dsp, busy;
static ndspWaveBuf wb[NBUF]; static s16 *wdata; static int wat; static volatile u64 snd_ticks; static volatile int gaps, peak;
static void push(bool silent)
{
    ndspWaveBuf *w = &wb[wat]; s16 *o = wdata + wat * BUFLEN * 2;
    if (w->status == NDSP_WBUF_QUEUED || w->status == NDSP_WBUF_PLAYING) return;
    int n = silent ? 0 : lw_sound_pull(o, BUFLEN); if (silent) memset(o, 0, (n = 534) * 4);
    if (!n) return;
    for (int i = 0; i < n * 2; i += 16) if (abs(o[i]) > peak) peak = abs(o[i]);
    memset(w, 0, sizeof *w); w->data_vaddr = o; w->nsamples = n; DSP_FlushDataCache(o, n * 4); ndspChnWaveBufAdd(0, w); wat = (wat + 1) % NBUF;
}
static void sound_frame(void)
{
    lw_machine *m = g_lw;
    for (int l = 0; l < LW_LINES_PER_FRAME; l++) {
        if (lw_snd_reset_wanted) { lw_snd_reset_wanted = false; lw_sound_reset(m); }
        if (!m->sound_reset) lw_sound_run_line(m);
    }
    lw_sound_frame_end(m);
    if (!dsp) { static s16 sink[BUFLEN * 2]; int n; while ((n = lw_sound_pull(sink, BUFLEN)) > 0) for (int i = 0; i < n * 2; i += 16) if (abs(sink[i]) > peak) peak = abs(sink[i]); return; }      /* (no DSP, as in Azahar: still measured) */
    int q = 0; for (int i = 0; i < NBUF; i++) q += wb[i].status == NDSP_WBUF_QUEUED || wb[i].status == NDSP_WBUF_PLAYING;
    if (!q) { gaps++; for (int i = 0; i < AHEAD; i++) push(true); }
    if (q < NBUF - 2) push(false);
    float r = (q - AHEAD) * 0.004f; if (r > 0.012f) r = 0.012f; if (r < -0.012f) r = -0.012f;
    ndspChnSetRate(0, RATE * (1 + r));
}
static void worker(void *p) { (void)p; for (;;) { LightSemaphore_Acquire(&go, 1); if (stop) return; u64 t = svcGetSystemTick(); sound_frame(); snd_ticks += svcGetSystemTick() - t; LightSemaphore_Release(&done, 1); } }
static void snd_start(void) { busy = true; LightSemaphore_Release(&go, 1); }
static void snd_wait(void) { if (busy) LightSemaphore_Acquire(&done, 1); busy = false; }
static void snd_line(lw_machine *m, int l) { (void)l; if (lw_snd_reset_wanted) { lw_snd_reset_wanted = false; lw_sound_reset(m); } }
static void inline_line(lw_machine *m, int l) { if (l) { snd_line(m, l); if (!m->sound_reset) lw_sound_run_line(m); } }
static void snd_open(void)
{
    if (R_SUCCEEDED(ndspInit())) {
        dsp = true; wdata = linearAlloc(NBUF * BUFLEN * 4);
        ndspSetOutputMode(NDSP_OUTPUT_STEREO); ndspChnReset(0); ndspChnSetInterp(0, NDSP_INTERP_LINEAR); ndspChnSetRate(0, RATE); ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    } else say("no sound: dspfirm.cdc is missing\n");
    LightSemaphore_Init(&go, 0, 4); LightSemaphore_Init(&done, 0, 4);
    th = threadCreate(worker, NULL, 128 * 1024, 0x28, 2, false);
    if (!th) say("no thread on core 2: is this a New 3DS?\n");
}

/* ---------------- tests ---------------- */
static struct { bool on, pace, inl, play; int frames, skip, nshots, shots[64], states, stereo, flip; } test;
static void load_test(void)
{
    FILE *f = fopen(DIR "test.txt", "r"); if (!f) return; test.on = true; char w[32]; int n;
    while (fscanf(f, "%31s", w) == 1) {
        if (!strcmp(w, "pace")) test.pace = true; else if (!strcmp(w, "inline")) test.inl = true; else if (!strcmp(w, "play")) test.play = true; else if (!strcmp(w, "notrim")) lwv_notrim = true;
        else if (!strcmp(w, "exact")) lwv_exact = true;
        else if (fscanf(f, "%d", &n) == 1) { if (!strcmp(w, "frames")) test.frames = n; else if (!strcmp(w, "skip")) test.skip = n; else if (!strcmp(w, "states")) test.states = n; else if (!strcmp(w, "flip")) test.flip = n; else if (!strcmp(w, "stereo")) test.stereo = n; else if (!strcmp(w, "seed")) rng = n; else if (!strcmp(w, "shot") && test.nshots < 64) test.shots[test.nshots++] = n; }
    }
    fclose(f);
}
static void shot(int n)
{
    for (int i = 0; i < 3; i++) gspWaitForVBlank();
    const int W = lwv.view ? 400 : 800;
    for (int e = 0; e < (lwv.view ? 2 : 1); e++) {         /* the right eye's: shot<n>r.ppm */
        const u8 *fb = gfxGetFramebuffer(GFX_TOP, e ? GFX_RIGHT : GFX_LEFT, NULL, NULL); GSPGPU_InvalidateDataCache(fb, 240 * W * 3);
        char b[64]; snprintf(b, sizeof b, DIR "shot%d%s.ppm", n, e ? "r" : ""); FILE *f = fopen(b, "wb"); if (!f) return;
        u8 *o = malloc(W * 240 * 3);
        for (int y = 0; y < 240; y++) for (int x = 0; x < W; x++) { const u8 *p = fb + (x * 240 + 239 - y) * 3; u8 *q = o + (y * W + x) * 3; q[0] = p[2]; q[1] = p[1]; q[2] = p[0]; }
        fprintf(f, "P6\n%d 240\n255\n", W); fwrite(o, 1, W * 240 * 3, f); fclose(f); free(o);
    }
}
static u32 hash(lw_machine *m) { u32 h = 2166136261u; const u32 *p = (const u32 *)m->ram_master; for (int i = 0; i < 0x4000; i++) h = (h ^ p[i]) * 16777619u; p = (const u32 *)m->ram_slave; for (int i = 0; i < 0x10000; i++) h = (h ^ p[i]) * 16777619u; return h; }
static void lw_script(lw_machine *m, int f)       /* the same inputs as bench/bench.c */
{
    if (LW_SG || LW_BF) { script(m, f, 4); return; }      /* sgscript.h: the bot of bench/sgbench.c mode 4 */
    m->in.mcuc = f >= 300 && f < 306 ? 0xdf : 0xff; m->in.mcub = f >= 340 && f < 346 ? 0x7f : 0xff;
    bool fire = f > 600 && ((f / 8) & 1); if (f > 600) m->in.an[7] = 0x80; m->in.mcuh = fire ? 0 : 0xff;
}

/* ---------------- playing ---------------- */
static lw_controls ctl; static bool touch_fires = true; static void help(void);
static float touch_gain = 1.5f;            /* game pixels the sight moves for a touch-screen pixel; Left / Right */
static void sg_controls(lw_machine *m)       /* Steel Gunner: drag on the touch screen to move the sight, hold to fire */
{
    u32 k = hidKeysHeld(), d = hidKeysDown(); circlePosition cp, cs; hidCircleRead(&cp); hidCstickRead(&cs);
    ctl.start1 = k & KEY_START; ctl.free_play = true;
    lw_gun_state *g = &ctl.gun[0]; if (!g->valid) { g->valid = true; g->x = 144; g->y = 112; }
    if (d & KEY_Y) touch_fires = !touch_fires;
    static bool down; static int lx, ly;
    bool fire = k & KEY_A;
    if (k & KEY_TOUCH) {
        touchPosition t; hidTouchRead(&t);
        if (!down) { down = true; lx = t.px; ly = t.py; }          /* where the stylus lands moves nothing */
        else { g->x += (t.px - lx) * touch_gain; g->y += (t.py - ly) * touch_gain; lx = t.px; ly = t.py; }
        fire |= touch_fires;
    } else down = false;
    int dx = abs(cs.dx) > abs(cp.dx) ? cs.dx : cp.dx, dy = abs(cs.dy) > abs(cp.dy) ? cs.dy : cp.dy;
    float cx = abs(dx) < 15 ? 0 : dx / 140.0f, cy = abs(dy) < 15 ? 0 : dy / 140.0f;
    g->x += cx * (1.5f + 4.5f * fabsf(cx)); g->y -= cy * (1.5f + 4.5f * fabsf(cy));
    if (g->x < 0) g->x = 0; if (g->x > 287) g->x = 287; if (g->y < 0) g->y = 0; if (g->y > 223) g->y = 223;
    g->trigger = fire; ctl.missile[0] = k & (KEY_L | KEY_R | KEY_ZL | KEY_ZR | KEY_B);
    lwv_slider = osGet3DSliderState();
    if (d & (KEY_DUP | KEY_DDOWN)) { lwv_strength += d & KEY_DUP ? 0.1f : -0.1f; if (lwv_strength < 0.2f) lwv_strength = 0.2f; if (lwv_strength > 2) lwv_strength = 2; help(); }
    static bool sel_clean;      /* SELECT switches the picture when let go, unless START came with it (START+SELECT quits) */
    if (d & KEY_SELECT) sel_clean = !(k & KEY_START);
    if (k & KEY_START) sel_clean = false;
    if ((hidKeysUp() & KEY_SELECT) && sel_clean) { lwv_exact = !lwv_exact; help(); }
    if (d & (KEY_DLEFT | KEY_DRIGHT)) { touch_gain += d & KEY_DRIGHT ? 0.25f : -0.25f; if (touch_gain < 0.5f) touch_gain = 0.5f; if (touch_gain > 4) touch_gain = 4; help(); }
    lw_input_apply(m, &ctl, 1 / 60.0);
}
static bool rapid;          /* Burning Force: Y holds the shot button down in bursts */
static void bf_controls(lw_machine *m)       /* Burning Force: stick on the Circle Pad or the +Control Pad */
{
    u32 k = hidKeysHeld(), d = hidKeysDown(); circlePosition cp; hidCircleRead(&cp);
    static int tick; tick++;
    ctl.left = (k & KEY_DLEFT) || cp.dx < -40; ctl.right = (k & KEY_DRIGHT) || cp.dx > 40;
    ctl.up = (k & KEY_DUP) || cp.dy > 40; ctl.down = (k & KEY_DDOWN) || cp.dy < -40;
    ctl.button[0] = (k & KEY_A) || (rapid && (k & KEY_Y) && (tick & 4));
    ctl.button[1] = k & KEY_B; ctl.button[2] = k & KEY_X;
    ctl.start1 = k & KEY_START; ctl.free_play = true;
    lwv_slider = osGet3DSliderState();
    if (d & (KEY_R | KEY_L)) { lwv_strength += d & KEY_R ? 0.1f : -0.1f; if (lwv_strength < 0.2f) lwv_strength = 0.2f; if (lwv_strength > 2) lwv_strength = 2; help(); }
    static bool sel_clean;      /* SELECT switches the picture when let go, unless START came with it (START+SELECT quits) */
    if (d & KEY_SELECT) sel_clean = !(k & KEY_START);
    if (k & KEY_START) sel_clean = false;
    if ((hidKeysUp() & KEY_SELECT) && sel_clean) { lwv_exact = !lwv_exact; help(); }
    lw_input_apply(m, &ctl, 1 / 60.0);
}
static void controls(lw_machine *m)
{
    hidScanInput();
    if (LW_SG) { sg_controls(m); return; }
    if (LW_BF) { rapid = true; bf_controls(m); return; } u32 k = hidKeysHeld(), d = hidKeysDown(); circlePosition cp, cs; hidCircleRead(&cp); hidCstickRead(&cs);
    int x = cp.dx; if (abs(x) < 12) x = 0; else x -= x > 0 ? 12 : -12;
    float s = x / 130.0f; if (s > 1) s = 1; if (s < -1) s = -1;
    ctl.analog_steer_active = x != 0; ctl.analog_steer = s * (0.45f + 0.55f * fabsf(s));      /* finer near the middle */
    ctl.steer_left = k & KEY_DLEFT; ctl.steer_right = k & KEY_DRIGHT; ctl.gas = k & (KEY_L | KEY_A); ctl.brake = k & (KEY_B | KEY_ZL);
    ctl.start1 = k & KEY_START; ctl.free_play = true; ctl.drugs_message = true;
    lw_gun_state *g = &ctl.gun[0]; if (!g->valid) { g->valid = true; g->x = 144; g->y = 112; }
    if (d & KEY_Y) touch_fires = !touch_fires;
    bool fire = k & (KEY_R | KEY_ZR);
    if (k & KEY_TOUCH) { touchPosition t; hidTouchRead(&t); g->x = t.px * 288.0 / 320; g->y = 48 + t.py * 128.0 / 240; fire |= touch_fires; }
    else {
        float cx = abs(cs.dx) < 15 ? 0 : cs.dx / 140.0f, cy = abs(cs.dy) < 15 ? 0 : cs.dy / 140.0f;
        g->x += cx * (1.5f + 3.5f * fabsf(cx)); g->y -= cy * (1.2f + 2.8f * fabsf(cy));
    }
    if (g->x < 0) g->x = 0; if (g->x > 287) g->x = 287; if (g->y < 48) g->y = 48; if (g->y > 175) g->y = 175;
    g->trigger = fire;
    lwv_slider = osGet3DSliderState();
    if (d & (KEY_DUP | KEY_DDOWN)) { lwv_strength += d & KEY_DUP ? 0.1f : -0.1f; if (lwv_strength < 0.2f) lwv_strength = 0.2f; if (lwv_strength > 2) lwv_strength = 2; help(); }
    lw_input_apply(m, &ctl, 1 / 60.0);
}
static void help(void)
{
    if (LW_BF) { printf("\x1b[2J\x1b[2;4H" TITLE "\n\n   Circle Pad or\n   +Control Pad  move\n   A             shot\n   Y             rapid shot\n   B             missile\n   X             button 3\n   START         start (free play)\n\n   SELECT        picture: %s\n   L / R         3D depth: %d %%\n   START+SELECT  quit\n", lwv_exact ? "pixel-exact" : "full size", (int)(lwv_strength * 100 + 0.5f)); return; }
    if (LW_SG) { printf("\x1b[2J\x1b[2;4H" TITLE "\n\n   Touch screen  drag to aim%s\n   L, R, ZL, ZR  missile\n   C-Stick or\n   Circle Pad    aim\n   A             fire\n   B             missile\n   START         start (free play)\n\n   SELECT        picture: %s\n   Y             hold to fire: %s\n   Left / Right  touch speed: %.2f\n   Up / Down     3D depth: %d %%\n   START+SELECT  quit\n", touch_fires ? ", hold to fire" : "", lwv_exact ? "pixel-exact" : "full size", touch_fires ? "on" : "off", touch_gain, (int)(lwv_strength * 100 + 0.5f)); return; }
    printf("\x1b[2J\x1b[2;4HLUCKY & WILD\n\n   Circle Pad   steer\n   L or A       gas\n   B or ZL      brake\n   Touch        aim%s\n   C-Stick      aim\n   R or ZR      fire\n   START        start (free play)\n\n   Y            touch fires: %s\n   Up / Down    3D depth: %d %%\n   START+SELECT quit\n", touch_fires ? " and fire" : "", touch_fires ? "on" : "off", (int)(lwv_strength * 100 + 0.5f));
}

int main(void)
{
    gfxInitDefault(); consoleInit(GFX_BOTTOM, NULL); osSetSpeedupEnable(true); APT_SetAppCpuTimeLimit(30);
    lg = fopen(DIR "log.txt", "w"); load_test();
    printf("\x1b[2;4H" TITLE "\n\n   Reading the ROMs...\n");
    lw_roms *r = malloc(sizeof *r); lw_machine *m = malloc(sizeof *m); char err[256] = "out of memory";
    bool n3 = false; APT_CheckNew3DS(&n3);
    if (!r || !m || !lw_load_roms(r, DIR GAME ".zip", DIR MCUZIP, err, sizeof err) || (!r->have_mcu && snprintf(err, sizeof err, MCUZIP " is missing"))) {
        say("STOPPED %s\n", err); printf("\n   %s\n\n   Put " GAME ".zip and " MCUZIP " in\n   sdmc:/3ds/" GAME "/\n\n   START: quit\n", err);
        while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gspWaitForVBlank(); }
        gfxExit(); return 1;
    }
    lw_machine_init(m, r);
    if (LW_SG || LW_BF) lwv_exact = true;        /* crisp by default; SELECT switches */
    if (!test.on) { FILE *f = fopen(DIR "depth.txt", "r"); int d; if (f) { if (fscanf(f, "%d", &d) == 1 && d >= 20 && d <= 200) lwv_strength = d / 100.0f; if (fscanf(f, "%d", &d) == 1 && d >= 50 && d <= 400) touch_gain = d / 100.0f; if (fscanf(f, "%d", &d) == 1) lwv_exact = d; fclose(f); } }
    if (!test.on) { FILE *f = fopen(DIR GAME ".nv", "rb"); if (f) { u8 b[0x2000]; if (fread(b, 1, sizeof b, f) == sizeof b) memcpy(m->nvram, b, sizeof b); fclose(f); } }
    lwv_open(); lw_sound_set_frame_samples(RATE / SCREEN_HZ); lw_machine_reset(m); m->video_enabled = true; snd_open();
    if (test.inl) lw_set_line_callback(inline_line);
    if (test.nshots) gfxSetDoubleBuffering(GFX_TOP, false);
    say("new3ds %d, linear free %u KB\nframe | game picture wait sound | worst speed drawn gaps | sprites quads batches built evicted cells rows stale lost tex | hash\n", n3, (unsigned)linearSpaceFree() / 1024);
    help();
    lwv_slider = test.stereo / 100.0f;
    if (test.states) {         /* state<k>.bin from the Mac's bench/tour.c: 30 frames on, picture, times */
        gfxSetDoubleBuffering(GFX_TOP, false);
        for (int k = 0; k < test.states && aptMainLoop(); k++) {
            char b[64]; snprintf(b, sizeof b, DIR "state%d.bin", k); FILE *f = fopen(b, "rb"); if (!f) continue;
            fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); u8 *p = malloc(n); fread(p, 1, n, f); fclose(f);
            bool ok = lw_state_load(m, p, n); m->video_enabled = true; free(p); u64 a = 0, w = 0, c = lwv.decode + lwv.build, c0 = c; int lost = lwv.lost, stale = 0, bu = 0, mq = 0;
            for (int i = 0; ok && i < 30; i++) { lwv_dump = i == 29 ? lg : NULL; u64 t = svcGetSystemTick(); snd_start(); lw_run_frame(m); snd_wait(); t = svcGetSystemTick() - t; a += t; u64 q = lwv.decode + lwv.build - c; c += q; if (i > 2 && q > w) w = q; stale += lwv.stale; bu += lwv.built; if (lwv.quads > mq) mq = lwv.quads; }
            shot(k); say("state %d ok %d frame %u | total %.2f picture %.2f worst %.2f | sprites %d quads %d batches %d built %d stale %d lost %d why %x cells %d rows %d tex %dK fill %.2f\n", k, ok, (unsigned)m->frame, ms(a) / 30, ms(c - c0) / 30, ms(w), lwv.sprites, mq, lwv.batches, bu, stale, lwv.lost - lost, lwv.why, lwv.cells, lwv.roadrows, lwv.tex_kb, lwv.fill);
        }
        say("DONE\n"); test.frames = 0;
    }
    u32 vb0 = C3D_FrameCounter(0); u32 due = vb0; u64 t0 = svcGetSystemTick(), run = 0, pic = 0, wait = 0, snd = 0, worst = 0, idle = 0; int drawn = 0, late = 0, built = 0, cells = 0, evic = 0, stale = 0, rows = 0, lost = 0, maxb = 0; double fill = 0; u64 gpuwait = 0; const int every = 300;
    for (int f = 1; aptMainLoop(); f++) {
        if (test.on && test.play) lw_script(m, f); else { bool tf = touch_fires; controls(m); if (tf != touch_fires) help(); if ((hidKeysHeld() & (KEY_START | KEY_SELECT)) == (KEY_START | KEY_SELECT)) break; }
        if (test.on && f > test.frames) break;
        if (lw_game == GAME_SGUNNER) { lwv_sight = true; extern const double lw_sg_cal1[4]; lwv_sight_x = lw_sg_cal1[0] + lw_sg_cal1[1] * (m->in.an[4] - 128); lwv_sight_y = lw_sg_cal1[2] + lw_sg_cal1[3] * (m->in.an[6] - 128); }   /* its own mark is hidden: ours, the same sprite, every frame */
        if (test.flip) { int k = f / test.flip % 3; lwv_slider = k ? 1 : 0; lwv_half = k == 2; }      /* 2D, 3D, 3D with half the columns */
        lwv_skip = late > 0 || f < test.skip; drawn += !lwv_skip;
        lwv_dump = NULL; for (int i = 0; i < test.nshots; i++) if (test.shots[i] == f) lwv_dump = lg;
        u64 t = svcGetSystemTick(), p0 = lwv.decode + lwv.build, g0 = lwv.wait;
        /* Burning Force checks at boot that the sound CPU answers within the frame: run it in step until then (frame 223) */
        bool inl = test.inl || (LW_BF && f <= 600); if (LW_BF && !test.inl && f <= 601) lw_set_line_callback(inl ? inline_line : NULL);
        if (!inl) { snd_start(); lw_run_frame(m); } else { inline_line(m, 1); lw_run_frame(m); lw_sound_frame_end(m); static s16 sink[2048]; while (lw_sound_pull(sink, 1024) > 0) ; }
        u64 t2 = svcGetSystemTick(); snd_wait(); u64 t3 = svcGetSystemTick(), p = lwv.decode + lwv.build - p0;
        u64 g = lwv.wait - g0; gpuwait += g; fill += lwv.fill; run += t2 - t - p - g; pic += p; wait += t3 - t2; if (t3 - t > worst) worst = t3 - t;
        built += lwv.built; cells += lwv.cells; evic += lwv.evicted; stale += lwv.stale; rows += lwv.roadrows; if (lwv.batches > maxb) maxb = lwv.batches;
        for (int i = 0; i < test.nshots; i++) if (test.shots[i] == f) shot(f);
        if (!test.on || test.pace) {       /* one game frame a screen refresh: 1.3 % slower than the arcade */
            due++; s32 ahead = (s32)(due - C3D_FrameCounter(0)); u64 w0 = svcGetSystemTick();
            while (ahead > 0) { gspWaitForVBlank(); ahead = (s32)(due - C3D_FrameCounter(0)); }
            idle += svcGetSystemTick() - w0;
            late = ahead < 0 ? -ahead : 0; if (late > 6) { due = C3D_FrameCounter(0); late = 0; }
            if (late && lwv_skip && (f & 3) == 0) late = 0;          /* never without any picture */
        }
        if (f % every == 0) {
            u64 now = svcGetSystemTick(); double wall = ms(now - t0);
            say("%5d | %6.2f %6.2f %6.2f %6.2f | %6.2f %5.1f%% %3d %d | %d %d %d %.2f %d %.0f %.1f %d %d %dK | %08x %u gpu %.2f view %d gpuwait %.2f fill %.2f\n", f, ms(run) / every, ms(pic) / (drawn ? drawn : 1), ms(wait) / every, ms(snd_ticks - snd) / every, ms(worst), 100 * every * 1000 / SCREEN_HZ / wall, drawn, gaps,
                lwv.sprites, lwv.quads, maxb, (double)built / every, evic, (double)cells / every, (double)rows / every, stale, lwv.lost, lwv.tex_kb, (unsigned)hash(m), (unsigned)(lw_recomp_interp_count[0] + lw_recomp_interp_count[1]), C3D_GetDrawingTime(), lwv.view, ms(gpuwait) / every, fill / every); fill = 0; gpuwait = 0;
            t0 = svcGetSystemTick(); run = pic = wait = worst = idle = 0; snd = snd_ticks; drawn = built = cells = evic = stale = rows = 0; (void)lost;
        }
    }
    say("DONE peak %d\n", peak);
    if (!test.on) { FILE *f = fopen(DIR "depth.txt", "w"); if (f) { fprintf(f, "%d\n%d\n%d\n", (int)(lwv_strength * 100 + 0.5f), (int)(touch_gain * 100 + 0.5f), lwv_exact); fclose(f); } }
    if (!test.on) { FILE *f = fopen(DIR GAME ".nv", "wb"); if (f) { fwrite(m->nvram, 1, sizeof m->nvram, f); fclose(f); } }
    snd_wait(); stop = true; LightSemaphore_Release(&go, 1); if (th && R_SUCCEEDED(threadJoin(th, 500000000ull))) threadFree(th);     /* never wait for ever when closing */ if (dsp) { ndspChnWaveBufClear(0); ndspExit(); }
    lwv_close(); if (lg) fclose(lg); gfxExit(); return 0;
}
