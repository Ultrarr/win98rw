/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"
#include <commctrl.h>

static int same_prefix(const char *s, const char *p) { while (*p && *p == *s) p++, s++; return !*p; }
static int contains(const char *s, const char *p) { for (; *s; s++) if (same_prefix(s, p)) return 1; return 0; }

/* ---- the child process (GUITEST /P) and its peer window in the parent */

static int child_painted;
static LPARAM child_notified;
static LRESULT CALLBACK child_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    /* the parent is the same EXE at the same address: a message to the
     * child's window run in the parent's process (wrong) would find this
     * procedure there too, so the procedure says where it runs */
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (m >= WM_USER + 5 && m <= WM_USER + 9 && pid != GetCurrentProcessId())
        return -1;
    switch (m) {
    case WM_USER + 5:
        return (LRESULT)(wp * 2 + (WPARAM)lp);
    case WM_USER + 8:                   /* SendNotifyMessage from the parent */
        child_notified = lp;
        return 0;
    case WM_USER + 9:
        return child_notified;
    case WM_USER + 6:                   /* a send back to the parent, inside a send */
        return SendMessageA((HWND)wp, WM_USER + 7, 0, 0) + 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(255, 0, 0));
        FillRect(dc, &r, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        child_painted = 1;
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(5);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

void child_main(HINSTANCE inst)
{
    /* the parent has a class of this name too: classes are per process */
    WNDCLASSA wc = { 0, child_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                     (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTest" };
    if (!RegisterClassA(&wc))
        ExitProcess(90);
    HWND w = CreateWindowExA(0, "GuiTest", "GUITEST starting", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             200, 60, 160, 120, NULL, NULL, inst, NULL);
    if (!w)
        ExitProcess(91);
    /* a COMCTL32 tooltip subclasses the window, as Winamp's do: its
     * procedure is then COMCTL32's (shared), which calls ours. The
     * parent's messages must still run here, not in the parent. */
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *init)(void) = cc ? (void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls") : NULL;
    if (init)
        init();
    HWND tip = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, NULL, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, w, NULL, inst, NULL);
    TOOLINFOA ti = { 0 };
    ti.cbSize = TTTOOLINFOA_V1_SIZE;
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = w;
    ti.uId = (UINT_PTR)w;
    ti.lpszText = "GUITEST child";
    if (!tip || !SendMessageA(tip, TTM_ADDTOOLA, 0, (LPARAM)&ti) || GetWindowLongA(w, GWL_WNDPROC) == (LONG)child_proc)
        ExitProcess(93);
    SetWindowTextA(w, "GUITEST child");
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    /* Leave the pointer hidden, as some full-screen games do. */
    ShowCursor(FALSE);
    ShowCursor(FALSE);
    ExitProcess(child_painted ? (UINT)m.wParam + 40 : 92);
}

/* GUITEST /L: starts /P and ends, so that the program with the window is
 * not the shell's own child (SHELL /T, the foreground lock) */
void launcher_main(void)
{
    char line[] = "GUITEST.EXE /P";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    ExitProcess(CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ? 0 : 94);
}

static LRESULT CALLBACK peer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER + 7)
        return 98;
    return DefWindowProcA(h, m, wp, lp);
}

void test_processes(HINSTANCE inst)
{
    WNDCLASSA pc = { 0, peer_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GuiTestPeer" };
    RegisterClassA(&pc);
    HWND peer = CreateWindowExA(0, "GuiTestPeer", "peer", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    char line[] = "GUITEST.EXE /P";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(64, "CreateProcessA of a Win32 GUI program");
    HWND cw = NULL;
    for (int i = 0; i < 300 && !cw; i++) {
        pump();
        Sleep(10);
        cw = FindWindowA("GuiTest", "GUITEST child");
    }
    if (!cw) {
        DWORD code = 0;
        char b[64];
        GetExitCodeProcess(pi.hProcess, &code);
        wsprintfA(b, "the child's window did not appear (child: %d)", (int)code);
        fail(64, b);
    }
    DWORD cpid = 0;
    GetWindowThreadProcessId(cw, &cpid);
    if (cpid != pi.dwProcessId || cpid == GetCurrentProcessId())
        fail(65, "GetWindowThreadProcessId");
    if (SendMessageA(cw, WM_USER + 5, 20, 2) != 42)
        fail(66, "SendMessage to another process");
    char t[32];
    if (!SetWindowTextA(cw, "renamed") || SendMessageA(cw, WM_GETTEXT, sizeof t, (LPARAM)t) != 7 ||
        !same(t, "renamed") || GetWindowTextA(cw, t, sizeof t) != 7)
        fail(67, "WM_SETTEXT/WM_GETTEXT between processes");
    if (SendMessageA(cw, WM_USER + 6, (WPARAM)peer, 0) != 99)
        fail(68, "a send back from the other process");
    /* SendNotifyMessage to the other process's (subclassed) window: the
     * message runs there, in the window's thread, when it next looks */
    if (!SendNotifyMessageA(cw, WM_USER + 8, 0, 1234))
        fail(152, "SendNotifyMessage to another process");
    LRESULT seen = 0;
    for (int i = 0; i < 100 && seen != 1234; i++) {
        pump();
        Sleep(10);
        seen = SendMessageA(cw, WM_USER + 9, 0, 0);
    }
    if (seen != 1234)
        fail(152, "SendNotifyMessage did not reach the other process's window");
    for (int i = 0; i < 20; i++) {
        pump();
        Sleep(10);
    }
    RECT r;
    GetClientRect(cw, &r);
    POINT c = { r.right / 2, r.bottom / 2 };
    ClientToScreen(cw, &c);
    HDC sdc = GetDC(NULL);
    check_pixel(69, sdc, c.x, c.y, RGB(255, 0, 0), "the child's painting");
    ReleaseDC(NULL, sdc);
    int shown = ShowCursor(TRUE);
    PostMessageA(cw, WM_CLOSE, 0, 0);
    DWORD code = 0;
    for (int i = 0; i < 300 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++)
        pump();
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != 45 || IsWindow(cw)) {
        char b[64];
        wsprintfA(b, "the child's end: exit code %d", (int)code);
        fail(70, b);
    }
    if (ShowCursor(FALSE) != shown - 1)
        fail(212, "the child changed the parent's cursor count on exit");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DestroyWindow(peer);
    pump();
}

/* GUITEST /F fails: the box that says so appears, is closed, the child ends */
void test_fault(void)
{
    char line[] = "GUITEST.EXE /F";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(82, "CreateProcessA of a failing program");
    HWND box = NULL;
    for (int i = 0; i < 300 && !box; i++) {
        pump();
        Sleep(10);
        box = FindWindowA("#32770", "GUITEST.EXE");
    }
    if (!box)
        fail(82, "no box for the failed program");
    DWORD bpid = 0;
    GetWindowThreadProcessId(box, &bpid);
    char t[400];
    HWND st = GetDlgItem(box, 0xFFFF);
    /* the words are the user's language: Russian in 1251 ("Программа") */
    int ru = PRIMARYLANGID(GetUserDefaultLangID()) == LANG_RUSSIAN && GetACP() == 1251;
    if (bpid != pi.dwProcessId || !st || !GetWindowTextA(st, t, sizeof t) ||
        !same_prefix(t, ru ? "\xCF\xF0\xEE\xE3\xF0\xE0\xEC\xEC\xE0 " : "This program has performed an illegal operation") ||
        !contains(t, ru ? " GUITEST.EXE " : "GUITEST.EXE caused an invalid page fault in") ||
        !contains(t, ru ? "GUITEST.EXE \xEF\xEE \xE0\xE4\xF0\xE5\xF1\xF3 " : "module GUITEST.EXE at ")) {
        note(t);
        fail(83, "the failure box and its words");
    }
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_TIMEOUT)
        fail(84, "the failed program ended before its box was closed");
    PostMessageA(box, WM_CLOSE, 0, 0);
    for (int i = 0; i < 300 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++) {
        pump();
        Sleep(10);
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != EXCEPTION_ACCESS_VIOLATION || IsWindow(box)) {
        char b[64];
        wsprintfA(b, "the failed program's end: exit code %x", (unsigned)code);
        fail(85, b);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

/* a second thread of this process with a window and a message loop */
static HANDLE thr_ready, thr_go;
static volatile int thr_got_post, thr_notified;
static volatile LRESULT cb_result = -1;
static volatile ULONG_PTR cb_data;

/* USER32's windows and GDI32's objects grow on demand (no fixed 1024
 * windows or 2048 objects any more): more of each at once than that, all
 * usable, handles still 16-bit, then all gone and their slots used again */
static int enum_n;
static BOOL CALLBACK count_win(HWND h, LPARAM lp)
{
    enum_n += GetWindowLongA(h, GWL_USERDATA) == (LONG)lp;
    return TRUE;
}

#define N_OBJS 3000
#define N_WINS 1500
#define N_TOPS 100

void test_limits(HINSTANCE inst)
{
    static HGDIOBJ o[N_OBJS];
    for (int i = 0; i < N_OBJS; i++) {
        o[i] = CreateSolidBrush(RGB(i & 255, i >> 8, 7));
        if (!o[i] || (DWORD)o[i] >= 0x10000)
            fail(100, "3000 GDI objects at once (16-bit handles)");
    }
    LOGBRUSH lb;
    if (GetObjectA(o[N_OBJS - 1], sizeof lb, &lb) != sizeof lb || lb.lbColor != RGB((N_OBJS - 1) & 255, (N_OBJS - 1) >> 8, 7))
        fail(100, "the 3000th brush is a brush of its own");
    DWORD top = (DWORD)o[N_OBJS - 1];
    for (int i = 0; i < N_OBJS; i++)
        if (!DeleteObject(o[i]))
            fail(101, "DeleteObject of 3000 brushes");
    for (int i = 0; i < N_OBJS; i++) {
        o[i] = CreatePen(PS_SOLID, 1, RGB(0, 0, i & 255));
        if (!o[i] || (DWORD)o[i] > top)
            fail(101, "deleted objects' slots are used again");
    }
    for (int i = 0; i < N_OBJS; i++)
        DeleteObject(o[i]);

    HWND p = CreateWindowA("STATIC", "many", WS_POPUP, 0, 0, 100, 100, NULL, NULL, inst, NULL);
    HWND last = NULL;
    for (int i = 0; i < N_WINS && p; i++) {
        last = CreateWindowA("STATIC", "", WS_CHILD, i % 90, 0, 10, 10, p, (HMENU)(i + 1), inst, NULL);
        if (!last || (DWORD)last >= 0x10000)
            fail(102, "1500 windows at once (16-bit handles)");
    }
    if (!p || GetDlgItem(p, N_WINS) != last || GetDlgCtrlID(last) != N_WINS)
        fail(102, "the 1500th window is a window of its own");
    static HWND tops[N_TOPS];
    for (int i = 0; i < N_TOPS; i++) {
        tops[i] = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        if (!tops[i])
            fail(102, "100 top-level windows");
        SetWindowLongA(tops[i], GWL_USERDATA, 0x5752);
    }
    enum_n = 0;
    EnumWindows(count_win, 0x5752);
    if (enum_n != N_TOPS)
        fail(103, "EnumWindows lists 100 top-level windows");
    for (int i = 0; i < N_TOPS; i++)
        DestroyWindow(tops[i]);
    DestroyWindow(p);
    if (IsWindow(last) || IsWindow(p) || IsWindow(tops[0]))
        fail(103, "1500 windows destroyed with their parent");
    HWND again = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    if (!again || (DWORD)again > (DWORD)last)
        fail(103, "destroyed windows' slots are used again");
    DestroyWindow(again);
    note("3000 GDI objects and 1600 windows at once");
}

/* A broadcast handler can close the next window. The sender must skip
 * it and still reach the remaining windows. */
static UINT broadcast_msg;
static HWND middle;
static int received, stale;

static LRESULT CALLBACK broadcast_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == broadcast_msg) {
        if (h == middle)
            stale++;
        else if (++received == 1)
            DestroyWindow(middle);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void test_broadcast(HINSTANCE inst)
{
    WNDCLASSA wc = { 0, broadcast_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GuiTestBroadcast" };
    broadcast_msg = RegisterWindowMessageA("GuiTestBroadcast");
    if (!broadcast_msg || !RegisterClassA(&wc))
        fail(211, "register broadcast test");
    HWND w[3];
    for (int i = 0; i < 3; i++) {
        w[i] = CreateWindowA(wc.lpszClassName, "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        if (!w[i])
            fail(211, "create broadcast windows");
    }
    middle = w[1];
    SendMessageA(HWND_BROADCAST, broadcast_msg, 0, 0);
    if (IsWindow(middle) || stale || received != 2)
        fail(211, "broadcast skipped a survivor or called a destroyed window");
    DestroyWindow(w[0]);
    DestroyWindow(w[2]);
    UnregisterClassA(wc.lpszClassName, inst);
}

static LRESULT CALLBACK thr_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER + 8)
        return (LRESULT)GetCurrentThreadId();   /* runs in the window's thread */
    if (m == WM_USER + 10) {                    /* busy until the test says go */
        thr_notified = 1;
        WaitForSingleObject(thr_go, 5000);
        return 0;
    }
    if (m == WM_USER + 11) {                    /* answers first, then is busy */
        BOOL ok = ReplyMessage(55);
        WaitForSingleObject(thr_go, 5000);
        return ok ? 66 : 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static DWORD WINAPI thr_main(LPVOID inst)
{
    WNDCLASSA wc = { 0, thr_proc, 0, 0, (HINSTANCE)inst, NULL, NULL, NULL, NULL, "GuiTestThread" };
    RegisterClassA(&wc);
    CreateWindowExA(0, "GuiTestThread", "thread", WS_POPUP, 0, 0, 10, 10, NULL, NULL, (HINSTANCE)inst, NULL);
    SetEvent(thr_ready);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        if (!m.hwnd && m.message == WM_USER + 9)
            thr_got_post = 1;
        DispatchMessageA(&m);
    }
    return (DWORD)m.wParam;         /* its window goes with it */
}

static void CALLBACK send_cb(HWND h, UINT m, ULONG_PTR d, LRESULT r)
{
    cb_data = d;
    cb_result = r;
}

/* pump until *flag is set, at most ms */
static int pump_until(volatile int *flag, DWORD ms)
{
    DWORD t0 = GetTickCount();
    while (!*flag && GetTickCount() - t0 < ms) {
        pump();
        Sleep(10);
    }
    return *flag;
}

void test_threads(HINSTANCE inst, HWND mine)
{
    thr_ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD tid = 0, code = 0;
    HANDLE th = CreateThread(NULL, 0, thr_main, inst, 0, &tid);
    DWORD r;
    while ((r = MsgWaitForMultipleObjects(1, &thr_ready, FALSE, 5000, QS_ALLINPUT)) == WAIT_OBJECT_0 + 1)
        pump();
    HWND tw = FindWindowA("GuiTestThread", "thread");
    DWORD pid = 0;
    if (!th || r != WAIT_OBJECT_0 || !tw || GetWindowThreadProcessId(tw, &pid) != tid ||
        pid != GetCurrentProcessId() || GetWindowThreadProcessId(mine, NULL) == tid)
        fail(71, "a window of another thread (MsgWaitForMultipleObjects, GetWindowThreadProcessId)");
    if ((DWORD)SendMessageA(tw, WM_USER + 8, 0, 0) != tid)
        fail(72, "SendMessage to a window of another thread");
    /* SendNotifyMessage does not wait for a busy receiver */
    thr_go = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD t0 = GetTickCount();
    if (!SendNotifyMessageA(tw, WM_USER + 10, 0, 0) || GetTickCount() - t0 > 1000)
        fail(145, "SendNotifyMessage to a window of another thread returns at once");
    if (!pump_until(&thr_notified, 3000))
        fail(145, "SendNotifyMessage: the other thread gets the message");
    SetEvent(thr_go);
    /* SendMessageCallback: the answer comes back to the callback here */
    static volatile int got_cb;
    if (!SendMessageCallbackA(tw, WM_USER + 8, 0, 0, send_cb, 0x1234))
        fail(146, "SendMessageCallback");
    DWORD t1 = GetTickCount();
    while (cb_result == -1 && GetTickCount() - t1 < 3000) {
        MSG pm;
        PeekMessageA(&pm, NULL, 0, 0, PM_NOREMOVE);
        Sleep(10);
    }
    got_cb = cb_result == (LRESULT)tid && cb_data == 0x1234;
    if (!got_cb)
        fail(146, "SendMessageCallback: the callback gets the answer");
    /* ReplyMessage: the sender goes on before the receiver is done */
    if (ReplyMessage(1))
        fail(147, "ReplyMessage outside a message from another thread");
    t0 = GetTickCount();
    LRESULT rr = SendMessageA(tw, WM_USER + 11, 0, 0);
    if (rr != 55 || GetTickCount() - t0 > 2000)
        fail(147, "ReplyMessage answers the sender at once");
    SetEvent(thr_go);
    if (!PostThreadMessageA(tid, WM_USER + 9, 0, 0) || !PostThreadMessageA(tid, WM_QUIT, 6, 0))
        fail(73, "PostThreadMessageA");
    if (WaitForSingleObject(th, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(th, &code) || code != 6 ||
        !thr_got_post)
        fail(73, "a thread's message loop");
    if (IsWindow(tw) || !IsWindow(mine))
        fail(74, "the windows of a thread that ended");
    CloseHandle(th);
    CloseHandle(thr_ready);
    CloseHandle(thr_go);
    test_broadcast(inst);
}

/* ---- not responding: GUITEST /H stops looking for messages, GUITEST /S
 * loops in KERNEL32 (W98RW_TestStuck, test mode only) */

void hung_main(HINSTANCE inst)
{
    WNDCLASSA wc = { 0, child_proc, 0, 0, inst, NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTest" };
    if (!RegisterClassA(&wc) ||
        !CreateWindowExA(0, "GuiTest", "GUITEST hung", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 220, 80, 160, 120,
                         NULL, NULL, inst, NULL))
        ExitProcess(94);
    for (volatile int spin = 1; spin; )
        ;                               /* busy in its own code: preempted, never looks */
    ExitProcess(95);
}

void stuck_main(void)
{
    BOOL (WINAPI *stuck)(DWORD) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_TestStuck");
    if (stuck)
        stuck(200);                     /* does not come back in test mode */
    ExitProcess(93);
}

static HANDLE run_child(char *line)
{
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(110, line);
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static HWND wait_window(const char *cls, const char *title, int ms)
{
    HWND h = NULL;
    for (int i = 0; i < ms / 50 && !(h = FindWindowA(cls, title)); i++) {
        pump();
        Sleep(50);
    }
    return h;
}

void test_hung(HWND w)
{
    HMODULE u = GetModuleHandleA("USER32.DLL");
    BOOL (WINAPI *is_hung)(HWND) = (void *)GetProcAddress(u, "IsHungAppWindow");
    LPTHREAD_START_ROUTINE cp = (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(u, "W98RW_CloseProgramThread");
    if (!is_hung || !cp)
        fail(110, "IsHungAppWindow, W98RW_CloseProgramThread");
    char b[96];

    /* Close Program waits for Ctrl+Alt+Del in a thread of its own */
    DWORD tid;
    HANDLE th = CreateThread(NULL, 0, cp, NULL, 0, &tid);
    if (!th)
        fail(110, "the Close Program thread");
    CloseHandle(th);

    DWORD t0 = GetTickCount();
    char line[] = "GUITEST.EXE /H";
    HANDLE child = run_child(line);
    HWND cw = wait_window("GuiTest", "GUITEST hung", 5000);
    if (!cw)
        fail(110, "the hung child's window did not appear");
    Sleep(300);

    /* the answer does not come: SendMessageTimeout gives up after its time */
    DWORD_PTR r = 5;
    DWORD t1 = GetTickCount();
    SetLastError(0);
    if (SendMessageTimeoutA(cw, WM_USER + 5, 1, 2, SMTO_NORMAL, 300, &r) || GetLastError() != ERROR_TIMEOUT || r)
        fail(111, "SendMessageTimeout to a busy thread did not time out");
    DWORD el = GetTickCount() - t1;
    if (el < 250 || el > 3000) {
        wsprintfA(b, "SendMessageTimeout of 300 ms took %d ms", (int)el);
        fail(111, b);
    }
    if (is_hung(cw) && GetTickCount() - t0 < 4000)
        fail(112, "IsHungAppWindow before 5 s");

    /* stuck in a system DLL (GUITEST /S): nothing else runs, the kernel's
     * watchdog notes it after 5 s, and the test press of Ctrl+Alt+Del
     * ends it (and opens Close Program). Meanwhile the hung child's 5 s
     * pass too. */
    char line2[] = "GUITEST.EXE /S";
    DWORD code = 0;
    t1 = GetTickCount();
    HANDLE stuck = run_child(line2);
    if (WaitForSingleObject(stuck, 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(stuck, &code) || code != 1 ||
        GetTickCount() - t1 < 5000) {
        wsprintfA(b, "the watchdog: exit code %d after %d ms", (int)code, (int)(GetTickCount() - t1));
        fail(118, b);
    }
    CloseHandle(stuck);
    note("the watchdog ended a thread stuck in a system DLL");

    /* not responding after 5 s without looking for messages */
    while (!is_hung(cw) && GetTickCount() - t0 < 20000) {
        pump();
        Sleep(100);
    }
    el = GetTickCount() - t0;
    if (!is_hung(cw) || el < 4800) {
        wsprintfA(b, "IsHungAppWindow: %d after %d ms", is_hung(cw), (int)el);
        fail(112, b);
    }
    t1 = GetTickCount();
    if (SendMessageTimeoutA(cw, WM_USER + 5, 1, 2, SMTO_ABORTIFHUNG, 5000, &r) || GetTickCount() - t1 > 1000)
        fail(113, "SMTO_ABORTIFHUNG waited for a hung thread");
    t1 = GetTickCount();
    if (!SendMessageTimeoutA(HWND_BROADCAST, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &r) || GetTickCount() - t1 > 2000)
        fail(113, "a broadcast with SMTO_ABORTIFHUNG waited for a hung thread");

    /* its messages fill only its share of the queue */
    int posted = 0;
    while (posted < 1000 && PostMessageA(cw, WM_USER + 9, 0, 0))
        posted++;
    if (posted < 1 || posted > 256 || GetLastError() != ERROR_NOT_ENOUGH_QUOTA) {
        wsprintfA(b, "the hung thread's share of the queue: %d posted, error %d", posted, (int)GetLastError());
        fail(114, b);
    }
    if (!PostMessageA(w, WM_NULL, 0, 0))
        fail(114, "the others still post while a hung thread's share is full");
    pump();

    /* Close Program (the press opened it) lists the hung child as not
     * responding (it looks again each second), End Task ends it */
    HWND dlg = wait_window("W98RWCloseProgram", NULL, 5000);
    if (!dlg)
        fail(115, "Ctrl+Alt+Del did not open Close Program");
    HWND list = GetDlgItem(dlg, 100);
    char t[160] = "";
    int at = -1, n = 0;
    for (int k = 0; k < 40 && len(t) <= 12; k++) {
        n = (int)SendMessageA(list, LB_GETCOUNT, 0, 0);
        at = -1;
        for (int i = 0; i < n; i++)
            if ((HWND)SendMessageA(list, LB_GETITEMDATA, (WPARAM)i, 0) == cw)
                at = i;
        t[0] = 0;
        if (at >= 0)
            SendMessageA(list, LB_GETTEXT, (WPARAM)at, (LPARAM)t);
        if (len(t) <= 12)
            Sleep(100);
    }
    if (at < 0 || !same_prefix(t, "GUITEST hung") || len(t) <= 12) {
        wsprintfA(b, "Close Program's list: %d of %d, \"%s\"", at, n, t);
        fail(116, b);
    }
    SendMessageA(list, LB_SETCURSEL, (WPARAM)at, 0);
    PostMessageA(dlg, WM_COMMAND, 101, 0);      /* End Task */
    if (WaitForSingleObject(child, 5000) != WAIT_OBJECT_0 || !GetExitCodeProcess(child, &code) || code != 1 ||
        IsWindow(cw)) {
        wsprintfA(b, "End Task: exit code %d", (int)code);
        fail(117, b);
    }
    CloseHandle(child);
    for (int i = 0; i < 40 && IsWindow(dlg); i++)
        Sleep(50);
    if (IsWindow(dlg))
        fail(117, "Close Program stayed open after End Task");
    note("Close Program ended a program that did not respond");
}
