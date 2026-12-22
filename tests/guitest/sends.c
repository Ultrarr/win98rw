/* SPDX-License-Identifier: GPL-2.0-or-later
 * SendMessage while other threads take the CPU whenever they may (H08c):
 * the order of nested sends and their results, windows destroyed inside a
 * send, handles used again, sends between threads and their timeouts.
 * SENDTEST.EXE (SENDS_MAIN) is only these, for Windows 98 too, where
 * GUITEST does not load. */
#include "guitest.h"

static volatile LONG spun, stop;
static char seq[400];
static int nseq;
static HWND win_a, win_b, win_t;
static HANDLE go, ready;

static void put(char c)
{
    if (nseq < (int)sizeof seq - 1)
        seq[nseq++] = c;
    seq[nseq] = 0;
}

/* two that want the CPU: one computes (the diagnostic kernel that switches
 * at every send would wait a quantum of it each time), one wakes every millisecond */
static DWORD WINAPI spinner(void *arg)
{
    (void)arg;
    while (!stop)
        if (!(++spun & 0xFFF))
            Sleep(0);
    return 0;
}
static DWORD WINAPI waker(void *arg)
{
    (void)arg;
    while (!stop)
        Sleep(1);
    return 0;
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r;
    switch (m) {
    case WM_USER + 1:                   /* there and back between the two windows, wp deep */
        put((char)('a' + wp));
        r = wp ? SendMessageA(h == win_a ? win_b : win_a, m, wp - 1, lp) : lp;
        put((char)('A' + wp));
        return r + 1;
    case WM_USER + 2:                   /* its window goes while it runs */
        put('d');
        DestroyWindow(h);
        put('D');
        return 7;
    case WM_NCDESTROY:
        put('n');
        break;
    case WM_USER + 3:                   /* a send to a window that destroys itself, from a send */
        r = SendMessageA((HWND)lp, WM_USER + 2, 0, 0);
        return r * 10 + IsWindow((HWND)lp);
    case WM_USER + 4:                   /* the other thread's: sends back to the sender's window */
        put('t');
        r = SendMessageA(win_a, WM_USER + 1, wp, lp);
        put('T');
        return r + 100;
    case WM_USER + 5:                   /* busy until the test says go */
        WaitForSingleObject(go, 5000);
        return 5;
    case WM_USER + 6:
        return (LRESULT)(wp * 3 + 1);
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND make(void)
{
    HWND h = CreateWindowExA(0, "GuiTestSend", "send", WS_POPUP, 0, 0, 10, 10, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!h)
        fail(242, "a window for the sends");
    return h;
}

static volatile LONG wrong;
static DWORD WINAPI other(void *arg)
{
    (void)arg;
    win_t = make();
    SetEvent(ready);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0)
        if (m.message == WM_USER + 7) {     /* both threads send to each other at once */
            for (WPARAM i = 0; i < 100; i++)
                if (SendMessageA(win_a, WM_USER + 6, i, 0) != (LRESULT)(i * 3 + 1))
                    wrong = 1;
            SetEvent(ready);
        } else
            DispatchMessageA(&m);
    return 0;
}

static void sends_wait(HANDLE h, const char *what)
{
    DWORD r, t = GetTickCount();
    while ((r = MsgWaitForMultipleObjects(1, &h, FALSE, 5000, QS_ALLINPUT)) == WAIT_OBJECT_0 + 1 &&
           GetTickCount() - t < 10000)
        pump();
    if (r != WAIT_OBJECT_0)
        fail(245, what);
}

void test_sends(void)
{
    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "GuiTestSend" };
    if (!RegisterClassA(&wc))
        fail(242, "register the class of the sends");
    DWORD id;
    HANDLE spin = CreateThread(NULL, 0, spinner, NULL, 0, &id), wake = CreateThread(NULL, 0, waker, NULL, 0, &id);
    SetThreadPriority(wake, THREAD_PRIORITY_TIME_CRITICAL);
    go = CreateEventA(NULL, FALSE, FALSE, NULL);
    ready = CreateEventA(NULL, FALSE, FALSE, NULL);

    /* a program that only sends: the computing thread gets its quanta */
    HWND list = CreateWindowExA(0, "LISTBOX", NULL, WS_POPUP | LBS_HASSTRINGS, 0, 0, 50, 50, NULL, NULL, wc.hInstance, NULL);
    for (int i = 0; i < 50; i++)
        SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)"One of the strings");
    DWORD t = GetTickCount();
    LONG last = spun;
    int turns = 0;
    char b[500];
    while (GetTickCount() - t < 1000) {
        if (SendMessageA(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM)"One of the others") != LB_ERR)
            fail(242, "LB_FINDSTRING");
        turns += spun != last;
        last = spun;
    }
    if (turns < 3) {
        wsprintfA(b, "a thread that only sends messages let others run %d times in a second", turns);
        fail(242, b);
    }
    wsprintfA(b, "sends: others ran %d times in a second", turns);
    note(b);
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    if (SendMessageA(list, LB_GETCOUNT, 0, 0))
        fail(242, "LB_RESETCONTENT");
    DestroyWindow(list);

    HANDLE th = CreateThread(NULL, 0, other, NULL, 0, &id);
    sends_wait(ready, "the other thread's window");
    int again = 0;
    for (int round = 0; round < 20; round++) {
        nseq = 0;
        win_a = make();
        win_b = make();
        HWND c = make();
        LRESULT r[8];
        r[0] = SendMessageA(win_a, WM_USER + 1, 5, 30);
        put(' ');
        r[1] = SendMessageA(win_a, WM_USER + 3, 0, (LPARAM)c);
        put(' ');
        r[2] = SendMessageA(c, WM_USER + 6, 1, 0);
        r[3] = IsWindow(c);
        /* a new window with the old one's handle, if it comes back soon */
        HWND n = make();
        if (n == c) {
            again++;
            if (SendMessageA(c, WM_USER + 6, 2, 0) != 7)
                fail(243, "a handle used again");
        }
        DestroyWindow(n);
        put(' ');
        r[4] = SendMessageA(win_t, WM_USER + 4, 3, 40);
        put(' ');
        DWORD_PTR x = 77;
        r[5] = SendMessageTimeoutA(win_t, WM_USER + 5, 0, 0, SMTO_NORMAL, 50, &x);
        SetEvent(go);
        r[6] = SendMessageA(win_t, WM_USER + 6, 9, 0);     /* not the late answer (5) */
        DWORD_PTR y = 0;
        r[7] = SendMessageTimeoutA(win_t, WM_USER + 6, 4, 0, SMTO_NORMAL, 5000, &y) != 0;
        wsprintfA(b, "sends: %s: %ld, %ld, %ld, %ld, %ld, %ld, %ld, %ld (%lu)", seq, r[0], r[1], r[2], r[3], r[4], r[5],
                  r[6], r[7], y);
        if (!same(b, "sends: fedcbaABCDEF dnD n tdcbaABCDT : 36, 70, 0, 0, 144, 0, 28, 1 (13)"))
            fail(244, b);
        if (!round)
            note(b);
        /* both ways at once */
        PostMessageA(win_t, WM_USER + 7, 0, 0);
        for (WPARAM i = 0; i < 100; i++)
            if (SendMessageA(win_t, WM_USER + 6, i, 0) != (LRESULT)(i * 3 + 1))
                wrong = 1;
        sends_wait(ready, "sends both ways at once");
        if (wrong)
            fail(245, "a result of sends both ways at once");
        DestroyWindow(win_a);
        DestroyWindow(win_b);
    }
    wsprintfA(b, "sends: a handle came back %d times of 20", again);
    note(b);
    PostThreadMessageA(id, WM_QUIT, 0, 0);
    sends_wait(th, "the other thread's end");
    stop = 1;
    if (WaitForSingleObject(spin, 5000) || WaitForSingleObject(wake, 5000))
        fail(245, "the busy threads' end");
    CloseHandle(spin);
    CloseHandle(wake);
    CloseHandle(th);
    CloseHandle(go);
    CloseHandle(ready);
    UnregisterClassA("GuiTestSend", wc.hInstance);
}

#ifdef SENDS_MAIN
static void say(const char *a, const char *b)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
    if (b)
        say(b, NULL);
}
int same(const char *a, const char *b) { return !lstrcmpA(a, b); }
void note(const char *what) { say("SENDTEST: ", what); say("\r\n", NULL); }
void fail(int n, const char *what)
{
    say("SENDTEST: FAIL: ", what);
    say("\r\n", NULL);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}
void WINAPI start(void)
{
    test_sends();
    note("PASS");
    ExitProcess(0);
}
#endif
