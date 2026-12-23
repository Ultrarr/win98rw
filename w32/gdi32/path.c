/* GDI32 for win98rw: paths and Bezier curves.
 *
 * Between BeginPath and EndPath the line and polygon functions add figures
 * to the DC's path instead of drawing. The path is kept in 1/16 of a
 * device pixel, relative to the DC's origin, so a later change of mapping
 * mode does not move it; curves stay curves until something needs lines.
 * What the calls answer, how curves are flattened and how a wide pen is
 * outlined (widen.c) follow Windows 98 SE, measured with PATHPRB
 * (docs/cleanroom/paths.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* a device coordinate in a path, and back to the nearest pixel */
static int fine(int v) { return imax(-0x7FFFFFF, imin(0x7FFFFFF, v)) * 16; }
static int pixel(int v) { return (v + 8) >> 4; }

/* ----------------------------------------------------- a path's points */

static struct gpath *gpath_new(void) { return mem_alloc(sizeof(struct gpath)); }

static void gpath_free(struct gpath *g)
{
    if (g) {
        mem_free(g->p);
        mem_free(g->t);
        mem_free(g);
    }
}

static int gpath_room(struct gpath *g, int cap)
{
    POINT *p = mem_alloc_raw((unsigned)cap * sizeof *p);
    BYTE *t = mem_alloc_raw((unsigned)cap);
    if (!p || !t) {
        mem_free(p);
        mem_free(t);
        return 0;
    }
    if (g->n) {
        memcpy(p, g->p, (unsigned)g->n * sizeof *p);
        memcpy(t, g->t, (unsigned)g->n);
    }
    mem_free(g->p);
    mem_free(g->t);
    g->p = p;
    g->t = t;
    g->cap = cap;
    return 1;
}

int gpath_put(struct gpath *g, int x, int y, BYTE t)
{
    if (g->n == g->cap && !gpath_room(g, g->cap ? g->cap * 2 : 64))
        return 0;
    g->p[g->n].x = x;
    g->p[g->n].y = y;
    g->t[g->n++] = t;
    return 1;
}

/* where the figure that starts at point i ends (the next one's start) */
static int figure_end(const struct gpath *g, int i)
{
    for (i++; i < g->n && g->t[i] != PT_MOVETO; i++)
        ;
    return i;
}

/* -------------------------------------------------------------- Beziers */

static double farther(double a, double b)
{
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    return a > b ? a : b;
}

/* The curve with the points x, y as lines, without its first point: halved
 * until neither of its ends bends by more than 2/3 of a pixel. */
static int curve_lines(struct gpath *g, const double *x, const double *y, BYTE close, int depth)
{
    double bend = farther(farther(x[0] - 2 * x[1] + x[2], y[0] - 2 * y[1] + y[2]),
                          farther(x[1] - 2 * x[2] + x[3], y[1] - 2 * y[2] + y[3]));
    if (depth >= 10 || bend <= 32.0 / 3) {
        int ex = (int)(x[3] + 0.5), ey = (int)(y[3] + 0.5);
        return gpath_put(g, ex - (x[3] + 0.5 < ex), ey - (y[3] + 0.5 < ey), PT_LINETO | close);
    }
    double lx_[4], ly_[4], rx[4], ry[4];
    for (int k = 0; k < 2; k++) {
        const double *v = k ? y : x;
        double *l = k ? ly_ : lx_, *r = k ? ry : rx, m = (v[1] + v[2]) / 2;
        l[0] = v[0];
        l[1] = (v[0] + v[1]) / 2;
        l[2] = (l[1] + m) / 2;
        r[3] = v[3];
        r[2] = (v[2] + v[3]) / 2;
        r[1] = (r[2] + m) / 2;
        l[3] = r[0] = (l[2] + r[1]) / 2;
    }
    return curve_lines(g, lx_, ly_, 0, depth + 1) && curve_lines(g, rx, ry, close, depth + 1);
}

/* the path with lines for its curves; NULL: out of memory */
static struct gpath *flattened(const struct gpath *g)
{
    struct gpath *f = gpath_new();
    int ok = f != NULL;
    for (int i = 0; ok && i < g->n; i++) {
        if ((g->t[i] & ~PT_CLOSEFIGURE) != PT_BEZIERTO) {
            ok = gpath_put(f, g->p[i].x, g->p[i].y, g->t[i]);
            continue;
        }
        double x[4], y[4];
        for (int k = 0; k < 4; k++) {
            x[k] = g->p[i - 1 + k].x;
            y[k] = g->p[i - 1 + k].y;
        }
        i += 2;
        ok = curve_lines(f, x, y, g->t[i] & PT_CLOSEFIGURE, 0);
    }
    if (ok)
        return f;
    gpath_free(f);
    return NULL;
}

static int has_curves(const struct gpath *g)
{
    for (int i = 0; i < g->n; i++)
        if ((g->t[i] & ~PT_CLOSEFIGURE) == PT_BEZIERTO)
            return 1;
    return 0;
}

/* the path as whole pixels, (ox, oy) off, and the points of each figure:
 * one block to free. half: 8 rounds halves up, 7 down */
static POINT *polygons(const struct gpath *g, int half, int ox, int oy, INT **counts, int *n)
{
    POINT *p = mem_alloc_raw((unsigned)(g->n + 1) * (sizeof *p + sizeof **counts));
    if (!p)
        return NULL;
    *counts = (INT *)(p + g->n);
    *n = 0;
    for (int i = 0, end; i < g->n; i = end) {
        end = figure_end(g, i);
        (*counts)[(*n)++] = end - i;
    }
    for (int i = 0; i < g->n; i++) {
        p[i].x = ((g->p[i].x + half) >> 4) + ox;
        p[i].y = ((g->p[i].y + half) >> 4) + oy;
    }
    return p;
}

/* ----------------------------------------------- adding to the DC's path */

void path_free(struct dc *d)
{
    gpath_free(d->path);
    d->path = NULL;
    d->path_open = 0;
}

/* for SaveDC; 0: out of memory */
int path_copy(struct dc *to, const struct dc *from)
{
    const struct gpath *g = from->path;
    to->path_open = from->path_open;
    to->path = NULL;
    if (!g)
        return 1;
    struct gpath *c = gpath_new();
    if (!c || (g->n && !gpath_room(c, g->n))) {
        mem_free(c);
        return 0;
    }
    if (g->n) {
        memcpy(c->p, g->p, (unsigned)g->n * sizeof *c->p);
        memcpy(c->t, g->t, (unsigned)g->n);
    }
    c->n = g->n;
    to->path = c;
    return 1;
}

static int path_put(struct dc *d, POINT p, BYTE t)
{
    return gpath_put(d->path, fine(lpx(d, p.x)), fine(lpy(d, p.y)), t);
}

/* a figure of lines, a line from the current position starts another one */
int path_add(struct dc *d, const POINT *p, int n, int close)
{
    for (int i = 0; i < n; i++)
        if (!path_put(d, p[i], (i ? PT_LINETO : PT_MOVETO) | (close && i == n - 1 ? PT_CLOSEFIGURE : 0)))
            return 0;
    d->path_open = 2;
    return 1;
}

/* the last figure's first point once more, at its closed end */
int path_again(struct dc *d)
{
    struct gpath *g = d->path;
    int i = g->n - 1;
    BYTE t = g->t[i];
    while (g->t[i] != PT_MOVETO)
        i--;
    g->t[g->n - 1] &= (BYTE)~PT_CLOSEFIGURE;
    return gpath_put(g, g->p[i].x, g->p[i].y, t);
}

/* before a line or curve from the current position: a figure starts there
 * if none is open */
static int path_start(struct dc *d)
{
    struct gpath *g = d->path;
    if (g->n && !(g->t[g->n - 1] & PT_CLOSEFIGURE) && d->path_open != 2)
        return 1;
    d->path_open = 1;
    return path_put(d, d->cur, PT_MOVETO);
}

int path_lineto(struct dc *d, int x, int y)
{
    POINT p = { x, y };
    return path_start(d) && path_put(d, p, PT_LINETO);
}

/* the curves from start through p outside a path, drawn as one polyline */
static BOOL draw_curves(struct dc *d, POINT start, const POINT *p, DWORD n, struct turns *t)
{
    struct gpath g = { 0 }, *f;
    int ok = gpath_put(&g, fine(lpx(d, start.x)), fine(lpy(d, start.y)), PT_MOVETO);
    for (DWORD i = 0; ok && i < n; i++)
        ok = gpath_put(&g, fine(lpx(d, p[i].x)), fine(lpy(d, p[i].y)), PT_BEZIERTO);
    f = ok ? flattened(&g) : NULL;
    INT *c;
    int k;
    POINT *q = f ? polygons(f, 7, d->org_x, d->org_y, &c, &k) : NULL;
    if (q)
        stroke_poly(d, q, f->n, 0, t);
    ok = q != NULL;
    mem_free(q);
    gpath_free(f);
    mem_free(g.p);
    mem_free(g.t);
    return ok;
}

EXPORT_TURN BOOL WINAPI PolyBezier(HDC h, const POINT *p, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !p || n < 4 || (n - 1) % 3)
        return FALSE;
    if (d->rec == REC_WMF)
        return FALSE;
    MF(d, mf_poly(d, MFO_POLYBEZIER, p, (int)n));
    if (d->path_open) {
        for (DWORD i = 0; i < n; i++)
            if (!path_put(d, p[i], i ? PT_BEZIERTO : PT_MOVETO))
                return FALSE;
        d->path_open = 2;
        return TRUE;
    }
    struct turns t;
    turns_init(&t, h, d, turn_);
    return draw_curves(d, p[0], p + 1, n - 1, &t);
}

EXPORT_TURN BOOL WINAPI PolyBezierTo(HDC h, const POINT *p, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !p || !n || n % 3)
        return FALSE;
    if (d->rec == REC_WMF)
        return FALSE;
    MF(d, mf_poly(d, MFO_POLYBEZIERTO, p, (int)n));
    POINT from = d->cur, end = p[n - 1];
    if (d->path_open) {
        if (!path_start(d))
            return FALSE;
        for (DWORD i = 0; i < n; i++)
            if (!path_put(d, p[i], PT_BEZIERTO))
                return FALSE;
        d->cur = end;
        return TRUE;
    }
    struct turns t;
    turns_init(&t, h, d, turn_);
    d->cur = end;
    return draw_curves(d, from, p, n, &t);
}

/* ----------------------------------------------------------- the bracket */

/* a Windows metafile has no paths */
static struct dc *path_dc(HDC h)
{
    struct dc *d = dc_get(h);
    return d && d->rec != REC_WMF ? d : NULL;
}

EXPORT BOOL WINAPI BeginPath(HDC h)
{
    struct dc *d = path_dc(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_BEGINPATH);
    path_free(d);
    d->path = gpath_new();
    if (!d->path)
        return FALSE;
    d->path_open = 2;               /* 2: open, the next line starts a figure */
    return TRUE;
}

/* The functions below answer 0 where there is no path in the state they
 * need, and set no error. An enhanced metafile keeps the call all the same. */
EXPORT BOOL WINAPI EndPath(HDC h)
{
    struct dc *d = path_dc(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_ENDPATH);
    if (!d->path_open)
        return FALSE;
    d->path_open = 0;
    return TRUE;
}

EXPORT BOOL WINAPI AbortPath(HDC h)
{
    struct dc *d = path_dc(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_ABORTPATH);
    path_free(d);
    return TRUE;
}

EXPORT BOOL WINAPI CloseFigure(HDC h)
{
    struct dc *d = path_dc(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_CLOSEFIGURE);
    if (!d->path_open)
        return FALSE;
    if (d->path->n) {
        d->path->t[d->path->n - 1] |= PT_CLOSEFIGURE;
        d->path_open = 2;
    }
    return TRUE;
}

/* -------------------------------------------------------- the whole path */

static struct gpath *closed_path(struct dc *d) { return d && !d->path_open ? d->path : NULL; }

/* 0: out of memory; the path stays as it was */
static int flatten(struct dc *d)
{
    if (!has_curves(d->path))
        return 1;
    struct gpath *f = flattened(d->path);
    if (!f)
        return 0;
    gpath_free(d->path);
    d->path = f;
    return 1;
}

/* what a pen w pixels wide covers; close: every figure is closed */
static struct gpath *widened(const struct gpath *g, int w, DWORD ext, int close)
{
    struct gpath *out = gpath_new();
    POINT *p = mem_alloc_raw((unsigned)(g->n + 1) * sizeof *p);
    int ok = out && p;
    if (ok && g->n)
        memcpy(p, g->p, (unsigned)g->n * sizeof *p);
    for (int i = 0, end; ok && i < g->n; i = end) {
        end = figure_end(g, i);
        ok = widen_figure(out, p + i, end - i, close || (g->t[end - 1] & PT_CLOSEFIGURE), w, ext);
    }
    mem_free(p);
    if (ok)
        return out;
    gpath_free(out);
    return NULL;
}

static const struct pen *path_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return o && o->u.pen.style != PS_NULL ? &o->u.pen : NULL;
}

static void stroke(struct dc *d, int close)
{
    const struct pen *pen = path_pen(d);
    struct gpath *g = d->path;
    int w = pen ? pen_width(d, pen) : 0, k;
    INT *c;
    if (w > 1) {
        /* all as one area, whatever the DC's fill mode */
        struct gpath *wide = widened(g, w, pen->ext, close);
        POINT *p = wide ? polygons(wide, 8, d->org_x, d->org_y, &c, &k) : NULL;
        if (p && k) {
            struct brush_fill ink = { 0 };
            ink.solid = dc_color(d, pen->color);
            gdi_begin(d);
            fill98(d, p, c, k, WINDING, &ink, NULL, NULL);
        }
        mem_free(p);
        gpath_free(wide);
    } else if (w) {
        POINT *p = polygons(g, 8, d->org_x, d->org_y, &c, &k);
        for (int i = 0, at = 0; p && i < k; at += c[i], i++)
            stroke_poly(d, p + at, c[i], close || (g->t[at + c[i] - 1] & PT_CLOSEFIGURE), NULL);
        mem_free(p);
    }
}

static void fill(struct dc *d)
{
    INT *c;
    int k;
    POINT *p = polygons(d->path, 8, d->org_x, d->org_y, &c, &k);
    if (p && k) {
        gdi_begin(d);
        fill_polys(d, p, c, k, NULL);
    }
    mem_free(p);
}

/* what: 1 the brush, 2 the pen. The path is used up. */
static BOOL draw_path(HDC h, int op, int what)
{
    struct dc *d = dc_get(h);
    if (!closed_path(d))
        return FALSE;
    MF0(d, op);
    BOOL ok = flatten(d);
    if (ok && (what & 1))
        fill(d);
    if (ok && (what & 2))
        stroke(d, what & 1);
    path_free(d);
    return ok;
}

EXPORT_TURN BOOL WINAPI StrokePath(HDC h) { GDI_TURN; return draw_path(h, MFO_STROKEPATH, 2); }
EXPORT_TURN BOOL WINAPI FillPath(HDC h) { GDI_TURN; return draw_path(h, MFO_FILLPATH, 1); }
EXPORT_TURN BOOL WINAPI StrokeAndFillPath(HDC h) { GDI_TURN; return draw_path(h, MFO_STROKEANDFILLPATH, 3); }

EXPORT BOOL WINAPI FlattenPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_FLATTENPATH);
    if (!closed_path(d))
        return FALSE;
    return flatten(d);
}

/* The area the pen covers as the new path. A cosmetic pen has none. */
static BOOL widen_path(struct dc *d)
{
    if (!closed_path(d))
        return FALSE;
    const struct pen *pen = path_pen(d);
    if (!d->path->n)
        return TRUE;
    if (!pen || !pen->width)
        return FALSE;
    struct gpath *w = flatten(d) ? widened(d->path, pen_width(d, pen), pen->ext, 0) : NULL;
    if (!w)
        return FALSE;
    gpath_free(d->path);
    d->path = w;
    return TRUE;
}
EXPORT BOOL WINAPI WidenPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_WIDENPATH);
    BOOL ok = widen_path(d);
    if (!ok)
        MF0(d, MFO_ABORTPATH);          /* so does Windows 98, where the path stays */
    return ok;
}

EXPORT int WINAPI GetPath(HDC h, POINT *p, BYTE *t, int n)
{
    struct dc *d = dc_get(h);
    struct gpath *g = closed_path(d);
    if (g && !g->n && n)
        return -1;
    if (!g || (n && n < g->n)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    for (int i = 0; n && i < g->n; i++) {
        p[i].x = dpx(d, pixel(g->p[i].x));  /* in logical units */
        p[i].y = dpy(d, pixel(g->p[i].y));
        t[i] = g->t[i];
    }
    return g->n;
}

/* the region of the closed path, in device units; the path is used up */
EXPORT HRGN WINAPI PathToRegion(HDC h)
{
    struct dc *d = dc_get(h);
    if (!closed_path(d))
        return NULL;
    INT *c;
    int k;
    POINT *p = flatten(d) ? polygons(d->path, 8, 0, 0, &c, &k) : NULL;
    HRGN r = p && k ? CreatePolyPolygonRgn(p, c, k, d->polyfill) : NULL;
    mem_free(p);
    path_free(d);
    return r;
}

EXPORT BOOL WINAPI SelectClipPath(HDC h, int mode)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (mode < RGN_AND || mode > RGN_COPY)
        return FALSE;
    if (d->mf) {
        mf_op(d, MFO_SELECTCLIPPATH, mode, 0, 0, 0, 0, 0, 0, 0);
        return MF_QUIET(d, BOOL, SelectClipPath(h, mode));
    }
    HRGN r = PathToRegion(h);
    if (!r)
        return FALSE;
    int k = ExtSelectClipRgn(h, r, mode);
    DeleteObject(r);
    return k;
}
