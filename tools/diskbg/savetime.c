/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long a window that comes and goes takes, with what is below painted
 * again: the size of a menu, a dialog and almost the screen, with
 * CS_SAVEBITS and without. Then drawing below such a window, and the memory
 * its picture takes. Run through scripts/wndgap.sh with PROBE=SAVETIME, on
 * Windows 98 SE from StartUp. */
#include <windows.h>
#include "opphase.h"

static HWND below;
static const char *cls;

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT p;
        BeginPaint(h, &p);
        for (int i = 0; i < 10; i++)
            TextOutA(p.hdc, 8, 4 + i * 18, "An item of the menu", 19);
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND make(int cx, int cy)
{
    return CreateWindowExA(WS_EX_TOPMOST, cls, "", WS_POPUP | WS_BORDER, 20, 20, cx, cy, NULL, NULL, NULL, NULL);
}

static int rounds(int n, int cx, int cy)
{
    for (int i = 0; i < n; i++) {
        HWND s = make(cx, cy);
        ShowWindow(s, SW_SHOWNOACTIVATE);
        UpdateWindow(s);
        pump();
        DestroyWindow(s);
        pump();
    }
    return 1;
}
static int menus(void) { return rounds(20, 160, 200); }
static int dialogs(void) { return rounds(10, 320, 240); }
static int large(void) { return rounds(5, 580, 420); }

static int fills(void)
{
    HDC dc = GetDC(below);
    for (int i = 0; i < 2000; i++)
        PatBlt(dc, 440, 400 + i % 8, 6, 6, PATCOPY);
    ReleaseDC(below, dc);
    return 1;
}
static int covered(void)                /* the same under a menu that is up */
{
    HWND s = make(160, 200);
    ShowWindow(s, SW_SHOWNOACTIVATE);
    int ok = fills();
    DestroyWindow(s);
    pump();
    return ok;
}

static const struct op { const char *name; int (*fn)(void); } ops[] = {
    { "menu-20", menus }, { "dialog-10", dialogs }, { "large-5", large }, { "fill-2000", fills }, { "fill-under-2000", covered },
};

static DWORD avail(void)
{
    MEMORYSTATUS m = { sizeof m };
    GlobalMemoryStatus(&m);
    return m.dwAvailPhys / 1024;
}

void WINAPI start(void)
{
    static const char *const names[] = { "TIMESAVE", "TIMEPLAIN" };
    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)(COLOR_MENU + 1), NULL, NULL };
    LARGE_INTEGER a, b, f;
    char line[120];
    for (int i = 0; i < 2; i++) {
        wc.style = i ? 0 : CS_SAVEBITS;
        wc.lpszClassName = names[i];
        RegisterClassA(&wc);
    }
    Sleep(4000);                        /* the desktop is up */
    /* what programs have on the screen: labels and lists */
    below = CreateWindowExA(WS_EX_TOPMOST, names[1], "", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 620, 440, NULL, NULL, NULL, NULL);
    for (int i = 0; i < 40; i++)
        CreateWindowExA(0, "STATIC", "&Name of a field:", WS_CHILD | WS_VISIBLE, 200 + i / 20 * 110, 8 + i % 20 * 20, 100, 16, below, NULL, NULL, NULL);
    for (int k = 0; k < 2; k++) {
        HWND l = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "", WS_CHILD | WS_VISIBLE, 10, 200 + k * 110, 170, 100, below, NULL, NULL, NULL);
        for (int i = 0; i < 20; i++)
            SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"A line of the list");
    }
    ShowWindow(below, SW_SHOWNOACTIVATE);
    pump();
    QueryPerformanceFrequency(&f);
    for (int k = 0; k < 2; k++) {
        cls = names[k];
        for (int i = 0; i < (int)(sizeof ops / sizeof *ops); i++) {
            int ok = ops[i].fn();
            Sleep(20);
            QueryPerformanceCounter(&a);
            phase(i + 1);
            ok &= ops[i].fn();
            phase(0);
            QueryPerformanceCounter(&b);
            wsprintfA(line, "SAVETIME %s %s us=%lu%s\r\n", k ? "plain" : "saved", ops[i].name,
                      (DWORD)MulDiv((int)(b.QuadPart - a.QuadPart), 1000000, (int)f.QuadPart), ok ? "" : " FAIL");
            emit(line);
        }
        DWORD m0 = avail(), m1;
        HWND s = make(580, 420);
        ShowWindow(s, SW_SHOWNOACTIVATE);
        pump();
        m1 = avail();
        DestroyWindow(s);
        pump();
        wsprintfA(line, "SAVETIME %s memory KiB free=%lu shown=%lu gone=%lu\r\n", k ? "plain" : "saved", m0, m1, avail());
        emit(line);
    }
    emit("SAVETIME done\r\n");
    ExitProcess(0);
}
