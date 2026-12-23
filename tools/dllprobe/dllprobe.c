/* DLLPROB.EXE - which file LoadLibrary, GetModuleHandle and a program's
 * imports take when several DLLs have the same name, on Windows 98 and
 * win98rw (docs/testing/win32.md, "DLLs of the same name").
 *
 * The probe makes C:\DLLPRB with copies of DLLPRBA.DLL and DLLPRBB.DLL
 * (next to it), each with a letter of its own, and runs itself there once
 * for each case. What a case wrote (C:\DLLPRB\OUT.TXT) goes to
 * C:\DLLPROB.LOG and to port E9h, the emulator's debug console. /T
 * compares it with dllref.h, what Windows 98 SE gives, and ends with
 * DLLPROB: PASS or FAIL. A number runs that case alone.
 * With -DSTATIC it is DLLPRBS.EXE, a program that imports DLLPRBC.DLL,
 * VERSION.DLL and DDRAW.DLL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define TOP "C:\\DLLPRB\\"
#undef OUT
#define OUT TOP "OUT.TXT"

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

static void say(const char *f, ...)
{
    static char b[1100];
    va_list a;
    va_start(a, f);
    wvsprintfA(b, f, a);
    va_end(a);
    lstrcatA(b, "\r\n");
    append(OUT, b);
}

static int starts(const char *s, const char *with)
{
    for (; *with; s++, with++)
        if ((*s | 0x20) != (*with | 0x20))
            return 0;
    return 1;
}

/* the DLL's mark, or '-': a system DLL */
static char who(HMODULE h)
{
    int (WINAPI *f)(void) = (void *)GetProcAddress(h, "Who");
    return f ? (char)f() : '-';
}

/* The Windows and the system folder, with a '\\' at the end. A test disk of
 * win98rw (make test-dlls) has KERNEL32 and the other DLLs in C:\\. */
static char win_dir[MAX_PATH], sys_dir[MAX_PATH];
static void folders(void)
{
    char *w = win_dir;
    GetSystemDirectoryA(sys_dir, sizeof sys_dir - 1);
    lstrcatA(sys_dir, "\\");
    int n = GetModuleFileNameA(GetModuleHandleA("KERNEL32.DLL"), w, sizeof win_dir);
    while (n && w[n - 1] != '\\')
        n--;
    w[n] = 0;
    if (starts(w, sys_dir)) {           /* Windows 98's own */
        GetWindowsDirectoryA(w, sizeof win_dir - 1);
        lstrcatA(w, "\\");
    }
}

/* the file of a module, without what differs between the two systems */
static const char *file_of(HMODULE h)
{
    static char b[2][300], out[2][300];
    static int k;
    char *p = b[k ^= 1];
    p[0] = 0;
    if (!win_dir[0])
        folders();
    if (!GetModuleFileNameA(h, p, 290))
        return "(none)";
    if (starts(p, TOP))
        return p + sizeof TOP - 1;
    if (starts(p, sys_dir) || starts(p, win_dir)) {
        char *e = p + lstrlenA(p);
        while (e > p && e[-1] != '\\')
            e--;
        lstrcpyA(out[k], who(h) == '-' ? "*" : starts(p, sys_dir) ? "C:\\WINDOWS\\SYSTEM\\" : "C:\\WINDOWS\\");
        lstrcatA(out[k], e);            /* '*': either folder */
        return out[k];
    }
    return p;
}

#ifdef STATIC
__declspec(dllimport) int WINAPI WhoC(void);
__declspec(dllimport) int WINAPI DirectDrawCreate(void *, void *, void *);

static void imported(const char *n)
{
    HMODULE h = GetModuleHandleA(n);
    say("import %s: %s %c", n, h ? file_of(h) : "(none)", h ? who(h) : ' ');
}

DWORD WINAPI start(void *arg)
{
    char b[64];
    void *dd = 0;
    (void)arg;
    imported("DLLPRBC");
    imported("VERSION.DLL");
    imported("DDRAW.DLL");
    int c = WhoC(), v = VerLanguageNameA(0x409, b, sizeof b), d = DirectDrawCreate(0, &dd, 0);
    say("calls: %c, VERSION %s, DDRAW %s", c, v == 'V' ? "beside" : "system", d == 'D' ? "beside" : "system");
    HMODULE h = GetModuleHandleA("DLLPRBC");
    int r[3];
    for (int i = 0; i < 3; i++)
        r[i] = FreeLibrary(h) != 0;
    say("freed: %d %d %d, still there %d", r[0], r[1], r[2], GetModuleHandleA("DLLPRBC") == h);
    ExitProcess(0);
    return 0;
}
#else
#include "dllref.h"

static int testing, bad;
static char cmd[MAX_PATH + 40];

static void note(const char *s)
{
    if (!testing)
        append("C:\\DLLPROB.LOG", s);
    for (; *s; s++)
        if (*s != '\r')
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

/* ----------------------------------------------------- the child: calls */

static HMODULE load(const char *n)
{
    SetLastError(0x5A5A);
    HMODULE h = LoadLibraryA(n);
    DWORD e = GetLastError();
    if (h)
        say("load %s: %s %c", n, file_of(h), who(h));
    else
        say("load %s: error %lu", n, e);
    return h;
}

static HMODULE load_ex(const char *n, DWORD flags)
{
    SetLastError(0x5A5A);
    HMODULE h = LoadLibraryExA(n, NULL, flags);
    DWORD e = GetLastError();
    if (h)
        say("loadex %s %lx: %s, low bits %lx", n, flags, file_of(h), (DWORD)h & 0xFFF);
    else
        say("loadex %s %lx: error %lu", n, flags, e);
    return h;
}

static HMODULE have(const char *n)
{
    SetLastError(0x5A5A);
    HMODULE h = GetModuleHandleA(n);
    DWORD e = GetLastError();
    if (h)
        say("have %s: %s %c", n, file_of(h), who(h));
    else
        say("have %s: no, error %ld", n, e == 0x5A5A ? -1 : (long)e);
    return h;
}

static void drop(const char *what, HMODULE h)
{
    BOOL r = FreeLibrary(h);
    say("free %s: %d", what, r != 0);
}

static void cd(const char *d)
{
    say("cd %s: %d", d, SetCurrentDirectoryA(d) != 0);
}

/* a copy of DLLPRBA.DLL or DLLPRBB.DLL with its mark */
static char self[MAX_PATH], dir_of_probe[MAX_PATH];
static void put(const char *to, char mark, char kind)
{
    static BYTE buf[32768];
    char p[MAX_PATH];
    DWORD n = 0;
    wsprintfA(p, "%sDLLPRB%c.DLL", dir_of_probe, kind);
    HANDLE f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ReadFile(f, buf, sizeof buf, &n, NULL);
    CloseHandle(f);
    for (DWORD i = 0; i + 6 < n; i++)
        if (buf[i] == 'M' && buf[i + 1] == 'A' && buf[i + 2] == 'R' && buf[i + 3] == 'K' && buf[i + 4] == '=')
            buf[i + 5] = (BYTE)mark;
    f = CreateFileA(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !n) {
        say("cannot write %s", to);
        return;
    }
    WriteFile(f, buf, n, &n, NULL);
    CloseHandle(f);
}

#define ONE TOP "ONE\\"
#define TWO TOP "TWO\\"

/* ----------------------------------------------------- the child: cases */

static void two_paths(void)
{
    HMODULE a = load(ONE "TDLL.DLL"), b = load(TWO "TDLL.DLL");
    say("same: %d", a == b);
    have("TDLL"); have("TDLL.DLL"); have("tdll.dll"); have("TDLL."); have("TDLL.EXE");
    have(ONE "TDLL.DLL"); have(TWO "TDLL.DLL"); have(TWO "TDLL"); have("c:\\dllprb\\two\\tdll.dll");
    have("C:/DLLPRB/TWO/TDLL.DLL"); have("TWO\\TDLL.DLL"); have(TOP "NONE\\TDLL.DLL");
    load("TDLL"); load("TDLL.DLL"); load(TWO "TDLL.DLL");
    drop("ONE", a);
    drop("ONE", a);
    drop("ONE", a);
    have("TDLL.DLL"); have(ONE "TDLL.DLL"); have(TWO "TDLL.DLL");
    load("TDLL.DLL");
}

static void two_reversed(void)
{
    HMODULE b = load(TWO "TDLL.DLL"), a = load(ONE "TDLL.DLL");
    have("TDLL");
    load("TDLL");
    drop("TWO", b);
    drop("TWO", b);
    drop("TWO", b);
    have("TDLL");
    drop("ONE", a);
    have("TDLL");
    have(ONE "TDLL.DLL");
}

static void relative(void)
{
    cd(TOP "ONE");
    HMODULE a = load("TDLL.DLL");
    load("..\\TWO\\TDLL.DLL");
    load(".\\TDLL.DLL");
    load("\\DLLPRB\\TWO\\TDLL.DLL");
    load("C:TDLL.DLL");
    load("C:/DLLPRB/TWO/TDLL.DLL");
    load("C:\\DLLPRB\\ONE\\..\\TWO\\TDLL.DLL");
    have("..\\TWO\\TDLL.DLL");
    have(".\\TDLL.DLL");
    drop("ONE", a);
    cd(TOP "TWO");
    load("TDLL.DLL");
    load(".\\TDLL.DLL");
    have("TDLL.DLL");
}

/* where a name without a path is found, best place first */
static void order(void)
{
    static char in_sys[MAX_PATH], in_win[MAX_PATH];
    static const char *const at[] = { TOP "SDLL.DLL", ONE "SDLL.DLL", in_sys, in_win, TWO "SDLL.DLL" };
    folders();
    CreateDirectoryA("C:\\WINDOWS", NULL);     /* a test disk has none */
    CreateDirectoryA("C:\\WINDOWS\\SYSTEM", NULL);
    lstrcatA(lstrcpyA(in_sys, sys_dir), "SDLL.DLL");
    lstrcatA(lstrcpyA(in_win, win_dir), "SDLL.DLL");
    SetEnvironmentVariableA("PATH", "C:\\DLLPRB\\TWO");
    cd(TOP "ONE");
    for (int i = 0; i < 5; i++)
        put(at[i], "AOSWT"[i], 'A');
    for (int i = 0; i < 6; i++) {
        HMODULE h = load("SDLL.DLL");
        if (!h)
            break;
        char w = who(h);
        FreeLibrary(h);
        for (int k = 0; k < 5; k++)
            if ("AOSWT"[k] == w)
                DeleteFileA(at[k]);
    }
    for (int k = 0; k < 5; k++)
        DeleteFileA(at[k]);
}

static void names(void)
{
    HMODULE h = load(ONE "TDLL");
    drop("it", h);
    load(ONE "TDLL.");
    load(ONE "NODOT");
    load(ONE "NODOT.");
    load(TOP "NONE\\TDLL.DLL");
    load(TOP "TWO\\NONE.DLL");
    load("NONE.DLL");
    load("");
    load(ONE);
    load(ONE "OTHER.DAT");
    have("OTHER"); have("OTHER.DAT"); have("OTHER.DLL");
    load(TOP "Long folder name\\Long library name.dll");
    have("Long library name.dll"); have("Long library name"); have("LONGLI~1.DLL");
    have(TOP "Long folder name\\Long library name.dll"); have(TOP "LONGFO~1\\LONGLI~1.DLL");
    load(TOP "LONGFO~1\\LONGLI~1.DLL");
    load("Long library name.dll");
}

/* full path, but the file is not there while the name is loaded */
static void missing_path(void)
{
    load(ONE "TDLL.DLL");
    load(TOP "NONE\\TDLL.DLL");
    load(TOP "TDLL.DLL");
    load("NONE\\TDLL.DLL");
    load("Z:\\TDLL.DLL");
}

/* EDLL imports DLLPRBC: beside it, beside the program, in both */
static void uses(const char *n, HMODULE h)
{
    int (WINAPI *f)(void) = h ? (void *)GetProcAddress(h, "Uses") : 0;
    say("%s uses %c", n, f ? f() : '?');
}
static void depends(void)
{
    uses("ONE", load(ONE "EDLL.DLL"));              /* DLLPRBC in ONE alone */
    cd(TOP "ONE");
    HMODULE h = load(ONE "EDLL.DLL");
    uses("ONE, current", h);
    have("DLLPRBC.DLL");
    drop("it", h);
    have("DLLPRBC.DLL");
    cd(TOP);
    put(TOP "DLLPRBC.DLL", 'P', 'A');
    h = load(ONE "EDLL.DLL");
    uses("ONE, beside the program", h);
    HMODULE c = load(ONE "DLLPRBC.DLL");
    have("DLLPRBC.DLL");
    drop("E", h);
    have("DLLPRBC.DLL");
    drop("C", c);
    have("DLLPRBC.DLL");
    c = load(ONE "DLLPRBC.DLL");                    /* loaded by a path first */
    h = load(TWO "EDLL.DLL");
    uses("TWO, ONE\\DLLPRBC loaded", h);
    drop("C", c);
    have("DLLPRBC.DLL");
    uses("TWO", h);
    DeleteFileA(TOP "DLLPRBC.DLL");
}
static void altered(void)
{
    HMODULE h = load_ex(ONE "EDLL.DLL", LOAD_WITH_ALTERED_SEARCH_PATH);
    if (h) {
        uses("ONE, altered", h);
        have("DLLPRBC.DLL");
        drop("it", h);
    }
    put(TOP "DLLPRBC.DLL", 'P', 'A');
    h = load_ex(ONE "EDLL.DLL", LOAD_WITH_ALTERED_SEARCH_PATH);
    uses("both, altered", h);
    DeleteFileA(TOP "DLLPRBC.DLL");
}

#define ABSENT "-- not on this disk: "
/* a system DLL's name beside the program. loaded: 1 the program has it
 * already, 2 a test disk may be without it */
static void beside(const char *n, char m, int loaded)
{
    char p[MAX_PATH], one[MAX_PATH], sys[MAX_PATH];
    wsprintfA(p, TOP "%s", n);
    wsprintfA(one, ONE "%s", n);
    GetSystemDirectoryA(sys, sizeof sys);
    lstrcatA(sys, "\\");
    lstrcatA(sys, n);
    if (loaded == 2 && GetFileAttributesA(sys) == INVALID_FILE_ATTRIBUTES) {
        say(ABSENT "%s", n);
        return;
    }
    say("-- %s", n);
    put(p, m, 'A');
    put(one, '1', 'A');
    HMODULE h = loaded == 1 ? have(n) : load(n);
    load(p);
    load(one);
    have(n);
    have(one);
    /* the paths of the two systems differ: only what they give */
    HMODULE s = LoadLibraryA(sys);
    say("system path: %s %c, same as the first %d", s ? file_of(s) : "(none)", s ? who(s) : ' ', s == h);
    have(n);
}
static void run(const char *cmd, const char *dir);
static const struct { const char *name; char mark; int loaded; } names_of[] = {
    { "VERSION.DLL", 'V', 0 }, { "DDRAW.DLL", 'D', 0 }, { "DSOUND.DLL", 'S', 0 }, { "DINPUT.DLL", 'I', 0 },
    { "WINMM.DLL", 'M', 0 }, { "MSVCRT.DLL", 'C', 0 }, { "COMCTL32.DLL", 'c', 0 }, { "COMDLG32.DLL", 'd', 0 },
    { "SHELL32.DLL", 's', 0 }, { "OLE32.DLL", 'o', 0 }, { "ADVAPI32.DLL", 'a', 0 }, { "WSOCK32.DLL", 'w', 0 },
    { "LZ32.DLL", 'l', 0 }, { "OLEAUT32.DLL", 'u', 0 }, { "MSVFW32.DLL", 'f', 2 }, { "AVIFIL32.DLL", 'v', 2 },
    { "MSACM32.DLL", 'm', 2 }, { "MPR.DLL", 'p', 0 }, { "D3DIM.DLL", '3', 0 }, { "SETUPAPI.DLL", 't', 0 },
    { "KERNEL32.DLL", 'K', 1 }, { "USER32.DLL", 'U', 1 }, { "GDI32.DLL", 'G', 1 },
};
#define NAMES (int)(sizeof names_of / sizeof names_of[0])
static void system_names(void)              /* each in a process of its own (/c50 on) */
{
    for (int i = 0; i < NAMES; i++) {
        char b[80], p[MAX_PATH];
        wsprintfA(b, TOP "DLLPROB.EXE /c%02d", 50 + i);
        run(b, TOP);
        wsprintfA(p, TOP "%s", names_of[i].name);
        DeleteFileA(p);
        wsprintfA(p, ONE "%s", names_of[i].name);
        DeleteFileA(p);
    }
}
/* the system's own first, by its name; then one beside the program */
static void system_first(void)
{
    static const char *const n[] = { "DDRAW.DLL", "VERSION.DLL", "WINMM.DLL" };
    for (int i = 0; i < 3; i++) {
        char p[MAX_PATH];
        load(n[i]);
        wsprintfA(p, ONE "%s", n[i]);
        put(p, 'X', 'A');
        HMODULE h = load(p);
        have(n[i]);
        load(n[i]);
        drop("it", h);
        have(p);
        DeleteFileA(p);
    }
}

/* a real copy of a system DLL in another folder */
static void system_copy(void)
{
    static const char *const n[] = { "VERSION.DLL", "DDRAW.DLL" };
    for (int i = 0; i < 2; i++) {
        char p[MAX_PATH];
        HMODULE s = load(n[i]);
        GetModuleFileNameA(s, p, sizeof p);
        char q[MAX_PATH];
        wsprintfA(q, ONE "%s", n[i]);
        say("copied %d", CopyFileA(p, q, FALSE) != 0);
        HMODULE h = load(q);
        say("same as the system's %d", h == s);
        FARPROC a = GetProcAddress(s, i ? "DirectDrawCreate" : "VerQueryValueA");
        FARPROC b = GetProcAddress(h, i ? "DirectDrawCreate" : "VerQueryValueA");
        say("found %d, another function %d", b != 0, a != b);
        drop("it", h);
        have(q);
        DeleteFileA(q);
    }
}

static void counts(void)
{
    HMODULE a = load(ONE "TDLL.DLL");
    load(ONE "tdll.dll");
    load("TDLL");
    drop("1", a); have("TDLL");
    drop("2", a); have("TDLL");
    drop("3", a); have("TDLL");
    SetLastError(0x5A5A);
    BOOL r = FreeLibrary(a);
    DWORD e = GetLastError();
    say("free again: %d error %lu", r != 0, e);
    a = load(ONE "TDLL.DLL");
    put(TOP "TDLL.DLL", 'P', 'A');
    load(TOP "TDLL.DLL");
    load("TDLL.DLL");
    DeleteFileA(TOP "TDLL.DLL");
}

static void flags(void)
{
    HMODULE h = load_ex(ONE "TDLL.DLL", LOAD_LIBRARY_AS_DATAFILE);
    have("TDLL.DLL");
    if (h)
        drop("data", h);
    h = load_ex(ONE "TDLL.DLL", DONT_RESOLVE_DLL_REFERENCES);
    have("TDLL.DLL");
    load(ONE "TDLL.DLL");
    if (h)
        drop("it", h);
    h = load_ex("TDLL.DLL", LOAD_LIBRARY_AS_DATAFILE);
    h = load_ex(TWO "TDLL.DLL", LOAD_LIBRARY_AS_DATAFILE);
    if (h)
        say("found by its handle: %d", GetProcAddress(h, "Who") != 0);
    h = load_ex(TOP "DLLPRBS.EXE", LOAD_LIBRARY_AS_DATAFILE);
    cd(TOP "ONE");
    h = load_ex(TOP "DLLPRBS.EXE", 0);
    have("DLLPRBS.EXE");
    have("DLLPRBS");
}

/* the program itself, and what it imports */
static void own(void)
{
    have("DLLPROB"); have("DLLPROB.EXE"); have(TOP "DLLPROB.EXE");
    HMODULE me = load(TOP "DLLPROB.EXE");
    say("itself: %d", me == GetModuleHandleA(NULL));
    me = load("DLLPROB.EXE");
    say("itself: %d", me == GetModuleHandleA(NULL));
    load("DLLPROB");
    have("USER32.DLL");
    drop("0", NULL);
    drop("wrong", (HMODULE)0x12340000);
    HMODULE v = load("VERSION.DLL");
    drop("VERSION", v);
    drop("VERSION", v);
    have("VERSION.DLL");
    v = load("VERSION.DLL");
    say("a function %d", GetProcAddress(v, "VerQueryValueA") != 0);
}

/* a DLL that only another process has loaded */
static void other_child(void)
{
    have("DDRAW.DLL"); have("VERSION.DLL"); have("COMDLG32.DLL"); have("TDLL.DLL");
    load("DDRAW.DLL"); load("VERSION.DLL"); load("COMDLG32.DLL"); load("TDLL.DLL");
}
static void other_process(void)
{
    load("DDRAW.DLL"); load("VERSION.DLL"); load("COMDLG32.DLL"); load(ONE "TDLL.DLL");
    say("-- the child");
    run(TOP "DLLPROB.EXE /c49", TOP);
    put(TOP "DDRAW.DLL", 'D', 'A');
    put(TOP "VERSION.DLL", 'V', 'A');
    put(TOP "COMDLG32.DLL", 'd', 'A');
    say("-- with DLLs of these names beside it");
    run(TOP "DLLPROB.EXE /c49", TOP);
}

/* DLLs the running one needs go with it, but not while another needs them */
static void chain(void)
{
    cd(TOP "ONE");
    HMODULE e = load(ONE "EDLL.DLL"), f = load(TWO "EDLL.DLL");
    HMODULE c = have("DLLPRBC.DLL");
    drop("E", e);
    uses("TWO", f);
    say("still %d", have("DLLPRBC.DLL") == c);
    drop("e", f);
    have("DLLPRBC.DLL");
    e = load("EDLL.DLL");
    f = load("DLLPRBC.DLL");
    drop("E", e);
    have("DLLPRBC.DLL");
    drop("C", f);
    have("DLLPRBC.DLL");
}

/* the list the registry keeps: not the same on every machine */
static void known(void)
{
    HKEY k;
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, HKEY *) = (void *)GetProcAddress(a, "RegOpenKeyExA");
    LONG (WINAPI *next)(HKEY, DWORD, LPSTR, DWORD *, DWORD *, DWORD *, BYTE *, DWORD *) =
        (void *)GetProcAddress(a, "RegEnumValueA");
    if (open(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\SessionManager\\KnownDLLs", 0, KEY_READ, &k)) {
        say("no KnownDLLs");
        return;
    }
    char n[80], v[80];
    DWORD nl = sizeof n, vl = sizeof v, t;
    for (DWORD i = 0; !next(k, i, n, &nl, 0, &t, (BYTE *)v, &vl); i++, nl = sizeof n, vl = sizeof v)
        say("known %s = %s", n, v);
}

static void run(const char *cmd, const char *dir)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    DWORD code = 0;
    char b[MAX_PATH];
    lstrcpyA(b, cmd);
    if (!CreateProcessA(NULL, b, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
        DWORD e = GetLastError();
        say("not started: error %lu", e);
        return;
    }
    if (WaitForSingleObject(pi.hProcess, 30000) == WAIT_TIMEOUT)
        say("no end");
    GetExitCodeProcess(pi.hProcess, &code);
    if (code)
        say("exit code %lx", code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

/* a program's imports, with DLLs of the same names loaded by this one */
static void imports(void)
{
    say("-- DLLPRBC in the current folder");
    run(TOP "DLLPRBS.EXE", TOP "ONE");
    put(TOP "DLLPRBC.DLL", 'P', 'A');
    say("-- and beside the program");
    run(TOP "DLLPRBS.EXE", TOP "ONE");
    LoadLibraryA("VERSION.DLL");
    LoadLibraryA("DDRAW.DLL");
    put(TOP "VERSION.DLL", 'V', 'A');
    put(TOP "DDRAW.DLL", 'D', 'A');
    say("-- VERSION and DDRAW beside the program too");
    run(TOP "DLLPRBS.EXE", TOP "ONE");
    run(TOP "DLLPRBS.EXE", TOP "TWO");
    DeleteFileA(TOP "VERSION.DLL");
    DeleteFileA(TOP "DDRAW.DLL");
    DeleteFileA(TOP "DLLPRBC.DLL");
}

static const struct { const char *name; void (*fn)(void); } cases[] = {
    { "two paths", two_paths }, { "two paths reversed", two_reversed }, { "relative paths", relative },
    { "search order", order }, { "names", names }, { "missing file", missing_path }, { "imports of a DLL", depends },
    { "altered search path", altered }, { "system names", system_names },
    { "system DLL first", system_first }, { "copy of a system DLL", system_copy }, { "counts", counts },
    { "flags", flags }, { "imports of a program", imports },
    { "the program itself", own }, { "another process", other_process }, { "needed DLLs", chain },
    { "INFO known DLLs", known },
};
#define NCASES (int)(sizeof cases / sizeof cases[0])

/* ---------------------------------------------------------- the parent */

static char text[32768];

static void read_out(void)
{
    HANDLE f = CreateFileA(OUT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0;
    text[0] = 0;
    if (f == INVALID_HANDLE_VALUE)
        return;
    ReadFile(f, text, sizeof text - 1, &n, NULL);
    CloseHandle(f);
    text[n] = 0;
}

/* line by line against what win98rw is to give (dllref.h): the lines of
 * Windows 98 SE, and those that differ from it on purpose */
static void compare(int c)
{
    const char *r = c < (int)(sizeof refs / sizeof refs[0]) ? refs[c] : "";
    if (!r)                             /* it depends on the machine */
        return;
    for (char *t = text; *t || *r;) {
        while (*r == '-') {
            while (*r++ != '\n')
                ;
        }
        if (starts(t, ABSENT)) {        /* on to the next name in both */
            for (int past = 0; *r && !(past && starts(r, " -- ")); past = 1)
                while (*r && *r++ != '\n')
                    ;
            while (*t && *t++ != '\n')
                ;
            continue;
        }
        char *e = t;
        const char *want = *r ? r + 1 : r;
        int n = 0;
        while (*e && *e != '\r')
            e++;
        while (want[n] && want[n] != '\n')
            n++;
        int more = *e != 0, i = 0;
        *e = 0;
        while (i < n && t[i] == want[i])
            i++;
        if (i < n || t[i]) {
            bad++;
            note("DLLPROB: differs: ");
            note(t);
            note("\r\n");
        }
        t = more ? e + 2 : e;
        r = want[n] ? want + n + 1 : want + n;
    }
}

DWORD WINAPI start(void *arg)
{
    const char *a = GetCommandLineA();
    int only = -1, child = -1;
    (void)arg;
    for (; *a; a++) {
        if (a[0] == ' ' && a[1] == '/' && (a[2] | 0x20) == 't')
            testing = 1;
        if (a[0] == ' ' && a[1] == '/' && (a[2] | 0x20) == 'c')
            child = (a[3] - '0') * 10 + a[4] - '0';
        if (a[0] == ' ' && a[1] >= '0' && a[1] <= '9')
            only = a[2] >= '0' && a[2] <= '9' ? (a[1] - '0') * 10 + a[2] - '0' : a[1] - '0';
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    GetModuleFileNameA(NULL, self, sizeof self);
    lstrcpyA(dir_of_probe, self);
    for (int i = lstrlenA(dir_of_probe); i && dir_of_probe[i - 1] != '\\'; i--)
        dir_of_probe[i - 1] = 0;
    if (child >= 0) {
        if (child == 49)
            other_child();
        else if (child >= 50 && child < 50 + NAMES)
            beside(names_of[child - 50].name, names_of[child - 50].mark, names_of[child - 50].loaded);
        else if (child < NCASES)
            cases[child].fn();
        ExitProcess(0);
    }
    CreateDirectoryA("C:\\DLLPRB", NULL);
    CreateDirectoryA("C:\\DLLPRB\\ONE", NULL);
    CreateDirectoryA("C:\\DLLPRB\\TWO", NULL);
    CreateDirectoryA("C:\\DLLPRB\\Long folder name", NULL);
    wsprintfA(cmd, "%sDLLPRBS.EXE", dir_of_probe);
    CopyFileA(cmd, TOP "DLLPRBS.EXE", FALSE);
    CopyFileA(self, TOP "DLLPROB.EXE", FALSE);
    put(ONE "TDLL.DLL", '1', 'A');
    put(TWO "TDLL.DLL", '2', 'A');
    put(ONE "NODOT", 'N', 'A');
    put(ONE "OTHER.DAT", 'O', 'A');
    put(TOP "Long folder name\\Long library name.dll", 'L', 'A');
    put(ONE "EDLL.DLL", 'E', 'B');
    put(TWO "EDLL.DLL", 'e', 'B');
    put(ONE "DLLPRBC.DLL", 'B', 'A');
    put(TOP "DLLPRBA.DLL", 'a', 'A');
    put(TOP "DLLPRBB.DLL", 'b', 'B');
    for (int i = 0; i < NCASES; i++) {
        if (only >= 0 && i != only)
            continue;
        DeleteFileA(OUT);
        wsprintfA(cmd, TOP "DLLPROB.EXE /c%02d", i);
        run(cmd, TOP);
        read_out();
        for (int k = 0; k < NAMES; k++) {   /* what the case could not delete while it was loaded */
            wsprintfA(cmd, TOP "%s", names_of[k].name);
            DeleteFileA(cmd);
            wsprintfA(cmd, ONE "%s", names_of[k].name);
            DeleteFileA(cmd);
        }
        DeleteFileA(TOP "DLLPRBC.DLL");
        DeleteFileA(TOP "TDLL.DLL");
        if (testing)
            compare(i);
        if (!testing) {
            char b[80];
            wsprintfA(b, "== %d %s\r\n", i, cases[i].name);
            note(b);
            note(text);
        }
    }
    static const char *const files[] = { "ONE\\TDLL.DLL", "TWO\\TDLL.DLL", "ONE\\NODOT", "ONE\\OTHER.DAT",
        "Long folder name\\Long library name.dll", "ONE\\EDLL.DLL", "TWO\\EDLL.DLL", "ONE\\DLLPRBC.DLL",
        "DLLPRBA.DLL", "DLLPRBB.DLL", "DLLPRBS.EXE", "DLLPROB.EXE", "OUT.TXT" };
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
        wsprintfA(cmd, TOP "%s", files[i]);
        DeleteFileA(cmd);
    }
    RemoveDirectoryA("C:\\DLLPRB\\ONE");
    RemoveDirectoryA("C:\\DLLPRB\\TWO");
    RemoveDirectoryA("C:\\DLLPRB\\Long folder name");
    RemoveDirectoryA("C:\\DLLPRB");
    note(testing ? bad ? "DLLPROB: FAIL\r\n" : "DLLPROB: PASS\r\n" : "DLLPROB: done\r\n");
    ExitProcess(bad != 0);
    return 0;
}
#endif
