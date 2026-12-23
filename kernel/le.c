/* SPDX-License-Identifier: GPL-2.0-or-later
 * Loader for LE ("linear executable") files: the format of Windows 3.x/9x
 * virtual device drivers (VxD).
 *
 * Every object gets its own run of zeroed frames and is used through the
 * kernel's mapping of all memory (KBASE + phys), so VxD code lives in the
 * shared arena above 0xC0000000, as in Windows 9x. Fixups are applied once
 * at load time; only internal references are allowed (a VxD reaches other
 * VxDs and the VMM through INT 20h dynalinks, not through imports). */
#include "kernel.h"
#include "bootinfo.h"


struct le_ctx {
    const u8 *file, *le;
    u32 len;
    struct le_image *img;
    u32 nfix, nsel;
};

static int bad(const char *name, const char *what)
{
    kprintf("le: %s: %s\n", name, what);
    return 0;
}

/* Offset of an entry point by ordinal (entry table), or 0 with *obj = 0. */
static u32 entry(struct le_ctx *c, u32 ordinal, u32 *obj)
{
    const u8 *p = c->le + rd32(c->le + 0x5C), *end = c->file + c->len;
    u32 ord = 1;
    *obj = 0;
    while (p < end && p[0]) {
        u32 cnt = p[0], type = p[1];
        if (type == 0) {            /* unused ordinals */
            ord += cnt;
            p += 2;
            continue;
        }
        u32 o = rd16(p + 2), esz = type == 1 ? 3 : type == 2 ? 5 : type == 3 ? 5 : 0;
        if (!esz)
            return 0;
        p += 4;
        for (u32 i = 0; i < cnt; i++, ord++, p += esz) {
            if (ord != ordinal)
                continue;
            *obj = o;
            return type == 3 ? rd32(p + 1) : rd16(p + 1);
        }
    }
    return 0;
}

static int apply(struct le_ctx *c, u32 page_lin, const u8 *rec, const u8 *rend, const u8 **next)
{
    struct le_image *img = c->img;
    const u8 *p = rec;
    u8 src = p[0], fl = p[1];
    u32 cnt = 1, tobj = 0, toff = 0;
    s32 srcoff = 0;
    p += 2;
    if (src & 0x20)
        cnt = *p++;
    else {
        srcoff = (short)rd16(p);
        p += 2;
    }
    switch (fl & 3) {
    case 0:                         /* internal reference */
        if (fl & 0x40) { tobj = rd16(p); p += 2; } else tobj = *p++;
        if ((src & 0xF) != 2) {
            if (fl & 0x10) { toff = rd32(p); p += 4; } else { toff = rd16(p); p += 2; }
        }
        break;
    case 3: {                       /* internal entry by ordinal */
        u32 ord;
        if (fl & 0x40) { ord = rd16(p); p += 2; } else ord = *p++;
        toff = entry(c, ord, &tobj);
        break;
    }
    default:
        return bad(img->name, "imported fixups are not supported");
    }
    if (fl & 4) {                   /* additive */
        if (fl & 0x20) { toff += rd32(p); p += 4; } else { toff += rd16(p); p += 2; }
    }
    if (!tobj || tobj > img->nobj)
        return bad(img->name, "fixup to a bad object");
    u32 target = img->base[tobj - 1] + toff;
    /* the real-mode part runs from the loader's buffer (rminit.c) */
    u16 sel = !(img->flags[tobj - 1] & 0x2010) ? boot.temp_seg :
              (img->flags[tobj - 1] & 4) ? SEL_KCODE : SEL_KDATA;
    for (u32 i = 0; i < cnt; i++) {
        if (src & 0x20) {
            srcoff = (short)rd16(p);
            p += 2;
        }
        if (p > rend)
            return bad(img->name, "fixup record runs past its page");
        uptr a = page_lin + (u32)srcoff;
        switch (src & 0xF) {
        case 0x07: poke32(a, target); break;
        case 0x08: poke32(a, target - (a + 4)); break;
        case 0x05: poke16(a, (u16)toff); break;
        case 0x02: poke16(a, sel); c->nsel++; break;
        case 0x03: poke16(a, (u16)toff); poke16(a + 2, sel); c->nsel++; break;
        case 0x06: poke32(a, target); poke16(a + 4, sel); c->nsel++; break;
        default:
            kprintf("le: %s: fixup type %x\n", img->name, src);
            return 0;
        }
        c->nfix++;
    }
    *next = p;
    return 1;
}

static void track(struct le_image *img);

int le_load(const u8 *file, u32 len, const char *name, struct le_image *img)
{
    struct le_ctx c = { file, 0, len, img, 0, 0 };
    memset(img, 0, sizeof *img);
    for (u32 i = 0; i < sizeof img->name - 1 && name[i]; i++)
        img->name[i] = name[i];
    if (len < 0x40 || rd16(file) != 0x5A4D)
        return bad(img->name, "not an MZ file");
    u32 lfa = rd32(file + 0x3C);
    if (lfa + 0xC4 > len || file[lfa] != 'L' || file[lfa + 1] != 'E')
        return bad(img->name, "not an LE file");
    const u8 *le = c.le = file + lfa;
    u32 psize = rd32(le + 0x28), lastsz = rd32(le + 0x2C), npages = rd32(le + 0x14);
    u32 nobj = rd32(le + 0x44);
    if (!psize || psize > 4096 || (psize & (psize - 1)) || !nobj || nobj > LE_MAX_OBJ)
        return bad(img->name, "unsupported layout");
    const u8 *ot = le + rd32(le + 0x40), *pm = le + rd32(le + 0x48);
    const u8 *fpt = le + rd32(le + 0x68), *frt = le + rd32(le + 0x6C);
    u32 data = rd32(le + 0x80);
    img->nobj = nobj;
    img->mflags = rd32(le + 0x10);
    img->eip_obj = rd32(le + 0x18);
    img->eip = rd32(le + 0x1C);

    for (u32 i = 0; i < nobj; i++) {
        const u8 *o = ot + i * 24;
        u32 vsize = rd32(o), fl = rd32(o + 8), pmi = rd32(o + 12), np = rd32(o + 16);
        u32 frames = (vsize + 4095) / 4096;
        if ((np * psize + 4095) / 4096 > frames)
            frames = (np * psize + 4095) / 4096;
        if (!frames)
            frames = 1;
        u32 phys = frame_alloc_contig(frames);
        if (!phys)
            return bad(img->name, "out of memory");
        u8 *base = P2V(phys);
        memset(base, 0, frames * 4096);
        img->base[i] = (u32)base;
        img->size[i] = vsize;
        img->frames[i] = frames;
        img->flags[i] = fl;
        for (u32 j = 0; j < np; j++) {
            const u8 *e = pm + (pmi - 1 + j) * 4;
            u32 pg = (u32)e[0] << 16 | (u32)e[1] << 8 | e[2];
            switch (e[3]) {
            case 0: {
                u32 n = pg == npages ? lastsz : psize, at = data + (pg - 1) * psize;
                if (!pg || at + n > len)
                    return bad(img->name, "page outside the file");
                memcpy(base + j * psize, file + at, n);
                break;
            }
            case 2: case 3:         /* invalid, zero-filled */
                break;
            default:
                return bad(img->name, "iterated pages are not supported");
            }
        }
    }
    for (u32 i = 0; i < nobj; i++) {
        const u8 *o = ot + i * 24;
        u32 pmi = rd32(o + 12), np = rd32(o + 16);
        for (u32 j = 0; j < np; j++) {
            u32 g = pmi - 1 + j;
            const u8 *p = frt + rd32(fpt + g * 4), *end = frt + rd32(fpt + g * 4 + 4);
            if (end > file + len || p > end)
                return bad(img->name, "bad fixup table");
            while (p < end)
                if (!apply(&c, img->base[i] + j * psize, p, end, &p))
                    return 0;
        }
    }
    u32 dobj, doff = entry(&c, 1, &dobj);
    if (!dobj || dobj > nobj)
        return bad(img->name, "no DDB (entry ordinal 1)");
    img->ddb = img->base[dobj - 1] + doff;
    kprintf("le: %s: %u objects, %u fixups%s, DDB at %p\n", img->name, nobj, c.nfix,
            c.nsel ? " (some to 16-bit selectors)" : "", img->ddb);
    for (u32 i = 0; i < nobj; i++)
        kprintf("le:   object %u at %p, %u bytes, flags %x\n", i + 1, img->base[i], img->size[i], img->flags[i]);
    track(img);
    return 1;
}

/* The loaded images, for le_open_to_ring3. A VxD that gives ring 3 a
 * flat DPL 3 selector (base below the system arena, limit into it) lets
 * ring-3 code reach its memory, as on Windows 98, where the system arena
 * is user accessible: ATI's Radeon mini-VDD does, and its ATI2CQAG.DLL
 * reads the VxD's data. From then on every VxD's objects are opened. */
#define LE_TRACKED 64
static struct le_image *loaded[LE_TRACKED];
static int ring3_open;

static void img_user(struct le_image *img, int on)
{
    for (u32 i = 0; i < img->nobj; i++)
        if (img->base[i]) {
            if (on)
                mm_user_range(img->base[i], img->frames[i] * 4096);
            else
                mm_kernel_range(img->base[i], img->frames[i] * 4096);
        }
}

static void track(struct le_image *img)
{
    for (u32 i = 0; i < LE_TRACKED; i++)
        if (!loaded[i]) {
            loaded[i] = img;
            break;
        }
    if (ring3_open)
        img_user(img, 1);
}

void le_open_to_ring3(void)
{
    if (ring3_open)
        return;
    ring3_open = 1;
    for (u32 i = 0; i < LE_TRACKED; i++)
        if (loaded[i])
            img_user(loaded[i], 1);
}

void le_unload(struct le_image *img)
{
    for (u32 i = 0; i < LE_TRACKED; i++)
        if (loaded[i] == img)
            loaded[i] = NULL;
    img_user(img, 0);
    for (u32 i = 0; i < img->nobj; i++)
        if (img->base[i])
            frame_free_contig(V2P(img->base[i]), img->frames[i]);
    img->nobj = 0;
}
