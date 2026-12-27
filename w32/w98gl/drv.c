/* W98GL.DLL: what OPENGL32.DLL calls (docs/cleanroom/opengl-software.md):
 * a client driver like a card's, with pixel formats, contexts and the
 * table of functions.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

#define EXPORT __declspec(dllexport)

CRITICAL_SECTION lock;
DWORD cur_slot;
static DWORD slot;

/* ---- the tables: s_Name@bytes, and thunks for lists */

__asm__(".section .rdata, \"dr\"\n.balign 4\n.globl _exec_table\n_exec_table:\n.long 336\n");
#define GL(name, bytes) __asm__(".long _s_" #name "@" #bytes);
#include "../opengl32/glfuncs.h"
#undef GL
__asm__(".globl _save_table\n_save_table:\n.long 336\n");
#define GL(name, bytes) __asm__(".long _l_" #name);
#include "../opengl32/glfuncs.h"
#undef GL
__asm__(".text\n"
        ".macro glsave name, bytes\n"
        "_l_\\name:\n"
        "    leal 4(%esp), %eax\n"
        "    pushl $\\bytes\n"
        "    pushl $glnumber\n"
        "    pushl %eax\n"
        "    call _save_call@12\n"
        "    ret $\\bytes\n"
        "    .set glnumber, glnumber + 1\n"
        ".endm\n"
        ".set glnumber, 0\n");
#define GL(name, bytes) __asm__("glsave " #name ", " #bytes);
#include "../opengl32/glfuncs.h"
#undef GL
_Static_assert(F_COUNT == 336, "the tables' length");

/* ---- names to pointers: a table with open addresses, never full */

static unsigned place(const struct map *m, DWORD key)
{
    unsigned i = key * 0x9E3779B1u >> 7;
    for (;; i++) {
        i &= m->size - 1;
        if (!m->e[i].p || m->e[i].key == key)
            return i;
    }
}

void *map_get(const struct map *m, DWORD key) { return m->size ? m->e[place(m, key)].p : NULL; }

int map_set(struct map *m, DWORD key, void *p)
{
    if (!p) {
        if (!m->size)
            return 1;
        unsigned i = place(m, key), j = i;
        if (!m->e[i].p)
            return 1;
        m->used--;
        for (m->e[i].p = NULL;;) {              /* those behind it may have to move up */
            j = (j + 1) & (m->size - 1);
            if (!m->e[j].p)
                return 1;
            void *q = m->e[j].p;
            m->e[j].p = NULL;
            i = place(m, m->e[j].key);
            m->e[i].key = m->e[j].key;
            m->e[i].p = q;
        }
    }
    if (m->used * 2 >= m->size) {
        struct map n = { .size = m->size ? m->size * 2 : 64, .used = m->used, .most = m->most };
        if (!(n.e = mem_alloc(n.size * sizeof *n.e)))
            return 0;
        for (unsigned i = 0; i < m->size; i++)
            if (m->e[i].p)
                n.e[place(&n, m->e[i].key)] = m->e[i];
        if (m->e)
            mem_free(m->e);
        *m = n;
    }
    unsigned i = place(m, key);
    m->used += !m->e[i].p;
    m->e[i].key = key;
    m->e[i].p = p;
    if (key > m->most)
        m->most = key;
    return 1;
}

DWORD map_free_range(const struct map *m, int n)
{
    if (m->most < 0x7FFFFFFF - (DWORD)n)
        return m->most + 1;
    for (DWORD first = 1, i = 1;; i++) {
        if (map_get(m, i))
            first = i + 1;
        else if (i - first + 1 == (DWORD)n)
            return first;
    }
}

/* ---- pixel formats: 8 for windows in the screen's depth, then 4 for
 * bitmaps in each of the others */

enum { FORMATS = 24 };

static int screen_bits(void)
{
    HDC s = GetDC(NULL);
    int b = GetDeviceCaps(s, BITSPIXEL) * GetDeviceCaps(s, PLANES);
    ReleaseDC(NULL, s);
    return b == 15 ? 16 : b;
}

int format_get(int i, struct format *f)
{
    static const BYTE depths[] = { 24, 32, 16, 8, 4 };
    if (i < 1 || i > FORMATS)
        return 0;
    int s = screen_bits();
    f->depth32 = i & 1;
    if (i <= 8) {
        f->bpp = s;
        f->bitmap = 0;
        f->single = !((i - 1) & 2);
        f->ci = i > 4;
        return 1;
    }
    int k = 0;
    for (int n = (i - 9) / 4;; k++)             /* the others, in this order */
        if (depths[k] != s && !n--)
            break;
    f->bpp = depths[k];
    f->bitmap = f->single = 1;
    f->ci = (i - 9) >> 1 & 1;
    return 1;
}

EXPORT int APIENTRY DrvDescribePixelFormat(HDC dc, int i, ULONG n, PIXELFORMATDESCRIPTOR *d)
{
    struct format f;
    if (!d || n < sizeof *d)
        return FORMATS;
    if (!format_get(i, &f))
        return 0;
    memset(d, 0, sizeof *d);
    d->nSize = sizeof *d;
    d->nVersion = 1;
    d->dwFlags = PFD_SUPPORT_OPENGL | PFD_GENERIC_FORMAT;
    d->dwFlags |= f.bitmap ? PFD_DRAW_TO_BITMAP | PFD_SUPPORT_GDI
                  : f.single ? PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP | PFD_SUPPORT_GDI
                             : PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER | PFD_SWAP_COPY;
    if (f.bpp == 8 && !f.bitmap && !f.ci)
        d->dwFlags |= PFD_NEED_PALETTE;
    d->iPixelType = f.ci ? PFD_TYPE_COLORINDEX : PFD_TYPE_RGBA;
    d->cColorBits = (BYTE)f.bpp;
    d->cDepthBits = f.depth32 ? 32 : 16;
    d->cStencilBits = 8;
    static const struct { BYTE bpp, v[10]; } t[] = {    /* red green blue bits and places, accumulation bits */
        { 4, { 1, 0, 1, 1, 1, 2, 16, 5, 6, 5 } },       { 8, { 3, 0, 3, 3, 2, 6, 32, 11, 11, 10 } },
        { 16, { 5, 10, 5, 5, 5, 0, 32, 11, 11, 10 } },  { 24, { 8, 16, 8, 8, 8, 0, 64, 16, 16, 16 } },
        { 32, { 8, 16, 8, 8, 8, 0, 64, 16, 16, 16 } },
    };
    for (int k = 0; k < COUNT(t); k++) {
        if (t[k].bpp != f.bpp)
            continue;
        const BYTE *v = t[k].v;
        d->cRedBits = v[0]; d->cRedShift = v[1];
        d->cGreenBits = v[2]; d->cGreenShift = v[3];
        d->cBlueBits = v[4]; d->cBlueShift = v[5];
        if (!f.ci) {
            d->cAccumBits = v[6];
            d->cAccumRedBits = v[7]; d->cAccumGreenBits = v[8]; d->cAccumBlueBits = v[9];
        }
    }
    if (f.bpp == 16 && !f.bitmap && six_green(dc)) {
        d->cGreenBits = 6;
        d->cRedShift = 11;
    }
    d->iLayerType = PFD_MAIN_PLANE;
    return FORMATS;
}

EXPORT BOOL APIENTRY DrvSetPixelFormat(HDC dc, LONG i)
{
    struct format f;
    if (!format_get(i, &f) || (f.bitmap && WindowFromDC(dc)) || (!f.bitmap && !f.single && !WindowFromDC(dc))) {
        SetLastError(ERROR_INVALID_PIXEL_FORMAT);
        return FALSE;
    }
    return TRUE;
}

/* ---- contexts: a context's number is its address */

EXPORT DWORD APIENTRY DrvCreateContextFormat(HDC dc, int format)
{
    struct format f;
    struct gl *c = NULL;
    if (!format_get(format, &f) || !(c = mem_alloc(sizeof *c)) || !(c->sh = mem_alloc(sizeof *c->sh))) {
        if (c)
            mem_free(c);
        SetLastError(c ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_PIXEL_FORMAT);
        return 0;
    }
    c->sh->refs = 1;
    c->format = format;
    state_init(c, !f.single);
    return (DWORD)(UINT_PTR)c;
}

static void shared_put(struct shared *s)
{
    if (--s->refs)
        return;
    for (unsigned i = 0; i < s->lists.size; i++)
        if (s->lists.e[i].p)
            list_free(s->lists.e[i].p);
    for (unsigned i = 0; i < s->tex.size; i++)
        if (s->tex.e[i].p)
            tex_bind((struct gl_texture **)&s->tex.e[i].p, NULL);
    if (s->lists.e)
        mem_free(s->lists.e);
    if (s->tex.e)
        mem_free(s->tex.e);
    mem_free(s);
}

static struct gl *get(void) { return TlsGetValue(slot); }

EXPORT BOOL APIENTRY DrvReleaseContext(DWORD h)
{
    struct gl *c = (struct gl *)(UINT_PTR)h;
    if (c->d) {
        flush_front(c, 1);
        drawable_put(c->d);
        c->d = NULL;
    }
    if (get() == c)
        TlsSetValue(slot, NULL);
    return TRUE;
}

EXPORT BOOL APIENTRY DrvDeleteContext(DWORD h)
{
    struct gl *c = (struct gl *)(UINT_PTR)h;
    if (c->d)
        DrvReleaseContext(h);
    for (int i = 0; i < 2; i++) {
        tex_bind(&c->s.tex.bound[i], NULL);
        for (int k = 0; k < c->nattr; k++)
            tex_bind(&c->attr[k]->s.tex.bound[i], NULL);
        tex_bind(&c->def[i], NULL);
    }
    for (int i = 0; i < ATTRDEPTH; i++) {
        if (c->attr[i])
            mem_free(c->attr[i]);
        if (c->cattr[i])
            mem_free(c->cattr[i]);
    }
    if (c->making)
        list_free(c->making);
    if (c->poly)
        mem_free(c->poly);
    eval_free(c);
    shared_put(c->sh);
    mem_free(c);
    return TRUE;
}

EXPORT const struct table *APIENTRY DrvSetContext(HDC dc, DWORD h, void (CALLBACK *set)(const struct table *))
{
    struct gl *c = (struct gl *)(UINT_PTR)h;
    struct drawable *d = drawable_get(dc, c->format);
    if (!d) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    c->d = d;
    c->dc = dc;
    c->set = set;
    drawable_size(c);
    if (!c->placed) {
        c->placed = 1;
        c->s.view.w = c->s.scissor.w = d->w;
        c->s.view.h = c->s.scissor.h = d->h;
    }
    c->dirty = D_ALL;
    TlsSetValue(slot, c);
    return c->making ? &save_table : &exec_table;
}

EXPORT BOOL APIENTRY DrvSwapBuffers(HDC dc)
{
    struct gl *c = get();
    struct drawable *d = drawable_find(dc);
    if (!d)
        return TRUE;                            /* nobody has drawn there */
    if (c && c->d == d) {
        flush_front(c, 1);
        swap_buffers(d, dc);
        drawable_size(c);
        return TRUE;
    }
    swap_buffers(d, dc);
    return TRUE;
}
EXPORT BOOL APIENTRY DrvSwapLayerBuffers(HDC dc, UINT planes) { return planes & WGL_SWAP_MAIN_PLANE ? DrvSwapBuffers(dc) : TRUE; }

EXPORT BOOL APIENTRY DrvCopyContext(DWORD from, DWORD to, UINT mask)
{
    struct gl *a = (struct gl *)(UINT_PTR)from, *b = (struct gl *)(UINT_PTR)to;
    state_copy(b, &a->s, mask);
    return TRUE;
}

EXPORT BOOL APIENTRY DrvShareLists(DWORD a, DWORD b)
{
    struct gl *x = (struct gl *)(UINT_PTR)a, *y = (struct gl *)(UINT_PTR)b;
    if (y->sh == x->sh)
        return TRUE;
    if (y->sh->lists.used || y->sh->tex.used || y->sh->refs > 1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    shared_put(y->sh);
    y->sh = x->sh;
    y->sh->refs++;
    return TRUE;
}

EXPORT PROC APIENTRY DrvGetProcAddress(LPCSTR name) { return (PROC)tex_ext(name); }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&lock);
        slot = TlsAlloc();
        cur_slot = 0x88 + slot * 4;             /* where the thread's block has it (w32/opengl32/wgl.c) */
        span_init();
    }
    return TRUE;
}
