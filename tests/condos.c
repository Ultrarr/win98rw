/* CONDOS.EXE - DOS programs started by a console program next to the
 * desktop (docs/testing/dos.md, "DOS programs of console programs").
 *
 * It is a console program with a window of its own, so the desktop is up,
 * and starts CONDKID.COM (condkid.asm), whose command tail says what it
 * does. Checked, as Windows 98 SE does it:
 *   - CreateProcess returns while the DOS program runs, and the window
 *     goes on getting its timer messages meanwhile;
 *   - the exit code, at the end;
 *   - standard handles that are files or pipes, given with STARTUPINFO or
 *     SetStdHandle, for DOS's file and character functions and for a DPMI
 *     client; one file pointer for all who have the handle; a pipe is read
 *     as it is written to, and breaks when the DOS program ends;
 *   - the caller's variables, or the block given;
 *   - batch files, two programs at once, TerminateProcess;
 *   - what the program leaves on the screen is in the console.
 * Runs on Windows 98 too, where it writes CONDOS.LOG. The exit code is the
 * failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#define TEST "CONDOS"
#define TEST_FAILS 30
#include "lib/test.h"

#define BEAT 20                         /* ms: the window's timer */
#define GAP 700                         /* the longest wait between two of its messages that passes: a CI host may be busy */

static volatile DWORD beat_at, gap;

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_TIMER) {
        DWORD now = GetTickCount();
        if (now - beat_at > gap)
            gap = now - beat_at;
        beat_at = now;
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* the desktop: a window that wants a timer message every BEAT ms */
static DWORD WINAPI desktop(LPVOID ready)
{
    static WNDCLASSA wc;
    MSG m;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "CONDOS";
    RegisterClassA(&wc);
    HWND h = CreateWindowA("CONDOS", "CONDOS", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 400, 20, 200, 100,
                           NULL, NULL, wc.hInstance, NULL);
    beat_at = GetTickCount();
    SetTimer(h, 1, BEAT, NULL);
    SetEvent(ready);
    while (GetMessageA(&m, NULL, 0, 0) > 0)
        DispatchMessageA(&m);
    return 0;
}

static STARTUPINFOA si;
static PROCESS_INFORMATION pi;
static SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
static HANDLE std_in, std_out;

static void plain(void)
{
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
}

static void with(HANDLE i, HANDLE o, HANDLE e)
{
    plain();
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = i;
    si.hStdOutput = o;
    si.hStdError = e;
}

/* cmd starts and has not ended when CreateProcess returns */
static void start(const char *cmd, BOOL inherit, void *env)
{
    char c[128];
    lstrcpyA(c, cmd);
    CHECK(CreateProcessA(NULL, c, NULL, NULL, inherit, 0, env, NULL, &si, &pi), "%s does not start", cmd);
}

static void ends(const char *cmd, DWORD want)
{
    DWORD code = ~0u, w = WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    CHECK(w == WAIT_OBJECT_0, "%s does not end", cmd);
    CHECK(code == want, "%s: exit code %lu, want %lu", cmd, code, want);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static void run(const char *cmd, BOOL inherit, DWORD want)
{
    start(cmd, inherit, NULL);
    ends(cmd, want);
}

static HANDLE file(const char *name, DWORD access, DWORD how)
{
    HANDLE h = CreateFileA(name, access, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, how, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "%s", name);
    return h;
}
#define NEW(name) file(name, GENERIC_READ | GENERIC_WRITE, CREATE_ALWAYS)
#define OLD(name) file(name, GENERIC_READ, OPEN_EXISTING)

static void text(HANDLE h, const char *s)
{
    DWORD n;
    WriteFile(h, s, (DWORD)lstrlenA(s), &n, NULL);
}

static void make(const char *name, const char *s)
{
    HANDLE h = NEW(name);
    text(h, s);
    CloseHandle(h);
}

/* file name holds exactly s */
static void holds(const char *name, const char *s)
{
    static char b[600];
    HANDLE h = OLD(name);
    DWORD n = 0;
    ReadFile(h, b, sizeof b - 1, &n, NULL);
    b[n] = 0;
    CloseHandle(h);
    CHECK(!lstrcmpA(b, s), "%s holds '%s', want '%s'", name, b, s);
}

/* -------------------------------------------------------------- pipes */

static HANDLE rd, wr;
static char got[600];
static DWORD got_n, got_at, got_err;

static DWORD WINAPI reader(LPVOID p)
{
    DWORD n;
    (void)p;
    got_n = got_at = 0;
    while (ReadFile(rd, got + got_n, sizeof got - 1 - got_n, &n, NULL) && n) {
        if (!got_at)
            got_at = GetTickCount();
        got_n += n;
    }
    got_err = GetLastError();
    got[got_n] = 0;
    return 0;
}

static void check_pipes(void)
{
    DWORD id;
    /* out: read while the program runs, and the end when it has ended */
    CHECK(CreatePipe(&rd, &wr, &sa, 0), "CreatePipe");
    HANDLE t = CreateThread(NULL, 0, reader, NULL, 0, &id);
    with(std_in, wr, wr);
    start("CONDKID.COM voewox07", TRUE, NULL);
    CloseHandle(wr);
    ends("the pipe's writer", 7);
    DWORD end = GetTickCount();
    CHECK(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0, "the reader still waits");
    CHECK(got_err == ERROR_BROKEN_PIPE, "the pipe's end: error %lu", got_err);
    CHECK(!lstrcmpA(got, "handles=80D3,80E2,80A0\r\nkid out\r\nkid err\r\nkid out\r\n"), "through the pipe: '%s'", got);
    CHECK(end - got_at > 700, "the pipe's first text came %lu ms before the end", end - got_at);
    CloseHandle(t);
    CloseHandle(rd);

    /* in: what is written while the program runs, up to the pipe's end */
    CHECK(CreatePipe(&rd, &wr, &sa, 0), "CreatePipe");
    HANDLE w, o = NEW("CONDOS1.TXT");
    DuplicateHandle(GetCurrentProcess(), wr, GetCurrentProcess(), &w, 0, FALSE,
                    DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE);
    text(w, "Qpiped\r\n");
    with(rd, o, o);
    start("CONDKID.COM csix05", TRUE, NULL);
    CloseHandle(rd);
    Sleep(300);
    text(w, "second\r\n");
    CloseHandle(w);
    ends("the pipe's reader", 5);
    CloseHandle(o);
    holds("CONDOS1.TXT", "Q1piped\r\nsecond\r\n");
}

/* -------------------------------------------------------------- files */

static void check_files(void)
{
    make("CONDOS0.TXT", "line one\r\nline two\r\n");
    HANDLE i = OLD("CONDOS0.TXT"), o = NEW("CONDOS1.TXT"), e = NEW("CONDOS2.TXT");
    with(i, o, e);
    run("CONDKID.COM vieo x06", TRUE, 6);
    CloseHandle(i);
    CloseHandle(o);
    CloseHandle(e);
    holds("CONDOS1.TXT", "handles=0042,0042,0042\r\nline one\r\nline two\r\nkid out\r\n");
    holds("CONDOS2.TXT", "kid err\r\n");

    /* character functions, a line; what the program did not read is next */
    i = OLD("CONDOS0.TXT");
    o = NEW("CONDOS1.TXT");
    with(i, o, o);
    run("CONDKID.COM hcs", FALSE, 0);
    CHECK(SetFilePointer(i, 0, NULL, FILE_CURRENT) == 1, "one character read: the pointer is at %lu",
          SetFilePointer(i, 0, NULL, FILE_CURRENT));
    run("CONDKID.COM p", FALSE, 0);     /* a DPMI client reads the rest */
    CloseHandle(i);
    text(o, "end\r\n");
    CloseHandle(o);
    holds("CONDOS1.TXT", "ABC\r\nl1pm out\r\nine one\r\nline two\r\nend\r\n");

    /* the handles of SetStdHandle, inherited or not */
    o = NEW("CONDOS1.TXT");
    text(o, "first\r\n");
    SetStdHandle(STD_OUTPUT_HANDLE, o);
    plain();
    run("CONDKID.COM ot", FALSE, 0);
    run("CONDKID.COM o", TRUE, 0);
    SetStdHandle(STD_OUTPUT_HANDLE, std_out);
    CloseHandle(o);
    holds("CONDOS1.TXT", "fiXYt\r\nkid out\r\nkid out\r\n");

    /* more in one call than DOS's caller usually has, twice */
    o = NEW("CONDOS1.TXT");
    with(std_in, o, o);
    run("CONDKID.COM ggo", TRUE, 0);
    CHECK(GetFileSize(o, NULL) == 100009, "two blocks of 50000 bytes and a line: %lu", GetFileSize(o, NULL));
    CloseHandle(o);
}

/* ------------------------------------------------------------ console */

static HANDLE con;

static void clear(void)
{
    COORD c = { 0, 0 };
    DWORD n;
    FillConsoleOutputCharacterA(con, ' ', 80 * 25, c, &n);
    SetConsoleCursorPosition(con, c);
}

static void row(int y, const char *s)
{
    char b[81];
    DWORD n = 0;
    COORD c = { 0, (SHORT)y };
    ReadConsoleOutputCharacterA(con, b, 80, c, &n);
    while (n && b[n - 1] == ' ')
        n--;
    b[n] = 0;
    CHECK(!lstrcmpA(b, s), "row %d of the console: '%s', want '%s'", y, b, s);
}

static void check_console(void)
{
    static const char *const want[] = { "before", "kid out", "kid bios", "kid err", "after" };
    clear();
    text(con, "before\r\n");
    plain();
    run("CONDKID.COM obe", FALSE, 0);
    text(con, "after\r\n");
    for (int y = 0; y < 5; y++)
        row(y, want[y]);
}

/* --------------------------------------------------------------- rest */

static void check_long(void)
{
    plain();
    DWORD t0 = GetTickCount(), took;
    start("CONDKID.COM wx0B", FALSE, NULL);
    took = GetTickCount() - t0;
    CHECK(took < 1000 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT,
          "CreateProcess took %lu ms, and the DOS program is over", took);
    beat_at = GetTickCount();
    gap = 0;
    ends("a long program", 11);
    DWORD g = gap;
    note("speed: CreateProcess %lu ms, all of it %lu ms, the window waited at most %lu ms", took, GetTickCount() - t0, g);
    CHECK(g < GAP, "the window got nothing for %lu ms", g);

    start("CONDKID.COM wwwwwwwwwwww", FALSE, NULL);
    Sleep(300);
    CHECK(TerminateProcess(pi.hProcess, 77), "TerminateProcess");
    ends("a program ended from outside", 77);
}

static void check_env(void)
{
    static const char block[] = "PATH=C:\\\0CONDOS=block\0";
    HANDLE o = NEW("CONDOS1.TXT");
    SetEnvironmentVariableA("CONDOS", "mine");
    with(std_in, o, o);
    run("CONDKID.COM no", TRUE, 0);
    start("CONDKID.COM no", TRUE, (void *)block);
    ends("a program with a block", 0);
    CloseHandle(o);
    holds("CONDOS1.TXT", "CONDOS=minekid out\r\nCONDOS=blockkid out\r\n");
}

static void check_batch(void)
{
    make("CONDOS.BAT", "@echo off\r\necho bat %1\r\nCONDKID.COM o\r\nCONDKID.COM o > CONDOS2.TXT\r\n");
    HANDLE o = NEW("CONDOS1.TXT");
    with(std_in, o, o);
    run("CONDOS.BAT one", TRUE, 0);
    CloseHandle(o);
    holds("CONDOS1.TXT", "bat one\r\nkid out\r\n");
    holds("CONDOS2.TXT", "kid out\r\n");
}

/* more at once than there are DOS machines: the last ones wait their turn */
#define MANY 9
static void check_many(void)
{
    HANDLE p[MANY], o[MANY];
    char name[] = "CONDOS_0.TXT";
    for (int i = 0; i < MANY; i++) {
        name[7] = (char)('0' + i);
        o[i] = NEW(name);
        with(std_in, o[i], o[i]);
        start("CONDKID.COM owox21", TRUE, NULL);
        CloseHandle(pi.hThread);
        p[i] = pi.hProcess;
    }
    for (int i = 0; i < MANY; i++) {
        pi.hProcess = p[i];
        pi.hThread = NULL;
        ends("one of many programs", 0x21);
        CloseHandle(o[i]);
        name[7] = (char)('0' + i);
        holds(name, "kid out\r\nkid out\r\n");
        DeleteFileA(name);
    }
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    DWORD id;
    test_start();
    HANDLE ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    CreateThread(NULL, 0, desktop, ready, 0, &id);
    CHECK(WaitForSingleObject(ready, 30000) == WAIT_OBJECT_0, "no window");
    std_in = GetStdHandle(STD_INPUT_HANDLE);
    std_out = GetStdHandle(STD_OUTPUT_HANDLE);
    con = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, 0, NULL);
    check_long();
    check_console();
    check_files();
    check_pipes();
    check_env();
    check_batch();
    check_many();
    DeleteFileA("CONDOS.BAT");
    DeleteFileA("CONDOS0.TXT");
    DeleteFileA("CONDOS1.TXT");
    DeleteFileA("CONDOS2.TXT");
    if (fails)
        note("%d checks failed", fails);
    else
        note("PASS, %d checks", check_no);
    finish(first_fail);
}
