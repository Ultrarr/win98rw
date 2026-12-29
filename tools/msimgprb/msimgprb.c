/* MSIMGPRB.EXE - what MSIMG32's AlphaBlend, TransparentBlt and GradientFill
 * answer and draw, on Windows 98 and win98rw. Every case draws in DIB
 * sections and logs
 *   MSIMG <case> <crc32 of the destination's bits> <answer> <last error>
 * Groups: /G:args wrong and unusual arguments, /G:table the arithmetic of
 * the blend, /G:shapes gradients one by one, /G:random random calls of all
 * three between all depths (/N:count, /S:first), /G:parts pictures drawn in
 * parts and in a window, /G:bitmap (only when asked for) the random calls into a bitmap like
 * the screen, /G:time what they cost.
 * /D logs the pixels of every case (the random ones with the call).
 * The log goes to C:\MSIMGPRB.LOG and to port E9h, the emulator's debug
 * console; with /T to port E9h alone. With /C all but the times are
 * checked against msimgref.h, what Windows 98 SE logged, ending
 * "MSIMGPRB: PASS" or "MSIMGPRB: FAIL" (docs/cleanroom/msimg32.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include "msimgref.h"
#define CASE_NUMBERS
#include "../../tests/lib/cases.h"

static BOOL (WINAPI *alpha_blend)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
static BOOL (WINAPI *transparent)(HDC, int, int, int, int, HDC, int, int, int, int, UINT);
static BOOL (WINAPI *gradient)(HDC, TRIVERTEX *, ULONG, void *, ULONG, ULONG);

static int dump;

/* ------------------------------------------------------------ surfaces */
struct surface {
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
    BYTE *bits;
    int w, h, bpp, pitch;
    int kept;                   /* a bitmap like the screen: bits is our copy (surface_put, surface_get) */
};
enum { D1, D4, D8, D555, D565, D24, D32, DEPTHS, SCREEN = DEPTHS };
static const char *const depth_name[DEPTHS + 1] = { "1", "4", "8", "555", "565", "24", "32", "ddb" };
static const BYTE depth_bits[DEPTHS] = { 1, 4, 8, 16, 16, 24, 32 };

static DWORD seed;
static DWORD rnd(DWORD n)
{
    seed = seed * 1664525 + 1013904223;
    return (seed >> 8) % n;
}

static void surface_get(const struct surface *s) { if (s->kept) GetBitmapBits(s->bmp, s->pitch * s->h, s->bits); }
static void surface_put(const struct surface *s) { if (s->kept) SetBitmapBits(s->bmp, (DWORD)(s->pitch * s->h), s->bits); }

static void surface_make(struct surface *s, int depth, int w, int h)
{
    s->kept = depth == SCREEN;
    if (s->kept) {
        HDC scr = GetDC(NULL);
        s->dc = CreateCompatibleDC(scr);
        s->bmp = CreateCompatibleBitmap(scr, w, h);
        s->bpp = GetDeviceCaps(scr, BITSPIXEL);
        ReleaseDC(NULL, scr);
        s->old = SelectObject(s->dc, s->bmp);
        s->w = w;
        s->h = h;
        s->pitch = (w * s->bpp + 15) / 16 * 2;
        s->bits = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (DWORD)(s->pitch * h));
        return;
    }
    static struct { BITMAPINFOHEADER h; DWORD c[256]; } bi;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = depth_bits[depth];
    if (depth == D565) {
        bi.h.biCompression = BI_BITFIELDS;
        bi.c[0] = 0xF800; bi.c[1] = 0x7E0; bi.c[2] = 0x1F;
    } else if (depth == D1) {
        bi.c[1] = 0xFFFFFF;
    } else if (depth == D4) {
        for (int i = 0; i < 16; i++)
            bi.c[i] = (i & 4 ? i & 8 ? 0xFF0000 : 0x800000 : 0) | (i & 2 ? i & 8 ? 0xFF00 : 0x8000 : 0) | (i & 1 ? i & 8 ? 0xFF : 0x80 : 0);
        bi.c[7] = 0xC0C0C0;
        bi.c[8] = 0x808080;
    } else if (depth == D8) {                   /* a cube of 6 x 6 x 6 and greys */
        for (int i = 0; i < 216; i++)
            bi.c[i] = (DWORD)(i / 36 * 51) << 16 | (DWORD)(i / 6 % 6 * 51) << 8 | (DWORD)(i % 6 * 51);
        for (int i = 216; i < 256; i++)
            bi.c[i] = (DWORD)((i - 216) * 6 + 3) * 0x10101;
    }
    s->dc = CreateCompatibleDC(NULL);
    s->bmp = CreateDIBSection(s->dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&s->bits, NULL, 0);
    s->old = SelectObject(s->dc, s->bmp);
    s->w = w;
    s->h = h;
    s->bpp = depth_bits[depth];
    s->pitch = (w * s->bpp + 31) / 32 * 4;
    if (!s->bits) {
        note("MSIMGPRB: no DIB section");
        ExitProcess(2);
    }
}
static void surface_free(struct surface *s)
{
    SelectObject(s->dc, s->old);
    DeleteDC(s->dc);
    DeleteObject(s->bmp);
    if (s->kept)
        HeapFree(GetProcessHeap(), 0, s->bits);
}
static void surface_noise(struct surface *s)
{
    for (int i = 0; i < s->pitch * s->h; i++)
        s->bits[i] = (BYTE)rnd(256);
    surface_put(s);
}
static void surface_fill(struct surface *s, BYTE v)
{
    memset(s->bits, v, (size_t)(s->pitch * s->h));
    surface_put(s);
}
static void hex_rows(const struct surface *s, const char *what)
{
    static char b[2100];
    for (int y = 0; y < s->h; y++) {
        const BYTE *p = s->bits + (s->kept ? y : s->h - 1 - y) * s->pitch;       /* the top row first */
        int n = (s->w * s->bpp + 7) / 8, k = wsprintfA(b, "%s%02d ", what, y);
        for (int i = 0; i < n && k < 2080; i++) {
            b[k++] = "0123456789abcdef"[p[i] >> 4];
            b[k++] = "0123456789abcdef"[p[i] & 15];
        }
        b[k] = 0;
        note(b);
    }
}

/* ------------------------------------------- calls that may fault */
static void *guard_jmp[5];
static DWORD guard_code;
static EXCEPTION_DISPOSITION __cdecl guard_handler(EXCEPTION_RECORD *e, void *f, CONTEXT *c, void *d);
static void __attribute__((noreturn, used)) guard_back(void) { __builtin_longjmp(guard_jmp, 1); }
static EXCEPTION_DISPOSITION __cdecl guard_handler(EXCEPTION_RECORD *e, void *f, CONTEXT *c, void *d)
{
    guard_code = e->ExceptionCode;
    c->Eip = (DWORD)guard_back;
    return ExceptionContinueExecution;
}
/* The handler's record has to be on the stack. */
struct job { int kind; HDC d, s; int dx, dy, dw, dh, sx, sy, sw, sh; DWORD v; TRIVERTEX *t; ULONG nt; void *m; ULONG nm, mode; };
static BOOL do_job(const struct job *j)
{
    if (j->kind == 0) {
        BLENDFUNCTION f;
        memcpy(&f, &j->v, 4);
        return alpha_blend(j->d, j->dx, j->dy, j->dw, j->dh, j->s, j->sx, j->sy, j->sw, j->sh, f);
    }
    if (j->kind == 1)
        return transparent(j->d, j->dx, j->dy, j->dw, j->dh, j->s, j->sx, j->sy, j->sw, j->sh, j->v);
    return gradient(j->d, j->t, j->nt, j->m, j->nm, j->mode);
}
static int __attribute__((noinline)) guarded(const struct job *j)
{
    volatile DWORD rec[2];
    volatile int r;
    rec[1] = (DWORD)guard_handler;
    __asm__ volatile("movl %%fs:0, %%eax\n movl %%eax, %0\n movl %1, %%eax\n movl %%eax, %%fs:0" : "=m"(rec[0]) : "r"(&rec[0]) : "eax");
    guard_code = 0;
    if (!__builtin_setjmp(guard_jmp))
        r = do_job(j);
    else
        r = -1;
    __asm__ volatile("movl %0, %%eax\n movl %%eax, %%fs:0" :: "m"(rec[0]) : "eax");
    return r;
}

/* ---------------------------------------------------------- the lines */
static char text[300];
static void result(const char *name, const struct surface *d, int r, DWORD err, DWORD sum)
{
    char e[16], a[16];
    if (err == 0x5A5A || (r && !guard_code))    /* what a call that worked leaves there says nothing */
        lstrcpyA(e, "-");
    else
        wsprintfA(e, "%lu", err);
    if (guard_code)
        wsprintfA(a, "fault%08lx", guard_code);
    else
        wsprintfA(a, "%d", r);
    DWORD s = d ? crc32(d->bits, (DWORD)(d->pitch * d->h)) : sum;
    wsprintfA(text, "MSIMG %s %08lx %s %s", name, s, r && !guard_code ? "1" : a, e);
    if (!case_logged(crc32(text, (DWORD)lstrlenA(text))))
        return;
    wsprintfA(text, "MSIMG %s %08lx %s %s", name, s, a, e);     /* Windows 98 has more kinds of TRUE */
    note(text);
}
static void run(const char *name, const struct surface *d, const struct job *j)
{
    SetLastError(0x5A5A);
    int r = guarded(j);
    DWORD e = GetLastError();
    GdiFlush();
    surface_get(d);
    result(name, d, r, e, 0);
    if (dump)
        hex_rows(d, " d");
}

#define BF(op, flags, alpha, fmt) ((DWORD)(op) | (DWORD)(flags) << 8 | (DWORD)(alpha) << 16 | (DWORD)(fmt) << 24)

/* ------------------------------------------------------------ table */
/* d on one axis and s on the other, for each constant alpha; then the
 * alpha of the pixels */
static int tables = 17;                 /* /G:table does all the alphas */
static void table(void)
{
    struct surface d, s;
    char n[40];
    surface_make(&d, D32, 256, 256);
    surface_make(&s, D32, 256, 256);
    DWORD *q = (DWORD *)d.bits, *p = (DWORD *)s.bits;
    for (int fmt = 0; fmt < 2; fmt++)
        for (int a = 0; a < 256; a += tables) {
            for (DWORD y = 0; y < 256; y++)
                for (DWORD x = 0; x < 256; x++) {
                    q[y * 256 + x] = x * 0x01010101u;
                    p[y * 256 + x] = fmt ? y << 24 | (y * 3 / 4) << 16 | (y / 2) << 8 | y : y * 0x01010101u;
                }
            struct job j = { 0, d.dc, s.dc, 0, 0, 256, 256, 0, 0, 256, 256, BF(0, 0, a, fmt), 0, 0, 0, 0, 0 };
            wsprintfA(n, "table-%d-%d", fmt, a);
            int show = dump && (a == 0 || a == 1 || a == 77 || a == 128 || a == 200 || a == 254 || a == 255), all_ = dump;
            dump = 0;
            run(n, &d, &j);
            dump = all_;
            if (show)
                for (int y = 0; y < 256; y += 15) {
                    struct surface o = d;
                    o.bits += y * d.pitch;
                    o.h = 1;
                    wsprintfA(n, " s%d,", y);
                    hex_rows(&o, n);
                }
        }
    surface_free(&d);
    surface_free(&s);
}

/* ------------------------------------------------------------- args */
static struct surface D, S;
static void fresh(int dd, int sd)
{
    if (D.dc) {
        surface_free(&D);
        surface_free(&S);
    }
    surface_make(&D, dd, 16, 8);
    surface_make(&S, sd, 16, 8);
    seed = 99;
    surface_noise(&S);
    surface_fill(&D, 0x55);
}
/* A bitmap like the screen, white, and a source in the eight colours every
 * depth has; what is drawn is logged as a letter for each of these, so the
 * lines are the same at all depths. */
static void fresh8(int sd)
{
    fresh(SCREEN, sd);
    seed = 99;                          /* noise takes more numbers the deeper the screen is */
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 16; x++) {
            DWORD c = rnd(8);
            SetPixel(S.dc, x, y, RGB(c & 4 ? 255 : 0, c & 2 ? 255 : 0, c & 1 ? 255 : 0));
        }
    PatBlt(D.dc, 0, 0, 16, 8, WHITENESS);
}
static void run8(const char *name, const struct job *j)
{
    static char art[8][17];
    SetLastError(0x5A5A);
    int r = guarded(j);
    DWORD e = GetLastError(), sum = ~0u;
    GdiFlush();
    SelectClipRgn(D.dc, NULL);
    SetMapMode(D.dc, MM_TEXT);
    SetWindowOrgEx(D.dc, 0, 0, NULL);
    SetViewportOrgEx(D.dc, 0, 0, NULL);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 16; x++) {
            COLORREF c = GetPixel(D.dc, x, y);
            int k = 0;
            for (int i = 0; i < 3; i++) {
                int v = (int)(c >> 8 * i & 255);
                k = v >= 0xC0 ? k | 4 >> i : v <= 0x40 ? k : 8;
                if (k & 8)
                    break;
            }
            art[y][x] = (char)(k & 8 ? '?' : k == 7 ? '.' : 'a' + k);
        }
        sum = crc(sum, art[y], 16);
    }
    result(name, NULL, r, e, ~sum);
    if (dump)
        for (int y = 0; y < 8; y++)
            note(art[y]);
}
#define TRY8(name, sd, change, ...) do { fresh8(sd); struct job j = __VA_ARGS__; change; run8(name, &j); } while (0)
#define TRY(name, dd, sd, change, ...) do { fresh(dd, sd); struct job j = __VA_ARGS__; change; \
        if (dump) hex_rows(&S, " s"); \
        run(name, &D, &j); } while (0)
static void args(void)
{
    char n[60];
    TRIVERTEX v[4] = { { 1, 1, 0xFF00, 0, 0, 0 }, { 13, 6, 0, 0xFF00, 0x8000, 0x4000 }, { 3, 7, 0, 0, 0xFF00, 0xFF00 }, { 14, 2, 0x1234, 0x5678, 0x9ABC, 0xDEF0 } };
    GRADIENT_RECT r1[2] = { { 0, 1 }, { 2, 3 } };
    GRADIENT_TRIANGLE t1[1] = { { 0, 1, 2 } }, far_t[1] = { { 0, 1, 9 } };
    GRADIENT_RECT far1[2] = { { 0, 1 }, { 2, 4 } }, far0[2] = { { 4, 1 }, { 2, 3 } }, one[1] = { { 1, 1 } };
    static const char *const kind[2] = { "alpha", "transp" };
    static const char *const from[2] = { "dib", "ddb" };
    for (int q = 0; q < 4; q++) {
        const int k = q & 1, sd = q & 2 ? SCREEN : D32;
        DWORD c = k ? 0xFF : BF(0, 0, 255, 0);
#define A(name, ...) do { wsprintfA(n, "%s-%s-%s", kind[k], from[q >> 1], name); \
        TRY8(n, sd, { __VA_ARGS__; }, { k, D.dc, S.dc, 1, 1, 8, 5, 2, 2, 8, 5, c, 0, 0, 0, 0, 0 }); } while (0)
        A("plain", (void)0);
        A("no-dst", j.d = NULL);
        A("no-src", j.s = NULL);
        A("bad-dst", j.d = (HDC)0x1234);
        A("bad-src", j.s = (HDC)0x1234);
        A("same", j.s = j.d);
        A("same-over", { j.s = j.d; j.sx = 9; j.sw = 6; j.dw = 6; });
        A("zero-dw", j.dw = 0);
        A("zero-dh", j.dh = 0);
        A("zero-sw", j.sw = 0);
        A("zero-sh", j.sh = 0);
        A("neg-dw", { j.dx = 9; j.dw = -8; });
        A("neg-dh", { j.dy = 6; j.dh = -5; });
        A("neg-sw", { j.sx = 10; j.sw = -8; });
        A("neg-sh", { j.sy = 7; j.sh = -5; });
        A("neg-both", { j.sx = 10; j.sw = -8; j.dx = 9; j.dw = -8; });
        A("src-left", j.sx = -1);
        A("src-top", j.sy = -1);
        A("src-right", j.sx = 9);
        A("src-bottom", j.sy = 4);
        A("src-edge", { j.sx = 8; j.sy = 3; });
        A("dst-left", j.dx = -3);
        A("dst-top", j.dy = -2);
        A("dst-right", j.dx = 12);
        A("dst-out", j.dx = 100);
        A("dst-out-src-out", { j.dx = 100; j.sx = 100; });
        A("grow", { j.sw = 4; j.sh = 2; });
        A("shrink", { j.dw = 4; j.dh = 2; });
        A("grow-odd", { j.sw = 3; j.sh = 4; });
        A("shrink-odd", { j.dw = 5; j.dh = 3; });
        A("map-dst", { SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 2, 1, NULL); SetViewportExtEx(D.dc, 1, 1, NULL); });
        A("map-src", { SetMapMode(S.dc, MM_ANISOTROPIC); SetWindowExtEx(S.dc, 2, 1, NULL); SetViewportExtEx(S.dc, 1, 1, NULL); });
        A("map-both", { SetMapMode(S.dc, MM_ANISOTROPIC); SetWindowExtEx(S.dc, 2, 1, NULL); SetViewportExtEx(S.dc, 1, 1, NULL);
                        SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 2, 1, NULL); SetViewportExtEx(D.dc, 1, 1, NULL); });
        A("map-flip", { SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 1, 1, NULL); SetViewportExtEx(D.dc, 1, -1, NULL); SetViewportOrgEx(D.dc, 0, 7, NULL); });
        A("org", { SetViewportOrgEx(D.dc, 2, 1, NULL); SetWindowOrgEx(S.dc, 1, 1, NULL); });
        A("clip", IntersectClipRect(D.dc, 3, 2, 6, 5));
        A("clip-all", IntersectClipRect(D.dc, 12, 7, 14, 8));
        A("clip-src", IntersectClipRect(S.dc, 3, 3, 5, 5));
        A("clip-region", { HRGN r = CreateEllipticRgn(0, 0, 12, 8); SelectClipRgn(D.dc, r); DeleteObject(r); });
        A("info-dst", j.d = CreateICA("DISPLAY", NULL, NULL, NULL));
        A("mf-dst", j.d = CreateMetaFileA(NULL));
        A("emf-dst", j.d = CreateEnhMetaFileA(NULL, NULL, NULL, NULL));
        A("emf-src", j.s = CreateEnhMetaFileA(NULL, NULL, NULL, NULL));
        A("stretch-mode", { SetStretchBltMode(D.dc, HALFTONE); j.dw = 4; j.dh = 2; });
        A("stretch-mode1", { SetStretchBltMode(D.dc, BLACKONWHITE); j.dw = 4; j.dh = 2; });
        A("default-src", { SelectObject(S.dc, S.old); });
        A("default-src1", { SelectObject(S.dc, S.old); j.sx = j.sy = 0; j.sw = j.sh = 1; });
    }
    {
        const int k = 0, q = 0, sd = D32;
        const DWORD c = BF(0, 0, 255, 0);
        A("op1", j.v = BF(1, 0, 255, 0));
        A("op255", j.v = BF(255, 0, 255, 0));
        A("flags1", j.v = BF(0, 1, 255, 0));
        A("flags255", j.v = BF(0, 255, 255, 0));
        for (int f = 1; f < 256; f = f * 2 + (f == 4))
            for (int sd = D24; sd <= D32; sd++) {
                wsprintfA(n, "alpha-fmt%d-%s", f, depth_name[sd]);
                TRY8(n, sd, (void)0, { 0, D.dc, S.dc, 1, 1, 8, 5, 2, 2, 8, 5, BF(0, 0, 255, f), 0, 0, 0, 0, 0 });
            }
        for (int sd = 0; sd < DEPTHS; sd++) {
            wsprintfA(n, "alpha-px-%s", depth_name[sd]);
            TRY8(n, sd, (void)0, { 0, D.dc, S.dc, 1, 1, 8, 5, 2, 2, 8, 5, BF(0, 0, 255, 1), 0, 0, 0, 0, 0 });
        }
        A("sca0", j.v = BF(0, 0, 0, 0));
        A("sca255", j.v = BF(0, 0, 255, 0));
    }
    for (DWORD hi = 0; hi < 5; hi++) {          /* the kinds of COLORREF, and a source with something in the fourth byte */
        wsprintfA(n, "transp-key%lu", hi);
        TRY8(n, D32, { for (int i = 0; i < 128; i++) ((DWORD *)S.bits)[i] |= (DWORD)i << 24; },
             { 1, D.dc, S.dc, 1, 1, 14, 6, 1, 1, 14, 6, hi == 1 ? 0x01000001 : 0xFF0000 | hi << 24, 0, 0, 0, 0, 0 });
    }
#define G(name, ...) do { wsprintfA(n, "grad-%s", name); \
        TRY(n, D32, D32, { __VA_ARGS__; }, { 2, D.dc, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0, v, 4, r1, 1, GRADIENT_FILL_RECT_H }); } while (0)
    G("h", (void)0);
    G("v", j.mode = GRADIENT_FILL_RECT_V);
    G("two", j.nm = 2);
    G("tri", { j.mode = GRADIENT_FILL_TRIANGLE; j.m = t1; });
    G("mode3", j.mode = 3);
    G("mode4", j.mode = 4);
    G("mode-high", j.mode = 0x10000000);
    G("mode-op", j.mode = 0x100);
    G("no-dc", j.d = NULL);
    G("bad-dc", j.d = (HDC)0x1234);
    G("no-vertex", j.nt = 0);
    G("one-vertex", j.nt = 1);
    G("no-mesh", j.nm = 0);
    G("null-mesh", j.m = NULL);
    G("null-vertex", j.t = NULL);
    G("null-both", { j.m = NULL; j.t = NULL; j.nm = j.nt = 0; });
    G("index", { j.m = far1; j.nm = 2; });
    G("index0", { j.m = far0; j.nm = 2; });
    G("tri-index", { j.m = far_t; j.mode = 2; });
    G("same-vertex", j.m = one);
    G("info", j.d = CreateICA("DISPLAY", NULL, NULL, NULL));
    G("mf", j.d = CreateMetaFileA(NULL));
    G("emf", j.d = CreateEnhMetaFileA(NULL, NULL, NULL, NULL));
    G("clip", IntersectClipRect(D.dc, 3, 2, 6, 5));
    G("tri-clip", { IntersectClipRect(D.dc, 3, 2, 6, 5); j.mode = GRADIENT_FILL_TRIANGLE; j.m = t1; });
    G("map", { SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 2, 1, NULL); SetViewportExtEx(D.dc, 1, 1, NULL); });
    G("map-tri", { SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 2, 1, NULL); SetViewportExtEx(D.dc, 1, 1, NULL); j.mode = GRADIENT_FILL_TRIANGLE; j.m = t1; });
    G("map-flip", { SetMapMode(D.dc, MM_ANISOTROPIC); SetWindowExtEx(D.dc, 1, 1, NULL); SetViewportExtEx(D.dc, -1, 1, NULL); SetViewportOrgEx(D.dc, 15, 0, NULL); });
    G("org", { SetViewportOrgEx(D.dc, 2, 1, NULL); SetWindowOrgEx(D.dc, 1, 1, NULL); });
    G("rop2", { SetROP2(D.dc, R2_XORPEN); });
}

/* ----------------------------------------------------------- shapes */
static void shape(const char *name, int depth, int w, int h, const TRIVERTEX *v, int mode, int clip)
{
    struct surface d;
    char n[60];
    TRIVERTEX t[3];
    GRADIENT_TRIANGLE m = { 0, 1, 2 };
    memcpy(t, v, sizeof t);
    surface_make(&d, depth, w, h);
    surface_fill(&d, 0x55);
    if (clip)
        IntersectClipRect(d.dc, 5, 3, w - 7, h - 2);
    struct job j = { 2, d.dc, NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0, t, 3, &m, 1, (ULONG)mode };
    wsprintfA(n, "%s-%s%s", name, depth_name[depth], clip ? "-clip" : "");
    run(n, &d, &j);
    surface_free(&d);
}
static void shapes(void)
{
    static const TRIVERTEX ramp[3] = { { 0, 0, 0, 0xFF00, 0x1234, 0x8000 }, { 64, 4, 0xFF00, 0, 0x5678, 0x2000 } };
    static const TRIVERTEX tiny[3] = { { 0, 0, 0, 0x0300, 0xFFFF, 0 }, { 7, 5, 0x0500, 0, 0xFF80, 0xFF00 } };
    static const TRIVERTEX back[3] = { { 40, 20, 0, 0xFF00, 0x1234, 0 }, { 3, 2, 0xFF00, 0, 0x5678, 0 } };
    static const TRIVERTEX tall[3] = { { 2, 0, 0, 0xFF00, 0x1234, 0 }, { 6, 50, 0xFF00, 0, 0x5678, 0 } };
    static const TRIVERTEX tri[4][3] = {
        { { 0, 0, 0xFF00, 0, 0, 0 }, { 30, 0, 0, 0xFF00, 0, 0 }, { 0, 20, 0, 0, 0xFF00, 0 } },
        { { 15, 0, 0xFF00, 0, 0, 0x100 }, { 30, 20, 0, 0xFF00, 0, 0x8000 }, { 0, 20, 0, 0, 0xFF00, 0xFF00 } },
        { { 3, 5, 0xFFFF, 0xFFFF, 0xFFFF, 0 }, { 35, 1, 0, 0, 0, 0 }, { 20, 22, 0x8000, 0x8000, 0x8000, 0 } },
        { { -9, -5, 0xFF00, 0, 0x8000, 0 }, { 50, 11, 0, 0xFF00, 0x8000, 0 }, { 10, 40, 0, 0, 0xFF00, 0 } } };
    static const TRIVERTEX flat[3] = { { 1, 1, 0x3300, 0x6600, 0x9900, 0 }, { 60, 3, 0x3300, 0x6600, 0x9900, 0 }, { 5, 20, 0x3300, 0x6600, 0x9900, 0 } };
    static const TRIVERTEX line[3] = { { 1, 1, 0xFF00, 0, 0, 0 }, { 11, 11, 0, 0xFF00, 0, 0 }, { 21, 21, 0, 0, 0xFF00, 0 } };
    char n[30];
    for (int d = DEPTHS - 1; d >= 0; d--)
        for (int c = 0; c < 2; c++) {
            for (int m = 0; m < 2; m++) {
                wsprintfA(n, "ramp%c", "hv"[m]); shape(n, d, 64, 8, ramp, m, c);
                wsprintfA(n, "tiny%c", "hv"[m]); shape(n, d, 16, 8, tiny, m, c);
                wsprintfA(n, "back%c", "hv"[m]); shape(n, d, 48, 24, back, m, c);
                wsprintfA(n, "tall%c", "hv"[m]); shape(n, d, 16, 48, tall, m, c);
                wsprintfA(n, "flat%c", "hv"[m]); shape(n, d, 64, 8, flat, m, c);
            }
            for (int i = 0; i < 4; i++) {
                wsprintfA(n, "tri%d", i); shape(n, d, 40, 24, tri[i], 2, c);
            }
            shape("flatt", d, 64, 24, flat, 2, c);
            shape("linet", d, 24, 24, line, 2, c);
        }
}

/* ----------------------------------------------------------- random */
static DWORD count = 400, first;
static void random_case(DWORD i, int screen)
{
    struct surface d, s;
    char n[60];
    TRIVERTEX t[6];
    ULONG mesh[6];
    seed = i * 7919 + 12345;
    for (int k = 0; k < 5; k++)
        rnd(2);
    int kind = (int)rnd(3), dd = (int)rnd(DEPTHS), sd = (int)rnd(DEPTHS);
    if (screen) {
        sd = dd == D1 ? SCREEN : sd;
        dd = SCREEN;
    }
    surface_make(&d, dd, 24, 16);
    surface_make(&s, sd, 24, 16);
    surface_noise(&d);
    surface_noise(&s);
    struct job j = { kind, d.dc, s.dc, 0, 0, 0, 0, 0, 0, 0, 0, 0, t, 6, mesh, 1, 0 };
    if (kind == 2 || (rnd(3) && !screen)) {                  /* all of both */
        j.dw = j.sw = 24;
        j.dh = j.sh = 16;
    } else {                                    /* a part of the source, stretched to all of it */
        j.dw = 24;
        j.dh = 16;
        j.sw = (int)rnd(23) + 1;
        j.sh = (int)rnd(16) + 1;
        j.sx = (int)rnd(25u - (DWORD)j.sw);
        j.sy = (int)rnd(17u - (DWORD)j.sh);
    }
    if (screen && kind < 2) {                   /* anywhere */
        j.dx = (int)rnd(20) - 5;
        j.dy = (int)rnd(14) - 4;
        if (rnd(4)) {
            j.dw = j.sw;
            j.dh = j.sh;
        } else {
            j.dw = (int)rnd(30) + 1;
            j.dh = (int)rnd(20) + 1;
        }
    }
    if (kind == 0) {
        static const BYTE often[4] = { 0, 255, 128, 1 };
        DWORD a = rnd(3) ? rnd(256) : often[rnd(4)];
        j.v = BF(0, 0, a, sd == D32 && rnd(2));
        if (j.v >> 24 && i % 4) {               /* colours times alpha, as documented; a quarter are not */
            BYTE *p = s.bits;
            for (int k = 0; k < 24 * 16; k++, p += 4)
                for (int c = 0; c < 3; c++)
                    p[c] = (BYTE)(p[c] * p[3] / 255);
        }
    } else if (kind == 1) {
        if (sd >= D555)                         /* few colours, so that some are the key */
            for (int k = 0; k < s.pitch * s.h; k++)
                s.bits[k] &= 0x81;
        surface_put(&s);
        j.v = rnd(8) ? GetPixel(s.dc, j.sx + (int)rnd((DWORD)j.sw), j.sy + (int)rnd((DWORD)j.sh)) : rnd(0x1000000);
    } else {
        for (int k = 0; k < 6; k++) {
            t[k].x = (LONG)rnd(40) - 8;
            t[k].y = (LONG)rnd(30) - 7;
            t[k].Red = (COLOR16)rnd(65536);
            t[k].Green = (COLOR16)rnd(65536);
            t[k].Blue = (COLOR16)rnd(65536);
            t[k].Alpha = (COLOR16)rnd(65536);
            mesh[k] = (ULONG)k;
        }
        j.mode = rnd(3);
        j.nm = 1 + rnd(2);
    }
    if ((kind == 2 || screen) && !rnd(4))
        IntersectClipRect(d.dc, (int)rnd(12), (int)rnd(8), 12 + (int)rnd(12), 8 + (int)rnd(8));
    if (dump) {
        wsprintfA(text, " kind %d %s to %s d %d,%d %dx%d s %d,%d %dx%d v %08lx mode %lu mesh %lu", kind, depth_name[sd], depth_name[dd],
                  j.dx, j.dy, j.dw, j.dh, j.sx, j.sy, j.sw, j.sh, j.v, j.mode, j.nm);
        note(text);
        if (kind < 2)
            hex_rows(&s, " s");
        else
            for (int k = 0; k < 6; k++) {
                wsprintfA(text, " t%d %ld,%ld %04x %04x %04x %04x", k, t[k].x, t[k].y, t[k].Red, t[k].Green, t[k].Blue, t[k].Alpha);
                note(text);
            }
        hex_rows(&d, " b");
    }
    wsprintfA(n, "%c%lu", screen ? 'b' : 'r', i);
    run(n, &d, &j);
    surface_free(&d);
    surface_free(&s);
}

/* ---------------------------------------------------------- the parts */
static int equal(const BYTE *a, const BYTE *b, size_t n)
{
    while (n && *a == *b)
        a++, b++, n--;
    return !n;
}
/* A picture drawn in two parts, by clip regions of any shape and as two
 * rectangles, is the one drawn at once. Windows 98 cannot do that in a DIB
 * section. A surface blended over itself takes what was there before. */
static void parts(void)
{
    struct surface d[3], s;
    char n[40];
    for (DWORD i = 0; i < 63; i++) {
        const int kind = (int)i % 3, dd = (int)(i / 3) % DEPTHS, sd = i % 4 == 3 && kind == 0 ? D32 : (int)(i % 5) + D8 > D32 ? D32 : (int)(i % 5) + D8;
        TRIVERTEX t[3] = { { -3, -2, 0xFFFF, 0, 0x4000, 0 }, { 50, 6, 0, 0xFFFF, 0x8000, 0xFFFF }, { 7, 30, 0x1234, 0x8765, 0, 0x8000 } };
        GRADIENT_TRIANGLE m = { 0, 1, 2 };
        seed = i;
        surface_make(&s, sd, 40, 24);
        surface_noise(&s);
        for (int k = 0; k < 3; k++) {
            surface_make(&d[k], dd, 40, 24);
            seed = i + 1000;
            surface_noise(&d[k]);
        }
        struct job j = { kind, d[0].dc, s.dc, 0, 0, 40, 24, 0, 0, 40, 24, kind ? GetPixel(s.dc, 5, 5) : BF(0, 0, 40 + i * 3, sd == D32), t, 3, &m, 1, i / 21 };
        do_job(&j);
        HRGN round = CreateEllipticRgn(3, 2, 33, 21), rest = CreateRectRgn(0, 0, 40, 24);
        CombineRgn(rest, rest, round, RGN_DIFF);
        j.d = d[1].dc;
        SelectClipRgn(j.d, round);
        do_job(&j);
        SelectClipRgn(j.d, rest);
        do_job(&j);
        DeleteObject(round);
        DeleteObject(rest);
        j.d = d[2].dc;
        if (kind < 2) {
            j.dw = j.sw = 13;
            do_job(&j);
            j.dx = j.sx = 13;
            j.dw = j.sw = 27;
            do_job(&j);
        } else {
            IntersectClipRect(j.d, 0, 0, 13, 24);
            do_job(&j);
            SelectClipRgn(j.d, NULL);
            IntersectClipRect(j.d, 13, 0, 40, 24);
            do_job(&j);
        }
        GdiFlush();
        for (int k = 1; k < 3; k++) {
            wsprintfA(n, "parts-%lu-%s", i, k == 1 ? "region" : "halves");
            guard_code = 0;
            result(n, NULL, equal(d[0].bits, d[k].bits, (size_t)(d[k].pitch * 24)), 0x5A5A, 0);
        }
        if (kind < 2) {                         /* over itself: d[0] from a copy of its own bits */
            memcpy(d[1].bits, d[0].bits, (size_t)(d[0].pitch * 24));
            SelectClipRgn(d[1].dc, NULL);
            struct job o = { kind, d[0].dc, d[1].dc, 5, 3, 30, 20, 2, 1, 30, 20, j.v, NULL, 0, NULL, 0, 0 };
            o.v = kind ? GetPixel(d[1].dc, 9, 9) : BF(0, 0, 40 + i * 3, 0);
            SelectClipRgn(d[2].dc, NULL);
            memcpy(d[2].bits, d[0].bits, (size_t)(d[0].pitch * 24));
            do_job(&o);
            o.d = o.s = d[2].dc;
            do_job(&o);
            GdiFlush();
            wsprintfA(n, "parts-%lu-itself", i);
            result(n, NULL, equal(d[0].bits, d[2].bits, (size_t)(d[0].pitch * 24)), 0x5A5A, 0);
        }
        for (int k = 0; k < 3; k++)
            surface_free(&d[k]);
        surface_free(&s);
    }
}

/* What a window shows is what a bitmap like the screen gets. The gradients'
 * pattern starts in the window's corner, not in the screen's: so it is for
 * a window off the grid of 8 points, too. */
static void windows(void)
{
    static const char *const kind[3] = { "alpha", "transp", "grad" };
    struct surface s, d, back;
    char n[40];
    surface_make(&s, D32, 40, 24);
    seed = 7;
    surface_noise(&s);
    for (int at = 0; at < 2; at++) {
        HWND w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE, at ? 101 : 104, at ? 57 : 56, 40, 24, NULL, NULL,
                                 GetModuleHandleA(NULL), NULL);
        MSG m;
        for (int i = 0; i < 10; i++) {
            while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessageA(&m);
            Sleep(10);
        }
        HDC win = GetDC(w);
        for (int k = 0; k < 3; k++) {
            TRIVERTEX t[2] = { { 2, 1, 0x1000, 0xF000, 0x8000, 0 }, { 37, 20, 0xE000, 0x2000, 0x1234, 0 } };
            GRADIENT_RECT g = { 0, 1 };
            surface_make(&d, SCREEN, 40, 24);
            surface_make(&back, SCREEN, 40, 24);
            struct job j = { k, d.dc, s.dc, 3, 2, 30, 20, 1, 1, 30, 20, k ? GetPixel(s.dc, 9, 9) : BF(0, 0, 99, 0), t, 2, &g, 1, 0 };
            PatBlt(d.dc, 0, 0, 40, 24, WHITENESS);
            PatBlt(win, 0, 0, 40, 24, WHITENESS);
            do_job(&j);
            j.d = win;
            do_job(&j);
            BitBlt(back.dc, 0, 0, 40, 24, win, 0, 0, SRCCOPY);
            GdiFlush();
            surface_get(&d);
            surface_get(&back);
            wsprintfA(n, "window-%d-%s", at, kind[k]);
            guard_code = 0;
            result(n, NULL, equal(d.bits, back.bits, (size_t)(d.pitch * 24)), 0x5A5A, 0);
            surface_free(&d);
            surface_free(&back);
        }
        ReleaseDC(w, win);
        DestroyWindow(w);
    }
    surface_free(&s);
}

/* ------------------------------------------------------------- time */
static void timed(const char *name, const struct job *j)
{
    LARGE_INTEGER f, a, b;
    DWORD n = 0;
    QueryPerformanceFrequency(&f);
    BOOL ok = do_job(j);
    GdiFlush();
    QueryPerformanceCounter(&a);
    do {
        do_job(j);
        GdiFlush();
        n++;
        QueryPerformanceCounter(&b);
    } while (b.LowPart - a.LowPart < f.LowPart / 4);
    wsprintfA(text, "MSIMGTIME %s: %lu us (%lu calls, %d)", name, MulDiv((int)(b.LowPart - a.LowPart), 1000000, (int)f.LowPart) / n, n, ok);
    note(text);
}
static void times(HDC screen)
{
    static const int size[3][2] = { { 16, 16 }, { 64, 64 }, { 320, 240 } };
    static const char *const what[4] = { "alpha", "alpha-px", "transp", "alpha-half" };
    char n[60];
    HDC back = CreateCompatibleDC(screen);
    HBITMAP bm = CreateCompatibleBitmap(screen, 320, 240);
    SelectObject(back, bm);
    PatBlt(back, 0, 0, 320, 240, WHITENESS);
    wsprintfA(text, "MSIMGTIME screen %dx%d %d bits", GetDeviceCaps(screen, HORZRES), GetDeviceCaps(screen, VERTRES), GetDeviceCaps(screen, BITSPIXEL));
    note(text);
    struct surface s32, d32, d16;
    surface_make(&s32, D32, 320, 240);
    surface_make(&d32, D32, 320, 240);
    surface_make(&d16, D565, 320, 240);
    seed = 5;
    surface_noise(&s32);
    for (BYTE *p = s32.bits, *e = p + 320 * 240 * 4; p < e; p += 4)
        for (int c = 0; c < 3; c++)
            p[c] = (BYTE)(p[c] * p[3] / 255);
    HDC same = CreateCompatibleDC(screen);
    HBITMAP sbm = CreateCompatibleBitmap(screen, 320, 240);
    SelectObject(same, sbm);
    BitBlt(same, 0, 0, 320, 240, s32.dc, 0, 0, SRCCOPY);
    PatBlt(same, 20, 20, 200, 100, BLACKNESS);
    HDC to[4] = { screen, back, d32.dc, d16.dc };
    static const char *const to_name[4] = { "screen", "bitmap", "dib32", "dib16" };
    for (int z = 0; z < 3; z++)
        for (int q = 0; q < 4; q++) {
            int w = size[z][0], h = size[z][1];
            for (int k = 0; k < 4; k++)
                for (int src = 0; src < 2; src++) {
                    if ((k == 1 && src) || (q > 1 && (z < 2 || k == 3)))    /* Windows 98 always takes all of a DIB section */
                        continue;
                    struct job j = { k == 2, to[q], src ? same : s32.dc, 0, 0, w, h, 0, 0, k == 3 ? w / 2 : w, k == 3 ? h / 2 : h,
                                     k == 2 ? 0 : BF(0, 0, k == 1 ? 255 : 128, k == 1), 0, 0, 0, 0, 0 };
                    wsprintfA(n, "%s %dx%d %s to %s", what[k], w, h, src ? "bitmap" : "dib32", to_name[q]);
                    timed(n, &j);
                }
            for (ULONG m = 0; m < 3; m++) {
                TRIVERTEX v[3] = { { 0, 0, 0, 0, 0x8000, 0 }, { w, h, 0xA600, 0xCA00, 0xF000, 0 }, { 0, h, 0xFF00, 0, 0, 0 } };
                GRADIENT_TRIANGLE t = { 0, 1, 2 };
                struct job j = { 2, to[q], NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0, v, 3, &t, 1, m };
                wsprintfA(n, "grad%c %dx%d to %s", "hvt"[m], w, h, to_name[q]);
                timed(n, &j);
            }
        }
}

/* ------------------------------------------------------------- start */
static DWORD number(const char *c, char sw, DWORD other)
{
    for (; *c; c++)
        if (*c == '/' && (c[1] & ~0x20) == sw && c[2] == ':') {
            DWORD v = 0;
            for (c += 3; *c >= '0' && *c <= '9'; c++)
                v = v * 10 + (DWORD)(*c - '0');
            return v;
        }
    return other;
}
static int asked;                       /* any /G: at all */
static int any_group(const char *g)
{
    const char *c = GetCommandLineA();
    int n = lstrlenA(g);
    asked = 0;
    for (; *c; c++)
        if (*c == '/' && (c[1] == 'G' || c[1] == 'g') && c[2] == ':') {
            asked = 1;
            int i = 0;
            while (i < n && c[3 + i] == g[i])
                i++;
            if (i == n)
                return 1;
        }
    return 0;
}
static int group(const char *g) { return any_group(g) || !asked; }

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    case_switches("MSIMGPRB", CREATE_ALWAYS);
    dump = has(cmd, 'd');
    count = number(cmd, 'N', count);
    first = number(cmd, 'S', 0);
    HMODULE m = LoadLibraryA("MSIMG32.DLL");
    if (!m) {
        note("MSIMGPRB: no MSIMG32.DLL");
        cases_end("MSIMGPRB", 0);
    }
    alpha_blend = (void *)GetProcAddress(m, "AlphaBlend");
    transparent = (void *)GetProcAddress(m, "TransparentBlt");
    gradient = (void *)GetProcAddress(m, "GradientFill");
    if (group("args")) {
        static const char *const names[5] = { "vSetDdrawflag", "AlphaBlend", "DllInitialize", "GradientFill", "TransparentBlt" };
        for (int i = 0; i < 5; i++) {
            FARPROC p = GetProcAddress(m, names[i]);
            wsprintfA(text, "MSIMG export %s %d", names[i], p && p == GetProcAddress(m, (LPCSTR)(i + 1)));
            if (case_logged(crc32(text, (DWORD)lstrlenA(text))))
                note(text);
        }
        args();
    }
    if (group("shapes"))
        shapes();
    if (group("random"))
        for (DWORD i = first; i < first + count; i++)
            random_case(i, 0);
    if (group("parts")) {
        parts();
        windows();
    }
    if (any_group("bitmap"))                    /* they depend on the screen: only when asked for */
        for (DWORD i = first; i < first + count; i++)
            random_case(i, 1);
    if (group("table")) {
        tables = asked ? 1 : tables;
        table();
    }
    if (!check && group("time"))
        times(GetDC(NULL));
    cases_end("MSIMGPRB", asked || ncase == sizeof se / sizeof se[0]);
}
