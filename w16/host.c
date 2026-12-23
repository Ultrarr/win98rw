/* W16HOST.DLL: selectors, the 16-bit stack, the thunk segment, calls
 * between the flat 32-bit world and 16-bit code (see thunk.S) and the
 * exported API. Specification: docs/cleanroom/win16-display.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"
#include "../w32/lib/vendor.h"
#include "../common/vendor/process.h"

#define STACK_SIZE 0x8000u
#define THUNK_SIZE 0x10000u
#define RETSTUB 0               /* offset of the 32 -> 16 return stub */
#define QUICKSTUB 8             /* that of w16_quick_asm */
#define STUB0 16                /* first import stub */
#define STUBLEN 20
#define INT21_ID 0xFFFF0000u    /* the stub id of INT 21h from 16-bit code */
#define UNIMPL_HI 0xFFFEu       /* high word of the stub id of an entry we lack */

u16 w16_stack_sel;
u32 w16_stack_lin;
int w16_trace;
static u32 sp_top;              /* next 32 -> 16 frame goes below this */
/* The stack 32 -> 16 calls go on: the shared one, or a Win16 task's own
 * (its automatic data segment, task16.c) while the task's code has
 * called out to us */
u16 w16_task_ss;
static u16 cur_ss;
static u32 cur_lin;
static u16 thunk_sel;
static u8 *thunk;
static u32 thunk_next = STUB0;
static int inited;
static u16 int21_stub, mux_stub;
static DWORD int21_pid;         /* the process that registered int21_stub last */
static void int21_hook(void);
static void int21_register(void);

/* built-in modules by index (the high word of a stub id) */
static const struct w16builtin *const builtins[] = { &w16_kernel, &w16_dibeng, &w16_user, &w16_ddhal, &w16_gdi,
                                                     &w16_mmsystem, &w16_toolhelp, &w16_win87em, &w16_setupx,
                                                     &w16_commctrl, &w16_ver, &w16_lzexpand, &w16_shell,
                                                     &w16_ole2nls, &w16_keyboard, &w16_commdlg, &w16_ddeml };
#define NBUILTIN (int)(sizeof builtins / sizeof builtins[0])
static u16 *stubs[NBUILTIN];    /* per entry: offset of its stub, 0 none */

/* The Win16 lock (Windows 98's Win16Mutex, our way): one 16-bit stack
 * per process, so one thread at a time runs 16-bit code. Taken by every
 * call into 16-bit code (w16_call, W16_CallBytes) and by the loader;
 * the same thread may enter again (16 -> 32 -> 16). */
static CRITICAL_SECTION lock16;
static int lock_ready, lock_depth;
static DWORD lock_owner;

/* Where 16-bit code of a thread stands: which 16-bit stack the next
 * 32 -> 16 call goes on and how deep (sp_top, cur_ss, cur_lin; a Win16
 * task's own stack is w16_task_ss), and thunk.S's flat side (the flat
 * stack its 16 -> 32 calls run on, the TEB). W16HOST's data is shared by
 * every process, and a thread that lets go of the lock while it waits
 * (GetMessage, DispatchMessage) may be inside 16-bit code: another thread,
 * of this process or another Win16 task's (InstallShield's SETUP.EXE and
 * the _ISDEL.EXE it starts), then runs 16-bit code of its own. So the
 * holder of the lock has these globals: they are ctx_tid's, and are kept
 * for it and brought back when another thread has the lock in between. */
#define NTCTX 32
static struct tctx {
    DWORD tid, pid;
    u32 seq;                            /* when it was kept: the oldest goes when all are taken */
    u32 sp_top, cur_lin, saved_esp;
    u16 cur_ss, task_ss, flat_ss, flat_fs, flat_gs;
} tctx[NTCTX];
static u32 tctx_seq;
static DWORD ctx_tid, ctx_pid;         /* 0: nobody's */

static void ctx_save(void)
{
    DWORD tid = ctx_tid;
    struct tctx *c = NULL, *old = &tctx[0];
    for (int i = 0; i < NTCTX && !c; i++)
        if (tctx[i].tid == tid)
            c = &tctx[i];
    for (int i = 0; i < NTCTX && !c; i++)
        if (!tctx[i].tid)
            c = &tctx[i];
        else if (tctx[i].seq < old->seq)
            old = &tctx[i];
    if (!c)
        c = old;
    c->tid = tid;
    c->pid = ctx_pid;
    c->seq = ++tctx_seq;
    c->sp_top = sp_top;
    c->cur_ss = cur_ss;
    c->cur_lin = cur_lin;
    c->task_ss = w16_task_ss;
    c->saved_esp = w16_saved_esp;
    c->flat_ss = w16_flat_ss;
    c->flat_fs = w16_flat_fs;
    c->flat_gs = w16_flat_gs;
}

static void ctx_load(DWORD tid, DWORD pid)
{
    for (int i = 0; i < NTCTX; i++)
        if (tctx[i].tid == tid) {
            struct tctx *c = &tctx[i];
            sp_top = c->sp_top;
            cur_ss = c->cur_ss;
            cur_lin = c->cur_lin;
            w16_task_ss = c->task_ss;
            w16_saved_esp = c->saved_esp;
            w16_flat_ss = c->flat_ss;
            w16_flat_fs = c->flat_fs;
            w16_flat_gs = c->flat_gs;
            return;
        }
    /* a thread new to 16-bit code: the shared stack, below the frames
     * that waiting threads left on it; its process's task stack is known
     * (thunk.S w16_call16_asm sets the flat side) */
    u32 top = STACK_SIZE - 16;
    u16 tss = 0;
    for (int i = 0; i < NTCTX; i++) {
        if (tctx[i].tid && tctx[i].cur_ss == w16_stack_sel && tctx[i].sp_top < top)
            top = tctx[i].sp_top;
        if (tctx[i].tid && tctx[i].pid == pid && tctx[i].task_ss)
            tss = tctx[i].task_ss;
    }
    sp_top = top;
    cur_ss = w16_stack_sel;
    cur_lin = w16_stack_lin;
    w16_task_ss = tss;
}

void w16_lock(void)
{
    if (!lock_ready) {
        /* first use is in W16_Init or the loader, before a second thread can come */
        InitializeCriticalSection(&lock16);
        lock_ready = 1;
    }
    EnterCriticalSection(&lock16);
    DWORD me = GetCurrentThreadId();
    if (lock_depth && lock_owner != me) {
        lock_depth = 0;                 /* its holder ended while it held it (ExitProcess from a
                                         * task's INT 21h 4Ch, a crash): KERNEL32 handed us the
                                         * critical section, the globals are ours to load */
        ctx_tid = 0;
    }
    if (!lock_depth++ && w16_stack_sel) {
        if (ctx_tid != me) {
            if (ctx_tid)
                ctx_save();
            ctx_pid = GetCurrentProcessId();
            ctx_load(me, ctx_pid);
            ctx_tid = me;
        }
        /* a process that did not start the module it calls: the display
         * driver, whose code runs in every process that draws */
        if (int21_pid != ctx_pid)
            int21_register();
    }
    lock_owner = me;
}
void w16_unlock(void)
{
    if (!--lock_depth) {
        if (w16_stack_sel && ctx_tid != lock_owner) {   /* the first one: init made them */
            ctx_tid = lock_owner;
            ctx_pid = GetCurrentProcessId();
        }
        lock_owner = 0;
    }
    LeaveCriticalSection(&lock16);
}

/* KERNEL32's _EnterSysLevel (1), _LeaveSysLevel (-1) and _ConfirmWin16Lock
 * (0) of the Win16 lock: how often this thread holds it */
EXPORT u32 WINAPI W16_SysLock(int step)
{
    if (step > 0)
        w16_lock();
    else if (step < 0 && lock_ready && lock_owner == GetCurrentThreadId())
        w16_unlock();
    return lock_ready && lock_owner == GetCurrentThreadId() ? (u32)lock_depth : 0;
}

/* A built-in entry that waits (Yield, GetMessage, a modal dialog) lets
 * go of the lock meanwhile, as Windows 98 releases the Win16Mutex: a
 * callback on another thread (a timer, a MIDI driver) can then run its
 * 16-bit code. Returns how deep this thread held it. */
int w16_lock_drop(void)
{
    if (!lock_ready || lock_owner != GetCurrentThreadId())
        return 0;
    int n = lock_depth;
    for (int i = 0; i < n; i++)
        w16_unlock();
    return n;
}

void w16_lock_take(int n)
{
    for (int i = 0; i < n; i++)
        w16_lock();
}

/* The trace goes to the QEMU debug console and into a memory buffer
 * that W16_GetLog hands out (W16TEST /F writes it to a file on real
 * hardware, from plain 32-bit code after the driver's calls). */
#define LOG_SIZE 0x10000
static char *log_buf;
static u32 log_len;

void w16_log(const char *fmt, ...)
{
    char b[256];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vsnprintf_(b, sizeof b, fmt, ap);
    __builtin_va_end(ap);
    dbgout("w16: %s\n", b);
    /* W98RW_W16LOG=file: the trace also goes to that file (appended),
     * for emulators without the debug console */
    char path[MAX_PATH];
    if (GetEnvironmentVariableA("W98RW_W16LOG", path, sizeof path) - 1u < sizeof path - 1) {
        HANDLE fh = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (fh != INVALID_HANDLE_VALUE) {
            DWORD w;
            SetFilePointer(fh, 0, NULL, FILE_END);
            WriteFile(fh, b, (DWORD)strlen(b), &w, NULL);
            WriteFile(fh, "\r\n", 2, &w, NULL);
            CloseHandle(fh);
        }
    }
    /* W16HOST is shared. The same address in the first caller's
     * private heap can belong to a later caller's own data. */
    if (!log_buf)
        log_buf = mem_alloc(LOG_SIZE);
    for (u32 n = 0; log_buf && b[n] && log_len < LOG_SIZE - 2; n++)
        log_buf[log_len++] = b[n];
    if (log_buf && log_len <= LOG_SIZE - 2) {
        log_buf[log_len++] = '\r';
        log_buf[log_len++] = '\n';
    }
}

/* the trace so far: its address, *len its length in bytes */
EXPORT const char *WINAPI W16_GetLog(u32 *len)
{
    if (len)
        *len = log_len;
    return log_buf;
}

/* ------------------------------------------------------------ selectors */

static int dpmi(u32 ax, u32 *bx, u32 *cx, u32 *dx)
{
    u32 cf, b = bx ? *bx : 0, c = cx ? *cx : 0, d = dx ? *dx : 0;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+b"(b), "+c"(c), "+d"(d) : "a"(ax) : "memory", "cc");
    if (bx) *bx = b;
    if (cx) *cx = c;
    if (dx) *dx = d;
    return cf ? -1 : 0;
}

/* Only W16_MapLS aliases have a fixed backing buffer. A mini-VDD can
 * move even the driver's automatic data segment with _SetDescriptor,
 * without ever calling w16_sel_set. Ask DPMI for those bases. */
static u32 alias_base[8192];

int w16_sel_set(u16 sel, u32 base, u32 limit)
{
    u32 s = sel, hi = base >> 16, lo = base & 0xFFFF;
    alias_base[sel >> 3] = 0;
    if (dpmi(0x0007, &s, &hi, &lo))
        return -1;
    if (limit > 0xFFFFF)
        limit |= 0xFFF;
    hi = limit >> 16;
    lo = limit & 0xFFFF;
    return dpmi(0x0008, &s, &hi, &lo);
}

/* a new selector: code bit 0 = execute/read, else read/write data;
 * bit 1 = a USE32 segment (D/B bit set), else 16-bit */
u16 w16_sel_new(u32 base, u32 limit, int code)
{
    u32 ax, cx = 1, bx;
    __asm__ volatile("int $0x31\n jnc 1f\n xorl %%eax, %%eax\n1:"
                     : "=a"(ax), "+c"(cx) : "a"(0) : "memory", "cc", "edx");
    u16 sel = (u16)ax;
    if (!sel)
        return 0;
    bx = sel;
    cx = (code & 1 ? 0xFA : 0xF2) | (code & 2 ? 0x4000 : 0); /* present, DPL 3; CH: D/B bit */
    dpmi(0x0009, &bx, &cx, 0);
    w16_sel_set(sel, base, limit);
    return sel;
}

/* A huge block: n consecutive selectors __AHINCR (8) apart, tile i at
 * base + 64 KiB * i up to the end of the block, as Windows gives a global
 * block over 64 KiB (16-bit code steps through it with huge pointers) */
u16 w16_sel_tiles(u32 base, u32 size, u32 n)
{
    u32 ax, cx = n;
    __asm__ volatile("int $0x31\n jnc 1f\n xorl %%eax, %%eax\n1:"
                     : "=a"(ax), "+c"(cx) : "a"(0) : "memory", "cc", "edx");
    u16 sel = (u16)ax;
    if (!sel)
        return 0;
    for (u32 i = 0; i < n; i++) {
        u32 bx = sel + 8 * i, c = 0xF2;
        dpmi(0x0009, &bx, &c, 0);
        w16_sel_set((u16)(sel + 8 * i), base + (i << 16), size - (i << 16) - 1);
    }
    return sel;
}

static u32 sel_frees;

void w16_sel_free(u16 sel)
{
    u32 bx = sel;
    alias_base[sel >> 3] = 0;
    if (sel && !dpmi(0x0001, &bx, 0, 0))
        ++sel_frees;
}

/* GlobalDOSFree: DPMI 0101h frees the DOS block and its selector. The
 * caller's DS or ES may still hold it (check_segments). 0 when freed. */
int w16_dos_free(u16 sel)
{
    u32 ax = 0x0101, dx = sel, cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=c"(cf), "+a"(ax), "+d"(dx) :: "memory", "cc", "ebx");
    if (cf)
        return -1;
    alias_base[sel >> 3] = 0;
    ++sel_frees;
    return 0;
}

u32 w16_sel_base(u16 sel)
{
    u32 bx = sel, cx = 0, dx = 0;
    if ((sel & 4) && alias_base[sel >> 3])
        return alias_base[sel >> 3];
    if (sel == w16_stack_sel)
        return w16_stack_lin;
    if (dpmi(0x0006, &bx, &cx, &dx))
        return 0;
    return (cx << 16) | (dx & 0xFFFF);
}

u32 w16_sel_limit(u16 sel)
{
    u32 lim;
    if (!sel)
        return 0;
    __asm__ volatile("lsl %w1, %0\n jz 1f\n xorl %0, %0\n1:" : "=r"(lim) : "r"(sel) : "cc");
    return lim;
}

/* access rights byte and the high flags as LAR returns them, >> 8 */
u16 w16_sel_rights(u16 sel)
{
    u32 ar;
    __asm__ volatile("lar %w1, %0\n jz 1f\n xorl %0, %0\n1:" : "=r"(ar) : "r"(sel) : "cc");
    return (u16)((ar >> 8) & 0xF0FF);
}

void *w16_lin(segptr p)
{
    if (!SELOF(p))
        return 0;
    return (void *)(w16_sel_base(SELOF(p)) + OFFOF(p));
}

/* --------------------------------------------------------------- thunks */

static void put16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, (u16)v); put16(p + 2, (u16)(v >> 16)); }

static int init(void);
int w16_host_init(void)
{
    if (inited)
        int21_register();
    return init();
}

static int init(void)
{
    if (inited)
        return inited > 0 ? 0 : -1;
    inited = -1;
    char logp[4];
    if (GetEnvironmentVariableA("W98RW_W16LOG", logp, sizeof logp))
        w16_trace = 1;
    __asm__ volatile("movw %%cs, %0" : "=m"(w16_flat_cs));
    __asm__ volatile("movw %%ds, %0" : "=m"(w16_flat_ds));
    __asm__ volatile("movw %%ss, %0" : "=m"(w16_flat_ss));
    __asm__ volatile("movw %%fs, %0" : "=m"(w16_flat_fs));
    __asm__ volatile("movw %%gs, %0" : "=m"(w16_flat_gs));
    w16_stack_lin = (u32)mem_alloc(STACK_SIZE);
    thunk = mem_alloc(THUNK_SIZE);
    if (!w16_stack_lin || !thunk)
        return -1;
    w16_stack_sel = w16_sel_new(w16_stack_lin, STACK_SIZE - 1, 0);
    thunk_sel = w16_sel_new((u32)thunk, THUNK_SIZE - 1, 1);
    if (!w16_stack_sel || !thunk_sel)
        return -1;
    sp_top = STACK_SIZE - 16;
    cur_ss = w16_stack_sel;
    cur_lin = w16_stack_lin;
    /* return stub: JMP FAR w16_ret32 (32-bit offset in 16-bit code) */
    thunk[RETSTUB] = 0x66;
    thunk[RETSTUB + 1] = 0xEA;
    put32(thunk + RETSTUB + 2, (u32)w16_ret32);
    put16(thunk + RETSTUB + 6, w16_flat_cs);
    thunk[QUICKSTUB] = 0x66;
    thunk[QUICKSTUB + 1] = 0xEA;
    put32(thunk + QUICKSTUB + 2, (u32)w16_quick_ret);
    put16(thunk + QUICKSTUB + 6, w16_flat_cs);
    for (int i = 0; i < NBUILTIN; i++)
        stubs[i] = mem_alloc((u32)(builtins[i]->n ? builtins[i]->n : 1) * 2);
    w16_kernel_init();
    int21_hook();
    inited = 1;
    if (w16_trace)
        w16_log("stack %x, thunks %x, flat cs %x ds %x", w16_stack_sel, thunk_sel, w16_flat_cs, w16_flat_ds);
    return 0;
}

/* INT 21h of our 16-bit code comes to a stub like the entries' (PUSH
 * DWORD INT21_ID; JMP FAR w16_entry32) that returns with IRETD: the
 * kernel pushes 32-bit interrupt frames for the desktop. dos16.c serves
 * the call. */
static void int21_hook(void)
{
    u8 *p = thunk + thunk_next;
    p[0] = 0x66; p[1] = 0x68;
    put32(p + 2, INT21_ID);
    p[6] = 0x66; p[7] = 0xEA;
    put32(p + 8, (u32)w16_entry32);
    put16(p + 12, w16_flat_cs);
    p[14] = 0x66; p[15] = 0xCF;                     /* IRETD */
    int21_stub = (u16)thunk_next;
    thunk_next += STUBLEN;
    p = thunk + thunk_next;
    p[0] = 0xCD; p[1] = 0x2F; p[2] = 0xCB;          /* INT 2Fh; RETF (W16_ScreenSwitch) */
    mux_stub = (u16)thunk_next;
    thunk_next += 4;
    int21_register();
}

/* The stub for INT 21h of 16-bit code in the current address space. Each
 * process has its own, and without it the kernel takes the process for one
 * without 16-bit Windows code: INT 21h goes to DOS, and an INT 2Fh hook
 * gets a 32-bit frame that its 16-bit IRET cannot return from. So w16_lock
 * calls this when another process comes. */
static void int21_register(void)
{
    if (!int21_stub)
        return;
    int21_pid = GetCurrentProcessId();
    if (!vendor_have()) {
        w16_log("no vendor API: INT 21h of 16-bit code goes to DOS as it is");
        return;
    }
    u32 c = thunk_sel, d = int21_stub;
    vendor(W98RW_SET_WIN16_INT21, NULL, &c, &d, 0);
}

/* the 16-bit entry point of entry idx of built-in module b */
u16 w16_stub(const struct w16builtin *b, int idx)
{
    int m = 0;
    while (m < NBUILTIN && builtins[m] != b)
        m++;
    if (m == NBUILTIN || idx < 0 || idx >= b->n)
        return 0;
    if (stubs[m][idx])
        return stubs[m][idx];
    if (thunk_next + STUBLEN > THUNK_SIZE)
        return 0;
    u8 *p = thunk + thunk_next;
    p[0] = 0x66; p[1] = 0x68;                       /* PUSH DWORD id */
    put32(p + 2, ((u32)m << 16) | (u32)idx);
    p[6] = 0x66; p[7] = 0xEA;                       /* JMP FAR w16_entry32 */
    put32(p + 8, (u32)w16_entry32);
    put16(p + 12, w16_flat_cs);
    p[14] = 0xCA;                                   /* RETF n */
    put16(p + 15, b->e[idx].argbytes);
    stubs[m][idx] = (u16)thunk_next;
    thunk_next += STUBLEN;
    return stubs[m][idx];
}

u16 w16_thunk_sel(void) { return thunk_sel; }

/* An entry of a Win16 system module that we do not implement (the list
 * of entries is spec16.c): a stub like the others that logs its name
 * the first time, returns 0 in DX:AX and pops the Pascal arguments, so
 * the caller goes on and the trace says what is missing. */
#define NUNIMPL 1024
static struct { const char *mod; const struct w16known *k; u16 stub; u8 said; } unimpl[NUNIMPL];
static int nunimpl;

u16 w16_unimpl(const char *mod, const struct w16known *k)
{
    for (int i = 0; i < nunimpl; i++)
        if (unimpl[i].k == k)
            return unimpl[i].stub;
    if (nunimpl == NUNIMPL || thunk_next + STUBLEN > THUNK_SIZE)
        return 0;
    u8 *p = thunk + thunk_next;
    p[0] = 0x66; p[1] = 0x68;
    put32(p + 2, (UNIMPL_HI << 16) | (u32)nunimpl);
    p[6] = 0x66; p[7] = 0xEA;
    put32(p + 8, (u32)w16_entry32);
    put16(p + 12, w16_flat_cs);
    p[14] = 0xCA;                                   /* RETF n; n not known: 0 */
    put16(p + 15, k->argbytes == 0xFF ? 0 : k->argbytes);
    unimpl[nunimpl].mod = mod;
    unimpl[nunimpl].k = k;
    unimpl[nunimpl].stub = (u16)thunk_next;
    thunk_next += STUBLEN;
    return unimpl[nunimpl++].stub;
}

const struct w16known *w16_known_ord(const char *mod, u16 ord)
{
    for (int i = 0; i < w16_nknown; i++)
        if (!stricmp_(w16_known[i].name, mod))
            for (int j = 0; j < w16_known[i].n; j++)
                if (w16_known[i].e[j].ord == ord)
                    return &w16_known[i].e[j];
    return 0;
}

const struct w16known *w16_known_name(const char *mod, const char *name)
{
    for (int i = 0; i < w16_nknown; i++)
        if (!stricmp_(w16_known[i].name, mod))
            for (int j = 0; j < w16_known[i].n; j++)
                if (!stricmp_(w16_known[i].e[j].name, name))
                    return &w16_known[i].e[j];
    return 0;
}

/* RETF n for entries that pop a count only known when called
 * (CallProc32W): the handler sets w16_pop */
int w16_pop = -1;
static u16 retf_at[256];

static u16 retf_stub(u16 n)
{
    if (n & 1 || n / 2 >= 256)
        return 0;
    if (!retf_at[n / 2]) {
        if (thunk_next + 4 > THUNK_SIZE)
            return 0;
        u8 *p = thunk + thunk_next;
        p[0] = 0xCA;
        put16(p + 1, n);
        retf_at[n / 2] = (u16)thunk_next;
        thunk_next += 4;
    }
    return retf_at[n / 2];
}

/* CLC or STC, then RETF: for DOS3Call, whose callers test the carry flag
 * as after INT 21h. The handler sets w16_carry. */
int w16_carry = -1;
static u16 carry_stub(int cf)
{
    static u16 at[2];
    if (!at[cf]) {
        if (thunk_next + 4 > THUNK_SIZE)
            return 0;
        u8 *p = thunk + thunk_next;
        p[0] = cf ? 0xF9 : 0xF8;
        p[1] = 0xCB;
        at[cf] = (u16)thunk_next;
        thunk_next += 4;
    }
    return at[cf];
}

/* The entry C16ThkSL01's rewritten stubs jump to (win16-thunks.md 6.5):
 * at 0 the plain entry (EAX = 0, EDX = the connection), at 35h the one
 * Rendition's CSVERITE.DLL makes its own stub for: EAX = the flat target
 * table, which our function gets as EAX = -1, EDX = the table. to: the
 * thunk of KERNEL.631 in the same segment. 0 when the segment is full. */
u16 w16_sl01_code(u16 to)
{
    static u16 at;
    if (!at) {
        if (thunk_next + 0x40 > THUNK_SIZE)
            return 0;
        static const u8 direct[] = { 0x66, 0x8B, 0xD0,          /* mov edx, eax */
                                     0x66, 0x83, 0xC8, 0xFF };  /* or eax, -1 */
        u8 *p = thunk + thunk_next;
        u16 rel;
        memset(p, 0x90, 0x40);
        p[0] = 0xE9;                                            /* jmp near to */
        rel = (u16)(to - (thunk_next + 3));
        memcpy(p + 1, &rel, 2);
        memcpy(p + 0x35, direct, sizeof direct);
        p[0x35 + sizeof direct] = 0xE9;
        rel = (u16)(to - (thunk_next + 0x35 + sizeof direct + 3));
        memcpy(p + 0x36 + sizeof direct, &rel, 2);
        at = (u16)thunk_next;
        thunk_next += 0x40;
    }
    return at;
}

/* The thunk saved the Win16 segments before switching to flat selectors.
 * A nested call can free one of them while INT 31h only sees the flat
 * registers. Check the saved ones before thunk.S reloads them. */
static void check_segments(struct w16frame *f, u32 before)
{
    if (before == sel_frees)
        return;
    if ((f->ds & 4) && !w16_sel_rights((u16)f->ds)) f->ds = 0;
    if ((f->es & 4) && !w16_sel_rights((u16)f->es)) f->es = 0;
    if ((f->fs & 4) && !w16_sel_rights((u16)f->fs)) f->fs = 0;
    if ((f->gs & 4) && !w16_sel_rights((u16)f->gs)) f->gs = 0;
}

void w16_dispatch(u32 sp, u32 ss)
{
    u32 base = (u16)ss == w16_stack_sel ? w16_stack_lin : w16_sel_base((u16)ss);
    struct w16frame *f = (struct w16frame *)(base + (sp & 0xFFFF));
    u32 saved = sp_top, saved_lin = cur_lin;
    u32 before = sel_frees;
    u16 saved_ss = cur_ss;
    /* calls we make back into 16-bit code go on below the caller, on the
     * stack it is on: a driver's interrupt callback runs on the kernel's
     * while the code it interrupted may be deep in w16_stack, and sp_top
     * says nothing of how deep */
    sp_top = (sp & 0xFFFF) - 8;
    cur_ss = (u16)ss;
    cur_lin = base;
#define sp_top_restore() (sp_top = saved, cur_ss = saved_ss, cur_lin = saved_lin)
    if (f->id == INT21_ID) {        /* after the id: EIP, CS, EFLAGS of the INT */
        u32 *fl = (u32 *)(f->args + 4);
        if (w16_int21(f))
            *fl |= 1;
        else
            *fl &= ~1u;
        check_segments(f, before);
        sp_top_restore();
        w16_jret[0] = (u32)int21_stub + 14;
        w16_jret[1] = thunk_sel;
        return;
    }
    if (f->id >> 16 == UNIMPL_HI) {
        u32 i = f->id & 0xFFFF;
        if (!unimpl[i].said || w16_trace)
            w16_log("%s.%u %s: not implemented, returns 0 (from %x:%x)", unimpl[i].mod, unimpl[i].k->ord,
                    unimpl[i].k->name, f->cs, f->ip);
        unimpl[i].said = 1;
        f->eax &= 0xFFFF0000u;
        f->edx &= 0xFFFF0000u;
        sp_top_restore();
        w16_jret[0] = unimpl[i].stub + 14u;
        w16_jret[1] = thunk_sel;
        return;
    }
    const struct w16builtin *b = builtins[f->id >> 16];
    const struct w16entry *e = &b->e[f->id & 0xFFFF];
    if (w16_trace)
        w16_log("%s.%u %s from %x:%x", b->name, e->ord, e->name, f->cs, f->ip);
    u32 r = e->fn ? e->fn(f) : 0;
    check_segments(f, before);
    f->eax = (f->eax & 0xFFFF0000u) | (r & 0xFFFF);
    f->edx = (f->edx & 0xFFFF0000u) | (r >> 16);
    sp_top_restore();
    w16_jret[0] = stubs[f->id >> 16][f->id & 0xFFFF] + 14;
    w16_jret[1] = thunk_sel;
    if (w16_pop >= 0) {             /* a variable argument count */
        u16 r2 = retf_stub((u16)w16_pop);
        if (r2)
            w16_jret[0] = r2;
        w16_pop = -1;
    }
    if (w16_carry >= 0) {
        u16 r2 = carry_stub(w16_carry);
        if (r2)
            w16_jret[0] = r2;
        w16_carry = -1;
    }
}

u32 w16_call(segptr fn, struct w16regs *r, const u16 *args, int n)
{
    struct w16regs tmp;
    if (!r) {
        memset(&tmp, 0, sizeof tmp);
        r = &tmp;
    }
    if (!r->ds)
        r->ds = w16_stack_sel;
    w16_lock();
    u32 sp = (sp_top - 4 - 2 * (u32)n) & ~1u;
    if (sp < (cur_ss == w16_stack_sel ? 0x800u : 0x100u) || sp > sp_top) {
        w16_unlock();
        w16_log("16-bit stack exhausted");
        return 0;
    }
    u16 *st = (u16 *)(cur_lin + sp);
    st[0] = RETSTUB;
    st[1] = thunk_sel;
    for (int i = 0; i < n; i++)
        st[2 + (n - 1 - i)] = args[i];
    u32 saved = sp_top;
    sp_top = sp;
    w16_call16_asm(OFFOF(fn), SELOF(fn), cur_ss, (u16)sp, r);
    sp_top = saved;
    w16_unlock();
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
}

/* A Win16 task's start: its entry point on its own stack ss:sp (the
 * registers as the loader sets them); calls the task makes into us and
 * back stay on that stack. Returns AX if the entry point returns. */
u32 w16_start_task(segptr fn, struct w16regs *r, u16 ss, u16 sp)
{
    w16_lock();
    u32 saved = sp_top, saved_lin = cur_lin;
    u16 saved_ss = cur_ss;
    w16_task_ss = ss;
    cur_ss = ss;
    cur_lin = w16_sel_base(ss);
    sp = (u16)((sp - 4) & ~1u);
    u16 *st = (u16 *)(cur_lin + sp);
    st[0] = RETSTUB;
    st[1] = thunk_sel;
    sp_top = sp;
    w16_call16_asm(OFFOF(fn), SELOF(fn), ss, sp, r);
    sp_top = saved;
    cur_ss = saved_ss;
    cur_lin = saved_lin;
    w16_unlock();
    return r->eax & 0xFFFF;
}

/* ----------------------------------------------------------- exported */

EXPORT int WINAPI W16_Init(int trace)
{
    if (trace)
        w16_trace = 1;
    if (inited)
        int21_register();               /* another process: its own address space */
    return init();
}

/* load an NE module (and the modules it imports); its handle or 0 */
EXPORT u16 WINAPI W16_LoadModule(const char *path)
{
    if (init())
        return 0;
    w16_lock();
    struct w16mod *m = w16_open(path);
    w16_unlock();
    return m ? m->hmod : 0;
}

EXPORT segptr WINAPI W16_GetProcAddress(u16 hmod, const char *name)
{
    struct w16mod *m = w16_by_handle(hmod);
    if (!m)
        return 0;
    w16_lock();
    segptr p = (u32)name < 0x10000 ? w16_proc(m, (u16)(u32)name) : w16_proc_name(m, name);
    w16_unlock();
    return p;
}

/* Pascal call: args[0] is the first argument; returns DX:AX */
EXPORT u32 WINAPI W16_CallProc(segptr fn, const u16 *args, int nwords, struct w16regs *r)
{
    if (init())
        return 0;
    return w16_call(fn, r, args, nwords);
}

/* The same for the display driver, which GDI32 calls for every figure: the
 * arguments as they lie on the 16-bit stack, the last one lowest, n dwords
 * (the lowest word may be one that is not the callee's: skip = 1). The
 * registers do not matter. When nobody has the Win16 lock and the globals
 * are this thread's from its last call, taking it is a few stores: no other
 * thread runs while one is in the shared DLLs, only once 16-bit code does. */
EXPORT u32 WINAPI W16_CallArgs(segptr fn, const u32 *args, int n, int skip)
{
    DWORD me;
    __asm__ volatile("movl %%fs:%c1, %0" : "=r"(me) : "i"(W98RW_TEB_TID));
    int quick = lock_ready && !lock_depth && !lock16.OwningThread && ctx_tid == me && int21_pid == ctx_pid;
    if (quick) {
        lock16.OwningThread = (HANDLE)me;
        lock16.RecursionCount = 1;
        lock16.LockCount = 0;
        lock_owner = me;
        lock_depth = 1;
    } else {
        if (init())
            return 0;
        w16_lock();
    }
    u32 r = 0, saved = sp_top, sp = (saved & ~3u) - 4 - 4 * (u32)n;
    if (sp < 0x800 || sp > saved) {
        w16_log("16-bit stack exhausted");
    } else {
        u32 *st = (u32 *)(cur_lin + sp + 4);
        int left = n;
        __asm__ volatile("rep movsl" : "+D"(st), "+S"(args), "+c"(left) :: "memory");
        sp += (u32)skip * 2;
        *(u32 *)(cur_lin + sp) = SEGPTR(thunk_sel, QUICKSTUB);
        sp_top = sp;
        r = w16_quick_asm(OFFOF(fn), SELOF(fn), cur_ss, sp);
        sp_top = saved;
    }
    /* somebody may have waited in the meantime, but nothing is handed over:
     * a waiting thread asks again */
    if (quick && lock_depth == 1) {
        lock_depth = 0;
        lock_owner = 0;
        lock16.RecursionCount = 0;
        lock16.OwningThread = NULL;
        lock16.LockCount = -1;
    } else {
        w16_unlock();
    }
    return r;
}

/* W16_TryCallProc: as W16_CallProc, but an exception in the call ends it
 * with *fault = 1 and 0 as the result. For the installed display driver's
 * start: without the driver there is still VBE. The frame on the stack:
 * next, handler, esp, ebp, landing. */
struct try_frame { void *next, *handler; u32 esp, ebp, landing; };

EXCEPTION_DISPOSITION __attribute__((used, cdecl)) w16_try_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *dc);
EXCEPTION_DISPOSITION __attribute__((used, cdecl)) w16_try_handler(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *dc)
{
    (void)dc;
    if (rec->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND))
        return ExceptionContinueSearch;
    struct try_frame *t = frame;
    dbgout("w16: exception %x at %x:%x, the call is given up\n", rec->ExceptionCode, ctx->SegCs & 0xFFFF, ctx->Eip);
    if (w16_trace)
        dbgout("w16:   address %x, eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x, ds %x es %x fs %x gs %x\n",
               rec->NumberParameters > 1 ? rec->ExceptionInformation[1] : 0, ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx,
               ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp, ctx->SegDs & 0xFFFF, ctx->SegEs & 0xFFFF, ctx->SegFs & 0xFFFF,
               ctx->SegGs & 0xFFFF);
    RtlUnwind(frame, NULL, rec, 0);
    ctx->Esp = t->esp;
    ctx->Ebp = t->ebp;
    ctx->Eip = t->landing;
    ctx->Eax = 1;
    return ExceptionContinueExecution;
}

struct try_call { segptr fn; const u16 *args; int nwords; u32 result; };
void __attribute__((used, cdecl)) w16_try_body(struct try_call *c);
void __attribute__((used, cdecl)) w16_try_body(struct try_call *c) { c->result = w16_call(c->fn, NULL, c->args, c->nwords); }

int w16_try_asm(struct try_call *c);    /* 1: there was an exception */
__asm__(".text\n"
        "_w16_try_asm:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "subl $20, %esp\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, (%esp)\n\t"
        "movl $_w16_try_handler, 4(%esp)\n\t"
        "movl %esp, 8(%esp)\n\t"
        "movl %ebp, 12(%esp)\n\t"
        "movl $1f, 16(%esp)\n\t"
        "movl %esp, %fs:0\n\t"
        "pushl 8(%ebp)\n\t"
        "call _w16_try_body\n\t"
        "xorl %eax, %eax\n"
        "1:\n\t"
        "leal -32(%ebp), %esp\n\t"
        "popl %fs:0\n\t"
        "addl $16, %esp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret\n");

EXPORT u32 WINAPI W16_TryCallProc(segptr fn, const u16 *args, int nwords, int *fault)
{
    *fault = 0;
    if (init())
        return 0;
    w16_lock();
    struct try_call c = { fn, args, nwords, 0 };
    u32 sp = sp_top, lin = cur_lin;
    u16 ss = cur_ss, task = w16_task_ss;
    int depth = lock_depth;
    if (w16_try_asm(&c)) {
        *fault = 1;
        c.result = 0;
        sp_top = sp;
        cur_lin = lin;
        cur_ss = ss;
        w16_task_ss = task;
        while (lock_depth > depth)
            w16_unlock();
    }
    w16_unlock();
    return c.result;
}

/* The screen goes to a full-screen DOS program (on 0) or comes back (1):
 * INT 2Fh AX=4001h or 4002h, for the protected mode hook a display driver
 * has set in Enable. It must come from 16-bit code: such a hook returns
 * with a 16-bit IRET. */
EXPORT void WINAPI W16_ScreenSwitch(int on)
{
    struct w16regs r = {0};
    if (!inited || !mux_stub)
        return;
    r.eax = on ? 0x4002 : 0x4001;
    W16_CallProc(SEGPTR(thunk_sel, mux_stub), NULL, 0, &r);
}

/* FT_Thunk's call: n bytes of arguments as they are on the 32-bit stack
 * (the first argument lowest); bit i of map marks the dword at bytes + 4i
 * as a flat pointer into the bytes, which becomes a 16:16 pointer to the
 * same place in the copy on the 16-bit stack. The copy, as the routine
 * left it, goes back to bytes. Returns DX:AX. */
static u32 call_bytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r, u32 *popped)
{
    if (init())
        return 0;
    if (!r->ds)
        r->ds = w16_stack_sel;
    n &= ~1u;
    w16_lock();
    u32 sp = (sp_top - 4 - n) & ~1u;
    if (sp < (cur_ss == w16_stack_sel ? 0x800u : 0x100u) || sp > sp_top || n > 0x400) {
        w16_unlock();
        w16_log("16-bit stack exhausted");
        return 0;
    }
    u8 *st = (u8 *)(cur_lin + sp);
    ((u16 *)st)[0] = RETSTUB;
    ((u16 *)st)[1] = thunk_sel;
    memcpy(st + 4, bytes, n);
    for (u32 i = 0; i < 32 && 4 * i + 4 <= n; i++)
        if (map & (1u << i)) {
            u32 p = *(u32 *)(bytes + 4 * i);
            if (p >= (u32)bytes && p < (u32)bytes + n)
                *(u32 *)(st + 4 + 4 * i) = SEGPTR(cur_ss, sp + 4 + (p - (u32)bytes));
        }
    u32 saved = sp_top;
    sp_top = sp;
    u32 end = w16_call16_asm(OFFOF(fn), SELOF(fn), cur_ss, (u16)sp, r);
    sp_top = saved;
    if (popped && end - (sp + 4) <= n)
        *popped = end - (sp + 4);
    memcpy(bytes, st + 4, n);
    w16_unlock();
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
}

EXPORT u32 WINAPI W16_CallBytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r)
{
    return call_bytes(fn, bytes, n, map, r, NULL);
}

/* QT_Thunk: the copied area may include saved values above the arguments.
 * Only the 16-bit callee knows how many bytes to remove from the stack. */
EXPORT u32 WINAPI W16_CallQT(segptr fn, u8 *bytes, u32 n, u32 *popped)
{
    struct w16regs r = {0};
    *popped = 0;
    return call_bytes(fn, bytes, n, 0, &r, popped);
}

/* the automatic data segment of a module, for calls that need it in DS */
EXPORT u16 WINAPI W16_ModuleDS(u16 hmod)
{
    struct w16mod *m = w16_by_handle(hmod);
    return m && m->autods ? m->seg[m->autods - 1].sel : 0;
}

/* a 16:16 alias of flat memory (as KERNEL32's MapLS), and back */
EXPORT segptr WINAPI W16_MapLS(const void *p, u32 len)
{
    if (!p)
        return 0;
    if (init())
        return 0;
    u16 sel = w16_sel_new((u32)p, len ? len - 1 : 0xFFFF, 0);
    if (sel)
        alias_base[sel >> 3] = (u32)p;
    return SEGPTR(sel, 0);
}

EXPORT void WINAPI W16_UnMapLS(segptr p) { w16_sel_free(SELOF(p)); }

EXPORT void *WINAPI W16_MapSL(segptr p) { return w16_lin(p); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)h; (void)why; (void)r;
    return TRUE;
}

/* Every entry of our built-in modules against the list of the system
 * modules' entries (spec16.c): the bytes of arguments its RETF pops must
 * be the same. Returns the number that differ and logs them (W16TEST). */
EXPORT int WINAPI W16_CheckTables(void)
{
    int bad = 0;
    for (int m = 0; m < NBUILTIN; m++)
        for (int i = 0; i < builtins[m]->n; i++) {
            const struct w16entry *e = &builtins[m]->e[i];
            const struct w16known *k = w16_known_ord(builtins[m]->name, e->ord);
            if (k && k->argbytes != 0xFF && k->argbytes != e->argbytes && e->fn) {
                w16_log("%s.%u %s pops %u, the system's %s pops %u", builtins[m]->name, e->ord, e->name,
                        e->argbytes, k->name, k->argbytes);
                bad++;
            }
        }
    return bad;
}
