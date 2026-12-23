/* EXITPROB.EXE - what a program's window procedures and handlers still
 * get when it ends, on Windows 98 and win98rw.
 *
 * The probe starts itself once for each case ("/1".."/9", "/A"). The child makes
 * a frame window with a child window and an owned window, then ends in the
 * way the case names. Its procedure counts the messages it gets from then
 * on in a file mapping, which the parent reads when the child is gone. The
 * parent keeps a window of its own and checks that it still answers.
 *
 * The log goes to the emulator's debug console (port E9h) and to
 * C:\EXITPROB.LOG (not with /T).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

struct seen {
    LONG ending;                        /* messages count from now on */
    LONG total, deepest;
    LONG destroy, ncdestroy, other;
    LONG handler, code;                 /* the exception handler was asked */
    LONG detach;
    UINT first[12];
};
static struct seen *sh;
static int which, no_file, endless, nested;
static LONG depth;
static HWND frame;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (!no_file) {
        HANDLE f = CreateFileA("C:\\EXITPROB.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n;
            SetFilePointer(f, 0, NULL, FILE_END);
            WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
            WriteFile(f, "\r\n", 2, &n, NULL);
            CloseHandle(f);
        }
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

/* uses up the stack */
static int __attribute__((noinline)) dive(volatile int *up)
{
    volatile int here[64];
    here[0] = *up + 1;
    if (here[0] < 0)
        return 0;
    return dive(here) + here[0];
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (nested && m != WM_USER + 1)     /* none of its own: the end has begun */
        sh->ending = 1;
    if (sh->ending) {
        LONG n = sh->total++;
        if (n < 12)
            sh->first[n] = m;
        if (m == WM_DESTROY)
            sh->destroy++;
        else if (m == WM_NCDESTROY)
            sh->ncdestroy++;
        else
            sh->other++;
        if (++depth > sh->deepest)
            sh->deepest = depth;
        /* every message sends another one: only the stack ends this */
        if (endless)
            SendMessageA(h, WM_USER + 1, 0, 0);
        depth--;
        return DefWindowProcA(h, m, w, l);
    }
    if (m == WM_USER + 1) {             /* cases 4 and 9: as Wine's msg test ran out */
        nested = 1;
        SendMessageA(h, WM_USER + 1, 0, 0);
    }
    return DefWindowProcA(h, m, w, l);
}

static LONG WINAPI filter(EXCEPTION_POINTERS *e)
{
    sh->handler++;
    sh->code = (LONG)e->ExceptionRecord->ExceptionCode;
    return EXCEPTION_EXECUTE_HANDLER;
}

static DWORD WINAPI overflow_thread(LPVOID p)
{
    volatile int z = 0;
    (void)p;
    return (DWORD)dive(&z);
}

/* the frame, its child and an owned window, shown */
static void windows(void)
{
    HINSTANCE me = GetModuleHandleA(NULL);
    MSG m;
    frame = CreateWindowA("EXITPROB", "Exit", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 300, 200, NULL, NULL, me, NULL);
    CreateWindowA("EXITPROB", "", WS_CHILD | WS_VISIBLE, 5, 5, 50, 50, frame, NULL, me, NULL);
    CreateWindowA("EXITPROB", "Owned", WS_POPUP | WS_VISIBLE | WS_CAPTION, 90, 90, 90, 60, frame, NULL, me, NULL);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

/* a thread with windows ends and its process goes on */
static DWORD WINAPI window_thread(LPVOID p)
{
    (void)p;
    windows();
    sh->ending = 1;
    return 0;
}

static void child(void)
{
    volatile int z = 0;
    MSG m;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "EXITPROB";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&wc);
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (which == 10) {
        DWORD id;
        HANDLE t = CreateThread(NULL, 0, window_thread, NULL, 0, &id);
        while (MsgWaitForMultipleObjects(1, &t, FALSE, INFINITE, QS_ALLINPUT) != WAIT_OBJECT_0)
            while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessageA(&m);
        ExitProcess(50);
    }
    windows();
    if (which != 4 && which != 9)
        sh->ending = 1;
    switch (which) {
    case 1: ExitProcess(41);
    case 2: TerminateProcess(GetCurrentProcess(), 42); break;
    case 3: *(volatile int *)0xA0000000 = 1; break;
    case 4: SendMessageA(frame, WM_USER + 1, 0, 0); break;
    case 5: dive(&z); break;
    case 6: endless = 1; dive(&z); break;
    case 7: SetUnhandledExceptionFilter(filter); dive(&z); break;
    case 8: {
        DWORD id;
        endless = 1;
        WaitForSingleObject(CreateThread(NULL, 0, overflow_thread, NULL, 0, &id), INFINITE);
        break;
    }
    case 9: endless = 1; SetUnhandledExceptionFilter(filter); SendMessageA(frame, WM_USER + 1, 0, 0); break;
    }
    ExitProcess(99);
}

static const char *const names[] = { "", "ExitProcess", "TerminateProcess of itself", "access violation",
    "overflow by nested messages", "overflow by recursion", "overflow, endless procedure",
    "overflow, filter", "overflow in a second thread, endless procedure", "overflow by nested messages, endless, filter",
    "a thread with windows ends" };
#define CASES 10

/* what the child ends with; Windows 98 gives a fault -1 instead of its code */
static const DWORD codes[] = { 0, 41, 42, 0xC0000005, 0xC00000FD, 0xC00000FD, 0xC00000FD,
    0xC00000FD, 0xC00000FD, 0xC00000FD, 50 };

/* 1 when only the child ended, its windows are gone, its procedures were
 * not asked and its filter was, once, as on Windows 98 SE */
static int run(int n, HWND mine)
{
    char exe[MAX_PATH], line[MAX_PATH + 16], s[400];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 0, w;
    MSG m;
    memset(sh, 0, sizeof *sh);
    GetModuleFileNameA(NULL, exe, sizeof exe);
    wsprintfA(line, "%s /%c", exe, n < 10 ? '0' + n : 'A');
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        note("EXITPROB: CreateProcess failed");
        return 0;
    }
    DWORD t0 = GetTickCount();
    do {
        w = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 500, QS_ALLINPUT);
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
    } while (w != WAIT_OBJECT_0 && GetTickCount() - t0 < 20000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (w != WAIT_OBJECT_0)
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    int left = FindWindowA("EXITPROB", NULL) != NULL;
    LRESULT alive = SendMessageA(mine, WM_GETTEXTLENGTH, 0, 0);
    wsprintfA(s, "EXITPROB: %d %s:%s exit %lx, %ld messages (%ld WM_DESTROY, %ld WM_NCDESTROY, %ld others, depth %ld), filter %ld %lx, windows left %d, parent %s",
              n, names[n], w == WAIT_OBJECT_0 ? "" : " STILL RUNS", code, sh->total, sh->destroy, sh->ncdestroy, sh->other,
              sh->deepest, sh->handler, sh->code, left, alive == 6 ? "answers" : "DEAD");
    note(s);
    if (sh->total) {
        char *p = s + wsprintfA(s, "EXITPROB:   first");
        for (int i = 0; i < 12 && i < sh->total; i++)
            p += wsprintfA(p, " %x", sh->first[i]);
        note(s);
    }
    return w == WAIT_OBJECT_0 && (code == codes[n] || (codes[n] >= 0xC0000000 && code == 0xFFFFFFFF)) &&
           !sh->total && !left && alive == 6 &&
           (n != 7 && n != 9 ? !sh->handler : sh->handler == 1 && sh->code == (LONG)EXCEPTION_STACK_OVERFLOW);
}

void __stdcall start(void)
{
    int only = 0, ok = 1;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (*c == '/') {
            if (c[1] == 'T')
                no_file = 1;
            else if (c[1] == 'O')
                only = c[2] - '0';
            else if (c[1] >= '1' && c[1] <= '9')
                which = c[1] - '0';
            else if (c[1] == 'A')
                which = 10;
        }
    HANDLE map = CreateFileMappingA((HANDLE)-1, NULL, PAGE_READWRITE, 0, sizeof *sh, "EXITPROB");
    sh = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 0);
    if (which)
        child();
    HWND mine = CreateWindowA("STATIC", "Parent", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 400, 40, 150, 90, NULL, NULL, GetModuleHandleA(NULL), NULL);
    for (int i = 1; i <= CASES; i++)
        if (!only || only == i)
            ok &= run(i, mine);
    note(ok ? "EXITPROB: PASS" : "EXITPROB: FAIL");
    note("EXITPROB: done");
    ExitProcess(!ok);
}
