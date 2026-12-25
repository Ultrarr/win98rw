/* KERNEL32.DLL for win98rw: file mappings.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"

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
    int reserved;           /* SEC_RESERVE: the program commits the pages (VirtualAlloc) */
    u8 prot, seen;          /* PAGE_READONLY, _READWRITE or _WRITECOPY; what VirtualQuery shows of its views */
    char name[OBJ_NAME + 1];
} maps[MAX_MAPS];
#define MAX_VIEWS 64
static struct view { u8 *addr; int map; struct proc *owner; } views[MAX_VIEWS];

void map_addref(u16 ref)
{
    if (ref && ref <= MAX_MAPS)
        maps[ref - 1].refs++;
}

static BOOL map_flush(struct map *m)
{
    if (m->file == INVALID_HANDLE_VALUE || !m->writable || !m->mem || !m->loaded)
        return TRUE;
    BOOL ok = TRUE;
    DWORD put;
    if (!m->paged) {
        SetFilePointer(m->file, 0, NULL, FILE_BEGIN);
        return WriteFile(m->file, m->mem, m->size, &put, NULL);
    }
    u32 pages = (m->size + 4095) / 4096;
    for (u32 p = 0; p < pages; p += 32) {
        u32 b = (u32)m->mem + p * 4096, c = pages - p < 32 ? pages - p : 32, d = 0;
        if (k32_vcall(W98RW_FMAP_DIRTY, &b, &c, &d, NULL, NULL))
            d = ~0u;
        for (u32 i = 0; i < c; i++)
            if (d >> i & 1) {
                u32 at = (p + i) * 4096, n = m->size - at < 4096 ? m->size - at : 4096;
                SetFilePointer(m->file, (LONG)at, NULL, FILE_BEGIN);
                if (!WriteFile(m->file, m->mem + at, n, &put, NULL)) {
                    volatile u8 *b0 = m->mem + at;
                    *b0 = *b0;      /* still to be written */
                    ok = FALSE;
                }
            }
    }
    return ok;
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
        handle_close(m->file);
    if (m->mem) {
        u8 *mem = m->mem;
        m->mem = NULL;                  /* no view any more: VirtualFree takes it */
        VirtualFree(mem, 0, MEM_RELEASE);
    }
    memset(m, 0, sizeof *m);
}

/* Whether addr is in the bytes of a mapping (2: of one with SEC_RESERVE): private is the base of the
 * current process's region that holds addr, or 0. Such pages are not
 * VirtualAlloc's: Windows 98 SE's VirtualFree and VirtualAlloc refuse
 * them and leave the view as it was. */
int map_holds(u32 addr, u32 private)
{
    for (int i = 0; i < MAX_MAPS; i++)
        if (maps[i].refs && maps[i].mem &&
            (maps[i].shared ? addr - (u32)maps[i].mem < maps[i].size : private == (u32)maps[i].mem))
            return 1 + maps[i].reserved;
    return 0;
}

/* Shared views survive CloseHandle, but only until their process exits.
 * Even when another process terminates p, these addresses are shared.
 * File-backed views use private memory in the mapping process. */
void map_proc_end(struct proc *p)
{
    for (int v = 0; v < MAX_VIEWS; v++)
        if (views[v].addr && views[v].owner == p && maps[views[v].map - 1].shared) {
            views[v].addr = NULL;
            map_release((u16)views[v].map);
        }
}

static int map_find(LPCSTR name)
{
    for (int i = 0; i < MAX_MAPS; i++)
        if (maps[i].refs && maps[i].name[0] && same_name(maps[i].name, name))
            return i;
    return -1;
}

int map_has_name(LPCSTR name)
{
    return map_find(name) >= 0;
}

EXPORT HANDLE WINAPI CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect, DWORD hi, DWORD lo,
                                       LPCSTR name)
{
    if (!name_fits(name))
        return NULL;
    if ((!file || file == INVALID_HANDLE_VALUE) && !hi && !(protect & SEC_RESERVE))
        MAKE_ROOM(lo);
    if (name && *name) {
        int at = map_find(name);
        if (at >= 0) {
            HANDLE h = h_new(H_MAP, (u16)(at + 1));
            if (h == INVALID_HANDLE_VALUE)
                return NULL;
            maps[at].refs++;
            SETERR(ERROR_ALREADY_EXISTS);
            return h;
        }
        if (obj_has_name(name))
            return fail_null(ERROR_INVALID_HANDLE);
    }
    int i = 0;
    while (i < MAX_MAPS && maps[i].refs)
        i++;
    if (i == MAX_MAPS || hi)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    struct map *m = &maps[i];
    memset(m, 0, sizeof *m);
    m->file = INVALID_HANDLE_VALUE;
    switch (protect & 0xFF) {
    case PAGE_READWRITE: case PAGE_EXECUTE_READWRITE: m->prot = PAGE_READWRITE; break;
    case PAGE_WRITECOPY: m->prot = PAGE_WRITECOPY; break;   /* changes stay in memory */
    default: m->prot = PAGE_READONLY;
    }
    m->writable = m->prot == PAGE_READWRITE;
    if (file && file != INVALID_HANDLE_VALUE) {
        u32 fs = GetFileSize(file, NULL);
        if (fs == INVALID_FILE_SIZE)
            return NULL;
        if (m->writable && !kio_writable(file))
            return fail_null(ERROR_INVALID_PARAMETER);    /* not opened for writing */
        if (!lo)
            lo = fs;
        if (!lo)
            return fail_null(ERROR_FILE_INVALID);
        if (!DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &m->file, 0, FALSE,
                             DUPLICATE_SAME_ACCESS))
            return NULL;
    } else {
        if (!lo)
            return fail_null(ERROR_INVALID_PARAMETER);
        m->reserved = (protect & SEC_RESERVE) != 0;
        m->mem = VirtualAlloc(NULL, lo, (m->reserved ? 0 : MEM_COMMIT) | MEM_RESERVE | MEM_SHARED_, PAGE_READWRITE);
        if (!m->mem)
            return fail_null(ERROR_NOT_ENOUGH_MEMORY);
        /* the kernel's pages are clear when they are first touched: to
         * touch them all here held the others up until the swap file had
         * taken as much */
        if (!m->reserved && !k32_have_vendor())
            memset(m->mem, 0, lo);
        m->shared = 1;
        m->loaded = 1;
    }
    m->size = lo;
    if (name)
        memcpy(m->name, name, strlen(name) + 1);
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
    if (!name_fits(name))
        return NULL;
    int at = name && *name ? map_find(name) : -1;
    if (at < 0)
        return fail_null(name && *name && obj_has_name(name) ? ERROR_INVALID_HANDLE : ERROR_INVALID_NAME);
    HANDLE h = h_new(H_MAP, (u16)(at + 1));
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    maps[at].refs++;
    return h;
}

/* wait: K32_WAITS() of the exported function */
static LPVOID map_view(u32 wait, HANDLE h, DWORD access, DWORD hi, DWORD lo, SIZE_T n)
{
    int r = h_ref(h, H_MAP);
    if (wait && r > 0 && r <= MAX_MAPS && !maps[r - 1].mem && ROOM_WANTED(maps[r - 1].size)) {
        make_room(maps[r - 1].size);
        r = h_ref(h, H_MAP);            /* others have run */
    }
    if (r <= 0 || r > MAX_MAPS || hi)
        return fail_null(ERROR_INVALID_HANDLE);
    struct map *m = &maps[r - 1];
    /* writing needs a mapping for it, and so does a copy of one's own */
    if (access & FILE_MAP_WRITE ? m->prot != PAGE_READWRITE : (access & FILE_MAP_COPY) && m->prot != PAGE_WRITECOPY)
        return fail_null(ERROR_INVALID_PARAMETER);
    if (lo > m->size || (n && lo + n > m->size))
        return fail_null(ERROR_ACCESS_DENIED);
    if (!m->mem) {
        m->mem = VirtualAlloc(NULL, m->size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!m->mem)
            return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    }
    if (!m->loaded) {
        u32 b = (u32)m->mem, c = (m->size + 4095) / 4096, d = k32_kio_handle(m->file), si = 0, di = m->size;
        if (d && pe_file_pages() && k32_vcall(W98RW_FMAP_MAP, &b, &c, &d, &si, &di) == 0 &&
            c == (m->size + 4095) / 4096) {
            m->paged = 1;
        } else {
            DWORD got = 0;
            SetFilePointer(m->file, 0, NULL, FILE_BEGIN);
            if (!ReadFile(m->file, m->mem, m->size, &got, NULL)) {
                /* no view with zeros, which would be written back */
                DWORD e = GetLastError();
                VirtualFree(m->mem, 0, MEM_RELEASE);
                m->mem = NULL;
                return fail_null(e);
            }
        }
        m->loaded = 1;
    }
    int v = 0;
    while (v < MAX_VIEWS && views[v].addr)
        v++;
    if (v == MAX_VIEWS)
        return fail_null(ERROR_NOT_ENOUGH_MEMORY);
    /* all pages of the mapping can be written once one view could be */
    u8 seen = access & (FILE_MAP_WRITE | FILE_MAP_COPY) ? PAGE_READWRITE : PAGE_READONLY;
    if (seen > m->seen)
        mem_view((u32)m->mem, m->seen = seen);
    views[v].addr = m->mem + lo;
    views[v].map = r;
    views[v].owner = cur;
    m->refs++;
    return views[v].addr;
}

__attribute__((noinline)) EXPORT LPVOID WINAPI MapViewOfFileEx(HANDLE h, DWORD access, DWORD hi, DWORD lo, SIZE_T n, LPVOID want)
{
    return map_view(K32_WAITS(), h, access, hi, lo, n);
}

__attribute__((noinline)) EXPORT LPVOID WINAPI MapViewOfFile(HANDLE h, DWORD access, DWORD hi, DWORD lo, SIZE_T n)
{
    return map_view(K32_WAITS(), h, access, hi, lo, n);
}

EXPORT BOOL WINAPI UnmapViewOfFile(LPCVOID p)
{
    for (int v = 0; v < MAX_VIEWS; v++)
        if (views[v].addr && views[v].owner == cur && views[v].addr == p) {
            int r = views[v].map;
            views[v].addr = NULL;
            map_flush(&maps[r - 1]);
            map_release((u16)r);
            return TRUE;
        }
    return fail(ERROR_INVALID_ADDRESS);
}

EXPORT BOOL WINAPI FlushViewOfFile(LPCVOID p, SIZE_T n)
{
    for (int v = 0; v < MAX_VIEWS; v++)
        if (views[v].addr && views[v].owner == cur && (const u8 *)p >= maps[views[v].map - 1].mem &&
            (const u8 *)p < maps[views[v].map - 1].mem + maps[views[v].map - 1].size) {
            DWORD e = GetLastError();
            BOOL ok = map_flush(&maps[views[v].map - 1]);
            SETERR(e);              /* a failure is not told, as on Windows 98 */
            return ok;
        }
    return FALSE;
}
