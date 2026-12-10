/* The installable compression manager (ICM) of Video for Windows, as the
 * Video for Windows SDK and DDK document it: finding, opening and talking
 * to video compressors and decompressors.
 *
 * A compressor is a driver: a DriverProc answering DRV_* and ICM_*
 * messages. Ours are built in (codec.c); others are DLLs named in the
 * [drivers32] section of SYSTEM.INI ("vidc.iv41=ir41_32.dll"), or
 * functions and drivers a program installs with ICInstall. ICOpen looks
 * in that order: installed by the program, built in, SYSTEM.INI.
 * Our choices: our built-in decompressors stand in for Windows' own
 * ICCVID.DLL, MSVIDC32.DLL, MSRLE32.DLL and IR32_32.DLL, so SYSTEM.INI
 * entries for cvid, msvc, mrle, iv31 and iv32 are not loaded;
 * VideoForWindowsVersion returns 040003B6h; compressor dialogs
 * (ICCompressorChoose) report a cancel.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

static CRITICAL_SECTION lock;
static struct ic *open_list;

struct installed {
    DWORD type, handler;
    DRIVERPROC proc;             /* ICINSTALL_FUNCTION */
    char driver[64];             /* ICINSTALL_DRIVER */
    struct installed *next;
};
static struct installed *installs;

/* handlers our built-in decompressors also answer to */
static const struct { DWORD fcc; const struct vcodec *c; } aliases[] = {
    { FCC('c', 'v', 'i', 'd'), &codec_cvid },
    { FCC('m', 's', 'v', 'c'), &codec_msvc }, { FCC('c', 'r', 'a', 'm'), &codec_msvc }, { FCC('w', 'h', 'a', 'm'), &codec_msvc },
    { FCC('m', 'r', 'l', 'e'), &codec_mrle }, { FCC('r', 'l', 'e', ' '), &codec_mrle },
    { BI_RLE8, &codec_mrle }, { BI_RLE4, &codec_mrle },
    { FCC('i', 'v', '3', '2'), &codec_iv32 }, { FCC('i', 'v', '3', '1'), &codec_iv32 },
};

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        InitializeCriticalSection(&lock);
    return TRUE;
}

static DWORD vtype(DWORD t)
{
    t = fcc_lower(t);
    return t == FCC_VIDS ? FCC_VIDC : t;
}

struct ic *ic_get(HIC h)
{
    struct ic *ic;
    EnterCriticalSection(&lock);
    for (ic = open_list; ic && ic != (struct ic *)h; ic = ic->next)
        ;
    LeaveCriticalSection(&lock);
    return ic;
}

static const struct vcodec *builtin(DWORD handler)
{
    handler = fcc_lower(handler);
    for (unsigned i = 0; i < sizeof aliases / sizeof *aliases; i++)
        if (aliases[i].fcc == handler)
            return aliases[i].c;
    return NULL;
}

static void fcc_str(DWORD f, char *s)
{
    for (int i = 0; i < 4; i++)
        s[i] = (char)(f >> (8 * i));
    s[4] = 0;
}

/* the DLL SYSTEM.INI names for type.handler, or 0 */
static int ini_driver(DWORD type, DWORD handler, char *dll, unsigned n)
{
    char key[16];
    fcc_str(type, key);
    key[4] = '.';
    fcc_str(handler, key + 5);
    for (int i = 8; i > 5 && key[i] == ' '; i--)    /* "vidc.rle " is written "vidc.rle" */
        key[i] = 0;
    return GetPrivateProfileStringA("drivers32", key, "", dll, n, "system.ini") > 0;
}

static HIC ic_start(DWORD type, DWORD handler, UINT mode, DRIVERPROC proc, HMODULE mod)
{
    struct ic *ic = mem_alloc(sizeof *ic);
    if (!ic)
        return NULL;
    ic->magic = IC_MAGIC;
    ic->type = type;
    ic->handler = handler;
    ic->proc = proc;
    ic->mod = mod;
    ICOPEN op;
    memset(&op, 0, sizeof op);
    op.dwSize = sizeof op;
    op.fccType = type;
    op.fccHandler = handler;
    op.dwVersion = ICVERSION;
    op.dwFlags = mode;
    proc(0, (HDRVR)ic, DRV_LOAD, 0, 0);
    proc(0, (HDRVR)ic, DRV_ENABLE, 0, 0);
    ic->id = (DWORD_PTR)proc(0, (HDRVR)ic, DRV_OPEN, 0, (LPARAM)&op);
    if (!ic->id) {
        proc(0, (HDRVR)ic, DRV_DISABLE, 0, 0);
        proc(0, (HDRVR)ic, DRV_FREE, 0, 0);
        ic->magic = 0;
        mem_free(ic);
        return NULL;
    }
    EnterCriticalSection(&lock);
    ic->next = open_list;
    open_list = ic;
    LeaveCriticalSection(&lock);
    return (HIC)ic;
}

static HIC open_dll(DWORD type, DWORD handler, UINT mode, const char *dll)
{
    HMODULE m = LoadLibraryA(dll);
    if (!m)
        return NULL;
    DRIVERPROC p = (DRIVERPROC)(void *)GetProcAddress(m, "DriverProc");
    HIC h = p ? ic_start(type, handler, mode, p, m) : NULL;
    if (!h)
        FreeLibrary(m);
    return h;
}

EXPORT HIC WINAPI ICOpen(DWORD type, DWORD handler, UINT mode)
{
    type = vtype(type);
    DWORD hl = fcc_lower(handler);
    EnterCriticalSection(&lock);
    for (struct installed *i = installs; i; i = i->next)
        if (i->type == type && fcc_lower(i->handler) == hl) {
            DRIVERPROC p = i->proc;
            char dll[64];
            memcpy(dll, i->driver, sizeof dll);
            LeaveCriticalSection(&lock);
            return p ? ic_start(type, handler, mode, p, NULL) : open_dll(type, handler, mode, dll);
        }
    LeaveCriticalSection(&lock);
    if (type == FCC_VIDC) {
        const struct vcodec *c = builtin(handler);
        if (c)
            return ic_start(type, c->fcc, mode, builtin_proc(c), NULL);
    }
    char dll[128];
    if (ini_driver(type, handler, dll, sizeof dll))
        return open_dll(type, handler, mode, dll);
    return NULL;
}

EXPORT HIC WINAPI ICOpenFunction(DWORD type, DWORD handler, UINT mode, FARPROC fn)
{
    return fn ? ic_start(vtype(type), handler, mode, (DRIVERPROC)(void *)fn, NULL) : NULL;
}

EXPORT LRESULT WINAPI ICClose(HIC h)
{
    struct ic *ic = ic_get(h);
    if (!ic)
        return ICERR_BADHANDLE;
    EnterCriticalSection(&lock);
    for (struct ic **p = &open_list; *p; p = &(*p)->next)
        if (*p == ic) {
            *p = ic->next;
            break;
        }
    LeaveCriticalSection(&lock);
    ic->proc(ic->id, (HDRVR)ic, DRV_CLOSE, 0, 0);
    ic->proc(0, (HDRVR)ic, DRV_DISABLE, 0, 0);
    ic->proc(0, (HDRVR)ic, DRV_FREE, 0, 0);
    if (ic->mod)
        FreeLibrary(ic->mod);
    ic->magic = 0;
    mem_free(ic);
    return ICERR_OK;
}

EXPORT LRESULT WINAPI ICSendMessage(HIC h, UINT msg, DWORD_PTR a, DWORD_PTR b)
{
    struct ic *ic = ic_get(h);
    return ic ? ic->proc(ic->id, (HDRVR)ic, msg, (LPARAM)a, (LPARAM)b) : ICERR_BADHANDLE;
}

static void wcopy(WCHAR *d, const char *s, int n)
{
    int i = 0;
    for (; s[i] && i < n - 1; i++)
        d[i] = (WCHAR)(u8)s[i];
    d[i] = 0;
}

/* the index-th compressor of a type (type 0: any type): installed by the
 * program, built in, then the "vidc.xxxx" and other entries of SYSTEM.INI */
static BOOL nth(DWORD type, DWORD index, ICINFO *ii)
{
    DWORD n = 0;
    memset(ii, 0, sizeof *ii);
    ii->dwSize = sizeof *ii;
    ii->dwVersionICM = ICVERSION;
    EnterCriticalSection(&lock);
    for (struct installed *i = installs; i; i = i->next)
        if ((!type || i->type == type) && n++ == index) {
            ii->fccType = i->type;
            ii->fccHandler = i->handler;
            wcopy(ii->szDriver, i->driver, 128);
            LeaveCriticalSection(&lock);
            return TRUE;
        }
    LeaveCriticalSection(&lock);
    if (!type || type == FCC_VIDC)
        for (int i = 0; i < n_builtin_codecs; i++)
            if (n++ == index) {
                HIC h = ICOpen(FCC_VIDC, builtin_codecs[i]->fcc, ICMODE_QUERY);
                ICSendMessage(h, ICM_GETINFO, (DWORD_PTR)ii, sizeof *ii);
                ICClose(h);
                return TRUE;
            }
    static char keys[2048];
    char *k = keys;
    DWORD got = GetPrivateProfileStringA("drivers32", NULL, "", keys, sizeof keys, "system.ini");
    for (; got && *k; k += strlen(k) + 1) {
        if (strlen(k) < 6 || k[4] != '.')
            continue;
        DWORD t = 0, hd = 0;
        for (int i = 0; i < 4; i++)
            t |= (DWORD)(u8)k[i] << (8 * i);
        for (int i = 0; i < 4; i++)
            hd |= (DWORD)(u8)(k[5 + i] ? k[5 + i] : ' ') << (8 * i);
        t = fcc_lower(t);
        if (t == FCC('w', 'a', 'v', 'e') || t == FCC('m', 'i', 'd', 'i') || t == FCC('m', 's', 'a', 'c') ||
            t == FCC('a', 'u', 'x', 0) || t == FCC('m', 'i', 'x', 'e'))
            continue;                            /* WINMM's and ACM's drivers */
        if ((type && t != type) || (t == FCC_VIDC && builtin(hd)))
            continue;
        if (n++ == index) {
            char dll[128];
            ii->fccType = t;
            ii->fccHandler = hd;
            if (GetPrivateProfileStringA("drivers32", k, "", dll, sizeof dll, "system.ini"))
                wcopy(ii->szDriver, dll, 128);
            return TRUE;
        }
        if (k[strlen(k) + 1] == 0)
            break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI ICInfo(DWORD type, DWORD handler, ICINFO *ii)
{
    if (!ii)
        return FALSE;
    type = type ? vtype(type) : 0;
    if (handler < 256)
        return nth(type, handler, ii);
    ICINFO t;
    for (DWORD i = 0; nth(type, i, &t); i++)
        if (fcc_lower(t.fccHandler) == fcc_lower(handler) ||
            (t.fccType == FCC_VIDC && builtin(handler) && builtin(handler)->fcc == t.fccHandler)) {
            *ii = t;
            return TRUE;
        }
    return FALSE;
}

EXPORT LRESULT WINAPI ICGetInfo(HIC h, ICINFO *ii, DWORD cb)
{
    struct ic *ic = ic_get(h);
    if (!ic || !ii || cb < sizeof(DWORD) * 4)
        return 0;
    memset(ii, 0, cb);
    ii->dwSize = cb;
    ii->fccType = ic->type;
    ii->fccHandler = ic->handler;
    return ICSendMessage(h, ICM_GETINFO, (DWORD_PTR)ii, cb);
}

EXPORT BOOL WINAPI ICInstall(DWORD type, DWORD handler, LPARAM p, LPSTR desc, UINT flags)
{
    struct installed *i = mem_alloc(sizeof *i);
    if (!i)
        return FALSE;
    i->type = vtype(type);
    i->handler = handler;
    if ((flags & 0xF) == ICINSTALL_FUNCTION)
        i->proc = (DRIVERPROC)(void *)p;
    else if (p)
        strncpy_(i->driver, (const char *)p, sizeof i->driver);
    if (!i->proc && !i->driver[0]) {
        mem_free(i);
        return FALSE;
    }
    EnterCriticalSection(&lock);
    i->next = installs;
    installs = i;
    LeaveCriticalSection(&lock);
    return TRUE;
}

EXPORT BOOL WINAPI ICRemove(DWORD type, DWORD handler, UINT flags)
{
    BOOL ok = FALSE;
    type = vtype(type);
    EnterCriticalSection(&lock);
    for (struct installed **p = &installs; *p; p = &(*p)->next)
        if ((*p)->type == type && fcc_lower((*p)->handler) == fcc_lower(handler)) {
            struct installed *i = *p;
            *p = i->next;
            mem_free(i);
            ok = TRUE;
            break;
        }
    LeaveCriticalSection(&lock);
    return ok;
}

static UINT query_msg(WORD flags)
{
    switch (flags & 0xF) {
    case ICMODE_COMPRESS: return ICM_COMPRESS_QUERY;
    case ICMODE_DRAW: return ICM_DRAW_QUERY;
    default: return ICM_DECOMPRESS_QUERY;
    }
}

static HIC try_open(DWORD type, DWORD handler, LPBITMAPINFOHEADER in, LPBITMAPINFOHEADER out, WORD flags)
{
    HIC h = ICOpen(type, handler, flags);
    if (h && ICSendMessage(h, query_msg(flags), (DWORD_PTR)in, (DWORD_PTR)out) != ICERR_OK) {
        ICClose(h);
        h = NULL;
    }
    return h;
}

EXPORT HIC WINAPI ICLocate(DWORD type, DWORD handler, LPBITMAPINFOHEADER in, LPBITMAPINFOHEADER out, WORD flags)
{
    HIC h;
    type = vtype(type);
    if (handler && (h = try_open(type, handler, in, out, flags)))
        return h;
    if (in && in->biCompression > BI_BITFIELDS && (h = try_open(type, in->biCompression, in, out, flags)))
        return h;
    if (in && (in->biCompression == BI_RLE8 || in->biCompression == BI_RLE4) &&
        (h = try_open(type, in->biCompression, in, out, flags)))
        return h;
    ICINFO ii;
    for (DWORD i = 0; nth(type, i, &ii); i++)
        if ((h = try_open(type, ii.fccHandler, in, out, flags)))
            return h;
    return NULL;
}

EXPORT DWORD WINAPIV ICDecompress(HIC h, DWORD flags, LPBITMAPINFOHEADER fmt, LPVOID data, LPBITMAPINFOHEADER bi, LPVOID bits)
{
    ICDECOMPRESS d;
    memset(&d, 0, sizeof d);
    d.dwFlags = flags;
    d.lpbiInput = fmt;
    d.lpInput = data;
    d.lpbiOutput = bi;
    d.lpOutput = bits;
    return (DWORD)ICSendMessage(h, ICM_DECOMPRESS, (DWORD_PTR)&d, sizeof d);
}

EXPORT DWORD WINAPIV ICCompress(HIC h, DWORD flags, LPBITMAPINFOHEADER outfmt, LPVOID out, LPBITMAPINFOHEADER infmt,
                                LPVOID in, LPDWORD ckid, LPDWORD outflags, LONG frame, DWORD size, DWORD quality,
                                LPBITMAPINFOHEADER prevfmt, LPVOID prev)
{
    ICCOMPRESS c;
    memset(&c, 0, sizeof c);
    c.dwFlags = flags;
    c.lpbiOutput = outfmt;
    c.lpOutput = out;
    c.lpbiInput = infmt;
    c.lpInput = in;
    c.lpckid = ckid;
    c.lpdwFlags = outflags;
    c.lFrameNum = frame;
    c.dwFrameSize = size;
    c.dwQuality = quality;
    c.lpbiPrev = prevfmt;
    c.lpPrev = prev;
    return (DWORD)ICSendMessage(h, ICM_COMPRESS, (DWORD_PTR)&c, sizeof c);
}

EXPORT DWORD WINAPIV ICDrawBegin(HIC h, DWORD flags, HPALETTE pal, HWND w, HDC dc, int xd, int yd, int dxd, int dyd,
                                 LPBITMAPINFOHEADER bi, int xs, int ys, int dxs, int dys, DWORD rate, DWORD scale)
{
    ICDRAWBEGIN d;
    memset(&d, 0, sizeof d);
    d.dwFlags = flags; d.hpal = pal; d.hwnd = w; d.hdc = dc;
    d.xDst = xd; d.yDst = yd; d.dxDst = dxd; d.dyDst = dyd;
    d.lpbi = bi; d.xSrc = xs; d.ySrc = ys; d.dxSrc = dxs; d.dySrc = dys;
    d.dwRate = rate; d.dwScale = scale;
    return (DWORD)ICSendMessage(h, ICM_DRAW_BEGIN, (DWORD_PTR)&d, sizeof d);
}

EXPORT DWORD WINAPIV ICDraw(HIC h, DWORD flags, LPVOID fmt, LPVOID data, DWORD n, LONG t)
{
    ICDRAW d;
    d.dwFlags = flags; d.lpFormat = fmt; d.lpData = data; d.cbData = n; d.lTime = t;
    return (DWORD)ICSendMessage(h, ICM_DRAW, (DWORD_PTR)&d, sizeof d);
}

static int screen_bpp(void)
{
    HDC dc = GetDC(NULL);
    int b = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
    return b;
}

EXPORT HIC WINAPI ICGetDisplayFormat(HIC h, LPBITMAPINFOHEADER in, LPBITMAPINFOHEADER out, int depth, int dx, int dy)
{
    if (!in || !out)
        return NULL;
    int opened = 0;
    if (!h) {
        if (!(h = ICLocate(FCC_VIDC, 0, in, NULL, ICMODE_DECOMPRESS)))
            return NULL;
        opened = 1;
    }
    if (depth <= 0)
        depth = screen_bpp();
    static const int tries[] = { 0, 16, 24, 32, 8 };
    for (unsigned t = 0; t < sizeof tries / sizeof *tries; t++) {
        int b = t ? tries[t] : depth;
        if (b != 8 && b != 16 && b != 24 && b != 32)
            continue;
        memset(out, 0, sizeof *out);
        out->biSize = sizeof *out;
        out->biWidth = in->biWidth;
        out->biHeight = in->biHeight < 0 ? -in->biHeight : in->biHeight;
        out->biPlanes = 1;
        out->biBitCount = (WORD)b;
        out->biCompression = BI_RGB;
        out->biSizeImage = (DWORD)(((out->biWidth * b + 31) / 32) * 4 * out->biHeight);
        if (b == 8) {
            if (ICSendMessage(h, ICM_DECOMPRESS_GET_PALETTE, (DWORD_PTR)in, (DWORD_PTR)out) != ICERR_OK) {
                /* the decompressor's own 8-bit format, palette and all */
                if (ICSendMessage(h, ICM_DECOMPRESS_GET_FORMAT, (DWORD_PTR)in, (DWORD_PTR)out) != ICERR_OK ||
                    out->biBitCount != 8)
                    continue;
            }
            if (!out->biClrUsed)
                out->biClrUsed = 256;
        }
        if (ICSendMessage(h, ICM_DECOMPRESS_QUERY, (DWORD_PTR)in, (DWORD_PTR)out) == ICERR_OK)
            return h;
    }
    if (opened)
        ICClose(h);
    (void)dx; (void)dy;
    return NULL;
}

EXPORT HANDLE WINAPI ICImageDecompress(HIC h, UINT flags, LPBITMAPINFO in, LPVOID bits, LPBITMAPINFO outfmt)
{
    if (!in || !bits)
        return NULL;
    int opened = 0;
    if (!h) {
        if (!(h = ICLocate(FCC_VIDC, 0, &in->bmiHeader, outfmt ? &outfmt->bmiHeader : NULL, ICMODE_DECOMPRESS)))
            return NULL;
        opened = 1;
    }
    HANDLE r = NULL;
    BITMAPINFOHEADER *fmt = NULL;
    LONG need = outfmt ? (LONG)(outfmt->bmiHeader.biSize + 256 * 4)
                       : ICDecompressGetFormat(h, &in->bmiHeader, NULL);
    if (need > 0 && (fmt = mem_alloc((unsigned)need + 12))) {
        if (outfmt)
            memcpy(fmt, outfmt, outfmt->bmiHeader.biSize + (outfmt->bmiHeader.biBitCount <= 8 ? 256 * 4 : 12));
        else if (ICDecompressGetFormat(h, &in->bmiHeader, fmt) != ICERR_OK)
            goto out;
        DWORD pal = fmt->biBitCount <= 8 ? (fmt->biClrUsed ? fmt->biClrUsed : 1u << fmt->biBitCount) * 4
                  : fmt->biCompression == BI_BITFIELDS ? 12 : 0;
        DWORD img = (DWORD)(((fmt->biWidth * fmt->biBitCount + 31) / 32) * 4) *
                    (DWORD)(fmt->biHeight < 0 ? -fmt->biHeight : fmt->biHeight);
        fmt->biSizeImage = img;
        r = GlobalAlloc(GHND, fmt->biSize + pal + img);
        u8 *p = r ? GlobalLock(r) : NULL;
        if (p) {
            memcpy(p, fmt, fmt->biSize + pal);
            if (ICDecompressBegin(h, &in->bmiHeader, (BITMAPINFOHEADER *)p) != ICERR_OK ||
                ICDecompress(h, 0, &in->bmiHeader, bits, (BITMAPINFOHEADER *)p, p + fmt->biSize + pal) != ICERR_OK) {
                GlobalUnlock(r);
                GlobalFree(r);
                r = NULL;
            } else {
                ICDecompressEnd(h);
                GlobalUnlock(r);
            }
        }
    }
out:
    mem_free(fmt);
    if (opened)
        ICClose(h);
    (void)flags;
    return r;
}

EXPORT HANDLE WINAPI ICImageCompress(HIC h, UINT f, LPBITMAPINFO in, LPVOID bits, LPBITMAPINFO out, LONG q, LONG *size)
{
    return NULL;
}

EXPORT BOOL WINAPI ICCompressorChoose(HWND w, UINT f, LPVOID in, LPVOID data, PCOMPVARS pc, LPSTR title)
{
    return FALSE;
}
EXPORT void WINAPI ICCompressorFree(PCOMPVARS pc) {}
EXPORT BOOL WINAPI ICSeqCompressFrameStart(PCOMPVARS pc, LPBITMAPINFO in) { return FALSE; }
EXPORT void WINAPI ICSeqCompressFrameEnd(PCOMPVARS pc) {}
EXPORT LPVOID WINAPI ICSeqCompressFrame(PCOMPVARS pc, UINT f, LPVOID bits, BOOL *key, LONG *size) { return NULL; }
EXPORT DWORD WINAPI VideoForWindowsVersion(void) { return 0x040003B6; }
EXPORT LONG WINAPI InitVFW(void) { return 0; }
EXPORT LONG WINAPI TermVFW(void) { return 0; }
/* the file dialogs without the preview pane; COMDLG32 is loaded only
 * when they are used */
static BOOL file_dialog(const char *fn, void *o)
{
    HMODULE m = LoadLibraryA("COMDLG32.DLL");
    BOOL (WINAPI *f)(void *) = m ? (BOOL (WINAPI *)(void *))(void *)GetProcAddress(m, fn) : NULL;
    return f ? f(o) : FALSE;
}
EXPORT BOOL WINAPI GetOpenFileNamePreviewA(LPOPENFILENAMEA o) { return file_dialog("GetOpenFileNameA", o); }
EXPORT BOOL WINAPI GetOpenFileNamePreviewW(LPOPENFILENAMEW o) { return file_dialog("GetOpenFileNameW", o); }
EXPORT BOOL WINAPI GetSaveFileNamePreviewA(LPOPENFILENAMEA o) { return file_dialog("GetSaveFileNameA", o); }
EXPORT BOOL WINAPI GetSaveFileNamePreviewW(LPOPENFILENAMEW o) { return file_dialog("GetSaveFileNameW", o); }
