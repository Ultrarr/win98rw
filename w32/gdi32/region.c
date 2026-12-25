/* GDI32 for win98rw: regions.
 *
 * A region is a list of rectangles in bands: from top to bottom, in a band
 * all with the same rows and from left to right without touching each
 * other, and no two bands one under the other with the same columns. So
 * equal regions have equal lists, and two regions are combined in one pass
 * over both. Programs see this list too (GetRegionData), in the order
 * Windows 98 gives it. What the calls answer follows Windows 98 SE,
 * measured with PATHPRB (docs/cleanroom/paths.md, "Regions").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* ---------------------------------------------------- areas (struct area) */

void area_init(struct area *a)
{
    a->n = 0;
    a->cap = AREA_OWN;
    a->r = a->own;
    rc_set(&a->box, 0, 0, 0, 0);
}

FRAME_CODE void area_free(struct area *a)
{
    if (a->r != a->own)
        mem_free(a->r);
    area_init(a);
}

int area_room(struct area *a, int n)
{
    if (n <= a->cap)
        return 1;
    int cap = imax(n, a->cap * 2);
    RECT *r = mem_alloc_raw((unsigned)cap * sizeof *r);
    if (!r)
        return 0;
    memcpy(r, a->r, (unsigned)a->n * sizeof *r);
    if (a->r != a->own)
        mem_free(a->r);
    a->r = r;
    a->cap = cap;
    return 1;
}

int area_put(struct area *a, int l, int t, int r, int b)
{
    if (l >= r || t >= b)
        return 1;
    if (a->n == a->cap && !area_room(a, a->n + 1))
        return 0;
    rc_set(&a->r[a->n++], l, t, r, b);
    return 1;
}

/* The rectangles from *band on are a new band, the ones from *above up to
 * it the band before: the same columns right below them make it one. */
void area_band(struct area *a, int *above, int *band)
{
    int n = a->n - *band, same = n && n == *band - *above && a->r[*above].bottom == a->r[*band].top;
    const RECT *p = &a->r[*above], *q = &a->r[*band];
    for (int i = 0; same && i < n; i++, p++, q++)
        same = p->left == q->left && p->right == q->right;
    if (same) {
        int bottom = a->r[*band].bottom;
        a->n = *band;
        for (int i = *above; i < *band; i++)
            a->r[i].bottom = bottom;
    } else if (n) {
        *above = *band;
    }
    *band = a->n;
}

void area_fit(struct area *a)
{
    if (!a->n) {
        rc_set(&a->box, 0, 0, 0, 0);
        return;
    }
    const RECT *r = a->r, *e = r + a->n;
    int left = r->left, right = r->right;
    for (r++; r < e; r++) {
        if (r->left < left) left = r->left;
        if (r->right > right) right = r->right;
    }
    rc_set(&a->box, left, a->r->top, right, e[-1].bottom);
}

void area_rect(struct area *a, int l, int t, int r, int b)
{
    a->n = 0;
    area_put(a, l, t, r, b);
    area_fit(a);
}

int area_copy(struct area *d, const struct area *s)
{
    if (d == s)
        return 1;
    if (!area_room(d, s->n))
        return 0;
    d->n = s->n;
    d->box = s->box;
    memcpy(d->r, s->r, (unsigned)s->n * sizeof *d->r);
    return 1;
}

void area_off(struct area *a, int dx, int dy)
{
    for (int i = 0; i < a->n; i++)
        rc_off(&a->r[i], dx, dy);
    if (a->n)
        rc_off(&a->box, dx, dy);
}

int area_hit(const struct area *a, int x, int y)
{
    for (int i = 0; i < a->n; i++)
        if (rc_in(&a->r[i], x, y))
            return 1;
    return 0;
}

int area_kind(const struct area *a) { return !a->n ? NULLREGION : a->n == 1 ? SIMPLEREGION : COMPLEXREGION; }

/* where the band that begins with r ends */
static const RECT *band_end(const RECT *r, const RECT *e)
{
    const int top = r->top;
    do
        r++;
    while (r < e && r->top == top);
    return r;
}

/* the rows from top to bottom of the rectangles r up to e, added to out,
 * which has room for them */
static void rows_put(struct area *out, const RECT *r, const RECT *e, int top, int bottom)
{
    RECT *o = &out->r[out->n];
    out->n += (int)(e - r);
    for (; r < e; r++, o++)
        rc_set(o, r->left, top, r->right, bottom);
}

/* The same rows of what two bands make together; want: bit (in b) * 2 +
 * (in a) is in the result. A band's edges are every second number of its
 * rectangles. */
static void rows_mix(struct area *out, const RECT *a, const RECT *ae, const RECT *b, const RECT *be, int top, int bottom, int want)
{
    RECT *o = &out->r[out->n];
    /* first those that end before the other band begins */
    const int left_a = a->left, left_b = b->left;
    for (; a < ae && a->right < left_b; a++)
        if (want >> 1 & 1) {
            rc_set(o, a->left, top, a->right, bottom);
            o++;
        }
    for (; b < be && b->right < left_a; b++)
        if (want >> 2 & 1) {
            rc_set(o, b->left, top, b->right, bottom);
            o++;
        }
    const LONG *p = &a->left, *pe = &ae->left, *q = &b->left, *qe = &be->left;
    int inside = 0, was = 0, start = 0;
    while (p < pe && q < qe) {
        int x = *p, z = *q, next = x < z ? x : z;
        if (x <= z) {
            inside ^= 1;
            p += 2;
        }
        if (z <= x) {
            inside ^= 2;
            q += 2;
        }
        int now = want >> inside & 1;
        if (now == was)
            continue;
        was = now;
        if (now) {
            start = next;
        } else {
            rc_set(o, start, top, next, bottom);
            o++;
        }
    }
    out->n = (int)(o - out->r);
    /* and what one band has right of the other's end */
    int one = p < pe;
    if (p >= pe && q >= qe)
        return;
    if (!one) {
        p = q;
        pe = qe;
    }
    if (!(want >> (one ? 1 : 2) & 1))
        return;
    if (was) {                          /* in the middle of a rectangle */
        area_put(out, start, top, *p, bottom);
        p += 2;
    }
    rows_put(out, (const RECT *)p, (const RECT *)pe, top, bottom);
}

/* out = a mode b (RGN_AND, _OR, _XOR, _DIFF), all three different areas */
static int area_mix(struct area *out, const struct area *a, const struct area *b, int mode)
{
    static const u8 truth[5] = { 0, 8, 14, 6, 2 };      /* rows_mix's want */
    int want = truth[mode], above = 0, band = 0, y = -0x7FFFFFFF - 1;
    const RECT *p = a->r, *pe = p + a->n, *q = b->r, *qe = q + b->n;    /* what is left of them */
    const RECT *pn = a->n ? band_end(p, pe) : p, *qn = b->n ? band_end(q, qe) : q;    /* their next bands */
    int left = 0x7FFFFFFF, right = -0x7FFFFFFF;
    out->n = 0;
    if (a->n + b->n > AREA_OWN && !area_room(out, a->n + b->n))
        return 0;
    while (p < pe || q < qe) {
        /* the rows from y on in which neither band begins or ends */
        int pt = p < pe ? imax(y, p->top) : 0x7FFFFFFF, qt = q < qe ? imax(y, q->top) : 0x7FFFFFFF;
        int top = imin(pt, qt), bottom = 0x7FFFFFFF, pin = p < pe && pt == top, qin = q < qe && qt == top;
        if (p < pe)
            bottom = pin ? p->bottom : p->top;
        if (q < qe)
            bottom = imin(bottom, qin ? q->bottom : q->top);
        int room = out->n + (int)(pn - p) + (int)(qn - q);
        if (room > out->cap) {
            /* as much as it takes if it goes on like this */
            int done = out->n ? top - out->r->top : 0, all = imax(a->box.bottom, b->box.bottom) - top;
            if (done > 0 && all > 0 && all < 0x8000 && room < 0x4000)
                room += imin(room * all / done, 4 * out->cap);
            if (!area_room(out, room))
                return 0;
        }
        if (pin && qin)
            rows_mix(out, p, pn, q, qn, top, bottom, want);
        else if (want >> (pin ? 1 : 2) & 1)
            rows_put(out, pin ? p : q, pin ? pn : qn, top, bottom);
        if (out->n > band) {
            const RECT *was = &out->r[above], *now = &out->r[band];
            left = imin(left, now->left);
            right = imax(right, out->r[out->n - 1].right);
            /* mostly the first rectangle tells that the columns are others */
            if (was->left != now->left || was->right != now->right) {
                above = band;
                band = out->n;
            } else {
                area_band(out, &above, &band);
            }
        }
        y = bottom;
        if (pin && p->bottom == bottom) {
            p = pn;
            if (p < pe)
                pn = band_end(p, pe);
        }
        if (qin && q->bottom == bottom) {
            q = qn;
            if (q < qe)
                qn = band_end(q, qe);
        }
    }
    if (out->n)
        rc_set(&out->box, left, out->r->top, right, out->r[out->n - 1].bottom);
    else
        rc_set(&out->box, 0, 0, 0, 0);
    return 1;
}

/* d = a mode b; d may be a or b */
int area_combine(struct area *d, const struct area *a, const struct area *b, int mode)
{
    struct area out;
    area_init(&out);
    int ok = area_mix(&out, a, b, mode);
    /* d takes a long list over, unless most of its memory is unused */
    if (ok && out.r != out.own && (out.n > d->cap || (out.n > 16 && out.n > out.cap / 4))) {
        area_free(d);
        *d = out;
        return 1;
    }
    ok = ok && area_copy(d, &out);
    area_free(&out);
    return ok;
}

int area_combine_rect(struct area *d, int l, int t, int r, int b, int mode)
{
    if (mode == RGN_AND && d->n <= 1) {
        RECT x;
        rc_set(&x, l, t, r, b);
        if (!d->n || !rc_and(&x, &x, &d->box))
            rc_set(&x, 0, 0, 0, 0);
        area_rect(d, x.left, x.top, x.right, x.bottom);
        return 1;
    }
    struct area x;
    area_init(&x);
    area_rect(&x, l, t, r, b);
    return area_combine(d, d, &x, mode);
}

/* one more rectangle; those that come in the order of a region are only
 * appended */
struct build { struct area *a; int above, band; };

static int build_rect(struct build *w, RECT q)
{
    struct area *a = w->a;
    RECT r = { imin(q.left, q.right), imin(q.top, q.bottom), imax(q.left, q.right), imax(q.top, q.bottom) };
    if (rc_empty(&r))
        return 1;
    const RECT *last = a->n > w->band ? &a->r[a->n - 1] : NULL;
    if (last && last->top == r.top && last->bottom == r.bottom && last->right < r.left)
        return area_put(a, r.left, r.top, r.right, r.bottom);
    area_band(a, &w->above, &w->band);
    if (!a->n || a->r[a->n - 1].bottom <= r.top)
        return area_put(a, r.left, r.top, r.right, r.bottom);
    if (!area_combine_rect(a, r.left, r.top, r.right, r.bottom, RGN_OR))
        return 0;
    /* its last band is open again */
    w->band = a->n - 1;
    while (w->band && a->r[w->band - 1].top == a->r[w->band].top)
        w->band--;
    w->above = w->band ? w->band - 1 : 0;
    while (w->above && a->r[w->above - 1].top == a->r[w->above].top)
        w->above--;
    return 1;
}

static void build_end(struct build *w)
{
    area_band(w->a, &w->above, &w->band);
    area_fit(w->a);
}

/* --------------------------------------------------------- region objects */

struct area *rgn(HRGN h)
{
    struct gobj *o = obj_get(h, O_RGN);
    return o ? o->u.rgn : NULL;
}

/* a new region without rectangles */
FRAME_CODE static HRGN rgn_new(struct area **a)
{
    HGDIOBJ h = obj_new(O_RGN);
    if (!h)
        return NULL;
    *a = mem_alloc_raw(sizeof **a);
    if (!*a) {
        obj_free(obj_get(h, 0));
        return NULL;
    }
    area_init(*a);
    obj_get(h, 0)->u.rgn = *a;
    return h;
}

/* the finished region, or none if there was no memory for all of it */
static HRGN rgn_done(HRGN h, int ok)
{
    if (ok)
        return h;
    DeleteObject(h);
    return NULL;
}

FRAME_CODE EXPORT HRGN WINAPI CreateRectRgn(int l, int t, int r, int b)
{
    struct area *a;
    HRGN h = rgn_new(&a);
    if (h)
        area_rect(a, imin(l, r), imin(t, b), imax(l, r), imax(t, b));
    return h;
}
EXPORT HRGN WINAPI CreateRectRgnIndirect(const RECT *r) { return CreateRectRgn(r->left, r->top, r->right, r->bottom); }

FRAME_CODE EXPORT BOOL WINAPI SetRectRgn(HRGN h, int l, int t, int r, int b)
{
    struct area *a = rgn(h);
    if (!a)
        return FALSE;
    area_rect(a, imin(l, r), imin(t, b), imax(l, r), imax(t, b));
    return TRUE;
}

/* the rows a brush fills in the same ellipse or rounded rectangle; cw < 0:
 * an ellipse */
static HRGN round_rgn(int l, int t, int r, int b, int cw, int ch)
{
    struct area *a;
    if (r < l) { int z = l; l = r; r = z; }
    if (b < t) { int z = t; t = b; b = z; }
    if (r - l < 2 || b - t < 2)
        return NULL;
    HRGN h = rgn_new(&a);
    if (!h)
        return NULL;
    int ok = gdi_ell_area(a, l, t, r, b, cw, ch);
    rc_set(&a->box, l, t, r - 1, b - 1);
    return rgn_done(h, ok);
}
EXPORT HRGN WINAPI CreateEllipticRgn(int l, int t, int r, int b) { return round_rgn(l, t, r, b, -1, -1); }
EXPORT HRGN WINAPI CreateEllipticRgnIndirect(const RECT *r) { return round_rgn(r->left, r->top, r->right, r->bottom, -1, -1); }
EXPORT HRGN WINAPI CreateRoundRectRgn(int l, int t, int r, int b, int w, int h)
{
    return w && h ? round_rgn(l, t, r, b, iabs(w), iabs(h)) : CreateRectRgn(l, t, r, b);
}

/* The rows Polygon fills. Region coordinates have 16 bits. */
EXPORT HRGN WINAPI CreatePolyPolygonRgn(const POINT *pts, const INT *counts, int npoly, int mode)
{
    if (!pts || !counts || npoly <= 0)
        return NULL;
    int total = 0;
    for (int k = 0; k < npoly; k++) {
        if (counts[k] < 2)
            return NULL;
        total += counts[k];
    }
    POINT *p = mem_alloc_raw((unsigned)total * sizeof *p);
    struct area *a;
    HRGN h = p ? rgn_new(&a) : NULL;
    if (!h) {
        mem_free(p);
        return NULL;
    }
    RECT box = { 0x7FFF, 0x7FFF, -0x8000, -0x8000 };
    for (int i = 0; i < total; i++) {
        p[i].x = (short)pts[i].x;
        p[i].y = (short)pts[i].y;
        rc_set(&box, imin(box.left, p[i].x), imin(box.top, p[i].y), imax(box.right, p[i].x), imax(box.bottom, p[i].y));
    }
    int ok = polygon_area(a, p, counts, npoly, mode == ALTERNATE ? ALTERNATE : WINDING);
    if (a->n)
        a->box = box;                   /* of the points, though the area may be smaller */
    mem_free(p);
    return rgn_done(h, ok);
}
EXPORT HRGN WINAPI CreatePolygonRgn(const POINT *pts, int n, int mode) { return CreatePolyPolygonRgn(pts, &n, 1, mode); }

EXPORT_TURN int WINAPI CombineRgn(HRGN d, HRGN a, HRGN b, int mode)
{
    GDI_TURN;
    struct area *xd = rgn(d), *xa = rgn(a), *xb = rgn(b);
    if (!xd || !xa || mode < RGN_AND || mode > RGN_COPY || (mode != RGN_COPY && !xb))
        return ERROR;
    if (!(mode == RGN_COPY ? area_copy(xd, xa) : area_combine(xd, xa, xb, mode)))
        return ERROR;
    return area_kind(xd);
}

EXPORT int WINAPI OffsetRgn(HRGN h, int dx, int dy)
{
    struct area *a = rgn(h);
    if (!a)
        return ERROR;
    area_off(a, dx, dy);
    return area_kind(a);
}

EXPORT int WINAPI GetRgnBox(HRGN h, RECT *r)
{
    struct area *a = rgn(h);
    if (!a)
        return ERROR;
    *r = a->box;
    return area_kind(a);
}

EXPORT BOOL WINAPI PtInRegion(HRGN h, int x, int y) { struct area *a = rgn(h); return a && area_hit(a, x, y); }
EXPORT BOOL WINAPI RectInRegion(HRGN h, const RECT *r)
{
    struct area *a = rgn(h);
    RECT x, q = { imin(r->left, r->right), imin(r->top, r->bottom), imax(r->left, r->right), imax(r->top, r->bottom) };
    for (int i = 0; a && i < a->n; i++)
        if (rc_and(&x, &a->r[i], &q))
            return TRUE;
    return FALSE;
}

EXPORT BOOL WINAPI EqualRgn(HRGN a, HRGN b)
{
    struct area *x = rgn(a), *y = rgn(b);
    return x && y && x->n == y->n && !memcmp(x->r, y->r, (unsigned)x->n * sizeof *x->r);
}

/* USER32 reads update regions through this */
FRAME_CODE EXPORT int WINAPI W98RW_GdiRgnRects(HRGN h, RECT *out, int max)
{
    struct area *a = rgn(h);
    if (!a)
        return -1;
    memcpy(out, a->r, (unsigned)imin(a->n, max) * sizeof *out);
    return a->n;
}

/* RGNDATA: a header and the rectangles */
EXPORT DWORD WINAPI GetRegionData(HRGN h, DWORD size, LPRGNDATA d)
{
    struct area *a = rgn(h);
    if (!a)
        return 0;
    DWORD need = sizeof(RGNDATAHEADER) + (DWORD)a->n * sizeof(RECT);
    if (!d)
        return need;
    if (size < need)
        return 0;
    d->rdh.dwSize = sizeof(RGNDATAHEADER);
    d->rdh.iType = RDH_RECTANGLES;
    d->rdh.nCount = (DWORD)a->n;
    d->rdh.nRgnSize = (DWORD)a->n * sizeof(RECT);
    d->rdh.rcBound = a->box;
    memcpy(d->Buffer, a->r, (unsigned)a->n * sizeof(RECT));
    return need;
}

static int moved(double v) { int i = (int)(v < 0 ? v - 0.5 : v + 0.5); return i; }

/* The rectangles of d, whatever its size field says, each one's corners
 * moved by x. A rotation has no rectangles to give. */
EXPORT HRGN WINAPI ExtCreateRegion(const XFORM *x, DWORD size, const RGNDATA *d)
{
    if (!d || d->rdh.iType != RDH_RECTANGLES || (x && (x->eM12 != 0 || x->eM21 != 0)))
        return NULL;
    struct area *a;
    HRGN h = rgn_new(&a);
    if (!h)
        return NULL;
    struct build w = { a, 0, 0 };
    const RECT *r = (const RECT *)d->Buffer;
    int ok = 1;
    for (DWORD i = 0; ok && i < d->rdh.nCount; i++) {
        RECT q = r[i];
        if (x)
            rc_set(&q, moved(q.left * x->eM11 + x->eDx), moved(q.top * x->eM22 + x->eDy),
                   moved(q.right * x->eM11 + x->eDx), moved(q.bottom * x->eM22 + x->eDy));
        ok = build_rect(&w, q);
    }
    build_end(&w);
    return rgn_done(h, ok);
}
