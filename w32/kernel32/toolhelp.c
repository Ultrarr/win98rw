/* KERNEL32.DLL for win98rw: Toolhelp32 snapshots of processes, modules,
 * threads and heaps.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include <tlhelp32.h>

/* A snapshot remembers what it was asked for and walks the live tables
 * by position (our choice: the process and module tables are small and
 * a program walks them right after taking the snapshot). Processes are
 * the running Win32 ones, with the process that started each and its
 * running threads; modules those of the one asked for (0: this
 * one), its own first, then the shared DLLs. Threads are those of every
 * process; the heap list has each process's one heap, whose blocks are
 * not listed (Heap32First finds none). */
#define MAX_SNAPS 8
static struct snap { u8 used; DWORD flags, pid; u32 pi, mi, ti, hi; } snaps[MAX_SNAPS];

LOCALCALL void snap_free(u32 i)
{
    if (i < MAX_SNAPS)
        snaps[i].used = 0;
}

static struct snap *snap_get(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o || o->code < SNAP || o->code - SNAP >= MAX_SNAPS) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return &snaps[o->code - SNAP];
}

EXPORT HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags, DWORD pid)
{
    for (u32 i = 0; i < MAX_SNAPS; i++)
        if (!snaps[i].used) {
            HANDLE h = h_new(H_FILE, 0);
            if (h == INVALID_HANDLE_VALUE)
                break;
            handles[(u32)h / 4].code = SNAP + i;
            snaps[i].used = 1;
            snaps[i].flags = flags;
            snaps[i].pid = pid ? pid : cur->pid;
            snaps[i].pi = snaps[i].mi = snaps[i].ti = snaps[i].hi = 0;
            return h;
        }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return INVALID_HANDLE_VALUE;
}

/* the running threads of p, as Windows 98 counts them for cntThreads */
static DWORD proc_threads(struct proc *p)
{
    DWORD n = 0;
    for (u32 i = 0; i < threads_top; i++)
        if (threads[i].state == T_RUN && threads[i].proc == p)
            n++;
    return n ? n : 1;
}

static BOOL proc_entry(HANDLE h, LPPROCESSENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e - MAX_PATH)
        return FALSE;
    if (!(sn->flags & TH32CS_SNAPPROCESS))
        goto none;
    if (first)
        sn->pi = 0;
    while (sn->pi < proc_tab.cap) {
        struct proc *p = &procs[sn->pi++];
        if (p->state != P_RUN)
            continue;
        DWORD size = e->dwSize;
        memset(e, 0, size);
        e->dwSize = size;
        e->cntUsage = 1;
        e->th32ProcessID = p->pid;
        e->th32ParentProcessID = p->parent;
        e->cntThreads = proc_threads(p);
        e->pcPriClassBase = 8;
        const char *path = p->path[0] ? p->path : p->exe ? p->exe->path : "";
        if (size >= sizeof *e)
            lstrcpynA(e->szExeFile, path, MAX_PATH);
        return TRUE;
    }
none:
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Process32First(HANDLE h, LPPROCESSENTRY32 e) { return proc_entry(h, e, 1); }
EXPORT BOOL WINAPI Process32Next(HANDLE h, LPPROCESSENTRY32 e) { return proc_entry(h, e, 0); }

/* the n-th module of p: its own, then the shared DLLs it uses */
static struct module *nth_module(struct proc *p, u32 n, struct module *copy)
{
    if (p == cur) {
        struct module *m = mod_first();
        while (m && n--)
            m = mod_next(m);
        return m;
    }
    /* The list nodes and their name pointers belong to p's address
     * space. Follow the copied links and rebase the name within path. */
    for (struct module *m = p->mods; m; m = copy->next) {
        if (!remote_module(p, m, copy))
            return NULL;
        if (!n--) {
            u32 off = (u32)copy->name - (u32)m->path;
            copy->name = off < sizeof copy->path ? copy->path + off : NULL;
            return copy;
        }
    }
    return n < p->nuses ? p->uses[n] : NULL;
}

static BOOL mod_entry(HANDLE h, LPMODULEENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    struct proc *p = NULL;
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == sn->pid)
            p = &procs[i];
    if (first)
        sn->mi = 0;
    struct module copy;
    struct module *m = p && (sn->flags & TH32CS_SNAPMODULE) ? nth_module(p, sn->mi, &copy) : NULL;
    if (!m) {
        SETERR(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    sn->mi++;
    DWORD size = e->dwSize;
    memset(e, 0, size);
    e->dwSize = size;
    e->th32ModuleID = 1;
    e->th32ProcessID = sn->pid;
    e->GlblcntUsage = e->ProccntUsage = m->refs > 0 ? (DWORD)m->refs : 1;
    e->modBaseAddr = (BYTE *)m->base;
    e->modBaseSize = m->size;
    e->hModule = (HMODULE)m->base;
    lstrcpynA(e->szModule, m->name ? m->name : m->path, sizeof e->szModule);
    lstrcpynA(e->szExePath, m->path, sizeof e->szExePath);
    return TRUE;
}

EXPORT BOOL WINAPI Module32First(HANDLE h, LPMODULEENTRY32 e) { return mod_entry(h, e, 1); }
EXPORT BOOL WINAPI Module32Next(HANDLE h, LPMODULEENTRY32 e) { return mod_entry(h, e, 0); }

static BOOL thread_entry(HANDLE h, LPTHREADENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    if (first)
        sn->ti = 0;
    while ((sn->flags & TH32CS_SNAPTHREAD) && sn->ti < threads_top) {
        struct thread *t = &threads[sn->ti++];
        if (t->state != T_RUN || !t->proc)
            continue;
        DWORD size = e->dwSize;
        memset(e, 0, size);
        e->dwSize = size;
        e->cntUsage = 1;
        e->th32ThreadID = t->tid;
        e->th32OwnerProcessID = t->proc->pid;
        e->tpBasePri = 8;
        e->tpDeltaPri = t->priority;
        return TRUE;
    }
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Thread32First(HANDLE h, LPTHREADENTRY32 e) { return thread_entry(h, e, 1); }
EXPORT BOOL WINAPI Thread32Next(HANDLE h, LPTHREADENTRY32 e) { return thread_entry(h, e, 0); }

static BOOL heaplist_entry(HANDLE h, LPHEAPLIST32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    if (first)
        sn->hi = 0;
    if ((sn->flags & TH32CS_SNAPHEAPLIST) && sn->hi == 0) {
        struct proc *p = NULL;
        for (u32 i = 0; i < proc_tab.cap; i++)
            if (procs[i].state == P_RUN && procs[i].pid == sn->pid)
                p = &procs[i];
        if (p && p->heap) {
            sn->hi++;
            e->th32ProcessID = sn->pid;
            e->th32HeapID = (ULONG_PTR)p->heap;
            e->dwFlags = HF32_DEFAULT;
            return TRUE;
        }
    }
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Heap32ListFirst(HANDLE h, LPHEAPLIST32 e) { return heaplist_entry(h, e, 1); }
EXPORT BOOL WINAPI Heap32ListNext(HANDLE h, LPHEAPLIST32 e) { return heaplist_entry(h, e, 0); }
EXPORT BOOL WINAPI Heap32First(LPHEAPENTRY32 e, DWORD pid, ULONG_PTR id)
{
    (void)e; (void)pid; (void)id;
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}
EXPORT BOOL WINAPI Heap32Next(LPHEAPENTRY32 e)
{
    (void)e;
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Toolhelp32ReadProcessMemory(DWORD pid, LPCVOID base, LPVOID buf, SIZE_T n, SIZE_T *got)
{
    HANDLE p = pid && pid != GetCurrentProcessId() ? OpenProcess(PROCESS_VM_READ, FALSE, pid) : GetCurrentProcess();
    if (!p)
        return FALSE;
    BOOL ok = ReadProcessMemory(p, base, buf, n, got);
    if (p != GetCurrentProcess())
        CloseHandle(p);
    return ok;
}
