/* W16APP.EXE - a 16-bit Windows program in C (Open Watcom, Win16 large
 * model) for W16TEST: KERNEL32's CreateProcess runs it as a Win16 task
 * (W16RUN.EXE, w16/task16.c). It checks its command line, module name,
 * environment and local heap, sends a message to its own window (a call
 * back into the task on its own stack) and runs a message loop; it ends
 * with exit code 42, or 10 + the number of the check that failed.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdlib.h>
#include <string.h>

static int bad;

LRESULT FAR PASCAL __export AppProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_USER + 5:
        return (LRESULT)w * 3;
    case WM_USER + 6:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(bad ? bad : 42);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char path[128];
    WNDCLASS wc;
    HWND h;
    MSG msg;
    HLOCAL l;
    int n;
    if (prev)
        return 10;
    if (lstrcmp(cmd, "hello 16") != 0)
        return cmd[0] == ' ' ? 18 : cmd[0] == 'h' ? 19 : 17;
    n = GetModuleFileName(inst, path, sizeof path);
    if (n < 10 || lstrcmpi(path + n - 10, "W16APP.EXE") != 0)
        return 11;
    l = LocalAlloc(LMEM_FIXED, 100);
    if (!l)
        return 12;
    LocalFree(l);
    if (!getenv("PATH"))
        return 13;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = AppProc;
    wc.hInstance = inst;
    wc.lpszClassName = "W16APP";
    if (!RegisterClass(&wc))
        return 14;
    h = CreateWindow("W16APP", "W16APP", WS_OVERLAPPEDWINDOW, 0, 0, 100, 80, NULL, NULL, inst, NULL);
    if (!h)
        return 15;
    if (SendMessage(h, WM_USER + 5, 7, 0) != 21)
        bad = 16;
    PostMessage(h, WM_USER + 6, 0, 0);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}
