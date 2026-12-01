/* AVITEST.EXE - Video for Windows checks for win98rw's AVIFIL32.DLL and
 * MSVFW32.DLL (stage DX-9): opening the AVI files in tests/video, file
 * and stream information, formats, reading audio across chunks, every
 * frame decoded by our Cinepak, Microsoft Video 1 and RLE decompressors
 * against FFmpeg's (tests/video/frames.h, scripts/mkvideo.sh), seeking
 * back to key frames, other output formats (8, 16, 32 bits per pixel),
 * the compression manager (ICInfo, ICOpen, ICLocate, ICGetInfo,
 * ICImageDecompress, ICGetDisplayFormat) and DrawDib into a DIB section
 * and onto the screen; then decoding speed in frames per second.
 *
 * Imports only AVIFIL32, MSVFW32, USER32, GDI32 and KERNEL32 and runs on
 * Windows 98 too, for comparison: there it writes AVITEST.LOG instead of
 * the debug console. "AVITEST /T" runs the checks and exits; without /T
 * the last video stays on the screen a little longer.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <vfw.h>
#include "video/frames.h"

void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *p++ = (char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

static int on_w98rw, test_mode;
static HANDLE logf = INVALID_HANDLE_VALUE;
static HWND win;

static void out(const char *s)
{
    DWORD w;
    if (on_w98rw)
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    if (logf != INVALID_HANDLE_VALUE)
        WriteFile(logf, s, (DWORD)lstrlenA(s), &w, NULL);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "AVITEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

static void finish(int code)
{
    if (logf != INVALID_HANDLE_VALUE)
        CloseHandle(logf);
    ExitProcess((UINT)code);
}

static int check_no;
#define CHECK(cond, ...) do { check_no++; if (!(cond)) fail_at(check_no, __LINE__, __VA_ARGS__); } while (0)

static void fail_at(int n, int line, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (line %d): %s", n, line, b);
    finish(n);
}

static unsigned crc_tab[256];
static unsigned crc32(const void *p, unsigned n)
{
    const unsigned char *b = p;
    unsigned c = 0xFFFFFFFFu;
    if (!crc_tab[1])
        for (unsigned i = 0; i < 256; i++) {
            unsigned v = i;
            for (int k = 0; k < 8; k++)
                v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            crc_tab[i] = v;
        }
    while (n--)
        c = crc_tab[(c ^ *b++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 200 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++)
        DispatchMessageA(&m);
}

static DWORD fcc(const char *s) { return mmioFOURCC(s[0], s[1], s[2], s[3]); }
static unsigned char *dib_bits(BITMAPINFOHEADER *b)
{
    DWORD n = b->biBitCount <= 8 ? (b->biClrUsed ? b->biClrUsed : 1u << b->biBitCount) : b->biCompression == BI_BITFIELDS ? 3 : 0;
    return (unsigned char *)b + b->biSize + n * 4;
}
static unsigned pitch(int w, int bpp) { return (unsigned)(((w * bpp + 31) / 32) * 4); }

/* the RGB of pixel (x, y) (y from the bottom) of a DIB */
static void rgb_at(BITMAPINFOHEADER *b, int x, int y, int *r, int *g, int *bl)
{
    unsigned char *p = dib_bits(b) + y * pitch(b->biWidth, b->biBitCount);
    if (b->biBitCount == 8) {
        RGBQUAD *q = (RGBQUAD *)((unsigned char *)b + b->biSize) + p[x];
        *r = q->rgbRed; *g = q->rgbGreen; *bl = q->rgbBlue;
    } else if (b->biBitCount == 16) {
        unsigned v = ((unsigned short *)p)[x];
        if (b->biCompression == BI_BITFIELDS) {
            *r = (int)(v >> 11) << 3; *g = (int)(v >> 5 & 63) << 2; *bl = (int)(v & 31) << 3;
        } else {
            *r = (int)(v >> 10 & 31) << 3; *g = (int)(v >> 5 & 31) << 3; *bl = (int)(v & 31) << 3;
        }
    } else {
        p += x * (b->biBitCount / 8);
        *bl = p[0]; *g = p[1]; *r = p[2];
    }
}

static int iabs(int v) { return v < 0 ? -v : v; }

/* the largest channel difference between two decoded frames */
static int frame_diff(BITMAPINFOHEADER *a, BITMAPINFOHEADER *b)
{
    int worst = 0;
    for (int y = 0; y < a->biHeight; y++)
        for (int x = 0; x < a->biWidth; x++) {
            int r1, g1, b1, r2, g2, b2;
            rgb_at(a, x, y, &r1, &g1, &b1);
            rgb_at(b, x, y, &r2, &g2, &b2);
            int d = iabs(r1 - r2);
            if (iabs(g1 - g2) > d) d = iabs(g1 - g2);
            if (iabs(b1 - b2) > d) d = iabs(b1 - b2);
            if (d > worst) worst = d;
        }
    return worst;
}

static unsigned frame_crc(BITMAPINFOHEADER *b)
{
    return crc32(dib_bits(b), pitch(b->biWidth, b->biBitCount) * (unsigned)b->biHeight);
}

static BITMAPINFOHEADER *copy_frame(BITMAPINFOHEADER *b)
{
    unsigned n = (unsigned)(dib_bits(b) - (unsigned char *)b) + pitch(b->biWidth, b->biBitCount) * (unsigned)b->biHeight;
    void *c = HeapAlloc(GetProcessHeap(), 0, n);
    memcpy(c, b, n);
    return c;
}

static void test_file(const struct vidcheck *v)
{
    PAVIFILE f;
    AVIFILEINFOA fi;
    AVISTREAMINFOA si;
    PAVISTREAM vs, as;
    CHECK(AVIFileOpenA(&f, v->file, OF_READ, NULL) == 0, "AVIFileOpen %s", v->file);
    CHECK(AVIFileInfoA(f, &fi, sizeof fi) == 0, "AVIFileInfo");
    CHECK(fi.dwStreams == 2 && fi.dwWidth == (DWORD)v->w && fi.dwHeight == (DWORD)v->h,
          "%s: %d streams, %dx%d", v->file, (int)fi.dwStreams, (int)fi.dwWidth, (int)fi.dwHeight);
    CHECK(fi.dwFlags & AVIFILEINFO_HASINDEX, "no index flag");
    CHECK(AVIFileGetStream(f, &vs, streamtypeVIDEO, 0) == 0, "no video stream");
    CHECK(AVIFileGetStream(f, &as, streamtypeAUDIO, 0) == 0, "no audio stream");
    PAVISTREAM none;
    CHECK(AVIFileGetStream(f, &none, streamtypeVIDEO, 1) == AVIERR_NODATA && !none, "a second video stream");
    AVIFileRelease(f);                          /* the streams keep the file open */

    CHECK(AVIStreamInfoA(vs, &si, sizeof si) == 0, "AVIStreamInfo");
    CHECK(si.fccType == streamtypeVIDEO && si.dwRate == 10 && si.dwScale == 1 && si.dwLength == v->frames,
          "video info: rate %d/%d, %d frames", (int)si.dwRate, (int)si.dwScale, (int)si.dwLength);
    CHECK(AVIStreamStart(vs) == 0 && AVIStreamLength(vs) == (LONG)v->frames, "start/length");
    CHECK(AVIStreamSampleToTime(vs, 3) == 300 && AVIStreamTimeToSample(vs, 350) == 3, "sample/time");
    LONG n = 0;
    CHECK(AVIStreamReadFormat(vs, 0, NULL, &n) == 0 && n >= (LONG)sizeof(BITMAPINFOHEADER), "format size %d", (int)n);
    BITMAPINFOHEADER bi[1 + 1024 / sizeof(BITMAPINFOHEADER) + 1];
    n = sizeof bi;
    CHECK(AVIStreamReadFormat(vs, 0, bi, &n) == 0 && bi->biWidth == v->w && bi->biHeight == v->h, "format");
    CHECK(AVIStreamFindSample(vs, 0, FIND_KEY | FIND_PREV) == 0, "key frame 0");
    CHECK(AVIStreamFindSample(vs, 1, FIND_KEY | FIND_NEXT) > 1 || AVIStreamFindSample(vs, 1, FIND_KEY | FIND_NEXT) == -1, "next key");

    /* every frame against FFmpeg's */
    PGETFRAME g = AVIStreamGetFrameOpen(vs, NULL);
    CHECK(g != NULL, "AVIStreamGetFrameOpen %s", v->file);
    BITMAPINFOHEADER *keep[16];
    for (unsigned k = 0; k < v->frames; k++) {
        BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, (LONG)k);
        CHECK(fr && fr->biBitCount == v->bpp && fr->biWidth == v->w && fr->biHeight == v->h, "%s frame %d", v->file, k);
        unsigned c = frame_crc(fr);
        CHECK(c == v->crc[k], "%s frame %d: crc %x, want %x", v->file, k, c, v->crc[k]);
        keep[k] = copy_frame(fr);
    }
    /* backwards: each frame decoded again from its key frame */
    for (int k = (int)v->frames - 1; k >= 0; k -= 3) {
        BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, k);
        CHECK(fr && frame_crc(fr) == v->crc[k], "%s frame %d after a seek back", v->file, k);
    }
    CHECK(AVIStreamGetFrame(g, (LONG)v->frames) == NULL, "a frame past the end");
    AVIStreamGetFrameClose(g);

    /* other output formats: the same picture within what the format holds */
    static const struct { int bpp, bitfields, tol; } fmts[] = { { 32, 0, 0 }, { 24, 0, 0 }, { 16, 0, 7 }, { 16, 1, 7 }, { 8, 0, 120 } };
    for (unsigned t = 0; t < sizeof fmts / sizeof *fmts; t++) {
        if (fmts[t].bpp == v->bpp && !fmts[t].bitfields)
            continue;
        if (v->bpp == 16 && fmts[t].bpp == 8)
            continue;                           /* Video 1 at 16 bits has no 8-bit output */
        struct { BITMAPINFOHEADER h; DWORD m[3]; } w;
        memset(&w, 0, sizeof w);
        w.h.biSize = sizeof w.h;
        w.h.biWidth = v->w;
        w.h.biHeight = v->h;
        w.h.biPlanes = 1;
        w.h.biBitCount = (WORD)fmts[t].bpp;
        if (fmts[t].bitfields) {
            w.h.biCompression = BI_BITFIELDS;
            w.m[0] = 0xF800; w.m[1] = 0x07E0; w.m[2] = 0x1F;
        }
        g = AVIStreamGetFrameOpen(vs, &w.h);
        CHECK(g != NULL, "%s: no %d-bit output", v->file, fmts[t].bpp);
        int worst = 0;
        for (unsigned k = 0; k < v->frames; k += 3) {
            BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, (LONG)k);
            CHECK(fr && fr->biBitCount == fmts[t].bpp, "%s: %d-bit frame %d", v->file, fmts[t].bpp, k);
            int d = frame_diff(fr, keep[k]);
            if (d > worst) worst = d;
        }
        /* 5-bit channels read back without their low bits: up to 7 apart */
        CHECK(worst <= fmts[t].tol + (v->bpp == 16 ? 7 : 0), "%s: %d-bit output differs by %d", v->file, fmts[t].bpp, worst);
        AVIStreamGetFrameClose(g);
    }

    /* audio: the whole stream in pieces that cross chunks, then at once */
    CHECK(AVIStreamInfoA(as, &si, sizeof si) == 0 && si.fccType == streamtypeAUDIO && si.dwSampleSize, "audio info");
    LONG len = AVIStreamLength(as), bytes, samples;
    CHECK(AVIStreamRead(as, 0, len, NULL, 0, &bytes, &samples) == 0 && (unsigned)bytes == v->audio_bytes && samples == len,
          "audio size %d, want %d", (int)bytes, (int)v->audio_bytes);
    unsigned char *a = HeapAlloc(GetProcessHeap(), 0, v->audio_bytes), *p = a;
    LONG step = si.dwSampleSize == 1 ? 333 : 1, total = 0;
    for (LONG at = 0; at < len;) {
        CHECK(AVIStreamRead(as, at, step, p, (LONG)(v->audio_bytes - (unsigned)(p - a)), &bytes, &samples) == 0 && samples > 0,
              "audio read at %d", (int)at);
        at += samples;
        p += bytes;
        total += bytes;
    }
    CHECK((unsigned)total == v->audio_bytes && crc32(a, v->audio_bytes) == v->audio_crc, "audio data");
    CHECK(AVIStreamRead(as, len, 1, a, (LONG)v->audio_bytes, &bytes, &samples) == 0 && !bytes && !samples, "audio past the end");
    HeapFree(GetProcessHeap(), 0, a);
    AVIStreamRelease(as);
    AVIStreamRelease(vs);
    for (unsigned k = 0; k < v->frames; k++)
        HeapFree(GetProcessHeap(), 0, keep[k]);
    note("%s: %d frames, %d-bit, audio %d bytes", v->file, (int)v->frames, v->bpp, (int)v->audio_bytes);
}

/* the compression manager directly */
static void test_icm(void)
{
    ICINFO ii;
    int found = 0;
    for (DWORD i = 0; ICInfo(ICTYPE_VIDEO, i, &ii); i++) {
        DWORD h = ii.fccHandler | 0x20202020u;
        if (h == fcc("cvid") || h == fcc("msvc") || h == fcc("mrle"))
            found++;
    }
    CHECK(found >= 3, "ICInfo lists %d of cvid, msvc, mrle", found);
    CHECK(ICInfo(ICTYPE_VIDEO, fcc("CVID"), &ii) && (ii.fccHandler | 0x20202020u) == fcc("cvid"), "ICInfo cvid");
    HIC h = ICOpen(ICTYPE_VIDEO, fcc("CVID"), ICMODE_DECOMPRESS);
    CHECK(h != NULL, "ICOpen CVID");
    memset(&ii, 0, sizeof ii);
    CHECK(ICGetInfo(h, &ii, sizeof ii) == sizeof ii && ii.szDescription[0], "ICGetInfo");
    ICClose(h);
    CHECK(ICOpen(ICTYPE_VIDEO, fcc("zzzz"), ICMODE_DECOMPRESS) == NULL, "ICOpen of a codec that is not there");

    /* frame 0 of CVID.AVI through ICLocate + ICImageDecompress */
    PAVISTREAM s;
    CHECK(AVIStreamOpenFromFileA(&s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL) == 0, "AVIStreamOpenFromFile");
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    LONG n = sizeof in;
    AVIStreamReadFormat(s, 0, &in, &n);
    LONG bytes, samples;
    AVIStreamRead(s, 0, 1, NULL, 0, &bytes, &samples);
    void *data = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)bytes);
    CHECK(AVIStreamRead(s, 0, 1, data, bytes, &bytes, &samples) == 0 && samples == 1, "read frame 0");
    in.h.biSizeImage = (DWORD)bytes;
    h = ICLocate(ICTYPE_VIDEO, 0, &in.h, NULL, ICMODE_DECOMPRESS);
    CHECK(h != NULL, "ICLocate for Cinepak");
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } o;
    memset(&o, 0, sizeof o);
    CHECK(ICGetDisplayFormat(h, &in.h, &o.h, 24, 0, 0) == h && o.h.biBitCount == 24, "ICGetDisplayFormat 24");
    HANDLE dib = ICImageDecompress(h, 0, (BITMAPINFO *)&in, data, (BITMAPINFO *)&o);
    CHECK(dib != NULL, "ICImageDecompress");
    BITMAPINFOHEADER *b = GlobalLock(dib);
    CHECK(frame_crc(b) == vidchecks[0].crc[0], "ICImageDecompress frame 0");
    GlobalUnlock(dib);
    GlobalFree(dib);
    ICClose(h);
    HeapFree(GetProcessHeap(), 0, data);
    AVIStreamRelease(s);
}

/* DrawDib into a 32-bit DIB section, then onto the window */
static void test_drawdib(void)
{
    PAVISTREAM s;
    CHECK(AVIStreamOpenFromFileA(&s, "RLE.AVI", streamtypeVIDEO, 0, OF_READ, NULL) == 0, "open RLE.AVI");
    PGETFRAME g = AVIStreamGetFrameOpen(s, NULL);
    BITMAPINFOHEADER *ref = copy_frame(AVIStreamGetFrame(g, 4));
    AVIStreamGetFrameClose(g);
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    LONG n = sizeof in, bytes, samples;
    AVIStreamReadFormat(s, 0, &in, &n);
    HDRAWDIB dd = DrawDibOpen();
    CHECK(dd != NULL, "DrawDibOpen");
    BITMAPINFO bi32;
    memset(&bi32, 0, sizeof bi32);
    bi32.bmiHeader.biSize = sizeof bi32.bmiHeader;
    bi32.bmiHeader.biWidth = in.h.biWidth;
    bi32.bmiHeader.biHeight = in.h.biHeight;
    bi32.bmiHeader.biPlanes = 1;
    bi32.bmiHeader.biBitCount = 32;
    void *bits;
    HDC mem = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(mem, &bi32, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(mem, bm);
    CHECK(DrawDibBegin(dd, mem, in.h.biWidth, in.h.biHeight, &in.h, in.h.biWidth, in.h.biHeight, 0), "DrawDibBegin");
    void *buf = HeapAlloc(GetProcessHeap(), 0, 65536);
    for (LONG k = 0; k <= 4; k++) {
        CHECK(AVIStreamRead(s, k, 1, buf, 65536, &bytes, &samples) == 0, "read frame %d", (int)k);
        in.h.biSizeImage = (DWORD)bytes;
        CHECK(DrawDibDraw(dd, mem, 0, 0, -1, -1, &in.h, buf, 0, 0, -1, -1, k ? DDF_NOTKEYFRAME : 0), "DrawDibDraw %d", (int)k);
    }
    GdiFlush();
    int worst = 0;
    for (int y = 0; y < in.h.biHeight; y++)
        for (int x = 0; x < in.h.biWidth; x++) {
            int r, gg, b;
            rgb_at(ref, x, y, &r, &gg, &b);
            unsigned px = ((unsigned *)bits)[y * in.h.biWidth + x];
            int d = iabs((int)(px >> 16 & 255) - r);
            if (iabs((int)(px >> 8 & 255) - gg) > d) d = iabs((int)(px >> 8 & 255) - gg);
            if (iabs((int)(px & 255) - b) > d) d = iabs((int)(px & 255) - b);
            if (d > worst) worst = d;
        }
    CHECK(worst <= 8, "DrawDib into a DIB section differs by %d", worst);
    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
    /* onto the window, stretched to twice the size */
    HDC dc = GetDC(win);
    DrawDibRealize(dd, dc, FALSE);
    CHECK(DrawDibDraw(dd, dc, 10, 10, in.h.biWidth * 2, in.h.biHeight * 2, &in.h, NULL, 0, 0, -1, -1, DDF_UPDATE), "DrawDib update");
    ReleaseDC(win, dc);
    DrawDibClose(dd);
    HeapFree(GetProcessHeap(), 0, buf);
    HeapFree(GetProcessHeap(), 0, ref);
    AVIStreamRelease(s);
}

/* all frames of CVID.AVI into the window, as a player would */
static void play_speed(void)
{
    PAVISTREAM s;
    if (AVIStreamOpenFromFileA(&s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL))
        return;
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    LONG n = sizeof in, bytes, samples;
    AVIStreamReadFormat(s, 0, &in, &n);
    HDRAWDIB dd = DrawDibOpen();
    HDC dc = GetDC(win);
    void *buf = HeapAlloc(GetProcessHeap(), 0, 65536);
    DWORD t0 = GetTickCount(), frames = 0;
    for (int round = 0; round < 4; round++)
        for (LONG k = 0; k < AVIStreamLength(s); k++, frames++) {
            AVIStreamRead(s, k, 1, buf, 65536, &bytes, &samples);
            in.h.biSizeImage = (DWORD)bytes;
            DrawDibDraw(dd, dc, 200, 10, -1, -1, &in.h, buf, 0, 0, -1, -1,
                        AVIStreamIsKeyFrame(s, k) ? 0 : DDF_NOTKEYFRAME);
        }
    DWORD ms = GetTickCount() - t0;
    note("speed: Cinepak 160x120 decoded and drawn: %d frames/s", ms ? (int)(frames * 1000 / ms) : 9999);
    ReleaseDC(win, dc);
    DrawDibClose(dd);
    HeapFree(GetProcessHeap(), 0, buf);
    AVIStreamRelease(s);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] == 'T' || p[1] == 't'))
            test_mode = 1;
    on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
    if (!on_w98rw)
        logf = CreateFileA("AVITEST.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)GetStockObject(GRAY_BRUSH);
    wc.lpszClassName = "AVITEST";
    RegisterClassA(&wc);
    win = CreateWindowA("AVITEST", "AVITEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 400, 300, NULL, NULL, wc.hInstance, NULL);
    pump();
    AVIFileInit();
    for (unsigned i = 0; i < sizeof vidchecks / sizeof *vidchecks; i++)
        test_file(&vidchecks[i]);
    test_icm();
    test_drawdib();
    pump();
    play_speed();
    pump();
    AVIFileExit();
    if (!test_mode)
        Sleep(3000);
    DestroyWindow(win);
    note("PASS");
    finish(0);
}
