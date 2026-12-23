/* GDI32.DLL for win98rw: bitmaps in the video memory of a Windows 98
 * display driver (drv.c), its device bitmaps (RC_DEVBITS). The chip draws
 * from them in no time; the CPU would send every pixel over the bus, and
 * read the screen over it for an operation like SRCAND.
 * A program's bitmap stays in our memory, where all drawing on it goes. One
 * that is drawn from again and has not changed gets a copy there
 * (drv_cached); struct surf's drawn says whether the copy still holds. What
 * an operation other than SRCCOPY draws once goes through a small bitmap
 * kept for that (drv_scratch).
 * DirectDraw has the same memory for its surfaces: while a program uses
 * it, and after every change of the mode, there are no bitmaps there.
 * Specification: docs/cleanroom/win16-display.md, "Bitmaps in video memory".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "drv.h"

#define COPIES 32
#define COPY_PIXELS (1024 * 1024)   /* no copy of a larger bitmap */
#define KEEP_USES 256               /* a copy used so lately does not make room for another */
#define SCRATCH_W 256
#define SCRATCH_H 64

struct devbmp {
    struct surf v;                  /* its pixels, for the CPU */
    u8 *hdr;                        /* the driver's physical bitmap; NULL: none */
    u32 hdr16;
    struct surf *of;                /* whose copy, */
    u32 drawn;                      /* and as it was then */
    u32 used;                       /* uses, at the last one */
};
static struct devbmp copies[COPIES], scratch;
static u32 uses;                    /* of all the copies */
static int scratch_refused;

static DWORD dd_pid[8];             /* the programs that use DirectDraw */
static int dd_n;

/* The operations of the source and the screen, by the code's low digit */
static const u32 rops[16] = {
    0, 0x001100A6, 0x00220326, 0x00330008, 0x00440328, 0, 0x00660046, 0x007700E6,
    0x008800C6, 0x00990066, 0, 0x00BB0226, 0x00CC0020, 0x00DD0228, 0x00EE0086, 0,
};
static u8 refused[16];              /* how many times in a row the engine did it */

static void drop(struct devbmp *b)
{
    if (b->of)
        b->of->dev = 0;
    b->of = NULL;
    if (b->hdr) {
        drv_unbitmap(b->hdr16);
        drv_unmap(b->hdr16);
        mem_free(b->hdr);
        b->hdr = NULL;
    }
}

void drv_dev_reset(void)
{
    for (int i = 0; i < COPIES; i++)
        drop(&copies[i]);
    drop(&scratch);
    scratch_refused = 0;
    memset(refused, 0, sizeof refused);
}

void drv_dev_forget(struct surf *s)
{
    if (s->dev)
        drop(&copies[s->dev - 1]);
}

void drv_dev_ddraw(void)
{
    DWORD me = GetCurrentProcessId();
    drv_dev_reset();
    for (int i = 0; i < dd_n && i < 8; i++)
        if (dd_pid[i] == me)
            return;
    if (dd_n < 8)
        dd_pid[dd_n] = me;
    dd_n++;                         /* more than 8: for good */
}

/* whether a program that has used DirectDraw is still there; looked at
 * every two seconds */
static int ddraw_used(void)
{
    static DWORD seen;
    if (!dd_n || dd_n > 8 || GetTickCount() - seen < 2000)
        return dd_n;
    seen = GetTickCount();
    for (int i = 0; i < dd_n; i++) {
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, dd_pid[i]);
        if (!p || WaitForSingleObject(p, 0) == WAIT_OBJECT_0)
            dd_pid[i--] = dd_pid[--dd_n];
        if (p)
            CloseHandle(p);
    }
    if (!dd_n)
        drv_ddraw_ends();
    return dd_n;
}

/* May operation code (a ROP3's) go through video memory now? */
int drv_can_src(u32 code)
{
    return drv_on && !screen_away && !drv_banked && !dd_owned && (code & 15) == code >> 4 && rops[code & 15] &&
           refused[code & 15] < ENGINE_MAX && drv_devbits() && !ddraw_used();
}

/* a bitmap w x h in video memory; 0: no room, or not for such a one */
static int make(struct devbmp *b, int w, int h)
{
    u32 size = drv_bitmap(w, h, 0);
    if (!size || size == 0x80000000u)
        return 0;
    /* the driver counts room for the pixels too, for a bitmap that does not
     * get into video memory: those pages are never touched */
    b->hdr = mem_alloc_raw(size);
    if (!b->hdr)
        return 0;
    memset(b->hdr, 0, size < 1024 ? size : 1024);
    b->hdr16 = drv_map(b->hdr, size);
    u32 r = b->hdr16 ? drv_bitmap(w, h, b->hdr16) : 0;
    if (!r || r == 0x80000000u) {
        if (b->hdr16)
            drv_unmap(b->hdr16);
        mem_free(b->hdr);
        b->hdr = NULL;
        return 0;
    }
    b->v = screen;
    b->v.w = w;
    b->v.h = h;
    b->v.bits = drv_bits(b->hdr);
    if (b->v.bits)
        return 1;
    drop(b);
    return 0;
}

static struct devbmp *oldest(void)
{
    struct devbmp *o = NULL;
    for (int i = 0; i < COPIES; i++)
        if (copies[i].hdr && uses - copies[i].used >= KEEP_USES && (!o || uses - copies[i].used > uses - o->used))
            o = &copies[i];
    return o;
}

/* The copy of s to draw pixels pixels of it from with this operation, or
 * NULL. There is one after s has been drawn from as much as it has pixels
 * and more than once: a window that is painted anew in memory each time
 * gets none. */
struct devbmp *drv_cached(struct surf *s, int pixels, u32 code)
{
    if (!s->owned || s->is_dib || s->is_screen || s->w * s->h > COPY_PIXELS)
        return NULL;
    struct devbmp *b = s->dev ? &copies[s->dev - 1] : NULL;
    if (!b || b->drawn != s->drawn) {
        if (s->want_at != s->drawn) {
            s->want_at = s->drawn;
            s->want = 0;
        }
        int first = !s->want;
        s->want += pixels;
        if (s->want < s->w * s->h || (first && code == 0xCC))
            return NULL;
        if (!b) {
            for (b = copies; b < copies + COPIES && b->hdr; b++)
                ;
            if (b == copies + COPIES) {
                b = oldest();
                if (b)
                    drop(b);
            }
            int ok;
            while (b && !(ok = make(b, s->w, s->h))) {
                struct devbmp *o = oldest();
                if (!o)
                    break;
                drop(o);
            }
            if (!b || !b->hdr) {        /* not soon again */
                s->want = -8 * s->w * s->h;
                return NULL;
            }
            b->of = s;
            s->dev = (short)(b - copies + 1);
        }
        drv_sync();
        const u8 *p = s->bits;
        u8 *q = b->v.bits;
        for (int y = 0; y < s->h; y++, p += s->pitch, q += b->v.pitch)
            memcpy(q, p, (unsigned)(s->w * (s->bpp / 8)));
        b->drawn = s->drawn;
    }
    b->used = ++uses;
    return b;
}

/* The bitmap for what is drawn once, NULL: none. Its size goes to w and h. */
struct devbmp *drv_scratch(struct surf **v, int *w, int *h)
{
    if (!scratch.hdr && (scratch_refused || !make(&scratch, SCRATCH_W, SCRATCH_H))) {
        scratch_refused = 1;
        return NULL;
    }
    *v = &scratch.v;
    *w = SCRATCH_W;
    *h = SCRATCH_H;
    return &scratch;
}

void drv_dev_blt(struct devbmp *b, const RECT *to, int sx, int sy, u32 code)
{
    int i = code & 15;
    if (drv_from(b->hdr16, to, sx, sy, rops[i]))
        refused[i] = 0;
    else if (++refused[i] == ENGINE_MAX && code == 0xCC)
        dbgout("gdi: bitmaps from video memory at %d bpp: not by the chip\n", screen.bpp);
}

/* A blit from a bitmap whose copy still holds, into one rectangle: 0, the
 * long way has to look at it */
int drv_blt_again(struct surf *s, const RECT *to, int sx, int sy, u32 code)
{
    struct devbmp *b = s->dev ? &copies[s->dev - 1] : NULL;
    if (!b || b->drawn != s->drawn || !drv_can_src(code))
        return 0;
    b->used = ++uses;
    cursor_hide();
    drv_dev_blt(b, to, sx, sy, code);
    return 1;
}
