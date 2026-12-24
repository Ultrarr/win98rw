/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"

/* ------------------------------------------------ pointers, drag and drop */

/* a .CUR file in memory: one 32x32 1-bit image, hot spot hx, hy, a
 * filled square of side n in the corner (to tell the frames apart) */
static int make_cur(BYTE *o, int hx, int hy, int n)
{
    const int bits = 40 + 8 + 128 + 128;
    BYTE *p = o;
    WORD hd[3] = { 0, 2, 1 };
    memcpy(p, hd, 6); p += 6;
    p[0] = 32; p[1] = 32; p[2] = 2; p[3] = 0;
    *(WORD *)(p + 4) = (WORD)hx; *(WORD *)(p + 6) = (WORD)hy;
    *(DWORD *)(p + 8) = bits; *(DWORD *)(p + 12) = 22;
    p += 16;
    BITMAPINFOHEADER bh = { sizeof bh, 32, 64, 1, 1, BI_RGB, 0, 0, 0, 2, 0 };
    memcpy(p, &bh, sizeof bh); p += sizeof bh;
    DWORD pal[2] = { 0, 0xFFFFFF };
    memcpy(p, pal, 8); p += 8;
    for (int y = 0; y < 32; y++)            /* XOR: white square, bottom up */
        *(DWORD *)(p + y * 4) = 31 - y < n ? 0xFF : 0;
    p += 128;
    for (int y = 0; y < 32; y++)            /* AND: transparent but the square */
        *(DWORD *)(p + y * 4) = 31 - y < n ? 0xFFFFFF00 : 0xFFFFFFFF;
    p += 128;
    return (int)(p - o);
}

static BYTE *chunk(BYTE *p, const char *id, const void *data, DWORD n)
{
    memcpy(p, id, 4);
    *(DWORD *)(p + 4) = n;
    memcpy(p + 8, data, n);
    return p + 8 + ((n + 1) & ~1u);
}

static void test_mouse_params(void)
{
    int saved[3], got[3], params[3] = { 6, 10, 2 }, speed;
    POINT was, p;
    if (!SystemParametersInfoA(SPI_GETMOUSE, 0, saved, 0) ||
        !SystemParametersInfoA(SPI_GETMOUSESPEED, 0, &speed, 0) ||
        speed != 10 || saved[0] || saved[1] || saved[2])
        fail(213, "mouse defaults");
    GetCursorPos(&was);
    SetCursorPos(100, 100);
    mouse_event(MOUSEEVENTF_MOVE, 67, 51, 0, 0);
    GetCursorPos(&p);
    if (p.x != 167 || p.y != 151)
        fail(213, "default relative motion");
    if (!SystemParametersInfoA(SPI_SETMOUSE, 0, params, 0) ||
        !SystemParametersInfoA(SPI_GETMOUSE, 0, got, 0) ||
        got[0] != 6 || got[1] != 10 || got[2] != 2)
        fail(213, "mouse thresholds");
    /* kept as signed 16-bit numbers: Unreal's 10000h turns the speed up off,
     * and any level but 0 and 2 is as good as 1 */
    params[2] = 0x10000;
    SystemParametersInfoA(SPI_SETMOUSE, 0, params, 0);
    SystemParametersInfoA(SPI_GETMOUSE, 0, got, 0);
    if (got[2])
        fail(213, "a mouse level past 16 bits");
    params[2] = 0xFFFF;
    SystemParametersInfoA(SPI_SETMOUSE, 0, params, 0);
    SystemParametersInfoA(SPI_GETMOUSE, 0, got, 0);
    SetCursorPos(100, 100);
    mouse_event(MOUSEEVENTF_MOVE, 7, 0, 0, 0);
    GetCursorPos(&p);
    if (got[2] != -1 || p.x != 114)
        fail(213, "a negative mouse level");
    params[2] = 2;
    SystemParametersInfoA(SPI_SETMOUSE, 0, params, 0);
    SetCursorPos(167, 151);
    mouse_event(MOUSEEVENTF_MOVE, 6, 0, 0, 0);
    mouse_event(MOUSEEVENTF_MOVE, 0, -10, 0, 0);
    mouse_event(MOUSEEVENTF_MOVE, -11, 0, 0, 0);
    GetCursorPos(&p);
    SystemParametersInfoA(SPI_SETMOUSE, 0, saved, 0);
    SetCursorPos(was.x, was.y);
    if (p.x != 129 || p.y != 131)
        fail(213, "relative motion at both thresholds");
}

static int pointer_at(int x, int y)
{
    POINT p;
    GetCursorPos(&p);
    return p.x == x && p.y == y;
}

/* ClipCursor moves the pointer into the rectangle at once, SetCursorPos
 * keeps it there; the last row and column win in an empty one */
static void test_clip(void)
{
    static const RECT box = { 10, 10, 60, 60 }, none = { 300, 300, 200, 200 };
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN), ok;
    POINT was;
    GetCursorPos(&was);
    SetCursorPos(100, 100);
    ClipCursor(&box);
    ok = pointer_at(59, 59);
    SetCursorPos(100, 40);
    ok = ok && pointer_at(59, 40);
    SetCursorPos(0, 0);
    ok = ok && pointer_at(10, 10);
    mouse_event(MOUSEEVENTF_MOVE, 3000, 3000, 0, 0);
    ok = ok && pointer_at(59, 59);
    ClipCursor(&none);
    ok = ok && pointer_at(199, 199);
    ClipCursor(NULL);
    if (!ok)
        fail(294, "the pointer in ClipCursor's rectangle");
    SetCursorPos(-7, h + 9000);
    ok = pointer_at(0, h - 1);
    SetCursorPos(w + 5, 3);
    ok = ok && pointer_at(w - 1, 3);
    mouse_event(MOUSEEVENTF_MOVE, 3000, 3000, 0, 0);
    if (!ok || !pointer_at(w - 1, h - 1))
        fail(294, "the pointer past the screen");
    SetCursorPos(was.x, was.y);
}

/* A program's own mode puts the pointer in the middle and ends the clip;
 * the same mode once more and the way back leave it. From a desktop that
 * is not 16 bits deep. */
void test_mode_pointer(void)
{
    static const RECT box = { 10, 10, 60, 60 };
    DEVMODEA dm;
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    POINT was;
    GetCursorPos(&was);
    dm.dmSize = sizeof dm;
    dm.dmDriverExtra = 0;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = 16;
    ClipCursor(&box);
    if (ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN) != DISP_CHANGE_SUCCESSFUL || !pointer_at(w / 2, h / 2))
        fail(295, "the pointer in a program's own mode");
    SetCursorPos(100, 90);
    if (!pointer_at(100, 90))
        fail(295, "the clip after a mode change");
    ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN);
    if (!pointer_at(100, 90))
        fail(295, "the pointer in the same mode again");
    ChangeDisplaySettingsA(NULL, 0);
    if (!pointer_at(100, 90))
        fail(295, "the pointer back on the desktop");
    SetCursorPos(was.x, was.y);
    pump();
}

void test_cursors(void)
{
    test_mouse_params();
    test_clip();
    HCURSOR wait = LoadCursorA(NULL, (LPCSTR)IDC_WAIT), arrow = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    ICONINFO ii;
    if (!wait || !arrow || wait == arrow || !GetIconInfo(wait, &ii) || ii.fIcon)
        fail(119, "LoadCursor(IDC_WAIT)");
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    HCURSOR old = SetCursor(wait);
    if (GetCursor() != wait)
        fail(119, "SetCursor of the animated pointer");
    Sleep(300);
    pump();                                 /* its steps go on: nothing to see from here, nothing must break */
    SetCursor(old);

    /* an .ANI file: 2 frames, 3 steps (rate, seq), written and loaded back */
    static BYTE f[2048], cur[400];
    BYTE *p = f + 12;
    DWORD anih[9] = { 36, 2, 3, 32, 32, 1, 1, 6, 3 };   /* AF_ICON | AF_SEQUENCE */
    DWORD rate[3] = { 6, 12, 6 }, seq[3] = { 0, 1, 0 };
    p = chunk(p, "anih", anih, sizeof anih);
    p = chunk(p, "rate", rate, sizeof rate);
    p = chunk(p, "seq ", seq, sizeof seq);
    BYTE *list = p;
    memcpy(p, "LIST", 4);
    memcpy(p + 8, "fram", 4);
    p += 12;
    int n = make_cur(cur, 3, 4, 4);
    p = chunk(p, "icon", cur, (DWORD)n);
    n = make_cur(cur, 5, 6, 8);
    p = chunk(p, "icon", cur, (DWORD)n);
    *(DWORD *)(list + 4) = (DWORD)(p - list - 8);
    memcpy(f, "RIFF", 4);
    *(DWORD *)(f + 4) = (DWORD)(p - f - 8);
    memcpy(f + 8, "ACON", 4);
    HANDLE h = CreateFileA("C:\\GUITEST.ANI", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr;
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, f, (DWORD)(p - f), &wr, NULL))
        fail(120, "writing C:\\GUITEST.ANI");
    CloseHandle(h);
    HCURSOR a = LoadCursorFromFileA("C:\\GUITEST.ANI");
    if (!a || !GetIconInfo(a, &ii) || ii.fIcon || ii.xHotspot != 3 || ii.yHotspot != 4)
        fail(120, "LoadCursorFromFile of an .ANI");
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    HCURSOR b = LoadImageA(NULL, "C:\\GUITEST.ANI", IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
    old = SetCursor(b);
    Sleep(250);
    pump();
    SetCursor(old);
    if (!b || !DestroyCursor(a) || !DestroyCursor(b))
        fail(120, "LoadImage(LR_LOADFROMFILE) of an .ANI");
    DeleteFileA("C:\\GUITEST.ANI");
    /* start feedback: the arrow is the starting pointer until the program
     * (here one that never comes) takes input, at most 5 s */
    HMODULE user = GetModuleHandleA("USER32.DLL");
    void (WINAPI *feedback)(DWORD) = user ? (void *)GetProcAddress(user, "W98RW_StartFeedback") : NULL;
    HCURSOR starting = LoadCursorA(NULL, (LPCSTR)IDC_APPSTARTING);
    if (!feedback || !starting)
        fail(122, "W98RW_StartFeedback, IDC_APPSTARTING");
    old = SetCursor(arrow);
    feedback(0x7FFFFFF0);
    if (GetCursor() != starting)
        fail(122, "start feedback: no starting pointer");
    SetCursor(arrow);
    if (GetCursor() != starting)
        fail(122, "start feedback: SetCursor(arrow) gave the arrow");
    DWORD t0 = GetTickCount();
    while (GetCursor() == starting && GetTickCount() - t0 < 8000) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        pump();
    }
    if (GetCursor() != arrow)
        fail(122, "start feedback did not end");
    SetCursor(old);
    note("pointers: IDC_WAIT and IDC_APPSTARTING animated, .ANI with rate and seq, start feedback");
}

/* OLE32's DoDragDrop (LoadLibrary: GUITEST links only the three system
 * DLLs) from a source that drops at its third look, on a target window */
static int dt_enter, dt_over, dt_leave, dt_drop, ds_feedback;
static int ds_looks;
static HRESULT STDMETHODCALLTYPE x_qi(void *t, REFIID r, void **o) { *o = t; return S_OK; }
static ULONG STDMETHODCALLTYPE x_ref(void *t) { return 1; }
static HRESULT STDMETHODCALLTYPE ds_query(void *t, BOOL esc, DWORD keys) { return ++ds_looks >= 3 ? DRAGDROP_S_DROP : S_OK; }
static HRESULT STDMETHODCALLTYPE ds_feedback_(void *t, DWORD e) { ds_feedback++; return DRAGDROP_S_USEDEFAULTCURSORS; }
static HRESULT STDMETHODCALLTYPE dt_enter_(void *t, void *d, DWORD k, POINTL p, DWORD *e) { dt_enter++; *e &= DROPEFFECT_COPY; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_over_(void *t, DWORD k, POINTL p, DWORD *e) { dt_over++; *e &= DROPEFFECT_COPY; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_leave_(void *t) { dt_leave++; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_drop_(void *t, void *d, DWORD k, POINTL p, DWORD *e) { dt_drop++; *e &= DROPEFFECT_COPY; return S_OK; }
static void *ds_vt[] = { x_qi, x_ref, x_ref, ds_query, ds_feedback_ };
static void *dt_vt[] = { x_qi, x_ref, x_ref, dt_enter_, dt_over_, dt_leave_, dt_drop_ };
static void *do_vt[12] = { x_qi, x_ref, x_ref };     /* the data: never asked for here */
static void *ds_obj = ds_vt, *dt_obj = dt_vt, *do_obj = do_vt;

void test_dragdrop(HWND w)
{
    HMODULE ole = LoadLibraryA("OLE32.DLL");
    HRESULT (WINAPI *reg)(HWND, void *) = ole ? (void *)GetProcAddress(ole, "RegisterDragDrop") : NULL;
    HRESULT (WINAPI *revoke)(HWND) = ole ? (void *)GetProcAddress(ole, "RevokeDragDrop") : NULL;
    HRESULT (WINAPI *drag)(void *, void *, DWORD, DWORD *) = ole ? (void *)GetProcAddress(ole, "DoDragDrop") : NULL;
    if (!reg || !revoke || !drag)
        fail(121, "OLE32 drag and drop entry points");
    if (reg(w, &dt_obj) != S_OK || reg(w, &dt_obj) != DRAGDROP_E_ALREADYREGISTERED)
        fail(121, "RegisterDragDrop");
    RECT r;
    GetWindowRect(w, &r);
    POINT was;
    GetCursorPos(&was);
    SetCursorPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    DWORD e = 0;
    HRESULT hr = drag(&do_obj, &ds_obj, DROPEFFECT_COPY | DROPEFFECT_MOVE, &e);
    char b[96];
    wsprintfA(b, "DoDragDrop %08x effect %d: enter %d over %d leave %d drop %d feedback %d",
              (unsigned)hr, (int)e, dt_enter, dt_over, dt_leave, dt_drop, ds_feedback);
    if (hr != DRAGDROP_S_DROP || e != DROPEFFECT_COPY || dt_enter != 1 || dt_drop != 1 || dt_leave || !ds_feedback)
        fail(121, b);
    note(b);
    if (revoke(w) != S_OK || revoke(w) != DRAGDROP_E_NOTREGISTERED)
        fail(121, "RevokeDragDrop");
    /* nothing under the pointer: cancelled */
    ds_looks = 0;
    SetCursorPos(1, 1);
    hr = drag(&do_obj, &ds_obj, DROPEFFECT_COPY, &e);
    if (hr != DRAGDROP_S_CANCEL || e != DROPEFFECT_NONE)
        fail(121, "DoDragDrop without a target");
    SetCursorPos(was.x, was.y);
    FreeLibrary(ole);
}
