/* W98GL.DLL: points, lines and polygons made of vertices: clipping, which
 * side is seen, polygon modes and offsets, feedback and selection.
 *
 * Only what the rasterizer cannot take is cut: at the near and far planes,
 * at the program's planes, and to the sides far outside (vtx.wide). The
 * rasterizer stops at the window's edges itself. Feedback and selection
 * see the volume's own sides (vtx.out).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

enum { SIDES = 6 + MAXCLIP };

/* the distance from a plane, positive inside */
static float distance(const struct gl *c, const struct vtx *v, int plane, float guard)
{
    const float *k = v->clip, w = k[3] * guard;
    switch (plane) {
    case 0: return w + k[0];
    case 1: return w - k[0];
    case 2: return w + k[1];
    case 3: return w - k[1];
    case 4: return k[3] + k[2];
    case 5: return k[3] - k[2];
    }
    const float *p = c->s.trans.clip[plane - 6];
    return p[0] * v->eye[0] + p[1] * v->eye[1] + p[2] * v->eye[2] + p[3] * v->eye[3];
}

static void lerp(const struct gl *c, struct vtx *o, const struct vtx *a, const struct vtx *b, float t)
{
#define MIX(f) (o->f = a->f + (b->f - a->f) * t)
    for (int i = 0; i < 4; i++) {
        MIX(clip[i]);
        MIX(r.col[i]);
        MIX(tex[i]);
        if (c->user)
            MIX(eye[i]);
        if (c->s.light.two)
            MIX(back[i]);
    }
    MIX(r.spc[3]);
#undef MIX
    o->edge = a->edge;
}

/* cuts the polygon v in place and returns its new count of vertices; new
 * ones come from pool, and tmp and v have room for most. A
 * polygon that is not convex may need more: it is not drawn. */
static int clip_poly(struct gl *c, struct vtx **v, int n, DWORD planes, float guard, struct vtx *pool, struct vtx **tmp,
                     int most)
{
    struct vtx **in = v, **out = tmp;
    const struct vtx *end = pool + 2 * SIDES;
    for (int p = 0; p < SIDES; p++) {
        if (!(planes >> p & 1))
            continue;
        int k = 0;
        float db = distance(c, in[n - 1], p, guard);
        struct vtx *b = in[n - 1];
        for (int i = 0; i < n; i++) {
            struct vtx *a = b;
            float da = db;
            b = in[i];
            db = distance(c, b, p, guard);
            if (k + 2 > most || pool == end)
                return 0;
            if ((da >= 0) != (db >= 0)) {
                /* always from the inner to the outer: the same point for both neighbours */
                struct vtx *x = pool++;
                if (da >= 0) {
                    lerp(c, x, a, b, da / (da - db));
                    x->edge = 1;                /* along the plane */
                } else {
                    lerp(c, x, b, a, db / (db - da));
                    x->edge = a->edge;
                }
                out[k++] = x;
            }
            if (db >= 0)
                out[k++] = b;
        }
        n = k;
        struct vtx **t = in;
        in = out;
        out = t;
        if (n < 3)
            return 0;
    }
    if (in != v)
        memcpy(v, in, (unsigned)n * sizeof *v);
    return n;
}

/* a new vertex's place; w is positive after the near plane, or nearly 0 */
static void place(struct gl *c, struct vtx *v)
{
    if (v->clip[3] < 1e-10f)
        v->clip[3] = 1e-10f;
    vtx_window(c, v);
    if (v->wide) {                              /* by rounding */
        for (int i = 0; i < 3; i++)
            v->clip[i] = clampf(v->clip[i], -v->clip[3] * (i < 2 ? 4 : 1), v->clip[3] * (i < 2 ? 4 : 1));
        vtx_window(c, v);
    }
}

/* ---- feedback and selection */

void feedback(struct gl *c, float f)
{
    if (c->fbn < c->fbsize)
        c->fb[c->fbn] = f;
    c->fbn++;
}

void feedback_vertex(struct gl *c, const struct vtx *v)
{
    GLenum t = c->fbtype;
    feedback(c, v->r.x + 0.5f);
    feedback(c, (float)c->d->h - v->r.y - 0.5f);
    if (t == GL_2D)
        return;
    feedback(c, v->r.z);
    if (t == GL_4D_COLOR_TEXTURE)
        feedback(c, v->clip[3]);
    if (t == GL_3D)
        return;
    if (c->d->ci)
        feedback(c, v->r.col[0]);
    for (int i = 0; !c->d->ci && i < 4; i++)
        feedback(c, v->r.col[i] * (1 / 255.0f));
    for (int i = 0; t != GL_3D_COLOR && i < 4; i++)
        feedback(c, v->tex[i]);
}

void select_hit(struct gl *c, float z)
{
    if (!c->hit) {
        c->hit = 1;
        c->hitmin = c->hitmax = z;
        return;
    }
    if (z < c->hitmin)
        c->hitmin = z;
    if (z > c->hitmax)
        c->hitmax = z;
}

/* a vertex with the provoking one's colour when shading is flat */
static void feedback_colored(struct gl *c, const struct vtx *v, const struct vtx *prov)
{
    struct vtx t = *v;
    if (c->s.light.shade == GL_FLAT)
        copy4(t.r.col, prov->r.col);
    feedback_vertex(c, &t);
}

/* ---- points and lines */

void prim_point(struct gl *c, struct vtx *v)
{
    if (v->out)
        return;
    if (c->rmode == GL_RENDER) {
        if (ready(c))
            draw_point(c, &v->r);
    } else if (c->rmode == GL_SELECT) {
        select_hit(c, v->r.z);
    } else {
        feedback(c, GL_POINT_TOKEN);
        feedback_vertex(c, v);
    }
}

void stip_reset(struct gl *c) { c->stip_count = 0; }

void prim_line(struct gl *c, struct vtx *a, struct vtx *b, const struct vtx *prov)
{
    struct vtx na, nb;
    int exact = c->rmode != GL_RENDER;
    DWORD planes = exact ? a->out | b->out : a->wide | b->wide;
    if (a->out & b->out)
        return;
    if (!exact && !ready(c))
        return;
    if (planes) {
        float t0 = 0, t1 = 1;
        for (int p = 0; p < SIDES; p++) {
            if (!(planes >> p & 1))
                continue;
            float da = distance(c, a, p, exact ? 1 : 4), db = distance(c, b, p, exact ? 1 : 4);
            if (da < 0 && db < 0)
                return;
            float t = da / (da - db);
            if (da < 0 && t > t0)
                t0 = t;
            if (db < 0 && t < t1)
                t1 = t;
        }
        if (t0 >= t1)
            return;
        struct vtx *oa = a, *ob = b;
        if (t0 > 0) {
            lerp(c, &na, oa, ob, t0);
            place(c, &na);
            a = &na;
        }
        if (t1 < 1) {
            lerp(c, &nb, oa, ob, t1);
            place(c, &nb);
            b = &nb;
        }
    }
    if (c->rmode == GL_SELECT) {
        select_hit(c, a->r.z);
        select_hit(c, b->r.z);
        return;
    }
    if (c->rmode == GL_FEEDBACK) {
        feedback(c, c->stip_count++ ? GL_LINE_TOKEN : GL_LINE_RESET_TOKEN);
        feedback_colored(c, a, prov);
        feedback_colored(c, b, prov);
        return;
    }
    if (c->s.light.shade == GL_FLAT) {
        struct rv x = a->r, y = b->r;
        copy4(x.col, prov->r.col);
        copy4(y.col, prov->r.col);
        draw_line(c, &x, &y);
        return;
    }
    draw_line(c, &a->r, &b->r);
}

/* ---- polygons */

/* twice the area in the window; positive: clockwise (rows go down) */
static float area(struct vtx **v, int n)
{
    float x = v[0]->r.x, y = v[0]->r.y, s = 0;
    for (int i = 1; i + 1 < n; i++)
        s += (v[i]->r.x - x) * (v[i + 1]->r.y - y) - (v[i + 1]->r.x - x) * (v[i]->r.y - y);
    return s;
}

/* glPolygonOffset: the steepest slope and the smallest step of depth */
static float offset(const struct gl *c, struct vtx **v, int n)
{
    float big = 0, dzx = 0, dzy = 0;
    for (int i = 1; i + 1 < n; i++) {           /* the largest of the fan's triangles */
        const struct rv *a = &v[0]->r, *b = &v[i]->r, *d = &v[i + 1]->r;
        float x1 = b->x - a->x, y1 = b->y - a->y, x2 = d->x - a->x, y2 = d->y - a->y, k = x1 * y2 - x2 * y1;
        if (fabsf_(k) <= fabsf_(big))
            continue;
        big = k;
        dzx = ((b->z - a->z) * y2 - (d->z - a->z) * y1) / k;
        dzy = ((d->z - a->z) * x1 - (b->z - a->z) * x2) / k;
    }
    dzx = fabsf_(dzx);
    dzy = fabsf_(dzy);
    return (dzx > dzy ? dzx : dzy) * c->s.poly.factor + c->s.poly.units * (c->d->depth32 ? 1 / 16777216.0f : 1 / 65536.0f);
}

/* a corner with the place and colour that it is drawn with */
static void feedback_as(struct gl *c, const struct vtx *v, const struct rv *r)
{
    struct vtx t = *v;
    t.r = *r;
    feedback_vertex(c, &t);
}

/* the polygon's outline or corners, from the vertices drawn */
static void edges(struct gl *c, struct vtx **v, const struct rv *const *r, int n, GLenum mode)
{
    stip_reset(c);
    for (int i = 0; i < n; i++) {
        if (!v[i]->edge)
            continue;
        int k = i + 1 < n ? i + 1 : 0;
        if (c->rmode == GL_FEEDBACK) {
            feedback(c, mode == GL_POINT ? GL_POINT_TOKEN : c->stip_count++ ? GL_LINE_TOKEN : GL_LINE_RESET_TOKEN);
            feedback_as(c, v[i], r[i]);
            if (mode != GL_POINT)
                feedback_as(c, v[k], r[k]);
        } else if (mode == GL_POINT) {
            draw_point(c, r[i]);
        } else {
            draw_line(c, r[i], r[k]);
        }
    }
}

enum { FEW = 12 };

static void draw_poly(struct gl *c, struct vtx **v, int n, const struct vtx *prov, struct rv *copies, const struct rv **r)
{
    float a = area(v, n);
    int back = (a < 0) != (c->s.poly.front == GL_CCW);
    if (a == 0 && c->s.poly.mode[0] == GL_FILL && c->s.poly.mode[1] == GL_FILL && c->rmode == GL_RENDER)
        return;
    if (on(c, E_CULL_FACE) && (c->s.poly.cull == GL_FRONT_AND_BACK || (c->s.poly.cull == GL_BACK) == back))
        return;
    if (c->rmode == GL_SELECT) {
        for (int i = 0; i < n; i++)
            select_hit(c, v[i]->r.z);
        return;
    }
    GLenum mode = c->s.poly.mode[back];
    int two = back && c->lit && c->s.light.two, flat = c->s.light.shade == GL_FLAT;
    int shift = on(c, mode == GL_FILL ? E_POLYGON_OFFSET_FILL : mode == GL_LINE ? E_POLYGON_OFFSET_LINE : E_POLYGON_OFFSET_POINT);
    const struct rv *f = &prov->r;
    struct rv fc;
    for (int i = 0; i < n; i++)
        r[i] = &v[i]->r;
    if (two || shift || (flat && (mode != GL_FILL || c->rmode == GL_FEEDBACK))) {
        float o = shift ? offset(c, v, n) : 0;
        if (two) {
            fc = prov->r;
            copy4(fc.col, prov->back);
            f = &fc;
        }
        for (int i = 0; i < n; i++) {
            copies[i] = v[i]->r;
            copies[i].z = clampf(copies[i].z + o, 0, 1);
            if (flat)
                copy4(copies[i].col, f->col);
            else if (two)
                copy4(copies[i].col, v[i]->back);
            r[i] = &copies[i];
        }
    }
    if (mode != GL_FILL) {
        edges(c, v, r, n, mode);
        return;
    }
    if (c->rmode == GL_FEEDBACK) {              /* in triangles, as SE hands them out: 1 2 3 and 3 4 1 of a quadrilateral */
        for (int i = 1; i + 1 < n; i++) {
            int of[3] = { 0, i, i + 1 };
            if (n == 4 && i == 2)
                of[0] = 2, of[1] = 3, of[2] = 0;
            feedback(c, GL_POLYGON_TOKEN);
            feedback(c, 3);
            for (int k = 0; k < 3; k++)
                feedback_as(c, v[of[k]], r[of[k]]);
        }
        return;
    }
    for (int i = 1; i + 1 < n; i++)
        draw_tri(c, r[0], r[i], r[i + 1], f);
}

void prim_poly(struct gl *c, struct vtx **v, int n, const struct vtx *prov)
{
    DWORD all = ~0u, any = 0;
    int exact = c->rmode != GL_RENDER;
    for (int i = 0; i < n; i++) {
        all &= v[i]->out;
        any |= exact ? v[i]->out : v[i]->wide;
    }
    if (all || (!exact && !ready(c)))
        return;
    if (!any && n <= FEW) {
        struct rv copies[FEW];
        const struct rv *r[FEW];
        draw_poly(c, v, n, prov, copies, r);
        return;
    }
    /* each plane adds a vertex at most and makes two */
    int most = n + SIDES + 1;
    unsigned lists = (unsigned)most * sizeof(void *);
    BYTE *mem = mem_alloc(lists * 3 + (unsigned)most * sizeof(struct rv) + 2 * SIDES * sizeof(struct vtx));
    if (!mem)
        FAIL(c, GL_OUT_OF_MEMORY);
    struct vtx **list = (struct vtx **)mem, **tmp = (struct vtx **)(mem + lists);
    const struct rv **r = (const struct rv **)(mem + 2 * lists);
    struct rv *copies = (struct rv *)(mem + 3 * lists);
    struct vtx *pool = (struct vtx *)(copies + most);
    memcpy(list, v, (unsigned)n * sizeof *v);
    if (any)
        n = clip_poly(c, list, n, any, exact ? 1 : 4, pool, tmp, most);
    for (int i = 0; i < n; i++)
        if (list[i] >= pool && list[i] < pool + 2 * SIDES)
            place(c, list[i]);
    if (n >= 3)
        draw_poly(c, list, n, prov, copies, r);
    mem_free(mem);
}

/* ---- the calls */

GLF(void, FeedbackBuffer)(GLsizei n, GLenum type, GLfloat *b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (type < GL_2D || type > GL_4D_COLOR_TEXTURE)
        FAIL(c, GL_INVALID_ENUM);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (c->rmode == GL_FEEDBACK)
        FAIL(c, GL_INVALID_OPERATION);
    c->fb = b;
    c->fbsize = n;
    c->fbtype = type;
    c->fbn = 0;
}
GLF(void, SelectBuffer)(GLsizei n, GLuint *b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (c->rmode == GL_SELECT)
        FAIL(c, GL_INVALID_OPERATION);
    c->sel = b;
    c->selsize = n;
}

static void put_name(struct gl *c, DWORD v)
{
    if (c->seln < c->selsize)
        c->sel[c->seln] = v;
    c->seln++;
}
static DWORD hit_depth(float z)                 /* 0..1 to 0..2^32 - 1 */
{
    z = clamp01(z);
    return z >= 1 ? 0xFFFFFFFF : (DWORD)f2i(z * 2147483520.0f) << 1;
}
/* the hits since the names last changed become a record */
static void hit_record(struct gl *c)
{
    if (!c->hit)
        return;
    c->hit = 0;
    put_name(c, (DWORD)c->nnames);
    put_name(c, hit_depth(c->hitmin));
    put_name(c, hit_depth(c->hitmax));
    for (int i = 0; i < c->nnames; i++)
        put_name(c, c->names[i]);
    c->hits++;
}

GLF(GLint, RenderMode)(GLenum m)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    if (m != GL_RENDER && m != GL_SELECT && m != GL_FEEDBACK) {
        gl_err(c, GL_INVALID_ENUM);
        return 0;
    }
    if ((m == GL_SELECT && !c->sel) || (m == GL_FEEDBACK && !c->fb)) {
        gl_err(c, GL_INVALID_OPERATION);
        return 0;
    }
    int r = 0;
    if (c->rmode == GL_SELECT) {
        hit_record(c);
        r = c->seln > c->selsize ? -1 : c->hits;
    } else if (c->rmode == GL_FEEDBACK) {
        r = c->fbn > c->fbsize ? -1 : c->fbn;
    }
    c->rmode = m;
    c->fbn = c->seln = c->hits = c->hit = c->nnames = 0;
    c->dirty |= D_MATRIX;
    return r;
}

GLF(void, InitNames)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->rmode != GL_SELECT)
        return;
    hit_record(c);
    c->nnames = 0;
}
GLF(void, LoadName)(GLuint n)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->rmode != GL_SELECT)
        return;
    if (!c->nnames)
        FAIL(c, GL_INVALID_OPERATION);
    hit_record(c);
    c->names[c->nnames - 1] = n;
}
GLF(void, PushName)(GLuint n)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->rmode != GL_SELECT)
        return;
    hit_record(c);
    if (c->nnames == NAMEDEPTH)
        FAIL(c, GL_STACK_OVERFLOW);
    c->names[c->nnames++] = n;
}
GLF(void, PopName)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->rmode != GL_SELECT)
        return;
    hit_record(c);
    if (!c->nnames)
        FAIL(c, GL_STACK_UNDERFLOW);
    c->nnames--;
}
GLF(void, PassThrough)(GLfloat v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->rmode != GL_FEEDBACK)
        return;
    feedback(c, GL_PASS_THROUGH_TOKEN);
    feedback(c, v);
}
