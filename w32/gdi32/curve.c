/* GDI32 for win98rw: curves and paths.
 *
 * Arcs, pies, chords and rounded rectangles are flattened into polygons
 * of the ellipse (more points for bigger ones) and drawn as polylines and
 * polygons; Bezier curves are flattened by halving. Between BeginPath
 * and EndPath the drawing functions add figures to the DC's path instead
 * of drawing; the path is kept in device units (relative to the DC's
 * origin), as Windows keeps it, so a later change of mapping mode does
 * not move it. Polygons and paths are filled by the polygon fill mode
 * (ALTERNATE or WINDING), several figures as one area.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

struct gpath {
    int n, cap;
    POINT *p;                   /* device units, relative to the DC's origin */
    BYTE *t;                    /* PT_MOVETO / PT_LINETO, | PT_CLOSEFIGURE */
    int winding;                /* WidenPath: filled WINDING whatever the DC's mode */
};

/* ------------------------------------------------------------- numbers */

static double sq_root(double x)
{
    double r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

/* sin and cos of a small angle (a full turn / 16 or less) */
static void sin_cos(double x, double *s, double *c)
{
    double x2 = x * x;
    *s = x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
    *c = 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56)));
}

static int round_(double v) { return v >= 0 ? (int)(v + 0.5) : -(int)(-v + 0.5); }

/* an angle-like value in [0, 4) that grows with the true angle */
double gdi_pseudo(double x, double y)
{
    double ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax + ay == 0)
        return 0;
    double r = y / (ax + ay);
    return x >= 0 ? (y >= 0 ? r : 4 + r) : 2 - r;
}

#define TWO_PI 6.283185307179586

/* ------------------------------------------------------------ ellipses */

/* the number of points for an ellipse of these logical radii */
static int ellipse_n(struct dc *d, double a, double b)
{
    int da = iabs(lwx(d, round_(a))), db = iabs(lwy(d, round_(b)));
    int n = (da + db) / 2 + 16;
    n = (n + 7) & ~7;
    return n > 256 ? 256 : n;
}

/* point k of n on the ellipse, counterclockwise as seen on the screen
 * (y grows downwards in logical units here) from 3 o'clock */
struct ell { double cx, cy, a, b; int n; double s1, c1; };

static void ell_init(struct dc *d, struct ell *e, int l, int t, int r, int b)
{
    if (r < l) { int z = l; l = r; r = z; }
    if (b < t) { int z = t; t = b; b = z; }
    e->cx = (l + r - 1) / 2.0;
    e->cy = (t + b - 1) / 2.0;
    e->a = (r - l - 1) / 2.0;
    e->b = (b - t - 1) / 2.0;
    if (e->a < 0) e->a = 0;
    if (e->b < 0) e->b = 0;
    e->n = ellipse_n(d, e->a, e->b);
    sin_cos(TWO_PI / e->n, &e->s1, &e->c1);
}

/* all n points, in order */
static void ell_points(const struct ell *e, double *xs, double *ys)
{
    double c = 1, s = 0;
    for (int k = 0; k < e->n; k++) {
        xs[k] = e->cx + e->a * c;
        ys[k] = e->cy - e->b * s;
        double nc = c * e->c1 - s * e->s1, ns = s * e->c1 + c * e->s1;
        c = nc;
        s = ns;
    }
}

int ellipse_points(struct dc *d, int l, int t, int r, int b, POINT *out, int max)
{
    struct ell e;
    double xs[256], ys[256];
    ell_init(d, &e, l, t, r, b);
    ell_points(&e, xs, ys);
    int n = e.n < max ? e.n : max;
    for (int k = 0; k < n; k++) {
        out[k].x = round_(xs[k]);
        out[k].y = round_(ys[k]);
    }
    return n;
}

/* where the ray from the centre through (x, y) meets the ellipse */
static void radial(const struct ell *e, int x, int y, double *px, double *py)
{
    double dx = x - e->cx, dy = y - e->cy;
    double q = (e->a > 0 ? dx * dx / (e->a * e->a) : 0) + (e->b > 0 ? dy * dy / (e->b * e->b) : 0);
    if (q <= 0) {
        *px = e->cx + e->a;
        *py = e->cy;
        return;
    }
    double k = 1 / sq_root(q);
    *px = e->cx + dx * k;
    *py = e->cy + dy * k;
}

/* the arc of the ellipse in l,t,r,b from the radial (x1,y1) to (x2,y2)
 * in the DC's arc direction: its points, start and end included */
static int arc_points(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2,
                      POINT *out, int max)
{
    struct ell e;
    double xs[256], ys[256], sx, sy, ex, ey;
    ell_init(d, &e, l, t, r, b);
    ell_points(&e, xs, ys);
    radial(&e, x1, y1, &sx, &sy);
    radial(&e, x2, y2, &ex, &ey);
    int cw = d->arcdir == AD_CLOCKWISE;
    /* angles as the parameter of the ellipse, counterclockwise on screen */
    double a = e.a > 0 ? e.a : 1, bb = e.b > 0 ? e.b : 1;
    double ps = gdi_pseudo((sx - e.cx) / a, -(sy - e.cy) / bb);
    double pe = gdi_pseudo((ex - e.cx) / a, -(ey - e.cy) / bb);
    double span = cw ? ps - pe : pe - ps;
    while (span <= 0)
        span += 4;                  /* the same point twice: the whole ellipse */
    int n = 0;
    out[n].x = round_(sx);
    out[n++].y = round_(sy);
    /* the ellipse's own points within the arc, in drawing order */
    double best = 5;
    int first = 0;
    for (int k = 0; k < e.n; k++) {
        double pk = gdi_pseudo((xs[k] - e.cx) / a, -(ys[k] - e.cy) / bb);
        double off = cw ? ps - pk : pk - ps;
        while (off < 0)
            off += 4;
        while (off >= 4)
            off -= 4;
        if (off > 0 && off < best) {
            best = off;
            first = k;
        }
    }
    for (int i = 0; i < e.n && n < max - 1; i++) {
        int k = cw ? (first - i + e.n) % e.n : (first + i) % e.n;
        double pk = gdi_pseudo((xs[k] - e.cx) / a, -(ys[k] - e.cy) / bb);
        double off = cw ? ps - pk : pk - ps;
        while (off < 0)
            off += 4;
        while (off >= 4)
            off -= 4;
        if (off <= 0 || off >= span)
            break;
        out[n].x = round_(xs[k]);
        out[n++].y = round_(ys[k]);
    }
    out[n].x = round_(ex);
    out[n++].y = round_(ey);
    return n;
}

#define ARCMAX 260

/* a metafile DC records the call, then draws it without recording the
 * calls it is drawn with */
#define MF_AGAIN(d, record, call) do { if ((d)->mf) { record; return MF_QUIET(d, BOOL, call); } } while (0)

/* a wide PS_INSIDEFRAME pen: the box shrinks by half the pen, so that
 * the outline stays inside it */
static void inside_frame(struct dc *d, int *l, int *t, int *r, int *b, int ring)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    if (d->path_open || !o || o->u.pen.style != PS_INSIDEFRAME)
        return;
    int w = pen_width(d, &o->u.pen), a = w / 2, c = ring ? a : w - a;
    if (w <= 1)
        return;
    int sx = (*r < *l) ? -1 : 1, sy = (*b < *t) ? -1 : 1;
    *l += sx * iabs(dwx(d, a));
    *r -= sx * iabs(dwx(d, c));
    *t += sy * iabs(dwy(d, a));
    *b -= sy * iabs(dwy(d, c));
}

/* Windows 98 draws arcs, pies and chords with a 1-pixel pen as a part of
 * the outline Ellipse draws: from the outline pixel nearest the point
 * where the start radial meets the ellipse, counterclockwise on screen
 * whatever the arc direction, to the one nearest the end radial's point.
 * Pies and chords draw their lines from those points (in half pixels,
 * their offsets from the centre cut toward it), and the pie's centre is
 * the box's, rounded down. */
#ifndef ARC_END
#define ARC_END 0
#endif
struct ring_arc { POINT *ring; int n, i, m; POINT ps, pe, c; RECT q; };

static int thin_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return !d->path_open && o && o->u.pen.style != PS_NULL && pen_width(d, &o->u.pen) <= 1;
}

/* a wide pen of CreatePen: the outline pixels joined as a polyline */
static int ring_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return !d->path_open && o && o->u.pen.style != PS_NULL && !o->u.pen.ext;
}

static int ring_arc(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2,
                    struct ring_arc *ra)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    ra->ring = gdi_ell_ring(&q, 0, 0, &ra->n);
    ra->q = q;
    if (!ra->ring || !ra->n) {
        mem_free(ra->ring);
        return 0;
    }
    double cx = (q.left + q.right) / 2.0, cy = (q.top + q.bottom) / 2.0;
    double a = (q.right - q.left) / 2.0, bb = (q.bottom - q.top) / 2.0;
    int xs[2] = { lx(d, x1), lx(d, x2) }, ys[2] = { ly(d, y1), ly(d, y2) }, at[2];
    for (int k = 0; k < 2; k++) {
        double dx = xs[k] - cx, dy = ys[k] - cy, s = dx * dx / (a * a) + dy * dy / (bb * bb);
        double px = cx + a, py = cy;
        if (s > 0) {
            double f = 1 / sq_root(s);
            px = cx + dx * f;
            py = cy + dy * f;
        }
        /* the point for the lines and styled arcs: twice its offset
         * from the centre cut toward it, then halved rounding up */
        POINT *pt = k ? &ra->pe : &ra->ps;
        pt->x = (q.left + q.right + (int)(2 * (px - cx)) + 1) >> 1;
        pt->y = (q.top + q.bottom + (int)(2 * (py - cy)) + 1) >> 1;
        /* the nearest pixel centre; ties to the lower right */
        px += 0.01;
        py += 0.01;
        double best = 0;
        at[k] = 0;
        for (int i = 0; i < ra->n; i++) {
            double ex = ra->ring[i].x + 0.5 - px, ey = ra->ring[i].y + 0.5 - py, e = ex * ex + ey * ey;
            if (!i || e < best) {
                best = e;
                at[k] = i;
            }
        }
    }
    ra->i = at[0];
    ra->m = (at[1] - at[0] + ra->n) % ra->n;
    ra->c.x = (q.left + q.right - 1) >> 1;
    ra->c.y = (q.top + q.bottom - 1) >> 1;
    return 1;
}

/* the outline pixels from the start; with_end: the end one too */
static void ring_draw(struct stroke *s, const struct ring_arc *ra, int with_end)
{
    int m = ra->m ? ra->m + with_end : ra->n;
    for (int k = 0; k < m; k++) {
        const POINT *p = &ra->ring[(ra->i + k) % ra->n];
        stroke_pixel(s, p->x, p->y);
    }
}

/* With a styled pen Windows 98 draws the outline as a polyline through
 * its pixels: a vertex where the step from pixel to pixel changes, and
 * at the pixels of the top and bottom rows and the left and right
 * columns that struct axes names (two each). Pixels k0 to k0 + m (mod n)
 * of the outline in box q. */
struct axes { int top[2], bottom[2], left[2], right[2]; };

/* an ellipse: the middle column (rounded down) of the top and bottom
 * rows, the middle row of the left side and the row under it on the
 * right side; a rounded rectangle with corners cw x ch (smaller than the
 * box): the corners' middle columns and rows, some one further on */
static void ring_axes(const RECT *q, int cw, int ch, struct axes *x)
{
    int ell = cw <= 0 || (cw >= q->right - q->left && ch >= q->bottom - q->top);
    if (ell) {
        cw = q->right - q->left;
        ch = q->bottom - q->top;
    }
    cw = imin(cw, q->right - q->left);
    ch = imin(ch, q->bottom - q->top);
    int ax0 = (2 * q->right - cw - 1) >> 1, ax1 = (2 * q->left + cw - 1) >> 1;
    int ay0 = (2 * q->top + ch - 1) >> 1, ay1 = (2 * q->bottom - ch - 1) >> 1;
    if (ell) {
        x->top[0] = x->top[1] = x->bottom[0] = x->bottom[1] = ax0;
        x->left[0] = x->left[1] = ay0;
        x->right[0] = ay0;              /* where it starts */
        x->right[1] = ay0 + 1;
    } else {
        x->top[0] = ax0;
        x->top[1] = ax1 + 1;
        x->bottom[0] = ax1 + 1;
        x->bottom[1] = ax0;
        x->left[0] = ay0 + 1;
        x->left[1] = ay1;
        x->right[0] = ay0 + 1;          /* where it starts */
        x->right[1] = ay1;
    }
}

static void ring_poly(struct stroke *s, const POINT *ring, int n, int k0, int m, const RECT *q,
                      const struct axes *x)
{
    const POINT *a = &ring[k0 % n];
    for (int k = 1; k <= m; k++) {
        const POINT *p = &ring[(k0 + k) % n];
        if (k < m) {
            const POINT *pp = &ring[(k0 + k - 1) % n], *pn = &ring[(k0 + k + 1) % n];
            int turn = pn->x - p->x != p->x - pp->x || pn->y - p->y != p->y - pp->y;
            int axis = (p->y == q->top && (p->x == x->top[0] || p->x == x->top[1])) ||
                       (p->y == q->bottom - 1 && (p->x == x->bottom[0] || p->x == x->bottom[1])) ||
                       (p->x == q->left && (p->y == x->left[0] || p->y == x->left[1])) ||
                       (p->x == q->right - 1 && (p->y == x->right[0] || p->y == x->right[1]));
            if (!turn && !axis)
                continue;
        }
        stroke_seg(s, a->x, a->y, p->x, p->y);
        a = p;
    }
}

static int styled(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return o && o->u.pen.style >= PS_DASH && o->u.pen.style <= PS_DASHDOTDOT;
}

/* a styled arc: from the start point to the end point, both rounded,
 * through the outline pixels between them */
static void ring_styled_arc(struct stroke *s, const struct ring_arc *ra)
{
    const POINT *f = &ra->ring[ra->i], *z = &ra->ring[(ra->i + ra->m) % ra->n];
    if (ra->ps.x != f->x || ra->ps.y != f->y)
        stroke_seg(s, ra->ps.x, ra->ps.y, f->x, f->y);
    struct axes x;
    ring_axes(&ra->q, 0, 0, &x);
    ring_poly(s, ra->ring, ra->n, ra->i, ra->m ? ra->m : ra->n, &ra->q, &x);
    if (ra->pe.x != z->x || ra->pe.y != z->y)
        stroke_seg(s, z->x, z->y, ra->pe.x, ra->pe.y);
}

/* a styled 1-pixel outline of an ellipse or rounded rectangle,
 * counterclockwise from the right side */
void gdi_styled_ring(struct dc *d, int l, int t, int r, int b, int cw, int ch)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    if (cw) {
        cw = iabs(lwx(d, cw));
        ch = iabs(lwy(d, ch));
    }
    int n;
    POINT *ring = gdi_ell_ring(&q, cw, ch, &n);
    struct stroke s;
    if (ring && n && stroke_begin(d, &s)) {
        struct axes x;
        ring_axes(&q, cw, ch, &x);
        int k0 = 0;
        for (int k = 0; k < n; k++)
            if (ring[k].x == q.right - 1 && ring[k].y == x.right[0])
                k0 = k;
        ring_poly(&s, ring, n, k0, n, &q, &x);
    }
    mem_free(ring);
}

/* the brush of a pie or chord: the flattened polygon, counterclockwise */
static void ring_fill(HDC h, struct dc *d, POINT *p, int n)
{
    HGDIOBJ keep = d->pen;
    d->pen = GetStockObject(NULL_PEN);
    Polygon(h, p, n);
    d->pen = keep;
}

EXPORT_TURN BOOL WINAPI Arc(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ARC, l, t, r, b, x1, y1, x2, y2), Arc(h, l, t, r, b, x1, y1, x2, y2));
    struct ring_arc ra;
    if (thin_pen(d)) {
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra)) {
            if (stroke_begin(d, &s)) {
                if (styled(d)) {
                    ring_styled_arc(&s, &ra);
                    stroke_pixel(&s, ra.pe.x, ra.pe.y);
                } else {
                    ring_draw(&s, &ra, 0);
                }
            }
            mem_free(ra.ring);
        }
        return TRUE;
    }
    inside_frame(d, &l, &t, &r, &b, ring_pen(d));
    if (ring_pen(d)) {
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra)) {
            if (stroke_begin(d, &s)) {
                int m = ra.m ? ra.m + 1 : ra.n;
                for (int k = 1; k < m; k++) {
                    const POINT *a = &ra.ring[(ra.i + k - 1) % ra.n], *z = &ra.ring[(ra.i + k) % ra.n];
                    stroke_seg(&s, a->x, a->y, z->x, z->y);
                }
                if (m == 1)
                    stroke_seg(&s, ra.ring[ra.i].x, ra.ring[ra.i].y, ra.ring[ra.i].x, ra.ring[ra.i].y);
                stroke_end(&s);
            }
            mem_free(ra.ring);
        }
        return TRUE;
    }
    POINT p[ARCMAX];
    int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
    return Polyline(h, p, n);
}

EXPORT_TURN BOOL WINAPI ArcTo(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ARCTO, l, t, r, b, x1, y1, x2, y2), ArcTo(h, l, t, r, b, x1, y1, x2, y2));
    inside_frame(d, &l, &t, &r, &b, 0);
    POINT p[ARCMAX];
    int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
    return PolylineTo(h, p, (DWORD)n);  /* a line from the current position to its start */
}

EXPORT_TURN BOOL WINAPI Pie(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_PIE, l, t, r, b, x1, y1, x2, y2), Pie(h, l, t, r, b, x1, y1, x2, y2));
    POINT p[ARCMAX + 1];
    struct ring_arc ra;
    if (thin_pen(d)) {
        int dir = d->arcdir;
        d->arcdir = AD_COUNTERCLOCKWISE;
        int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
        d->arcdir = dir;
        p[n].x = (l + r) / 2;
        p[n].y = (t + b) / 2;
        ring_fill(h, d, p, n + 1);
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra)) {
            if (stroke_begin(d, &s)) {
                if (styled(d))
                    ring_styled_arc(&s, &ra);
                else
                    ring_draw(&s, &ra, 1);
                stroke_seg(&s, ra.pe.x, ra.pe.y, ra.c.x, ra.c.y);
                stroke_seg(&s, ra.c.x, ra.c.y, ra.ps.x, ra.ps.y);
                stroke_pixel(&s, ra.ps.x, ra.ps.y);
            }
            mem_free(ra.ring);
        }
        return TRUE;
    }
    inside_frame(d, &l, &t, &r, &b, 0);
    int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
    p[n].x = (l + r) / 2;
    p[n].y = (t + b) / 2;
    return Polygon(h, p, n + 1);
}

EXPORT_TURN BOOL WINAPI Chord(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_CHORD, l, t, r, b, x1, y1, x2, y2), Chord(h, l, t, r, b, x1, y1, x2, y2));
    POINT p[ARCMAX];
    struct ring_arc ra;
    if (thin_pen(d)) {
        int dir = d->arcdir;
        d->arcdir = AD_COUNTERCLOCKWISE;
        int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
        d->arcdir = dir;
        ring_fill(h, d, p, n);
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra)) {
            if (stroke_begin(d, &s)) {
                if (styled(d))
                    ring_styled_arc(&s, &ra);
                else
                    ring_draw(&s, &ra, 1);
                stroke_seg(&s, ra.pe.x, ra.pe.y, ra.ps.x, ra.ps.y);
                stroke_pixel(&s, ra.ps.x, ra.ps.y);
            }
            mem_free(ra.ring);
        }
        return TRUE;
    }
    inside_frame(d, &l, &t, &r, &b, 0);
    int n = arc_points(d, l, t, r, b, x1, y1, x2, y2, p, ARCMAX);
    return Polygon(h, p, n);
}

/* sin and cos of any angle (radians), by small steps from 0 */
static void sin_cos_any(double x, double *s, double *c)
{
    int k = 1;
    double ax = x < 0 ? -x : x;
    while (ax / k > 0.39)
        k *= 2;
    double ss, cs;
    sin_cos(x / k, &ss, &cs);
    for (; k > 1; k /= 2) {             /* double the angle */
        double s2 = 2 * ss * cs, c2 = cs * cs - ss * ss;
        ss = s2;
        cs = c2;
    }
    *s = ss;
    *c = cs;
}

/* a line from the current position to the arc's start, then the arc of
 * the circle around (x, y), counterclockwise for a positive sweep
 * (degrees); the current position ends at the arc's end. Drawn (and
 * recorded) as LineTo and PolylineTo. */
EXPORT_TURN BOOL WINAPI AngleArc(HDC h, int x, int y, DWORD r, FLOAT start, FLOAT sweep)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || (int)r < 0)
        return FALSE;
    const double rad = 3.14159265358979323846 / 180;
    double a0 = start * rad, sw = sweep * rad, s, c;
    double asw = sw < 0 ? -sw : sw;
    int n = (int)(asw / (3.14159265358979323846 / 32)) + 2;   /* 64 steps a full turn */
    if (n > ARCMAX)
        n = ARCMAX;
    POINT p[ARCMAX];
    sin_cos_any(a0, &s, &c);
    if (!LineTo(h, x + round_(r * c), y - round_(r * s)))
        return FALSE;
    double ss, cs;
    sin_cos_any(sw / (n - 1), &ss, &cs);
    for (int i = 0; i < n - 1; i++) {   /* turn by the step */
        double s2 = s * cs + c * ss, c2 = c * cs - s * ss;
        s = s2;
        c = c2;
        p[i].x = x + round_(r * c);
        p[i].y = y - round_(r * s);
    }
    return PolylineTo(h, p, (DWORD)(n - 1));
}

/* the corners are quarters of a w x h ellipse */
EXPORT_TURN BOOL WINAPI RoundRect(HDC h, int l, int t, int r, int b, int w, int hh)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ROUNDRECT, l, t, r, b, w, hh, 0, 0), RoundRect(h, l, t, r, b, w, hh));
    if (r < l) { int z = l; l = r; r = z; }
    if (b < t) { int z = t; t = b; b = z; }
    w = iabs(w);
    hh = iabs(hh);
    if (!d->path_open && w >= 2 && hh >= 2) {
        struct gobj *o = obj_get(d->pen, O_PEN);
        const struct pen *p = o ? &o->u.pen : NULL;
        int pw = p && p->style != PS_NULL ? pen_width(d, p) : 1;
        if (!p || p->style == PS_NULL || (pw <= 1 && (p->style == PS_SOLID || p->style == PS_INSIDEFRAME)))
            return gdi_rounded(d, l, t, r, b, w, hh);
        if (pw <= 1 && styled(d)) {
            HGDIOBJ keep = d->pen;
            d->pen = GetStockObject(NULL_PEN);
            gdi_rounded(d, l, t, r, b, w, hh);
            d->pen = keep;
            gdi_styled_ring(d, l, t, r, b, w, hh);
            return TRUE;
        }
        if (pw > 1) {
            /* the brush inside, then the pen's ring */
            HGDIOBJ keep = d->pen;
            d->pen = GetStockObject(NULL_PEN);
            gdi_rounded(d, l, t, r, b, w, hh);
            d->pen = keep;
            gdi_ring(d, l, t, r, b, w, hh, p, pw);
            return TRUE;
        }
    }
    w = imin(w, r - l);
    hh = imin(hh, b - t);
    if (w < 2 || hh < 2)
        return Rectangle(h, l, t, r, b);
    POINT e[256], p[256];
    int n = ellipse_points(d, 0, 0, w, hh, e, 256), m = 0;
    /* quarter by quarter, counterclockwise from 3 o'clock: top right,
     * top left, bottom left, bottom right; the polygon's edges between
     * them are the straight sides */
    for (int k = 0; k < n; k++) {
        int q = k * 4 / n;
        int ox = q == 0 || q == 3 ? r - w : l, oy = q < 2 ? t : b - hh;
        p[m].x = e[k].x + ox;
        p[m].y = e[k].y + oy;
        m++;
    }
    return Polygon(h, p, m);
}

/* -------------------------------------------------------------- Beziers */

/* the curve from p0 through controls p1, p2 to p3, flattened by halving
 * until the controls are within a pixel of the chord */
static int bez(struct dc *d, double x0, double y0, double x1, double y1, double x2, double y2,
               double x3, double y3, POINT *out, int n, int max, int depth)
{
    double ux = 3 * x1 - 2 * x0 - x3, uy = 3 * y1 - 2 * y0 - y3;
    double vx = 3 * x2 - 2 * x3 - x0, vy = 3 * y2 - 2 * y3 - y0;
    if (ux * ux < vx * vx) ux = vx;
    if (uy * uy < vy * vy) uy = vy;
    double sx = lwx(d, 1000) / 1000.0, sy = lwy(d, 1000) / 1000.0;    /* device per logical */
    double flat = ux * ux * sx * sx + uy * uy * sy * sy;
    if (depth >= 10 || flat <= 16 || n >= max - 1) {
        if (n < max) {
            out[n].x = round_(x3);
            out[n].y = round_(y3);
            n++;
        }
        return n;
    }
    double ax = (x0 + x1) / 2, ay = (y0 + y1) / 2, bx = (x1 + x2) / 2, by = (y1 + y2) / 2;
    double cx = (x2 + x3) / 2, cy = (y2 + y3) / 2, dx = (ax + bx) / 2, dy = (ay + by) / 2;
    double ex = (bx + cx) / 2, ey = (by + cy) / 2, mx = (dx + ex) / 2, my = (dy + ey) / 2;
    n = bez(d, x0, y0, ax, ay, dx, dy, mx, my, out, n, max, depth + 1);
    return bez(d, mx, my, ex, ey, cx, cy, x3, y3, out, n, max, depth + 1);
}

#define BEZMAX 4096

/* the points of the curves after p[0] (p: 1 + 3k points); NULL when too many */
static POINT *flatten(struct dc *d, const POINT *p, DWORD n, int *out_n)
{
    POINT *o = mem_alloc_raw(BEZMAX * sizeof *o);
    int m = 0;
    if (!o)
        return NULL;
    for (DWORD i = 0; i + 3 < n; i += 3)
        m = bez(d, p[i].x, p[i].y, p[i + 1].x, p[i + 1].y, p[i + 2].x, p[i + 2].y,
                p[i + 3].x, p[i + 3].y, o, m, BEZMAX, 0);
    *out_n = m;
    return o;
}

EXPORT_TURN BOOL WINAPI PolyBezier(HDC h, const POINT *p, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !p || n < 4 || (n - 1) % 3)
        return FALSE;
    MF_AGAIN(d, mf_poly(d, MFO_POLYBEZIER, p, (int)n), PolyBezier(h, p, n));
    int m;
    POINT *o = flatten(d, p, n, &m);
    if (!o)
        return FALSE;
    POINT *all = mem_alloc_raw((unsigned)(m + 1) * sizeof *all);
    BOOL r = FALSE;
    if (all) {
        all[0] = p[0];
        memcpy(all + 1, o, (unsigned)m * sizeof *o);
        r = Polyline(h, all, m + 1);
        mem_free(all);
    }
    mem_free(o);
    return r;
}

EXPORT_TURN BOOL WINAPI PolyBezierTo(HDC h, const POINT *p, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !p || !n || n % 3)
        return FALSE;
    MF_AGAIN(d, mf_poly(d, MFO_POLYBEZIERTO, p, (int)n), PolyBezierTo(h, p, n));
    POINT *all = mem_alloc_raw((n + 1) * sizeof *all);
    if (!all)
        return FALSE;
    all[0] = d->cur;
    memcpy(all + 1, p, n * sizeof *p);
    int m;
    POINT *o = flatten(d, all, n + 1, &m);
    BOOL r = o && PolylineTo(h, o, (DWORD)m);
    mem_free(o);
    mem_free(all);
    return r;
}

EXPORT_TURN BOOL WINAPI PolyDraw(HDC h, const POINT *p, const BYTE *t, int n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !p || !t || n < 0)
        return FALSE;
    for (int i = 0; i < n; i++)     /* checked first: nothing is drawn for a bad list */
        if ((t[i] & ~PT_CLOSEFIGURE) == PT_BEZIERTO) {
            if (i + 2 >= n || (t[i + 1] & ~PT_CLOSEFIGURE) != PT_BEZIERTO || (t[i + 2] & ~PT_CLOSEFIGURE) != PT_BEZIERTO)
                return FALSE;
            i += 2;
        } else if (t[i] != PT_MOVETO && (t[i] & ~PT_CLOSEFIGURE) != PT_LINETO) {
            return FALSE;
        }
    MF_AGAIN(d, mf_polydraw(d, p, t, n), PolyDraw(h, p, t, n));
    POINT start = d->cur;
    for (int i = 0; i < n; i++) {
        BYTE k = t[i] & ~PT_CLOSEFIGURE;
        if (t[i] == PT_MOVETO) {
            MoveToEx(h, p[i].x, p[i].y, NULL);
            start = p[i];
            continue;
        }
        if (k == PT_LINETO) {
            LineTo(h, p[i].x, p[i].y);
        } else {
            PolyBezierTo(h, p + i, 3);
            i += 2;
        }
        if (t[i] & PT_CLOSEFIGURE) {
            if (d->path_open)
                CloseFigure(h);
            else
                LineTo(h, start.x, start.y);
        }
    }
    return TRUE;
}

/* ----------------------------------------------------- polygon filling */

void fill_polys(struct dc *d, const POINT *dev, const INT *counts, int npoly, struct turns *t)
{
    struct brush_fill f;
    prepare_brush(d, d->brush, &f);
    fill98(d, dev, counts, npoly, d->polyfill == WINDING ? WINDING : ALTERNATE, &f, NULL, t);
}

/* ---------------------------------------------------------------- paths */

void path_free(struct dc *d)
{
    if (d->path) {
        mem_free(d->path->p);
        mem_free(d->path->t);
        mem_free(d->path);
    }
    d->path = NULL;
    d->path_open = 0;
}

static int path_put(struct dc *d, int x, int y, BYTE t)
{
    struct gpath *g = d->path;
    if (g->n == g->cap) {
        int cap = g->cap ? g->cap * 2 : 64;
        POINT *p = mem_alloc_raw((unsigned)cap * sizeof *p);
        BYTE *tt = mem_alloc_raw((unsigned)cap);
        if (!p || !tt) {
            mem_free(p);
            mem_free(tt);
            return 0;
        }
        if (g->n) {
            memcpy(p, g->p, (unsigned)g->n * sizeof *p);
            memcpy(tt, g->t, (unsigned)g->n);
        }
        mem_free(g->p);
        mem_free(g->t);
        g->p = p;
        g->t = tt;
        g->cap = cap;
    }
    g->p[g->n].x = x;
    g->p[g->n].y = y;
    g->t[g->n++] = t;
    return 1;
}

int path_add(struct dc *d, const POINT *p, int n, int close)
{
    for (int i = 0; i < n; i++)
        if (!path_put(d, lpx(d, p[i].x), lpy(d, p[i].y), i ? PT_LINETO : PT_MOVETO))
            return 0;
    if (close && n)
        d->path->t[d->path->n - 1] |= PT_CLOSEFIGURE;
    return 1;
}

/* a line from the current position: a figure starts there if none is open */
int path_lineto(struct dc *d, int x, int y)
{
    struct gpath *g = d->path;
    if (!g->n || (g->t[g->n - 1] & PT_CLOSEFIGURE) || d->path_open == 2) {
        if (!path_put(d, lpx(d, d->cur.x), lpy(d, d->cur.y), PT_MOVETO))
            return 0;
        d->path_open = 1;
    }
    return path_put(d, lpx(d, x), lpy(d, y), PT_LINETO);
}

EXPORT BOOL WINAPI BeginPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_BEGINPATH);
    path_free(d);
    d->path = mem_alloc(sizeof *d->path);
    if (!d->path)
        return FALSE;
    d->path_open = 2;               /* 2: open, the next line starts a figure */
    return TRUE;
}

EXPORT BOOL WINAPI EndPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d || !d->path || !d->path_open) {
        SetLastError(ERROR_CAN_NOT_COMPLETE);
        return FALSE;
    }
    MF0(d, MFO_ENDPATH);
    d->path_open = 0;
    return TRUE;
}

EXPORT BOOL WINAPI AbortPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF0(d, MFO_ABORTPATH);
    path_free(d);
    return TRUE;
}

EXPORT BOOL WINAPI CloseFigure(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d || !d->path || !d->path_open || !d->path->n) {
        SetLastError(ERROR_CAN_NOT_COMPLETE);
        return FALSE;
    }
    MF0(d, MFO_CLOSEFIGURE);
    d->path->t[d->path->n - 1] |= PT_CLOSEFIGURE;
    d->path_open = 2;
    return TRUE;
}

/* the closed path's figures as polygons: counts per figure */
static int figures(struct gpath *g, INT *counts, int max)
{
    int k = 0, start = 0;
    for (int i = 1; i <= g->n; i++)
        if (i == g->n || g->t[i] == PT_MOVETO) {
            if (i - start >= 2 && k < max)
                counts[k++] = i - start;
            else if (i - start < 2 && k < max && i - start == 1)
                counts[k++] = 1;
            start = i;
        }
    return k;
}

static struct gpath *closed_path(struct dc *d)
{
    if (!d->path || d->path_open || !d->path->n) {
        SetLastError(ERROR_CAN_NOT_COMPLETE);
        return NULL;
    }
    return d->path;
}

/* A path stroked with a wide pen is outlined as geometry, as Windows 98
 * does: each segment a band as wide as the pen, the pen's end cap at the
 * ends of an open figure and its join at every corner (CreatePen's pens:
 * round), all filled as one area. The corners are rounded to whole pixels
 * and filled by the polygon rule (pen.c); this is close to Windows 98
 * but not exact (docs/cleanroom/pens.md). */
struct geo { double *p; INT *c; int np, nc, cap, failed; };

static void geo_add(struct geo *g, const double *xy, int n)
{
    if (g->failed || n < 3)
        return;
    if (g->np + n > g->cap) {
        int cap = (g->cap ? g->cap * 2 : 512) + n;
        double *p = mem_alloc_raw((unsigned)cap * 2 * sizeof *p);
        INT *c = mem_alloc_raw((unsigned)(cap / 3 + 1) * sizeof *c);
        if (!p || !c) {
            mem_free(p);
            mem_free(c);
            g->failed = 1;
            return;
        }
        if (g->np) {
            memcpy(p, g->p, (unsigned)g->np * 2 * sizeof *p);
            memcpy(c, g->c, (unsigned)g->nc * sizeof *c);
        }
        mem_free(g->p);
        mem_free(g->c);
        g->p = p;
        g->c = c;
        g->cap = cap;
    }
    /* all the same way round, so that WINDING makes their union */
    double area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
    }
    for (int i = 0; i < n; i++) {
        int k = area < 0 ? n - 1 - i : i;
        g->p[2 * (g->np + i)] = xy[2 * k];
        g->p[2 * (g->np + i) + 1] = xy[2 * k + 1];
    }
    g->np += n;
    g->c[g->nc++] = n;
}

static void geo_disc(struct geo *g, double x, double y, double h)
{
    double xy[64];
    int n = h < 4 ? 8 : h < 16 ? 16 : 32;
    double s1, c1, s = 0, c = 1;
    sin_cos(TWO_PI / n, &s1, &c1);
    for (int k = 0; k < n; k++) {
        xy[2 * k] = x + h * c;
        xy[2 * k + 1] = y + h * s;
        double nc = c * c1 - s * s1, ns = s * c1 + c * s1;
        c = nc;
        s = ns;
    }
    geo_add(g, xy, n);
}

/* the unit normal of a -> b times h (0 for a point) */
static void normal(const POINT *a, const POINT *b, double h, double *nx, double *ny)
{
    double dx = b->x - a->x, dy = b->y - a->y, l = sq_root(dx * dx + dy * dy);
    *nx = l > 0 ? -dy / l * h : 0;
    *ny = l > 0 ? dx / l * h : 0;
}

static void geo_figure(struct geo *g, const POINT *p, int n, int closed, double h, DWORD ext)
{
    DWORD cap = ext & PS_ENDCAP_MASK, join = ext & PS_JOIN_MASK;
    /* drop repeated points */
    int m = 0;
    POINT *q = mem_alloc_raw((unsigned)(n + 1) * sizeof *q);
    if (!q) {
        g->failed = 1;
        return;
    }
    for (int i = 0; i < n; i++)
        if (!m || p[i].x != q[m - 1].x || p[i].y != q[m - 1].y)
            q[m++] = p[i];
    if (closed && m > 1 && q[m - 1].x == q[0].x && q[m - 1].y == q[0].y)
        m--;
    if (m == 1) {
        if (cap == PS_ENDCAP_ROUND)
            geo_disc(g, q[0].x, q[0].y, h);
        mem_free(q);
        return;
    }
    int segs = closed ? m : m - 1;
    for (int i = 0; i < segs; i++) {
        const POINT *a = &q[i], *b = &q[(i + 1) % m];
        double nx, ny, ex = 0, ey = 0, sx = 0, sy = 0;
        normal(a, b, h, &nx, &ny);
        if (!closed && cap == PS_ENDCAP_SQUARE) {
            /* the band goes on by h past an end of the figure */
            if (i == 0) { sx = -ny; sy = nx; }
            if (i == segs - 1) { ex = ny; ey = -nx; }
        }
        double xy[8] = { a->x + nx + sx, a->y + ny + sy, b->x + nx + ex, b->y + ny + ey,
                         b->x - nx + ex, b->y - ny + ey, a->x - nx + sx, a->y - ny + sy };
        geo_add(g, xy, 4);
    }
    if (!closed && cap == PS_ENDCAP_ROUND) {
        geo_disc(g, q[0].x, q[0].y, h);
        geo_disc(g, q[m - 1].x, q[m - 1].y, h);
    }
    /* the joins: every inner corner, and all of a closed figure's */
    for (int i = closed ? 0 : 1; i < (closed ? m : m - 1); i++) {
        const POINT *a = &q[(i + m - 1) % m], *v = &q[i], *b = &q[(i + 1) % m];
        if (join == PS_JOIN_ROUND) {
            geo_disc(g, v->x, v->y, h);
            continue;
        }
        double n1x, n1y, n2x, n2y;
        normal(a, v, h, &n1x, &n1y);
        normal(v, b, h, &n2x, &n2y);
        /* the outer side: where the turn opens */
        double turn = (double)(v->x - a->x) * (b->y - v->y) - (double)(v->y - a->y) * (b->x - v->x);
        if (turn > 0) { n1x = -n1x; n1y = -n1y; n2x = -n2x; n2y = -n2y; }
        double xy[8] = { v->x, v->y, v->x + n1x, v->y + n1y, 0, 0, v->x + n2x, v->y + n2y };
        int k = 3;
        if (join == PS_JOIN_MITER) {
            /* the point where the two outer edges meet, unless it is more
             * than ten half widths from the vertex (then a bevel) */
            double mx = n1x + n2x, my = n1y + n2y, l2 = mx * mx + my * my;
            if (l2 > 0) {
                double kf = 2 * h * h / l2, tx = mx * kf, ty = my * kf;
                if (tx * tx + ty * ty <= 100 * h * h) {
                    xy[4] = v->x + tx;
                    xy[5] = v->y + ty;
                    k = 4;
                }
            }
        }
        if (k == 3) {
            xy[4] = xy[6];
            xy[5] = xy[7];
        }
        geo_add(g, xy, k);
    }
    mem_free(q);
}

/* the polygons rounded to whole pixels, filled as Windows 98 fills */
static void geo_fill(struct dc *d, const struct geo *g, const struct brush_fill *ink)
{
    POINT *p = mem_alloc_raw((unsigned)g->np * sizeof *p);
    if (!p)
        return;
    for (int i = 0; i < g->np; i++) {
        p[i].x = round_(g->p[2 * i]);
        p[i].y = round_(g->p[2 * i + 1]);
    }
    fill98(d, p, g->c, g->nc, WINDING, ink, NULL, NULL);
    mem_free(p);
}

static void stroke(struct dc *d, struct gpath *g)
{
    /* each figure a polyline (closed when the path closes it) */
    POINT *dev = mem_alloc_raw((unsigned)g->n * sizeof *dev);
    if (!dev)
        return;
    for (int i = 0; i < g->n; i++) {
        dev[i].x = g->p[i].x + d->org_x;
        dev[i].y = g->p[i].y + d->org_y;
    }
    struct gobj *o = obj_get(d->pen, O_PEN);
    int w = o && o->u.pen.style != PS_NULL ? pen_width(d, &o->u.pen) : 1;
    struct geo geo = { 0 };
    for (int i = 0, start = 0; i < g->n; i++) {
        if (i + 1 < g->n && g->t[i + 1] != PT_MOVETO)
            continue;
        int closed = (g->t[i] & PT_CLOSEFIGURE) != 0;
        if (w > 1)
            geo_figure(&geo, dev + start, i + 1 - start, closed, w / 2.0, o->u.pen.ext);
        else
            stroke_poly(d, dev + start, i + 1 - start, closed, NULL);
        start = i + 1;
    }
    if (geo.nc && !geo.failed) {
        struct brush_fill ink = { 0 };
        ink.solid = dc_color(d, o->u.pen.color);
        gdi_begin(d);
        geo_fill(d, &geo, &ink);
    }
    mem_free(geo.p);
    mem_free(geo.c);
    mem_free(dev);
}

static void fill(struct dc *d, struct gpath *g)
{
    INT counts[2048];
    int k = figures(g, counts, 2048);
    POINT *dev = mem_alloc_raw((unsigned)g->n * sizeof *dev);
    if (!dev)
        return;
    for (int i = 0; i < g->n; i++) {
        dev[i].x = g->p[i].x + d->org_x;
        dev[i].y = g->p[i].y + d->org_y;
    }
    gdi_begin(d);
    int mode = d->polyfill;
    if (g->winding)
        d->polyfill = WINDING;
    fill_polys(d, dev, counts, k, NULL);
    d->polyfill = mode;
    mem_free(dev);
}

EXPORT_TURN BOOL WINAPI StrokePath(HDC h)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return FALSE;
    MF0(d, MFO_STROKEPATH);
    stroke(d, g);
    path_free(d);
    return TRUE;
}

EXPORT_TURN BOOL WINAPI FillPath(HDC h)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return FALSE;
    MF0(d, MFO_FILLPATH);
    fill(d, g);
    path_free(d);
    return TRUE;
}

EXPORT_TURN BOOL WINAPI StrokeAndFillPath(HDC h)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return FALSE;
    MF0(d, MFO_STROKEANDFILLPATH);
    fill(d, g);
    for (int i = 0; i + 1 < g->n; i++)   /* every figure closed, as filled */
        if (g->t[i + 1] == PT_MOVETO)
            g->t[i] |= PT_CLOSEFIGURE;
    g->t[g->n - 1] |= PT_CLOSEFIGURE;
    stroke(d, g);
    path_free(d);
    return TRUE;
}

/* the path is made of lines already */
EXPORT BOOL WINAPI FlattenPath(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d || !closed_path(d))
        return FALSE;
    MF0(d, MFO_FLATTENPATH);
    return TRUE;
}

/* the area the pen would cover stroking the path, as the new path: every
 * segment becomes a closed quadrilateral as wide as the pen (with WINDING
 * their union is the stroke; joins and ends are square). A pen one unit
 * wide leaves the path as it is. */
EXPORT BOOL WINAPI WidenPath(HDC h)
{
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return FALSE;
    MF0(d, MFO_WIDENPATH);
    struct gobj *o = obj_get(d->pen, O_PEN);
    int w = o ? iabs(lwx(d, o->u.pen.width)) : 1;
    if (w <= 1)
        return TRUE;
    int segs = 0;
    for (int i = 0; i < g->n; i++)
        if (g->t[i] != PT_MOVETO)
            segs += (g->t[i] & PT_CLOSEFIGURE) ? 2 : 1;
    struct gpath *n = mem_alloc(sizeof *n);
    if (!n)
        return FALSE;
    n->cap = segs * 4 + 1;
    n->p = mem_alloc_raw((unsigned)n->cap * sizeof *n->p);
    n->t = mem_alloc_raw((unsigned)n->cap);
    if (!n->p || !n->t) {
        mem_free(n->p);
        mem_free(n->t);
        mem_free(n);
        return FALSE;
    }
    double half = w / 2.0;
    int start = 0;
    for (int i = 0; i < g->n; i++) {
        if (g->t[i] == PT_MOVETO) {
            start = i;
            continue;
        }
        for (int k = 0; k < ((g->t[i] & PT_CLOSEFIGURE) ? 2 : 1); k++) {
            POINT a = k ? g->p[i] : g->p[i - 1], b = k ? g->p[start] : g->p[i];
            double dx = b.x - a.x, dy = b.y - a.y, len = sq_root(dx * dx + dy * dy);
            double ux = len > 0 ? dx / len * half : half, uy = len > 0 ? dy / len * half : 0;
            /* the segment extended by half the pen at both ends, then widened */
            double ax = a.x - ux, ay = a.y - uy, bx = b.x + ux, by = b.y + uy;
            POINT q[4] = { { round_(ax - uy), round_(ay + ux) }, { round_(bx - uy), round_(by + ux) },
                           { round_(bx + uy), round_(by - ux) }, { round_(ax + uy), round_(ay - ux) } };
            for (int j = 0; j < 4; j++) {
                n->p[n->n] = q[j];
                n->t[n->n++] = j ? (j == 3 ? PT_LINETO | PT_CLOSEFIGURE : PT_LINETO) : PT_MOVETO;
            }
        }
    }
    path_free(d);
    d->path = n;
    d->path_open = 0;
    n->winding = 1;
    return TRUE;
}

EXPORT int WINAPI GetPath(HDC h, POINT *p, BYTE *t, int n)
{
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return -1;
    if (!n)
        return g->n;
    if (n < g->n) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    for (int i = 0; i < g->n; i++) {
        p[i].x = dpx(d, g->p[i].x);     /* in logical units */
        p[i].y = dpy(d, g->p[i].y);
        t[i] = g->t[i];
    }
    return g->n;
}

/* the region of the closed path, in device units; the path is used up */
EXPORT HRGN WINAPI PathToRegion(HDC h)
{
    struct dc *d = dc_get(h);
    struct gpath *g = d ? closed_path(d) : NULL;
    if (!g)
        return NULL;
    INT counts[2048];
    int k = figures(g, counts, 2048);
    HRGN r = CreatePolyPolygonRgn(g->p, counts, k, d->polyfill == WINDING || g->winding ? WINDING : ALTERNATE);
    path_free(d);
    return r;
}

EXPORT BOOL WINAPI SelectClipPath(HDC h, int mode)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_SELECTCLIPPATH, mode, 0, 0, 0, 0, 0, 0, 0), SelectClipPath(h, mode));
    HRGN r = PathToRegion(h);
    if (!r)
        return FALSE;
    int k = ExtSelectClipRgn(h, r, mode);
    DeleteObject(r);
    return k != ERROR;
}
