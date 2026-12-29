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

static void gpath_drop(struct gpath *g)
{
    if (!g->lent)
        mem_free(g->p);                 /* t is behind it */
}

static void gpath_free(struct gpath *g)
{
    if (g) {
        gpath_drop(g);
        mem_free(g);
    }
}

/* a path on the stack with room for n points in p and t */
static struct gpath gpath_on(POINT *p, BYTE *t, int n)
{
    struct gpath g = { 0, n, 1, p, t };
    return g;
}

static int gpath_room(struct gpath *g, int cap)
{
    POINT *p = mem_alloc_raw((unsigned)cap * (sizeof *p + sizeof(BYTE)));
    if (!p)
        return 0;
    BYTE *t = (BYTE *)(p + cap);
    if (g->n) {
        memcpy(p, g->p, (unsigned)g->n * sizeof *p);
        memcpy(t, g->t, (unsigned)g->n);
    }
    gpath_drop(g);
    g->lent = 0;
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

/* The curve through p[0] to p[3] as curve_lines makes it, for the usual
 * sizes: in whole numbers of 1/2^shift, which halving leaves exact. Its
 * lines are walked from the start instead of halving down to each. With
 * steps of h along the curve a line needs its bend a at the start (the
 * second difference of its four points), which grows by the same g from
 * line to line, and w, the way to its end, which grows by 6 times the next
 * bend. ax and gx hold 6 times both. A line of twice or half the length
 * has 4 times or a fourth of the bend. The bend is a straight function of
 * the place on the curve, so a part that is flat enough has only parts
 * that are, and the longest one that starts at a place is what halving
 * finds there.
 * o: NULL: the points go to the path as they are; else in whole pixels, a
 * half down, o off. -1: too large, 0: out of memory. */
static int curve_small(struct gpath *g, const POINT *p, BYTE close, const POINT *o)
{
    int depth = 0, x0 = p[0].x, y0 = p[0].y, big = 0;
    for (int i = 1; i < 4; i++)
        big |= iabs(p[i].x - x0) | iabs(p[i].y - y0);
    if (big >= 0x8000)
        return -1;
    int ax = x0 - 2 * p[1].x + p[2].x, ay = y0 - 2 * p[1].y + p[2].y;
    int bx = p[1].x - 2 * p[2].x + p[3].x, by = p[1].y - 2 * p[2].y + p[3].y;
    int bend = imax(imax(iabs(ax), iabs(ay)), imax(iabs(bx), iabs(by)));
    for (int b = 3 * bend; b > 32; b = (b + 3) >> 2)
        depth++;
    int shift = 3 * depth;
    /* the largest sums: 6 times a bend, twice a coordinate */
    if (depth > 7 || imax(6 * bend, 2 * big + 32) > 0x7FFFFFFF >> shift)
        return -1;
    if (g->cap - g->n < 1 << depth && !gpath_room(g, imax(g->cap ? g->cap * 2 : 64, g->n + (1 << depth))))
        return 0;
    const int most = (32 << shift) / 3 * 6, fourth = most >> 2, end = 1 << depth;
    int wx = (p[3].x - x0) * (1 << shift), wy = (p[3].y - y0) * (1 << shift), step = end, gx, gy;
    if (depth) {                        /* never flat as a whole, where g may be too large: its first half */
        int k = 1 << (shift - 3);
        wx = (wx - 6 * (ax + bx) * k) >> 1;
        wy = (wy - 6 * (ay + by) * k) >> 1;
        gx = 6 * (bx - ax) * k;
        gy = 6 * (by - ay) * k;
        ax *= 12 * k;
        ay *= 12 * k;
        step >>= 1;
    } else {
        gx = 6 * (bx - ax);
        gy = 6 * (by - ay);
        ax *= 6;
        ay *= 6;
    }
    int x = 1 << shift >> 1, y = x, down = shift;
    if (o) {
        x += ((x0 & 15) + 7) << shift;
        y += ((y0 & 15) + 7) << shift;
        x0 = (x0 >> 4) + o->x;
        y0 = (y0 >> 4) + o->y;
        down += 4;
    }
    POINT *to = &g->p[g->n];
#define FLAT(v, k) ((u32)((v) + (k)) <= 2u * (k))
    for (int at = 0;;) {
        while (!(FLAT(ax, most) && FLAT(ax + gx, most) && FLAT(ay, most) && FLAT(ay + gy, most))) {
            wx = (wx - ((ax + (gx >> 1)) >> 2)) >> 1;
            wy = (wy - ((ay + (gy >> 1)) >> 2)) >> 1;
            ax >>= 2; ay >>= 2;
            gx >>= 3; gy >>= 3;
            step >>= 1;
        }
        x += wx;
        y += wy;
        to->x = x0 + (x >> down);
        to->y = y0 + (y >> down);
        to++;
        if ((at += step) == end)
            break;
        ax += gx;
        ay += gy;
        wx += ax;
        wy += ay;
        while (!(at & step) && FLAT(ax, fourth) && FLAT(ay, fourth) && FLAT(ax + 2 * gx, fourth) && FLAT(ay + 2 * gy, fourth)) {
            wx = 2 * wx + ax + gx;
            wy = 2 * wy + ay + gy;
            ax *= 4; ay *= 4;
            gx *= 8; gy *= 8;
            step *= 2;
        }
    }
#undef FLAT
    int n = (int)(to - g->p);
    if (!o) {
        for (int i = g->n; i < n; i++)
            g->t[i] = PT_LINETO;
        g->t[n - 1] |= close;
    }
    g->n = n;
    return 1;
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

/* the lines of the curve through p[0] to p[3], added to f, as curve_small
 * says; 0: out of memory */
static int curve_add(struct gpath *f, const POINT *p, BYTE close, const POINT *o)
{
    int ok = curve_small(f, p, close, o), from = f->n;
    if (ok >= 0)
        return ok;
    double x[4], y[4];
    for (int k = 0; k < 4; k++) {
        x[k] = p[k].x;
        y[k] = p[k].y;
    }
    ok = curve_lines(f, x, y, close, 0);
    for (int i = from; o && i < f->n; i++) {
        f->p[i].x = ((f->p[i].x + 7) >> 4) + o->x;
        f->p[i].y = ((f->p[i].y + 7) >> 4) + o->y;
    }
    return ok;
}

/* g with lines for its curves, added to f; 0: out of memory */
static int flatten_to(struct gpath *f, const struct gpath *g)
{
    int ok = 1;
    for (int i = 0; ok && i < g->n; i++) {
        if ((g->t[i] & ~PT_CLOSEFIGURE) != PT_BEZIERTO) {
            ok = gpath_put(f, g->p[i].x, g->p[i].y, g->t[i]);
            continue;
        }
        const POINT *p = &g->p[i - 1];
        i += 2;
        ok = curve_add(f, p, g->t[i] & PT_CLOSEFIGURE, NULL);
    }
    return ok;
}

/* the same as a new path; NULL: out of memory */
static struct gpath *flattened(const struct gpath *g)
{
    struct gpath *f = gpath_new();
    if (f && flatten_to(f, g))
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
    /* one curve of the usual size needs no memory but the stack */
    POINT on[1 + 128], c[4];
    BYTE kinds[1 + 128];
    struct gpath f = gpath_on(on, kinds, 1 + 128);
    const POINT o = { d->org_x, d->org_y };
    c[3].x = fine(lpx(d, start.x));
    c[3].y = fine(lpy(d, start.y));
    int ok = gpath_put(&f, ((c[3].x + 7) >> 4) + o.x, ((c[3].y + 7) >> 4) + o.y, PT_MOVETO);
    for (; ok && n; n -= 3) {
        c[0] = c[3];
        for (int k = 1; k < 4; k++, p++) {
            c[k].x = fine(lpx(d, p->x));
            c[k].y = fine(lpy(d, p->y));
        }
        ok = curve_add(&f, c, 0, &o);
    }
    if (ok)
        stroke_poly(d, f.p, f.n, 0, t);
    gpath_drop(&f);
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

/* w/16 units with the scale v / e, in whole 1/16 of a pixel */
static int pen_size(long long w, int v, int e)
{
    long long n = w * iabs(v), k = iabs(e);
    n = (2 * n + k) / (2 * k);
    return n > 0x200000 ? 0x200000 : (int)n;
}

/* What the DC's pen covers, wider where the mapping's scale is larger;
 * close: every figure is closed */
static struct gpath *widened(const struct gpath *g, struct dc *d, const struct pen *pen, int close, struct turns *t)
{
    const int w = pen_size(pen->fx ? pen->fx : 16LL * pen->width, d->vex, d->wex);
    const int h = pen_size(pen->fy ? pen->fy : 16LL * pen->width, d->vey, d->wey);
    const DWORD ext = pen->ext;                     /* the pen may go in between */
    const FLOAT miter = d->miter;
    struct gpath *out = gpath_new();
    POINT *p = mem_alloc_raw((unsigned)(g->n + 1) * sizeof *p);
    int ok = out && p;
    if (ok && g->n)
        memcpy(p, g->p, (unsigned)g->n * sizeof *p);
    for (int i = 0, end; ok && i < g->n; i = end) {
        end = figure_end(g, i);
        ok = widen_figure(out, p + i, end - i, close || (g->t[end - 1] & PT_CLOSEFIGURE), w, h, ext, miter, t);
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

/* g with the pen; the others may run in between, as in fill */
static void stroke(struct turns *t, const struct gpath *g, int close)
{
    struct dc *d = t->d;
    const struct pen *pen = path_pen(d);
    int ox = d->org_x - t->ox, oy = d->org_y - t->oy;   /* as before the turns */
    int w = pen ? pen_width(d, pen) : 0, k;
    INT *c;
    if (w > 1) {
        /* all as one area, whatever the DC's fill mode */
        struct gpath *wide = widened(g, d, pen, close, t);
        POINT *p = wide ? polygons(wide, 8, ox, oy, &c, &k) : NULL;
        struct stroke s;
        if (p && k && stroke_begin(t->d, &s)) {
            s.t = t;
            fill98(t->d, p, c, k, WINDING, &s.ink, &s, t);
        }
        mem_free(p);
        gpath_free(wide);
    } else if (w) {
        POINT *p = polygons(g, 8, ox, oy, &c, &k);
        for (int i = 0, at = 0; p && i < k && t->d; at += c[i], i++)
            stroke_poly(t->d, p + at, c[i], close || (g->t[at + c[i] - 1] & PT_CLOSEFIGURE), t);
        mem_free(p);
    }
}

static void fill(struct turns *t, const struct gpath *g)
{
    struct dc *d = t->d;
    INT *c;
    int k;
    POINT *p = polygons(g, 8, d->org_x, d->org_y, &c, &k);
    if (p && k) {
        gdi_begin(d);
        fill_polys(d, p, c, k, t);
    }
    mem_free(p);
}

/* what: 1 the brush, 2 the pen. The path is used up. */
static BOOL draw_path(HDC h, int op, int what, int program)
{
    struct dc *d = dc_get(h);
    if (!closed_path(d))
        return FALSE;
    MF0(d, op);
    if (!flatten(d)) {
        path_free(d);
        return FALSE;
    }
    struct gpath *g = d->path;          /* no longer the DC's: others may run */
    struct turns t;
    turns_init(&t, h, d, program);
    d->path = NULL;
    if (what & 1)
        fill(&t, g);
    if (t.d && (what & 2))
        stroke(&t, g, what & 1);
    gpath_free(g);
    return TRUE;
}

EXPORT_TURN BOOL WINAPI StrokePath(HDC h) { GDI_TURN; return draw_path(h, MFO_STROKEPATH, 2, turn_); }
EXPORT_TURN BOOL WINAPI FillPath(HDC h) { GDI_TURN; return draw_path(h, MFO_FILLPATH, 1, turn_); }
EXPORT_TURN BOOL WINAPI StrokeAndFillPath(HDC h) { GDI_TURN; return draw_path(h, MFO_STROKEANDFILLPATH, 3, turn_); }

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
    struct gpath *w = flatten(d) ? widened(d->path, d, pen, 0, NULL) : NULL;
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
    if (!d || MF_IS_WMF(d))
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
