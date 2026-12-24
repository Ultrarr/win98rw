/* Software rasterizer: textures.
 *
 * Each level is converted once to 32-bit ARGB (and again whenever
 * DDRAW's stamp says its pixels or palette changed), so the pixel loops
 * know one format. A texel matching the surface's source colour key
 * becomes 0x00000000 and no other texel is 0x00000000 (one that would be
 * becomes 0x00000100, an invisible change): the loops then test for the
 * key with one comparison (our choice).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

/* a channel of a pixel format: its value (the top 8 bits of a wider one)
 * looked up as 8 bits, narrow ones widened by repeating their top bits */
struct channel {
    int shift;
    DWORD mask;
    BYTE wide[256];
};

static void channel(struct channel *c, DWORD mask, BYTE missing)
{
    int b = mask_bits(mask), cut = b > 8 ? b - 8 : 0;
    b -= cut;
    c->shift = mask_shift(mask) + cut;
    c->mask = (1u << b) - 1;
    c->wide[0] = b ? 0 : missing;
    for (DWORD v = 1; v <= c->mask; v++) {
        DWORD r = v << (8 - b);
        for (int k = b; k < 8; k += b)
            r |= r >> k;
        c->wide[v] = (BYTE)r;
    }
}

static inline DWORD chan8(const struct channel *c, DWORD v) { return c->wide[(v >> c->shift) & c->mask]; }

void tex_drop(struct swtex *t)
{
    sw_texbytes -= t->memsize * (t->mem16 ? 6 : 4);
    mem_free(t->mem16);
    t->mem16 = NULL;
    t->fmt16 = 0;
    t->dirty16 = 0;
    mem_free(t->mem);
    t->mem = NULL;
    t->memsize = 0;
    t->valid = 0;
    t->nlev = 0;
}

/* the next mipmap level attached to l (DDSCAPS_MIPMAP, smaller), or NULL */
static LPDDRAWI_DDRAWSURFACE_LCL next_level(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (!(l->ddsCaps.dwCaps & DDSCAPS_MIPMAP))
        return NULL;
    for (LPATTACHLIST a = l->lpAttachList; a; a = a->lpLink) {
        LPDDRAWI_DDRAWSURFACE_LCL m = a->lpAttached;
        if (m && (m->ddsCaps.dwCaps & DDSCAPS_MIPMAP) && m->lpGbl->wWidth <= l->lpGbl->wWidth &&
            m->lpGbl->wHeight <= l->lpGbl->wHeight &&
            (m->lpGbl->wWidth < l->lpGbl->wWidth || m->lpGbl->wHeight < l->lpGbl->wHeight))
            return m;
    }
    return NULL;
}

static void level_geometry(struct swlevel *v, int w, int h)
{
    v->w = w;
    v->h = h;
    v->wmask = (w & (w - 1)) ? 0 : w - 1;
    v->hmask = (h & (h - 1)) ? 0 : h - 1;
    v->lw = (w & (w - 1)) || (h & (h - 1)) ? -1 : mask_shift((DWORD)w);
}

/* Convert one level using the top level's colour key. Return zero for
 * a missing source or an unsupported format. */
static int convert(LPDDRAWI_DDRAWSURFACE_LCL l, LPDDRAWI_DDRAWSURFACE_LCL top, int keyed, DWORD *o)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = l->lpGbl;
    int w = g->wWidth, h = g->wHeight;
    const DDPIXELFORMAT *f = &g->ddpfSurface;
    DWORD klo = top->ddckCKSrcBlt.dwColorSpaceLowValue, khi = top->ddckCKSrcBlt.dwColorSpaceHighValue;
    if (khi < klo)
        khi = klo;
    const BYTE *src = (const BYTE *)g->fpVidMem;
    if (!src)
        return 0;
    if (f->dwFlags & DDPF_PALETTEINDEXED8) {
        const PALETTEENTRY *pe = dd_palette(l);
        if (!pe)
            pe = dd_palette(top);
        DWORD pal[256];
        for (int i = 0; i < 256; i++)
            pal[i] = pe ? 0xFF000000 | (DWORD)pe[i].peRed << 16 | (DWORD)pe[i].peGreen << 8 | pe[i].peBlue
                        : 0xFF000000 | (DWORD)i * 0x010101;
        for (int y = 0; y < h; y++) {
            const BYTE *p = src + y * g->lPitch;
            for (int x = 0; x < w; x++) {
                DWORD v = p[x];
                *o++ = keyed && v >= klo && v <= khi ? 0 : pal[v];
            }
        }
        return 1;
    }
    if (!(f->dwFlags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA)))
        return 0;
    int bpp = (int)f->dwRGBBitCount / 8;
    if (bpp < 1 || bpp > 4)
        return 0;
    DWORD rm = f->dwRBitMask, gm = f->dwGBitMask, bm = f->dwBBitMask;
    DWORD am = (f->dwFlags & (DDPF_ALPHAPIXELS | DDPF_ALPHA)) ? f->dwRGBAlphaBitMask : 0;
    if (f->dwFlags & DDPF_ALPHA) {
        if (!am)
            am = f->dwAlphaBitDepth >= 32 ? 0xffffffff : (1u << f->dwAlphaBitDepth) - 1;
        rm = gm = bm = 0;
    }
    if (f->dwFlags & DDPF_LUMINANCE)
        gm = bm = rm;
    int is565 = bpp == 2 && rm == 0xF800 && gm == 0x7E0 && bm == 0x1F && !am;
    int is8888 = bpp == 4 && rm == 0xFF0000 && gm == 0xFF00 && bm == 0xFF && (!am || am == 0xFF000000);
    struct channel r, gr, b, a;
    if (!is8888) {
        channel(&r, rm, 0);
        channel(&gr, gm, 0);
        channel(&b, bm, 0);
        channel(&a, am, 255);
    }
    for (int y = 0; y < h; y++) {
        const BYTE *p = src + y * g->lPitch;
        if (is565 && !keyed) {
            const WORD *q = (const WORD *)p;
            for (int x = 0; x < w; x++) {
                DWORD v = q[x];
                *o++ = 0xFF000000 | (v >> 11) << 19 | (v >> 13) << 16 | (v & 0x7E0) << 5 | (v & 0x600) >> 1 |
                       (v & 31) << 3 | ((v >> 2) & 7);
            }
            continue;
        }
        for (int x = 0; x < w; x++) {
            DWORD v;
            switch (bpp) {
            case 1: v = p[x]; break;
            case 2: v = ((const WORD *)p)[x]; break;
            case 3: v = p[x * 3] | (DWORD)p[x * 3 + 1] << 8 | (DWORD)p[x * 3 + 2] << 16; break;
            default: v = ((const DWORD *)p)[x]; break;
            }
            if (keyed && v >= klo && v <= khi) {
                *o++ = 0;
                continue;
            }
            DWORD c = is8888 ? am ? v : v | 0xFF000000
                             : chan8(&a, v) << 24 | chan8(&r, v) << 16 | chan8(&gr, v) << 8 | chan8(&b, v);
            *o++ = c ? c : 0x100;
        }
    }
    return 1;
}

struct swtex *tex_get(struct swsurf *s, int usekey)
{
    struct swtex *t = &s->tex;
    LPDDRAWI_DDRAWSURFACE_LCL l = s->lcl;
    int keyed = usekey && (l->dwFlags & DDRAWISURF_HASCKEYSRCBLT) != 0;
    /* the chain as it is now */
    LPDDRAWI_DDRAWSURFACE_LCL chain[MAXLEV];
    int n = 0;
    for (LPDDRAWI_DDRAWSURFACE_LCL m = l; m && n < MAXLEV; m = next_level(m))
        chain[n++] = m;
    /* a managed texture's level of detail: the levels above it are not
       used, and not converted either */
    DWORD prio, lod;
    int skip = 0;
    if (n > 1 && dd_managed(l, &prio, &lod) && lod)
        skip = lod < (DWORD)n ? (int)lod : n - 1;
    n -= skip;
    t->used = sw_tick;

    DWORD stamps[MAXLEV];
    unsigned need = 0, dirty = 0;
    int rebuild = !t->valid || t->keyed != keyed || t->nlev != n || t->skip != skip;
    for (int i = 0; i < n; i++) {
        LPDDRAWI_DDRAWSURFACE_LCL m = chain[skip + i];
        LPDDRAWI_DDRAWSURFACE_GBL g = m->lpGbl;
        if (!g->fpVidMem)
            return NULL;
        need += (unsigned)g->wWidth * g->wHeight;
        stamps[i] = dd_stamp(m);
        if (t->llcl[i] != m || t->lev[i].w != g->wWidth || t->lev[i].h != g->wHeight)
            rebuild = 1;
        if (t->stamp[i] != stamps[i])
            dirty |= 1u << i;
    }
    /* A sublevel can inherit the top level's key or palette even when
     * SetLOD skips the top level itself. */
    DWORD shared = 0;
    if ((skip || n > 1) && (keyed || (l->lpGbl->ddpfSurface.dwFlags & DDPF_PALETTEINDEXED8)))
        shared = skip ? dd_stamp(l) : stamps[0];
    if (rebuild || shared != t->shared_stamp || t->memsize != need)
        dirty = (1u << n) - 1;
    if (!dirty)
        return t;

    if (!t->mem || t->memsize != need) {
        tex_drop(t);
        sw_room(need * 4, t);
        t->mem = mem_alloc(need * 4);
        t->memsize = t->mem ? need : 0;
        sw_texbytes += t->memsize * 4;
        if (!t->mem)
            return NULL;
    }
    t->valid = 0;
    DWORD *o = t->mem;
    t->pow2 = 1;
    for (int i = 0; i < n; i++) {
        struct swlevel *v = &t->lev[i];
        if (dirty & (1u << i)) {
            LPDDRAWI_DDRAWSURFACE_LCL m = chain[skip + i];
            if (!convert(m, l, keyed, o)) {
                if (!i)
                    return NULL;
                n = i;                          /* a level we cannot read ends the chain */
                break;
            }
            level_geometry(v, m->lpGbl->wWidth, m->lpGbl->wHeight);
            v->argb = o;
            t->llcl[i] = m;
            t->stamp[i] = stamps[i];
        }
        if (v->lw < 0)
            t->pow2 = 0;
        o += v->w * v->h;
    }
    t->nlev = n;
    t->skip = skip;
    t->shared_stamp = shared;
    t->dirty16 |= dirty;
    t->keyed = keyed;
    t->valid = 1;
    return t;
}

/* For an opaque texture drawn alone on a 16-bit target, the texels in the
 * target's format: the loop copies them (made on first use, again after
 * the ARGB copy changes; 2 bytes per texel more under the budget). */
const WORD *tex_get16(struct swtex *t, int f555)
{
    int want = f555 ? 2 : 1;
    if (t->fmt16 == want && !t->dirty16)
        return t->mem16;
    if (!t->mem16) {
        sw_room(t->memsize * 2, t);
        t->mem16 = mem_alloc(t->memsize * 2);
        if (!t->mem16)
            return NULL;
        sw_texbytes += t->memsize * 2;
    }
    for (int level = 0; level < t->nlev; level++) {
        if (t->fmt16 == want && !(t->dirty16 & (1u << level)))
            continue;
        const struct swlevel *v = &t->lev[level];
        WORD *o = t->mem16 + (v->argb - t->mem);
        int count = v->w * v->h;
        for (int i = 0; i < count; i++) {
            DWORD c = v->argb[i];
            o[i] = f555 ? (WORD)((c >> 9 & 0x7C00) | (c >> 6 & 0x3E0) | (c >> 3 & 0x1F))
                        : (WORD)((c >> 8 & 0xF800) | (c >> 5 & 0x7E0) | (c >> 3 & 0x1F));
        }
    }
    t->dirty16 = 0;
    t->fmt16 = want;
    return t->mem16;
}

/* ------------------------------------------------------------ sampling */

static inline int address(int i, int n, int mask, DWORD mode, int *border)
{
    switch (mode) {
    case D3DTADDRESS_MIRROR: {
        int p = n * 2;
        int m = i % p;
        if (m < 0)
            m += p;
        return m >= n ? p - 1 - m : m;
    }
    case D3DTADDRESS_CLAMP:
        return i < 0 ? 0 : i >= n ? n - 1 : i;
    case D3DTADDRESS_BORDER:
        if (i < 0 || i >= n) {
            *border = 1;
            return 0;
        }
        return i;
    default:
        if (mask)
            return i & mask;
        i %= n;
        return i < 0 ? i + n : i;
    }
}

static inline DWORD texel(const struct swlevel *t, const DWORD *tss, int x, int y)
{
    int border = 0;
    x = address(x, t->w, t->wmask, tss[D3DTSS_ADDRESSU], &border);
    y = address(y, t->h, t->hmask, tss[D3DTSS_ADDRESSV], &border);
    if (border)
        return tss[D3DTSS_BORDERCOLOR];
    return t->argb[y * t->w + x];
}

void tex_sample(const struct swlevel *t, const DWORD *tss, int keyed, int lin, int u, int v, int out[4])
{
    DWORD c;
    if (!lin) {
        c = texel(t, tss, u >> 16, v >> 16);
    } else {
        /* bilinear: the four texels around the sample point */
        int uu = u - 0x8000, vv = v - 0x8000;
        int x = uu >> 16, y = vv >> 16;
        c = lerp4(texel(t, tss, x, y), texel(t, tss, x + 1, y), texel(t, tss, x, y + 1), texel(t, tss, x + 1, y + 1),
                  (DWORD)(uu >> 8) & 255, (DWORD)(vv >> 8) & 255);
        /* keyed texels: point sampled, so the key still cuts sharp edges */
        if (keyed && !texel(t, tss, u >> 16, v >> 16))
            c = 0;
    }
    out[0] = (int)((c >> 16) & 255);
    out[1] = (int)((c >> 8) & 255);
    out[2] = (int)(c & 255);
    out[3] = (int)(c >> 24);
    if (!c && keyed)
        out[3] = -1;                            /* keyed: the caller discards it */
}
