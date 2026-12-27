/* OPENGL32.DLL: wglUseFontOutlines, the characters of a TrueType font as
 * display lists of lines or solid polygons (docs/cleanroom/opengl.md
 * "Outlines").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"
#include <GL/gl.h>
#include <GL/glu.h>

#define COS_STRAIGHT 0.99996192306      /* half a degree: an outline goes straight on there */
#define COS_TANGENT 0.70710678119       /* 45 degrees: a curve goes on from a line */
#define COARSEST 0.035                  /* em: no curve is drawn further off, whatever the program allows */
#define COS_SMOOTH 0.0                  /* 90 degrees: a curve goes on from a curve */

enum { LINE, CURVE };
struct vert {
    float x, y;
    u8 edge;                            /* LINE or CURVE: what begins here */
    u8 inner;                           /* inside of a curve, for add() and close_ring() only */
};
struct ring { int at, n; };             /* a contour without its end, which is its beginning */
/* what the tessellator said, to be drawn once or twice */
struct cmd {
    enum { BEGIN, VERTEX, END } what;
    GLenum mode;
    float x, y;
};
struct cross {                          /* a point where contours cross */
    struct cross *next;
    struct vert v;
};
struct glyph {
    double em, tolerance;               /* in the units of the font */
    struct buf { void *p; int n, max; } verts, rings, cmds;
    struct cross *crosses;
    int bad;                            /* no memory, or the tessellator failed */
};

/* one more item of size bytes at the end */
static void *more(struct glyph *g, struct buf *b, int size)
{
    if (b->n == b->max) {
        int max = b->max ? 2 * b->max : 64;
        void *p = b->p ? HeapReAlloc(GetProcessHeap(), 0, b->p, (SIZE_T)(max * size)) : HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(max * size));
        if (!p) {
            g->bad = 1;
            return NULL;
        }
        b->p = p;
        b->max = max;
    }
    return (char *)b->p + b->n++ * size;
}
static void buf_free(struct buf *b)
{
    if (b->p)
        HeapFree(GetProcessHeap(), 0, b->p);
}
static struct vert *verts_of(const struct glyph *g, const struct ring *r) { return (struct vert *)g->verts.p + r->at; }

/* ---- the outline */

struct point { double x, y; };

static double root(double x)
{
    __asm__("fsqrt" : "+t"(x));
    return x;
}
static double length(double x, double y) { return root(x * x + y * y); }
static double of_fixed(FIXED f) { return f.value + f.fract / 65536.0; }
static struct point point_of(const POINTFX *p) { return (struct point){ of_fixed(p->x), of_fixed(p->y) }; }
static struct point middle(struct point a, struct point b) { return (struct point){ (a.x + b.x) / 2, (a.y + b.y) / 2 }; }

/* the contour goes on to p; edge: how it comes there */
static void add(struct glyph *g, struct ring *r, struct point p, int edge, int inner)
{
    const float x = (float)(p.x / g->em), y = (float)(p.y / g->em);
    if (r->n) {
        struct vert *last = verts_of(g, r) + r->n - 1;
        if (last->x == x && last->y == y)
            return;
        last->edge = (u8)edge;
    }
    struct vert *v = more(g, &g->verts, sizeof *v);
    if (v) {
        *v = (struct vert){ x, y, LINE, (u8)inner };
        r->n++;
    }
}

/* A curve is drawn as the control points of its equal parts, twice as many
 * until they are near enough. The point between two curves that Windows
 * leaves out of its outline is not among them. */
static void conic(struct glyph *g, struct ring *r, struct point a, struct point c, struct point b, int last)
{
    double off = length(a.x - 2 * c.x + b.x, a.y - 2 * c.y + b.y) / 4;
    int n = 1;
    for (; off > g->tolerance && n < 1024; off /= 4)
        n *= 2;
    for (int i = 0; i < n; i++) {
        const double s = (double)i / n, t = (double)(i + 1) / n;
        const double ka = (1 - s) * (1 - t), kc = (1 - s) * t + (1 - t) * s, kb = s * t;
        add(g, r, (struct point){ ka * a.x + kc * c.x + kb * b.x, ka * a.y + kc * c.y + kb * b.y }, CURVE, 1);
    }
    if (last)
        add(g, r, b, CURVE, 0);
}

/* does the outline turn at b by less than the angle with this cosine? */
static int turns_less(const struct vert *a, const struct vert *b, const struct vert *c, double cosine)
{
    const double x = b->x - a->x, y = b->y - a->y, u = c->x - b->x, v = c->y - b->y;
    return x * u + y * v > cosine * length(x, y) * length(u, v);
}

/* the end is the beginning; the points where the outline goes straight on
 * into or out of a curve are left out. If that is its beginning, it begins
 * with its last point. */
static void close_ring(struct glyph *g, struct ring *r)
{
    struct vert *v = verts_of(g, r);
    int n = r->n, kept = 0;
    if (n > 1 && v[0].x == v[n - 1].x && v[0].y == v[n - 1].y)
        n--;
    u8 *drop = n > 2 ? HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)n) : NULL;
    if (drop) {
        for (int i = 0; i < n; i++) {
            const struct vert *before = &v[i ? i - 1 : n - 1];
            drop[i] = !v[i].inner && (before->edge == CURVE || v[i].edge == CURVE) && turns_less(before, &v[i], &v[i + 1 < n ? i + 1 : 0], COS_STRAIGHT);
        }
        const u8 edge0 = v[0].edge;
        for (int i = 0; i < n; i++)
            if (!drop[i])
                v[kept++] = v[i];
            else if (kept)
                v[kept - 1].edge = v[i].edge;
        if (drop[0] && kept) {
            struct vert last = v[kept - 1];
            last.edge = edge0;
            memmove(v + 1, v, (unsigned)(kept - 1) * sizeof *v);
            v[0] = last;
        }
        HeapFree(GetProcessHeap(), 0, drop);
        n = kept;
    }
    r->n = n;
    g->verts.n = r->at + n;
}

static void outline(struct glyph *g, const char *p, DWORD size)
{
    for (const char *end = p + size; p < end && !g->bad;) {
        const TTPOLYGONHEADER *h = (const void *)p;
        const char *stop = p + h->cb;
        struct ring r = { .at = g->verts.n };
        struct point start = point_of(&h->pfxStart), at = start;
        add(g, &r, start, LINE, 0);
        for (p += sizeof *h; p < stop;) {
            const TTPOLYCURVE *c = (const void *)p;
            const int n = c->cpfx;
            for (int i = 0; i < n; i++) {
                struct point q = point_of(&c->apfx[i]);
                if (c->wType == TT_PRIM_LINE)
                    add(g, &r, q, LINE, 0);
                else if (i + 1 < n) {
                    struct point to = point_of(&c->apfx[i + 1]);
                    if (i + 2 < n)
                        to = middle(q, to);
                    conic(g, &r, at, q, to, i + 2 == n);
                    q = to;
                } else
                    break;              /* its end is there */
                at = q;
            }
            p += sizeof *c + (unsigned)(n - 1) * sizeof(POINTFX);
        }
        add(g, &r, start, LINE, 0);
        if (g->bad)
            return;
        close_ring(g, &r);
        struct ring *to = r.n > 1 ? more(g, &g->rings, sizeof *to) : NULL;
        if (to)
            *to = r;
    }
}

/* ---- lines */

static void lines(const struct glyph *g, float back)
{
    const struct ring *r = g->rings.p;
    for (int k = 0; k < g->rings.n; k++) {
        const struct vert *v = verts_of(g, &r[k]);
        glBegin(GL_LINE_LOOP);
        for (int i = 0; i <= r[k].n; i++)
            glVertex2fv(&v[i < r[k].n ? i : 0].x);
        glEnd();
    }
    for (int k = 0; back != 0 && k < g->rings.n; k++) {
        const struct vert *v = verts_of(g, &r[k]);
        glBegin(GL_LINE_LOOP);
        for (int i = 0; i < r[k].n; i++)
            glVertex3f(v[i].x, v[i].y, back);
        glEnd();
        glBegin(GL_LINES);
        for (int i = 0; i < r[k].n; i++) {
            glVertex2fv(&v[i].x);
            glVertex3f(v[i].x, v[i].y, back);
        }
        glEnd();
    }
}

/* ---- the sides of a solid character */

/* does the whole go around the other way than a TrueType character should,
 * with its inside on the left? */
static int inside_out(const struct glyph *g)
{
    const struct ring *r = g->rings.p;
    double area = 0;
    for (int k = 0; k < g->rings.n; k++) {
        const struct vert *v = verts_of(g, &r[k]);
        for (int i = 0; i < r[k].n; i++) {
            const struct vert *w = &v[i + 1 < r[k].n ? i + 1 : 0];
            area += (double)v[i].x * w->y - (double)w->x * v[i].y;
        }
    }
    return area > 0;
}

/* the direction out of the character, to the left of the way from a to b;
 * flip: to the right */
static void normal(const struct vert *a, const struct vert *b, int flip)
{
    const double x = b->x - a->x, y = b->y - a->y, l = flip ? -length(x, y) : length(x, y);
    const GLfloat n[3] = { (float)(-y / l), (float)(x / l), 0 };
    glNormal3fv(n);
}
static void edge(const struct vert *v, float back)
{
    glVertex3f(v->x, v->y, 0);
    glVertex3f(v->x, v->y, back);
}

/* Lines are flat. A curve is smooth, also where it goes on from a line or
 * into one, which has the light of the line then. */
static void side(const struct glyph *g, const struct ring *r, float back, int flip)
{
    const struct vert *v = verts_of(g, r);
    const int n = r->n;
#define V(i) (&v[((i) + n) % n])
#define SMOOTH(i) (V((i) - 1)->edge == CURVE && V(i)->edge == CURVE && turns_less(V((i) - 1), V(i), V((i) + 1), COS_SMOOTH))
    for (int i = 0; i < n;) {
        if (V(i)->edge == LINE) {
            glBegin(GL_QUADS);
            for (; i < n && V(i)->edge == LINE; i++) {
                normal(V(i), V(i + 1), flip);
                edge(V(i), back);
                glVertex3f(V(i + 1)->x, V(i + 1)->y, back);
                glVertex3f(V(i + 1)->x, V(i + 1)->y, 0);
            }
            glEnd();
            continue;
        }
        glBegin(GL_QUAD_STRIP);
        for (int from = i;; i++) {
            const int smooth = SMOOTH(i), end = i > from && (i == n || !smooth);
            if (smooth)
                normal(V(i - 1), V(i + 1), flip);
            else {
                const int beside = end ? i : i - 1, own = end ? i - 1 : i;      /* edges */
                const int e = V(beside)->edge == LINE && turns_less(V(i - 1), V(i), V(i + 1), COS_TANGENT) ? beside : own;
                normal(V(e), V(e + 1), flip);
            }
            edge(V(i), back);
            if (end)
                break;
        }
        glEnd();
    }
#undef SMOOTH
#undef V
}

/* ---- its front and back, cut up by GLU32 */

static void tess_cmd(struct glyph *g, struct cmd c)
{
    struct cmd *to = more(g, &g->cmds, sizeof c);
    if (to)
        *to = c;
}
static void CALLBACK tess_begin(GLenum mode, void *g) { tess_cmd(g, (struct cmd){ BEGIN, mode, 0, 0 }); }
static void CALLBACK tess_vertex(void *p, void *g)
{
    const struct vert *v = p;
    if (v)
        tess_cmd(g, (struct cmd){ VERTEX, 0, v->x, v->y });
}
static void CALLBACK tess_end(void *g) { tess_cmd(g, (struct cmd){ END, 0, 0, 0 }); }
static void CALLBACK tess_error(GLenum e, void *g)
{
    dbgout("opengl: the tessellator's error %x\n", e);
    ((struct glyph *)g)->bad = 1;
}
static void CALLBACK tess_combine(GLdouble at[3], void *of[4], GLfloat weight[4], void **out, void *p)
{
    struct glyph *g = p;
    struct cross *c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c);
    if (c) {
        c->v.x = (float)at[0];
        c->v.y = (float)at[1];
        c->next = g->crosses;
        g->crosses = c;
    } else
        g->bad = 1;
    *out = c ? &c->v : NULL;
}

struct glu {
    HMODULE dll;
    GLUtesselator *(APIENTRY *NewTess)(void);
    void (APIENTRY *DeleteTess)(GLUtesselator *);
    void (APIENTRY *TessCallback)(GLUtesselator *, GLenum, void *);
    void (APIENTRY *TessNormal)(GLUtesselator *, GLdouble, GLdouble, GLdouble);
    void (APIENTRY *TessProperty)(GLUtesselator *, GLenum, GLdouble);
    void (APIENTRY *TessBeginPolygon)(GLUtesselator *, void *);
    void (APIENTRY *TessBeginContour)(GLUtesselator *);
    void (APIENTRY *TessVertex)(GLUtesselator *, GLdouble *, void *);
    void (APIENTRY *TessEndContour)(GLUtesselator *);
    void (APIENTRY *TessEndPolygon)(GLUtesselator *);
    GLUtesselator *tess;
};

static int glu_open(struct glu *u)
{
    u->dll = LoadLibraryA("GLU32.DLL");
    if (!u->dll)
        return 0;
#define ASK(name) (*(FARPROC *)&u->name = GetProcAddress(u->dll, "glu" #name))
    if (!ASK(NewTess) || !ASK(DeleteTess) || !ASK(TessCallback) || !ASK(TessNormal) || !ASK(TessProperty) || !ASK(TessBeginPolygon) || !ASK(TessBeginContour) || !ASK(TessVertex) ||
        !ASK(TessEndContour) || !ASK(TessEndPolygon) || !(u->tess = u->NewTess()))
        return 0;
#undef ASK
    u->TessNormal(u->tess, 0, 0, 1);
    u->TessProperty(u->tess, GLU_TESS_WINDING_RULE, GLU_TESS_WINDING_NONZERO);
    u->TessCallback(u->tess, GLU_TESS_BEGIN_DATA, tess_begin);
    u->TessCallback(u->tess, GLU_TESS_VERTEX_DATA, tess_vertex);
    u->TessCallback(u->tess, GLU_TESS_END_DATA, tess_end);
    u->TessCallback(u->tess, GLU_TESS_ERROR_DATA, tess_error);
    u->TessCallback(u->tess, GLU_TESS_COMBINE_DATA, tess_combine);
    return 1;
}
static void glu_close(struct glu *u)
{
    if (u->tess)
        u->DeleteTess(u->tess);
    if (u->dll)
        FreeLibrary(u->dll);
}

static void cut_up(struct glyph *g, const struct glu *u)
{
    const struct ring *r = g->rings.p;
    if (!g->rings.n)
        return;
    u->TessBeginPolygon(u->tess, g);
    for (int k = 0; k < g->rings.n; k++) {
        struct vert *v = verts_of(g, &r[k]);
        u->TessBeginContour(u->tess);
        for (int i = 0; i < r[k].n; i++) {
            GLdouble at[3] = { v[i].x, v[i].y, 0 };
            u->TessVertex(u->tess, at, &v[i]);
        }
        u->TessEndContour(u->tess);
    }
    u->TessEndPolygon(u->tess);
}

static void face(const struct glyph *g, int flat, float z)
{
    const struct cmd *c = g->cmds.p;
    for (const struct cmd *end = c + g->cmds.n; c < end; c++)
        if (c->what == BEGIN)
            glBegin(c->mode);
        else if (c->what == END)
            glEnd();
        else if (flat)
            glVertex2fv(&c->x);
        else
            glVertex3f(c->x, c->y, z);
}

static void solid(const struct glyph *g, float back)
{
    const struct ring *r = g->rings.p;
    if (back == 0) {
        face(g, 1, 0);
        return;
    }
    const int flip = inside_out(g);
    if (g->rings.n)
        glFrontFace(flip ? GL_CCW : GL_CW);
    for (int k = 0; k < g->rings.n; k++)
        side(g, &r[k], back, flip);
    glNormal3f(0, 0, 1);
    glFrontFace(GL_CCW);
    face(g, 0, 0);
    glNormal3f(0, 0, -1);
    glFrontFace(GL_CW);
    face(g, 0, back);
}

/* ---- the function */

/* one character as the list; u: solid */
static int character(HDC dc, u8 ch, GLuint list, double em, float dev, float ext, const struct glu *u, GLYPHMETRICSFLOAT *m)
{
    static const MAT2 unit = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    struct glyph g = { .em = em, .tolerance = dev == 0 ? 1 : (dev < COARSEST ? dev : COARSEST) * em };
    GLYPHMETRICS gm;
    DWORD size = GetGlyphOutlineA(dc, ch, GGO_NATIVE, &gm, 0, NULL, &unit);
    char *data = size && size != GDI_ERROR ? HeapAlloc(GetProcessHeap(), 0, size) : NULL;
    int ok = size != GDI_ERROR && (!size || (data && GetGlyphOutlineA(dc, ch, GGO_NATIVE, &gm, size, data, &unit) != GDI_ERROR));
    if (ok && size)
        outline(&g, data, size);
    if (ok && u)
        cut_up(&g, u);
    ok = ok && !g.bad;
    if (ok) {
        const float x = (float)(gm.gmCellIncX / em), y = (float)(gm.gmCellIncY / em);
        glGetError();
        glNewList(list, GL_COMPILE);
        glNormal3f(0, 0, 1);
        glFrontFace(GL_CCW);
        if (u)
            solid(&g, -ext);
        else
            lines(&g, -ext);
        glTranslatef(x, y, 0);
        glEndList();
        ok = glGetError() == GL_NO_ERROR;
        if (m)
            *m = (GLYPHMETRICSFLOAT){ (float)(gm.gmBlackBoxX / em), (float)(gm.gmBlackBoxY / em),
                                      { (float)(gm.gmptGlyphOrigin.x / em), (float)(gm.gmptGlyphOrigin.y / em) }, x, y };
    }
    if (data)
        HeapFree(GetProcessHeap(), 0, data);
    buf_free(&g.verts);
    buf_free(&g.rings);
    buf_free(&g.cmds);
    for (struct cross *c = g.crosses, *next; c; c = next) {
        next = c->next;
        HeapFree(GetProcessHeap(), 0, c);
    }
    return ok;
}

/* The font at the height that has the most of its detail: a cell as high
 * as its em square, which is 1 in the lists. Any size of it gives the same
 * characters. A font without outlines gives 0. */
static double font_open(HDC dc, HDC like)
{
    OUTLINETEXTMETRICA tm;
    LOGFONTA f;
    if (!GetObjectA(GetCurrentObject(like, OBJ_FONT), sizeof f, &f))
        return 0;
    HFONT was = SelectObject(dc, GetCurrentObject(like, OBJ_FONT));
    tm.otmSize = sizeof tm;
    if (!GetOutlineTextMetricsA(dc, sizeof tm, &tm))
        return 0;
    f.lfHeight = (LONG)tm.otmEMSquare;
    f.lfWidth = 0;
    HFONT big = CreateFontIndirectA(&f);
    if (big)
        SelectObject(dc, big);
    else
        SelectObject(dc, was);
    return big ? (double)tm.otmEMSquare : 0;
}

static BOOL outlines(HDC like, DWORD first, DWORD n, DWORD base, FLOAT dev, FLOAT ext, int format, GLYPHMETRICSFLOAT *m, BOOL wide)
{
    struct glu u = { 0 };
    DWORD done = 0;
    if (!wglGetCurrentContext())
        return fail(ERROR_INVALID_HANDLE);
    HDC dc = CreateCompatibleDC(like);
    HGDIOBJ old = dc ? GetCurrentObject(dc, OBJ_FONT) : NULL;
    const double em = dc && like && dev >= 0 && ext >= 0 && (format == WGL_FONT_LINES || format == WGL_FONT_POLYGONS) ? font_open(dc, like) : 0;
    if (em != 0 && (format == WGL_FONT_LINES || glu_open(&u)))
        for (; done < n; done++) {
            u8 c = (u8)(first + done);
            const WCHAR w = (WCHAR)(first + done);
            if (wide)
                WideCharToMultiByte(CP_ACP, 0, &w, 1, (char *)&c, 1, NULL, NULL);
            if (!character(dc, c, base + done, em, dev, ext, format == WGL_FONT_POLYGONS ? &u : NULL, m ? &m[done] : NULL))
                break;
        }
    glu_close(&u);
    if (dc) {
        HGDIOBJ big = SelectObject(dc, old);
        if (em != 0)
            DeleteObject(big);
        DeleteDC(dc);
    }
    if (done && done == n)
        return TRUE;
    glGetError();
    glDeleteLists(base, (GLsizei)done);
    return fail(ERROR_NOT_ENOUGH_MEMORY);       /* whatever the reason is, as on Windows 98 SE */
}

EXPORT BOOL WINAPI wglUseFontOutlinesA(HDC dc, DWORD first, DWORD n, DWORD base, FLOAT dev, FLOAT ext, int f, LPGLYPHMETRICSFLOAT m)
{
    return outlines(dc, first, n, base, dev, ext, f, m, FALSE);
}
EXPORT BOOL WINAPI wglUseFontOutlinesW(HDC dc, DWORD first, DWORD n, DWORD base, FLOAT dev, FLOAT ext, int f, LPGLYPHMETRICSFLOAT m)
{
    return outlines(dc, first, n, base, dev, ext, f, m, TRUE);
}
