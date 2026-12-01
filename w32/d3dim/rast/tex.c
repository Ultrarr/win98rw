/* Software rasterizer: textures.
 *
 * Every texture is converted once to 32-bit ARGB (and again whenever
 * DDRAW's stamp says its pixels or palette changed), so the pixel loops
 * know one format. A texel matching the surface's source colour key
 * becomes 0x00000000 and no other texel is 0x00000000 (one that would be
 * becomes 0x00000100, an invisible change): the loops then test for the
 * key with one comparison (our choice).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

static int trailing(DWORD m)
{
    int n = 0;
    if (!m)
        return 0;
    while (!(m & 1)) {
        m >>= 1;
        n++;
    }
    return n;
}

static int bits(DWORD m)
{
    int n = 0;
    while (m) {
        n += m & 1;
        m >>= 1;
    }
    return n;
}

/* a channel of b bits widened to 8 by repeating its top bits */
static inline DWORD widen(DWORD v, int b)
{
    if (b >= 8)
        return v >> (b - 8);
    if (!b)
        return 0;
    DWORD r = v << (8 - b);
    for (int k = b; k < 8; k += b)
        r |= r >> k;
    return r & 255;
}

void tex_drop(struct swtex *t)
{
    mem_free(t->argb);
    t->argb = NULL;
    t->valid = 0;
}

struct swtex *tex_get(struct swsurf *s, int usekey)
{
    struct swtex *t = &s->tex;
    LPDDRAWI_DDRAWSURFACE_LCL l = s->lcl;
    DWORD stamp = dd_stamp(l);
    int keyed = usekey && (l->dwFlags & DDRAWISURF_HASCKEYSRCBLT) != 0;
    if (t->valid && t->stamp == stamp && t->keyed == keyed)
        return t;
    LPDDRAWI_DDRAWSURFACE_GBL g = l->lpGbl;
    if (!g->fpVidMem)
        return NULL;
    int w = g->wWidth, h = g->wHeight;
    if (!t->argb || t->w != w || t->h != h) {
        mem_free(t->argb);
        t->argb = mem_alloc((unsigned)(w * h) * 4);
        if (!t->argb) {
            t->valid = 0;
            return NULL;
        }
    }
    t->lcl = l;
    t->w = w;
    t->h = h;
    t->wmask = (w & (w - 1)) ? 0 : w - 1;
    t->hmask = (h & (h - 1)) ? 0 : h - 1;
    t->lw = -1;
    if (!(w & (w - 1)))
        for (t->lw = 0; (1 << t->lw) < w; t->lw++) ;
    if (t->hmask == 0 && h != 1)
        t->lw = -1;                             /* both must be powers of two for the fast loops */

    const DDPIXELFORMAT *f = &g->ddpfSurface;
    DWORD klo = l->ddckCKSrcBlt.dwColorSpaceLowValue, khi = l->ddckCKSrcBlt.dwColorSpaceHighValue;
    if (khi < klo)
        khi = klo;
    int alpha = 0;
    const BYTE *src = (const BYTE *)g->fpVidMem;
    DWORD *o = t->argb;
    if (f->dwFlags & DDPF_PALETTEINDEXED8) {
        const PALETTEENTRY *pe = dd_palette(l);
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
    } else if (f->dwFlags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA)) {
        int bpp = (int)f->dwRGBBitCount / 8;
        if (bpp < 1 || bpp > 4) {
            t->valid = 0;
            return NULL;
        }
        DWORD rm = f->dwRBitMask, gm = f->dwGBitMask, bm = f->dwBBitMask;
        DWORD am = (f->dwFlags & (DDPF_ALPHAPIXELS | DDPF_ALPHA)) ? f->dwRGBAlphaBitMask : 0;
        if (f->dwFlags & DDPF_ALPHA)
            am = am ? am : (1u << f->dwRGBBitCount) - 1, rm = gm = bm = 0;
        int lum = (f->dwFlags & DDPF_LUMINANCE) != 0;
        int rs = trailing(rm), gs = trailing(gm), bs = trailing(bm), as = trailing(am);
        int rb = bits(rm), gb = bits(gm), bb = bits(bm), ab = bits(am);
        int is565 = bpp == 2 && rm == 0xF800 && gm == 0x7E0 && bm == 0x1F && !am;
        for (int y = 0; y < h; y++) {
            const BYTE *p = src + y * g->lPitch;
            if (is565 && !keyed) {
                const WORD *q = (const WORD *)p;
                for (int x = 0; x < w; x++) {
                    DWORD v = q[x];
                    DWORD r = (v >> 11) << 3 | (v >> 13), gg = ((v >> 5) & 63) << 2 | ((v >> 9) & 3),
                          b = (v & 31) << 3 | ((v >> 2) & 7);
                    *o++ = 0xFF000000 | r << 16 | gg << 8 | b;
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
                DWORD r, gg, b, a = am ? widen((v & am) >> as, ab) : 255;
                if (lum) {
                    r = gg = b = widen((v & rm) >> rs, rb);
                } else {
                    r = widen((v & rm) >> rs, rb);
                    gg = widen((v & gm) >> gs, gb);
                    b = widen((v & bm) >> bs, bb);
                }
                if (a != 255)
                    alpha = 1;
                DWORD c = a << 24 | r << 16 | gg << 8 | b;
                *o++ = c ? c : 0x100;
            }
        }
    } else {
        t->valid = 0;
        return NULL;
    }
    t->alpha = alpha || keyed;
    t->keyed = keyed;
    t->stamp = stamp;
    t->valid = 1;
    return t;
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

static inline DWORD texel(const struct swtex *t, const DWORD *tss, int x, int y)
{
    int border = 0;
    x = address(x, t->w, t->wmask, tss[D3DTSS_ADDRESSU], &border);
    y = address(y, t->h, t->hmask, tss[D3DTSS_ADDRESSV], &border);
    if (border)
        return tss[D3DTSS_BORDERCOLOR];
    return t->argb[y * t->w + x];
}

void tex_sample(const struct swtex *t, const DWORD *tss, int u, int v, int out[4])
{
    DWORD c;
    if (tss[D3DTSS_MAGFILTER] == D3DTFG_POINT && tss[D3DTSS_MINFILTER] == D3DTFN_POINT) {
        c = texel(t, tss, u >> 16, v >> 16);
    } else {
        /* bilinear: the four texels around the sample point */
        int uu = u - 0x8000, vv = v - 0x8000;
        int x = uu >> 16, y = vv >> 16;
        int fx = (uu >> 8) & 255, fy = (vv >> 8) & 255;
        DWORD c00 = texel(t, tss, x, y), c10 = texel(t, tss, x + 1, y);
        DWORD c01 = texel(t, tss, x, y + 1), c11 = texel(t, tss, x + 1, y + 1);
        c = 0;
        for (int sh = 0; sh < 32; sh += 8) {
            int a = (int)((c00 >> sh) & 255), b = (int)((c10 >> sh) & 255);
            int cc = (int)((c01 >> sh) & 255), d = (int)((c11 >> sh) & 255);
            int top = a * 256 + (b - a) * fx, bot = cc * 256 + (d - cc) * fx;
            int val = (top * 256 + (bot - top) * fy) >> 16;
            c |= (DWORD)val << sh;
        }
        /* keyed texels: point sampled, so the key still cuts sharp edges */
        if (t->keyed && !texel(t, tss, (u >> 16), (v >> 16)))
            c = 0;
    }
    out[0] = (int)((c >> 16) & 255);
    out[1] = (int)((c >> 8) & 255);
    out[2] = (int)(c & 255);
    out[3] = (int)(c >> 24);
    if (!c && t->keyed)
        out[3] = -1;                            /* keyed: the caller discards it */
}
