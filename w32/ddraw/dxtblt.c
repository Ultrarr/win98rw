/* DDRAW.DLL for win98rw: Blt between DXT1 to DXT5 textures in system
 * memory and RGB surfaces, both ways, as Windows 98 SE's software path
 * does (docs/directx/ddraw.md, "FourCC textures in system memory").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

/* One channel of an RGB format */
struct channel { int shift, bits; };

struct layout {
    int dxt;                        /* the block format, or 0 */
    int bpp;                        /* bytes of an RGB pixel */
    struct channel r, g, b, a;
    const PALETTEENTRY *pal;        /* of an 8-bit source */
};

static struct channel channel_of(DWORD mask)
{
    struct channel c = { 0, 0 };
    if (!mask)
        return c;
    while (!(mask >> c.shift & 1))
        c.shift++;
    while (c.shift + c.bits < 32 && (mask >> (c.shift + c.bits) & 1))
        c.bits++;
    return c;
}

static DWORD widen(DWORD v, struct channel c)
{
    if (!c.bits)
        return 0;
    v = v >> c.shift;
    if (c.bits >= 8)
        return v >> (c.bits - 8) & 255;
    v = (v & ((1u << c.bits) - 1)) << (8 - c.bits);
    for (int n = c.bits; n < 8; n *= 2)
        v |= v >> n;
    return v;
}

static DWORD narrow(DWORD v, struct channel c)
{
    if (!c.bits)
        return 0;
    return (c.bits >= 8 ? v << (c.bits - 8) : v >> (8 - c.bits)) << c.shift;
}

/* 0 for a format without a conversion */
static int layout_of(struct layout *l, const struct surface *s)
{
    const DDPIXELFORMAT *f = &s->desc.ddpfPixelFormat;
    memset(l, 0, sizeof *l);
    if (is_dxt(s)) {
        l->dxt = s->fourcc_tex;
        return 1;
    }
    if (!(f->dwFlags & DDPF_RGB) || (f->dwFlags & (DDPF_FOURCC | DDPF_ZBUFFER)) || f->dwRGBBitCount < 8)
        return 0;
    l->bpp = pf_bytes(f);
    if (l->bpp > 1) {
        l->r = channel_of(f->dwRBitMask);
        l->g = channel_of(f->dwGBitMask);
        l->b = channel_of(f->dwBBitMask);
        /* the unused byte of 32-bit pixels gets the alpha too, as on SE */
        l->a = channel_of(f->dwFlags & DDPF_ALPHAPIXELS ? f->dwRGBAlphaBitMask : 0);
    }
    return 1;
}

static int premultiplied(const struct surface *s)
{
    return is_dxt(s) ? dxt_premultiplied(s->fourcc_tex) : (s->desc.ddpfPixelFormat.dwFlags & DDPF_ALPHAPREMULT) != 0;
}

/* Is there a format conversion for this pair? One of them is DXTn. SE
 * multiplies colours by alpha, but it does not divide them: DXT2 and DXT4
 * go only to each other and to formats that drop the alpha, or have one
 * bit of it in DXT1. */
int dxt_converts(const struct surface *d, const struct surface *s)
{
    struct layout l;
    if ((!is_dxt(d) && !is_dxt(s)) || !layout_of(&l, d) || !layout_of(&l, s))
        return 0;
    if (!premultiplied(s) || premultiplied(d))
        return 1;
    return is_dxt(d) ? d->fourcc_tex == 1 : !(d->desc.ddpfPixelFormat.dwFlags & DDPF_ALPHAPIXELS);
}

static BYTE *block_at(const struct surface *s, int x, int y)
{
    return s->bits + ((DWORD)y / 4 * ((s->desc.dwWidth + 3) / 4) + (DWORD)x / 4) * (DWORD)dxt_block_bytes(s->fourcc_tex);
}

/* Pixels sx[0..n-1] of a row */
static void read_row(const struct surface *s, const struct layout *l, int y, const int *sx, int n, DWORD *out)
{
    if (l->dxt) {
        unsigned px[16];
        for (int i = 0, have = -1; i < n; i++) {
            if (sx[i] / 4 != have) {
                have = sx[i] / 4;
                dxt_decode(l->dxt, block_at(s, sx[i], y), px);
            }
            out[i] = px[y % 4 * 4 + sx[i] % 4];
        }
        return;
    }
    const BYTE *row = s->bits + y * s->desc.lPitch;
    for (int i = 0; i < n; i++) {
        const BYTE *p = row + sx[i] * l->bpp;
        if (l->bpp == 1) {
            const PALETTEENTRY *e = &l->pal[*p];
            out[i] = 0xFF000000 | (DWORD)e->peRed << 16 | (DWORD)e->peGreen << 8 | e->peBlue;
            continue;
        }
        DWORD v = p[0] | (DWORD)p[1] << 8;
        if (l->bpp > 2)
            v |= (DWORD)p[2] << 16;
        if (l->bpp > 3)
            v |= (DWORD)p[3] << 24;
        out[i] = (l->a.bits ? widen(v, l->a) : 255) << 24 | widen(v, l->r) << 16 | widen(v, l->g) << 8 | widen(v, l->b);
    }
}

static void write_row(const struct surface *d, const struct layout *l, int x, int y, int n, const DWORD *in)
{
    BYTE *p = d->bits + y * d->desc.lPitch + x * l->bpp;
    if (l->bpp == 1) {
        memset(p, 0, (size_t)n);        /* SE writes index 0, whatever the palette */
        return;
    }
    struct channel a = l->a;
    if (l->bpp == 4 && !a.bits)
        a = channel_of(~(d->desc.ddpfPixelFormat.dwRBitMask | d->desc.ddpfPixelFormat.dwGBitMask |
                         d->desc.ddpfPixelFormat.dwBBitMask));
    for (int i = 0; i < n; i++, p += l->bpp) {
        DWORD c = in[i];
        DWORD v = narrow(c >> 24, a) | narrow(c >> 16 & 255, l->r) | narrow(c >> 8 & 255, l->g) | narrow(c & 255, l->b);
        p[0] = (BYTE)v;
        p[1] = (BYTE)(v >> 8);
        if (l->bpp > 2)
            p[2] = (BYTE)(v >> 16);
        if (l->bpp > 3)
            p[3] = (BYTE)(v >> 24);
    }
}

/* The source position of each destination pixel: as SE, the middle one
 * when shrinking and the first one when enlarging. */
static void positions(int *to, int n, int from, int size, int back)
{
    for (int i = 0; i < n; i++) {
        int k = back ? n - 1 - i : i;
        to[i] = from + (n < size ? (2 * k + 1) * size / (2 * n) : k * size / n);     /* sizes are at most 16384 */
    }
}

static void multiply(DWORD *px, int n)
{
    for (int i = 0; i < n; i++) {
        DWORD c = px[i], a = c >> 24;
        px[i] = a << 24 | ((c >> 16 & 255) * a + 127) / 255 << 16 | ((c >> 8 & 255) * a + 127) / 255 << 8 |
                ((c & 255) * a + 127) / 255;
    }
}

struct job {
    struct surface *d, *s;
    struct layout to, from;
    RECT dr;
    int *sx, *sy;                   /* by destination column and row */
    DWORD *px;                      /* four rows */
    int mul;
};

/* One visible piece. A block that the piece only touches keeps its other
 * pixels, compressed again. */
static void draw(const struct job *j, const RECT *p)
{
    int w = p->right - p->left;
    for (int y = p->top; y < p->bottom; ) {
        int end = j->to.dxt ? (y & ~3) + 4 : y + 1;
        if (end > p->bottom)
            end = p->bottom;
        for (int i = y; i < end; i++) {
            DWORD *row = j->px + (i - y) * w;
            read_row(j->s, &j->from, j->sy[i - j->dr.top], j->sx + (p->left - j->dr.left), w, row);
            if (j->mul)
                multiply(row, w);
        }
        if (!j->to.dxt)
            write_row(j->d, &j->to, p->left, y, w, j->px);
        else
            for (int x = p->left & ~3; x < p->right; x += 4) {
                BYTE *b = block_at(j->d, x, y);
                unsigned px[16];
                dxt_decode(j->to.dxt, b, px);
                for (int i = y; i < end; i++)
                    for (int k = x < p->left ? p->left : x; k < x + 4 && k < p->right; k++)
                        px[i % 4 * 4 + k % 4] = j->px[(i - y) * w + k - p->left];
                /* a level narrower than a block: repeat its pixels */
                int dw = (int)j->d->desc.dwWidth - x, dh = (int)j->d->desc.dwHeight - (y & ~3);
                if (dw < 4 || dh < 4)
                    for (int i = 0; i < 16; i++)
                        px[i] = px[(dh < 4 ? i / 4 % dh : i / 4) * 4 + (dw < 4 ? i % 4 % dw : i % 4)];
                dxt_encode(j->to.dxt, b, px);
            }
        y = end;
    }
}

static int whole_blocks(const RECT *r, const struct surface *s)
{
    return !((r->left | r->top) & 3) && (!(r->right & 3) || r->right == (LONG)s->desc.dwWidth) &&
           (!(r->bottom & 3) || r->bottom == (LONG)s->desc.dwHeight);
}

/* Both rectangles lie within their surfaces unless there are clips. */
HRESULT dxt_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD mirror, struct clip_iter *clips)
{
    struct job j = { .d = d, .s = s, .dr = *dr };
    int w = dr->right - dr->left, h = dr->bottom - dr->top, sw = sr->right - sr->left, sh = sr->bottom - sr->top;
    if (!dxt_converts(d, s))
        return DDERR_UNSUPPORTED;
    layout_of(&j.to, d);
    layout_of(&j.from, s);
    if (j.from.bpp == 1) {
        struct palette *p = s->pal;
        if (!p || p->n < 256)
            return DDERR_NOPALETTEATTACHED;     /* SE crashes */
        j.from.pal = p->e;
    }
    int same = w == sw && h == sh && !mirror && d != s;
    if (same && !clips && j.to.dxt && j.to.dxt == j.from.dxt && whole_blocks(dr, d) && whole_blocks(sr, s)) {
        /* whole blocks move as they are */
        DWORD row = dxt_bytes(j.to.dxt, (unsigned)w, 1);
        for (int y = 0; y < h; y += 4)
            memcpy(block_at(d, dr->left, dr->top + y), block_at(s, sr->left, sr->top + y), row);
        return DD_OK;
    }
    j.mul = premultiplied(d) && !premultiplied(s);
    /* A copy within one surface reads the old pixels. */
    BYTE *old = NULL, *bits = s->bits;
    if (d == s) {
        DWORD size = dxt_bytes(j.from.dxt, s->desc.dwWidth, s->desc.dwHeight);
        if (!(old = HeapAlloc(GetProcessHeap(), 0, size)))
            return DDERR_OUTOFMEMORY;
        memcpy(old, bits, size);
    }
    BYTE *mem = HeapAlloc(GetProcessHeap(), 0, ((DWORD)w + (DWORD)h) * sizeof(int) + (DWORD)w * 4 * sizeof(DWORD));
    if (!mem) {
        if (old)
            HeapFree(GetProcessHeap(), 0, old);
        return DDERR_OUTOFMEMORY;
    }
    j.px = (DWORD *)mem;
    j.sx = (int *)(j.px + w * 4);
    j.sy = j.sx + w;
    positions(j.sx, w, sr->left, sw, (mirror & DDBLTFX_MIRRORLEFTRIGHT) != 0);
    positions(j.sy, h, sr->top, sh, (mirror & DDBLTFX_MIRRORUPDOWN) != 0);
    struct surface copy;
    if (old) {
        copy = *s;
        copy.bits = old;
        j.s = &copy;
    }
    RECT p = *dr;
    if (clips)
        while (clip_next(clips, &p))
            draw(&j, &p);
    else
        draw(&j, &p);
    HeapFree(GetProcessHeap(), 0, mem);
    if (old)
        HeapFree(GetProcessHeap(), 0, old);
    return DD_OK;
}
