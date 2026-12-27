/* W98GL.DLL: vertex arrays.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

static void pointer(int which, int least, int most, int size, GLenum type, DWORD types, GLsizei stride, const void *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (size < least || size > most || stride < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (type < GL_BYTE || type > GL_DOUBLE || !(types >> (type - GL_BYTE) & 1))
        FAIL(c, GL_INVALID_ENUM);
    struct array *a = &c->cl.a[which];
    a->p = p;
    a->size = size;
    a->type = type;
    a->stride = stride;
}
enum { T_B = 1, T_UB = 2, T_S = 4, T_US = 8, T_I = 16, T_UI = 32, T_F = 64, T_D = 1 << (GL_DOUBLE - GL_BYTE) };

GLF(void, VertexPointer)(GLint n, GLenum t, GLsizei s, const GLvoid *p) { pointer(A_VERTEX, 2, 4, n, t, T_S | T_I | T_F | T_D, s, p); }
GLF(void, NormalPointer)(GLenum t, GLsizei s, const GLvoid *p) { pointer(A_NORMAL, 3, 3, 3, t, T_B | T_S | T_I | T_F | T_D, s, p); }
GLF(void, ColorPointer)(GLint n, GLenum t, GLsizei s, const GLvoid *p)
{
    pointer(A_COLOR, 3, 4, n, t, T_B | T_UB | T_S | T_US | T_I | T_UI | T_F | T_D, s, p);
}
GLF(void, IndexPointer)(GLenum t, GLsizei s, const GLvoid *p) { pointer(A_INDEX, 1, 1, 1, t, T_UB | T_S | T_I | T_F | T_D, s, p); }
GLF(void, TexCoordPointer)(GLint n, GLenum t, GLsizei s, const GLvoid *p) { pointer(A_TEX, 1, 4, n, t, T_S | T_I | T_F | T_D, s, p); }
GLF(void, EdgeFlagPointer)(GLsizei s, const GLvoid *p) { pointer(A_EDGE, 1, 1, 1, GL_UNSIGNED_BYTE, T_UB, s, p); }

GLF(void, EnableClientState)(GLenum e)
{
    if (e < GL_VERTEX_ARRAY || e > GL_EDGE_FLAG_ARRAY)
        FAIL(cur(), GL_INVALID_ENUM);
    s_Enable(e);
}
GLF(void, DisableClientState)(GLenum e)
{
    if (e < GL_VERTEX_ARRAY || e > GL_EDGE_FLAG_ARRAY)
        FAIL(cur(), GL_INVALID_ENUM);
    s_Disable(e);
}

static int bytes_of(GLenum t) { return t == GL_DOUBLE ? 8 : type_size(t); }

/* element i as numbers; with norm integers become 0..1 or -1..1 */
void array_get(const struct array *a, int i, int norm, float *o)
{
    const BYTE *p = a->p + i * (a->stride ? a->stride : a->size * bytes_of(a->type));
    int n = a->size;
    switch (a->type) {
    case GL_FLOAT:
        for (int k = 0; k < n; k++)
            o[k] = ((const float *)p)[k];
        return;
    case GL_DOUBLE:
        for (int k = 0; k < n; k++)
            o[k] = (float)((const double *)p)[k];
        return;
    case GL_UNSIGNED_BYTE:
        for (int k = 0; k < n; k++)
            o[k] = (float)p[k] * (norm ? 1 / 255.0f : 1);
        return;
    case GL_BYTE:
        for (int k = 0; k < n; k++)
            o[k] = norm ? (2 * (float)(signed char)p[k] + 1) * (1 / 255.0f) : (float)(signed char)p[k];
        return;
    case GL_SHORT:
        for (int k = 0; k < n; k++)
            o[k] = norm ? (2 * (float)((const short *)p)[k] + 1) * (1 / 65535.0f) : (float)((const short *)p)[k];
        return;
    case GL_UNSIGNED_SHORT:
        for (int k = 0; k < n; k++)
            o[k] = (float)((const WORD *)p)[k] * (norm ? 1 / 65535.0f : 1);
        return;
    case GL_INT:
        for (int k = 0; k < n; k++)
            o[k] = norm ? (2 * (float)((const int *)p)[k] + 1) * (1 / 4294967295.0f) : (float)((const int *)p)[k];
        return;
    default:
        for (int k = 0; k < n; k++)
            o[k] = (float)((const DWORD *)p)[k] * (norm ? 1 / 4294967295.0f : 1);
        return;
    }
}

void array_element(struct gl *c, int i)
{
    const struct array *a = c->cl.a;
    if (a[A_EDGE].on)
        c->s.cur.edge = a[A_EDGE].p[i * (a[A_EDGE].stride ? a[A_EDGE].stride : 1)] != 0;
    if (a[A_TEX].on) {
        float *t = c->s.cur.tex;
        t[1] = t[2] = 0;
        t[3] = 1;
        array_get(&a[A_TEX], i, 0, t);
    }
    if (a[A_COLOR].on) {
        if (a[A_COLOR].type == GL_UNSIGNED_BYTE) {
            const BYTE *p = a[A_COLOR].p + i * (a[A_COLOR].stride ? a[A_COLOR].stride : a[A_COLOR].size);
            s_Color4ub(p[0], p[1], p[2], a[A_COLOR].size == 4 ? p[3] : 255);
        } else {
            float k[4] = { 0, 0, 0, 1 };
            array_get(&a[A_COLOR], i, 1, k);
            s_Color4fv(k);
        }
    }
    if (a[A_INDEX].on)
        array_get(&a[A_INDEX], i, 0, &c->s.cur.index);
    if (a[A_NORMAL].on)
        array_get(&a[A_NORMAL], i, 1, c->s.cur.normal);
    if (a[A_VERTEX].on) {
        float v[4] = { 0, 0, 0, 1 };
        array_get(&a[A_VERTEX], i, 0, v);
        vertex4(c, v[0], v[1], v[2], v[3]);
    }
}

GLF(void, ArrayElement)(GLint i) { array_element(cur(), i); }

GLF(void, DrawArrays)(GLenum mode, GLint first, GLsizei n)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (mode > GL_POLYGON)
        FAIL(c, GL_INVALID_ENUM);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    s_Begin(mode);
    for (int i = 0; i < n; i++)
        array_element(c, first + i);
    s_End();
}

GLF(void, DrawElements)(GLenum mode, GLsizei n, GLenum type, const GLvoid *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (mode > GL_POLYGON || (type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT && type != GL_UNSIGNED_INT))
        FAIL(c, GL_INVALID_ENUM);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    s_Begin(mode);
    for (int i = 0; i < n; i++)
        array_element(c, type == GL_UNSIGNED_BYTE ? ((const BYTE *)p)[i] : type == GL_UNSIGNED_SHORT ? ((const WORD *)p)[i] : (int)((const DWORD *)p)[i]);
    s_End();
}

GLF(void, InterleavedArrays)(GLenum f, GLsizei stride, const GLvoid *p)
{
    /* numbers of texture coordinates, colour (5: four bytes), normal and vertex, in the memory's order */
    static const BYTE t[][4] = {
        { 0, 0, 0, 2 }, { 0, 0, 0, 3 }, { 0, 5, 0, 2 }, { 0, 5, 0, 3 }, { 0, 3, 0, 3 }, { 0, 0, 3, 3 }, { 0, 4, 3, 3 },
        { 2, 0, 0, 3 }, { 4, 0, 0, 4 }, { 2, 5, 0, 3 }, { 2, 3, 0, 3 }, { 2, 0, 3, 3 }, { 2, 4, 3, 3 }, { 4, 4, 3, 4 },
    };
    struct gl *c = cur();
    OUTSIDE(c);
    if (f < GL_V2F || f > GL_T4F_C4F_N3F_V4F)
        FAIL(c, GL_INVALID_ENUM);
    if (stride < 0)
        FAIL(c, GL_INVALID_VALUE);
    const BYTE *k = t[f - GL_V2F], *q = p;
    int color = k[1] == 5 ? 4 : k[1] * 4;
    if (!stride)
        stride = k[0] * 4 + color + k[2] * 4 + k[3] * 4;
    s_Disable(GL_EDGE_FLAG_ARRAY);
    s_Disable(GL_INDEX_ARRAY);
    (k[0] ? s_Enable : s_Disable)(GL_TEXTURE_COORD_ARRAY);
    (k[1] ? s_Enable : s_Disable)(GL_COLOR_ARRAY);
    (k[2] ? s_Enable : s_Disable)(GL_NORMAL_ARRAY);
    s_Enable(GL_VERTEX_ARRAY);
    if (k[0])
        s_TexCoordPointer(k[0], GL_FLOAT, stride, q);
    q += k[0] * 4;
    if (k[1])
        s_ColorPointer(k[1] == 5 ? 4 : k[1], k[1] == 5 ? GL_UNSIGNED_BYTE : GL_FLOAT, stride, q);
    q += color;
    if (k[2])
        s_NormalPointer(GL_FLOAT, stride, q);
    s_VertexPointer(k[3], GL_FLOAT, stride, q + k[2] * 4);
}
