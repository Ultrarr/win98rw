/* WCLPROBE.EXE - windowed DirectDraw on Windows 98 and win98rw: a
 * window's clipper on the shared primary while another window covers
 * part of it. It logs the clip list (relative to the client origin),
 * IsClipListChanged around a move of the covering window, and which of
 * four screen points each kind of Blt to the primary changes: inside
 * the window, under the covering window, beside the client area in the
 * window frame and on the desktop. It also logs BltFast, Lock and a Blt
 * without a clip list, a hidden and a minimized window, and a window
 * partly off the screen. Each part runs on the default device and on an
 * emulation-only one. The log goes to C:\WCLPROBE.LOG (appended) and the
 * emulator debug console, or the console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static HWND win_a, win_b;
static char line[512];
static IDirectDraw *dd;
static IDirectDrawSurface *prim;
static const char *dev;
static DWORD fill_value, bpp;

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
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static void settle(void)
{
    for (int i = 0; i < 10; i++) {
        pump();
        Sleep(30);
    }
}

static void say(const char *what, HRESULT hr)
{
    wsprintfA(line, "WCLPROBE: %s: %s %08lx", dev, what, (unsigned long)hr);
    note(line);
}

static POINT origin(void)
{
    POINT o = { 0, 0 };
    ClientToScreen(win_a, &o);
    return o;
}

/* the screen pixel at x, y as the primary holds it */
static DWORD pixel(int x, int y, HRESULT *res)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    *res = IDirectDrawSurface_Lock(prim, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (*res)
        return 0;
    BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch + x * (int)(bpp / 8);
    DWORD v = 0;
    for (DWORD i = 0; i < bpp / 8; i++)
        v |= (DWORD)p[i] << (8 * i);
    IDirectDrawSurface_Unlock(prim, NULL);
    return v;
}

static void repaint(void)
{
    RedrawWindow(NULL, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    InvalidateRect(win_a, NULL, TRUE);
    InvalidateRect(win_b, NULL, TRUE);
    UpdateWindow(win_a);
    UpdateWindow(win_b);
    settle();
}

/* Which points now hold the fill value: inside the client area, under
 * the covering window, in the frame left of the client area, on the
 * desktop above the window. */
static void points(const char *what, HRESULT hr)
{
    POINT o = origin();
    RECT b;
    GetWindowRect(win_b, &b);
    int xy[4][2] = {
        { o.x + 10, o.y + 10 },
        { (b.left + b.right) / 2, (b.top + b.bottom) / 2 },
        { o.x - 2, o.y + 30 },
        { o.x + 30, o.y - 40 },
    };
    char r[4];
    HRESULT lk = 0;
    for (int i = 0; i < 4; i++) {
        HRESULT h;
        DWORD v = pixel(xy[i][0], xy[i][1], &h);
        if (h) lk = h;
        r[i] = h ? '?' : v == fill_value ? 'F' : '.';
    }
    wsprintfA(line, "WCLPROBE: %s: %s %08lx: inside %c covered %c frame %c desktop %c%s", dev, what,
              (unsigned long)hr, r[0], r[1], r[2], r[3], lk ? " (lock failed)" : "");
    note(line);
    repaint();
}

static void cliplist(IDirectDrawClipper *c, const char *what)
{
    static BYTE buf[sizeof(RGNDATAHEADER) + 32 * sizeof(RECT)];
    RGNDATA *rgn = (RGNDATA *)buf;
    DWORD size = 0;
    HRESULT hr = IDirectDrawClipper_GetClipList(c, NULL, NULL, &size);
    DWORD need = size;
    if (!hr && size <= sizeof buf)
        hr = IDirectDrawClipper_GetClipList(c, NULL, rgn, &size);
    if (hr || need > sizeof buf) {
        wsprintfA(line, "WCLPROBE: %s: clip list %s: %08lx size %lu", dev, what, (unsigned long)hr,
                  (unsigned long)need);
        note(line);
        return;
    }
    POINT o = origin();
    int n = wsprintfA(line, "WCLPROBE: %s: clip list %s: %lu rects", dev, what, (unsigned long)rgn->rdh.nCount);
    RECT *r = (RECT *)rgn->Buffer;
    for (DWORD i = 0; i < rgn->rdh.nCount && i < 12; i++)
        n += wsprintfA(line + n, " (%ld,%ld)-(%ld,%ld)", r[i].left - o.x, r[i].top - o.y, r[i].right - o.x,
                       r[i].bottom - o.y);
    note(line);
}

static IDirectDrawSurface *offscreen(int w, int h, DWORD value)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    IDirectDrawSurface *s = NULL;
    if (IDirectDraw_CreateSurface(dd, &d, &s, NULL))
        return NULL;
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = value;
    IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    return s;
}

static void blts(IDirectDrawClipper *c)
{
    POINT o = origin();
    RECT cr, dr;
    GetClientRect(win_a, &cr);
    dr = cr;
    OffsetRect(&dr, o.x, o.y);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = fill_value;
    points("Blt colour fill", IDirectDrawSurface_Blt(prim, &dr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
    IDirectDrawSurface *s = offscreen(cr.right, cr.bottom, fill_value);
    IDirectDrawSurface *h = offscreen(cr.right / 2, cr.bottom / 2, fill_value);
    if (!s || !h) {
        note("WCLPROBE: no offscreen surface");
        return;
    }
    points("Blt copy", IDirectDrawSurface_Blt(prim, &dr, s, NULL, DDBLT_WAIT, NULL));
    points("Blt stretch", IDirectDrawSurface_Blt(prim, &dr, h, NULL, DDBLT_WAIT, NULL));
    DDCOLORKEY k = { fill_value ^ 1, fill_value ^ 1 };
    IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &k);
    points("Blt source key", IDirectDrawSurface_Blt(prim, &dr, s, NULL, DDBLT_KEYSRC | DDBLT_WAIT, NULL));
    fx.dwROP = SRCCOPY;
    points("Blt ROP SRCCOPY", IDirectDrawSurface_Blt(prim, &dr, s, NULL, DDBLT_ROP | DDBLT_WAIT, &fx));
    /* a destination reaching 20 pixels left of the client area */
    RECT wide = dr;
    wide.left -= 20;
    points("Blt copy wider than the client", IDirectDrawSurface_Blt(prim, &wide, h, NULL, DDBLT_WAIT, NULL));
    points("Blt fill wider than the client", IDirectDrawSurface_Blt(prim, &wide, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
    RECT src = { 0, 0, 16, 16 };
    points("BltFast", IDirectDrawSurface_BltFast(prim, (DWORD)o.x, (DWORD)o.y, s, &src, DDBLTFAST_WAIT));
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface_Lock(prim, &dr, &d, DDLOCK_WAIT, NULL);
    wsprintfA(line, "WCLPROBE: %s: Lock client rect %08lx", dev, (unsigned long)hr);
    note(line);
    if (!hr)
        IDirectDrawSurface_Unlock(prim, NULL);
    /* the clipper without a window and without a list */
    IDirectDrawClipper_SetHWnd(c, 0, NULL);
    points("Blt copy, clipper without window", IDirectDrawSurface_Blt(prim, &dr, s, NULL, DDBLT_WAIT, NULL));
    cliplist(c, "without window");
    IDirectDrawClipper_SetHWnd(c, 0, win_a);
    IDirectDrawSurface_SetClipper(prim, NULL);
    points("Blt copy, no clipper", IDirectDrawSurface_Blt(prim, &dr, s, NULL, DDBLT_WAIT, NULL));
    IDirectDrawSurface_SetClipper(prim, c);
    IDirectDrawSurface_Release(s);
    IDirectDrawSurface_Release(h);
}

static void changed(IDirectDrawClipper *c, const char *what)
{
    BOOL ch = 7;
    HRESULT hr = IDirectDrawClipper_IsClipListChanged(c, &ch);
    wsprintfA(line, "WCLPROBE: %s: IsClipListChanged %s: %08lx changed %d", dev, what, (unsigned long)hr, ch);
    note(line);
}

/* a clipper with its own list: the upper half of the client area and
 * the left half of the lower half */
static void own_list(void)
{
    IDirectDrawClipper *c = NULL;
    if (IDirectDraw_CreateClipper(dd, 0, &c, NULL))
        return;
    POINT o = origin();
    RECT cr;
    GetClientRect(win_a, &cr);
    static BYTE buf[sizeof(RGNDATAHEADER) + 2 * sizeof(RECT)];
    RGNDATA *rgn = (RGNDATA *)buf;
    rgn->rdh.dwSize = sizeof(RGNDATAHEADER);
    rgn->rdh.iType = RDH_RECTANGLES;
    rgn->rdh.nCount = 2;
    rgn->rdh.nRgnSize = 2 * sizeof(RECT);
    RECT *r = (RECT *)rgn->Buffer;
    SetRect(&r[0], o.x, o.y, o.x + cr.right, o.y + cr.bottom / 2);
    SetRect(&r[1], o.x, o.y + cr.bottom / 2, o.x + cr.right / 2, o.y + cr.bottom);
    rgn->rdh.rcBound = r[0];
    rgn->rdh.rcBound.bottom = r[1].bottom;
    changed(c, "new clipper");
    say("SetClipList", IDirectDrawClipper_SetClipList(c, rgn, 0));
    changed(c, "list set");
    cliplist(c, "own list");
    changed(c, "after GetClipList");
    changed(c, "again");
    RECT part = { o.x + 10, o.y + 10, o.x + 40, o.y + 40 };
    DWORD size = 0;
    HRESULT hr = IDirectDrawClipper_GetClipList(c, &part, NULL, &size);
    wsprintfA(line, "WCLPROBE: %s: own list in a 30x30 rect: %08lx size %lu", dev, (unsigned long)hr, (unsigned long)size);
    note(line);
    static BYTE got[sizeof(RGNDATAHEADER) + 8 * sizeof(RECT)];
    RGNDATA *g = (RGNDATA *)got;
    size = sizeof got;
    hr = IDirectDrawClipper_GetClipList(c, &part, g, &size);
    int n = wsprintfA(line, "WCLPROBE: %s: own list in a 30x30 rect, read: %08lx size %lu count %lu", dev,
                      (unsigned long)hr, (unsigned long)size, hr ? 0ul : (unsigned long)g->rdh.nCount);
    for (DWORD i = 0; !hr && i < g->rdh.nCount && i < 8; i++) {
        RECT *q = (RECT *)g->Buffer + i;
        n += wsprintfA(line + n, " (%ld,%ld)-(%ld,%ld)", q->left - o.x, q->top - o.y, q->right - o.x, q->bottom - o.y);
    }
    if (!hr)
        n += wsprintfA(line + n, " bound (%ld,%ld)-(%ld,%ld)", g->rdh.rcBound.left - o.x, g->rdh.rcBound.top - o.y,
                       g->rdh.rcBound.right - o.x, g->rdh.rcBound.bottom - o.y);
    note(line);
    size = 40;
    hr = IDirectDrawClipper_GetClipList(c, NULL, g, &size);
    wsprintfA(line, "WCLPROBE: %s: own list into 40 bytes: %08lx size %lu", dev, (unsigned long)hr, (unsigned long)size);
    note(line);
    say("SetHWnd with a list", IDirectDrawClipper_SetHWnd(c, 0, win_a));
    cliplist(c, "list then window");
    say("SetClipList with a window", IDirectDrawClipper_SetClipList(c, rgn, 0));
    IDirectDrawClipper_SetHWnd(c, 0, NULL);
    say("SetClipList after the window", IDirectDrawClipper_SetClipList(c, rgn, 0));
    say("SetClipper own list", IDirectDrawSurface_SetClipper(prim, c));
    RECT dr = { o.x, o.y, o.x + cr.right, o.y + cr.bottom };
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = fill_value;
    points("Blt colour fill, own list", IDirectDrawSurface_Blt(prim, &dr, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
    IDirectDrawSurface_SetClipper(prim, NULL);
    IDirectDrawClipper_Release(c);
}

static void device(GUID *guid, const char *name)
{
    dev = name;
    HRESULT hr = DirectDrawCreate(guid, &dd, NULL);
    say("DirectDrawCreate", hr);
    if (hr)
        return;
    say("normal", IDirectDraw_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(dd, &d, &prim, NULL);
    say("primary", hr);
    if (hr) {
        IDirectDraw_Release(dd);
        return;
    }
    IDirectDrawSurface_GetSurfaceDesc(prim, &d);
    bpp = d.ddpfPixelFormat.dwRGBBitCount;
    fill_value = bpp == 8 ? 0x5A : bpp == 16 ? 0x2A5A : 0x5A2A5A;
    wsprintfA(line, "WCLPROBE: %s: primary %lux%lu %lu bpp", dev, (unsigned long)d.dwWidth,
              (unsigned long)d.dwHeight, (unsigned long)bpp);
    note(line);
    IDirectDrawClipper *c = NULL;
    say("CreateClipper", IDirectDraw_CreateClipper(dd, 0, &c, NULL));
    if (!c)
        goto out;
    cliplist(c, "new clipper");
    say("SetHWnd", IDirectDrawClipper_SetHWnd(c, 0, win_a));
    say("SetClipper", IDirectDrawSurface_SetClipper(prim, c));
    cliplist(c, "covered");
    BOOL ch = 7;
    say("IsClipListChanged after GetClipList", IDirectDrawClipper_IsClipListChanged(c, &ch));
    wsprintfA(line, "WCLPROBE: %s: changed %d", dev, ch);
    note(line);
    RECT b;
    GetWindowRect(win_b, &b);
    SetWindowPos(win_b, NULL, b.left + 10, b.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    settle();
    ch = 7;
    say("IsClipListChanged after moving the cover", IDirectDrawClipper_IsClipListChanged(c, &ch));
    wsprintfA(line, "WCLPROBE: %s: changed %d", dev, ch);
    note(line);
    cliplist(c, "cover moved");
    changed(c, "window clipper after GetClipList");
    changed(c, "window clipper again");
    SetWindowPos(win_b, NULL, b.left, b.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    settle();
    repaint();
    blts(c);
    own_list();
    /* the window partly off the left of the screen */
    RECT a;
    GetWindowRect(win_a, &a);
    SetWindowPos(win_a, NULL, -100, a.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    settle();
    cliplist(c, "partly off screen");
    SetWindowPos(win_a, NULL, a.left, a.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    settle();
    ShowWindow(win_b, SW_HIDE);
    settle();
    cliplist(c, "uncovered");
    ShowWindow(win_b, SW_SHOWNOACTIVATE);
    settle();
    ShowWindow(win_a, SW_MINIMIZE);
    settle();
    cliplist(c, "minimized");
    ShowWindow(win_a, SW_RESTORE);
    settle();
    ShowWindow(win_a, SW_HIDE);
    settle();
    cliplist(c, "hidden");
    ShowWindow(win_a, SW_SHOW);
    SetWindowPos(win_b, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    settle();
    cliplist(c, "shown again");
    IDirectDrawSurface_SetClipper(prim, NULL);
    IDirectDrawClipper_Release(c);
out:
    IDirectDrawSurface_Release(prim);
    prim = NULL;
    IDirectDraw_Release(dd);
    dd = NULL;
    settle();
}

static int has(const char *cmd, const char *sw)
{
    for (const char *p = cmd; *p; p++)
        if ((*p == '/' || *p == '-') && (p[1] | 32) == *sw)
            return 1;
    return 0;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, "t")) {
        log_file = CreateFileA("C:\\WCLPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    note("WCLPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "wclprobe";
    RegisterClassA(&wc);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "wclcover";
    RegisterClassA(&wc);
    win_a = CreateWindowExA(0, "wclprobe", "WCLPROBE", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 120, 100, 260, 200,
                            NULL, NULL, wc.hInstance, NULL);
    win_b = CreateWindowExA(WS_EX_TOPMOST, "wclcover", "", WS_POPUP | WS_VISIBLE, 300, 200, 120, 90, NULL, NULL,
                            wc.hInstance, NULL);
    SetForegroundWindow(win_a);
    settle();
    device(NULL, "default");
    device((GUID *)DDCREATE_EMULATIONONLY, "emulation");
    DestroyWindow(win_b);
    DestroyWindow(win_a);
    pump();
    note("WCLPROBE: done");
    ExitProcess(0);
}
