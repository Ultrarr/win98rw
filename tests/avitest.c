/* AVITEST.EXE - Video for Windows checks for win98rw's AVIFIL32.DLL and
 * MSVFW32.DLL (stage DX-9): opening the AVI files in tests/video, file
 * and stream information, formats, reading audio across chunks, every
 * frame decoded by our Cinepak, Microsoft Video 1 and RLE decompressors
 * against FFmpeg's (tests/video/frames.h, scripts/mkvideo.sh), seeking
 * back to key frames, other output formats (8, 16, 32 bits per pixel),
 * the compression manager (ICInfo, ICOpen, ICLocate, ICGetInfo,
 * ICImageDecompress, ICGetDisplayFormat) and DrawDib into a DIB section
 * and onto the screen in its own size, at each depth, beside a drawing in
 * memory, under another window and over a change of the display mode;
 * MSACM32: drivers, formats, and each file's sound
 * converted to 16-bit PCM against FFmpeg's decoding (IMA ADPCM, MS ADPCM,
 * 8-bit PCM), in pieces as a player feeds it, and PCM rate and channel
 * conversion; the wave mapper (waveOut on WAVE_MAPPER and PlaySound with
 * the ADPCM sound of CVID.AVI and MSVC.AVI); MCI "avivideo" (MCIAVI32 through WINMM): status, the
 * picture after a play, positions, notifications, a play full screen and
 * one through mciSendCommand (their sound is checked from QEMU's
 * recording); MPEG-1 through MPGFILE.DLL (frames and sound against
 * FFmpeg's, an MCI play), MP3 files the same way and MP3 sound in a WAV
 * file through AVIFIL32 and MSACM32; MCIWnd with RLE.AVI; then decoding
 * speed in frames per second.
 *
 * Imports only AVIFIL32, MSVFW32, MSACM32, WINMM, USER32, GDI32 and KERNEL32 and runs on
 * Windows 98 too, for comparison: there it writes AVITEST.LOG instead of
 * the debug console. "AVITEST /T" runs the checks and exits; without /T
 * the last video stays on the screen a little longer. /AVI omits MPEG
 * and the registration of MPGFILE.DLL on a reference system. /S runs only
 * the drawing onto the screen (at the desktop's own depths of a chip that
 * our driver accelerates: DrawDib's picture in video memory).
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <vfw.h>
#include <mmreg.h>
#include <msacm.h>
#include <digitalv.h>
#include "video/frames.h"
#include "video/iv32.h"
#define TEST "AVITEST"
static char home[MAX_PATH];             /* the directory we started in */
#define TEST_CLEANUP if (home[0]) SetCurrentDirectoryA(home)
#include "lib/test.h"
#include "lib/crc.h"

static HWND win;
static HDC dib_dc(void **bits, HBITMAP *bm);
static MCIERROR mci(const char *fmt, ...);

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

/* MSACM32: the file's sound to 16-bit PCM, fed in pieces of 1500 bytes as
 * a player would, leftovers carried to the next piece */
typedef union { WAVEFORMATEX w; unsigned char b[128]; } wfx_t;
static void test_acm(const struct vidcheck *v)
{
    PAVISTREAM as;
    CHECK(AVIStreamOpenFromFileA(&as, v->file, streamtypeAUDIO, 0, OF_READ, NULL) == 0, "%s: audio stream", v->file);
    wfx_t src, dst;
    LONG n = sizeof src, bytes, samples;
    CHECK(AVIStreamReadFormat(as, 0, &src, &n) == 0, "%s: audio format", v->file);
    unsigned char *in = HeapAlloc(GetProcessHeap(), 0, v->audio_bytes);
    CHECK(AVIStreamRead(as, 0, AVIStreamLength(as), in, (LONG)v->audio_bytes, &bytes, &samples) == 0 &&
          (unsigned)bytes == v->audio_bytes, "%s: audio read", v->file);
    AVIStreamRelease(as);

    memset(&dst, 0, sizeof dst);
    dst.w.wBitsPerSample = 16;
    CHECK(acmFormatSuggest(NULL, &src.w, &dst.w, sizeof dst, ACM_FORMATSUGGESTF_WBITSPERSAMPLE) == 0 &&
          dst.w.wFormatTag == WAVE_FORMAT_PCM && dst.w.wBitsPerSample == 16 && dst.w.nChannels == src.w.nChannels &&
          dst.w.nSamplesPerSec == src.w.nSamplesPerSec && dst.w.nBlockAlign == 2 * src.w.nChannels,
          "%s: acmFormatSuggest", v->file);
    HACMSTREAM h;
    CHECK(acmStreamOpen(NULL, NULL, &src.w, &dst.w, NULL, 0, 0, ACM_STREAMOPENF_QUERY) == 0, "%s: query", v->file);
    CHECK(acmStreamOpen(&h, NULL, &src.w, &dst.w, NULL, 0, 0, 0) == 0, "%s: acmStreamOpen", v->file);
    DWORD piece = 1500, outn = 0;
    CHECK(acmStreamSize(h, piece, &outn, ACM_STREAMSIZEF_SOURCE) == 0 && outn >= piece, "%s: acmStreamSize %d", v->file, (int)outn);
    unsigned char *buf = HeapAlloc(GetProcessHeap(), 0, piece), *pcm = HeapAlloc(GetProcessHeap(), 0, v->pcm_bytes + outn);
    ACMSTREAMHEADER a;
    memset(&a, 0, sizeof a);
    a.cbStruct = sizeof a;
    a.pbSrc = buf;
    a.cbSrcLength = piece;
    a.pbDst = HeapAlloc(GetProcessHeap(), 0, outn);
    a.cbDstLength = outn;
    CHECK(acmStreamPrepareHeader(h, &a, 0) == 0 && a.fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED, "%s: prepare", v->file);
    unsigned at = 0, left = 0, made = 0;
    DWORD flags = ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_BLOCKALIGN;
    for (int guard = 0; guard < 1000; guard++) {
        unsigned take = v->audio_bytes - at < piece - left ? v->audio_bytes - at : piece - left;
        memcpy(buf + left, in + at, take);
        at += take;
        a.cbSrcLength = left + take;
        if (at == v->audio_bytes)
            flags = (flags & ~ACM_STREAMCONVERTF_BLOCKALIGN) | ACM_STREAMCONVERTF_END;
        CHECK(acmStreamConvert(h, &a, flags) == 0 && a.fdwStatus & ACMSTREAMHEADER_STATUSF_DONE &&
              a.cbSrcLengthUsed <= a.cbSrcLength && a.cbDstLengthUsed <= outn, "%s: convert at %d", v->file, (int)at);
        flags &= ~ACM_STREAMCONVERTF_START;
        CHECK(made + a.cbDstLengthUsed <= v->pcm_bytes, "%s: too much PCM", v->file);
        memcpy(pcm + made, a.pbDst, a.cbDstLengthUsed);
        made += a.cbDstLengthUsed;
        left = a.cbSrcLength - a.cbSrcLengthUsed;
        for (unsigned i = 0; i < left; i++)
            buf[i] = buf[a.cbSrcLengthUsed + i];
        if (at == v->audio_bytes && (!left || !a.cbSrcLengthUsed))
            break;
    }
    a.cbSrcLength = piece;
    CHECK(acmStreamUnprepareHeader(h, &a, 0) == 0 && !(a.fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED), "%s: unprepare", v->file);
    CHECK(acmStreamClose(h, 0) == 0, "%s: acmStreamClose", v->file);
    CHECK(made == v->pcm_bytes && crc32(pcm, made) == v->pcm_crc, "%s: PCM %d bytes crc %x, want %d %x", v->file,
          (int)made, crc32(pcm, made), (int)v->pcm_bytes, v->pcm_crc);
    HeapFree(GetProcessHeap(), 0, a.pbDst);
    HeapFree(GetProcessHeap(), 0, buf);
    HeapFree(GetProcessHeap(), 0, in);

    /* the PCM converter on what came out: twice the rate in stereo, and
     * back to the rate as 8 bits mono */
    if (dst.w.nChannels == 1) {
        wfx_t up = dst, down;
        up.w.nChannels = 2;
        up.w.nSamplesPerSec = dst.w.nSamplesPerSec * 2;
        up.w.nBlockAlign = 4;
        up.w.nAvgBytesPerSec = up.w.nSamplesPerSec * 4;
        DWORD frames = made / 2, un = 0;
        CHECK(acmStreamOpen(&h, NULL, &dst.w, &up.w, NULL, 0, 0, 0) == 0, "%s: PCM up", v->file);
        CHECK(acmStreamSize(h, made, &un, ACM_STREAMSIZEF_SOURCE) == 0 && un >= frames * 8, "%s: PCM up size", v->file);
        short *u = HeapAlloc(GetProcessHeap(), 0, un);
        ACMSTREAMHEADER b;
        memset(&b, 0, sizeof b);
        b.cbStruct = sizeof b;
        b.pbSrc = pcm;
        b.cbSrcLength = made;
        b.pbDst = (BYTE *)u;
        b.cbDstLength = un;
        CHECK(acmStreamPrepareHeader(h, &b, 0) == 0 && acmStreamConvert(h, &b, ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_END) == 0,
              "%s: PCM up convert", v->file);
        DWORD got = b.cbDstLengthUsed / 4;
        CHECK(got + 2 >= 2 * frames && got <= 2 * frames, "%s: PCM up made %d frames of %d", v->file, (int)got, (int)frames);
        const short *p = (const short *)pcm;
        int bad = 0;
        for (DWORD k = 0; 2 * k + 1 < got; k++) {
            int mid = p[k] + (p[k + 1] - p[k]) / 2;
            if (u[4 * k] != p[k] || u[4 * k + 1] != p[k] || iabs(u[4 * k + 2] - mid) > 1 || u[4 * k + 3] != u[4 * k + 2])
                bad++;
        }
        CHECK(!bad, "%s: PCM up: %d frames wrong", v->file, bad);
        acmStreamUnprepareHeader(h, &b, 0);
        acmStreamClose(h, 0);

        down.w = dst.w;
        down.w.wBitsPerSample = 8;
        down.w.nBlockAlign = 1;
        down.w.nAvgBytesPerSec = down.w.nSamplesPerSec;
        CHECK(acmStreamOpen(&h, NULL, &up.w, &down.w, NULL, 0, 0, 0) == 0, "%s: PCM down", v->file);
        unsigned char *d8 = HeapAlloc(GetProcessHeap(), 0, frames + 16);
        memset(&b, 0, sizeof b);
        b.cbStruct = sizeof b;
        b.pbSrc = (BYTE *)u;
        b.cbSrcLength = got * 4;
        b.pbDst = d8;
        b.cbDstLength = frames + 16;
        CHECK(acmStreamPrepareHeader(h, &b, 0) == 0 && acmStreamConvert(h, &b, ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_END) == 0 &&
              b.cbDstLengthUsed + 2 >= frames && b.cbDstLengthUsed <= frames, "%s: PCM down made %d of %d", v->file,
              (int)b.cbDstLengthUsed, (int)frames);
        bad = 0;
        for (DWORD k = 0; k < b.cbDstLengthUsed; k++)
            if (d8[k] != (unsigned char)((p[k] >> 8) + 128))
                bad++;
        CHECK(!bad, "%s: PCM down: %d samples wrong", v->file, bad);
        acmStreamUnprepareHeader(h, &b, 0);
        acmStreamClose(h, 0);
        HeapFree(GetProcessHeap(), 0, d8);
        HeapFree(GetProcessHeap(), 0, u);
    }
    HeapFree(GetProcessHeap(), 0, pcm);
    note("%s: sound to PCM, %d bytes", v->file, (int)made);
}

/* MCI */
static char mci_out[260];
static MCIERROR mci(const char *fmt, ...)
{
    char cmd[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(cmd, fmt, ap);
    va_end(ap);
    mci_out[0] = 0;
    return mciSendStringA(cmd, mci_out, sizeof mci_out, win);
}
static int is(const char *a, const char *b) { return lstrcmpiA(a, b) == 0; }
static unsigned atoi_(const char *s)
{
    unsigned v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (unsigned)(*s++ - '0');
    return v;
}

/* the wave mapper: a file's ADPCM sound with waveOut on WAVE_MAPPER,
 * which WINMM hands to MSACM32 to convert: queries, the formats a device
 * opened directly refuses, three headers played to their WOM_DONE in
 * order, the position in samples and bytes, a reset, and PlaySound of
 * the sound as a WAVE file in memory */
static volatile LONG wm_open, wm_close, wm_done;
static WAVEHDR *wm_order[8];
static void CALLBACK wm_cb(HWAVEOUT h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    (void)h, (void)inst, (void)p2;
    if (msg == WOM_OPEN)
        wm_open++;
    else if (msg == WOM_CLOSE)
        wm_close++;
    else if (msg == WOM_DONE && wm_done < 8)
        wm_order[wm_done++] = (WAVEHDR *)p1;
}

static void test_mapper(const struct vidcheck *v, int play_sound)
{
    PAVISTREAM as;
    CHECK(AVIStreamOpenFromFileA(&as, v->file, streamtypeAUDIO, 0, OF_READ, NULL) == 0, "%s: audio stream", v->file);
    wfx_t src;
    LONG n = sizeof src, bytes, samples;
    CHECK(AVIStreamReadFormat(as, 0, &src, &n) == 0, "%s: audio format", v->file);
    unsigned char *in = HeapAlloc(GetProcessHeap(), 0, v->audio_bytes + 64);
    CHECK(AVIStreamRead(as, 0, AVIStreamLength(as), in + 64, (LONG)v->audio_bytes, &bytes, &samples) == 0, "%s: audio read", v->file);
    AVIStreamRelease(as);
    WAVEFORMATEX *f = &src.w;
    HWAVEOUT h = NULL;
    CHECK(waveOutOpen(NULL, WAVE_MAPPER, f, 0, 0, WAVE_FORMAT_QUERY) == 0, "%s: mapper query", v->file);
    CHECK(waveOutOpen(&h, 0, f, 0, 0, CALLBACK_NULL) == WAVERR_BADFORMAT && !h, "%s: device 0 takes ADPCM", v->file);
    CHECK(waveOutOpen(&h, WAVE_MAPPER, f, 0, 0, WAVE_FORMAT_DIRECT) == WAVERR_BADFORMAT, "%s: WAVE_FORMAT_DIRECT", v->file);
    wm_open = wm_close = wm_done = 0;
    MMRESULT r = waveOutOpen(&h, WAVE_MAPPER, f, (DWORD_PTR)wm_cb, 0, CALLBACK_FUNCTION);
    CHECK(r == 0 && h && wm_open == 1, "%s: mapper open: %d", v->file, (int)r);
    UINT id = 0;
    CHECK(waveOutGetID(h, &id) == 0, "%s: waveOutGetID", v->file);
    /* three headers of whole blocks */
    WAVEHDR wh[3];
    unsigned blocks = v->audio_bytes / f->nBlockAlign, at = 0;
    memset(wh, 0, sizeof wh);
    for (int i = 0; i < 3; i++) {
        wh[i].lpData = (LPSTR)in + 64 + at;
        wh[i].dwBufferLength = i < 2 ? blocks / 3 * f->nBlockAlign : v->audio_bytes - at;
        at += wh[i].dwBufferLength;
        CHECK(waveOutPrepareHeader(h, &wh[i], sizeof wh[i]) == 0 && wh[i].dwFlags & WHDR_PREPARED, "%s: prepare", v->file);
    }
    DWORD t0 = GetTickCount();
    for (int i = 0; i < 3; i++)
        CHECK(waveOutWrite(h, &wh[i], sizeof wh[i]) == 0, "%s: write %d", v->file, i);
    CHECK(waveOutClose(h) == WAVERR_STILLPLAYING, "%s: close while playing", v->file);
    while (wm_done < 3 && GetTickCount() - t0 < 8000) {
        pump();
        Sleep(10);
    }
    DWORD took = GetTickCount() - t0;
    CHECK(wm_done == 3 && wm_order[0] == &wh[0] && wm_order[1] == &wh[1] && wm_order[2] == &wh[2], "%s: %d headers done",
          v->file, (int)wm_done);
    CHECK(wh[2].dwFlags & WHDR_DONE && !(wh[2].dwFlags & WHDR_INQUEUE), "%s: header flags %x", v->file, (unsigned)wh[2].dwFlags);
    unsigned want = v->pcm_bytes / 2 / f->nChannels, ms = want * 1000 / f->nSamplesPerSec;
    CHECK(took + 100 >= ms && took < ms + 3000, "%s: %d ms of sound took %d ms", v->file, (int)ms, (int)took);
    MMTIME t;
    t.wType = TIME_SAMPLES;
    CHECK(waveOutGetPosition(h, &t, sizeof t) == 0 && t.wType == TIME_SAMPLES && t.u.sample == want, "%s: position %d, want %d",
          v->file, (int)t.u.sample, (int)want);
    t.wType = TIME_BYTES;
    CHECK(waveOutGetPosition(h, &t, sizeof t) == 0 && t.wType == TIME_BYTES && iabs((int)t.u.cb - (int)v->audio_bytes) <= f->nBlockAlign,
          "%s: position %d bytes of %d", v->file, (int)t.u.cb, (int)v->audio_bytes);
    /* a reset gives the headers back at once */
    wm_done = 0;
    for (int i = 0; i < 3; i++)
        waveOutWrite(h, &wh[i], sizeof wh[i]);
    CHECK(waveOutReset(h) == 0 && wm_done == 3 && !(wh[0].dwFlags & WHDR_INQUEUE), "%s: reset: %d done", v->file, (int)wm_done);
    for (int i = 0; i < 3; i++)
        CHECK(waveOutUnprepareHeader(h, &wh[i], sizeof wh[i]) == 0, "%s: unprepare", v->file);
    CHECK(waveOutClose(h) == 0 && wm_close == 1, "%s: mapper close", v->file);
    if (play_sound) {
        /* a WAVE file in memory around it: RIFF, fmt, data */
        unsigned fs = sizeof(WAVEFORMATEX) + f->cbSize, total = 20 + fs + 8 + v->audio_bytes;
        unsigned char *img = HeapAlloc(GetProcessHeap(), 0, total);
        unsigned *u = (unsigned *)img;
        u[0] = fcc("RIFF"), u[1] = total - 8, u[2] = fcc("WAVE"), u[3] = fcc("fmt "), u[4] = fs;
        memcpy(img + 20, f, fs);
        u = (unsigned *)(img + 20 + fs);
        u[0] = fcc("data"), u[1] = v->audio_bytes;
        memcpy(img + 28 + fs, in + 64, v->audio_bytes);
        t0 = GetTickCount();
        CHECK(PlaySoundA((LPCSTR)img, NULL, SND_MEMORY | SND_SYNC), "%s: PlaySound of ADPCM", v->file);
        took = GetTickCount() - t0;
        CHECK(took + 100 >= ms && took < ms + 3000, "%s: PlaySound of %d ms took %d ms", v->file, (int)ms, (int)took);
        /* the same as a file on the waveaudio device: its length is by the bytes a second */
        DWORD n = 0;
        HANDLE t = CreateFileA("ADPCM.WAV", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        CHECK(t != INVALID_HANDLE_VALUE && WriteFile(t, img, total, &n, NULL) && n == total && CloseHandle(t), "ADPCM.WAV");
        CHECK(mci("open ADPCM.WAV type waveaudio alias w") == 0 && mci("set w time format ms") == 0 && mci("status w length") == 0,
              "waveaudio with ADPCM");
        CHECK(iabs((int)atoi_(mci_out) - (int)(v->audio_bytes * 1000 / f->nAvgBytesPerSec)) <= 1, "waveaudio: length %s", mci_out);
        t0 = GetTickCount();
        CHECK(mci("play w wait") == 0, "waveaudio: play ADPCM");
        took = GetTickCount() - t0;
        CHECK(took + 100 >= ms && took < ms + 3000, "waveaudio: %d ms took %d ms", (int)ms, (int)took);
        CHECK(mci("close w") == 0, "waveaudio: close");
        DeleteFileA("ADPCM.WAV");
        HeapFree(GetProcessHeap(), 0, img);
    }
    HeapFree(GetProcessHeap(), 0, in);
    note("wave mapper: %s (%s) played in %d ms", v->file, f->wFormatTag == WAVE_FORMAT_IMA_ADPCM ? "IMA ADPCM" : "MS ADPCM", (int)took);
}

static BOOL CALLBACK count_driver(HACMDRIVERID id, DWORD_PTR n, DWORD support)
{
    (void)support;
    ACMDRIVERDETAILSA d;
    d.cbStruct = sizeof d;
    if (acmDriverDetailsA(id, &d, 0) == 0 && d.szShortName[0])
        ++*(int *)n;
    return TRUE;
}

static BOOL CALLBACK count_format(HACMDRIVERID id, LPACMFORMATDETAILSA f, DWORD_PTR n, DWORD support)
{
    (void)id, (void)support;
    if (f->pwfx->wFormatTag == WAVE_FORMAT_PCM && f->szFormat[0])
        ++*(int *)n;
    return TRUE;
}

/* MSACM32's drivers and formats */
static void test_acm_info(void)
{
    DWORD n = 0;
    CHECK(HIWORD(acmGetVersion()) >= 0x0300, "acmGetVersion %x", (unsigned)acmGetVersion());
    CHECK(acmMetrics(NULL, ACM_METRIC_COUNT_DRIVERS, &n) == 0 && n >= 3, "ACM drivers: %d", (int)n);
    int drivers = 0;
    CHECK(acmDriverEnum(count_driver, (DWORD_PTR)&drivers, 0) == 0 && drivers >= 3, "acmDriverEnum: %d", drivers);
    union { WAVEFORMATEX w; unsigned char b[64]; } wf;
    ACMFORMATDETAILSA fd;
    memset(&fd, 0, sizeof fd);
    memset(&wf, 0, sizeof wf);
    fd.cbStruct = sizeof fd;
    fd.pwfx = &wf.w;
    fd.cbwfx = sizeof wf;
    wf.w.wFormatTag = WAVE_FORMAT_PCM;
    fd.dwFormatTag = WAVE_FORMAT_PCM;
    int pcm = 0;
    CHECK(acmFormatEnumA(NULL, &fd, count_format, (DWORD_PTR)&pcm, ACM_FORMATENUMF_WFORMATTAG) == 0 && pcm >= 16,
          "acmFormatEnum PCM: %d", pcm);
    ACMFORMATTAGDETAILSA td;
    memset(&td, 0, sizeof td);
    td.cbStruct = sizeof td;
    td.dwFormatTag = WAVE_FORMAT_IMA_ADPCM;
    CHECK(acmFormatTagDetailsA(NULL, &td, ACM_FORMATTAGDETAILSF_FORMATTAG) == 0 && td.cStandardFormats > 0 &&
          td.szFormatTag[0], "IMA ADPCM tag");
    n = 0;
    CHECK(acmMetrics(NULL, ACM_METRIC_MAX_SIZE_FORMAT, &n) == 0 && n >= sizeof(WAVEFORMATEX) + 32, "max format size %d", (int)n);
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

/* Intel Indeo 3: IV32.AVI (scripts/mkiv32.py) has intra, inter and null
 * frames; each one against FFmpeg's decoding, again after a seek back,
 * and at 16 bits per pixel within what 5-5-5 holds */
static void test_iv32(void)
{
    ICINFO ii;
    CHECK(ICInfo(ICTYPE_VIDEO, fcc("IV32"), &ii) && (ii.fccHandler | 0x20202020u) == fcc("iv32"), "ICInfo iv32");
    PAVISTREAM s;
    CHECK(AVIStreamOpenFromFileA(&s, "IV32.AVI", streamtypeVIDEO, 0, OF_READ, NULL) == 0, "open IV32.AVI");
    const LONG n = sizeof iv32_crc / sizeof *iv32_crc;
    CHECK(AVIStreamLength(s) == n, "IV32.AVI: %d frames", (int)AVIStreamLength(s));
    PGETFRAME g = AVIStreamGetFrameOpen(s, NULL);
    CHECK(g != NULL, "AVIStreamGetFrameOpen IV32.AVI");
    BITMAPINFOHEADER *last = NULL;
    for (LONG k = 0; k < n; k++) {
        BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, k);
        CHECK(fr && fr->biBitCount == 24 && fr->biWidth == 160 && fr->biHeight == 120, "IV32.AVI frame %d", (int)k);
        CHECK(frame_crc(fr) == iv32_crc[k], "IV32.AVI frame %d: crc %x, want %x", (int)k, frame_crc(fr), iv32_crc[k]);
        if (k == n - 1)
            last = copy_frame(fr);
    }
    for (LONG k = n - 2; k >= 0; k -= 2) {
        BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, k);
        CHECK(fr && frame_crc(fr) == iv32_crc[k], "IV32.AVI frame %d after a seek back", (int)k);
    }
    AVIStreamGetFrameClose(g);

    BITMAPINFOHEADER w;
    memset(&w, 0, sizeof w);
    w.biSize = sizeof w;
    w.biWidth = 160;
    w.biHeight = 120;
    w.biPlanes = 1;
    w.biBitCount = 16;
    g = AVIStreamGetFrameOpen(s, &w);
    CHECK(g != NULL, "IV32.AVI at 16 bits");
    BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, n - 1);
    CHECK(fr && fr->biBitCount == 16, "IV32.AVI frame at 16 bits");
    const unsigned char *a = dib_bits(last), *b = dib_bits(fr);
    int worst = 0;
    for (int y = 0; y < 120; y++)
        for (int x = 0; x < 160; x++) {
            unsigned v = ((const unsigned short *)(b + y * pitch(160, 16)))[x];
            const unsigned char *p = a + y * pitch(160, 24) + 3 * x;
            int d[3] = { p[0] - (int)(v & 31) * 255 / 31, p[1] - (int)(v >> 5 & 31) * 255 / 31, p[2] - (int)(v >> 10 & 31) * 255 / 31 };
            for (int c = 0; c < 3; c++)
                if (iabs(d[c]) > worst)
                    worst = iabs(d[c]);
        }
    CHECK(worst <= 8, "IV32.AVI at 16 bits differs by %d", worst);
    AVIStreamGetFrameClose(g);
    HeapFree(GetProcessHeap(), 0, last);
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

/* CVID.AVI for test_screen: its frames, drawn by two DrawDibs, one onto the
 * window and one into a bitmap like the screen */
static struct {
    PAVISTREAM s;
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    void *buf;
    HDRAWDIB on, off;
    HDC dc, mem;
} sv;

/* decompress and draw frame k; 0: DrawDib refuses it */
static int sv_frame(HDRAWDIB dd, HDC dc, int x, int y, LONG k, UINT flags)
{
    LONG bytes, samples;
    if (AVIStreamRead(sv.s, k, 1, sv.buf, 65536, &bytes, &samples))
        return 0;
    sv.in.h.biSizeImage = (DWORD)bytes;
    return DrawDibDraw(dd, dc, x, y, -1, -1, &sv.in.h, sv.buf, 0, 0, -1, -1, (k ? DDF_NOTKEYFRAME : 0) | flags);
}

/* pixels of the window's w x h at (x, y) that are not those of the bitmap */
static int sv_wrong(int x, int y, int w, int h)
{
    void *a, *b;
    HBITMAP ba, bb;
    HDC da = dib_dc(&a, &ba), db = dib_dc(&b, &bb);
    BitBlt(da, 0, 0, w, h, sv.dc, 8 + x, 8 + y, SRCCOPY);
    BitBlt(db, 0, 0, w, h, sv.mem, x, y, SRCCOPY);
    GdiFlush();
    int n = 0;
    for (int i = 0; i < 160 * 120; i++)
        n += (((unsigned *)a)[i] ^ ((unsigned *)b)[i]) << 8 != 0;
    DeleteDC(da);
    DeleteDC(db);
    DeleteObject(ba);
    DeleteObject(bb);
    return n;
}

static int set_mode(int w, int h, int bpp)
{
    DEVMODEA m;
    memset(&m, 0, sizeof m);
    m.dmSize = sizeof m;
    m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    m.dmPelsWidth = (DWORD)w;
    m.dmPelsHeight = (DWORD)h;
    m.dmBitsPerPel = (DWORD)bpp;
    int ok = ChangeDisplaySettingsA(&m, 0) == DISP_CHANGE_SUCCESSFUL;
    pump();
    SetForegroundWindow(win);
    UpdateWindow(win);
    pump();
    return ok;
}

/* parts of the picture that is there, and frame k on with some of it hidden */
static void test_screen_parts(int bpp, HDC dc, LONG k)
{
    /* a part of the picture, only that */
    PatBlt(dc, 8, 8, 160, 120, BLACKNESS);
    CHECK(DrawDibDraw(sv.on, dc, 8 + 40, 8 + 30, 60, 50, &sv.in.h, NULL, 40, 30, 60, 50, DDF_UPDATE), "%d bits: a part", bpp);
    CHECK(sv_wrong(40, 30, 60, 50) == 0, "%d bits: a part of the picture is wrong", bpp);
    CHECK(GetPixel(dc, 8 + 39, 8 + 40) == 0 && GetPixel(dc, 8 + 100, 8 + 40) == 0 && GetPixel(dc, 8 + 50, 8 + 29) == 0 &&
          GetPixel(dc, 8 + 50, 8 + 80) == 0, "%d bits: a part drew beside itself", bpp);
    /* under another window, and with a clip region of the program's */
    RECT r = { 0, 0, 0, 0 };
    ClientToScreen(win, (POINT *)&r);
    HWND over = CreateWindowA("STATIC", "", WS_POPUP | WS_VISIBLE | SS_WHITERECT, r.left + 8 + 100, r.top + 8 + 70, 200, 100, win,
                              NULL, NULL, NULL);
    pump();
    HRGN clip = CreateRectRgn(8 + 10, 8, 8 + 160, 8 + 120);
    SelectClipRgn(dc, clip);
    PatBlt(dc, 8, 8, 160, 120, BLACKNESS);
    SelectClipRgn(dc, NULL);
    PatBlt(dc, 8, 8, 10, 120, BLACKNESS);
    SelectClipRgn(dc, clip);
    CHECK(sv_frame(sv.on, dc, 8, 8, k, 0) && sv_frame(sv.off, sv.mem, 0, 0, k, 0), "%d bits: clipped frame", bpp);
    SelectClipRgn(dc, NULL);
    DeleteObject(clip);
    HDC all = GetDC(NULL);
    CHECK(GetPixel(all, r.left + 8 + 101, r.top + 8 + 71) == RGB(255, 255, 255), "%d bits: drawn over another window", bpp);
    ReleaseDC(NULL, all);
    CHECK(GetPixel(dc, 8 + 9, 8 + 20) == 0, "%d bits: drawn outside the clip region", bpp);
    CHECK(sv_wrong(10, 0, 150, 70) == 0 && sv_wrong(10, 70, 90, 50) == 0, "%d bits: the clipped frame is wrong", bpp);
    DestroyWindow(over);
    pump();
    /* stretched once, then as before */
    CHECK(DrawDibDraw(sv.on, dc, 8, 8, 320, 240, &sv.in.h, NULL, 0, 0, -1, -1, DDF_UPDATE), "%d bits: stretched", bpp);
    k++;
    CHECK(sv_frame(sv.on, dc, 8, 8, k, 0) && sv_frame(sv.off, sv.mem, 0, 0, k, 0), "%d bits: after stretching", bpp);
    CHECK(sv_wrong(0, 0, 160, 120) == 0, "%d bits: wrong after stretching", bpp);
}

/* DrawDib onto the screen in the picture's own size, which may keep the
 * picture in video memory: the same pixels as in memory */
static void test_screen_at(int bpp)
{
    HDC dc = sv.dc = GetDC(win);
    sv.on = DrawDibOpen();
    sv.off = DrawDibOpen();
    DrawDibBegin(sv.on, dc, -1, -1, &sv.in.h, 160, 120, 0);
    HPALETTE pal = DrawDibGetPalette(sv.on), was = NULL, was_mem = NULL;
    sv.mem = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, 160, 120);
    HGDIOBJ old = SelectObject(sv.mem, bm);
    if (bpp == 8) {
        was = SelectPalette(dc, pal, FALSE);
        was_mem = SelectPalette(sv.mem, pal, FALSE);
        RealizePalette(dc);
        RealizePalette(sv.mem);
    }
    LONG k;
    for (k = 0; k < 4; k++) {
        CHECK(sv_frame(sv.on, dc, 8, 8, k, 0) && sv_frame(sv.off, sv.mem, 0, 0, k, 0), "%d bits: frame %d", bpp, (int)k);
        CHECK(sv_wrong(0, 0, 160, 120) == 0, "%d bits: frame %d: %d pixels are not as in memory", bpp, (int)k,
              sv_wrong(0, 0, 160, 120));
    }
    if (on_w98rw)                       /* SE refuses the first and the last, its picture under a clip region is another */
        test_screen_parts(bpp, dc, k);
    if (bpp == 8) {
        SelectPalette(dc, was, FALSE);
        SelectPalette(sv.mem, was_mem, FALSE);
    }
    SelectObject(sv.mem, old);
    DeleteObject(bm);
    DeleteDC(sv.mem);
    ReleaseDC(win, dc);
    DrawDibClose(sv.on);
    DrawDibClose(sv.off);
}

/* a change of the display mode while a video is there loses what was in
 * video memory: a paused MCI video paints itself, and plays on, as before */
static void test_screen_modes(int w, int h, int bpp)
{
    unsigned c[2];
    sv.dc = GetDC(win);
    CHECK(mci("open CVID.AVI type avivideo alias m") == 0, "%d bits: MCI open", bpp);
    CHECK(mci("window m handle %u", (unsigned)win) == 0 && mci("put m destination at 8 8 160 120") == 0, "%d bits: MCI window", bpp);
    for (int i = 0; i < 2; i++) {
        void *bits;
        HBITMAP bm;
        CHECK(mci("seek m to 5") == 0, "%d bits: MCI seek", bpp);
        if (i) {
            set_mode(w == 640 ? 800 : 640, w == 640 ? 600 : 480, bpp);
            set_mode(w, h, bpp);
        }
        CHECK(mci("update m hdc %u", (unsigned)sv.dc) == 0, "%d bits: MCI update", bpp);
        CHECK(mci("play m to 7 wait") == 0, "%d bits: MCI play", bpp);
        HDC mem = dib_dc(&bits, &bm);
        BitBlt(mem, 0, 0, 160, 120, sv.dc, 8, 8, SRCCOPY);
        GdiFlush();
        c[i] = crc32(bits, 160 * 120 * 4);
        DeleteDC(mem);
        DeleteObject(bm);
    }
    mci("close m");
    ReleaseDC(win, sv.dc);
    CHECK(c[0] == c[1], "%d bits: another picture after a change of the mode", bpp);
}

static void test_screen(void)
{
    static const int depths[] = { 8, 16, 24, 32 };
    LONG n = sizeof sv.in;
    HDC dc = GetDC(NULL);
    int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES), was = GetDeviceCaps(dc, BITSPIXEL), ran = 0;
    ReleaseDC(NULL, dc);
    CHECK(AVIStreamOpenFromFileA(&sv.s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL) == 0, "open CVID.AVI");
    AVIStreamReadFormat(sv.s, 0, &sv.in, &n);
    sv.buf = HeapAlloc(GetProcessHeap(), 0, 65536);
    for (int i = 0; i < 4; i++) {
        if (!set_mode(640, 480, depths[i]))
            continue;
        test_screen_at(depths[i]);
        test_screen_modes(640, 480, depths[i]);
        ran++;
    }
    set_mode(w, h, was);
    ChangeDisplaySettingsA(NULL, 0);
    pump();
    HeapFree(GetProcessHeap(), 0, sv.buf);
    AVIStreamRelease(sv.s);
    note("DrawDib on the screen: the same pictures at %d depths", ran);
}

/* a 32-bit DIB section the size of CVID.AVI, selected into a memory DC */
static HDC dib_dc(void **bits, HBITMAP *bm)
{
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = 160;
    bi.bmiHeader.biHeight = 120;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC mem = CreateCompatibleDC(NULL);
    *bm = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, bits, NULL, 0);
    SelectObject(mem, *bm);
    memset(*bits, 0, 160 * 120 * 4);
    return mem;
}

/* frame k of CVID.AVI as DrawDib gives it for the screen: what the MCI
 * device must show after playing to k */
static unsigned expected_crc(LONG k)
{
    PAVISTREAM s;
    if (AVIStreamOpenFromFileA(&s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL))
        return 0;
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    LONG n = sizeof in, bytes, samples;
    AVIStreamReadFormat(s, 0, &in, &n);
    HDRAWDIB dd = DrawDibOpen();
    HDC dc = GetDC(win);
    void *buf = HeapAlloc(GetProcessHeap(), 0, 65536), *bits;
    for (LONG i = 0; i <= k; i++) {
        AVIStreamRead(s, i, 1, buf, 65536, &bytes, &samples);
        in.h.biSizeImage = (DWORD)bytes;
        DrawDibDraw(dd, dc, 0, 0, -1, -1, &in.h, buf, 0, 0, -1, -1, (i ? DDF_NOTKEYFRAME : 0) | DDF_HURRYUP);
    }
    ReleaseDC(win, dc);
    HBITMAP bm;
    HDC mem = dib_dc(&bits, &bm);
    DrawDibDraw(dd, mem, 0, 0, -1, -1, &in.h, NULL, 0, 0, -1, -1, DDF_UPDATE);
    GdiFlush();
    unsigned c = crc32(bits, 160 * 120 * 4);
    DeleteDC(mem);
    DeleteObject(bm);
    DrawDibClose(dd);
    HeapFree(GetProcessHeap(), 0, buf);
    AVIStreamRelease(s);
    return c;
}

static int wait_notify(MCIDEVICEID id, DWORD ms)
{
    MSG m;
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < ms) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == MM_MCINOTIFY && m.lParam == (LPARAM)id)
                return (int)m.wParam;
            DispatchMessageA(&m);
        }
        Sleep(10);
    }
    return -1;
}

static void test_mci(void)
{
    CHECK(mci("open CVID.AVI alias v") == 0, "MCI open CVID.AVI: error %d", (int)mci("open CVID.AVI alias v"));
    MCIDEVICEID id = (MCIDEVICEID)atoi_(mci_out);
    CHECK(id && mciGetDeviceIDA("v") == id, "MCI device ID %d", (int)id);
    CHECK(mci("capability v device type") == 0 && is(mci_out, "digitalvideo"), "device type %s", mci_out);
    CHECK(mci("status v time format") == 0 && is(mci_out, "frames"), "time format %s", mci_out);
    CHECK(mci("status v length") == 0 && is(mci_out, "10"), "length %s", mci_out);
    CHECK(mci("status v mode") == 0 && is(mci_out, "stopped"), "mode %s", mci_out);
    CHECK(mci("where v source") == 0 && is(mci_out, "0 0 160 120"), "source %s", mci_out);
    CHECK(mci("status v frame rate") == 0 && is(mci_out, "10000"), "frame rate %s", mci_out);
    CHECK(mci("status v window handle") == 0 && IsWindow((HWND)(DWORD_PTR)atoi_(mci_out)), "window %s", mci_out);
    CHECK(mci("open CVID.AVI alias v") == MCIERR_DUPLICATE_ALIAS, "a second alias v");
    /* into our window, at 200,10 */
    CHECK(mci("window v handle %u", (unsigned)(DWORD_PTR)win) == 0, "window handle");
    CHECK(mci("put v destination at 200 10 160 120") == 0 && mci("where v destination") == 0 &&
          is(mci_out, "200 10 160 120"), "destination %s", mci_out);
    DWORD t0 = GetTickCount();
    /* the break key (Half-Life: "break v on 27 wait" before its intro);
     * nobody presses it here, so the wait goes on to the end */
    CHECK(mci("break v on 27 wait") == 0, "break on Esc: error %d", (int)mci("break v on 27 wait"));
    CHECK(mci("break v on x") == MCIERR_BAD_CONSTANT, "break with a bad key");
    CHECK(mci("play v wait") == 0, "play wait");
    CHECK(mci("break v off") == 0, "break off");
    DWORD took = GetTickCount() - t0;
    CHECK(took >= 800 && took < 8000, "a play of 1 s took %d ms", (int)took);
    CHECK(mci("status v position") == 0 && is(mci_out, "9"), "position after the play %s", mci_out);
    CHECK(mci("status v mode") == 0 && is(mci_out, "stopped"), "mode after the play %s", mci_out);
    /* the picture it ends on */
    void *bits;
    HBITMAP bm;
    HDC mem = dib_dc(&bits, &bm);
    CHECK(mci("update v hdc %u at 0 0 160 120", (unsigned)(DWORD_PTR)mem) == 0, "update hdc");
    GdiFlush();
    unsigned got = crc32(bits, 160 * 120 * 4), want = expected_crc(9);
    CHECK(got == want && want != expected_crc(0), "the picture after the play: crc %x, want %x", got, want);
    DeleteDC(mem);
    DeleteObject(bm);
    /* milliseconds, seek, a part with a notification */
    CHECK(mci("set v time format ms") == 0 && mci("status v length") == 0 && is(mci_out, "1000"), "length in ms %s", mci_out);
    CHECK(mci("seek v to 500") == 0 && mci("status v position") == 0 && is(mci_out, "500"), "seek: position %s", mci_out);
    CHECK(mci("play v from 0 to 300 notify") == 0, "play notify");
    CHECK(wait_notify(id, 8000) == MCI_NOTIFY_SUCCESSFUL, "no MCI_NOTIFY_SUCCESSFUL");
    CHECK(mci("status v position") == 0 && is(mci_out, "300"), "position after the part %s", mci_out);
    CHECK(mci("play v notify") == 0 && mci("stop v") == 0, "play and stop");
    CHECK(wait_notify(id, 2000) == MCI_NOTIFY_ABORTED, "no MCI_NOTIFY_ABORTED");
    CHECK(mci("close v") == 0 && mciGetDeviceIDA("v") == 0, "close");
    CHECK(mci("open NOFILE.AVI") == MCIERR_FILE_NOT_FOUND, "a file that is not there");
    CHECK(mci("open CVID.XYZ") == MCIERR_EXTENSION_NOT_FOUND, "an unknown extension");
    /* full screen, then mciSendCommand */
    CHECK(mci("open avivideo!MSVC.AVI alias m") == 0 && mci("play m fullscreen wait") == 0 && mci("close m") == 0,
          "MSVC.AVI full screen");
    MCI_DGV_OPEN_PARMSA o;
    memset(&o, 0, sizeof o);
    o.lpstrElementName = "RLE.AVI";
    CHECK(mciSendCommandA(0, MCI_OPEN, MCI_OPEN_ELEMENT, (DWORD_PTR)&o) == 0 && o.wDeviceID, "MCI_OPEN RLE.AVI");
    MCI_PLAY_PARMS pp = { 0, 0, 0 };
    CHECK(mciSendCommandA(o.wDeviceID, MCI_PLAY, MCI_WAIT, (DWORD_PTR)&pp) == 0, "MCI_PLAY RLE.AVI");
    MCI_STATUS_PARMS sp = { 0, 0, MCI_STATUS_POSITION, 0 };
    CHECK(mciSendCommandA(o.wDeviceID, MCI_STATUS, MCI_STATUS_ITEM, (DWORD_PTR)&sp) == 0 && sp.dwReturn == 7, "RLE position %d",
          (int)sp.dwReturn);
    CHECK(mciSendCommandA(o.wDeviceID, MCI_CLOSE, 0, 0) == 0, "MCI_CLOSE");
    note("MCI: played CVID.AVI in %d ms, MSVC.AVI full screen, RLE.AVI", (int)took);
}

/* MPEG-1 through MPGFILE.DLL, the file handler AVIFIL32 finds under
 * HKCR\AVIFile\Extensions once it is registered: MPEG1.MPG against
 * FFmpeg's decoding cut down to MPEG1.REF (the 8 x 8 block averages of the
 * frames, every 16th sample; scripts/mkvideo.sh), frames out of order,
 * 32-bit output, and a play through MCI (the "mpegvideo" type) */
static unsigned char *mref;
static int mref_w, mref_h, mref_frames, mref_ch, mref_samples;
static unsigned le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

/* what FFmpeg makes of a file (scripts/mkvideo.sh) into mref; its samples */
static const short *load_ref(const char *name)
{
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = h != INVALID_HANDLE_VALUE ? GetFileSize(h, NULL) : 0, got = 0;
    mref = HeapAlloc(GetProcessHeap(), 0, n + 1);
    CHECK(n > 24 && ReadFile(h, mref, n, &got, NULL) && got == n && le32(mref) == fcc("MREF"), "%s", name);
    CloseHandle(h);
    mref_w = (int)le32(mref + 4), mref_h = (int)le32(mref + 8), mref_frames = (int)le32(mref + 12);
    mref_ch = (int)le32(mref + 16), mref_samples = (int)le32(mref + 20);
    return (const short *)(mref + 24 + ((mref_w + 7) / 8) * ((mref_h + 7) / 8) * 3 * mref_frames);
}

/* the largest difference of n samples (16-bit, all channels) from those */
static int pcm_diff(const short *pcm, const short *ref, LONG n)
{
    int worst = 0;
    for (LONG i = 0; i < n; i += 16)
        if (iabs(pcm[i] - ref[i / 16]) > worst)
            worst = iabs(pcm[i] - ref[i / 16]);
    return worst;
}

static int mpeg_blocks(BITMAPINFOHEADER *b, int k)
{
    int bw = (mref_w + 7) / 8, bh = (mref_h + 7) / 8, worst = 0;
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            int s[3] = { 0, 0, 0 }, c = 0;
            for (int y = by * 8; y < by * 8 + 8 && y < mref_h; y++)
                for (int x = bx * 8; x < bx * 8 + 8 && x < mref_w; x++, c++) {
                    int r, g, bl;
                    rgb_at(b, x, mref_h - 1 - y, &r, &g, &bl);
                    s[0] += r, s[1] += g, s[2] += bl;
                }
            const unsigned char *want = mref + 24 + ((k * bh + by) * bw + bx) * 3;
            for (int i = 0; i < 3; i++) {
                int e = iabs((s[i] + c / 2) / c - want[i]);
                if (e > worst)
                    worst = e;
            }
        }
    return worst;
}

/* the ANSI functions under their plain names too, as Windows 98 exports
 * them (programs that load AVIFIL32 themselves ask for those) */
static void test_names(void)
{
    static const char *const names[][2] = {
        { "AVIFileOpen", "AVIFileOpenA" }, { "AVIFileInfo", "AVIFileInfoA" },
        { "AVIFileCreateStream", "AVIFileCreateStreamA" }, { "AVIStreamInfo", "AVIStreamInfoA" },
        { "AVIStreamOpenFromFile", "AVIStreamOpenFromFileA" }, { "AVISave", "AVISaveA" },
        { "AVISaveV", "AVISaveVA" }, { "AVIBuildFilter", "AVIBuildFilterA" },
        { "EditStreamSetName", "EditStreamSetNameA" }, { "EditStreamSetInfo", "EditStreamSetInfoA" },
    };
    HMODULE m = GetModuleHandleA("AVIFIL32.DLL");
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
        FARPROC a = GetProcAddress(m, names[i][0]);
        CHECK(a && a == GetProcAddress(m, names[i][1]), "AVIFIL32!%s", names[i][0]);
    }
}

static void test_mpeg(void)
{
    HMODULE dll = LoadLibraryA("MPGFILE.DLL");
    HRESULT (WINAPI *reg)(void) = dll ? (HRESULT (WINAPI *)(void))(void *)GetProcAddress(dll, "DllRegisterServer") : NULL;
    CHECK(reg && reg() == S_OK, "MPGFILE DllRegisterServer");
    const short *pref = load_ref("MPEG1.REF");

    PAVIFILE f;
    AVIFILEINFOA fi;
    CHECK(AVIFileOpenA(&f, "MPEG1.MPG", OF_READ, NULL) == 0, "AVIFileOpen MPEG1.MPG");
    CHECK(AVIFileInfoA(f, &fi, sizeof fi) == 0 && fi.dwStreams == 2 && fi.dwWidth == (DWORD)mref_w && fi.dwHeight == (DWORD)mref_h &&
          fi.dwRate == 25 && fi.dwScale == 1 && fi.dwLength == (DWORD)mref_frames, "MPEG1.MPG: %d streams %dx%d %d/%d %d frames",
          (int)fi.dwStreams, (int)fi.dwWidth, (int)fi.dwHeight, (int)fi.dwRate, (int)fi.dwScale, (int)fi.dwLength);
    PAVISTREAM vs, as;
    CHECK(AVIFileGetStream(f, &vs, streamtypeVIDEO, 0) == 0 && AVIFileGetStream(f, &as, streamtypeAUDIO, 0) == 0, "MPEG streams");
    PGETFRAME g = AVIStreamGetFrameOpen(vs, NULL);
    CHECK(g != NULL, "AVIStreamGetFrameOpen MPEG1.MPG");
    int worst = 0;
    unsigned crc13 = 0;
    for (int k = 0; k < mref_frames; k++) {
        BITMAPINFOHEADER *fr = AVIStreamGetFrame(g, k);
        CHECK(fr && fr->biBitCount == 24 && fr->biWidth == mref_w && fr->biHeight == mref_h, "MPEG frame %d", k);
        int e = mpeg_blocks(fr, k);
        if (e > worst)
            worst = e;
        if (k == 13)
            crc13 = frame_crc(fr);
    }
    CHECK(worst <= 3, "MPEG frames differ from FFmpeg's by %d", worst);
    /* B picture 13 again after going back and forth */
    CHECK(AVIStreamGetFrame(g, 2) && AVIStreamGetFrame(g, 20) && frame_crc(AVIStreamGetFrame(g, 13)) == crc13, "MPEG frame 13 out of order");
    CHECK(AVIStreamGetFrame(g, mref_frames) == NULL, "an MPEG frame past the end");
    DWORD t0 = GetTickCount();
    for (int round = 0; round < 4; round++)
        for (int k = 0; k < mref_frames; k++)
            AVIStreamGetFrame(g, k);
    DWORD ms = GetTickCount() - t0;
    note("speed: MPEG-1 160x120 (I, P, B) decoded to 24 bits: %d frames/s", ms ? (int)(4 * mref_frames * 1000 / ms) : 9999);
    AVIStreamGetFrameClose(g);
    BITMAPINFOHEADER want;
    memset(&want, 0, sizeof want);
    want.biSize = sizeof want;
    want.biWidth = mref_w;
    want.biHeight = mref_h;
    want.biPlanes = 1;
    want.biBitCount = 32;
    g = AVIStreamGetFrameOpen(vs, &want);
    BITMAPINFOHEADER *fr = g ? AVIStreamGetFrame(g, 7) : NULL;
    CHECK(fr && fr->biBitCount == 32 && mpeg_blocks(fr, 7) <= 3, "MPEG 32-bit frame");
    if (g)
        AVIStreamGetFrameClose(g);
    /* the sound: 16-bit PCM, read in pieces */
    WAVEFORMATEX wf;
    LONG fn = sizeof wf, bytes, samples;
    CHECK(AVIStreamReadFormat(as, 0, &wf, &fn) == 0 && wf.wFormatTag == WAVE_FORMAT_PCM && wf.nChannels == mref_ch &&
          wf.nSamplesPerSec == 32000 && wf.wBitsPerSample == 16, "MPEG audio format");
    CHECK(AVIStreamLength(as) == mref_samples, "MPEG audio length %d", (int)AVIStreamLength(as));
    short *pcm = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)mref_samples * 2);
    LONG at = 0;
    while (at < mref_samples && AVIStreamRead(as, at, 1000, pcm + at, (mref_samples - at) * 2, &bytes, &samples) == 0 && samples > 0)
        at += samples;
    int pworst = pcm_diff(pcm, pref, at);
    CHECK(at == mref_samples && pworst <= 4, "MPEG audio: %d samples, differs by %d", (int)at, pworst);
    HeapFree(GetProcessHeap(), 0, pcm);
    AVIStreamRelease(vs);
    AVIStreamRelease(as);
    AVIFileRelease(f);
    /* MCI: the extension gives the "mpegvideo" type, played by MCIAVI32 */
    CHECK(mci("open MPEG1.MPG alias p") == 0, "MCI open MPEG1.MPG: error %d", (int)mci("open MPEG1.MPG alias p"));
    CHECK(mci("status p length") == 0 && atoi_(mci_out) == (unsigned)mref_frames, "MPEG length %s", mci_out);
    CHECK(mci("window p handle %u", (unsigned)(DWORD_PTR)win) == 0 && mci("put p destination at 200 10 160 120") == 0, "MPEG window");
    t0 = GetTickCount();
    CHECK(mci("play p wait") == 0, "MPEG play wait");
    DWORD took = GetTickCount() - t0;
    CHECK(took >= 800 && took < 8000, "a play of MPEG1.MPG took %d ms", (int)took);
    CHECK(mci("status p position") == 0 && atoi_(mci_out) == (unsigned)mref_frames - 1, "MPEG position %s", mci_out);
    CHECK(mci("close p") == 0, "MPEG close");
    HeapFree(GetProcessHeap(), 0, mref);
    note("MPEG-1: MPEG1.MPG frames within %d, sound within %d; played in %d ms", worst, pworst, (int)took);
}

/* n bytes through an ACM stream in pieces of at most `piece`, what is left
 * of one carried to the next, into out; the bytes made */
static DWORD acm_pieces(HACMSTREAM h, const unsigned char *in, DWORD n, DWORD piece, unsigned char *out, DWORD room)
{
    unsigned char buf[2048];
    DWORD size = 0, left = 0, made = 0, at = 0;
    CHECK(acmStreamSize(h, piece, &size, ACM_STREAMSIZEF_SOURCE) == 0 && size, "acmStreamSize %d", (int)piece);
    ACMSTREAMHEADER a;
    memset(&a, 0, sizeof a);
    a.cbStruct = sizeof a;
    a.pbSrc = buf;
    a.cbSrcLength = piece;
    a.pbDst = HeapAlloc(GetProcessHeap(), 0, size);
    a.cbDstLength = size;
    CHECK(acmStreamPrepareHeader(h, &a, 0) == 0, "prepare");
    DWORD flags = ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_BLOCKALIGN;
    while (at < n) {
        DWORD take = n - at < piece - left ? n - at : piece - left;
        memcpy(buf + left, in + at, take);
        at += take;
        a.cbSrcLength = left + take;
        CHECK(acmStreamConvert(h, &a, flags) == 0 && a.cbSrcLengthUsed <= a.cbSrcLength && a.cbDstLengthUsed <= size &&
              made + a.cbDstLengthUsed <= room, "convert at %d", (int)at);
        flags &= ~ACM_STREAMCONVERTF_START;
        memcpy(out + made, a.pbDst, a.cbDstLengthUsed);
        made += a.cbDstLengthUsed;
        left = a.cbSrcLength - a.cbSrcLengthUsed;
        CHECK(left < piece, "nothing taken of %d bytes", (int)piece);
        for (DWORD i = 0; i < left; i++)
            buf[i] = buf[a.cbSrcLengthUsed + i];
    }
    a.cbSrcLength = piece;
    acmStreamUnprepareHeader(h, &a, 0);
    HeapFree(GetProcessHeap(), 0, a.pbDst);
    return made;
}

/* MSACM32's MPEG Layer III: the sound of MP3.WAV, which AVIFIL32 reads as
 * a file of one stream, against FFmpeg's; then with its bytes spoiled.
 * And G.711 by the values of the standard. */
static void test_acm_mp3(void)
{
    PAVIFILE f;
    AVIFILEINFOA fi;
    PAVISTREAM as, none;
    CHECK(AVIFileOpenA(&f, "MP3.WAV", OF_READ, NULL) == 0, "AVIFileOpen MP3.WAV");
    CHECK(AVIFileInfoA(f, &fi, sizeof fi) == 0 && fi.dwStreams == 1, "MP3.WAV: %d streams", (int)fi.dwStreams);
    CHECK(AVIFileGetStream(f, &as, streamtypeAUDIO, 0) == 0 && AVIFileGetStream(f, &none, streamtypeVIDEO, 0) == AVIERR_NODATA,
          "MP3.WAV: its stream");
    wfx_t src, dst;
    LONG n = sizeof src, bytes = 0, samples = 0;
    CHECK(AVIStreamReadFormat(as, 0, &src, &n) == 0 && src.w.wFormatTag == WAVE_FORMAT_MPEGLAYER3 && src.w.nSamplesPerSec == 22050,
          "MP3.WAV: format %d", src.w.wFormatTag);
    unsigned char *in = HeapAlloc(GetProcessHeap(), 0, 8192);
    CHECK(AVIStreamRead(as, 0, AVIStreamLength(as), in, 8192, &bytes, &samples) == 0 && samples == AVIStreamLength(as) &&
          bytes == samples * src.w.nBlockAlign, "MP3.WAV: %d bytes", (int)bytes);
    n = bytes;                          /* and the last block, which is not whole */
    CHECK(AVIStreamRead(as, samples, 1, in + n, 8192 - n, &bytes, &samples) == 0 && samples == 1 && bytes > 0 &&
          bytes < src.w.nBlockAlign, "MP3.WAV: %d bytes more", (int)bytes);
    bytes += n;
    AVIStreamRelease(as);
    AVIFileRelease(f);

    memset(&dst, 0, sizeof dst);
    CHECK(acmFormatSuggest(NULL, &src.w, &dst.w, sizeof dst, 0) == 0 && dst.w.wFormatTag == WAVE_FORMAT_PCM && dst.w.nChannels == 1 &&
          dst.w.nSamplesPerSec == 22050 && dst.w.wBitsPerSample == 16, "acmFormatSuggest for MP3");
    const short *ref = load_ref("MP3.REF");
    DWORD room = (DWORD)mref_samples * 2 + 4096;
    short *pcm = HeapAlloc(GetProcessHeap(), 0, room);
    HACMSTREAM h;
    int worst = 0;
    for (DWORD piece = 200; piece < 2048; piece += 611) {       /* below a frame, 104 or 105 bytes twice, and above */
        CHECK(acmStreamOpen(&h, NULL, &src.w, &dst.w, NULL, 0, 0, 0) == 0, "acmStreamOpen for MP3");
        DWORD made = acm_pieces(h, in, (DWORD)bytes, piece, (unsigned char *)pcm, room);
        worst = pcm_diff(pcm, ref, mref_samples);
        CHECK(made == (DWORD)mref_samples * 2 && worst <= 1, "MP3 through ACM: %d bytes, not %d, differs by %d", (int)made,
              mref_samples * 2, worst);
        acmStreamClose(h, 0);
    }
    unsigned seed = 1;
    for (int round = 2; round < 200; round *= 3) {
        for (LONG i = 0; i < bytes; i++)
            if ((seed = seed * 1103515245u + 12345u) >> 8 & 1 && (seed >> 9) % (unsigned)round == 0)
                in[i] = (unsigned char)(seed >> 16);
        CHECK(acmStreamOpen(&h, NULL, &src.w, &dst.w, NULL, 0, 0, 0) == 0, "acmStreamOpen for MP3");
        acm_pieces(h, in, (DWORD)bytes, 500, (unsigned char *)pcm, room);
        acmStreamClose(h, 0);
    }
    HeapFree(GetProcessHeap(), 0, in);
    HeapFree(GetProcessHeap(), 0, mref);

    static const struct { WORD tag; unsigned char code[4]; short want[4]; } laws[] = {
        { WAVE_FORMAT_MULAW, { 0x00, 0x80, 0xFF, 0x6F }, { -32124, 32124, 0, -132 } },
        { WAVE_FORMAT_ALAW, { 0x2A, 0xAA, 0xD5, 0x55 }, { -32256, 32256, 8, -8 } },
    };
    for (int k = 0; k < 2; k++) {
        src.w = (WAVEFORMATEX){ .wFormatTag = laws[k].tag, .nChannels = 1, .nSamplesPerSec = 8000, .nAvgBytesPerSec = 8000,
                                .nBlockAlign = 1, .wBitsPerSample = 8 };
        CHECK(acmFormatSuggest(NULL, &src.w, &dst.w, sizeof dst, 0) == 0 && dst.w.wBitsPerSample == 16 && dst.w.nSamplesPerSec == 8000 &&
              acmStreamOpen(&h, NULL, &src.w, &dst.w, NULL, 0, 0, 0) == 0, "G.711 %d", laws[k].tag);
        CHECK(acm_pieces(h, laws[k].code, 4, 4, (unsigned char *)pcm, 8) == 8, "G.711 %d: 4 samples", laws[k].tag);
        for (int i = 0; i < 4; i++)
            CHECK(pcm[i] == laws[k].want[i], "G.711 %d: %x is %d, not %d", laws[k].tag, laws[k].code[i], pcm[i], laws[k].want[i]);
        acmStreamClose(h, 0);
    }
    HeapFree(GetProcessHeap(), 0, pcm);
    note("ACM: MP3.WAV within %d, G.711", worst);
}

/* an MP3 file: its one stream is PCM, read in order and then from the
 * middle, against FFmpeg's; the length is an estimate from its size */
static void test_mp3_file(const char *name, const char *refname, DWORD rate)
{
    const short *ref = load_ref(refname);
    PAVIFILE f;
    AVIFILEINFOA fi;
    PAVISTREAM as;
    CHECK(AVIFileOpenA(&f, name, OF_READ, NULL) == 0 && AVIFileInfoA(f, &fi, sizeof fi) == 0 && fi.dwStreams == 1 &&
          AVIFileGetStream(f, &as, streamtypeAUDIO, 0) == 0, "AVIFileOpen %s", name);
    WAVEFORMATEX wf;
    LONG n = sizeof wf, bytes, samples, at = 0, len = AVIStreamLength(as);
    CHECK(AVIStreamReadFormat(as, 0, &wf, &n) == 0 && wf.wFormatTag == WAVE_FORMAT_PCM && wf.nChannels == mref_ch &&
          wf.nSamplesPerSec == rate && wf.wBitsPerSample == 16, "%s: format", name);
    CHECK(len >= mref_samples && len < mref_samples + mref_samples / 8, "%s: length %d, not %d", name, (int)len, mref_samples);
    short *pcm = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(mref_samples + 1000) * wf.nBlockAlign), one[2];
    while (at <= mref_samples && AVIStreamRead(as, at, 1000, pcm + at * mref_ch, 1000 * wf.nBlockAlign, &bytes, &samples) == 0 && samples > 0)
        at += samples;
    int worst = pcm_diff(pcm, ref, mref_samples * mref_ch);
    CHECK(at == mref_samples && worst <= 1, "%s: %d samples, differs by %d", name, (int)at, worst);
    at = mref_samples / 2;
    CHECK(AVIStreamRead(as, at, 1, one, sizeof one, &bytes, &samples) == 0 && samples == 1 && one[0] == pcm[at * mref_ch],
          "%s: a sample in the middle", name);
    HeapFree(GetProcessHeap(), 0, pcm);
    HeapFree(GetProcessHeap(), 0, mref);
    AVIStreamRelease(as);
    AVIFileRelease(f);

    /* MCI: time and position are the sound's */
    CHECK(mci("open %s alias m", name) == 0 && mci("set m time format ms") == 0 && mci("status m length") == 0, "MCI open %s", name);
    DWORD ms = atoi_(mci_out);
    CHECK(ms >= 1000 && ms < 1200, "%s: %d ms", name, (int)ms);
    DWORD t0 = GetTickCount();
    CHECK(mci("play m wait") == 0, "play %s", name);
    DWORD took = GetTickCount() - t0;
    CHECK(took >= 900 && took < 8000, "a play of %s took %d ms", name, (int)took);
    CHECK(mci("status m position") == 0 && atoi_(mci_out) + 60 >= ms, "%s: ends at %s of %d ms", name, mci_out, (int)ms);
    CHECK(mci("close m") == 0, "close %s", name);
    note("%s: within %d, played in %d ms", name, worst, (int)took);
}

/* MCIWnd: RLE.AVI in a child window with its play bar */
static void test_mciwnd(void)
{
    HWND w = MCIWndCreateA(win, NULL, WS_CHILD | WS_VISIBLE | MCIWNDF_NOMENU | MCIWNDF_NOTIFYMODE, "RLE.AVI");
    CHECK(w != NULL, "MCIWndCreate");
    char b[64];
    CHECK(GetClassNameA(w, b, sizeof b) && is(b, "MCIWndClass"), "MCIWnd class %s", b);
    CHECK(MCIWndGetDeviceID(w) != 0 && MCIWndCanPlay(w) && MCIWndCanWindow(w), "MCIWnd device");
    CHECK(MCIWndGetLength(w) == 8 && MCIWndGetStart(w) == 0 && MCIWndGetEnd(w) == 8, "MCIWnd length %d", (int)MCIWndGetLength(w));
    MCIWndGetDevice(w, b, sizeof b);
    CHECK(is(b, "digitalvideo"), "MCIWnd device type %s", b);
    MCIWndGetFileName(w, b, sizeof b);
    CHECK(is(b, "RLE.AVI"), "MCIWnd file %s", b);
    RECT r;
    GetClientRect(w, &r);
    CHECK(r.right == 128 && r.bottom > 96, "MCIWnd client %dx%d", (int)r.right, (int)r.bottom);
    CHECK(MCIWndGetDest(w, &r) == 0 && r.right - r.left == 128 && r.bottom - r.top == 96, "MCIWnd destination");
    CHECK(MCIWndGetMode(w, b, sizeof b) == MCI_MODE_STOP && is(b, "stopped"), "MCIWnd mode %s", b);
    CHECK(MCIWndPlay(w) == 0, "MCIWndPlay");
    DWORD t0 = GetTickCount();
    int saw_play = 0;
    while (GetTickCount() - t0 < 8000) {
        pump();
        LONG mode = MCIWndGetMode(w, NULL, 0);
        if (mode == MCI_MODE_PLAY)
            saw_play = 1;
        else if (saw_play)
            break;
        Sleep(20);
    }
    CHECK(saw_play && MCIWndGetMode(w, NULL, 0) == MCI_MODE_STOP, "MCIWnd play did not end");
    CHECK(MCIWndGetPosition(w) == 7, "MCIWnd position %d", (int)MCIWndGetPosition(w));
    CHECK(MCIWndHome(w) == 0 && MCIWndGetPosition(w) == 0, "MCIWndHome");
    CHECK(MCIWndUseTime(w) == 0 && MCIWndGetLength(w) == 800, "MCIWnd length in ms %d", (int)MCIWndGetLength(w));
    CHECK(MCIWndSendString(w, "seek to 400") == 0 && MCIWndGetPositionString(w, b, sizeof b) == 400 && is(b, "400"),
          "MCIWndSendString seek: %s", b);
    CHECK(MCIWndStep(w, 1) == 0, "MCIWndStep");
    MCIWndDestroy(w);
    CHECK(!IsWindow(w), "MCIWndDestroy");
    note("MCIWnd: played RLE.AVI");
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
    /* the videos are next to the program (C:\VIDEO on the test disk) */
    char dir[MAX_PATH];
    DWORD dn = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (dn && dir[dn - 1] != '\\' && dir[dn - 1] != '/')
        dn--;
    if (dn && GetCurrentDirectoryA(sizeof home, home)) {
        dir[dn > 3 ? dn - 1 : dn] = 0;
        SetCurrentDirectoryA(dir);
    }
    int avi_only = has(cmd, 'a');
    test_start();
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
    if (has(cmd, 's')) {
        test_screen();
        AVIFileExit();
        DestroyWindow(win);
        note("PASS");
        finish(0);
    }
    test_names();
    for (unsigned i = 0; i < sizeof vidchecks / sizeof *vidchecks; i++)
        test_file(&vidchecks[i]);
    test_icm();
    test_iv32();
    test_drawdib();
    test_acm_info();
    for (unsigned i = 0; i < sizeof vidchecks / sizeof *vidchecks; i++)
        test_acm(&vidchecks[i]);
    test_mapper(&vidchecks[0], 0);
    test_mapper(&vidchecks[1], 1);
    pump();
    test_mci();
    test_screen();
    if (avi_only)
        note("AVI only: skipping MPEG-1 and handler registration");
    else
        test_mpeg(), test_mp3_file("JOINT.MP3", "JOINT.REF", 44100), test_mp3_file("LOW.MP3", "LOW.REF", 11025);
    if (on_w98rw)                       /* SE has no MP3 codec for ACM */
        test_acm_mp3();
    test_mciwnd();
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
