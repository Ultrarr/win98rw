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
 *   widths up to 5 and a 16-sided polygon from 6. Every segment is one
 *   polygon: half the nib at one end, half at the other, and the sides
 *   between them. The whole line is the union of the segments, each pixel
 *   drawn once.
 * - A polygon edge gives one boundary per row from its top row to the row
 *   above its bottom: the top vertex on the first row; a steep edge the
 *   x at the row rounded half up; a flat edge the last pixel of the row's
 *   run of its line. Spans include the left boundary, not the right.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "../lib/portio.h"
#include "walk.h"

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
    /* Radius w / 2, the vertices rounded to the nearest pixel, but the nib
     * is w pixels from side to side: the outermost ones to the left and
     * the top are that far from those to the right and the bottom. */
    int hi = (int)(((long long)w * cos16[0] + (1 << 30)) >> 31);
    for (int i = 0; i < 16; i++) {
        /* angle (i + 0.5) * 22.5: cos and sin from the first quadrant */
        int q = i & 3, c = i & 4 ? 3 - q : q, sn = 3 - c;
        int x = c ? (int)(((long long)w * cos16[c] + (1 << 30)) >> 31) : hi;
        int y = sn ? (int)(((long long)w * cos16[sn] + (1 << 30)) >> 31) : hi;
        out[i].x = ((i + 4) & 8) == 0 ? x : c ? -x : hi - w;
        out[i].y = i < 8 ? y : sn ? -y : hi - w;
    }
    return 16;
}

/* --------------------------------------------------------- polygon fill */

/* An edge from its top row y0 to the row above y1. The boundary of row y
 * is x0 on the first row, then x0 + q (a flat edge to the left: x0 - q),
 * where q + rem / d is a fraction that grows by a fixed one with each row:
 * the divisions are done when the edge is first met, not on every row. */
struct edge {
    int x0, y0, x1, y1, dir;    /* dir: 1 drawn downwards, -1 upwards */
    int x, late;                /* the boundary on the current row; what the next step begins from is late further */
    int step, carry;            /* what x grows by, and by how much more when rem gets to 0 */
    int rem;                    /* the fraction less a whole one: -d to -1 */
    u32 add, d;
    struct edge *next;          /* the next one that starts on this row */
};

/* the boundary on row y >= y0, and the way to the next ones */
static void edge_start(struct edge *e, int y)
{
    int q, st;
    u32 rem, add, d;
    e->x = e->x0;
    e->late = 0;
    if (e->x1 == e->x0) {
        e->step = e->carry = 0;
        e->rem = -1;
        e->add = 0;
        e->d = 1;
        return;
    }
    long long k = (long long)y - e->y0, dx = (long long)e->x1 - e->x0, dy = (long long)e->y1 - e->y0;
    long long n = dx < 0 ? -dx : dx, a, b;
    int neg = 0, c = 0;
    if (n <= dy) {              /* steep: x0 + dx * k / dy rounded half up */
        a = 2 * dx;
        b = dy;
    } else {                    /* flat: the last pixel of the row's run */
        a = 2 * n;
        b = n + 2 * dy - 1;
        c = 1;
        neg = dx < 0;
    }
    if (n < 0x4000 && dy < 0x4000) {    /* the sums fit in 32 bits */
        int d1 = 2 * (int)dy, a1 = (int)a, v = a1 * (int)k + (int)b;
        q = c || k ? v / d1 : 0;
        rem = (u32)(v - q * d1);
        if ((int)rem < 0) {
            q--;
            rem += (u32)d1;
        }
        st = c ? a1 / d1 : a1 == d1 ? 1 : a1 < 0 ? -1 : 0;
        add = (u32)(a1 - st * d1);
        d = (u32)d1;
    } else {
        long long d2 = 2 * dy, v = a * k + b, ql = fdiv(v, d2), sl = fdiv(a, d2);
        rem = (u32)(v - ql * d2);
        add = (u32)(a - sl * d2);
        d = (u32)d2;
        if (d2 > 0x7FFFFFFF) {  /* an edge of 2^30 rows: the sum has to fit */
            d = (u32)(d2 >> 2);
            rem = (u32)((v - ql * d2) >> 2);
            add = (u32)((a - sl * d2) >> 2);
        }
        q = (int)ql;
        st = (int)sl;
    }
    q -= c;
    e->step = neg ? -st : st;
    e->carry = neg ? -1 : 1;
    e->rem = (int)(rem - d);
    e->add = add;
    e->d = d;
    if (k)
        e->x += neg ? -q : q;
    else
        e->late = neg ? -q : q;
}

/* the boundary one row further down */
static inline __attribute__((always_inline)) int edge_next(struct edge *e)
{
    int x = e->x + e->step, rem = e->rem + (int)e->add;
    if (rem >= 0) {
        rem -= (int)e->d;
        x += e->carry;
    }
    e->rem = rem;
    return e->x = x;
}

/* The edges in use by their boundaries, of equal ones those drawn upwards
 * first; those equal in both stay as they are. */
static void edges_sort(struct edge **act, int n)
{
    for (int i = 1; i < n; i++) {
        struct edge *g = act[i];
        int j = i, x = g->x;
        for (; j > 0 && (act[j - 1]->x > x || (act[j - 1]->x == x && act[j - 1]->dir > g->dir)); j--)
            act[j] = act[j - 1];
        act[j] = g;
    }
}

/* The edges between which a row is filled, in pairs; how many edges */
static int edges_pair(struct edge **pair, struct edge **act, int n, int mode)
{
    int m = 0, w = 0;
    if (mode != WINDING) {
        for (; m < (n & ~1); m++)
            pair[m] = act[m];
        return m;
    }
    for (int i = 0; i < n; i++) {
        int was = w;
        w += act[i]->dir;
        if (!was != !w)
            pair[m++] = act[i];
    }
    return m & ~1;
}

/* The spans of a region's row as its next band, from *band on, or as one
 * row more of the band before (from *above on) if the columns are the
 * same; a span that begins where the last one ends makes that one longer.
 * a has room for them. */
static inline void rows_area(struct area *a, struct edge *const *pair, int n, int y, int *above, int *band)
{
    RECT *first = &a->r[*band], *r = first;
    for (struct edge *const *e = pair + n; pair < e; pair += 2) {
        int x0 = pair[0]->x, x1 = pair[1]->x;
        if (x0 >= x1)
            continue;
        if (r > first && r[-1].right == x0) {
            r[-1].right = x1;
            continue;
        }
        rc_set(r, x0, y, x1, y + 1);
        r++;
    }
    int m = (int)(r - first);
    if (!m)
        return;
    RECT *was = &a->r[*above];
    if (first - was == m && was->bottom == y) {
        int i = 0;
        while (i < m && was[i].left == first[i].left && was[i].right == first[i].right)
            i++;
        if (i == m) {
            for (i = 0; i < m; i++)
                was[i].bottom = y + 1;
            return;
        }
    }
    *above = *band;
    a->n = *band += m;
}

#define FILL_SPANS 64                   /* handed over at once */

/* The rows from y to before stop in which no edge begins or ends and every
 * two of the n edges in use bound a span: as bands to *r (area) or as
 * spans to *v, (ox, oy) off. The first row not done; *mixed: that one has
 * its edges on it, but no longer in order. */
static inline __attribute__((always_inline)) int rows_steady(struct edge **act, int n, int y, int stop, int *mixed,
                                                             int area, RECT **r, struct span **v, int ox, int oy)
{
    RECT *o = *r;
    struct span *u = *v;
    struct edge **e = act + n;
    int row = y + oy;
    for (int again = 0; y < stop; y++, row++) {
        int last = -0x7FFFFFFF, moved = again ^ 1;
        RECT *w = o;
        struct span *z = u;
        for (struct edge **q = act; q < e; q += 2) {
            struct edge *g = q[0];
            int x = g->x, x0 = edge_next(g);
            if (x0 != x)
                moved = 1;
            g = q[1];
            x = g->x;
            int x1 = edge_next(g);
            if (x1 != x)
                moved = 1;
            if (x0 <= last || x1 <= x0) {
                for (q += 2; q < e; q++)
                    edge_next(*q);
                *mixed = 1;
                goto out;
            }
            last = x1;
            if (area) {
                w->left = x0;
                w->right = x1;
                w++;
            } else {
                z->x0 = x0 + ox;
                z->x1 = x1 + ox;
                z->y = row;
                z++;
            }
        }
        if (!area) {
            u = z;
        } else if (moved) {
            for (; o < w; o++) {
                o->top = y;
                o->bottom = y + 1;
            }
            again = 1;
        } else {
            for (RECT *b = o - (n >> 1); b < o; b++)
                b->bottom = y + 1;
        }
    }
out:
    *r = o;
    *v = u;
    return y;
}

/* The same into a, which has the room, with its last bands as rows_area
 * has them */
static __attribute__((noinline)) int area_steady(struct area *a, struct edge **act, int n, int y, int stop, int *mixed, int *above, int *band)
{
    int m = n >> 1;
    RECT *r = &a->r[a->n], *was = r;
    struct span *none = NULL;
    y = rows_steady(act, n, y, stop, mixed, 1, &r, &none, 0, 0);
    int k = (int)(r - was);
    if (!k)
        return y;
    a->n += m;                          /* the first may go on with the band above */
    area_band(a, above, band);
    if (a->n == (int)(was - a->r)) {
        /* it does: the bottom of that one is the first's */
        k -= m;
        memmove(was, was + m, (unsigned)k * sizeof *was);
        if (!k)
            return y;
    } else {
        k -= m;
    }
    if (k) {
        a->n += k;
        *band = a->n;
        *above = a->n - m;
    }
    return y;
}

static __attribute__((noinline)) int spans_steady(struct span **v, struct edge **act, int n, int y, int stop, int *mixed, int ox, int oy)
{
    RECT *none = NULL;
    return rows_steady(act, n, y, stop, mixed, 0, &none, v, ox, oy);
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
    /* the edges, the ones in use from left to right, those that bound the
     * spans, and where each row's new ones are */
    struct edge *e = mem_alloc_raw((unsigned)total * (sizeof *e + 2 * sizeof e) + (unsigned)(y1 - y0) * sizeof e);
    if (!e)
        return 0;
    struct edge **act = (struct edge **)(e + total), **pair = act + total, **first = pair + total;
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
    struct span row[FILL_SPANS];
    if (a && !area_room(a, imin(y1 - y0, 256))) {
        mem_free(e);
        return 0;
    }
    int same = y0, np = 0, ns = 0;      /* below row same the edges in use may be others */
    for (int y = y0; ok && y < y1; y++) {
        struct edge *g = first[y - y0];
        int mixed = 0;
        if (g || y >= same) {
            int m = 0;
            same = y1;
            for (int i = 0; i < na; i++) {
                struct edge *o = act[i];
                if (o->y1 <= y)
                    continue;
                same = imin(same, o->y1);
                o->x += o->late;
                o->late = 0;
                edge_next(o);
                act[m++] = o;
            }
            na = m;
            mixed = 1;
            for (; g; g = g->next) {
                edge_start(g, y);
                same = y + 1;
                act[na++] = g;
            }
        } else if (np && np == na) {
            /* on to the next row where an edge begins or ends, or until
             * the room for the spans is used up */
            int stop = y + 1, most = same;
            if (a) {
                if (!area_room(a, a->n + (imin(same - y, 64) + 1) * (np >> 1))) {
                    ok = 0;
                    break;
                }
                most = imin(same, y + 64);
            } else if (np <= FILL_SPANS / 4) {
                if (ns + np > FILL_SPANS) {
                    gdi_spans(d, f, row, ns);
                    ns = 0;
                }
                most = imin(same, y + (FILL_SPANS - ns) / (np >> 1));
            } else {
                goto each;
            }
            while (stop < most && !first[stop - y0])
                stop++;
            if (a) {
                y = area_steady(a, act, na, y, stop, &mixed, &above, &band);
            } else {
                struct span *v = &row[ns];
                y = spans_steady(&v, act, na, y, stop, &mixed, ox, oy);
                ns = (int)(v - row);
            }
            if (!mixed) {
                y--;
                if (a)
                    continue;
                goto turn;
            }
        } else {
        each:;
            /* the order hardly changes from one row to the next */
            int last = -0x7FFFFFFF;
            for (int i = 0; i < na; i++) {
                int x = edge_next(act[i]);
                mixed |= x <= last;
                last = x;
            }
        }
        if (mixed) {
            edges_sort(act, na);
            np = edges_pair(pair, act, na, mode);
        }
        if (a) {
            if (a->cap - a->n < np >> 1 && !area_room(a, a->n + (np >> 1)))
                ok = 0;
            else
                rows_area(a, pair, np, y, &above, &band);
            continue;
        }
        for (int i = 0; i < np; i += 2) {
            int l = pair[i]->x, r = pair[i + 1]->x;
            if (l >= r)
                continue;
            if (ns == FILL_SPANS) {
                gdi_spans(d, f, row, ns);
                ns = 0;
            }
            row[ns].x0 = l + ox;
            row[ns].x1 = r + ox;
            row[ns++].y = y + oy;
        }
turn:
        if (y + 1 < y1 && turns_due(t)) {
            gdi_spans(d, f, row, ns);
            ns = 0;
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
    if (ns)
        gdi_spans(d, f, row, ns);
    mem_free(e);
    return ok;
}

void fill98(struct dc *d, const POINT *p, const INT *counts, int npoly, int mode, const struct brush_fill *f,
            struct stroke *s, struct turns *t)
{
    if (f->empty)
        return;
    if (gdi_told(d)) {
        int n = 0;
        for (int i = 0; i < npoly; i++)
            n += counts[i];
        if (n > 0) {                    /* the box itself; an outline adds its own */
            RECT box = { p->x, p->y, p->x, p->y };
            for (int i = 1; i < n; i++)
                rc_set(&box, imin(box.left, p[i].x), imin(box.top, p[i].y),
                       imax(box.right, p[i].x), imax(box.bottom, p[i].y));
            gdi_over(d, &box);
        }
    }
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
    s->ink.solid = s->flip = s->fg;
    s->keep = 0;
    if (d->rop2 != R2_COPYPEN) {
        u32 all = d->s->bpp == 32 ? 0xFFFFFFFF : bpp_mask(d->s->bpp);
        s->flip = rop2_apply(d->rop2, s->fg, 0) & all;
        s->keep = (rop2_apply(d->rop2, s->fg, all) & all) ^ s->flip;
    }
    s->bg = s->mask == 0xFFFFFFFF ? 0 : dc_color(d, d->bk);   /* between the dashes */
    s->opaque = d->bkmode == OPAQUE;
    gdi_vis_box(d, &s->vx0, &s->vy0, &s->vx1, &s->vy1);
    s->r = NULL;
}

int stroke_begin(struct dc *d, struct stroke *s) { return stroke_start(d, s, NULL, 0); }

int stroke_start(struct dc *d, struct stroke *s, const POINT *at, int n)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    s->t = NULL;
    s->k = s->failed = s->chip = 0;
    s->mask = 0xFFFFFFFF;
    memset(&s->ink, 0, __builtin_offsetof(struct brush_fill, tile));
    s->nn = s->np = s->cap_p = 0;
    s->pts = NULL;
    if (!o || o->u.pen.style == PS_NULL || d->rop2 == R2_NOP)
        return 0;
    const struct pen *p = &o->u.pen;
    s->w = pen_width(d, p);
    if (s->w > 1)
        s->nn = nib(s->w, s->nib);
    else
        s->mask = p->style >= PS_DASH && p->style <= PS_DASHDOTDOT ? masks[p->style] : 0xFFFFFFFF;
    stroke_look(s, d, p);
    if (at && s->w == 1)
        gdi_over_points(d, at, n);
    else if (s->w == 1)
        gdi_over(d, NULL);              /* a wide one: wide_end */
    if (s->w == 1 && on_chip(d->s)) {
        gdi_chip(d->s);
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
    s->chip = on_chip(d->s);
    return 1;
}

/* May stroke_driver draw it? A chip and the CPU take different pixels for
 * some lines. Windows 98 has bitmaps of 16 bits a pixel in memory. */
int stroke_solid(const struct stroke *s)
{
    return s->w == 1 && s->mask == 0xFFFFFFFF && s->d && drv_can_line() &&
           (s->d->s->is_screen || (s->d->s->chip && s->d->s->bpp == 8));
}

/* A level or upright line that is not all in r, as SE gives it to a driver:
 * the pixels that show, from the left or the top on. MGA.DRV (Matrox Impression)
 * leaves the program's first point out where it cuts such a line itself. */
static void cut_straight(POINT q[2], const RECT *r)
{
    int level = q[0].y == q[1].y;
    int a = level ? q[0].x : q[0].y, b = level ? q[1].x : q[1].y;
    int from = imax(a < b ? a : b + 1, level ? r->left : r->top);
    int to = imin(a < b ? b : a + 1, level ? r->right : r->bottom);
    if (level)
        q[0].x = from, q[1].x = to;
    else
        q[0].y = from, q[1].y = to;
}

/* A solid polyline by the display driver, in each visible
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
    const RECT *only = d->eff.n == 1 && n == 2 ? d->eff.r : NULL;
    if (only && (q[0].x == q[1].x) != (q[0].y == q[1].y) && !(rc_in(only, q[0].x, q[0].y) && rc_in(only, q[1].x, q[1].y)) &&
        rc_and(&r, only, &box)) {
        cut_straight(q, only);
        if (q[0].x >= q[1].x && q[0].y >= q[1].y)
            return s->chip = 1;         /* only the end point, which is not drawn */
    }
    for (int i = 0; i < d->eff.n; i++)
        if (rc_and(&r, &d->eff.r[i], &box) && !drv_lines(d->s, &d->eff.r[i], q, n, s->fg, d->rop2))
            return 0;               /* a refusal: of the first rectangle */
    s->chip = 1;
    return 1;
}

#define SMALL 0x2000                    /* sums of products of such coordinates fit */

static int plain_ink(const struct stroke *s)
{
    int bypp = s->d->s->bpp >> 3;
    return s->mask == 0xFFFFFFFF && bypp;
}

/* A rectangle for the chip? The GD5429 does not fill at 24 bits, and an upright
 * line comes through many of its banks: line_banked has none of their faults. */
static int straight(const struct surf *sf, int x0, int y0, int x1, int y1)
{
    if (x0 == x1)
        return iabs(y1 - y0) > 8 && !(drv_banked && sf->is_screen && sf->bpp == 24);
    return y0 == y1 && iabs(x1 - x0) > 8;
}

/* a rectangle for fill_rect, which has the raster operations: with three
 * bytes a pixel an upright line is slower there */
static int mixed_rect(const struct surf *sf, int x0, int y0, int x1, int y1)
{
    return y0 == y1 || (x0 == x1 && sf->bpp != 24);
}

/* thin for what most lines are: solid, short enough for
 * 32-bit sums, all in one visible rectangle. 0: not such a line */
static __attribute__((noinline)) int thin_plain(struct stroke *s, int x0, int y0, int x1, int y1)
{
    struct dc *d = s->d;
    struct surf *sf = d->s;
    if (s->t) {
        x0 += s->t->ox; x1 += s->t->ox;
        y0 += s->t->oy; y1 += s->t->oy;
    }
    if (!plain_ink(s) || ((u32)(x0 + SMALL) | (u32)(y0 + SMALL) | (u32)(x1 + SMALL) | (u32)(y1 + SMALL)) >= 2 * SMALL)
        return 0;
    int dx = x1 - x0, dy = y1 - y0, n = imax(iabs(dx), iabs(dy));
    if (s->keep && mixed_rect(sf, x0, y0, x1, y1))
        return 0;
    const RECT *r = s->r;
    if (!r || !rc_in(r, x0, y0))
        r = s->r = gdi_hit(d, NULL, x0, y0);
    /* the end point is not drawn: the last pixel is one step before it */
    int back = n ? 1 : 0;
    if (!r || !(iabs(dx) >= iabs(dy) ? rc_in(r, x1 + (dx < 0 ? back : -back), y1) : rc_in(r, x1, y1 + (dy < 0 ? back : -back))))
        return 0;
    if (d->rop2 != R2_COPYPEN && d->eff.n > 5 && !rc_in(r, x1, y1))
        return 0;                       /* thin_many may draw it */
    s->k = (s->k + n) & 31;
    if (!n)
        return 1;
    wait_chip(s);
    struct bankwin b;
    if (sf->is_screen && drv_banked && bank_open(&b, gdi_windows, sf->bits, sf->pitch)) {
        if (s->keep)
            line_banked_mix(&b, sf->bits, sf->pitch, sf->bpp >> 3, s->flip, s->keep, x0, y0, x1, y1);
        else
            line_banked(&b, sf->bits, sf->pitch, sf->bpp >> 3, s->flip, x0, y0, x1, y1);
        bank_close(&b);
    } else if (s->keep) {
        line_mix(sf->bits, sf->pitch, sf->bpp >> 3, s->flip, s->keep, x0, y0, x1, y1);
    } else {
        line_walk(sf->bits, sf->pitch, sf->bpp >> 3, s->flip, x0, y0, x1, y1);
    }
    return 1;
}

/* The same for the first segments of a polyline, on a surface in memory or
 * the screen of a banked card, up to one that does not lie in the visible rectangle of the first point
 * with both ends, or until it is the others' turn. How many are drawn;
 * the style counter, which is of no use to such a pen, stays. */
static int poly_plain(struct stroke *s, const POINT *p, int n)
{
    if (n < 2 || !s->d || s->failed || s->w != 1 || !plain_ink(s) ||
        (on_chip(s->d->s) && straight(s->d->s, p[0].x, p[0].y, p[1].x, p[1].y)))
        return 0;
    struct bankwin b;
    int banked = s->d->s->is_screen && drv_banked && bank_open(&b, gdi_windows, s->d->s->bits, s->d->s->pitch);
    if (on_chip(s->d->s) && !banked)
        return 0;
    static const u32 never;
    const volatile u32 *owed = s->t && s->t->on && gdi_owed ? gdi_owed : &never;
    const struct surf *sf = s->d->s;
    u8 *bits = sf->bits;
    int pitch = sf->pitch, bypp = sf->bpp >> 3, ox = s->t ? s->t->ox : 0, oy = s->t ? s->t->oy : 0;
    int x0 = p[0].x + ox, y0 = p[0].y + oy, i = 1;
    u32 v = s->flip, keep = s->keep;
    const RECT *r = gdi_hit(s->d, NULL, x0, y0);
    if (!r || r->left < -SMALL || r->top < -SMALL || r->right > SMALL || r->bottom > SMALL)
        return 0;
    const int left = r->left, top = r->top;
    const u32 w = (u32)(r->right - left), h = (u32)(r->bottom - top);
    for (; i < n && !*owed; i++) {
        int x1 = p[i].x + ox, y1 = p[i].y + oy;
        if ((u32)x1 - (u32)left >= w || (u32)y1 - (u32)top >= h)
            break;
        if (x0 != x1 || y0 != y1) {
            if (keep && mixed_rect(sf, x0, y0, x1, y1))
                break;
            if (banked) {
                if (straight(sf, x0, y0, x1, y1))
                    break;              /* and no wait for it */
                wait_chip(s);
                if (keep)
                    line_banked_mix(&b, bits, pitch, bypp, v, keep, x0, y0, x1, y1);
                else
                    line_banked(&b, bits, pitch, bypp, v, x0, y0, x1, y1);
            } else if (keep)
                line_mix(bits, pitch, bypp, v, keep, x0, y0, x1, y1);
            else if (bypp == 4)
                line_walk(bits, pitch, 4, v, x0, y0, x1, y1);
            else if (bypp == 1)
                line_walk(bits, pitch, 1, v, x0, y0, x1, y1);
            else if (bypp == 3)
                line_walk(bits, pitch, 3, v, x0, y0, x1, y1);
            else
                line_walk(bits, pitch, 2, v, x0, y0, x1, y1);
        }
        x0 = x1;
        y0 = y1;
    }
    if (banked)
        bank_close(&b);
    return i - 1;
}

/* The style position of pixel i of a line n pixels long is this plus i, or
 * less i for a line to the left. Windows 98 clips the line first: from is
 * its first pixel, from the left end, in the visible rectangle that is
 * drawn in, and the pattern's groups of four are counted from there. */
static int thin_phase(int k, long long n, int flip, long long from)
{
    return (int)(flip ? k - 8 * fdiv(k + n - from, 4) + n : k - 8 * fdiv(k + from, 4));
}

/* The visible part of a DC as the clipping of lines sees it: bands with as
 * few rectangles as possible. Of a part of more than 8 squares (bands by
 * the rectangles of the fullest one) Windows 98 clips lines in another way:
 * BANDS_MANY, thin_many. */
const struct area *line_bands(struct dc *d)
{
    if (d->bands_kind)
        return d->bands_kind == BANDS_EFF ? &d->eff : &d->bands;
    d->bands_kind = BANDS_EFF;
    if (d->eff.n < 2)
        return &d->eff;
    struct area *b = &d->bands;
    const RECT *e = d->eff.r;
    int n = d->eff.n, sorted = 1;
    b->n = 0;
    for (int i = 1; i < n && sorted; i++)
        sorted = e[i].top >= e[i - 1].bottom ||
                 (e[i].top == e[i - 1].top && e[i].bottom == e[i - 1].bottom && e[i].left > e[i - 1].right);
    if (sorted) {
        if (!area_room(b, n))
            return &d->eff;
        for (int i = 0, above = 0, band = 0; i < n; ) {
            int top = e[i].top;
            for (; i < n && e[i].top == top; i++)
                b->r[b->n++] = e[i];
            area_band(b, &above, &band);
        }
    } else {                            /* seen in the order of the windows */
        for (int i = 0; i < n; i++)
            if (!area_combine_rect(b, e[i].left, e[i].top, e[i].right, e[i].bottom, RGN_OR))
                return &d->eff;
    }
    int bands = 0, most = 0;
    for (int i = 0, k; i < b->n; i = k, bands++) {
        for (k = i + 1; k < b->n && b->r[k].top == b->r[i].top; k++) ;
        most = imax(most, k - i);
    }
    d->bands_kind = bands * most > 8 ? BANDS_MANY : BANDS_FEW;
    return b;
}

static const RECT *bands_hit(const struct area *a, const RECT *r, int x, int y)
{
    if (r && rc_in(r, x, y))
        return r;
    for (r = a->r; r < a->r + a->n; r++)
        if (rc_in(r, x, y))
            return r;
    return NULL;
}

/* A line that is walked pixel by pixel from its own start */
struct clip_walk {
    const struct area *a;
    const RECT *r;                      /* the last rectangle hit */
    int along, down, side;              /* steps on x; to greater y; where a line on y goes from its top end */
    int x, y, sx, sy;                   /* the pixel, and the steps along and across */
    int rem, inc, den;                  /* the fraction of the shorter side: inc has the walk's sign */
};

static void clip_walk_on(struct clip_walk *w)
{
    if (w->along)
        w->x += w->sx;
    else
        w->y += w->sy;
    w->rem += w->inc;
    int over = w->rem >= w->den ? 1 : w->rem < 0 ? -1 : 0;
    w->rem -= over * w->den;
    if (w->along)
        w->y += over;
    else
        w->x += over * w->side;
}
/* the pixel and what a step reaches from it are inside the last rectangle */
static int walk_inner(const struct clip_walk *w)
{
    const RECT *r = w->r;
    return w->x > r->left && w->x < r->right - 1 && w->y > r->top && w->y < r->bottom - 2;
}
/* as far from this pixel as from its neighbour across */
static int walk_tie(const struct clip_walk *w) { return w->rem == w->den - 1; }
static int walk_in(struct clip_walk *w, int x, int y)
{
    const RECT *r = w->r, *end = w->a->r + w->a->n;
    if (r && rc_in(r, x, y))
        return 1;
    if (r && y >= r->top && y < r->bottom) {    /* the same band: from there to the side */
        int top = r->top;
        if (x >= r->right)
            while (r + 1 < end && r[1].top == top && x >= r[1].left)
                r++;
        else
            while (r > w->a->r && r[-1].top == top && x < r->left)
                r--;
    } else {
        for (r = w->a->r; r < end && !rc_in(r, x, y); r++) ;
        if (r == end)
            return 0;
    }
    if (!rc_in(r, x, y))
        return 0;
    w->r = r;
    return 1;
}
/* where the clipping of a line along x takes the pixel to be */
static int walk_row(const struct clip_walk *w) { return w->y + (w->along && walk_tie(w)); }

/* A line in a visible part of many rectangles (docs/cleanroom/pens.md, "Many
 * clip rectangles"). Pixels that follow each other are one run whatever
 * rectangles they are in, but for a step across a corner that is not
 * visible. The style begins anew in each run, and some of its ends that lie
 * half way between two pixels are left out. dx, dy: from the start; n: the longer
 * one, up to 2^28. */
static void thin_many(struct stroke *s, const struct area *a, int x0, int y0, int dx, int dy, int n)
{
    struct dc *d = s->d;
    struct surf *sf = d->s;
    struct clip_walk w;
    int flip = dx < 0, t, end = n;
    w.a = a;
    w.r = NULL;
    w.along = iabs(dx) >= iabs(dy);
    w.down = dy > 0;
    w.side = (dx < 0) == (dy < 0) ? 1 : -1;
    w.sx = flip ? -1 : 1;
    w.sy = w.down ? 1 : -1;
    w.den = 2 * n;
    /* the pixels in the box, and one before to see where the first run begins */
    if (w.along) {
        t = flip ? x0 - (s->vx1 - 1) : s->vx0 - x0;
        end = imin(end, (flip ? x0 - s->vx0 : s->vx1 - 1 - x0) + 1);
    } else {
        t = w.down ? s->vy0 - y0 : y0 - (s->vy1 - 1);
        end = imin(end, (w.down ? s->vy1 - 1 - y0 : y0 - s->vy0) + 1);
    }
    t = imax(t - 1, 0);
    if (t >= end)
        return;
    /* Along x the fraction is counted from the left end, along y from the
     * top one; from there it is a step number j. */
    int back = w.along ? flip : !w.down;
    long long j = back ? (long long)n - t : t, num, first;
    int each = w.along ? (flip ? -2 * dy : 2 * dy) : 2 * iabs(dx);
    num = (long long)each * j + n - 1;
    first = fdiv(num, w.den);
    w.rem = (int)(num - first * w.den);
    w.inc = back ? -each : each;
    if (w.along) {
        w.x = x0 + w.sx * t;
        w.y = (flip ? y0 + dy : y0) + (int)first;
    } else {
        w.y = y0 + w.sy * t;
        w.x = (w.down ? x0 : x0 + dx) + w.side * (int)first;
    }
    u32 mask = s->mask, all = sf->bpp == 32 ? 0xFFFFFFFF : bpp_mask(sf->bpp);
    int joined = 0;                     /* the run begins at a corner */
    while (t < end) {
        if (!walk_in(&w, w.x, walk_row(&w))) {
            clip_walk_on(&w);
            t++;
            joined = 0;
            continue;
        }
        struct clip_walk o = w;
        int from = t, to = t, tie = walk_tie(&w), cut = 0;
        if (tie && t && (w.along ? w.down : !joined && (w.down || !walk_in(&w, w.x + w.side, w.y)))) {
            clip_walk_on(&o);                /* the first pixel is not drawn */
            from++;
        }
        for (;;) {                      /* to the last pixel of the run */
            while (t + 1 < end && walk_inner(&w)) {
                clip_walk_on(&w);
                to = ++t;
            }
            struct clip_walk was = w;
            int y = walk_row(&w), last = !w.along && walk_tie(&w) && !walk_in(&w, w.x + w.side, w.y);
            clip_walk_on(&w);
            if (++t >= n)
                break;
            int y1 = walk_row(&w);
            if (t >= end || !walk_in(&w, w.x, y1)) {
                cut = last;
                joined = 0;
                break;
            }
            if (was.x != w.x && y != y1 && (!walk_in(&w, was.x, y1) || (w.along && !walk_in(&w, w.x, y)))) {
                joined = 1;
                break;
            }
            to = t;
        }
        to -= cut;
        u32 at = (u32)(from - 8 * ((flip ? to : from) >> 2));
        for (; from <= to; from++, at++, clip_walk_on(&o)) {
            int on = mask >> (at & 31) & 1;
            if ((!on && !s->opaque) || !walk_in(&o, o.x, o.y))
                continue;
            u32 v = on ? s->fg : s->bg;
            px_put(sf, o.x, o.y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(sf, o.x, o.y)) & all);
        }
    }
}

/* Pixels of a line that follow each other, all of them visible. A raster
 * operation makes q & keep ^ v of a pixel q. */
struct dots {
    int bypp, every, more;              /* bytes to the next pixel, and with a step across */
    u32 e, de, full;                    /* the step across is due when e, which grows by de, gets to full */
    u32 v, keep, v2, keep2;             /* the pen, and the background between dashes */
    u32 mask, at;                       /* the style, and the position in it, which moves by step */
    int step, kind;
};
enum { DOTS_SOME = 1, DOTS_BOTH = 2, DOTS_MIX = 4 };   /* dashes, those with a background; a raster operation */

static __attribute__((noinline)) void dots_on(const struct dots *o, u8 *p, int count)
{
    const int bypp = o->bypp, every = o->every, more = o->more;
    const u32 de = o->de, full = o->full, v = o->v, keep = o->keep, mask = o->mask, step = (u32)o->step;
    u32 e = o->e, at = o->at;
#define STORE_u8(v, k) (*p = (u8)(v))
#define STORE_u16(v, k) (*(u16 *)p = (u16)(v))
#define STORE_u24(v, k) put24(p, v)
#define STORE_u32(v, k) (*(u32 *)p = (v))
#define MIX_u8(v, k) (*p = (u8)((*p & (k)) ^ (v)))
#define MIX_u16(v, k) (*(u16 *)p = (u16)((*(u16 *)p & (k)) ^ (v)))
#define MIX_u24(v, k) mix24(p, v, k)
#define MIX_u32(v, k) (*(u32 *)p = (*(u32 *)p & (k)) ^ (v))
#define ALL(PUT) PUT(v, keep)
#define SOME(PUT) do { if (mask >> (at & 31) & 1) PUT(v, keep); at += step; } while (0)
#define BOTH(PUT) do { if (mask >> (at & 31) & 1) PUT(v, keep); else PUT(o->v2, o->keep2); at += step; } while (0)
#define WALK(WHICH, PUT)                                                \
    for (;;) {                                                          \
        WHICH(PUT);                                                     \
        if (!--count)                                                   \
            break;                                                      \
        e += de;                                                        \
        if (e >= full) { e -= full; p += more; }                        \
        else p += every;                                                \
    }
#define ALL_DEPTHS(WHICH, PUT) do {                                     \
        if (bypp == 1)                                                  \
            WALK(WHICH, PUT##_u8)                                       \
        else if (bypp == 2)                                             \
            WALK(WHICH, PUT##_u16)                                      \
        else if (bypp == 3)                                             \
            WALK(WHICH, PUT##_u24)                                      \
        else                                                            \
            WALK(WHICH, PUT##_u32)                                      \
    } while (0)
    switch (o->kind) {
    case 0: ALL_DEPTHS(ALL, STORE); break;
    case DOTS_SOME: ALL_DEPTHS(SOME, STORE); break;
    case DOTS_BOTH: ALL_DEPTHS(BOTH, STORE); break;
    case DOTS_MIX: ALL_DEPTHS(ALL, MIX); break;
    case DOTS_MIX | DOTS_SOME: ALL_DEPTHS(SOME, MIX); break;
    default: ALL_DEPTHS(BOTH, MIX); break;
    }
#undef ALL_DEPTHS
#undef WALK
#undef BOTH
#undef SOME
#undef ALL
#undef MIX_u8
#undef MIX_u16
#undef MIX_u24
#undef MIX_u32
#undef STORE_u8
#undef STORE_u16
#undef STORE_u24
#undef STORE_u32
}

#define NEVER 0x7FFFFFFF

/* how many of o's pixels it takes to step across c times, c > 0 */
static int dots_steps(const struct dots *o, u32 e, u32 c)
{
    unsigned long long n = (unsigned long long)o->full * c - e - 1;     /* e < full */
    u32 rest;
    if ((u32)(n >> 32) >= o->de)
        return NEVER;
    u32 q = div_long((u32)(n >> 32), (u32)n, o->de, &rest);
    return q < NEVER ? (int)q + 1 : NEVER;
}

/* Pixels to leave out from (x, y), which is in no rectangle, before the line
 * can come into one: along x or y to the right, up or down */
static int dots_skip(const struct dots *o, u32 e, const struct area *vis, int x, int y, int along, int up)
{
    int least = NEVER;
    for (const RECT *r = vis->r; r < vis->r + vis->n; r++) {
        int dx = r->left - x, dy = up ? y - r->bottom + 1 : r->top - y;
        if (x >= r->right || (up ? y < r->top : y >= r->bottom))
            continue;                   /* behind it */
        int n = along ? dx : dy, across = along ? dy : dx;
        if (n < least && across > 0)
            n = imax(n, dots_steps(o, e, (u32)across));
        least = imin(least, n);
    }
    return imax(least, 1);
}

/* The windows of a banked screen (bankwin.h) for such a line */
struct dots_bank {
    struct bankwin b;
    int on, top, bottom;                /* the rows that they show from b.at or next on */
    u32 origin, next;                   /* where row 0 is in VFlatD's range; where the windows are to go */
};

/* rows: how many below or above row y the line ends. As in line_banked,
 * what VFlatD's windows show and what is not tall goes the usual way. */
static void dots_bank_open(struct dots_bank *w, const struct surf *sf, int y, int up, int rows)
{
    int y0 = imax(up ? y - rows : y, 0), y1 = imin(up ? y : y + rows, sf->h - 1);
    if (y0 > y1 || !bank_open(&w->b, gdi_windows, sf->bits, sf->pitch))
        return;
    w->origin = (u32)sf->bits - w->b.base;
    u32 lo = w->origin + (u32)(y0 * sf->pitch), hi = w->origin + (u32)((y1 + 1) * sf->pitch) - 1;
    w->on = hi - lo >= BANK_BOTH / 2 && !bank_shown(&w->b, lo, hi);
    w->top = w->bottom = 0;
}

/* Windows that show row y, and more in the line's direction; *c is cut to
 * the whole rows in them */
static void dots_bank_row(struct dots_bank *w, int y, int up, RECT *c)
{
    if (y < w->top || y >= w->bottom) {
        u32 pitch = w->b.pitch, step = bank_step(&w->b), off = w->origin + (u32)y * pitch, most = w->b.k->size - BANK_BOTH;
        if (up) {
            off = (off + pitch + step - 1) & ~(step - 1);
            off = off > BANK_BOTH ? off - BANK_BOTH : 0;
        } else {
            off &= ~(step - 1);
        }
        w->next = off = off < most ? off : most;
        w->top = off <= w->origin ? 0 : (int)((off - w->origin + pitch - 1) / pitch);
        w->bottom = (int)((off + BANK_BOTH - w->origin) / pitch);
    }
    c->top = imax(c->top, w->top);
    c->bottom = imin(c->bottom, w->bottom);
}

static inline void dots_draw(const struct dots *o, struct dots_bank *w, u8 *p, int n)
{
    if (!w->on) {
        dots_on(o, p, n);
        return;
    }
    irq_off();
    u8 *first = bank_move(&w->b, w->next);
    if (first)
        p = first + ((u32)p - w->b.base);
    else
        irq_back(w->b.irq);
    dots_on(o, p, n);
    if (first)
        irq_back(w->b.irq);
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
    int K = s->k, step = flip ? -1 : 1;
    s->k = (int)((K + n) & 31);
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
        s->chip = on_chip(s->d->s);
        return;
    }
    wait_chip(s);
    const struct area *vis = &s->d->eff;
    if (vis->n > 1 && (mask != 0xFFFFFFFF || vis->n > 5)) {     /* fewer are never many */
        vis = line_bands(s->d);
        if (s->d->bands_kind == BANDS_MANY && n < 0x10000000) {
            const RECT *r = bands_hit(vis, NULL, x0, y0);
            if (!r || !rc_in(r, x1, y1)) {
                thin_many(s, vis, x0, y0, x1 - x0, y1 - y0, (int)n);
                return;
            }
            K = 0;                      /* each line begins the style anew */
        }
    }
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
    const RECT *r = NULL, *in = NULL;   /* in: the rectangle that at counts for */
    u32 at = 0, all = sf->bpp == 32 ? 0xFFFFFFFF : bpp_mask(sf->bpp);
    if (sf->bpp >= 8) {
        /* As many pixels at once as lie in one visible rectangle, and in the
         * windows of a banked screen */
        struct dots o;
        struct dots_bank w;
        o.bypp = sf->bpp >> 3;
        o.every = py * sf->pitch + px * o.bypp;
        o.more = o.every + qy * sf->pitch + qx * o.bypp;
        o.de = de;
        o.full = full;
        o.mask = mask;
        o.step = step;
        o.kind = mask == 0xFFFFFFFF ? 0 : s->opaque ? DOTS_BOTH : DOTS_SOME;
        o.v = s->flip;
        o.keep = s->keep;
        o.v2 = rop2_apply(d->rop2, s->bg, 0) & all;
        o.keep2 = (rop2_apply(d->rop2, s->bg, all) & all) ^ o.v2;
        if (o.keep || (o.kind == DOTS_BOTH && o.keep2))     /* else no pixel has to be read */
            o.kind |= DOTS_MIX;
        int up = along ? falls : py < 0;
        w.on = 0;
        w.next = w.b.pitch = w.b.index = 0;
        if (sf->is_screen && drv_banked && count * sf->pitch >= (int)BANK_BOTH / 2)    /* it may be tall */
            dots_bank_open(&w, sf, y, up, along ? (int)fdiv(err + inc * (count - 1), den) : count - 1);
        while (count) {
            int m;                      /* so many pixels at once */
            RECT c;
            r = bands_hit(vis, r, x, y);
            if (r) {
                if (r != in) {
                    in = r;
                    at = (u32)(thin_phase(K, n, flip, i0) + step * i0);
                }
                c = *r;
                if (w.on)
                    dots_bank_row(&w, y, up, &c);
                /* steps along and across that stay inside */
                m = imin(count, along ? c.right - x : up ? y - c.top + 1 : c.bottom - y);
                u32 across = (u32)(along ? up ? y - c.top + 1 : c.bottom - y : c.right - x);
                /* a step is taken once a pixel at most */
                if ((u32)m > across && (unsigned long long)de * (u32)(m - 1) + e >= (unsigned long long)full * across)
                    m = dots_steps(&o, e, across);
                o.e = e;
                o.at = at;
                dots_draw(&o, &w, sf->bits + y * sf->pitch + x * o.bypp, m);
            } else {
                m = imin(count, dots_skip(&o, e, vis, x, y, along, up));
            }
            if (!(count -= m))
                break;
            unsigned long long sum = (unsigned long long)de * (u32)m + e;
            u32 over = sum < full ? 0 : div_long((u32)(sum >> 32), (u32)sum, full, &e);
            if (!over)
                e = (u32)sum;
            x += px * m + qx * (int)over;
            y += py * m + qy * (int)over;
            at += (u32)(step * m);
            i0 += m;
        }
        if (w.on)
            bank_close(&w.b);
        return;
    }
    for (;; i0++) {
        r = bands_hit(vis, r, x, y);
        if (r && r != in) {
            in = r;
            at = (u32)(thin_phase(K, n, flip, i0) + step * i0);
        }
        int on = mask >> (at & 31) & 1;
        if (r && (on || s->opaque)) {
            u32 v = on ? s->fg : s->bg;
            px_put(sf, x, y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(sf, x, y)) & all);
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
    if (s->t) {
        x += s->t->ox;
        y += s->t->oy;
    }
    int k = s->k - 8 * (s->k >> 2);     /* as a line one pixel long */
    if (s->mask >> (k & 31) & 1)
        gdi_plot(s->d, x, y, s->fg);
    else if (s->opaque)
        gdi_plot(s->d, x, y, s->bg);
    s->k = (s->k + 1) & 31;
}

/* n such pixels, near each other */
void stroke_pixels(struct stroke *s, const POINT *p, int n)
{
    if (!s->d || s->failed || n < 1)
        return;
    struct dc *d = s->d;
    struct surf *sf = d->s;
    int bypp = sf->bpp >> 3, plain = s->mask == 0xFFFFFFFF && d->rop2 == R2_COPYPEN && bypp;
    if (!plain) {
        for (int i = 0; i < n; i++)
            stroke_pixel(s, p[i].x, p[i].y);
        return;
    }
    wait_chip(s);
    s->k = (s->k + n) & 31;
    u8 *bits = sf->bits;
    int pitch = sf->pitch;
    u32 v = s->fg;
    const RECT *r = NULL;
    int ox = s->t ? s->t->ox : 0, oy = s->t ? s->t->oy : 0;
    for (; n > 0; n--, p++) {
        int x = p->x + ox, y = p->y + oy;
        if ((!r || !rc_in(r, x, y)) && !(r = gdi_hit(d, NULL, x, y)))
            continue;
        u8 *q = bits + y * pitch;
        if (bypp == 1) q[x] = (u8)v;
        else if (bypp == 2) ((u16 *)q)[x] = (u16)v;
        else if (bypp == 3) put24(q + x * 3, v);
        else ((u32 *)q)[x] = v;
    }
}

/* the nib vertex (angle (k + 0.5) * 22.5 degrees, clockwise on screen
 * from the right) for a side facing nx, ny */
static int sector(long long nx, long long ny)
{
    long long ax = nx < 0 ? -nx : nx, ay = ny < 0 ? -ny : ny;
    int q = 2 * ay <= ax ? 0 : ay < ax ? 1 : ay < 2 * ax ? 2 : 3;
    if (nx >= 0)
        return ny >= 0 ? q : 15 - q;
    return ny >= 0 ? 7 - q : 8 + q;
}

/* a wide segment, kept for stroke_end */
static void wide(struct stroke *s, int x0, int y0, int x1, int y1)
{
    if (s->np + 2 > s->cap_p) {
        int cap = s->cap_p ? s->cap_p * 2 : 256;
        POINT *p = mem_alloc_raw((unsigned)cap * sizeof *p);
        if (!p) {
            s->failed = 1;
            return;
        }
        if (s->np)
            memcpy(p, s->pts, (unsigned)s->np * sizeof *p);
        mem_free(s->pts);
        s->pts = p;
        s->cap_p = cap;
    }
    s->pts[s->np].x = x0;
    s->pts[s->np++].y = y0;
    s->pts[s->np].x = x1;
    s->pts[s->np++].y = y1;
}

/* What a wide pen covers, a bit for each pixel: rows y0 to y1 - 1 from
 * column x0 on (the low bit first), words dwords each. */
struct cover { u32 *bits; int words, x0, x1, y0, y1; };
#define COVER_OWN 256                   /* dwords on the stack, for small ones and without memory */
#define COVER_MOST 16384                /* our choice: larger ones in several goes */

/* One side of a segment's polygon, row by row: the nib's at the upper end,
 * from row turn on the line between the two ends, from row back on the
 * nib's at the lower end. */
struct side { const int *rows; struct edge e; int turn, back; };

/* nib: the side's boundary in the nib's rows; top: its first one. v: the
 * vertex that the line touches. u, l: the ends, u the upper one. */
static void side_start(struct side *a, const int *rows, int top, POINT v, POINT u, POINT l)
{
    a->rows = rows - top;
    a->turn = u.y + v.y;
    a->back = l.y + v.y;
    a->e.x0 = u.x + v.x; a->e.y0 = a->turn;
    a->e.x1 = l.x + v.x; a->e.y1 = a->back;
}

/* The rows from y to stop - 1 of the two sides go into c. In all of them
 * each side is at the nib (at: its boundaries less x) or on its line. */
static inline __attribute__((always_inline)) void cover_rows(const struct cover *c, int y, int stop, const int *lp, int lx, struct edge *le,
                                                             const int *rp, int rx, struct edge *re)
{
    u32 *w = c->bits + (y - c->y0) * c->words;
    const int x0 = c->x0, wide = c->x1 - x0;
    for (; y < stop; y++, w += c->words) {
        int l, r;
        if (le) {
            l = le->x;
            le->x += le->late;
            le->late = 0;
            edge_next(le);
        } else {
            l = *lp++ + lx;
        }
        if (re) {
            r = re->x;
            re->x += re->late;
            re->late = 0;
            edge_next(re);
        } else {
            r = *rp++ + rx;
        }
        l = imax(l - x0, 0);
        r = imin(r - x0, wide) - 1;
        if (l > r)
            continue;
        u32 *p = w + (l >> 5), *q = w + (r >> 5), first = ~0u << (l & 31), last = ~0u >> (31 - (r & 31));
        if (p == q) {
            *p |= first & last;
            continue;
        }
        *p |= first;
        while (++p < q)
            *p = ~0u;
        *q |= last;
    }
}

/* A segment is one polygon round the nib at both ends. The sides between
 * them touch the vertex for the direction each one faces, by sectors of
 * 22.5 degrees with sides at slopes 1/2, 1 and 2; of a square nib the
 * outermost corner. rows: the nib's left boundaries, then its right ones. */
static void cover_seg(const struct cover *c, const struct stroke *s, const int *rows, int top, int high, POINT u, POINT l)
{
    if (u.y > l.y) {
        POINT z = u;
        u = l;
        l = z;
    }
    if (u.y == l.y) {
        int y = imax(u.y + top, c->y0), stop = imin(u.y + top + high, c->y1), k = y - u.y - top;
        if (y < stop)
            cover_rows(c, y, stop, rows + k, imin(u.x, l.x), NULL, rows + high + k, imax(u.x, l.x), NULL);
        return;
    }
    int y = imax(u.y + top, c->y0), end = imin(l.y + top + high, c->y1), vl, vr;
    if (y >= end)
        return;
    if (s->nn == 4) {
        vr = l.x < u.x ? 2 : 1;
        vl = l.x < u.x ? 0 : 3;
    } else {
        long long dx = (long long)l.x - u.x, dy = (long long)l.y - u.y;
        vr = sector(dy, -dx);
        vl = sector(-dy, dx);
    }
    struct side a, b;
    side_start(&a, rows, top, s->nib[vl], u, l);
    side_start(&b, rows + high, top, s->nib[vr], u, l);
    for (int in_a = 0, in_b = 0; y < end; ) {
        /* as far as neither side changes */
        int stop = end;
        const int *lp = NULL, *rp = NULL;
        int lx = 0, rx = 0;
        if (y >= a.turn && y < a.back) {
            if (!in_a)
                edge_start(&a.e, y);
            in_a = 1;
            stop = imin(stop, a.back);
        } else {
            if (y < a.turn)
                stop = imin(stop, a.turn);
            lp = a.rows + y - (y < a.turn ? u.y : l.y);
            lx = y < a.turn ? u.x : l.x;
        }
        if (y >= b.turn && y < b.back) {
            if (!in_b)
                edge_start(&b.e, y);
            in_b = 1;
            stop = imin(stop, b.back);
        } else {
            if (y < b.turn)
                stop = imin(stop, b.turn);
            rp = b.rows + y - (y < b.turn ? u.y : l.y);
            rx = y < b.turn ? u.x : l.x;
        }
        if (lp && rp)
            cover_rows(c, y, stop, lp, lx, NULL, rp, rx, NULL);
        else
            cover_rows(c, y, stop, lp, lx, lp ? NULL : &a.e, rp, rx, rp ? NULL : &b.e);
        y = stop;
    }
}

/* the first bit from x to end - 1 that is set (flip 0) or clear (~0) */
static inline int cover_find(const u32 *w, int x, int end, u32 flip)
{
    if (x >= end)
        return end;
    int i = x >> 5, last = (end - 1) >> 5;
    u32 v = (w[i] ^ flip) & ~0u << (x & 31);
    while (!v) {
        if (i == last)
            return end;
        v = w[++i] ^ flip;
    }
    return imin(i * 32 + __builtin_ctz(v), end);
}

/* the pixels of c, each one once; 0: the DC is gone */
static int cover_draw(struct stroke *s, const struct cover *c)
{
    struct span row[FILL_SPANS];
    int n = 0, wide = c->x1 - c->x0;
    const u32 *w = c->bits;
    for (int y = c->y0; y < c->y1; y++, w += c->words) {
        int ox = c->x0 + (s->t ? s->t->ox : 0), oy = s->t ? s->t->oy : 0;
        for (int x = cover_find(w, 0, wide, 0); x < wide; ) {
            int end = cover_find(w, x, wide, ~0u);
            if (n == FILL_SPANS) {
                gdi_spans(s->d, &s->ink, row, n);
                n = 0;
            }
            row[n].x0 = x + ox;
            row[n].x1 = end + ox;
            row[n++].y = y + oy;
            x = cover_find(w, end, wide, 0);
        }
        if (turns_due(s->t)) {
            gdi_spans(s->d, &s->ink, row, n);
            n = 0;
            if (!stroke_turn(s))
                return 0;
        }
    }
    gdi_spans(s->d, &s->ink, row, n);
    return 1;
}

/* The segments of a wide pen, together: each pixel is drawn once. */
static void wide_end(struct stroke *s)
{
    int top = s->nib[0].y, bottom = top, left = s->nib[0].x, right = left, few[2 * 32], *rows = few;
    for (int i = 1; i < s->nn; i++) {
        top = imin(top, s->nib[i].y);
        bottom = imax(bottom, s->nib[i].y);
        left = imin(left, s->nib[i].x);
        right = imax(right, s->nib[i].x);
    }
    int high = bottom - top;
    if (high > 32 && !(rows = mem_alloc_raw((unsigned)high * 2 * sizeof *rows)))
        return;
    /* clockwise on screen: the edges on the right go down */
    for (int i = 0; i < s->nn; i++) {
        POINT a = s->nib[i], b = s->nib[i + 1 < s->nn ? i + 1 : 0];
        int down = b.y > a.y, *to = rows + (down ? high : 0) - top;
        struct edge e;
        if (a.y == b.y)
            continue;
        e.x0 = down ? a.x : b.x; e.y0 = down ? a.y : b.y;
        e.x1 = down ? b.x : a.x; e.y1 = down ? b.y : a.y;
        edge_start(&e, e.y0);
        for (int y = e.y0; y < e.y1; y++) {
            to[y] = e.x;
            e.x += e.late;
            e.late = 0;
            edge_next(&e);
        }
    }
    RECT box = { 0x7FFFFFFF, 0x7FFFFFFF, -0x7FFFFFFF, -0x7FFFFFFF };
    for (int i = 0; i < s->np; i++)
        rc_set(&box, imin(box.left, s->pts[i].x), imin(box.top, s->pts[i].y),
               imax(box.right, s->pts[i].x), imax(box.bottom, s->pts[i].y));
    if (gdi_told(s->d)) {
        int one = s->w != 3 && s->w != 5;       /* as Windows 98 tells these two */
        RECT all = { box.left + left, box.top + top, box.right + right + one, box.bottom + bottom + one };
        gdi_over(s->d, &all);
    }
    int ox = s->t ? s->t->ox : 0, oy = s->t ? s->t->oy : 0;
    struct cover c = { NULL, 0, imax(box.left + left, s->vx0 - ox), imin(box.right + right, s->vx1 - ox),
                       imax(box.top + top, s->vy0 - oy), 0 };
    int end = imin(box.bottom + bottom, s->vy1 - oy);
    u32 own[COVER_OWN];
    if (c.x0 < c.x1 && c.y0 < end) {
        c.words = (c.x1 - c.x0 + 31) >> 5;
        int most = imax(COVER_MOST / c.words, 1), size = imin(end - c.y0, most) * c.words;
        c.bits = size > COVER_OWN ? mem_alloc_raw((unsigned)size * sizeof *c.bits) : own;
        if (!c.bits) {
            c.bits = own;
            size = COVER_OWN;
        }
        most = size / c.words;
        for (; most && c.y0 < end; c.y0 = c.y1) {
            c.y1 = imin(c.y0 + most, end);
            memset(c.bits, 0, (unsigned)((c.y1 - c.y0) * c.words) * sizeof *c.bits);
            for (int i = 0; i < s->np; i += 2) {
                cover_seg(&c, s, rows, top, high, s->pts[i], s->pts[i + 1]);
                if (turns_due(s->t) && !stroke_turn(s))
                    goto out;
            }
            if (!cover_draw(s, &c))
                break;
        }
    out:
        if (c.bits != own)
            mem_free(c.bits);
    }
    if (rows != few)
        mem_free(rows);
}

/* A solid line down a banked screen, all of it in one visible rectangle:
 * what thin comes to by way of fill_rect. 0: not such a line */
static int upright(struct stroke *s, int x, int y0, int y1)
{
    if (!s->d->s->is_screen || s->mask != 0xFFFFFFFF)
        return 0;
    if (s->t) {
        x += s->t->ox;
        y0 += s->t->oy; y1 += s->t->oy;
    }
    RECT to;
    if (y0 < y1)
        rc_set(&to, x, y0, x + 1, y1);
    else                                /* y1 is not drawn */
        rc_set(&to, x, y1 + 1, x + 1, y0 + 1);
    const RECT *r = gdi_hit(s->d, s->r, x, to.top);
    if (!r || to.bottom > r->bottom || !drv_upright(s->d->s, &to, s->fg, s->d->rop2))
        return 0;
    s->r = r;
    s->k = (s->k + to.bottom - to.top) & 31;
    s->chip = 1;
    return 1;
}

void stroke_seg(struct stroke *s, int x0, int y0, int x1, int y1)
{
    if (!s->d || s->failed)
        return;
    if (drv_banked && x0 == x1 && s->w == 1 && iabs(y1 - y0) >= UPRIGHT_MIN && upright(s, x0, y0, y1))
        return;
    /* a long straight line on the chip's surface is a rectangle for it */
    if (s->w == 1 && !on_chip(s->d->s) && thin_plain(s, x0, y0, x1, y1))
        return;
    POINT p[2] = { { x0, y0 }, { x1, y1 } };
    if (s->w > 1)
        wide(s, x0, y0, x1, y1);
    else if (!stroke_driver(s, p, 2) && (straight(s->d->s, x0, y0, x1, y1) || !thin_plain(s, x0, y0, x1, y1)))
        thin(s, x0, y0, x1, y1);
}

/* The segments between n points, by the CPU; s->t's others may run between
 * them. 0: it is over, the window went meanwhile */
int stroke_segs(struct stroke *s, const POINT *p, int n)
{
    for (int i = 1; (i += poly_plain(s, p + i - 1, n - i + 1)) < n; i++) {
        if (turns_due(s->t) && !stroke_turn(s))
            return 0;
        stroke_seg(s, p[i - 1].x, p[i - 1].y, p[i].x, p[i].y);
    }
    return 1;
}

void stroke_end(struct stroke *s)
{
    if (s->np && s->d)
        wide_end(s);
    mem_free(s->pts);
    s->pts = NULL;
    s->np = s->cap_p = 0;
}

/* a polyline of n surface points (closed: back to the first); with t the
 * others may run between the segments */
void stroke_poly(struct dc *d, const POINT *p, int n, int closed, struct turns *t)
{
    struct stroke s;
    if (n < 1 || !stroke_start(d, &s, p, n))
        return;
    s.t = t;
    POINT q[LINE_POINTS];
    if (closed && n < LINE_POINTS && stroke_solid(&s)) {
        memcpy(q, p, (u32)n * sizeof *p);
        q[n] = p[0];
        if (stroke_driver(&s, q, n + 1))
            return;
    }
    stroke_segs(&s, p, n);
    if (closed && n > 1)
        stroke_seg(&s, p[n - 1].x, p[n - 1].y, p[0].x, p[0].y);
    stroke_end(&s);
}
