/* ROM loading from the MAME luckywld.zip set (and namcoc68.zip for the I/O MCU). */
#include "lw.h"
#include "miniz.h"
#include "miniz_zip.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

typedef struct { mz_zip_archive zip; bool open; } zipf;

static void *zip_get(zipf *z, const char *name, size_t want, char *err, size_t errlen)
{
    int n = (int)mz_zip_reader_get_num_files(&z->zip);
    for (int i = 0; i < n; i++) {
        char fn[256];
        mz_zip_reader_get_filename(&z->zip, i, fn, sizeof fn);
        const char *base = strrchr(fn, '/'); base = base ? base + 1 : fn;
        if (strcasecmp(base, name) == 0) {
            size_t sz = 0;
            void *p = mz_zip_reader_extract_to_heap(&z->zip, i, &sz, 0);
            if (!p) { snprintf(err, errlen, "Could not extract %s", name); return NULL; }
            if (want && sz != want) {
                snprintf(err, errlen, "%s has the wrong size (%u bytes, expected %u)", name, (unsigned)sz, (unsigned)want);
                free(p); return NULL;
            }
            return p;
        }
    }
    snprintf(err, errlen, "%s is missing from the zip", name);
    return NULL;
}

#define GET(var, name, size) u8 *var = zip_get(&z, name, size, err, errlen); if (!var) goto fail;

static void load16(u8 *dst, const u8 *even, const u8 *odd, size_t n)
{
    for (size_t i = 0; i < n; i++) { dst[i * 2] = even[i]; dst[i * 2 + 1] = odd[i]; }
}

int lw_game = GAME_LUCKYWLD;
static bool zip_has(zipf *z, const char *name)
{
    int n = (int)mz_zip_reader_get_num_files(&z->zip);
    for (int i = 0; i < n; i++) {
        char fn[256]; mz_zip_reader_get_filename(&z->zip, i, fn, sizeof fn);
        const char *base = strrchr(fn, '/'); base = base ? base + 1 : fn;
        if (strcasecmp(base, name) == 0) return true;
    }
    return false;
}
/* 128 KB data ROM pair at start, mirrored over 512 KB (NAMCOS2_DATA_LOAD_x_128K) */
static void data128(u8 *dst, const u8 *e, const u8 *o) { for (int k = 0; k < 4; k++) load16(dst + k * 0x40000, e, o, 0x20000); }

static int load_sgunner2(lw_roms *r, zipf *zz, char *err, size_t errlen)
{
    zipf z = *zz;
    { GET(a, "sns2mpr0.bin", 0x20000) GET(b, "sns2mpr1.bin", 0x20000) load16(r->master, a, b, 0x20000); free(a); free(b); }
    { GET(a, "sns_spr0.bin", 0x10000) GET(b, "sns_spr1.bin", 0x10000) load16(r->slave, a, b, 0x10000); free(a); free(b); }
    { GET(a, "sns_dat0.13s", 0x20000) GET(b, "sns_dat1.13p", 0x20000) data128(r->data, a, b); free(a); free(b); }
    { GET(a, "sns_dat2.13r", 0x20000) GET(b, "sns_dat3.13n", 0x20000) data128(r->data + 0x100000, a, b); free(a); free(b); }
    { GET(s, "sns_snd0.bin", 0x20000) memcpy(r->audio, s, 0x20000); free(s); }
    for (int f = 0; f < 8; f++) {
        char n[32]; snprintf(n, sizeof n, "sns_obj%d.bin", f);
        GET(o, n, 0x80000)
        size_t base = (f >= 4) ? 0x200000 : 0;
        for (size_t i = 0; i < 0x80000; i++) r->spr[base + i * 4 + (f & 3)] = o[i];
        free(o);
    }
    for (int f = 0; f < 4; f++) { char n[32]; snprintf(n, sizeof n, "sns_chr%d.bin", f); GET(c, n, 0x80000) memcpy(r->chr + f * 0x80000, c, 0x80000); free(c); }
    { GET(m, "sns_sha0.bin", 0x80000) memcpy(r->chrmask, m, 0x80000); free(m); }
    { GET(v1, "sns_voi1.bin", 0x80000) GET(v2, "sns_voi2.bin", 0x80000)
      for (int i = 0; i < 0x80000; i++) { r->voice[i] = v1[i] << 8; r->voice[0x80000 + i] = v2[i] << 8; } free(v1); free(v2); }
    { GET(nv, "sgunner2.nv", 0x2000) memcpy(r->nvdefault, nv, 0x2000); free(nv); }
    return 1;
fail:
    return 0;
}

static int load_sgunner(lw_roms *r, zipf *zz, char *err, size_t errlen)       /* Steel Gunner (Rev B): C65 I/O board */
{
    zipf z = *zz;
    { GET(a, "sn2mpr0b.11d", 0x20000) GET(b, "sn2mpr1b.13d", 0x20000) load16(r->master, a, b, 0x20000); free(a); free(b); }
    { GET(a, "sn1spr0.11k", 0x10000) GET(b, "sn1spr1.13k", 0x10000) load16(r->slave, a, b, 0x10000); free(a); free(b); }
    { GET(a, "sn1_dat0.13s", 0x20000) GET(b, "sn1_dat1.13p", 0x20000) data128(r->data, a, b); free(a); free(b); }
    { GET(s, "sn1_snd0.8j", 0x20000) memcpy(r->audio, s, 0x20000); free(s); }
    static const char *obj[8] = { "sn_obj0.8c", "sn_obj1.12c", "sn_obj2.10c", "sn_obj3.14c", "sn_obj4.9c", "sn_obj5.13c", "sn_obj6.11c", "sn_obj7.15c" };
    for (int f = 0; f < 8; f++) {
        GET(o, obj[f], 0x80000)
        size_t base = (f >= 4) ? 0x200000 : 0;
        for (size_t i = 0; i < 0x80000; i++) r->spr[base + i * 4 + (f & 3)] = o[i];
        free(o);
    }
    { GET(c, "sn_chr0.11n", 0x80000) memcpy(r->chr, c, 0x80000); free(c); }
    { GET(c, "sn_chr1.11p", 0x80000) memcpy(r->chr + 0x80000, c, 0x80000); free(c); }
    { GET(m, "sn_sha0.8n", 0x80000) memcpy(r->chrmask, m, 0x80000); free(m); }
    { GET(v1, "sn_voi1.3m", 0x80000) GET(v2, "sn_voi2.3l", 0x80000)
      for (int i = 0; i < 0x80000; i++) { r->voice[i] = v1[i] << 8; r->voice[0x80000 + i] = v2[i] << 8; } free(v1); free(v2); }
    { GET(nv, "sgunner.nv", 0x2000) memcpy(r->nvdefault, nv, 0x2000); free(nv); }
    { GET(c, "sys2c65c.bin", 0x8000) memcpy(r->mcu, c, 0x8000); free(c); }
    return 1;
fail:
    return 0;
}

/* Burning Force (Japan, Rev C): standard System 2 board, C65 I/O, sprites + ROZ */
const char *lw_extra_zip;   /* zip holding lh5762.6n (MAME: ordyne.zip) when the game's zip lacks it */
static void gfx128(u8 *dst, const u8 *src) { for (int k = 0; k < 4; k++) memcpy(dst + k * 0x20000, src, 0x20000); }   /* NAMCOS2_GFXROM_LOAD_128K */
static int load_burnforc(lw_roms *r, zipf *zz, char *err, size_t errlen)
{
    zipf z = *zz;
    { GET(a, "bu1_mpr0c.bin", 0x20000) GET(b, "bu1_mpr1c.bin", 0x20000) load16(r->master, a, b, 0x20000); free(a); free(b); }
    { GET(a, "bu1_spr0.bin", 0x10000) GET(b, "bu1_spr1.bin", 0x10000) load16(r->slave, a, b, 0x10000); free(a); free(b); }
    { GET(a, "bu1_dat0.13s", 0x20000) GET(b, "bu1_dat1.13p", 0x20000) data128(r->data, a, b); free(a); free(b); }
    { GET(s, "bu1_snd0.bin", 0x20000) memcpy(r->audio, s, 0x20000); free(s); }
    { GET(c, "sys2c65c.bin", 0x8000) memcpy(r->mcu, c, 0x8000); free(c); }
    /* sprites: ROM_LOAD32_BYTE obj-0..3 at bytes 3,2,1,0; obj_layout 32x32x8, decoded here to 1 KB a sprite, a byte a pixel */
    {
        u8 *raw = malloc(0x200000); if (!raw) { snprintf(err, errlen, "out of memory"); goto fail; }
        for (int f = 0; f < 4; f++) {
            char n[32]; snprintf(n, sizeof n, "bu_obj-%d.bin", f);
            u8 *o = zip_get(&z, n, 0x80000, err, errlen); if (!o) { free(raw); goto fail; }
            for (size_t i = 0; i < 0x80000; i++) raw[i * 4 + (3 - f)] = o[i];
            free(o);
        }
        for (int code = 0; code < 2048; code++) {
            const u8 *src = raw + code * 1024;
            u8 *dst = r->spr + code * 1024;
            for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
                int pix = 0;
                for (int p = 0; p < 8; p++) {
                    int bit = y * 256 + (x >> 2) * 32 + (x & 3) + 4 * p;
                    if (src[bit >> 3] & (0x80 >> (bit & 7))) pix |= 0x80 >> p;
                }
                dst[y * 32 + x] = (u8)pix;
            }
        }
        free(raw);
    }
    for (int f = 0; f < 6; f++) { char n[32]; snprintf(n, sizeof n, "bu_chr-%d.bin", f); GET(c, n, 0x20000) gfx128(r->chr + f * 0x80000, c); free(c); }
    memset(r->roz, 0xff, sizeof r->roz);
    for (int f = 0; f < 7; f++) { char n[32]; snprintf(n, sizeof n, "bu_roz-%d.bin", f); GET(c, n, 0x20000) gfx128(r->roz + f * 0x80000, c); free(c); }
    { GET(m, "bu_shape.bin", 0x20000) gfx128(r->chrmask, m); free(m); }
    { GET(v1, "bu_voi-1.bin", 0x80000) for (int i = 0; i < 0x80000; i++) r->voice[i] = v1[i] << 8; free(v1); }
    memset(r->nvdefault, 0xff, sizeof r->nvdefault);     /* NVRAM DEFAULT_ALL_1, no default file */
    if (zip_has(&z, "lh5762.6n")) { GET(l, "lh5762.6n", 0x2000) memcpy(r->scalelut, l, 0x2000); free(l); }
    else {
        mz_zip_archive mz; memset(&mz, 0, sizeof mz);
        if (!lw_extra_zip || !mz_zip_reader_init_file(&mz, lw_extra_zip, 0)) { snprintf(err, errlen, "lh5762.6n missing (put ordyne.zip next to burnforc.zip)"); goto fail; }
        zipf z2; z2.zip = mz; z2.open = true;
        u8 *l = zip_get(&z2, "lh5762.6n", 0x2000, err, errlen);
        mz_zip_reader_end(&z2.zip);
        if (!l) goto fail;
        memcpy(r->scalelut, l, 0x2000); free(l);
    }
    return 1;
fail:
    return 0;
}

int lw_load_roms(lw_roms *r, const char *zip_path, const char *mcu_zip_path, char *err, size_t errlen)
{
    zipf z; memset(&z, 0, sizeof z);
    memset(r, 0, sizeof *r);
    if (!mz_zip_reader_init_file(&z.zip, zip_path, 0)) {
        snprintf(err, errlen, "Could not open %s", zip_path);
        return 0;
    }
    z.open = true;
    if (zip_has(&z, "sns2mpr0.bin")) {
        lw_game = GAME_SGUNNER2;
        memset(r->roz, 0xff, sizeof r->roz);
        if (!load_sgunner2(r, &z, err, errlen)) goto fail;
        mz_zip_reader_end(&z.zip); z.open = false;
        goto mcu;
    }
    if (zip_has(&z, "sn2mpr0b.11d")) {
        lw_game = GAME_SGUNNER;
        memset(r->roz, 0xff, sizeof r->roz);
        if (!load_sgunner(r, &z, err, errlen)) goto fail;
        mz_zip_reader_end(&z.zip); z.open = false;
        goto c65;
    }
    if (zip_has(&z, "bu1_mpr0c.bin")) {
        lw_game = GAME_BURNFORC;
        static char extra[512];
        if (!lw_extra_zip) {
            snprintf(extra, sizeof extra, "%s", zip_path);
            char *sl = strrchr(extra, '/');
            if (sl) snprintf(sl + 1, sizeof extra - (size_t)(sl + 1 - extra), "ordyne.zip"); else snprintf(extra, sizeof extra, "ordyne.zip");
            lw_extra_zip = extra;
        }
        if (!load_burnforc(r, &z, err, errlen)) goto fail;
        mz_zip_reader_end(&z.zip); z.open = false;
        goto c65;
    }
    lw_game = GAME_LUCKYWLD;
    {
        GET(mp0, "lw2mp0.11d", 0x20000) GET(mp1, "lw2mp1.13d", 0x20000)
        load16(r->master, mp0, mp1, 0x20000); free(mp0); free(mp1);
    }
    {
        GET(sp0, "lw1sp0.11k", 0x20000) GET(sp1, "lw1sp1.13k", 0x20000)
        load16(r->slave, sp0, sp1, 0x20000); free(sp0); free(sp1);
    }
    {
        GET(d0, "lw1dat0.13s", 0x80000) GET(d1, "lw1dat1.13p", 0x80000)
        GET(d2, "lw1dat2.13r", 0x80000) GET(d3, "lw1dat3.13n", 0x80000)
        load16(r->data, d0, d1, 0x80000); load16(r->data + 0x100000, d2, d3, 0x80000);
        free(d0); free(d1); free(d2); free(d3);
    }
    {
        GET(s, "lw1snd0.7j", 0x20000) memcpy(r->audio, s, 0x20000); free(s);
    }
    {
        static const char *obj[8] = { "lw1obj0.3p","lw1obj1.3w","lw1obj2.3t","lw1obj3.3y",
                                      "lw1obj4.3s","lw1obj5.3x","lw1obj6.3u","lw1obj7.3z" };
        for (int f = 0; f < 8; f++) {
            GET(o, obj[f], 0x80000)
            size_t base = (f >= 4) ? 0x200000 : 0;
            for (size_t i = 0; i < 0x80000; i++) r->spr[base + i * 4 + (f & 3)] = o[i];
            free(o);
        }
    }
    {
        static const char *chr[6] = { "lw1chr0.11n","lw1chr1.11p","lw1chr2.11r","lw1chr3.11s","lw1chr4.9n","lw1chr5.9p" };
        for (int f = 0; f < 6; f++) { GET(c, chr[f], 0x80000) memcpy(r->chr + f * 0x80000, c, 0x80000); free(c); }
    }
    {
        GET(r1, "lw1roz1.23c", 0x80000) memcpy(r->roz + 0x080000, r1, 0x80000); free(r1);
        GET(r2, "lw1roz2.23e", 0x80000) memcpy(r->roz + 0x000000, r2, 0x80000); free(r2);
        GET(r0, "lw1roz0.23b", 0x80000) memcpy(r->roz + 0x1c0000, r0, 0x80000); free(r0);
    }
    {
        GET(m, "lw1sha0.7n", 0x80000) memcpy(r->chrmask, m, 0x80000); free(m);
        GET(rm, "lw1rzs0.20z", 0x80000)
        for (int i = 0; i < 0x80000; i++) {          /* init_luckywld: bit-reverse the ROZ mask */
            u8 c = rm[i], o = 0;
            for (int b = 0; b < 8; b++) if (c & (1 << b)) o |= 0x80 >> b;
            r->rozmask[i] = o;
        }
        free(rm);
    }
    {
        GET(v1, "lw1voi1.3m", 0x80000) GET(v2, "lw1voi2.3l", 0x80000)
        for (int i = 0; i < 0x80000; i++) { r->voice[i] = v1[i] << 8; r->voice[0x80000 + i] = v2[i] << 8; }
        free(v1); free(v2);
    }
    {
        GET(c, "lw1ld8.10w", 0x100) memcpy(r->roadclut, c, 0x100); free(c);
        GET(nv, "luckywld.nv", 0x2000) memcpy(r->nvdefault, nv, 0x2000); free(nv);
    }
    mz_zip_reader_end(&z.zip); z.open = false;

mcu:
    /* I/O MCU program: MAME device ROM namcoc68.zip / c68.bin */
    r->have_mcu = false;
    if (mcu_zip_path) {
        mz_zip_archive mz; memset(&mz, 0, sizeof mz);
        if (mz_zip_reader_init_file(&mz, mcu_zip_path, 0)) {
            zipf z2; z2.zip = mz; z2.open = true;
            char e2[128];
            u8 *c = zip_get(&z2, "c68.bin", 0x8000, e2, sizeof e2);
            if (c) { memcpy(r->mcu, c, 0x8000); free(c); r->have_mcu = true; }
            mz_zip_reader_end(&z2.zip);
        }
    }
    return 1;
c65:
    /* C65 I/O MCU: the HD63705's own ROM, MAME device ROM namcoc65.zip / sys2mcpu.bin; the external ROM came with the game */
    r->have_mcu = false;
    if (mcu_zip_path) {
        mz_zip_archive mz; memset(&mz, 0, sizeof mz);
        if (mz_zip_reader_init_file(&mz, mcu_zip_path, 0)) {
            zipf z2; z2.zip = mz; z2.open = true;
            char e2[128];
            u8 *c = zip_get(&z2, "sys2mcpu.bin", 0x2000, e2, sizeof e2);
            if (c) { memcpy(r->mcu_int, c, 0x2000); free(c); r->have_mcu = true; }
            mz_zip_reader_end(&z2.zip);
        }
    }
    return 1;
fail:
    if (z.open) mz_zip_reader_end(&z.zip);
    return 0;
}
