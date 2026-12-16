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

struct edge { int x0, y0, x1, y1, dir; };
struct cross_ { int x, dir; };

/* the boundary edge e gives row y (y0 <= y < y1) */
static int edge_x(const struct edge *e, int y)
{
    long long k = y - e->y0, dx = (long long)e->x1 - e->x0, dy = e->y1 - e->y0;
    if (!k)
        return e->x0;
    if ((dx < 0 ? -dx : dx) <= dy)
        return e->x0 + (int)fdiv(2 * dx * k + dy, 2 * dy);
    long long n = dx < 0 ? -dx : dx;
    long long i = fdiv(2 * n * k + n + 2 * dy - 1, 2 * dy) - 1;
    return e->x0 + (int)(dx < 0 ? -i : i);
}

void fill98(struct dc *d, const POINT *p, const INT *counts, int npoly, int mode, const struct brush_fill *f)
{
    if (f->empty || npoly < 1)
        return;
    int total = 0;
    for (int k = 0; k < npoly; k++)
        total += counts[k];
    if (total < 3)
        return;
    struct edge *e = mem_alloc_raw((unsigned)total * (sizeof *e + sizeof(struct cross_) + sizeof(int)));
    if (!e)
        return;
    struct cross_ *xs = (struct cross_ *)(e + total);
    int *act = (int *)(xs + total);
    int n = 0, top = 0x7FFFFFFF, bottom = -0x7FFFFFFF;
    const POINT *q = p;
    for (int k = 0; k < npoly; q += counts[k], k++)
        for (int i = 0; i < counts[k]; i++) {
            POINT a = q[i], b = q[(i + 1) % counts[k]];
            if (a.y == b.y)
                continue;
            int down = a.y < b.y;
            struct edge *t = &e[n++];
            if (down) { t->x0 = a.x; t->y0 = a.y; t->x1 = b.x; t->y1 = b.y; }
            else      { t->x0 = b.x; t->y0 = b.y; t->x1 = a.x; t->y1 = a.y; }
            t->dir = down ? 1 : -1;
            top = imin(top, t->y0);
            bottom = imax(bottom, t->y1);
        }
    /* edges by their top row */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && e[j].y0 < e[j - 1].y0; j--) {
            struct edge t = e[j]; e[j] = e[j - 1]; e[j - 1] = t;
        }
    int vx0, vy0, vx1, vy1;
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    int y0 = imax(top, vy0), y1 = imin(bottom, vy1), next = 0, na = 0;
    for (int y = y0; y < y1; y++) {
        while (next < n && e[next].y0 <= y)
            act[na++] = next++;
        int m = 0;
        for (int i = 0; i < na; i++) {
            const struct edge *t = &e[act[i]];
            if (t->y1 <= y) {
                act[i--] = act[--na];
                continue;
            }
            struct cross_ c = { edge_x(t, y), t->dir };
            int j = m++;
            for (; j > 0 && (xs[j - 1].x > c.x || (xs[j - 1].x == c.x && xs[j - 1].dir > c.dir)); j--)
                xs[j] = xs[j - 1];
            xs[j] = c;
        }
        if (mode == WINDING) {
            int w = 0, start = 0;
            for (int i = 0; i < m; i++) {
                int was = w;
                w += xs[i].dir;
                if (!was && w)
                    start = xs[i].x;
                else if (was && !w)
                    gdi_span(d, f, start, xs[i].x, y);
            }
        } else {
            for (int i = 0; i + 1 < m; i += 2)
                gdi_span(d, f, xs[i].x, xs[i + 1].x, y);
        }
    }
    mem_free(e);
}

/* ------------------------------------------------------------- strokes */

int stroke_begin(struct dc *d, struct stroke *s)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    memset(s, 0, sizeof *s);
    if (!o || o->u.pen.style == PS_NULL || d->rop2 == R2_NOP)
        return 0;
    const struct pen *p = &o->u.pen;
    s->d = d;
    s->w = pen_width(d, p);
    s->fg = px_color(d->s, p->color);
    s->ink.solid = s->fg;
    if (s->w > 1) {
        s->nn = nib(s->w, s->nib);
    } else {
        s->mask = p->style >= PS_DASH && p->style <= PS_DASHDOTDOT ? masks[p->style] : 0xFFFFFFFF;
        s->opaque = d->bkmode == OPAQUE;
        s->bg = px_color(d->s, d->bk);
    }
    gdi_vis_box(d, &s->vx0, &s->vy0, &s->vx1, &s->vy1);
    gdi_begin(d);
    return 1;
}

static void thin(struct stroke *s, int x0, int y0, int x1, int y1)
{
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
        return;
    }
    if (dx >= ady) {
        /* clip i to the columns that can be drawn */
        i0 = i0 > s->vx0 - ax ? i0 : s->vx0 - ax;
        i1 = i1 < s->vx1 - 1 - ax ? i1 : s->vx1 - 1 - ax;
        for (long long i = i0; i <= i1; i++) {
            int x = (int)(ax + i), y = ay + (int)fdiv(2 * dy * i + n - 1, 2 * n);
            if (mask >> ((c + step * i) & 31) & 1)
                gdi_plot(s->d, x, y, s->fg);
            else if (s->opaque)
                gdi_plot(s->d, x, y, s->bg);
        }
        return;
    }
    /* along y: columns counted from the top end */
    int sy = dy > 0 ? 1 : -1;
    int tx = dy > 0 ? ax : bx, ty = dy > 0 ? ay : by;
    long long ddx = dy > 0 ? (long long)bx - ax : (long long)ax - bx;
    if (sy > 0) {
        i0 = i0 > s->vy0 - ay ? i0 : s->vy0 - ay;
        i1 = i1 < s->vy1 - 1 - ay ? i1 : s->vy1 - 1 - ay;
    } else {
        i0 = i0 > ay - (s->vy1 - 1) ? i0 : ay - (s->vy1 - 1);
        i1 = i1 < ay - s->vy0 ? i1 : ay - s->vy0;
    }
    for (long long i = i0; i <= i1; i++) {
        int y = (int)(ay + sy * i);
        long long num = ddx * (y - ty), a = num < 0 ? -num : num;
        long long off = (2 * a + n - 1) / (2 * n);
        int x = tx + (int)(num < 0 ? -off : off);
        if (mask >> ((c + step * i) & 31) & 1)
            gdi_plot(s->d, x, y, s->fg);
        else if (s->opaque)
            gdi_plot(s->d, x, y, s->bg);
    }
}

/* one pixel of a 1-pixel pen, the style counter moving on by one */
void stroke_pixel(struct stroke *s, int x, int y)
{
    if (!s->d || s->failed)
        return;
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
    if (s->w > 1)
        wide(s, x0, y0, x1, y1);
    else
        thin(s, x0, y0, x1, y1);
}

void stroke_end(struct stroke *s)
{
    if (s->nc)
        fill98(s->d, s->pts, s->cnt, s->nc, WINDING, &s->ink);
    mem_free(s->pts);
    mem_free(s->cnt);
    s->pts = NULL;
    s->cnt = NULL;
    s->np = s->nc = s->cap_p = 0;
}

/* a polyline of n surface points (closed: back to the first) */
void stroke_poly(struct dc *d, const POINT *p, int n, int closed)
{
    struct stroke s;
    if (n < 1 || !stroke_begin(d, &s))
        return;
    for (int i = 1; i < n; i++)
        stroke_seg(&s, p[i - 1].x, p[i - 1].y, p[i].x, p[i].y);
    if (closed && n > 1)
        stroke_seg(&s, p[n - 1].x, p[n - 1].y, p[0].x, p[0].y);
    stroke_end(&s);
}
