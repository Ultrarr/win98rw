/* The driver side of our built-in video decompressors: the ICM messages
 * a decompressor answers (DriverProc of an installable compressor, as the
 * Video for Windows DDK describes it), shared by Cinepak, Microsoft
 * Video 1, Microsoft RLE and Indeo 3. Each codec only says which formats
 * it takes and decodes a frame into the output format chosen here.
 * Our choices: true-colour video asked for 8 bits per pixel is dithered
 * (a 2x2 ordered dither) to a fixed palette with a 6x6x6 colour cube at
 * entries 10-225 and a grey ramp, which ICM_DECOMPRESS_GET_PALETTE
 * returns; a palette set with ICM_DECOMPRESS_SET_PALETTE is refused.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

const struct vcodec *const builtin_codecs[] = { &codec_cvid, &codec_msvc, &codec_mrle, &codec_iv32 };
const int n_builtin_codecs = 4;

/* thresholds of the 2x2 ordered dither, by position x + 2y */
const u8 dither_bias[4] = { 32, 160, 224, 96 };

#define C6(i) ((i) * 51)
#define G(r, g, b) { b, g, r, 0 }
#define ROW6(r, g) G(C6(r), C6(g), 0), G(C6(r), C6(g), 51), G(C6(r), C6(g), 102), G(C6(r), C6(g), 153), G(C6(r), C6(g), 204), G(C6(r), C6(g), 255)
#define PLANE6(r) ROW6(r, 0), ROW6(r, 1), ROW6(r, 2), ROW6(r, 3), ROW6(r, 4), ROW6(r, 5)
#define GR(v) G(v, v, v)
const RGBQUAD dither_pal[256] = {
    /* 0-9 and 246-255: the static colours of the Windows system palette */
    G(0, 0, 0), G(128, 0, 0), G(0, 128, 0), G(128, 128, 0), G(0, 0, 128), G(128, 0, 128), G(0, 128, 128),
    G(192, 192, 192), G(192, 220, 192), G(166, 202, 240),
    PLANE6(0), PLANE6(1), PLANE6(2), PLANE6(3), PLANE6(4), PLANE6(5),
    GR(8), GR(16), GR(24), GR(32), GR(40), GR(48), GR(56), GR(64), GR(72), GR(80), GR(88), GR(96),
    GR(112), GR(120), GR(136), GR(144), GR(160), GR(176), GR(208), GR(232),
    G(255, 251, 240), G(160, 160, 164), G(128, 128, 128), G(255, 0, 0), G(0, 255, 0), G(255, 255, 0),
    G(0, 0, 255), G(255, 0, 255), G(0, 255, 255), G(255, 255, 255),
};

DWORD fcc_lower(DWORD f)
{
    DWORD r = 0;
    for (int i = 0; i < 32; i += 8) {
        u32 c = (f >> i) & 0xFF;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        r |= c << i;
    }
    return r;
}

void dither_parts(int c, u32 *r, u32 *g, u32 *b)
{
    u32 d = 0;
    for (int p = 0; p < 4; p++)
        d |= (u32)dith(c, dither_bias[p]) << (8 * p);
    *r = d * 36 + DITHER_INDEX(0, 0, 0) * 0x01010101u;
    *g = d * 6;
    *b = d;
}

u32 vout_rgb(const struct vout *o, int r, int g, int b, int x, int y)
{
    r = clip8(r); g = clip8(g); b = clip8(b);
    switch (o->bpp) {
    case 8: {
        int t = dither_bias[(x & 1) + 2 * (y & 1)];
        return DITHER_INDEX(dith(r, t), dith(g, t), dith(b, t));
    }
    case 16:
        return o->r565 ? (u32)(r >> 3) << 11 | (u32)(g >> 2) << 5 | (u32)(b >> 3)
                       : (u32)(r >> 3) << 10 | (u32)(g >> 3) << 5 | (u32)(b >> 3);
    default:
        return (u32)r << 16 | (u32)g << 8 | (u32)b;
    }
}

/* the output a BITMAPINFOHEADER describes: bit count, or 0 if we cannot
 * write it (r565 set for 5-6-5 bit fields) */
static int out_kind(const BITMAPINFOHEADER *o, int *r565)
{
    *r565 = 0;
    if (o->biPlanes != 1 && o->biPlanes != 0)
        return 0;
    if (o->biCompression == BI_RGB)
        return o->biBitCount == 8 || o->biBitCount == 16 || o->biBitCount == 24 || o->biBitCount == 32 ? o->biBitCount : 0;
    if (o->biCompression == BI_BITFIELDS && (o->biBitCount == 16 || o->biBitCount == 32)) {
        const DWORD *m = (const DWORD *)((const u8 *)o + o->biSize);
        if (o->biBitCount == 32)
            return m[0] == 0xFF0000 && m[1] == 0xFF00 && m[2] == 0xFF ? 32 : 0;
        if (m[0] == 0xF800 && m[1] == 0x07E0 && m[2] == 0x1F)
            return *r565 = 1, 16;
        return m[0] == 0x7C00 && m[1] == 0x03E0 && m[2] == 0x1F ? 16 : 0;
    }
    return 0;
}

static LRESULT query(const struct vcodec *c, const BITMAPINFOHEADER *in, const BITMAPINFOHEADER *out)
{
    if (!in || !c->accepts(in))
        return ICERR_BADFORMAT;
    if (!out)
        return ICERR_OK;
    int r565, bpp = out_kind(out, &r565);
    if (!bpp || !(c->outputs(in) & OUTF(bpp)))
        return ICERR_BADFORMAT;
    if (out->biWidth != in->biWidth || iabs(out->biHeight) != iabs(in->biHeight))
        return ICERR_BADFORMAT;
    return ICERR_OK;
}

static int in_colours(const BITMAPINFOHEADER *in) { return in->biBitCount > 8 ? 0 : (int)dib_colours(in); }

/* the palette of an 8-bit output: the input's, or our dither palette */
static void out_palette(const BITMAPINFOHEADER *in, RGBQUAD *dst, DWORD *n)
{
    int k = in_colours(in);
    if (k) {
        memcpy(dst, (const u8 *)in + in->biSize, (unsigned)k * 4);
        *n = (DWORD)k;
    } else {
        memcpy(dst, dither_pal, sizeof dither_pal);
        *n = 256;
    }
}

static LRESULT get_format(const struct vcodec *c, const BITMAPINFOHEADER *in, BITMAPINFOHEADER *out)
{
    if (!in || !c->accepts(in))
        return ICERR_BADFORMAT;
    int bpp = c->native_bpp(in);
    LRESULT need = (LRESULT)sizeof(BITMAPINFOHEADER) + (bpp == 8 ? 256 * 4 : 0);
    if (!out)
        return need;
    dib_header(out, in, bpp);
    if (bpp == 8)
        out_palette(in, (RGBQUAD *)(out + 1), &out->biClrUsed);
    return ICERR_OK;
}

static LRESULT begin(struct cinst *ci, const BITMAPINFOHEADER *in, const BITMAPINFOHEADER *out)
{
    LRESULT r = query(ci->c, in, out);
    if (r != ICERR_OK)
        return r;
    if (!out)
        return ICERR_BADFORMAT;
    memcpy(&ci->in, in, sizeof ci->in);
    ci->ninpal = in_colours(in);
    if (ci->ninpal)
        memcpy(ci->inpal, (const u8 *)in + in->biSize, (unsigned)ci->ninpal * 4);
    struct vout *o = &ci->o;
    o->bpp = out_kind(out, &o->r565);
    o->w = in->biWidth;
    o->h = iabs(in->biHeight);
    o->topdown = out->biHeight < 0;
    o->pitch = dib_pitch(o->w, o->bpp);
    o->npal = ci->ninpal;
    for (int i = 0; i < 256; i++)
        o->pal[i] = o->bpp == 8 ? (u32)i : i >= ci->ninpal ? 0
                  : vout_rgb(o, ci->inpal[i].rgbRed, ci->inpal[i].rgbGreen, ci->inpal[i].rgbBlue, 0, 0);
    ci->begun = 1;
    if (ci->c->started)
        ci->c->started(ci);
    return ICERR_OK;
}

static int same_format(const struct cinst *ci, const BITMAPINFOHEADER *in, const BITMAPINFOHEADER *out)
{
    int r565;
    return ci->begun && in->biWidth == ci->in.biWidth && in->biHeight == ci->in.biHeight &&
           in->biCompression == ci->in.biCompression && in->biBitCount == ci->in.biBitCount &&
           out->biWidth == ci->o.w && iabs(out->biHeight) == ci->o.h && (out->biHeight < 0) == ci->o.topdown &&
           out_kind(out, &r565) == ci->o.bpp && r565 == ci->o.r565;
}

static LRESULT decompress(struct cinst *ci, const BITMAPINFOHEADER *in, const void *src,
                          const BITMAPINFOHEADER *out, void *dst, DWORD flags)
{
    if (!in || !out || !dst)
        return ICERR_BADPARAM;
    if (!same_format(ci, in, out)) {          /* decompressing without BEGIN */
        LRESULT r = begin(ci, in, out);
        if (r != ICERR_OK)
            return r;
    }
    if (flags & ICDECOMPRESS_NULLFRAME || !src || !in->biSizeImage)
        return ICERR_OK;
    return ci->c->decode(ci, src, in->biSizeImage, dst, !(flags & ICDECOMPRESS_NOTKEYFRAME));
}

static LRESULT getinfo(const struct vcodec *c, ICINFO *ii, DWORD size)
{
    if (!ii)
        return sizeof(ICINFO);
    if (size < sizeof(ICINFO))
        return 0;
    memset(ii, 0, sizeof *ii);
    ii->dwSize = sizeof *ii;
    ii->fccType = FCC_VIDC;
    ii->fccHandler = c->fcc;
    ii->dwFlags = VIDCF_TEMPORAL | VIDCF_FASTTEMPORALD;
    ii->dwVersion = 0x00010000;
    ii->dwVersionICM = ICVERSION;
    wide_ascii(ii->szName, c->name, 16);
    wide_ascii(ii->szDescription, c->desc, 128);
    wide_ascii(ii->szDriver, "msvfw32.dll", 128);
    return sizeof(ICINFO);
}

static LRESULT dispatch(const struct vcodec *c, DWORD_PTR id, UINT msg, LPARAM a, LPARAM b)
{
    struct cinst *ci = (struct cinst *)id;
    switch (msg) {
    case DRV_LOAD: case DRV_FREE: case DRV_ENABLE: case DRV_DISABLE:
        return 1;
    case DRV_QUERYCONFIGURE: case ICM_GETSTATE: case ICM_SETSTATE:
        return 0;
    case DRV_OPEN: {
        const ICOPEN *op = (const ICOPEN *)b;
        if (op && op->fccType != FCC_VIDC && op->fccType != FCC_VIDS)
            return 0;
        ci = mem_alloc(sizeof *ci + c->state);
        if (!ci)
            return 0;
        ci->c = c;
        ci->mode = op ? op->dwFlags : ICMODE_DECOMPRESS;
        return (LRESULT)ci;
    }
    case DRV_CLOSE:
        if (ci) {
            if (c->cleanup)
                c->cleanup(ci);
            mem_free(ci);
        }
        return 1;
    case ICM_GETINFO:
        return getinfo(c, (ICINFO *)a, (DWORD)b);
    case ICM_ABOUT: case ICM_CONFIGURE:
        return ICERR_UNSUPPORTED;
    case ICM_DECOMPRESS_QUERY:
        return query(c, (const BITMAPINFOHEADER *)a, (const BITMAPINFOHEADER *)b);
    case ICM_DECOMPRESS_GET_FORMAT:
        return get_format(c, (const BITMAPINFOHEADER *)a, (BITMAPINFOHEADER *)b);
    case ICM_DECOMPRESS_GET_PALETTE: {
        const BITMAPINFOHEADER *in = (const BITMAPINFOHEADER *)a;
        BITMAPINFOHEADER *out = (BITMAPINFOHEADER *)b;
        if (!in || !c->accepts(in))
            return ICERR_BADFORMAT;
        if (!out)
            return (LRESULT)(sizeof(BITMAPINFOHEADER) + 256 * 4);
        if (out->biBitCount != 8)
            return ICERR_UNSUPPORTED;
        out_palette(in, (RGBQUAD *)((u8 *)out + out->biSize), &out->biClrUsed);
        return ICERR_OK;
    }
    case ICM_DECOMPRESS_SET_PALETTE:
        return ICERR_UNSUPPORTED;
    case ICM_DECOMPRESS_BEGIN:
        return ci ? begin(ci, (const BITMAPINFOHEADER *)a, (const BITMAPINFOHEADER *)b) : ICERR_BADHANDLE;
    case ICM_DECOMPRESS: {
        const ICDECOMPRESS *d = (const ICDECOMPRESS *)a;
        if (!ci || !d)
            return ICERR_BADPARAM;
        return decompress(ci, d->lpbiInput, d->lpInput, d->lpbiOutput, d->lpOutput, d->dwFlags);
    }
    case ICM_DECOMPRESS_END: case ICM_DECOMPRESSEX_END:
        if (ci)
            ci->begun = 0;
        return ICERR_OK;
    /* the "Ex" forms, as long as they ask for the whole picture */
    case ICM_DECOMPRESSEX_QUERY: case ICM_DECOMPRESSEX_BEGIN: case ICM_DECOMPRESSEX: {
        const ICDECOMPRESSEX *d = (const ICDECOMPRESSEX *)a;
        if (!d || !d->lpbiSrc)
            return ICERR_BADPARAM;
        if (d->lpbiDst) {
            int w = d->lpbiSrc->biWidth, h = iabs(d->lpbiSrc->biHeight);
            if (d->xSrc || d->ySrc || (d->dxSrc && d->dxSrc != w) || (d->dySrc && d->dySrc != h) ||
                d->xDst || d->yDst || (d->dxDst && d->dxDst != w) || (d->dyDst && d->dyDst != h))
                return ICERR_BADFORMAT;
        }
        if (msg == ICM_DECOMPRESSEX_QUERY)
            return query(c, d->lpbiSrc, d->lpbiDst);
        if (!ci)
            return ICERR_BADHANDLE;
        if (msg == ICM_DECOMPRESSEX_BEGIN)
            return begin(ci, d->lpbiSrc, d->lpbiDst);
        return decompress(ci, d->lpbiSrc, d->lpSrc, d->lpbiDst, d->lpDst, d->dwFlags);
    }
    case ICM_COMPRESS_QUERY: case ICM_COMPRESS_BEGIN: case ICM_COMPRESS_GET_FORMAT:
    case ICM_COMPRESS: case ICM_DRAW_QUERY: case ICM_DRAW_BEGIN:
        return ICERR_UNSUPPORTED;
    case ICM_COMPRESS_END: case ICM_DRAW_END:
        return ICERR_OK;
    }
    return msg >= ICM_USER ? ICERR_UNSUPPORTED : 0;
}

#define PROC(n) static LRESULT CALLBACK n##_proc(DWORD_PTR id, HDRVR h, UINT m, LPARAM a, LPARAM b) \
    { return dispatch(&codec_##n, id, m, a, b); }
PROC(cvid)
PROC(msvc)
PROC(mrle)
PROC(iv32)

DRIVERPROC builtin_proc(const struct vcodec *c)
{
    return c == &codec_cvid ? cvid_proc : c == &codec_msvc ? msvc_proc : c == &codec_iv32 ? iv32_proc : mrle_proc;
}

/* Where the rows of the output are, other than its header says: the top or
 * the bottom one first, pitch bytes from one to the next. 0: h is not one of
 * our decompressors, which only write their output. */
int codec_rows(HIC h, int topdown, int pitch)
{
    struct ic *i = ic_get(h);
    if (!i || !i->id || i->mod)
        return 0;
    for (int k = 0; k < n_builtin_codecs; k++)
        if (i->proc == builtin_proc(builtin_codecs[k])) {
            struct vout *o = &((struct cinst *)i->id)->o;
            o->topdown = topdown;
            o->pitch = pitch;
            return 1;
        }
    return 0;
}
