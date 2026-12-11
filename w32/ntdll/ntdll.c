/* NTDLL.DLL for win98rw. Windows 98 ships a small NTDLL.DLL so that
 * programs built for both Windows lines can load: the heap, string and
 * large-integer Rtl functions of the NT DDK, NtCreateFile, a timer, the
 * debugger calls and a few power calls (ntdll.def lists them). They are
 * written from the DDK's descriptions and work on KERNEL32's heaps, files
 * and code pages. Windows Installer's and the VC++ redistributable's
 * ADVPACK.DLL import RtlUnwind from here (forwarded to KERNEL32).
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
#define STATUS_OBJECT_NAME_INVALID      ((NTSTATUS)0xC0000033)

typedef struct { USHORT Length, MaximumLength; char *Buffer; } ANSI_STRING;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING;
typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    void *SecurityDescriptor, *SecurityQualityOfService;
} OBJECT_ATTRIBUTES;
typedef struct { union { NTSTATUS Status; void *Pointer; }; ULONG_PTR Information; } IO_STATUS_BLOCK;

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

/* ---- files ---- */

/* the NT name of a file ("\??\C:\X", "\DosDevices\C:\X") as a Win32 path */
static const WCHAR *win32_name(const UNICODE_STRING *u, WCHAR *buf, unsigned n)
{
    unsigned len = u->Length / 2, i = 0;
    const WCHAR *s = u->Buffer;
    static const char *const prefixes[] = { "\\??\\", "\\DosDevices\\", "\\GLOBAL??\\" };
    for (unsigned p = 0; p < 3; p++) {
        const char *x = prefixes[p];
        unsigned k = 0;
        while (x[k] && k < len && (s[k] | (x[k] >= 'A' && x[k] <= 'Z' ? 0x20 : 0)) == (WCHAR)(x[k] | (x[k] >= 'A' && x[k] <= 'Z' ? 0x20 : 0)))
            k++;
        if (!x[k]) {
            s += k;
            len -= k;
            break;
        }
    }
    if (len + 1 > n)
        return NULL;
    for (; i < len; i++)
        buf[i] = s[i];
    buf[i] = 0;
    return buf;
}

/* NtCreateFile's disposition (FILE_SUPERSEDE .. FILE_OVERWRITE_IF) as
 * CreateFile's */
static const DWORD dispositions[6] = { CREATE_ALWAYS, OPEN_EXISTING, CREATE_NEW, OPEN_ALWAYS,
                                       TRUNCATE_EXISTING, CREATE_ALWAYS };

NTSTATUS WINAPI NtCreateFile(HANDLE *h, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, IO_STATUS_BLOCK *io,
                             LARGE_INTEGER *alloc, ULONG attrs, ULONG share, ULONG disposition,
                             ULONG options, void *ea, ULONG ealen)
{
    WCHAR name[MAX_PATH];
    if (!h || !oa || !oa->ObjectName || !io || disposition > 5)
        return STATUS_INVALID_PARAMETER;
    if (oa->RootDirectory || !win32_name(oa->ObjectName, name, MAX_PATH))
        return STATUS_OBJECT_NAME_INVALID;
    DWORD flags = attrs & 0x7FFF;
    if (options & 0x00000002)           /* FILE_WRITE_THROUGH */
        flags |= FILE_FLAG_WRITE_THROUGH;
    if (options & 0x00001000)           /* FILE_DELETE_ON_CLOSE */
        flags |= FILE_FLAG_DELETE_ON_CLOSE;
    if (options & 0x00004000)           /* FILE_OPEN_FOR_BACKUP_INTENT */
        flags |= FILE_FLAG_BACKUP_SEMANTICS;
    if (!(options & 0x00000030))        /* neither FILE_SYNCHRONOUS_IO_(NON)ALERT */
        flags |= FILE_FLAG_OVERLAPPED;
    HANDLE r = CreateFileW(name, access, share, NULL, dispositions[disposition], flags, NULL);
    if (r == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_CALL_NOT_IMPLEMENTED) {
            /* KERNEL32's wide names: through the ANSI code page */
            char a[MAX_PATH];
            if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
                return STATUS_OBJECT_NAME_INVALID;
            r = CreateFileA(a, access, share, NULL, dispositions[disposition], flags, NULL);
            e = GetLastError();
        }
        if (r == INVALID_HANDLE_VALUE) {
            io->Status = e == ERROR_FILE_NOT_FOUND ? (NTSTATUS)0xC0000034 :     /* OBJECT_NAME_NOT_FOUND */
                         e == ERROR_PATH_NOT_FOUND ? (NTSTATUS)0xC000003A :     /* OBJECT_PATH_NOT_FOUND */
                         e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS ? (NTSTATUS)0xC0000035 :
                         e == ERROR_SHARING_VIOLATION ? (NTSTATUS)0xC0000043 :
                         e == ERROR_ACCESS_DENIED ? (NTSTATUS)0xC0000022 : (NTSTATUS)0xC0000001;
            io->Information = 0;
            return io->Status;
        }
    }
    *h = r;
    io->Status = STATUS_SUCCESS;
    /* FILE_SUPERSEDED, FILE_OPENED, FILE_CREATED, FILE_OVERWRITTEN */
    io->Information = disposition == 0 ? 0 : disposition == 2 ? 2 :
                      disposition == 1 ? 1 : disposition == 4 ? 3 :
                      GetLastError() == ERROR_ALREADY_EXISTS ? (disposition == 3 ? 1 : 3) : 2;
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

/* ---- status codes ---- */

static const struct { NTSTATUS st; USHORT err; } st_map[] = {
    { (NTSTATUS)0x80000002, ERROR_NOACCESS },           /* DATATYPE_MISALIGNMENT */
    { (NTSTATUS)0x80000005, ERROR_MORE_DATA },          /* BUFFER_OVERFLOW */
    { (NTSTATUS)0x80000006, ERROR_NO_MORE_FILES },
    { (NTSTATUS)0x8000001A, ERROR_NO_MORE_ITEMS },      /* NO_MORE_ENTRIES */
    { (NTSTATUS)0xC0000001, ERROR_GEN_FAILURE },        /* UNSUCCESSFUL */
    { (NTSTATUS)0xC0000002, ERROR_INVALID_FUNCTION },   /* NOT_IMPLEMENTED */
    { (NTSTATUS)0xC0000003, ERROR_INVALID_PARAMETER },  /* INVALID_INFO_CLASS */
    { (NTSTATUS)0xC0000004, ERROR_BAD_LENGTH },         /* INFO_LENGTH_MISMATCH */
    { (NTSTATUS)0xC0000005, ERROR_NOACCESS },           /* ACCESS_VIOLATION */
    { (NTSTATUS)0xC0000008, ERROR_INVALID_HANDLE },
    { (NTSTATUS)0xC000000D, ERROR_INVALID_PARAMETER },
    { (NTSTATUS)0xC000000E, ERROR_FILE_NOT_FOUND },     /* NO_SUCH_DEVICE */
    { (NTSTATUS)0xC000000F, ERROR_FILE_NOT_FOUND },     /* NO_SUCH_FILE */
    { (NTSTATUS)0xC0000010, ERROR_INVALID_FUNCTION },   /* INVALID_DEVICE_REQUEST */
    { (NTSTATUS)0xC0000011, ERROR_HANDLE_EOF },         /* END_OF_FILE */
    { (NTSTATUS)0xC0000013, ERROR_NOT_READY },          /* NO_MEDIA_IN_DEVICE */
    { (NTSTATUS)0xC0000017, ERROR_NOT_ENOUGH_MEMORY },  /* NO_MEMORY */
    { (NTSTATUS)0xC000001C, ERROR_INVALID_FUNCTION },   /* INVALID_SYSTEM_SERVICE */
    { (NTSTATUS)0xC0000022, ERROR_ACCESS_DENIED },
    { (NTSTATUS)0xC0000023, ERROR_INSUFFICIENT_BUFFER },    /* BUFFER_TOO_SMALL */
    { (NTSTATUS)0xC0000024, ERROR_INVALID_HANDLE },     /* OBJECT_TYPE_MISMATCH */
    { (NTSTATUS)0xC0000033, ERROR_INVALID_NAME },       /* OBJECT_NAME_INVALID */
    { (NTSTATUS)0xC0000034, ERROR_FILE_NOT_FOUND },     /* OBJECT_NAME_NOT_FOUND */
    { (NTSTATUS)0xC0000035, ERROR_ALREADY_EXISTS },     /* OBJECT_NAME_COLLISION */
    { (NTSTATUS)0xC0000039, ERROR_BAD_PATHNAME },       /* OBJECT_PATH_INVALID */
    { (NTSTATUS)0xC000003A, ERROR_PATH_NOT_FOUND },     /* OBJECT_PATH_NOT_FOUND */
    { (NTSTATUS)0xC000003B, ERROR_BAD_PATHNAME },       /* OBJECT_PATH_SYNTAX_BAD */
    { (NTSTATUS)0xC0000043, ERROR_SHARING_VIOLATION },
    { (NTSTATUS)0xC0000054, ERROR_LOCK_VIOLATION },     /* FILE_LOCK_CONFLICT */
    { (NTSTATUS)0xC0000055, ERROR_LOCK_VIOLATION },     /* LOCK_NOT_GRANTED */
    { (NTSTATUS)0xC0000056, ERROR_ACCESS_DENIED },      /* DELETE_PENDING */
    { (NTSTATUS)0xC000007F, ERROR_DISK_FULL },
    { (NTSTATUS)0xC0000094, ERROR_INVALID_PARAMETER },  /* INTEGER_DIVIDE_BY_ZERO: no Win32 code */
    { (NTSTATUS)0xC000009A, ERROR_NO_SYSTEM_RESOURCES },    /* INSUFFICIENT_RESOURCES */
    { (NTSTATUS)0xC00000BA, ERROR_ACCESS_DENIED },      /* FILE_IS_A_DIRECTORY */
    { (NTSTATUS)0xC00000BB, ERROR_NOT_SUPPORTED },
    { (NTSTATUS)0xC0000101, ERROR_DIR_NOT_EMPTY },
    { (NTSTATUS)0xC0000103, ERROR_DIRECTORY },          /* NOT_A_DIRECTORY */
    { (NTSTATUS)0xC0000120, ERROR_OPERATION_ABORTED },  /* CANCELLED */
    { (NTSTATUS)0xC0000135, ERROR_MOD_NOT_FOUND },      /* DLL_NOT_FOUND */
    { (NTSTATUS)0xC0000139, ERROR_PROC_NOT_FOUND },     /* ENTRYPOINT_NOT_FOUND */
    { (NTSTATUS)0xC000013A, ERROR_CONTROL_C_EXIT },
};

ULONG WINAPI RtlNtStatusToDosError(NTSTATUS st)
{
    /* a Win32 error code in a status (FACILITY_WIN32) */
    if (((ULONG)st & 0xFFFF0000) == 0x80070000 || ((ULONG)st & 0xFFFF0000) == 0xC0070000)
        return (ULONG)st & 0xFFFF;
    if (st == STATUS_SUCCESS)
        return ERROR_SUCCESS;
    for (unsigned i = 0; i < sizeof st_map / sizeof st_map[0]; i++)
        if (st_map[i].st == st)
            return st_map[i].err;
    return ERROR_MR_MID_NOT_FOUND;      /* 317: no Win32 code for it */
}

/* ---- power management and devices: Windows 98's own components ---- */

NTSTATUS WINAPI IoUnregisterDeviceInterface(UNICODE_STRING *link) { return unsupported("IoUnregisterDeviceInterface"); }
NTSTATUS WINAPI NtGetDevnodeFromFileHandle(HANDLE h, void *devnode) { return unsupported("NtGetDevnodeFromFileHandle"); }
NTSTATUS WINAPI NtInitiatePowerAction(int action, int state, ULONG flags, BOOLEAN async) { return unsupported("NtInitiatePowerAction"); }
NTSTATUS WINAPI NtPowerInformation(int level, void *in, ULONG inlen, void *out, ULONG outlen) { return unsupported("NtPowerInformation"); }
NTSTATUS WINAPI NtRequestWakeupLatency(int latency) { return unsupported("NtRequestWakeupLatency"); }
NTSTATUS WINAPI NtSetSystemPowerState(int action, int state, ULONG flags) { return unsupported("NtSetSystemPowerState"); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
