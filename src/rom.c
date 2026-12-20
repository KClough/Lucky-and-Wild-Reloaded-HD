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

int lw_load_roms(lw_roms *r, const char *zip_path, const char *mcu_zip_path, char *err, size_t errlen)
{
    zipf z; memset(&z, 0, sizeof z);
    memset(r, 0, sizeof *r);
    if (!mz_zip_reader_init_file(&z.zip, zip_path, 0)) {
        snprintf(err, errlen, "Could not open %s", zip_path);
        return 0;
    }
    z.open = true;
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
fail:
    if (z.open) mz_zip_reader_end(&z.zip);
    return 0;
}
