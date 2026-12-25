/* GDI32 for win98rw: metafiles.
 *
 * Recording: CreateEnhMetaFile and CreateMetaFile give a memory DC (on a
 * 1x1 bitmap, reporting the display) with a recorder attached (dc->mf).
 * The drawing and attribute calls of draw.c, curve.c, dib.c and obj.c
 * tell the recorder what they were asked (the MF hook) and then go on
 * as on any DC, so every query on the DC answers as Windows does. The
 * recorder writes enhanced (EMF) or Windows (WMF) records, in logical
 * coordinates as the calls give them; objects selected into the DC are
 * written as creation records the first time.
 *
 * Playback: a WMF's records are calls on the target DC as they are (its
 * mapping applies). An EMF is fitted into the rectangle PlayEnhMetaFile
 * gets: the player keeps the metafile's own mapping mode, extents and
 * world transform, takes every point to the metafile's device space and
 * from its frame to the rectangle, and draws in the target's logical
 * coordinates; pen widths and fonts are scaled the same way.
 * GetWinMetaFileBits plays an EMF into a WMF recorder, SetWinMetaFileBits
 * a WMF into an EMF recorder.
 *
 * Written from the documented EMF and WMF formats (record types, record
 * layouts, header fields).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

int WINAPI SetRelAbs(HDC h, int m);

/* ------------------------------------------------------------ the data */

/* a metafile handle's object: the whole metafile as it is stored */
struct mfdata {
    int wmf;
    u32 len;
    u8 *bits;
    HANDLE file;                /* EMF: its file, open while the handle lives, or NULL */
};

static HANDLE mf_handle(int wmf, u8 *bits, u32 len)
{
    HGDIOBJ h = obj_new(wmf ? O_WMF : O_EMF);
    if (!h) {
        mem_free(bits);
        return NULL;
    }
    struct mfdata *m = mem_alloc(sizeof *m);
    if (!m) {
        obj_free(obj_get(h, 0));
        mem_free(bits);
        return NULL;
    }
    m->wmf = wmf;
    m->len = len;
    m->bits = bits;
    obj_get(h, 0)->u.meta = m;
    return h;
}

static struct mfdata *mf_data(HANDLE h, int wmf)
{
    struct gobj *o = obj_get(h, wmf ? O_WMF : O_EMF);
    return o ? o->u.meta : NULL;
}

/* the handle of a copy of the n bytes at b */
static HANDLE mf_copy(int wmf, const void *b, u32 n)
{
    u8 *c = mem_alloc_raw(n ? n : 1);
    if (!c)
        return NULL;
    memcpy(c, b, n);
    return mf_handle(wmf, c, n);
}

static BOOL mf_delete(HANDLE h, int wmf)
{
    struct mfdata *m = mf_data(h, wmf);
    if (!m)
        return FALSE;
    if (m->file)
        CloseHandle(m->file);
    mem_free(m->bits);
    mem_free(m);
    obj_free(obj_get(h, 0));
    return TRUE;
}

static int rs16(const u8 *p) { return (short)rd16(p); }
static int rs32(const u8 *p) { return (int)rd32(p); }

/* a file name as the A functions take it, in buf (MAX_PATH bytes); NULL for NULL */
static const char *narrow(const WCHAR *w, char *buf)
{
    if (w)
        WideCharToMultiByte(CP_ACP, 0, w, -1, buf, MAX_PATH, NULL, NULL);
    return w ? buf : NULL;
}

/* ------------------------------------------------------------- recorder */

struct mfrec {
    int wmf;
    HDC hdc;
    u8 *buf;
    u32 len, cap;
    u32 nrec, maxrec;           /* records; the longest (WMF, in words) */
    int bad;                    /* out of memory: CloseMetaFile fails */
    HGDIOBJ *tab;               /* index -> object (EMF indexes from 1) */
    int nobjs, maxobj;
    RECT bounds;                /* device units, inclusive */
    int have_bounds;
    RECT frame;                 /* .01 mm, from CreateEnhMetaFile */
    int have_frame;
    char file[MAX_PATH];
    HANDLE out;                 /* that file, open for writing from the start, or NULL */
    struct mfrec *next;
};
struct mfrec *mf_recorders;            /* NULL: no metafile is being recorded */

int mf_is_wmf(const struct dc *d) { return d->mf && d->mf->wmf; }

/* room for n more bytes, NULL: no memory */
static u8 *grow(struct mfrec *m, u32 n)
{
    if (m->len + n > m->cap) {
        u32 cap = m->cap ? m->cap * 2 : 4096;
        while (cap < m->len + n)
            cap *= 2;
        u8 *b = mem_alloc_raw(cap);
        if (!b) {
            m->bad = 1;
            return NULL;
        }
        if (m->buf) {
            memcpy(b, m->buf, m->len);
            mem_free(m->buf);
        }
        m->buf = b;
        m->cap = cap;
    }
    m->len += n;
    return m->buf + m->len - n;
}
static void put(struct mfrec *m, const void *p, u32 n)
{
    u8 *to = grow(m, n);
    if (to)
        memcpy(to, p, n);
}
/* integers: 4 bytes each in an EMF, 2 in a WMF */
static void put_ints(struct mfrec *m, const int *v, int n)
{
    if (!m->wmf) {
        put(m, v, (u32)n * 4);
        return;
    }
    u16 *to = (u16 *)grow(m, (u32)n * 2);
    for (int i = 0; to && i < n; i++)
        to[i] = (u16)v[i];
}
#define INTS(...) (const int[]){ __VA_ARGS__ }, sizeof((const int[]){ __VA_ARGS__ }) / sizeof(int)
#define PUT(m, ...) put_ints(m, INTS(__VA_ARGS__))
#define WORDS(v) (int)((v) & 0xFFFF), (int)((u32)(v) >> 16)      /* a colour or a ROP in a WMF */
/* points: x and y */
static void put_points(struct mfrec *m, const POINT *p, int n) { put_ints(m, (const int *)p, n * 2); }

/* a record: begin writes the type and a size to be set by end */
static u32 rec_begin(struct mfrec *m, u32 type)
{
    u32 at = m->len;
    if (m->wmf)
        PUT(m, 0, 0, (int)type);
    else
        PUT(m, (int)type, 0);
    return at;
}
static void rec_end(struct mfrec *m, u32 at)
{
    if (m->bad)
        return;
    if (m->wmf) {
        if ((m->len - at) & 1)
            put(m, "", 1);
        u32 words = (m->len - at) / 2;
        memcpy(m->buf + at, &words, 4);
        if (words > m->maxrec)
            m->maxrec = words;
    } else {
        while ((m->len - at) & 3)
            put(m, "", 1);
        u32 n = m->len - at;
        memcpy(m->buf + at + 4, &n, 4);
    }
    m->nrec++;
}

/* a record of integers */
static void rec_ints(struct mfrec *m, u32 type, const int *v, int n)
{
    u32 at = rec_begin(m, type);
    put_ints(m, v, n);
    rec_end(m, at);
}
#define RECORD(m, type, ...) rec_ints(m, type, INTS(__VA_ARGS__))

/* the device-space extent of what is drawn */
static void bound_dev(struct mfrec *m, int x, int y)
{
    if (!m->have_bounds) {
        rc_set(&m->bounds, x, y, x, y);
        m->have_bounds = 1;
        return;
    }
    if (x < m->bounds.left) m->bounds.left = x;
    if (y < m->bounds.top) m->bounds.top = y;
    if (x > m->bounds.right) m->bounds.right = x;
    if (y > m->bounds.bottom) m->bounds.bottom = y;
}
static void bound(struct dc *d, int x, int y) { bound_dev(d->mf, lpx(d, x), lpy(d, y)); }
static void bound_rect(struct dc *d, int l, int t, int r, int b)
{
    bound(d, l, t);
    bound(d, r, b);
}
/* the logical rectangle of points, for EMF's rclBounds */
static void put_bounds(struct mfrec *m, const POINT *p, int n)
{
    RECT r = { 0, 0, -1, -1 };
    for (int i = 0; i < n; i++) {
        if (!i || p[i].x < r.left) r.left = p[i].x;
        if (!i || p[i].y < r.top) r.top = p[i].y;
        if (!i || p[i].x > r.right) r.right = p[i].x;
        if (!i || p[i].y > r.bottom) r.bottom = p[i].y;
    }
    put(m, &r, 16);
}

/* ---------------------------------------------------- simple records */

/* how an operation is written: its EMF type, its WMF function, how many
 * integers, and which are colours (2 words each in WMF). WMF parameters
 * are the arguments in reverse order. */
static const struct { u16 emf, wmf; u8 n, colors; } ops[] = {
    [MFO_MOVETO] = { 27, 0x0214, 2, 0 },
    [MFO_LINETO] = { 54, 0x0213, 2, 0 },
    [MFO_RECTANGLE] = { 43, 0x041B, 4, 0 },
    [MFO_ELLIPSE] = { 42, 0x0418, 4, 0 },
    [MFO_ROUNDRECT] = { 44, 0x061C, 6, 0 },
    [MFO_ARC] = { 45, 0x0817, 8, 0 },
    [MFO_CHORD] = { 46, 0x0830, 8, 0 },
    [MFO_PIE] = { 47, 0x081A, 8, 0 },
    [MFO_ARCTO] = { 55, 0x0817, 8, 0 },
    [MFO_SETPIXEL] = { 15, 0x041F, 3, 4 },
    [MFO_EXTFLOODFILL] = { 53, 0x0548, 4, 4 },
    [MFO_SETBKCOLOR] = { 25, 0x0201, 1, 1 },
    [MFO_SETTEXTCOLOR] = { 24, 0x0209, 1, 1 },
    [MFO_SETBKMODE] = { 18, 0x0102, 1, 0 },
    [MFO_SETROP2] = { 20, 0x0104, 1, 0 },
    [MFO_SETTEXTALIGN] = { 22, 0x012E, 1, 0 },
    [MFO_SETPOLYFILLMODE] = { 19, 0x0106, 1, 0 },
    [MFO_SETSTRETCHBLTMODE] = { 21, 0x0107, 1, 0 },
    [MFO_SETMAPMODE] = { 17, 0x0103, 1, 0 },
    [MFO_SETMAPPERFLAGS] = { 16, 0x0231, 1, 1 },
    [MFO_SETTEXTCHAREXTRA] = { 0, 0x0108, 1, 0 },
    [MFO_SETTEXTJUSTIFICATION] = { 0, 0x020A, 2, 0 },
    [MFO_SETRELABS] = { 0, 0x0105, 1, 0 },
    [MFO_SETWINDOWORG] = { 10, 0x020B, 2, 0 },
    [MFO_SETWINDOWEXT] = { 9, 0x020C, 2, 0 },
    [MFO_SETVIEWPORTORG] = { 12, 0x020D, 2, 0 },
    [MFO_SETVIEWPORTEXT] = { 11, 0x020E, 2, 0 },
    [MFO_SCALEWINDOWEXT] = { 32, 0x0410, 4, 0 },
    [MFO_SCALEVIEWPORTEXT] = { 31, 0x0412, 4, 0 },
    [MFO_SETBRUSHORG] = { 13, 0, 2, 0 },
    [MFO_SAVEDC] = { 33, 0x001E, 0, 0 },
    [MFO_RESTOREDC] = { 34, 0x0127, 1, 0 },
    [MFO_INTERSECTCLIP] = { 30, 0x0416, 4, 0 },
    [MFO_EXCLUDECLIP] = { 29, 0x0415, 4, 0 },
    [MFO_OFFSETCLIP] = { 26, 0x0220, 2, 0 },
    [MFO_SETARCDIRECTION] = { 57, 0, 1, 0 },
    [MFO_SETMETARGN] = { 28, 0, 0, 0 },
    [MFO_BEGINPATH] = { 59, 0, 0, 0 },
    [MFO_ENDPATH] = { 60, 0, 0, 0 },
    [MFO_CLOSEFIGURE] = { 61, 0, 0, 0 },
    [MFO_FLATTENPATH] = { 65, 0, 0, 0 },
    [MFO_WIDENPATH] = { 66, 0, 0, 0 },
    [MFO_ABORTPATH] = { 68, 0, 0, 0 },
    [MFO_SELECTCLIPPATH] = { 67, 0, 1, 0 },
    [MFO_FILLPATH] = { 62, 0, 0, 0 },
    [MFO_STROKEANDFILLPATH] = { 63, 0, 0, 0 },
    [MFO_STROKEPATH] = { 64, 0, 0, 0 },
    [MFO_REALIZEPALETTE] = { 52, 0x0035, 0, 0 },
    [MFO_SETMITERLIMIT] = { 58, 0, 1, 0 },      /* the bits of a FLOAT */
};

void mf_op(struct dc *d, int op, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7)
{
    struct mfrec *m = d->mf;
    int a[8] = { a0, a1, a2, a3, a4, a5, a6, a7 }, n = ops[op].n;
    switch (op) {
    case MFO_MOVETO: case MFO_LINETO: case MFO_SETPIXEL: case MFO_EXTFLOODFILL:
        bound(d, a0, a1);
        if (op == MFO_LINETO)
            bound(d, d->cur.x, d->cur.y);
        break;
    case MFO_RECTANGLE: case MFO_ELLIPSE: case MFO_ROUNDRECT: case MFO_ARC: case MFO_CHORD:
    case MFO_PIE: case MFO_ARCTO:
        bound_rect(d, a0, a1, a2, a3);
        break;
    }
    if (m->wmf) {
        u32 f = ops[op].wmf;
        if (!f)
            return;
        int w[9], k = 0;
        for (int i = n - 1; i >= 0; i--) {
            w[k++] = a[i];
            if (ops[op].colors & (1 << i))
                w[k++] = (int)((u32)a[i] >> 16);
        }
        rec_ints(m, f, w, k);
        return;
    }
    if (!ops[op].emf)
        return;
    u32 at = rec_begin(m, ops[op].emf);
    if (op == MFO_FILLPATH || op == MFO_STROKEANDFILLPATH || op == MFO_STROKEPATH)
        put(m, &m->bounds, 16);                 /* of what is drawn so far */
    put_ints(m, a, n);
    rec_end(m, at);
}

/* -------------------------------------------------------------- objects */

static int stock_index(HGDIOBJ h)
{
    for (int i = 0; i <= DEFAULT_GUI_FONT; i++)
        if (stock(i) == h)
            return i;
    return -1;
}

static int obj_index(struct mfrec *m, HGDIOBJ h)
{
    for (int i = 0; i < m->nobjs; i++)
        if (m->tab[i] == h)
            return i;
    return -1;
}

static int obj_slot(struct mfrec *m, HGDIOBJ h)
{
    int i = m->wmf ? 0 : 1;
    for (; i < m->nobjs && m->tab[i]; i++)
        ;
    if (i >= m->nobjs) {
        int cap = m->nobjs ? m->nobjs * 2 : 16;
        while (cap <= i)
            cap *= 2;
        HGDIOBJ *o = mem_alloc((unsigned)cap * sizeof *o);
        if (!o) {
            m->bad = 1;
            return -1;
        }
        if (m->tab) {
            memcpy(o, m->tab, (unsigned)m->nobjs * sizeof *o);
            mem_free(m->tab);
        }
        m->tab = o;
        m->nobjs = cap;
    }
    m->tab[i] = h;
    if (i + 1 > m->maxobj)
        m->maxobj = i + 1;
    return i;
}

/* a DIB of a bitmap (or of a DC's rectangle): BITMAPINFO (32 bpp, top
 * row last) followed by the bits; *hdr the size of the BITMAPINFO */
static u8 *dib_of(HDC src, HBITMAP bm, int x, int y, int w, int h, u32 *size, u32 *hdr)
{
    if (w <= 0 || h <= 0)
        return NULL;
    u32 bits = (u32)w * (u32)h * 4;
    u8 *p = mem_alloc(sizeof(BITMAPINFOHEADER) + bits);
    if (!p)
        return NULL;
    BITMAPINFOHEADER *bi = (BITMAPINFOHEADER *)p;
    bi->biSize = sizeof *bi;
    bi->biWidth = w;
    bi->biHeight = h;
    bi->biPlanes = 1;
    bi->biBitCount = 32;
    bi->biCompression = BI_RGB;
    bi->biSizeImage = bits;
    HDC mem = CreateCompatibleDC(NULL);
    void *pix = NULL;
    HBITMAP sec = CreateDIBSection(mem, (BITMAPINFO *)bi, DIB_RGB_COLORS, &pix, NULL, 0);
    if (!sec || !pix) {
        DeleteDC(mem);
        mem_free(p);
        return NULL;
    }
    HGDIOBJ old = SelectObject(mem, sec);
    if (src)
        BitBlt(mem, 0, 0, w, h, src, x, y, SRCCOPY);
    else {
        HDC m2 = CreateCompatibleDC(NULL);
        HGDIOBJ o2 = SelectObject(m2, bm);
        BitBlt(mem, 0, 0, w, h, m2, 0, 0, SRCCOPY);
        SelectObject(m2, o2);
        DeleteDC(m2);
    }
    GdiFlush();
    memcpy(p + sizeof *bi, pix, bits);
    SelectObject(mem, old);
    DeleteObject(sec);
    DeleteDC(mem);
    *size = sizeof *bi + bits;
    *hdr = sizeof *bi;
    return p;
}

/* the creation record of an object; its index, or -1 */
static int obj_record(struct mfrec *m, HGDIOBJ h)
{
    struct gobj *g = obj_get(h, 0);
    if (!g)
        return -1;
    int type = g->type;
    if (type != O_PEN && type != O_BRUSH && type != O_FONT)
        return -1;
    int i = obj_slot(m, h);
    if (i < 0)
        return -1;
    u32 at;
    if (type == O_PEN) {
        LOGPEN lp = { 0 };
        GetObjectA(h, sizeof lp, &lp);
        if (m->wmf)
            RECORD(m, 0x02FA, (int)lp.lopnStyle, lp.lopnWidth.x, lp.lopnWidth.y, WORDS(lp.lopnColor));
        else
            RECORD(m, 38, i, (int)lp.lopnStyle, lp.lopnWidth.x, lp.lopnWidth.y, (int)lp.lopnColor);
    } else if (type == O_BRUSH) {
        LOGBRUSH lb = { 0 };
        GetObjectA(h, sizeof lb, &lb);
        if (g->u.brush.style == BS_PATTERN && g->u.brush.pattern) {
            HBITMAP pat = g->u.brush.pattern;
            BITMAP bm = { 0 };
            GetObjectA(pat, sizeof bm, &bm);
            u32 size, hdr;
            u32 use = DIB_RGB_COLORS;
            struct brush_dib *own = g->u.brush.dib;
            u8 *dib = NULL;
            if (own) {                  /* as the program gave it */
                size = own->size;
                hdr = own->hdr;
                use = own->use;
            } else
                dib = dib_of(NULL, pat, 0, 0, bm.bmWidth, bm.bmHeight, &size, &hdr);
            if (own || dib) {
                const u8 *from = own ? own->data : dib;
                if (m->wmf) {
                    at = rec_begin(m, 0x0142);
                    PUT(m, BS_DIBPATTERN, (int)use);
                } else {
                    at = rec_begin(m, 94);
                    PUT(m, i, (int)use, 32, (int)hdr, (int)(32 + hdr), (int)(size - hdr));
                }
                put(m, from, size);
                mem_free(dib);
                rec_end(m, at);
                return i;
            }
            lb.lbStyle = BS_SOLID;
            lb.lbColor = RGB(128, 128, 128);
        }
        if (lb.lbStyle != BS_SOLID && lb.lbStyle != BS_HOLLOW && lb.lbStyle != BS_HATCHED)
            lb.lbStyle = BS_SOLID;
        if (m->wmf)
            RECORD(m, 0x02FC, (int)lb.lbStyle, WORDS(lb.lbColor), (int)lb.lbHatch);
        else
            RECORD(m, 39, i, (int)lb.lbStyle, (int)lb.lbColor, (int)lb.lbHatch);
    } else {
        LOGFONTA lf;
        memset(&lf, 0, sizeof lf);
        GetObjectA(h, sizeof lf, &lf);
        if (m->wmf) {
            at = rec_begin(m, 0x02FB);
            PUT(m, lf.lfHeight, lf.lfWidth, lf.lfEscapement, lf.lfOrientation, lf.lfWeight);
            put(m, &lf.lfItalic, 8);
            put(m, lf.lfFaceName, 32);
        } else {
            at = rec_begin(m, 82);
            PUT(m, i);
            put(m, &lf, 28);                    /* LOGFONTW: the same up to the face */
            WCHAR face[32];
            memset(face, 0, sizeof face);
            MultiByteToWideChar(CP_ACP, 0, lf.lfFaceName, -1, face, 32);
            face[31] = 0;
            put(m, face, 64);
        }
        rec_end(m, at);
    }
    return i;
}

void mf_select(struct dc *d, HGDIOBJ h)
{
    struct mfrec *m = d->mf;
    struct gobj *g = obj_get(h, 0);
    if (!g || (g->type != O_PEN && g->type != O_BRUSH && g->type != O_FONT))
        return;
    int s = m->wmf ? -1 : stock_index(h), i = s >= 0 ? s : obj_index(m, h);
    if (i < 0)
        i = obj_record(m, h);
    if (i >= 0)
        RECORD(m, m->wmf ? 0x012D : 37, s >= 0 ? i | (int)0x80000000 : i);
}

/* an object the program deletes leaves the recorders that wrote it */
void mf_deleted(HGDIOBJ h)
{
    for (struct mfrec *m = mf_recorders; m; m = m->next) {
        int i = obj_index(m, h);
        if (i < 0)
            continue;
        RECORD(m, m->wmf ? 0x01F0 : 40, i);
        m->tab[i] = NULL;
    }
}

/* ----------------------------------------------------------- polygons */

/* a cubic Bezier flattened to points (for WMF, which has no curves) */
static int bezier_flat(const POINT *p, int n, POINT start, POINT *out, int max)
{
    int k = 0;
    POINT cur = start;
    for (int i = 0; i + 2 < n && k + 8 < max; i += 3) {
        for (int s = 1; s <= 8; s++) {
            double t = s / 8.0, u = 1 - t;
            double x = u * u * u * cur.x + 3 * u * u * t * p[i].x + 3 * u * t * t * p[i + 1].x + t * t * t * p[i + 2].x;
            double y = u * u * u * cur.y + 3 * u * u * t * p[i].y + 3 * u * t * t * p[i + 1].y + t * t * t * p[i + 2].y;
            out[k].x = (int)(x + (x < 0 ? -0.5 : 0.5));
            out[k].y = (int)(y + (y < 0 ? -0.5 : 0.5));
            k++;
        }
        cur = p[i + 2];
    }
    return k;
}

static void wmf_points(struct mfrec *m, u32 f, const POINT *p, int n)
{
    u32 at = rec_begin(m, f);
    PUT(m, n);
    put_points(m, p, n);
    rec_end(m, at);
}

void mf_poly(struct dc *d, int op, const POINT *p, int n)
{
    struct mfrec *m = d->mf;
    if (n <= 0 || !p)
        return;
    for (int i = 0; i < n; i++)
        bound(d, p[i].x, p[i].y);
    if (op == MFO_POLYLINETO || op == MFO_POLYBEZIERTO)
        bound(d, d->cur.x, d->cur.y);
    if (!m->wmf) {
        static const u16 t[] = { [MFO_POLYLINE] = 4, [MFO_POLYGON] = 3, [MFO_POLYLINETO] = 6,
                                 [MFO_POLYBEZIER] = 2, [MFO_POLYBEZIERTO] = 5 };
        u32 at = rec_begin(m, t[op]);
        put_bounds(m, p, n);
        PUT(m, n);
        put_points(m, p, n);
        rec_end(m, at);
        return;
    }
    if (op == MFO_POLYLINE || op == MFO_POLYGON) {
        wmf_points(m, op == MFO_POLYGON ? 0x0324 : 0x0325, p, n);
        return;
    }
    /* the To forms and curves: a polyline from the current position, then
     * the position moves to the end */
    POINT *q = mem_alloc_raw((unsigned)(n * 8 + 2) * sizeof *q);
    if (!q)
        return;
    int k = 1;
    q[0] = d->cur;
    if (op == MFO_POLYBEZIER) {
        q[0] = p[0];
        k += bezier_flat(p + 1, n - 1, p[0], q + 1, n * 8);
    } else if (op == MFO_POLYBEZIERTO)
        k += bezier_flat(p, n, d->cur, q + 1, n * 8);
    else {
        memcpy(q + 1, p, (unsigned)n * sizeof *q);
        k += n;
    }
    wmf_points(m, 0x0325, q, k);
    if (op != MFO_POLYBEZIER)
        RECORD(m, 0x0214, q[k - 1].y, q[k - 1].x);
    mem_free(q);
}

void mf_polypoly(struct dc *d, int polygon, const POINT *p, const int *counts, int npoly)
{
    struct mfrec *m = d->mf;
    int total = 0;
    for (int i = 0; i < npoly; i++)
        total += counts[i];
    if (npoly <= 0 || total <= 0)
        return;
    for (int i = 0; i < total; i++)
        bound(d, p[i].x, p[i].y);
    if (!m->wmf) {
        u32 at = rec_begin(m, polygon ? 8 : 7);
        put_bounds(m, p, total);
        PUT(m, npoly, total);
        put_ints(m, counts, npoly);
        put_points(m, p, total);
        rec_end(m, at);
        return;
    }
    if (!polygon) {
        for (int i = 0, k = 0; i < npoly; k += counts[i++])
            wmf_points(m, 0x0325, p + k, counts[i]);
        return;
    }
    u32 at = rec_begin(m, 0x0538);
    PUT(m, npoly);
    put_ints(m, counts, npoly);
    put_points(m, p, total);
    rec_end(m, at);
}

void mf_polydraw(struct dc *d, const POINT *p, const BYTE *t, int n)
{
    struct mfrec *m = d->mf;
    if (m->wmf || n <= 0)
        return;
    for (int i = 0; i < n; i++)
        bound(d, p[i].x, p[i].y);
    u32 at = rec_begin(m, 56);
    put_bounds(m, p, n);
    PUT(m, n);
    put_points(m, p, n);
    put(m, t, (u32)n);
    rec_end(m, at);
}

/* --------------------------------------------------------------- text */

void mf_text(struct dc *d, HDC h, int x, int y, UINT opt, const RECT *rc, const char *s, UINT n, const INT *dx)
{
    struct mfrec *m = d->mf;
    INT *w = mem_alloc((n ? n : 1) * sizeof *w);
    if (!w)
        return;
    RECT box;
    const int here = d->align & TA_UPDATECP;
    text_steps(d, here ? d->cur.x : x, here ? d->cur.y : y, s, n, dx, w, &box);
    bound_dev(m, box.left, box.top);
    bound_dev(m, box.right, box.bottom);
    const int withrc = rc && (opt & (ETO_OPAQUE | ETO_CLIPPED));
    if (withrc)
        bound_rect(d, rc->left, rc->top, rc->right, rc->bottom);
    if (m->wmf) {
        u32 at = rec_begin(m, 0x0A32);
        PUT(m, y, x, (int)n, (int)(withrc ? opt : opt & ~(ETO_OPAQUE | ETO_CLIPPED)));
        if (withrc)
            put_ints(m, (const int *)rc, 4);
        put(m, s, n);
        put(m, "", n & 1);
        put_ints(m, w, (int)n);
        rec_end(m, at);
        mem_free(w);
        return;
    }
    u32 at = rec_begin(m, 83);                  /* EMR_EXTTEXTOUTA */
    put(m, &box, 16);
    PUT(m, GM_COMPATIBLE);
    /* exScale, eyScale: .01 mm per device unit */
    float sx = (float)(GetDeviceCaps(h, HORZSIZE) * 100.0 / GetDeviceCaps(h, HORZRES));
    float sy = (float)(GetDeviceCaps(h, VERTSIZE) * 100.0 / GetDeviceCaps(h, VERTRES));
    put(m, &sx, 4);
    put(m, &sy, 4);
    u32 strpad = (n + 3) & ~3u;
    PUT(m, x, y, (int)n, 76, (int)opt);         /* 76, offString: after the fixed part */
    RECT r = { 0, 0, -1, -1 };
    if (rc)
        r = *rc;
    put(m, &r, 16);
    PUT(m, (int)(76 + strpad));                 /* offDx */
    put(m, s, n);
    put(m, "\0\0\0", strpad - n);
    put(m, w, n * 4);
    rec_end(m, at);
    mem_free(w);
}

void mf_comment(struct dc *d, UINT n, const BYTE *p)
{
    struct mfrec *m = d->mf;
    if (m->wmf)
        return;
    u32 at = rec_begin(m, 70);
    PUT(m, (int)n);
    put(m, p, n);
    rec_end(m, at);
}

/* ------------------------------------------------------------ bitmaps */

/* BitBlt, StretchBlt and PatBlt (hs NULL): the source rectangle as a DIB */
void mf_blt(struct dc *d, int x, int y, int w, int h, HDC hs, int sx, int sy, int sw, int sh, DWORD rop, int stretch)
{
    struct mfrec *m = d->mf;
    bound_rect(d, x, y, x + w, y + h);
    u32 size = 0, hdr = 0;
    u8 *dib = hs ? dib_of(hs, NULL, sx, sy, iabs(sw), iabs(sh), &size, &hdr) : NULL;
    if (m->wmf) {
        if (!dib) {
            RECORD(m, 0x061D, WORDS(rop), h, w, y, x);
            return;
        }
        u32 at = rec_begin(m, 0x0B41);          /* META_DIBSTRETCHBLT */
        PUT(m, WORDS(rop), iabs(sh), iabs(sw), 0, 0, h, w, y, x);
        put(m, dib, size);
        rec_end(m, at);
        mem_free(dib);
        return;
    }
    u32 at = rec_begin(m, stretch ? 77 : 76);
    PUT(m, x, y, x + w - 1, y + h - 1, x, y, w, h, (int)rop, 0, 0);     /* xSrc, ySrc: the DIB is the rectangle */
    float xf[6] = { 1, 0, 0, 1, 0, 0 };
    put(m, xf, 24);
    PUT(m, hs ? (int)GetBkColor(hs) : 0, DIB_RGB_COLORS);
    const int fixed = dib ? stretch ? 108 : 100 : 0;    /* size and hdr are 0 without a DIB */
    PUT(m, fixed, (int)hdr, fixed + (int)hdr, (int)(size - hdr));
    if (stretch)
        PUT(m, iabs(sw), iabs(sh));
    put(m, dib, size);
    rec_end(m, at);
    mem_free(dib);
}

/* the size of a BITMAPINFO and of its bits */
static void dib_sizes(const BITMAPINFO *bi, UINT usage, u32 *hdr, u32 *bits)
{
    const BITMAPINFOHEADER *h = &bi->bmiHeader;
    if (h->biSize == sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER *c = (const BITMAPCOREHEADER *)h;
        u32 colors = c->bcBitCount <= 8 ? 1u << c->bcBitCount : 0;
        *hdr = sizeof *c + colors * (usage == DIB_PAL_COLORS ? 2 : 3);
        *bits = ((c->bcWidth * c->bcBitCount + 31) / 32) * 4 * c->bcHeight;
        return;
    }
    u32 colors = h->biClrUsed ? h->biClrUsed : h->biBitCount <= 8 ? 1u << h->biBitCount : 0;
    *hdr = h->biSize + colors * (usage == DIB_PAL_COLORS ? 2 : 4) + (h->biCompression == BI_BITFIELDS ? 12 : 0);
    u32 ht = (u32)(h->biHeight < 0 ? -h->biHeight : h->biHeight);
    if (h->biCompression == BI_RLE8 || h->biCompression == BI_RLE4)
        *bits = h->biSizeImage;
    else
        *bits = (((u32)h->biWidth * h->biBitCount + 31) / 32) * 4 * ht;
}

void mf_stretchdib(struct dc *d, int x, int y, int w, int h, int sx, int sy, int sw, int sh,
                   const void *bits, const BITMAPINFO *bi, UINT usage, DWORD rop)
{
    struct mfrec *m = d->mf;
    if (!bi || !bits)
        return;
    bound_rect(d, x, y, x + w, y + h);
    u32 hdr, nbits;
    dib_sizes(bi, usage, &hdr, &nbits);
    u32 at = rec_begin(m, m->wmf ? 0x0F43 : 81);
    if (m->wmf)
        PUT(m, WORDS(rop), (int)usage, sh, sw, sy, sx, h, w, y, x);
    else
        PUT(m, x, y, x + w - 1, y + h - 1, x, y, sx, sy, sw, sh, 80, (int)hdr, (int)(80 + hdr), (int)nbits, (int)usage,
            (int)rop, w, h);
    put(m, bi, hdr);
    put(m, bits, nbits);
    rec_end(m, at);
}

/* FillRect, and region fills: the rectangles in a brush, as PatBlt */
void mf_fill(struct dc *d, const RECT *rc, int n, HBRUSH b, DWORD rop)
{
    HGDIOBJ old = d->brush;
    if (b && b != old)
        mf_select(d, b);
    for (int i = 0; i < n; i++)
        mf_blt(d, rc[i].left, rc[i].top, rc[i].right - rc[i].left, rc[i].bottom - rc[i].top, NULL, 0, 0, 0, 0, rop, 0);
    if (b && b != old)
        mf_select(d, old);
}

/* an EMF's clipping region (device units) */
void mf_cliprgn(struct dc *d, HRGN r, int mode)
{
    struct mfrec *m = d->mf;
    if (m->wmf)
        return;
    DWORD n = r ? GetRegionData(r, 0, NULL) : 0;
    u8 *data = n ? mem_alloc(n) : NULL;
    if (n && (!data || !GetRegionData(r, n, (RGNDATA *)data))) {
        mem_free(data);
        return;
    }
    u32 at = rec_begin(m, 75);
    PUT(m, (int)n, mode);
    put(m, data, n);
    rec_end(m, at);
    mem_free(data);
}

/* --------------------------------------------------- making metafiles */

static HANDLE new_file(const char *name);
static HDC rec_new(int wmf, HDC ref, const char *file, const RECT *frame, const char *desc)
{
    DWORD last = GetLastError();
    HANDLE out = file && *file ? new_file(file) : NULL;
    if (file && *file && !out) {
        if (wmf)
            SetLastError(last);
        return NULL;
    }
    HDC h = CreateCompatibleDC(ref);
    struct mfrec *m = h ? mem_alloc(sizeof *m) : NULL;
    if (!m) {
        if (h)
            DeleteDC(h);
        if (out)
            CloseHandle(out);
        return NULL;
    }
    m->wmf = wmf;
    m->out = out;
    m->hdc = h;
    if (file) {
        unsigned l = strlen(file);
        if (l >= sizeof m->file)
            l = sizeof m->file - 1;
        memcpy(m->file, file, l);
    }
    if (frame) {
        m->frame = *frame;
        m->have_frame = 1;
    }
    if (wmf) {
        u8 hdr[18];
        memset(hdr, 0, sizeof hdr);
        put(m, hdr, sizeof hdr);
        if (out) {                  /* the others may read it from here on */
            DWORD w;
            WriteFile(out, hdr, sizeof hdr, &w, NULL);
            CloseHandle(out);
            out = CreateFileA(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            m->out = out == INVALID_HANDLE_VALUE ? NULL : out;
        }
    } else {
        u32 hdr[22];
        memset(hdr, 0, sizeof hdr);
        hdr[0] = 1;
        put(m, hdr, sizeof hdr);
        if (desc) {                 /* "application\0picture\0\0" */
            const char *e = desc;
            while (e[0] || e[1])
                e++;
            int n = (int)(e - desc) + 2;
            WCHAR *w = mem_alloc((unsigned)n * 2 + 4);
            if (w) {
                MultiByteToWideChar(CP_ACP, 0, desc, n, w, n);
                hdr[15] = (u32)n;           /* nDescription, offDescription */
                hdr[16] = 88;
                memcpy(m->buf + 60, &hdr[15], 8);
                put(m, w, (u32)n * 2);
                while (m->len & 3)
                    put(m, "", 1);
                mem_free(w);
            }
        }
        m->nrec = 1;
    }
    struct dc *d = dc_get(h);
    d->mf = m;
    d->rec = wmf ? REC_WMF : REC_EMF;
    RECT all;
    rc_set(&all, 0, 0, screen.w, screen.h);
    rl_set(&d->vis, &all);
    dc_update(d);
    m->next = mf_recorders;
    mf_recorders = m;
    SetLastError(last);
    return h;
}

static struct mfrec *rec_take(HDC h, int wmf)
{
    struct dc *d = dc_get(h);
    if (!d || !d->mf || d->mf->wmf != wmf)
        return NULL;
    struct mfrec *m = d->mf;
    d->mf = NULL;
    LIST_DROP(mf_recorders, m);
    return m;
}

static void rec_free(struct mfrec *m)
{
    if (m->out)
        CloseHandle(m->out);
    mem_free(m->buf);
    mem_free(m->tab);
    mem_free(m);
}

void mf_lose_file(struct gobj *o)
{
    if (o->type == O_EMF || o->type == O_WMF)
        ((struct mfdata *)o->u.meta)->file = NULL;
    else if (o->u.dc->mf)
        o->u.dc->mf->out = NULL;
}

/* a DC deleted while it records: the recording is dropped */
void mf_dc_deleted(struct dc *d)
{
    struct mfrec *m = rec_take(d->self, d->mf->wmf);
    if (!m)
        return;
    if (m->out && !m->wmf) {                    /* nothing is left of it */
        CloseHandle(m->out);
        m->out = NULL;
        DeleteFileA(m->file);
    }
    rec_free(m);
}

/* A metafile's file as on Windows 98 SE: it is there from CreateEnhMetaFile
 * or CreateMetaFile on. While it records nobody else opens an enhanced
 * metafile's, and nobody writes to a Windows metafile's. A closed, copied or
 * loaded enhanced metafile keeps its file open for reading, so that nobody
 * writes to it before DeleteEnhMetaFile. */
static HANDLE new_file(const char *name)
{
    HANDLE f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    return f == INVALID_HANDLE_VALUE ? NULL : f;
}

static HANDLE hold_file(const char *name)
{
    HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    return f == INVALID_HANDLE_VALUE ? NULL : f;
}

/* writes a new file and closes it */
static int fill_file(HANDLE f, const void *p, u32 n)
{
    DWORD w = 0;
    if (!f)
        return 0;
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    int ok = WriteFile(f, p, n, &w, NULL) && w == n;
    CloseHandle(f);
    return ok;
}

/* the handle of an enhanced metafile that is in a file, or f is NULL */
static HANDLE in_file(HANDLE h, HANDLE f)
{
    if (f && h)
        mf_data(h, 0)->file = f;
    else if (f)
        CloseHandle(f);
    return h;
}

static u8 *read_file(HANDLE f, u32 *n)
{
    DWORD size = GetFileSize(f, NULL), r = 0;
    u8 *p = size && size != INVALID_FILE_SIZE ? mem_alloc_raw(size) : NULL;
    if (p && (!ReadFile(f, p, size, &r, NULL) || r != size)) {
        mem_free(p);
        p = NULL;
    }
    *n = size;
    return p;
}

EXPORT HDC WINAPI CreateEnhMetaFileA(HDC ref, LPCSTR file, const RECT *frame, LPCSTR desc)
{
    return rec_new(0, ref, file, frame, desc);
}

EXPORT HDC WINAPI CreateEnhMetaFileW(HDC ref, LPCWSTR file, const RECT *frame, LPCWSTR desc)
{
    char f[MAX_PATH], dsc[512];
    if (desc) {
        int n = 0;
        while ((desc[n] || desc[n + 1]) && n < 250)
            n++;
        n += 2;
        WideCharToMultiByte(CP_ACP, 0, desc, n, dsc, sizeof dsc, NULL, NULL);
        dsc[sizeof dsc - 2] = dsc[sizeof dsc - 1] = 0;
    }
    return rec_new(0, ref, narrow(file, f), frame, desc ? dsc : NULL);
}

EXPORT HDC WINAPI CreateMetaFileA(LPCSTR file) { return rec_new(1, NULL, file, NULL, NULL); }
EXPORT HDC WINAPI CreateMetaFileW(LPCWSTR file)
{
    char f[MAX_PATH];
    return rec_new(1, NULL, narrow(file, f), NULL, NULL);
}

/* The recording ends: its file is written, its handle made. last: the
 * program's error, which a success leaves. */
static HANDLE rec_close(struct mfrec *m, DWORD last)
{
    HANDLE h = NULL, out = m->out;
    DeleteDC(m->hdc);
    if (!m->bad) {
        m->out = NULL;
        if (!m->file[0] || fill_file(out, m->buf, m->len)) {
            HANDLE file = m->file[0] && !m->wmf ? hold_file(m->file) : NULL;
            h = mf_handle(m->wmf, m->buf, m->len);
            m->buf = NULL;
            in_file(h, file);
        }
    }
    rec_free(m);
    if (h)
        SetLastError(last);
    return h;
}

EXPORT HENHMETAFILE WINAPI CloseEnhMetaFile(HDC h)
{
    DWORD last = GetLastError();
    struct mfrec *m = rec_take(h, 0);
    if (!m)
        return NULL;
    RECORD(m, 14, 0, 16, 20);                   /* EMR_EOF */
    int pxw = GetDeviceCaps(h, HORZRES), pxh = GetDeviceCaps(h, VERTRES);
    int mmw = GetDeviceCaps(h, HORZSIZE), mmh = GetDeviceCaps(h, VERTSIZE);
    if (m->bad)
        return rec_close(m, last);
    u32 *hdr = (u32 *)m->buf;
    RECT b = m->have_bounds ? m->bounds : (RECT){ 0, 0, -1, -1 };
    memcpy(&hdr[2], &b, 16);
    RECT f;
    if (m->have_frame)
        f = m->frame;
    else if (m->have_bounds)
        rc_set(&f, mdiv(b.left, mmw * 100, pxw), mdiv(b.top, mmh * 100, pxh),
               mdiv(b.right, mmw * 100, pxw), mdiv(b.bottom, mmh * 100, pxh));
    else
        rc_set(&f, 0, 0, -1, -1);
    memcpy(&hdr[6], &f, 16);
    hdr[1] = hdr[15] ? (88 + hdr[15] * 2 + 3) & ~3u : 88;   /* the header record: the description follows */
    hdr[10] = 0x464D4520;                       /* " EMF" */
    hdr[11] = 0x10000;
    hdr[12] = m->len;
    hdr[13] = m->nrec;
    hdr[14] = (u32)(m->maxobj > 1 ? m->maxobj : 1);
    hdr[17] = 0;                                /* nPalEntries */
    hdr[18] = (u32)pxw;                         /* szlDevice */
    hdr[19] = (u32)pxh;
    hdr[20] = (u32)mmw;                         /* szlMillimeters */
    hdr[21] = (u32)mmh;
    return rec_close(m, last);
}

EXPORT HMETAFILE WINAPI CloseMetaFile(HDC h)
{
    DWORD last = GetLastError();
    struct mfrec *m = rec_take(h, 1);
    if (!m)
        return NULL;
    rec_end(m, rec_begin(m, 0));                /* the end record */
    if (!m->bad) {
        u16 w[9] = { (u16)(m->file[0] ? 2 : 1), 9, 0x300, (u16)(m->len / 2), (u16)((m->len / 2) >> 16),
                     (u16)m->maxobj, (u16)m->maxrec, (u16)(m->maxrec >> 16), 0 };
        memcpy(m->buf, w, 18);
    }
    return rec_close(m, last);
}

/* ----------------------------------------------------- handles, files */

static int emf_ok(const u8 *p, u32 n)
{
    return n >= 88 && rd32(p) == 1 && rd32(p + 40) == 0x464D4520 && rd32(p + 48) <= n;
}

static int wmf_ok(const u8 *p, u32 n)
{
    return n >= 18 && (rd16(p) == 1 || rd16(p) == 2) && rd16(p + 2) == 9;
}

EXPORT HENHMETAFILE WINAPI SetEnhMetaFileBits(UINT n, const BYTE *b)
{
    if (!b || !emf_ok(b, n)) {
        SetLastError(ERROR_INVALID_DATA);
        return NULL;
    }
    return mf_copy(0, b, rd32(b + 48));
}

EXPORT UINT WINAPI GetEnhMetaFileBits(HENHMETAFILE h, UINT n, LPBYTE b)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return 0;
    if (!b)
        return m->len;
    if (n < m->len)
        return 0;
    memcpy(b, m->bits, m->len);
    return m->len;
}

EXPORT HENHMETAFILE WINAPI GetEnhMetaFileA(LPCSTR file)
{
    u32 n;
    HANDLE f = hold_file(file);
    if (!f)
        return NULL;
    u8 *p = read_file(f, &n);
    HENHMETAFILE h = p ? SetEnhMetaFileBits(n, p) : NULL;
    mem_free(p);
    return in_file(h, f);
}

EXPORT HENHMETAFILE WINAPI GetEnhMetaFileW(LPCWSTR file)
{
    char f[MAX_PATH];
    return GetEnhMetaFileA(narrow(file, f));
}

EXPORT BOOL WINAPI DeleteEnhMetaFile(HENHMETAFILE h) { return mf_delete(h, 0); }

EXPORT HENHMETAFILE WINAPI CopyEnhMetaFileA(HENHMETAFILE h, LPCSTR file)
{
    DWORD last = GetLastError();
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return NULL;
    if (file && !fill_file(new_file(file), m->bits, m->len))
        return NULL;
    HENHMETAFILE copy = in_file(mf_copy(0, m->bits, m->len), file ? hold_file(file) : NULL);
    if (copy)
        SetLastError(last);
    return copy;
}

EXPORT HENHMETAFILE WINAPI CopyEnhMetaFileW(HENHMETAFILE h, LPCWSTR file)
{
    char f[MAX_PATH];
    return CopyEnhMetaFileA(h, narrow(file, f));
}

EXPORT UINT WINAPI GetEnhMetaFileHeader(HENHMETAFILE h, UINT n, LPENHMETAHEADER hd)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return 0;
    u32 size = rd32(m->bits + 4);
    if (size > sizeof(ENHMETAHEADER))
        size = sizeof(ENHMETAHEADER);
    if (size < 88)
        size = 88;
    if (!hd)
        return size;
    if (n < size)
        return 0;
    memcpy(hd, m->bits, size);
    hd->nSize = size;
    return size;
}

/* the characters of the description, which *d points at; 0: none */
static UINT description(HENHMETAFILE h, const WCHAR **d)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return GDI_ERROR;
    u32 cnt = rd32(m->bits + 60), off = rd32(m->bits + 64);
    *d = (const WCHAR *)(m->bits + off);
    return off + cnt * 2 > m->len ? 0 : cnt;
}

EXPORT UINT WINAPI GetEnhMetaFileDescriptionW(HENHMETAFILE h, UINT n, LPWSTR d)
{
    const WCHAR *w;
    u32 cnt = description(h, &w);
    if (!d || !cnt || cnt == GDI_ERROR)
        return cnt;
    if (n > cnt)
        n = cnt;
    memcpy(d, w, n * 2);
    return n;
}

EXPORT UINT WINAPI GetEnhMetaFileDescriptionA(HENHMETAFILE h, UINT n, LPSTR d)
{
    const WCHAR *w;
    u32 cnt = description(h, &w);
    if (!d || !cnt || cnt == GDI_ERROR)
        return cnt;
    return (UINT)WideCharToMultiByte(CP_ACP, 0, w, (int)(n < cnt ? n : cnt), d, (int)n, NULL, NULL);
}

/* the palette of an EMF is in its EOF record */
EXPORT UINT WINAPI GetEnhMetaFilePaletteEntries(HENHMETAFILE h, UINT n, LPPALETTEENTRY e)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return GDI_ERROR;
    u32 np = rd32(m->bits + 68);
    if (!np)
        return 0;
    for (u32 at = 0; at + 8 <= m->len;) {
        u32 type = rd32(m->bits + at), size = rd32(m->bits + at + 4);
        if (size < 8 || at + size > m->len)
            break;
        if (type == 14) {
            u32 cnt = rd32(m->bits + at + 8), off = rd32(m->bits + at + 12);
            if (!e)
                return cnt;
            if (n > cnt)
                n = cnt;
            if (off + n * 4 <= size)
                memcpy(e, m->bits + at + off, n * 4);
            return n;
        }
        at += size;
    }
    return 0;
}

EXPORT HMETAFILE WINAPI SetMetaFileBitsEx(UINT n, const BYTE *b)
{
    if (!b || !wmf_ok(b, n)) {
        SetLastError(ERROR_INVALID_DATA);
        return NULL;
    }
    u32 len = rd32(b + 6) * 2;
    if (len > n || len < 18)
        len = n;
    return mf_copy(1, b, len);
}

EXPORT UINT WINAPI GetMetaFileBitsEx(HMETAFILE h, UINT n, LPVOID b)
{
    struct mfdata *m = mf_data(h, 1);
    if (!m)
        return 0;
    if (!b)
        return m->len;
    if (n > m->len)
        n = m->len;
    memcpy(b, m->bits, n);
    return n;
}

/* a .WMF file: an Aldus placeable header (22 bytes) is skipped */
EXPORT HMETAFILE WINAPI GetMetaFileA(LPCSTR file)
{
    u32 n;
    HANDLE f = file_open(file);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    u8 *p = read_file(f, &n);
    CloseHandle(f);
    if (!p)
        return NULL;
    u32 skip = n >= 22 && rd32(p) == 0x9AC6CDD7 ? 22 : 0;
    HMETAFILE h = SetMetaFileBitsEx(n - skip, p + skip);
    mem_free(p);
    return h;
}

EXPORT HMETAFILE WINAPI GetMetaFileW(LPCWSTR file)
{
    char f[MAX_PATH];
    return GetMetaFileA(narrow(file, f));
}

EXPORT BOOL WINAPI DeleteMetaFile(HMETAFILE h) { return mf_delete(h, 1); }

EXPORT HMETAFILE WINAPI CopyMetaFileA(HMETAFILE h, LPCSTR file)
{
    struct mfdata *m = mf_data(h, 1);
    if (!m)
        return NULL;
    HMETAFILE copy = mf_copy(1, m->bits, m->len);
    if (copy && file) {
        u8 *c = mf_data(copy, 1)->bits;
        c[0] = 2;                               /* a disk metafile */
        if (!fill_file(new_file(file), c, m->len)) {
            DeleteMetaFile(copy);
            return NULL;
        }
    }
    return copy;
}

EXPORT HMETAFILE WINAPI CopyMetaFileW(HMETAFILE h, LPCWSTR file)
{
    char f[MAX_PATH];
    return CopyMetaFileA(h, narrow(file, f));
}

/* ------------------------------------------------------ WMF playback */

static HRGN region16(const u8 *p, u32 n)
{
    /* nextInChain, ObjectType, ObjectCount, RegionSize, ScanCount,
     * maxScan, Bounding (4), then the scans */
    if (n < 22)
        return CreateRectRgn(0, 0, 0, 0);
    int scans = rd16(p + 8);
    HRGN r = CreateRectRgn(0, 0, 0, 0);
    u32 at = 20;
    for (int s = 0; s < scans && at + 6 <= n; s++) {
        int cnt = rd16(p + at), top = rs16(p + at + 2), bot = rs16(p + at + 4);
        at += 6;
        for (int k = 0; k + 1 < cnt && at + 4 <= n; k += 2, at += 4) {
            HRGN q = CreateRectRgn(rs16(p + at), top, rs16(p + at + 2), bot);
            CombineRgn(r, r, q, RGN_OR);
            DeleteObject(q);
        }
        at += 2;
    }
    if (!scans) {
        DeleteObject(r);
        r = CreateRectRgn(rs16(p + 12), rs16(p + 14), rs16(p + 16), rs16(p + 18));
    }
    return r;
}

static void wmf_add(HANDLETABLE *ht, UINT nobj, HGDIOBJ h)
{
    for (UINT i = 0; i < nobj; i++)
        if (!ht->objectHandle[i]) {
            ht->objectHandle[i] = h;
            return;
        }
    DeleteObject(h);
}

/* a DIB in a record: a packed BITMAPINFO and bits */
static const BITMAPINFO *packed(const u8 *p, u32 n, UINT usage, const void **bits)
{
    if (n < 12)
        return NULL;
    u32 hdr, nb;
    dib_sizes((const BITMAPINFO *)p, usage, &hdr, &nb);
    if (hdr > n)
        return NULL;
    *bits = p + hdr;
    return (const BITMAPINFO *)p;
}

/* n points of two words each */
static POINT *points16(const u8 *p, int n)
{
    POINT *pt = mem_alloc_raw((unsigned)(n ? n : 1) * sizeof *pt);
    for (int i = 0; pt && i < n; i++) {
        pt[i].x = rs16(p + 4 * i);
        pt[i].y = rs16(p + 4 * i + 2);
    }
    return pt;
}

/* the bitmap that a Bitmap16 describes */
static HBITMAP bitmap16(const u8 *p, const u8 *bits)
{
    return CreateBitmap(rs16(p + 2), rs16(p + 4), p[8], p[9], bits);
}

static HBRUSH brush16(const u8 *p, const u8 *bits)
{
    HBITMAP bm = bitmap16(p, bits);
    HBRUSH b = CreatePatternBrush(bm);
    DeleteObject(bm);
    return b;
}

EXPORT BOOL WINAPI PlayMetaFileRecord(HDC dc, LPHANDLETABLE ht, LPMETARECORD mr, UINT nobj)
{
    const u8 *r = (const u8 *)mr;
    u32 size = rd32(r) * 2;
    u16 fn = rd16(r + 4);
    const u8 *p = r + 6;
    u32 np = size > 6 ? size - 6 : 0;
#define P(i) rs16(p + 2 * (i))
#define PU(i) rd16(p + 2 * (i))
#define PC(i) (rd16(p + 2 * (i)) | (u32)rd16(p + 2 * (i) + 2) << 16)
    switch (fn) {
    case 0x0201: SetBkColor(dc, PC(0)); break;
    case 0x0102: SetBkMode(dc, P(0)); break;
    case 0x0103: SetMapMode(dc, P(0)); break;
    case 0x0104: SetROP2(dc, P(0)); break;
    case 0x0105: SetRelAbs(dc, P(0)); break;
    case 0x0106: SetPolyFillMode(dc, P(0)); break;
    case 0x0107: SetStretchBltMode(dc, P(0)); break;
    case 0x0108: SetTextCharacterExtra(dc, P(0)); break;
    case 0x0209: SetTextColor(dc, PC(0)); break;
    case 0x020A: SetTextJustification(dc, P(1), P(0)); break;
    case 0x020B: SetWindowOrgEx(dc, P(1), P(0), NULL); break;
    case 0x020C: SetWindowExtEx(dc, P(1), P(0), NULL); break;
    case 0x020D: SetViewportOrgEx(dc, P(1), P(0), NULL); break;
    case 0x020E: SetViewportExtEx(dc, P(1), P(0), NULL); break;
    case 0x020F: OffsetWindowOrgEx(dc, P(1), P(0), NULL); break;
    case 0x0211: OffsetViewportOrgEx(dc, P(1), P(0), NULL); break;
    case 0x0410: ScaleWindowExtEx(dc, P(3), P(2), P(1), P(0), NULL); break;
    case 0x0412: ScaleViewportExtEx(dc, P(3), P(2), P(1), P(0), NULL); break;
    case 0x0213: LineTo(dc, P(1), P(0)); break;
    case 0x0214: MoveToEx(dc, P(1), P(0), NULL); break;
    case 0x0415: ExcludeClipRect(dc, P(3), P(2), P(1), P(0)); break;
    case 0x0416: IntersectClipRect(dc, P(3), P(2), P(1), P(0)); break;
    case 0x0817: Arc(dc, P(7), P(6), P(5), P(4), P(3), P(2), P(1), P(0)); break;
    case 0x0418: Ellipse(dc, P(3), P(2), P(1), P(0)); break;
    case 0x0419: FloodFill(dc, P(3), P(2), PC(0)); break;
    case 0x081A: Pie(dc, P(7), P(6), P(5), P(4), P(3), P(2), P(1), P(0)); break;
    case 0x041B: Rectangle(dc, P(3), P(2), P(1), P(0)); break;
    case 0x061C: RoundRect(dc, P(5), P(4), P(3), P(2), P(1), P(0)); break;
    case 0x061D: PatBlt(dc, P(5), P(4), P(3), P(2), PC(0)); break;
    case 0x001E: SaveDC(dc); break;
    case 0x041F: SetPixel(dc, P(3), P(2), PC(0)); break;
    case 0x0220: OffsetClipRgn(dc, P(1), P(0)); break;
    case 0x0521: {
        int n = P(0), pad = (n + 1) & ~1;
        if (2 + (u32)pad + 4 <= np)
            TextOutA(dc, P(2 + pad / 2), P(1 + pad / 2), (const char *)p + 2, n);
        break;
    }
    case 0x0324: case 0x0325: {
        int n = P(0);
        if ((u32)(2 + n * 4) > np)
            break;
        POINT *pt = points16(p + 2, n);
        if (!pt)
            break;
        if (fn == 0x0324)
            Polygon(dc, pt, n);
        else
            Polyline(dc, pt, n);
        mem_free(pt);
        break;
    }
    case 0x0538: {
        int npoly = P(0), total = 0;
        if ((u32)(2 + npoly * 2) > np)
            break;
        INT *cnt = mem_alloc_raw((unsigned)(npoly ? npoly : 1) * sizeof *cnt);
        if (!cnt)
            break;
        for (int i = 0; i < npoly; i++)
            total += cnt[i] = P(1 + i);
        POINT *pt = (u32)(2 + npoly * 2 + total * 4) <= np ? points16(p + 2 + npoly * 2, total) : NULL;
        if (pt)
            PolyPolygon(dc, pt, cnt, npoly);
        mem_free(pt);
        mem_free(cnt);
        break;
    }
    case 0x0127: RestoreDC(dc, P(0)); break;
    case 0x0228:
        if (P(0) < (int)nobj && P(1) < (int)nobj)
            FillRgn(dc, ht->objectHandle[PU(1)], ht->objectHandle[PU(0)]);
        break;
    case 0x0429:
        if (PU(3) < nobj && PU(2) < nobj)
            FrameRgn(dc, ht->objectHandle[PU(3)], ht->objectHandle[PU(2)], P(1), P(0));
        break;
    case 0x012A: if (PU(0) < nobj) InvertRgn(dc, ht->objectHandle[PU(0)]); break;
    case 0x012B: if (PU(0) < nobj) PaintRgn(dc, ht->objectHandle[PU(0)]); break;
    case 0x012C: if (PU(0) < nobj) SelectClipRgn(dc, ht->objectHandle[PU(0)]); break;
    case 0x012D:
        if (PU(0) < nobj && ht->objectHandle[PU(0)]) {
            HGDIOBJ o = ht->objectHandle[PU(0)];
            if (GetObjectType(o) == OBJ_PAL)
                SelectPalette(dc, o, FALSE);
            else
                SelectObject(dc, o);
        }
        break;
    case 0x012E: SetTextAlign(dc, PU(0)); break;
    case 0x0830: Chord(dc, P(7), P(6), P(5), P(4), P(3), P(2), P(1), P(0)); break;
    case 0x0231: SetMapperFlags(dc, PC(0)); break;
    case 0x0A32: {
        int y = P(0), x = P(1), n = P(2);
        UINT opt = PU(3);
        u32 at = 8;
        RECT rc, *prc = NULL;
        if (opt & (ETO_OPAQUE | ETO_CLIPPED)) {
            rc_set(&rc, rs16(p + 8), rs16(p + 10), rs16(p + 12), rs16(p + 14));
            prc = &rc;
            at += 8;
        }
        if (at + (u32)n > np)
            break;
        const char *s = (const char *)p + at;
        at += (u32)(n + 1) & ~1u;
        INT *dx = NULL;
        if (n && at + (u32)n * 2 <= np && (dx = mem_alloc_raw((unsigned)n * sizeof *dx)))
            for (int i = 0; i < n; i++)
                dx[i] = rs16(p + at + 2 * i);
        ExtTextOutA(dc, x, y, opt, prc, s, (UINT)n, dx);
        mem_free(dx);
        break;
    }
    case 0x0D33: {                              /* SETDIBTODEV */
        const void *bits;
        const BITMAPINFO *bi = packed(p + 18, np > 18 ? np - 18 : 0, PU(0), &bits);
        if (bi)
            SetDIBitsToDevice(dc, P(8), P(7), (DWORD)P(6), (DWORD)P(5), P(4), P(3), PU(2), PU(1), bits, bi, PU(0));
        break;
    }
    case 0x0234:
        if (PU(0) < nobj)
            SelectPalette(dc, ht->objectHandle[PU(0)], FALSE);
        break;
    case 0x0035: RealizePalette(dc); break;
    case 0x00F7: {                              /* CREATEPALETTE: LOGPALETTE */
        HPALETTE pal = np >= 4 ? CreatePalette((const LOGPALETTE *)p) : NULL;
        if (pal)
            wmf_add(ht, nobj, pal);
        break;
    }
    case 0x0037:
        {                                       /* SETPALENTRIES on the selected palette */
            HPALETTE pal = GetCurrentObject(dc, OBJ_PAL);
            if (pal && np >= 4)
                SetPaletteEntries(pal, PU(0), PU(1), (const PALETTEENTRY *)(p + 4));
        }
        break;
    /* not played: 0139h RESIZEPALETTE, 0436h ANIMATEPALETTE, 0626h ESCAPE */
    case 0x0940: case 0x0B41: {                 /* DIBBITBLT, DIBSTRETCHBLT */
        int stretch = fn == 0x0B41, fixed = stretch ? 20 : 16;
        DWORD rop = PC(0);
        if (np <= (u32)fixed + 2) {             /* no bitmap: a PatBlt (one reserved word) */
            int o = stretch ? 3 : 1;
            PatBlt(dc, P(o + 5), P(o + 4), P(o + 3), P(o + 2), rop);
            break;
        }
        const void *bits;
        const BITMAPINFO *bi = packed(p + fixed, np - fixed, DIB_RGB_COLORS, &bits);
        if (!bi)
            break;
        if (stretch)
            StretchDIBits(dc, P(9), P(8), P(7), P(6), P(5), P(4), P(3), P(2), bits, bi, DIB_RGB_COLORS, rop);
        else
            StretchDIBits(dc, P(7), P(6), P(5), P(4), P(3), P(2), P(5), P(4), bits, bi, DIB_RGB_COLORS, rop);
        break;
    }
    case 0x0F43: {                              /* STRETCHDIB */
        const void *bits;
        const BITMAPINFO *bi = packed(p + 22, np > 22 ? np - 22 : 0, PU(2), &bits);
        if (bi)
            StretchDIBits(dc, P(10), P(9), P(8), P(7), P(6), P(5), P(4), P(3), bits, bi, PU(2), PC(0));
        break;
    }
    case 0x0922: case 0x0B23: {                 /* old BITBLT, STRETCHBLT: a Bitmap16 */
        int stretch = fn == 0x0B23, o = stretch ? 2 : 0;
        u32 at = (u32)(16 + o * 2);
        if (at + 10 > np)
            break;
        HBITMAP bm = bitmap16(p + at, p + at + 10);
        HDC mem = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(mem, bm);
        if (stretch)
            StretchBlt(dc, P(7), P(6), P(5), P(4), mem, P(3), P(2), P(1 + 1), P(1), PC(0));
        else
            BitBlt(dc, P(5), P(4), P(3), P(2), mem, P(1 + 1), P(1), PC(0));
        SelectObject(mem, old);
        DeleteDC(mem);
        DeleteObject(bm);
        break;
    }
    case 0x0142: {                              /* DIBCREATEPATTERNBRUSH */
        HBRUSH b = NULL;
        if (np > 4) {
            if (PU(0) == BS_PATTERN)
                b = np >= 18 ? brush16(p + 4, p + 18) : NULL;
            else
                b = CreateDIBPatternBrushPt(p + 4, PU(1));
        }
        wmf_add(ht, nobj, b ? b : CreateSolidBrush(0));
        break;
    }
    case 0x01F9: {                              /* CREATEPATTERNBRUSH: Bitmap16, 18 reserved, bits */
        HBRUSH b = np >= 10 + 18 ? brush16(p, p + 28) : NULL;
        wmf_add(ht, nobj, b ? b : CreateSolidBrush(0));
        break;
    }
    case 0x0548: ExtFloodFill(dc, P(4), P(3), PC(1), PU(0)); break;
    case 0x01F0:
        if (PU(0) < nobj && ht->objectHandle[PU(0)]) {
            DeleteObject(ht->objectHandle[PU(0)]);
            ht->objectHandle[PU(0)] = NULL;
        }
        break;
    case 0x02FA: {
        LOGPEN lp = { PU(0), { P(1), P(2) }, PC(3) };
        wmf_add(ht, nobj, CreatePenIndirect(&lp));
        break;
    }
    case 0x02FB: {
        LOGFONTA lf;
        memset(&lf, 0, sizeof lf);
        lf.lfHeight = P(0);
        lf.lfWidth = P(1);
        lf.lfEscapement = P(2);
        lf.lfOrientation = P(3);
        lf.lfWeight = P(4);
        if (np >= 18)
            memcpy(&lf.lfItalic, p + 10, 8);
        u32 fl = np > 18 ? np - 18 : 0;
        if (fl > 31)
            fl = 31;
        memcpy(lf.lfFaceName, p + 18, fl);
        wmf_add(ht, nobj, CreateFontIndirectA(&lf));
        break;
    }
    case 0x02FC: {
        LOGBRUSH lb = { PU(0), PC(1), (ULONG_PTR)PU(3) };
        wmf_add(ht, nobj, CreateBrushIndirect(&lb));
        break;
    }
    case 0x06FF: wmf_add(ht, nobj, region16(p, np)); break;
    }
#undef P
#undef PU
#undef PC
    return TRUE;
}

EXPORT BOOL WINAPI EnumMetaFile(HDC dc, HMETAFILE h, MFENUMPROC proc, LPARAM lp)
{
    struct mfdata *m = mf_data(h, 1);
    if (!m || !proc)
        return FALSE;
    UINT nobj = rd16(m->bits + 10);
    HANDLETABLE *ht = mem_alloc(sizeof(HGDIOBJ) * (nobj ? nobj : 1));
    if (!ht)
        return FALSE;
    int saved = SaveDC(dc);
    HGDIOBJ pen = GetCurrentObject(dc, OBJ_PEN), brush = GetCurrentObject(dc, OBJ_BRUSH);
    HGDIOBJ font = GetCurrentObject(dc, OBJ_FONT);
    BOOL ok = TRUE;
    u32 hdr = rd16(m->bits + 2) * 2;
    for (u32 at = hdr; at + 6 <= m->len;) {
        u32 size = rd32(m->bits + at) * 2;
        if (size < 6 || at + size > m->len)
            break;
        if (!rd16(m->bits + at + 4))
            break;
        if (!proc(dc, ht, (METARECORD *)(m->bits + at), (int)nobj, lp)) {
            ok = FALSE;
            break;
        }
        at += size;
    }
    SelectObject(dc, pen);
    SelectObject(dc, brush);
    SelectObject(dc, font);
    RestoreDC(dc, saved);
    for (UINT i = 0; i < nobj; i++)
        if (ht->objectHandle[i])
            DeleteObject(ht->objectHandle[i]);
    mem_free(ht);
    return ok;
}

static int CALLBACK play_wmf_rec(HDC dc, HANDLETABLE *ht, METARECORD *r, int n, LPARAM lp)
{
    (void)lp;
    return PlayMetaFileRecord(dc, ht, r, (UINT)n);
}

EXPORT BOOL WINAPI PlayMetaFile(HDC dc, HMETAFILE h) { return EnumMetaFile(dc, h, play_wmf_rec, 0); }

/* ------------------------------------------------------ EMF playback */

/* the state of an EMF being played: the metafile's mapping and world
 * transform, and from its device space to the target's logical space */
struct emfstate {
    int mode;
    double wox, woy, wex, wey, vox, voy, vex, vey;
    double m11, m12, m21, m22, dx, dy;          /* the world transform */
};
struct emfplay {
    HDC dc;
    HANDLETABLE *ht;
    UINT nh;
    double kx, ky, fx, fy, rx, ry;              /* target = r + (device - f) * k */
    double ppmx, ppmy;                          /* metafile device units per mm */
    struct emfstate st, stack[32];
    int depth;
    int arcdir;
    struct emfplay *next;
};
static struct emfplay *players;

static void map_defaults(struct emfplay *e)
{
    struct emfstate *s = &e->st;
    double kx = 1, ky = 1;
    switch (s->mode) {
    case MM_LOMETRIC: kx = 0.1; ky = -0.1; break;
    case MM_HIMETRIC: kx = 0.01; ky = -0.01; break;
    case MM_LOENGLISH: kx = 0.254; ky = -0.254; break;
    case MM_HIENGLISH: kx = 0.0254; ky = -0.0254; break;
    case MM_TWIPS: kx = 25.4 / 1440; ky = -25.4 / 1440; break;
    default: return;                            /* MM_TEXT, the extents it had */
    }
    s->wex = 1;
    s->wey = 1;
    s->vex = kx * e->ppmx;
    s->vey = ky * e->ppmy;
}

static void set_mode(struct emfplay *e, int mode)
{
    struct emfstate *s = &e->st;
    s->mode = mode;
    if (mode == MM_TEXT)
        s->wex = s->wey = s->vex = s->vey = 1;
    map_defaults(e);
}

/* the metafile's mapping: device units a unit */
static void state_scale(const struct emfstate *s, double *x, double *y)
{
    double ax = s->wex ? s->vex / s->wex : 1, ay = s->wey ? s->vey / s->wey : 1;
    if (s->mode == MM_ISOTROPIC && s->wex && s->wey) {
        double px = ax < 0 ? -ax : ax, py = ay < 0 ? -ay : ay, a = px < py ? px : py;
        ax = ax < 0 ? -a : a;
        ay = ay < 0 ? -a : a;
    }
    *x = ax;
    *y = ay;
}

/* a logical point of the metafile to the target's logical space */
static void tpt_exact(struct emfplay *e, double x, double y, double *ox, double *oy)
{
    const struct emfstate *s = &e->st;
    double wx = x * s->m11 + y * s->m21 + s->dx, wy = x * s->m12 + y * s->m22 + s->dy, ax, ay;
    state_scale(s, &ax, &ay);
    double dx = s->wex ? (wx - s->wox) * ax + s->vox : wx, dy = s->wey ? (wy - s->woy) * ay + s->voy : wy;
    *ox = e->rx + (dx - e->fx) * e->kx;
    *oy = e->ry + (dy - e->fy) * e->ky;
}

static int nearest(double v) { return (int)(v + (v < 0 ? -0.5 : 0.5)); }

static void tpt(struct emfplay *e, double x, double y, int *ox, int *oy)
{
    double tx, ty;
    tpt_exact(e, x, y, &tx, &ty);
    *ox = nearest(tx);
    *oy = nearest(ty);
}

/* a length: horizontal or vertical scale of the whole chain */
static double tscale(struct emfplay *e, int vertical)
{
    int x0, y0, x1, y1;
    tpt(e, 0, 0, &x0, &y0);
    double big = 1000;
    if (vertical) {
        tpt(e, 0, big, &x1, &y1);
        return (y1 - y0) / big;
    }
    tpt(e, big, 0, &x1, &y1);
    return (x1 - x0) / big;
}

static int tlen(struct emfplay *e, int v, int vertical)
{
    double s = tscale(e, vertical) * v;
    if (s < 0)
        s = -s;
    return (int)(s + 0.5);
}

/* arcs go the other way when one axis is flipped */
static int flipped(struct emfplay *e) { return (tscale(e, 0) < 0) != (tscale(e, 1) < 0); }

static void trect(struct emfplay *e, const u8 *p, RECT *r)
{
    int l, t, ri, b;
    tpt(e, rs32(p), rs32(p + 4), &l, &t);
    tpt(e, rs32(p + 8), rs32(p + 12), &ri, &b);
    rc_set(r, l, t, ri, b);
}

static POINT *tpoints(struct emfplay *e, const u8 *p, u32 n, int small)
{
    POINT *pt = mem_alloc_raw((n ? n : 1) * sizeof *pt);
    if (!pt)
        return NULL;
    for (u32 i = 0; i < n; i++)
        if (small)
            tpt(e, rs16(p + i * 4), rs16(p + i * 4 + 2), (int *)&pt[i].x, (int *)&pt[i].y);
        else
            tpt(e, rs32(p + i * 8), rs32(p + i * 8 + 4), (int *)&pt[i].x, (int *)&pt[i].y);
    return pt;
}

static HRGN rgn_from(struct emfplay *e, const u8 *p, u32 n, int device)
{
    HRGN r = CreateRectRgn(0, 0, 0, 0);
    if (n < 32)
        return r;
    u32 cnt = rd32(p + 8);
    for (u32 i = 0; i < cnt && 32 + i * 16 + 16 <= n; i++) {
        RECT q;
        trect(e, p + 32 + i * 16, &q);
        if (device)
            LPtoDP(e->dc, (POINT *)&q, 2);
        rc_order(&q);
        HRGN s = CreateRectRgn(q.left, q.top, q.right, q.bottom);
        CombineRgn(r, r, s, RGN_OR);
        DeleteObject(s);
    }
    return r;
}

static HGDIOBJ emf_obj(struct emfplay *e, u32 i)
{
    if (i & 0x80000000u)
        return GetStockObject((int)(i & 0x7FFFFFFF));
    return i < e->nh ? e->ht->objectHandle[i] : NULL;
}

static void emf_set(struct emfplay *e, u32 i, HGDIOBJ h)
{
    if (i < e->nh && i) {
        if (e->ht->objectHandle[i])
            DeleteObject(e->ht->objectHandle[i]);
        e->ht->objectHandle[i] = h;
    } else if (h)
        DeleteObject(h);
}

static void text_out(HDC dc, int x, int y, UINT opt, const RECT *rc, const u8 *s, UINT n, const INT *dx, int wide)
{
    if (wide)
        ExtTextOutW(dc, x, y, opt, rc, (const WCHAR *)s, n, dx);
    else
        ExtTextOutA(dc, x, y, opt, rc, (const char *)s, n, dx);
}

/* Into another metafile the text goes in the units of that one, as all
 * else does, its font made at the scale. */
static void emf_text_on(struct emfplay *e, const u8 *r, u32 size, const u8 *t, int wide)
{
    int x, y;
    tpt(e, rs32(t), rs32(t + 4), &x, &y);
    u32 n = rd32(t + 8), offs = rd32(t + 12), opt = rd32(t + 16), offdx = rd32(t + 36);
    RECT rc, *prc = NULL;
    if (opt & (ETO_OPAQUE | ETO_CLIPPED)) {
        trect(e, t + 20, &rc);
        rc_order(&rc);
        prc = &rc;
    }
    if (offs + n * (wide ? 2 : 1) > size)
        return;
    INT *dx = NULL;
    if (offdx && offdx + n * 4 <= size && n && (dx = mem_alloc_raw(n * sizeof *dx))) {
        double s = tscale(e, 0);
        if (s < 0)
            s = -s;
        double acc = 0;
        int done = 0;
        for (u32 i = 0; i < n; i++) {   /* scaled without the rounding adding up */
            acc += rs32(r + offdx + i * 4) * s;
            int to = (int)(acc + 0.5);
            dx[i] = to - done;
            done = to;
        }
    }
    opt &= ~(u32)ETO_GLYPH_INDEX;
    text_out(e->dc, x, y, opt, prc, r + offs, n, dx, wide);
    mem_free(dx);
}

/* An axis of a text's mapping while an EMF plays, as Windows 98 has it: s
 * device pixels a unit as the largest power of two whose product with s is
 * still 16-bit, and that product rounded down. */
static void text_axis(double s, int *we, int *ve)
{
    double a = s < 0 ? -s : s;
    int w = 32768;
    while (w > 1 && a * w > 32767)
        w >>= 1;
    int v = a * w > 32767 ? 32767 : imax(1, (int)(a * w));
    *we = imin(w, 32767);
    *ve = s < 0 ? -v : v;
}

/* Text keeps its own units: the font is made as the program made it, and
 * the target's mapping is the whole way from them to the target's pixels
 * while the text is drawn. */
static void emf_text(struct emfplay *e, const u8 *r, u32 size, const u8 *t, int wide)
{
    struct dc *d = dc_get(e->dc);
    int x = rs32(t), y = rs32(t + 4);
    u32 n = rd32(t + 8), offs = rd32(t + 12), opt = rd32(t + 16) & ~(u32)ETO_GLYPH_INDEX, offdx = rd32(t + 36);
    if (!d || offs > size || n > (size - offs) / (wide ? 2 : 1))
        return;
    if (d->mf) {
        emf_text_on(e, r, size, t, wide);
        return;
    }
    RECT rc, *prc = NULL;
    if (opt & (ETO_OPAQUE | ETO_CLIPPED)) {
        rc_set(&rc, rs32(t + 20), rs32(t + 24), rs32(t + 28), rs32(t + 32));
        prc = &rc;
    }
    INT *dx = NULL;
    if (offdx && offdx <= size && n && n <= (size - offdx) / 4 && (dx = mem_alloc_raw(n * sizeof *dx)))
        memcpy(dx, r + offdx, n * sizeof *dx);
    const int mode = d->mapmode, wex = d->wex, wey = d->wey, vex = d->vex, vey = d->vey;
    const int wx = d->win_x, wy = d->win_y, vx = d->vp_x, vy = d->vp_y;
    const struct emfstate *st = &e->st;
    const int leans = st->m12 != 0 || st->m21 != 0;
    double sx, sy, X, Y;
    state_scale(st, &sx, &sy);
    sx *= e->kx * vex / wex * (leans ? sq_root(st->m11 * st->m11 + st->m12 * st->m12) : st->m11);
    sy *= e->ky * vey / wey * (leans ? sq_root(st->m21 * st->m21 + st->m22 * st->m22) : st->m22);
    /* the origin on a whole pixel; of a turned text, whose font stays
     * upright, the point it stands at */
    tpt_exact(e, leans ? x : 0, leans ? y : 0, &X, &Y);
    X = (X - wx) * vex / wex + vx;
    Y = (Y - wy) * vey / wey + vy;
    POINT cur = { lpx(d, d->cur.x), lpy(d, d->cur.y) };
    text_axis(sx, &d->wex, &d->vex);
    text_axis(sy, &d->wey, &d->vey);
    d->mapmode = MM_ANISOTROPIC;
    d->squeeze = e->kx * vex / wex / (e->ky * vey / wey);
    if (st->mode >= MM_LOMETRIC && st->mode <= MM_TWIPS)
        d->squeeze *= e->ppmx / e->ppmy;
    if (d->squeeze < 0)
        d->squeeze = -d->squeeze;
    d->win_x = d->win_y = d->vp_x = d->vp_y = 0;
    if (leans) {
        X -= lpx(d, x);
        Y -= lpy(d, y);
    }
    d->vp_x = nearest(X);
    d->vp_y = nearest(Y);
    d->cur.x = dpx(d, cur.x);
    d->cur.y = dpy(d, cur.y);
    text_out(e->dc, x, y, opt, prc, r + offs, n, dx, wide);
    cur.x = lpx(d, d->cur.x);
    cur.y = lpy(d, d->cur.y);
    d->squeeze = 0;
    d->mapmode = mode;
    d->wex = wex; d->wey = wey; d->vex = vex; d->vey = vey;
    d->win_x = wx; d->win_y = wy; d->vp_x = vx; d->vp_y = vy;
    if (d->align & TA_UPDATECP) {
        d->cur.x = dpx(d, cur.x);
        d->cur.y = dpy(d, cur.y);
    }
    mem_free(dx);
}

/* A DIB of record r on the metafile's rectangle to (x, y, width, height).
 * at: where the record has the places and sizes of its header and bits. */
static void emf_dib(struct emfplay *e, const u8 *r, u32 size, const int to[4], int sx, int sy, int sw, int sh,
                    const u8 *at, UINT usage, DWORD rop)
{
    int x, y, x2, y2;
    u32 offb = rd32(at), cbb = rd32(at + 4), offbits = rd32(at + 8), cbbits = rd32(at + 12);
    tpt(e, to[0], to[1], &x, &y);
    tpt(e, to[0] + to[2], to[1] + to[3], &x2, &y2);
    if (!cbb)
        PatBlt(e->dc, x, y, x2 - x, y2 - y, rop);
    else if (offb + cbb <= size && offbits + cbbits <= size)
        StretchDIBits(e->dc, x, y, x2 - x, y2 - y, sx, sy, sw, sh, r + offbits, (const BITMAPINFO *)(r + offb), usage, rop);
}

/* the world transform s = a * b, of m11, m12, m21, m22, dx, dy */
static void transform(struct emfstate *s, const double *a, const double *b)
{
    s->m11 = a[0] * b[0] + a[1] * b[2]; s->m12 = a[0] * b[1] + a[1] * b[3];
    s->m21 = a[2] * b[0] + a[3] * b[2]; s->m22 = a[2] * b[1] + a[3] * b[3];
    s->dx = a[4] * b[0] + a[5] * b[2] + b[4]; s->dy = a[4] * b[1] + a[5] * b[3] + b[5];
}

/* the width of a pen of the metafile: never 0 unless it was */
static int pen_len(struct emfplay *e, int w)
{
    return w ? imax(1, tlen(e, w, 0)) : 0;
}

/* a new pen for the metafile's pen w wide: a path's is as wide and as high as the picture is scaled */
static HPEN pen_scaled(struct emfplay *e, HPEN pen, int w)
{
    struct gobj *g = obj_get(pen, O_PEN);
    if (g && w > 0 && w < 0x100000) {
        g->u.pen.fx = imax(1, tlen(e, 16 * w, 0));
        g->u.pen.fy = imax(1, tlen(e, 16 * w, 1));
    }
    return pen;
}

/* FALSE: the record is refused, with an error */
static BOOL emf_play_rec(struct emfplay *e, const u8 *r, u32 size)
{
    HDC dc = e->dc;
    u32 type = rd32(r);
    const u8 *p = r + 8;
    int x, y, x2, y2;
    RECT rc;
#define U(i) rd32(p + 4 * (i))
#define I(i) (rs32(p + 4 * (i)))
    switch (type) {
    case 2: case 3: case 4: case 5: case 6:     /* POLYBEZIER, POLYGON, POLYLINE, ...TO */
    case 85: case 86: case 87: case 88: case 89: {
        int small = type >= 85;
        u32 n = U(4), need = 8 + 20 + n * (small ? 4 : 8);
        if (need > size)
            break;
        POINT *pt = tpoints(e, p + 20, n, small);
        if (!pt)
            break;
        switch (small ? type - 83 : type) {
        case 2: PolyBezier(dc, pt, n); break;
        case 3: Polygon(dc, pt, (int)n); break;
        case 4: Polyline(dc, pt, (int)n); break;
        case 5: PolyBezierTo(dc, pt, n); break;
        case 6: PolylineTo(dc, pt, n); break;
        }
        mem_free(pt);
        break;
    }
    case 7: case 8: case 90: case 91: {         /* POLYPOLYLINE, POLYPOLYGON (16) */
        int small = type >= 90;
        u32 np = U(4), total = U(5);
        if (8 + 24 + np * 4 + total * (small ? 4 : 8) > size)
            break;
        INT *cnt = mem_alloc_raw((np ? np : 1) * sizeof *cnt);
        POINT *pt = tpoints(e, p + 24 + np * 4, total, small);
        if (cnt && pt) {
            for (u32 i = 0; i < np; i++)
                cnt[i] = I(6 + i);
            if (type == 8 || type == 91)
                PolyPolygon(dc, pt, cnt, (int)np);
            else
                PolyPolyline(dc, pt, (const DWORD *)cnt, np);
        }
        mem_free(cnt);
        mem_free(pt);
        break;
    }
    case 56: case 92: {                         /* POLYDRAW (16) */
        int small = type == 92;
        u32 n = U(4);
        if (8 + 20 + n * (small ? 5 : 9) > size)
            break;
        POINT *pt = tpoints(e, p + 20, n, small);
        if (pt)
            gdi_polydraw(dc, pt, p + 20 + n * (small ? 4 : 8), (int)n);
        mem_free(pt);
        break;
    }
    case 9: e->st.wex = I(0); e->st.wey = I(1); map_defaults(e); break;
    case 10: e->st.wox = I(0); e->st.woy = I(1); break;
    case 11: if (e->st.mode == MM_ISOTROPIC || e->st.mode == MM_ANISOTROPIC) { e->st.vex = I(0); e->st.vey = I(1); } break;
    case 12: e->st.vox = I(0); e->st.voy = I(1); break;
    case 31:                                    /* SCALEVIEWPORTEXTEX */
        if (I(1) && I(3)) { e->st.vex = e->st.vex * I(0) / I(1); e->st.vey = e->st.vey * I(2) / I(3); }
        break;
    case 32:
        if (I(1) && I(3)) { e->st.wex = e->st.wex * I(0) / I(1); e->st.wey = e->st.wey * I(2) / I(3); }
        break;
    case 15: tpt(e, I(0), I(1), &x, &y); SetPixelV(dc, x, y, U(2)); break;
    case 16: SetMapperFlags(dc, U(0)); break;
    case 17: set_mode(e, I(0)); break;
    case 18: SetBkMode(dc, I(0)); break;
    case 19: SetPolyFillMode(dc, I(0)); break;
    case 20: SetROP2(dc, I(0)); break;
    case 21: SetStretchBltMode(dc, I(0)); break;
    case 22: SetTextAlign(dc, U(0)); break;
    case 24: SetTextColor(dc, U(0)); break;
    case 25: SetBkColor(dc, U(0)); break;
    case 26: OffsetClipRgn(dc, tlen(e, I(0), 0), tlen(e, I(1), 1)); break;
    case 27: tpt(e, I(0), I(1), &x, &y); MoveToEx(dc, x, y, NULL); break;
    case 54: tpt(e, I(0), I(1), &x, &y); LineTo(dc, x, y); break;
    case 28: SetMetaRgn(dc); break;
    case 29: case 30:
        trect(e, p, &rc);
        rc_order(&rc);
        if (type == 30)
            IntersectClipRect(dc, rc.left, rc.top, rc.right, rc.bottom);
        else
            ExcludeClipRect(dc, rc.left, rc.top, rc.right, rc.bottom);
        break;
    case 33:
        if (e->depth < 32)
            e->stack[e->depth++] = e->st;
        SaveDC(dc);
        break;
    case 34: {
        int n = I(0);
        if (n < 0 && -n <= e->depth) {
            e->depth += n;
            e->st = e->stack[e->depth];
            RestoreDC(dc, n);
        }
        break;
    }
    case 35:                                    /* SETWORLDTRANSFORM */
    case 36: {                                  /* MODIFYWORLDTRANSFORM */
        float f[6];
        memcpy(f, p, 24);
        const u32 mode = type == 35 ? 4 : U(6);
        const struct emfstate s = e->st;
        const double a[6] = { f[0], f[1], f[2], f[3], f[4], f[5] }, b[6] = { s.m11, s.m12, s.m21, s.m22, s.dx, s.dy };
        static const double one[6] = { 1, 0, 0, 1, 0, 0 };
        if (mode == 1)                          /* MWT_IDENTITY */
            transform(&e->st, one, one);
        else if (mode == 2)                     /* MWT_LEFTMULTIPLY: new = a * old */
            transform(&e->st, a, b);
        else if (mode == 3)                     /* MWT_RIGHTMULTIPLY: new = old * a */
            transform(&e->st, b, a);
        else
            transform(&e->st, a, one);
        break;
    }
    case 37: {
        HGDIOBJ o = emf_obj(e, U(0));
        if (o)
            SelectObject(dc, o);
        break;
    }
    case 38: {                                  /* CREATEPEN */
        HPEN pen = pen_scaled(e, CreatePen(I(1), pen_len(e, I(2)), U(4)), I(2));
        struct gobj *g = obj_get(pen, O_PEN);
        if (g)
            g->u.pen.wy = pen_len(e, I(3));     /* a geometric pen's, for GetObject */
        emf_set(e, U(0), pen);
        break;
    }
    case 95: {                                  /* EXTCREATEPEN: elp after offsets */
        if (size < 8 + 20 + 20)
            break;
        const u8 *elp = p + 20;
        u32 style = rd32(elp);
        if ((style & PS_STYLE_MASK) >= PS_USERSTYLE)
            style &= ~PS_STYLE_MASK;            /* ExtCreatePen has none of these: a solid line */
        LOGBRUSH lb = { BS_SOLID, rd32(elp + 12), 0 };
        emf_set(e, U(0), pen_scaled(e, ExtCreatePen(style, (DWORD)pen_len(e, rs32(elp + 4)), &lb, 0, NULL), rs32(elp + 4)));
        break;
    }
    case 58: {                                  /* SETMITERLIMIT: a FLOAT */
        if (size < 12)
            break;
        float limit;
        memcpy(&limit, p, 4);
        SetMiterLimit(dc, limit, NULL);
        if (!(limit >= 1)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        break;
    }
    case 39: {
        LOGBRUSH lb = { U(1), U(2), (ULONG_PTR)U(3) };
        emf_set(e, U(0), CreateBrushIndirect(&lb));
        break;
    }
    case 93: case 94: {                         /* CREATEMONOBRUSH, CREATEDIBPATTERNBRUSHPT */
        u32 offb = U(2), cbb = U(3), offbits = U(4), cbbits = U(5);
        if (offb + cbb > size || offbits + cbbits > size)
            break;
        u8 *pk = mem_alloc_raw(cbb + cbbits + 1);
        if (!pk)
            break;
        memcpy(pk, r + offb, cbb);
        memcpy(pk + cbb, r + offbits, cbbits);
        emf_set(e, U(0), CreateDIBPatternBrushPt(pk, U(1)));
        mem_free(pk);
        break;
    }
    case 82: {                                  /* EXTCREATEFONTINDIRECTW */
        if (size < 8 + 4 + 92)
            break;
        const u8 *lw = p + 4;
        LOGFONTA lf;
        memset(&lf, 0, sizeof lf);
        memcpy(&lf, lw, 28);
        struct dc *d = dc_get(dc);
        if (d && d->mf) {                       /* emf_text_on */
            int sh = lf.lfHeight < 0 ? -1 : 1;
            lf.lfHeight = sh * tlen(e, lf.lfHeight, 1);
            lf.lfWidth = tlen(e, lf.lfWidth, 0);
        }
        WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)(lw + 28), 32, lf.lfFaceName, 32, NULL, NULL);
        lf.lfFaceName[31] = 0;
        emf_set(e, U(0), CreateFontIndirectA(&lf));
        break;
    }
    case 40: emf_set(e, U(0), NULL); break;
    case 49: {                                  /* CREATEPALETTE */
        if (size >= 16)
            emf_set(e, U(0), CreatePalette((const LOGPALETTE *)(p + 4)));
        break;
    }
    case 48: {
        HGDIOBJ o = emf_obj(e, U(0));
        if (o)
            SelectPalette(dc, o, TRUE);
        break;
    }
    case 50: {
        HGDIOBJ o = emf_obj(e, U(0));
        if (o && size >= 20)
            SetPaletteEntries(o, U(1), U(2), (const PALETTEENTRY *)(p + 12));
        break;
    }
    case 52: RealizePalette(dc); break;
    case 42: case 43: trect(e, p, &rc);
        if (type == 42)
            Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
        else
            Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
        break;
    case 44:
        trect(e, p, &rc);
        RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, tlen(e, I(4), 0), tlen(e, I(5), 1));
        break;
    case 45: case 46: case 47: case 55: {       /* ARC, CHORD, PIE, ARCTO */
        trect(e, p, &rc);
        tpt(e, I(4), I(5), &x, &y);
        tpt(e, I(6), I(7), &x2, &y2);
        if (flipped(e)) {
            int q = x; x = x2; x2 = q;
            q = y; y = y2; y2 = q;
        }
        if (type == 45) Arc(dc, rc.left, rc.top, rc.right, rc.bottom, x, y, x2, y2);
        else if (type == 46) Chord(dc, rc.left, rc.top, rc.right, rc.bottom, x, y, x2, y2);
        else if (type == 47) Pie(dc, rc.left, rc.top, rc.right, rc.bottom, x, y, x2, y2);
        else gdi_arcto(dc, rc.left, rc.top, rc.right, rc.bottom, x, y, x2, y2);
        break;
    }
    case 41: {                                  /* ANGLEARC: as an arc from the current point */
        tpt(e, I(0), I(1), &x, &y);
        int rad = tlen(e, I(2), 0);
        float a0, sw;
        memcpy(&a0, p + 12, 4);
        memcpy(&sw, p + 16, 4);
        gdi_anglearc(dc, x, y, (DWORD)rad, a0, sw);
        break;
    }
    case 53: tpt(e, I(0), I(1), &x, &y); ExtFloodFill(dc, x, y, U(2), U(3)); break;
    case 57: SetArcDirection(dc, flipped(e) ? (I(0) == AD_CLOCKWISE ? AD_COUNTERCLOCKWISE : AD_CLOCKWISE) : I(0)); break;
    case 59: BeginPath(dc); break;
    case 60: EndPath(dc); break;
    case 61: CloseFigure(dc); break;
    case 62: FillPath(dc); break;
    case 63: StrokeAndFillPath(dc); break;
    case 64: StrokePath(dc); break;
    case 65: FlattenPath(dc); break;
    case 66: WidenPath(dc); break;
    case 67: SelectClipPath(dc, I(0)); break;
    case 68: AbortPath(dc); break;
    case 71: case 72: case 73: case 74: {       /* FILLRGN, FRAMERGN, INVERTRGN, PAINTRGN */
        u32 cb = U(4), off = type == 71 ? 28 : type == 72 ? 36 : 20;
        if (off + cb > size)
            break;
        HRGN g = rgn_from(e, r + off, cb, 0);
        HGDIOBJ b = type <= 72 ? emf_obj(e, U(5)) : NULL;
        if (type == 71 && b)
            FillRgn(dc, g, b);
        else if (type == 72 && b)
            FrameRgn(dc, g, b, tlen(e, I(6), 0), tlen(e, I(7), 1));
        else if (type == 73)
            InvertRgn(dc, g);
        else if (type == 74)
            PaintRgn(dc, g);
        DeleteObject(g);
        break;
    }
    case 75: {                                  /* EXTSELECTCLIPRGN */
        u32 cb = U(0);
        int mode = I(1);
        if (16 + cb > size)
            break;
        if (!cb) {
            if (mode == RGN_COPY)
                SelectClipRgn(dc, NULL);
            break;
        }
        HRGN g = rgn_from(e, r + 16, cb, 1);
        ExtSelectClipRgn(dc, g, mode);
        DeleteObject(g);
        break;
    }
    case 76: case 77: {                         /* BITBLT, STRETCHBLT */
        const int stretch = type == 77, to[4] = { I(4), I(5), I(6), I(7) };
        emf_dib(e, r, size, to, I(9), I(10), stretch ? I(23) : I(6), stretch ? I(24) : I(7), p + 4 * 19, U(18), U(8));
        break;
    }
    case 81: {                                  /* STRETCHDIBITS */
        const int to[4] = { I(4), I(5), I(16), I(17) };
        if (U(11))
            emf_dib(e, r, size, to, I(6), I(7), I(8), I(9), p + 4 * 10, U(14), U(15));
        break;
    }
    case 80: {                                  /* SETDIBITSTODEVICE */
        const int to[4] = { I(4), I(5), I(8), I(9) };
        if (U(11))
            emf_dib(e, r, size, to, I(6), I(7) - I(15), I(8), I(9), p + 4 * 10, U(14), SRCCOPY);
        break;
    }
    case 83: case 84:                           /* EXTTEXTOUTA, EXTTEXTOUTW */
        if (size >= 76)
            emf_text(e, r, size, p + 28, type == 84);
        break;
    case 96: case 97: {                         /* POLYTEXTOUTA, POLYTEXTOUTW */
        u32 n = U(7);
        for (u32 i = 0; i < n && 8 + 32 + (i + 1) * 40 <= size; i++)
            emf_text(e, r, size, p + 32 + i * 40, type == 97);
        break;
    }
    default: break;             /* header, EOF, SETBRUSHORGEX (the target's own), GDICOMMENT */
    }
#undef U
#undef I
    return TRUE;
}

static struct emfplay *player_of(HANDLETABLE *ht)
{
    for (struct emfplay *e = players; e; e = e->next)
        if (e->ht == ht)
            return e;
    return NULL;
}

EXPORT BOOL WINAPI PlayEnhMetaFileRecord(HDC dc, LPHANDLETABLE ht, const ENHMETARECORD *r, UINT nh)
{
    struct emfplay *e = player_of(ht);
    if (!e || !r || r->nSize < 8)
        return FALSE;
    (void)dc;
    (void)nh;
    return emf_play_rec(e, (const u8 *)r, r->nSize);
}

/* the metafile's device units per mm, from its header */
static void emf_ppm(const u8 *b, double *x, double *y)
{
    const int mmx = rs32(b + 80), mmy = rs32(b + 84);
    *x = mmx > 0 ? (double)rs32(b + 72) / mmx : 96 / 25.4;
    *y = mmy > 0 ? (double)rs32(b + 76) / mmy : 96 / 25.4;
}

EXPORT BOOL WINAPI EnumEnhMetaFile(HDC dc, HENHMETAFILE h, ENHMFENUMPROC proc, LPVOID data, const RECT *rect)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m || !proc)
        return FALSE;
    const u8 *b = m->bits;
    struct emfplay *e = mem_alloc(sizeof *e);
    if (!e)
        return FALSE;
    e->nh = rd16(b + 56);
    if (!e->nh)
        e->nh = 1;
    e->ht = mem_alloc(e->nh * sizeof(HGDIOBJ));
    if (!e->ht) {
        mem_free(e);
        return FALSE;
    }
    e->dc = dc;
    /* from the frame (.01 mm) in the metafile's device units to rect */
    emf_ppm(b, &e->ppmx, &e->ppmy);
    double fl = rs32(b + 24) * e->ppmx / 100, ft = rs32(b + 28) * e->ppmy / 100;
    double fr = rs32(b + 32) * e->ppmx / 100, fb = rs32(b + 36) * e->ppmy / 100;
    if (fr <= fl || fb <= ft) {             /* no frame: the bounds */
        fl = rs32(b + 8);
        ft = rs32(b + 12);
        fr = rs32(b + 16) + 1;
        fb = rs32(b + 20) + 1;
    }
    e->fx = fl;
    e->fy = ft;
    if (rect) {
        e->rx = rect->left;
        e->ry = rect->top;
        e->kx = fr > fl ? (rect->right - rect->left) / (fr - fl) : 1;
        e->ky = fb > ft ? (rect->bottom - rect->top) / (fb - ft) : 1;
    } else {
        e->rx = fl;
        e->ry = ft;
        e->kx = e->ky = 1;
    }
    e->st.mode = MM_TEXT;
    e->st.wex = e->st.wey = e->st.vex = e->st.vey = 1;
    e->st.m11 = e->st.m22 = 1;
    e->next = players;
    players = e;
    int saved = SaveDC(dc);
    /* the defaults an EMF starts from */
    SelectObject(dc, GetStockObject(BLACK_PEN));
    SelectObject(dc, GetStockObject(WHITE_BRUSH));
    SelectObject(dc, GetStockObject(SYSTEM_FONT));
    SetBkColor(dc, RGB(255, 255, 255));
    SetTextColor(dc, 0);
    SetBkMode(dc, OPAQUE);
    SetROP2(dc, R2_COPYPEN);
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    SetPolyFillMode(dc, ALTERNATE);
    SetArcDirection(dc, AD_COUNTERCLOCKWISE);
    FLOAT limit;
    if (GetMiterLimit(dc, &limit) && limit != 10)
        SetMiterLimit(dc, 10, NULL);
    BOOL ok = TRUE;
    for (u32 at = 0; at + 8 <= m->len;) {
        u32 size = rd32(b + at + 4);
        if (size < 8 || at + size > m->len)
            break;
        if (!proc(dc, e->ht, (const ENHMETARECORD *)(b + at), (int)e->nh, (LPARAM)data)) {
            ok = FALSE;
            break;
        }
        if (rd32(b + at) == 14)
            break;
        at += size;
    }
    RestoreDC(dc, saved);
    LIST_DROP(players, e);
    for (UINT i = 1; i < e->nh; i++)
        if (e->ht->objectHandle[i])
            DeleteObject(e->ht->objectHandle[i]);
    mem_free(e->ht);
    mem_free(e);
    return ok;
}

/* a refused record does not end the picture, but PlayEnhMetaFile tells */
static int CALLBACK play_emf_rec(HDC dc, HANDLETABLE *ht, const ENHMETARECORD *r, int n, LPARAM lp)
{
    if (!PlayEnhMetaFileRecord(dc, ht, r, (UINT)n))
        *(BOOL *)lp = FALSE;
    return TRUE;
}

EXPORT BOOL WINAPI PlayEnhMetaFile(HDC dc, HENHMETAFILE h, const RECT *rect)
{
    BOOL ok = TRUE;
    return EnumEnhMetaFile(dc, h, play_emf_rec, &ok, rect) && ok;
}

/* ------------------------------------------------- converting formats */

/* GetWinMetaFileBits: the EMF played into a WMF recorder in MM_ANISOTROPIC
 * with the frame's size in the target's mapping mode units */
EXPORT UINT WINAPI GetWinMetaFileBits(HENHMETAFILE h, UINT n, LPBYTE b, INT mode, HDC ref)
{
    struct mfdata *m = mf_data(h, 0);
    if (!m)
        return 0;
    HDC rec = CreateMetaFileA(NULL);
    if (!rec)
        return 0;
    const u8 *hb = m->bits;
    double ppmx, ppmy;
    emf_ppm(hb, &ppmx, &ppmy);
    int w = (int)((rs32(hb + 32) - rs32(hb + 24)) * ppmx / 100 + 0.5);
    int ht = (int)((rs32(hb + 36) - rs32(hb + 28)) * ppmy / 100 + 0.5);
    if (w <= 0 || ht <= 0) {
        w = rs32(hb + 16) - rs32(hb + 8) + 1;
        ht = rs32(hb + 20) - rs32(hb + 12) + 1;
    }
    SetMapMode(rec, MM_ANISOTROPIC);
    SetWindowOrgEx(rec, 0, 0, NULL);
    SetWindowExtEx(rec, w, ht, NULL);
    (void)mode;
    (void)ref;
    RECT r = { 0, 0, w, ht };
    PlayEnhMetaFile(rec, h, &r);
    HMETAFILE wm = CloseMetaFile(rec);
    if (!wm)
        return 0;
    UINT need = GetMetaFileBitsEx(wm, 0, NULL), got = 0;
    if (!b)
        got = need;
    else if (n >= need)
        got = GetMetaFileBitsEx(wm, n, b);
    DeleteMetaFile(wm);
    return got;
}

/* SetWinMetaFileBits: the WMF played into an EMF recorder; its size from
 * METAFILEPICT (MM_ANISOTROPIC/ISOTROPIC: .01 mm); without one the
 * picture is scaled to fill the reference device's surface */
EXPORT HENHMETAFILE WINAPI SetWinMetaFileBits(UINT n, const BYTE *b, HDC ref, const METAFILEPICT *mp)
{
    HMETAFILE wm = SetMetaFileBitsEx(n, b);
    if (!wm)
        return NULL;
    RECT frame, *pf = NULL;
    if (mp && mp->xExt > 0 && mp->yExt > 0 && (mp->mm == MM_ANISOTROPIC || mp->mm == MM_ISOTROPIC)) {
        rc_set(&frame, 0, 0, mp->xExt, mp->yExt);
        pf = &frame;
    }
    HDC rec = CreateEnhMetaFileA(ref, NULL, pf, NULL);
    if (!rec) {
        DeleteMetaFile(wm);
        return NULL;
    }
    if (pf) {
        int pxw = GetDeviceCaps(rec, HORZRES), mmw = GetDeviceCaps(rec, HORZSIZE);
        int pxh = GetDeviceCaps(rec, VERTRES), mmh = GetDeviceCaps(rec, VERTSIZE);
        SetMapMode(rec, MM_ANISOTROPIC);
        SetViewportExtEx(rec, mp->xExt * pxw / (mmw * 100), mp->yExt * pxh / (mmh * 100), NULL);
    } else if (mp && mp->mm && mp->mm != MM_ANISOTROPIC && mp->mm != MM_ISOTROPIC) {
        SetMapMode(rec, mp->mm);
    } else {                                    /* no size: the picture fills the device surface */
        SetMapMode(rec, MM_ANISOTROPIC);
        SetViewportExtEx(rec, GetDeviceCaps(rec, HORZRES), GetDeviceCaps(rec, VERTRES), NULL);
    }
    PlayMetaFile(rec, wm);
    DeleteMetaFile(wm);
    return CloseEnhMetaFile(rec);
}
