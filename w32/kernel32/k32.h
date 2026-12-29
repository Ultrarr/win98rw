/* KERNEL32.DLL for win98rw: shared declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef K32_H
#define K32_H
#define _KERNEL32_
#define WIN32_LEAN_AND_MEAN
/* the last argument changed type between mingw-w64 releases: hide the
 * header's prototype so ours builds with old and new headers */
#define ReadConsoleA ReadConsoleA_mingw
#define ReadConsoleW ReadConsoleW_mingw
#include <windows.h>
#include "../lib/dyntab.h"
#undef ReadConsoleA
#undef ReadConsoleW

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed long long s64;

#define EXPORT __declspec(dllexport)
/* a helper that several files of the DLL share: arguments in registers, the
 * way the compiler calls a function that only one file sees */
#define LOCALCALL __attribute__((regparm(3)))

/* Handed over by W32RUN.COM (w32/w32run.asm) */
struct w32boot {
    u32 size;
    u32 cmdline;        /* linear: program and arguments */
    u32 k32path;        /* linear: path of KERNEL32.DLL */
    u32 xbuf;           /* linear: DOS transfer buffer */
    u32 xbuflen;
    u16 rmseg;          /* its real-mode segment */
    u16 envseg, psp, flatcs, flatds, pad;
};
extern struct w32boot boot;

/* DPMI real-mode call structure */
struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));

/* the DOS transfer buffer: XB_DATA bytes of data, then the rm struct */
#define XB_DATA 0x7E00u
extern u8 *xb;                              /* = boot.xbuf */
static inline u16 xb_off(const void *p) { return (u16)((u32)p - ((u32)boot.rmseg << 4)); }

int rm_int(u8 vec, struct rm *r);           /* 0 or -1 if the call failed */
int dos(struct rm *r);                      /* INT 21h; returns CF */
void klog(const char *fmt, ...);            /* QEMU debug console, always */
void dbg(const char *fmt, ...);             /* QEMU debug console when tracing */
int k32_probe_copy(void *dst, const void *src, u32 n);   /* exc.c: 1 if a page faulted */
int k32_probe_strlen(const void *s, int wide);          /* exc.c: -1 if it faulted */
void note(const char *fmt, ...);            /* debug console and stderr, always */

/* file names: ANSI <-> OEM code page, in place (nls.c) */
void nls_name_to_dos(char *s);
void nls_name_from_dos(char *s);
/* a path with long names -> the same path in 8.3 names (lfn.c) */
int lfn_short(const char *in, char *out, u32 size);
void lfn_changed(void);                     /* a DOS call changed files */
void lfn_changed_at(const char *path, const char *path2);   /* only these did (file.c's full paths; path2 may be NULL) */
u16 lfn_fold(u16 c);                     /* a character without its case */
void lfn_find_dir(const char *pat, char *key, u32 size);
void lfn_find_fill(const char *key, WIN32_FIND_DATAA *fd);
/* a long name for the kernel to create (vendor API 421h, 428h, 429h) */
struct k32_lname { u16 n; u16 c[255]; };
u32 name_tail(const char *name);
int path_find(const char *file, const char *ext, char *found);   /* path.c: a bare name where SearchPath looks; found: MAX_PATH */
enum { PORT_OTHER, PORT_ABSENT, PORT_THERE };
int k32_port(const char *name);              /* path.c */
int no_floppy_b(const char *name);           /* path.c */
int lfn_new(const char *in, char *out, u32 size, struct k32_lname *ln);
int lfn_last(const char *in, struct k32_lname *ln);

/* DPMI */
u32 dpmi_alloc(u32 addr, u32 size, u32 *handle);   /* linear or 0 */
u32 dpmi_reserve(u32 addr, u32 size, u32 *handle); /* not committed */
int k32_commit(u32 lin, u32 size, int on);          /* 0 if no memory */
int tab_grow(struct dyntab *t, u32 n);                /* room for n entries; 0: not possible */
void dpmi_free(u32 handle);
u16 dpmi_sel(u32 base, u32 limit, u16 rights);

/* tiny libc */
void *memcpy(void *d, const void *s, u32 n);
void *memset(void *d, int c, u32 n);
void *memmove(void *d, const void *s, u32 n);
int memcmp(const void *a, const void *b, u32 n);
u32 strlen(const char *s);
int stricmp_(const char *a, const char *b);
static inline __attribute__((always_inline)) int is_sep(char c) { return c == '\\' || c == '/'; }     /* in a path */
static inline int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int env_is(const char *name, const char *v);    /* api.c: the environment variable name is v, in any case */
/* the headers of the image at base */
static inline IMAGE_NT_HEADERS32 *nt_of(u32 base)
{
    return (IMAGE_NT_HEADERS32 *)(base + (u32)((IMAGE_DOS_HEADER *)base)->e_lfanew);
}
/* the name after the last separator or : of a path */
static inline const char *path_base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (is_sep(*p) || *p == ':')
            b = p + 1;
    return b;
}
LOCALCALL u32 dec_text(char *b, u32 v);     /* api.c: v as decimal digits; how many */
LOCALCALL const char *dec_read(const char *p, u32 *v);  /* the number at p, 0 without digits; where it ends */
/* api.c: a text for the caller's buffer: its length, or the room it needs
 * when that is more than n */
LOCALCALL DWORD text_give(const char *s, LPSTR buf, DWORD n);
/* the names of events, mutexes, semaphores, timers (thread.c) and file
 * mappings (mapping.c) */
#define OBJ_NAME 260                    /* the longest */
int name_fits(LPCSTR name);             /* 0: too long, with the error set */
int same_name(const char *a, const char *b);
int obj_has_name(LPCSTR name);
int map_has_name(LPCSTR name);
char *strcpy_(char *d, const char *s);
int vsnprintf_(char *buf, u32 size, const char *fmt, __builtin_va_list ap);

/* modules (pe.c) */
struct proc;
struct module {
    struct module *next;
    u32 base, size, entry;
    int is_dll, refs;
    int shared;         /* in the shared arena: one copy for all processes */
    /* A DLL with shared writable sections has a separate module record
     * in each process, even when the processes use the same image. */
    struct proc *image_owner;
    struct module *image_next;
    int image_bound;
    int users;          /* shared: processes that use it */
    int attached;       /* DllMain(DLL_PROCESS_ATTACH) ran (and no detach since) */
    u32 attach_seq;     /* when it was attached: a process's own DLLs are detached
                         * newest attach first, so a DLL goes before those it imports */
    u32 end_fn;         /* shared: its export for a process's end, 0 if none (proc.c end_fn) */
    u8 end_known, end_first;    /* end_fn was looked up; it is USER32's, which goes first */
    int pinned;         /* another module's export is a forwarder into it: FreeLibrary keeps it */
    int drop;           /* its last reference went during a detach: it goes after that */
    int imp;            /* of refs, those held by the imports of other modules */
    u32 seq;            /* a process's own: when it was loaded (pe.c) */
    u8 sys;             /* its file is in the Windows folder (2: one of ours) or the system folder (1) */
    u8 driver;          /* loaded for the machine by W98RW_LoadDriver */
    u32 ndeps;          /* a process's own: the modules its imports were bound to */
    struct module **deps;
    u32 handle;         /* of the image's memory */
    char path[128];
    const char *name;   /* in path */
    char *path_at;      /* = path: what a debugger's lpImageName points to (debug.c) */
    char lname[48];     /* the long name it was loaded by, if not 8.3 (lfn.c) */
};
/* a process's own modules, then the shared ones (KERNEL32, USER32, ...) */
extern struct module *shared_mods, *k32_mod;
int remote_module(struct proc *p, const struct module *m, struct module *out);
struct module *mod_first(void);
struct module *mod_next(struct module *m);
#define exe_mod (cur->exe)
struct module *pe_load(const char *name, DWORD *err);
struct module *pe_load_as(const char *name, DWORD *err, int ours, const char *dir);
BOOL pe_free(struct module *m);             /* FreeLibrary */
struct module *pe_find(const char *name, int sys);   /* GetModuleHandle of a name */
int pe_sys_code(u32 at);                    /* 2 at is in one of our own system DLLs, 1 another one, 0 a program's code */
int pe_probe(const char *path);             /* 0 no file, 1 a PE image (kept open for pe_load), 2 another file, 3 one that another open keeps from being read */
void pe_probe_end(void);
void pe_probe_cold(void);                   /* the disk was needed for it, before it was called */
int pe_look_ahead(const char *path);        /* pe_probe's reads into the disk cache: 0 no file, 2 the disk was needed; others may run */
void end_ahead(u32 wait);                   /* proc.c: brings in the code a process's end runs; others may run */
void WINAPI W98RW_FileAhead(const char *path, DWORD pos, DWORD n);   /* pe.c */
void pe_ahead(const char *name, const char *exe);    /* brings what a load will read into the disk cache; others may run */
u32 pe_export(struct module *m, const char *name, u32 ordinal);
struct module *mod_by_base(u32 base);
HMODULE k32_load_library(LPCSTR name, u32 caller, DWORD flags);
HMODULE k32_module_handle(LPCSTR name, u32 caller);
struct module *mod_by_name(const char *name);  /* the one the process loaded last */
struct module *mod_shared(const char *name);   /* a system DLL some process has loaded */
void pe_release_shared(struct proc *p);
void idle_hooks_forget(u32 base, u32 size);  /* a module's W98RW_AddIdleHook hooks go */    /* p ends: detach DLLs nobody else uses */

/* processes (proc.c). Everything in KERNEL32's image is shared by all
 * processes (the image is in the shared arena); what belongs to one
 * process is in its struct proc, cur is the running one. */
/* processes grow on demand (dyntab.h) up to MAX_PROCS: a handle keeps its
 * owner's index in a byte (and the kernel has fewer address spaces still) */
#define MAX_PROCS 255
#define TLS_SLOTS 80        /* as in Windows 98 */
#define SHARED_ARENA 0xB8000000u    /* the kernel's shared arena: up to 0xC0000000 */

/* Win9x-style TIB, as far as programs read it, and our thread pointer */
struct thread;
struct teb {
    void *seh;          /* 00 */
    u32 stack_top;      /* 04 */
    u32 stack_low;      /* 08 */
    u32 r0[3];          /* 0C */
    void *self;         /* 18 */
    u32 r1[4];          /* 1C */
    void **tls_array;   /* 2C (NT) */
    void *peb;          /* 30 (NT: a zeroed block, BeingDebugged = 0) */
    u32 r2[21];         /* 34 */
    void *tls[TLS_SLOTS];   /* 88: TlsAlloc's slots, which 3dfx's Glide reads here itself */
    struct thread *thread;  /* 1C8: ours */
    u32 flat_esp;           /* 1CC: W98RW_TEB_FLAT_ESP */
    u32 tid;                /* 1D0: W98RW_TEB_TID */
    u32 cold;               /* 1D4: W98RW_TEB_COLD */
};
#define TEB_TLS 0x88
#define TEB_THREAD 0x1C8

enum { P_FREE, P_RUN, P_DONE };
struct proc {
    u8 state;
    u8 as_live;                 /* its address space still exists */
    u32 as, pid, exit_code, refs;
    u32 parent;                 /* the pid of the process that started it (0: none) */
    u32 start_ms;               /* GetTickCount when it was started */
    HANDLE std_h[3];
    void *heap;
    struct module *mods, *exe;
    struct module *uses[64];    /* shared DLLs it uses (pe.c use_shared) */
    /* how: when it was loaded here, how often (0: freed, the process does
     * not see it any more), and how many of these are imports */
    struct use { u32 seq; int refs, imp; } use[64];
    u32 nuses;
    char *env;                  /* the variables: DOS's block, or a copy in the shared heap */
    u8 env_own;                 /* the copy is this process's, freed with it */
    /* the STARTUPINFO it was started with, its strings and lpReserved2 in one
     * block of the shared heap; NULL: none (the first program) */
    STARTUPINFOA *si;
    DWORD si_left;              /* STARTF_* its windows have not used yet (W98RW_StartUse) */
    u8 con_title;               /* lpTitle names the console, if it is a console program */
    u8 console;                 /* its EXE is a console program */
    u8 con_hide;                /* the console it is in was started hidden (start.c) */
    u8 dos_con;                 /* DOSPRMPT for a console program's DOS program: DOSCON_* */
    u8 service;                 /* RegisterServiceProcess */
    u32 version;                /* the Windows its EXE is made for, major.minor (GetProcessVersion) */
    char cmdline[300];
    WCHAR *cmdline_w;           /* GetCommandLineW's copy, in the process heap; NULL: not asked yet */
    CRITICAL_SECTION loader;    /* held while modules are loaded, unloaded or told about threads */
    int detaching;              /* DllMain calls with DLL_PROCESS_DETACH that run now, or ExitProcess */
    u8 static_load;             /* loading the program and its imports: DllMain gets a non-NULL lpReserved */
    char cwd[68];               /* its current directory, as DOS names it ("": not asked yet) */
    /* the same as SetCurrentDirectory was given it (long names, case),
     * which GetCurrentDirectory returns while DOS is still in lcwd_of */
    char lcwd[MAX_PATH], lcwd_of[68];
    char path[MAX_PATH];
    u8 tls_used[TLS_SLOTS];
    u32 tls_start, tls_raw, tls_size;    /* relocated EXE template, including zero fill in tls_size */
    u8 in_hooks;                /* running the idle hooks */
    u32 asking;                 /* the disc_box thread (exc.c) that is open, 0: none */
    u8 disc_no;                 /* what was answered there last: 1 cancelled */
    u8 ending;                  /* in proc_exit: no code of the program runs any more */
    LPTOP_LEVEL_EXCEPTION_FILTER filter;    /* SetUnhandledExceptionFilter */
    UINT error_mode;            /* SetErrorMode */
    DWORD prio_class;           /* SetPriorityClass (0: normal) */
    /* debugging (debug.c) */
    u32 dbg_tid;                /* the thread that debugs it (0: none) */
    u8 dbg_kids;                /* DEBUG_PROCESS: the processes it starts are debugged too */
    u8 held;                    /* CREATE_SUSPENDED: 1 still loading, 2 waiting at its start */
    u8 dbg_new;                 /* started for its debugger: the breakpoint before its entry point is due */
    u8 dbg_started;             /* its debugger has had CREATE_PROCESS_DEBUG_EVENT */
    u32 kstack[256];            /* first steps of a new process */
};
#define DOSCON_CHILD 1              /* a console program started it: it has its standard handles */
#define DOSCON_SHARED 2             /* ... and its console */
#define DOSCON_HIDE 4               /* no window */
extern struct dyntab proc_tab;
#define procs ((struct proc *)proc_tab.base)
extern struct proc *cwd_owner;      /* whose current directory DOS has now */
extern int cwd_on;
void cwd_read(struct proc *p);
void cwd_sync(void);
int drive_subst(u32 d, char *to, char *real);   /* path.c: the directory drive d stands for, 0 if none */
extern u32 drives_last;             /* path.c */
u32 kio_removable(void);           /* file.c: those of them with a removable medium */
u32 kio_drives(int fresh);          /* file.c: the drives the kernel serves itself (fresh: ask again) */
u32 kio_open_ro(const char *dos_name);      /* the loader's reads: a kernel handle, 0 if DOS is to open it */
#define KIO_SHARED 0xFFFFFFFFu
int kio_writable(HANDLE file);
u32 kio_reader(u32 kh);             /* who reads a kernel handle's file: a CD-ROM drive, a VxD's FSD */
u32 kio_read(u32 kh, void *dst, u32 n);
int kio_seek(u32 kh, u32 pos);
int kio_stat(u32 kh, u32 *size, u32 *datetime);
BOOL handle_close(HANDLE h);       /* for its owner, whoever calls */
BOOL handle_close_by(struct proc *p, HANDLE h);    /* CloseHandle in process p */
int heirs_new(struct proc *p);     /* api.c: the file handles a new process inherits; 0: no memory */
void heirs_end(struct proc *p);
int kio_close(u32 kh);             /* 1: others have it still, and it has locked ranges */
u32 kio_range(u32 kh, u32 op, u32 at, u32 n);
/* fn | KIO_MAYWAIT: a file call made for the program's own code (an API
 * whose caller is below the shared arena, where the timer may switch
 * threads anyway): the kernel may let other threads run while it waits
 * for the disk, and makes the call again then (kernel/kio.c). Never for
 * calls the system DLLs make, which other threads must not see half
 * done. Use it at the API's entry: K32_WAITS() */
#define KIO_MAYWAIT 0x10000u
#define K32_WAITS() ((u32)__builtin_return_address(0) < SHARED_ARENA ? KIO_MAYWAIT : 0u)
/* Code the timer may interrupt though it is a system DLL's (nls.c has the
 * rules): entered only when K32_WAITS() says that the program itself calls */
#define OPEN_CODE __attribute__((noinline, section(".text$open_m")))
#define ALWAYS_INLINE inline __attribute__((always_inline))
void mem_fill_open(void *d, u32 v, u32 n);          /* mem.c */
void mem_move_open(void *d, const void *s, u32 n);
LOCALCALL u32 kio_vcall(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 *esi, u32 *edi);
LOCALCALL u32 kio_call(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, const void *esi, void *edi);
#define KIO_PATH 260            /* bytes of out: a file system driver takes long names */
LOCALCALL int kio_path(const char *name, char *out);
LOCALCALL int kio_pathop(LPCSTR name, u32 op, u32 *ecx, u32 *edx, u32 *edi, u32 wait);   /* a path call (428h with op), or -1 when DOS is to answer */
#define KFS_DOS 0x100               /* the kernel: a DOS device, ask DOS */
LOCALCALL int xb_put_name(const char *s, u32 at);     /* file.c: a name for DOS into the transfer buffer */
LOCALCALL void dos_to_ft(u16 date, u16 time, LPFILETIME ft);      /* time.c: 0 for no date */
void file_times(u32 wdt, u32 cdt, u32 cms, u32 adate, LPFILETIME made, LPFILETIME used, LPFILETIME written);

/* threads (thread.c): one kernel thread each (vendor API 310h-316h) */
/* threads grow on demand (dyntab.h) up to MAX_THREADS: the slot is in the
 * low bits of a thread id (thread_new), a handle's reference is 16 bits */
#define MAX_THREADS 1024
#define TID_SLOT (MAX_THREADS - 1)
enum { T_FREE, T_RUN, T_DONE };
#define OBJ_REFS 8
#define OBJ_ENDS 0x8000u
struct thread {
    u8 state;
    u8 io_owned;                /* a private profile handle, close on thread exit */
    u16 io_file;                /* cleared on CloseHandle even on slot reuse */
    u32 kid;                    /* the kernel's id */
    u32 tid;                    /* Win32 thread id */
    struct proc *proc;
    u32 exit_code, refs, last_error, suspend;
    int priority;
    u8 exc_depth;               /* exceptions being dispatched (exc.c) */
    u32 exc_sp[5];              /* where each of them is dispatched */
    u16 fs;                     /* TEB selector */
    u8 waiting;                 /* in k32_wait: the kernel runs it only when woken */
    u8 stopped;                 /* waits for the answer to disc_box (exc.c) and takes no sent messages */
    u8 quiet;                   /* our own thread: the program's DLLs are not told about it */
    u8 sleeping;                /* in Sleep: takes only other processes' sent messages */
    u8 obj_wait;                /* blocked in WaitForMultipleObjects (obj_signal) */
    u8 obj_told;                /* one of its objects was signalled and it has not looked yet */
    u16 obj_pulse;              /* the event PulseEvent ended its wait with (index + 1), else 0 */
    u8 obj_all;                 /* it waits for all of them */
    u8 obj_n;                   /* how many (obj_ref), more than OBJ_REFS: not listed */
    u16 obj_ref[OBJ_REFS];      /* which: index + 1, OBJ_ENDS for a process or thread */
    u32 wait_no;                /* when its wait for an object or a critical section began: the first goes first */
    void *cs_wait;              /* the critical section it waits for */
    u32 alive_ms;               /* when it last looked for messages (W98RW_ThreadAlive) */
    u32 stack_h;                /* its own stack (CreateThread), freed when it ends */
    u32 fiber_h;                /* the stack of the fiber it runs, if not its own (fiber.c) */
    u32 stack_end;              /* the lowest address its stack may get to, with the guard open (stack_open) */
    u32 stack_guard;            /* the same while the guard is closed, else 0 */
    u32 dr[6];                  /* DR0-DR3, DR6, DR7 as SetThreadContext left them (not in the CPU) */
    u8 napc;                    /* QueueUserAPC calls waiting for an alertable wait */
    u8 dbg_frozen;              /* stopped while its process's debugger looks at an event (debug.c) */
    CONTEXT *dbg_ctx;           /* its exception's context while its debugger has it (shared heap) */
    struct { PAPCFUNC fn; ULONG_PTR arg; } apc[8];
    void *exe_tls;              /* static TLS vector, one entry for the EXE */
    struct teb teb __attribute__((aligned(16)));
};
extern struct dyntab thread_tab;
#define threads ((struct thread *)thread_tab.base)
extern u32 threads_top;                     /* slots in use end here */
struct thread *k32_self_slow(void);    /* thread.c: FS is not a TEB */
static inline __attribute__((always_inline)) struct thread *k32_self_now(void)
{
    struct thread *t;
    u32 lim;
    u8 ok;
    /* FS is the TEB selector, except where a driver's own 32-bit code
     * (a 16-bit display driver's USE32 segment on its VxD's flat
     * selectors) calls KERNEL32 with FS = its flat data selector, which
     * Windows 98 accepts: the kernel's thread id names the thread then */
    __asm__ volatile("movw %%fs, %w0\n\t"
                     "lsll %0, %0\n\t"
                     "setz %1"
                     : "=r"(lim), "=q"(ok) :: "cc");
    if (__builtin_expect(!ok || lim != sizeof(struct teb) - 1, 0))
        return k32_self_slow();
    __asm__ volatile("movl %%fs:%c1, %0" : "=r"(t) : "i"(TEB_THREAD));
    return t;
}
static inline struct thread *k32_self(void) { return k32_self_now(); }
#define cur (k32_self()->proc)
#define last_error (k32_self()->last_error)
#define SETERR(e) (last_error = (e))
/* The call fails with error e: what it returns then (api.c) */
LOCALCALL BOOL fail(DWORD e);               /* 0 */
LOCALCALL DWORD fail_all(DWORD e);          /* all bits: INVALID_FILE_ATTRIBUTES and the like */
static inline void *fail_null(DWORD e) { return (void *)fail(e); }
static inline HANDLE fail_handle(DWORD e) { return (HANDLE)fail_all(e); }     /* INVALID_HANDLE_VALUE */
LOCALCALL BOOL no_error(DWORD e);           /* TRUE for 0, else it fails with e */
u32 thread_stack(struct thread *t, u32 size, u32 commit, u32 *handle);
#define STACK_BELOW 0x10000u        /* address space under FS:[8], as on Windows 98 */
#define STACK_SPARE 0x8000u         /* what of it the thread gets when the guard opens */
#define STACK_GUARD (STACK_SPARE + 0x2000u)     /* the closed part: that and the last two pages */
void stack_close(struct thread *t);
u32 stack_close_at(u32 end);
u32 fiber_stack(u32 size, u32 *handle);     /* linear or 0 */
int stack_open(struct thread *t);
void stack_guard_again(u32 a);
int k32_ask_disk(u32 id, u32 serial, const char *label);    /* exc.c */
void k32_wait_stopped(DWORD tid);           /* proc.c: until that thread has ended; no sent messages are taken */
u32 exe_stack(const struct module *m);      /* api.c */
struct thread *thread_new(struct proc *p);  /* with its TEB and selector, not started */
int thread_start(struct thread *t, void *fn, u32 *sp, u32 as);  /* 0: the host refused */
void thread_drop(struct thread *t);         /* one that never ran goes */
void __attribute__((noreturn)) thread_leave(u32 code);   /* the running one is over */
void thread_prio_apply(struct thread *t);   /* its priority to the scheduler (31Dh) */
void proc_prio_set(struct proc *p, DWORD c);    /* its priority class, to its threads */
void thread_reap(void);
void thread_kill_others(struct proc *p, u32 code);  /* all of p's threads but the running one */
void thread_stop_others(struct proc *p, u32 code);  /* the same without a word to USER32 or a debugger */
void thread_freeze(struct thread *t, int on);   /* debug.c: stopped (on) or let go for a debugger */
void thread_hold(struct proc *p);   /* CREATE_SUSPENDED: the parent asks for it */
struct thread *thread_first(struct proc *p);
void thread_held(void);             /* and the child stops, its program loaded */
struct thread *thread_by_tid(u32 tid);      /* proc.c: a running thread, or NULL */

/* debugging (debug.c): what the debugged process tells its debugger */
void dbg_process_start(struct module *exe);         /* its program is mapped */
void dbg_dll_load(struct module *m);                /* a DLL comes into the process */
void dbg_dll_unload(struct module *m);
void dbg_initial_break(void);                       /* before the program's entry point */
void dbg_thread_start(struct thread *t, u32 start); /* t runs its first instruction */
void dbg_thread_exit(u32 code);                     /* the running thread ends (not the last) */
void dbg_thread_killed(struct thread *t, u32 code); /* TerminateThread of another */
void dbg_process_exit(u32 code);                    /* the running process ends */
void dbg_process_killed(struct proc *p, u32 code);  /* another process ends it */
void dbg_thread_gone(struct thread *t);             /* a thread ends: the processes it debugged go too */
DWORD dbg_exception(EXCEPTION_RECORD *rec, CONTEXT *ctx, int first);  /* 0: not debugged */
void dbg_spawned(struct proc *child, struct proc *parent);  /* proc_spawn: inherits its parent's debugger */
LONG dbg_jit(EXCEPTION_POINTERS *ep);               /* WIN.INI [AeDebug]: 1 when a debugger attached */
u32 k32_vcall(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 *esi, u32 *edi);
LOCALCALL u32 k32_vcall1(u32 fn, u32 ebx);  /* one that takes only EBX and gives only EAX */
int pe_file_pages(void);                    /* pe.c: W98RW_FILEPAGES is not OFF */
u32 k32_kio_handle(HANDLE h);               /* file.c: the kernel's handle behind a file handle, 0 if DOS has it */
int k32_have_vendor(void);
/* The close of a file that was written to on a removable disk writes it out.
 * An API that the program itself calls (wait: K32_WAITS()) has that done
 * first, while h is still open and others can run (file.c). */
extern const volatile u32 *k32_removable;
LOCALCALL void close_ahead(HANDLE h, u32 wait);
#define CLOSE_AHEAD(h, wait) (*k32_removable && (wait) ? close_ahead(h, wait) : (void)0)
/* ... and after it, or after another change, what the kernel has begun to
 * write of that */
LOCALCALL void flush_behind(u32 wait);
#define FLUSH_BEHIND(wait) (*k32_removable && (wait) ? flush_behind(wait) : (void)0)
extern const volatile u32 *k32_lent;        /* bit 0: the kernel's disk cache has borrowed memory */
#define LENT_SHORT 2u                       /* bit 1: its swap file is needed soon, and not made, or has to grow */
/* Before a call commits size bytes: the disk cache gives back what it
 * needs and the swap file is made or grows, others may run meanwhile. A
 * smaller block, too, while the cache has memory to give back, and any
 * while the file is about to be needed: a heap may grow. */
#define ROOM_BYTES 0x10000u                 /* our choice */
#define ROOM_WANTED(size) ((size) >= ROOM_BYTES || (*k32_lent && ((size) >= 0x1000 || *k32_lent & LENT_SHORT)))
void make_room(u32 size);                   /* mem.c */
#define MAKE_ROOM(size) (ROOM_WANTED(size) && K32_WAITS() ? make_room(size) : (void)0)
extern u32 k32_cpu_sig, k32_cpu_features;   /* loader's CPUID.1 EAX and EDX, or zero */
u32 k32_kcall(u32 fn, const u32 *args);     /* proc.c: the kernel's registry; a Win32 error code */
u32 k32_reg_set(HKEY root, const char *key, const char *name, const char *v);     /* sys98.c: a REG_SZ value; 0 or the error */
int k32_reg_str(HKEY root, const char *key, const char *name, char *out, u32 n);   /* nls.c: a REG_SZ value */
/* nls.c: a win98rw setting, HKLM\\Software\\win98rw\\Settings (a string or a
 * DWORD as decimal); docs/SETTINGS.md */
int k32_setting(const char *name, char *out, u32 n);
LOCALCALL const u16 *cp_high(u32 id);      /* what bytes 80h-FFh of a code page we have are in Unicode */
int cfg_strnicmp(const char *a, const char *b, unsigned n);   /* profile.c */
void proc_init(void);
void exc_init(void);                        /* exc.c: the host delivers faults to us */
void nls_open_code(void);                   /* nls.c: the code the timer may interrupt */
/* env: its variables (NULL: a copy of the parent's), si: its STARTUPINFO or
 * NULL; both are copied. NULL: error set */
struct proc *proc_spawn(const char *path, const char *cmdline, const char *env, const STARTUPINFOA *si, BOOL inherit);
u32 env_size(const char *env);          /* bytes of an environment block with its last 0 */
u32 env_copy(char *dst, const char *env);       /* the same, copied */
extern int spawn_std_dup;           /* the child gets handles of its own for all of them, files too */
extern HANDLE spawn_std[3];         /* proc_spawn's std handles when spawn_std_set */
extern int spawn_std_set;
void proc_exit(u32 code) __attribute__((noreturn));
void __attribute__((noreturn)) proc_abandon(u32 code);   /* a fault in proc_exit: end now, whatever is left */
void proc_kill(struct proc *p, u32 code);
void proc_release(struct proc *p);  /* a handle to it is closed */
void *shared_alloc(u32 size, u32 *handle);
void *shared_alloc_as(u32 size, u32 *handle, int reserve);
u32 k32_ms(void);                   /* milliseconds since boot (kernel clock) */
u64 k32_counts(void);               /* PIT counts since boot */
void k32_yield(void);
u32 k32_wait(u32 ms, int how);      /* until woken (0), ms passed or input (1) */
#define WAIT_ABOUT W98RW_WAIT_ABOUT /* how: a time to look again, not one to keep */
u32 k32_dosstd(void);
void k32_wait_dosstd(u32 seen);     /* until a DOS program wants something (dosstd.c) */
void k32_wake(u32 tid);             /* a thread in k32_wait goes on (0: all) */
void k32_signal(u32 tid);           /* the same, and before the end of this thread's quantum if it may */
void thread_signal(const struct thread *t);     /* the same with the thread at hand */
void obj_wake(void);                /* threads blocked on objects look again: a process or thread ended */
void watch_touch(void *buf, u32 n);     /* mem.c: a read into memory with a write watch */
int map_holds(u32 addr, u32 private);   /* mapping.c: 1 a page of a view, not VirtualAlloc's; 2 one of SEC_RESERVE */
LOCALCALL void mem_view(u32 base, u8 prot);     /* mem.c: what VirtualQuery shows of a mapping's bytes */
#define MEM_SHARED_ 0x08000000u    /* Windows 9x shared arena */
void k32_files_changed(const char *path);   /* thread.c: change notifications fire; NULL: all of them (lfn_changed) */
int k32_proc_alive(u32 pid);        /* proc.c */
LOCALCALL struct proc *proc_by_pid(DWORD pid);  /* api.c: a running process, or NULL */
int k32_atom_int(LPCSTR s, ATOM *a);   /* atom.c: "#123" or MAKEINTATOM */
extern u32 k32_reap_due;            /* set when a process or thread ends */
void k32_sleep(u32 ms);
void k32_pass(void);                /* the other threads that can run go first, nothing else */
/* The last act of a call that lets waiting threads go on: when the timer
 * found the thread's quantum over inside KERNEL32 or at the return of a
 * vendor call, the others run now (327h). A program that makes such a call
 * in a loop is never found in its own code, and the thread it woke would
 * wait for ever (Age of Empires' setup sets an event until the thread that
 * waits for it goes on). Only for a call from the program's own code: a
 * system DLL that calls it may be in the middle of something. The function
 * must be one of its own (EXPORT_TURN), as its caller is looked at. */
void k32_turn(void);                /* proc.c */
#define K32_TURN() do { if (K32_WAITS()) k32_turn(); } while (0)
#define EXPORT_TURN __attribute__((noinline)) EXPORT
void proc_reap(void);
#define HEAP_SHARED_ 0x04000000u    /* HEAP_SHARED of Windows 9x */
/* zeroed memory from the process heap; release takes NULL */
static inline void *alloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static inline void release(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* handles (api.c) */
enum { H_FREE, H_FILE, H_FIND, H_PROC, H_CON, H_THREAD, H_EVENT, H_MUTEX, H_SEM, H_MAP, H_TIMER, H_PIPE, H_SLOT, H_SLOTW };
/* INVALID_HANDLE_VALUE, with the error set, when there is none left */
HANDLE h_new_code(u8 type, u16 ref, u32 code);
static inline HANDLE h_new(u8 type, u16 ref) { return h_new_code(type, ref, 0); }

/* The handle table (api.c), one for all processes (they share W32RUN's
 * PSP, so DOS file handles are common too); owner: the process that made
 * it, which closes it when it ends. dos: DOS file handle (H_CON: the
 * console object; H_PROC: 1 + the index of a Win32 child in procs[], 0
 * for a finished DOS child); code: a DOS child's exit code */
struct hobj {
    u8 type, owner;
    u16 dos;
    u32 code;                       /* H_FILE: KIO, a kernel handle; H_FIND: its struct find */
    u8 inherit;                     /* the processes its owner starts may inherit it (kept for KIO) */
};
#define KIO 1                       /* an H_FILE's code: the kernel's handle, not DOS's */
#define WDM 2                       /* an H_FILE's code: a WDM device (vendor API 430h), dos = its handle / 4 */
#define VXD 3                       /* an H_FILE's code: a VxD (vendor API 440h), dos = the kernel's handle */
#define SNAP 0x100                  /* an H_FILE's code from here on: a Toolhelp snapshot (code - SNAP), dos 0 */
extern struct dyntab h_tab;
#define handles ((struct hobj *)h_tab.base)
#define h_cap (h_tab.cap)
LOCALCALL void h_free(struct hobj *o);
LOCALCALL struct hobj *h_at(HANDLE h);         /* its entry, also a free one; NULL: h is no handle */
LOCALCALL struct hobj *h_get(HANDLE h, u8 type);          /* its entry, or NULL with the error set */
LOCALCALL struct hobj *h_file(HANDLE h, u32 code);        /* that of an H_FILE with this code, or NULL */
LOCALCALL void snap_free(u32 i);              /* toolhelp.c: CloseHandle on a snapshot */
LOCALCALL void mem_proc_end(struct proc *p);  /* mem.c: a process's VirtualAlloc reservations */
LOCALCALL void thunk_proc_end(struct proc *p);    /* thunk16.c: its modules' 16-bit handles */
LOCALCALL DWORD dos_err(u32 ax);              /* file.c: the Win32 error of a DOS error */
LOCALCALL BOOL profile_io(HANDLE h, void *buf, DWORD size, int write);
LOCALCALL void file_reap_io(struct thread *t);
LOCALCALL void file_closed(HANDLE h);         /* file.c: FILE_FLAG_DELETE_ON_CLOSE */
LOCALCALL int file_duplicated(HANDLE h, HANDLE copy);
EXPORT HANDLE WINAPI W98RW_SharedHeap(void);
/* devices behind file handles (device.c) */
static inline u32 wdm_handle(const struct hobj *o) { return 0x80000000u | (u32)o->dos << 2; }
LOCALCALL HANDLE wdm_open(const char *dev);
LOCALCALL BOOL wdm_rw(const struct hobj *o, u32 fn, const void *buf, DWORD n, LPDWORD done);
LOCALCALL void wdm_forget(u32 kh);
LOCALCALL HANDLE vxd_open(const char *dev, DWORD flags);
int h_ref(HANDLE h, u8 type);               /* its reference, or -1 */
HANDLE h_dup(HANDLE h, struct proc *owner);
struct proc *proc_of(HANDLE h);             /* a Win32 child's process handle */
void obj_addref(u8 type, u16 ref);          /* thread.c: threads and sync objects */
void obj_release(u8 type, u16 ref);
void map_addref(u16 ref);                  /* mapping.c */
void map_release(u16 ref);
void map_proc_end(struct proc *p);
void slot_addref(u8 type, u16 ref);         /* mailslot.c */
void slot_release(u8 type, u16 ref);
int slot_is(HANDLE h);
int slot_open(LPCSTR name, DWORD access, DWORD flags, HANDLE *out);
BOOL slot_read(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov);
BOOL slot_write(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov);
void pipe_addref(u16 ref);                 /* pipe.c */
void pipe_release(u16 ref);
int pipe_is(HANDLE h);
int pipe_name(LPCSTR name);
BOOL pipe_read(HANDLE h, LPVOID buf, DWORD n, LPDWORD got);
BOOL pipe_write(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put);
void k32_init_api(void);
int wdm_ioctl_async(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                    LPOVERLAPPED o);
int wdm_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got);   /* -1: not a WDM device */
int vxd_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got, LPOVERLAPPED o);   /* -1: not a VxD */
void dosvm_disown(u32 vm);
void dosvm_proc_end(const struct proc *p);  /* dosvm.c: its DOS VMs; NULL: every process's */
void api_proc_end(struct proc *p);  /* its handles and memory regions */

/* console handles (api.c) and the console (console.c) */
int con_obj(HANDLE h);                      /* the console object, or -1 */
HANDLE con_handle(int obj);
void con_init(void);
HANDLE con_std(u32 i);                      /* console handle for std handle i, or NULL */
HANDLE con_open(const char *name, DWORD access);
BOOL con_read_file(int obj, void *buf, DWORD n, DWORD *got);
BOOL con_write_file(int obj, const void *buf, DWORD n, DWORD *put);
void con_close(int obj);
void con_exit(void);
void con_display(int gui);
DWORD WINAPI W98RW_DosVmScreen(DWORD vm, LPVOID buf, DWORD size);
int con_desktop(void);              /* the desktop has the display */
int con_lend(u16 *cells, u32 *cx, u32 *cy);    /* the console's 80 x 25 cells and cursor, 0: it is another size */
void con_return(const u16 *was, u32 wx, u32 wy, const u16 *cells, u32 cx, u32 cy);                  /* the GUI takes or leaves the display */

/* entry.S */
void k32_exit_to_dos(u32 code) __attribute__((noreturn));
void k32_unwind(u32 code) __attribute__((noreturn));
void k32_break_restore(void);
void k32_break_again(void);
void ini_changed(void);                     /* profile.c: drops the cached INI file */
u32 k32_call_on_stack(u32 fn, u32 sp);
u32 k32_run_exe(struct module *m);      /* api.c: TEB, stack, entry point */
#endif
