/* STRTPRBW.EXE - the 16-bit Windows child of STRTPROB.EXE: the variables
 * GetDOSEnvironment gives it, nCmdShow, its command line and where its
 * window with a default place comes up, written to STRTPROB.OUT.
 * Open Watcom, Win16 large model.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static HFILE f;

static void put(LPCSTR s)
{
    _lwrite(f, s, lstrlen(s));
    _lwrite(f, "\r\n", 2);
}

LRESULT FAR PASCAL __export Proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProc(h, m, w, l); }

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char b[200];
    LPSTR e = (LPSTR)GetDOSEnvironment();
    WNDCLASS c;
    HWND h;
    RECT r;
    int i;
    f = _lcreat("STRTPROB.OUT", 0);
    if (f == HFILE_ERROR)
        return 1;
    for (; *e; e += lstrlen(e) + 1) {
        put(e);
    }
    wsprintf(b, "after: %u, %s", *(WORD FAR *)(e + 1), (LPSTR)(e + 3));
    put(b);
    wsprintf(b, "show=%d tail=%s", show, cmd);
    put(b);
    for (i = 0; i < sizeof c; i++)
        ((char *)&c)[i] = 0;
    c.lpfnWndProc = Proc;
    c.hInstance = inst;
    c.lpszClassName = "STRTPRBW";
    RegisterClass(&c);
    h = CreateWindow("STRTPRBW", "w", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                     NULL, NULL, inst, NULL);
    GetWindowRect(h, &r);
    wsprintf(b, "made: %d,%d %dx%d", r.left, r.top, r.right - r.left, r.bottom - r.top);
    put(b);
    ShowWindow(h, show);
    GetWindowRect(h, &r);
    wsprintf(b, "shown: %d,%d %dx%d%s", r.left, r.top, r.right - r.left, r.bottom - r.top,
             (LPSTR)(IsZoomed(h) ? " zoomed" : ""));
    put(b);
    put("end of the Win16 program");
    _lclose(f);
    DestroyWindow(h);
    return 0;
}
