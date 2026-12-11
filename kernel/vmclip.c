/* SPDX-License-Identifier: GPL-2.0-or-later
 * The clipboard for DOS programs: INT 2Fh AX=1700h-1709h, as in a
 * Windows 3.x/9x DOS box (docs/cleanroom/dosclip.md).
 *
 * One clipboard for every DOS VM. The kernel keeps its formats; the DOS
 * window (DOSPRMPT) copies text between it and USER32's clipboard:
 * vendor AL=15h takes what DOS programs changed, AL=16h puts the
 * desktop's text in (vm.c's api calls vmclip_api). */
#include "kernel.h"

#define CLIP_MAX (256u * 1024)      /* every format together (our choice) */
#define CLIP_FORMATS 16

static struct fmt {
    u16 id;
    u32 size;
    u8 *data;
} fmts[CLIP_FORMATS];
static u32 total;
static u8 opener;                   /* the VM that has it open, 0 none */
static u32 dos_gen, win_gen;        /* changes by DOS programs; those taken by the desktop */

static struct fmt *find(u16 id)
{
    for (int i = 0; i < CLIP_FORMATS; i++)
        if (fmts[i].data && fmts[i].id == id)
            return &fmts[i];
    return NULL;
}

/* a text format missing is answered from the other one (our choice) */
static struct fmt *find_text(u16 id)
{
    struct fmt *f = find(id);
    if (!f && (id == 1 || id == 7))
        f = find(id == 1 ? 7 : 1);
    return f;
}

static void drop(struct fmt *f)
{
    total -= f->size;
    heap_free(f->data);
    f->data = NULL;
    f->size = 0;
}

static void empty(void)
{
    for (int i = 0; i < CLIP_FORMATS; i++)
        if (fmts[i].data)
            drop(&fmts[i]);
}

/* 1 stored */
static int put(u16 id, const u8 *src, u32 n)
{
    struct fmt *f = find(id);
    if (f)
        drop(f);
    if (!n || n > CLIP_MAX - total)
        return 0;
    for (int i = 0; i < CLIP_FORMATS && !f; i++)
        if (!fmts[i].data)
            f = &fmts[i];
    if (!f)
        return 0;
    u8 *d = heap_alloc(n, 0);
    if (!d)
        return 0;
    memcpy(d, src, n);
    f->id = id;
    f->size = n;
    f->data = d;
    total += n;
    return 1;
}

static int user_ok(uptr a, u32 n)
{
    return a < 0xC0000000u && n <= 0xC0000000u - a;
}

/* INT 2Fh AX=17xxh of a DOS VM's program. es: ES's base; bx: BX or EBX.
 * 1 if answered (AX set). */
int vmclip_call(struct regs *r, uptr es, u32 bx)
{
    struct vm *v = vm_cur;
    u32 ax = 0;
    if (!v || v->id == 1)
        return 0;
    u16 fn = (u16)r->eax, fmt = (u16)r->edx;
    switch (fn) {
    case 0x1700:
        ax = 0x0101;
        break;
    case 0x1701:
        if (!opener || opener == v->id) {
            opener = (u8)v->id;
            ax = 1;
        }
        break;
    case 0x1702:
        if (opener && opener != v->id)
            break;
        empty();
        dos_gen++;
        ax = 1;
        break;
    case 0x1703: {
        u32 n = (r->esi & 0xFFFF) << 16 | (r->ecx & 0xFFFF);
        uptr a = es + bx;
        if ((opener && opener != v->id) || !user_ok(a, n))
            break;
        LAUNDER(a);
        if (put(fmt, (const u8 *)a, n)) {
            dos_gen++;
            ax = 1;
        }
        break;
    }
    case 0x1704: {
        struct fmt *f = find_text(fmt);
        u32 n = f ? f->size : 0;
        SET16(r->eax, n);
        SET16(r->edx, n >> 16);
        return 1;
    }
    case 0x1705: {
        struct fmt *f = find_text(fmt);
        uptr a = es + bx;
        if (!f || !user_ok(a, f->size))
            break;
        LAUNDER(a);
        memcpy((u8 *)a, f->data, f->size);
        ax = 1;
        break;
    }
    case 0x1708:
        if (opener == v->id)
            opener = 0;
        ax = 1;
        break;
    case 0x1709: {
        u32 want = (r->esi & 0xFFFF) << 16 | (r->ecx & 0xFFFF), room = CLIP_MAX - total;
        u32 n = want <= room ? room : 0;
        SET16(r->eax, n);
        SET16(r->edx, n >> 16);
        return 1;
    }
    default:
        return 0;                   /* 1706h, 1707h, 170Ah...: not ours */
    }
    SET16(r->eax, ax);
    return 1;
}

/* the VM ends: it no longer has the clipboard open */
void vmclip_vm_gone(struct vm *v)
{
    if (opener == v->id)
        opener = 0;
}

/* Vendor AL=15h/16h for the DOS window (docs/cleanroom/dosclip.md):
 * 0 or an error for AX. The list: word format, doubleword size, bytes;
 * a word 0 ends it. */
u32 vmclip_api(u32 fn, struct regs *r, uptr es_base, uptr ds_base, int pm)
{
    u32 di = pm ? r->edi : (r->edi & 0xFFFF), si = pm ? r->esi : (r->esi & 0xFFFF);
    u32 cx = pm ? r->ecx : (r->ecx & 0xFFFF);
    if (fn == 0x15) {
        if (dos_gen == win_gen)
            return 8;
        u32 need = 2;
        for (int i = 0; i < CLIP_FORMATS; i++)
            if (fmts[i].data)
                need += 6 + fmts[i].size;
        r->edx = need;              /* also when the buffer is too small */
        uptr d = es_base + di;
        if (cx < need)
            return 7;
        if (!user_ok(d, cx))
            return 7;
        LAUNDER(d);
        u8 *o = (u8 *)d;
        for (int i = 0; i < CLIP_FORMATS; i++)
            if (fmts[i].data) {
                memcpy(o, &fmts[i].id, 2);
                memcpy(o + 2, &fmts[i].size, 4);
                memcpy(o + 6, fmts[i].data, fmts[i].size);
                o += 6 + fmts[i].size;
            }
        o[0] = o[1] = 0;
        win_gen = dos_gen;
        return 0;
    }
    if (fn == 0x16) {
        uptr a = ds_base + si;
        if (dos_gen != win_gen || opener)
            return 8;
        if (!user_ok(a, cx))
            return 7;
        LAUNDER(a);
        const u8 *p = (const u8 *)a, *end = p + cx;
        empty();
        while (p + 2 <= end) {
            u16 id;
            u32 n;
            memcpy(&id, p, 2);
            if (!id || p + 6 > end)
                break;
            memcpy(&n, p + 2, 4);
            if (n > (u32)(end - p - 6))
                return 7;
            put(id, p + 6, n);
            p += 6 + n;
        }
        return 0;
    }
    return 1;
}
