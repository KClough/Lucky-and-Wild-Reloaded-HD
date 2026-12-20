/* Headless test runner: boots the game, dumps PNG frames and a status log. */
#include "lw.h"
#include "miniz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern int lw_recomp_enabled;
extern u64 lw_recomp_interp_count[2];
int lw_recomp_misses(int cpu, const u32 **list);
#include "m68k.h"
static u64 fnv(u64 h, const void *p, size_t n) { const u8 *b = p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } return h; }
static u64 state_hash(lw_machine *m)
{
    u64 h = 1469598103934665603ull;
    h = fnv(h, m->ram_master, sizeof m->ram_master);
    h = fnv(h, m->ram_slave, sizeof m->ram_slave);
    h = fnv(h, m->dpram, sizeof m->dpram);
    h = fnv(h, &m->v, sizeof m->v);
    h = fnv(h, m->nvram, sizeof m->nvram);
    for (int c = 0; c < 2; c++) {
        void *ctx = m->m68k_ctx[c];
        (void)ctx;
    }
    return h;
}

void lw_video_set_threads(int n);
u32 lw_cpu68k_pc(int cpu);

static void save_png(const char *path)
{
    int w, h; const u32 *f = lw_video_frame(&w, &h);
    u8 *rgb = malloc((size_t)w * h * 3);
    for (int i = 0; i < w * h; i++) { rgb[i*3] = f[i] >> 16; rgb[i*3+1] = f[i] >> 8; rgb[i*3+2] = f[i]; }
    size_t len; void *png = tdefl_write_image_to_png_file_in_memory(rgb, w, h, 3, &len);
    FILE *fp = fopen(path, "wb"); fwrite(png, 1, len, fp); fclose(fp);
    mz_free(png); free(rgb);
}

int main(int argc, char **argv)
{
    const char *zip = argc > 1 ? argv[1] : "luckywld.zip";
    int frames = argc > 2 ? atoi(argv[2]) : 600;
    int scale = argc > 3 ? atoi(argv[3]) : 1;
    const char *mcuzip = argc > 4 ? argv[4] : "namcoc68.zip";
    static lw_roms roms; static lw_machine m;
    char err[256];
    if (!lw_load_roms(&roms, zip, mcuzip, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    printf("MCU program: %s\n", roms.have_mcu ? "loaded" : "missing");
    lw_machine_init(&m, &roms);
    lw_video_set_threads(2);
    lw_video_init();
    lw_video_set_scale(scale);
    lw_machine_reset(&m);
    m.video_enabled = true;
    if (getenv("LW_MAMEIN")) { m.in.an[0] = 0xff; for (int i = 1; i <= 5; i++) m.in.an[i] = 0x80; }   /* MAME's default input values */
    if (getenv("LW_INTERP")) lw_recomp_enabled = 0;
    FILE *hf = getenv("LW_HASH") ? fopen(getenv("LW_HASH"), "w") : NULL;
    const char *dumps = getenv("LW_DUMP");   /* comma list of frame numbers */
    clock_t t0 = clock();
    for (int f = 0; f < frames; f++) {
        /* scripted inputs: LW_COIN=frame inserts a coin, LW_START=frame presses start */
        if (getenv("LW_GAME")) { if (f >= 300 && f < 306) m.in.mcuc &= ~0x20; else m.in.mcuc |= 0x20; if (f >= 340 && f < 346) m.in.mcub &= ~0x80; else m.in.mcub |= 0x80; } else {
        if (getenv("LW_COIN") && f >= atoi(getenv("LW_COIN")) && f < atoi(getenv("LW_COIN")) + 6) m.in.mcuc &= ~0x20; else m.in.mcuc |= 0x20;
        if (getenv("LW_START") && f >= atoi(getenv("LW_START")) && f < atoi(getenv("LW_START")) + 6) m.in.mcub &= ~0x80; else m.in.mcub |= 0x80;
        }
        if (getenv("LW_GAS") && f >= atoi(getenv("LW_GAS"))) m.in.an[7] = 0x80;
        lw_run_frame(&m);
        if (hf) { u32 regs[2][3]; for (int c = 0; c < 2; c++) { void lw_cpu68k_regs(int, u32 *); lw_cpu68k_regs(c, regs[c]); }
            fprintf(hf, "%d %016llx %06x %06x %08x %08x\n", f, (unsigned long long)state_hash(&m), regs[0][0], regs[1][0], regs[0][1], regs[1][1]); }
        if (getenv("LW_WAV")) {
            static FILE *wf; static s16 abuf[4096*2];
            if (!wf) { wf = fopen(getenv("LW_WAV"), "wb"); }
            int n; while ((n = lw_sound_pull(abuf, 4096)) > 0) fwrite(abuf, 4, n, wf);
        }
        char key[16]; snprintf(key, sizeof key, ",%d,", f);
        char buf[512];
        if (dumps) { snprintf(buf, sizeof buf, ",%s,", dumps); }
        if ((dumps && strstr(buf, key)) || (!dumps && f % 60 == 59)) {
            char path[64]; snprintf(path, sizeof path, "out/frame_%04d.png", f);
            save_png(path);
        }
        if (f % 60 == 0) { void lw_sound_debug(void); lw_sound_debug(); }
        if (f % 60 == 0)
            printf("frame %d  master pc %06x  slave pc %06x  slave_reset %d sound_reset %d unmapped %u\n",
                   f, lw_cpu68k_pc(0), lw_cpu68k_pc(1), m.slave_reset, m.sound_reset, m.unmapped_count);
    }
    { void lw_cpu68k_dump(int); lw_cpu68k_dump(0); lw_cpu68k_dump(1); }
    printf("interpreted instructions: master %llu slave %llu\n", (unsigned long long)lw_recomp_interp_count[0], (unsigned long long)lw_recomp_interp_count[1]);
    for (int c = 0; c < 2; c++) { const u32 *l; int n = lw_recomp_misses(c, &l); printf("cpu%d missed %d addresses:", c, n); for (int i = 0; i < n && i < 20; i++) printf(" %06x", l[i]); printf("\n"); }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%d frames in %.2fs CPU (%.1f fps)\n", frames, secs, frames / secs);
    return 0;
}
