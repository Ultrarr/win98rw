/* The 32 -> 16 thunks of Windows 95's KERNEL32 that thunked DLLs use
 * (SciTech WinDirect's WDIR32.DLL, thunk compiler output): QT_Thunk and
 * LoadLibrary16 / FreeLibrary16 / GetProcAddress16, exported by ordinal
 * only (35, 36, 37, w32/kernel32/kernel32.def). The 16-bit world is
 * W16HOST.DLL's (w16/), loaded into the process on first use.
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

struct w16regs { u32 eax, ebx, ecx, edx, esi, edi; u16 ds, es; };

static int (WINAPI *w16_init)(int);
static u16 (WINAPI *w16_load)(const char *);
static u32 (WINAPI *w16_proc)(u16, const char *);
static u32 (WINAPI *w16_callproc)(u32, const u16 *, int, struct w16regs *);
static int w16_state;           /* 0 not tried, 1 ready, -1 none */

static int w16(void)
{
    if (w16_state)
        return w16_state > 0;
    w16_state = -1;
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        return 0;
    w16_init = (void *)GetProcAddress(h, "W16_Init");
    w16_load = (void *)GetProcAddress(h, "W16_LoadModule");
    w16_proc = (void *)GetProcAddress(h, "W16_GetProcAddress");
    w16_callproc = (void *)GetProcAddress(h, "W16_CallProc");
    if (!w16_init || !w16_load || !w16_proc || !w16_callproc)
        return 0;
    char t[4];
    if (w16_init(GetEnvironmentVariableA("W98RW_W16TRACE", t, sizeof t) > 0))
        return 0;
    w16_state = 1;
    return 1;
}

/* a 16-bit DLL: its instance handle, or an error code below 32 */
EXPORT HINSTANCE WINAPI LoadLibrary16(LPCSTR name)
{
    if (!name || !w16())
        return (HINSTANCE)2;
    u16 h = w16_load(name);
    dbg("k32: LoadLibrary16 %s: %x\n", name, h);
    return (HINSTANCE)(u32)(h ? h : 2);
}

/* nothing is unloaded from the 16-bit world (our choice) */
EXPORT VOID WINAPI FreeLibrary16(HINSTANCE h) { (void)h; }

/* a 16:16 address; the name may be an ordinal */
EXPORT DWORD WINAPI GetProcAddress16(HINSTANCE h, LPCSTR name)
{
    if (!w16() || (u32)h < 32)
        return 0;
    return w16_proc((u16)(u32)h, name);
}

/* QT_Thunk's body: ra points at the caller's return address; the
 * arguments for the 16-bit routine are the bytes above it up to the
 * caller's EBP - 40h (the caller keeps 40h bytes of locals there) */
#define QT_MAXARGS 0x200
u32 qt_call(u32 ra, u32 ebp, u32 target);
u32 qt_call(u32 ra, u32 ebp, u32 target)
{
    if (!w16()) {
        dbg("k32: QT_Thunk to %x without W16HOST\n", target);
        return 0;
    }
    u32 from = ra + 4, to = ebp - 0x40;
    u32 n = to > from ? (to - from) / 2 : 0;
    if (n > QT_MAXARGS / 2)
        n = QT_MAXARGS / 2;
    u16 args[QT_MAXARGS / 2];
    const u16 *w = (const u16 *)from;
    for (u32 i = 0; i < n; i++)         /* W16_CallProc: the first argument first */
        args[i] = w[n - 1 - i];
    struct w16regs r;
    memset(&r, 0, sizeof r);
    return w16_callproc(target, args, (int)n, &r);
}

/* EDX = the 16:16 routine; returns DX:AX in EAX, and DX in EDX */
__asm__(".globl _QT_Thunk\n"
        "_QT_Thunk:\n"
        "    pushl %edx\n"
        "    pushl %ebp\n"
        "    leal 8(%esp), %eax\n"
        "    pushl %eax\n"
        "    call _qt_call\n"
        "    addl $12, %esp\n"
        "    movl %eax, %edx\n"
        "    shrl $16, %edx\n"
        "    ret\n");

/* Flat thunks (thunk compiler output with a 16-bit partner DLL that calls
 * ThunkConnect16) are not supported yet: the DLL's start fails, as it
 * does in Windows when the 16-bit half is missing, and the program can
 * report that instead of crashing in a missing import. */
EXPORT BOOL WINAPI ThunkConnect32(void *td, LPSTR table16, LPSTR name16, LPSTR name32,
                                  HINSTANCE h32, DWORD reason)
{
    (void)td; (void)table16; (void)h32;
    if (reason == DLL_PROCESS_ATTACH)
        note("k32: %s: flat thunk to %s is not supported\n", name32 ? name32 : "?", name16 ? name16 : "?");
    return reason != DLL_PROCESS_ATTACH;
}
