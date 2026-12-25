/* DDRAW.DLL for win98rw: the frame counter (W98RW_FPS, docs/directx/framerate.md).
 * Counts the frames a program in exclusive mode puts on the screen, by
 * page flips or by drawing on the primary, shows the rate in the top left
 * corner and, through w32/lib/framereport.c, writes a report.
 * With the setting off only dd_fps is tested.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

int dd_fps;
static RECT locked;                     /* what a Lock of the primary covers */

/* ------------------------------------------------------------- digits */

/* 5x7 dots in cells of 6x9, bit 4 on the left */
static const BYTE glyph[11][7] = {
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E }, { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F }, { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E },
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 }, { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E }, { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E }, { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C },
};
#define CELL_W 6
#define CELL_H 9
#define CELLS 5                         /* "123.4" */
#define BOX_W (CELLS * CELL_W + 2)      /* 32: whole dwords at every depth */

/* The box as the screen's pixels, made again only when the number, the
 * depth or the palette changes: each frame costs one small copy. */
static BYTE box[BOX_W * 2 * CELL_H * 2 * 4];
static int box_scale, box_bpp;
static DWORD box_rate = ~0u, box_ink, box_paper;

static DWORD nearest(const struct palette *p, int r, int g, int b)
{
    DWORD best = 0, least = ~0u;
    for (int i = 0; i < p->n; i++) {
        int dr = p->e[i].peRed - r, dg = p->e[i].peGreen - g, db = p->e[i].peBlue - b;
        DWORD d = (DWORD)(dr * dr + dg * dg + db * db);
        if (d < least) {
            least = d;
            best = (DWORD)i;
        }
    }
    return best;
}

/* yellow on black */
static void colours(const struct surface *front, DWORD *ink, DWORD *paper)
{
    const DDPIXELFORMAT *pf = &front->desc.ddpfPixelFormat;
    *paper = 0;
    if (pf->dwRGBBitCount != 8) {
        *ink = pf->dwRBitMask | pf->dwGBitMask;
        return;
    }
    static const struct palette *of;
    static DWORD generation, pal_ink, pal_paper;
    const struct palette *p = front->pal;
    if (!p) {
        *ink = 251;                     /* the static colour yellow */
        return;
    }
    if (p != of || p->generation != generation) {
        of = p;
        generation = p->generation;
        pal_ink = nearest(p, 255, 255, 0);
        pal_paper = nearest(p, 0, 0, 0);
    }
    *ink = pal_ink;
    *paper = pal_paper;
}

static void put(int x, int y, int bpp, DWORD c)
{
    BYTE *d = box + (y * BOX_W * box_scale + x) * bpp;
    for (int i = 0; i < bpp; i++)
        d[i] = (BYTE)(c >> 8 * i);
}

static void make_box(int scale, int bpp, DWORD ink, DWORD paper)
{
    if (scale == box_scale && bpp == box_bpp && fc_rate.shown == box_rate && ink == box_ink && paper == box_paper)
        return;
    box_scale = scale;
    box_bpp = bpp;
    box_rate = fc_rate.shown;
    box_ink = ink;
    box_paper = paper;
    int w = BOX_W * scale, h = CELL_H * scale;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            put(x, y, bpp, paper);
    DWORD v = fc_rate.shown > 9999 ? 9999 : fc_rate.shown;
    for (int cell = CELLS - 1; cell >= 0; cell--) {
        int g = 10;
        if (cell != CELLS - 2) {
            if (cell < CELLS - 3 && !v)
                break;                  /* no leading zeros */
            g = (int)(v % 10);
            v /= 10;
        }
        for (int y = 0; y < 7 * scale; y++)
            for (int x = 0; x < 5 * scale; x++)
                if (glyph[g][y / scale] >> (4 - x / scale) & 1)
                    put((cell * CELL_W + 1) * scale + x, y + scale, bpp, ink);
    }
}

static RECT box_rect(void)
{
    int k = disp.w >= 512 ? 2 : 1;
    return (RECT){ 0, 0, BOX_W * k, CELL_H * k };
}

/* the digits onto s, a page of the primary's flipping chain */
static void draw(struct surface *s, const struct surface *front)
{
    if (s->locked || s->dc || !fits_screen(s) || disp.bpp < 8)
        return;
    RECT r = box_rect();
    if (r.right > disp.w || r.bottom > disp.h)
        return;
    DWORD ink, paper;
    colours(front, &ink, &paper);
    int bpp = pf_bytes(&s->desc.ddpfPixelFormat);
    make_box(r.right / BOX_W, bpp, ink, paper);
    int page = s->bits == disp.fb;
    if (page)
        hel_pointer(&r);
    DDHAL_LOCKDATA l = { &dd_gbl, &s->lcl, TRUE, rectl(&r), NULL, DD_OK, NULL, DDLOCK_WAIT | DDLOCK_WRITEONLY };
    ddrv->surf.Lock(&l);
    if (SUCCEEDED(l.ddRVal)) {
        struct bsurf d = { l.lpSurfData, s->desc.lPitch, bpp, 1 };
        struct bsurf b = { box, r.right * bpp, bpp, 0 };
        blt_copy(&d, 0, 0, &b, 0, 0, r.right, r.bottom);
        DDHAL_UNLOCKDATA u = { &dd_gbl, &s->lcl, DD_OK, NULL };
        ddrv->surf.Unlock(&u);
        s->copy_mask = 0;
        SHOWN(s, &r);
    }
    if (page)
        hel_pointer_back();
}

/* -------------------------------------------------------------- frames */

static int counts(const struct surface *s) { return s->is_primary && excl_owner == s->dd && !s->dd->away; }

/* back is about to be shown in front's place */
void fps_before_flip(struct surface *front, struct surface *back)
{
    if ((dd_fps & FPS_SHOW) && counts(front) && fc_counting)
        draw(back, front);
}

void fps_flipped(struct surface *front)
{
    if (counts(front))
        fc_flipped(disp.w, disp.h, disp.bpp, dd_fps & FPS_REPORT);
}

void fps_locked(struct surface *s, const RECT *r)
{
    if (s->is_primary)
        locked = r ? *r : (RECT){ 0, 0, disp.w, disp.h };
}

/* the program drew on s in r (NULL: where it was locked) */
void fps_updated(struct surface *s, const RECT *r, enum fps_how how)
{
    if (!counts(s))
        return;
    if (!r)
        r = &locked;
    fc_updated(disp.w, disp.h, disp.bpp, dd_fps & FPS_REPORT, r, how);
    RECT b = box_rect(), common;
    if ((dd_fps & FPS_SHOW) && fc_counting && (rc_and(&common, &b, r) || fc_rate.shown != box_rate))
        draw(s, s);
}

/* W98RW_FPS: 1 the rate on the screen, 2 the report, 3 both */
void fps_init(void)
{
    char v = env_switch("W98RW_FPS");
    dd_fps = v >= '1' && v <= '3' ? v - '0' : 0;
}
