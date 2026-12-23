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
    u32 mem_h;
    char name[OBJ_NAME + 1];
} maps[MAX_MAPS];
#define MAX_VIEWS 64
static struct view { u8 *addr; int map; struct proc *owner; } views[MAX_VIEWS];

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
        if (k32_vcall(W98RW_FMAP_DIRTY, &b, &c, &d, NULL, NULL))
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
    if (m->shared)
        dpmi_free(m->mem_h);
    else if (m->mem) {
        u8 *mem = m->mem;
        m->mem = NULL;                  /* no view any more: VirtualFree takes it */
        VirtualFree(mem, 0, MEM_RELEASE);
    }
    memset(m, 0, sizeof *m);
}

/* Whether addr is in the bytes of a mapping: private is the base of the
 * current process's region that holds addr, or 0. Such pages are not
 * VirtualAlloc's: Windows 98 SE's VirtualFree and VirtualAlloc refuse
 * them and leave the view as it was. */
int map_holds(u32 addr, u32 private)
{
    for (int i = 0; i < MAX_MAPS; i++)
        if (maps[i].refs && maps[i].mem &&
            (maps[i].shared ? addr - (u32)maps[i].mem < maps[i].size : private == (u32)maps[i].mem))
            return 1;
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
    if (name && *name) {
        int at = map_find(name);
        if (at >= 0) {
            HANDLE h = h_new(H_MAP, (u16)(at + 1));
            if (h == INVALID_HANDLE_VALUE) {
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return NULL;
            }
            maps[at].refs++;
            SETERR(ERROR_ALREADY_EXISTS);
            return h;
        }
        if (obj_has_name(name)) {
            SETERR(ERROR_INVALID_HANDLE);
            return NULL;
        }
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
    if (at < 0) {
        SETERR(name && *name && obj_has_name(name) ? ERROR_INVALID_HANDLE : ERROR_INVALID_NAME);
        return NULL;
    }
    HANDLE h = h_new(H_MAP, (u16)(at + 1));
    if (h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return NULL;
    }
    maps[at].refs++;
    return h;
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
        if (d && pe_file_pages() && k32_vcall(W98RW_FMAP_MAP, &b, &c, &d, &si, &di) == 0 &&
            c == (m->size + 4095) / 4096) {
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
    views[v].owner = cur;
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
        if (views[v].addr && views[v].owner == cur && views[v].addr == p) {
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
        if (views[v].addr && views[v].owner == cur && (const u8 *)p >= maps[views[v].map - 1].mem &&
            (const u8 *)p < maps[views[v].map - 1].mem + maps[views[v].map - 1].size) {
            map_flush(&maps[views[v].map - 1]);
            return TRUE;
        }
    return FALSE;
}
