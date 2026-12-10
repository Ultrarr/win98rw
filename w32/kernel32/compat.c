/* KERNEL32.DLL for win98rw: calls that Win32 programs of the Windows 98
 * era (Winamp 2, IrfanView) use on top of the core: MulDiv, copying and
 * temporary files, the drive type, structures in profiles, the 16-bit
 * file calls (_lopen, OpenFile), file mappings, the time zone (none: the
 * clock is local time), number formats and a few wide-character and
 * process calls. All are built on the documented calls of the other
 * files, as the SDK describes them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

typedef signed long long s64;

static void *alloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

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

/* ------------------------------------------------------------- files */

EXPORT BOOL WINAPI CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists)
{
    HANDLE s = CreateFileA(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (s == INVALID_HANDLE_VALUE)
        return FALSE;
    DWORD attr = GetFileAttributesA(from);
    HANDLE d = CreateFileA(to, GENERIC_WRITE, 0, NULL, fail_if_exists ? CREATE_NEW : CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (d == INVALID_HANDLE_VALUE) {
        CloseHandle(s);
        return FALSE;
    }
    /* 256 KiB at a time: a transfer that big goes between this buffer and
     * the disk directly, past the kernel's cache (docs/cleanroom/disk.md) */
    DWORD bs = 262144;
    u8 *buf = alloc(bs);
    if (!buf)
        buf = alloc(bs = 32768);
    BOOL ok = buf != NULL;
    DWORD got, put;
    while (ok && ReadFile(s, buf, bs, &got, NULL) && got) {
        if (!WriteFile(d, buf, got, &put, NULL) || put != got)
            ok = FALSE;
    }
    release(buf);
    FILETIME ft;
    if (ok && GetFileTime(s, NULL, NULL, &ft))
        SetFileTime(d, NULL, NULL, &ft);
    CloseHandle(s);
    CloseHandle(d);
    if (!ok) {
        DeleteFileA(to);
        return FALSE;
    }
    if (attr != INVALID_FILE_ATTRIBUTES)
        SetFileAttributesA(to, attr & ~FILE_ATTRIBUTE_DIRECTORY);
    return TRUE;
}

/* TMP, then TEMP, then the current directory; always ends with '\' */
EXPORT DWORD WINAPI GetTempPathA(DWORD n, LPSTR buf)
{
    char p[MAX_PATH];
    DWORD len = GetEnvironmentVariableA("TMP", p, sizeof p);
    if (!len || len >= sizeof p || GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
        len = GetEnvironmentVariableA("TEMP", p, sizeof p);
    if (!len || len >= sizeof p || GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
        len = GetCurrentDirectoryA(sizeof p, p);
    if (!len || len >= sizeof p - 1)
        return 0;
    char full[MAX_PATH];
    len = GetFullPathNameA(p, sizeof full, full, NULL);
    if (!len || len >= sizeof full - 1)
        return 0;
    if (full[len - 1] != '\\') {
        full[len++] = '\\';
        full[len] = 0;
    }
    if (n <= len)
        return len + 1;
    memcpy(buf, full, len + 1);
    return len;
}

static void hex4(char *d, u32 v)
{
    for (int i = 3; i >= 0; i--, v >>= 4)
        d[i] = "0123456789ABCDEF"[v & 15];
}

/* path\preXXXX.TMP; with unique 0 the first number that makes a new file */
EXPORT UINT WINAPI GetTempFileNameA(LPCSTR path, LPCSTR prefix, UINT unique, LPSTR out)
{
    char b[MAX_PATH];
    u32 n = strlen(path);
    if (n > MAX_PATH - 14) {
        SETERR(ERROR_BUFFER_OVERFLOW);
        return 0;
    }
    memcpy(b, path, n);
    if (n && b[n - 1] != '\\' && b[n - 1] != ':')
        b[n++] = '\\';
    for (int i = 0; i < 3 && prefix && prefix[i]; i++)
        b[n++] = prefix[i];
    u32 num = unique & 0xFFFF;
    u32 start = num ? num : (GetTickCount() & 0xFFFF);
    if (!start)
        start = 1;
    for (u32 k = 0; k < 0x10000; k++) {
        u32 v = num ? num : ((start + k - 1) & 0xFFFF) + 1;
        if (v > 0xFFFF)
            v = 1;
        hex4(b + n, v);
        memcpy(b + n + 4, ".TMP", 5);
        if (num) {
            strcpy_(out, b);
            return num;
        }
        HANDLE h = CreateFileA(b, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            strcpy_(out, b);
            return v;
        }
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS &&
            GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
    }
    return 0;
}

/* removable (A:, B: and DOS says so), CD-ROM (MSCDEX knows it), remote
 * (DOS says so), fixed; no drive: DRIVE_NO_ROOT_DIR */
EXPORT UINT WINAPI GetDriveTypeA(LPCSTR root)
{
    char here[MAX_PATH];
    if (!root || !root[0]) {
        if (!GetCurrentDirectoryA(sizeof here, here))
            return DRIVE_UNKNOWN;
        root = here;
    }
    if (root[1] != ':')
        return DRIVE_NO_ROOT_DIR;
    u32 d = (u32)((root[0] | 0x20) - 'a');
    if (d >= 26 || !(GetLogicalDrives() & (1u << d)))
        return DRIVE_NO_ROOT_DIR;
    struct rm r = { 0 };
    r.eax = 0x150B;                 /* MSCDEX (or the kernel for its own drives): a CD-ROM drive? */
    r.ecx = d;
    if (!rm_int(0x2F, &r) && (r.ebx & 0xFFFF) == 0xADAD && (r.eax & 0xFFFF))
        return DRIVE_CDROM;
    if (kio_drives(0) & (1u << d))
        return DRIVE_FIXED;         /* a disk of the kernel's own */
    memset(&r, 0, sizeof r);
    r.eax = 0x4409;                 /* remote? (bit 12 of DX) */
    r.ebx = d + 1;
    if (!dos(&r) && (r.edx & 0x1000))
        return DRIVE_REMOTE;
    if (d < 2)
        return DRIVE_REMOVABLE;
    memset(&r, 0, sizeof r);
    r.eax = 0x4408;                 /* removable media? (AX 0) */
    r.ebx = d + 1;
    if (!dos(&r) && !(r.eax & 0xFFFF))
        return DRIVE_REMOVABLE;
    return DRIVE_FIXED;
}

EXPORT UINT WINAPI GetDriveTypeW(LPCWSTR root)
{
    char b[4] = "";
    if (root && root[0] && root[0] < 128) {
        b[0] = (char)root[0];
        b[1] = root[1] == ':' ? ':' : 0;
        b[2] = 0;
    }
    return GetDriveTypeA(root ? b : NULL);
}

/* our file system has only 8.3 names: the short name is the name */
EXPORT DWORD WINAPI GetShortPathNameA(LPCSTR in, LPSTR out, DWORD n)
{
    if (!in) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (GetFileAttributesA(in) == INVALID_FILE_ATTRIBUTES)
        return 0;
    u32 len = strlen(in);
    if (n <= len)
        return len + 1;
    memmove(out, in, len + 1);
    return len;
}

EXPORT DWORD WINAPI GetLongPathNameA(LPCSTR in, LPSTR out, DWORD n) { return GetShortPathNameA(in, out, n); }

/* there are no wide-character names to find */
EXPORT BOOL WINAPI FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW fd)
{
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT LONG WINAPI CompareFileTime(const FILETIME *a, const FILETIME *b)
{
    u64 x = (u64)a->dwHighDateTime << 32 | a->dwLowDateTime;
    u64 y = (u64)b->dwHighDateTime << 32 | b->dwLowDateTime;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* ------------------------------------------- structures in profiles */

/* the bytes in hexadecimal, then their sum modulo 256 as a check */
EXPORT BOOL WINAPI WritePrivateProfileStructA(LPCSTR sec, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
    if (!data)
        return WritePrivateProfileStringA(sec, key, NULL, file);
    char *s = alloc(size * 2 + 3);
    if (!s)
        return FALSE;
    u8 sum = 0;
    const u8 *p = data;
    for (UINT i = 0; i < size; i++) {
        s[2 * i] = "0123456789ABCDEF"[p[i] >> 4];
        s[2 * i + 1] = "0123456789ABCDEF"[p[i] & 15];
        sum = (u8)(sum + p[i]);
    }
    s[2 * size] = "0123456789ABCDEF"[sum >> 4];
    s[2 * size + 1] = "0123456789ABCDEF"[sum & 15];
    BOOL r = file ? WritePrivateProfileStringA(sec, key, s, file) : WriteProfileStringA(sec, key, s);
    release(s);
    return r;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

EXPORT BOOL WINAPI GetPrivateProfileStructA(LPCSTR sec, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
    u32 need = size * 2 + 2;
    char *s = alloc(need + 2);
    if (!s)
        return FALSE;
    DWORD n = file ? GetPrivateProfileStringA(sec, key, "", s, need + 2, file)
                   : GetProfileStringA(sec, key, "", s, need + 2);
    BOOL ok = n == need;
    u8 sum = 0, *p = data;
    for (UINT i = 0; ok && i <= size; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            ok = FALSE;
            break;
        }
        u8 b = (u8)(hi << 4 | lo);
        if (i < size) {
            sum = (u8)(sum + b);
        } else if (b != sum) {
            ok = FALSE;
        }
    }
    if (ok)
        for (UINT i = 0; i < size; i++)
            p[i] = (u8)(hexval(s[2 * i]) << 4 | hexval(s[2 * i + 1]));
    release(s);
    if (!ok)
        SETERR(ERROR_INVALID_DATA);
    return ok;
}

/* ----------------------------------------------- the 16-bit file calls */

static DWORD of_access(UINT mode)
{
    switch (mode & 3) {
    case OF_WRITE: return GENERIC_WRITE;
    case OF_READWRITE: return GENERIC_READ | GENERIC_WRITE;
    }
    return GENERIC_READ;
}

static DWORD of_share(UINT mode)
{
    switch (mode & 0x70) {
    case OF_SHARE_EXCLUSIVE: return 0;
    case OF_SHARE_DENY_WRITE: return FILE_SHARE_READ;
    case OF_SHARE_DENY_READ: return FILE_SHARE_WRITE;
    }
    return FILE_SHARE_READ | FILE_SHARE_WRITE;
}

EXPORT HFILE WINAPI _lopen(LPCSTR name, int mode)
{
    HANDLE h = CreateFileA(name, of_access((UINT)mode), of_share((UINT)mode), NULL, OPEN_EXISTING, 0, NULL);
    return h == INVALID_HANDLE_VALUE ? HFILE_ERROR : (HFILE)(UINT_PTR)h;
}

EXPORT HFILE WINAPI _lcreat(LPCSTR name, int attr)
{
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           CREATE_ALWAYS, attr ? (DWORD)attr : FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? HFILE_ERROR : (HFILE)(UINT_PTR)h;
}

EXPORT LONG WINAPI _llseek(HFILE h, LONG off, int origin)
{
    DWORD r = SetFilePointer((HANDLE)(UINT_PTR)h, off, NULL, (DWORD)origin);
    return r == INVALID_SET_FILE_POINTER ? HFILE_ERROR : (LONG)r;
}

EXPORT long WINAPI _hread(HFILE h, LPVOID buf, long n)
{
    DWORD got;
    return ReadFile((HANDLE)(UINT_PTR)h, buf, (DWORD)n, &got, NULL) ? (long)got : HFILE_ERROR;
}

EXPORT UINT WINAPI _lread(HFILE h, LPVOID buf, UINT n) { return (UINT)_hread(h, buf, (long)n); }

EXPORT long WINAPI _hwrite(HFILE h, LPCCH buf, long n)
{
    DWORD put;
    if (!n)     /* a zero-length write sets the end of the file */
        return SetEndOfFile((HANDLE)(UINT_PTR)h) ? 0 : HFILE_ERROR;
    return WriteFile((HANDLE)(UINT_PTR)h, buf, (DWORD)n, &put, NULL) ? (long)put : HFILE_ERROR;
}

EXPORT UINT WINAPI _lwrite(HFILE h, LPCCH buf, UINT n) { return (UINT)_hwrite(h, buf, (long)n); }

EXPORT HFILE WINAPI _lclose(HFILE h) { return CloseHandle((HANDLE)(UINT_PTR)h) ? 0 : HFILE_ERROR; }

EXPORT HFILE WINAPI OpenFile(LPCSTR name, LPOFSTRUCT of, UINT style)
{
    char full[MAX_PATH];
    if (!of)
        return HFILE_ERROR;
    if (style & OF_REOPEN)
        name = of->szPathName;
    if (!GetFullPathNameA(name, sizeof full, full, NULL))
        strcpy_(full, name);
    of->cBytes = sizeof *of;
    of->fFixedDisk = 1;
    of->nErrCode = 0;
    u32 n = strlen(full);
    if (n >= sizeof of->szPathName)
        n = sizeof of->szPathName - 1;
    memcpy(of->szPathName, full, n);
    of->szPathName[n] = 0;
    if (style & OF_PARSE)
        return 0;
    if (style & OF_DELETE) {
        if (DeleteFileA(full))
            return 1;
        of->nErrCode = (WORD)GetLastError();
        return HFILE_ERROR;
    }
    HANDLE h;
    if (style & OF_CREATE)
        h = CreateFileA(full, GENERIC_READ | GENERIC_WRITE, of_share(style), NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    else
        h = CreateFileA(full, of_access(style), of_share(style), NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        of->nErrCode = (WORD)GetLastError();
        return HFILE_ERROR;
    }
    FILETIME ft, lt;
    WORD dd, dt;
    if (GetFileTime(h, NULL, NULL, &ft) && FileTimeToLocalFileTime(&ft, &lt) && FileTimeToDosDateTime(&lt, &dd, &dt)) {
        of->Reserved1 = dd;
        of->Reserved2 = dt;
    }
    if (style & OF_EXIST) {     /* only asks: the file is closed again */
        CloseHandle(h);
        return 1;
    }
    return (HFILE)(UINT_PTR)h;
}

/* ------------------------------------------------------ file mappings
 * A mapping holds one copy of its bytes; every view of it is a pointer
 * into that copy, so views agree with each other. A mapping of a file
 * reads the file when first viewed and writes the bytes back when a
 * writable view is unmapped or flushed; a mapping without a file is
 * memory in the shared arena, found by name from any process. A file on
 * one of the kernel's drives is not read at the first view: its pages
 * come from it when first touched (kernel/fmap.c, vendor API 306h), and a
 * flush writes back only the pages that were written (307h). */
#define MAX_MAPS 32
static struct map {
    int refs;               /* handles and views */
    HANDLE file;            /* a duplicate, or INVALID_HANDLE_VALUE */
    u32 size, loaded;
    int paged;              /* the pages come from the file (fmap.c) */
    u8 *mem;
    int writable, shared;
    u32 mem_h;
    char name[64];
} maps[MAX_MAPS];
#define MAX_VIEWS 64
static struct view { u8 *addr; int map; } views[MAX_VIEWS];

void map_addref(u16 ref)
{
    if (ref && ref <= MAX_MAPS)
        maps[ref - 1].refs++;
}

static void map_flush(struct map *m)
{
    if (m->file == INVALID_HANDLE_VALUE || !m->writable || !m->mem || !m->loaded)
        return;
    DWORD put;
    if (!m->paged) {
        SetFilePointer(m->file, 0, NULL, FILE_BEGIN);
        WriteFile(m->file, m->mem, m->size, &put, NULL);
        return;
    }
    u32 pages = (m->size + 4095) / 4096;
    for (u32 p = 0; p < pages; p += 32) {
        u32 b = (u32)m->mem + p * 4096, c = pages - p < 32 ? pages - p : 32, d = 0;
        if (k32_vcall(0x307, &b, &c, &d, NULL, NULL))
            d = ~0u;
        for (u32 i = 0; i < c; i++)
            if (d >> i & 1) {
                u32 at = (p + i) * 4096, n = m->size - at < 4096 ? m->size - at : 4096;
                SetFilePointer(m->file, (LONG)at, NULL, FILE_BEGIN);
                WriteFile(m->file, m->mem + at, n, &put, NULL);
            }
    }
}

void map_release(u16 ref)
{
    if (!ref || ref > MAX_MAPS)
        return;
    struct map *m = &maps[ref - 1];
    if (m->refs && --m->refs)
        return;
    map_flush(m);
    if (m->file != INVALID_HANDLE_VALUE)
        CloseHandle(m->file);
    if (m->mem && !m->shared)
        VirtualFree(m->mem, 0, MEM_RELEASE);
    /* shared memory stays in the arena: other processes may still look */
    memset(m, 0, sizeof *m);
}

EXPORT HANDLE WINAPI CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect, DWORD hi, DWORD lo,
                                       LPCSTR name)
{
    if (name && *name)
        for (int i = 0; i < MAX_MAPS; i++)
            if (maps[i].refs && !stricmp_(maps[i].name, name)) {
                maps[i].refs++;
                HANDLE h = h_new(H_MAP, (u16)(i + 1));
                SETERR(ERROR_ALREADY_EXISTS);
                return h;
            }
    int i = 0;
    while (i < MAX_MAPS && maps[i].refs)
        i++;
    if (i == MAX_MAPS || hi) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    struct map *m = &maps[i];
    memset(m, 0, sizeof *m);
    m->file = INVALID_HANDLE_VALUE;
    m->writable = (protect & 0xFF) == PAGE_READWRITE || (protect & 0xFF) == PAGE_WRITECOPY ||
                  (protect & 0xFF) == PAGE_EXECUTE_READWRITE;
    if (file && file != INVALID_HANDLE_VALUE) {
        u32 fs = GetFileSize(file, NULL);
        if (fs == INVALID_FILE_SIZE)
            return NULL;
        if (!lo)
            lo = fs;
        if (!lo) {
            SETERR(ERROR_FILE_INVALID);
            return NULL;
        }
        if (!DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &m->file, 0, FALSE,
                             DUPLICATE_SAME_ACCESS))
            return NULL;
        if ((protect & 0xFF) == PAGE_WRITECOPY)
            m->writable = 0;            /* changes stay in memory */
    } else {
        if (!lo) {
            SETERR(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        m->mem = shared_alloc(lo, &m->mem_h);
        if (!m->mem) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
        memset(m->mem, 0, lo);
        m->shared = 1;
        m->loaded = 1;
    }
    m->size = lo;
    if (name) {
        u32 n = strlen(name);
        if (n >= sizeof m->name)
            n = sizeof m->name - 1;
        memcpy(m->name, name, n);
    }
    m->refs = 1;
    HANDLE h = h_new(H_MAP, (u16)(i + 1));
    if (h == INVALID_HANDLE_VALUE) {
        map_release((u16)(i + 1));
        return NULL;
    }
    SETERR(0);
    return h;
}

EXPORT HANDLE WINAPI OpenFileMappingA(DWORD access, BOOL inherit, LPCSTR name)
{
    for (int i = 0; name && i < MAX_MAPS; i++)
        if (maps[i].refs && !stricmp_(maps[i].name, name)) {
            maps[i].refs++;
            return h_new(H_MAP, (u16)(i + 1));
        }
    SETERR(ERROR_FILE_NOT_FOUND);
    return NULL;
}

EXPORT LPVOID WINAPI MapViewOfFileEx(HANDLE h, DWORD access, DWORD hi, DWORD lo, SIZE_T n, LPVOID want)
{
    int r = h_ref(h, H_MAP);
    if (r <= 0 || r > MAX_MAPS || hi) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    struct map *m = &maps[r - 1];
    if (lo > m->size || (n && lo + n > m->size)) {
        SETERR(ERROR_ACCESS_DENIED);
        return NULL;
    }
    if (!m->mem) {
        m->mem = VirtualAlloc(NULL, m->size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!m->mem) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return NULL;
        }
    }
    if (!m->loaded) {
        u32 b = (u32)m->mem, c = (m->size + 4095) / 4096, d = k32_kio_handle(m->file), si = 0, di = m->size;
        if (d && pe_file_pages() && k32_vcall(0x306, &b, &c, &d, &si, &di) == 0 && c == (m->size + 4095) / 4096) {
            m->paged = 1;
        } else {
            DWORD got = 0;
            SetFilePointer(m->file, 0, NULL, FILE_BEGIN);
            ReadFile(m->file, m->mem, m->size, &got, NULL);
        }
        m->loaded = 1;
    }
    int v = 0;
    while (v < MAX_VIEWS && views[v].addr)
        v++;
    if (v == MAX_VIEWS) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    views[v].addr = m->mem + lo;
    views[v].map = r;
    m->refs++;
    return views[v].addr;
}

EXPORT LPVOID WINAPI MapViewOfFile(HANDLE h, DWORD access, DWORD hi, DWORD lo, SIZE_T n)
{
    return MapViewOfFileEx(h, access, hi, lo, n, NULL);
}

EXPORT BOOL WINAPI UnmapViewOfFile(LPCVOID p)
{
    for (int v = 0; v < MAX_VIEWS; v++)
        if (views[v].addr && views[v].addr == p) {
            int r = views[v].map;
            views[v].addr = NULL;
            map_flush(&maps[r - 1]);
            map_release((u16)r);
            return TRUE;
        }
    SETERR(ERROR_INVALID_ADDRESS);
    return FALSE;
}

EXPORT BOOL WINAPI FlushViewOfFile(LPCVOID p, SIZE_T n)
{
    for (int v = 0; v < MAX_VIEWS; v++)
        if (views[v].addr && (const u8 *)p >= maps[views[v].map - 1].mem &&
            (const u8 *)p < maps[views[v].map - 1].mem + maps[views[v].map - 1].size) {
            map_flush(&maps[views[v].map - 1]);
            return TRUE;
        }
    return FALSE;
}

/* ------------------------------------------------------------ time */

/* the clock keeps local time and no zone is known: UTC is local time */
EXPORT DWORD WINAPI GetTimeZoneInformation(LPTIME_ZONE_INFORMATION tz)
{
    if (tz)
        memset(tz, 0, sizeof *tz);
    return TIME_ZONE_ID_UNKNOWN;
}

EXPORT BOOL WINAPI SetTimeZoneInformation(const TIME_ZONE_INFORMATION *tz) { return TRUE; }

EXPORT BOOL WINAPI SystemTimeToTzSpecificLocalTime(const TIME_ZONE_INFORMATION *tz, const SYSTEMTIME *in, LPSYSTEMTIME out)
{
    if (!in || !out)
        return FALSE;
    FILETIME ft;
    if (!SystemTimeToFileTime(in, &ft))
        return FALSE;
    u64 t = (u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
    if (tz)
        t -= (u64)(s64)tz->Bias * 600000000ll;
    ft.dwLowDateTime = (DWORD)t;
    ft.dwHighDateTime = (DWORD)(t >> 32);
    return FileTimeToSystemTime(&ft, out);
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

EXPORT HGLOBAL WINAPI GlobalHandle(LPCVOID p) { return (HGLOBAL)p; }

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

/* ---------------------------------------------------------- locales */

EXPORT int WINAPI GetLocaleInfoW(LCID lcid, LCTYPE t, LPWSTR out, int n)
{
    char b[256];
    int r = GetLocaleInfoA(lcid, t, b, sizeof b);
    if (!r)
        return 0;
    int need = MultiByteToWideChar(CP_ACP, 0, b, -1, NULL, 0);
    if (!n)
        return need;
    if (n < need) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    return MultiByteToWideChar(CP_ACP, 0, b, -1, out, n);
}

static UINT loc_int(LCID lcid, LCTYPE t, UINT def)
{
    char b[16];
    if (!GetLocaleInfoA(lcid, t, b, sizeof b))
        return def;
    UINT v = 0;
    for (char *p = b; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (UINT)(*p - '0');
    return v;
}

/* "1234567.891" -> "1 234 567,89" by the locale or the caller's format */
EXPORT int WINAPI GetNumberFormatA(LCID lcid, DWORD flags, LPCSTR value, const NUMBERFMTA *f, LPSTR out, int n)
{
    char dec[8], thou[8], grp[16];
    NUMBERFMTA lf;
    if (!value) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!f) {
        lf.NumDigits = loc_int(lcid, LOCALE_IDIGITS, 2);
        lf.LeadingZero = loc_int(lcid, LOCALE_ILZERO, 1);
        if (!GetLocaleInfoA(lcid, LOCALE_SGROUPING, grp, sizeof grp))
            strcpy_(grp, "3;0");
        lf.Grouping = (UINT)(grp[0] >= '0' && grp[0] <= '9' ? grp[0] - '0' : 3);
        if (!GetLocaleInfoA(lcid, LOCALE_SDECIMAL, dec, sizeof dec))
            strcpy_(dec, ".");
        if (!GetLocaleInfoA(lcid, LOCALE_STHOUSAND, thou, sizeof thou))
            strcpy_(thou, ",");
        lf.lpDecimalSep = dec;
        lf.lpThousandSep = thou;
        lf.NegativeOrder = loc_int(lcid, LOCALE_INEGNUMBER, 1);
        f = &lf;
    }
    /* the value: [-]digits[.digits] */
    const char *p = value;
    int neg = *p == '-';
    if (neg)
        p++;
    char ip[64], fp[64];
    u32 ni = 0, nf = 0;
    while (*p >= '0' && *p <= '9' && ni < sizeof ip - 1)
        ip[ni++] = *p++;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9' && nf < sizeof fp - 1)
            fp[nf++] = *p++;
    }
    if (*p || (!ni && !nf)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    u32 nd = f->NumDigits < 9 ? f->NumDigits : 9;
    /* round to nd decimals */
    if (nf > nd && fp[nd] >= '5') {
        int i = (int)nd - 1, carry = 1;
        for (; i >= 0 && carry; i--) {
            if (fp[i] == '9')
                fp[i] = '0';
            else
                fp[i]++, carry = 0;
        }
        for (i = (int)ni - 1; i >= 0 && carry; i--) {
            if (ip[i] == '9')
                ip[i] = '0';
            else
                ip[i]++, carry = 0;
        }
        if (carry && ni < sizeof ip - 1) {
            memmove(ip + 1, ip, ni++);
            ip[0] = '1';
        }
    }
    while (nf < nd)
        fp[nf++] = '0';
    nf = nd;
    /* strip leading zeros of the integer part */
    u32 s = 0;
    while (s + 1 < ni && ip[s] == '0')
        s++;
    char num[160];
    u32 k = 0;
    if (ni - s == 1 && ip[s] == '0' && !f->LeadingZero && nf)
        s = ni;             /* ".5" */
    if (!ni)
        s = 0;
    u32 digits = ni - s, g = f->Grouping % 10 ? f->Grouping % 10 : 0;
    u32 tl = strlen(f->lpThousandSep ? f->lpThousandSep : "");
    for (u32 i = 0; i < digits && k < sizeof num - 8; i++) {
        num[k++] = ip[s + i];
        u32 left = digits - i - 1;
        if (g && left && left % g == 0 && k + tl < sizeof num - 8) {
            memcpy(num + k, f->lpThousandSep, tl);
            k += tl;
        }
    }
    if (!digits && f->LeadingZero)
        num[k++] = '0';
    if (nf) {
        u32 dl = strlen(f->lpDecimalSep ? f->lpDecimalSep : "");
        memcpy(num + k, f->lpDecimalSep, dl);
        k += dl;
        memcpy(num + k, fp, nf);
        k += nf;
    }
    num[k] = 0;
    /* zero is never negative */
    int allzero = 1;
    for (u32 i = 0; i < k; i++)
        if (num[i] >= '1' && num[i] <= '9')
            allzero = 0;
    if (allzero)
        neg = 0;
    char res[180];
    const char *pre = "", *post = "";
    if (neg) {
        static const char *const pres[] = { "(", "-", "- ", "", "" }, *const posts[] = { ")", "", "", "-", " -" };
        UINT o = f->NegativeOrder < 5 ? f->NegativeOrder : 1;
        pre = pres[o];
        post = posts[o];
    }
    u32 rl = 0;
    for (const char *q = pre; *q; q++) res[rl++] = *q;
    memcpy(res + rl, num, k);
    rl += k;
    for (const char *q = post; *q; q++) res[rl++] = *q;
    res[rl] = 0;
    if (!n)
        return (int)rl + 1;
    if ((u32)n <= rl) {
        SETERR(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    memcpy(out, res, rl + 1);
    return (int)rl + 1;
}

EXPORT BOOL WINAPI FileTimeToDosDateTime(const FILETIME *ft, LPWORD date, LPWORD time)
{
    SYSTEMTIME st;
    if (!ft || !date || !time || !FileTimeToSystemTime(ft, &st) || st.wYear < 1980 || st.wYear > 2107)
        return FALSE;
    *date = (WORD)((st.wYear - 1980) << 9 | st.wMonth << 5 | st.wDay);
    *time = (WORD)(st.wHour << 11 | st.wMinute << 5 | st.wSecond / 2);
    return TRUE;
}

static int try_path(const char *dir, const char *file, const char *ext, char *out)
{
    char b[MAX_PATH];
    u32 n = dir ? strlen(dir) : 0, f = strlen(file), e = ext ? strlen(ext) : 0;
    if (n + f + e + 2 > sizeof b)
        return 0;
    memcpy(b, dir, n);
    if (n && b[n - 1] != '\\' && b[n - 1] != ':')
        b[n++] = '\\';
    memcpy(b + n, file, f + 1);
    if (e) {
        int has = 0;
        for (const char *p = file; *p; p++)
            has = *p == '.' ? 1 : (*p == '\\' ? 0 : has);
        if (!has)
            memcpy(b + n + f, ext, e + 1);
    }
    DWORD a = GetFileAttributesA(b);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    return GetFullPathNameA(b, MAX_PATH, out, NULL) != 0;
}

/* the program's directory, the current one, the Windows directories, PATH */
EXPORT DWORD WINAPI SearchPathA(LPCSTR path, LPCSTR file, LPCSTR ext, DWORD n, LPSTR buf, LPSTR *part)
{
    char found[MAX_PATH], dir[MAX_PATH];
    int ok = 0;
    if (!file || !*file) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int qualified = 0;
    for (const char *p = file; *p; p++)
        if (*p == '\\' || *p == ':')
            qualified = 1;
    if (qualified)
        ok = try_path(NULL, file, ext, found);
    else if (path) {
        for (const char *p = path; *p && !ok;) {
            u32 k = 0;
            while (p[k] && p[k] != ';')
                k++;
            if (k && k < sizeof dir) {
                memcpy(dir, p, k);
                dir[k] = 0;
                ok = try_path(dir, file, ext, found);
            }
            p += k + (p[k] == ';');
        }
    } else {
        if (GetModuleFileNameA(NULL, dir, sizeof dir)) {
            char *s = dir + strlen(dir);
            while (s > dir && s[-1] != '\\')
                s--;
            *s = 0;
            ok = try_path(dir, file, ext, found);
        }
        if (!ok && GetCurrentDirectoryA(sizeof dir, dir))
            ok = try_path(dir, file, ext, found);
        if (!ok && GetSystemDirectoryA(dir, sizeof dir))
            ok = try_path(dir, file, ext, found);
        if (!ok && GetWindowsDirectoryA(dir, sizeof dir))
            ok = try_path(dir, file, ext, found);
        char env[1024];
        DWORD el = ok ? 0 : GetEnvironmentVariableA("PATH", env, sizeof env);
        if (el && el < sizeof env)
            return SearchPathA(env, file, ext, n, buf, part);
    }
    if (!ok) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    u32 len = strlen(found);
    if (n <= len)
        return len + 1;
    memcpy(buf, found, len + 1);
    if (part) {
        char *s = buf + len;
        while (s > buf && s[-1] != '\\')
            s--;
        *part = s;
    }
    return len;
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

/* ------------------------------------------------- 16:16 <-> flat (thunks) */

/* MapSL: a 16:16 pointer (selector in the high word) as a flat one;
 * Windows 98 display drivers' 32-bit DirectDraw HAL DLLs use it on the
 * context their 16-bit half hands them */
EXPORT void *WINAPI MapSL(DWORD p)
{
    u32 sel = p >> 16, hi = 0, lo = 0, cf;
    if (!sel)
        return NULL;
    __asm__ volatile("int $0x31\n setc %%al\n movzbl %%al, %0"
                     : "=a"(cf), "=c"(hi), "=d"(lo) : "a"(0x0006), "b"(sel) : "memory", "cc");
    if (cf)
        return NULL;
    return (void *)(((hi & 0xFFFF) << 16 | (lo & 0xFFFF)) + (p & 0xFFFF));
}

/* MapLS: a 16:16 alias of flat memory (a 64 KiB data selector); UnMapLS
 * frees it */
EXPORT DWORD WINAPI MapLS(const void *p)
{
    if (!p)
        return 0;
    u16 sel = dpmi_sel((u32)p, 0xFFFF, 0x00F2);
    return sel ? (DWORD)sel << 16 : 0;
}

EXPORT void WINAPI UnMapLS(DWORD p)
{
    u32 sel = p >> 16, ax = 0x0001;
    if (sel)
        __asm__ volatile("int $0x31" : "+a"(ax) : "b"(sel) : "memory", "cc");
}

/* MapSLFix: MapSL that also fixes the segment in memory; our 16-bit
 * segments never move, so it is MapSL. UnMapSLFixArray(count, array)
 * undoes it for an array of pointers: nothing to do, and the thunk code
 * that calls it expects EAX kept (a register-preserving function). */
EXPORT void *WINAPI MapSLFix(DWORD p) { return MapSL(p); }
EXPORT __attribute__((naked)) void WINAPI UnMapSLFixArray(DWORD n, DWORD *p)
{
    __asm__ volatile("ret $8");
}

/* Called by flat-thunk code around a call into 16-bit code, to give up
 * and take back the Win16 lock; we have no Win16 lock. Every register is
 * kept. */
EXPORT __attribute__((naked)) void WINAPI K32Thk1632Prolog(void) { __asm__ volatile("ret"); }
EXPORT __attribute__((naked)) void WINAPI K32Thk1632Epilog(void) { __asm__ volatile("ret"); }

/* a selector's descriptor (DPMI 000Bh), for any thread of ours: they
 * share one LDT */
EXPORT BOOL WINAPI GetThreadSelectorEntry(HANDLE t, DWORD sel, LPLDT_ENTRY e)
{
    (void)t;
    u32 cf;
    if (!e) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!(sel & ~3u)) {                 /* the null selector: an empty entry */
        memset(e, 0, sizeof *e);
        return TRUE;
    }
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x31\n setc %%al\n movzbl %%al, %0\n pop %%es"
                     : "=a"(cf) : "a"(0x000B), "b"(sel), "D"(e) : "memory", "cc");
    if (cf) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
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

/* Windows 98's KERNEL32 has the Rtl memory functions too (forwarded to
 * NTDLL on NT) */
/* (exported under their names by kernel32.def) */
void WINAPI K32RtlZeroMemory(void *d, SIZE_T n) { memset(d, 0, n); }
void WINAPI K32RtlFillMemory(void *d, SIZE_T n, BYTE v) { memset(d, v, n); }
void WINAPI K32RtlMoveMemory(void *d, const void *s, SIZE_T n) { memmove(d, s, n); }

/* ---------------------------------------------- Visual C++ 6 and MFC 4.2 */

EXPORT DWORD WINAPI GetProcessVersion(DWORD pid) { (void)pid; return 0x00040000; }

/* x86 keeps its instruction cache coherent: nothing to flush (ATL.DLL
 * calls it after writing its window procedure thunks) */
EXPORT BOOL WINAPI FlushInstructionCache(HANDLE p, LPCVOID a, SIZE_T n)
{
    (void)p; (void)a; (void)n;
    return TRUE;
}
EXPORT UINT WINAPI GlobalFlags(HGLOBAL h) { (void)h; return 0; }
/* Win32 memory does not move: the largest free block is what is free */
EXPORT SIZE_T WINAPI GlobalCompact(DWORD min)
{
    (void)min;
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return m.dwAvailPhys;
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
/* DOS SHARE is not loaded: there are no byte-range locks to take */
EXPORT BOOL WINAPI LockFile(HANDLE h, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi)
{
    (void)lo; (void)hi; (void)nlo; (void)nhi;
    return h && h != INVALID_HANDLE_VALUE;
}
EXPORT BOOL WINAPI UnlockFile(HANDLE h, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi)
{
    (void)lo; (void)hi; (void)nlo; (void)nhi;
    return h && h != INVALID_HANDLE_VALUE;
}

/* FAT on every drive: no label, a serial made from the drive letter
 * (our choice), long names kept as typed */
EXPORT BOOL WINAPI GetVolumeInformationA(LPCSTR root, LPSTR name, DWORD nname, LPDWORD serial,
                                         LPDWORD maxlen, LPDWORD flags, LPSTR fs, DWORD nfs)
{
    UINT t = GetDriveTypeA(root);
    if (t == DRIVE_NO_ROOT_DIR || t == DRIVE_UNKNOWN) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    char here[MAX_PATH];
    if (!root || !root[0]) {
        GetCurrentDirectoryA(sizeof here, here);
        root = here;
    }
    if (name && nname)
        name[0] = 0;
    if (serial)
        *serial = 0x1998u << 16 | (u32)((root[0] | 0x20) - 'a');
    /* the label and serial number of a drive the kernel serves (games
     * find their CD by its label) */
    u32 drv = (u32)((root[0] | 0x20) - 'a');
    if (drv < 26 && (kio_drives(0) & (1u << drv))) {
        char lab[12];
        u32 b = drv, c = 0, d = 0, si = (u32)lab;
        if (!k32_vcall(0x42E, &b, &c, &d, &si, NULL)) {
            int k = 11;
            while (k && (lab[k - 1] == ' ' || !lab[k - 1]))
                k--;
            lab[k] = 0;
            if (name && nname)
                lstrcpynA(name, lab, (int)nname);
            if (serial && c)
                *serial = c;
        }
    }
    if (maxlen)
        *maxlen = 255;
    if (flags)
        *flags = FS_CASE_IS_PRESERVED;
    if (fs && nfs)
        lstrcpynA(fs, t == DRIVE_CDROM ? "CDFS" : "FAT", (int)nfs);
    return TRUE;
}

/* Labels are not written: CDs are read-only and FAT labels stay as
 * formatted. Installers that call it (Diablo's) go on when it fails. */
EXPORT BOOL WINAPI SetVolumeLabelA(LPCSTR root, LPCSTR label)
{
    (void)root; (void)label;
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

/* Serial ports: there is no VCOMM, so no handle is ever a COM port and
 * these fail as Windows does for a handle that is not one. Programs import
 * them for null-modem play (Diablo's STANDARD.SNP) and go on without. */
static BOOL not_comm(void)
{
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT BOOL WINAPI GetCommState(HANDLE h, LPDCB d) { (void)h; (void)d; return not_comm(); }
EXPORT BOOL WINAPI SetCommState(HANDLE h, LPDCB d) { (void)h; (void)d; return not_comm(); }
EXPORT BOOL WINAPI GetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t) { (void)h; (void)t; return not_comm(); }
EXPORT BOOL WINAPI SetCommTimeouts(HANDLE h, LPCOMMTIMEOUTS t) { (void)h; (void)t; return not_comm(); }
EXPORT BOOL WINAPI SetupComm(HANDLE h, DWORD in, DWORD out) { (void)h; (void)in; (void)out; return not_comm(); }
EXPORT BOOL WINAPI PurgeComm(HANDLE h, DWORD f) { (void)h; (void)f; return not_comm(); }
EXPORT BOOL WINAPI EscapeCommFunction(HANDLE h, DWORD f) { (void)h; (void)f; return not_comm(); }
EXPORT BOOL WINAPI ClearCommError(HANDLE h, LPDWORD e, LPCOMSTAT st) { (void)h; (void)e; (void)st; return not_comm(); }
EXPORT BOOL WINAPI SetCommMask(HANDLE h, DWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI GetCommMask(HANDLE h, LPDWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI WaitCommEvent(HANDLE h, LPDWORD m, LPOVERLAPPED o) { (void)h; (void)m; (void)o; return not_comm(); }
EXPORT BOOL WINAPI GetCommModemStatus(HANDLE h, LPDWORD m) { (void)h; (void)m; return not_comm(); }
EXPORT BOOL WINAPI TransmitCommChar(HANDLE h, char c) { (void)h; (void)c; return not_comm(); }
EXPORT BOOL WINAPI SetCommBreak(HANDLE h) { (void)h; return not_comm(); }
EXPORT BOOL WINAPI ClearCommBreak(HANDLE h) { (void)h; return not_comm(); }
EXPORT BOOL WINAPI GetCommProperties(HANDLE h, LPCOMMPROP p) { (void)h; (void)p; return not_comm(); }
EXPORT BOOL WINAPI GetCommConfig(HANDLE h, LPCOMMCONFIG c, LPDWORD n) { (void)h; (void)c; (void)n; return not_comm(); }
EXPORT BOOL WINAPI SetCommConfig(HANDLE h, LPCOMMCONFIG c, DWORD n) { (void)h; (void)c; (void)n; return not_comm(); }
/* the same by the port's name: there is no such device */
static BOOL no_port(void)
{
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}
EXPORT BOOL WINAPI GetDefaultCommConfigA(LPCSTR n, LPCOMMCONFIG c, LPDWORD s) { (void)n; (void)c; (void)s; return no_port(); }
EXPORT BOOL WINAPI SetDefaultCommConfigA(LPCSTR n, LPCOMMCONFIG c, DWORD s) { (void)n; (void)c; (void)s; return no_port(); }
EXPORT BOOL WINAPI CommConfigDialogA(LPCSTR n, HWND w, LPCOMMCONFIG c) { (void)n; (void)w; (void)c; return no_port(); }

/* The global atom table: one for all processes (KERNEL32's data is
 * shared). Atoms C000h up; integer atoms ("#123" or below C000h) are
 * their own value. Names compare without case, as documented. */
#define GATOMS 512
static struct { char name[64]; u16 refs; } gatoms[GATOMS];

int k32_atom_int(LPCSTR s, ATOM *a)
{
    if (IS_INTRESOURCE(s)) {
        *a = (ATOM)(UINT_PTR)s;
        return 1;
    }
    if (s[0] != '#')
        return 0;
    u32 v = 0;
    for (const char *p = s + 1; *p; p++) {
        if (*p < '0' || *p > '9')
            return 0;
        v = v * 10 + (u32)(*p - '0');
    }
    *a = (ATOM)(v < 0xC000 ? v : 0);
    return 1;
}

static int atom_find(LPCSTR s)
{
    for (int i = 0; i < GATOMS; i++)
        if (gatoms[i].refs && !lstrcmpiA(gatoms[i].name, s))
            return i;
    return -1;
}

EXPORT ATOM WINAPI GlobalFindAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    int i = atom_find(s);
    return i < 0 ? 0 : (ATOM)(0xC000 + i);
}

EXPORT ATOM WINAPI GlobalAddAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    if (!s[0] || lstrlenA(s) >= (int)sizeof gatoms[0].name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int i = atom_find(s);
    if (i >= 0) {
        gatoms[i].refs++;
        return (ATOM)(0xC000 + i);
    }
    for (i = 0; i < GATOMS; i++)
        if (!gatoms[i].refs) {
            lstrcpynA(gatoms[i].name, s, sizeof gatoms[i].name);
            gatoms[i].refs = 1;
            return (ATOM)(0xC000 + i);
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

EXPORT ATOM WINAPI GlobalDeleteAtom(ATOM a)
{
    u32 i = (u32)a - 0xC000;
    if (a < 0xC000)
        return 0;
    if (i >= GATOMS || !gatoms[i].refs)
        return a;
    gatoms[i].refs--;
    return 0;
}

EXPORT UINT WINAPI GlobalGetAtomNameA(ATOM a, LPSTR buf, int n)
{
    char tmp[8];
    const char *s;
    if (n <= 0)
        return 0;
    if (a < 0xC000) {
        if (!a)
            return 0;
        u32 v = a;
        int k = 7;
        tmp[k] = 0;
        do tmp[--k] = (char)('0' + v % 10); while ((v /= 10) && k > 1);
        tmp[--k] = '#';
        s = tmp + k;
    } else {
        u32 i = (u32)a - 0xC000;
        if (i >= GATOMS || !gatoms[i].refs) {
            SetLastError(ERROR_INVALID_HANDLE);
            return 0;
        }
        s = gatoms[i].name;
    }
    lstrcpynA(buf, s, n);
    return (UINT)lstrlenA(buf);
}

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

EXPORT DWORD WINAPI GetFileAttributesW(LPCWSTR p) { SETERR(ERROR_CALL_NOT_IMPLEMENTED); return INVALID_FILE_ATTRIBUTES; }
EXPORT HANDLE WINAPI CreateFileW(LPCWSTR p, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD f, HANDLE t)
{
    SETERR(ERROR_CALL_NOT_IMPLEMENTED);
    return INVALID_HANDLE_VALUE;
}

EXPORT BOOL WINAPI GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION i)
{
    DWORD hi = 0, lo = GetFileSize(h, &hi);
    if (lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR)
        return FALSE;
    memset(i, 0, sizeof *i);
    i->dwFileAttributes = GetFileType(h) == FILE_TYPE_DISK ? FILE_ATTRIBUTE_ARCHIVE : FILE_ATTRIBUTE_NORMAL;
    GetFileTime(h, &i->ftCreationTime, &i->ftLastAccessTime, &i->ftLastWriteTime);
    GetVolumeInformationA(NULL, NULL, 0, &i->dwVolumeSerialNumber, NULL, NULL, NULL, 0);
    i->nFileSizeHigh = hi;
    i->nFileSizeLow = lo;
    i->nNumberOfLinks = 1;
    return TRUE;
}

/* the DOS clock (INT 21h 2Bh, 2Dh), which sets the CMOS clock as well */
EXPORT BOOL WINAPI SetLocalTime(const SYSTEMTIME *t)
{
    struct rm r = { 0 };
    r.eax = 0x2B00;
    r.ecx = t->wYear;
    r.edx = (u32)t->wMonth << 8 | t->wDay;
    dos(&r);
    if (r.eax & 0xFF)
        return SETERR(ERROR_INVALID_PARAMETER), FALSE;
    memset(&r, 0, sizeof r);
    r.eax = 0x2D00;
    r.ecx = (u32)t->wHour << 8 | t->wMinute;
    r.edx = (u32)t->wSecond << 8 | (t->wMilliseconds / 10);
    dos(&r);
    if (r.eax & 0xFF)
        return SETERR(ERROR_INVALID_PARAMETER), FALSE;
    return TRUE;
}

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

/* every page stays in memory: nothing is swapped out */
EXPORT BOOL WINAPI VirtualLock(LPVOID p, SIZE_T n) { return p != NULL; }
EXPORT BOOL WINAPI VirtualUnlock(LPVOID p, SIZE_T n) { return p != NULL; }

EXPORT BOOL WINAPI GetDiskFreeSpaceExA(LPCSTR root, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER freeb)
{
    DWORD spc, bps, fc, tc;
    if (!GetDiskFreeSpaceA(root, &spc, &bps, &fc, &tc))
        return FALSE;
    u64 c = (u64)spc * bps;
    if (avail) avail->QuadPart = c * fc;
    if (total) total->QuadPart = c * tc;
    if (freeb) freeb->QuadPart = c * fc;
    return TRUE;
}

/* VxDs and WDM devices answer (api.c).
 * The call completes before it returns, also with an OVERLAPPED. */
EXPORT BOOL WINAPI DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                                   LPOVERLAPPED o)
{
    DWORD n = 0;
    int v = vxd_ioctl(h, code, in, nin, out, nout, &n, o);
    if (v >= 0) {
        if (got)
            *got = n;
        return v;
    }
    if (o) {
        int r = wdm_ioctl_async(h, code, in, nin, out, nout, &n, o);
        if (r < 0) {
            SETERR(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        if (got)
            *got = n;
        return r;
    }
    int r = wdm_ioctl(h, code, in, nin, out, nout, &n);
    if (got)
        *got = n;
    if (r < 0) {
        SETERR(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return r;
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

/* Windows 98's attribute call with times and size: what FindFirstFile
 * says of the one name (a root or a name with wildcards is not one) */
EXPORT BOOL WINAPI GetFileAttributesExA(LPCSTR n, GET_FILEEX_INFO_LEVELS level, LPVOID out)
{
    if (level != GetFileExInfoStandard || !n || !out) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    WIN32_FILE_ATTRIBUTE_DATA *d = out;
    memset(d, 0, sizeof *d);
    DWORD a = GetFileAttributesA(n);
    if (a == INVALID_FILE_ATTRIBUTES)
        return FALSE;
    d->dwFileAttributes = a;
    for (const char *p = n; *p; p++)
        if (*p == '*' || *p == '?')
            return TRUE;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(n, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        FindClose(h);
        d->ftCreationTime = fd.ftCreationTime;
        d->ftLastAccessTime = fd.ftLastAccessTime;
        d->ftLastWriteTime = fd.ftLastWriteTime;
        d->nFileSizeHigh = fd.nFileSizeHigh;
        d->nFileSizeLow = fd.nFileSizeLow;
    }
    return TRUE;
}

/* the roots of the drives there are ("A:\", "C:\", ...), each ended by
 * a zero and the list by one more; the length it needs if n is short */
EXPORT DWORD WINAPI GetLogicalDriveStringsA(DWORD n, LPSTR buf)
{
    DWORD m = GetLogicalDrives(), need = 0;
    for (int d = 0; d < 26; d++)
        if (m >> d & 1)
            need += 4;
    if (!buf || n < need + 1)
        return need + 1;
    for (int d = 0; d < 26; d++)
        if (m >> d & 1) {
            *buf++ = (char)('A' + d);
            *buf++ = ':';
            *buf++ = '\\';
            *buf++ = 0;
        }
    *buf = 0;
    return need;
}
