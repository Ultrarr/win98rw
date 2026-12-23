/* GDI32 for win98rw: how pens draw lines, and how polygons are filled.
 *
 * The rules follow what Windows 98 SE draws, measured pixel by pixel with
 * PENPROBE (docs/cleanroom/pens.md):
 *
 * - A line one pixel wide is drawn from its left end whatever its
 *   direction, and leaves out its original end point. Along x the row is
 *   y0 + dy*i/n rounded half down; along y the column is counted from the
 *   top end, rounded half toward that end's column.
 * - Styles repeat every 32 pixels (bits of mask below). The style counter
 *   starts at 0 for each LineTo and each Polyline, Polygon or Rectangle
 *   and grows by the pixels of every segment; a segment drawn right to
 *   left takes the pattern from its start point backwards.
 * - A pen wider than one device pixel is solid. Its nib is a square for
 *   widths up to 5 and a 16-sided polygon from 6. Every segment is the
 *   convex hull of the nib at both ends, and the whole line is the union
 *   of the segments, each pixel drawn once.
 * - A polygon edge gives one boundary per row from its top row to the row
 *   above its bottom: the top vertex on the first row; a steep edge the
 *   x at the row rounded half up; a flat edge the last pixel of the row's
 *   run of its line. Spans include the left boundary, not the right.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* floor(a / b) for b > 0 */
static long long fdiv(long long a, long long b)
{
    if (a == (int)a && b == (int)b) {   /* nearly always: one DIV instead of a library call */
        int n = (int)a, d = (int)b, q = n / d;
        return q - (n < 0 && q * d != n);
    }
    long long q = a / b;
    return (a % b && a < 0) ? q - 1 : q;
}

/* bit i: pixel i of the 32-pixel period is drawn in the pen's colour */
static const u32 masks[5] = { 0xFFFFFFFF, 0xFF00FFFF, 0x0F0F0F0F, 0xFF00F00F, 0xFF0F0F0F };

/* the device width of a pen: one for a cosmetic pen and width 0 */
int pen_width(struct dc *d, const struct pen *p)
{
    if (!p->width)
        return 1;
    return imax(1, iabs(lwx(d, p->width)));
}

/* ------------------------------------------------------------ the nib */

/* cos of (i + 0.5) * 22.5 degrees, i = 0..3, times 2^30 */
static const int cos16[4] = { 1053110176, 892783698, 596538995, 209476638 };

static int nib(int w, POINT *out)
{
    if (w <= 5) {
        int a = w / 2, b = w - a;
        out[0].x = -a; out[0].y = -a;
        out[1].x = b;  out[1].y = -a;
        out[2].x = b;  out[2].y = b;
        out[3].x = -a; out[3].y = b;
        return 4;
    }
    /* radius w / 2 (odd widths one more, clamped to the square of side w) */
    long long two_r = w + (w & 1);
    int lo = -((w + 1) / 2), hi = w / 2;
    for (int i = 0; i < 16; i++) {
        int q = i & 3;
        /* angle (i + 0.5) * 22.5: cos and sin from the first quadrant */
        int c = (i & 4) ? -cos16[3 - q] : cos16[q], s = (i & 4) ? cos16[q] : cos16[3 - q];
        if (i & 8) { c = -c; s = -s; }
        /* floor(r * cos + 0.5) with r = two_r / 2 */
        int x = (int)fdiv(two_r * c + (1LL << 30), 1LL << 31);
        int y = (int)fdiv(two_r * s + (1LL << 30), 1LL << 31);
        out[i].x = imax(lo, imin(hi, x));
        out[i].y = imax(lo, imin(hi, y));
    }
    return 16;
}

static int pt_less(POINT a, POINT b) { return a.x < b.x || (a.x == b.x && a.y < b.y); }
static long long cross(POINT o, POINT a, POINT b)
{
    return (long long)(a.x - o.x) * (b.y - o.y) - (long long)(a.y - o.y) * (b.x - o.x);
}

/* the convex hull of n <= 32 points (monotone chain), into out */
static int hull(POINT *p, int n, POINT *out)
{
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && pt_less(p[j], p[j - 1]); j--) {
            POINT t = p[j]; p[j] = p[j - 1]; p[j - 1] = t;
        }
    int k = 0;
    for (int i = 0; i < n; i++) {
        while (k >= 2 && cross(out[k - 2], out[k - 1], p[i]) <= 0)
            k--;
        out[k++] = p[i];
    }
    for (int i = n - 2, t = k + 1; i >= 0; i--) {
        while (k >= t && cross(out[k - 2], out[k - 1], p[i]) <= 0)
            k--;
        out[k++] = p[i];
    }
    return k - 1;
}

/* --------------------------------------------------------- polygon fill */

/* An edge from its top row y0 to the row above y1. The boundary of row y
 * is x0 on the first row, then x0 + dir_x * q, where q + rem / d is a
 * fraction that grows by step + add / d with each row: one division when
 * the edge is first met instead of one per row. */
struct edge {
    int x0, y0, x1, y1, dir;    /* dir: 1 drawn downwards, -1 upwards */
    int x, q, step, neg;        /* x: the boundary on the current row */
    u32 rem, add, d;
    struct edge *next;          /* the next one that starts on this row */
};

/* the boundary on row y >= y0, and the way to the next ones */
static void edge_start(struct edge *e, int y)
{
    long long k = (long long)y - e->y0, dx = (long long)e->x1 - e->x0, dy = (long long)e->y1 - e->y0;
    long long n = dx < 0 ? -dx : dx, a, b, c = 0;
    e->neg = 0;
    if (n <= dy) {              /* steep: x0 + dx * k / dy rounded half up */
        a = 2 * dx;
        b = dy;
    } else {                    /* flat: the last pixel of the row's run */
        a = 2 * n;
        b = n + 2 * dy - 1;
        c = 1;
        e->neg = dx < 0;
    }
    long long d = 2 * dy, v = a * k + b, q = fdiv(v, d), st = fdiv(a, d);
    u32 rem = (u32)(v - q * d), add = (u32)(a - st * d);
    if (d > 0x7FFFFFFF) {       /* an edge of 2^30 rows: the sum has to fit */
        d >>= 2;
        rem = (u32)((v - q * (2 * dy)) >> 2);
        add = (u32)((a - st * (2 * dy)) >> 2);
    }
    e->q = (int)(q - c);
    e->step = (int)st;
    e->rem = rem;
    e->add = add;
    e->d = (u32)d;
    e->x = k ? e->x0 + (e->neg ? -e->q : e->q) : e->x0;
}

static inline void edge_next(struct edge *e)
{
    e->q += e->step;
    e->rem += e->add;
    if (e->rem >= e->d) {
        e->rem -= e->d;
        e->q++;
    }
    e->x = e->neg ? e->x0 - e->q : e->x0 + e->q;
}

/* a span of a region's row; one that begins where the last one ends makes
 * that one longer */
static int row_put(struct area *a, int band, int x0, int x1, int y)
{
    if (a->n > band && x0 < x1 && a->r[a->n - 1].right == x0) {
        a->r[a->n - 1].right = x1;
        return 1;
    }
    return area_put(a, x0, y, x1, y + 1);
}

/* The spans go to the DC in brush f, or as rectangles into a (0: no memory).
 * With t the others may run between the rows. The edges are the call's own:
 * they stay as they are, and the rows go where the DC is by then. */
static int fill_rows(struct dc *d, const POINT *p, const INT *counts, int npoly, int mode, const struct brush_fill *f,
                     struct stroke *s, struct turns *t, struct area *a)
{
    int total = 0;
    for (int k = 0; k < npoly; k++)
        total += counts[k];
    if (total < 3)
        return 1;
    int vx0, vy0, vx1, vy1, ox = t ? t->ox : 0, oy = t ? t->oy : 0;
    if (a) {
        vy0 = -0x7FFFFFFF;
        vy1 = 0x7FFFFFFF;
    } else {
        gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
        vy0 -= oy;
        vy1 -= oy;
    }
    int above = 0, band = 0, ok = 1;
    int top = 0x7FFFFFFF, bottom = -0x7FFFFFFF;
    for (int i = 0; i < total; i++) {
        top = imin(top, p[i].y);
        bottom = imax(bottom, p[i].y);
    }
    int y0 = imax(top, vy0), y1 = imin(bottom, vy1);
    if (y0 >= y1)
        return 1;
    /* the edges, the ones in use from left to right, and where each row's
     * new ones are */
    struct edge *e = mem_alloc_raw((unsigned)total * (sizeof *e + sizeof e) + (unsigned)(y1 - y0) * sizeof e);
    if (!e)
        return 0;
    struct edge **act = (struct edge **)(e + total), **first = act + total;
    memset(first, 0, (unsigned)(y1 - y0) * sizeof *first);
    int na = 0;
    struct edge *n = e;
    const POINT *q = p;
    for (int k = 0; k < npoly; q += counts[k], k++)
        for (int i = 0; i < counts[k]; i++) {
            POINT a = q[i], b = q[i + 1 < counts[k] ? i + 1 : 0];
            if (a.y == b.y)
                continue;
            int down = a.y < b.y;
            if (down) { n->x0 = a.x; n->y0 = a.y; n->x1 = b.x; n->y1 = b.y; }
            else      { n->x0 = b.x; n->y0 = b.y; n->x1 = a.x; n->y1 = a.y; }
            n->dir = down ? 1 : -1;
            if (n->y1 <= y0 || n->y0 >= y1)
                continue;
            struct edge **in = &first[imax(n->y0, y0) - y0];
            n->next = *in;
            *in = n++;
        }
    struct brush_fill own;
    for (int y = y0; y < y1; y++) {
        int m = 0, old = na;
        for (struct edge *g = first[y - y0]; g; g = g->next)
            act[na++] = g;
        /* the order hardly changes from one row to the next */
        for (int i = 0; i < na; i++) {
            struct edge *g = act[i];
            if (i >= old)
                edge_start(g, y);
            else if (g->y1 <= y)
                continue;
            else
                edge_next(g);
            int j = m++, x = g->x;
            for (; j > 0 && (act[j - 1]->x > x || (act[j - 1]->x == x && act[j - 1]->dir > g->dir)); j--)
                act[j] = act[j - 1];
            act[j] = g;
        }
        na = m;
        if (mode == WINDING) {
            int w = 0, start = 0;
            for (int i = 0; i < m; i++) {
                int was = w;
                w += act[i]->dir;
                if (!was && w)
                    start = act[i]->x;
                else if (was && !w && a)
                    ok = ok && row_put(a, band, start, act[i]->x, y);
                else if (was && !w)
                    gdi_span(d, f, start + ox, act[i]->x + ox, y + oy);
            }
        } else {
            for (int i = 0; i + 1 < m; i += 2)
                if (a)
                    ok = ok && row_put(a, band, act[i]->x, act[i + 1]->x, y);
                else
                    gdi_span(d, f, act[i]->x + ox, act[i + 1]->x + ox, y + oy);
        }
        if (a) {
            area_band(a, &above, &band);
            continue;
        }
        if (y + 1 < y1 && turns_due(t)) {
            if (s ? !stroke_turn(s) : !draw_turn(t))
                break;
            d = t->d;
            ox = t->ox;
            oy = t->oy;
            if (!s) {
                prepare_shape(d, d->brush, &own);
                f = &own;
            }
        }
    }
    mem_free(e);
    return ok;
}

void fill98(struct dc *d, const POINT *p, const INT *counts, int npoly, int mode, const struct brush_fill *f,
            struct stroke *s, struct turns *t)
{
    if (!f->empty)
        fill_rows(d, p, counts, npoly, mode, f, s, t, NULL);
}

int polygon_area(struct area *a, const POINT *p, const INT *counts, int npoly, int mode)
{
    a->n = 0;
    int ok = fill_rows(NULL, p, counts, npoly, mode, NULL, NULL, NULL, a);
    area_fit(a);
    return ok;
}

/* ------------------------------------------------------------- strokes */

/* what the DC says about drawing with the pen of s */
static void stroke_look(struct stroke *s, struct dc *d, const struct pen *p)
{
    s->d = d;
    s->fg = dc_color(d, p->color);
    s->ink.solid = s->fg;
    s->bg = dc_color(d, d->bk);
    s->opaque = d->bkmode == OPAQUE;
    gdi_vis_box(d, &s->vx0, &s->vy0, &s->vx1, &s->vy1);
}

int stroke_begin(struct dc *d, struct stroke *s)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    memset(s, 0, sizeof *s);
    if (!o || o->u.pen.style == PS_NULL || d->rop2 == R2_NOP)
        return 0;
    const struct pen *p = &o->u.pen;
    s->w = pen_width(d, p);
    if (s->w > 1)
        s->nn = nib(s->w, s->nib);
    else
        s->mask = p->style >= PS_DASH && p->style <= PS_DASHDOTDOT ? masks[p->style] : 0xFFFFFFFF;
    stroke_look(s, d, p);
    if (s->w == 1 && d->s->is_screen) {
        cursor_hide();
        s->chip = 1;
    } else
        gdi_begin(d);
    return 1;
}

/* before pixels of the CPU's */
static inline void wait_chip(struct stroke *s)
{
    if (s->chip) {
        drv_sync();
        s->chip = 0;
    }
}

/* The pen keeps the width and the style it began with, and the style runs
 * on. */
int stroke_turn(struct stroke *s)
{
    if (!turns_due(s->t))
        return 1;
    s->d = NULL;
    if (!draw_turn(s->t))
        return 0;
    struct dc *d = s->t->d;
    struct gobj *o = obj_get(d->pen, O_PEN);
    if (!o)
        return 0;
    stroke_look(s, d, &o->u.pen);
    s->chip = d->s->is_screen;
    return 1;
}

/* May stroke_driver draw it? */
int stroke_solid(const struct stroke *s)
{
    return s->w == 1 && s->mask == 0xFFFFFFFF && s->d && s->d->s->is_screen && drv_can_line();
}

/* A solid polyline on the screen by the display driver, in each visible
 * rectangle it may touch, the points without the offset of s->t */
int stroke_driver(struct stroke *s, const POINT *p, int n)
{
    struct dc *d = s->d;
    POINT q[LINE_POINTS];
    RECT box, r;
    if (s->failed || n < 2 || n > LINE_POINTS || !stroke_solid(s))
        return 0;
    for (int i = 0; i < n; i++) {
        int x = q[i].x = p[i].x + (s->t ? s->t->ox : 0), y = q[i].y = p[i].y + (s->t ? s->t->oy : 0);
        if (x < -0x4000 || x > 0x4000 || y < -0x4000 || y > 0x4000)
            return 0;
        if (!i)
            rc_set(&box, x, y, x + 1, y + 1);
        box.left = imin(box.left, x);
        box.top = imin(box.top, y);
        box.right = imax(box.right, x + 1);
        box.bottom = imax(box.bottom, y + 1);
    }
    for (int i = 0; i < d->eff.n; i++)
        if (rc_and(&r, &d->eff.r[i], &box) && !drv_lines(&d->eff.r[i], q, n, s->fg, d->rop2))
            return 0;               /* a refusal: of the first rectangle */
    s->chip = 1;
    return 1;
}

static void thin(struct stroke *s, int x0, int y0, int x1, int y1)
{
    if (s->t) {
        x0 += s->t->ox; x1 += s->t->ox;
        y0 += s->t->oy; y1 += s->t->oy;
    }
    int flip = x1 < x0;
    int ax = flip ? x1 : x0, ay = flip ? y1 : y0, bx = flip ? x0 : x1, by = flip ? y0 : y1;
    long long dx = (long long)bx - ax, dy = (long long)by - ay, ady = dy < 0 ? -dy : dy;
    long long n = dx > ady ? dx : ady;
    if (!n)
        return;
    long long K = s->k;
    s->k = (int)((K + n) & 31);
    /* the style position of pixel i: c + d * i */
    long long c, step;
    if (!flip) {
        c = K - 8 * fdiv(K, 4);
        step = 1;
    } else {
        c = K - 8 * fdiv(K + n - 1, 4) + n;
        step = -1;
    }
    long long i0 = flip ? 1 : 0, i1 = flip ? n : n - 1;
    u32 mask = s->mask;
    if (mask == 0xFFFFFFFF && (ady == 0 || dx == 0)) {
        /* a solid horizontal or vertical line is a rectangle */
        RECT r;
        if (!ady)
            rc_set(&r, (int)(ax + i0), ay, (int)(ax + i1 + 1), ay + 1);
        else if (dy > 0)
            rc_set(&r, ax, (int)(ay + i0), ax + 1, (int)(ay + i1 + 1));
        else
            rc_set(&r, ax, (int)(ay - i1), ax + 1, (int)(ay - i0 + 1));
        fill_rect(s->d, &r, s->fg, s->d->rop2);
        s->chip = s->d->s->is_screen;
        return;
    }
    wait_chip(s);
    /* Pixel i is i steps along the longer side. Across it is off by
     * floor((2 * m * i + n - 1) / 2n), m the shorter side: on x lines
     * m has dy's sign, on y lines the steps are counted from the top end
     * and mirrored for a line to the left. The fraction err / den is kept
     * from pixel to pixel; for one that falls it is what is missing
     * to the next whole, so it always grows. */
    int along = dx >= ady, x, y, px, py, qx = 0, qy = 0;    /* p: every pixel, q: when the fraction is full */
    long long num, first;
    int falls;
    if (along) {
        /* clip i to the columns that can be drawn */
        i0 = i0 > (long long)s->vx0 - ax ? i0 : (long long)s->vx0 - ax;
        i1 = i1 < (long long)s->vx1 - 1 - ax ? i1 : (long long)s->vx1 - 1 - ax;
        if (i0 > i1)
            return;
        num = 2 * dy * i0 + n - 1;
        first = fdiv(num, 2 * n);
        x = (int)(ax + i0);
        y = ay + (int)first;
        px = 1;
        py = 0;
        falls = dy < 0;
        qy = falls ? -1 : 1;
    } else {
        int sy = dy > 0 ? 1 : -1;
        int tx = dy > 0 ? ax : bx, ty = dy > 0 ? ay : by;
        if (sy > 0) {
            i0 = i0 > (long long)s->vy0 - ay ? i0 : (long long)s->vy0 - ay;
            i1 = i1 < (long long)s->vy1 - 1 - ay ? i1 : (long long)s->vy1 - 1 - ay;
        } else {
            i0 = i0 > (long long)ay - (s->vy1 - 1) ? i0 : (long long)ay - (s->vy1 - 1);
            i1 = i1 < (long long)ay - s->vy0 ? i1 : (long long)ay - s->vy0;
        }
        if (i0 > i1)
            return;
        y = (int)(ay + sy * i0);
        num = 2 * dx * ((long long)y - ty) + n - 1;
        first = fdiv(num, 2 * n);
        x = sy > 0 ? tx + (int)first : tx - (int)first;
        px = 0;
        py = sy;
        falls = sy < 0;
        qx = 1;                         /* always drawn from the left */
    }
    long long den = 2 * n, err = num - first * den, inc = 2 * (along ? ady : dx);
    if (falls)
        err = den - 1 - err;
    while (den > 0x7FFFFFFF) {          /* a line of 2^30 pixels: the sums have to fit */
        den >>= 1;
        err >>= 1;
        inc >>= 1;
    }
    u32 e = (u32)err, de = (u32)inc, full = (u32)den;
    int count = (int)(i1 - i0) + 1;
    struct dc *d = s->d;
    struct surf *sf = d->s;
    const RECT *r = gdi_hit(d, NULL, x, y);
    int copy = d->rop2 == R2_COPYPEN, bypp = sf->bpp / 8;
    if (r && copy && (s->opaque || mask == 0xFFFFFFFF) && bypp && bypp != 3) {
        /* all in one visible rectangle: a store per pixel */
        int off = (int)fdiv(err + inc * (count - 1), den);
        if (rc_in(r, x + px * (count - 1) + qx * off, y + py * (count - 1) + qy * off)) {
            u8 *p = sf->bits + y * sf->pitch + x * bypp;
            int every = py * sf->pitch + px * bypp, more = every + qy * sf->pitch + qx * bypp;
            u32 v = s->fg, bg = s->bg, at = (u32)(c + step * i0);
#define WALK(T, V)                                                      \
            for (;;) {                                                  \
                *(T *)p = (T)(V);                                       \
                if (!--count)                                           \
                    break;                                              \
                e += de;                                                \
                if (e >= full) { e -= full; p += more; }                \
                else p += every;                                        \
            }
#define STYLED (at += (u32)step, mask >> ((at - (u32)step) & 31) & 1 ? v : bg)
            if (mask != 0xFFFFFFFF) {
                if (bypp == 1)
                    WALK(u8, STYLED)
                else if (bypp == 2)
                    WALK(u16, STYLED)
                else
                    WALK(u32, STYLED)
            } else if (bypp == 1)
                WALK(u8, v)
            else if (bypp == 2)
                WALK(u16, v)
            else
                WALK(u32, v)
#undef STYLED
#undef WALK
            return;
        }
    }
    u32 at = (u32)(c + step * i0), all = bpp_mask(sf->bpp);
    for (;;) {
        int on = mask >> (at & 31) & 1;
        if ((on || s->opaque) && (r = gdi_hit(d, r, x, y))) {
            u32 v = on ? s->fg : s->bg;
            if (copy)
                px_put(sf, x, y, v);
            else
                px_put(sf, x, y, rop2_apply(d->rop2, v, px_get(sf, x, y)) & all);
        }
        if (!--count)
            break;
        at += (u32)step;
        x += px;
        y += py;
        e += de;
        if (e >= full) {
            e -= full;
            x += qx;
            y += qy;
        }
    }
}

/* one pixel of a 1-pixel pen, the style counter moving on by one */
void stroke_pixel(struct stroke *s, int x, int y)
{
    if (!s->d || s->failed)
        return;
    wait_chip(s);
    int k = s->k - 8 * (s->k >> 2);     /* as a line one pixel long */
    if (s->mask >> (k & 31) & 1)
        gdi_plot(s->d, x, y, s->fg);
    else if (s->opaque)
        gdi_plot(s->d, x, y, s->bg);
    s->k = (s->k + 1) & 31;
}

/* the nib vertex (angle (k + 0.5) * 22.5 degrees, clockwise on screen
 * from the right) for a side facing nx, ny */
static int sector(long long nx, long long ny)
{
    long long ax = nx < 0 ? -nx : nx, ay = ny < 0 ? -ny : ny;
    int q = 2 * ay < ax ? 0 : ay < ax ? 1 : ay < 2 * ax ? 2 : 3;
    if (nx >= 0)
        return ny >= 0 ? q : 15 - q;
    return ny >= 0 ? 7 - q : 8 + q;
}

/* a wide segment: the nib at both ends and the band between them (a
 * square nib: their hull), kept for stroke_end */
static void wide(struct stroke *s, int x0, int y0, int x1, int y1)
{
    if (s->np + 40 > s->cap_p) {
        int cap = s->cap_p ? s->cap_p * 2 : 256;
        POINT *p = mem_alloc_raw((unsigned)cap * sizeof *p);
        INT *c = mem_alloc_raw((unsigned)(cap / 3) * sizeof *c);
        if (!p || !c) {
            mem_free(p);
            mem_free(c);
            s->failed = 1;
            return;
        }
        if (s->np) {
            memcpy(p, s->pts, (unsigned)s->np * sizeof *p);
            memcpy(c, s->cnt, (unsigned)s->nc * sizeof *c);
        }
        mem_free(s->pts);
        mem_free(s->cnt);
        s->pts = p;
        s->cnt = c;
        s->cap_p = cap;
    }
    if (s->nn == 4) {
        POINT both[8];
        for (int i = 0; i < 4; i++) {
            both[i].x = x0 + s->nib[i].x;
            both[i].y = y0 + s->nib[i].y;
            both[4 + i].x = x1 + s->nib[i].x;
            both[4 + i].y = y1 + s->nib[i].y;
        }
        int m = hull(both, 8, s->pts + s->np);
        s->np += m;
        s->cnt[s->nc++] = m;
        return;
    }
    /* A round nib at both ends, and between them the band from the nib
     * vertex for the direction a side faces, by its sector of 22.5
     * degrees with sides at slopes 1/2, 1 and 2 (not the hull: an odd
     * nib's clamped vertices leave the band narrower). */
    for (int e = 0; e < 2; e++) {
        POINT *o = s->pts + s->np;
        for (int i = 0; i < 16; i++) {
            o[i].x = (e ? x1 : x0) + s->nib[i].x;
            o[i].y = (e ? y1 : y0) + s->nib[i].y;
        }
        s->np += 16;
        s->cnt[s->nc++] = 16;
        if (x0 == x1 && y0 == y1)
            return;
    }
    long long dx = (long long)x1 - x0, dy = (long long)y1 - y0;
    const POINT *a = &s->nib[sector(-dy, dx)], *b = &s->nib[sector(dy, -dx)];
    POINT *o = s->pts + s->np;
    /* the nib's turn: its vertices go clockwise on screen */
    o[0].x = x0 + a->x; o[0].y = y0 + a->y;
    o[1].x = x0 + b->x; o[1].y = y0 + b->y;
    o[2].x = x1 + b->x; o[2].y = y1 + b->y;
    o[3].x = x1 + a->x; o[3].y = y1 + a->y;
    long long area = 0;
    for (int i = 0; i < 4; i++)
        area += (long long)o[i].x * o[(i + 1) & 3].y - (long long)o[(i + 1) & 3].x * o[i].y;
    if (area < 0) {
        POINT t = o[1];
        o[1] = o[3];
        o[3] = t;
    }
    s->np += 4;
    s->cnt[s->nc++] = 4;
}

void stroke_seg(struct stroke *s, int x0, int y0, int x1, int y1)
{
    if (!s->d || s->failed)
        return;
    POINT p[2] = { { x0, y0 }, { x1, y1 } };
    if (s->w > 1)
        wide(s, x0, y0, x1, y1);
    else if (!stroke_driver(s, p, 2))
        thin(s, x0, y0, x1, y1);
}

void stroke_end(struct stroke *s)
{
    if (s->nc && s->d)
        fill98(s->d, s->pts, s->cnt, s->nc, WINDING, &s->ink, s, s->t);
    mem_free(s->pts);
    mem_free(s->cnt);
    s->pts = NULL;
    s->cnt = NULL;
    s->np = s->nc = s->cap_p = 0;
}

/* a polyline of n surface points (closed: back to the first); with t the
 * others may run between the segments */
void stroke_poly(struct dc *d, const POINT *p, int n, int closed, struct turns *t)
{
    struct stroke s;
    if (n < 1 || !stroke_begin(d, &s))
        return;
    s.t = t;
    POINT q[LINE_POINTS];
    if (closed && n < LINE_POINTS && stroke_solid(&s)) {
        memcpy(q, p, (u32)n * sizeof *p);
        q[n] = p[0];
        if (stroke_driver(&s, q, n + 1))
            return;
    }
    for (int i = 1; i < n && stroke_turn(&s); i++)
        stroke_seg(&s, p[i - 1].x, p[i - 1].y, p[i].x, p[i].y);
    if (closed && n > 1)
        stroke_seg(&s, p[n - 1].x, p[n - 1].y, p[0].x, p[0].y);
    stroke_end(&s);
}
