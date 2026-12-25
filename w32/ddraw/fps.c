/* DDRAW.DLL for win98rw: the frame counter (W98RW_FPS, docs/directx/framerate.md).
 * Counts the frames a program in exclusive mode puts on the screen, by
 * page flips or by drawing on the primary, shows the rate in the top left
 * corner and writes a report. With the setting off only dd_fps is tested.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"
#include "../lib/framerate.h"

#define REPORT "C:\\FPS.TXT"

int dd_fps;
static struct framerate rate;
static struct fr_updates updates;
static int counting;                    /* rate belongs to the mode below */
static int mode_w, mode_h, mode_bpp;
static int reported;                    /* the report has this run's first line */
static int way;                         /* how the program shows frames: only the best one counts */
static DWORD way_ms;                    /* when it last did */
enum { BY_DC, BY_DRAWING, BY_FLIPS };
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
    if (scale == box_scale && bpp == box_bpp && rate.shown == box_rate && ink == box_ink && paper == box_paper)
        return;
    box_scale = scale;
    box_bpp = bpp;
    box_rate = rate.shown;
    box_ink = ink;
    box_paper = paper;
    int w = BOX_W * scale, h = CELL_H * scale;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            put(x, y, bpp, paper);
    DWORD v = rate.shown > 9999 ? 9999 : rate.shown;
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

/* ------------------------------------------------------------- report */

static void rate_text(char *t, unsigned n, DWORD v) { snprintf_(t, n, "%u.%u", v / 10, v % 10); }

static void append(const char *t)
{
    HANDLE f = CreateFileA(REPORT, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD n;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, t, strlen(t), &n, NULL);
    CloseHandle(f);
}

/* the rates not written yet, and before the first ones who they belong to */
static void write_samples(void)
{
    char t[FR_SAMPLES * 8 + MAX_PATH + 96];
    unsigned n = 0;
    if (!(dd_fps & FPS_REPORT) || !rate.nsamples)
        return;
    if (!reported) {
        char name[MAX_PATH];
        SYSTEMTIME st;
        GetLocalTime(&st);
        if (!GetModuleFileNameA(NULL, name, sizeof name))
            name[0] = 0;
        n = (unsigned)snprintf_(t, sizeof t, "%s %dx%dx%d, %04u-%02u-%02u %02u:%02u\r\n", path_base(name),
                                mode_w, mode_h, mode_bpp, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        reported = 1;
    }
    for (int i = 0; i < rate.nsamples; i++) {
        char v[12];
        rate_text(v, sizeof v, rate.sample[i]);
        n += (unsigned)snprintf_(t + n, sizeof t - n, "%s%s", v, i % 20 == 19 || i == rate.nsamples - 1 ? "\r\n" : " ");
    }
    rate.nsamples = 0;
    append(t);
}

/* the program leaves full screen, changes the mode or ends */
void fps_end(void)
{
    if (!counting)
        return;
    counting = 0;
    write_samples();
    if (reported) {
        char t[200], a[12], lo[12], hi[12];
        rate_text(a, sizeof a, fr_average(&rate));
        rate_text(lo, sizeof lo, rate.lowest);
        rate_text(hi, sizeof hi, rate.highest);
        snprintf_(t, sizeof t, "average %s, lowest %s, highest %s, %u frames in %u s, %u pauses of %u s, by %s\r\n\r\n",
                  a, lo, hi, rate.frames, rate.ms / 1000, rate.pauses, rate.pause_ms / 1000,
                  way == BY_FLIPS ? "page flips" : "drawing");
        append(t);
        reported = 0;
    }
}

/* -------------------------------------------------------------- frames */

static void frame(void)
{
    LARGE_INTEGER t;
    if (counting && (mode_w != disp.w || mode_h != disp.h || mode_bpp != disp.bpp))
        fps_end();
    if (!counting) {
        QueryPerformanceFrequency(&t);
        fr_begin(&rate, t.LowPart);
        mode_w = disp.w;
        mode_h = disp.h;
        mode_bpp = disp.bpp;
        counting = 1;
    }
    QueryPerformanceCounter(&t);
    if (fr_frame(&rate, t.LowPart) && rate.nsamples == FR_SAMPLES)
        write_samples();
}

static int counts(const struct surface *s) { return s->is_primary && excl_owner == s->dd && !s->dd->away; }

/* back is about to be shown in front's place */
void fps_before_flip(struct surface *front, struct surface *back)
{
    if ((dd_fps & FPS_SHOW) && counts(front) && counting)
        draw(back, front);
}

void fps_flipped(struct surface *front)
{
    if (!counts(front))
        return;
    frame();
    way = BY_FLIPS;
    way_ms = GetTickCount();
}

void fps_locked(struct surface *s, const RECT *r)
{
    if (s->is_primary)
        locked = r ? *r : (RECT){ 0, 0, disp.w, disp.h };
}

/* The program drew on s in r (NULL: where it was locked). A fill is no
 * frame, as it clears what comes next. A DC may stand for a line of text
 * over the frame: it counts while the program does nothing else, as
 * drawing does while it does not flip. */
void fps_updated(struct surface *s, const RECT *r, enum fps_how how)
{
    if (!counts(s))
        return;
    if (!r)
        r = &locked;
    DWORD now = GetTickCount();
    int by = how == FPS_BY_DC ? BY_DC : BY_DRAWING;
    if (how != FPS_CLEARED && (by >= way || now - way_ms > 1000)) {
        struct fr_rect u = { r->left, r->top, r->right, r->bottom };
        if (fr_update(&updates, &u, now))
            frame();
        way = by;
        way_ms = now;
    }
    RECT b = box_rect(), common;
    if ((dd_fps & FPS_SHOW) && counting && (rc_and(&common, &b, r) || rate.shown != box_rate))
        draw(s, s);
}

/* W98RW_FPS: 1 the rate on the screen, 2 the report, 3 both */
void fps_init(void)
{
    char v = env_switch("W98RW_FPS");
    dd_fps = v >= '1' && v <= '3' ? v - '0' : 0;
}
