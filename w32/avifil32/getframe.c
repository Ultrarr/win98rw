/* IGetFrame: the decompressed frames of a video stream as packed DIBs
 * (AVIStreamGetFrameOpen / AVIStreamGetFrame). A frame is decoded from
 * the key frame before it, or from the frame decoded last when that is
 * on the way; empty chunks (dropped frames) repeat the picture before.
 * Palette changes in the stream reach the decompressor before the frame
 * they belong to.
 * Our choices: the default output (no format asked for) is the
 * decompressor's own; uncompressed video is returned as stored, other
 * formats are refused for it; the x, y, dx, dy arguments of SetFormat
 * (drawing into a part of the caller's bitmap) are not supported.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "avi.h"

static const GUID IID_IUnknown_g = { 0x00000000, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

struct gf {
    IGetFrameVtbl *vt;
    LONG ref;
    struct astream *s;
    HIC hic;
    BITMAPINFOHEADER *in;        /* the stream's format, palette included */
    LONG insize;
    BITMAPINFOHEADER *out;       /* the packed DIB returned: header, colours, bits */
    u8 *bits;
    int own_bits, raw;
    u8 *chunk;
    u32 chunkcap;
    LONG cur;                    /* chunk decoded last, or -1 */
};

static int same(REFIID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

static HRESULT WINAPI g_qi(IGetFrame *i, REFIID id, void **out)
{
    if (same(id, &IID_IUnknown_g) || same(id, &IID_IGetFrame)) {
        *out = i;
        IGetFrame_AddRef(i);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI g_addref(IGetFrame *i) { return (ULONG)InterlockedIncrement(&((struct gf *)i)->ref); }

static void teardown(struct gf *g)
{
    if (g->hic) {
        ICDecompressEnd(g->hic);
        ICClose(g->hic);
        g->hic = NULL;
    }
    if (g->own_bits)
        mem_free(g->bits);
    mem_free(g->out);
    g->out = NULL;
    g->bits = NULL;
    g->own_bits = 0;
    g->cur = -1;
}

static ULONG WINAPI g_release(IGetFrame *i)
{
    struct gf *g = (struct gf *)i;
    LONG r = InterlockedDecrement(&g->ref);
    if (r == 0) {
        teardown(g);
        mem_free(g->in);
        mem_free(g->chunk);
        IAVIStream_Release((IAVIStream *)g->s);
        mem_free(g);
    }
    return (ULONG)(r < 0 ? 0 : r);
}

static DWORD colours(const BITMAPINFOHEADER *h)
{
    if (h->biBitCount > 8)
        return h->biCompression == BI_BITFIELDS ? 3 : 0;
    DWORD n = h->biClrUsed ? h->biClrUsed : 1u << h->biBitCount;
    return n > 256 ? 256 : n;
}

static DWORD image_size(const BITMAPINFOHEADER *h)
{
    return (DWORD)(((h->biWidth * h->biBitCount + 31) / 32) * 4) * (DWORD)(h->biHeight < 0 ? -h->biHeight : h->biHeight);
}

/* the stream's format as of chunk c (palette changes applied) */
static void load_format(struct gf *g, LONG c)
{
    LONG n = g->insize;
    IAVIStream_ReadFormat((IAVIStream *)g->s, (LONG)g->s->info.dwStart + c, g->in, &n);
}

static int has_palchange(const struct astream *s, LONG c)
{
    for (u32 k = 0; k < s->npc; k++)
        if ((LONG)s->pc[k].at == c)
            return 1;
    return 0;
}

static void new_palette(struct gf *g, LONG c)
{
    load_format(g, c);
    if (g->out->biBitCount <= 8 && g->in->biBitCount <= 8)
        memcpy((u8 *)g->out + g->out->biSize, (u8 *)g->in + g->in->biSize, colours(g->in) * 4);
    if (g->hic)
        ICDecompressBegin(g->hic, g->in, g->out);
}

static HRESULT WINAPI g_setformat(IGetFrame *i, LPBITMAPINFOHEADER want, LPVOID bits, int x, int y, int dx, int dy)
{
    struct gf *g = (struct gf *)i;
    teardown(g);
    BITMAPINFOHEADER *in = g->in;
    u8 hdr[sizeof(BITMAPINFOHEADER) + 256 * 4];
    BITMAPINFOHEADER *o = (BITMAPINFOHEADER *)hdr;
    memset(hdr, 0, sizeof hdr);
    load_format(g, 0);
    g->raw = in->biCompression == BI_RGB || in->biCompression == BI_BITFIELDS;
    if (g->raw) {
        unsigned n = in->biSize + colours(in) * 4;
        if (n > sizeof hdr)
            return AVIERR_BADFORMAT;
        memcpy(hdr, in, n);
        o->biSizeImage = image_size(o);
        if (want && want != (LPBITMAPINFOHEADER)AVIGETFRAMEF_BESTDISPLAYFMT &&
            ((want->biBitCount && want->biBitCount != in->biBitCount) || (want->biWidth && want->biWidth != in->biWidth)))
            return AVIERR_BADFORMAT;
    } else {
        g->hic = ICLocate(ICTYPE_VIDEO, g->s->info.fccHandler, in, NULL, ICMODE_DECOMPRESS);
        if (!g->hic)
            return AVIERR_NOCOMPRESSOR;
        if (!want) {
            if (ICDecompressGetFormat(g->hic, in, o) != ICERR_OK)
                return AVIERR_BADFORMAT;
        } else if (want == (LPBITMAPINFOHEADER)AVIGETFRAMEF_BESTDISPLAYFMT) {
            if (!ICGetDisplayFormat(g->hic, in, o, 0, 0, 0))
                return AVIERR_BADFORMAT;
        } else {
            DWORD n = want->biSize ? want->biSize : sizeof *want;
            if (n > sizeof(BITMAPINFOHEADER))
                n = sizeof(BITMAPINFOHEADER);
            memcpy(o, want, n);
            o->biSize = sizeof *o;
            if (!o->biWidth) o->biWidth = in->biWidth;
            if (!o->biHeight) o->biHeight = in->biHeight;
            if (!o->biBitCount) o->biBitCount = 24;
            o->biPlanes = 1;
            if (want->biCompression == BI_BITFIELDS)
                memcpy(o + 1, (const u8 *)want + want->biSize, 12);
            else if (o->biBitCount <= 8) {
                if (want->biClrUsed)
                    memcpy(o + 1, (const u8 *)want + want->biSize, colours(want) * 4);
                else if (ICDecompressGetPalette(g->hic, in, o) != ICERR_OK) {
                    /* the decompressor's 8-bit format has the palette */
                    u8 t[sizeof hdr];
                    if (ICDecompressGetFormat(g->hic, in, (BITMAPINFOHEADER *)t) == ICERR_OK &&
                        ((BITMAPINFOHEADER *)t)->biBitCount == o->biBitCount) {
                        o->biClrUsed = ((BITMAPINFOHEADER *)t)->biClrUsed;
                        memcpy(o + 1, t + sizeof(BITMAPINFOHEADER), colours(o) * 4);
                    }
                }
            }
            o->biSizeImage = image_size(o);
        }
        o->biSizeImage = image_size(o);
        if (ICDecompressQuery(g->hic, in, o) != ICERR_OK || ICDecompressBegin(g->hic, in, o) != ICERR_OK)
            return AVIERR_BADFORMAT;
    }
    DWORD head = o->biSize + colours(o) * 4;
    g->out = mem_alloc(head + (bits ? 0 : o->biSizeImage));
    if (!g->out)
        return AVIERR_MEMORY;
    memcpy(g->out, o, head);
    g->bits = bits ? bits : (u8 *)g->out + head;
    (void)x; (void)y; (void)dx; (void)dy;
    return AVIERR_OK;
}

static int read_chunk(struct gf *g, LONG c, u32 *size)
{
    const struct chunk *k = &g->s->ck[c];
    *size = k->size;
    if (!k->size)
        return 1;
    if (k->size > g->chunkcap) {
        mem_free(g->chunk);
        g->chunkcap = k->size + 1024;
        g->chunk = mem_alloc_raw(g->chunkcap);
        if (!g->chunk) {
            g->chunkcap = 0;
            return 0;
        }
    }
    return avi_read(g->s->f, k->off, g->chunk, k->size);
}

static LPVOID WINAPI g_getframe(IGetFrame *i, LONG pos)
{
    struct gf *g = (struct gf *)i;
    struct astream *s = g->s;
    if (!g->out)
        return NULL;
    LONG c = avi_chunk_of(s, pos);
    if (c < 0)
        return NULL;
    if (c == g->cur)
        return g->out;
    if (g->raw) {
        u32 n;
        /* an empty chunk repeats the frame before it */
        for (LONG k = c; k >= 0; k--)
            if (s->ck[k].size) {
                if (!read_chunk(g, k, &n))
                    return NULL;
                memcpy(g->bits, g->chunk, n < g->out->biSizeImage ? n : g->out->biSizeImage);
                break;
            }
        if (s->npc)
            new_palette(g, c);
        g->cur = c;
        return g->out;
    }
    LONG key = avi_find(s, pos, FIND_PREV | FIND_KEY | FIND_INDEX);
    if (key < 0)
        key = 0;
    LONG from = g->cur >= key && g->cur < c ? g->cur + 1 : key;
    if (from == key && s->npc)
        new_palette(g, key);
    for (LONG k = from; k <= c; k++) {
        u32 n;
        if (k != from && has_palchange(s, k))
            new_palette(g, k);
        if (!read_chunk(g, k, &n))
            return NULL;
        if (!n)
            continue;
        g->in->biSizeImage = n;
        DWORD fl = s->ck[k].flags & AVIIF_KEYFRAME ? 0 : ICDECOMPRESS_NOTKEYFRAME;
        if ((LONG)ICDecompress(g->hic, fl, g->in, g->chunk, g->out, g->bits) < 0) {
            g->cur = -1;
            return NULL;
        }
    }
    g->cur = c;
    return g->out;
}

static HRESULT WINAPI g_begin(IGetFrame *i, LONG start, LONG end, LONG rate) { return AVIERR_OK; }
static HRESULT WINAPI g_end(IGetFrame *i) { return AVIERR_OK; }

static IGetFrameVtbl gf_vt = { g_qi, g_addref, g_release, g_getframe, g_begin, g_end, g_setformat };

PGETFRAME getframe_new(struct astream *s)
{
    if (s->info.fccType != streamtypeVIDEO || s->fmtsize < (LONG)sizeof(BITMAPINFOHEADER))
        return NULL;
    struct gf *g = mem_alloc(sizeof *g);
    if (!g)
        return NULL;
    g->vt = &gf_vt;
    g->ref = 1;
    g->s = s;
    g->cur = -1;
    g->insize = s->fmtsize + 256 * 4;
    g->in = mem_alloc((unsigned)g->insize);
    if (!g->in) {
        mem_free(g);
        return NULL;
    }
    IAVIStream_AddRef((IAVIStream *)s);
    return (PGETFRAME)g;
}
