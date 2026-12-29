/* APIPROBE, group clipb: who may use the clipboard when, which formats
 * Windows makes from others (docs/testing/win32.md, "The clipboard").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static HWND one, two;

static const char *who(HWND w) { return !w ? "0" : w == one ? "one" : w == two ? "two" : "?"; }

static HGLOBAL text(const char *s)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, lstrlenA(s) + 1);
    lstrcpyA(GlobalLock(g), s);
    GlobalUnlock(g);
    return g;
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m >= WM_RENDERFORMAT && m <= WM_CHANGECBCHAIN)
        say("API clipb message %x to %s: %x open %s owner %s viewer %s formats %d", m, who(w),
            m == WM_DRAWCLIPBOARD || m == WM_CHANGECBCHAIN ? 0 : (UINT)a, who(GetOpenClipboardWindow()),
            who(GetClipboardOwner()), who(GetClipboardViewer()), CountClipboardFormats());
    if (m == WM_RENDERFORMAT && a == CF_TEXT)
        SetClipboardData(CF_TEXT, text("late"));
    if (m == WM_RENDERALLFORMATS) {
        OpenClipboard(w);
        SetClipboardData(CF_TEXT, text("all"));
        CloseClipboard();
    }
    return DefWindowProcA(w, m, a, b);
}

static void formats(const char *what)
{
    char line[300] = "";
    int n = 0, count = CountClipboardFormats();
    OpenClipboard(0);
    for (UINT f = 0; (f = EnumClipboardFormats(f)) != 0 && n < 250;)
        n += wsprintfA(line + n, " %x", f);
    CloseClipboard();
    say("API clipb formats of %s: %d:%s", what, count, line);
}

/* the start of a packed DIB; its depth only when it is not the desktop's */
static void packed(const char *what, HGLOBAL h)
{
    if (!h) {
        say("API clipb %s: none", what);
        return;
    }
    const BITMAPINFOHEADER *b = GlobalLock(h);
    say("API clipb %s: header %lu, %ld by %ld, %u bits, %lu", what, b->biSize, b->biWidth, b->biHeight, b->biBitCount,
        b->biCompression);
    GlobalUnlock(h);
}

#define CALL(call) { CLR; long v = (long)(call); const char *e = err(); say("API clipb " #call ": %ld %s", v, e); }

static DWORD WINAPI another(LPVOID x)
{
    (void)x;
    CALL(GetClipboardData(CF_TEXT) != 0)
    CALL(EnumClipboardFormats(0))
    CALL(EmptyClipboard())
    CALL(CloseClipboard())
    CALL(OpenClipboard(two))
    return 0;
}

void clipb(void)
{
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = proc;
    c.lpszClassName = "clipbprobe";
    RegisterClassA(&c);
    one = CreateWindowA("clipbprobe", "1", WS_POPUP, 0, 0, 9, 9, 0, 0, 0, 0);
    two = CreateWindowA("clipbprobe", "2", WS_POPUP, 0, 0, 9, 9, 0, 0, 0, 0);
    if (OpenClipboard(one)) {               /* what others left here */
        EmptyClipboard();
        CloseClipboard();
    }

    CALL(CloseClipboard())
    CALL(EmptyClipboard())
    CALL(GetClipboardData(CF_TEXT))
    CALL(SetClipboardData(CF_TEXT, 0))
    CALL(OpenClipboard((HWND)0xDEAD))
    CALL(CloseClipboard())
    HWND was = SetClipboardViewer(two);
    CALL(OpenClipboard(one) != 0)
    CALL(OpenClipboard(two))
    CALL(OpenClipboard(0))
    CALL(OpenClipboard(one) != 0)
    CALL(EmptyClipboard() != 0)
    HGLOBAL g = text("hello");
    CALL(SetClipboardData(CF_TEXT, g) == g)
    CALL(IsClipboardFormatAvailable(CF_OEMTEXT))
    CALL(IsClipboardFormatAvailable(0))
    DWORD tid;
    HANDLE t = CreateThread(0, 0, another, 0, 0, &tid);
    MSG m;
    while (MsgWaitForMultipleObjects(1, &t, FALSE, 5000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
    CloseHandle(t);
    CALL(CloseClipboard() != 0)
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    formats("text");

    OpenClipboard(two);                     /* the owner stays; a second text goes over the first */
    SetClipboardData(CF_TEXT, text("two"));
    HGLOBAL h = GetClipboardData(CF_OEMTEXT);
    say("API clipb replaced: owner %s oem %s", who(GetClipboardOwner()), h ? (char *)GlobalLock(h) : "-");
    CloseClipboard();

    OpenClipboard(one);
    EmptyClipboard();
    CALL(SetClipboardData(CF_TEXT, 0))
    CloseClipboard();
    formats("a promise");
    OpenClipboard(two);
    h = GetClipboardData(CF_OEMTEXT);
    say("API clipb promise kept: %s", h ? (char *)GlobalLock(h) : "-");
    CloseClipboard();

    OpenClipboard(one);
    EmptyClipboard();
    HBITMAP bits = CreateBitmap(9, 2, 1, 1, "\xAA\x80\x55\0");
    SetClipboardData(CF_BITMAP, bits);
    CloseClipboard();
    formats("a bitmap");
    OpenClipboard(two);
    CALL(GetClipboardData(CF_BITMAP) == bits)
    packed("bitmap as a DIB", GetClipboardData(CF_DIB));
    CloseClipboard();

    OpenClipboard(one);
    EmptyClipboard();
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 64);
    BITMAPINFOHEADER *d = GlobalLock(g);
    d->biSize = sizeof *d;
    d->biWidth = 3;
    d->biHeight = 2;
    d->biPlanes = 1;
    d->biBitCount = 24;
    GlobalUnlock(g);
    CALL(SetClipboardData(CF_DIB, g) == g)
    CloseClipboard();
    formats("a DIB");
    OpenClipboard(two);
    BITMAP bm = { 0 };
    GetObjectA(GetClipboardData(CF_BITMAP), sizeof bm, &bm);
    say("API clipb DIB as a bitmap: %ld by %ld", bm.bmWidth, bm.bmHeight);
    CloseClipboard();

    RECT r = { 0, 0, 2000, 1000 };
    HDC mf = CreateEnhMetaFileA(0, 0, &r, 0);
    Rectangle(mf, 1, 1, 30, 20);
    HENHMETAFILE emf = CloseEnhMetaFile(mf);
    OpenClipboard(one);
    EmptyClipboard();
    CALL(SetClipboardData(CF_ENHMETAFILE, emf) == emf)
    CloseClipboard();
    formats("an enhanced metafile");
    OpenClipboard(two);
    h = GetClipboardData(CF_METAFILEPICT);
    METAFILEPICT *mp = h ? GlobalLock(h) : 0;
    say("API clipb enhanced metafile as a picture: %ld, %ld by %ld", mp ? mp->mm : 0, mp ? mp->xExt : 0, mp ? mp->yExt : 0);
    CloseClipboard();

    OpenClipboard(one);
    EmptyClipboard();
    CALL(SetClipboardData(0x201, (HANDLE)0x1234))
    CALL(SetClipboardData(CF_OWNERDISPLAY, 0))
    CloseClipboard();
    formats("private ones");

    CALL(RegisterClipboardFormatA("#1234"))
    CALL(RegisterClipboardFormatA(""))
    char name[20];
    UINT f = RegisterClipboardFormatA("Apiprobe format");
    CALL(GetClipboardFormatNameA(f, name, 20))
    CALL(GetClipboardFormatNameA(f, name, 4))
    CALL(GetClipboardFormatNameA(CF_TEXT, name, 20))

    CALL(ChangeClipboardChain(one, two))
    CALL(SetClipboardViewer((HWND)0xDEAD) == two)

    OpenClipboard(one);                     /* the owner goes with a promise to keep */
    EmptyClipboard();
    SetClipboardData(CF_TEXT, 0);
    CloseClipboard();
    DestroyWindow(one);
    formats("an owner that is gone");
    OpenClipboard(two);
    EmptyClipboard();
    CALL(DestroyWindow(two))                /* with the clipboard open */
    CALL(GetOpenClipboardWindow())
    CALL(OpenClipboard(0))
    CALL(CloseClipboard())
    if (was)
        SetClipboardViewer(was);
    UnregisterClassA("clipbprobe", 0);
}
