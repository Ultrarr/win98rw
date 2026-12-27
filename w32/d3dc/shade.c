/* D3D8/D3D9 core: drawing with a vertex shader. vsexec.c runs it for a few
 * vertices at a time, and they are projected at once into what the back end
 * draws. The vertices in clip space are only kept where a primitive has to
 * be clipped; then the primitives are gone through one by one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#include "vs.h"

typedef int __attribute__((may_alias)) int_a;           /* a float as its bits */
typedef DWORD __attribute__((may_alias)) dword_a;

/* four floats from one place to another */
struct vec { DWORD v[4]; } __attribute__((may_alias, aligned(4)));
static inline void vs_copy(void *to, const void *from) { *(struct vec *)to = *(const struct vec *)from; }

#define TLV_MAX 65535
#define CLIPPED_MAX 24          /* vertices of a clipped primitive */

/* ------------------------------------------------------------- vertices out */

/* a colour component as a byte: adding 2^23 leaves the rounded number in
 * the low bits. Below 0 and over 1 can be seen in the float's bits. */
static inline DWORD to_byte(const float *f)
{
    int bits = *(const int_a *)f;
    if (bits <= 0)
        return 0;
    if (bits >= 0x3F800000)
        return 255;
    float r = *f * 255.0f + 8388608.0f;
    return *(const dword_a *)&r & 255;
}

DWORD to_color(const float *c)
{
    return to_byte(c) << 16 | to_byte(c + 1) << 8 | to_byte(c + 2) | to_byte(c + 3) << 24;
}

static void tl_setup(struct dc_dev *d, struct tl_out *t)
{
    const DWORD *vp = d->st.viewport;
    t->vw = (float)vp[2] * 0.5f;
    t->vh = (float)vp[3] * 0.5f;
    t->vx = (float)vp[0];
    t->vy = (float)vp[1];
    t->vz0 = as_f(vp[4]);
    t->vz1 = as_f(vp[5]) - t->vz0;
    t->written = d->st.vs->out_written;
    t->ntex = 0;
    for (DWORD m = t->written >> O_T0; m; m >>= 1)
        t->ntex++;
    t->planes = d->st.rs[RS_CLIPPLANEENABLE] & 0x3F;
    t->clip = (const float (*)[4])d->st.clip;
    t->fvf = 0x004 | 0x040 | 0x080 | ((DWORD)t->ntex << 8);
    t->dims = 2;
    for (int st = 0; st < DC_STAGES; st++)
        if (d->st.tex[st] && d->ops->res_of(d->st.tex[st])->type == RES_CUBETEXTURE)
            t->dims = 3;
    if (t->dims == 3)
        t->fvf |= 0x5555u >> (16 - 2 * t->ntex) << 16;      /* D3DFVF_TEXCOORDSIZE3 of each */
    t->stride = 24 + 4 * (DWORD)(t->dims * t->ntex);
}

static const float one = 1.0f, to_255 = 255.0f, to_whole = 8388608.0f;

/* Colours of n vertices from registers' components, red, green, blue and
 * alpha: each component gets its byte into the low bits of a float. Putting
 * them together is left for while the FPU divides. */
typedef union { float f[4]; DWORD u[4]; } split_colour;
static void colours(const float *x, const float *y, const float *z, const float *w, int n, split_colour *v)
{
    for (int i = 0; i < n; i++, v++) {
        /* below 0 and over 1 can be seen in the float's bits */
        if (((const dword_a *)x)[i] > F1 || ((const dword_a *)y)[i] > F1 || ((const dword_a *)z)[i] > F1 ||
            ((const dword_a *)w)[i] > F1) {
            v->u[0] = to_byte(x + i);
            v->u[1] = to_byte(y + i);
            v->u[2] = to_byte(z + i) + 0x4B000000;
            v->u[3] = to_byte(w + i);
            continue;
        }
        __asm__("flds %[x]\n\tfmuls %[k]\n\tflds %[y]\n\tfmuls %[k]\n\tflds %[z]\n\tfmuls %[k]\n\tflds %[w]\n\tfmuls %[k]\n\t"
                "fxch %%st(3)\n\tfadds %[r]\n\tfxch %%st(2)\n\tfadds %[r]\n\tfxch %%st(1)\n\tfadds %[r]\n\t"
                "fxch %%st(3)\n\tfadds %[r]\n\tfxch %%st(2)\n\tfstps %[x_]\n\tfstps %[y_]\n\tfxch %%st(1)\n\t"
                "fstps %[z_]\n\tfstps %[w_]"
                : [x_] "=m"(v->f[0]), [y_] "=m"(v->f[1]), [z_] "=m"(v->f[2]), [w_] "=m"(v->f[3])
                : [x] "m"(x[i]), [y] "m"(y[i]), [z] "m"(z[i]), [w] "m"(w[i]), [k] "m"(to_255), [r] "m"(to_whole)
                : "st", "st(1)", "st(2)", "st(3)");
    }
}
/* what the shifts leave of 2^23's bits is in z's */
static inline DWORD together(const split_colour *v)
{
    return (v->u[0] << 16) + (v->u[1] << 8) + v->u[2] + (v->u[3] << 24) - 0x4B000000u;
}

/* The program's own planes, for n vertices whose codes have the others.
 * Returns those that any is outside of; *common: that all are. */
DWORD vs_own_planes(const struct tl_out *t, const vs_reg p, int n, WORD *codes, DWORD *common)
{
    DWORD any = 0, all = ~0u;
    for (int i = 0; i < n; i++) {
        DWORD code = codes[i];
        for (DWORD k = 0, m = t->planes; m; k++, m >>= 1)
            if ((m & 1) && t->clip[k][0] * p[0][i] + t->clip[k][1] * p[1][i] + t->clip[k][2] * p[2][i] + t->clip[k][3] * p[3][i] < 0)
                code |= 64u << k;
        codes[i] = (WORD)code;
        any |= code;
        all &= code;
    }
    *common = all;
    return any;
}

/* The positions. A Pentium's FPU divides for 19 cycles and more, and the
 * rest of the processor goes on: the first texture coordinates and the first
 * colour are put in place then, and where the second colour will be goes a
 * number that is below 0 unless w > 0 and |x|, |y| and z are from 0 to w, as
 * their bits say. From the left and the top: the last digits differ from
 * those from the centre, and a point can be a pixel off what SE draws. */
#define I(s) s "\n\t"
#define TEX I("movl %c[u](%[p]), %%eax") I("movl %c[u]+64(%[p]), %%ecx") I("movl %%eax, 24(%[o])") I("movl %%ecx, 28(%[o])")
#define COLOUR                                                                                                         \
    I("movl (%[c]), %%eax") I("movl 4(%[c]), %%ecx") I("shll $16, %%eax") I("movl 12(%[c]), %%edx")                    \
    I("shll $8, %%ecx") I("addl $16, %[c]") I("shll $24, %%edx") I("addl %%ecx, %%eax")                                \
    I("movl 8-16(%[c]), %%ecx") I("addl %%edx, %%eax")                                                                 \
    I("leal -0x4B000000(%%eax,%%ecx), %%eax") I("movl %%eax, 16(%[o])")
#define POSITION(tex, colour)                                                                                          \
    __asm__ volatile(                                                                                                  \
        I("fld1") I("fdivs 192(%[p])") tex                                                                             \
        I("movl (%[p]), %%eax") I("movl 192(%[p]), %%edx") I("andl $0x7FFFFFFF, %%eax") I("movl 64(%[p]), %%ecx")      \
        I("subl %%eax, %%edx") I("andl $0x7FFFFFFF, %%ecx") I("movl 192(%[p]), %%eax") I("subl %%ecx, %%eax")          \
        I("movl 128(%[p]), %%ecx") I("orl %%eax, %%edx") I("movl 192(%[p]), %%eax") I("orl %%ecx, %%edx")              \
        I("orl %%eax, %%edx") I("subl %%ecx, %%eax") I("orl %%eax, %%edx") I("movl 192(%[p]), %%eax")                  \
        I("decl %%eax") I("orl %%eax, %%edx") I("movl %%edx, 20(%[o])") colour                                         \
        I("flds (%[p])") I("fmul %%st(1), %%st") I("flds 64(%[p])") I("fmul %%st(2), %%st") I("flds 128(%[p])")        \
        I("fmul %%st(3), %%st") I("fxch %%st(2)") I("fadds %[one]") I("fxch %%st(1)") I("fsubrs %[one]")               \
        I("fxch %%st(2)") I("fmuls %[vz1]") I("fxch %%st(1)") I("fmuls %[vw]") I("fxch %%st(2)") I("fmuls %[vh]")      \
        I("fxch %%st(1)") I("fadds %[vz0]") I("fxch %%st(2)") I("fadds %[vx]") I("fxch %%st(1)") I("fadds %[vy]")      \
        I("fxch %%st(1)") I("fstps (%[o])") I("fstps 4(%[o])") I("fstps 8(%[o])") I("fstps 12(%[o])")                  \
        : [c] "+r"(c)                                                                                                  \
        : [p] "r"(p), [o] "r"(out), [u] "i"((O_T0 - O_POS) * sizeof(vs_reg)), [one] "m"(one), [vx] "m"(v.vx),          \
          [vy] "m"(v.vy), [vw] "m"(v.vw), [vh] "m"(v.vh), [vz0] "m"(v.vz0), [vz1] "m"(v.vz1)                           \
        : "eax", "ecx", "edx", "cc", "memory", "st", "st(1)", "st(2)", "st(3)")

static void positions(const struct tl_out *t, const float *p, int n, BYTE *out, const split_colour *c)
{
    const struct { float vx, vy, vw, vh, vz0, vz1; } v = { t->vx, t->vy, t->vw, t->vh, t->vz0, t->vz1 };
    const DWORD stride = t->stride;
    if (t->ntex && c)
        for (; n; n--, p++, out += stride)
            POSITION(TEX, COLOUR);
    else if (t->ntex)
        for (; n; n--, p++, out += stride)
            POSITION(TEX, "");
    else if (c)
        for (; n; n--, p++, out += stride)
            POSITION("", COLOUR);
    else
        for (; n; n--, p++, out += stride)
            POSITION("", "");
}

/* the planes a vertex in clip space is outside of, bit by bit, and its place if w is 0 */
static __attribute__((noinline)) DWORD vs_clip_code(const struct tl_out *t, const float *p, float *out)
{
    const float x = p[0], y = p[VS_LANES], z = p[2 * VS_LANES], w = p[3 * VS_LANES];
    if (w == 0) {
        out[0] = (1.0f + x) * t->vw + t->vx;
        out[1] = (1.0f - y) * t->vh + t->vy;
        out[2] = z * t->vz1 + t->vz0;
        out[3] = 1.0f;
    }
    return (DWORD)(w + x < 0) | (DWORD)(w - x < 0) << 1 | (DWORD)(w + y < 0) << 2 | (DWORD)(w - y < 0) << 3 |
           (DWORD)(z < 0) << 4 | (DWORD)(w - z < 0) << 5;
}

DWORD vs_project(const struct tl_out *t, const vs_reg *r, int n, BYTE *out, WORD *codes, DWORD *common)
{
    static const float ones[VS_LANES] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    const DWORD stride = t->stride;
    split_colour v[VS_LANES];
    if (t->each & 1)
        colours(r[O_D0][0], r[O_D0][1], r[O_D0][2], r[O_D0][3], n, v);
    positions(t, r[O_POS][0], n, out, t->each & 1 ? v : NULL);
    /* the fog goes where the back end takes it from, in the second colour */
    if (t->each & 2)
        colours(r[O_D1][0], r[O_D1][1], r[O_D1][2], t->written & (1u << O_FOG) ? r[O_FOG][0] : ones, n, v);
    DWORD any = 0, all = ~0u, code;
    BYTE *to = out;
    for (int i = 0; i < n; i++, to += stride) {
        code = 0;
        if (((int *)to)[5] < 0)
            code = vs_clip_code(t, r[O_POS][0] + i, (float *)to);
        ((DWORD *)to)[5] = t->each & 2 ? together(&v[i]) : t->colour[1];
        any |= code;
        all &= code;
        if (codes)
            codes[i] = (WORD)code;
    }
    if (!(t->each & 1))
        for (int i = 0; i < n; i++)
            *(DWORD *)(out + 16 + (DWORD)i * stride) = t->colour[0];
    for (int k = 1; k < t->ntex; k++) {
        const dword_a *u = (const dword_a *)r[O_T0 + k];
        DWORD *uv = (DWORD *)(out + 24 + 8 * k);
        for (int i = 0; i < n; i++, uv = (DWORD *)((BYTE *)uv + stride)) {
            const DWORD x = u[i], y = u[VS_LANES + i];
            uv[0] = x;
            uv[1] = y;
        }
    }
    if (!codes)
        return 0;
    if (t->planes)
        any |= vs_own_planes(t, r[O_POS], n, codes, &all);
    *common &= all;
    return any;
}

/* the colours that all vertices of the draw have, once the shader has what
 * does not change in place */
static void same_colours(struct tl_out *t, const vs_reg *r, DWORD same)
{
    const DWORD second = t->written & (1u << O_D1 | 1u << O_FOG);
    float c[4];
    t->each = 0;
    t->colour[0] = 0xFFFFFFFF;
    t->colour[1] = 0xFF000000;
    if (t->written & ~same & (1u << O_D0)) {
        t->each |= 1;
    } else if (t->written & (1u << O_D0)) {
        for (int k = 0; k < 4; k++)
            c[k] = r[O_D0][k][0];
        t->colour[0] = to_color(c);
    }
    if (second & ~same) {
        t->each |= 2;
    } else if (second) {
        for (int k = 0; k < 3; k++)
            c[k] = r[O_D1][k][0];
        c[3] = second & (1u << O_FOG) ? r[O_FOG][0][0] : 1.0f;
        t->colour[1] = to_color(c);
    }
}

/* ----------------------------------------------------------------- clipping */

/* A vertex being clipped: its position and the components after it that the
 * draw's vertices have (struct shade, part), one after the other. */
#define PARTS (4 + 8 + 16)
typedef float cvert[PARTS];

/* how far n vertices are inside a plane */
static void plane_dist(int k, const cvert *const *v, int n, const float (*clip)[4], float *d)
{
    if (k >= 6) {
        const float *c = clip[k - 6];
        for (int i = 0; i < n; i++) {
            const float *p = *v[i];
            d[i] = c[0] * p[0] + c[1] * p[1] + c[2] * p[2] + c[3] * p[3];
        }
        return;
    }
    const int axis = k / 2;
    if (k == 4)
        for (int i = 0; i < n; i++)
            *(dword_a *)&d[i] = ((const dword_a *)*v[i])[2];
    else if (k & 1)
        for (int i = 0; i < n; i++)
            d[i] = (*v[i])[3] - (*v[i])[axis];
    else
        for (int i = 0; i < n; i++)
            d[i] = (*v[i])[axis] + (*v[i])[3];
}

/* o = u + (v - u) * t, n floats and up to 3 more */
static void between(float *o, const float *u, const float *v, float t, int n)
{
#define APART(at) "flds " #at "(%[v])\n\tfsubs " #at "(%[u])\n\t"
#define ADD_TO(at) "fadds " #at "(%[u])\n\t"
    __asm__ volatile("1:\n\t" APART(0) APART(4) APART(8) APART(12)
                     "fxch %%st(3)\n\tfmul %%st(4), %%st\n\tfxch %%st(2)\n\tfmul %%st(4), %%st\n\t"
                     "fxch %%st(1)\n\tfmul %%st(4), %%st\n\tfxch %%st(3)\n\tfmul %%st(4), %%st\n\t"
                     /* 3, 1, 0, 2 */
                     "fxch %%st(2)\n\t" ADD_TO(0) "fxch %%st(1)\n\t" ADD_TO(4) "fxch %%st(3)\n\t" ADD_TO(8)
                     /* 2, 0, 3, 1 */
                     "fxch %%st(2)\n\t" ADD_TO(12) "fxch %%st(1)\n\tfstps (%[o])\n\t"
                     /* 3, 2, 1 */
                     "fxch %%st(2)\n\tfstps 4(%[o])\n\tfstps 8(%[o])\n\tfstps 12(%[o])\n\t"
                     "add $16, %[o]\n\tadd $16, %[u]\n\tadd $16, %[v]\n\tsub $4, %[n]\n\tjg 1b"
                     : [o] "+r"(o), [u] "+r"(u), [v] "+r"(v), [n] "+r"(n)
                     : "t"(t) : "memory", "cc", "st(1)", "st(2)", "st(3)", "st(4)");
}

/* Clip the polygon of n vertices in v against the planes in codes, in v and
 * w by turns; the new vertices go to made. Returns the vertices left, *in is
 * where they are. */
static int clip_poly(const cvert ***in, const cvert **other, int n, cvert *made, DWORD codes, const float (*clip)[4], int parts)
{
    const cvert **cur = *in, **nxt = other;
    for (int k = 0; codes && n; k++, codes >>= 1) {
        if (!(codes & 1))
            continue;
        float d[CLIPPED_MAX];
        const int_a *s = (const int_a *)d;      /* below 0 can be seen in the bits, -0 is not */
        int m = 0;
        plane_dist(k, cur, n, clip, d);
        for (int i = 0; i < n && m < CLIPPED_MAX - 2; i++) {
            const int j = i + 1 < n ? i + 1 : 0;
            const int out = (DWORD)s[i] > 0x80000000, next_out = (DWORD)s[j] > 0x80000000;
            if (!out)
                nxt[m++] = cur[i];
            if (out != next_out) {
                between(*made, *cur[i], *cur[j], d[i] / (d[i] - d[j]), parts);
                nxt[m++] = made++;
            }
        }
        const cvert **was = cur;
        cur = nxt;
        nxt = was;
        n = m;
    }
    *in = cur;
    return n;
}

/* -------------------------------------------------------- running the shader */

struct shade {
    struct dc_dev *d;
    struct dc_vs *vs;
    struct vs_run *R;
    int nin;
    struct { const struct dc_elem *e; const BYTE *p; DWORD step; float (*to)[VS_LANES]; } in[DECL_MAX];
    struct tl_out t;
    int nout;                           /* registers a clipped vertex needs */
    int parts, tint, tints;             /* what a cvert has, and which of it are the colours */
    WORD part[PARTS];                   /* where: floats from the first output on */
    DWORD nv, ntl, nidx;
    BYTE *have;                         /* by VS_LANES vertices: they are in d->raw */
    DWORD pt;
    HRESULT hr;
};

/* the input register an element goes to, VS_INPUTS for none */
static DWORD input_reg(const struct dc_vs *vs, const struct dc_elem *e)
{
    if (vs->decl)                       /* D3D8: the declaration names the registers */
        return e->reg;
    DWORD r = 0;
    while (r < VS_INPUTS && (vs->in_usage[r] != e->usage || vs->in_index[r] != e->index))
        r++;
    return r;
}

/* The constants a shader or its declaration defines are there while it
 * runs: they change places with the program's, and back. The last one of a
 * number counts, so back it goes the other way round. */
#define SWAP(x, y) do { __typeof__(x) t_ = (x); (x) = (y); (y) = t_; } while (0)
static void swap_declared(const struct dc_vs *vs, struct vs_consts *c)
{
    for (int i = 0; vs->decl && i < vs->decl->nconst; i++)
        for (int k = 0; k < 4; k++)
            SWAP(c->f[vs->decl->const_base + i][k], vs->decl->defconst[i][k]);
}

static void swap_def(struct vs_def *f, struct vs_consts *c)
{
    for (int k = 0; k < 4 && f->kind < 2; k++)
        if (f->kind == 0)
            SWAP(c->f[f->reg][k], f->v.f[k]);
        else
            SWAP(c->i[f->reg][k], f->v.i[k]);
    if (f->kind == 2)
        SWAP(c->b[f->reg], f->v.i[0]);
}

static void swap_constants(struct dc_dev *d, int back)
{
    const struct dc_vs *vs = d->st.vs;
    struct vs_consts *c = &d->st.vsc;
    if (back)
        swap_declared(vs, c);
    for (int i = 0; i < vs->ndef; i++)
        swap_def(&vs->defs[back ? vs->ndef - 1 - i : i], c);
    if (!back)
        swap_declared(vs, c);
}

/* what an input register has of the components that no vertex brings:
 * read_input leaves them alone */
#define DT_NONE 0xFE
static void first_values(struct vs_run *R, DWORD reg, int type)
{
    static const float missing[2][4] = { { 0, 0, 0, 1 } };      /* of an element; without one zeros */
    if (R->in_type[reg] == type)
        return;
    R->in_type[reg] = (BYTE)type;
    for (int i = 0; i < VS_LANES; i++)
        vs_put(R->r[R_IN + reg], i, missing[type == DT_NONE + 1]);
}

/* the shader is ready to run: the constants it has are in place. 0: no memory */
static int begin(struct shade *h)
{
    if (!vs_start(h->vs, h->R, &h->d->st.vsc))
        return 0;
    same_colours(&h->t, h->R->r + R_OUT, h->vs->out_same);
    h->parts = 0;
    return 1;
}

static HRESULT start(struct shade *h, struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first,
                     DWORD nv)
{
    DWORD fed = 0;
    h->d = d;
    h->vs = d->st.vs;
    h->nv = nv;
    h->nidx = h->nin = 0;
    h->hr = DC_OK;
    if (!d->run && !(d->run = mem_alloc(sizeof(struct vs_run) + 15)))
        return DC_OUTOFMEMORY;
    h->R = (struct vs_run *)(((DWORD)d->run + 15) & ~15u);
    for (int i = 0; i < dl->n; i++) {
        const struct dc_elem *e = &dl->e[i];
        DWORD reg = input_reg(h->vs, e);
        if (reg >= VS_INPUTS || !(h->vs->in_read & (1u << reg)))
            continue;
        DWORD step = s->stride[e->stream];
        h->in[h->nin].e = e;
        h->in[h->nin].p = s->base[e->stream] + first * step + e->offset;
        h->in[h->nin].step = step;
        h->in[h->nin++].to = h->R->r[R_IN + reg];
        fed |= 1u << reg;
        first_values(h->R, reg, e->type + 1);
    }
    for (DWORD r = 0, none = h->vs->in_read & ~fed; none; r++, none >>= 1)
        if (none & 1)
            first_values(h->R, r, DT_NONE + 1);
    tl_setup(d, &h->t);
    h->nout = O_T0 + h->t.ntex;
    return DC_OK;
}

static float unit[256];         /* the values of a colour's bytes */

/* k floats of each of n vertices */
static inline __attribute__((always_inline)) void read_floats(const int k, const BYTE *p, DWORD step, dword_a *o, int n)
{
    for (; n; n--, p += step, o++) {
        const DWORD *f = (const DWORD *)p;
        const DWORD x = f[0], y = k > 1 ? f[1] : 0;
        o[0] = x;
        if (k > 1)
            o[VS_LANES] = y;
        const DWORD z = k > 2 ? f[2] : 0, w = k > 3 ? f[3] : 0;
        if (k > 2)
            o[2 * VS_LANES] = z;
        if (k > 3)
            o[3 * VS_LANES] = w;
    }
}

static void read_input(const struct dc_elem *e, const BYTE *p, DWORD step, vs_reg to, int n)
{
    dword_a *o = (dword_a *)to;
    switch (e->type) {
    case DT_FLOAT1: read_floats(1, p, step, o, n); return;
    case DT_FLOAT2: read_floats(2, p, step, o, n); return;
    case DT_FLOAT3: read_floats(3, p, step, o, n); return;
    case DT_FLOAT4: read_floats(4, p, step, o, n); return;
    case DT_D3DCOLOR:
        if (!unit[255])
            for (int i = 0; i < 256; i++)
                unit[i] = (float)i / 255.0f;
        for (int i = 0; i < n; i++, p += step, o++) {
            const dword_a *u = (const dword_a *)unit;
            const DWORD c = *(const DWORD *)p;
            o[0] = u[c >> 16 & 255];
            o[VS_LANES] = u[c >> 8 & 255];
            o[2 * VS_LANES] = u[c & 255];
            o[3 * VS_LANES] = u[c >> 24];
        }
        return;
    }
    for (int i = 0; i < n; i++, p += step) {
        float v[4];
        decl_read(e, p, v);
        vs_put(to, i, v);
    }
}

/* the shader for the n vertices from v on, at most VS_LANES */
static void run(struct shade *h, DWORD v, int n)
{
    if (h->vs->alone && n > 1) {
        /* one at a time, its results moved to their place; from the last on, the first one's stay */
        for (int i = n - 1; i >= 0; i--) {
            run(h, v + (DWORD)i, 1);
            for (int r = R_OUT; r < R_OWN && i; r++)
                for (int c = 0; c < 4; c++)
                    h->R->r[r][c][i] = h->R->r[r][c][0];
        }
        return;
    }
    for (int i = 0; i < h->nin; i++)
        read_input(h->in[i].e, h->in[i].p + v * h->in[i].step, h->in[i].step, h->in[i].to, n);
    vs_exec(h->vs, h->R, n);
}

/* the results of n vertices to vertices. The loops know two numbers in a
 * set; for a cube map the third ones are put between them. */
static DWORD project(DWORD (*by)(const struct tl_out *, const vs_reg *, int, BYTE *, WORD *, DWORD *), const struct tl_out *t,
                     const vs_reg *r, int n, BYTE *out, WORD *codes, DWORD *common)
{
    if (t->dims == 2)
        return by(t, r, n, out, codes, common);
    BYTE two[(VS_LANES + 3) * (24 + 64)];
    struct tl_out u = *t;
    u.stride = 24 + 8 * (DWORD)t->ntex;
    DWORD any = by(&u, r, n, two, codes, common);
    for (int i = 0; i < n; i++, out += t->stride) {
        const dword_a *from = (const dword_a *)(two + (DWORD)i * u.stride);
        dword_a *to = (dword_a *)out;
        memcpy(to, from, 24);
        for (int k = 0; k < t->ntex; k++) {
            to[6 + 3 * k] = from[6 + 2 * k];
            to[7 + 3 * k] = from[7 + 2 * k];
            to[8 + 3 * k] = ((const dword_a *)r[O_T0 + k][2])[i];
        }
    }
    return any;
}

/* ------------------------------------------------------ primitives one by one */

/* what clipped vertices need of those of a part of the draw */
static dword_a *raw_part(struct shade *h, DWORD part) { return (dword_a *)h->d->raw + part * VS_LANES * (DWORD)h->parts; }

/* what positions, colours and fog come from, and of the texture coordinates two or three */
static void list_parts(struct shade *h)
{
    int n = 0;
    for (int r = 0; r < h->nout; r++) {
        const int all = r == O_POS || (r == O_D0 && (h->t.each & 1)) || (r == O_D1 && (h->t.each & 2)) ? 4
                      : r == O_FOG ? (h->t.each & 2) != 0 : r >= O_T0 ? h->t.dims : 0;
        for (int c = 0; c < all; c++)
            h->part[n++] = (WORD)(r * 4 + c);
        if (r == O_PTS)
            h->tint = n;
        else if (r == O_D1)
            h->tints = n - h->tint;
    }
    h->parts = n;
}

/* that of the part that was just run */
static int keep(struct shade *h, DWORD part)
{
    if (!h->parts)
        list_parts(h);
    if (!grow((void **)&h->d->raw, &h->d->raw_max, (h->nv + VS_LANES) * (DWORD)h->parts, 4, 0))
        return 0;
    dword_a *to = raw_part(h, part);
    for (int k = 0; k < h->parts; k++, to += VS_LANES)
        vs_x87.f[L_MOV][1]((float *)to, h->R->r[R_OUT][0] + h->part[k] * VS_LANES, NULL, NULL, VS_LANES);
    h->have[part] = 1;
    return 1;
}

static int get_vertex(struct shade *h, DWORD v, float *out)
{
    DWORD part = v / VS_LANES;
    if (!h->have[part]) {
        DWORD at = part * VS_LANES;
        run(h, at, (int)(h->nv - at < VS_LANES ? h->nv - at : VS_LANES));
        if (!keep(h, part))
            return 0;
    }
    const dword_a *from = raw_part(h, part) + v % VS_LANES;
    for (int k = 0; k < h->parts; k++, from += VS_LANES)
        ((dword_a *)out)[k] = *from;
    return 1;
}

static void flush(struct shade *h)
{
    struct dc_dev *d = h->d;
    if (h->nidx) {
        HRESULT hr = be_draw(d->be, h->pt, h->t.fvf, d->tl, h->t.stride, 1, h->ntl, d->tlidx, h->nidx);
        if (FAILED(hr))
            h->hr = hr;
    }
    h->ntl = h->nv;
    h->nidx = 0;
}

static int room(struct shade *h, DWORD verts, DWORD idx)
{
    struct dc_dev *d = h->d;
    if (h->ntl + verts > TLV_MAX)
        flush(h);
    if (grow((void **)&d->tl, &d->tl_max, (h->ntl + verts) * h->t.stride, 1, h->ntl * h->t.stride) &&
        grow((void **)&d->tlidx, &d->tlidx_max, h->nidx + idx, 2, h->nidx))
        return 1;
    h->hr = DC_OUTOFMEMORY;
    return 0;
}

/* the vertices of a clipped primitive, through registers of their own */
static void project_poly(struct shade *h, const cvert *const *poly, int n, BYTE *to)
{
    vs_reg r[VS_OUTS];
    if (h->t.each & 2)                  /* fog alone: the second colour is black */
        memset(r[O_D1], 0, sizeof r[O_D1]);
    for (; n > 0; n -= VS_LANES, poly += VS_LANES, to += VS_LANES * h->t.stride) {
        const int m = imin(n, VS_LANES);
        for (int k = 0; k < h->parts; k++) {
            dword_a *o = (dword_a *)r[0][0] + h->part[k] * VS_LANES;
            for (int i = 0; i < m; i++)
                o[i] = ((const dword_a *)*poly[i])[k];
        }
        project(vs_project, &h->t, r, m, to, NULL, NULL);        /* r has not the place in memory SSE needs */
    }
}

static void emit_prim(struct shade *h, const DWORD *v, int nv)
{
    struct dc_dev *d = h->d;
    DWORD all = ~0u, any = 0;
    for (int i = 0; i < nv; i++) {
        all &= d->codes[v[i]];
        any |= d->codes[v[i]];
    }
    if (all || (any && nv == 1))
        return;                         /* all outside one plane */
    if (!any) {
        if (!room(h, 0, (DWORD)nv))
            return;
        for (int i = 0; i < nv; i++)
            d->tlidx[h->nidx++] = (WORD)v[i];
        return;
    }
    cvert vert[3 + 2 * 12];
    const cvert *one[CLIPPED_MAX] = { &vert[0], &vert[1], &vert[2] }, *two[CLIPPED_MAX], **poly = one;
    for (int i = 0; i < nv; i++)
        if (!get_vertex(h, v[i], vert[i])) {
            h->hr = DC_OUTOFMEMORY;
            return;
        }
    if (d->st.rs[RS_SHADEMODE] == 1)    /* flat: the first vertex has the colours, wherever it goes */
        for (int i = 1; i < nv; i++)
            memcpy(vert[i] + h->tint, vert[0] + h->tint, (unsigned)h->tints * sizeof(float));
    int n = clip_poly(&poly, two, nv, vert + 3, any, (const float (*)[4])d->st.clip, h->parts);
    if (n < nv)
        return;
    DWORD np = nv == 2 ? 1 : (DWORD)n - 2;
    BYTE few[CLIPPED_MAX * (24 + 64)];
    WORD fan[3 * CLIPPED_MAX], *idx = fan;
    BYTE *to = few;
    /* behind the draw's own vertices, if there is a place */
    int apart = h->nv + (DWORD)n > TLV_MAX;
    if (apart) {
        flush(h);
    } else {
        if (!room(h, (DWORD)n, np * (DWORD)nv))
            return;
        to = d->tl + h->ntl * h->t.stride;
        idx = d->tlidx + h->nidx;
    }
    project_poly(h, poly, n, to);
    DWORD first = apart ? 0 : h->ntl, k = 0;
    for (DWORD i = 1; i <= np; i++) {
        idx[k++] = (WORD)first;
        if (nv == 3)
            idx[k++] = (WORD)(first + i);
        idx[k++] = (WORD)(first + (nv == 3 ? i + 1 : (DWORD)n - 1));
    }
    if (apart) {
        HRESULT hr = be_draw(d->be, h->pt, h->t.fvf, few, h->t.stride, 1, (DWORD)n, fan, k);
        if (FAILED(hr))
            h->hr = hr;
        return;
    }
    h->ntl += (DWORD)n;
    h->nidx += k;
}

static void one_by_one(struct shade *h, DWORD pt, const WORD *idx, DWORD count)
{
    static const BYTE kind[7] = { 0, 1, 2, 2, 4, 4, 4 };
    h->pt = kind[pt];
    int per = imin((int)h->pt, 3);      /* vertices of a primitive */
    DWORD step = pt == 2 ? 2 : pt == 4 ? 3 : 1;
    h->ntl = h->nv;
    for (DWORD i = 0; i + (DWORD)per <= count; i += step) {
        /* the vertex whose colours a flat primitive has stays the first */
        DWORD v[3] = { i, i + 1, i + 2 };
        if (pt == 5 && (i & 1)) {       /* every other triangle of a strip is turned */
            v[1] = i + 2;
            v[2] = i + 1;
        } else if (pt == 6) {
            v[0] = i + 1;
            v[1] = i + 2;
            v[2] = 0;
        }
        for (int k = 0; idx && k < per; k++)
            v[k] = idx[v[k]];
        emit_prim(h, v, per);
    }
    flush(h);
}

/* the points in view one after the other, without indices */
static HRESULT points(struct shade *h, const WORD *idx, DWORD count)
{
    struct dc_dev *d = h->d;
    const DWORD stride = h->t.stride;
    DWORD n = 0;
    if (!grow((void **)&d->tl, &d->tl_max, (h->nv + count) * stride, 1, h->nv * stride))
        return DC_OUTOFMEMORY;
    BYTE *seen = d->tl + h->nv * stride;
    for (DWORD i = 0; i < count; i++) {
        DWORD v = idx ? idx[i] : i;
        if (!d->codes[v])
            memcpy(seen + n++ * stride, d->tl + v * stride, stride);
    }
    return n ? be_draw(d->be, 1, h->t.fvf, seen, stride, 1, n, NULL, 0) : DC_OK;
}

/* ---------------------------------------------------------------- the calls */

static HRESULT shade(struct shade *h, DWORD pt, const WORD *idx, DWORD ni)
{
    struct dc_dev *d = h->d;
    const DWORD nv = h->nv, parts = (nv + VS_LANES - 1) / VS_LANES, stride = h->t.stride;
    if (!grow((void **)&d->tl, &d->tl_max, (nv + 3) * stride, 1, 0) ||
        !grow((void **)&d->codes, &d->codes_max, nv + parts, 2, 0))
        return DC_OUTOFMEMORY;
    h->have = (BYTE *)(d->codes + nv);
    memset(h->have, 0, parts);
    const int clipping = d->st.rs[RS_CLIPPING] != 0;
    DWORD all = clipping ? ~0u : 0, any = 0;
    for (DWORD part = 0, v = 0; v < nv; part++, v += VS_LANES) {
        int n = (int)(nv - v < VS_LANES ? nv - v : VS_LANES);
        run(h, v, n);
        const DWORD out = project(vs_loops->project, &h->t, h->R->r + R_OUT, n, d->tl + v * stride, clipping ? d->codes + v : NULL, &all);
        if (!out)
            continue;
        any |= out;
        if (!keep(h, part))
            return DC_OUTOFMEMORY;
        /* no primitive uses those outside, but the back end looks at them */
        for (int i = 0; i < n; i++)
            if (d->codes[v + (DWORD)i])
                vs_copy(d->tl + (v + (DWORD)i) * stride, (const float[4]){ h->t.vx + h->t.vw, h->t.vy + h->t.vh, h->t.vz0, 1 });
    }
    if (all)
        return DC_OK;                   /* nothing to see */
    if (!any)
        return be_draw(d->be, pt, h->t.fvf, d->tl, stride, 1, nv, idx, ni);
    if (pt == 1)
        return points(h, idx, idx ? ni : nv);
    one_by_one(h, pt, idx, idx ? ni : nv);
    return h->hr;
}

HRESULT draw_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD pt, DWORD first,
                    DWORD nv, const WORD *idx, DWORD ni)
{
    struct shade h;
    HRESULT hr = start(&h, d, dl, s, first, nv);
    if (FAILED(hr))
        return hr;
    swap_constants(d, 0);
    const DWORD was = vs_loops->enter ? vs_loops->enter() : 0;
    hr = begin(&h) ? shade(&h, pt, idx, ni) : DC_OUTOFMEMORY;
    if (vs_loops->leave)
        vs_loops->leave(was);
    swap_constants(d, 1);
    return hr;
}

HRESULT process_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD nv,
                       DWORD fvf, BYTE *out)
{
    struct shade h;
    struct dc_decl od;
    HRESULT hr = start(&h, d, dl, s, first, nv);
    if (FAILED(hr))
        return hr;
    od.ref = 0;
    decl_from_fvf(&od, fvf);
    swap_constants(d, 0);
    const DWORD was = vs_loops->enter ? vs_loops->enter() : 0;
    hr = begin(&h) ? DC_OK : DC_OUTOFMEMORY;
    for (DWORD v = 0; v < nv && hr == DC_OK; v += VS_LANES) {
        int n = (int)(nv - v < VS_LANES ? nv - v : VS_LANES);
        BYTE tl[VS_LANES * (24 + 96)];
        run(&h, v, n);
        project(vs_loops->project, &h.t, h.R->r + R_OUT, n, tl, NULL, NULL);
        for (int i = 0; i < n; i++, out += od.size) {
            const BYTE *from = tl + (DWORD)i * h.t.stride;
            vs_copy(out, from);
            for (int k = 1; k < od.n; k++) {
                const struct dc_elem *e = &od.e[k];
                if (e->usage == DU_COLOR)
                    memcpy(out + e->offset, from + 16 + 4 * e->index, 4);
                else if (e->usage == DU_TEXCOORD)
                    for (int c = 0; c < decl_size(e->type) / 4; c++)
                        ((float *)(out + e->offset))[c] = h.R->r[R_OUT + O_T0 + e->index][c][i];
                else if (e->usage == DU_PSIZE)
                    memcpy(out + e->offset, &h.R->r[R_OUT + O_PTS][0][i], 4);
            }
        }
    }
    if (vs_loops->leave)
        vs_loops->leave(was);
    swap_constants(d, 1);
    return hr;
}
