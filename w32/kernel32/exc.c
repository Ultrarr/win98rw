/* KERNEL32.DLL for win98rw: structured exceptions.
 *
 * A fault in a thread of a program (a bad pointer, a division by zero, an
 * invalid instruction) goes from the DPMI host straight back to us, on the
 * thread's own stack (kernel/dpmi.c, exc_deliver; vendor API 316h). We
 * turn it into an EXCEPTION_RECORD and a CONTEXT and offer it to the
 * handlers on the thread's FS:[0] chain, newest first, as Win32 does:
 *
 *   handler(record, frame, context, dispatcher context) returns
 *     ExceptionContinueExecution: go on at the (perhaps changed) context
 *     ExceptionContinueSearch:    ask the next handler
 *
 * A handler that takes the exception (an __except block) calls RtlUnwind
 * to let the newer handlers clean up and then jumps into its own code.
 * RaiseException goes the same way for software exceptions. When no
 * handler takes it, UnhandledExceptionFilter asks the filter of
 * SetUnhandledExceptionFilter; failing that, the process ends with the
 * exception code. Other processes go on.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/files.h"
#include "../../common/vendor/process.h"

/* the host's block (struct exc_block in kernel/dpmi.c) */
struct exc_block {
    u32 vec, err, cr2;
    u32 eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    u32 cs, ss, ds, es, fs, gs;
};

struct xreg {                           /* a frame on the FS:[0] chain */
    struct xreg *next;
    void *handler;
};
#define CHAIN_END ((struct xreg *)-1)

#ifndef STATUS_UNWIND
#define STATUS_UNWIND 0xC0000027
#endif
#ifndef STATUS_FLOAT_MULTIPLE_TRAPS
#define STATUS_FLOAT_MULTIPLE_TRAPS 0xC00002B5
#endif
#define EXC_UNWINDING 2
#define EXC_EXIT_UNWIND 4
#define EXC_STACK_INVALID 8
#define MAX_NESTED 4
#define EXC_NO_STACK 0x100              /* in the block's vec: see exc_entry */
#define EXC_OVERFLOW 0x400              /* ours: the guard of the thread's stack was hit */
#define EXC_OPENED 0x800                /* ours: and is open now (own_stack) */
#define EXC_KILL 0x200                  /* the kernel's watchdog: see exc_entry */
#ifndef EXCEPTION_STACK_OVERFLOW
#define EXCEPTION_STACK_OVERFLOW 0xC00000FD
#endif

/* handler(rec, frame, ctx, dc), cdecl; whatever registers it uses come back */
DWORD exc_call(void *fn, void *rec, void *frame, void *ctx, void *dc);
/* the frame around a handler: an exception in it goes on to the frames
 * past the one being handled */
DWORD __attribute__((used, cdecl)) exc_nested(void *rec, void *frame, void *ctx, void *dc)
{
    (void)rec; (void)frame; (void)ctx; (void)dc;
    return ExceptionContinueSearch;
}
__asm__(".text\n"
        ".globl _exc_call\n"
        "_exc_call:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        /* a frame of our own around the handler, as Windows has: the C++
         * runtime puts the frame it finds at fs:0 back on top of the
         * target after unwinding, and that must not be the target */
        "pushl $_exc_nested\n\t"
        "pushl %fs:0\n\t"
        "movl %esp, %fs:0\n\t"
        "pushl 24(%ebp)\n\t"
        "pushl 20(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 12(%ebp)\n\t"
        "cld\n\t"
        "call *8(%ebp)\n\t"
        "movl -20(%ebp), %ecx\n\t"
        "movl %ecx, %fs:0\n\t"
        "leal -12(%ebp), %esp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret");

static u16 seg(int which)
{
    u16 v = 0;
    switch (which) {
    case 0: __asm__ volatile("mov %%cs, %0" : "=r"(v)); break;
    case 1: __asm__ volatile("mov %%ss, %0" : "=r"(v)); break;
    case 2: __asm__ volatile("mov %%ds, %0" : "=r"(v)); break;
    case 3: __asm__ volatile("mov %%es, %0" : "=r"(v)); break;
    case 4: __asm__ volatile("mov %%fs, %0" : "=r"(v)); break;
    default: __asm__ volatile("mov %%gs, %0" : "=r"(v)); break;
    }
    return v;
}

/* go on at ctx (never returns) */
static void __attribute__((noreturn)) resume(CONTEXT *ctx)
{
    struct thread *me = k32_self();
    if (me->exc_depth)
        me->exc_depth--;
    if (ctx->ContextFlags & CONTEXT_FLOATING_POINT & ~CONTEXT_i386)
        __asm__ volatile("frstor %0" :: "m"(ctx->FloatSave));
    struct exc_block b;
    memset(&b, 0, sizeof b);
    b.eax = ctx->Eax; b.ebx = ctx->Ebx; b.ecx = ctx->Ecx; b.edx = ctx->Edx;
    b.esi = ctx->Esi; b.edi = ctx->Edi; b.ebp = ctx->Ebp; b.esp = ctx->Esp;
    b.eip = ctx->Eip; b.eflags = ctx->EFlags;
    k32_vcall1(W98RW_CONTINUE_EXCEPTION, (u32)&b);
    note("k32: cannot continue after an exception\n");
    ExitProcess(255);
}

/* the module that holds lin, by name */
static const char *module_at(u32 lin)
{
    for (struct module *m = mod_first(); m; m = mod_next(m))
        if (lin >= m->base && lin - m->base < m->size)
            return m->name;
    return "<unknown>";
}

/* an export of the USER32 that p uses, 0: it uses none */
static u32 user32_export(struct proc *p, const char *name)
{
    for (u32 i = 0; i < p->nuses; i++)
        if (!stricmp_(p->uses[i]->name, "USER32.DLL"))
            return pe_export(p->uses[i], name, 0);
    return 0;
}

/* a program with USER32 gets the box Windows 98 shows, unless it said
 * SEM_NOGPFAULTERRORBOX */
static void fault_box(const char *name, const EXCEPTION_RECORD *rec, const CONTEXT *ctx)
{
    u32 fn = cur->error_mode & SEM_NOGPFAULTERRORBOX ? 0 : user32_export(cur, "W98RW_UserFaultBox");
    if (fn)
        ((void (WINAPI *)(LPCSTR, LPCSTR, DWORD, DWORD, WORD, DWORD))fn)(
            name, module_at((u32)rec->ExceptionAddress), rec->ExceptionCode,
            rec->NumberParameters >= 2 ? rec->ExceptionInformation[1] : 0,
            (WORD)ctx->SegCs, (u32)rec->ExceptionAddress);
}

/* A page of a program on a CD whose disc is not in the drive: a program
 * with USER32 asks for the disc, as Windows 98 does on a blue screen. The
 * box belongs to a thread of our own, since the program is stopped in the
 * middle of an instruction: its window procedures must not run before the
 * page is there (they may need the same disc). 1: go on (the page is touched
 * again, and asked for again if the disc is still not there); 0: cancelled,
 * or nobody to ask.
 *
 * Only for the program's own code. A system DLL is not entered by another
 * thread while it is in the middle of a call (KIO_MAYWAIT, k32.h), so there
 * the access fails; nor while the loader works, which the box may need. */
struct disc_ask {
    int (WINAPI *box)(DWORD drive, DWORD serial, LPCSTR label);
    u32 at, drive, serial, label[4];
    int disk;                       /* a disk that a file call needs, not a page's disc */
};

static DWORD WINAPI disc_thread(LPVOID p)
{
    struct disc_ask a = *(struct disc_ask *)p;
    HeapFree(W98RW_SharedHeap(), 0, p);
    cur->disc_no = !a.box(a.drive, a.serial, (LPCSTR)a.label);
    if (cur->disc_no) {
        u32 no = 1;
        k32_vcall(a.disk ? W98RW_FS_DISK : W98RW_FMAP_DISC, &a.at, NULL, &no, NULL, NULL);
    }
    cur->asking = 0;
    return 0;
}

/* disk: what file.c was told, NULL for a page's disc. -1: nobody to ask,
 * 0: cancelled, 1: go on */
static int ask_box(u32 at, const struct disc_ask *disk)
{
    struct proc *p = cur;
    if (p->ending || p->loader.OwningThread || k32_self()->quiet)
        return -1;
    if (!p->asking || !thread_by_tid(p->asking)) {
        u32 fn = user32_export(p, disk ? "W98RW_UserDiskBox" : "W98RW_UserDiscBox");
        struct disc_ask *a = fn ? HeapAlloc(W98RW_SharedHeap(), HEAP_ZERO_MEMORY, sizeof *a) : NULL;
        if (!a)
            return -1;
        if (disk)
            *a = *disk;
        a->box = (int (WINAPI *)(DWORD, DWORD, LPCSTR))fn;
        if (!disk)
            a->at = a->drive = at;
        DWORD tid;
        HANDLE h = NULL;
        if ((!disk && k32_vcall(W98RW_FMAP_DISC, &a->drive, &a->serial, &a->label[0], &a->label[1], &a->label[2])) ||
            !(h = CreateThread(NULL, 0, disc_thread, a, CREATE_SUSPENDED, &tid))) {
            HeapFree(W98RW_SharedHeap(), 0, a);
            return -1;
        }
        thread_by_tid(tid)->quiet = 1;
        p->asking = tid;
        ResumeThread(h);
        CloseHandle(h);
    }
    k32_wait_stopped(p->asking);
    return !p->disc_no;
}

static int disc_box(u32 at, u32 eip) { return eip < SHARED_ARENA && ask_box(at, NULL) > 0; }

/* A file call of the program needs a disk that is not in its drive
 * (W98RW_E_DISK: id, serial and label from there): the user is asked in the
 * same way. 1: make the call again, the kernel knows the answer; 0: nobody
 * to ask. */
int k32_ask_disk(u32 id, u32 serial, const char *label)
{
    struct disc_ask a = { .at = id, .drive = id & 0xFF, .serial = serial, .disk = 1 };
    memcpy(a.label, label, 12);
    char *l = (char *)a.label;
    for (u32 n = strlen(l); n && l[n - 1] == ' ';)
        l[--n] = 0;
    nls_name_from_dos(l);
    return ask_box(0, &a) >= 0;
}

/* the exception has no taker: the process ends */
static void report(const EXCEPTION_RECORD *rec, const CONTEXT *ctx)
{
    const char *name = cur->exe ? cur->exe->name : "program";
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
        note("%s: access violation at %x (%s address %x), the program ends\n", name, ctx->Eip,
             rec->ExceptionInformation[0] ? "writing" : "reading", rec->ExceptionInformation[1]);
    else
        note("%s: exception %x at %x, the program ends\n", name, rec->ExceptionCode,
             (u32)rec->ExceptionAddress);
    /* with W98RW_TRACE=1: the registers and the stack, return addresses
     * named by their module */
    dbg("  eax %x ebx %x ecx %x edx %x esi %x edi %x ebp %x esp %x\n", ctx->Eax, ctx->Ebx, ctx->Ecx,
        ctx->Edx, ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
    const u32 *sp = (const u32 *)ctx->Esp;
    for (u32 i = 0; i < 48 && !IsBadReadPtr(sp + i, 4); i++) {
        const char *m = module_at(sp[i]);
        if (m && *m && *m != '<')
            dbg("  [esp+%x] %x %s\n", i * 4, sp[i], m);
    }
    fault_box(name, rec, ctx);
}

/* A debugged process: the debugger has its second chance (dispatch), the
 * program's filter is not asked. Else the filter, then the debugger
 * WIN.INI's [AeDebug] names (debug.c), then the box. */
EXPORT LONG WINAPI UnhandledExceptionFilter(EXCEPTION_POINTERS *ep)
{
    if (cur->dbg_tid)
        return EXCEPTION_CONTINUE_SEARCH;
    LPTOP_LEVEL_EXCEPTION_FILTER f = cur->filter;
    if (f) {
        LONG r = f(ep);
        if (r != EXCEPTION_CONTINUE_SEARCH)
            return r;
    }
    if (dbg_jit(ep))
        return EXCEPTION_CONTINUE_SEARCH;
    report(ep->ExceptionRecord, ep->ContextRecord);
    return EXCEPTION_EXECUTE_HANDLER;
}

EXPORT LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER f)
{
    LPTOP_LEVEL_EXCEPTION_FILTER o = cur->filter;
    cur->filter = f;
    return o;
}

/* The process ends with code on a fresh stack: at the top of the thread's
 * own, since nothing on it is needed any more. What ran before may have
 * used it up or be a chain of exceptions in exceptions, and the spare
 * stack is too small for the end of a process and there for all of them.
 * ExitProcess tells each DLL once, so one that gets here again from its
 * DllMain does not stop the end. */
static void __attribute__((noreturn, used, cdecl)) end_here(u32 code)
{
    struct thread *me = k32_self();
    me->exc_depth = 0;
    me->teb.seh = CHAIN_END;
    ExitProcess(code);
}

#define END_STACK 0x8000                /* of the 64 KiB at its top that always have memory */
static void __attribute__((noreturn)) end_on_fresh_stack(u32 code)
{
    struct thread *me = k32_self();
    u32 top = me->teb.stack_top & ~15u;
    if (top < SHARED_ARENA && top > END_STACK && !IsBadWritePtr((void *)(top - END_STACK), END_STACK)) {
        u32 *sp = (u32 *)(top - 16);
        *--sp = code;
        *--sp = 0;                      /* end_here's return address */
        __asm__ volatile("movl %0, %%esp\n\t"
                         "xorl %%ebp, %%ebp\n\t"
                         "jmp _end_here" :: "r"(sp) : "memory");
        __builtin_unreachable();
    }
    end_here(code);                     /* a new process's first steps */
}

/* Offers rec to the thread's handlers. Returns only when one wants to go
 * on at ctx; resume does that. */
static void dispatch(EXCEPTION_RECORD *rec, CONTEXT *ctx)
{
    struct thread *me = k32_self();
    /* a handler that took an exception (an __except block, a C++ catch)
     * jumped back up the stack and left its dispatch behind: those whose
     * frames are below us now are over */
    u32 here = (u32)__builtin_frame_address(0);
    while (me->exc_depth && me->exc_sp[me->exc_depth - 1] < here)
        me->exc_depth--;
    if (me->exc_depth < MAX_NESTED + 1)
        me->exc_sp[me->exc_depth] = here;
    if (++me->exc_depth > MAX_NESTED) {
        note("k32: exception %x while handling exceptions\n", rec->ExceptionCode);
        end_on_fresh_stack(rec->ExceptionCode);
    }
    /* a debugger has the first chance (debug.c) */
    if (dbg_exception(rec, ctx, 1) == DBG_CONTINUE)
        return;
    for (struct xreg *f = me->teb.seh; f != CHAIN_END; f = f->next) {
        if (!f || ((u32)f & 3) || (me->teb.stack_low && ((u32)f < me->stack_end ||
            (u32)f >= me->teb.stack_top))) {
            rec->ExceptionFlags |= EXC_STACK_INVALID;
            break;
        }
        if (f->next != CHAIN_END && f->next <= f) {
            /* frames go up the stack: a link down would loop */
            dbg("k32: SEH chain loops at %x (next %x, handler %x)\n", f, f->next, f->handler);
            rec->ExceptionFlags |= EXC_STACK_INVALID;
            break;
        }
        void *dc = NULL;
        DWORD r = exc_call(f->handler, rec, f, ctx, &dc);
        if (r == ExceptionContinueExecution) {
            if (!(rec->ExceptionFlags & EXCEPTION_NONCONTINUABLE))
                return;
            EXCEPTION_RECORD nc;
            memset(&nc, 0, sizeof nc);
            nc.ExceptionCode = EXCEPTION_NONCONTINUABLE_EXCEPTION;
            nc.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
            nc.ExceptionRecord = rec;
            nc.ExceptionAddress = rec->ExceptionAddress;
            dispatch(&nc, ctx);         /* does not come back */
        }
        /* ExceptionContinueSearch and the nested cases: the next one */
    }
    EXCEPTION_POINTERS ep = { rec, ctx };
    LONG u = UnhandledExceptionFilter(&ep);
    if (u == EXCEPTION_CONTINUE_EXECUTION && !(rec->ExceptionFlags & EXCEPTION_NONCONTINUABLE))
        return;
    /* and the last chance, before the process ends */
    if (u == EXCEPTION_CONTINUE_SEARCH && dbg_exception(rec, ctx, 0) == DBG_CONTINUE)
        return;
    if (rec->ExceptionCode == EXCEPTION_STACK_OVERFLOW)
        end_on_fresh_stack(rec->ExceptionCode);
    ExitProcess(rec->ExceptionCode);
}

static DWORD fpu_code(u16 sw, u16 cw)
{
    u16 x = sw & ~cw & 0x3F;
    if (sw & 0x40) return EXCEPTION_FLT_STACK_CHECK;
    if (x & 0x01) return EXCEPTION_FLT_INVALID_OPERATION;
    if (x & 0x04) return EXCEPTION_FLT_DIVIDE_BY_ZERO;
    if (x & 0x02) return EXCEPTION_FLT_DENORMAL_OPERAND;
    if (x & 0x08) return EXCEPTION_FLT_OVERFLOW;
    if (x & 0x10) return EXCEPTION_FLT_UNDERFLOW;
    return EXCEPTION_FLT_INEXACT_RESULT;
}

/* the host's entry: [ESP] 0, [ESP+4] the block */
/* k32_probe_copy(dst, src, n): memcpy that reports a fault instead of
 * taking it: 0 copied, 1 a page of either side could not be touched. For
 * ReadProcessMemory and IsBadStringPtr (programs test addresses with
 * them; Windows Installer reads its own memory that way). A fault at
 * probe_copy_at goes on at probe_copy_fault, with the stack as it was. */
int k32_probe_copy(void *dst, const void *src, u32 n);
void probe_copy_at(void), probe_copy_fault(void);
__asm__(".text\n"
        ".globl _k32_probe_copy, _probe_copy_at, _probe_copy_fault\n"
        "_k32_probe_copy:\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "movl 12(%esp), %edi\n\t"
        "movl 16(%esp), %esi\n\t"
        "movl 20(%esp), %ecx\n\t"
        "cld\n"
        "_probe_copy_at:\n\t"
        "rep movsb\n\t"
        "xorl %eax, %eax\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "ret\n"
        "_probe_copy_fault:\n\t"
        "movl $1, %eax\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "ret\n");

/* IsBadReadPtr and IsBadWritePtr touch one byte of each page of the
 * range; a fault at probe_read_at and the like goes on at
 * probe_range_fault and answers TRUE. ATI's OpenGL driver asks for every
 * vertex, so there is no more here than it takes. The write puts back
 * the byte that is there. No program may write to the first 4 KiB: the
 * kernel lets a system DLL read there (dpmi_null_fault), and OR reads
 * first (in QEMU as a fault of its own), so that page is not asked. */
void probe_read_at(void), probe_read_atn(void), probe_write_at(void), probe_write_atn(void), probe_range_fault(void);
#define BAD_PTR(name, touch, at, null)                    \
    EXPORT __attribute__((naked)) BOOL WINAPI name        \
    {                                                     \
        __asm__("movl 8(%esp), %ecx\n\t"                  \
                "movl 4(%esp), %eax\n\t"                  \
                "testl %ecx, %ecx\n\t"                    \
                "jz 3f\n\t"                               \
                null "\n\t"                               \
                "leal -1(%eax,%ecx), %edx\n\t"            \
                "cmpl %eax, %edx\n\t"                     \
                "jb _probe_range_fault\n\t"               \
                ".globl " at ", " at "n\n"                \
                at ":\n\t"                                \
                touch "\n\t"                              \
                "movl %eax, %ecx\n\t"                     \
                "xorl %edx, %ecx\n\t"                     \
                "cmpl $0xFFF, %ecx\n\t"                   \
                "jbe 3f\n"                                \
                "1:\n\t" /* the next page's first byte */ \
                "orl $0xFFF, %eax\n\t"                    \
                "incl %eax\n"                             \
                at "n:\n\t"                               \
                touch "\n\t"                              \
                "movl %eax, %ecx\n\t"                     \
                "xorl %edx, %ecx\n\t"                     \
                "cmpl $0xFFF, %ecx\n\t"                   \
                "ja 1b\n"                                 \
                "3:\n\t"                                  \
                "xorl %eax, %eax\n\t"                     \
                "ret $8");                                \
    }
BAD_PTR(IsBadReadPtr(const VOID *p, UINT_PTR n), "cmpb $0, (%eax)", "_probe_read_at",
        "testl %eax, %eax\n\tjz _probe_range_fault")
BAD_PTR(IsBadWritePtr(LPVOID p, UINT_PTR n), "orb $0, (%eax)", "_probe_write_at",
        "cmpl $0x1000, %eax\n\tjb _probe_range_fault")
__asm__(".text\n"
        ".globl _probe_range_fault\n"
        "_probe_range_fault:\n\t"
        "movl $1, %eax\n\t"
        "ret $8\n");

/* k32_probe_strlen(s, wide): the length of a string in characters, -1
 * if it runs into memory that cannot be read (the lstr calls answer such
 * a pointer without a fault, as on Windows 98) */
int k32_probe_strlen(const void *s, int wide);
void probe_scan_at(void), probe_scan_atw(void), probe_scan_fault(void);
__asm__(".text\n"
        ".globl _k32_probe_strlen, _probe_scan_at, _probe_scan_atw, _probe_scan_fault\n"
        "_k32_probe_strlen:\n\t"
        "pushl %edi\n\t"
        "movl 8(%esp), %edi\n\t"
        "xorl %eax, %eax\n\t"
        "movl $-1, %ecx\n\t"
        "cld\n\t"
        "cmpl $0, 12(%esp)\n\t"
        "jne 1f\n"
        "_probe_scan_at:\n\t"
        "repne scasb\n\t"
        "jmp 2f\n"
        "1:\n"
        "_probe_scan_atw:\n\t"
        "repne scasw\n"
        "2:\n\t"
        "notl %ecx\n\t"
        "leal -1(%ecx), %eax\n\t"
        "popl %edi\n\t"
        "ret\n"
        "_probe_scan_fault:\n\t"
        "movl $-1, %eax\n\t"
        "popl %edi\n\t"
        "ret\n");

static int probing_range(u32 eip)
{
    return eip == (u32)probe_read_at || eip == (u32)probe_read_atn || eip == (u32)probe_write_at ||
           eip == (u32)probe_write_atn;
}

static int probing(u32 eip)
{
    return eip == (u32)probe_copy_at || eip == (u32)probe_scan_at || eip == (u32)probe_scan_atw || probing_range(eip);
}

static void __attribute__((noreturn, used, cdecl)) exc_entry(struct exc_block *b);

/* The stack ran into its guard, or the exception did not fit above it:
 * the guard opens and the exception goes on on the thread's own stack.
 * Comes back when there is no guard (the second time), no memory, or ESP
 * is not on the thread's stack. */
static void own_stack(struct exc_block *b, u32 vec)
{
    struct thread *me = k32_self();
    if (!me->stack_guard || b->esp > me->teb.stack_top || b->esp < me->stack_end + STACK_SPARE / 2 ||
        !stack_open(me))
        return;
    u32 *sp = (u32 *)((b->esp - sizeof *b - 8) & ~3u);
    struct exc_block *own = (struct exc_block *)(sp + 2);
    memcpy(own, b, sizeof *b);
    own->vec = vec;
    sp[0] = 0;
    sp[1] = (u32)own;
    __asm__ volatile("movl %0, %%esp\n\t"
                     "xorl %%ebp, %%ebp\n\t"
                     "jmp _exc_entry" :: "r"(sp) : "memory");
    __builtin_unreachable();
}

static void __attribute__((noreturn, used, cdecl)) exc_entry(struct exc_block *b)
{
    struct thread *me = k32_self();
    if ((b->vec & 0xFF) == 14 && me->stack_guard && b->cr2 - me->stack_guard < STACK_GUARD && !probing(b->eip))
        b->vec |= EXC_OVERFLOW;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    memset(&rec, 0, sizeof rec);
    memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT;
    ctx.Eax = b->eax; ctx.Ebx = b->ebx; ctx.Ecx = b->ecx; ctx.Edx = b->edx;
    ctx.Esi = b->esi; ctx.Edi = b->edi; ctx.Ebp = b->ebp; ctx.Esp = b->esp;
    ctx.Eip = b->eip; ctx.EFlags = b->eflags;
    ctx.SegCs = b->cs; ctx.SegSs = b->ss; ctx.SegDs = b->ds;
    ctx.SegEs = b->es; ctx.SegFs = b->fs; ctx.SegGs = b->gs;
    __asm__ volatile("fnsave %0\n\tfrstor %0" : "=m"(ctx.FloatSave));
    rec.ExceptionAddress = (PVOID)b->eip;
    if (b->vec & EXC_KILL) {
        /* the thread looped in a system DLL (the kernel's watchdog) and
         * Ctrl+Alt+Del was pressed: the process ends, its handlers are
         * not asked (they could go back into the loop) */
        note("%s: stuck in system code at %x, ended by Ctrl+Alt+Del\n",
             cur->exe ? cur->exe->name : "program", b->eip);
        proc_exit(1);
    }
    if (b->vec & (EXC_NO_STACK | EXC_OVERFLOW) && !(b->vec & EXC_OPENED))
        own_stack(b, (b->vec & ~EXC_NO_STACK) | EXC_OPENED);
    if (b->vec & EXC_NO_STACK) {
        /* the thread's stack could not take the exception (it ran out
         * for the second time, or ESP is garbage): we are on the spare
         * stack, the handlers cannot be reached, and the process ends
         * without a box, as on Windows 98. Nobody else runs until we
         * have left the spare stack. */
        note("%s: exception at %x with no stack left (ESP %x), the program ends\n",
             cur->exe ? cur->exe->name : "program", b->eip, b->esp);
        if (cur->ending)
            proc_abandon(EXCEPTION_STACK_OVERFLOW);
        end_on_fresh_stack(EXCEPTION_STACK_OVERFLOW);
    }
    switch (b->vec & 0xFF) {
    case 0: rec.ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO; break;
    case 1: rec.ExceptionCode = EXCEPTION_SINGLE_STEP; break;
    case 3:
        /* INT 3: EIP is past it, the record names the instruction (our
         * choice: going on at the context goes on after it) */
        rec.ExceptionCode = EXCEPTION_BREAKPOINT;
        rec.NumberParameters = 1;       /* as Windows 98; the value is 0 */
        rec.ExceptionAddress = (PVOID)(b->eip - (b->eip && !IsBadReadPtr((void *)(b->eip - 1), 1) &&
                                                 *(u8 *)(b->eip - 1) == 0xCC ? 1 : 2));
        break;
    case 4: rec.ExceptionCode = EXCEPTION_INT_OVERFLOW; break;
    case 5: rec.ExceptionCode = EXCEPTION_ARRAY_BOUNDS_EXCEEDED; break;
    case 6: rec.ExceptionCode = EXCEPTION_ILLEGAL_INSTRUCTION; break;
    case 14:
        if (b->vec & W98RW_EXC_DISC && disc_box(b->cr2, b->eip)) {
            me->exc_depth++;                /* resume takes one off */
            resume(&ctx);
        }
        rec.ExceptionCode = b->vec & EXC_OVERFLOW ? EXCEPTION_STACK_OVERFLOW :
                            b->vec & W98RW_EXC_IN_PAGE ? EXCEPTION_IN_PAGE_ERROR : EXCEPTION_ACCESS_VIOLATION;
        rec.NumberParameters = 2;
        rec.ExceptionInformation[0] = (b->err & 2) ? 1 : 0;
        rec.ExceptionInformation[1] = b->cr2;
        break;
    case 16:
        rec.ExceptionCode = fpu_code((u16)ctx.FloatSave.StatusWord, (u16)ctx.FloatSave.ControlWord);
        break;
    case 17: rec.ExceptionCode = EXCEPTION_DATATYPE_MISALIGNMENT; break;
    case 19: rec.ExceptionCode = STATUS_FLOAT_MULTIPLE_TRAPS; break;
    default:                            /* 12, 13: as Windows reports them */
        rec.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
        rec.NumberParameters = 2;
        rec.ExceptionInformation[1] = 0xFFFFFFFF;
        break;
    }
    int bad = rec.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || rec.ExceptionCode == EXCEPTION_IN_PAGE_ERROR;
    if (ctx.Eip == (u32)probe_copy_at && bad) {
        ctx.Eip = (u32)probe_copy_fault;
        resume(&ctx);
    }
    if ((ctx.Eip == (u32)probe_scan_at || ctx.Eip == (u32)probe_scan_atw) && bad) {
        ctx.Eip = (u32)probe_scan_fault;
        resume(&ctx);
    }
    if (probing_range(ctx.Eip) && bad) {
        ctx.Eip = (u32)probe_range_fault;
        resume(&ctx);
    }
    dbg("k32: exception %x at %x\n", rec.ExceptionCode, ctx.Eip);
    if (cur->ending) {                  /* our own code: the program's does not run any more */
        note("k32: exception %x at %x while a process ends\n", rec.ExceptionCode, ctx.Eip);
        proc_abandon(rec.ExceptionCode);
    }
    dispatch(&rec, &ctx);
    resume(&ctx);
}

/* where the host delivers an exception of a thread whose own stack is
 * unusable; in our image, so in memory that is always there */
static u8 spare_stack[W98RW_SPARE_STACK] __attribute__((aligned(16)));

void exc_init(void)
{
    u32 ebx = (u32)exc_entry, ecx = (u32)spare_stack + sizeof spare_stack;
    k32_vcall(W98RW_SET_EXCEPTION_HANDLER, &ebx, &ecx, NULL, NULL, NULL);
}

/* ------------------------------------------------------ RaiseException */

/* what the stub below leaves on the stack */
struct raise_frame {
    u32 edi, esi, ebp_here, esp_here, ebx, edx, ecx, eax;   /* PUSHAL */
    u32 eflags, ebp, ret;
    DWORD code, flags, n;
    const ULONG_PTR *args;
};

void __attribute__((used, cdecl)) raise_c(struct raise_frame *f)
{
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    memset(&rec, 0, sizeof rec);
    memset(&ctx, 0, sizeof ctx);
    rec.ExceptionCode = f->code;
    rec.ExceptionFlags = f->flags & EXCEPTION_NONCONTINUABLE;
    rec.ExceptionAddress = (PVOID)f->ret;
    rec.NumberParameters = f->n > EXCEPTION_MAXIMUM_PARAMETERS ? EXCEPTION_MAXIMUM_PARAMETERS : f->n;
    for (DWORD i = 0; i < rec.NumberParameters && f->args; i++)
        rec.ExceptionInformation[i] = f->args[i];
    ctx.ContextFlags = CONTEXT_FULL;
    ctx.Eax = f->eax; ctx.Ebx = f->ebx; ctx.Ecx = f->ecx; ctx.Edx = f->edx;
    ctx.Esi = f->esi; ctx.Edi = f->edi; ctx.Ebp = f->ebp;
    ctx.Esp = (u32)(&f->args + 1);      /* after the arguments (stdcall) */
    ctx.Eip = f->ret;
    ctx.EFlags = f->eflags;
    ctx.SegCs = seg(0); ctx.SegSs = seg(1); ctx.SegDs = seg(2);
    ctx.SegEs = seg(3); ctx.SegFs = seg(4); ctx.SegGs = seg(5);
    dbg("k32: RaiseException %x\n", f->code);
    if (!k32_have_vendor()) {           /* no host thread API: no dispatcher */
        note("RaiseException %x without a dispatcher, the program ends\n", f->code);
        ExitProcess(f->code);
    }
    dispatch(&rec, &ctx);
    resume(&ctx);
}

__asm__(".text\n"
        ".globl _RaiseException@16\n"
        "_RaiseException@16:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushfl\n\t"
        "pushal\n\t"
        "pushl %esp\n\t"
        "call _raise_c\n\t"
        "ud2\n"                         /* raise_c goes on at the context */
        ".section .drectve\n\t"
        ".ascii \" -export:\\\"RaiseException@16\\\"\"\n"
        ".text");

/* ------------------------------------------------------------ RtlUnwind */

/* Calls the handlers newer than target (all of them: target NULL) with
 * the unwinding flag and takes them off the chain. */
void __attribute__((used, cdecl)) unwind_c(struct xreg *target, EXCEPTION_RECORD *rec, u32 ret)
{
    EXCEPTION_RECORD own;
    if (!rec) {
        memset(&own, 0, sizeof own);
        own.ExceptionCode = STATUS_UNWIND;
        own.ExceptionAddress = (PVOID)ret;
        rec = &own;
    }
    rec->ExceptionFlags |= EXC_UNWINDING | (target ? 0 : EXC_EXIT_UNWIND);
    CONTEXT ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL;
    struct thread *me = k32_self();
    /* a handler is taking an exception: the dispatches below its frame
     * end once it jumps there */
    if (target)
        while (me->exc_depth && me->exc_sp[me->exc_depth - 1] < (u32)target)
            me->exc_depth--;
    for (struct xreg *f = me->teb.seh; f != CHAIN_END && f != target; ) {
        if (!f || ((u32)f & 3))
            break;
        if (f->next != CHAIN_END && f->next <= f) {
            dbg("k32: SEH chain loops at %x while unwinding\n", f);
            break;
        }
        void *dc = NULL;
        exc_call(f->handler, rec, f, &ctx, &dc);
        f = f->next;
        me->teb.seh = f;
    }
}

/* RtlUnwind(target frame, target EIP, record, return value): returns to
 * its caller with EAX = the return value, which is where every caller
 * we know of has its target EIP */
__asm__(".text\n"
        ".globl _RtlUnwind@16\n"
        "_RtlUnwind@16:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl 16(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "call _unwind_c\n\t"
        "addl $12, %esp\n\t"
        "movl 20(%ebp), %eax\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret $16\n"
        ".section .drectve\n\t"
        ".ascii \" -export:\\\"RtlUnwind@16\\\"\"\n"
        ".text");
