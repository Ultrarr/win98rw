/* W16HOST.DLL: selectors, the 16-bit stack, the thunk segment, calls
 * between the flat 32-bit world and 16-bit code (see thunk.S) and the
 * exported API. Specification: docs/cleanroom/win16-display.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

#define STACK_SIZE 0x8000u
#define THUNK_SIZE 0x10000u
#define RETSTUB 0               /* offset of the 32 -> 16 return stub */
#define STUB0 16                /* first import stub */
#define STUBLEN 20
#define INT21_ID 0xFFFF0000u    /* the stub id of INT 21h from 16-bit code */

u16 w16_stack_sel;
u32 w16_stack_lin;
int w16_trace;
static u32 sp_top;              /* next 32 -> 16 frame goes below this */
static u16 thunk_sel;
static u8 *thunk;
static u32 thunk_next = STUB0;
static int inited;
static u16 int21_stub;
static void int21_hook(void);

/* built-in modules by index (the high word of a stub id) */
static const struct w16builtin *const builtins[] = { &w16_kernel, &w16_dibeng, &w16_user, &w16_ddhal, &w16_gdi,
                                                     &w16_mmsystem, &w16_toolhelp, &w16_win87em, &w16_setupx };
#define NBUILTIN (int)(sizeof builtins / sizeof builtins[0])
static u16 *stubs[NBUILTIN];    /* per entry: offset of its stub, 0 none */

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
    if (!log_buf)
        log_buf = HeapAlloc(GetProcessHeap(), 0, LOG_SIZE);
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

/* the bases of the selectors made or set here, so that a 16:16 pointer
 * becomes flat without asking the DPMI host every time: base + 1, or 0
 * for a selector made elsewhere (asked for each time) */
static u32 base_cache[8192];

int w16_sel_set(u16 sel, u32 base, u32 limit)
{
    u32 s = sel, hi = base >> 16, lo = base & 0xFFFF;
    base_cache[sel >> 3] = 0;
    if (dpmi(0x0007, &s, &hi, &lo))
        return -1;
    base_cache[sel >> 3] = base + 1;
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

void w16_sel_free(u16 sel)
{
    u32 bx = sel;
    base_cache[sel >> 3] = 0;
    if (sel)
        dpmi(0x0001, &bx, 0, 0);
}

u32 w16_sel_base(u16 sel)
{
    u32 bx = sel, cx = 0, dx = 0;
    if (base_cache[sel >> 3])
        return base_cache[sel >> 3] - 1;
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

static int init(void)
{
    if (inited)
        return inited > 0 ? 0 : -1;
    inited = -1;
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
    /* return stub: JMP FAR w16_ret32 (32-bit offset in 16-bit code) */
    thunk[RETSTUB] = 0x66;
    thunk[RETSTUB + 1] = 0xEA;
    put32(thunk + RETSTUB + 2, (u32)w16_ret32);
    put16(thunk + RETSTUB + 6, w16_flat_cs);
    for (int i = 0; i < NBUILTIN; i++)
        stubs[i] = mem_alloc((u32)builtins[i]->n * 2);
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
    struct { u32 off; u16 sel; } __attribute__((packed)) ve = { 0, 0 };
    u32 eax = 0x168A, edi = 0;
    u16 es = 0;
    __asm__ volatile("push %%es\n\t int $0x2f\n\t movw %%es, %w1\n\t pop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es) {
        w16_log("no vendor API: INT 21h of 16-bit code goes to DOS as it is");
        return;
    }
    ve.off = edi;
    ve.sel = es;
    u32 a = 0x31E, c = thunk_sel, d = int21_stub;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+c"(c), "+d"(d) : [ep] "m"(ve) : "memory", "cc", "ebx", "esi", "edi");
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

/* RETF n for entries that pop a count only known when called
 * (CallProc32W): the handler sets w16_pop */
int w16_pop = -1;
static u16 retf_at[128];

static u16 retf_stub(u16 n)
{
    if (n & 3 || n / 4 >= 128)
        return 0;
    if (!retf_at[n / 4]) {
        if (thunk_next + 4 > THUNK_SIZE)
            return 0;
        u8 *p = thunk + thunk_next;
        p[0] = 0xCA;
        put16(p + 1, n);
        retf_at[n / 4] = (u16)thunk_next;
        thunk_next += 4;
    }
    return retf_at[n / 4];
}

void w16_dispatch(u32 sp, u32 ss)
{
    u32 base = (u16)ss == w16_stack_sel ? w16_stack_lin : w16_sel_base((u16)ss);
    struct w16frame *f = (struct w16frame *)(base + (sp & 0xFFFF));
    u32 saved = sp_top;
    if ((u16)ss == w16_stack_sel)
        sp_top = (sp & 0xFFFF) - 8;
    else
        w16_log("call on a foreign stack %x:%x", ss, sp);
    if (f->id == INT21_ID) {        /* after the id: EIP, CS, EFLAGS of the INT */
        u32 *fl = (u32 *)(f->args + 4);
        if (w16_int21(f))
            *fl |= 1;
        else
            *fl &= ~1u;
        sp_top = saved;
        w16_jret[0] = (u32)int21_stub + 14;
        w16_jret[1] = thunk_sel;
        return;
    }
    const struct w16builtin *b = builtins[f->id >> 16];
    const struct w16entry *e = &b->e[f->id & 0xFFFF];
    if (w16_trace)
        w16_log("%s.%u %s from %x:%x", b->name, e->ord, e->name, f->cs, f->ip);
    u32 r = e->fn ? e->fn(f) : 0;
    f->eax = (f->eax & 0xFFFF0000u) | (r & 0xFFFF);
    f->edx = (f->edx & 0xFFFF0000u) | (r >> 16);
    sp_top = saved;
    w16_jret[0] = stubs[f->id >> 16][f->id & 0xFFFF] + 14;
    w16_jret[1] = thunk_sel;
    if (w16_pop >= 0) {             /* a variable argument count */
        u16 r2 = retf_stub((u16)w16_pop);
        if (r2)
            w16_jret[0] = r2;
        w16_pop = -1;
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
    u32 sp = (sp_top - 4 - 2 * (u32)n) & ~1u;
    if (sp < 0x800) {
        w16_log("16-bit stack exhausted");
        return 0;
    }
    u16 *st = (u16 *)(w16_stack_lin + sp);
    st[0] = RETSTUB;
    st[1] = thunk_sel;
    for (int i = 0; i < n; i++)
        st[2 + (n - 1 - i)] = args[i];
    u32 saved = sp_top;
    sp_top = sp;
    w16_call16_asm(OFFOF(fn), SELOF(fn), w16_stack_sel, (u16)sp, r);
    sp_top = saved;
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
}

/* ----------------------------------------------------------- exported */

EXPORT int WINAPI W16_Init(int trace)
{
    if (trace)
        w16_trace = 1;
    return init();
}

/* load an NE module (and the modules it imports); its handle or 0 */
EXPORT u16 WINAPI W16_LoadModule(const char *path)
{
    if (init())
        return 0;
    struct w16mod *m = w16_open(path);
    return m ? m->hmod : 0;
}

EXPORT segptr WINAPI W16_GetProcAddress(u16 hmod, const char *name)
{
    struct w16mod *m = w16_by_handle(hmod);
    if (!m)
        return 0;
    if ((u32)name < 0x10000)
        return w16_proc(m, (u16)(u32)name);
    return w16_proc_name(m, name);
}

/* Pascal call: args[0] is the first argument; returns DX:AX */
EXPORT u32 WINAPI W16_CallProc(segptr fn, const u16 *args, int nwords, struct w16regs *r)
{
    if (init())
        return 0;
    return w16_call(fn, r, args, nwords);
}

/* FT_Thunk's call: n bytes of arguments as they are on the 32-bit stack
 * (the first argument lowest); bit i of map marks the dword at bytes + 4i
 * as a flat pointer into the bytes, which becomes a 16:16 pointer to the
 * same place in the copy on the 16-bit stack. The copy, as the routine
 * left it, goes back to bytes. Returns DX:AX. */
EXPORT u32 WINAPI W16_CallBytes(segptr fn, u8 *bytes, u32 n, u32 map, struct w16regs *r)
{
    if (init())
        return 0;
    if (!r->ds)
        r->ds = w16_stack_sel;
    n &= ~1u;
    u32 sp = (sp_top - 4 - n) & ~1u;
    if (sp < 0x800 || n > 0x400) {
        w16_log("16-bit stack exhausted");
        return 0;
    }
    u8 *st = (u8 *)(w16_stack_lin + sp);
    ((u16 *)st)[0] = RETSTUB;
    ((u16 *)st)[1] = thunk_sel;
    memcpy(st + 4, bytes, n);
    for (u32 i = 0; i < 32 && 4 * i + 4 <= n; i++)
        if (map & (1u << i)) {
            u32 p = *(u32 *)(bytes + 4 * i);
            if (p >= (u32)bytes && p < (u32)bytes + n)
                *(u32 *)(st + 4 + 4 * i) = SEGPTR(w16_stack_sel, sp + 4 + (p - (u32)bytes));
        }
    u32 saved = sp_top;
    sp_top = sp;
    w16_call16_asm(OFFOF(fn), SELOF(fn), w16_stack_sel, (u16)sp, r);
    sp_top = saved;
    memcpy(bytes, st + 4, n);
    return ((r->edx & 0xFFFF) << 16) | (r->eax & 0xFFFF);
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
    return SEGPTR(sel, 0);
}

EXPORT void WINAPI W16_UnMapLS(segptr p) { w16_sel_free(SELOF(p)); }

EXPORT void *WINAPI W16_MapSL(segptr p) { return w16_lin(p); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)h; (void)why; (void)r;
    return TRUE;
}
