/* GDI32 for win98rw: the outline of a wide pen's line in a path.
 *
 * WidenPath and StrokePath turn a figure into the polygon the pen covers,
 * in the way Windows 98 SE does (measured with PATHPRB; the rules and what
 * is left are in docs/cleanroom/paths.md): an open figure gives one
 * polygon (the start's cap, one side with its joins, the end's cap, the
 * other side back), a closed one gives two (one for each side). Points
 * are in 1/16 of a device pixel, as everywhere in a path.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define NIB_MAX 32

/* The round nib, from its top counterclockwise as seen on the screen: the
 * vertices the pen's sides run through (whole half pixels), and the points
 * drawn between two of them, which lie a little closer to the centre. The
 * outermost points to the left and right are drawn twice. */
struct nib {
    int w, n, round;                        /* round: cap and join both use the nib */
    int cap, join;
    double blunt;                           /* 1 + the cosine of the sharpest corner that gets a point */
    struct { int x, y, ix, iy, sx, sy, twice; } p[NIB_MAX];
    struct { POINT d; int i; } side[2];     /* nib_side's last answers; a corner asks for its two lines several times */
    int newer;
};

/* the vertices of a quarter of the small nibs, in half pixels; {0}: the end */
static const u8 small_nib[6][4][2] = {
    { { 0, 1 } },
    { { 1, 2 } },
    { { 1, 3 }, { 3, 1 } },
    { { 1, 4 }, { 3, 3 }, { 4, 1 } },
    { { 1, 5 }, { 3, 4 }, { 4, 3 }, { 5, 1 } },
    { { 1, 6 }, { 3, 5 }, { 5, 3 }, { 6, 1 } },
};

static int down(double v) { int i = (int)v; return i - (v < i); }
static int near_(double v) { return down(v + 0.5); }

/* How far from the nib's middle its outline is drawn at t, in 1/16 pixel,
 * along one axis: a quarter circle as a Bezier curve whose control points
 * lie a little nearer than for the best circle, on whole 1/16 pixels too.
 * back: a value half way goes out (across, in the quarters drawn towards
 * the top and the bottom) */
static int inner(int w, double t, int back)
{
    double u = 1 - t;
    int r = 8 * w, k = (int)(0.547 * r) + 1;
    return down((3 * u * t * t + t * t * t) * r + 3 * u * u * t * k - (back ? 0.49 : 0.51));
}

/* where the larger nibs have points between the axes; how many */
static int nib_steps(int w, double *t)
{
    static const u8 eighths[4][7] = { { 4 }, { 2, 4, 6 }, { 1, 2, 4, 6, 7 }, { 1, 2, 3, 4, 5, 6, 7 } };
    int k = w < 12 ? 0 : w < 48 ? 1 : w < 59 ? 2 : 3, n = 2 * k + 1;
    for (int i = 0; i < n; i++)
        t[i] = eighths[k][i] / 8.0;
    return n;
}

static void nib_put(struct nib *b, int x, int y, int ix, int iy, int twice)
{
    int i = b->n++;
    b->p[i].x = x;
    b->p[i].y = y;
    b->p[i].ix = ix;
    b->p[i].iy = iy;
    b->p[i].sx = x;
    b->p[i].sy = y;
    b->p[i].twice = twice;
}

static void nib_small(struct nib *b)
{
    const u8 (*q)[2] = small_nib[b->w - 1];
    int r = 8 * b->w, m = 0;
    while (m < 4 && q[m][1])
        m++;
    for (int side = 0; side < 4; side++) {      /* top left, bottom left, bottom right, top right */
        int left = side < 2, top = side == 0 || side == 3, back = side & 1;
        if (b->w == 1 && !back)
            nib_put(b, 0, top ? -r : r, 0, top ? -r : r - 1, 0);
        if (b->w <= 2 && back)
            nib_put(b, left ? -r : r, 0, left ? -r + 1 : r - 1, left, 1);
        for (int i = 0; i < m; i++) {
            int k = back ? m - 1 - i : i, x = 8 * q[k][0], y = 8 * q[k][1];
            if (!x)
                continue;
            nib_put(b, left ? -x : x, top ? -y : y, left ? 1 - x : x - 1, !top ? y - 1 : left ? 1 - y : -y,
                    b->w > 2 && back && !i);
        }
    }
}

static void nib_large(struct nib *b)
{
    double t[7];
    int r = 8 * b->w, n = nib_steps(b->w, t);
    for (int side = 0; side < 4; side++) {
        int left = side < 2, top = side == 0 || side == 3, back = side & 1;
        if (back)
            nib_put(b, left ? -r : r, 0, left ? 1 - r : r - 1, left, 1);
        else
            nib_put(b, 0, top ? -r : r, 0, top ? -r : r - 1, 0);
        for (int i = 0; i < n; i++) {
            double tx = back ? 1 - t[i] : t[i];
            int ix = inner(b->w, tx, back), iy = inner(b->w, 1 - tx, 0);
            int x = inner(b->w, tx, 0) + 1, y = iy + 1;     /* the vertex itself; drawn cut off to 1/16 pixel */
            int hx = 8 * down(x / 8.0 + 0.5), hy = 8 * down(y / 8.0 + 0.5);
            nib_put(b, left ? -hx : hx, top ? -hy : hy, left ? -ix : ix, !top ? iy : left ? -iy : -iy - 1, 0);
            b->p[b->n - 1].sx = left ? -x : x;
            b->p[b->n - 1].sy = top ? -y : y;
        }
    }
}

static double cross_(POINT a, POINT b) { return (double)a.x * b.y - (double)a.y * b.x; }
static POINT pt_neg(POINT a) { a.x = -a.x; a.y = -a.y; return a; }
static double length(POINT d) { return sq_root((double)d.x * d.x + (double)d.y * d.y); }

/* the vertex farthest to the side of direction d; of two, the one farther
 * along (for a line upwards or straight to the left: farther back) */
static int nib_side(struct nib *b, POINT d)
{
    for (int k = 0; k < 2; k++)
        if (b->side[k].d.x == d.x && b->side[k].d.y == d.y && (d.x || d.y)) {
            b->newer = k;
            return b->side[k].i;
        }
    int s = d.y < 0 || (!d.y && d.x < 0) ? -1 : 1, best = 0;
    double most = 0, along = 0;
    for (int i = 0; i < b->n; i++) {
        double v = (double)d.y * b->p[i].sx - (double)d.x * b->p[i].sy;
        double a = s * ((double)d.x * b->p[i].sx + (double)d.y * b->p[i].sy);
        if (!i || v > most || (v == most && a > along)) {
            best = i;
            most = v;
            along = a;
        }
    }
    b->newer ^= 1;
    b->side[b->newer].d = d;
    b->side[b->newer].i = best;
    return best;
}

/* Half the pen at a right angle to d, where flat and square ends or
 * bevelled and mitred corners need it, in whole half pixels. The nib is
 * taken as a polygon that turns evenly: the middle of a side stands for the
 * side's own direction, and from there to the middle of the next side the
 * direction goes from the one to the other, each counting with its length. */
static POINT nib_normal(const struct nib *b, POINT d)
{
    double q[12][2], nx = iabs(d.y), ny = iabs(d.x), x = 0, y = 0;
    int n = 1;                              /* a quarter from top to right, one more point at either end */
    if (b->w == 2) {
        q[n][0] = 1;
        q[n++][1] = 2;
        q[n][0] = 2;
        q[n++][1] = 0;
    } else if (b->w <= 6) {
        for (int i = 0; i < 4 && small_nib[b->w - 1][i][1]; i++) {
            q[n][0] = small_nib[b->w - 1][i][0];
            q[n++][1] = small_nib[b->w - 1][i][1];
        }
    } else {
        double t[7];
        int m = nib_steps(b->w, t);
        q[n][0] = 0;
        q[n++][1] = b->w;
        for (int i = 0; i < m; i++) {
            q[n][0] = (inner(b->w, t[i], 0) + 1) / 8.0;
            q[n++][1] = (inner(b->w, 1 - t[i], 0) + 1) / 8.0;
        }
        q[n][0] = b->w;
        q[n++][1] = 0;
    }
    int top = q[1][0] == 0 ? 2 : 1, right = q[n - 1][1] == 0 ? n - 2 : n - 1;
    q[0][0] = -q[top][0];
    q[0][1] = q[top][1];
    q[n][0] = q[right][0];
    q[n][1] = -q[right][1];
    for (int i = 1; i < n; i++) {
        double ex = q[i][0] - q[i - 1][0], ey = q[i][1] - q[i - 1][1];
        double fx = q[i + 1][0] - q[i][0], fy = q[i + 1][1] - q[i][1];
        double u = ex * nx + ey * ny, v = -(fx * nx + fy * ny);
        if (u >= 0 && v >= 0 && u + v > 0) {
            u = u / (u + v) - 0.5;          /* sides before the point (below 0) and after it */
            x = q[i][0] + u * (u < 0 ? ex : fx);
            y = q[i][1] + u * (u < 0 ? ey : fy);
            break;
        }
    }
    POINT r = { 8 * down(x + 0.4375), 8 * down(y + 0.5625) };
    if (d.y < 0)
        r.x = -r.x;
    if (d.x >= 0)
        r.y = -r.y;
    return r;
}

/* the side of the line in direction d, at an end or at a corner */
static POINT side_of(struct nib *b, POINT d, int corner)
{
    if (!b->round && !(corner && b->join == PS_JOIN_ROUND && b->cap != PS_ENDCAP_FLAT))
        return nib_normal(b, d);
    int i = nib_side(b, d);
    POINT r = { b->p[i].x, b->p[i].y };
    return r;
}

/* the polygon that is being made */
struct outline { struct gpath *g; int first, ok; };

static void put(struct outline *o, POINT c, int x, int y)
{
    o->ok = o->ok && gpath_put(o->g, c.x + x, c.y + y, o->first ? PT_MOVETO : PT_LINETO);
    o->first = 0;
}

static void put_nib(struct outline *o, const struct nib *b, POINT c, int i)
{
    for (int k = 0; k <= b->p[i].twice; k++)
        put(o, c, b->p[i].ix, b->p[i].iy);
}

static void outline_end(struct outline *o)
{
    if (!o->first && o->ok)
        o->g->t[o->g->n - 1] |= PT_CLOSEFIGURE;
    o->first = 1;
}

/* the nib's points strictly between directions u and v, counterclockwise */
static void put_between(struct outline *o, const struct nib *b, POINT c, POINT u, POINT v, int twice)
{
    double turn = cross_(u, v);
    u8 in[NIB_MAX];
    int start = 0;
    for (int i = 0; i < b->n; i++) {
        POINT p = { b->p[i].ix, b->p[i].iy };
        int past = cross_(u, p) < 0, before = cross_(p, v) < 0;
        in[i] = turn < 0 ? past && before : turn > 0 ? past || before : past;
    }
    for (int i = 0; i < b->n; i++)
        if (in[i] && !in[i ? i - 1 : b->n - 1])
            start = i;
    for (int i = 0; i < b->n; i++)
        if (in[(start + i) % b->n]) {
            const int k = (start + i) % b->n;
            if (twice)
                put_nib(o, b, c, k);
            else
                put(o, c, b->p[k].ix, b->p[k].iy);
        }
}

/* an end of an open figure at c, the line there in direction d */
static void put_cap(struct outline *o, struct nib *b, POINT c, POINT d, int start)
{
    POINT e = { 0, 0 }, v = side_of(b, d, 0);
    if (!start)
        v = pt_neg(v);
    if (b->cap == PS_ENDCAP_SQUARE) {
        double l = length(d) / (start ? -8 : 8) / b->w;
        e.x = d.x / l < 0 ? -near_(-d.x / l) : near_(d.x / l);
        e.y = d.y / l < 0 ? -near_(-d.y / l) : near_(d.y / l);
    }
    put(o, c, v.x + e.x, v.y + e.y);
    if (b->cap == PS_ENDCAP_ROUND && b->round) {
        int i = nib_side(b, d), j = (i + b->n / 2) % b->n;
        if (!start) {
            int k = i;
            i = j;
            j = k;
        }
        for (int k = (i + 1) % b->n; k != j; k = (k + 1) % b->n)
            put_nib(o, b, c, k);
        if (b->p[j].twice)
            put(o, c, b->p[j].ix, b->p[j].iy);
    } else if (b->cap == PS_ENDCAP_ROUND) {
        put_between(o, b, c, v, pt_neg(v), 1);
    }
    put(o, c, e.x - v.x, e.y - v.y);
}

/* The corner at c between directions d1 and d2, on one side: back 0 the
 * side passed on the way there, 1 the other one, passed on the way back */
static void put_join(struct outline *o, struct nib *b, POINT c, POINT d1, POINT d2, int back)
{
    POINT v1 = side_of(b, d1, 1), v2 = side_of(b, d2, 1);
    double turn = cross_(d1, d2);
    if (v1.x == v2.x && v1.y == v2.y) {
        put(o, c, back ? v1.x : -v1.x, back ? v1.y : -v1.y);
        return;
    }
    POINT u = back ? v2 : pt_neg(v1), v = back ? v1 : pt_neg(v2);
    put(o, c, u.x, u.y);
    if ((turn >= 0) != back) {              /* the inner side goes through the corner itself */
        put(o, c, 0, 0);
        if (b->join == PS_JOIN_ROUND && b->cap == PS_ENDCAP_FLAT) {
            put(o, c, v.x, v.y);
            put_between(o, b, c, v, u, 0);
            put(o, c, u.x, u.y);
            put(o, c, 0, 0);
        }
    } else if (b->join == PS_JOIN_ROUND && b->cap != PS_ENDCAP_FLAT) {
        int s1 = nib_side(b, d1), s2 = nib_side(b, d2), half = b->n / 2;
        int i = back ? s2 : (s1 + half) % b->n, j = back ? s1 : (s2 + half) % b->n;
        for (int k = (i + 1) % b->n; k != j; k = (k + 1) % b->n)
            put(o, c, b->p[k].ix, b->p[k].iy);
    } else if (b->join == PS_JOIN_ROUND) {
        put_between(o, b, c, u, v, 0);
    } else if (b->join == PS_JOIN_MITER && turn != 0) {
        /* where the two outer sides meet, as far away as the
         * miter limit lets it be (10: at a cosine of -0.98) */
        double cosine = ((double)d1.x * d2.x + (double)d1.y * d2.y) / (length(d1) * length(d2));
        if (1 + cosine >= b->blunt) {
            POINT a = back ? d2 : d1, z = back ? d1 : d2;
            double k = ((double)(v.x - u.x) * z.y - (double)(v.y - u.y) * z.x) / cross_(a, z);
            put(o, c, near_(u.x + k * a.x), near_(u.y + k * a.y));
        }
    }
    put(o, c, v.x, v.y);
}

/* before the next corner: the others' turn if it is due; 0: it is over */
static int corner(struct outline *o, struct turns *t)
{
    if (o->ok && turns_due(t) && !draw_turn(t))
        o->ok = 0;
    return o->ok;
}

static POINT towards(const POINT *p, int i, int n)
{
    const POINT *a = &p[i % n], *z = &p[(i + 1) % n];
    POINT d = { z->x - a->x, z->y - a->y };
    return d;
}

/* The figure p (n points; they are changed) as a pen w pixels wide covers
 * it, added to g. ext: the pen's cap and join; miter:
 * the DC's miter limit. The others may run between the corners (t, or NULL).
 * 0: out of memory, or the DC is gone */
int widen_figure(struct gpath *g, POINT *p, int n, int closed, int w, DWORD ext, FLOAT miter, struct turns *t)
{
    struct nib b;
    struct outline o = { g, 1, 1 };
    int m = 0;
    for (int i = 0; i < n; i++)             /* repeated points count once */
        if (!m || p[i].x != p[m - 1].x || p[i].y != p[m - 1].y)
            p[m++] = p[i];
    if (closed && m > 1 && p[m - 1].x == p[0].x && p[m - 1].y == p[0].y)
        m--;
    memset(&b, 0, sizeof b);
    b.w = w;
    b.cap = (int)(ext & PS_ENDCAP_MASK);
    b.join = (int)(ext & PS_JOIN_MASK);
    b.blunt = 2 / ((double)miter * miter);
    b.round = b.cap == PS_ENDCAP_ROUND && b.join == PS_JOIN_ROUND;
    if (w <= 6)
        nib_small(&b);
    else
        nib_large(&b);
    if (m < 2) {                            /* a dot: only a round cap shows it */
        POINT right = { 1, 0 };
        if (m && b.cap == PS_ENDCAP_ROUND) {
            put_cap(&o, &b, p[0], right, 1);
            put_cap(&o, &b, p[0], right, 0);
            outline_end(&o);
        }
        return o.ok;
    }
    if (closed) {
        for (int i = 1; i <= m && corner(&o, t); i++)
            put_join(&o, &b, p[i % m], towards(p, i - 1, m), towards(p, i, m), 0);
        outline_end(&o);
        for (int i = m; i > 0 && corner(&o, t); i--)
            put_join(&o, &b, p[i % m], towards(p, i - 1, m), towards(p, i, m), 1);
    } else {
        put_cap(&o, &b, p[0], towards(p, 0, m), 1);
        for (int i = 1; i < m - 1 && corner(&o, t); i++)
            put_join(&o, &b, p[i], towards(p, i - 1, m), towards(p, i, m), 0);
        put_cap(&o, &b, p[m - 1], towards(p, m - 2, m), 0);
        for (int i = m - 2; i > 0 && corner(&o, t); i--)
            put_join(&o, &b, p[i], towards(p, i - 1, m), towards(p, i, m), 1);
    }
    outline_end(&o);
    return o.ok;
}
