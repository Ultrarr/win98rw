/* INVPROBE.EXE: InvertRect, DrawFocusRect and their relatives, on the
 * screen and in memory: the time of a call and the pixels, to compare two
 * builds or Windows 98 SE (docs/testing/win32.md, "Inverting rectangles").
 * INVPROBE [t] [p] [8] [16] [24] [32] [f]: times, pictures (both unless one is named), the
 * depths to go through (none: the desktop's), f: pictures to C:\INVnn.BIN.
 * Prints to port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commctrl.h>

#define SW 200
#define SH 120
static HWND w;
static HDC d, m, pm;            /* the screen, a bitmap like it, the picture */
static void *pv;
static int depth;
static HANDLE file = INVALID_HANDLE_VALUE;
static DWORD (WINAPI *ticks)(void);

static void emit(const char *s)
{
    while (*s)
        __asm__ volatile("outb %0, $0xe9" :: "a"((unsigned char)*s++));
}
static void pump(void)
{
    MSG q;
    while (PeekMessageA(&q, 0, 0, 0, PM_REMOVE))
        DispatchMessageA(&q);
}

/* ---------------------------------------------------------------- times */

enum { INVERT, FOCUS, FRAME, NOT, XOR, REGION };
static const struct op { const char *name; int kind, w, h, n, mem; } ops[] = {
    { "invert-80x30", INVERT, 80, 30, 1000, 0 }, { "invert-81x30", INVERT, 81, 30, 1000, 0 },
    { "invert-16x16", INVERT, 16, 16, 1000, 0 }, { "invert-2x16", INVERT, 2, 16, 1000, 0 },
    { "invert-1x100", INVERT, 1, 100, 1000, 0 }, { "invert-80x1", INVERT, 80, 1, 1000, 0 },
    { "invert-400x300", INVERT, 400, 300, 20, 0 },
    { "focus-80x30", FOCUS, 80, 30, 500, 0 }, { "focus-20x14", FOCUS, 20, 14, 500, 0 },
    { "focus-100x100", FOCUS, 100, 100, 500, 0 }, { "focus-200x200", FOCUS, 200, 200, 200, 0 },
    { "focus-400x300", FOCUS, 400, 300, 200, 0 }, { "focus-576x430", FOCUS, 576, 430, 200, 0 },
    { "focus-576x20", FOCUS, 576, 20, 500, 0 }, { "focus-20x430", FOCUS, 20, 430, 200, 0 },
    { "frame-80x30", FRAME, 80, 30, 500, 0 }, { "dstinvert-80x30", NOT, 80, 30, 1000, 0 },
    { "patinvert-80x30", XOR, 80, 30, 1000, 0 }, { "invertrgn-80x30", REGION, 80, 30, 1000, 0 },
    { "mem-invert-80x30", INVERT, 80, 30, 1000, 1 }, { "mem-invert-400x300", INVERT, 400, 300, 20, 1 },
    { "mem-focus-80x30", FOCUS, 80, 30, 500, 1 }, { "mem-patinvert-80x30", XOR, 80, 30, 1000, 1 },
};

static void times(void)
{
    char b[100];
    HRGN g = CreateRectRgn(0, 0, 80, 30);
    HBRUSH black = GetStockObject(BLACK_BRUSH), dot = CreateSolidBrush(RGB(0, 0, 255));
    for (unsigned i = 0; i < sizeof ops / sizeof ops[0]; i++) {
        const struct op *o = &ops[i];
        HDC to = o->mem ? m : d;
        HGDIOBJ old = SelectObject(to, dot);
        DWORD best = ~0u;
        for (int k = 0; k < 3; k++) {
            pump();
            Sleep(20);
            DWORD t = ticks();
            for (int j = 0; j < o->n; j++) {
                int x = j % 64, y = j % 50;
                RECT r = { x, y, x + o->w, y + o->h };
                switch (o->kind) {
                case INVERT: InvertRect(to, &r); break;
                case FOCUS: DrawFocusRect(to, &r); break;
                case FRAME: FrameRect(to, &r, black); break;
                case NOT: PatBlt(to, x, y, o->w, o->h, DSTINVERT); break;
                case XOR: PatBlt(to, x, y, o->w, o->h, PATINVERT); break;
                case REGION: InvertRgn(to, g); break;
                }
            }
            GetPixel(to, 0, 0);         /* the chip has ended too */
            t = ticks() - t;
            if (t < best)
                best = t;
        }
        SelectObject(to, old);
        wsprintfA(b, "INVPROBE time %d %s ms=%lu n=%d us=%lu\r\n", depth, o->name, best, o->n, best * 1000 / o->n);
        emit(b);
    }
    DeleteObject(g);
    DeleteObject(dot);
}

/* ------------------------------------------------------------- pictures */

static const RECT rects[] = {
    { 2, 2, 32, 22 }, { 36, 3, 37, 20 }, { 40, 3, 42, 20 }, { 45, 3, 48, 20 }, { 52, 4, 80, 5 }, { 52, 8, 81, 10 },
    { 53, 13, 80, 16 }, { 84, 2, 109, 27 }, { 112, 2, 121, 9 }, { 125, 2, 135, 10 }, { 137, 3, 141, 7 }, { 150, 5, 196, 24 },
    { 5, 30, 90, 60 }, { 90, 30, 191, 61 }, { 7, 65, 87, 95 }, { 60, 50, 140, 100 }, { 185, 90, 230, 150 }, { -10, 100, 40, 130 },
    { 143, 5, 143, 20 }, { 145, 5, 140, 20 }, { 100, 90, 120, 90 }, { 100, 95, 130, 85 }, { 160, 80, 150, 70 }, { 145, 30, 146, 31 },
};

static int rets;
static int one(HDC to, int kind, const RECT *r)
{
    if (kind == INVERT)
        return InvertRect(to, r) != 0;
    if (kind == FOCUS)
        return DrawFocusRect(to, r) != 0;
    return PatBlt(to, r->left, r->top, r->right - r->left, r->bottom - r->top, kind == NOT ? DSTINVERT : PATINVERT) != 0;
}

/* sizes from -3 to 4 both ways, where the edges fall on each other */
static void draw_small(HDC to, int kind)
{
    for (int h = -3; h < 5; h++)
        for (int k = -3; k < 5; k++) {
            RECT r = { 6 + (k + 3) * 11, 5 + (h + 3) * 7, 0, 0 };
            r.right = r.left + k;
            r.bottom = r.top + h;
            rets = rets * 3 + one(to, kind, &r);
        }
}

static void draw(HDC to, int kind)
{
    for (unsigned i = 0; i < sizeof rects / sizeof rects[0]; i++)
        rets = rets * 3 + one(to, kind, &rects[i]);
}

static void ground(HDC to)
{
    static const COLORREF c[] = { RGB(128, 0, 0), RGB(0, 255, 255), RGB(192, 192, 192), RGB(255, 255, 255), RGB(0, 0, 128), 0 };
    PatBlt(to, 0, 0, SW, SH, WHITENESS);
    for (int i = 0; i < 12; i++) {
        RECT r = { i * 17, 0, i * 17 + 11, SH };
        HBRUSH h = CreateSolidBrush(c[i % 6]);
        FillRect(to, &r, h);
        DeleteObject(h);
    }
}

/* the corner of a DC as a sum, and to the file */
static DWORD take(HDC to)
{
    static BYTE line[SW * 3];
    BitBlt(pm, 0, 0, SW, SH, to, 0, 0, SRCCOPY);
    GdiFlush();
    DWORD s = 0;
    for (int y = 0; y < SH; y++) {
        const DWORD *p = (const DWORD *)pv + y * SW;
        for (int x = 0; x < SW; x++) {
            s = s * 31 + (p[x] & 0xFFFFFF);
            line[x * 3] = (BYTE)p[x]; line[x * 3 + 1] = (BYTE)(p[x] >> 8); line[x * 3 + 2] = (BYTE)(p[x] >> 16);
        }
        DWORD put;
        if (file != INVALID_HANDLE_VALUE)
            WriteFile(file, line, sizeof line, &put, NULL);
    }
    return s;
}

static const char *const how[] = { "plain", "region", "origin", "colours", "scaled", "flipped", "moved", "rop2",
    "small", "small-left", "small-up", "small-both", "small-double" };
static void scene(int mem, int kind, int k, int n)
{
    static const char *const what[] = { "invert", "focus", "", "not", "xor", "" };
    char b[120];
    HDC to = mem ? m : d;
    int was = SaveDC(to);
    ground(to);
    HRGN a = CreateRectRgn(3, 3, 150, 110), c = CreateRectRgn(20, 10, 60, 90);
    CombineRgn(a, a, c, RGN_DIFF);
    HBRUSH pen = CreateSolidBrush(RGB(0, 128, 0));
    SelectObject(to, pen);
    switch (k) {
    case 1: SelectClipRgn(to, a); break;
    case 2: SetBrushOrgEx(to, 3, 6, NULL); break;
    case 3: SetTextColor(to, RGB(255, 0, 0)); SetBkColor(to, RGB(0, 0, 255)); SetBkMode(to, TRANSPARENT); break;
    case 4: case 5:
        SetMapMode(to, MM_ANISOTROPIC);
        SetWindowExtEx(to, 2, 3, NULL);
        SetViewportExtEx(to, k == 5 ? -3 : 3, k == 5 ? -2 : 2, NULL);
        SetViewportOrgEx(to, k == 5 ? 190 : 3, k == 5 ? 110 : 1, NULL);
        break;
    case 6: SetViewportOrgEx(to, 5, 3, NULL); break;
    case 7: SetROP2(to, R2_BLACK); break;
    case 9: case 10: case 11: case 12:
        SetMapMode(to, MM_ANISOTROPIC);
        SetWindowExtEx(to, 1, 1, NULL);
        SetViewportExtEx(to, k == 12 ? 2 : k == 10 ? 1 : -1, k == 12 ? 2 : k == 9 ? 1 : -1, NULL);
        SetViewportOrgEx(to, k == 9 || k == 11 ? 100 : 0, k == 10 || k == 11 ? 80 : 0, NULL);
        break;
    }
    rets = 0;
    if (k < 8)
        draw(to, kind);
    else
        draw_small(to, kind);
    RestoreDC(to, was);
    DWORD s = take(to);
    DeleteObject(pen);
    DeleteObject(a);
    DeleteObject(c);
    wsprintfA(b, "INVPROBE picture %d %d %s %s %s sum=%08lX ret=%08X\r\n", depth, n, mem ? "memory" : "screen", what[kind], how[k], s, rets);
    emit(b);
}

/* controls with the focus: where and in which colours they draw it */
static void controls(int n)
{
    static const struct { const char *class; DWORD style; int w, h; } c[] = {
        { "BUTTON", BS_PUSHBUTTON, 90, 30 }, { "BUTTON", BS_AUTOCHECKBOX, 90, 20 }, { "BUTTON", BS_AUTORADIOBUTTON, 90, 20 },
        { "LISTBOX", 0, 100, 60 }, { "LISTBOX", LBS_EXTENDEDSEL, 100, 60 }, { "COMBOBOX", CBS_DROPDOWNLIST, 100, 90 },
        { "SysListView32", LVS_REPORT | LVS_NOCOLUMNHEADER, 150, 60 }, { "SysListView32", LVS_LIST, 150, 60 },
        { "SysTreeView32", TVS_SHOWSELALWAYS, 150, 60 }, { "SysTabControl32", 0, 150, 60 }, { "msctls_trackbar32", 0, 150, 40 },
    };
    char b[120];
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    ((void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls"))();
    HWND top = CreateWindowExA(WS_EX_TOPMOST, "#32770", "", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
    SetForegroundWindow(top);
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        HWND h = CreateWindowExA(0, c[i].class, "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | c[i].style, 10, 10, c[i].w, c[i].h, top, (HMENU)5, 0, 0);
        SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FIXED_FONT), 0);
        for (int k = 0; k < 3; k++)
            if (i < 3) {
                SetWindowTextA(h, "      ");
            } else if (i < 5) {
                SendMessageA(h, LB_ADDSTRING, 0, (LPARAM)"      ");
            } else if (i == 5) {
                SendMessageA(h, CB_ADDSTRING, 0, (LPARAM)"      ");
            } else if (i < 8) {
                if (!k && i == 6) {
                    LVCOLUMNA col = { .mask = LVCF_WIDTH, .cx = 100 };
                    SendMessageA(h, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
                }
                LVITEMA it = { .mask = LVIF_TEXT, .iItem = k, .pszText = (char *)"......" };
                SendMessageA(h, LVM_INSERTITEMA, 0, (LPARAM)&it);
            } else if (i == 8) {
                TVINSERTSTRUCTA it = { .hInsertAfter = TVI_LAST };
                it.item.mask = TVIF_TEXT;
                it.item.pszText = (char *)"......";
                LRESULT item = SendMessageA(h, TVM_INSERTITEMA, 0, (LPARAM)&it);
                if (k == 1)
                    SendMessageA(h, TVM_SELECTITEM, TVGN_CARET, item);
            } else if (i == 9) {
                TCITEMA it = { .mask = TCIF_TEXT, .pszText = (char *)"......" };
                SendMessageA(h, TCM_INSERTITEMA, (WPARAM)k, (LPARAM)&it);
            }
        for (int sel = 0; sel < 2; sel++) {     /* the item with the focus not selected, selected */
            if (i == 3)
                SendMessageA(h, LB_SETCURSEL, sel ? 1 : (WPARAM)-1, 0);
            else if (i == 4)
                SendMessageA(h, LB_SELITEMRANGEEX, sel ? 1 : 2, 1), SendMessageA(h, LB_SETCARETINDEX, 1, 0);
            else if (i == 5)
                SendMessageA(h, CB_SETCURSEL, sel ? 1 : (WPARAM)-1, 0);
            else if (i == 6 || i == 7) {
                LVITEMA it = { .state = sel ? 3 : 1, .stateMask = 3 };
                SendMessageA(h, LVM_SETITEMSTATE, 1, (LPARAM)&it);
            } else if (sel)
                continue;
            SetFocus(h);
            pump();
            UpdateWindow(h);
            Sleep(100);
            pump();
            HDC t = GetDC(top);
            DWORD s = take(t);
            ReleaseDC(top, t);
            wsprintfA(b, "INVPROBE picture %d %d control %s %d %d sum=%08lX\r\n", depth, n++, c[i].class, i, sel, s);
            emit(b);
        }
        DestroyWindow(h);
    }
    DestroyWindow(top);
    pump();
}

/* large frames, read back whole in tiles of the picture's size */
static void large(int mem, int n)
{
    static const RECT f[] = { { 1, 1, 599, 399 }, { 20, 30, 420, 331 }, { 3, 5, 104, 398 }, { 7, 200, 597, 221 }, { 100, 2, 101, 390 }, { -20, -20, 300, 200 } };
    HDC to = mem ? m : d;
    char b[120];
    HRGN a = CreateRectRgn(0, 0, 590, 380), c = CreateRectRgn(90, 60, 410, 300);
    CombineRgn(a, a, c, RGN_DIFF);
    for (int k = 0; k < 3; k++) {
        PatBlt(to, 0, 0, 600, 400, WHITENESS);
        for (int i = 0; i < 6; i++) {
            RECT r = { i * 100 + 10, 0, i * 100 + 55, 400 };
            FillRect(to, &r, GetStockObject(i & 1 ? GRAY_BRUSH : BLACK_BRUSH));
        }
        if (k == 1)
            SelectClipRgn(to, a);
        if (k == 2) {
            SetTextColor(to, RGB(255, 255, 255));
            SetBkColor(to, RGB(0, 0, 128));
        }
        for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++)
            DrawFocusRect(to, &f[i]);
        SelectClipRgn(to, NULL);
        SetTextColor(to, 0);
        SetBkColor(to, RGB(255, 255, 255));
        DWORD s = 0;
        for (int y = 0; y < 400; y += SH)
            for (int x = 0; x < 600; x += SW) {
                PatBlt(pm, 0, 0, SW, SH, BLACKNESS);
                BitBlt(pm, 0, 0, SW, y + SH > 400 ? 400 - y : SH, to, x, y, SRCCOPY);
                GdiFlush();
                for (int i = 0; i < SW * SH; i++)
                    s = s * 31 + (((const DWORD *)pv)[i] & 0xFFFFFF);
            }
        wsprintfA(b, "INVPROBE picture %d %d %s large focus %s sum=%08lX\r\n", depth, n + k, mem ? "memory" : "screen",
                  k == 0 ? "plain" : k == 1 ? "region" : "colours", s);
        emit(b);
    }
    DeleteObject(a);
    DeleteObject(c);
}

static void pictures(int save)
{
    static const int kinds[] = { INVERT, FOCUS, NOT, XOR };
    char b[40];
    int n = 0;
    if (save) {
        wsprintfA(b, "C:\\INV%d.BIN", depth);
        file = CreateFileA(b, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    }
    for (int mem = 0; mem < 2; mem++)
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 13; k++)
                scene(mem, kinds[i], k, n++);
    controls(n);
    large(0, 200);
    large(1, 203);
    if (save) {
        FlushFileBuffers(file);
        CloseHandle(file);
    }
}

void WINAPI start(void)
{
    char b[100];
    int t = 0, p = 0, save = 0, list[4], nlist = 0;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (*c == ' ')
            switch (c[1]) {
            case 't': t = 1; break;
            case 'p': p = 1; break;
            case 'f': save = 1; break;
            case '8': case '1': case '2': case '3':
                if (nlist < 4)
                    list[nlist++] = c[1] == '8' ? 8 : c[1] == '1' ? 16 : c[1] == '2' ? 24 : 32;
                break;
            }
    if (!t && !p)
        t = p = 1;
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    ticks = (DWORD (WINAPI *)(void))(void *)GetProcAddress(mm, "timeGetTime");
    ((UINT (WINAPI *)(UINT))(void *)GetProcAddress(mm, "timeBeginPeriod"))(1);
    for (int i = 0; i < (nlist ? nlist : 1); i++) {
        if (nlist) {
            DEVMODEA dm;
            for (unsigned k = 0; k < sizeof dm; k++)
                ((volatile char *)&dm)[k] = 0;
            dm.dmSize = sizeof dm;
            dm.dmBitsPerPel = (DWORD)list[i];
            dm.dmPelsWidth = 640;
            dm.dmPelsHeight = 480;
            dm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
            LONG r = ChangeDisplaySettingsA(&dm, 0);
            wsprintfA(b, "INVPROBE mode %d: %ld\r\n", list[i], r);
            emit(b);
            if (r)
                continue;
            Sleep(1000);
        }
        w = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
        UpdateWindow(w);
        pump();
        Sleep(500);
        pump();
        d = GetDC(w);
        depth = GetDeviceCaps(d, BITSPIXEL) * GetDeviceCaps(d, PLANES);
        m = CreateCompatibleDC(d);
        pm = CreateCompatibleDC(d);
        HBITMAP mb = CreateCompatibleBitmap(d, 600, 400);
        HGDIOBJ m0 = SelectObject(m, mb);
        PatBlt(m, 0, 0, 600, 400, WHITENESS);
        BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), SW, -SH, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
        HBITMAP pb = CreateDIBSection(d, &bi, 0, &pv, 0, 0);
        HGDIOBJ p0 = SelectObject(pm, pb);
        if (p)
            pictures(save);
        if (t)
            times();
        SelectObject(m, m0);
        SelectObject(pm, p0);
        DeleteDC(m);
        DeleteDC(pm);
        DeleteObject(mb);
        DeleteObject(pb);
        ReleaseDC(w, d);
        DestroyWindow(w);
        pump();
    }
    if (nlist)
        ChangeDisplaySettingsA(NULL, 0);
    emit("INVPROBE done\r\n");
    ExitProcess(0);
}
