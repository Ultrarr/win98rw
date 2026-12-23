/* GDI32 for win98rw: arcs.
 *
 * Arcs, pies, chords and rounded rectangles are flattened into polygons
 * of the ellipse (more points for bigger ones) and drawn as polylines and
 * polygons. Paths and Bezier curves are in path.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* ------------------------------------------------------------- numbers */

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
    if (!o || o->u.pen.style != PS_INSIDEFRAME)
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
    return o && o->u.pen.style != PS_NULL && pen_width(d, &o->u.pen) <= 1;
}

/* a wide pen of CreatePen: the outline pixels joined as a polyline */
static int ring_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return o && o->u.pen.style != PS_NULL && !o->u.pen.ext;
}

/* the point of the ellipse with the radii a, b in the direction (dx, dy) */
static void from_centre(double dx, double dy, double a, double b, double *px, double *py)
{
    double s = dx * dx / (a * a) + dy * dy / (b * b), f = s > 0 ? 1 / sq_root(s) : 0;
    *px = s > 0 ? dx * f : a;
    *py = dy * f;
}

/* The outline pixel nearest to (fx, fy), in 1/4096 of a pixel; pie: as
 * ring_arc says below. It is less than REACH pixels away along x and y, so
 * only what lies there is measured; all of them if nothing does. From one
 * pixel to the next the outline goes one row and column at most, so a
 * pixel further away tells how many there are to skip. */
#define REACH 3
static int ring_nearest(const struct ring_arc *ra, int fx, int fy, int pie)
{
    int left = (fx >> 12) - REACH, top = (fy >> 12) - REACH;
    for (int all = 0; ; all = 1) {
        s64 best = 0;
        int at = -1;
        const POINT *p = ra->ring, *z = p;
        for (int i = 0, away; i < ra->n; i += away, p += away) {
            if (!all) {
                away = imax(iabs(2 * (p->x - left) - (2 * REACH + 1)), iabs(2 * (p->y - top) - (2 * REACH + 1)));
                away = (away - 2 * REACH) >> 1; /* rows or columns outside */
                if (away > 0)
                    continue;
            }
            away = 1;
            int ex = iabs(p->x * 4096 - fx), ey = iabs(p->y * 4096 - fy);
            s64 e = !pie ? (s64)ex * ex + (s64)ey * ey : ex > ey ? ex : ey;
            if (at < 0 || e < best || (pie && e == best && (p->x > z->x || (p->x == z->x && p->y > z->y)))) {
                best = e;
                at = i;
                z = p;
            }
        }
        if (all || (at >= 0 && best < (pie ? (s64)REACH * 4096 : (s64)(REACH * 4096) * (REACH * 4096))))
            return at;
    }
}

static int ring_arc(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2,
                    int pie, struct ring_arc *ra)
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
    ra->c.x = (q.left + q.right - 1) >> 1;
    ra->c.y = (q.top + q.bottom - 1) >> 1;
    int xs[2] = { lx(d, x1), lx(d, x2) }, ys[2] = { ly(d, y1), ly(d, y2) }, at[2];
    for (int k = 0; k < 2; k++) {
        double px, py;
        from_centre(xs[k] - cx, ys[k] - cy, a, bb, &px, &py);
        /* the point for the lines and styled arcs: twice its offset
         * from the centre cut toward it, then halved rounding up */
        POINT *pt = k ? &ra->pe : &ra->ps;
        pt->x = (q.left + q.right + (int)(2 * px) + 1) >> 1;
        pt->y = (q.top + q.bottom + (int)(2 * py) + 1) >> 1;
        /* The nearest outline pixel. For Arc by the distance to the
         * pixels' centres, a little to the lower right. For
         * Pie and Chord by the longer of the distances along x and y, of
         * equal ones the one more to the right, then further down; the
         * radial starts from the middle pixel then, and the quarter pixel
         * is what fits Windows 98's choice. */
        if (pie)
            from_centre(xs[k] - ra->c.x, ys[k] - ra->c.y, a, bb, &px, &py);
        px += cx;
        py += cy;
        px += pie ? -0.25 : 0.01;
        py += pie ? -0.25 : 0.01;
        /* in 1/4096 of a pixel */
        int fx = (int)(px * 4096) - 2048, fy = (int)(py * 4096) - 2048;
        at[k] = ring_nearest(ra, fx, fy, pie);
    }
    ra->i = at[0];
    ra->m = (at[1] - at[0] + ra->n) % ra->n;
    return 1;
}

/* the outline pixels from the start; with_end: the end one too */
static void ring_draw(struct stroke *s, const struct ring_arc *ra, int with_end)
{
    int m = ra->m ? ra->m + with_end : ra->n, first = imin(m, ra->n - ra->i);
    stroke_pixels(s, ra->ring + ra->i, first);
    stroke_pixels(s, ra->ring, m - first);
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

/* The brush of a pie or chord: the rows it fills in the whole ellipse, cut
 * by the lines between the outline's pixels at the ends (and the centre).
 * As a polygon: along the ellipse's left and right edges in steps of the
 * rows, counterclockwise from the start. */
static void ring_fill(struct dc *d, const struct ring_arc *ra, int pie)
{
    struct area a;
    area_init(&a);
    if (!gdi_ell_area(&a, ra->q.left, ra->q.top, ra->q.right, ra->q.bottom, -1, -1) || !a.n) {
        area_free(&a);
        return;
    }
    POINT *p = mem_alloc_raw((unsigned)(6 * a.n + 8) * sizeof *p);
    if (p) {
        const POINT s = ra->ring[ra->i], e = ra->ring[(ra->i + ra->m) % ra->n];
        int mid = ra->q.left + ra->q.right, n = 0, y = s.y, left = 2 * s.x + 1 < mid, e_left = 2 * e.x + 1 < mid;
        int ahead = ra->m && left == e_left && (e.y == s.y ? ra->m <= ra->n / 2 : left ? e.y > s.y : e.y < s.y);
        p[n++] = s;
        for (int part = 0; part < 3; part++, left = !left) {
            int last = part ? left == e_left : ahead;
            int end = last ? e.y : left ? ra->q.bottom - 1 : ra->q.top;
            for (int k = 0; k < a.n; k++) {
                const RECT *r = &a.r[left ? k : a.n - 1 - k];
                int y0 = left ? imax(r->top, y) : imin(r->bottom, y), y1 = left ? imin(r->bottom, end) : imax(r->top, end);
                if (left ? y0 >= y1 : y0 <= y1)
                    continue;
                p[n].x = p[n + 1].x = left ? r->left : r->right;
                p[n++].y = y0;
                p[n++].y = y1;
            }
            y = end;
            if (last)
                break;
        }
        p[n++] = e;
        if (pie)
            p[n++] = ra->c;
        struct brush_fill f;
        prepare_shape(d, d->brush, &f);
        gdi_begin(d);
        fill98(d, p, &n, 1, ALTERNATE, &f, NULL, NULL);
    }
    mem_free(p);
    area_free(&a);
}

/* the outline pixels from the start to the end joined as a polyline, for a
 * wide pen */
static void ring_wide(struct stroke *s, const struct ring_arc *ra)
{
    int m = ra->m ? ra->m + 1 : ra->n;
    const POINT *a = &ra->ring[ra->i];
    if (m == 1)
        stroke_seg(s, a->x, a->y, a->x, a->y);
    for (int k = 1; k < m; k++) {
        const POINT *z = &ra->ring[(ra->i + k) % ra->n];
        stroke_seg(s, a->x, a->y, z->x, z->y);
        a = z;
    }
}

/* Pie and Chord: the brush, then the arc and the lines from its ends to
 * the centre or to each other */
static void sector(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2, int pie)
{
    struct ring_arc ra;
    struct stroke s;
    int thin = thin_pen(d);
    inside_frame(d, &l, &t, &r, &b, ring_pen(d));
    if (!ring_arc(d, l, t, r, b, x1, y1, x2, y2, 1, &ra))
        return;
    ring_fill(d, &ra, pie);
    if (stroke_begin(d, &s)) {
        POINT from = ra.ring[ra.i], to = ra.ring[(ra.i + ra.m) % ra.n];
        if (!thin) {
            ring_wide(&s, &ra);
        } else if (styled(d)) {
            from = ra.ps;
            to = ra.pe;
            ring_styled_arc(&s, &ra);
        } else {
            ring_draw(&s, &ra, 1);
        }
        if (pie) {
            stroke_seg(&s, to.x, to.y, ra.c.x, ra.c.y);
            stroke_seg(&s, ra.c.x, ra.c.y, from.x, from.y);
        } else {
            stroke_seg(&s, to.x, to.y, from.x, from.y);
        }
        if (thin)
            stroke_pixel(&s, from.x, from.y);
        else
            stroke_end(&s);
    }
    mem_free(ra.ring);
}

EXPORT_TURN BOOL WINAPI Arc(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (d->path_open)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ARC, l, t, r, b, x1, y1, x2, y2), Arc(h, l, t, r, b, x1, y1, x2, y2));
    struct ring_arc ra;
    if (thin_pen(d)) {
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, 0, &ra)) {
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
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, 0, &ra)) {
            if (stroke_begin(d, &s)) {
                ring_wide(&s, &ra);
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

/* Windows 98 has none of these three: the calls fail. An enhanced metafile
 * of another system may still hold them, and is played with the functions
 * below. */
EXPORT BOOL WINAPI ArcTo(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}
EXPORT BOOL WINAPI AngleArc(HDC h, int x, int y, DWORD r, FLOAT start, FLOAT sweep)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}
EXPORT BOOL WINAPI PolyDraw(HDC h, const POINT *p, const BYTE *t, int n)
{
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}

BOOL gdi_arcto(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ARCTO, l, t, r, b, x1, y1, x2, y2), gdi_arcto(h, l, t, r, b, x1, y1, x2, y2));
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
    if (d->path_open)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_PIE, l, t, r, b, x1, y1, x2, y2), Pie(h, l, t, r, b, x1, y1, x2, y2));
    sector(d, l, t, r, b, x1, y1, x2, y2, 1);
    return TRUE;
}

EXPORT_TURN BOOL WINAPI Chord(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (d->path_open)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_CHORD, l, t, r, b, x1, y1, x2, y2), Chord(h, l, t, r, b, x1, y1, x2, y2));
    sector(d, l, t, r, b, x1, y1, x2, y2, 0);
    return TRUE;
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
BOOL gdi_anglearc(HDC h, int x, int y, DWORD r, FLOAT start, FLOAT sweep)
{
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

BOOL gdi_polydraw(HDC h, const POINT *p, const BYTE *t, int n)
{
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
    MF_AGAIN(d, mf_polydraw(d, p, t, n), gdi_polydraw(h, p, t, n));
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

/* the corners are quarters of a w x h ellipse */
EXPORT_TURN BOOL WINAPI RoundRect(HDC h, int l, int t, int r, int b, int w, int hh)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (d->path_open)
        return FALSE;
    MF_AGAIN(d, mf_op(d, MFO_ROUNDRECT, l, t, r, b, w, hh, 0, 0), RoundRect(h, l, t, r, b, w, hh));
    if (r < l) { int z = l; l = r; r = z; }
    if (b < t) { int z = t; t = b; b = z; }
    w = iabs(w);
    hh = iabs(hh);
    if (w >= 2 && hh >= 2) {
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

/* ----------------------------------------------------- polygon filling */

void fill_polys(struct dc *d, const POINT *dev, const INT *counts, int npoly, struct turns *t)
{
    struct brush_fill f;
    prepare_shape(d, d->brush, &f);
    fill98(d, dev, counts, npoly, d->polyfill == WINDING ? WINDING : ALTERNATE, &f, NULL, t);
}
