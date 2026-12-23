/* KERNEL32.DLL for win98rw: the two calls of Windows NT's NTDLL that
 * Windows 98 keeps here, for its own NTDLL.DLL (w32/ntdll), which forwards
 * to them. Written from the DDK's descriptions; the error codes were
 * measured on Windows 98 SE (tools/apiprobe, group "process").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

typedef LONG NTSTATUS;
#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000)
#define STATUS_OBJECT_NAME_INVALID      ((NTSTATUS)0xC0000033)

typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING;
typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    void *SecurityDescriptor, *SecurityQualityOfService;
} OBJECT_ATTRIBUTES;
typedef struct { union { NTSTATUS Status; void *Pointer; }; ULONG_PTR Information; } IO_STATUS_BLOCK;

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

EXPORT NTSTATUS WINAPI K32_NtCreateFile(HANDLE *h, ACCESS_MASK access, OBJECT_ATTRIBUTES *oa, IO_STATUS_BLOCK *io,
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
    char ansi[MAX_PATH];
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, ansi, sizeof ansi, NULL, NULL))
        return STATUS_OBJECT_NAME_INVALID;
    HANDLE r = CreateFileA(ansi, access, share, NULL, dispositions[disposition], flags, NULL);
    if (r == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        io->Status = e == ERROR_FILE_NOT_FOUND ? (NTSTATUS)0xC0000034 :     /* OBJECT_NAME_NOT_FOUND */
                     e == ERROR_PATH_NOT_FOUND ? (NTSTATUS)0xC000003A :     /* OBJECT_PATH_NOT_FOUND */
                     e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS ? (NTSTATUS)0xC0000035 :
                     e == ERROR_SHARING_VIOLATION ? (NTSTATUS)0xC0000043 :
                     e == ERROR_ACCESS_DENIED ? (NTSTATUS)0xC0000022 : (NTSTATUS)0xC0000001;
        io->Information = 0;
        return io->Status;
    }
    *h = r;
    io->Status = STATUS_SUCCESS;
    /* FILE_SUPERSEDED, FILE_OPENED, FILE_CREATED, FILE_OVERWRITTEN */
    io->Information = disposition == 0 ? 0 : disposition == 2 ? 2 :
                      disposition == 1 ? 1 : disposition == 4 ? 3 :
                      GetLastError() == ERROR_ALREADY_EXISTS ? (disposition == 3 ? 1 : 3) : 2;
    return STATUS_SUCCESS;
}

static const struct { u32 st; u16 err; } st_map[] = {
    { 0x00000103, ERROR_IO_PENDING },               /* PENDING */
    { 0x80000002, ERROR_NOACCESS },          /* DATATYPE_MISALIGNMENT */
    { 0x80000005, ERROR_MORE_DATA },          /* BUFFER_OVERFLOW */
    { 0x80000006, ERROR_NO_MORE_FILES },
    { 0x8000001A, ERROR_NO_MORE_ITEMS },      /* NO_MORE_ENTRIES */
    { 0xC0000001, ERROR_GEN_FAILURE },        /* UNSUCCESSFUL */
    { 0xC0000002, ERROR_INVALID_FUNCTION },   /* NOT_IMPLEMENTED */
    { 0xC0000003, ERROR_INVALID_PARAMETER },  /* INVALID_INFO_CLASS */
    { 0xC0000004, ERROR_BAD_LENGTH },         /* INFO_LENGTH_MISMATCH */
    { 0xC0000005, ERROR_NOACCESS },          /* ACCESS_VIOLATION */
    { 0xC0000008, ERROR_INVALID_HANDLE },
    { 0xC000000D, ERROR_INVALID_PARAMETER },
    { 0xC000000E, ERROR_FILE_NOT_FOUND },     /* NO_SUCH_DEVICE */
    { 0xC000000F, ERROR_FILE_NOT_FOUND },     /* NO_SUCH_FILE */
    { 0xC0000010, ERROR_INVALID_FUNCTION },   /* INVALID_DEVICE_REQUEST */
    { 0xC0000011, ERROR_HANDLE_EOF },         /* END_OF_FILE */
    { 0xC0000013, ERROR_NOT_READY },          /* NO_MEDIA_IN_DEVICE */
    { 0xC0000017, ERROR_NOT_ENOUGH_MEMORY },  /* NO_MEMORY */
    { 0xC000001C, ERROR_INVALID_FUNCTION },   /* INVALID_SYSTEM_SERVICE */
    { 0xC0000022, ERROR_ACCESS_DENIED },
    { 0xC0000023, ERROR_INSUFFICIENT_BUFFER },    /* BUFFER_TOO_SMALL */
    { 0xC0000024, ERROR_INVALID_HANDLE },     /* OBJECT_TYPE_MISMATCH */
    { 0xC0000033, ERROR_INVALID_NAME },       /* OBJECT_NAME_INVALID */
    { 0xC0000034, ERROR_FILE_NOT_FOUND },     /* OBJECT_NAME_NOT_FOUND */
    { 0xC0000035, ERROR_ALREADY_EXISTS },     /* OBJECT_NAME_COLLISION */
    { 0xC0000039, ERROR_BAD_PATHNAME },       /* OBJECT_PATH_INVALID */
    { 0xC000003A, ERROR_PATH_NOT_FOUND },     /* OBJECT_PATH_NOT_FOUND */
    { 0xC000003B, ERROR_BAD_PATHNAME },       /* OBJECT_PATH_SYNTAX_BAD */
    { 0xC0000043, ERROR_SHARING_VIOLATION },
    { 0xC0000054, ERROR_LOCK_VIOLATION },     /* FILE_LOCK_CONFLICT */
    { 0xC0000055, ERROR_LOCK_VIOLATION },     /* LOCK_NOT_GRANTED */
    { 0xC0000056, ERROR_ACCESS_DENIED },      /* DELETE_PENDING */
    { 0xC000007F, ERROR_DISK_FULL },
    { 0xC0000094, ERROR_INVALID_PARAMETER },  /* INTEGER_DIVIDE_BY_ZERO: no Win32 code */
    { 0xC000009A, ERROR_NO_SYSTEM_RESOURCES },    /* INSUFFICIENT_RESOURCES */
    { 0xC00000BA, ERROR_ACCESS_DENIED },      /* FILE_IS_A_DIRECTORY */
    { 0xC00000BB, ERROR_NOT_SUPPORTED },
    { 0xC0000101, ERROR_DIR_NOT_EMPTY },
    { 0xC0000103, ERROR_DIRECTORY },          /* NOT_A_DIRECTORY */
    { 0xC0000120, ERROR_OPERATION_ABORTED },  /* CANCELLED */
    { 0xC0000135, ERROR_MOD_NOT_FOUND },      /* DLL_NOT_FOUND */
    { 0xC0000139, ERROR_PROC_NOT_FOUND },     /* ENTRYPOINT_NOT_FOUND */
    { 0xC000013A, ERROR_CONTROL_C_EXIT },
};

/* NTDLL's RtlNtStatusToDosError */
EXPORT ULONG WINAPI K32_RtlNtStatusToDosError(LONG status)
{
    u32 st = (u32)status;
    /* a Win32 error code in a status (FACILITY_WIN32) */
    if ((st & 0xFFFF0000) == 0x80070000 || (st & 0xFFFF0000) == 0xC0070000)
        return st & 0xFFFF;
    if (!st)
        return ERROR_SUCCESS;
    for (u32 i = 0; i < sizeof st_map / sizeof st_map[0]; i++)
        if (st_map[i].st == st)
            return st_map[i].err;
    return ERROR_MR_MID_NOT_FOUND;      /* 317: no Win32 code for it */
}
