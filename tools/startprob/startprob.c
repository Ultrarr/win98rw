/* STRTPROB.EXE - what a started program gets of its parent's environment
 * block and STARTUPINFO, on Windows 98 and win98rw (docs/testing/win32.md).
 *
 * The probe starts itself once for each case ("/c" and what to look at),
 * then the Win16 program STRTPRBW.EXE and the DOS program STRTPRBD.COM.
 * Each child writes what it found to STRTPROB.OUT in the current folder;
 * the parent copies that to the emulator's debug console (port E9h) and
 * to C:\STRTPROB.LOG. /T instead compares it with what Windows 98 SE
 * gives and ends with STRTPROB: PASS or FAIL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define OUTFILE "STRTPROB.OUT"

static int testing, bad;
static char only;                       /* /1: Win16, DOS and console children alone, /2: dialogs and bad pointers */
static char out[MAX_PATH];              /* OUTFILE with its folder */
static char text[16384];                /* what the last child wrote */

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void append(const char *file, const char *s)
{
    HANDLE f = CreateFileA(file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    DWORD n;
    if (f == INVALID_HANDLE_VALUE)
        return;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void note(const char *s)
{
    if (!testing)
        append("C:\\STRTPROB.LOG", s);
    for (; *s; s++)
        if (*s != '\r')
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

/* s is somewhere in t */
static int has(const char *t, const char *s)
{
    for (; *t; t++) {
        int i = 0;
        while (s[i] && t[i] == s[i])
            i++;
        if (!s[i])
            return 1;
    }
    return !*s;
}

/* what the child has written so far, into text */
static void read_out(const char *file)
{
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE)
        return;
    ReadFile(f, text, sizeof text - 1, &n, NULL);
    CloseHandle(f);
    text[n] = 0;
}

/* ---------------------------------------------------------- the child */

static void say(const char *f, ...)
{
    char b[1100];
    va_list a;
    va_start(a, f);
    wvsprintfA(b, f, a);
    va_end(a);
    lstrcatA(b, "\r\n");
    append(OUTFILE, b);
}

static const char *str(const char *s) { return s ? s : "(null)"; }

static void show_startup(void)
{
    STARTUPINFOA a;
    STARTUPINFOW w;
    memset(&a, 0x5A, sizeof a);
    GetStartupInfoA(&a);
    say("A cb=%lu title=%.200s desktop=%.80s reserved=%.80s", a.cb, str(a.lpTitle), str(a.lpDesktop), str(a.lpReserved));
    say("A x=%ld y=%ld cx=%ld cy=%ld chars=%ld,%ld fill=%lX flags=%lX show=%u", a.dwX, a.dwY, a.dwXSize, a.dwYSize,
        a.dwXCountChars, a.dwYCountChars, a.dwFillAttribute, a.dwFlags, a.wShowWindow);
    say("A std=%lX,%lX,%lX reserved2=%u %.20s", a.hStdInput, a.hStdOutput, a.hStdError, a.cbReserved2,
        a.cbReserved2 ? str((char *)a.lpReserved2) : "");
    memset(&w, 0x5A, sizeof w);
    GetStartupInfoW(&w);
    if (w.cb == 0x5A5A5A5A)
        say("W untouched, error %lu", GetLastError());
    else
        say("W cb=%lu title=%s x=%ld cx=%ld flags=%lX show=%u reserved2=%u", w.cb,
            !w.lpTitle ? "(null)" : w.lpTitle[0] == 'T' && w.lpTitle[1] == 'h' ? "wide" : "other",
            w.dwX, w.dwXSize, w.dwFlags, w.wShowWindow, w.cbReserved2);
}

static void show_env(int all)
{
    char *e = GetEnvironmentStrings();
    char v[80];
    int n = 0;
    for (; *e; e += lstrlenA(e) + 1, n++)
        if (all || (e[0] == 'S' && e[1] == 'P'))
            say("env %.900s", e);
    if (all)
        say("env count=%d", n);
    say("SPA=%s", GetEnvironmentVariableA("SPA", v, sizeof v) ? v : "(none)");
    say("windir %s", GetEnvironmentVariableA("windir", v, sizeof v) ? "set" : "(none)");
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

static void where(const char *what, HWND h)
{
    RECT r;
    WINDOWPLACEMENT p;
    p.length = sizeof p;
    GetWindowRect(h, &r);
    GetWindowPlacement(h, &p);
    say("%s: %ld,%ld %ldx%ld normal %ld,%ld %ldx%ld%s%s%s%s", what, r.left, r.top, r.right - r.left, r.bottom - r.top,
        p.rcNormalPosition.left, p.rcNormalPosition.top, p.rcNormalPosition.right - p.rcNormalPosition.left,
        p.rcNormalPosition.bottom - p.rcNormalPosition.top, IsWindowVisible(h) ? " visible" : " hidden",
        IsZoomed(h) ? " zoomed" : "", IsIconic(h) ? " iconic" : "", GetActiveWindow() == h ? " active" : "");
}

/* a frame window made and shown in one of these ways */
static void show_window(char way)
{
    HINSTANCE me = GetModuleHandleA(NULL);
    WNDCLASSA c;
    const int D = CW_USEDEFAULT;
    HWND h, k;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = proc;
    c.hInstance = me;
    c.lpszClassName = "STRTPROB";
    RegisterClassA(&c);
    DWORD st = WS_OVERLAPPEDWINDOW;
    switch (way) {
    case 'n': case 's': case 'd': case 'm': case 'h': case 'a': case 'r':
        h = CreateWindowA("STRTPROB", "w", st, D, D, D, D, NULL, NULL, me, NULL);
        where("made", h);
        ShowWindow(h, way == 'n' ? SW_SHOWNORMAL : way == 's' ? SW_SHOW : way == 'd' ? SW_SHOWDEFAULT :
                      way == 'm' ? SW_SHOWMAXIMIZED : way == 'h' ? SW_HIDE : way == 'a' ? SW_SHOWNA : SW_RESTORE);
        where("shown", h);
        ShowWindow(h, SW_SHOWNORMAL);
        where("again", h);
        ShowWindow(h, SW_SHOWDEFAULT);
        where("default", h);
        k = CreateWindowA("STRTPROB", "second", st, D, D, D, D, NULL, NULL, me, NULL);
        ShowWindow(k, SW_SHOWNORMAL);
        where("second", k);
        break;
    case 'v':
        h = CreateWindowA("STRTPROB", "w", st | WS_VISIBLE, D, D, D, D, NULL, NULL, me, NULL);
        where("visible", h);
        break;
    case 'p':                           /* a popup first, then a frame */
        h = CreateWindowA("STRTPROB", "p", WS_POPUP, D, D, D, D, NULL, NULL, me, NULL);
        where("popup", h);
        ShowWindow(h, SW_SHOWNORMAL);
        where("popup shown", h);
        h = CreateWindowA("STRTPROB", "w", st, D, D, D, D, NULL, NULL, me, NULL);
        ShowWindow(h, SW_SHOWNORMAL);
        where("then frame", h);
        break;
    case 'c': case 'o': case 't': case 'b': /* not a plain frame first */
        h = way == 'o' ? CreateWindowA("STRTPROB", "owner", st, 5, 5, 90, 90, NULL, NULL, me, NULL) : NULL;
        h = CreateWindowExA(way == 't' ? WS_EX_TOOLWINDOW : 0, "STRTPROB", "c",
                            way == 'c' ? WS_POPUP | WS_CAPTION | WS_SYSMENU : way == 'b' ? WS_POPUP | WS_BORDER : st,
                            D, D, D, D, h, NULL, me, NULL);
        where("first", h);
        ShowWindow(h, SW_SHOWNORMAL);
        where("first shown", h);
        h = CreateWindowA("STRTPROB", "w", st, D, D, D, D, NULL, NULL, me, NULL);
        ShowWindow(h, SW_SHOWNORMAL);
        where("then frame", h);
        break;
    case 'y':                           /* the place used first, then the size */
        h = CreateWindowA("STRTPROB", "w", st, D, D, 210, 120, NULL, NULL, me, NULL);
        where("default place", h);
        h = CreateWindowA("STRTPROB", "w", st, 30, 40, D, D, NULL, NULL, me, NULL);
        where("default size", h);
        h = CreateWindowA("STRTPROB", "w", st, D, D, D, D, NULL, NULL, me, NULL);
        where("both", h);
        break;
    case 'x':                           /* a place and a size of its own */
        h = CreateWindowA("STRTPROB", "w", st, 30, 40, 210, 120, NULL, NULL, me, NULL);
        ShowWindow(h, SW_SHOWNORMAL);
        where("own size", h);
        k = CreateWindowA("STRTPROB", "w", st, D, D, 210, 120, NULL, NULL, me, NULL);
        ShowWindow(k, SW_SHOWNORMAL);
        where("own size, default place", k);
        break;
    }
}

/* looks at the dialog that the first thread has open, and ends the program */
static DWORD WINAPI watcher(LPVOID p)
{
    HWND h = NULL;
    for (int k = 0; k < 250 && !h; k++) {
        Sleep(20);
        h = FindWindowA("#32770", "Strtprob dialog");
    }
    Sleep(300);
    if (h) {
        say("dialog%s%s%s", IsWindowVisible(h) ? " visible" : " hidden", IsZoomed(h) ? " zoomed" : "",
            IsIconic(h) ? " iconic" : "");
    } else
        say("no dialog");
    ExitProcess(0);
    return (DWORD)p;
}

static BOOL CALLBACK dlg_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND)
        EndDialog(h, 1);
    return m == WM_INITDIALOG;
}

static void show_dialog(char kind)
{
    static struct {
        DLGTEMPLATE t;
        WORD menu, cls;
        WCHAR title[16];
    } d;
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, watcher, NULL, 0, &id);
    if (kind == 'm') {
        MessageBoxA(NULL, "text", "Strtprob dialog", MB_OK);
    } else {
        d.t.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | (kind == 'v' ? WS_VISIBLE : 0);
        d.t.x = d.t.y = 20;
        d.t.cx = 100;
        d.t.cy = 50;
        for (int i = 0; i < 15; i++)
            d.title[i] = (WCHAR)"Strtprob dialog"[i];
        DialogBoxIndirectParamA(GetModuleHandleA(NULL), &d.t, NULL, dlg_proc, 0);
    }
    WaitForSingleObject(t, 10000);
}

static LONG WINAPI faulted(EXCEPTION_POINTERS *e)
{
    say("exception %lX", e->ExceptionRecord->ExceptionCode);
    ExitProcess(0);
}

/* CreateProcess with a pointer to nothing in one place */
static void bad_pointer(char which)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char *no = (char *)0x7FFF0000;
    SetUnhandledExceptionFilter(faulted);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (which == 'r') si.lpReserved = no;
    if (which == 'd') si.lpDesktop = no;
    if (which == 't') si.lpTitle = no;
    if (which == '2') si.lpReserved2 = (BYTE *)no, si.cbReserved2 = 4;
    if (which == '0') si.lpReserved2 = (BYTE *)no;
    BOOL ok = CreateProcessA(NULL, (char *)"STRTPROB.EXE /c i", NULL, NULL, FALSE, 0, which == 'e' ? no : NULL, NULL, &si,
                             which == 'p' ? NULL : &pi);
    say("CreateProcess %d, error %lu", ok, ok ? 0 : GetLastError());
    if (ok && which != 'p')
        WaitForSingleObject(pi.hProcess, 10000);
    else if (ok)
        Sleep(500);
}

static void show_console(void)
{
    char t[200];
    CONSOLE_SCREEN_BUFFER_INFO i;
    t[0] = 0;
    GetConsoleTitleA(t, sizeof t);
    say("console title=%s", t);
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &i))
        say("console %dx%d attribute %X", i.dwSize.X, i.dwSize.Y, i.wAttributes);
}

static void child(const char *a)
{
    for (; *a && *a != ' '; a++)
        switch (*a) {
        case 'i': show_startup(); break;
        case 'e': show_env(0); break;
        case 'E': show_env(1); break;
        case 'c': show_console(); break;
        case 'g': show_dialog(*++a); break;
        case 'x': bad_pointer(*++a); break;
        case 'w': show_window(*++a); break;
        case 'D':                       /* a DOS program: a change of its own, a block */
        case 'B': {
            STARTUPINFOA si;
            PROCESS_INFORMATION pi;
            SetEnvironmentVariableA("SPA", "from the console program");
            memset(&si, 0, sizeof si);
            si.cb = sizeof si;
            if (CreateProcessA(NULL, (char *)"STRTPRBD.COM", NULL, NULL, FALSE, 0,
                               *a == 'B' ? (void *)"SPA=its block\0" : NULL, NULL, &si, &pi))
                WaitForSingleObject(pi.hProcess, 20000);
            /* the handle may be signalled before the program is done */
            for (int k = 0; k < 40 && !has(text, "end of the"); k++) {
                read_out(OUTFILE);
                Sleep(50);
            }
            break;
        }
        case 'k':                       /* a grandchild without a block */
        case 'K': {                     /* a change of its own first */
            STARTUPINFOA si;
            PROCESS_INFORMATION pi;
            if (*a == 'K')
                SetEnvironmentVariableA("SPA", "changed by the child");
            memset(&si, 0, sizeof si);
            si.cb = sizeof si;
            if (CreateProcessA(NULL, (char *)"STRTPROB.EXE /c ie", NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
                WaitForSingleObject(pi.hProcess, 20000);
            break;
        }
        }
}

/* --------------------------------------------------------- the parent */

static STARTUPINFOA si;
#define EXEC ((STARTUPINFOA *)1)        /* run_si: by WinExec, flags is its uCmdShow */

static void fresh(DWORD flags)
{
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = flags;
}

/* waits, taking messages */
static void pause(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG m;
    do {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(20);
    } while ((LONG)(end - GetTickCount()) > 0);
}

/* Runs cmd; want: strings (each ended by "|") that Windows 98 SE's child
 * writes, a leading "!" for one it does not */
static void run_si(const char *name, const char *cmd, DWORD flags, void *env, STARTUPINFOA *s, const char *want)
{
    char line[300], b[400], one[300];
    PROCESS_INFORMATION pi;
    int by16 = cmd[4] == 'P' && (cmd[7] == 'W' || cmd[7] == 'D');
    lstrcpyA(line, cmd);
    DeleteFileA(out);
    SetLastError(0);
    BOOL ok;
    pi.hProcess = pi.hThread = NULL;
    if (s == EXEC)
        ok = WinExec(line, flags) > 31;
    else
        ok = CreateProcessA(NULL, line, NULL, NULL, s && (s->dwFlags & STARTF_USESTDHANDLES), flags, env, NULL, s, &pi);
    text[0] = 0;
    if (ok) {
        DWORD w = pi.hProcess ? WaitForSingleObject(pi.hProcess, 30000) : 0;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        /* Windows 98 has the handle of a Win16 or DOS program signalled at once */
        for (int k = 0; k < 100; k++) {
            read_out(out);
            if (has(text, "end of the"))
                break;
            if (!by16 && s != EXEC)
                break;
            pause(100);
        }
        if (w)
            lstrcatA(text, "TIMEOUT\r\n");
        if (by16 && !testing)
            pause(cmd[7] == 'D' ? 1500 : 300);         /* it ends */
    } else
        wsprintfA(text, "CreateProcess failed, error %lu\r\n", GetLastError());
    if (!testing) {
        wsprintfA(b, "== %s: %s\r\n", name, cmd);
        note(b);
        note(text);
        return;
    }
    while (*want) {
        int i = 0, not = *want == '!';
        want += not;
        while (*want && *want != '|')
            one[i++] = *want++;
        one[i] = 0;
        if (*want)
            want++;
        if (has(text, one) == not) {
            wsprintfA(b, "STRTPROB: %s: %s \"%.200s\"\r\n", name, not ? "has" : "lacks", one);
            note(b);
            bad++;
        }
    }
    if (bad)
        note(text);
}

static void run(const char *name, const char *cmd, DWORD flags, void *env, const char *want)
{
    run_si(name, cmd, flags, env, &si, want);
}

/* a copy of this program for the console subsystem */
static int console_copy(void)
{
    char me[MAX_PATH];
    BYTE h[0x400];
    DWORD n;
    GetModuleFileNameA(NULL, me, sizeof me);
    if (!CopyFileA(me, "STRTPRBC.EXE", FALSE))
        return 0;
    HANDLE f = CreateFileA("STRTPRBC.EXE", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ReadFile(f, h, sizeof h, &n, NULL);
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(h + ((IMAGE_DOS_HEADER *)h)->e_lfanew);
    nt->OptionalHeader.Subsystem = IMAGE_SUBSYSTEM_WINDOWS_CUI;
    SetFilePointer(f, 0, NULL, FILE_BEGIN);
    WriteFile(f, h, n, &n, NULL);
    CloseHandle(f);
    return 1;
}

#define ME "STRTPROB.EXE /c "
#define PLACE (STARTF_USEPOSITION | STARTF_USESIZE)

static void fill(DWORD flags, WORD show)
{
    fresh(flags);
    si.lpTitle = (char *)"The title";
    si.lpDesktop = (char *)"The desktop";
    si.lpReserved = (char *)"The reserved";
    si.lpReserved2 = (BYTE *)"Two\0\0\0\0";
    si.cbReserved2 = 8;
    si.dwX = 50; si.dwY = 60; si.dwXSize = 333; si.dwYSize = 222;
    si.dwXCountChars = 90; si.dwYCountChars = 33;
    si.dwFillAttribute = 0x1E;
    si.wShowWindow = show;
}

/* show_window's ways and what each start makes of them */
#define NL "\r\n"
#define FIRST "made: 50,60 333x222|!second: 50,60"
#define HERE "normal 50,60 333x222 visible zoomed"
static const struct { char way; const char *place, *max, *min, *hide; } ways[] = {
    { 'n', FIRST "|shown: 50,60 333x222", FIRST "|" HERE "|again: 50,60 333x222", "visible iconic", " hidden" NL "again" },
    { 'd', FIRST "|shown: 50,60 333x222", FIRST "|" HERE, "visible iconic", " hidden" NL "again" },
    { 'm', FIRST "|" HERE, FIRST "|" HERE, "zoomed|!iconic", "zoomed" },
    { 'h', FIRST "| hidden" NL "again", FIRST "| hidden" NL "again|!zoomed", " hidden" NL "again|!iconic", " hidden" NL "again" },
    { 'a', FIRST "|visible" NL "again", FIRST "|visible" NL "again|!zoomed", "visible" NL "again|!iconic", "visible" NL "again" },
    { 'v', "visible: 50,60 333x222", HERE, "visible iconic", " hidden" NL },
    { 'p', "popup shown: 0,0 0x0|then frame: 50,60 333x222", "popup shown: 0,0 0x0|" HERE, "popup shown: 0,0 0x0|iconic" NL "end",
      "popup shown: 0,0 0x0 normal 0,0 0x0 visible| hidden" NL "end" },
    { 'b', "first shown: 0,0 0x0|then frame: 50,60 333x222", "first shown: 0,0 0x0|" HERE, "first shown: 0,0 0x0|iconic" NL "end",
      "first shown: 0,0 0x0 normal 0,0 0x0 visible| hidden" NL "end" },
    { 'c', "then frame: 50,60 333x222", "zoomed|!frame: 50,60", "iconic|!iconic" NL "end", " hidden" NL "then" },
    { 'o', "first shown: 50,60 333x222|!frame: 50,60", "shown: 50,60 333x222|zoomed|!frame: 50,60", "iconic" NL "end",
      " hidden" NL "end|!shown: 0,0 0x0" },
    { 't', "first shown: 50,60 333x222|!frame: 50,60", HERE "|!frame: 50,60", "iconic" NL "then", " hidden" NL "then" },
    { 'x', "own size: 30,40 210x120|default place: 50,60 210x120", "normal 30,40 210x120 visible zoomed|!default place: 50,60",
      "normal 30,40 210x120 visible iconic", "own size: 30,40 210x120 normal 30,40 210x120 hidden" },
    { 'y', "default place: 50,60 210x120|default size: 30,40 333x222|!both: 50,60",
      "default place: 50,60 210x120|default size: 30,40 333x222|!both: 50,60", "", "" },
};

static void dialogs(void)
{
    static char kinds[] = "dvm", bads[] = "erdt20p";
    static const char *const wants[] = {
        "exception C0000005", "CreateProcess 1", "CreateProcess 1", "CreateProcess 0, error 87",
        "CreateProcess 0, error 87", "CreateProcess 1", "CreateProcess 1"
    };
    char cmd[80];
    for (int k = 0; kinds[k]; k++) {
        wsprintfA(cmd, ME "g%c", kinds[k]);
        fresh(0);
        run("dialog, nothing given", cmd, 0, NULL, 
        "dialog visible|!zoomed|!iconic");
        fill(STARTF_USESHOWWINDOW, SW_SHOWMAXIMIZED);
        run("dialog, maximized", cmd, 0, NULL, 
        "zoomed");
        fill(STARTF_USESHOWWINDOW, SW_SHOWMINNOACTIVE);
        run("dialog, minimized", cmd, 0, NULL, kinds[k] == 'm' ? "visible" : "iconic");
        fill(STARTF_USESHOWWINDOW, SW_HIDE);
        /* a WS_VISIBLE one is shown a second time, a message box is not on
         * Windows 98 SE (ours comes up: nobody could answer it) */
        run("dialog, hidden", cmd, 0, NULL, kinds[k] == 'd' ? "hidden" : kinds[k] == 'v' ? "visible" : "");
    }
    fresh(0);
    for (int k = 0; bads[k]; k++) {
        wsprintfA(cmd, ME "x%c", bads[k]);
        run("a bad pointer", cmd, 0, NULL, wants[k]);
    }
}

static void programs16(char *block, char *none)
{
    fresh(0);
    run("Win16, no block", "STRTPRBW.EXE tail", 0, NULL, 
        "SPA=from the parent|windir=|show=1 tail=tail");
    fill(PLACE | STARTF_USESHOWWINDOW, SW_SHOWMAXIMIZED);
    run("Win16, block, place and maximized", "STRTPRBW.EXE", 0, block, 
        "SPB=second\r\nSPA=from the block\r\nPATH=C:\\NOWHERE\r\nafter|show=3|made: 50,60 333x222|zoomed");
    run("Win16, empty block", "STRTPRBW.EXE", 0, none, 
        "show=3|!=from|!windir");
    fresh(0);
    run("DOS, no block", "STRTPRBD.COM", 0, NULL, 
        "windir=|end of the");
    run("DOS, block", "STRTPRBD.COM", 0, block, 
        "windir=|!SPA=from the block|end of the");
    run("DOS, empty block", "STRTPRBD.COM", 0, none, 
        "windir=|end of the");
}

static void consoles(char *block)
{
    if (console_copy()) {
        fresh(0);
        run("console, nothing given", "STRTPRBC.EXE /c ice", 0, NULL, 
        "flags=0 show=0|SPA=from the parent");
        fill(PLACE | STARTF_USECOUNTCHARS | STARTF_USEFILLATTRIBUTE, 0);
        run("console, title and block", "STRTPRBC.EXE /c ice", CREATE_NEW_CONSOLE, block, 
        "flags=1E|console title=The title|SPA=from the block|windir (none)");
        fresh(0);
        run("console, a DOS program", "STRTPRBC.EXE /c D", 0, NULL, 
        "SPA=from the console program|windir=|end of the DOS");
        run("console, a DOS program with a block", "STRTPRBC.EXE /c B", 0, NULL, 
        "SPA=its block|!windir=|end of the DOS");
        DeleteFileA("STRTPRBC.EXE");
    }
}

static void parent(void)
{
    static char block[] = "SPB=second\0SPA=from the block\0PATH=C:\\NOWHERE\0";
    static char none[4];
    static WCHAR wide[] = L"SPA=wide block\0";
    char cmd[80];

    fresh(0);
    SetEnvironmentVariableA("SPA", "from the parent");
    if (only == '1') {
        programs16(block, none);
        consoles(block);
        return;
    }
    dialogs();
    if (only == '2')
        return;

    fresh(0);
    run("nothing given", ME "iE", 0, NULL, 
        "title=(null)|flags=0 show=0|std=0,0,0|SPA=from the parent|windir set");
    run_si("no STARTUPINFO", ME "ie", 0, NULL, NULL, 
        "failed, error 87");
    fill(0, 0);
    si.cb = 0;
    run("cb 0", ME "i", 0, NULL, 
        "A cb=0 title=The title|x=50 y=60 cx=333");
    fill(0, 0);
    run("all fields, no flags", ME "i", 0, NULL, 
        "A cb=68 title=The title desktop=The desktop reserved=The reserved|A x=50 y=60 cx=333 cy=222 chars=90,33 fill=1E flags=0 show=0|reserved2=8 Two");
    fill(PLACE | STARTF_USESHOWWINDOW | STARTF_USECOUNTCHARS | STARTF_USEFILLATTRIBUTE, SW_SHOWMAXIMIZED);
    run("all fields and flags", ME "ik", 0, NULL, 
        "flags=1F show=3|flags=0 show=0|title=(null)|SPA=from the parent");
    fresh(0);
    run("a block", ME "Ek", 0, block, 
        "env count=3|env SPB=second\r\nenv SPA=from the block\r\nenv PATH=C:\\NOWHERE\r\nenv count=3|windir (none)|!from the parent");
    run("a block, the child changes it", ME "eKe", 0, block, 
        "SPA=from the block|SPA=changed by the child");
    run("an empty block", ME "Ek", 0, none, 
        "env count=0|SPA=(none)|!from the parent");
    run("a wide block", ME "E", CREATE_UNICODE_ENVIRONMENT, wide, 
        "env count=14|SPA=(none)");
    run("a wide block without the flag", ME "E", 0, wide, 
        "env count=14|SPA=(none)");
    fresh(0);
    si.hStdInput = si.hStdOutput = si.hStdError = (HANDLE)0x1234;
    run("std handles without the flag", ME "i", 0, NULL, 
        "flags=0 |std=1234,1234,1234");
    fresh(STARTF_USESTDHANDLES);
    si.hStdInput = si.hStdOutput = si.hStdError = (HANDLE)0x1234;
    run("std handles with the flag", ME "i", 0, NULL, 
        "flags=100 |std=1234,1234,1234");
    run_si("WinExec 1", ME "iwn", SW_SHOWNORMAL, NULL, EXEC, 
        "flags=1 show=1|title=(null)|!zoomed|!iconic");
    run_si("WinExec 7", ME "iwn", SW_SHOWMINNOACTIVE, NULL, EXEC, 
        "flags=1 show=7|visible iconic");
    run_si("WinExec 0", ME "iwn", 0, NULL, EXEC, 
        "flags=1 show=0| hidden\r\nagain");
    run_si("WinExec 10", ME "iwn", SW_SHOWDEFAULT, NULL, EXEC, 
        "flags=1 show=10|!iconic|!hidden\r\nagain");
    /* whose PATH finds the program: the parent's own or the block's */
    char me[MAX_PATH];
    GetModuleFileNameA(NULL, me, sizeof me);
    CreateDirectoryA("STRTPATH", NULL);
    CopyFileA(me, "STRTPATH\\STRTPRBP.EXE", FALSE);
    char paths[MAX_PATH + 40];
    lstrcpyA(paths, "PATH=");
    GetCurrentDirectoryA(MAX_PATH, paths + 5);
    lstrcatA(paths, paths[lstrlenA(paths) - 1] == '\\' ? "STRTPATH" : "\\STRTPATH");
    paths[lstrlenA(paths) + 1] = 0;
    fresh(0);
    run("found by the block's PATH", "STRTPRBP.EXE /c e", 0, paths, 
        "failed, error 2");
    DeleteFileA("STRTPATH\\STRTPRBP.EXE");
    RemoveDirectoryA("STRTPATH");
    for (unsigned k = 0; k < sizeof ways / sizeof ways[0]; k++) {
        wsprintfA(cmd, ME "w%c", ways[k].way);
        fresh(0);
        run("window, nothing given", cmd, 0, NULL, "!iconic|!50,60 333x222");
        fill(PLACE, 0);
        run("window, place", cmd, 0, NULL, ways[k].place);
        fill(PLACE | STARTF_USESHOWWINDOW, SW_SHOWMAXIMIZED);
        run("window, place and maximized", cmd, 0, NULL, ways[k].max);
        fill(STARTF_USESHOWWINDOW, SW_SHOWMINNOACTIVE);
        run("window, minimized", cmd, 0, NULL, ways[k].min);
        fill(STARTF_USESHOWWINDOW, SW_HIDE);
        run("window, hidden", cmd, 0, NULL, ways[k].hide);
    }
    programs16(block, none);
    consoles(block);
}

void __stdcall start(void)
{
    const char *a = GetCommandLineA();
    while (*a && *a != ' ')
        a++;
    while (*a == ' ')
        a++;
    if (a[0] == '/' && a[1] == 'c') {
        for (a += 2; *a == ' '; a++)
            ;
        child(a);
        say("end of the child");
        ExitProcess(0);
    }
    only = a[0] == '/' ? a[1] : 0;
    testing = a[0] == '/' && (a[1] == 'T' || a[1] == 't');
    GetCurrentDirectoryA(sizeof out - 16, out);
    lstrcatA(out, out[lstrlenA(out) - 1] == '\\' ? OUTFILE : "\\" OUTFILE);
    parent();
    DeleteFileA(out);
    note(!testing ? "STRTPROB: done\r\n" : bad ? "STRTPROB: FAIL\r\n" : "STRTPROB: PASS\r\n");
    ExitProcess((UINT)(bad != 0));
}
