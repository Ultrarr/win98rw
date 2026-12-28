/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ---------------------------------------------------------------- lines */

void gdi_begin(struct dc *d) { begin(d); }
void gdi_plot(struct dc *d, int x, int y, u32 v) { plot(d, x, y, v); }


/* one line on its own (LineTo): the style starts again */
static void line(struct dc *d, int x0, int y0, int x1, int y1)
{
    struct stroke s;
    const POINT ends[2] = { { x0, y0 }, { x1, y1 } };
    if (stroke_start(d, &s, ends, 2)) {
        stroke_seg(&s, x0, y0, x1, y1);
        stroke_end(&s);
    }
}

EXPORT BOOL WINAPI MoveToEx(HDC h, int x, int y, POINT *o)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (o) *o = d->cur;
    MF2(d, MFO_MOVETO, x, y);
    d->cur.x = x; d->cur.y = y;
    if (d->path_open)
        d->path_open = 2;           /* the next line starts a figure here */
    return TRUE;
}

EXPORT_TURN BOOL WINAPI LineTo(HDC h, int x, int y)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF2(d, MFO_LINETO, x, y);
    if (d->path_open) {
        if (!path_lineto(d, x, y))
            return FALSE;
    } else {
        line(d, lx(d, d->cur.x), ly(d, d->cur.y), lx(d, x), ly(d, y));
    }
    d->cur.x = x; d->cur.y = y;
    return TRUE;
}

/* The others may run between the segments; the points are the caller's. */
static BOOL polyline(struct turns *t, const POINT *p, int n)
{
    struct dc *d = t->d;
    if (n < 2)
        return FALSE;
    if (d->path_open)
        return path_add(d, p, n, 0);
    struct stroke s;
    if (stroke_begin(d, &s)) {
        s.t = t;
        POINT q[LINE_POINTS];
        for (int i = 1, m; i < n && stroke_turn(&s); i += m - 1) {
            d = s.d;                    /* s adds ox and oy again */
            for (m = 0; m < LINE_POINTS && i - 1 + m < n; m++) {
                q[m].x = lx(d, p[i - 1 + m].x) - t->ox;
                q[m].y = ly(d, p[i - 1 + m].y) - t->oy;
            }
            if (!stroke_driver(&s, q, m) && !stroke_segs(&s, q, m))
                break;
        }
        stroke_end(&s);
    }
    return TRUE;
}

EXPORT_TURN BOOL WINAPI Polyline(HDC h, const POINT *p, int n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || n < 1 || (n < 2 && !MF_IS_WMF(d)))
        return FALSE;
    MF(d, mf_poly(d, MFO_POLYLINE, p, n));
    struct turns t;
    turns_init(&t, h, d, turn_);
    return polyline(&t, p, n);
}

/* 0: the DC is gone, and the call ends */
static int turn_between(struct turns *t) { return !turns_due(t) || draw_turn(t); }

static BOOL lines_to(struct turns *t, const POINT *p, DWORD n)
{
    for (DWORD i = 0; i < n && turn_between(t); i++)
        if (!LineTo(t->h, p[i].x, p[i].y))
            return FALSE;
    return TRUE;
}
EXPORT_TURN BOOL WINAPI PolylineTo(HDC h, const POINT *p, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || !n || MF_IS_WMF(d))
        return FALSE;
    struct turns t;
    turns_init(&t, h, d, turn_);
    if (!d->mf)
        return lines_to(&t, p, n);
    mf_poly(d, MFO_POLYLINETO, p, (int)n);
    return MF_QUIET(d, BOOL, lines_to(&t, p, n));
}

static BOOL polylines(struct turns *t, const POINT *p, const DWORD *c, DWORD n)
{
    for (DWORD i = 0; i < n && t->d && turn_between(t); p += c[i], i++)
        polyline(t, p, (int)c[i]);
    return TRUE;
}
EXPORT_TURN BOOL WINAPI PolyPolyline(HDC h, const POINT *p, const DWORD *c, DWORD n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d))
        return FALSE;
    struct turns t;
    turns_init(&t, h, d, turn_);
    if (!d->mf)
        return polylines(&t, p, c, n);
    mf_polypoly(d, 0, p, (const int *)c, (int)n);
    return MF_QUIET(d, BOOL, polylines(&t, p, c, n));
}

/* --------------------------------------------------------------- shapes */

/* the rows [*y0, *y1) and columns [*x0, *x1) drawing can touch: shapes
 * walk only those, so a shape far larger than the surface (coordinates
 * from a mapping mode or a metafile) costs no more than one that fits */
void gdi_vis_box(struct dc *d, int *x0, int *y0, int *x1, int *y1)
{
    const RECT *b = &d->eff.box;
    *x0 = b->left; *y0 = b->top; *x1 = b->right; *y1 = b->bottom;
}

int area_first(const struct area *a, int y)
{
    int lo = 0, hi = a->n;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (a->r[mid].bottom <= y)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

void gdi_span(struct dc *d, const struct brush_fill *f, int x0, int x1, int y)
{
    struct surf *s = d->s;
    int rop2 = d->rop2;
    if (f->empty || rop2 == R2_NOP || x0 >= x1)
        return;
    int solid = rop2 == R2_COPYPEN && !f->pattern && !f->dither;
    struct rop rop;
    if (!solid || (s->bpp < 16 && s->bpp != 8))
        rop_set(&rop, rop2_code(rop2));
    int ordered = clip_ordered(d);
    for (int i = clip_first(d, y); i < d->eff.n; i++) {
        const RECT *r = &d->eff.r[i];
        if (ordered && y < r->top)
            break;
        if (y < r->top || y >= r->bottom)
            continue;
        int a = imax(x0, r->left), b = imin(x1, r->right);
        if (a >= b)
            continue;
        if (solid && s->bpp == 8) {
            fill8(row(s, y) + a, s->pitch, b - a, 1, f->solid);
            continue;
        }
        if (solid && s->bpp >= 16) {
            fill_wide(s, a, y, b - a, 1, f->solid);
            continue;
        }
        brush_row(d, f, &rop, a, y, b - a);
    }
}

/* several, from top to bottom: rectangle by visible rectangle */
void gdi_spans(struct dc *d, const struct brush_fill *f, const struct span *v, int n)
{
    struct surf *s = d->s;
    int copy = d->rop2 == R2_COPYPEN, bypp = s->bpp / 8, pitch = s->pitch;
    if (n < 1 || f->empty || d->rop2 == R2_NOP)
        return;
    if (copy && !f->pattern && !f->dither && (bypp == 1 || bypp == 4)) {
        u32 ink = f->solid;
        for (int i = clip_first(d, v->y); i < d->eff.n; i++) {
            const RECT r = d->eff.r[i];
            const struct span *p = v, *e = v + n;
            for (; p < e; p++) {
                int a = imax(p->x0, r.left), w = imin(p->x1, r.right) - a;
                if (w <= 0 || p->y < r.top || p->y >= r.bottom)
                    continue;
                u8 *at = s->bits + p->y * pitch;
                if (bypp == 1) {
                    fill8(at + a, pitch, w, 1, ink);
                } else {
                    unsigned di, cx;
                    __asm__ volatile("rep stosl" : "=&D"(di), "=&c"(cx) : "0"((u32 *)at + a), "1"(w), "a"(ink) : "memory");
                }
            }
        }
        return;
    }
    int plain = copy && !f->pattern && !f->dither && bypp, tiled = copy && !plain && bypp && !f->gaps;
    struct rop rop;
    rop_set(&rop, rop2_code(d->rop2));
    for (int i = clip_first(d, v->y); i < d->eff.n; i++) {
        const RECT r = d->eff.r[i];
        const struct span *p = v, *e = v + n;
        for (; p < e; p++) {
            int a = imax(p->x0, r.left), w = imin(p->x1, r.right) - a, y = p->y;
            const u8 *line;
            if (w <= 0 || y < r.top || y >= r.bottom)
                continue;
            if (plain)
                fill_wide(s, a, y, w, 1, f->solid);
            else if (tiled && (line = brush_line(d, f, y, bypp)))
                line_put(s->bits + y * pitch + a * bypp, line, (a & 7) * bypp, w * bypp, bypp);
            else
                brush_row(d, f, &rop, a, y, w);
        }
    }
}

/* the brush over a rectangle in the DC's ROP2; one colour goes out in one
 * piece */
static void inside(struct turns *w, struct brush_fill *f, int l, int t, int r, int b)
{
    struct dc *d = w->d;
    int x0, y0, x1, y1;
    if (!f->empty && !f->pattern && !f->dither) {
        RECT q = { l, t, r, b };
        fill_rect(d, &q, f->solid, d->rop2);
        begin(d);                       /* the outline is the CPU's */
        return;
    }
    gdi_vis_box(d, &x0, &y0, &x1, &y1);
    for (int y = imax(t, y0), left = 0; y < imin(b, y1); y++) {
        gdi_span(d, f, l, r, y);
        if (++left & 3 || !turns_due(w))
            continue;
        int ox = w->ox, oy = w->oy;     /* the others' turn between the rows */
        if (!draw_turn(w))
            return;
        d = w->d;
        prepare_shape(d, d->brush, f);
        l += w->ox - ox;
        r += w->ox - ox;
        y += w->oy - oy;
        b += w->oy - oy;
        gdi_vis_box(d, &x0, &y0, &x1, &y1);
        y = imax(y, y0 - 1);
    }
}

/* A rectangle or an ellipse by the display driver, pen (1 pixel, solid;
 * NULL: none) and brush together, in each visible rectangle that it
 * touches. 0: draw it yourself */
static int shape_driver(struct dc *d, int kind, const RECT *q, const struct pen *p, const struct brush_fill *f)
{
    u8 px[8 * 8 * 4];
    u32 v = p ? dc_color(d, p->color) : 0;
    int plain = !f->pattern && !f->dither && !f->gaps;
    if (!on_chip(d->s) || !drv_can_shape(kind) || (p && (p->style != PS_SOLID || pen_width(d, p) > 1)) ||
        q->left < -0x4000 || q->top < -0x4000 || q->right > 0x4000 || q->bottom > 0x4000)
        return 0;
    /* in its bitmaps S3MM.DRV leaves ellipses to the engine and has patterns
     * start at the screen's (0,0) */
    if (d->s->chip && (kind == DRV_ELLIPSE || (!f->empty && !plain)))
        return 0;
    const int known = !f->empty && !plain && drv_tile_known(f->look);
    if (!f->empty && !plain && !known && !brush_tile(d, f, px))
        return 0;
    if (d->rop2 == R2_NOP || (!p && f->empty))
        return 1;
    gdi_chip(d->s);
    for (int i = 0; i < d->eff.n; i++) {
        RECT r;
        if (rc_and(&r, &d->eff.r[i], q) &&
            !drv_shape(d->s, kind, &d->eff.r[i], q, p ? &v : NULL, !f->empty && plain ? &f->solid : NULL,
                       f->empty || plain ? 0 : f->look, f->empty || plain || known ? NULL : px, d->rop2))
            return 0;                   /* a refusal: of the first rectangle */
    }
    return 1;
}

/* a shape in q and its outline, which may be a wide one. lines: a narrow
 * outline counts as lines do; a rectangle's on the screen does not */
static void shape_over(struct dc *d, const RECT *q, int lines)
{
    if (!gdi_told(d))
        return;
    struct pen *p = cur_pen(d);
    int w = p && p->style != PS_NULL ? pen_width(d, p) : 0;
    if (d->bounds & BOUNDS_ON) {
        int o = w && p->style == PS_INSIDEFRAME ? 1 : w;
        RECT b = { q->left - o / 2, q->top - o / 2, q->right - 1 + (o + 1) / 2, q->bottom - 1 + (o + 1) / 2 };
        bounds_add(d, &b);
        if (w == 1 && lines)
            bounds_add(d, NULL);
    }
    RECT r = { q->left - w, q->top - w, q->right + w, q->bottom + w };
    gdi_over_picture(d, &r);
}

/* so many bytes under an outline are quicker filled twice than its four sides
 * one by one, and nobody sees the first colour */
#define TWICE_BYTES 4096

/* Whether the display driver's fills do for the inside of a rectangle; the
 * pen's colour v goes first all over a small one, and *all says so */
static int inside_driver(struct dc *d, const RECT *q, const struct brush_fill *f, u32 v, int *all)
{
    const int plain = !f->pattern && !f->dither;
    if (!on_chip(d->s) || (!plain && !d->s->is_screen) || f->empty || f->gaps || !drv_can(0xF0, plain ? drv_plain(f->solid) : 1))
        return 0;
    const RECT in = { q->left + 1, q->top + 1, q->right - 1, q->bottom - 1 };
    *all = drv_can(0xF0, drv_plain(v)) && (q->right - q->left) * (d->s->bpp / 8) <= TWICE_BYTES / (q->bottom - q->top);
    if (*all)
        fill_rect(d, q, v, R2_COPYPEN);
    if (plain)
        fill_rect(d, &in, f->solid, R2_COPYPEN);
    else
        fill_brush(d, &in, f, 0xF0, NULL);
    return 1;
}

EXPORT_TURN BOOL WINAPI Rectangle(HDC h, int l, int t, int r, int b)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF4(d, MFO_RECTANGLE, l, t, r, b);
    if (d->path_open)
        return FALSE;                   /* no part of a path on Windows 98 */
    RECT q;
    lrect(d, &q, l, t, r, b);
    if (q.left == q.right || q.top == q.bottom)
        return TRUE;                    /* nothing, not even its outline */
    shape_over(d, &q, !d->s->is_screen);
    int L = q.left, T = q.top, R = q.right, B = q.bottom;
    struct brush_fill f;
    prepare_shape(d, d->brush, &f);
    struct pen *p = cur_pen(d);
    if (shape_driver(d, DRV_RECTANGLE, &q, p && p->style != PS_NULL ? p : NULL, &f))
        return TRUE;
    /* one pixel of one colour: its sides are fills too */
    const int sides = p && p->style == PS_SOLID && d->rop2 == R2_COPYPEN && R - L > 2 && B - T > 2 && pen_width(d, p) <= 1;
    int all = 0, done = sides && inside_driver(d, &q, &f, dc_color(d, p->color), &all);
    if (all)
        return TRUE;
    if (!done)
        begin(d);
    int vx0, vy0, vx1, vy1;
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    struct turns go;
    turns_init(&go, h, d, turn_);
    if (!p || p->style == PS_NULL) {
        inside(&go, &f, L, T, R - 1, B - 1);
        return TRUE;
    }
    if (!done)
        inside(&go, &f, L + 1, T + 1, R - 1, B - 1);
    d = go.d;
    p = d ? cur_pen(d) : NULL;
    if (!p)
        return TRUE;
    L += go.ox; R += go.ox;
    T += go.oy; B += go.oy;
    if (sides) {
        const RECT side[4] = { { L, T, R, T + 1 }, { L, B - 1, R, B }, { L, T + 1, L + 1, B - 1 }, { R - 1, T + 1, R, B - 1 } };
        fill_rects(d, side, 4, dc_color(d, p->color), R2_COPYPEN);
        return TRUE;
    }
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    int w = pen_width(d, p);
    if (w > 1) {
        /* a wide pen: a frame with square corners whatever the nib,
         * centred on the outline or (PS_INSIDEFRAME) inside the box */
        int a = w / 2, c = w - a, ol, ot, or_, ob, il, it, ir, ib;
        if (p->style == PS_INSIDEFRAME) {
            ol = L; ot = T; or_ = R; ob = B;
            il = L + w; it = T + w; ir = R - w; ib = B - w;
        } else {
            ol = L - a; ot = T - a; or_ = R - 1 + c; ob = B - 1 + c;
            il = L + c; it = T + c; ir = R - 1 - a; ib = B - 1 - a;
        }
        struct brush_fill ink = { 0 };
        ink.solid = dc_color(d, p->color);
        for (int y = imax(ot, vy0); y < imin(ob, vy1); y++) {
            if (y < it || y >= ib || il >= ir) {
                gdi_span(d, &ink, ol, or_, y);
            } else {
                gdi_span(d, &ink, ol, il, y);
                gdi_span(d, &ink, ir, or_, y);
            }
        }
        return TRUE;
    }
    /* one pixel: a polyline round the box, the style running on */
    POINT o[4] = { { L, T }, { R - 1, T }, { R - 1, B - 1 }, { L, B - 1 } };
    int told = d->bounds & BOUNDS_ON && d->s->is_screen;    /* shape_over has told it */
    if (told)
        d->bounds &= ~BOUNDS_ON;
    stroke_poly(d, o, 4, 1, NULL);
    if (told)
        d->bounds |= BOUNDS_ON;
    return TRUE;
}


/* Record the leftmost pixel on each row of one quadrant. Start at the
 * end of the longer axis, swapping the walk for wide ellipses. The
 * midpoint between the two possible next pixels decides the minor step.
 * Use doubled coordinates for the midpoint, so no division is needed. */
#define EDGE_WALK(T)                                                                    \
    T aa = (T)(a * a), bb = (T)(b * b), limit = 4 * aa * bb;                            \
    for (;;) {                                                                          \
        int row = swap ? a - x : b - y;                                                 \
        if (!swap || row != previous)                                                   \
            edge[row] = swap ? b - y : a - x;                                           \
        previous = row;                                                                 \
        if (x == a && !y)                                                               \
            break;                                                                      \
        if (bb * x < aa * y || !y) {                                                    \
            x++;                                                                        \
            if (y && 4 * bb * x * x + aa * (2 * y - 1) * (2 * y - 1) > limit)           \
                y--;                                                                    \
        } else {                                                                        \
            y--;                                                                        \
            if (x < a && bb * (2 * x + 1) * (2 * x + 1) + 4 * aa * y * y < limit)       \
                x++;                                                                    \
        }                                                                               \
    }
static void ellipse_edge(u16 *edge, int rx, int ry)
{
    if (!rx || !ry) {
        memset(edge, 0, (ry + 1) * sizeof *edge);
        return;
    }
    int swap = rx > ry, a = imin(rx, ry), b = imax(rx, ry);
    int x = 0, y = b, previous = -1;
    if (a <= 0x3FFF / b) {              /* a pixel off the ellipse the sums are less than 3 * limit */
        EDGE_WALK(u32)
    } else {
        EDGE_WALK(u64)
    }
#undef EDGE_WALK
    /* A horizontal run turning straight down shares its last pixel
     * with the next row. Leave that pixel to the vertical run. */
    for (int i = 1; i < ry; i++)
        if (edge[i - 1] > edge[i] + 1 && edge[i] == edge[i + 1])
            edge[i]++;
}

/* how far row i of an ellipse or its corners is from the box's sides */
static inline int inset(const u16 *edge, int ry, int row, int last)
{
    return edge[imin(ry, imin(row, last - row))];
}

/* The rows of an ellipse in the box l, t, r, b: its outline and what it
 * encloses (outline), or what a brush fills (brush: no right or bottom
 * edge); cw, ch: the corner ellipse of a rounded rectangle (cw < 0: the
 * whole box). Wide pens draw the ring between two of them. */
struct ell_rows { int l, t, r, b, ry, last, brush, whole; u16 *edge, local[128]; };

static int er_init(struct ell_rows *e, int l, int t, int r, int b, int brush, int cw, int ch)
{
    e->edge = NULL;
    e->whole = 0;
    e->l = l; e->t = t; e->r = r; e->b = b; e->brush = brush;
    u32 w = (u32)r - l, h = (u32)b - t;
    if (r - l < 2 || b - t < 2 || w > 0xFFFF || h > 0xFFFF)
        return 0;
    int rx = (w - 1) / 2;
    e->ry = (h - 1) / 2;
    e->last = h - 1;
    if (cw >= 0) {                      /* a rounded rectangle's corners */
        rx = imin(rx, cw / 2);
        e->ry = imin(e->ry, imax(ch, 0) / 2);
        if (!rx || !e->ry)
            rx = e->ry = 0;
    }
    e->edge = e->ry < 128 ? e->local : mem_alloc_raw((e->ry + 1) * sizeof *e->edge);
    if (!e->edge)
        return 0;
    ellipse_edge(e->edge, rx, e->ry);
    return 1;
}

static void er_free(struct ell_rows *e)
{
    if (e->edge && e->edge != e->local)
        mem_free(e->edge);
    e->edge = NULL;
}

static int er_span(const struct ell_rows *e, int y, int *x0, int *x1)
{
    int i = y - e->t;
    if (e->whole) {
        *x0 = e->l;
        *x1 = e->r;
        return y >= e->t && y < e->b && e->l < e->r;
    }
    if (!e->edge || i < 0 || i > e->last || (e->brush && i == e->last))
        return 0;
    int off = inset(e->edge, e->ry, i, e->last);
    if (e->brush)
        off = imax(off, inset(e->edge, e->ry, i + 1, e->last) - 1);
    *x0 = e->l + off;
    *x1 = e->brush ? e->r - 1 - off : e->r - off;
    return *x0 < *x1;
}

/* the rows from to to - 1, off from the sides of the box */
static inline int ell_put(struct area *a, const struct ell_rows *e, int off, int from, int to)
{
    if (e->l + off >= e->r - 1 - off)
        return 1;
    if (a->n == a->cap && !area_room(a, a->n + 1))
        return 0;
    rc_set(&a->r[a->n++], e->l + off, e->t + from, e->r - 1 - off, e->t + to);
    return 1;
}

/* What er_span says of a brush, the rows that are alike as one rectangle.
 * The sides only come out down to row ry, are straight up to row last - ry
 * and go in again from there, where the row below counts as well. */
static int ell_area(struct area *a, const struct ell_rows *e)
{
    const u16 *edge = e->edge;
    const int ry = e->ry, last = e->last;
    int from = 0, off = edge[0];
    if (!area_room(a, a->n + imin(2 * ry, 256)))
        return 0;
    for (int i = 1; i <= ry; i++) {
        if (edge[i] == off)
            continue;
        if (!ell_put(a, e, off, from, i))
            return 0;
        from = i;
        off = edge[i];
    }
    for (int k = ry; k > 0; k--) {
        int in = imax(edge[k], edge[k - 1] - 1);
        if (in == off)
            continue;
        if (from < last - k && !ell_put(a, e, off, from, last - k))
            return 0;
        from = last - k;
        off = in;
    }
    return from >= last || ell_put(a, e, off, from, last);
}

/* the same for the ellipse in q, with gdi_ell_ring's edge of it */
int gdi_ring_area(struct area *a, const RECT *q, const u16 *edge)
{
    struct ell_rows e;
    e.l = q->left; e.t = q->top; e.r = q->right; e.b = q->bottom;
    e.last = q->bottom - q->top - 1;
    e.ry = e.last / 2;
    e.brush = 1;
    e.edge = (u16 *)edge;
    return ell_area(a, &e);
}

/* a region's rows: what a brush fills */
int gdi_ell_area(struct area *a, int l, int t, int r, int b, int cw, int ch)
{
    struct ell_rows e;
    int ok = er_init(&e, l, t, r, b, 1, cw, ch) && ell_area(a, &e);
    er_free(&e);
    return ok;
}

/* A wide pen's outline of an ellipse (cw < 0) or a rounded rectangle
 * (corners cw x ch, logical): the ring between the brush areas w/2 out
 * and in (corners grown and shrunk by w), or for PS_INSIDEFRAME between
 * the outline of the box and the outline w further in (corners shrunk
 * by 2w). */
void gdi_ring(struct dc *d, int l, int t, int r, int b, int cw, int ch, const struct pen *p, int w)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    if (cw >= 0) {
        cw = iabs(lwx(d, cw));
        ch = iabs(lwy(d, ch));
    }
    int a = w / 2, c = w - a, ell = cw < 0, less;
    struct ell_rows out, in;
    int ok;
    /* no inner shape is left: the outer one is solid */
    if (p->style == PS_INSIDEFRAME) {
        less = 2 * w;
        ok = er_init(&out, q.left, q.top, q.right, q.bottom, 0, cw, ch);
        er_init(&in, q.left + w, q.top + w, q.right - w, q.bottom - w, 0,
                ell ? -1 : imax(0, cw - less), ell ? -1 : imax(0, ch - less));
    } else {
        less = w;
        ok = er_init(&out, q.left - a, q.top - a, q.right + c, q.bottom + c, 1, ell ? -1 : cw + w, ell ? -1 : ch + w);
        er_init(&in, q.left + c, q.top + c, q.right - a, q.bottom - a, 1,
                ell ? -1 : imax(0, cw - less), ell ? -1 : imax(0, ch - less));
    }
    in.whole = !ell && (cw < less || ch < less);    /* the corners are used up: every pixel of the box */
    if (ok) {
        struct brush_fill ink = { 0 };
        ink.solid = dc_color(d, p->color);
        int vx0, vy0, vx1, vy1;
        gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
        shape_over(d, &q, 1);
        begin(d);
        for (int y = imax(vy0, out.t); y < imin(vy1, out.b); y++) {
            int x0, x1, i0, i1;
            if (!er_span(&out, y, &x0, &x1))
                continue;
            if (er_span(&in, y, &i0, &i1)) {
                gdi_span(d, &ink, x0, i0, y);
                gdi_span(d, &ink, i1, x1, y);
            } else {
                gdi_span(d, &ink, x0, x1, y);
            }
        }
    }
    er_free(&out);
    er_free(&in);
}

/* The rows of a figure as rectangles: rows with the same columns are one,
 * which the chip fills at once, and an upright side of the outline is one
 * column. With apart no pixel is both the brush's and the pen's: the chip's
 * rectangles come last then, and nobody has to wait for them. Otherwise a
 * row's brush goes before its pen. */
#define FIG_RECTS 32
struct figure {
    struct dc *d;
    const struct brush_fill *fill, *ink;
    int apart;
    struct { int n; RECT r[FIG_RECTS]; } part[3];      /* the brush, the pen on the left and on the right */
};

static void figure_brush(struct figure *g)
{
    struct dc *d = g->d;
    const struct brush_fill *f = g->fill;
    int n = g->part[0].n, large = 0;
    RECT *r = g->part[0].r;
    if (f->pattern || f->dither || f->gaps) {
        for (int i = 0; i < n; i++)
            fill_brush(d, &r[i], f, rop2_code(d->rop2), NULL);
        return;
    }
    for (int i = 0; g->apart && i < n; i++)     /* the large ones to the end */
        if ((r[i].bottom - r[i].top) * (r[i].right - r[i].left) < CHIP_PIXELS) {
            RECT x = r[i];
            r[i] = r[large];
            r[large++] = x;
        }
    if (n)
        fill_rects(d, r, n, f->solid, d->rop2);
}

static void figure_flush(struct figure *g)
{
    if (!g->apart)
        figure_brush(g);
    for (int k = 1; k < 3; k++)
        if (g->part[k].n)
            fill_rects(g->d, g->part[k].r, g->part[k].n, g->ink->solid, g->d->rop2);
    if (g->apart)
        figure_brush(g);
    g->part[0].n = g->part[1].n = g->part[2].n = 0;
}

static inline void figure_rows(struct figure *g, int k, int x0, int x1, int y, int rows)
{
    int n = g->part[k].n;
    RECT *r = &g->part[k].r[n - 1];
    if (x0 >= x1)
        return;
    if (n && r->bottom == y && r->left == x0 && r->right == x1) {
        r->bottom += rows;
        return;
    }
    rc_set(++r, x0, y, x1, y + rows);
    g->part[k].n = n + 1;
}

/* Zero corner dimensions select an ellipse. The same quadrant reflected
 * at both ends leaves any extra rows and columns in the straight sides. */
BOOL gdi_rounded(struct turns *go, int l, int t, int r, int b, int cw, int ch, int only)
{
    struct dc *d = go->d;
    RECT q;
    lrect(d, &q, l, t, r, b);
    shape_over(d, &q, 1);
    int vx0, vy0, vx1, vy1;
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    int top = imax(q.top, vy0), bottom = imin(q.bottom, vy1);
    if (top >= bottom || q.left >= vx1 || q.right <= vx0)
        return TRUE;
    u32 w = (u32)q.right - q.left, h = (u32)q.bottom - q.top;
    if (w < 2 || h < 2)
        return TRUE;
    struct pen *p = cur_pen(d);
    int pen = !only && p && p->style != PS_NULL;
    struct brush_fill fill, ink;
    memset(&ink, 0, __builtin_offsetof(struct brush_fill, tile));
    prepare_shape(d, d->brush, &fill);
    if (!cw && shape_driver(d, DRV_ELLIPSE, &q, pen ? p : NULL, &fill))
        return TRUE;
    int rx = (w - 1) / 2, ry = (h - 1) / 2;
    if (cw) {
        rx = imin(rx, iabs(lwx(d, cw) / 2));
        ry = imin(ry, iabs(lwy(d, ch) / 2));
    }
    /* Bound the table and midpoint products to Win9x coordinate sizes. */
    if (rx > 32767 || ry > 32767 || h > 0x7fffffff)
        return FALSE;
    u16 local[128], *edge = ry < 128 ? local : mem_alloc_raw((ry + 1) * sizeof *edge);
    if (!edge)
        return FALSE;
    ellipse_edge(edge, rx, ry);
    if (pen)
        ink.solid = dc_color(d, p->color);
    struct figure g;
    g.d = d;
    g.fill = &fill;
    g.ink = &ink;
    g.apart = pen && d->rop2 == R2_COPYPEN;
    g.part[0].n = g.part[1].n = g.part[2].n = 0;
    int last = h - 1;
    for (int y = top, rows; y < bottom; y += rows) {
        int i = y - q.top, off = inset(edge, ry, i, last);
        int next = i < last ? inset(edge, ry, i + 1, last) : 0;
        int prev = i ? inset(edge, ry, i - 1, last) : 0;
        int inner = imax(off + 1, imax(prev, next));
        int whole = !i || i == last || q.left + inner >= q.right - inner;      /* the pen's */
        /* between the corners all rows are the same */
        rows = i > ry && i < last - ry ? imin(bottom, q.top + last - ry) - y : 1;
        /* The brush excludes the right and bottom edges. Paint it before
         * the outline even with a pen selected, as visible under XOR. */
        if (i < last && !fill.empty && !(g.apart && whole)) {
            int start = g.apart ? inner : imax(off, next - 1);
            figure_rows(&g, 0, q.left + start, q.right - (g.apart ? 0 : 1) - start, y, rows);
        }
        if (pen && whole) {
            figure_rows(&g, 1, q.left + off, q.right - off, y, rows);
        } else if (pen) {
            figure_rows(&g, 1, q.left + off, q.left + inner, y, rows);
            figure_rows(&g, 2, q.right - inner, q.right - off, y, rows);
        }
        int due = turns_due(go);
        if (due || g.part[0].n == FIG_RECTS || g.part[1].n == FIG_RECTS || g.part[2].n == FIG_RECTS)
            figure_flush(&g);
        if (due && y + rows < bottom) {
            int ox = go->ox, oy = go->oy;
            if (!draw_turn(go))
                break;
            g.d = d = go->d;
            prepare_shape(d, d->brush, &fill);
            p = cur_pen(d);
            if (pen && p)
                ink.solid = dc_color(d, p->color);
            g.apart = pen && d->rop2 == R2_COPYPEN;
            rc_off(&q, go->ox - ox, go->oy - oy);
            y += go->oy - oy;
            gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
            bottom = imin(q.bottom, vy1);
            y = imax(y, vy0 - rows);
        }
    }
    figure_flush(&g);
    if (edge != local)
        mem_free(edge);
    return TRUE;
}

/* a row's pixels from x down to to, and from x up to before to */
static inline POINT *ring_left(POINT *o, int x, int to, int y)
{
    for (; x >= to; x--, o++)
        o->x = x, o->y = y;
    return o;
}
static inline POINT *ring_right(POINT *o, int x, int to, int y)
{
    for (; x < to; x++, o++)
        o->x = x, o->y = y;
    return o;
}

/* The pixels of the 1-pixel outline Ellipse (or RoundRect with device
 * corners cw x ch, cw > 0) draws in the device box q, in order
 * counterclockwise on screen, starting from the right: sorted by the
 * angle of each pixel's centre about the centre of the box. Windows 98
 * draws 1-pixel arcs, pies and chords as parts of it. *rows_edge (or NULL):
 * how far each row of the upper half is from the box's side, in the same
 * block of memory. */
POINT *gdi_ell_ring(const RECT *q, int cw, int ch, int *count, const u16 **rows_edge)
{
    *count = 0;
    u32 w = (u32)q->right - q->left, h = (u32)q->bottom - q->top;
    if (q->right - q->left < 2 || q->bottom - q->top < 2 || w > 0xFFFF || h > 0xFFFF)
        return NULL;
    int rx = (w - 1) / 2, ry = (h - 1) / 2, last = h - 1;
    if (cw > 0) {
        rx = imin(rx, cw / 2);
        ry = imin(ry, ch / 2);
    }
    /* Each row of the upper half and its outline left and right of the
     * middle column: a0 to a1 and b0 to b1. The lower half is its mirror
     * image. */
    int mid = (q->left + q->right) >> 1, upper = last / 2;
    struct runs { int a0, a1, b0, b1; } few[100], *rows = upper < 100 ? few : mem_alloc_raw((upper + 1) * sizeof *rows);
    POINT *out = mem_alloc_raw(2 * (w + h + 4) * sizeof *out + (ry + 1) * sizeof(u16));
    if (!rows || !out) {
        if (rows != few)
            mem_free(rows);
        mem_free(out);
        return NULL;
    }
    u16 *edge = (u16 *)(out + 2 * (w + h + 4));
    ellipse_edge(edge, rx, ry);
    if (rows_edge)
        *rows_edge = edge;
    struct runs *v = rows;
    for (int i = 0, prev = 0, off = edge[0]; i <= upper; i++, v++) {
        int next = i < upper ? edge[imin(ry, i + 1)] : i < last ? inset(edge, ry, i + 1, last) : 0;
        int inner = imax(off + 1, imax(prev, next));
        v->a0 = q->left + off;
        v->b1 = q->right - off;
        if (!i || v->a0 - off + inner >= v->b1 + off - inner) {
            v->a1 = v->b0 = mid;
        } else {
            v->a1 = q->left + inner;
            v->b0 = q->right - inner;
        }
        prev = off;
        off = next;
    }
    /* Counterclockwise from the right: a quarter's rows and the pixels in
     * them follow one another by angle. */
    POINT *o = out;
    int y = q->top + upper;
    for (v = &rows[upper]; v >= rows; v--, y--)
        o = ring_left(o, v->b1 - 1, v->b0, y);
    y = q->top;
    for (v = rows; v <= &rows[upper]; v++, y++)
        o = ring_left(o, v->a1 - 1, v->a0, y);
    for (v = &rows[last - upper - 1]; v >= rows; v--, y++)
        o = ring_right(o, v->a0, v->a1, y);
    y = q->bottom - 1;
    for (v = rows; v <= &rows[last - upper - 1]; v++, y--)
        o = ring_right(o, v->b0, v->b1, y);
    if (rows != few)
        mem_free(rows);
    *count = (int)(o - out);
    return out;
}

EXPORT_TURN BOOL WINAPI Ellipse(HDC h, int l, int t, int r, int b)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF4(d, MFO_ELLIPSE, l, t, r, b);
    if (d->path_open)
        return FALSE;
    struct pen *p = cur_pen(d);
    int w = p && p->style != PS_NULL ? pen_width(d, p) : 1;
    if (l == r || t == b)
        return TRUE;
    struct turns go;
    turns_init(&go, h, d, turn_);
    if (w <= 1 && p && p->style >= PS_DASH && p->style <= PS_DASHDOTDOT) {
        gdi_rounded(&go, l, t, r, b, 0, 0, 1);
        if (go.d)
            gdi_styled_ring(go.d, l, t, r, b, 0, 0);
        return TRUE;
    }
    if (w <= 1)
        return gdi_rounded(&go, l, t, r, b, 0, 0, 0);
    /* a wide pen: the brush inside, then a ring */
    gdi_rounded(&go, l, t, r, b, 0, 0, 1);
    p = go.d ? cur_pen(go.d) : NULL;
    if (p)
        gdi_ring(go.d, l, t, r, b, -1, -1, p, w);
    return TRUE;
}


/* polygons in the fill mode, several as one area (holes where ALTERNATE
 * says so), then their outlines */
static BOOL polypolygon(HDC h, const POINT *pt, const INT *c, int n, int program, int many)
{
    struct dc *d = dc_get(h);
    if (!d || !pt || !c || n < 1)
        return FALSE;
    int total = 0;
    for (int k = 0; k < n; k++) {
        if (c[k] < 2)
            return FALSE;
        total += c[k];
    }
    MF(d, mf_polypoly(d, 1, pt, c, n));
    if (d->path_open) {
        for (int k = 0; k < n; pt += c[k], k++)
            if (!path_add(d, pt, c[k], 1) || (many && !path_again(d)))
                return FALSE;
        return TRUE;
    }
    POINT *p = mem_alloc_raw((unsigned)total * sizeof *p);
    if (!p)
        return FALSE;
    for (int i = 0; i < total; i++) {
        p[i].x = lx(d, pt[i].x);
        p[i].y = ly(d, pt[i].y);
    }
    begin(d);
    struct turns t;
    turns_init(&t, h, d, program);
    fill_polys(d, p, c, n, &t);
    const POINT *q = p;
    for (int k = 0; k < n && t.d && turn_between(&t); q += c[k], k++)
        stroke_poly(t.d, q, c[k], 1, &t);
    mem_free(p);
    return TRUE;
}
EXPORT_TURN BOOL WINAPI PolyPolygon(HDC h, const POINT *pt, const INT *c, int n)
{
    GDI_TURN;
    return polypolygon(h, pt, c, n, turn_, 1);
}

EXPORT_TURN BOOL WINAPI Polygon(HDC h, const POINT *pt, int n)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (n == 1 && !d->path_open)
        return TRUE;                    /* a point: nothing to draw, but no error */
    if (!d->mf)
        return polypolygon(h, pt, &n, 1, turn_, 0);
    if (n >= 2)
        mf_poly(d, MFO_POLYGON, pt, n);
    return MF_QUIET(d, BOOL, polypolygon(h, pt, &n, 1, 0, 0));
}

EXPORT_TURN BOOL WINAPI PatBlt(HDC h, int x, int y, int w, int hh, DWORD rop)
{
    GDI_TURN;
    struct part part;
    part.rows = part.more = 0;
again:;
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF(d, mf_blt(d, x, y, w, hh, NULL, 0, 0, 0, 0, rop, MF_PATBLT));
    if (uses_src(rop >> 16 & 0xFF))         /* there is none: nothing is drawn, as on Windows 98 */
        return TRUE;
    if (w < 0) { x += w; w = -w; }
    if (hh < 0) { y += hh; hh = -hh; }
    RECT r;
    lrect(d, &r, x, y, x + w, y + hh);
    if (fill_again(d, &r, d->brush, rop >> 16 & 0xFF))
        return TRUE;
    brush_rect(d, &r, d->brush, rop, turn_ && !d->mf ? &part : NULL);
    if (part.more && part_turn(&part, h, NULL, NULL))
        goto again;
    return TRUE;
}

/* USER32's FillRect and FrameRect: a rectangle (logical coordinates) in
 * brush b, without selecting the brush into the DC and back. For anything
 * but a brush it is the one that the DC has. */
EXPORT BOOL WINAPI W98RW_GdiFill(HDC h, const RECT *rc, HBRUSH b)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!obj_get(b, O_BRUSH))
        b = d->brush;
    MF(d, mf_fill(d, rc, b));
    RECT r;
    lrect(d, &r, rc->left, rc->top, rc->right, rc->bottom);
    rc_order(&r);
    if (!fill_again(d, &r, b, 0xF0))
        brush_rect(d, &r, b, PATCOPY, NULL);
    return TRUE;
}

/* USER32's DrawFocusRect: four lines one unit wide in the grey brush, all of
 * them whatever the size, so a rectangle one unit wide or high is inverted
 * twice and only its ends stay. Windows 98 draws none that is empty or the
 * wrong way round on the surface, except the sides of one 0 units wide, and
 * none under a mirrored y axis (docs/cleanroom/inverting.md). FALSE: a
 * metafile or no DC, where USER32 makes the calls one by one */
EXPORT BOOL WINAPI W98RW_GdiFocus(HDC h, const RECT *rc)
{
    struct dc *d = dc_get(h);
    if (!d || d->mf)
        return FALSE;
    int l = rc->left, t = rc->top, r = rc->right, b = rc->bottom;
    int mirrored = lx(d, 1) < lx(d, 0);
    if (t >= b || ly(d, t) >= ly(d, b) || (mirrored ? l <= r : l > r))
        return TRUE;
    if (mirrored) {
        int k = l;
        l = r;
        r = k;
    }
    u32 px[2] = { dc_color(d, d->text), dc_color(d, d->bk) };
    RECT e[4];
    lrect(d, &e[0], l, t, r, t + 1);
    lrect(d, &e[1], l, b - 1, r, b);
    lrect(d, &e[2], l, t + 1, l + 1, b - 1);
    lrect(d, &e[3], r - 1, t + 1, r, b - 1);
    for (int i = 0; i < 4; i++)
        gdi_over(d, &e[i]);
    begin(d);
    for (int i = 0; i < 4; i++)
        grey_xor(d, &e[i], px);
    return TRUE;
}

/* The others may run between a region's rectangles. The region itself can
 * go meanwhile, so the call goes on with a copy from the first turn on. */
struct rgn_walk { struct turns t; const struct area *a; struct area own; };
static void walk_init(struct rgn_walk *w, HDC h, struct dc *d, const struct area *a, int program)
{
    turns_init(&w->t, h, d, program);
    w->a = a;
    area_init(&w->own);
}
/* after a turn: 1, 0 if the DC is gone; -1: there was none */
static int walk_turn(struct rgn_walk *w)
{
    if (!turns_due(&w->t))
        return -1;
    if (w->a != &w->own) {
        if (!area_copy(&w->own, w->a))
            return -1;
        w->a = &w->own;
    }
    return draw_turn(&w->t);
}

/* A visible rectangle in a brush that is not one colour. One a few pixels
 * wide goes down its columns, whose pixels repeat every 8 rows; not on a
 * banked screen, which would go through its windows each time. */
#define TALL_WIDE 4
static void tile_rect(struct dc *d, const struct brush_fill *f, const struct rop *copy, const RECT *x)
{
    struct surf *s = d->s;
    int bypp = s->bpp / 8, w = x->right - x->left, h = x->bottom - x->top, step = 8 * s->pitch;
    const u8 *line = bypp ? brush_line(d, f, x->top, bypp) : NULL;
    if (!line || w > TALL_WIDE || bypp == 3 || (s->is_screen && drv_banked)) {
        if (line && lines_put(d, f, x))
            return;
        for (int y = x->top; y < x->bottom; y++)
            brush_row(d, f, copy, x->left, y, w);
        return;
    }
    u8 *p = row(s, x->top) + x->left * bypp;
    for (int k = 0; k < h && k < 8; k++, p += s->pitch) {
        if (k)
            line = brush_line(d, f, x->top + k, bypp);
        for (int i = 0; i < w; i++) {
            int n = (h - k + 7) >> 3, at = (x->left + i) & 7;
            u8 *q = p + i * bypp;
            if (bypp == 1) {
                u8 v = line[at];
                do { *q = v; q += step; } while (--n);
            } else if (bypp == 2) {
                u16 v = ((const u16 *)line)[at];
                do { *(u16 *)q = v; q += step; } while (--n);
            } else {
                u32 v = ((const u32 *)line)[at];
                do { *(u32 *)q = v; q += step; } while (--n);
            }
        }
    }
}

/* n rectangles of a region in a brush that is not one colour */
static void tile_rects(struct dc *d, const RECT *rc, int n, const struct brush_fill *f)
{
    if (d->s->is_screen && drv_can(0xF0, 1)) {
        for (; n > 0; n--, rc++)
            fill_brush(d, rc, f, 0xF0, NULL);
        return;
    }
    if (gdi_told(d))
        for (int i = 0; i < n; i++)
            gdi_over(d, &rc[i]);
    begin(d);
    struct rop copy;
    rop_set(&copy, 0xF0);
    int ordered = clip_ordered(d);
    for (; n > 0; n--, rc++)
        for (int i = clip_first(d, rc->top); i < d->eff.n; i++) {
            RECT x;
            if (ordered && d->eff.r[i].top >= rc->bottom)
                break;
            if (rc_and(&x, &d->eff.r[i], rc))
                tile_rect(d, f, &copy, &x);
        }
}

/* FillRect and FrameRect are in USER32; these are GDI's region fills.
 * invert: every pixel, whatever the brush b */
static void fill_area(HDC h, struct dc *d, const struct area *a, HBRUSH b, int invert, int program)
{
    struct brush_fill f;
    struct rgn_walk w;
    if (!invert)
        prepare_shape(d, b, &f);
    walk_init(&w, h, d, a, program);
    for (int i = 0, n = w.a->n; i < n && (invert || !f.empty); ) {
        const RECT *r = w.a->r;
        RECT some[32];
        int k = 0, pixels = 0;
        /* no more than some ms of them */
        for (; k < 32 && i < n && pixels < BAND_ROWS; k++, i++) {
            lrect(d, &some[k], r[i].left, r[i].top, r[i].right, r[i].bottom);
            pixels += (some[k].right - some[k].left) * (some[k].bottom - some[k].top);
        }
        if (invert)
            fill_rects(d, some, k, 0, R2_NOT);
        else if (!f.pattern && !f.dither && !f.gaps)
            fill_rects(d, some, k, f.solid, R2_COPYPEN);
        else
            tile_rects(d, some, k, &f);
        int turn = i < n ? walk_turn(&w) : -1;
        if (!turn)
            break;
        if (turn > 0) {
            d = w.t.d;
            if (!invert)
                prepare_shape(d, b, &f);
        }
    }
    area_free(&w.own);
}

static BOOL fill_region(HDC h, HRGN r, HBRUSH b, int op, int program)
{
    struct dc *d = dc_get(h);
    struct area *a = rgn(r);
    if (!d)
        return FALSE;
    if (a) {
        MF(d, mf_rgn(d, op, r, b, 0, 0));
        fill_area(h, d, a, b, op == MF_INVERTRGN, program);
    }
    return TRUE;
}
EXPORT_TURN BOOL WINAPI FillRgn(HDC h, HRGN r, HBRUSH b) { GDI_TURN; return fill_region(h, r, b, MF_FILLRGN, turn_); }
EXPORT_TURN BOOL WINAPI PaintRgn(HDC h, HRGN r)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    return d && fill_region(h, r, d->brush, MF_PAINTRGN, turn_);
}
EXPORT_TURN BOOL WINAPI InvertRgn(HDC h, HRGN r) { GDI_TURN; return fill_region(h, r, NULL, MF_INVERTRGN, turn_); }
/* what is less than w from the region's left and right edges or less than
 * hh from its top and bottom ones: all but the pixels with a rectangle of
 * the region that far around them */
EXPORT_TURN BOOL WINAPI FrameRgn(HDC h, HRGN r, HBRUSH b, int w, int hh)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    struct area *a = rgn(r), in, to;
    if (!d || d->rec == REC_WMF)
        return FALSE;
    if (!a)
        return TRUE;
    if (d->mf)
        mf_rgn(d, MF_FRAMERGN, r, b, w, hh);
    w = iabs(w);
    hh = iabs(hh);
    area_init(&in);
    area_init(&to);
    int ok = area_copy(&in, a);
    for (int i = 0; ok && i < 4; i++) {     /* moved both ways, first along x, then along y */
        if (!(i & 1))
            ok = area_copy(&to, &in);
        int by = i ? i == 1 ? -2 * w : i == 2 ? hh : -2 * hh : w;
        area_off(&to, i < 2 ? by : 0, i < 2 ? 0 : by);
        ok = ok && area_combine(&in, &in, &to, RGN_AND);
    }
    ok = ok && area_combine(&in, a, &in, RGN_DIFF);
    if (ok)
        fill_area(h, d, &in, b, 0, turn_);
    area_free(&in);
    area_free(&to);
    return ok;
}
