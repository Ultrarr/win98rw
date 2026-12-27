/* W98GL.DLL: display lists.
 *
 * While a list is made the thread uses another table of functions
 * (save_table, drv.c). Each of them comes to save_call with its number and
 * where its arguments are, and writes both down; what a pointer among the
 * arguments points to is copied behind them and the copy's address takes
 * the pointer's place. Images are written down without gaps between rows.
 * To run a list is to call the functions with the stored arguments.
 *
 * Vertex arrays are read when a list is made: their elements become
 * calls of glColor4fv and the like. What the standard does not put in
 * lists (questions, objects' names, the client's state) is done at once.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

struct rec {
    WORD f;                                     /* the function */
    WORD args;                                  /* bytes */
    DWORD size;                                 /* of all, bytes */
    DWORD a[];                                  /* arguments, then data */
};
struct block {
    struct block *next;
    unsigned size, used;                        /* bytes of d */
    DWORD d[];
};
struct list { struct block *first, *last; };
enum { BLOCK = 1000, BIG = 16000 };

/* a call with arguments from memory; the function takes them off the stack */
int WINAPI call_with(proc_t f, const DWORD *args, unsigned bytes);
__asm__(".text\n.globl _call_with@12\n_call_with@12:\n\t"
        "pushl %ebp\n\tmovl %esp, %ebp\n\tpushl %esi\n\tpushl %edi\n\t"
        "movl 12(%ebp), %esi\n\tmovl 16(%ebp), %ecx\n\t"
        "subl %ecx, %esp\n\tmovl %esp, %edi\n\tshrl $2, %ecx\n\trep movsl\n\t"
        "call *8(%ebp)\n\t"
        "leal -8(%ebp), %esp\n\tpopl %edi\n\tpopl %esi\n\tpopl %ebp\n\tret $12");

/* ---- memory */

void list_free(struct list *l)
{
    for (struct block *b = l->first, *n; b; b = n) {
        n = b->next;
        mem_free(b);
    }
    mem_free(l);
}

static struct rec *rec_new(struct gl *c, int f, unsigned args, unsigned data)
{
    struct list *l = c->making;
    unsigned size = sizeof(struct rec) + args + ((data + 3) & ~3u);
    struct block *b = l->last;
    if (!b || b->used + size > b->size) {
        unsigned room = b ? BIG : BLOCK;
        if (room < size)
            room = size;
        if (!(b = mem_alloc_raw(sizeof *b + room))) {
            gl_err(c, GL_OUT_OF_MEMORY);
            return NULL;
        }
        b->next = NULL;
        b->size = room;
        b->used = 0;
        *(l->last ? &l->last->next : &l->first) = b;
        l->last = b;
    }
    struct rec *r = (struct rec *)((BYTE *)b->d + b->used);
    b->used += size;
    r->f = (WORD)f;
    r->args = (WORD)args;
    r->size = size;
    return r;
}

/* ---- running */

/* functions whose data were written down without gaps */
static int is_image(int f)
{
    switch (f) {
    case F_TexImage1D: case F_TexImage2D: case F_TexSubImage1D: case F_TexSubImage2D: case F_DrawPixels: case F_Bitmap: case F_PolygonStipple:
        return 1;
    }
    return 0;
}

static void rec_run(struct gl *c, const struct rec *r)
{
    if (!is_image(r->f)) {
        call_with(exec_table.f[r->f], r->a, r->args);
        return;
    }
    struct store keep = c->cl.unpack;
    c->cl.unpack = tight;
    call_with(exec_table.f[r->f], r->a, r->args);
    c->cl.unpack = keep;
}

void list_call(struct gl *c, DWORD name)
{
    struct list *l = map_get(&c->sh->lists, name);
    if (!l || c->calls == LISTDEPTH)
        return;
    c->calls++;
    for (struct block *b = l->first; b; b = b->next)
        for (unsigned i = 0; i < b->used;) {
            const struct rec *r = (const struct rec *)((const BYTE *)b->d + i);
            i += r->size;
            rec_run(c, r);
        }
    c->calls--;
}

GLF(void, CallList)(GLuint name) { list_call(cur(), name); }

/* bytes of one name in glCallLists */
static int name_size(GLenum t)
{
    return t == GL_2_BYTES ? 2 : t == GL_3_BYTES ? 3 : t == GL_4_BYTES ? 4 : t == GL_BITMAP ? -1 : type_size(t);
}

GLF(void, CallLists)(GLsizei n, GLenum type, const GLvoid *names)
{
    struct gl *c = cur();
    const BYTE *p = names;
    int k = name_size(type);
    if (k <= 0)
        FAIL(c, GL_INVALID_ENUM);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0; i < n; i++, p += k) {
        DWORD v;
        switch (type) {
        case GL_BYTE: v = (DWORD)(int)(signed char)p[0]; break;
        case GL_UNSIGNED_BYTE: v = p[0]; break;
        case GL_SHORT: v = (DWORD)(int)*(const short *)p; break;
        case GL_UNSIGNED_SHORT: v = *(const WORD *)p; break;
        case GL_2_BYTES: v = (DWORD)p[0] << 8 | p[1]; break;
        case GL_3_BYTES: v = (DWORD)p[0] << 16 | (DWORD)p[1] << 8 | p[2]; break;
        case GL_4_BYTES: v = (DWORD)p[0] << 24 | (DWORD)p[1] << 16 | (DWORD)p[2] << 8 | p[3]; break;
        case GL_FLOAT: v = (DWORD)f2i(*(const float *)p); break;
        default: v = *(const DWORD *)p; break;
        }
        list_call(c, c->s.list_base + v);
    }
}

/* ---- names */

GLF(void, NewList)(GLuint name, GLenum mode)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!name)
        FAIL(c, GL_INVALID_VALUE);
    if (mode != GL_COMPILE && mode != GL_COMPILE_AND_EXECUTE)
        FAIL(c, GL_INVALID_ENUM);
    if (c->making)
        FAIL(c, GL_INVALID_OPERATION);
    if (!(c->making = mem_alloc(sizeof *c->making)))
        FAIL(c, GL_OUT_OF_MEMORY);
    c->making_name = name;
    c->running = mode == GL_COMPILE_AND_EXECUTE;
    c->set(&save_table);
}

static void put_list(struct gl *c, DWORD name, struct list *l)
{
    struct list *old = map_get(&c->sh->lists, name);
    if (old)
        list_free(old);
    if (!map_set(&c->sh->lists, name, l) && l) {
        list_free(l);
        gl_err(c, GL_OUT_OF_MEMORY);
    }
}

GLF(void, EndList)(void)
{
    struct gl *c = cur();
    if (!c->making || c->inside)
        FAIL(c, GL_INVALID_OPERATION);
    struct list *l = c->making;
    c->making = NULL;
    put_list(c, c->making_name, l);
    c->set(&exec_table);
}

GLF(GLuint, GenLists)(GLsizei n)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    if (n < 0)
        gl_err(c, GL_INVALID_VALUE);
    if (n <= 0)
        return 0;
    DWORD first = map_free_range(&c->sh->lists, n);
    for (int i = 0; i < n; i++)
        put_list(c, first + (DWORD)i, mem_alloc(sizeof(struct list)));
    return first;
}

GLF(void, DeleteLists)(GLuint first, GLsizei n)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0; i < n; i++)
        if (map_get(&c->sh->lists, first + (DWORD)i))
            put_list(c, first + (DWORD)i, NULL);
}

GLF(GLboolean, IsList)(GLuint name)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    return map_get(&c->sh->lists, name) != NULL;
}

/* ---- writing */

/* What a function's arguments are for a list. NOW: it is not for lists.
 * Otherwise the bytes that its last argument points to, 0: no pointer. */
enum { NOW = 255, OWN = 254 };                  /* OWN: special() knows */
static BYTE kind[F_COUNT];

static void kinds(void)
{
    static const WORD now[] = {
        F_NewList, F_EndList, F_GenLists, F_DeleteLists, F_IsList, F_GenTextures, F_DeleteTextures, F_IsTexture, F_AreTexturesResident, F_PixelStoref,
        F_PixelStorei, F_ReadPixels, F_VertexPointer, F_NormalPointer, F_ColorPointer, F_IndexPointer, F_TexCoordPointer, F_EdgeFlagPointer,
        F_InterleavedArrays, F_EnableClientState, F_DisableClientState, F_PushClientAttrib, F_PopClientAttrib, F_Flush, F_Finish, F_RenderMode,
        F_FeedbackBuffer, F_SelectBuffer, F_IsEnabled, F_GetPointerv,
    };
    static const WORD own[] = {
        F_CallLists, F_Bitmap, F_DrawPixels, F_TexImage1D, F_TexImage2D, F_TexSubImage1D, F_TexSubImage2D, F_PolygonStipple, F_Map1f, F_Map1d,
        F_Map2f, F_Map2d, F_PixelMapfv, F_PixelMapuiv, F_PixelMapusv, F_PrioritizeTextures, F_DrawArrays, F_DrawElements, F_ArrayElement,
        F_Fogfv, F_Fogiv, F_Lightfv, F_Lightiv, F_LightModelfv, F_LightModeliv, F_Materialfv, F_Materialiv, F_TexParameterfv, F_TexParameteriv,
        F_TexEnvfv, F_TexEnviv, F_TexGenfv, F_TexGeniv, F_TexGendv, F_Rectdv, F_Rectfv, F_Rectiv, F_Rectsv,
    };
#define V(name, bytes) kind[F_##name] = bytes;
#define FOUR(name, a, b, c, d) V(name##bv, a) V(name##sv, b) V(name##iv, c) V(name##dv, d) V(name##fv, c)
#define COORD(name, n) V(name##sv, 2 * n) V(name##iv, 4 * n) V(name##fv, 4 * n) V(name##dv, 8 * n)
    FOUR(Color3, 3, 6, 12, 24) V(Color3ubv, 3) V(Color3usv, 6) V(Color3uiv, 12)
    FOUR(Color4, 4, 8, 16, 32) V(Color4ubv, 4) V(Color4usv, 8) V(Color4uiv, 16)
    FOUR(Normal3, 3, 6, 12, 24)
    COORD(Index, 1) V(Indexubv, 1) V(EdgeFlagv, 1)
    COORD(RasterPos2, 2) COORD(RasterPos3, 3) COORD(RasterPos4, 4)
    COORD(TexCoord1, 1) COORD(TexCoord2, 2) COORD(TexCoord3, 3) COORD(TexCoord4, 4)
    COORD(Vertex2, 2) COORD(Vertex3, 3) COORD(Vertex4, 4)
    V(EvalCoord1fv, 4) V(EvalCoord1dv, 8) V(EvalCoord2fv, 8) V(EvalCoord2dv, 16)
    V(ClipPlane, 32) V(LoadMatrixf, 64) V(LoadMatrixd, 128) V(MultMatrixf, 64) V(MultMatrixd, 128)
#undef V
#undef FOUR
#undef COORD
    for (int i = 0; i < COUNT(now); i++)
        kind[now[i]] = NOW;
    for (int i = F_GetBooleanv; i <= F_GetTexLevelParameteriv; i++)
        kind[i] = NOW;
    for (int i = 0; i < COUNT(own); i++)
        kind[own[i]] = OWN;
}

static void finish(struct gl *c, struct rec *r)
{
    if (r && c->running)
        rec_run(c, r);
}

/* a call whose argument at number at points to bytes of data */
static void with_data(struct gl *c, int f, const DWORD *a, unsigned args, unsigned at, unsigned bytes)
{
    struct rec *r = rec_new(c, f, args, a[at] ? bytes : 0);
    if (!r)
        return;
    memcpy(r->a, a, args);
    if (a[at]) {
        r->a[at] = (DWORD)(UINT_PTR)&r->a[args / 4];
        memcpy(&r->a[args / 4], (const void *)(UINT_PTR)a[at], bytes);
    }
    finish(c, r);
}

/* the same with an image, w x h, that the pixel store describes */
static void with_image(struct gl *c, int f, const DWORD *a, unsigned args, unsigned at, int w, int h, GLenum format, GLenum type)
{
    const void *p = (const void *)(UINT_PTR)a[at];
    if (!p || w <= 0 || h <= 0 || !elements(format) || type_size(type) < 0) {
        with_data(c, f, a, args, at, 0);        /* or an error when it runs */
        return;
    }
    const struct store *s = &c->cl.unpack;
    int row = image_bytes(w, 1, format, type, &tight), k = type_size(type);
    struct rec *r = rec_new(c, f, args, (unsigned)(row * h));
    if (!r)
        return;
    memcpy(r->a, a, args);
    BYTE *o = (BYTE *)&r->a[args / 4];
    r->a[at] = (DWORD)(UINT_PTR)o;
    for (int y = 0; y < h; y++, o += row) {
        const BYTE *q = image_row(s, p, w, format, type, y);
        if (!k) {
            memset(o, 0, (unsigned)row);
            for (int x = 0; x < w; x++) {
                int b = x + s->skip_pixels;
                if (q[b >> 3] >> (s->lsb ? b & 7 : 7 - (b & 7)) & 1)
                    o[x >> 3] |= (BYTE)(0x80 >> (x & 7));
            }
            continue;
        }
        q += s->skip_pixels * k * elements(format);
        for (int i = 0; s->swap && k > 1 && i < row; i++)
            o[i] = q[i ^ (k - 1)];
        if (!s->swap || k == 1)
            memcpy(o, q, (unsigned)row);
    }
    finish(c, r);
}

static void floats(struct gl *c, int f, const float *v, unsigned n)
{
    DWORD a = (DWORD)(UINT_PTR)v;
    with_data(c, f, &a, 4, 0, n * 4);
}

static void save_element(struct gl *c, int i)
{
    const struct array *a = c->cl.a;
    float v[4];
    if (a[A_EDGE].on) {
        DWORD e = a[A_EDGE].p[i * (a[A_EDGE].stride ? a[A_EDGE].stride : 1)] != 0;
        with_data(c, F_EdgeFlag, &e, 4, 0, 0);
    }
    static const struct { BYTE array, norm; WORD f; } t[] = { { A_TEX, 0, F_TexCoord4fv }, { A_COLOR, 1, F_Color4fv }, { A_INDEX, 0, F_Indexfv },
                                                              { A_NORMAL, 1, F_Normal3fv }, { A_VERTEX, 0, F_Vertex4fv } };
    for (int k = 0; k < COUNT(t); k++)
        if (a[t[k].array].on) {
            set4(v, 0, 0, 0, 1);
            array_get(&a[t[k].array], i, t[k].norm, v);
            floats(c, t[k].f, v, t[k].array == A_INDEX ? 1 : t[k].array == A_NORMAL ? 3 : 4);
        }
}

static void arrays(struct gl *c, GLenum mode, int n, int first, GLenum type, const void *p)
{
    DWORD a = mode;
    if (mode > GL_POLYGON || (p && type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT && type != GL_UNSIGNED_INT))
        FAIL(c, GL_INVALID_ENUM);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    struct rec *r = rec_new(c, F_Begin, 4, 0);
    if (!r)
        return;
    r->a[0] = a;
    finish(c, r);
    for (int i = 0; i < n; i++)
        save_element(c, !p ? first + i : type == GL_UNSIGNED_BYTE ? ((const BYTE *)p)[i] : type == GL_UNSIGNED_SHORT ? ((const WORD *)p)[i]
                                                                                                                 : (int)((const DWORD *)p)[i]);
    finish(c, rec_new(c, F_End, 0, 0));
}

/* bytes of a map's points */
static unsigned map_bytes(GLenum target, int stride, int order, int stride2, int order2, int size)
{
    int k = target >= GL_MAP2_COLOR_4 ? (int)(target - GL_MAP2_COLOR_4) : (int)(target - GL_MAP1_COLOR_4);
    if (k < 0 || k > 8 || stride < 1 || order < 1 || order > 30 || stride2 < 0 || order2 < 1 || order2 > 30)
        return 0;
    return (unsigned)((stride * (order - 1) + stride2 * (order2 - 1) + map_size[k]) * size);
}

static void special(struct gl *c, int f, const DWORD *a, unsigned args)
{
    const int *i = (const int *)a;
    int n;
    switch (f) {
    case F_CallLists:
        n = name_size(a[1]);
        with_data(c, f, a, args, 2, n > 0 && i[0] > 0 ? (unsigned)(n * i[0]) : 0);
        return;
    case F_Bitmap: with_image(c, f, a, args, 6, i[0], i[1], GL_COLOR_INDEX, GL_BITMAP); return;
    case F_DrawPixels: with_image(c, f, a, args, 4, i[0], i[1], a[2], a[3]); return;
    case F_PolygonStipple: with_image(c, f, a, args, 0, 32, 32, GL_COLOR_INDEX, GL_BITMAP); return;
    case F_TexImage1D: case F_TexImage2D:
        if (a[0] == GL_PROXY_TEXTURE_1D || a[0] == GL_PROXY_TEXTURE_2D)
            call_with(exec_table.f[f], a, args);
        else if (f == F_TexImage1D)
            with_image(c, f, a, args, 7, i[3], 1, a[5], a[6]);
        else
            with_image(c, f, a, args, 8, i[3], i[4], a[6], a[7]);
        return;
    case F_TexSubImage1D: with_image(c, f, a, args, 6, i[3], 1, a[4], a[5]); return;
    case F_TexSubImage2D: with_image(c, f, a, args, 8, i[4], i[5], a[6], a[7]); return;
    case F_Map1f: with_data(c, f, a, args, 5, map_bytes(a[0], i[3], i[4], 0, 1, 4)); return;
    case F_Map1d: with_data(c, f, a, args, 7, map_bytes(a[0], i[5], i[6], 0, 1, 8)); return;
    case F_Map2f: with_data(c, f, a, args, 9, map_bytes(a[0], i[3], i[4], i[7], i[8], 4)); return;
    case F_Map2d: with_data(c, f, a, args, 13, map_bytes(a[0], i[5], i[6], i[11], i[12], 8)); return;
    case F_PixelMapfv: case F_PixelMapuiv: case F_PixelMapusv:
        with_data(c, f, a, args, 2, (unsigned)imin(imax(i[1], 0), 256) * (f == F_PixelMapusv ? 2 : 4));
        return;
    case F_DrawArrays: arrays(c, a[0], i[2], i[1], 0, NULL); return;
    case F_DrawElements: arrays(c, a[0], i[1], 0, a[2], (const void *)(UINT_PTR)a[3]); return;
    case F_ArrayElement: save_element(c, i[0]); return;
    case F_Rectfv: case F_Rectiv: case F_Rectsv: case F_Rectdv: {
        float v[4];
        for (int k = 0; k < 4; k++) {
            const void *p = (const void *)(UINT_PTR)a[k >> 1];
            v[k] = f == F_Rectfv ? ((const float *)p)[k & 1] : f == F_Rectiv ? (float)((const int *)p)[k & 1]
                   : f == F_Rectsv ? (float)((const short *)p)[k & 1] : (float)((const double *)p)[k & 1];
        }
        struct rec *r = rec_new(c, F_Rectf, 16, 0);
        if (r)
            memcpy(r->a, v, 16);
        finish(c, r);
        return;
    }
    case F_PrioritizeTextures: {
        unsigned b = i[0] > 0 ? (unsigned)i[0] * 4 : 0;
        struct rec *r = rec_new(c, f, args, b * 2);
        if (!r)
            return;
        r->a[0] = a[0];
        for (int k = 0; k < 2; k++) {
            r->a[1 + k] = (DWORD)(UINT_PTR)&r->a[3 + (unsigned)k * b / 4];
            memcpy(&r->a[3 + (unsigned)k * b / 4], (const void *)(UINT_PTR)a[1 + k], b);
        }
        finish(c, r);
        return;
    }
    }
    /* the rest: a parameter's name and its values */
    n = (int)(args / 4) - 1;
    with_data(c, f, a, args, (unsigned)n, (unsigned)param_count(a[n - 1]) * (f == F_TexGendv ? 8 : 4));
}

int WINAPI save_call(const DWORD *a, int f, unsigned args)
{
    struct gl *c = cur();
    static int ready_;
    if (!ready_) {
        kinds();
        ready_ = 1;
    }
    int k = kind[f];
    if (k == NOW)
        return call_with(exec_table.f[f], a, args);
    if (k == OWN) {
        special(c, f, a, args);
    } else if (k) {
        with_data(c, f, a, args, args / 4 - 1, (unsigned)k);
    } else {
        struct rec *r = rec_new(c, f, args, 0);
        if (r)
            memcpy(r->a, a, args);
        finish(c, r);
    }
    return 0;
}
