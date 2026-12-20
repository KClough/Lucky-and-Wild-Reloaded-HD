/* Save states.
 * A state is taken between frames, where every chip is at a clean boundary.
 * Layout: "LWSTATE1", version, sizes of the main structures (a state from a
 * different build layout is refused rather than loaded wrongly), then each part.
 */
#include "lw.h"
#include <stdlib.h>
#include <string.h>

#define LW_STATE_VERSION 1

void lw_ser_bytes(lw_ser *s, void *p, size_t n)
{
    if (s->error) return;
    if (s->saving) {
        if (s->pos + n > s->cap) {
            size_t nc = s->cap ? s->cap * 2 : 1 << 20;
            while (nc < s->pos + n) nc *= 2;
            u8 *nb = realloc(s->buf, nc);
            if (!nb) { s->error = true; return; }
            s->buf = nb; s->cap = nc;
        }
        memcpy(s->buf + s->pos, p, n);
    } else {
        if (s->pos + n > s->cap) { s->error = true; return; }
        memcpy(p, s->buf + s->pos, n);
    }
    s->pos += n;
}

static void header(lw_ser *s)
{
    char magic[8] = "LWSTATE1";
    u32 ver = LW_STATE_VERSION, msz = (u32)sizeof(lw_machine);
    char got[8]; memcpy(got, magic, 8);
    LW_SER(s, got); LW_SER(s, ver); LW_SER(s, msz);
    if (!s->saving && (memcmp(got, magic, 8) || ver != LW_STATE_VERSION || msz != sizeof(lw_machine))) s->error = true;
}

static void parts(lw_ser *s, lw_machine *m)
{
    header(s);
    if (s->error) return;
    /* the machine struct holds pointers to things that live outside the state */
    lw_roms *rom = m->rom; void *ctx0 = m->m68k_ctx[0], *ctx1 = m->m68k_ctx[1];
    lw_ser_bytes(s, m, sizeof *m);
    m->rom = rom; m->m68k_ctx[0] = ctx0; m->m68k_ctx[1] = ctx1;
    lw_cpu68k_state(s);
    lw_mcu_state(s);
    lw_sound_state(s);
    lw_ym_state(s);
    lw_video_state(s, m);
    u32 end = 0x454e4421; LW_SER(s, end);
    if (!s->saving && end != 0x454e4421) s->error = true;
}

bool lw_state_save(lw_machine *m, u8 **out, size_t *len)
{
    lw_ser s = { 0 }; s.saving = true;
    parts(&s, m);
    if (s.error) { free(s.buf); return false; }
    *out = s.buf; *len = s.pos;
    return true;
}

bool lw_state_load(lw_machine *m, const u8 *data, size_t len)
{
    /* check everything on a scratch copy first so a bad file never half-loads */
    lw_ser chk = { (u8 *)data, 0, len, false, false };
    header(&chk);
    if (chk.error) return false;
    u8 *backup; size_t blen;
    if (!lw_state_save(m, &backup, &blen)) return false;   /* undo point */
    lw_ser s = { (u8 *)data, 0, len, false, false };
    parts(&s, m);
    if (s.error || s.pos != len) {
        lw_ser u = { backup, 0, blen, false, false };
        parts(&u, m);
        free(backup);
        return false;
    }
    free(backup);
    return true;
}
