/* KERNEL32.DLL for win98rw: small calls that have no subject file of
 * their own: MulDiv, the wide-character calls (the few that work and the
 * ones that fail as Windows 98's do), FormatMessageA, the speaker, the
 * computer name, the power status, a few process and handle calls of
 * Windows 9x and the lstr names without a suffix. All are built on the
 * documented calls of the other files, as the SDK describes them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

/* a * b / c rounded to the nearest integer (halves away from zero);
 * -1 when c is 0 or the result does not fit, as documented */
EXPORT int WINAPI MulDiv(int a, int b, int c)
{
    if (!c)
        return -1;
    s64 p = (s64)a * b;
    int neg = (p < 0) != (c < 0);
    u64 up = (u64)(p < 0 ? -p : p), uc = (u64)(c < 0 ? -(s64)c : c);
    u64 q = (up + uc / 2) / uc;
    if (q > 0x7FFFFFFFull + (u64)neg)
        return -1;
    return neg ? -(int)(s64)q : (int)q;
}

/* -------------------------------------------------------- processes */

EXPORT UINT WINAPI SetHandleCount(UINT n) { return n; }

EXPORT BOOL WINAPI GetProcessAffinityMask(HANDLE p, PDWORD_PTR proc, PDWORD_PTR sys)
{
    if (proc)
        *proc = 1;
    if (sys)
        *sys = 1;
    return TRUE;
}

EXPORT LPWCH WINAPI GetEnvironmentStringsW(void)
{
    const char *e = GetEnvironmentStrings();
    u32 n = 0;
    while (e[n] || e[n + 1])
        n++;
    n += 2;
    WCHAR *w = alloc(n * sizeof(WCHAR));
    if (!w)
        return NULL;
    MultiByteToWideChar(CP_ACP, 0, e, (int)n, w, (int)n);
    return w;
}

EXPORT BOOL WINAPI FreeEnvironmentStringsW(LPWCH p)
{
    release(p);
    return TRUE;
}

/* win98rw: a tone on the PC speaker (the kernel's, vendor API 40Ah:
 * kernel/pcspk.c) for ms milliseconds (0FFFFFFFFh: until a tone of 0 Hz),
 * without waiting for it; FALSE while the speaker plays samples (WINMM's
 * speaker device). USER32's MessageBeep uses it. */
EXPORT BOOL WINAPI W98RW_SpeakerTone(DWORD hz, DWORD ms)
{
    u32 b = hz, c = ms;
    return k32_have_vendor() && k32_vcall(0x40A, &b, &c, NULL, NULL, NULL) == 0;
}

/* A tone for ms milliseconds; returns when it ends. Windows 98 itself
 * ignores the arguments; we play them, as the SDK describes Beep. */
EXPORT BOOL WINAPI Beep(DWORD hz, DWORD ms)
{
    if (hz < 37 || hz > 32767) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    int on = hz <= 20000 && W98RW_SpeakerTone(hz, 0xFFFFFFFFu);
    Sleep(ms);
    if (on)
        W98RW_SpeakerTone(0, 0);
    return TRUE;
}

/* the message in a box when USER32 is there, then the process ends */
EXPORT void WINAPI FatalAppExitA(UINT action, LPCSTR msg)
{
    (void)action;
    struct module *u = mod_by_name("USER32.DLL");
    u32 fn = u ? pe_export(u, "MessageBoxA", 0) : 0;
    note("k32: FatalAppExit: %s\n", msg ? msg : "");
    if (fn)
        ((int (WINAPI *)(HWND, LPCSTR, LPCSTR, UINT))fn)(NULL, msg ? msg : "", "Error",
                                                         MB_OK | MB_ICONSTOP | MB_SYSTEMMODAL);
    ExitProcess(0xFFFFFFFFu);
}

EXPORT HMODULE WINAPI LoadLibraryW(LPCWSTR name)
{
    char a[MAX_PATH];
    if (!name || !WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    return LoadLibraryA(a);
}

EXPORT DWORD WINAPI GetProcessVersion(DWORD pid) { (void)pid; return 0x00040000; }

/* x86 keeps its instruction cache coherent: nothing to flush (ATL.DLL
 * calls it after writing its window procedure thunks) */
EXPORT BOOL WINAPI FlushInstructionCache(HANDLE p, LPCVOID a, SIZE_T n)
{
    (void)p; (void)a; (void)n;
    return TRUE;
}
EXPORT int WINAPI lstrlenW(LPCWSTR s)
{
    int n = 0;
    if (s)
        while (s[n])
            n++;
    return n;
}
EXPORT BOOL WINAPI IsBadStringPtrW(LPCWSTR p, UINT_PTR n) { return !p && n; }
/* FormatMessageA: from a string (FORMAT_MESSAGE_FROM_STRING), or a plain
 * "Error N" for system codes (there is no message table). Inserts %1 to
 * %99, each optionally %n!printf format! with s, d, i, u, x, X, c; %0
 * ends without a line break, %n %r %t %% %. %! are the escapes. */
static void fm_put(char **o, char *end, char c) { if (*o < end) *(*o)++ = c; }

static void fm_num(char **o, char *end, u32 v, int sgn, int base, int upper)
{
    char t[12];
    int k = 0;
    if (sgn && (int)v < 0) {
        fm_put(o, end, '-');
        v = (u32)(-(int)v);
    }
    do {
        u32 d = v % (u32)base;
        t[k++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
    } while ((v /= (u32)base));
    while (k)
        fm_put(o, end, t[--k]);
}

EXPORT DWORD WINAPI FormatMessageA(DWORD flags, LPCVOID src, DWORD id, DWORD lang, LPSTR buf, DWORD n,
                                   va_list *args)
{
    (void)lang;
    char sys[40];
    const char *f;
    if (flags & FORMAT_MESSAGE_FROM_STRING)
        f = src;
    else if (flags & FORMAT_MESSAGE_FROM_SYSTEM) {
        char *o = sys;
        lstrcpynA(sys, "Error ", sizeof sys);
        o += 6;
        fm_num(&o, sys + sizeof sys - 3, id, 0, 10, 0);
        *o++ = '\r';
        *o++ = '\n';
        *o = 0;
        f = sys;
    } else {
        SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return 0;
    }
    u32 cap = (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) ? 4096 : n;
    char *out = (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) ? LocalAlloc(LMEM_FIXED, cap) : buf;
    if (!out || !cap) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    char *o = out, *end = out + cap - 1;
    int ignore = (flags & FORMAT_MESSAGE_IGNORE_INSERTS) || !args;
    for (const char *p = f; *p; p++) {
        if (*p != '%') {
            fm_put(&o, end, *p);
            continue;
        }
        p++;
        if (*p >= '1' && *p <= '9') {
            int k = *p - '0';
            const char *start = p - 1;
            if (p[1] >= '0' && p[1] <= '9')
                k = k * 10 + (*++p - '0');
            char conv = 's';
            const char *fend = p;
            if (p[1] == '!') {
                const char *q = p + 2;
                while (*q && *q != '!')
                    q++;
                if (*q == '!') {
                    conv = q[-1];
                    fend = q;
                }
            }
            if (ignore) {
                for (const char *q = start; q <= fend; q++)
                    fm_put(&o, end, *q);
                p = fend;
                continue;
            }
            p = fend;
            DWORD_PTR v = (flags & FORMAT_MESSAGE_ARGUMENT_ARRAY) ? ((DWORD_PTR *)args)[k - 1]
                                                                 : ((DWORD_PTR *)*args)[k - 1];
            switch (conv) {
            case 'd': case 'i': fm_num(&o, end, (u32)v, 1, 10, 0); break;
            case 'u': fm_num(&o, end, (u32)v, 0, 10, 0); break;
            case 'x': fm_num(&o, end, (u32)v, 0, 16, 0); break;
            case 'X': fm_num(&o, end, (u32)v, 0, 16, 1); break;
            case 'c': fm_put(&o, end, (char)v); break;
            default:
                for (const char *s = v ? (const char *)v : "(null)"; *s; s++)
                    fm_put(&o, end, *s);
            }
            continue;
        }
        switch (*p) {
        case '0': goto done;
        case 'n': fm_put(&o, end, '\r'); fm_put(&o, end, '\n'); break;
        case 'r': fm_put(&o, end, '\r'); break;
        case 't': fm_put(&o, end, '\t'); break;
        case 0: p--; break;
        default: fm_put(&o, end, *p); break;
        }
    }
done:
    *o = 0;
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER)
        *(char **)buf = out;
    return (DWORD)(o - out);
}

/* ------------------------------------- what Microsoft's MSVCRT imports */

/* Windows 98 has these wide-character calls only as stubs that fail;
 * programs (and the Visual C++ runtime) then use the ANSI ones */
#define W_STUB(ret, name, args) \
    EXPORT ret WINAPI name args { SETERR(ERROR_CALL_NOT_IMPLEMENTED); return 0; }
W_STUB(DWORD, GetModuleFileNameW, (HMODULE m, LPWSTR b, DWORD n))
W_STUB(HANDLE, FindFirstFileW, (LPCWSTR p, LPWIN32_FIND_DATAW d))
W_STUB(LPWSTR, GetCommandLineW, (void))
W_STUB(BOOL, SetEnvironmentVariableW, (LPCWSTR n, LPCWSTR v))
W_STUB(BOOL, SetCurrentDirectoryW, (LPCWSTR p))
W_STUB(DWORD, GetCurrentDirectoryW, (DWORD n, LPWSTR b))
W_STUB(BOOL, SetFileAttributesW, (LPCWSTR p, DWORD a))
W_STUB(DWORD, GetFullPathNameW, (LPCWSTR p, DWORD n, LPWSTR b, LPWSTR *f))
W_STUB(BOOL, CreateDirectoryW, (LPCWSTR p, LPSECURITY_ATTRIBUTES s))
W_STUB(BOOL, DeleteFileW, (LPCWSTR p))
W_STUB(BOOL, MoveFileW, (LPCWSTR a, LPCWSTR b))
W_STUB(BOOL, RemoveDirectoryW, (LPCWSTR p))
W_STUB(BOOL, CreateProcessW, (LPCWSTR a, LPWSTR c, LPSECURITY_ATTRIBUTES p, LPSECURITY_ATTRIBUTES t, BOOL i,
                              DWORD f, LPVOID e, LPCWSTR d, LPSTARTUPINFOW s, LPPROCESS_INFORMATION pi))
W_STUB(BOOL, HeapWalk, (HANDLE h, LPPROCESS_HEAP_ENTRY e))
W_STUB(BOOL, CreatePipe, (PHANDLE r, PHANDLE w, LPSECURITY_ATTRIBUTES s, DWORD n))
W_STUB(BOOL, PeekNamedPipe, (HANDLE h, LPVOID b, DWORD n, LPDWORD rd, LPDWORD av, LPDWORD left))
W_STUB(DWORD, ExpandEnvironmentStringsW, (LPCWSTR s, LPWSTR d, DWORD n))
W_STUB(DWORD, GetEnvironmentVariableW, (LPCWSTR n, LPWSTR b, DWORD l))
W_STUB(HMODULE, LoadLibraryExW, (LPCWSTR n, HANDLE f, DWORD fl))
W_STUB(DWORD, FormatMessageW, (DWORD f, LPCVOID s, DWORD id, DWORD l, LPWSTR b, DWORD n, va_list *a))
W_STUB(BOOL, EnumResourceNamesW, (HMODULE m, LPCWSTR t, ENUMRESNAMEPROCW f, LONG_PTR p))
W_STUB(BOOL, EnumResourceLanguagesW, (HMODULE m, LPCWSTR t, LPCWSTR n, ENUMRESLANGPROCW f, LONG_PTR p))
W_STUB(UINT, GetSystemDirectoryW, (LPWSTR b, UINT n))
W_STUB(UINT, GetWindowsDirectoryW, (LPWSTR b, UINT n))
EXPORT VOID WINAPI OutputDebugStringW(LPCWSTR s) { (void)s; }

/* the DOS environment's COMPUTERNAME, or WIN98RW (there is no network) */
EXPORT BOOL WINAPI GetComputerNameA(LPSTR b, LPDWORD n)
{
    char v[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD k = GetEnvironmentVariableA("COMPUTERNAME", v, sizeof v);
    if (!k || k >= sizeof v)
        lstrcpyA(v, "WIN98RW"), k = 7;
    if (*n <= k) {
        *n = k + 1;
        SETERR(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }
    lstrcpyA(b, v);
    *n = k;
    return TRUE;
}

/* no APM driver yet: on mains, battery unknown */
EXPORT BOOL WINAPI GetSystemPowerStatus(LPSYSTEM_POWER_STATUS s)
{
    s->ACLineStatus = 1;
    s->BatteryFlag = 128;               /* no system battery */
    s->BatteryLifePercent = 255;
    s->BatteryLifeTime = s->BatteryFullLifeTime = (DWORD)-1;
    return TRUE;
}

EXPORT int WINAPI lstrcmpW(LPCWSTR a, LPCWSTR b)
{
    if (!a || !b)
        return !a ? (b ? -1 : 0) : 1;
    while (*a && *a == *b)
        a++, b++;
    return *a < *b ? -1 : *a > *b;
}

EXPORT LPWSTR WINAPI lstrcpynW(LPWSTR d, LPCWSTR s, int n)
{
    if (!d || !s || n <= 0)
        return d;
    int i = 0;
    for (; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}

/* --------------------------------------------- lstr without the suffix
 * Windows 95's KERNEL32 kept these names next to the A ones; programs
 * built with old import libraries still use them. */
#undef lstrlen
#undef lstrcpy
#undef lstrcpyn
#undef lstrcat
#undef lstrcmp
#undef lstrcmpi
EXPORT int WINAPI lstrlen(LPCSTR s) { return lstrlenA(s); }
EXPORT LPSTR WINAPI lstrcpy(LPSTR d, LPCSTR s) { return lstrcpyA(d, s); }
EXPORT LPSTR WINAPI lstrcpyn(LPSTR d, LPCSTR s, int n) { return lstrcpynA(d, s, n); }
EXPORT LPSTR WINAPI lstrcat(LPSTR d, LPCSTR s) { return lstrcatA(d, s); }
EXPORT int WINAPI lstrcmp(LPCSTR a, LPCSTR b) { return lstrcmpA(a, b); }
EXPORT int WINAPI lstrcmpi(LPCSTR a, LPCSTR b) { return lstrcmpiA(a, b); }

/* Windows 9x: makes a handle valid in every process. Our handles belong
 * to their process; the handle keeps working in its own (our choice). */
EXPORT HANDLE WINAPI ConvertToGlobalHandle(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return h;
}

/* Windows 9x: a "service" process is left out of the Close Program list
 * and lives on through a logoff. Recorded, the list is USER32's. */
EXPORT DWORD WINAPI RegisterServiceProcess(DWORD pid, DWORD type)
{
    if (type > 1) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    (void)pid;
    return 1;
}

EXPORT VOID WINAPI FreeLibraryAndExitThread(HMODULE m, DWORD code)
{
    FreeLibrary(m);
    ExitThread(code);
}
