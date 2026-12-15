/* KERNEL32.DLL for win98rw: small calls that have no subject file of
 * their own: MulDiv, the wide-character calls (the few that work and the
 * ones that fail as Windows 98's do), the speaker, the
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

/* ------------------------------------------------------------ power
 * From the APM BIOS through the kernel (kernel/apm.c, vendor 460h-463h,
 * docs/cleanroom/apm.md). Without APM: on mains, no battery. */

/* the APM connection's version (BCD, 0102h for 1.2), 0 without APM */
EXPORT DWORD WINAPI W98RW_ApmVersion(void)
{
    u32 b = 0;
    if (!k32_have_vendor() || k32_vcall(0x460, &b, NULL, NULL, NULL, NULL))
        return 0;
    return b & 0xFFFF;
}

EXPORT BOOL WINAPI GetSystemPowerStatus(LPSYSTEM_POWER_STATUS s)
{
    u32 v = W98RW_ApmVersion(), b = 0, c = 0;
    s->ACLineStatus = 1;
    s->BatteryFlag = 128;               /* no system battery */
    s->BatteryLifePercent = 255;
    s->SystemStatusFlag = 0;
    s->BatteryLifeTime = s->BatteryFullLifeTime = (DWORD)-1;
    if (!v || k32_vcall(0x461, &b, &c, NULL, NULL, NULL))
        return TRUE;
    u8 ac = (u8)b, st = (u8)(b >> 8), fl = (u8)(b >> 16), pc = (u8)(b >> 24);
    s->ACLineStatus = ac <= 1 ? ac : 255;   /* 2 (backup power) and FFh: unknown */
    if (v >= 0x0101 && fl != 0xFF)
        s->BatteryFlag = fl & 0x8F;         /* the same bits as the Win32 flags */
    else
        s->BatteryFlag = st == 0 ? 1 : st == 1 ? 2 : st == 2 ? 4 : st == 3 ? 8 : 255;
    s->BatteryLifePercent = v >= 0x0101 && pc <= 100 ? pc : 255;
    if (v >= 0x0101 && (c & 0xFFFF) != 0xFFFF)
        s->BatteryLifeTime = c & 0x8000 ? (c & 0x7FFF) * 60 : c & 0x7FFF;
    return TRUE;
}

/* suspend (TRUE) or standby (FALSE): USER32 asks the programs first
 * unless force, tells them, and has the machine sleep; returns when it
 * has woken. FALSE when a program said no or there is no APM. */
EXPORT BOOL WINAPI SetSystemPowerState(BOOL suspend, BOOL force)
{
    if (!W98RW_ApmVersion()) {
        SETERR(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    HMODULE u = GetModuleHandleA("USER32.DLL");
    BOOL (WINAPI *f)(BOOL, BOOL) = u ? (void *)GetProcAddress(u, "W98RW_PowerSleep") : NULL;
    if (f)
        return f(suspend, force);
    u32 b = suspend ? 2 : 1;
    if (k32_vcall(0x463, &b, NULL, NULL, NULL, NULL)) {
        SETERR(ERROR_GEN_FAILURE);
        return FALSE;
    }
    return TRUE;
}

/* Windows 98 keeps the machine from sleeping on its idle timer while a
 * thread says it is needed; win98rw has no idle timer (only the BIOS's
 * requests make it sleep), so the state is only kept and returned. */
EXPORT DWORD WINAPI SetThreadExecutionState(DWORD es)
{
    static DWORD state = 0x80000000u;   /* ES_CONTINUOUS */
    DWORD old = state;
    if (es & 0x80000000u)
        state = es;
    return old;
}

/* the machine woke by itself (a timer), not by the user: never here */
EXPORT BOOL WINAPI IsSystemResumeAutomatic(void) { return FALSE; }
EXPORT BOOL WINAPI RequestWakeupLatency(LATENCY_TIME latency) { (void)latency; return TRUE; }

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
