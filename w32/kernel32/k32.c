/* KERNEL32.DLL for win98rw: entry from W32RUN.COM, DPMI and DOS calls,
 * a tiny libc, and the start of the program.
 *
 * W32RUN.COM maps this DLL at 0BFF70000h (its image base, as in Windows
 * 98) and calls k32_entry with a 32-bit far call on a flat stack, with a
 * pointer to struct w32boot. KERNEL32 then runs as part of the DPMI client
 * with flat selectors: DOS memory is at its linear address, and DOS is
 * reached through INT 31h/0300h with a transfer buffer in W32RUN's segment.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"
#include "../../common/vendor/serial.h"

struct w32boot boot;
u8 *xb;
static int trace;

/* k32_entry(struct w32boot *) from W32RUN (far call; returns with RETF).
 * k32_unwind(code) unwinds to it from anywhere (k32_exit_to_dos). */
__asm__(
    ".globl _k32_entry\n"
    "_k32_entry:\n"
    "  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
    "  movl %esp, _k32_boot_esp\n"
    "  pushl 24(%esp)\n"
    "  call _k32_main\n"
    "  addl $4, %esp\n"
    "k32_back:\n"
    "  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
    "  lret\n"
    ".globl _k32_unwind\n"
    "_k32_unwind:\n"
    "  movl 4(%esp), %eax\n"
    "  movl _k32_boot_esp, %esp\n"
    "  jmp k32_back\n"
    /* u32 k32_call_on_stack(fn, sp): calls fn() on another stack */
    ".globl _k32_call_on_stack\n"
    "_k32_call_on_stack:\n"
    "  pushl %ebp\n  movl %esp, %ebp\n"
    "  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
    "  movl 8(%ebp), %eax\n  movl 12(%ebp), %esp\n"
    "  pushl %ebp\n"
    "  call *%eax\n"
    "  popl %ebp\n"
    "  leal -12(%ebp), %esp\n"
    "  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
    "  ret\n");
u32 k32_boot_esp;

/* ------------------------------------------------------------- libc */

/* a dword at a time (REP MOVSD/STOSD), the last 0-3 bytes one by one:
 * four times fewer steps than bytes on every CPU from the 386 on */
void *memcpy(void *d, const void *s, u32 n)
{
    u32 a, b, c;
    __asm__ volatile("rep movsl\n\t"
                     "movl %5, %%ecx\n\t"
                     "rep movsb"
                     : "=&D"(a), "=&S"(b), "=&c"(c)
                     : "0"(d), "1"(s), "r"(n & 3), "2"(n >> 2)
                     : "memory");
    return d;
}

void *memset(void *d, int v, u32 n)
{
    u32 a, c;
    __asm__ volatile("rep stosl\n\t"
                     "movl %4, %%ecx\n\t"
                     "rep stosb"
                     : "=&D"(a), "=&c"(c)
                     : "0"(d), "1"(n >> 2), "r"(n & 3), "a"((u8)v * 0x01010101u)
                     : "memory");
    return d;
}

void *memmove(void *d, const void *s, u32 n)
{
    u8 *dp = d;
    const u8 *sp = s;
    if (dp <= sp || dp >= sp + n)
        return memcpy(d, s, n);
    while (n--)
        dp[n] = sp[n];
    return d;
}

int memcmp(const void *a, const void *b, u32 n)
{
    const u8 *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

u32 strlen(const char *s)
{
    u32 n = 0;
    while (s[n])
        n++;
    return n;
}

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

int stricmp_(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up((u8)*a) - up((u8)*b);
}

char *strcpy_(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

/* %s %c %d %u %x %X %p, width and '0', 'l' ignored */
int vsnprintf_(char *buf, u32 size, const char *f, __builtin_va_list ap)
{
    u32 n = 0;
#define PUT(c) do { if (n + 1 < size) buf[n] = (c); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        char pad = ' ';
        u32 w = 0;
        if (*f == '0') { pad = '0'; f++; }
        while (*f >= '0' && *f <= '9') w = w * 10 + (u32)(*f++ - '0');
        while (*f == 'l' || *f == 'h') f++;
        char tmp[16];
        u32 t = 0;
        switch (*f) {
        case 's': {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            u32 l = strlen(s);
            while (w > l) { PUT(' '); w--; }
            while (*s) PUT(*s++);
            continue;
        }
        case 'c': PUT((char)__builtin_va_arg(ap, int)); continue;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'p': {
            u32 v = __builtin_va_arg(ap, u32);
            int neg = 0;
            u32 base = (*f == 'x' || *f == 'X' || *f == 'p') ? 16 : 10;
            if ((*f == 'd' || *f == 'i') && (int)v < 0) { neg = 1; v = -v; }
            do { u32 dgt = v % base; tmp[t++] = (char)(dgt < 10 ? '0' + dgt : (*f == 'x' || *f == 'p' ? 'a' : 'A') + dgt - 10); v /= base; } while (v);
            if (neg) tmp[t++] = '-';
            while (w > t) { PUT(pad); w--; }
            while (t) PUT(tmp[--t]);
            continue;
        }
        default: PUT(*f); continue;
        }
    }
    if (size)
        buf[n < size ? n : size - 1] = 0;
    return (int)n;
#undef PUT
}

static void vlog(int con, const char *fmt, __builtin_va_list ap)
{
    char b[256];
    int n = vsnprintf_(b, sizeof b, fmt, ap);
    for (char *p = b; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    if (trace == 2 && k32_have_vendor()) {   /* W98RW_TRACE=2: the kernel log too (emulators without port E9h) */
        u32 t = (u32)b, l = (u32)(n < (int)sizeof b ? n : (int)sizeof b - 1);
        k32_vcall(W98RW_KLOG_WRITE, &t, &l, NULL, NULL, NULL);
    }
    if (con) {
        DWORD w;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), b, n < (int)sizeof b ? n : (int)sizeof b - 1, &w, NULL);
    }
}

void dbg(const char *fmt, ...)
{
    if (!trace)
        return;
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vlog(0, fmt, ap);
    __builtin_va_end(ap);
}

/* the debug port only, traced or not: what the log of a run must show */
void klog(const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vlog(0, fmt, ap);
    __builtin_va_end(ap);
}

void note(const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vlog(1, fmt, ap);
    __builtin_va_end(ap);
}

/* ------------------------------------------------------------- DPMI */

int rm_int(u8 vec, struct rm *r)
{
    struct rm *x = (struct rm *)(xb + XB_DATA);
    *x = *r;
    x->ss = x->sp = 0;
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf) : "a"(0x0300), "b"((u32)vec), "c"(0), "D"(x)
                     : "memory", "cc", "edx", "esi");
    if (cf)
        return -1;
    *r = *x;
    return 0;
}

/* The current directory. DOS has one (per drive), and all Win32 processes
 * are one DOS program, so each process keeps its own in p->cwd and DOS is
 * moved there before a call of a process other than the one whose
 * directory it has. Processes in the same directory cost nothing. */
struct proc *cwd_owner;              /* set when the processes are (k32_init_api) */
int cwd_on;
#define CWD_AT (XB_DATA - 96)       /* a corner of the transfer buffer, put back after use */

/* p's directory from DOS, which has it now */
void cwd_read(struct proc *p)
{
    u8 keep[96];
    memcpy(keep, xb + CWD_AT, sizeof keep);
    struct rm r = { 0 };
    r.eax = 0x1900;
    rm_int(0x21, &r);
    xb[CWD_AT] = (u8)('A' + (r.eax & 0xFF));
    xb[CWD_AT + 1] = ':';
    xb[CWD_AT + 2] = '\\';
    xb[CWD_AT + 3] = 0;
    memset(&r, 0, sizeof r);
    r.eax = 0x4700;
    r.esi = xb_off(xb + CWD_AT + 3);
    r.ds = r.es = boot.rmseg;
    rm_int(0x21, &r);
    xb[CWD_AT + sizeof p->cwd - 1] = 0;
    strcpy_(p->cwd, (char *)xb + CWD_AT);
    memcpy(xb + CWD_AT, keep, sizeof keep);
}

static void cwd_switch(void)
{
    struct proc *was = cwd_owner;
    if (was && !was->cwd[0])
        cwd_read(was);
    cwd_owner = cur;
    if (!cur->cwd[0]) {             /* never told: it stays where DOS is */
        if (was)
            strcpy_(cur->cwd, was->cwd);
        return;
    }
    if (was && !stricmp_(was->cwd, cur->cwd))
        return;
    u8 keep[96];
    memcpy(keep, xb + CWD_AT, sizeof keep);
    struct rm r = { 0 };
    r.eax = 0x0E00;
    r.edx = (u32)((cur->cwd[0] | 0x20) - 'a');
    rm_int(0x21, &r);
    strcpy_((char *)xb + CWD_AT, cur->cwd);
    memset(&r, 0, sizeof r);
    r.eax = 0x3B00;
    r.edx = xb_off(xb + CWD_AT);
    r.ds = r.es = boot.rmseg;
    rm_int(0x21, &r);
    if (r.flags & 1) {
        /* its directory is gone (another process removed it): the root
         * of its drive, not wherever DOS happens to be */
        cur->cwd[3] = 0;
        strcpy_((char *)xb + CWD_AT, cur->cwd);
        memset(&r, 0, sizeof r);
        r.eax = 0x3B00;
        r.edx = xb_off(xb + CWD_AT);
        r.ds = r.es = boot.rmseg;
        rm_int(0x21, &r);
    }
    memcpy(xb + CWD_AT, keep, sizeof keep);
}

/* before a DOS call that does not go through dos() */
void cwd_sync(void)
{
    if (cwd_on && cwd_owner != cur)
        cwd_switch();
}

int dos(struct rm *r)
{
    if (cwd_on && cwd_owner != cur)
        cwd_switch();
    /* a call that changes files, or starts a DOS program that may */
    switch ((r->eax >> 8) & 0xFF) {
    case 0x3D:
        if (!(r->eax & 3))
            break;
        ini_changed();
        break;
    case 0x6C:
        if (!(r->ebx & 3) && (r->edx & 0xFFFF) == 1)
            break;
        ini_changed();
        lfn_changed();
        break;
    case 0x3C: case 0x41: case 0x4B: case 0x56: case 0x5A: case 0x5B: case 0x39: case 0x3A:
        lfn_changed();
        ini_changed();
        break;
    case 0x40:
        ini_changed();
        break;
    }
    if (!r->ds) r->ds = boot.rmseg;
    if (!r->es) r->es = boot.rmseg;
    r->flags = 0;
    u32 ah = (r->eax >> 8) & 0xFF;
    if (rm_int(0x21, r))
        return 1;
    if (ah == 0x4B)
        cur->cwd[0] = 0;            /* a DOS program may have moved */
    return r->flags & 1;
}

static u32 dpmi_alloc_as(u32 addr, u32 size, u32 *handle, u32 committed)
{
    u32 cf, lin, h;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "=b"(lin), "=S"(h)
                     : "a"(0x0504), "b"(addr), "c"(size), "d"(committed)
                     : "memory", "cc", "edi");
    if (cf)
        return 0;
    if (handle)
        *handle = h;
    return lin;
}

/* committed memory: every page is sure to get memory when it is touched */
u32 dpmi_alloc(u32 addr, u32 size, u32 *handle)
{
    return dpmi_alloc_as(addr, size, handle, 1);
}

/* Address space only (a stack, a heap arena, a MEM_RESERVE region): it
 * takes nothing from free memory until k32_commit commits pages of it.
 * Under a host without our vendor API it is committed like any block. */
u32 dpmi_reserve(u32 addr, u32 size, u32 *handle)
{
    return dpmi_alloc_as(addr, size, handle, !k32_have_vendor());
}

/* Room for entries [0, n) of a table that grows on demand
 * (w32/lib/dyntab.h): the reservation the first time, then the pages up to
 * the n-th entry are committed. 0 if the table may not have n entries or
 * there is no memory for them (nothing changes then). Without our vendor
 * API there is no shared arena and no lazy memory: one committed block
 * of at most 64 KiB, which the table does not outgrow. */
int tab_grow(struct dyntab *t, u32 n)
{
    if (n <= t->cap)
        return 1;
    if (!t->base) {
        u32 h, all = (t->max * t->esize + 0xFFF) & ~0xFFFu;
        void *b = k32_have_vendor() ? shared_alloc_as(all, &h, 1) : NULL;
        if (!b && !k32_have_vendor()) {
            if (all > 0x10000) {
                t->max = 0x10000 / t->esize;
                all = 0x10000;
            }
            b = (void *)dpmi_alloc(0, all, &h);
            if (b) {
                memset(b, 0, all);
                t->committed = all;
                t->cap = t->max;
            }
        }
        if (!b)
            return 0;
        t->base = b;
    }
    if (n > t->max)
        return 0;
    u32 want = (n * t->esize + 0xFFF) & ~0xFFFu;
    if (want > t->committed) {
        if (!k32_commit((u32)t->base + t->committed, want - t->committed, 1))
            return 0;
        t->committed = want;
    }
    t->cap = t->committed / t->esize;
    if (t->cap > t->max)
        t->cap = t->max;
    return 1;
}

/* the same for USER32 and GDI32 (dyntab_grow in w32/lib/mini.c) */
EXPORT BOOL WINAPI W98RW_TableGrow(struct dyntab *t, DWORD n)
{
    return tab_grow(t, n);
}

/* commit (on) or decommit the pages of [lin, lin + size); 0: no memory */
int k32_commit(u32 lin, u32 size, int on)
{
    u32 b = lin, c = size, d = (u32)on;
    if (!k32_have_vendor() || !size)
        return 1;
    return k32_vcall(W98RW_SET_COMMIT, &b, &c, &d, NULL, NULL) != 8;
}

void dpmi_free(u32 h)
{
    __asm__ volatile("int $0x31" :: "a"(0x0502), "S"(h >> 16), "D"(h & 0xFFFF)
                     : "memory", "cc", "ebx", "ecx", "edx");
}

static int dpmi_call(u32 ax, u32 bx, u32 cx, u32 dx)
{
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+b"(bx), "+c"(cx), "+d"(dx)
                     : "a"(ax) : "memory", "cc");
    return (int)cf;
}

/* a new LDT selector: base, limit (< 1 MiB), access rights (CL, CH) */
u16 dpmi_sel(u32 base, u32 limit, u16 rights)
{
    u32 cf, sel;
    __asm__ volatile("int $0x31\n setc %%cl\n movzbl %%cl, %0"
                     : "=c"(cf), "=a"(sel) : "a"(0), "c"(1) : "memory", "cc");
    if (cf)
        return 0;
    sel &= 0xFFFF;
    dpmi_call(0x0007, sel, base >> 16, base & 0xFFFF);
    dpmi_call(0x0009, sel, rights, 0);
    dpmi_call(0x0008, sel, limit >> 16, limit & 0xFFFF);
    return (u16)sel;
}

/* ------------------------------------------------------------ start */

int k32_trace_on(void) { return trace; }

u32 k32_main(struct w32boot *b);
u32 k32_main(struct w32boot *b)
{
    memcpy(&boot, b, sizeof boot);
    xb = (u8 *)boot.xbuf;
    /* W98RW_TRACE is read once per W32RUN. Level 2 also uses the kernel log. */
    int set = 0;
    for (const char *e = (const char *)((u32)boot.envseg << 4); *e; e += strlen(e) + 1)
        if (!memcmp(e, "W98RW_TRACE=", 12)) {
            trace = e[12] == '1' ? 1 : e[12] == '2' ? 2 : 0;
            set = 1;
        }
    k32_init_api();
    char tv[16];
    if (!set && k32_setting("TRACE", tv, sizeof tv))  /* the registry's (docs/SETTINGS.md) */
        trace = tv[0] == '1' ? 1 : tv[0] == '2' ? 2 : 0;
    const char *cmd = (const char *)boot.cmdline;
    char prog[128];
    u32 n = 0;
    while (*cmd == ' ') cmd++;
    while (*cmd && *cmd != ' ' && n < sizeof prog - 5)
        prog[n++] = *cmd++;
    prog[n] = 0;
    int ext = 0;
    for (u32 i = 0; i < n; i++)
        if (prog[i] == '.') ext = 1;
        else if (prog[i] == '\\') ext = 0;
    if (!ext)
        strcpy_(prog + n, ".EXE");
    DWORD err = 0;
    cur->static_load = 1;
    struct module *m = pe_load(prog, &err);
    /* W32RUN takes bare program names on DOS's PATH too. Keep pe_load's
     * normal search order, explicit paths and DLL resolution unchanged. */
    if (!m && err == ERROR_FILE_NOT_FOUND) {
        const char *p = prog;
        while (*p && *p != '\\' && *p != '/' && *p != ':')
            p++;
        if (!*p) {
            char path[1024], found[MAX_PATH];
            DWORD len = GetEnvironmentVariableA("PATH", path, sizeof path);
            if (len && len < sizeof path) {
                len = SearchPathA(path, prog, NULL, sizeof found, found, NULL);
                if (len && len < sizeof found)
                    m = pe_load(found, &err);
            }
        }
    }
    cur->static_load = 0;
    if (!m) {
        note("W32RUN: cannot load %s%s\r\n", prog,
             err == ERROR_FILE_NOT_FOUND ? " (not found)" : err == ERROR_BAD_EXE_FORMAT ? " (not a Win32 program)" : " (a DLL or function is missing)");
        k32_break_restore();
        return 255;
    }
    u32 code = k32_run_exe(m);
    k32_break_restore();
    return code;
}

/* ------------------------------------------------- for USER32 and GDI32 */

/* win98rw's own exports (not in Windows 98): our USER32 and GDI32 reach the
 * BIOS, the DOS transfer buffer and the video memory through these. */

/* INT vec in real mode (DPMI 0300h) with a struct rm; 0 when it ran */
EXPORT int WINAPI W98RW_RealModeInt(int vec, void *regs)
{
    return rm_int((u8)vec, (struct rm *)regs);
}

/* the DOS transfer buffer: linear address, real-mode segment and size.
 * Callers must copy their data out before calling KERNEL32 again. */
EXPORT void *WINAPI W98RW_TransferBuffer(WORD *seg, DWORD *size)
{
    if (seg) *seg = boot.rmseg;
    if (size) *size = XB_DATA;
    return xb;
}

/* map physical memory (DPMI 0800h): linear address or NULL */
EXPORT void *WINAPI W98RW_MapPhysical(DWORD phys, DWORD size)
{
    u32 cf, bx = phys >> 16, cx = phys & 0xFFFF;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+b"(bx), "+c"(cx)
                     : "a"(0x0800), "S"(size >> 16), "D"(size & 0xFFFF) : "memory", "cc", "edx");
    return cf ? NULL : (void *)((bx & 0xFFFF) << 16 | (cx & 0xFFFF));
}
