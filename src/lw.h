/* Lucky & Wild PC port - shared machine state
 * Hardware behaviour follows MAME's Namco System 2 driver (BSD-3-Clause,
 * K.Wilkins, Phil Stroffolino, David Haywood, Angelo Salese and others).
 */
#ifndef LW_H
#define LW_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;
typedef uint64_t u64; typedef int64_t s64;

/* ---- which game: set by lw_load_roms from the zip's contents ---- */
enum { GAME_LUCKYWLD, GAME_SGUNNER2, GAME_SGUNNER, GAME_BURNFORC };
extern int lw_game;
#define LW_SG (lw_game == GAME_SGUNNER2 || lw_game == GAME_SGUNNER)
#define LW_BF (lw_game == GAME_BURNFORC)
#define LW_C65 (lw_game == GAME_SGUNNER || lw_game == GAME_BURNFORC)

/* ---- timing ---- */
#define LW_LINES_PER_FRAME 264
#define LW_VIS_W 288
#define LW_VIS_H 224
#define LW_M68K_CYCLES_PER_LINE 768   /* 12.288 MHz / (6.144 MHz / 384) */
#define LW_M6809_CYCLES_PER_LINE 128  /* 2.048 MHz */
#define LW_MCU_CYCLES_PER_LINE 128    /* M37450 at 8.192 MHz / 4 internal */
#define LW_C65_CYCLES_PER_LINE 32     /* HD63705 at 2.048 MHz / 4 internal */
#define LW_FPS (6144000.0 / (384.0 * 264.0))   /* 60.606 Hz */
#define LW_C140_RATE (49152000 / 8 / 288)      /* 21333 Hz */

/* ---- ROMs ---- */
typedef struct {
    u8 master[0x40000];
    u8 slave[0x40000];
    u8 data[0x200000];
    u8 audio[0x20000];
    u8 spr[0x400000];
    u8 chr[0x400000];
    u8 roz[0x400000];
    u8 chrmask[0x80000];
    u8 rozmask[0x80000];
    u16 voice[0x100000];   /* C140 region as 16-bit words */
    u8 roadclut[0x100];
    u8 nvdefault[0x2000];
    u8 mcu[0x8000];        /* C68 (M37450) program, 0x8000-0xffff; C65: the external ROM, 0x8000-0xffff */
    u8 mcu_int[0x2000];
    u8 scalelut[0x2000];   /* Burning Force: sprite zoom table (lh5762.6n, MAME takes it from ordyne.zip) */    /* C65 (HD63705) internal ROM, 0x0000-0x1fff */
    bool have_mcu;
} lw_roms;

/* ---- inputs (already in hardware terms) ---- */
typedef struct {
    u8 an[8];        /* analog channels AN0-AN7 */
    u8 mcub;         /* port B (start buttons), active low */
    u8 mcuc;         /* coins/service, active low */
    u8 mcuh;         /* fire buttons, active low */
    u8 dsw;          /* dip switches */
} lw_inputs;

/* ---- C148 interrupt controller ---- */
typedef struct {
    u8 lv_cpu, lv_ex, lv_pos, lv_sci, lv_vbl;
    u8 bus_reg;
} c148_t;

/* ---- video state (CPU visible) ---- */
typedef struct {
    u16 c123_vram[0x8000];
    u16 c123_ctrl[0x20];
    u8  pal_r[0x2000], pal_g[0x2000], pal_b[0x2000];
    u16 c116_regs[8];
    u16 spriteram[0x10000];      /* 0x20000 bytes */
    u16 spr_position[4];
    u16 road[0x10000];           /* tmap 0x0000-0x7fff, tiles 0x8000-0xfcff, lines 0xfd00- */
    u16 roz_vram[0x8000];
    u16 roz_ctrl[0x10];
    u16 gfx_ctrl;                /* Burning Force: ROZ priority/palette, sprite bank (its ROZ RAM is road[]) */
} lw_video_regs;

typedef struct lw_machine lw_machine;

/* CPU 0 = master 68000, 1 = slave 68000 */
struct lw_machine {
    u8 ram_master[0x10000];
    u8 ram_slave[0x40000];
    u8 nvram[0x2000];
    u8 dpram[0x800];
    u8 c139_ram[0x4000];
    u16 c139_regs[8];
    c148_t intc[2];
    u8 irq_lines[2];     /* bitmask of asserted levels (bit n = level n) */
    u8 irq_hold[2];      /* levels that auto-clear on acknowledge */
    bool slave_reset;    /* slave + MCU held in reset */
    bool sound_reset;
    int scanline;
    u64 frame;
    lw_video_regs v;
    lw_inputs in;
    int cur_cpu;
    bool end_slice_req;
    /* sound side */
    u8 snd_bank;
    u8 snd_ram[0x2000];
    u8 c140_reg[0x200];
    bool c140_int1;      /* FIRQ to 6809 */
    int c140_timer;      /* in C140 clocks, -1 = off */
    u8 snd_irq;          /* periodic IRQ pending (hold) */
    /* MCU */
    u8 mcu_ram[0x200];
    bool mcu_int1;
    u8 mcu_p3_out;
    bool player_mux;
    bool video_enabled;
    /* debugging */
    u32 unmapped_count;
    /* pointers last: what is before them is the same on 32- and 64-bit machines (save states) */
    lw_roms *rom;
    void *m68k_ctx[2];
};

extern lw_machine *g_lw;

/* ---- save states: every module writes/reads its part through this ---- */
typedef struct {
    u8 *buf; size_t pos, cap;
    bool saving, error;
} lw_ser;
void lw_ser_bytes(lw_ser *s, void *p, size_t n);
#define LW_SER(s, v) lw_ser_bytes((s), &(v), sizeof(v))
/* state.c */
bool lw_state_save(lw_machine *m, u8 **out, size_t *len);
bool lw_state_load(lw_machine *m, const u8 *data, size_t len);
/* per-module parts */
void lw_cpu68k_state(lw_ser *s);
void lw_sound_state(lw_ser *s);
void lw_ym_state(lw_ser *s);
void lw_mcu_state(lw_ser *s);
void lw_video_state(lw_ser *s, lw_machine *m);

/* rom.c */
extern const char *lw_extra_zip;   /* Burning Force: zip with the sprite zoom table; default ordyne.zip beside the game zip */
int lw_load_roms(lw_roms *r, const char *zip_path, const char *mcu_zip_path, char *err, size_t errlen);

/* machine.c */
void lw_machine_init(lw_machine *m, lw_roms *r);
void lw_machine_reset(lw_machine *m);
void lw_run_frame(lw_machine *m);
void lw_set_line_callback(void (*cb)(lw_machine *m, int line));
u8   lw_dpram_read(lw_machine *m, int off);
void lw_dpram_write(lw_machine *m, int off, u8 data);
int  lw_posirq_line(lw_machine *m);

/* cpu68k.c : either the static recompiled code or the interpreter fallback */
void lw_cpu68k_init(void);
int  lw_cpu68k_run(int cpu, int cycles);
void lw_cpu68k_yield(void);
void lw_cpu68k_reset(int cpu);
u32  lw_cpu68k_pc(int cpu);

/* sound.c */
void lw_sound_init(lw_machine *m);
void lw_sound_reset(lw_machine *m);
void lw_sound_run_line(lw_machine *m);
void lw_sound_frame_end(lw_machine *m);
int  lw_sound_pull(s16 *out, int frames); /* stereo interleaved, 48 kHz */
extern float g_sound_volume;
float lw_sound_rumble(void);    /* 0..1, impacts and explosions */

/* mcu.c */
void lw_mcu_init(lw_machine *m);
void lw_mcu_reset(lw_machine *m);
void lw_mcu_run_line(lw_machine *m);
void lw_mcu_vblank_irq(lw_machine *m);
/* c65.c */
void lw_c65_reset(lw_machine *m);
void lw_c65_irq(void);
void lw_c65_run_line(lw_machine *m);
void lw_c65_state(lw_ser *s);

/* video.c */
void lw_video_init(void);
void lw_video_set_scale(int scale);
void lw_video_begin_frame(lw_machine *m);
void lw_video_render_lines(lw_machine *m, int y0, int y1);  /* native lines [y0,y1) */
void lw_video_vblank(lw_machine *m);                         /* sprite list latch */
const u32 *lw_video_frame(int *w, int *h);                   /* ARGB8888 */

#endif
