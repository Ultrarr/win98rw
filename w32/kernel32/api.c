/* KERNEL32.DLL for win98rw: the core of the Win32 API: the handle table
 * and CloseHandle, the process's own modules, command line and
 * environment, errors, the version, strings, pointer checks, and the
 * start of the API and of a program.
 *
 * Each other subject has its file: files file.c, names, directories and
 * drives path.c, devices device.c, memory mem.c, the clock time.c,
 * processes proc.c and their start start.c, threads thread.c, the console
 * console.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/devices.h"
#include "../../common/vendor/files.h"
#include "../../common/vendor/process.h"

void pe_init_self(void);

/* what each process has for itself (its standard handles: cur->std_h) */
#define env_block (cur->env)
int k32_trace_on(void);

/* -------------------------------------------------------------- handles */

/* handles grow on demand (dyntab.h) up to MAX_HANDLES: a handle is its
 * index times 4 and stays a 16-bit value, as Windows 98's are */
#define MAX_HANDLES 16384

struct dyntab h_tab = DYNTAB_INIT(struct hobj, MAX_HANDLES);
static u32 h_low = 4;               /* no handle below this one is free */
static u32 h_top = 4;               /* none from here on was ever used: scans stop here */

HANDLE h_new_code(u8 type, u16 ref, u32 code)
{
    u32 i = h_low;
    while (i < h_cap && handles[i].type != H_FREE)
        i++;
    if (i >= h_cap && !tab_grow(&h_tab, i + 1))
        return fail_handle(ERROR_TOO_MANY_OPEN_FILES);
    h_low = i + 1;
    if (h_low > h_top)
        h_top = h_low;
    handles[i].type = type;
    handles[i].owner = (u8)(cur - procs);
    handles[i].dos = ref;
    handles[i].code = code;
    handles[i].inherit = 0;
    return (HANDLE)(i * 4);
}

LOCALCALL void h_free(struct hobj *o)
{
    o->type = H_FREE;
    if ((u32)(o - handles) < h_low)
        h_low = (u32)(o - handles);
}

/* ------------------------------------------------ inherited file handles
 *
 * There is one table of handles, so an inherited handle is the parent's
 * own entry. Which processes have inherited which file handles, and not
 * closed them yet, is a list in the shared heap. When the process that
 * owns the entry closes it, one of the others takes it over. */
static struct heir { struct heir *next; struct hobj *o; struct proc *p; } *heirs;

static struct heir **heir_at(const struct hobj *o, const struct proc *p)
{
    struct heir **at = &heirs;
    while (*at && ((*at)->o != o || (*at)->p != p))
        at = &(*at)->next;
    return at;
}

static void heir_drop(struct heir **at)
{
    struct heir *e = *at;
    *at = e->next;
    HeapFree(W98RW_SharedHeap(), 0, e);
}

static int heir_add(struct hobj *o, struct proc *p)
{
    if (*heir_at(o, p))
        return 1;
    struct heir *e = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *e);
    if (!e)
        return 0;
    *e = (struct heir){ heirs, o, p };
    heirs = e;
    return 1;
}

/* p, which cur starts with bInheritHandles, gets the file handles cur has
 * that can be inherited, and its standard ones anyway. 0: no memory */
int heirs_new(struct proc *p)
{
    for (u32 i = 4; i < h_top; i++) {
        struct hobj *o = &handles[i];
        if (o->type == H_FILE && o->code == KIO && o->inherit && (&procs[o->owner] == cur || *heir_at(o, cur)) &&
            !heir_add(o, p))
            return 0;
    }
    for (u32 i = 0; i < 3; i++) {
        struct hobj *o = h_file(p->std_h[i], KIO);
        if (o && &procs[o->owner] != p && !heir_add(o, p))
            return 0;
    }
    return 1;
}

void heirs_end(struct proc *p)
{
    for (struct heir **at = &heirs; *at;)
        if ((*at)->p == p)
            heir_drop(at);
        else
            at = &(*at)->next;
}

/* Process p has closed a handle to kernel file kh, which others may have
 * still. The ranges it locked go with the last one it has. closing: the
 * entry that goes, or NULL. */
static void ranges_left(u32 kh, struct proc *p, const struct hobj *closing)
{
    for (u32 i = 4; i < h_top; i++) {
        const struct hobj *o = &handles[i];
        if (o != closing && o->type == H_FILE && o->code == KIO && o->dos == kh && &procs[o->owner] == p)
            return;
    }
    for (const struct heir *e = heirs; e; e = e->next)
        if (e->p == p && e->o->dos == kh)
            return;
    kio_range(kh, W98RW_RANGE_LEAVE, p->as, 0);
}

/* the owner of o closes it: another process that has it owns it now, or 0 */
static int heir_takes(struct hobj *o)
{
    struct heir **at = &heirs;
    while (*at && (*at)->o != o)
        at = &(*at)->next;
    if (!*at)
        return 0;
    struct proc *was = &procs[o->owner];
    o->owner = (u8)((*at)->p - procs);
    heir_drop(at);
    ranges_left(o->dos, was, NULL);
    return 1;
}

/* p ends: its handles are closed, its memory goes with its address space */
void api_proc_end(struct proc *p)
{
    if (cwd_owner == p)
        cwd_owner = NULL;           /* DOS stays in a directory nobody claims */
    dosvm_proc_end(p);
    map_proc_end(p);
    mem_proc_end(p);
    thunk_proc_end(p);
    heirs_end(p);
    for (u32 i = 4; i < h_top; i++)
        if (handles[i].type != H_FREE && handles[i].owner == (u8)(p - procs)) {
            if (handles[i].type == H_FIND)
                FindClose((HANDLE)(i * 4));
            else
                handle_close((HANDLE)(i * 4));
        }
    kio_range(0, W98RW_RANGE_GONE, p->as, 0);   /* those locked through what it inherited */
}

LOCALCALL struct hobj *h_at(HANDLE h)
{
    u32 i = (u32)h / 4;
    return (u32)h & 3 || i >= h_cap ? NULL : &handles[i];
}

LOCALCALL struct hobj *h_get(HANDLE h, u8 type)
{
    struct hobj *o = h_at(h);
    return o && o->type == type ? o : fail_null(ERROR_INVALID_HANDLE);
}

LOCALCALL struct hobj *h_file(HANDLE h, u32 code)
{
    struct hobj *o = h_at(h);
    return o && o->type == H_FILE && o->code == code ? o : NULL;
}

/* the reference of handle h of type type (0 when it is none), or -1 */
int h_ref(HANDLE h, u8 type)
{
    struct hobj *o = h_at(h);
    return o && o->type == type ? o->dos : -1;
}

/* DuplicateHandle: the same object, for process owner */
HANDLE h_dup(HANDLE h, struct proc *owner)
{
    struct hobj *o = h_at(h);
    if (!o || o->type == H_FREE || o->type == H_FIND)
        return NULL;
    HANDLE n = h_new_code(o->type, o->dos, o->code);
    if (n == INVALID_HANDLE_VALUE)
        return NULL;
    o = &handles[(u32)n / 4];
    o->owner = (u8)(owner - procs);
    if (o->type == H_FILE && (o->code == WDM || o->code == VXD)) {     /* a device's file: one handle only */
        h_free(o);
        return NULL;
    }
    if (o->type == H_FILE && o->code == KIO) {     /* one more reference to the kernel's */
        if (k32_vcall1(W98RW_FS_ADDREF, o->dos)) {
            h_free(o);
            return NULL;
        }
    } else if (o->type == H_FILE && o->dos > 2) {     /* a DOS handle of its own (INT 21h/45h) */
        struct rm r = { 0 };
        r.eax = 0x4500; r.ebx = o->dos;
        if (dos(&r)) {
            h_free(o);
            return NULL;
        }
        o->dos = (u16)r.eax;
    }
    if (o->type == H_FILE && !file_duplicated(h, n)) {
        handle_close(n);
        return NULL;
    }
    if (o->type == H_PROC && o->dos)
        procs[o->dos - 1].refs++;
    if (o->type >= H_THREAD)
        obj_addref(o->type, o->dos);
    return n;
}

int con_obj(HANDLE h) { return h_ref(h, H_CON); }

HANDLE con_handle(int obj)
{
    return h_new(H_CON, (u16)obj);
}

EXPORT HANDLE WINAPI GetStdHandle(DWORD n)
{
    if (n >= (DWORD)-12 && n <= (DWORD)-10)
        return cur->std_h[(DWORD)-10 - n];
    return fail_handle(ERROR_INVALID_PARAMETER);
}

EXPORT BOOL WINAPI SetStdHandle(DWORD n, HANDLE h)
{
    if (n >= (DWORD)-12 && n <= (DWORD)-10) {
        cur->std_h[(DWORD)-10 - n] = h;
        return TRUE;
    }
    return FALSE;
}

BOOL handle_close(HANDLE h)
{
    struct hobj *o = h_at(h);
    u8 t = o ? o->type : H_FREE;
    if (t == H_CON || t == H_PROC || t >= H_THREAD) {
        if (t == H_CON)
            con_close(o->dos);
        h_free(o);
        if (t == H_PROC && o->dos)
            proc_release(&procs[o->dos - 1]);
        else if (t >= H_THREAD)
            obj_release(t, o->dos);
        return TRUE;
    }
    if (t != H_FILE)
        return fail(ERROR_INVALID_HANDLE);
    if (o->code >= SNAP) {
        snap_free(o->code - SNAP);
        o->code = 0;
        h_free(o);
        return TRUE;
    }
    if (o->code == WDM) {
        u32 b = wdm_handle(o);
        wdm_forget(b);
        k32_vcall1(W98RW_WDM_CLOSE, b);
    } else if (o->code == VXD)
        k32_vcall1(W98RW_VXD_CLOSE, o->dos);
    else if (o->code == KIO) {
        if (heir_takes(o))
            return TRUE;
        if (kio_close(o->dos))
            ranges_left(o->dos, &procs[o->owner], o);
    } else if (o->dos > 2) {
        struct rm r = { 0 };
        r.eax = 0x3E00; r.ebx = o->dos;
        dos(&r);
    }
    o->code = 0;
    h_free(o);
    file_closed(h);
    return TRUE;
}

/* p closes h. A file handle that it inherited is still another process's.
 * One that p has not, or has closed already, is no handle to it when that
 * can be told: its parent's, or one that can be inherited. (The shared
 * DLLs close what they opened in other processes.) */
BOOL handle_close_by(struct proc *p, HANDLE h)
{
    struct hobj *o = h_file(h, KIO);
    if (o && &procs[o->owner] != p) {
        struct heir **at = heir_at(o, p);
        if (*at) {
            heir_drop(at);
            ranges_left(o->dos, p, NULL);
            return TRUE;
        }
        const struct proc *owner = &procs[o->owner];
        if (owner->state == P_RUN && (o->inherit || owner->pid == p->parent))
            return fail(ERROR_INVALID_HANDLE);
    }
    return handle_close(h);
}

__attribute__((noinline)) EXPORT BOOL WINAPI CloseHandle(HANDLE h)
{
    u32 wait = K32_WAITS();
    CLOSE_AHEAD(h, wait);
    BOOL ok = handle_close_by(cur, h);
    FLUSH_BEHIND(wait);
    return ok;
}

/* ------------------------------------------------------ process, modules */

EXPORT LPSTR WINAPI GetCommandLineA(void) { return cur->cmdline; }

/* real on Windows 98, unlike most W calls (Unreal reads its options from
 * it): a copy made at the first call and the same one from then on */
EXPORT LPWSTR WINAPI GetCommandLineW(void)
{
    if (!cur->cmdline_w) {
        int n = MultiByteToWideChar(CP_ACP, 0, cur->cmdline, -1, NULL, 0);
        WCHAR *w = HeapAlloc(GetProcessHeap(), 0, n * sizeof *w);
        if (!w)
            return NULL;
        MultiByteToWideChar(CP_ACP, 0, cur->cmdline, -1, w, n);
        if (InterlockedCompareExchangePointer((void **)&cur->cmdline_w, w, NULL))
            release(w);
    }
    return cur->cmdline_w;
}

EXPORT DECLSPEC_NORETURN VOID WINAPI ExitProcess(UINT code)
{
    end_ahead(K32_WAITS());
    /* DDRAW gives the screen back while the display driver's own DLLs, which
     * it loaded and which are detached before it, still work */
    for (struct module *m = cur->mods; m; m = m->next) {
        u32 fn = m->sys && !stricmp_(m->name, "DDRAW.DLL") && m->attached
                     ? pe_export(m, "W98RW_ProcessLeaves", 0) : 0;
        if (fn) {
            ((void (WINAPI *)(void))fn)();
            break;
        }
    }
    /* DLL_PROCESS_DETACH, the process's own DLLs in the reverse order of
     * their attach, as Windows does: a DLL is attached after the DLLs it
     * imports, so it is detached while they still work (MechWarrior 2's
     * MW2SHELL.DLL frees memory into its MSVCRT.DLL's heap). Loaded is not
     * attached: the module list is in load order, and a DLL is loaded
     * before its imports. The shared ones (attached once, by whoever
     * loaded them first) only when the first process ends, with all */
    cur->detaching++;                   /* none is unmapped from here on */
    for (;;) {
        struct module *last = NULL;
        for (struct module *m = cur->mods; m; m = m->next)
            if (m->is_dll && m->entry && m->attached && (!last || m->attach_seq > last->attach_seq))
                last = m;
        if (!last)
            break;
        last->attached = 0;
        ((BOOL (WINAPI *)(HINSTANCE, DWORD, LPVOID))last->entry)((HINSTANCE)last->base, DLL_PROCESS_DETACH, (LPVOID)1);
    }
    if (cur != procs)
        proc_exit(code);
    for (struct module *m = shared_mods; m; m = m->next)
        if (m->is_dll && m->entry && m != k32_mod && m->attached)
            ((BOOL (WINAPI *)(HINSTANCE, DWORD, LPVOID))m->entry)((HINSTANCE)m->base, DLL_PROCESS_DETACH, (LPVOID)1);
    con_exit();
    k32_exit_to_dos(code & 0xFF);
}

/* ------------------------------------------------------------ processes */

struct proc *proc_of(HANDLE h)
{
    int r = h_ref(h, H_PROC);
    return r > 0 ? &procs[r - 1] : NULL;
}

LOCALCALL struct proc *proc_by_pid(DWORD pid)
{
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == pid)
            return &procs[i];
    return NULL;
}

EXPORT BOOL WINAPI TerminateProcess(HANDLE p, UINT code)
{
    end_ahead(K32_WAITS());
    if (p == GetCurrentProcess())
        proc_exit(code);
    struct proc *q = proc_of(p);
    if (!q)
        return fail(ERROR_INVALID_HANDLE);
    proc_kill(q, code);
    return TRUE;
}

EXPORT HANDLE WINAPI GetCurrentProcess(void) { return (HANDLE)0x7FFFFFFF; }

EXPORT DWORD WINAPI GetCurrentProcessId(void) { return cur->pid; }

/* A handle to a running Win32 process, found by its id (the shell's and
 * installers' way to wait for a program another one started) */
EXPORT HANDLE WINAPI OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    (void)access; (void)inherit;
    struct proc *p = proc_by_pid(pid);
    if (!p)
        return fail_null(ERROR_INVALID_PARAMETER);
    HANDLE h = h_new(H_PROC, (u16)(p - procs + 1));
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    p->refs++;
    return h;
}

/* Only the process's own memory: the others' address spaces are not
 * mapped while it runs */
static BOOL own_memory(HANDLE p, LPVOID to, LPCVOID from, SIZE_T n, SIZE_T *done)
{
    if (done)
        *done = 0;
    if (p != GetCurrentProcess() && proc_of(p) != cur)
        return fail(ERROR_ACCESS_DENIED);
    if (n && k32_probe_copy(to, from, n))
        return fail(ERROR_NOACCESS);         /* Windows 98's answer: ERROR_NOACCESS (998) */
    if (done)
        *done = n;
    return TRUE;
}

/* another process's memory: the kernel copies between the address
 * spaces (vendor API 324h), up to the first page that is not there */
static BOOL other_memory(HANDLE p, u32 src, u32 dst, SIZE_T n, SIZE_T *done, int write)
{
    if (done)
        *done = 0;
    struct proc *q = proc_of(p);
    if (!q)
        return fail(ERROR_INVALID_HANDLE);
    if (q->state != P_RUN || !q->as_live)
        return fail(ERROR_ACCESS_DENIED);
    u32 as = q->as, c = n, w = (u32)write;
    if (n && k32_vcall(W98RW_COPY_PROCESS_MEMORY, &as, &c, &w, &src, &dst))
        return fail(ERROR_INVALID_HANDLE);
    if (n && c != n) {
        if (done)
            *done = c;
        return fail(ERROR_NOACCESS);
    }
    if (done)
        *done = n;
    return TRUE;
}

static int is_other(HANDLE p)
{
    return p != GetCurrentProcess() && proc_of(p) && proc_of(p) != cur && k32_have_vendor();
}

EXPORT BOOL WINAPI ReadProcessMemory(HANDLE p, LPCVOID addr, LPVOID buf, SIZE_T n, SIZE_T *done)
{
    if (is_other(p))
        return other_memory(p, (u32)addr, (u32)buf, n, done, 0);
    return own_memory(p, buf, addr, n, done);
}

EXPORT BOOL WINAPI WriteProcessMemory(HANDLE p, LPVOID addr, LPCVOID buf, SIZE_T n, SIZE_T *done)
{
    if (is_other(p))
        return other_memory(p, (u32)buf, (u32)addr, n, done, 1);
    return own_memory(p, addr, buf, n, done);
}

/* win98rw, for USER32's WaitForInputIdle: the id of the running process
 * behind a handle, 0 if it has ended or is no Win32 process */
EXPORT DWORD WINAPI W98RW_ProcessId(HANDLE p)
{
    if (p == GetCurrentProcess())
        return cur->pid;
    struct proc *q = h_get(p, H_PROC) ? proc_of(p) : NULL;
    return q && q->state == P_RUN ? q->pid : 0;
}

/* win98rw, for USER32's foreground lock: the process that started
 * running process pid, 0 if none or pid has ended */
EXPORT DWORD WINAPI W98RW_ProcessParent(DWORD pid)
{
    struct proc *p = proc_by_pid(pid);
    return p ? p->parent : 0;
}

/* the same: when running process pid was started (GetTickCount), FALSE
 * if it has ended */
EXPORT BOOL WINAPI W98RW_ProcessStart(DWORD pid, DWORD *ms)
{
    struct proc *p = proc_by_pid(pid);
    if (p)
        *ms = p->start_ms;
    return p != NULL;
}

EXPORT BOOL WINAPI GetExitCodeProcess(HANDLE p, LPDWORD c)
{
    if (p == GetCurrentProcess()) {
        *c = STILL_ACTIVE;
        return TRUE;
    }
    struct hobj *o = h_get(p, H_PROC);
    if (!o)
        return FALSE;
    struct proc *q = proc_of(p);
    *c = !q ? o->code : q->state == P_RUN ? STILL_ACTIVE : q->exit_code;
    return TRUE;
}

HMODULE k32_module_handle(LPCSTR name, u32 caller)
{
    if (!name)
        return (HMODULE)exe_mod->base;
    struct module *m = pe_find(name, pe_sys_code(caller));
    if (!m)
        return fail_null(ERROR_MOD_NOT_FOUND);
    return (HMODULE)m->base;
}

#define CALLER() ((u32)__builtin_return_address(0))
__attribute__((noinline)) EXPORT HMODULE WINAPI GetModuleHandleA(LPCSTR name)
{
    return k32_module_handle(name, CALLER());
}

EXPORT DWORD WINAPI GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD n)
{
    struct module *m = h ? mod_by_base((u32)h) : exe_mod;
    if (!m || !n)
        return 0;
    u32 l = strlen(m->path);
    if (l >= n)
        l = n - 1;
    memcpy(buf, m->path, l);
    buf[l] = 0;
    return l;
}

__attribute__((noinline)) EXPORT HMODULE WINAPI GetModuleHandleW(LPCWSTR name)
{
    char n[128];
    if (!name)
        return k32_module_handle(NULL, 0);
    u32 i = 0;
    for (; name[i] && i < sizeof n - 1; i++)
        n[i] = name[i] < 128 ? (char)name[i] : '?';
    n[i] = 0;
    return k32_module_handle(n, CALLER());
}

/* caller: where it was called from. One of our own system DLLs gets system
 * DLLs, but for a DLL that it loads on a program's behalf (OLE32's servers):
 * those come with LOAD_WITH_ALTERED_SEARCH_PATH. */
HMODULE k32_load_library(LPCSTR name, u32 caller, DWORD flags)
{
    DWORD err = 0, last = GetLastError();
    int altered = (flags & LOAD_WITH_ALTERED_SEARCH_PATH) != 0;
    const char *b = name, *dir = NULL;
    for (const char *p = name; altered && p && *p; p++)
        if (is_sep(*p))
            b = p + 1;
    if (b != name)                      /* its folder is searched for its imports */
        dir = name;
    /* what the load reads comes into the disk cache first, while others
     * may still run (pe.c) */
    if (caller < SHARED_ARENA && name && !cur->static_load)
        pe_ahead(name, dir ? dir : exe_mod ? exe_mod->path : NULL);
    /* one thread of a process at a time: a DllMain can be preempted, and
     * a load that fails takes back what it loaded */
#ifdef K32_LOADER_TRACE
    int trace = name && !stricmp_(name, "C:\\WAITDLL.DLL");
    u32 start = trace ? (u32)k32_counts() : 0;
#endif
    EnterCriticalSection(&cur->loader);
#ifdef K32_LOADER_TRACE
    u32 wait = trace ? (u32)k32_counts() - start : 0;
#endif
    u8 was = cur->static_load;
    cur->static_load = 0;              /* a DllMain's own LoadLibrary */
    struct module *m = name ? pe_load_as(name, &err, !altered && pe_sys_code(caller) == 2, dir) : NULL;
    cur->static_load = was;
#ifdef K32_LOADER_TRACE
    int refs = trace && m ? m->refs : 0;
#endif
    LeaveCriticalSection(&cur->loader);
#ifdef K32_LOADER_TRACE
    if (trace)
        klog("LOADTRACE load tid=%u wait_pit=%u refs=%d\r\n", k32_self()->tid, wait, refs);
#endif
    if (!m) {
        if (err == ERROR_FILE_NOT_FOUND)
            err = ERROR_DLL_NOT_FOUND;
        else if (err == ERROR_SHARING_VIOLATION)
            err = ERROR_FILE_NOT_FOUND;     /* a program has the file open for writing, or for itself */
        SETERR(err ? err : ERROR_MOD_NOT_FOUND);
        if (k32_trace_on())
            note("k32: LoadLibrary %s: error %u\r\n", name ? name : "", (unsigned)(err ? err : ERROR_MOD_NOT_FOUND));
        return NULL;
    }
    SETERR(last);
    return (HMODULE)m->base;
}

__attribute__((noinline)) EXPORT HMODULE WINAPI LoadLibraryA(LPCSTR name) { return k32_load_library(name, CALLER(), 0); }

__attribute__((noinline)) EXPORT HMODULE WINAPI LoadLibraryExA(LPCSTR name, HANDLE f, DWORD flags)
{
    (void)f;
    return k32_load_library(name, CALLER(), flags);
}

EXPORT BOOL WINAPI FreeLibrary(HMODULE h)
{
    struct module *m = mod_by_base((u32)h);
    if (!m)
        return fail(ERROR_INVALID_HANDLE);
#ifdef K32_LOADER_TRACE
    int trace = !stricmp_(m->path, "C:\\WAITDLL.DLL");
    u32 start = trace ? (u32)k32_counts() : 0;
#endif
    EnterCriticalSection(&cur->loader);
#ifdef K32_LOADER_TRACE
    u32 wait = trace ? (u32)k32_counts() - start : 0;
#endif
    BOOL ok = pe_free(m);
    LeaveCriticalSection(&cur->loader);
#ifdef K32_LOADER_TRACE
    if (trace)
        klog("LOADTRACE free tid=%u wait_pit=%u\r\n", k32_self()->tid, wait);
#endif
    if (!ok)
        SETERR(ERROR_INVALID_HANDLE);
    return ok;
}

EXPORT FARPROC WINAPI GetProcAddress(HMODULE h, LPCSTR name)
{
    struct module *m = mod_by_base((u32)h);
    u32 a = 0;
    if (m && (u32)name < 0x10000 && m == k32_mod)
        return fail_null(ERROR_NOT_SUPPORTED);    /* Windows 98 gives none of KERNEL32's own by ordinal */
    if (m)
        a = (u32)name < 0x10000 ? pe_export(m, NULL, (u32)name) : pe_export(m, name, 0);
    if (!a) {
        SETERR(ERROR_PROC_NOT_FOUND);
        if (k32_trace_on()) {
            if ((u32)name < 0x10000)
                note("k32: GetProcAddress %s!#%u: not found\r\n", m ? m->name : "?", (unsigned)(u32)name);
            else
                note("k32: GetProcAddress %s!%s: not found\r\n", m ? m->name : "?", name);
        }
    }
    return (FARPROC)a;
}

EXPORT BOOL WINAPI DisableThreadLibraryCalls(HMODULE h) { (void)h; return TRUE; }

/* What CreateProcess was given, as it was given: Windows 98 changes neither
 * cb nor fields whose flag is not set (tools/startprob) */
EXPORT VOID WINAPI GetStartupInfoA(LPSTARTUPINFOA si)
{
    if (cur->si) {
        *si = *cur->si;
        return;
    }
    memset(si, 0, sizeof *si);
    si->cb = sizeof *si;
}

/* Windows 98 only fails it (error 120) and leaves the caller's structure as
 * it was; here it is filled in, without the strings (NULL) */
EXPORT VOID WINAPI GetStartupInfoW(LPSTARTUPINFOW si)
{
    STARTUPINFOA a;
    GetStartupInfoA(&a);
    memset(si, 0, sizeof *si);
    si->cb = sizeof *si;
    si->dwX = a.dwX;
    si->dwY = a.dwY;
    si->dwXSize = a.dwXSize;
    si->dwYSize = a.dwYSize;
    si->dwXCountChars = a.dwXCountChars;
    si->dwYCountChars = a.dwYCountChars;
    si->dwFillAttribute = a.dwFillAttribute;
    si->dwFlags = a.dwFlags;
    si->wShowWindow = a.wShowWindow;
    si->hStdInput = a.hStdInput;
    si->hStdOutput = a.hStdOutput;
    si->hStdError = a.hStdError;
}

EXPORT LPSTR WINAPI GetEnvironmentStrings(void) { return env_block; }
/* in mingw's headers GetEnvironmentStringsA is a macro for this one */
__asm__(".section .drectve\n .ascii \" -export:GetEnvironmentStringsA=GetEnvironmentStrings@0\"\n .text");
EXPORT BOOL WINAPI FreeEnvironmentStringsA(LPSTR p) { (void)p; return TRUE; }

/* the value if e, "NAME=value" of the block, is the variable name (l
 * characters, any case), else NULL */
static const char *env_value(const char *e, LPCSTR name, u32 l)
{
    u32 i = 0;
    while (i < l && e[i] && ((e[i] ^ name[i]) & 0xDF) == 0)
        i++;
    return i == l && e[l] == '=' ? e + l + 1 : NULL;
}

EXPORT DWORD WINAPI GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n)
{
    u32 l = strlen(name);
    for (char *e = env_block; *e; e += strlen(e) + 1) {
        const char *v = env_value(e, name, l);
        if (v)
            return text_give(v, buf, n);
    }
    /* a win98rw setting that is not SET: the registry's (docs/SETTINGS.md) */
    char rv[260];
    if (l > 6 && !cfg_strnicmp(name, "W98RW_", 6) && k32_setting(name + 6, rv, sizeof rv))
        return text_give(rv, buf, n);
    return fail(ERROR_ENVVAR_NOT_FOUND);
}

int env_is(const char *name, const char *v)
{
    char b[8];
    DWORD n = GetEnvironmentVariableA(name, b, sizeof b);
    return n && n < sizeof b && !stricmp_(b, v);
}

/* %NAME% is replaced by the variable's value; a name that is not set is
 * left as it is. Returns the characters needed, with the 0. */
EXPORT DWORD WINAPI ExpandEnvironmentStringsA(LPCSTR src, LPSTR dst, DWORD n)
{
    DWORD k = 0;
#define PUT(c) do { if (k < n) dst[k] = (c); k++; } while (0)
    while (*src) {
        const char *e = src + 1;
        if (*src == '%')
            while (*e && *e != '%')
                e++;
        if (*src == '%' && *e == '%' && e > src + 1) {
            char name[256], val[1024];
            u32 l = (u32)(e - src - 1);
            if (l < sizeof name) {
                memcpy(name, src + 1, l);
                name[l] = 0;
                DWORD vl = GetEnvironmentVariableA(name, val, sizeof val);
                if (vl && vl < sizeof val) {
                    for (DWORD i = 0; i < vl; i++)
                        PUT(val[i]);
                    src = e + 1;
                    continue;
                }
            }
            for (const char *c = src; c <= e; c++)
                PUT(*c);
            src = e + 1;
            continue;
        }
        PUT(*src);
        src++;
    }
    PUT(0);
#undef PUT
    if (k > n && n)
        dst[n - 1] = 0;
    return k;
}

/* The variables start as DOS's block; the first change moves them to a
 * block of the process's own in the shared heap (a child is given a copy
 * of it), rebuilt on every change. */
EXPORT BOOL WINAPI SetEnvironmentVariableA(LPCSTR name, LPCSTR val)
{
    u32 l = name ? strlen(name) : 0, size = 2;
    if (!l)
        return fail(ERROR_INVALID_PARAMETER);
    for (const char *e = env_block; *e; e += strlen(e) + 1)
        size += strlen(e) + 1;
    if (val)
        size += l + 1 + strlen(val) + 1;
    char *nb = HeapAlloc(W98RW_SharedHeap(), 0, size), *d = nb;
    if (!nb)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    for (const char *e = env_block; *e; e += strlen(e) + 1) {
        u32 el = strlen(e);
        if (env_value(e, name, l))
            continue;               /* the old value */
        memcpy(d, e, el + 1);
        d += el + 1;
    }
    if (val) {
        memcpy(d, name, l);
        d[l] = '=';
        strcpy_(d + l + 1, val);
        d += l + 1 + strlen(val) + 1;
    }
    d[0] = d[1] = 0;
    if (cur->env_own)
        HeapFree(W98RW_SharedHeap(), 0, cur->env);
    cur->env = nb;
    cur->env_own = 1;
    return TRUE;
}

/* ------------------------------------------------------- texts and numbers */

LOCALCALL DWORD text_give(const char *s, LPSTR buf, DWORD n)
{
    u32 l = strlen(s);
    if (l + 1 > n)
        return l + 1;
    memcpy(buf, s, l + 1);
    return l;
}

LOCALCALL u32 dec_text(char *b, u32 v)
{
    char d[10];
    u32 k = 0, n = 0;
    do
        d[k++] = (char)('0' + v % 10);
    while (v /= 10);
    while (k)
        b[n++] = d[--k];
    b[n] = 0;
    return n;
}

LOCALCALL const char *dec_read(const char *p, u32 *v)
{
    u32 n = 0;
    while (*p >= '0' && *p <= '9')
        n = n * 10 + (u32)(*p++ - '0');
    *v = n;
    return p;
}

/* ------------------------------------------------------------ errors, misc */

EXPORT DWORD WINAPI GetLastError(void) { return last_error; }
EXPORT VOID WINAPI SetLastError(DWORD e) { last_error = e; }
LOCALCALL BOOL fail(DWORD e) { SETERR(e); return FALSE; }
LOCALCALL DWORD fail_all(DWORD e) { SETERR(e); return ~0u; }
LOCALCALL BOOL no_error(DWORD e) { return e ? fail(e) : TRUE; }
EXPORT UINT WINAPI SetErrorMode(UINT m) { UINT o = cur->error_mode; cur->error_mode = m; return o; }

EXPORT DWORD WINAPI GetVersion(void) { return 0xC0000A04; }   /* 4.10, Windows 9x */

EXPORT BOOL WINAPI GetVersionExA(LPOSVERSIONINFOA v)
{
    if (v->dwOSVersionInfoSize < sizeof(OSVERSIONINFOA))
        return FALSE;
    v->dwMajorVersion = 4;
    v->dwMinorVersion = 10;
    v->dwBuildNumber = 0x040A07CE;  /* 4.10.1998 */
    v->dwPlatformId = VER_PLATFORM_WIN32_WINDOWS;
    memset(v->szCSDVersion, 0, sizeof v->szCSDVersion);
    v->szCSDVersion[0] = ' ';
    return TRUE;
}

/* 1 ms steps from the kernel's clock (Windows 98 counts in 1 ms steps too) */
EXPORT DWORD WINAPI GetTickCount(void) { return k32_ms(); }

/* the PIT's input clock, as Windows 98 reports on PCs without a usable TSC */
EXPORT BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1193182; return TRUE; }
EXPORT BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *c) { c->QuadPart = (LONGLONG)k32_counts(); return TRUE; }

EXPORT VOID WINAPI GetSystemInfo(LPSYSTEM_INFO si)
{
    memset(si, 0, sizeof *si);
    si->dwPageSize = 4096;
    si->lpMinimumApplicationAddress = (LPVOID)0x400000;
    si->lpMaximumApplicationAddress = (LPVOID)0x7FFFFFFF;
    si->dwActiveProcessorMask = 1;
    si->dwNumberOfProcessors = 1;
    si->dwAllocationGranularity = 0x10000;
    /* The loader requires at least a 486. Some have no CPUID. */
    u32 sig = k32_cpu_sig, family = sig ? (sig >> 8) & 15 : 4;
    u32 model = (sig >> 4) & 15, step = sig & 15;
    if (family == 6 || family == 15)
        model |= (sig >> 12) & 0xF0;
    if (family == 15)
        family += (sig >> 20) & 255;
    si->dwProcessorType = family == 4 ? PROCESSOR_INTEL_486 : PROCESSOR_INTEL_PENTIUM;
    si->wProcessorLevel = (WORD)family;
    if (family >= 5)
        si->wProcessorRevision = (WORD)((model << 8) | step);
    else if (sig && model <= 5)
        si->wProcessorRevision = (WORD)(0xFFA0 + (model << 4) + step);
}

/* The lstr calls take bad pointers without a fault, as Windows 98's do
 * (they have an exception handler): 0 or NULL */
EXPORT int WINAPI lstrlenA(LPCSTR s)
{
    int n = s ? k32_probe_strlen(s, 0) : 0;
    return n < 0 ? 0 : n;
}
EXPORT LPSTR WINAPI lstrcpyA(LPSTR d, LPCSTR s)
{
    int n = d && s ? k32_probe_strlen(s, 0) : -1;
    return n < 0 || k32_probe_copy(d, s, (u32)n + 1) ? NULL : d;
}
EXPORT LPSTR WINAPI lstrcatA(LPSTR d, LPCSTR s)
{
    int dn = d && s ? k32_probe_strlen(d, 0) : -1, n = dn < 0 ? -1 : k32_probe_strlen(s, 0);
    return n < 0 || k32_probe_copy(d + dn, s, (u32)n + 1) ? NULL : d;
}

EXPORT LPSTR WINAPI lstrcpynA(LPSTR d, LPCSTR s, int n)
{
    int i = 0;
    for (; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    if (n > 0)
        d[i] = 0;
    return d;
}


/* Each page of the range is touched, a fault answers TRUE (k32_probe_copy) */
static BOOL bad_byte(u32 a, int write)
{
    u8 t;
    return k32_probe_copy(&t, (const void *)a, 1) || (write && k32_probe_copy((void *)a, &t, 1));
}

static BOOL bad_range(u32 a, u32 n, int write)
{
    u32 end = a + n - 1;
    if (!n)
        return FALSE;
    if (!a || end < a)
        return TRUE;
    for (; (a & ~0xFFFu) != (end & ~0xFFFu); a = (a & ~0xFFFu) + 0x1000)
        if (bad_byte(a, write))
            return TRUE;
    return bad_byte(a, write) || bad_byte(end, write);
}

EXPORT BOOL WINAPI IsBadReadPtr(const VOID *p, UINT_PTR n) { return bad_range((u32)p, n, 0); }
EXPORT BOOL WINAPI IsBadWritePtr(LPVOID p, UINT_PTR n) { return bad_range((u32)p, n, 1); }
EXPORT BOOL WINAPI IsBadCodePtr(FARPROC p) { return IsBadReadPtr((LPCVOID)p, 1); }

/* readable up to its end, or for n characters */
EXPORT BOOL WINAPI IsBadStringPtrA(LPCSTR p, UINT_PTR n)
{
    for (; n; p++, n--) {
        char c;
        if (!p || k32_probe_copy(&c, p, 1))
            return TRUE;
        if (!c)
            break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI IsBadStringPtrW(LPCWSTR p, UINT_PTR n)
{
    for (; n; p++, n--) {
        WCHAR c;
        if (!p || k32_probe_copy(&c, p, sizeof c))
            return TRUE;
        if (!c)
            break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI IsProcessorFeaturePresent(DWORD f)
{
    /* MMX shares the saved x87 state. SSE and SSE2 need the kernel's
     * FXSAVE and CR4.OSFXSR, which it sets on every CPU that has both
     * (kernel/vm.c fpu_init). */
    const u32 fxsr = 1u << 24;
    switch (f) {
    case PF_XMMI_INSTRUCTIONS_AVAILABLE: return (k32_cpu_features & (fxsr | 1u << 25)) == (fxsr | 1u << 25);
    case PF_XMMI64_INSTRUCTIONS_AVAILABLE: return (k32_cpu_features & (fxsr | 1u << 26)) == (fxsr | 1u << 26);
    case PF_COMPARE_EXCHANGE_DOUBLE: return !!(k32_cpu_features & (1u << 8));
    case PF_MMX_INSTRUCTIONS_AVAILABLE: return !!(k32_cpu_features & (1u << 23));
    case PF_RDTSC_INSTRUCTION_AVAILABLE: return !!(k32_cpu_features & (1u << 4));
    default: return FALSE;
    }
}

/* ---------------------------------------- the start of the API and of a program */

/* DOS's extended break checking (BREAK ON, which FreeDOS starts with) has
 * DOS ask the BIOS for a key on every call, and that costs more than most
 * of the calls themselves. Win32 programs get Ctrl+C from the console, not
 * from DOS, so it is off while we run; DOS programs and the DOS we return
 * to get the user's setting back. */
static u8 user_break;

static void break_set(u32 on)
{
    struct rm r = {0};
    r.eax = 0x3301;
    r.edx = on;
    dos(&r);
}

static void break_off(void)
{
    struct rm r = {0};
    r.eax = 0x3300;
    dos(&r);
    user_break = r.edx & 1;
    if (user_break)
        break_set(0);
}

void k32_break_restore(void)
{
    if (user_break)
        break_set(1);
}

/* after a DOS program that ran with the user's setting */
void k32_break_again(void)
{
    if (user_break)
        break_set(0);
}

void k32_exit_to_dos(u32 code)
{
    /* WDM devices are the kernel's and outlive W32RUN: what is open is
     * closed, the newest first (a KS pin before its filter) */
    for (u32 i = h_top; i-- > 4;)
        if (handles[i].type == H_FILE && handles[i].code == WDM)
            CloseHandle((HANDLE)(i * 4));
    dosvm_proc_end(NULL);
    k32_break_restore();
    k32_unwind(code);
}

/* DOS gives a program 20 file handles, five of them taken, and all Win32
 * processes are one DOS program: ask for a larger table (INT 21h AH=67h).
 * How many files can really be open is still FILES= in CONFIG.SYS. */
#define DOS_HANDLES 100

void k32_init_api(void)
{
    break_off();
    struct rm r = {0};
    r.eax = 0x6700;
    r.ebx = DOS_HANDLES;
    dos(&r);                        /* refused: the 20 stay */
    proc_init();
    cwd_owner = procs;              /* DOS is where the first process starts */
    cwd_on = 1;
    pe_init_self();
    /* The handle table grows on demand; the inherited DOS handles need
     * storage before the first call to h_new creates another handle. */
    if (!tab_grow(&h_tab, 4))
        k32_exit_to_dos(252);
    for (u32 i = 0; i < 3; i++) {
        handles[i + 1].type = H_FILE;
        handles[i + 1].dos = (u16)i;
        cur->std_h[i] = (HANDLE)((i + 1) * 4);
    }
    con_init();
    for (u32 i = 0; i < 3; i++) {   /* the console device: a real console */
        HANDLE c = con_std(i);
        if (c)
            cur->std_h[i] = c;
    }
    const char *c = (const char *)boot.cmdline;
    while (*c == ' ')
        c++;
    u32 n = strlen(c);
    if (n >= sizeof cur->cmdline)
        n = sizeof cur->cmdline - 1;
    memcpy(cur->cmdline, c, n);
    cur->cmdline[n] = 0;
    env_block = (char *)((u32)boot.envseg << 4);    /* DOS's own block */
    /* what Windows 98 puts in the environment: windir (setup
     * programs look the Windows folder up there) and,
     * unless AUTOEXEC.BAT set them, TEMP and TMP in the Windows folder */
    char w[MAX_PATH], t[MAX_PATH + 8];
    if (GetWindowsDirectoryA(w, sizeof w - 6)) {
        if (!GetEnvironmentVariableA("windir", t, sizeof t))
            SetEnvironmentVariableA("windir", w);
        if (!GetEnvironmentVariableA("TEMP", t, sizeof t) && !GetEnvironmentVariableA("TMP", t, sizeof t)) {
            u32 l = strlen(w);
            memcpy(t, w, l);
            if (w[l - 1] == '\\')
                memcpy(t + l, "TEMP", 5);
            else
                memcpy(t + l, "\\TEMP", 6);
            CreateDirectoryA(t, NULL);
            SetEnvironmentVariableA("TEMP", t);
            SetEnvironmentVariableA("TMP", t);
        }
    }
}

/* the stack a program's header reserves, for each of its threads */
u32 exe_stack(const struct module *m)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    u32 ss = nt->OptionalHeader.SizeOfStackReserve;
    if (ss < 0x10000) ss = 0x10000;
    if (ss > 0x400000) ss = 0x400000;
    return (ss + 0xFFF) & ~0xFFFu;
}

u32 k32_run_exe(struct module *m)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    if (nt->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_CUI &&
        nt->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI)
        return 254;
    /* the stack is address space of the size the program reserves; the
     * part it commits (at least 64 KiB) is sure to have memory */
    u32 ss = exe_stack(m);
    u32 sc = (nt->OptionalHeader.SizeOfStackCommit + 0xFFF) & ~0xFFFu;
    if (sc < 0x10000) sc = 0x10000;
    if (sc > ss) sc = ss;
    struct thread *t = k32_self();
    u32 h, st = thread_stack(t, ss, sc, &h);
    if (!st)
        return 252;
    t->teb.seh = (void *)-1;
    if (cur->con_title && nt->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI)
        SetConsoleTitleA(cur->si->lpTitle);
    dbg("k32: starting %s at %x, stack %x\n", m->name, m->entry, st + ss);
    u32 code = k32_call_on_stack(m->entry, st + ss - 16);
    end_ahead(KIO_MAYWAIT);
    ExitProcess(code);
}
