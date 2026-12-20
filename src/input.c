/* Player controls -> arcade inputs.
 *
 * Driving: digital keys are turned into a smoothly moving wheel and pedals.
 * Guns:    the cabinet guns are potentiometers.  The game turns their readings into
 *          a screen position with a calibration (stored in NVRAM, copied to RAM at
 *          $409048.. and $4090b0..) and, for X, a lookup table in the program ROM.
 *          To make the crosshair land exactly under the mouse / Sinden cursor we run
 *          the game's own formula for every possible reading and pick the best one.
 */
#include "lw.h"
#include "input.h"
#include <stdlib.h>
#include <math.h>

static inline u16 c123w(lw_machine *m, u32 addr) { return m->v.c123_vram[(addr & 0xffff) >> 1]; }
static inline s16 romw(const u8 *rom, u32 a) { return (s16)(rom[a] << 8 | rom[a + 1]); }

/* game X formula (master 0x23f24 / 0x23fbc) */
static int game_x(lw_machine *m, int player, int pot)
{
    u16 cal = c123w(m, player ? 0x40904c : 0x409048);
    s16 k = (s16)c123w(m, player ? 0x4090b4 : 0x4090b0);
    u32 table = player ? 0x2415a : 0x2406a;
    s32 d0 = (s16)((pot & 0xff) - cal);
    d0 = (s32)(s16)d0 * k;
    s32 d2 = d0 & 0xff;
    d0 >>= 8;
    s16 idx = (s16)d0;
    if (idx < -5) idx = -5;
    if (idx >= 0x69) idx = 0x68;
    const u8 *rom = m->rom->master;
    s16 t0 = romw(rom, table + idx * 2), t1 = romw(rom, table + idx * 2 + 2);
    s32 out = t0 + (((s32)(s16)(t1 - t0) * d2) >> 8);
    out = (s16)out;
    if (out < 0) out = 0;
    if (out >= 0x120) out = 0x11f;
    return out;
}

/* game Y formula (slave 0xa676 / 0xa714): screen y = 0x30 + scaled, scaled 0..0x7f */
static int game_y(lw_machine *m, int player, int pot)
{
    u16 cal = c123w(m, player ? 0x40904e : 0x40904a);
    s16 k = (s16)c123w(m, player ? 0x4090b6 : 0x4090b2);
    s32 d0 = (s16)((pot & 0xff) - cal);
    if (d0 < 0) d0 = 0;
    d0 = (s32)(s16)d0 * k;
    d0 <<= 4;
    s16 v = (s16)(d0 >> 16);
    if ((u16)v >= 0x80) v = 0x7f;
    return v + 0x30;
}

static int best_pot(lw_machine *m, int player, int axis, double target)
{
    int best = 0x80; double bestd = 1e9;
    for (int p = 0; p < 256; p++) {
        int v = axis ? game_y(m, player, p) : game_x(m, player, p);
        double d = fabs(v - target);
        if (d < bestd - 1e-9) { bestd = d; best = p; }
    }
    return best;
}

/* the calibration may be missing (0 scale) early in boot: fall back to a plain linear map */
static bool calibrated(lw_machine *m, int player)
{
    return c123w(m, player ? 0x4090b4 : 0x4090b0) != 0 && c123w(m, player ? 0x4090b6 : 0x4090b2) != 0;
}

/* credit counter in master work RAM (found by inserting coins: $107031) */
int lw_credits(lw_machine *m) { return m->ram_master[0x7031]; }

/* Free play: whenever fewer than two credits are left, drop a coin in (a short
 * pulse on the coin switch, then a pause, like a real coin mech).  The game
 * itself counts it, so starting, joining in and continuing all just work. */
static bool free_play_coin(lw_machine *m, lw_controls *c)
{
    if (!c->free_play || c->test_mode) { c->fp_phase = 0; return false; }
    if (c->fp_phase > 0) { c->fp_phase--; return c->fp_phase >= 8; }   /* 5 frames down, 8 up */
    if (lw_credits(m) < 2 && m->frame > 120) { c->fp_phase = 13; return true; }
    return false;
}

void lw_gun_screen_range(int *ymin, int *ymax) { *ymin = 0x30; *ymax = 0x30 + 0x7f; }

void lw_input_apply(lw_machine *m, lw_controls *c, double dt)
{
    /* ---- wheel ---- */
    double target = 0;
    if (c->analog_steer_active) target = c->analog_steer;
    else {
        if (c->steer_left) target -= 1;
        if (c->steer_right) target += 1;
    }
    double rate = c->steer_speed > 0 ? c->steer_speed : 3.0;   /* full lock per second */
    if (c->analog_steer_active) c->wheel = target;
    else if (target == 0) {
        double back = rate * 1.6 * dt;     /* self-centring is a little faster */
        if (c->wheel > 0) c->wheel = c->wheel > back ? c->wheel - back : 0;
        else c->wheel = -c->wheel > back ? c->wheel + back : 0;
    } else {
        double step = rate * dt;
        /* reversing direction snaps through centre quickly */
        if ((target > 0 && c->wheel < 0) || (target < 0 && c->wheel > 0)) step *= 2.5;
        if (c->wheel < target) { c->wheel += step; if (c->wheel > target) c->wheel = target; }
        else { c->wheel -= step; if (c->wheel < target) c->wheel = target; }
    }
    int wv = 0x80 + (int)lround(c->wheel * 0x7e);
    if (wv < 1) wv = 1;
    if (wv > 0xff) wv = 0xff;
    m->in.an[5] = (u8)wv;

    /* ---- pedals ---- */
    double gas_t = c->analog_gas_active ? c->analog_gas : (c->gas ? 1 : 0);
    double brk_t = c->analog_brake_active ? c->analog_brake : (c->brake ? 1 : 0);
    double pr = 8.0 * dt;
    c->gas_pos += (gas_t > c->gas_pos) ? fmin(pr, gas_t - c->gas_pos) : -fmin(pr, c->gas_pos - gas_t);
    c->brake_pos += (brk_t > c->brake_pos) ? fmin(pr, brk_t - c->brake_pos) : -fmin(pr, c->brake_pos - brk_t);
    m->in.an[7] = (u8)lround(c->gas_pos * 0x80);
    m->in.an[6] = (u8)lround(c->brake_pos * 0x40);

    /* ---- guns ---- */
    for (int p = 0; p < 2; p++) {
        int chx = p ? 3 : 4, chy = p ? 1 : 2;
        if (!c->gun[p].valid) continue;
        double gx = c->gun[p].x, gy = c->gun[p].y;   /* native screen pixels */
        if (calibrated(m, p)) {
            m->in.an[chx] = (u8)best_pot(m, p, 0, gx);
            m->in.an[chy] = (u8)best_pot(m, p, 1, gy);
        } else {
            int vx = (int)lround(gx / LW_VIS_W * 255), vy = (int)lround(gy / LW_VIS_H * 255);
            m->in.an[chx] = (u8)(vx < 0 ? 0 : vx > 255 ? 255 : vx);
            m->in.an[chy] = (u8)(vy < 0 ? 0 : vy > 255 ? 255 : vy);
        }
    }

    /* ---- buttons (active low) ---- */
    u8 h = 0xff;
    if (c->gun[0].trigger) h &= ~0x20;
    if (c->gun[1].trigger) h &= ~0x10;
    m->in.mcuh = h;
    u8 b = 0xff;
    if (c->start1) b &= ~0x80;
    if (c->start2) b &= ~0x40;
    m->in.mcub = b;
    u8 cc = 0xff;
    if (c->coin1 || free_play_coin(m, c)) cc &= ~0x20;
    if (c->coin2) cc &= ~0x10;
    if (c->service_coin) cc &= ~0x40;
    m->in.mcuc = cc;
    u8 dsw = 0xff;
    if (c->test_mode) dsw &= ~0x80;
    if (!c->drugs_message) dsw &= ~0x40;
    m->in.dsw = dsw;
}
