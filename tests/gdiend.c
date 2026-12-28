/* GDIEND.EXE - what GDI32 keeps of a program that ended without deleting
 * anything (W98RW_ProcessEnd, w32/gdi32/obj.c). GDIEND starts itself again
 * and again (GDIEND x). That program makes one object of every kind, selects
 * them into DCs, records a metafile, puts a bitmap and a picture on the
 * clipboard and lets USER32, COMCTL32 and SHELL32 make what they keep for
 * every program. Then it ends by itself or, x = K, is ended from outside.
 *   - its handles name nothing any more;
 *   - the clipboard, the system's brushes, fonts and image lists still work;
 *   - RUNS more of them leave no memory taken.
 * On Windows 98 SE it passes, too: there DCs from GetDC, which the system has
 * already, and a Windows metafile outlive the program.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#define TEST "GDIEND"
#define TEST_FAILS 500             /* on Windows 98: all that differs */
#include "lib/test.h"

#define RUNS 12
#define LIMIT_KB 64
#define COLOUR COLOR_APPWORKSPACE
#define NOBJ 32

/* what the program tells the one that started it */
static struct shared {
    HGDIOBJ obj[NOBJ];
    const char *name[NOBJ];             /* the same EXE at the same place */
    BYTE se[NOBJ];                      /* it stays on Windows 98 SE */
    int n;
    HBITMAP clip;
    HBRUSH sys;
    HIMAGELIST list;
    int icon;
    HICON own;
} *sh;

static void made(HGDIOBJ h, const char *name)
{
    CHECK(h && GetObjectType(h), "%s: not made", name);
    sh->obj[sh->n] = h;
    sh->name[sh->n++] = name;
}
#define MADE(call) made((HGDIOBJ)(call), #call)
static void stays_on_se(void) { sh->se[sh->n - 1] = 1; }

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

/* a dialog with a font of its own, which USER32 keeps for the next one */
static HWND dialog(void)
{
    static const struct __attribute__((packed, aligned(4))) {
        DWORD style, ex;
        WORD n;
        short x, y, cx, cy;
        WORD menu, cls, title, pt, face[14];
    } t = { WS_POPUP | DS_SETFONT, 0, 0, 0, 0, 90, 40, 0, 0, 0, 13,
            { 'M','S',' ','S','a','n','s',' ','S','e','r','i','f', 0 } };
    return CreateDialogIndirectParamA(GetModuleHandleA(NULL), (LPCDLGTEMPLATEA)&t, NULL, NULL, 0);
}

static HGLOBAL picture(void)
{
    HDC m = CreateMetaFileA(NULL);
    Rectangle(m, 0, 0, 10, 10);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(METAFILEPICT));
    METAFILEPICT *p = GlobalLock(g);
    p->mm = MM_ANISOTROPIC;
    p->xExt = p->yExt = 100;
    p->hMF = CloseMetaFile(m);
    GlobalUnlock(g);
    return g;
}

static void leave_all(void)
{
    static WNDCLASSA wc;
    static struct { WORD version, n; PALETTEENTRY e[200]; } lp;     /* LOGPALETTE */
    static struct { BITMAPINFOHEADER h; RGBQUAD q[2]; } bi = { { sizeof(BITMAPINFOHEADER), 400, 300, 1, 24, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    static const POINT tri[3] = { { 0, 0 }, { 50, 0 }, { 0, 50 } };
    LOGFONTA lf;
    LOGCOLORSPACEA cs;
    SHFILEINFOA fi;
    void *bits;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "GdiEnd";
    wc.hbrBackground = CreateSolidBrush(RGB(1, 2, 3));
    made(wc.hbrBackground, "a class's brush");
    CHECK(RegisterClassA(&wc), "RegisterClass");
    HWND w = CreateWindowA("GdiEnd", "GDIEND", WS_POPUP | WS_VISIBLE, 0, 0, 200, 150, NULL, NULL, wc.hInstance, NULL);
    CHECK(w, "CreateWindow");
    UpdateWindow(w);

    HDC dc = GetDC(w), mem = CreateCompatibleDC(dc);
    made(dc, "GetDC of a window");
    stays_on_se();
    MADE(GetDC(NULL));
    stays_on_se();
    MADE(CreateDCA("DISPLAY", NULL, NULL, NULL));
    made(mem, "CreateCompatibleDC");

    HPEN pen = CreatePen(PS_SOLID, 3, RGB(200, 10, 10));
    made(pen, "CreatePen");
    HBITMAP pat = CreateBitmap(8, 8, 1, 1, NULL), pic = CreateCompatibleBitmap(dc, 300, 200), dib = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HBRUSH br = CreatePatternBrush(pat);
    made(pat, "CreateBitmap");
    made(pic, "CreateCompatibleBitmap");
    made(dib, "CreateDIBSection");
    made(br, "CreatePatternBrush");
    MADE(CreateHatchBrush(HS_CROSS, RGB(9, 9, 9)));
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = 23;
    lstrcpyA(lf.lfFaceName, "MS Sans Serif");
    HFONT font = CreateFontIndirectA(&lf);
    made(font, "CreateFontIndirect");
    HRGN clip = CreateRectRgn(1, 1, 90, 90);
    made(clip, "CreateRectRgn");
    MADE(CreatePolygonRgn(tri, 3, WINDING));
    memset(&cs, 0, sizeof cs);
    cs.lcsSignature = 0x50534F43;       /* 'PSOC' */
    cs.lcsVersion = 0x400;
    cs.lcsSize = sizeof cs;
    cs.lcsCSType = LCS_CALIBRATED_RGB;
    cs.lcsIntent = LCS_GM_GRAPHICS;
    HCOLORSPACE space = CreateColorSpaceA(&cs);
    CHECK(space, "CreateColorSpace");   /* GetObjectType does not know it */
    SetColorSpace(mem, space);

    lp.version = 0x300;
    lp.n = 200;
    for (int i = 0; i < 200; i++)
        lp.e[i] = (PALETTEENTRY){ (BYTE)i, (BYTE)(255 - i), 77, 0 };
    HPALETTE pal = CreatePalette((LOGPALETTE *)&lp);
    made(pal, "CreatePalette");
    SelectPalette(dc, pal, FALSE);
    RealizePalette(dc);
    SelectPalette(mem, pal, FALSE);

    /* all in use when the program ends */
    SaveDC(mem);
    SelectObject(mem, pic);
    SelectObject(mem, pen);
    SelectObject(mem, br);
    SelectObject(mem, font);
    SelectClipRgn(mem, clip);
    Rectangle(mem, 0, 0, 80, 80);
    TextOutA(mem, 5, 5, "GDIEND", 6);
    HDC other = CreateCompatibleDC(dc);
    made(other, "a second memory DC");
    SelectObject(other, dib);
    StretchBlt(dc, 0, 0, 100, 100, other, 0, 0, 400, 300, SRCCOPY);
    BitBlt(other, 0, 0, 300, 200, mem, 0, 0, SRCCOPY);
    SetWindowRgn(w, CreateEllipticRgn(0, 0, 200, 150), TRUE);

    HDC rec = CreateEnhMetaFileA(NULL, NULL, NULL, NULL);
    Ellipse(rec, 0, 0, 40, 40);
    MADE(CloseEnhMetaFile(rec));
    rec = CreateMetaFileA(NULL);
    Ellipse(rec, 0, 0, 40, 40);
    MADE(CloseMetaFile(rec));
    stays_on_se();
    rec = CreateEnhMetaFileA(NULL, NULL, NULL, NULL);       /* never closed */
    made(rec, "a DC that records");
    SelectObject(rec, pen);
    LineTo(rec, 30, 30);
    rec = CreateEnhMetaFileA(NULL, "C:\\GDIEND.EMF", NULL, NULL);
    made(rec, "a DC that records to a file");
    LineTo(rec, 30, 30);

    static const BYTE masks[2][128] = { { 0 }, { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
    sh->own = CreateIcon(wc.hInstance, 32, 32, 1, 1, masks[0], masks[1]);
    CHECK(sh->own, "CreateIcon");

    /* the system's: it stays, and an icon does, too (tools/apiprobe/owner.c) */
    DrawIcon(dc, 0, 0, LoadIconA(NULL, (LPCSTR)IDI_QUESTION));
    sh->clip = CreateCompatibleBitmap(dc, 20, 20);
    CHECK(OpenClipboard(w) && EmptyClipboard(), "OpenClipboard");
    CHECK(SetClipboardData(CF_BITMAP, sh->clip) == sh->clip, "SetClipboardData");
    CHECK(SetClipboardData(CF_METAFILEPICT, picture()), "SetClipboardData of a picture");
    CloseClipboard();
    INT at = COLOUR;
    COLORREF c = GetSysColor(at);
    SetSysColors(1, &at, &c);           /* the brush of before goes */
    sh->sys = GetSysColorBrush(at);
    CHECK(dialog(), "a dialog");
    sh->list = (HIMAGELIST)SHGetFileInfoA("C:\\", 0, &fi, sizeof fi, SHGFI_SYSICONINDEX | SHGFI_SMALLICON);
    sh->icon = fi.iIcon;
    CHECK(sh->list, "the system image list");
}

/* how many of the pixels are not black, -1: there is no such icon */
static int icon_dots(HICON h)
{
    ICONINFO ii;
    if (!GetIconInfo(h, &ii))
        return -1;
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ old = SelectObject(dc, ii.hbmColor);
    int n = 0;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++)
            n += GetPixel(dc, x, y) != 0;
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    return n;
}

static DWORD free_kb(void)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return (DWORD)(m.dwAvailPhys / 1024);
}

static void run(int no)
{
    static STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    int killed = no & 1;
    char cmd[] = "GDIEND.EXE E";
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, "GDIEND ready");
    DWORD code = 99;
    if (killed)
        cmd[sizeof cmd - 2] = 'K';
    memset(sh, 0, sizeof *sh);
    si.cb = sizeof si;
    CHECK(CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "CreateProcess");
    if (killed) {
        CHECK(WaitForSingleObject(ready, 30000) == WAIT_OBJECT_0, "the program is not ready");
        for (int i = 0; i < sh->n; i++)
            CHECK(GetObjectType(sh->obj[i]), "%s: not there before the end", sh->name[i]);
        CHECK(TerminateProcess(pi.hProcess, 7), "TerminateProcess");
    }
    CHECK(WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0, "the program did not end");
    GetExitCodeProcess(pi.hProcess, &code);
    CHECK(code == (killed ? 7u : 0u), "exit code %lu", code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(ready);

    CHECK(sh->n == 20, "%d objects", sh->n);
    for (int i = 0; i < sh->n; i++)
        CHECK((!on_w98rw && sh->se[i]) || !GetObjectType(sh->obj[i]), "%s: still there", sh->name[i]);
    CHECK(icon_dots(sh->own) > 0, "an icon the program made: %d dots", icon_dots(sh->own));
    DestroyIcon(sh->own);
    /* the file goes with the recording; if the program was ended, only ours is left, but not open */
    BOOL left = DeleteFileA("C:\\GDIEND.EMF");
    CHECK((left && killed && on_w98rw) || (!left && GetLastError() == ERROR_FILE_NOT_FOUND), "the metafile's file, there: %d", left);
}

/* what the ended program made for everybody */
static void kept(void)
{
    BITMAP b;
    LOGFONTA lf;
    IMAGEINFO ii;
    CHECK(OpenClipboard(NULL), "OpenClipboard");
    CHECK(GetClipboardData(CF_BITMAP) == sh->clip && GetObjectA(sh->clip, sizeof b, &b) && b.bmWidth == 20, "the clipboard's bitmap");
    METAFILEPICT *p = GetClipboardData(CF_METAFILEPICT);
    CHECK(p && GetObjectType(p->hMF) == OBJ_METAFILE, "the clipboard's picture");
    HMETAFILE mf = p->hMF;
    EmptyClipboard();
    CloseClipboard();
    CHECK(!GetObjectType(sh->clip) && !GetObjectType(mf), "the clipboard is empty, its objects are not gone");
    CHECK(GetSysColorBrush(COLOUR) == sh->sys && GetObjectType(sh->sys) == OBJ_BRUSH, "a system colour's brush");
    CHECK(icon_dots(LoadIconA(NULL, (LPCSTR)IDI_QUESTION)) > 100, "a system icon");
    HWND d = dialog();
    HFONT f = d ? (HFONT)SendMessageA(d, WM_GETFONT, 0, 0) : NULL;
    CHECK(f && GetObjectType(f) == OBJ_FONT && GetObjectA(f, sizeof lf, &lf), "the font of a dialog");
    DestroyWindow(d);
    CHECK(ImageList_GetImageInfo(sh->list, sh->icon, &ii) && GetObjectType(ii.hbmImage) == OBJ_BITMAP &&
          GetObjectType(ii.hbmMask) == OBJ_BITMAP, "the system image list");
}

/* Run last on the test disk. The shared handle table stays committed
 * after the pens are gone. */
static void bitmap_limit(void)
{
    enum { LIMIT = 16384 };            /* at most 16 bits, handles are multiples of four */
    HPEN *pens = HeapAlloc(GetProcessHeap(), 0, LIMIT * sizeof *pens);
    CHECK(pens, "allocate the list of pens");
    CHECK(GetStockObject(DEFAULT_PALETTE), "stock objects before filling the table");
    unsigned n = 0;
    while (n < LIMIT && (pens[n] = CreatePen(PS_SOLID, 1, 0)))
        n++;
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 2, 2, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    void *bits = (void *)1;
    HBITMAP b = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    CHECK(n >= 2 && n < LIMIT, "fill the GDI handle table");
    CHECK(!b && !bits, "DIB section without a handle must return no bits");
    LOGPALETTE lp = { 0x300, 1, { { 1, 2, 3, 0 } } };
    CHECK(!CreatePalette(&lp), "no handle for a palette");
    CHECK(DeleteObject(pens[--n]), "free one slot");
    CHECK(!CreateCompatibleDC(NULL), "one slot cannot hold a DC and its bitmap");
    HPALETTE pal = CreatePalette(&lp);
    PALETTEENTRY entry;
    CHECK(pal && GetPaletteEntries(pal, 0, 1, &entry) == 1 && entry.peGreen == 2, "reuse the DC slot");
    CHECK(DeleteObject(pal) && DeleteObject(pens[--n]), "free two slots");
    HDC dc = CreateCompatibleDC(NULL);
    CHECK(dc && GetCurrentObject(dc, OBJ_BITMAP), "two slots hold a DC and its bitmap");
    CHECK(DeleteDC(dc), "release the DC and its bitmap");
    while (n)
        DeleteObject(pens[--n]);
    HeapFree(GetProcessHeap(), 0, pens);
    b = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    CHECK(b && bits, "DIB section after freeing the pens");
    DeleteObject(b);
    note("bitmap limit: PASS");
}

void __stdcall start(void)
{
    test_start();
    const char *arg = GetCommandLineA();
    if (on_w98rw && has(arg, 'b')) {
        bitmap_limit();
        finish(0);
    }
    char how = arg[lstrlenA(arg) - 1];
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof *sh, "GDIEND shared");
    sh = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    CHECK(sh, "shared memory");
    InitCommonControls();
    if (how == 'E' || how == 'K') {
        leave_all();
        if (how == 'E')
            ExitProcess(0);
        SetEvent(OpenEventA(EVENT_ALL_ACCESS, FALSE, "GDIEND ready"));
        Sleep(INFINITE);
    }
    run(0);
    kept();
    run(1);
    kept();
    run(2);
    Sleep(700);                         /* the kernel's read-ahead buffers go */
    DWORD warm = free_kb();
    for (int i = 0; i < RUNS; i++)
        run(i);
    Sleep(700);
    long lost = (long)warm - (long)free_kb();
    note("%ld KiB kept after %d more programs", lost, RUNS);
    SetLastError(0);
    CHECK(!on_w98rw || lost <= LIMIT_KB, "memory kept");
    kept();
    if (!fails)
        note("PASS");
    note("DONE");
    finish(0);
}
