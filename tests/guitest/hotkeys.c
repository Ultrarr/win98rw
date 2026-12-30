/* SPDX-License-Identifier: GPL-2.0-or-later
 * Hot keys: RegisterHotKey's answers, WM_HOTKEY before the keys that wait,
 * and what the window in front gets, as on Windows 98 SE (HOTKPROB). */
#include "guitest.h"

static HWND win;

static void press(BYTE vk)
{
    keybd_event(vk, 0x43, 0, 0);
    keybd_event(vk, 0x43, KEYEVENTF_KEYUP, 0);
}

/* the next key or hot key message of this thread */
static int next(UINT m, WPARAM wp, LPARAM lp)
{
    MSG g;
    while (PeekMessageA(&g, NULL, 0, 0, PM_REMOVE)) {
        if (g.message == WM_APP || g.message == WM_HOTKEY || (g.message >= WM_KEYFIRST && g.message <= WM_KEYLAST))
            return g.message == m && g.wParam == wp && (m != WM_HOTKEY || g.lParam == lp) &&
                   (m != WM_KEYUP || (g.lParam & 0x40000000) == lp);
        DispatchMessageA(&g);
    }
    return m == 0;
}

static DWORD WINAPI another(LPVOID p)
{
    int bad = RegisterHotKey(win, 5, 0, VK_F8) || UnregisterHotKey(win, 1);
    return bad || !RegisterHotKey(NULL, 5, 0, VK_F8);
}

static int check(void)
{
    if (!RegisterHotKey(win, 1, 0, VK_F9) || RegisterHotKey(win, 2, 0, VK_F9) || !RegisterHotKey(win, 2, MOD_SHIFT, VK_F9))
        return 1;
    if (!RegisterHotKey(win, 2, 0, VK_F7) || !RegisterHotKey(NULL, 3, MOD_SHIFT, VK_F9) || RegisterHotKey(NULL, 4, 0, VK_F9))
        return 2;                       /* the same number: another key in place of the first */
    if (RegisterHotKey((HWND)0x7776, 1, 0, VK_F6) || UnregisterHotKey(win, 77))
        return 3;
    DWORD r = 1, tid;
    HANDLE h = CreateThread(NULL, 0, another, NULL, 0, &tid);
    WaitForSingleObject(h, 5000);
    GetExitCodeThread(h, &r);
    CloseHandle(h);
    if (r || !RegisterHotKey(win, 5, 0, VK_F8))
        return 4;                       /* a thread's go with it */
    GetQueueStatus(QS_HOTKEY | QS_POSTMESSAGE);
    if (!PostMessageA(win, WM_HOTKEY, 0, 0) || GetQueueStatus(QS_HOTKEY) ||
        !(HIWORD(GetQueueStatus(QS_POSTMESSAGE)) & QS_POSTMESSAGE) || !next(WM_HOTKEY, 0, 0))
        return 10;
    /* A posted character overtakes the injected keys on SE, even with
     * PM_QS_INPUT. Only the posted bit is new when both are waiting. */
    const UINT mask = QS_KEY | QS_POSTMESSAGE;
    GetQueueStatus(mask);
    press('N');
    if (GetQueueStatus(mask) != MAKELONG(QS_KEY, QS_KEY) || !PostMessageA(win, WM_CHAR, 'z', 0) ||
        GetQueueStatus(mask) != MAKELONG(QS_POSTMESSAGE, mask))
        return 13;
    MSG g;
    if (!PeekMessageA(&g, NULL, 0, 0, PM_REMOVE | (QS_INPUT << 16)) || g.message != WM_CHAR || g.wParam != 'z' ||
        !next(WM_KEYDOWN, 'N', 0) || !next(WM_KEYUP, 'N', 0x40000000))
        return 14;
    if (!PostMessageA(win, WM_KEYDOWN, 'N', 0) || GetQueueStatus(mask) != MAKELONG(QS_POSTMESSAGE, QS_POSTMESSAGE) ||
        !next(WM_KEYDOWN, 'N', 0) || !PostMessageA(win, WM_KEYUP, 'N', 0) || !next(WM_KEYUP, 'N', 0))
        return 15;
    press('X');
    press(VK_F9);
    if (GetQueueStatus(QS_HOTKEY) || !(HIWORD(GetQueueStatus(QS_POSTMESSAGE)) & QS_POSTMESSAGE))
        return 11;
    if (!PostMessageA(win, WM_APP, 0, 0))
        return 12;
    if (!next(WM_HOTKEY, 1, MAKELPARAM(0, VK_F9)) || !next(WM_APP, 0, 0) ||
        !next(WM_KEYDOWN, 'X', 0) || !next(WM_KEYUP, 'X', 0x40000000) ||
        !next(WM_KEYUP, VK_F9, 0) || !next(0, 0, 0))
        return 5;
    keybd_event(VK_SHIFT, 0x2A, 0, 0);
    press(VK_F9);
    keybd_event(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP, 0);
    if (!next(WM_HOTKEY, 3, MAKELPARAM(MOD_SHIFT, VK_F9)) || !next(WM_KEYDOWN, VK_SHIFT, 0) || !next(WM_KEYUP, VK_F9, 0) ||
        !next(WM_KEYUP, VK_SHIFT, 0x40000000) || !next(0, 0, 0))
        return 6;
    if (!UnregisterHotKey(NULL, 3) || UnregisterHotKey(NULL, 3) || !UnregisterHotKey(win, 1))
        return 7;
    press(VK_F9);
    if (!next(WM_KEYDOWN, VK_F9, 0) || !next(WM_KEYUP, VK_F9, 0x40000000))
        return 8;
    return 0;
}

void test_hotkeys(void)
{
    win = CreateWindowA("STATIC", "hot keys", WS_POPUP | WS_VISIBLE, 50, 50, 200, 100, NULL, NULL, GetModuleHandleA(NULL), NULL);
    SetForegroundWindow(win);
    SetFocus(win);
    pump();
    int bad = check();
    DestroyWindow(win);                 /* F7 and F8 go with it */
    if (!bad && !RegisterHotKey(NULL, 9, 0, VK_F7))
        bad = 9;
    UnregisterHotKey(NULL, 9);
    char what[40];
    wsprintfA(what, "hot keys: step %d", bad);
    if (bad)
        fail(304, what);
}
