/* The back end of D3D8/D3D9: copies between surfaces, also of different
 * formats and sizes, fills, and the cursor's image.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "be7.h"

static int shift_of(DWORD m) { int s = 0; if (!m) return 0; while (!(m & 1)) { m >>= 1; s++; } return s; }
static int bits_of(DWORD m) { int n = 0; while (m) { n += (int)(m & 1); m >>= 1; } return n; }

/* Pixels of a format to and from A8R8G8B8. A channel of fewer than 8
 * bits is widened through a table; one that is not there reads as 0,
 * alpha as 255. */
struct px {
    int bpp;
    struct { DWORD mask; int shift, bits; BYTE wide[64]; } c[4];   /* a, r, g, b */
};

static void px_init(struct px *x, const struct fmt_info *f)
{
    const DWORD mask[4] = { f->a, f->r, f->g, f->b };
    x->bpp = f->bpp;
    for (int k = 0; k < 4; k++) {
        int bits = bits_of(mask[k]);
        x->c[k].mask = mask[k];
        x->c[k].shift = shift_of(mask[k]);
        x->c[k].bits = bits;
        x->c[k].wide[0] = !bits && !k ? 255 : 0;
        DWORD max = (1u << bits) - 1;
        for (DWORD v = 1; bits < 8 && v <= max; v++)
            x->c[k].wide[v] = (BYTE)((v * 255 + max / 2) / max);
    }
}

static DWORD to_argb(const struct px *x, DWORD p)
{
    DWORD out = 0;
    for (int k = 0; k < 4; k++) {
        DWORD v = (p & x->c[k].mask) >> x->c[k].shift;
        out = out << 8 | (x->c[k].bits < 8 ? x->c[k].wide[v] : v);
    }
    return out;
}

static DWORD from_argb(const struct px *x, DWORD c)
{
    DWORD out = 0;
    for (int k = 0; k < 4; k++, c <<= 8)
        out |= (c >> 24 >> (8 - x->c[k].bits)) << x->c[k].shift;
    return out;
}

static DWORD get_px(const BYTE *p, int bpp)
{
    switch (bpp) {
    case 8: return *p;
    case 16: return *(const WORD *)p;
    case 24: return p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16;
    default: return *(const DWORD *)p;
    }
}

static void put_px(BYTE *p, int bpp, DWORD v)
{
    switch (bpp) {
    case 8: *p = (BYTE)v; break;
    case 16: *(WORD *)p = (WORD)v; break;
    case 24: p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); break;
    default: *(DWORD *)p = v; break;
    }
}

/* walks n steps over a range of size cells: the cell is at + i * size / n */
struct step { int at, whole, part, rest, n; };

static void step_init(struct step *s, int at, int size, int n)
{
    *s = (struct step){ at, size / n, size % n, 0, n };
}

static void step(struct step *s)
{
    s->at += s->whole;
    s->rest += s->part;
    if (s->rest >= s->n) {
        s->rest -= s->n;
        s->at++;
    }
}

/* the average of four pixels, rounded */
static DWORD mix4(DWORD a, DWORD b, DWORD c, DWORD d)
{
    const DWORD m = 0x00FF00FF, two = 0x00020002;
    DWORD lo = ((a & m) + (b & m) + (c & m) + (d & m) + two) >> 2 & m;
    DWORD hi = ((a >> 8 & m) + (b >> 8 & m) + (c >> 8 & m) + (d >> 8 & m) + two) >> 2 & m;
    return hi << 8 | lo;
}

HRESULT be_copy(be_surf *dst, const RECT *dr, be_surf *src, const RECT *sr, int filter)
{
    RECT d, s, all_d, all_s;
    const struct fmt_info *fd = surf_fmt(dst, &all_d), *fs = surf_fmt(src, &all_s);
    d = dr ? *dr : all_d;
    s = sr ? *sr : all_s;
    if (rc_empty(&d) || rc_empty(&s) || d.left < 0 || d.top < 0 || d.right > all_d.right || d.bottom > all_d.bottom ||
        s.left < 0 || s.top < 0 || s.right > all_s.right || s.bottom > all_s.bottom)
        return DC_INVALIDCALL;
    int w = d.right - d.left, h = d.bottom - d.top, ws = s.right - s.left, hs = s.bottom - s.top;
    if (w == ws && h == hs)
        filter = 0;
    if (!filter && (fd == fs || (fd && fs && fd->bpp == fs->bpp && fd->r == fs->r && fd->g == fs->g)))
        return map_hr(IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, &d, (IDirectDrawSurface7 *)src, &s,
                                              DDBLT_WAIT, NULL));
    /* different formats: through ARGB, nearest */
    if (!fd || !fs || (fd->flags & FI_DEPTH) || (fs->flags & FI_DEPTH) || fd->fmt == FMT_P8 || fs->fmt == FMT_P8 ||
        src == dst)
        return DC_INVALIDCALL;
    void *db, *sb;
    int dp, sp;
    if (FAILED(be_lock(src, NULL, 1, &sb, &sp)))
        return DC_INVALIDCALL;
    if (FAILED(be_lock(dst, NULL, 0, &db, &dp))) {
        be_unlock(src);
        return DC_INVALIDCALL;
    }
    struct px to, from;
    px_init(&to, fd);
    px_init(&from, fs);
    int bd = fd->bpp / 8, bs = fs->bpp / 8;
    struct step y, x;
    step_init(&y, s.top, hs, h);
    for (int j = 0; j < h; j++, step(&y)) {
        BYTE *o = (BYTE *)db + (d.top + j) * dp + d.left * bd;
        const BYTE *i = (const BYTE *)sb + y.at * sp;
        /* filter: a 2x2 box around the sample (the mip chain's filter) */
        const BYTE *i2 = y.at + 1 < s.bottom && hs > h ? i + sp : i;
        step_init(&x, s.left, ws, w);
        for (int k = 0; k < w; k++, o += bd, step(&x)) {
            DWORD c = to_argb(&from, get_px(i + x.at * bs, from.bpp));
            if (filter) {
                int right = (x.at + 1 < s.right && ws > w ? x.at + 1 : x.at) * bs;
                c = mix4(c, to_argb(&from, get_px(i + right, from.bpp)),
                         to_argb(&from, get_px(i2 + x.at * bs, from.bpp)),
                         to_argb(&from, get_px(i2 + right, from.bpp)));
            }
            put_px(o, to.bpp, from_argb(&to, c));
        }
    }
    be_unlock(dst);
    be_unlock(src);
    return DC_OK;
}

HRESULT be_fill(be_surf *dst, const RECT *r, DWORD argb)
{
    RECT all;
    const struct fmt_info *f = surf_fmt(dst, &all);
    struct px to;
    if (!f)
        return DC_INVALIDCALL;
    px_init(&to, f);
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = from_argb(&to, argb);
    return map_hr(IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, (RECT *)r, NULL, NULL,
                                          DDBLT_COLORFILL | DDBLT_WAIT, &fx));
}

void be_draw_cursor(be_surf *s, const DWORD *argb, int w, int h, int x, int y)
{
    RECT all;
    const struct fmt_info *f = surf_fmt(s, &all);
    struct px to;
    void *bits;
    int pitch;
    if (!f || (f->flags & FI_DEPTH) || f->bpp < 16 || FAILED(be_lock(s, NULL, 0, &bits, &pitch)))
        return;
    px_init(&to, f);
    for (int j = imax(0, -y); j < imin(h, all.bottom - y); j++)
        for (int i = imax(0, -x); i < imin(w, all.right - x); i++) {
            DWORD c = argb[j * w + i];
            if (c >> 24 >= 128)
                put_px((BYTE *)bits + (y + j) * pitch + (x + i) * (f->bpp / 8), f->bpp, from_argb(&to, c | 0xFF000000));
        }
    be_unlock(s);
}
