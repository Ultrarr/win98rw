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
#define NBUILTIN (int)COUNT(builtins)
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

static u16 sel_alloc(u32 n)
{
    u32 ax, cx = n;
    __asm__ volatile("int $0x31\n jnc 1f\n xorl %%eax, %%eax\n1:"
                     : "=a"(ax), "+c"(cx) : "a"(0) : "memory", "cc", "edx");
    return (u16)ax;
}

static void sel_init(u16 sel, u32 base, u32 limit, int code)
{
    u32 bx = sel, cx = (code & 1 ? 0xFA : 0xF2) | (code & 2 ? 0x4000 : 0); /* present, DPL 3; CH: D/B bit */
    dpmi(0x0009, &bx, &cx, 0);
    w16_sel_set(sel, base, limit);
}

/* a new selector: code bit 0 = execute/read, else read/write data;
 * bit 1 = a USE32 segment (D/B bit set), else 16-bit */
u16 w16_sel_new(u32 base, u32 limit, int code)
{
    u16 sel = sel_alloc(1);
    if (sel)
        sel_init(sel, base, limit, code);
    return sel;
}

/* Memory of any size: consecutive selectors __AHINCR (8) apart, tile i at
 * p + 64 KiB * i up to the end of the block, as Windows gives a global
 * block over 64 KiB (16-bit code steps through it with huge pointers).
 * *n: how many. */
u16 w16_sels_new(const void *p, u32 size, u16 *n)
{
    u32 k = size ? (size + 0xFFFF) >> 16 : 1;
    u16 sel = sel_alloc(k);
    if (!size)
        size = 1;
    for (u32 i = 0; sel && i < k; i++)
        sel_init((u16)(sel + 8 * i), (u32)p + (i << 16), size - (i << 16) - 1, 0);
    *n = (u16)k;
    return sel;
}

void w16_sels_free(u16 sel, u32 n)
{
    for (u32 i = 0; i < n; i++)
        w16_sel_free((u16)(sel + 8 * i));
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

/* JMP FAR to flat 32-bit code, from 16-bit code */
static void put_jmp(u8 *p, void (*to)(void))
{
    p[0] = 0x66; p[1] = 0xEA;
    put32(p + 2, (u32)to);
    put16(p + 6, w16_flat_cs);
}

/* n bytes of the thunk segment: their offset, 0 when it is full */
static u16 thunk_take(u32 n)
{
    if (thunk_next + n > THUNK_SIZE)
        return 0;
    thunk_next += n;
    return (u16)(thunk_next - n);
}

/* PUSH DWORD id; JMP FAR w16_entry32; RETF pop */
static u16 entry_stub(u32 id, u16 pop)
{
    u16 at = thunk_take(STUBLEN);
    if (at) {
        u8 *p = thunk + at;
        p[0] = 0x66; p[1] = 0x68;
        put32(p + 2, id);
        put_jmp(p + 6, w16_entry32);
        p[14] = 0xCA;
        put16(p + 15, pop);
    }
    return at;
}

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
    put_jmp(thunk + RETSTUB, w16_ret32);
    put_jmp(thunk + QUICKSTUB, w16_quick_ret);
    for (int i = 0; i < NBUILTIN; i++)
        stubs[i] = mem_alloc((u32)(builtins[i]->n ? builtins[i]->n : 1) * 2);
    int21_hook();
    inited = 1;
    if (w16_trace)
        w16_log("stack %x, thunks %x, flat cs %x ds %x", w16_stack_sel, thunk_sel, w16_flat_cs, w16_flat_ds);
    return 0;
}

/* INT 21h of our 16-bit code comes to a stub like the entries' that returns
 * with IRETD: the kernel pushes 32-bit interrupt frames for the desktop.
 * dos16.c serves the call. */
static void int21_hook(void)
{
    int21_stub = entry_stub(INT21_ID, 0);
    u8 *p = thunk + int21_stub;
    p[14] = 0x66; p[15] = 0xCF;                     /* IRETD */
    mux_stub = thunk_take(4);
    p = thunk + mux_stub;
    p[0] = 0xCD; p[1] = 0x2F; p[2] = 0xCB;          /* INT 2Fh; RETF (W16_ScreenSwitch) */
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
    if (!stubs[m][idx])
        stubs[m][idx] = entry_stub(((u32)m << 16) | (u32)idx, b->e[idx].argbytes);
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
    u16 st = nunimpl < NUNIMPL ? entry_stub((UNIMPL_HI << 16) | (u32)nunimpl, k->argbytes == 0xFF ? 0 : k->argbytes) : 0;
    if (st) {                                       /* argbytes not known: 0 */
        unimpl[nunimpl].mod = mod;
        unimpl[nunimpl].k = k;
        unimpl[nunimpl++].stub = st;
    }
    return st;
}

/* the entry of that name, or without one of that ordinal */
static const struct w16known *known(const char *mod, const char *name, u16 ord)
{
    for (int i = 0; i < w16_nknown; i++)
        if (!stricmp_(w16_known[i].name, mod))
            for (int j = 0; j < w16_known[i].n; j++) {
                const struct w16known *k = &w16_known[i].e[j];
                if (name ? !stricmp_(k->name, name) : k->ord == ord)
                    return k;
            }
    return 0;
}

const struct w16known *w16_known_ord(const char *mod, u16 ord) { return known(mod, 0, ord); }
const struct w16known *w16_known_name(const char *mod, const char *name) { return known(mod, name, 0); }

/* a built-in module by name; the other system modules (SYSTEM, SOUND):
 * every entry a stub */
const struct w16builtin *w16_builtin(const char *name)
{
    static struct w16builtin empty[16];
    for (int i = 0; i < NBUILTIN; i++)
        if (!stricmp_(name, builtins[i]->name))
            return builtins[i];
    for (int i = 0; i < w16_nknown && i < (int)COUNT(empty); i++)
        if (!stricmp_(name, w16_known[i].name)) {
            empty[i].name = w16_known[i].name;
            return &empty[i];
        }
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
    if (!retf_at[n / 2] && (retf_at[n / 2] = thunk_take(4)) != 0) {
        u8 *p = thunk + retf_at[n / 2];
        p[0] = 0xCA;
        put16(p + 1, n);
    }
    return retf_at[n / 2];
}

/* CLC or STC, then RETF: for DOS3Call, whose callers test the carry flag
 * as after INT 21h. The handler sets w16_carry. */
int w16_carry = -1;
static u16 carry_stub(int cf)
{
    static u16 at[2];
    if (!at[cf] && (at[cf] = thunk_take(4)) != 0) {
        u8 *p = thunk + at[cf];
        p[0] = cf ? 0xF9 : 0xF8;
        p[1] = 0xCB;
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
    if (!at && (at = thunk_take(0x40)) != 0) {
        static const u8 direct[] = { 0x66, 0x8B, 0xD0,          /* mov edx, eax */
                                     0x66, 0x83, 0xC8, 0xFF };  /* or eax, -1 */
        const u32 second = 0x35 + sizeof direct;
        u8 *p = thunk + at;
        memset(p, 0x90, 0x40);
        p[0] = 0xE9;                                            /* jmp near to */
        put16(p + 1, (u16)(to - (at + 3)));
        memcpy(p + 0x35, direct, sizeof direct);
        p[second] = 0xE9;
        put16(p + second + 1, (u16)(to - (at + second + 3)));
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
    u16 saved_ss = cur_ss, hi = (u16)(f->id >> 16), lo = (u16)f->id;
    u32 ret;                        /* what the thunk goes on with */
    /* calls we make back into 16-bit code go on below the caller, on the
     * stack it is on: a driver's interrupt callback runs on the kernel's
     * while the code it interrupted may be deep in w16_stack, and sp_top
     * says nothing of how deep */
    sp_top = (sp & 0xFFFF) - 8;
    cur_ss = (u16)ss;
    cur_lin = base;
    if (f->id == INT21_ID) {        /* after the id: EIP, CS, EFLAGS of the INT */
        u32 *fl = (u32 *)(f->args + 4);
        if (w16_int21(f))
            *fl |= 1;
        else
            *fl &= ~1u;
        ret = int21_stub + 14u;
    } else if (hi == UNIMPL_HI) {
        if (!unimpl[lo].said || w16_trace)
            w16_log("%s.%u %s: not implemented, returns 0 (from %x:%x)", unimpl[lo].mod, unimpl[lo].k->ord,
                    unimpl[lo].k->name, f->cs, f->ip);
        unimpl[lo].said = 1;
        f->eax &= 0xFFFF0000u;
        f->edx &= 0xFFFF0000u;
        ret = unimpl[lo].stub + 14u;
    } else {
        const struct w16builtin *b = builtins[hi];
        const struct w16entry *e = &b->e[lo];
        if (w16_trace)
            w16_log("%s.%u %s from %x:%x", b->name, e->ord, e->name, f->cs, f->ip);
        u32 r = e->fn ? e->fn(f) : 0;
        f->eax = (f->eax & 0xFFFF0000u) | (r & 0xFFFF);
        f->edx = (f->edx & 0xFFFF0000u) | (r >> 16);
        ret = stubs[hi][lo] + 14u;
        if (w16_pop >= 0) {         /* a variable argument count */
            u16 r2 = retf_stub((u16)w16_pop);
            if (r2)
                ret = r2;
            w16_pop = -1;
        }
        if (w16_carry >= 0) {
            u16 r2 = carry_stub(w16_carry);
            if (r2)
                ret = r2;
            w16_carry = -1;
        }
    }
    check_segments(f, before);
    sp_top = saved;
    cur_ss = saved_ss;
    cur_lin = saved_lin;
    w16_jret[0] = ret;
    w16_jret[1] = thunk_sel;
}

/* room for the return address and n bytes of arguments on the 16-bit
 * stack: its offset, 0 (logged) when there is none */
static u32 stack_take(u32 n)
{
    u32 sp = (sp_top - 4 - n) & ~1u;
    if (sp >= (cur_ss == w16_stack_sel ? 0x800u : 0x100u) && sp <= sp_top)
        return sp;
    w16_log("16-bit stack exhausted");
    return 0;
}

/* calls fn with the arguments that lie above sp + 4; SP when it returned */
static u32 run16(segptr fn, u32 sp, struct w16regs *r)
{
    u32 saved = sp_top;
    *(u32 *)(cur_lin + sp) = SEGPTR(thunk_sel, RETSTUB);
    sp_top = sp;
    u32 end = w16_call16_asm(OFFOF(fn), SELOF(fn), cur_ss, (u16)sp, r);
    sp_top = saved;
    return end;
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
    u32 sp = stack_take(2 * (u32)n);
    if (!sp) {
        w16_unlock();
        return 0;
    }
    u16 *st = (u16 *)(cur_lin + sp + 4);
    for (int i = 0; i < n; i++)
        st[n - 1 - i] = args[i];
    run16(fn, sp, r);
    w16_unlock();
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
}

/* A Win16 task's start: its entry point on its own stack ss:sp (the
 * registers as the loader sets them); calls the task makes into us and
 * back stay on that stack. Returns AX if the entry point returns. */
u32 w16_start_task(segptr fn, struct w16regs *r, u16 ss, u16 sp)
{
    w16_lock();
    u32 saved_lin = cur_lin;
    u16 saved_ss = cur_ss;
    w16_task_ss = ss;
    cur_ss = ss;
    cur_lin = w16_sel_base(ss);
    run16(fn, (sp - 4u) & 0xFFFE, r);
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
static __attribute__((always_inline)) inline u32 quick_call(segptr fn, const u32 *args, int n, int skip)
{
    u32 r, saved = sp_top, sp = (saved & ~3u) - 4 - 4 * (u32)n;
    if (__builtin_expect(sp < 0x800 || sp > saved, 0)) {
        w16_log("16-bit stack exhausted");
        return 0;
    }
    u32 *st = (u32 *)(cur_lin + sp + 4);
    do { *st++ = *args++; } while (--n);
    sp += (u32)skip * 2;
    *(u32 *)(cur_lin + sp) = SEGPTR(thunk_sel, QUICKSTUB);
    sp_top = sp;
    r = w16_quick_asm(OFFOF(fn), SELOF(fn), cur_ss, sp);
    sp_top = saved;
    return r;
}

static __attribute__((noinline)) u32 locked_call(segptr fn, const u32 *args, int n, int skip)
{
    if (init())
        return 0;
    w16_lock();
    u32 r = quick_call(fn, args, n, skip);
    w16_unlock();
    return r;
}

EXPORT u32 WINAPI W16_CallArgs(segptr fn, const u32 *args, int n, int skip)
{
    DWORD me;
    __asm__ volatile("movl %%fs:%c1, %0" : "=r"(me) : "i"(W98RW_TEB_TID));
    if (__builtin_expect(!lock_ready || lock_depth || lock16.OwningThread || ctx_tid != me || int21_pid != ctx_pid, 0))
        return locked_call(fn, args, n, skip);
    lock16.OwningThread = (HANDLE)me;
    lock16.RecursionCount = 1;
    lock16.LockCount = 0;
    lock_owner = me;
    lock_depth = 1;
    u32 r = quick_call(fn, args, n, skip);
    /* somebody may have waited in the meantime, but nothing is handed over:
     * a waiting thread asks again */
    if (__builtin_expect(lock_depth != 1, 0)) {
        w16_unlock();
        return r;
    }
    lock_depth = 0;
    lock_owner = 0;
    lock16.RecursionCount = 0;
    lock16.OwningThread = NULL;
    lock16.LockCount = -1;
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

/* QT_Thunk's frame (docs/cleanroom/win16-thunks.md, section 2): the
 * caller's frame in the copy of its stack holds EBX, ESI and EDI below
 * EBP, which points to the same place in the copy. The 16-bit code of
 * ATI's OpenGL driver goes from there to flat code on the stack ESI
 * points to, the caller's: below what is in use here, that is. */
#define QT_FRAMES 0x400         /* more than W16_CallQT's callees push */
#define QT_MAXBYTES 0x200
static __attribute__((noinline)) void qt_frame(const struct w16qt *qt, u8 *copy, const u8 *bytes, u32 n, u32 sp, struct w16regs *r)
{
    u32 at = qt->ebp - (u32)bytes, here = (u32)__builtin_frame_address(0);
    if (at < 12 || at > n)
        return;
    u32 *save = (u32 *)(copy + at);
    save[-1] = qt->ebx;
    save[-2] = qt->esi > here && qt->esi <= (u32)bytes ? (here - QT_FRAMES) & ~15u : qt->esi;
    save[-3] = qt->edi;
    r->ebp = sp + at;
}

/* FT_Thunk's call: n bytes of arguments as they are on the 32-bit stack
 * (the first argument lowest); bit i of map marks the dword at bytes + 4i
 * as a flat pointer into the bytes, which becomes a 16:16 pointer to the
 * same place in the copy on the 16-bit stack. The copy, as the
 * routine left it, goes back to bytes. Returns DX:AX. */
static u32 call_bytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r,
                      struct w16qt *qt, u8 *was)
{
    if (init())
        return 0;
    if (!r->ds)
        r->ds = w16_stack_sel;
    n &= ~1u;
    w16_lock();
    u32 sp = n > 0x400 ? 0 : stack_take(n);
    if (!sp) {
        w16_unlock();
        return 0;
    }
    u8 *st = (u8 *)(cur_lin + sp);
    memcpy(st + 4, bytes, n);
    for (u32 i = 0; i < 32 && 4 * i + 4 <= n; i++)
        if (map & (1u << i)) {
            u32 p = *(u32 *)(bytes + 4 * i);
            if (p >= (u32)bytes && p < (u32)bytes + n)
                *(u32 *)(st + 4 + 4 * i) = SEGPTR(cur_ss, sp + 4 + (p - (u32)bytes));
        }
    if (qt) {
        memcpy(was, bytes, n);
        qt_frame(qt, st + 4, bytes, n, sp + 4, r);
    }
    u32 end = run16(fn, sp, r);
    if (qt && end - (sp + 4) <= n)
        qt->popped = end - (sp + 4);
    if (!qt)
        memcpy(bytes, st + 4, n);
    else                        /* flat code may have written to bytes itself */
        for (u32 i = 0; i < n; i++)
            if (st[4 + i] != was[i])
                bytes[i] = st[4 + i];
    w16_unlock();
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
}

EXPORT u32 WINAPI W16_CallBytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r)
{
    return call_bytes(fn, bytes, n, map, r, NULL, NULL);
}

/* QT_Thunk: the copied area may include saved values above the arguments.
 * Only the 16-bit callee knows how many bytes to remove from the stack.
 * It gets the caller's data segments. */
EXPORT u32 WINAPI W16_CallQT(segptr fn, u8 *bytes, u32 n, struct w16qt *qt)
{
    struct w16regs r = {0};
    u8 was[QT_MAXBYTES];
    if (n > sizeof was)
        n = sizeof was;
    __asm__("movw %%ds, %w0" : "=r"(r.ds));
    r.es = r.ds;
    r.ebx = qt->ebx;
    r.esi = qt->esi;
    r.edi = qt->edi;
    qt->popped = 0;
    return call_bytes(fn, bytes, n, 0, &r, qt, was);
}

/* the automatic data segment of a module, for calls that need it in DS */
EXPORT u16 WINAPI W16_ModuleDS(u16 hmod)
{
    struct w16mod *m = w16_by_handle(hmod);
    return m ? w16_ds_of(m) : 0;
}

/* a 16:16 alias of flat memory (as KERNEL32's MapLS), and back */
EXPORT segptr WINAPI W16_MapLS(const void *p, u32 len)
{
    if (!p || init())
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
