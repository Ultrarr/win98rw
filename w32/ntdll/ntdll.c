/* NTDLL.DLL for win98rw. Windows 98 ships a small NTDLL.DLL so that
 * programs built for both Windows lines can load: the heap, string and
 * large-integer Rtl functions of the NT DDK, NtCreateFile, a timer, the
 * debugger calls and a few power calls (ntdll.def lists them). They are
 * written from the DDK's descriptions and work on KERNEL32's heaps, files
 * and code pages. Windows Installer's and the VC++ redistributable's
 * ADVPACK.DLL import RtlUnwind from here (forwarded to KERNEL32, as
 * NtCreateFile and RtlNtStatusToDosError are: w32/kernel32/nt.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"
#include <stdarg.h>

#pragma GCC diagnostic ignored "-Wunused-parameter"

typedef LONG NTSTATUS;
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000)
#endif
#define STATUS_BUFFER_OVERFLOW          ((NTSTATUS)0x80000005)
#define STATUS_NOT_IMPLEMENTED          ((NTSTATUS)0xC0000002)

typedef struct { USHORT Length, MaximumLength; char *Buffer; } ANSI_STRING;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING;

/* a function Windows 98 lists here for its own components (power
 * management, Plug and Play): said once in the log */
static NTSTATUS unsupported(const char *fn)
{
    dbgout("NTDLL: %s is not supported\r\n", fn);
    return STATUS_NOT_IMPLEMENTED;
}

/* ---- memory (ours; not in Windows 98's list, kept for older callers) ---- */

void WINAPI NtRtlZeroMemory(void *d, SIZE_T n) __asm__("_RtlZeroMemory@8");
void WINAPI NtRtlZeroMemory(void *d, SIZE_T n)
{
    memset(d, 0, n);
}
void WINAPI NtRtlFillMemory(void *d, SIZE_T n, BYTE v) __asm__("_RtlFillMemory@12");
void WINAPI NtRtlFillMemory(void *d, SIZE_T n, BYTE v)
{
    memset(d, v, n);
}
void WINAPI NtRtlMoveMemory(void *d, const void *s, SIZE_T n) __asm__("_RtlMoveMemory@12");
void WINAPI NtRtlMoveMemory(void *d, const void *s, SIZE_T n)
{
    memmove(d, s, n);
}

/* ---- the debugger ---- */

void WINAPI DbgBreakPoint(void)
{
    __asm__ volatile("int3");
}

ULONG __cdecl DbgPrint(const char *fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf_(b, sizeof b, fmt, a);
    va_end(a);
    OutputDebugStringA(b);
    return STATUS_SUCCESS;
}

/* no debugger answers: an empty reply */
ULONG WINAPI DbgPrompt(const char *prompt, char *reply, ULONG len)
{
    if (prompt)
        OutputDebugStringA(prompt);
    if (reply && len)
        reply[0] = 0;
    return 0;
}

/* ---- threads, time ---- */

void *WINAPI NtNtCurrentTeb(void) __asm__("_NtCurrentTeb@0");
void *WINAPI NtNtCurrentTeb(void)
{
    void *t;
    __asm__("movl %%fs:0x18, %0" : "=r"(t));
    return t;
}

NTSTATUS WINAPI NtQueryPerformanceCounter(LARGE_INTEGER *counter, LARGE_INTEGER *freq)
{
    if (!counter)
        return STATUS_INVALID_PARAMETER;
    QueryPerformanceCounter(counter);
    if (freq)
        QueryPerformanceFrequency(freq);
    return STATUS_SUCCESS;
}

/* ---- heaps: KERNEL32's ---- */

void *WINAPI RtlAllocateHeap(HANDLE heap, ULONG flags, SIZE_T size)
{
    return HeapAlloc(heap, flags, size);
}
BOOLEAN WINAPI RtlFreeHeap(HANDLE heap, ULONG flags, void *p)
{
    return HeapFree(heap, flags, p) != 0;
}
void *WINAPI RtlReAllocateHeap(HANDLE heap, ULONG flags, void *p, SIZE_T size)
{
    return HeapReAlloc(heap, flags, p, size);
}
SIZE_T WINAPI RtlSizeHeap(HANDLE heap, ULONG flags, const void *p)
{
    return HeapSize(heap, flags, p);
}
BOOLEAN WINAPI RtlValidateHeap(HANDLE heap, ULONG flags, const void *p)
{
    return HeapValidate(heap, flags, p) != 0;
}
/* a heap of its own; with base given the caller's memory is not used (a
 * heap in memory the caller owns is not offered: NULL) */
HANDLE WINAPI RtlCreateHeap(ULONG flags, void *base, SIZE_T reserve, SIZE_T commit, void *lock, void *params)
{
    if (base)
        return NULL;
    return HeapCreate(flags & (HEAP_NO_SERIALIZE | HEAP_GENERATE_EXCEPTIONS), commit, reserve);
}
/* NULL when the heap is gone, the heap itself when it is not */
HANDLE WINAPI RtlDestroyHeap(HANDLE heap)
{
    return HeapDestroy(heap) ? NULL : heap;
}
/* the Ex forms of Windows 9x take the same arguments */
void *WINAPI RtlExAllocateHeap(HANDLE heap, ULONG flags, SIZE_T size) { return HeapAlloc(heap, flags, size); }
BOOLEAN WINAPI RtlExFreeHeap(HANDLE heap, ULONG flags, void *p) { return HeapFree(heap, flags, p) != 0; }
void *WINAPI RtlExReAllocateHeap(HANDLE heap, ULONG flags, void *p, SIZE_T size) { return HeapReAlloc(heap, flags, p, size); }
SIZE_T WINAPI RtlExSizeHeap(HANDLE heap, ULONG flags, const void *p) { return HeapSize(heap, flags, p); }
/* heaps grow by themselves: there is nothing to grow by hand */
SIZE_T WINAPI RtlGrowHeap(HANDLE heap, ULONG flags, SIZE_T size)
{
    unsupported("RtlGrowHeap");
    return 0;
}
/* no value is kept with a block */
BOOLEAN WINAPI RtlGetHandleValueHeap(HANDLE heap, ULONG flags, void *p, void **value)
{
    unsupported("RtlGetHandleValueHeap");
    return FALSE;
}
BOOLEAN WINAPI RtlSetHandleValueHeap(HANDLE heap, ULONG flags, void *p, void *value)
{
    unsupported("RtlSetHandleValueHeap");
    return FALSE;
}

/* ---- the image header ---- */

IMAGE_NT_HEADERS *WINAPI RtlImageNtHeader(HMODULE m)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)m;
    if (!m || IsBadReadPtr(dos, sizeof *dos) || dos->e_magic != IMAGE_DOS_SIGNATURE)
        return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((BYTE *)m + dos->e_lfanew);
    if (IsBadReadPtr(nt, sizeof nt->Signature) || nt->Signature != IMAGE_NT_SIGNATURE)
        return NULL;
    return nt;
}

/* ---- large integers ---- */

LONGLONG WINAPI RtlConvertLongToLargeInteger(LONG a) { return a; }
ULONGLONG WINAPI RtlConvertUlongToLargeInteger(ULONG a) { return a; }
LONGLONG WINAPI RtlEnlargedIntegerMultiply(LONG a, LONG b) { return (LONGLONG)a * b; }
ULONGLONG WINAPI RtlEnlargedUnsignedMultiply(ULONG a, ULONG b) { return (ULONGLONG)a * b; }
LONGLONG WINAPI RtlExtendedIntegerMultiply(LONGLONG a, LONG b) { return a * b; }
LONGLONG WINAPI RtlLargeIntegerAdd(LONGLONG a, LONGLONG b) { return a + b; }
LONGLONG WINAPI RtlLargeIntegerSubtract(LONGLONG a, LONGLONG b) { return a - b; }
LONGLONG WINAPI RtlLargeIntegerNegate(LONGLONG a) { return -a; }
LONGLONG WINAPI RtlLargeIntegerShiftLeft(LONGLONG a, CCHAR n) { return (LONGLONG)((ULONGLONG)a << (n & 63)); }
LONGLONG WINAPI RtlLargeIntegerShiftRight(LONGLONG a, CCHAR n) { return (LONGLONG)((ULONGLONG)a >> (n & 63)); }
LONGLONG WINAPI RtlLargeIntegerArithmeticShift(LONGLONG a, CCHAR n) { return a >> (n & 63); }

ULONG WINAPI RtlEnlargedUnsignedDivide(ULONGLONG a, ULONG b, ULONG *rem)
{
    if (!b)
        RaiseException(STATUS_INTEGER_DIVIDE_BY_ZERO, 0, 0, NULL);
    if (rem)
        *rem = (ULONG)(a % b);
    return (ULONG)(a / b);
}
LONGLONG WINAPI RtlExtendedLargeIntegerDivide(LONGLONG a, ULONG b, ULONG *rem)
{
    if (!b)
        RaiseException(STATUS_INTEGER_DIVIDE_BY_ZERO, 0, 0, NULL);
    /* the dividend is taken as unsigned, as the DDK's is */
    if (rem)
        *rem = (ULONG)((ULONGLONG)a % b);
    return (LONGLONG)((ULONGLONG)a / b);
}
LONGLONG WINAPI RtlLargeIntegerDivide(LONGLONG a, LONGLONG b, LONGLONG *rem)
{
    if (!b)
        RaiseException(STATUS_INTEGER_DIVIDE_BY_ZERO, 0, 0, NULL);
    if (rem)
        *rem = (LONGLONG)((ULONGLONG)a % (ULONGLONG)b);
    return (LONGLONG)((ULONGLONG)a / (ULONGLONG)b);
}
/* the high 64 bits of |a| * magic, shifted right by n; the sign of a */
LONGLONG WINAPI RtlExtendedMagicDivide(LONGLONG a, LONGLONG magic, CCHAR n)
{
    int neg = a < 0;
    ULONGLONG x = neg ? -(ULONGLONG)a : (ULONGLONG)a, m = (ULONGLONG)magic;
    ULONGLONG xl = (u32)x, xh = x >> 32, ml = (u32)m, mh = m >> 32;
    ULONGLONG ll = xl * ml, lh = xl * mh, hl = xh * ml, hh = xh * mh;
    ULONGLONG mid = (ll >> 32) + (u32)lh + (u32)hl;
    ULONGLONG hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    hi >>= (n & 63);
    return neg ? -(LONGLONG)hi : (LONGLONG)hi;
}

/* ---- strings in the ANSI code page ---- */

NTSTATUS WINAPI RtlMultiByteToUnicodeN(WCHAR *dst, ULONG dstbytes, ULONG *done, const char *src, ULONG srcbytes)
{
    ULONG n = srcbytes < dstbytes / 2 ? srcbytes : dstbytes / 2;
    int r = n ? MultiByteToWideChar(CP_ACP, 0, src, n, dst, n) : 0;
    if (done)
        *done = (ULONG)r * 2;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI RtlUnicodeToMultiByteN(char *dst, ULONG dstbytes, ULONG *done, const WCHAR *src, ULONG srcbytes)
{
    ULONG n = srcbytes / 2 < dstbytes ? srcbytes / 2 : dstbytes;
    int r = n ? WideCharToMultiByte(CP_ACP, 0, src, n, dst, n, NULL, NULL) : 0;
    if (done)
        *done = (ULONG)r;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI RtlAnsiStringToUnicodeString(UNICODE_STRING *u, const ANSI_STRING *a, BOOLEAN alloc)
{
    ULONG need = (a->Length + 1) * 2;
    if (need > 0xFFFF)
        return STATUS_INVALID_PARAMETER;
    if (alloc) {
        u->Buffer = HeapAlloc(GetProcessHeap(), 0, need);
        if (!u->Buffer)
            return STATUS_NO_MEMORY;
        u->MaximumLength = (USHORT)need;
    } else if (u->MaximumLength < need - 2) {
        return STATUS_BUFFER_OVERFLOW;
    }
    int n = a->Length ? MultiByteToWideChar(CP_ACP, 0, a->Buffer, a->Length, u->Buffer, a->Length) : 0;
    u->Length = (USHORT)(n * 2);
    if (u->MaximumLength > u->Length)
        u->Buffer[n] = 0;
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI RtlUnicodeStringToAnsiString(ANSI_STRING *a, const UNICODE_STRING *u, BOOLEAN alloc)
{
    ULONG chars = u->Length / 2;
    int need = chars ? WideCharToMultiByte(CP_ACP, 0, u->Buffer, chars, NULL, 0, NULL, NULL) : 0;
    NTSTATUS st = STATUS_SUCCESS;
    if (need + 1 > 0xFFFF)
        return STATUS_INVALID_PARAMETER;
    if (alloc) {
        a->Buffer = HeapAlloc(GetProcessHeap(), 0, need + 1);
        if (!a->Buffer)
            return STATUS_NO_MEMORY;
        a->MaximumLength = (USHORT)(need + 1);
    } else if (a->MaximumLength <= need) {
        /* as much as fits, and the caller is told */
        if (!a->MaximumLength)
            return STATUS_BUFFER_OVERFLOW;
        need = a->MaximumLength - 1;
        st = STATUS_BUFFER_OVERFLOW;
    }
    int n = chars ? WideCharToMultiByte(CP_ACP, 0, u->Buffer, chars, a->Buffer, need, NULL, NULL) : 0;
    if (st != STATUS_SUCCESS && !n)
        n = need;
    a->Length = (USHORT)n;
    a->Buffer[n] = 0;
    return st;
}

/* ---- power management and devices: Windows 98's own components ---- */

NTSTATUS WINAPI IoUnregisterDeviceInterface(UNICODE_STRING *link) { return unsupported("IoUnregisterDeviceInterface"); }
NTSTATUS WINAPI NtGetDevnodeFromFileHandle(HANDLE h, void *devnode) { return unsupported("NtGetDevnodeFromFileHandle"); }
NTSTATUS WINAPI NtInitiatePowerAction(int action, int state, ULONG flags, BOOLEAN async) { return unsupported("NtInitiatePowerAction"); }
NTSTATUS WINAPI NtPowerInformation(int level, void *in, ULONG inlen, void *out, ULONG outlen) { return unsupported("NtPowerInformation"); }
NTSTATUS WINAPI NtRequestWakeupLatency(int latency) { return unsupported("NtRequestWakeupLatency"); }
NTSTATUS WINAPI NtSetSystemPowerState(int action, int state, ULONG flags) { return unsupported("NtSetSystemPowerState"); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
