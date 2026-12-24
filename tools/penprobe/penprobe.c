/* PENPROBE.EXE - how GDI rasterizes styled and wide pens, on Windows 98
 * and win98rw. Every case draws on a fresh 40x40 32 bpp DIB section
 * (white, pen red, background colour blue) and logs the result:
 *   PEN <case> <crc32> [api results]
 * and with /A the 40 rows too ('.' white, '#' pen, 'o' background
 * colour, '?' anything else). The log goes to C:\PENPROBE.LOG (appended)
 * and to port E9h, the emulator's debug console; with /T to port E9h
 * alone. With /C every line is checked against penref.h, what Windows 98
 * SE logged (and for the cases win98rw draws a little differently, what
 * win98rw draws today), ending "PENPROBE: PASS" or "PENPROBE: FAIL"
 * (docs/cleanroom/pens.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define W 40
#define H 40
#define RED RGB(255, 0, 0)
#define BLUE RGB(0, 0, 255)

static HANDLE log_file;
static int all;
static char line[400];
static HDC dc;
static DWORD *bits;
static char extra[160];
static int check, same, known, bad;

#include "penref.h"

static void note(const char *s);

static int eq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* a PEN line's case against the reference: as Windows 98, as win98rw
 * drew it before (a known difference), or changed */
static void compare(const char *name, DWORD c)
{
    for (unsigned i = 0; i < sizeof refs / sizeof refs[0]; i++) {
        if (!eq(refs[i].name, name))
            continue;
        if (c == refs[i].w98 && eq(extra, refs[i].extra)) {
            same++;
        } else if (c == refs[i].ours && eq(extra, refs[i].extra)) {
            known++;
        } else {
            bad++;
            wsprintfA(line, "PENPROBE: %s differs: %08lx%s, Windows 98 %08lx%s", name, c, extra, refs[i].w98, refs[i].extra);
            note(line);
        }
        return;
    }
    bad++;
    wsprintfA(line, "PENPROBE: %s is not in penref.h", name);
    note(line);
}

static void compare_api(const char *l)
{
    static unsigned next;
    if (next < sizeof api_refs / sizeof api_refs[0] && eq(l, api_refs[next])) {
        same++;
    } else {
        bad++;
        note("PENPROBE: API result differs from Windows 98:");
        note(next < sizeof api_refs / sizeof api_refs[0] ? api_refs[next] : "(none)");
    }
    next++;
}

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static DWORD crc_tab[256];
static DWORD crc(const char *p, int n)
{
    DWORD c = 0xFFFFFFFF;
    while (n--)
        c = crc_tab[(c ^ (BYTE)*p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static void add(const char *fmt, DWORD a, DWORD b)
{
    int n = lstrlenA(extra);
    if (n < (int)sizeof extra - 40)
        wsprintfA(extra + n, fmt, a, b);
}

static void clear(void)
{
    for (int i = 0; i < W * H; i++)
        bits[i] = 0xFFFFFF;
    SetMapMode(dc, MM_TEXT);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetViewportOrgEx(dc, 0, 0, NULL);
    SetBkMode(dc, TRANSPARENT);
    SetBkColor(dc, BLUE);
    SetROP2(dc, R2_COPYPEN);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    SelectObject(dc, GetStockObject(BLACK_PEN));
    extra[0] = 0;
}

static void report(const char *name)
{
    static char art[H * (W + 1)];
    GdiFlush();
    char *a = art;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            DWORD v = bits[y * W + x] & 0xFFFFFF;
            *a++ = v == 0xFFFFFF ? '.' : v == 0xFF0000 ? '#' : v == 0x0000FF ? 'o' : '?';
        }
        *a++ = '|';
    }
    DWORD c = crc(art, (int)(a - art));
    wsprintfA(line, "PEN %s %08lx%s", name, c, extra);
    note(line);
    if (check)
        compare(name, c);
    if (all)
        for (int y = 0; y < H; y++) {
            lstrcpynA(line, art + y * (W + 1), W + 1);
            note(line);
        }
}

/* ------------------------------------------------------------ cases */

static HPEN use(HPEN p)
{
    HGDIOBJ o = SelectObject(dc, p);
    if (o && o != GetStockObject(BLACK_PEN))
        DeleteObject(o);
    return p;
}

static void seg(int x0, int y0, int x1, int y1)
{
    MoveToEx(dc, x0, y0, NULL);
    LineTo(dc, x1, y1);
}

/* lines in many directions: the style, the ends and the width */
static void lines(void)
{
    seg(2, 2, 37, 2);           /* right */
    seg(37, 5, 2, 5);           /* left */
    seg(2, 8, 2, 37);           /* down */
    seg(5, 37, 5, 8);           /* up */
    seg(9, 9, 37, 37);          /* 45 degrees */
    seg(9, 14, 37, 22);         /* shallow */
    seg(9, 18, 15, 37);         /* steep */
    seg(37, 10, 20, 15);        /* shallow, right to left */
}

static void poly(void)
{
    static const POINT p[] = { { 3, 3 }, { 36, 3 }, { 36, 20 }, { 3, 36 }, { 20, 36 }, { 20, 26 } };
    Polyline(dc, p, 6);
}

static const char *const style_name[] = { "solid", "dash", "dot", "dashdot", "dashdotdot", "null", "insideframe" };

static void cosmetic(void)
{
    static char name[64];
    for (int s = PS_SOLID; s <= PS_DASHDOTDOT; s++)
        for (int w = 0; w <= 2; w++) {
            for (int bk = 0; bk < 2; bk++) {
                clear();
                use(CreatePen(s, w, RED));
                SetBkMode(dc, bk ? OPAQUE : TRANSPARENT);
                lines();
                wsprintfA(name, "lines-%s-w%d%s", style_name[s], w, bk ? "-opaque" : "");
                report(name);
                clear();
                use(CreatePen(s, w, RED));
                SetBkMode(dc, bk ? OPAQUE : TRANSPARENT);
                poly();
                wsprintfA(name, "poly-%s-w%d%s", style_name[s], w, bk ? "-opaque" : "");
                report(name);
            }
        }
    /* the style goes on from one LineTo to the next */
    clear();
    use(CreatePen(PS_DASH, 1, RED));
    MoveToEx(dc, 2, 4, NULL);
    for (int x = 7; x <= 37; x += 5)
        LineTo(dc, x, 4);
    MoveToEx(dc, 2, 8, NULL);
    for (int x = 4; x <= 37; x += 2)
        LineTo(dc, x, 8);
    seg(2, 12, 37, 12);
    seg(2, 14, 37, 14);
    report("dash-lineto-chain");
    /* XOR with styled and wide pens */
    clear();
    SetROP2(dc, R2_NOTXORPEN);
    use(CreatePen(PS_DOT, 1, RED));
    lines();
    report("lines-dot-notxor");
    clear();
    SetROP2(dc, R2_NOTXORPEN);
    use(CreatePen(PS_SOLID, 5, RED));
    poly();
    report("poly-w5-notxor");
}

/* Lines through regions of many rectangles (docs/cleanroom/pens.md, "Many
 * clip rectangles"), and of few */
static void clips(void)
{
    static const char *const region_name[] = { "comb", "rows", "checks", "steps", "few" };
    static const char *const pen_name[] = { "solid", "dash", "dot-opaque", "dashdot-notxor" };
    static char name[64];
    for (int g = 0; g < 5; g++)
        for (int k = 0; k < 8; k++) {
            HRGN all_of = CreateRectRgn(0, 0, 0, 0), one = CreateRectRgn(0, 0, 0, 0);
            for (int i = 0; i < 25; i++) {
                if (g == 0)
                    SetRectRgn(one, i * 4, 0, i * 4 + 3, 40);
                else if (g == 1)
                    SetRectRgn(one, 1, i * 3, 39, i * 3 + 2);
                else if (g == 2)
                    SetRectRgn(one, i % 5 * 8 + (i / 5 & 1) * 4, i / 5 * 8, i % 5 * 8 + (i / 5 & 1) * 4 + 5, i / 5 * 8 + 8);
                else if (g == 3)
                    SetRectRgn(one, i * 3, i * 2, i * 3 + 7, i * 2 + 5);
                else
                    SetRectRgn(one, i % 2 * 20, i % 4 / 2 * 20, i % 2 * 20 + 17, i % 4 / 2 * 20 + 18);
                CombineRgn(all_of, all_of, one, RGN_OR);
            }
            clear();
            SelectClipRgn(dc, all_of);
            use(CreatePen(k / 2 == 0 ? PS_SOLID : k / 2 == 1 ? PS_DASH : k / 2 == 2 ? PS_DOT : PS_DASHDOT, 1, RED));
            if (k / 2 == 2)
                SetBkMode(dc, OPAQUE);
            if (k / 2 == 3)
                SetROP2(dc, R2_NOTXORPEN);
            if (k & 1) {
                poly();
                seg(39, 0, 0, 39);
                seg(0, 7, 39, 34);
            } else {
                lines();
                seg(38, 39, 22, 0);
            }
            SelectClipRgn(dc, NULL);
            DeleteObject(all_of);
            DeleteObject(one);
            wsprintfA(name, "%s-%s-%s", region_name[g], pen_name[k / 2], k & 1 ? "poly" : "lines");
            report(name);
        }
}

static void wide(void)
{
    static const int ws[] = { 3, 4, 5, 6, 9 };
    static char name[64];
    for (int i = 0; i < 5; i++) {
        clear();
        use(CreatePen(PS_SOLID, ws[i], RED));
        lines();
        wsprintfA(name, "lines-solid-w%d", ws[i]);
        report(name);
        clear();
        use(CreatePen(PS_SOLID, ws[i], RED));
        poly();
        wsprintfA(name, "poly-solid-w%d", ws[i]);
        report(name);
    }
    /* points and short lines */
    clear();
    use(CreatePen(PS_SOLID, 5, RED));
    seg(5, 5, 5, 5);
    seg(15, 5, 16, 5);
    seg(25, 5, 25, 6);
    seg(5, 20, 6, 21);
    seg(20, 20, 22, 20);
    use(CreatePen(PS_SOLID, 6, RED));
    seg(5, 32, 5, 32);
    seg(15, 32, 16, 32);
    use(CreatePen(PS_SOLID, 1, RED));
    seg(30, 30, 30, 30);
    report("short-wide");
}

static void shapes(void)
{
    static const int ws[] = { 1, 4, 5 };
    static const int st[] = { PS_SOLID, PS_INSIDEFRAME, PS_DASH };
    static char name[64];
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 3; i++) {
            if (st[k] == PS_DASH && ws[i] > 1)
                continue;
            clear();
            use(CreatePen(st[k], ws[i], RED));
            Rectangle(dc, 3, 3, 36, 20);
            Ellipse(dc, 3, 22, 20, 37);
            RoundRect(dc, 22, 22, 37, 37, 8, 8);
            wsprintfA(name, "shapes-%s-w%d", style_name[st[k]], ws[i]);
            report(name);
            clear();
            use(CreatePen(st[k], ws[i], RED));
            Arc(dc, 3, 3, 36, 36, 36, 3, 3, 36);
            static const POINT t[] = { { 20, 8 }, { 34, 32 }, { 6, 32 } };
            Polygon(dc, t, 3);
            wsprintfA(name, "arcpoly-%s-w%d", style_name[st[k]], ws[i]);
            report(name);
        }
    /* an even and an odd width on an even-sized box */
    clear();
    use(CreatePen(PS_INSIDEFRAME, 6, RED));
    Rectangle(dc, 2, 2, 20, 20);
    use(CreatePen(PS_SOLID, 6, RED));
    Rectangle(dc, 22, 22, 38, 38);
    use(CreatePen(PS_INSIDEFRAME, 3, RED));
    Ellipse(dc, 22, 2, 38, 18);
    use(CreatePen(PS_SOLID, 3, RED));
    Ellipse(dc, 2, 22, 18, 38);
    report("frames-6-3");
    /* with a red brush the inside meets the frame */
    clear();
    use(CreatePen(PS_SOLID, 5, BLUE));
    HBRUSH b = CreateSolidBrush(RED);
    SelectObject(dc, b);
    Rectangle(dc, 4, 4, 36, 18);
    Ellipse(dc, 4, 20, 36, 37);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    DeleteObject(b);
    report("filled-w5");
}

static void ext(void)
{
    static const DWORD caps[] = { PS_ENDCAP_ROUND, PS_ENDCAP_SQUARE, PS_ENDCAP_FLAT };
    static const DWORD joins[] = { PS_JOIN_ROUND, PS_JOIN_BEVEL, PS_JOIN_MITER };
    static const char *const cn[] = { "round", "square", "flat" };
    static const char *const jn[] = { "round", "bevel", "miter" };
    static const POINT v[] = { { 4, 6 }, { 20, 34 }, { 30, 8 }, { 36, 30 } };
    static char name[64];
    LOGBRUSH lb = { BS_SOLID, RED, 0 };
    for (int c = 0; c < 3; c++)
        for (int j = 0; j < 3; j++)
            for (int path = 0; path < 2; path++) {
                clear();
                HPEN p = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | caps[c] | joins[j], 7, &lb, 0, NULL);
                add(" h=%d", p != NULL, 0);
                if (p)
                    use(p);
                if (path) {
                    BeginPath(dc);
                    Polyline(dc, v, 4);
                    seg(4, 36, 14, 36);
                    EndPath(dc);
                    add(" stroke=%d", StrokePath(dc), 0);
                } else {
                    Polyline(dc, v, 4);
                    seg(4, 36, 14, 36);
                }
                wsprintfA(name, "ext-%s-%s%s", cn[c], jn[j], path ? "-path" : "");
                report(name);
            }
    /* a styled geometric pen, straight and in a path */
    for (int path = 0; path < 2; path++) {
        clear();
        HPEN p = ExtCreatePen(PS_GEOMETRIC | PS_DASH | PS_ENDCAP_FLAT, 3, &lb, 0, NULL);
        add(" h=%d", p != NULL, 0);
        if (p)
            use(p);
        if (path)
            BeginPath(dc);
        lines();
        if (path) {
            EndPath(dc);
            add(" stroke=%d", StrokePath(dc), 0);
        }
        report(path ? "ext-dash-w3-path" : "ext-dash-w3");
    }
    /* a geometric pen one wide, and a cosmetic ExtCreatePen */
    clear();
    HPEN p = ExtCreatePen(PS_GEOMETRIC | PS_DOT, 1, &lb, 0, NULL);
    add(" h=%d", p != NULL, 0);
    if (p)
        use(p);
    lines();
    report("ext-geo-dot-w1");
    clear();
    p = ExtCreatePen(PS_COSMETIC | PS_DASHDOT, 1, &lb, 0, NULL);
    add(" h=%d", p != NULL, 0);
    if (p)
        use(p);
    lines();
    report("ext-cos-dashdot");
    /* a wide path with the default (round) pen of CreatePen */
    clear();
    use(CreatePen(PS_SOLID, 7, RED));
    BeginPath(dc);
    Polyline(dc, v, 4);
    EndPath(dc);
    add(" stroke=%d", StrokePath(dc), 0);
    report("createpen-w7-path");
    clear();
    use(CreatePen(PS_SOLID, 7, RED));
    Polyline(dc, v, 4);
    report("createpen-w7");
}

/* what ExtCreatePen accepts and what GetObject reports */
static void api(void)
{
    static const struct { DWORD style, width, brush; } t[] = {
        { PS_COSMETIC | PS_ALTERNATE, 1, BS_SOLID },
        { PS_COSMETIC | PS_USERSTYLE, 1, BS_SOLID },
        { PS_GEOMETRIC | PS_USERSTYLE, 3, BS_SOLID },
        { PS_GEOMETRIC | PS_ALTERNATE, 3, BS_SOLID },
        { PS_COSMETIC | PS_SOLID, 3, BS_SOLID },
        { PS_COSMETIC | PS_SOLID | PS_ENDCAP_SQUARE, 1, BS_SOLID },
        { PS_GEOMETRIC | PS_SOLID, 3, BS_HATCHED },
        { PS_COSMETIC | PS_SOLID, 1, BS_HATCHED },
        { PS_GEOMETRIC | PS_INSIDEFRAME, 3, BS_SOLID },
        { PS_GEOMETRIC | PS_NULL, 3, BS_SOLID },
        { PS_GEOMETRIC | PS_SOLID, 0, BS_SOLID },
        { PS_GEOMETRIC | 0x00030000, 3, BS_SOLID },
        { PS_COSMETIC | 9, 1, BS_SOLID },
    };
    static const DWORD us[] = { 2, 3 };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        LOGBRUSH lb = { t[i].brush, RED, HS_CROSS };
        SetLastError(0);
        int user = (t[i].style & PS_STYLE_MASK) == PS_USERSTYLE;
        HPEN p = ExtCreatePen(t[i].style, t[i].width, &lb, user ? 2 : 0, user ? us : NULL);
        DWORD err = GetLastError();
        static BYTE buf[64];
        int obj = p ? GetObjectType(p) : 0;
        int n0 = p ? GetObjectA(p, 0, NULL) : -1;
        memset(buf, 0xEE, sizeof buf);
        int n1 = p ? GetObjectA(p, sizeof buf, buf) : -1;
        DWORD *e = (DWORD *)buf;
        wsprintfA(line, "PENAPI ext %08lx w%lu b%lu: h=%d err=%lu type=%d size=%d/%d %08lx %08lx %08lx %08lx %08lx %08lx",
                  t[i].style, t[i].width, t[i].brush, p != NULL, err, obj, n0, n1,
                  e[0], e[1], e[2], e[3], e[4], e[5]);
        note(line);
        if (check)
            compare_api(line);
        if (p)
            DeleteObject(p);
    }
    static const int cs[] = { PS_SOLID, PS_DASH, PS_INSIDEFRAME, PS_ALTERNATE, PS_USERSTYLE, 9, PS_DASH | PS_GEOMETRIC };
    static const int cw[] = { 1, 3, 3, 1, 1, 1, 3 };
    for (unsigned i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        SetLastError(0);
        HPEN p = CreatePen(cs[i], cw[i], RED);
        DWORD err = GetLastError();
        LOGPEN l;
        memset(&l, 0xEE, sizeof l);
        int n = p ? GetObjectA(p, sizeof l, &l) : -1;
        int big = p ? GetObjectA(p, 0, NULL) : -1;
        wsprintfA(line, "PENAPI create %d w%d: h=%d err=%lu type=%d size=%d/%d style=%u width=%ld,%ld",
                  cs[i], cw[i], p != NULL, err, p ? GetObjectType(p) : 0, big, n, l.lopnStyle,
                  l.lopnWidth.x, l.lopnWidth.y);
        note(line);
        if (check)
            compare_api(line);
        if (p)
            DeleteObject(p);
    }
    /* stock pens */
    LOGPEN l;
    int n = GetObjectA(GetStockObject(BLACK_PEN), sizeof l, &l);
    wsprintfA(line, "PENAPI stock black: size=%d style=%u width=%ld", n, l.lopnStyle, l.lopnWidth.x);
    note(line);
    if (check)
        compare_api(line);
}

/* a pen's width and style under a scaling mapping mode */
/* arcs, pies and chords along the outline of the ellipse, both arc
 * directions; styled ellipses and rounded rectangles; odd round nibs */
/* A colour table with colours that it has twice: WHITENESS and BLACKNESS
 * set the indexes' bits, a copy between equal tables keeps them, and at 32
 * bits an operation works on the fourth byte too */
static void indexes(void)
{
    struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi;
    BYTE *px[2];
    DWORD *deep;
    HDC m[3];
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 8;
    bi.h.biHeight = -1;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 8;
    for (int i = 0; i < 256; i++)
        bi.q[i].rgbRed = bi.q[i].rgbGreen = bi.q[i].rgbBlue = (BYTE)(i < 4 ? 255 - i % 2 * 255 : i);
    for (int i = 0; i < 2; i++) {
        m[i] = CreateCompatibleDC(dc);
        SelectObject(m[i], CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&px[i], NULL, 0));
    }
    bi.h.biBitCount = 32;
    m[2] = CreateCompatibleDC(dc);
    SelectObject(m[2], CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&deep, NULL, 0));
    PatBlt(m[0], 0, 0, 8, 1, WHITENESS);
    PatBlt(m[0], 0, 0, 2, 1, BLACKNESS);
    GdiFlush();
    px[0][2] = 3;
    px[0][3] = 2;
    BitBlt(m[1], 0, 0, 8, 1, m[0], 0, 0, SRCCOPY);
    deep[0] = 0x123456;
    PatBlt(m[2], 0, 0, 1, 1, DSTINVERT);
    GdiFlush();
    wsprintfA(line, "PENAPI indexes %02x %02x %02x %02x %02x inverted %08lx",
              px[1][0], px[1][1], px[1][2], px[1][3], px[1][4], deep[0]);
    note(line);
    if (check)
        compare_api(line);
    for (int i = 0; i < 3; i++) {
        HGDIOBJ b = GetCurrentObject(m[i], OBJ_BITMAP);
        DeleteDC(m[i]);
        DeleteObject(b);
    }
}

static void curves(void)
{
    static char name[64];
    static const int c24[24] = { 1000, 966, 866, 707, 500, 259, 0, -259, -500, -707, -866, -966,
                                 -1000, -966, -866, -707, -500, -259, 0, 259, 500, 707, 866, 966 };
    static const RECT box[3] = { { 3, 3, 37, 37 }, { 2, 9, 38, 31 }, { 9, 2, 31, 38 } };
    static const int ks[5] = { 0, 5, 9, 14, 19 };
    for (int b = 0; b < 3; b++)
        for (int i = 0; i < 5; i++)
            for (int dir = 0; dir < 2; dir++) {
                if (dir && i > 1)
                    continue;
                const RECT *r = &box[b];
                int cx = (r->left + r->right) / 2, cy = (r->top + r->bottom) / 2;
                int k = ks[i], k2 = (k + 7) % 24;
                clear();
                SetArcDirection(dc, dir ? AD_CLOCKWISE : AD_COUNTERCLOCKWISE);
                use(CreatePen(PS_SOLID, 1, RED));
                Arc(dc, r->left, r->top, r->right, r->bottom, cx + c24[k] / 25, cy - c24[(k + 18) % 24] / 25,
                    cx + c24[k2] / 25, cy - c24[(k2 + 18) % 24] / 25);
                SetArcDirection(dc, AD_COUNTERCLOCKWISE);
                wsprintfA(name, "arc-%d-%d%s", b, k, dir ? "-cw" : "");
                report(name);
            }
    clear();
    use(CreatePen(PS_SOLID, 1, RED));
    Pie(dc, 3, 3, 37, 37, 37, 6, 6, 37);
    report("pie");
    clear();
    use(CreatePen(PS_SOLID, 1, RED));
    Chord(dc, 3, 3, 37, 37, 37, 6, 6, 37);
    report("chord");
    clear();
    use(CreatePen(PS_SOLID, 1, RED));
    Arc(dc, 3, 3, 37, 37, 37, 20, 37, 20);
    report("arc-full");
    clear();
    SetBkMode(dc, OPAQUE);
    use(CreatePen(PS_DASH, 1, RED));
    Arc(dc, 3, 3, 37, 37, 37, 6, 6, 37);
    report("arc-dash");
    clear();
    SetBkMode(dc, OPAQUE);
    use(CreatePen(PS_DOT, 1, RED));
    Pie(dc, 3, 3, 37, 37, 37, 6, 6, 37);
    report("pie-dot");
    /* styled outlines, background colour shown */
    static const int st[3] = { PS_DASH, PS_DOT, PS_DASHDOT };
    for (int k = 0; k < 3; k++)
        for (int b = 0; b < 3; b++) {
            const RECT *r = &box[b];
            clear();
            SetBkMode(dc, OPAQUE);
            use(CreatePen(st[k], 1, RED));
            Ellipse(dc, r->left, r->top, r->right, r->bottom);
            wsprintfA(name, "sell-%s-%d", style_name[st[k]], b);
            report(name);
            clear();
            SetBkMode(dc, OPAQUE);
            use(CreatePen(st[k], 1, RED));
            RoundRect(dc, r->left, r->top, r->right, r->bottom, 16, 12);
            wsprintfA(name, "srr-%s-%d", style_name[st[k]], b);
            report(name);
        }
    clear();
    SetBkMode(dc, OPAQUE);
    use(CreatePen(PS_DASH, 1, RED));
    RoundRect(dc, 3, 3, 37, 37, 6, 6);
    report("srr-small");
    clear();
    SetBkMode(dc, OPAQUE);
    use(CreatePen(PS_DASH, 1, RED));
    RoundRect(dc, 3, 3, 37, 37, 60, 60);
    report("srr-big");
    /* odd widths of 7 and more: a dot and lines from it */
    static const int d[4][2] = { { 16, 3 }, { 14, 7 }, { 10, 14 }, { 4, 16 } };
    for (int w = 7; w <= 11; w += 2) {
        clear();
        use(CreatePen(PS_SOLID, w, RED));
        seg(20, 20, 20, 20);
        wsprintfA(name, "dot-w%d", w);
        report(name);
        for (int j = 0; j < 4; j++) {
            clear();
            use(CreatePen(PS_SOLID, w, RED));
            seg(14, 14, 14 + d[j][0], 14 + d[j][1]);
            wsprintfA(name, "odd-w%d-%d", w, j);
            report(name);
        }
    }
}

/* Several small figures to a picture: wide lines in every direction and in
 * paths, wide rings whose inside is used up, ends of arcs, and arcs, pies
 * and chords with wide and styled pens */
static void more(void)
{
    static char name[64];
    static const signed char way[12][2] = { { 12, 0 }, { 12, 4 }, { 11, 6 }, { 9, 9 }, { 5, 11 }, { 3, 13 },
                                            { 0, 12 }, { -4, 12 }, { -7, 11 }, { -9, 8 }, { -12, 6 }, { -13, 2 } };
    static const int ws[] = { 6, 7, 8, 12, 13, 17 };
    static const DWORD caps[] = { PS_ENDCAP_ROUND, PS_ENDCAP_SQUARE, PS_ENDCAP_FLAT };
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < 4; k++) {
            clear();
            LOGBRUSH lb = { BS_SOLID, RED, 0 };
            use(k ? ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_JOIN_BEVEL | caps[k - 1], ws[i], &lb, 0, NULL)
                  : CreatePen(PS_SOLID, ws[i], RED));
            if (k)
                BeginPath(dc);
            for (int j = i & 1; j < 12; j += 3) {
                int x = j / 3 % 2 * 20 + 4 + (way[j][0] < 0 ? 12 : 0), y = j / 6 * 20 + 3;
                seg(x, y, x + way[j][0], y + way[j][1]);
            }
            if (k) {
                EndPath(dc);
                StrokePath(dc);
            }
            wsprintfA(name, "ways-w%d-%d", ws[i], k);
            report(name);
        }
    for (int i = 0; i < 4; i++) {           /* rings */
        clear();
        use(CreatePen(PS_SOLID, 3 + 2 * i, RED));
        Ellipse(dc, 5, 5, 11 + i, 17);
        Ellipse(dc, 21, 6, 36, 9 + i);
        RoundRect(dc, 6, 24, 17, 35, 1 + i * 3, 1 + i * 2);
        RoundRect(dc, 23, 24, 35, 28 + i, 9, 9);
        wsprintfA(name, "rings-w%d", 3 + 2 * i);
        report(name);
    }
    DWORD r = 1;                            /* the same numbers each time */
    for (int kind = 0; kind < 3; kind++)
        for (int i = 0; i < 10; i++) {
            clear();
            SetBkMode(dc, OPAQUE);
            use(CreatePen(i < 4 ? PS_SOLID : i < 7 ? PS_DASH + i - 4 : PS_SOLID, i < 7 ? 1 : 2 * i - 11, RED));
            for (int q = 0; q < 4; q++) {
                int v[6];
                for (int j = 0; j < 6; j++) {
                    r = r * 1103515245 + 12345;
                    v[j] = (int)(r >> 16 & 0x7FFF);
                }
                int l = q % 2 * 19 + 2, t = q / 2 * 19 + 2, w = 6 + v[0] % 11, h = 6 + v[1] % 11;
                int x1 = l + v[2] % 24 - 4, y1 = t + v[3] % 24 - 4, x2 = l + v[4] % 24 - 4, y2 = t + v[5] % 24 - 4;
                if (kind == 0)
                    Arc(dc, l, t, l + w, t + h, x1, y1, x2, y2);
                else if (kind == 1)
                    Pie(dc, l, t, l + w, t + h, x1, y1, x2, y2);
                else
                    Chord(dc, l, t, l + w, t + h, x1, y1, x2, y2);
            }
            wsprintfA(name, "%s-%d", kind == 0 ? "arcs" : kind == 1 ? "pies" : "chords", i);
            report(name);
        }
    clear();                                /* a radial through the middle pixel: refused, a dot shows an answer of 1 */
    for (int i = 0; i < 2; i++) {
        use(CreatePen(PS_SOLID, i ? 3 : 1, RED));
        if (Arc(dc, 2, 2 + 18 * i, 13, 14 + 18 * i, 7, 7 + 18 * i, 20, 0))
            SetPixel(dc, 0, i, 0);
        if (Pie(dc, 14, 2 + 18 * i, 25, 14 + 18 * i, 30, 0, 19, 7 + 18 * i))
            SetPixel(dc, 1, i, 0);
        if (Chord(dc, 26, 2 + 18 * i, 37, 14 + 18 * i, 31, 8 + 18 * i, 40, 0))
            SetPixel(dc, 2, i, 0);
    }
    report("middle");
}

static void mapping(void)
{
    static char name[64];
    static const int st[] = { PS_SOLID, PS_DASH, PS_SOLID };
    static const int ws[] = { 3, 1, 0 };
    for (int i = 0; i < 3; i++) {
        clear();
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 10, 10, NULL);
        SetViewportExtEx(dc, 20, 30, NULL);
        use(CreatePen(st[i], ws[i], RED));
        seg(1, 1, 18, 1);
        seg(1, 3, 1, 12);
        seg(4, 4, 18, 12);
        Rectangle(dc, 6, 3, 16, 7);
        wsprintfA(name, "aniso-%s-w%d", style_name[st[i]], ws[i]);
        report(name);
    }
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    int n = lstrlenA(cmd), debug = 0;
    for (;;) {
        if (n >= 3 && cmd[n - 3] == ' ' && cmd[n - 2] == '/' && (cmd[n - 1] | 0x20) == 't') {
            debug = 1;
            n -= 3;
        } else if (n >= 3 && cmd[n - 3] == ' ' && cmd[n - 2] == '/' && (cmd[n - 1] | 0x20) == 'a') {
            all = 1;
            n -= 3;
        } else if (n >= 3 && cmd[n - 3] == ' ' && cmd[n - 2] == '/' && (cmd[n - 1] | 0x20) == 'c') {
            check = 1;
            n -= 3;
        } else
            break;
    }
    if (!debug) {
        all = 1;
        log_file = CreateFileA("C:\\PENPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
    }
    for (DWORD i = 0; i < 256; i++) {
        DWORD c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
        crc_tab[i] = c;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(NULL);
    dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!dc || !bm || !bits) {
        note("PENPROBE: FAIL no DIB section");
        ExitProcess(1);
    }
    SelectObject(dc, bm);
    note("PENPROBE: start");
    cosmetic();
    wide();
    shapes();
    ext();
    mapping();
    curves();
    more();
    clips();
    api();
    indexes();
    note("PENPROBE: done");
    if (check) {
        wsprintfA(line, "PENPROBE: %d results as Windows 98, %d known differences, %d changed: %s",
                  same, known, bad, bad ? "FAIL" : "PASS");
        note(line);
        note(bad ? "PENPROBE: FAIL" : "PENPROBE: PASS");
    }
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
