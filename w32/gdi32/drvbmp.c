/* GDI32.DLL for win98rw: bitmaps in the video memory of a Windows 98
 * display driver (drv.c), its device bitmaps (RC_DEVBITS). The chip draws
 * from them in no time; the CPU would send every pixel over the bus, and
 * read the screen over it for an operation like SRCAND.
 * A program's bitmap starts in our memory, where drawing on it goes. One
 * that is drawn from again and has not changed gets a copy there
 * (drv_cached); struct surf's drawn says whether the copy still holds. What
 * an operation other than SRCCOPY draws once goes through a small bitmap
 * kept for that (drv_scratch).
 * A bitmap for which it pays moves there altogether (drv_weigh): one that
 * takes parts of the screen, or is drawn on by the chip's operations and
 * shown. Its memory is kept, and the pixels come back to it whenever the
 * video memory is needed or lost (drop), or the CPU works on them (text,
 * GetDIBits).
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
    /* while of's pixels are there and not a copy (of->chip) */
    u8 *mem;                        /* its own memory */
    int mem_pitch;
    u32 mem_drawn;                  /* what that has is as it was then */
    u32 used;                       /* uses, at the last one */
};
static struct devbmp *copies[COPIES], scratch;   /* each made when it is first needed, then kept */
static u32 uses;                    /* of all the copies */
static int scratch_refused;
/* Drivers whose bitmaps are no use here, although they have RC_DEVBITS:
 * they refuse all (MediaGX, V2200) or leave them in our memory
 * (Millennium). After TRIES in a row
 * without a single good one GDI32 stops asking at this depth and pitch. */
#define TRIES 8
static int unfit, fits, tried_bpp, tried_pitch;

static DWORD dd_pid[8];             /* the programs that use DirectDraw */
static int dd_n;

/* The operations of the source and the screen, by the code's low digit */
const u32 src_rops[16] = {
    0, 0x001100A6, 0x00220326, 0x00330008, 0x00440328, 0, 0x00660046, 0x007700E6,
    0x008800C6, 0x00990066, 0, 0x00BB0226, 0x00CC0020, 0x00DD0228, 0x00EE0086, 0,
};
static u8 refused[16];              /* how many times in a row the engine did it */

static void copy_rows(u8 *q, int qp, const u8 *p, int pp, const struct surf *s)
{
    for (int y = 0; y < s->h; y++, p += pp, q += qp)
        memcpy(q, p, (unsigned)(s->w * (s->bpp / 8)));
}

void drv_leave(struct surf *s)
{
    if (!s->chip)
        return;
    struct devbmp *b = copies[s->dev - 1];
    if (b->mem_drawn != s->drawn) {
        drv_sync();
        copy_rows(b->mem, b->mem_pitch, s->bits, s->pitch, s);
    }
    s->bits = b->mem;
    s->pitch = b->mem_pitch;
    s->chip = 0;
    s->gain = 0;
    b->drawn = s->drawn;                /* what is there is a copy now */
}

static void drop(struct devbmp *b)
{
    if (b->of) {
        drv_leave(b->of);
        b->of->dev = 0;
    }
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
        if (copies[i])
            drop(copies[i]);
    drop(&scratch);
    scratch_refused = 0;
    memset(refused, 0, sizeof refused);
}

void drv_dev_forget(struct surf *s)
{
    if (s->chip)
        copies[s->dev - 1]->mem_drawn = s->drawn;    /* nobody wants the pixels */
    if (s->dev)
        drop(copies[s->dev - 1]);
}

static void ddraw_look(void);

void drv_dev_ddraw(void)
{
    DWORD me = GetCurrentProcessId();
    drv_dev_reset();
    for (int i = 0; i < dd_n && i < 8; i++)
        if (dd_pid[i] == me)
            return;
    ddraw_look();                   /* the driver hears of the last one's end before the next begins */
    if (dd_n < 8)
        dd_pid[dd_n] = me;
    dd_n++;                         /* more than 8: for good */
}

/* forgets the programs that have ended; after the last one the driver hears
 * that DirectDraw is over */
static void ddraw_look(void)
{
    if (!dd_n || dd_n > 8)
        return;
    for (int i = 0; i < dd_n; i++) {
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, dd_pid[i]);
        if (!p || WaitForSingleObject(p, 0) == WAIT_OBJECT_0)
            dd_pid[i--] = dd_pid[--dd_n];
        if (p)
            CloseHandle(p);
    }
    if (!dd_n) {
        drv_ddraw_ends();
        unfit = 0;                      /* the memory was DirectDraw's */
    }
}

/* whether a program that has used DirectDraw is still there; looked at
 * every two seconds */
static int ddraw_used(void)
{
    static DWORD seen;
    if (dd_n && GetTickCount() - seen >= 2000) {
        seen = GetTickCount();
        ddraw_look();
    }
    return dd_n;
}

/* Before a mode change: ATI2DRAA.DRV writes to its HAL DLL in ReEnable until
 * it hears that DirectDraw is over, and the DLL went with the last program. */
void drv_dev_mode(void)
{
    drv_dev_reset();
    ddraw_look();
}

static int no_use(void)
{
    if (tried_bpp != screen.bpp || tried_pitch != screen.pitch) {
        tried_bpp = screen.bpp;
        tried_pitch = screen.pitch;
        unfit = fits = 0;
    }
    return !fits && unfit >= TRIES;
}

/* May operation code (a ROP3's) go through video memory now? */
int drv_can_src(u32 code)
{
    if (no_use())
        return 0;
    return drv_on && !screen_away && !drv_banked && !dd_owned && (code & 15) == code >> 4 && src_rops[code & 15] &&
           refused[code & 15] < ENGINE_MAX && drv_devbits() && !ddraw_used();
}

/* a bitmap w x h in video memory; 0: no room, or not for such a one */
static int make_one(struct devbmp *b, int w, int h)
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
    b->v.bits = drv_bits(b->hdr, w * (screen.bpp / 8), h, &b->v.pitch);
    if (b->v.bits)
        return 1;
    drop(b);
    return 0;
}

static int make(struct devbmp *b, int w, int h)
{
    if (no_use())
        return 0;
    if (make_one(b, w, h))
        return fits = 1;
    if (!fits && ++unfit == TRIES)
        dbgout("gdi: no use for the display driver's bitmaps\n");
    return 0;
}

/* The one that was used longest ago, if that is some time: what the drawing
 * now going on has weighed (drv_weigh) never is */
static struct devbmp *oldest(void)
{
    struct devbmp *o = NULL;
    for (int i = 0; i < COPIES; i++) {
        struct devbmp *b = copies[i];
        if (b && b->hdr && uses - b->used >= KEEP_USES && (!o || uses - b->used > uses - o->used))
            o = b;
    }
    return o;
}

/* s's place in video memory, or a new one with nothing in it yet; NULL: none */
static struct devbmp *place(struct surf *s)
{
    struct devbmp *b;
    if (s->dev)
        return copies[s->dev - 1];
    int i = 0;
    while (i < COPIES && copies[i] && copies[i]->hdr)
        i++;
    if (i == COPIES) {
        struct devbmp *o = oldest();
        if (!o)
            return NULL;
        drop(o);
        for (i = 0; copies[i] != o; i++)
            ;
    }
    if (!copies[i] && !(copies[i] = mem_alloc(sizeof *copies[i])))
        return NULL;
    b = copies[i];
    while (!make(b, s->w, s->h)) {
        struct devbmp *o = oldest();
        if (!o)
            return NULL;
        drop(o);
    }
    b->of = s;
    b->drawn = s->drawn - 1;
    b->used = ++uses;
    s->dev = (short)(i + 1);
    return b;
}

static void upload(struct devbmp *b, struct surf *s)
{
    drv_sync();
    copy_rows(b->v.bits, b->v.pitch, s->bits, s->pitch, s);
    b->drawn = s->drawn;
}

/* What the bus has to carry decides, in bytes written (reading one costs
 * DRV_READ of them, W16HOST's call about a thousand). The pixels move after
 * operations that would have saved MOVES times their size, and some for
 * the driver's work: a move that turns out wrong costs one reading. */
#define MOVES 8
#define MOVE_WORK 16384

void drv_weigh_(struct surf *s, int gain, int covered)
{
    int most = s->w * s->h;
    if (s->bpp != screen.bpp || most > COPY_PIXELS || (s->bpp == 8 ? !s->pal_is_screen : s->gmask != screen.gmask))
        return;
    most = most * (s->bpp / 8) * MOVES + MOVE_WORK;
    s->gain = imax(-most, imin(most, s->gain + gain));
    if (s->chip) {
        copies[s->dev - 1]->used = ++uses;
        if (s->gain == -most)
            drv_leave(s);
        return;
    }
    if (s->gain < most || !drv_can_src(0xCC))
        return;
    struct devbmp *b = place(s);
    s->gain = b ? 0 : -most;
    if (!b)
        return;
    b->mem_drawn = s->drawn;
    if (covered)
        b->mem_drawn--;
    else if (b->drawn != s->drawn)
        upload(b, s);
    b->mem = s->bits;
    b->mem_pitch = s->pitch;
    b->used = ++uses;
    s->bits = b->v.bits;
    s->pitch = b->v.pitch;
    s->chip = b->hdr16;
}

/* The copy of s to draw pixels pixels of it from with this operation, or
 * NULL. There is one after s has been drawn from as much as it has pixels
 * and more than once: a window that is painted anew in memory each time
 * gets none. */
struct devbmp *drv_cached(struct surf *s, int pixels, u32 code)
{
    if (!s->owned || s->is_dib || s->is_screen || s->w * s->h > COPY_PIXELS)
        return NULL;
    struct devbmp *b = s->dev ? copies[s->dev - 1] : NULL;
    if (!b || b->drawn != s->drawn) {
        if (s->want_at != s->drawn) {
            s->want_at = s->drawn;
            s->want = 0;
        }
        int first = !s->want;
        s->want += pixels;
        if (s->want < s->w * s->h || (first && code == 0xCC))
            return NULL;
        if (!(b = place(s))) {          /* not soon again */
            s->want = -8 * s->w * s->h;
            return NULL;
        }
        upload(b, s);
    }
    b->used = ++uses;
    return b;
}

int drv_copied(const struct surf *s) { return s->dev && copies[s->dev - 1]->drawn == s->drawn; }

/* For the tests: 1 if a bitmap's pixels are in video memory, 0 if not, -1
 * if the driver does not have them there now */
EXPORT int WINAPI W98RW_GdiInVideo(HBITMAP h)
{
    struct gobj *o = obj_get(h, O_BITMAP);
    return !o ? 0 : o->u.bmp->chip ? 1 : drv_can_src(0xCC) ? 0 : -1;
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

static void chip_blt(struct surf *d, u32 src16, const RECT *to, int sx, int sy, u32 code)
{
    int i = code & 15;
    if (drv_from(d, src16, to, sx, sy, src_rops[i]))
        refused[i] = 0;
    else if (++refused[i] == ENGINE_MAX && code == 0xCC)
        dbgout("gdi: bitmaps from video memory at %d bpp: not by the chip\n", screen.bpp);
}

void drv_dev_blt(struct surf *d, struct devbmp *b, const RECT *to, int sx, int sy, u32 code)
{
    chip_blt(d, b->hdr16, to, sx, sy, code);
}

void drv_chip_blt(struct surf *d, struct surf *s, const RECT *to, int sx, int sy, u32 code)
{
    chip_blt(d, drv_dev16(s), to, sx, sy, code);
}

/* A blit from a bitmap whose copy still holds, or whose pixels
 * are there, into one rectangle of the screen: 0, the long way has to look
 * at it */
int drv_blt_again(struct surf *s, const RECT *to, int sx, int sy, u32 code)
{
    struct devbmp *b = s->dev ? copies[s->dev - 1] : NULL;
    if (!b || (!s->chip && b->drawn != s->drawn) || !drv_can_src(code))
        return 0;
    if (s->chip)
        drv_weigh(s, (to->right - to->left) * (to->bottom - to->top) * (s->bpp / 8) / 2, 0);
    b->used = ++uses;
    cursor_hide();
    drv_dev_blt(&screen, b, to, sx, sy, code);
    return 1;
}
