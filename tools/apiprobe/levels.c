/* APIPROBE, group levels: what KERNEL32 exports by ordinal alone for the
 * 32-bit halves of display drivers (the Win16 lock, 93 to 98), and two
 * names no other group has: FatalExit, UTRegister.
 * GetProcAddress of Windows 98 gives no ordinals of KERNEL32: they are
 * read from its export table, as the loader does for a program.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static void *by_ordinal(unsigned n)
{
    const BYTE *m = (const BYTE *)GetModuleHandleA("KERNEL32");
    const IMAGE_NT_HEADERS *nt = (const void *)(m + ((const IMAGE_DOS_HEADER *)m)->e_lfanew);
    const IMAGE_EXPORT_DIRECTORY *e =
        (const void *)(m + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    DWORD i = n - e->Base, rva = i < e->NumberOfFunctions ? ((const DWORD *)(m + e->AddressOfFunctions))[i] : 0;
    const WORD *o = (const WORD *)(m + e->AddressOfNameOrdinals);
    for (DWORD k = 0; k < e->NumberOfNames; k++)
        if (o[k] == i) {
            say("API ordinal %u: has the name %s", n, (const char *)m + ((const DWORD *)(m + e->AddressOfNames))[k]);
            return 0;
        }
    return rva ? (void *)(m + rva) : 0;
}

static void *lock;
static void (WINAPI *enter)(void *), (WINAPI *leave)(void *), (WINAPI *confirm)(void *);
static DWORD (WINAPI *confirm16)(void);
static volatile LONG inside;

static DWORD WINAPI other(LPVOID x)
{
    (void)x;
    InterlockedExchange((LONG *)&inside, 1);
    enter(lock);
    InterlockedExchange((LONG *)&inside, 2);
    leave(lock);
    return 0;
}

static void held(const char *when)
{
    confirm(lock);                          /* gives nothing back */
    say("API level %s: held %lu", when, confirm16());
}

/* APIPROBE /FATAL: the child. FatalExit is a breakpoint where there is no
 * debugger; then the program is gone with its code */
static int caught_once;
static LONG WINAPI caught(EXCEPTION_POINTERS *e)
{
    const EXCEPTION_RECORD *r = e->ExceptionRecord;
    say("API FatalExit raises: %lx flags %lx with %lu", r->ExceptionCode, r->ExceptionFlags, r->NumberParameters);
    return caught_once++ ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_EXECUTION;
}

void fatal(void)
{
    SetUnhandledExceptionFilter(caught);
    void (WINAPI *f)(int) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32"), "FatalExit");
    if (f)
        f(5);
    ExitProcess(77);                        /* it came back */
}

void levels(const char *me)
{
    void (WINAPI *get)(void **) = by_ordinal(93);
    void (WINAPI *checknot)(void *) = by_ordinal(94);
    confirm = by_ordinal(95);
    confirm16 = by_ordinal(96);
    enter = by_ordinal(97);
    leave = by_ordinal(98);
    say("API level functions: %d%d%d%d%d%d", get != 0, checknot != 0, confirm != 0, confirm16 != 0, enter != 0, leave != 0);
    CLR;
    FARPROC p = GetProcAddress(GetModuleHandleA("KERNEL32"), MAKEINTRESOURCEA(97));
    say("API level by number: %d %s", p != 0, err());
    if (get && checknot && confirm && confirm16 && enter && leave) {
        DWORD tid;
        get(&lock);
        say("API level lock: %d", lock != 0);
        held("free");
        enter(lock);
        held("entered");
        enter(lock);
        held("twice");
        HWND w = GetDesktopWindow();        /* the system's own calls go on for the holder */
        say("API level holder: %d", IsWindow(w) != 0);
        HANDLE t = CreateThread(0, 0, other, 0, 0, &tid);
        Sleep(200);
        say("API level other thread has it: %d", inside == 2);
        leave(lock);
        held("left once");
        leave(lock);
        held("left");
        DWORD r = WaitForSingleObject(t, 5000);
        say("API level other thread has it after: %lu %d", r, inside == 2);
        CloseHandle(t);
        checknot(lock);
        say("API level not held: ok");
    }

    char line[MAX_PATH + 16];
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    wsprintfA(line, "\"%s\" /FATAL", me);
    if (CreateProcessA(0, line, 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        DWORD code = 0, r = WaitForSingleObject(pi.hProcess, 4000);
        GetExitCodeProcess(pi.hProcess, &code);
        say("API FatalExit: wait %lu code %lx", r, code);
        if (r)
            TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    BOOL (WINAPI *ut)(HMODULE, LPCSTR, LPCSTR, LPCSTR, void **, void *, void *) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32"), "UTRegister");
    void (WINAPI *un)(HMODULE) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32"), "UTUnRegister");
    if (ut && un) {
        void *q = (void *)1;
        CLR;
        BOOL r = ut(GetModuleHandleA(0), "KEYBOARD.DRV", 0, "GetKeyboardType", &q, 0, 0);
        const char *e = err();
        un(GetModuleHandleA(0));
        say("API UTRegister: %d %s %d", r, e, q == (void *)1);
    } else
        say("API missing UTRegister");
}
