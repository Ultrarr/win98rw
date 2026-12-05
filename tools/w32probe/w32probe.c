/* W32PROBE.EXE - measurement probe for Windows 9x and win98rw.
 *
 * Put it in the StartUp folder (Windows 98) or in [Startup] of SHELL.INI
 * (win98rw). Debug console output is enabled by /D or by an existing
 * C:\PROBE.DBG file (QEMU only, never on real hardware), the benchmarks by
 * /B or an existing C:\PROBE.BEN file. It waits until the shell settles,
 * then writes C:\PROBE.TXT and mirrors it to the QEMU debug console (port
 * 0E9h):
 *   - the time stamp counter when the probe started (under QEMU -icount the
 *     TSC counts virtual nanoseconds since power-on: the boot time),
 *   - milliseconds since boot (GetTickCount) when the probe started,
 *   - physical and virtual memory from GlobalMemoryStatus,
 *   - with /B the benchmarks below (scripts/bench.sh, docs/BENCH.md),
 *   - running processes and the modules of each (Toolhelp32, when present).
 * Imports only KERNEL32 and USER32 so it runs on a bare Windows 95/98.
 *
 * Benchmarks (/B), all timed with the TSC (or GetTickCount without one):
 *   IDLE    a busy loop of known length runs for 2 s, giving the CPU away
 *           (Sleep(0)) after each chunk as an ordinary program would; the
 *           host compares the instructions it ran with the instructions the
 *           virtual CPU can run in that time: the rest is system overhead.
 *   LAUNCH  W32PROBE /C (exits at once) and W32PROBE /W (opens and paints
 *           a window, then exits), from CreateProcess until the end;
 *           FM.EXE (next to the probe or in C:\BENCH) from CreateProcess
 *           until its main window answers. A child that does not end
 *           (FM: does not close on WM_CLOSE) is reported as "hung".
 *   WINDOW  create, show, paint and destroy a window in this process.
 *   MSG     PostMessage + GetMessage + DispatchMessage in this thread, and
 *           SendMessage(WM_NULL) to the shell's taskbar (another process).
 *   FILES   file calls in C:\BENCH: open and close a file by name, list
 *           the folder (FindFirstFile/FindNextFile), create, write 1 KB,
 *           close and delete a file; write 256 KB in 4 KB pieces and read
 *           them back.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <tlhelp32.h>

static HANDLE out;
static int debugcon, has_tsc;

static void emit(const char *s)
{
    DWORD n;
    if (out != INVALID_HANDLE_VALUE)
        WriteFile(out, s, lstrlenA(s), &n, NULL);
    if (debugcon)
        for (; *s; s++)
            __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static int has_arg(const char *cmd, char c)
{
    for (; *cmd; cmd++)
        if (cmd[0] == '/' && (cmd[1] | 0x20) == c)
            return 1;
    return 0;
}

static int cpu_has_tsc(void)
{
    unsigned long f0, f1, a, b, c, d;
    /* CPUID exists when EFLAGS.ID can be toggled */
    __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %0; pushl %0; popfl;"
                      "pushfl; popl %0; pushl %1; popfl" : "=&r"(f0), "=&r"(f1));
    if (!((f0 ^ f1) & 0x200000))
        return 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    return (d >> 4) & 1;
}

/* nanoseconds of the virtual clock under -icount (TSC), else ms * 10^6 */
static unsigned long long now_ns(void)
{
    if (has_tsc) {
        unsigned long lo, hi;
        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        return ((unsigned long long)hi << 32) | lo;
    }
    return (unsigned long long)GetTickCount() * 1000000ull;
}

/* microseconds as text with one decimal: wsprintf has no 64-bit format */
static void us_text(char *buf, unsigned long long ns)
{
    unsigned long t = (unsigned long)(ns / 100u);
    wsprintfA(buf, "%lu.%lu", t / 10, t % 10);
}

static void zero(void *p, unsigned long n)
{
    char *c = p;
    while (n--) *c++ = 0;
}

/* ---- child modes --------------------------------------------------------- */

static LRESULT CALLBACK child_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT r;
        GetClientRect(w, &r);
        FillRect(dc, &r, (HBRUSH)(COLOR_WINDOW + 1));
        DrawTextA(dc, "W32PROBE", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static ATOM child_class(HINSTANCE inst)
{
    WNDCLASSA wc;
    zero(&wc, sizeof wc);
    wc.lpfnWndProc = child_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "W32ProbeWnd";
    return RegisterClassA(&wc);
}

static HWND open_window(HINSTANCE inst)
{
    HWND w = CreateWindowExA(0, "W32ProbeWnd", "W32PROBE", WS_OVERLAPPEDWINDOW,
                             40, 40, 320, 200, NULL, NULL, inst, NULL);
    if (w) {
        ShowWindow(w, SW_SHOWNORMAL);
        UpdateWindow(w);
    }
    return w;
}

/* ---- benchmarks ---------------------------------------------------------- */

#define SPIN_CHUNK 65536u   /* iterations of the 2-instruction loop per chunk */

/* Phase marker for the instruction profiler (scripts/qprof.sh,
 * tools/qprof): MOV EAX, 4D5250xxh starts phase xx, 0 stops. Costs one
 * instruction; nothing else looks at it. */
#define PHASE(n) __asm__ volatile(".byte 0xB8," #n ",0x50,0x52,0x4D" ::: "eax")

static void bench_idle(void)
{
    PHASE(1);
    char buf[160], a[24];
    unsigned long chunks = 0;
    unsigned long long t0 = now_ns(), t1, span = 2000000000ull;
    do {
        unsigned long n = SPIN_CHUNK;
        __asm__ volatile ("1: decl %0; jnz 1b" : "+r"(n));
        chunks++;
        Sleep(0);
        t1 = now_ns();
    } while (t1 - t0 < span);
    PHASE(0);
    us_text(a, t1 - t0);
    /* instructions the probe ran: 2 per iteration (DEC, JNZ) */
    wsprintfA(buf, "IDLE chunks=%lu chunk_insns=%lu span_us=%s\r\n",
              chunks, 2 * SPIN_CHUNK, a);
    emit(buf);
}

static unsigned long long run_child(const char *exe, const char *args)
{
    char line[MAX_PATH + 16];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    unsigned long long t0, t1;
    zero(&si, sizeof si);
    si.cb = sizeof si;
    wsprintfA(line, "%s %s", exe, args);
    t0 = now_ns();
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0;
    if (WaitForSingleObject(pi.hProcess, 15000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);   /* reported as "hung" */
        t1 = t0;
    } else
        t1 = now_ns();
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return t1 - t0;
}

/* a time, or "hung" when the child never ended (~0: no successful run) */
static void launch_text(char *buf, unsigned long long t)
{
    if (t == ~0ull)
        lstrcpyA(buf, "hung");
    else
        us_text(buf, t);
}

/* The folder FM.EXE is measured in, C:\BENCH: FM.EXE and FM.INI are there
 * (scripts/mkimages.sh; on Windows 98 by hand, docs/BENCH.md), and 30
 * files made here; FM.INI puts both panels on it. So FM lists and paints
 * the same on both systems. */
#define BENCH_DIR "C:\\BENCH"
#define BENCH_FILES 30

static void bench_files(void)
{
    char path[64], data[64];
    DWORD n;
    int i;
    for (i = 0; i < (int)sizeof data; i++)
        data[i] = (char)('A' + i % 26);
    for (i = 1; i <= BENCH_FILES; i++) {
        HANDLE h;
        int k;
        wsprintfA(path, BENCH_DIR "\\FILE%02d.TXT", i);
        h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            continue;                   /* there already */
        for (k = 0; k < i; k++)
            WriteFile(h, data, sizeof data, &n, NULL);
        CloseHandle(h);
    }
    /* both panels there, whatever folder FM is started from */
    WritePrivateProfileStringA("Panels", "left", BENCH_DIR, BENCH_DIR "\\FM.INI");
    WritePrivateProfileStringA("Panels", "right", BENCH_DIR, BENCH_DIR "\\FM.INI");
    WritePrivateProfileStringA("Panels", "active", "0", BENCH_DIR "\\FM.INI");
}

/* FM.EXE (the win98rw file manager, also a plain Win95/98 program) in
 * C:\BENCH, both panels on that folder: from CreateProcess until it has
 * started, painted its window and waits for input (WaitForInputIdle), and
 * the window answers a message. Not "until the window exists": how early
 * another program sees a new window depends on when the scheduler lets it
 * look, not on how long the start takes. */
static unsigned long long run_fm(void)
{
    char line[MAX_PATH + 16];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    unsigned long long t0, t1;
    HWND w = NULL;
    zero(&si, sizeof si);
    si.cb = sizeof si;
    lstrcpyA(line, BENCH_DIR "\\FM.EXE");
    if (GetFileAttributesA(line) == 0xFFFFFFFF)
        return 0;
    t0 = now_ns();
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0;
    WaitForInputIdle(pi.hProcess, 30000);
    while (!w && now_ns() - t0 < 30000000000ull) {
        w = FindWindowA("FMMain", NULL);
        if (!w)
            Sleep(0);
    }
    if (w)
        SendMessageA(w, WM_NULL, 0, 0);
    t1 = now_ns();
    PHASE(0);                   /* the profile is of the start, not of the end */
    if (w)
        PostMessageA(w, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);   /* did not close: "hung" */
        w = NULL;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w ? t1 - t0 : 0;
}

static void bench_launch(const char *self)
{
    char buf[160], a[24], b[24], c[24];
    unsigned long long con = ~0ull, gui = ~0ull, fm = ~0ull, t;
    int i;
    bench_files();
    /* best of three: the first run fills caches. The profiler's phases
     * mark the last run only, which is like the one that counts. */
    for (i = 0; i < 3; i++) {
        if (i == 2) PHASE(2);
        t = run_child(self, "/C");
        if (i == 2) PHASE(3);
        if (t && t < con) con = t;
        t = run_child(self, "/W");
        if (t && t < gui) gui = t;
        if (i == 2) PHASE(4);
        t = run_fm();
        PHASE(0);
        if (t && t < fm) fm = t;
    }
    launch_text(a, con);
    launch_text(b, gui);
    launch_text(c, fm);
    wsprintfA(buf, "LAUNCH exit_us=%s window_us=%s fm_ready_us=%s\r\n", a, b, c);
    emit(buf);
}

static void bench_ui(HINSTANCE inst)
{
    char buf[200], a[24], b[24], c[24];
    unsigned long long t0, wnd, msg, xmsg = 0;
    HWND w, tray;
    MSG m;
    int i, n = 0;

    PHASE(5);
    t0 = now_ns();
    for (i = 0; i < 5; i++) {
        w = open_window(inst);
        if (w) DestroyWindow(w);
    }
    wnd = (now_ns() - t0) / 5;
    PHASE(0);

    w = CreateWindowExA(0, "W32ProbeWnd", "W32PROBE", WS_POPUP, 0, 0, 16, 16,
                        NULL, NULL, inst, NULL);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    PHASE(6);
    t0 = now_ns();
    for (i = 0; i < 1000; i++) {
        PostMessageA(w, WM_USER, 0, 0);
        if (GetMessageA(&m, NULL, 0, 0) <= 0)
            break;
        DispatchMessageA(&m);
    }
    msg = (now_ns() - t0) / 1000;
    PHASE(0);
    DestroyWindow(w);

    tray = FindWindowA("Shell_TrayWnd", NULL);
    if (tray) {
        PHASE(7);
        t0 = now_ns();
        for (n = 0; n < 200; n++)
            SendMessageA(tray, WM_NULL, 0, 0);
        xmsg = (now_ns() - t0) / 200;
        PHASE(0);
    }
    us_text(a, wnd);
    us_text(b, msg);
    us_text(c, xmsg);
    wsprintfA(buf, "UI window_us=%s post_us=%s send_shell_us=%s\r\n", a, b, c);
    emit(buf);
}

/* File calls, in C:\BENCH with the 30 files of bench_files (and FM's
 * files): what the file system costs, with the disk's cache warm (the
 * first round of each is not counted). */
#define BIG_KB 256
static char io_buf[4096];

static unsigned long long file_open(void)
{
    unsigned long long t0 = now_ns();
    int i;
    for (i = 0; i < 100; i++) {
        HANDLE h = CreateFileA(BENCH_DIR "\\FILE15.TXT", GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        CloseHandle(h);
    }
    return (now_ns() - t0) / 100;
}

static unsigned long long file_find(void)
{
    unsigned long long t0 = now_ns();
    WIN32_FIND_DATAA fd;
    int i, n = 0;
    for (i = 0; i < 20; i++) {
        HANDLE h = FindFirstFileA(BENCH_DIR "\\*.*", &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        do
            n++;
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return n >= 20 * BENCH_FILES ? (now_ns() - t0) / 20 : 0;
}

static unsigned long long file_small(void)
{
    unsigned long long t0 = now_ns();
    DWORD n;
    int i;
    for (i = 0; i < 20; i++) {
        HANDLE h = CreateFileA(BENCH_DIR "\\SMALL.TMP", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        if (!WriteFile(h, io_buf, 1024, &n, NULL) || n != 1024) {
            CloseHandle(h);
            return 0;
        }
        CloseHandle(h);
        if (!DeleteFileA(BENCH_DIR "\\SMALL.TMP"))
            return 0;
    }
    return (now_ns() - t0) / 20;
}

static unsigned long long file_big(int write)
{
    unsigned long long t0 = now_ns();
    DWORD n;
    int i, ok = 1;
    HANDLE h = write ? CreateFileA(BENCH_DIR "\\BIG.TMP", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, NULL)
                     : CreateFileA(BENCH_DIR "\\BIG.TMP", GENERIC_READ, FILE_SHARE_READ, NULL,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    for (i = 0; i < BIG_KB / 4 && ok; i++) {
        if (write) {
            io_buf[0] = (char)i;
            ok = WriteFile(h, io_buf, sizeof io_buf, &n, NULL) && n == sizeof io_buf;
        } else {
            ok = ReadFile(h, io_buf, sizeof io_buf, &n, NULL) && n == sizeof io_buf &&
                 io_buf[0] == (char)i && io_buf[4095] == (char)(4095 % 251);
        }
    }
    CloseHandle(h);
    return ok ? now_ns() - t0 : 0;
}

static void bench_fileio(void)
{
    char buf[200], a[24], b[24], c[24], d[24], e[24];
    unsigned long long open = ~0ull, find = ~0ull, small = ~0ull, wr = ~0ull, rd = ~0ull, t;
    int i;
    for (i = 0; i < (int)sizeof io_buf; i++)
        io_buf[i] = (char)(i % 251);
    for (i = 0; i < 3; i++) {       /* best of three, as for LAUNCH */
        if (i == 2) PHASE(8);
        t = file_open(); if (t && t < open) open = t;
        if (i == 2) PHASE(9);
        t = file_find(); if (t && t < find) find = t;
        if (i == 2) PHASE(10);
        t = file_small(); if (t && t < small) small = t;
        if (i == 2) PHASE(11);
        t = file_big(1); if (t && t < wr) wr = t;
        if (i == 2) PHASE(12);
        t = file_big(0); if (t && t < rd) rd = t;
        PHASE(0);
    }
    DeleteFileA(BENCH_DIR "\\BIG.TMP");
    launch_text(a, open);
    launch_text(b, find);
    launch_text(c, small);
    launch_text(d, wr);
    launch_text(e, rd);
    wsprintfA(buf, "FILES open_us=%s find_us=%s small_us=%s write_us=%s read_us=%s\r\n", a, b, c, d, e);
    emit(buf);
}

typedef HANDLE (WINAPI *snap_t)(DWORD, DWORD);
typedef BOOL (WINAPI *p32_t)(HANDLE, LPPROCESSENTRY32);
typedef BOOL (WINAPI *m32_t)(HANDLE, LPMODULEENTRY32);

void __stdcall start(void)
{
    char buf[512], self[MAX_PATH];
    const char *cmd = GetCommandLineA();
    unsigned long long tsc0;
    DWORD t0;
    MEMORYSTATUS ms;
    HINSTANCE inst = GetModuleHandleA(NULL);
    HMODULE k32;
    snap_t snap;
    p32_t pfirst, pnext;
    m32_t mfirst, mnext;

    has_tsc = cpu_has_tsc();
    tsc0 = now_ns();
    t0 = GetTickCount();
    out = INVALID_HANDLE_VALUE;

    if (has_arg(cmd, 'c'))          /* child: start and end */
        ExitProcess(0);
    child_class(inst);
    if (has_arg(cmd, 'w')) {        /* child: open and paint a window */
        HWND w = open_window(inst);
        if (w) DestroyWindow(w);
        ExitProcess(0);
    }

    GetModuleFileNameA(NULL, self, sizeof self);

    debugcon = has_arg(cmd, 'd') ||
               GetFileAttributesA("C:\\PROBE.DBG") != 0xFFFFFFFF;
    Sleep(10000);   /* let the shell and other StartUp items finish loading */

    out = CreateFileA("C:\\PROBE.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    {
        char a[24];
        us_text(a, tsc0);
        wsprintfA(buf, "PROBE start_ms=%lu now_ms=%lu boot_us=%s tsc=%d\r\n",
                  t0, GetTickCount(), a, has_tsc);
        emit(buf);
    }
    wsprintfA(buf, "MEM load=%lu total_phys_kb=%lu avail_phys_kb=%lu "
                   "total_virt_kb=%lu avail_virt_kb=%lu total_page_kb=%lu avail_page_kb=%lu\r\n",
              ms.dwMemoryLoad,
              ms.dwTotalPhys >> 10, ms.dwAvailPhys >> 10,
              ms.dwTotalVirtual >> 10, ms.dwAvailVirtual >> 10,
              ms.dwTotalPageFile >> 10, ms.dwAvailPageFile >> 10);
    emit(buf);

    if (has_arg(cmd, 'b') || GetFileAttributesA("C:\\PROBE.BEN") != 0xFFFFFFFF) {
        bench_idle();
        bench_launch(self);
        bench_ui(inst);
        bench_fileio();
    }

    k32 = GetModuleHandleA("KERNEL32.DLL");
    snap = (snap_t)GetProcAddress(k32, "CreateToolhelp32Snapshot");
    pfirst = (p32_t)GetProcAddress(k32, "Process32First");
    pnext = (p32_t)GetProcAddress(k32, "Process32Next");
    mfirst = (m32_t)GetProcAddress(k32, "Module32First");
    mnext = (m32_t)GetProcAddress(k32, "Module32Next");
    if (snap && pfirst && pnext) {
        HANDLE h = snap(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32 pe;
        pe.dwSize = sizeof pe;
        if (h != INVALID_HANDLE_VALUE && pfirst(h, &pe)) {
            do {
                wsprintfA(buf, "PROC pid=%08lx threads=%lu %s\r\n",
                          pe.th32ProcessID, pe.cntThreads, pe.szExeFile);
                emit(buf);
                if (mfirst && mnext) {
                    HANDLE hm = snap(TH32CS_SNAPMODULE, pe.th32ProcessID);
                    MODULEENTRY32 me;
                    me.dwSize = sizeof me;
                    if (hm != INVALID_HANDLE_VALUE && mfirst(hm, &me)) {
                        do {
                            wsprintfA(buf, "MOD pid=%08lx size=%lu %s\r\n",
                                      pe.th32ProcessID, me.modBaseSize, me.szExePath);
                            emit(buf);
                        } while (mnext(hm, &me));
                    }
                    if (hm != INVALID_HANDLE_VALUE)
                        CloseHandle(hm);
                }
            } while (pnext(h, &pe));
        }
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    emit("PROBE done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
