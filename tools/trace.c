/* Coverage tracer: runs scripted sessions and records every executed instruction
   address on both 68000s.  Built with -DM68K_INSTRUCTION_HOOK=M68K_OPT_SPECIFY_HANDLER. */
#include "lw.h"
#include "input.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static lw_roms roms; static lw_machine m; static lw_controls c;
static u8 hit[2][0x40000];
static u32 outside[2];
#ifdef TRACE_HOOK
void lw_trace_hook(unsigned pc)
{
    int cpu = g_lw->cur_cpu;
    if (pc < 0x40000) hit[cpu][pc] = 1; else outside[cpu]++;
}
#endif
#ifndef TRACE_HOOK
extern int lw_recomp_enabled; extern u64 lw_recomp_interp_count[2];
#endif
static FILE *hf; static long fno;
static u64 fnv(u64 h, const void *p, size_t n) { const u8 *b = p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } return h; }
static void hash_frame(void)
{
    if (!hf) return;
    u64 h = 1469598103934665603ull;
    h = fnv(h, m.ram_master, sizeof m.ram_master); h = fnv(h, m.ram_slave, sizeof m.ram_slave);
    h = fnv(h, m.dpram, sizeof m.dpram); h = fnv(h, &m.v, sizeof m.v);
    void lw_cpu68k_regs(int, u32 *); u32 r[2][3]; lw_cpu68k_regs(0, r[0]); lw_cpu68k_regs(1, r[1]);
    fprintf(hf, "%ld %016llx %06x %06x %08x %08x\n", fno, (unsigned long long)h, r[0][0], r[1][0], r[0][1], r[1][1]);
}
static unsigned rng = 12345;
static unsigned rnd(void) { rng = rng * 1103515245 + 12345; return (rng >> 16) & 0x7fff; }
static void run(int n) { for (int i = 0; i < n; i++) { lw_input_apply(&m, &c, 1 / 60.0); lw_run_frame(&m); fno++; hash_frame(); } }
static void tap_coin(void) { c.coin1 = true; run(4); c.coin1 = false; run(10); }
static void play(int frames, int players)
{
    for (int f = 0; f < frames; f++) {
        if (f % 30 == 0) {
            c.gas = rnd() % 10 < 8; c.brake = rnd() % 10 == 0;
            int s = rnd() % 3; c.steer_left = s == 0; c.steer_right = s == 1;
            c.gun[0].x = rnd() % 288; c.gun[0].y = 48 + rnd() % 128;
            c.gun[1].x = rnd() % 288; c.gun[1].y = 48 + rnd() % 128;
        }
        c.gun[0].trigger = (f % 12) < 3;
        c.gun[1].trigger = players == 2 && (f % 14) < 3;
        if (f % 600 == 0) { tap_coin(); c.start1 = true; if (players == 2) c.start2 = true; run(4); c.start1 = c.start2 = false; }
        run(1);
    }
    memset(&c.gun[0].trigger, 0, 1);
    c.gas = c.brake = c.steer_left = c.steer_right = false; c.gun[0].trigger = c.gun[1].trigger = false;
}
int main(int argc, char **argv)
{
    int scale = argc > 1 ? atoi(argv[1]) : 1;
    if (argc > 2) hf = fopen(argv[2], "w");
#ifndef TRACE_HOOK
    if (argc > 3) lw_recomp_enabled = 0;
#endif
    char err[256];
    if (!lw_load_roms(&roms, "luckywld.zip", "namcoc68.zip", err, sizeof err)) { puts(err); return 1; }
    lw_machine_init(&m, &roms); lw_machine_reset(&m);
    c.drugs_message = true; c.gun[0].valid = c.gun[1].valid = true; c.gun[0].x = c.gun[1].x = 144; c.gun[0].y = c.gun[1].y = 110;
    /* 1: long attract */
    run(60 * 60 * 3 * scale);
    printf("attract done\n"); fflush(stdout);
    /* 2: one player games, then two player games */
    play(60 * 60 * 6 * scale, 1);
    printf("1p done\n"); fflush(stdout);
    play(60 * 60 * 4 * scale, 2);
    printf("2p done\n"); fflush(stdout);
    /* 3: test mode: toggle, wander menus with start/fire */
    c.test_mode = true; run(300);
    for (int i = 0; i < 60; i++) {
        c.start1 = (i % 2) == 0; run(20); c.start1 = false;
        c.gun[0].trigger = true; run(10); c.gun[0].trigger = false;
        c.steer_right = (i % 4) == 0; c.gas = (i % 3) == 0; run(30); c.steer_right = c.gas = false;
        c.service_coin = (i % 5) == 0; run(10); c.service_coin = false;
        c.start2 = (i % 7) == 0; run(10); c.start2 = false;
    }
    c.test_mode = false; run(600);
    printf("test done\n");
#ifndef TRACE_HOOK
    printf("interpreted instructions: %llu %llu\n", (unsigned long long)lw_recomp_interp_count[0], (unsigned long long)lw_recomp_interp_count[1]);
#endif
    for (int cpu = 0; cpu < 2; cpu++) {
        char p[64]; sprintf(p, "build/trace_%s.bin", cpu ? "slave" : "master");
        FILE *f = fopen(p, "wb"); if (f) { fwrite(hit[cpu], 1, 0x40000, f); fclose(f); }
        int n = 0; for (int i = 0; i < 0x40000; i++) n += hit[cpu][i];
        printf("cpu%d: %d distinct instructions, %u outside ROM\n", cpu, n, outside[cpu]);
    }
    return 0;
}
