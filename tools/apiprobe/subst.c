/* APIPROBE, group subst: drives that stand for a directory, made by
 * DefineDosDevice and by a DOS program (INT 21h AX=71AAh), as Win32 and as
 * DOS programs see them. APIPROBD.COM is the DOS side: it writes its lines
 * to C:\APIPROBD.OUT, and they are logged from here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <dbt.h>
#include "probe.h"

static BOOL (WINAPI *def)(DWORD, LPCSTR, LPCSTR);
static DWORD (WINAPI *query)(LPCSTR, LPSTR, DWORD);

/* ---------------------------------------- what windows are told of it */
static char heard[200];

static LRESULT CALLBACK ear(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DEVICECHANGE || m == WM_SETTINGCHANGE) {
        int n = lstrlenA(heard);
        const DEV_BROADCAST_VOLUME *v = (const void *)lp;
        if (n < 140 && m == WM_DEVICECHANGE && (wp & 0xC000) == 0x8000 && v)
            wsprintfA(heard + n, " %x(size %lu type %lu units %lx flags %x)", wp, v->dbcv_size, v->dbcv_devicetype,
                      v->dbcv_unitmask, v->dbcv_flags);
        else if (n < 140)
            wsprintfA(heard + n, " %s %x", m == WM_DEVICECHANGE ? "device" : "setting", wp);
        return TRUE;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static const char *told(DWORD ms)
{
    static char out[200];
    MSG m;
    DWORD t = GetTickCount();
    while (GetTickCount() - t < ms) {
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(10);
    }
    lstrcpyA(out, heard);
    heard[0] = 0;
    return out;
}

/* the last thing told, once nothing came for ms */
static const char *last(DWORD ms)
{
    static char out[200];
    out[0] = 0;
    for (;;) {
        const char *t = told(ms), *p = t;
        if (!*t)
            return out;
        for (const char *q = t; *q; q++)
            if (q[0] == ')' && q[1])
                p = q + 1;
        lstrcpyA(out, p);
    }
}

/* win98rw's SUBST command (tools/subst); Windows 98 has none of this name */
static void command(const char *tail)
{
    char exe[MAX_PATH], line[MAX_PATH + 40], *part, b[MAX_PATH];
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;
    if (!SearchPathA(0, "SUBST.COM", 0, sizeof exe, exe, &part))
        return;
    wsprintfA(line, "%s %s", exe, tail);
    DWORD w = 99, code = 99;
    if (CreateProcessA(0, line, 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        w = WaitForSingleObject(pi.hProcess, 10000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    b[0] = 0;
    query("Q:", b, sizeof b);
    say("API subst command %s: wait %lu code %lu then [%s]", tail, w, code, b);
}

/* -------------------------------------------------------------- pieces */
/* define or remove, and what the drive is then */
static BOOL step(const char *what, DWORD fl, const char *dev, const char *to)
{
    static char b[MAX_PATH];
    CLR;
    BOOL r = def(fl, dev, to);
    const char *e = err(), *q;
    memset(b, 0, sizeof b);
    char d[3] = { dev && dev[0] ? dev[0] : 'Q', ':', 0 };
    CLR;
    DWORD n = query(d, b, sizeof b);
    q = err();
    say("API subst %s: %d %s then %lu %s [%s]", what, r, e, n, q, b);
    return r;
}

static void gone(const char *d) { def(DDD_REMOVE_DEFINITION, d, 0); }

static void dos(const char *how)
{
    char line[80];
    static char b[8192];
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;
    DeleteFileA("C:\\APIPROBD.OUT");
    wsprintfA(line, "APIPROBD.COM %s", how);
    if (!CreateProcessA(0, line, 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        say("API subst dos %s: not started", how);
        return;
    }
    DWORD w = WaitForSingleObject(pi.hProcess, 30000), n = 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    HANDLE h = CreateFileA("C:\\APIPROBD.OUT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (w)
        say("API subst dos %s: no end", how);
    if (h == INVALID_HANDLE_VALUE) {
        say("API subst dos %s: no answer", how);
        return;
    }
    ReadFile(h, b, sizeof b - 1, &n, 0);
    CloseHandle(h);
    b[n] = 0;
    for (char *p = b; *p;) {
        char *q = p;
        while (*q && *q != '\r')
            q++;
        int more = *q;
        *q = 0;
        say("%s subst dos %s %s", *p == '*' ? "INFO" : "API", how, p);
        p = more ? q + 2 : q;
    }
    DeleteFileA("C:\\APIPROBD.OUT");
}

static void put(const char *name)
{
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    DWORD n;
    if (h != INVALID_HANDLE_VALUE)
        WriteFile(h, "abc", 3, &n, 0);
    CloseHandle(h);
}

static BOOL there(const char *name) { return GetFileAttributesA(name) != ~0u; }

static const char *found(const char *pat)
{
    static char b[400];
    WIN32_FIND_DATAA f;
    b[0] = 0;
    HANDLE h = FindFirstFileA(pat, &f);
    if (h == INVALID_HANDLE_VALUE)
        return "none";
    do {
        if (lstrlenA(b) < 300)
            wsprintfA(b + lstrlenA(b), " %s", f.cFileName);
    } while (FindNextFileA(h, &f));
    FindClose(h);
    return b;
}

/* A disk in A:, which DOS serves on win98rw: the drive has its files. The
 * machine decides whether there is one, so only a wrong answer is checked. */
static void floppy(void)
{
    static char a[400];
    lstrcpyA(a, found("A:\\*.*"));
    BOOL r = def(0, "Q:", "A:\\");
    const char *q = found("Q:\\*.*");
    int same = r == -1 && lstrcmpA(a, "none") && !lstrcmpA(a, q);
    say("%s subst disk in A: %d same files %d:%s", same ? "INFO" : "API", r, same, q);
    r = def(DDD_REMOVE_DEFINITION, "Q:", 0);
    if (r != -1 || there("Q:\\"))
        say("API subst disk in A: not removed");
}

/* ------------------------------------------------- how Win32 sees it */
static void used(void)
{
    static char a[MAX_PATH], b[MAX_PATH], home[MAX_PATH];
    char *part;
    DWORD ser[2] = { 1, 2 }, x[8], n;
    step("root dir", 0, "Q:", "C:\\APISUB");
    say("API subst told define:%s", last(1000));
    say("API subst type: %u %u %u drives %lx", GetDriveTypeA("Q:\\"), GetDriveTypeA("Q:"), GetDriveTypeA("Q:\\SUB"),
        GetLogicalDrives() >> 16);
    for (int i = 0; i < 2; i++) {
        CLR;
        BOOL r = GetVolumeInformationA(i ? "Q:\\" : "C:\\", a, sizeof a, ser + i, x, x + 1, b, sizeof b);
        if (i)
            say("API subst volume: %d same serial %d max %lu flags %lx [%s]", r, ser[0] == ser[1], x[0], x[1], b);
        else
            say("INFO subst C: volume [%s] %lx", a, ser[0]);
    }
    CLR;
    BOOL r = GetDiskFreeSpaceA("Q:\\", x, x + 1, x + 2, x + 3);
    GetDiskFreeSpaceA("C:\\", x + 4, x + 5, x + 6, x + 7);
    say("API subst space: %d %d %d %d", r, x[0] == x[4], x[1] == x[5], x[3] == x[7]);
    ULARGE_INTEGER u[4];
    r = GetDiskFreeSpaceExA("Q:\\", u, u + 1, 0);
    GetDiskFreeSpaceExA("C:\\", u + 2, u + 3, 0);
    say("API subst space ex: %d %d", r, u[1].LowPart == u[3].LowPart);
    put("Q:\\X.TXT");
    put("Q:\\A long name.text");
    put("Q:\\SUB\\In the directory.text");
    say("API subst files: %d %d %d", there("C:\\APISUB\\X.TXT"), there("C:\\APISUB\\A long name.text"),
        there("C:\\APISUB\\SUB\\In the directory.text"));
    say("API subst find:%s", found("Q:\\*.*"));
    say("API subst find sub:%s", found("Q:\\SUB\\*.*"));
    say("API subst up: %d %d", there("Q:\\..\\AUTOEXEC.BAT"), there("Q:\\AUTOEXEC.BAT"));
    WIN32_FIND_DATAA f;
    CLR;
    HANDLE h = FindFirstFileA("Q:\\", &f);
    say("API subst find root: %d %s", h != INVALID_HANDLE_VALUE, err());
    CLR;
    n = GetFileAttributesA("Q:\\");
    say("API subst root: attr %lx %s", n, err());
    CLR;
    n = GetFileAttributesA("Q:");
    say("API subst root no slash: attr %lx %s", n, err());
    n = GetShortPathNameA("Q:\\A long name.text", a, sizeof a);
    say("API subst short: %lu [%s]", n, a);
    n = GetFullPathNameA("Q:X.TXT", sizeof a, a, &part);
    say("API subst full: %lu [%s]", n, a);
    CLR;
    r = MoveFileA("Q:\\X.TXT", "C:\\APISUB\\SUB\\Y.TXT");
    say("API subst move to C: %d %s", r, err());
    CLR;
    r = MoveFileA("C:\\APISUB\\SUB\\Y.TXT", "Q:\\X.TXT");
    say("API subst move back: %d %s", r, err());
    CLR;
    r = CreateDirectoryA("Q:\\Made by Q", 0);
    const char *e = err();
    say("API subst mkdir: %d %s %d", r, e, there("C:\\APISUB\\Made by Q"));
    CLR;
    r = RemoveDirectoryA("Q:\\Made by Q");
    say("API subst rmdir: %d %s", r, err());
    CLR;
    r = RemoveDirectoryA("Q:\\");
    say("API subst rmdir root: %d %s", r, err());
    HANDLE f1 = CreateFileA("Q:\\X.TXT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    CLR;
    HANDLE f2 = CreateFileA("C:\\APISUB\\X.TXT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    say("API subst shared: %d %d %s", f1 != INVALID_HANDLE_VALUE, f2 != INVALID_HANDLE_VALUE, err());
    if (f2 != INVALID_HANDLE_VALUE)
        CloseHandle(f2);
    BY_HANDLE_FILE_INFORMATION bi;
    r = GetFileInformationByHandle(f1, &bi);
    say("API subst by handle: %d same serial %d size %lu", r, bi.dwVolumeSerialNumber == ser[0], bi.nFileSizeLow);
    /* the current directory on it */
    GetCurrentDirectoryA(sizeof home, home);
    CLR;
    r = SetCurrentDirectoryA("Q:\\SUB");
    e = err();
    n = GetCurrentDirectoryA(sizeof a, a);
    say("API subst cd: %d %s %lu [%s] %d", r, e, n, a, there("In the directory.text"));
    n = GetFullPathNameA("..\\..\\Z", sizeof a, a, &part);
    say("API subst cd full: %lu [%s]", n, a);
    r = SetCurrentDirectoryA("..");
    n = GetCurrentDirectoryA(sizeof a, a);
    say("API subst cd up: %d %lu [%s]", r, n, a);
    r = SetCurrentDirectoryA("..");
    n = GetCurrentDirectoryA(sizeof a, a);
    say("API subst cd up more: %d %lu [%s]", r, n, a);
    /* taken away with a file open and the current directory on it */
    step("remove in use", DDD_REMOVE_DEFINITION, "Q:", 0);
    say("API subst told remove:%s", last(1000));
    n = GetCurrentDirectoryA(sizeof a, a);
    say("API subst gone cd: %lu [%s]", n, a);
    CLR;
    r = ReadFile(f1, a, 3, &n, 0);
    say("API subst gone read: %d %lu %s", r, n, err());
    CloseHandle(f1);
    SetCurrentDirectoryA(home);
    CLR;
    n = GetFileAttributesA("Q:\\X.TXT");
    say("API subst gone attr: %lx %s", n, err());
    CLR;
    h = CreateFileA("Q:\\X.TXT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    say("API subst gone open: %d %s type %u drives %lx", h != INVALID_HANDLE_VALUE, err(), GetDriveTypeA("Q:\\"),
        GetLogicalDrives() >> 16);
    gone("Q:");
}

/* ------------------------------------------------------- odd arguments */
static void odd(void)
{
    static const struct { const char *what, *dev, *to; } t[] = {
        { "lower case", "q:", "c:\\apisub" },
        { "slash at the end", "Q:", "C:\\APISUB\\" },
        { "forward slashes", "Q:", "C:/APISUB/SUB" },
        { "root", "Q:", "C:\\" },
        { "drive alone", "Q:", "C:" },
        { "dots", "Q:", "C:\\APISUB\\SUB\\.." },
        { "relative", "Q:", "APISUB" },
        { "no drive", "Q:", "\\APISUB" },
        { "long name", "Q:", "C:\\APISUB\\A long directory" },
        { "long name short", "Q:", "C:\\APISUB\\ALONGD~1" },
        { "file", "Q:", "C:\\APISUB\\X.TXT" },
        { "missing", "Q:", "C:\\NOSUCH" },
        { "missing drive", "Q:", "X:\\" },
        { "floppy", "Q:", "A:\\" },
        { "itself", "Q:", "Q:\\" },
        { "nothing", "Q:", "" },
        { "null", "Q:", 0 },
        { "no colon", "Q", "C:\\APISUB" },
        { "device root", "Q:\\", "C:\\APISUB" },
        { "device empty", "", "C:\\APISUB" },
        { "Z", "Z:", "C:\\APISUB" },
        { "digit", "1:", "C:\\APISUB" },
        { "drive C", "C:", "C:\\APISUB" },
        { "drive A", "A:", "C:\\APISUB" },
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        if (t[i].to && t[i].to[0] == 'A' && there("A:\\")) {
            floppy();                       /* Windows 98's answer is for an empty drive */
            continue;
        }
        step(t[i].what, 0, t[i].dev, t[i].to);
        if (there("Q:\\"))
            say("API subst %s holds:%s", t[i].what, t[i].to && !t[i].to[3] ? " the root" : found("Q:\\*.*"));
        if (t[i].dev[0] != 'C' && t[i].dev[0])
            gone(t[i].dev);
    }
    def(DDD_REMOVE_DEFINITION, "C:", "C:\\APISUB");
    step("null device", 0, 0, "C:\\APISUB");
    /* a drive of a drive, and the first one gone */
    step("first", 0, "Q:", "C:\\APISUB");
    step("second", 0, "R:", "Q:\\SUB");
    step("first gone", DDD_REMOVE_DEFINITION, "Q:", 0);
    say("API subst second holds:%s", found("R:\\*.*"));
    gone("R:");
    /* twice: the older one below the newer? */
    step("one", 0, "Q:", "C:\\APISUB");
    step("two", 0, "Q:", "C:\\APISUB\\SUB");
    step("two removed", DDD_REMOVE_DEFINITION, "Q:", 0);
    step("one removed", DDD_REMOVE_DEFINITION, "Q:", 0);
    /* which definition a removal is for */
    def(0, "Q:", "C:\\APISUB");
    step("remove exact other", DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, "Q:", "C:\\APISUB\\SUB");
    step("remove exact part", DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, "Q:", "C:\\API");
    step("remove part", DDD_REMOVE_DEFINITION, "Q:", "C:\\API");
    gone("Q:");
    def(0, "Q:", "C:\\APISUB");
    step("remove other", DDD_REMOVE_DEFINITION, "Q:", "D:\\OTHER");
    gone("Q:");
    def(0, "Q:", "C:\\APISUB");
    step("remove exact", DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, "Q:", "C:\\APISUB");
    gone("Q:");
    def(0, "Q:", "C:\\APISUB");
    step("exact alone", DDD_EXACT_MATCH_ON_REMOVE, "Q:", "C:\\APISUB\\SUB");
    gone("Q:");
    step("remove no drive", DDD_REMOVE_DEFINITION, "NOSUCH", 0);
    step("remove null", DDD_REMOVE_DEFINITION, 0, 0);
    told(1000);
    last(1000);
    step("quiet", 8, "Q:", "C:\\APISUB");           /* DDD_NO_BROADCAST_SYSTEM */
    say("API subst told quiet:%s", last(1000));
    step("quiet remove", DDD_REMOVE_DEFINITION | 8, "Q:", 0);
    say("API subst told quiet remove:%s", last(1000));
    /* the directory goes away under the drive */
    CreateDirectoryA("C:\\APIGONE", 0);
    def(0, "Q:", "C:\\APIGONE");
    CLR;
    BOOL r = RemoveDirectoryA("C:\\APIGONE");
    say("API subst directory deleted: %d %s", r, err());
    CLR;
    DWORD n = GetFileAttributesA("Q:\\");
    say("API subst on nothing: %lx %s type %u", n, err(), GetDriveTypeA("Q:\\"));
    CLR;
    HANDLE h = CreateFileA("Q:\\X", GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    say("API subst file on nothing: %d %s", h != INVALID_HANDLE_VALUE, err());
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    gone("Q:");
    RemoveDirectoryA("C:\\APIGONE");
}

void subst(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32");
    def = (void *)GetProcAddress(k, "DefineDosDeviceA");
    query = (void *)GetProcAddress(k, "QueryDosDeviceA");
    if (!def || !query) {
        say("API missing DefineDosDeviceA");
        return;
    }
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = ear;
    wc.hInstance = GetModuleHandleA(0);
    wc.lpszClassName = "ApiSubst";
    RegisterClassA(&wc);
    HWND w = CreateWindowA("ApiSubst", "", WS_POPUP, 0, 0, 1, 1, 0, 0, wc.hInstance, 0);
    /* win98rw without its shell: the thread that tells what DOS programs did */
    LPTHREAD_START_ROUTINE cp = (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(GetModuleHandleA("USER32"), "W98RW_CloseProgramThread");
    DWORD tid;
    if (cp && !FindWindowA("Shell_TrayWnd", 0))
        CloseHandle(CreateThread(0, 0, cp, 0, 0, &tid));
    CreateDirectoryA("C:\\APISUB", 0);
    CreateDirectoryA("C:\\APISUB\\SUB", 0);
    CreateDirectoryA("C:\\APISUB\\A long directory", 0);
    put("C:\\APISUB\\A long directory\\Here.text");
    used();
    odd();
    /* made here, seen by a DOS program */
    def(0, "Q:", "C:\\APISUB");
    dos("QQ");
    gone("Q:");
    def(0, "Q:", "C:\\");
    dos("CQ");
    gone("Q:");
    def(0, "Q:", "C:\\APISUB\\A long directory");
    dos("CQ");
    dos("KQ");
    def(0, "Z:", "C:\\APISUB");
    say("API subst type below: C: %u Z: %u %u %u", GetDriveTypeA("C:\\APISUB"), GetDriveTypeA("Z:\\"), GetDriveTypeA("Z:\\SUB\\"),
        GetDriveTypeA("C:\\NOSUCH"));
    gone("Z:");
    def(0, "Q:", "C:\\APISUB\\A long directory");
    /* removed there, seen here */
    dos("KQ");
    static char b[MAX_PATH];
    DWORD n = query("Q:", b, sizeof b);
    say("API subst removed by dos: %lu [%s] type %u drives %lx", n, b, GetDriveTypeA("Q:\\"), GetLogicalDrives() >> 16);
    say("API subst told by dos:%s", last(1500));
    gone("Q:");
    dos("CQ");
    /* made there, seen here */
    dos("MQ");
    say("API subst told by dos:%s", last(1500));
    b[0] = 0;
    n = query("Q:", b, sizeof b);
    say("API subst made by dos: %lu [%s] type %u find:%s", n, b, GetDriveTypeA("Q:\\"), found("Q:\\*.*"));
    step("remove dos's", DDD_REMOVE_DEFINITION, "Q:", 0);
    dos("CQ");
    dos("OQ");
    gone("Q:");
    command("Q: C\\APISUB\\SUB");
    command("Q: C:\\APISUB\\SUB");
    command("Q: C:\\APISUB");
    command("Q: /D");
    command("Q: /D");
    static const char *const files[] = { "X.TXT", "D.TXT", "A long name.text", "SUB\\In the directory.text", "A long directory\\Here.text" };
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
        wsprintfA(b, "C:\\APISUB\\%s", files[i]);
        DeleteFileA(b);
    }
    RemoveDirectoryA("C:\\APISUB\\SUB");
    RemoveDirectoryA("C:\\APISUB\\A long directory");
    RemoveDirectoryA("C:\\APISUB");
    DestroyWindow(w);
}
