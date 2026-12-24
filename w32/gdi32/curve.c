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
 * the outline Ellipse draws: counterclockwise on screen whatever the arc
 * direction, from the outline pixel at the start radial to the one at the
 * end radial. Pies and chords draw their lines from the same pixels, and
 * the pie's centre is the box's, rounded down. The outline is ring[i] to
 * ring[i + m] (mod n): m is n for all of it, 0 for nothing. */
struct ring_arc { POINT *ring; const u16 *edge; int n, i, m; POINT c; RECT q; };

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

/* The outline pixel at the radial through (x, y). It passes between two
 * that follow each other, or through the first of them: the one nearer to
 * (x, y) itself, of two as near the second for the start of an arc and the
 * first for its end. A step from one pixel to the next changes the product
 * that tells the sides apart by at most the radial's own size, which says
 * how many there are to skip. */
static int ring_at(const struct ring_arc *ra, int x, int y, int end)
{
    int dx = x - ra->c.x, dy = y - ra->c.y, n = ra->n;
    if (!dx && !dy)
        dx = 1;
    u32 step = (u32)iabs(dx) + (u32)iabs(dy);
    s64 side = 0;
    for (int i = 0, had = 0, away; i <= n; i += away) {
        const POINT *q = &ra->ring[i < n ? i : 0];
        s64 was = side;
        side = (s64)(q->y - ra->c.y) * dx - (s64)(q->x - ra->c.x) * dy;
        if (had && was >= 0 && side < 0) {
            const POINT *p = &ra->ring[i - 1];
            if ((s64)(p->x + q->x - 2 * ra->c.x) * dx + (s64)(p->y + q->y - 2 * ra->c.y) * dy > 0) {
                s64 d = (s64)(p->x - q->x) * ((s64)p->x + q->x - 2 * (s64)x) +
                        (s64)(p->y - q->y) * ((s64)p->y + q->y - 2 * (s64)y);
                return d < 0 || (!d && end) ? i - 1 : i < n ? i : 0;
            }
        }
        u64 off = (u64)(side < 0 ? -side : side);
        away = off >> 32 ? 1 : (int)((u32)off / step);
        away = away < 1 ? 1 : imin(away, imax(n - i, 1));
        had = away == 1;
    }
    return 0;
}

static int ring_arc(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2, struct ring_arc *ra)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    ra->ring = gdi_ell_ring(&q, 0, 0, &ra->n, &ra->edge);
    ra->q = q;
    if (!ra->ring || !ra->n) {
        mem_free(ra->ring);
        return 0;
    }
    ra->c.x = (q.left + q.right - 1) >> 1;
    ra->c.y = (q.top + q.bottom - 1) >> 1;
    int sx = lx(d, x1), sy = ly(d, y1), ex = lx(d, x2), ey = ly(d, y2);
    ra->i = ring_at(ra, sx, sy, 0);
    ra->m = ring_at(ra, ex, ey, 1) - ra->i;
    if (ra->m < 0)
        ra->m += ra->n;
    /* the same pixel for both: nothing if the end is a little further on */
    if (!ra->m && (s64)(sx - ra->c.x) * (ey - ra->c.y) >= (s64)(sy - ra->c.y) * (ex - ra->c.x))
        ra->m = ra->n;
    return 1;
}

/* the outline pixels from the start; with_end: the end one too */
static void ring_draw(struct stroke *s, const struct ring_arc *ra, int with_end)
{
    int m = ra->m && ra->m < ra->n ? ra->m + with_end : ra->m, first = imin(m, ra->n - ra->i);
    stroke_pixels(s, ra->ring + ra->i, first);
    stroke_pixels(s, ra->ring, m - first);
}

/* With a styled pen Windows 98 draws the outline as a polyline through
 * its pixels: a vertex where the step from pixel to pixel changes, and
 * at the pixels of the top and bottom rows and the left and right columns
 * in the middle columns x and rows y of the corners (both middle ones of an
 * ellipse of an even size). Pixels k0 to k0 + m (mod n) of the outline in
 * box q. */
struct axes { int x[2], y[2]; };

/* cw x ch: a rounded rectangle's corners; 0: an ellipse */
static void ring_axes(const RECT *q, int cw, int ch, struct axes *x)
{
    int w = q->right - q->left, h = q->bottom - q->top;
    cw = cw > 0 ? imin(cw, w) : w;
    ch = cw > 0 && ch > 0 ? imin(ch, h) : h;
    x->x[0] = (2 * q->right - cw - 1) >> 1;
    x->x[1] = (2 * q->left + cw) >> 1;
    x->y[0] = (2 * q->top + ch) >> 1;
    x->y[1] = (2 * q->bottom - ch - 1) >> 1;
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
            int axis = ((p->y == q->top || p->y == q->bottom - 1) && (p->x == x->x[0] || p->x == x->x[1])) ||
                       ((p->x == q->left || p->x == q->right - 1) && (p->y == x->y[0] || p->y == x->y[1]));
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

/* a styled arc: from the start pixel to the end pixel, without that one */
static void ring_styled_arc(struct stroke *s, const struct ring_arc *ra)
{
    struct axes x;
    ring_axes(&ra->q, 0, 0, &x);
    ring_poly(s, ra->ring, ra->n, ra->i, ra->m, &ra->q, &x);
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
    POINT *ring = gdi_ell_ring(&q, cw, ch, &n, NULL);
    struct stroke s;
    if (ring && n && stroke_begin(d, &s)) {
        struct axes x;
        ring_axes(&q, cw, ch, &x);
        int k0 = 0, start = !cw || ch >= q.bottom - q.top ? x.y[1] : x.y[0];
        for (int k = 0; k < n; k++)
            if (ring[k].x == q.right - 1 && ring[k].y == start)
                k0 = k;
        ring_poly(&s, ring, n, k0, n, &q, &x);
    }
    mem_free(ring);
}

/* The brush of a pie or chord: the rows it fills in the whole ellipse, cut
 * by the lines between the outline's pixels at the ends (and the centre).
 * As a polygon: along the ellipse's left and right edges in steps of the
 * rows, counterclockwise from the start. */
static void ring_fill(struct turns *t, const struct ring_arc *ra, int pie)
{
    struct dc *d = t->d;
    if (!ra->m)
        return;
    struct area a;
    area_init(&a);
    if (!gdi_ring_area(&a, &ra->q, ra->edge) || !a.n) {
        area_free(&a);
        return;
    }
    POINT *p = mem_alloc_raw((unsigned)(6 * a.n + 8) * sizeof *p);
    if (p) {
        const POINT s = ra->ring[ra->i], e = ra->ring[(ra->i + ra->m) % ra->n];
        int mid = ra->q.left + ra->q.right, n = 0, y = s.y, left = 2 * s.x + 1 < mid, e_left = 2 * e.x + 1 < mid;
        int ahead = ra->m < ra->n && left == e_left && (e.y == s.y ? ra->m <= ra->n / 2 : left ? e.y > s.y : e.y < s.y);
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
        fill98(d, p, &n, 1, ALTERNATE, &f, NULL, t);
    }
    mem_free(p);
    area_free(&a);
}

/* the outline pixels from the start to the end joined as a polyline, for a
 * wide pen */
static void ring_wide(struct stroke *s, const struct ring_arc *ra)
{
    const POINT *a = &ra->ring[ra->i];
    if (!ra->m)
        stroke_seg(s, a->x, a->y, a->x, a->y);
    for (int k = 1; k <= ra->m; k++) {
        const POINT *z = &ra->ring[(ra->i + k) % ra->n];
        if (!stroke_turn(s))
            break;
        stroke_seg(s, a->x, a->y, z->x, z->y);
        a = z;
    }
}

/* a radial through the middle pixel itself points nowhere: the call fails */
static int no_radial(struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    int cx = (q.left + q.right - 1) >> 1, cy = (q.top + q.bottom - 1) >> 1;
    return (lx(d, x1) == cx && ly(d, y1) == cy) || (lx(d, x2) == cx && ly(d, y2) == cy);
}

/* Pie and Chord: the brush, then the arc and the lines from its ends to
 * the centre or to each other */
static void sector(HDC h, struct dc *d, int l, int t, int r, int b, int x1, int y1, int x2, int y2, int pie, int program)
{
    struct ring_arc ra;
    struct turns w;
    turns_init(&w, h, d, program);
    struct stroke s;
    int thin = thin_pen(d);
    inside_frame(d, &l, &t, &r, &b, ring_pen(d));
    if (!ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra))
        return;
    ring_fill(&w, &ra, pie);
    d = w.d;
    if (d && stroke_begin(d, &s)) {
        s.t = &w;
        POINT from = ra.ring[ra.i], to = ra.ring[(ra.i + ra.m) % ra.n];
        if (!thin) {
            ring_wide(&s, &ra);
        } else if (styled(d)) {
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
    if (no_radial(d, l, t, r, b, x1, y1, x2, y2))
        return FALSE;
    struct ring_arc ra;
    if (thin_pen(d)) {
        struct stroke s;
        if (ring_arc(d, l, t, r, b, x1, y1, x2, y2, &ra)) {
            if (stroke_begin(d, &s)) {
                if (styled(d))
                    ring_styled_arc(&s, &ra);
                else
                    ring_draw(&s, &ra, 0);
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
                struct turns w;
                turns_init(&w, h, d, turn_);
                s.t = &w;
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
    if (no_radial(d, l, t, r, b, x1, y1, x2, y2))
        return FALSE;
    sector(h, d, l, t, r, b, x1, y1, x2, y2, 1, turn_);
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
    if (no_radial(d, l, t, r, b, x1, y1, x2, y2))
        return FALSE;
    sector(h, d, l, t, r, b, x1, y1, x2, y2, 0, turn_);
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
    struct gobj *o = obj_get(d->pen, O_PEN);
    const struct pen *p = o ? &o->u.pen : NULL;
    int pw = p && p->style != PS_NULL ? pen_width(d, p) : 1;
    struct turns go;
    turns_init(&go, h, d, turn_);
    if ((w >= 2 && hh >= 2) || (pw > 1 && w && hh)) {   /* a wide pen rounds any corner on the outside */
        if (!p || p->style == PS_NULL || (pw <= 1 && (p->style == PS_SOLID || p->style == PS_INSIDEFRAME)))
            return gdi_rounded(&go, l, t, r, b, w, hh, 0);
        if (pw <= 1 && styled(d)) {
            gdi_rounded(&go, l, t, r, b, w, hh, 1);
            if (go.d)
                gdi_styled_ring(go.d, l, t, r, b, w, hh);
            return TRUE;
        }
        if (pw > 1) {
            /* the brush inside, then the pen's ring */
            gdi_rounded(&go, l, t, r, b, w, hh, 1);
            o = go.d ? obj_get(go.d->pen, O_PEN) : NULL;
            if (o)
                gdi_ring(go.d, l, t, r, b, w, hh, &o->u.pen, pw);
            return TRUE;
        }
    }
    w = imin(w, r - l);
    hh = imin(hh, b - t);
    if (w < 2 || hh < 2)
        return Rectangle(h, l, t, r, b);
    POINT e[256], v[256];
    int n = ellipse_points(d, 0, 0, w, hh, e, 256), m = 0;
    /* quarter by quarter, counterclockwise from 3 o'clock: top right,
     * top left, bottom left, bottom right; the polygon's edges between
     * them are the straight sides */
    for (int k = 0; k < n; k++) {
        int q = k * 4 / n;
        int ox = q == 0 || q == 3 ? r - w : l, oy = q < 2 ? t : b - hh;
        v[m].x = e[k].x + ox;
        v[m].y = e[k].y + oy;
        m++;
    }
    return Polygon(h, v, m);
}

/* ----------------------------------------------------- polygon filling */

void fill_polys(struct dc *d, const POINT *dev, const INT *counts, int npoly, struct turns *t)
{
    struct brush_fill f;
    prepare_shape(d, d->brush, &f);
    fill98(d, dev, counts, npoly, d->polyfill == WINDING ? WINDING : ALTERNATE, &f, NULL, t);
}
