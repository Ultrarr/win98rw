/* The 32 -> 16 thunks of Windows 95's KERNEL32 that thunked DLLs use
 * (SciTech WinDirect's WDIR32.DLL, thunk compiler output): QT_Thunk and
 * LoadLibrary16 / FreeLibrary16 / GetProcAddress16, exported by ordinal
 * only (35, 36, 37, w32/kernel32/kernel32.def). The 16-bit world is
 * W16HOST.DLL's (w16/), loaded into the process on first use.
 * Flat thunks (thunk compiler output: a Win32 DLL whose DllMain calls
 * ThunkConnect32 and a 16-bit partner DLL) are connected here too, with
 * the helpers their code calls: FT_Prolog, FT_Thunk, FT_ExitNN and the
 * SMapLS / SUnMapLS family, and so are 16 -> 32 flat thunks (W16HOST's
 * C16ThkSL01 calls the targets).
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

struct w16regs { u32 eax, ebx, ecx, edx, esi, edi; u16 ds, es; u32 ebp; };
struct w16qt { u32 edi, esi, ebx, ebp, popped; };

static int (WINAPI *w16_init)(int);
static u16 (WINAPI *w16_load)(const char *);
static u32 (WINAPI *w16_proc)(u16, const char *);
static u32 (WINAPI *w16_callqt)(u32, u8 *, u32, struct w16qt *);
static u32 (WINAPI *w16_callft)(u32, u8 *, u32, u32, struct w16regs *);
static int w16_state;           /* 0 not tried, 1 ready, -1 none */

static int w16(void)
{
    if (w16_state)
        return w16_state > 0;
    w16_state = -1;
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        return 0;
    w16_init = (void *)GetProcAddress(h, "W16_Init");
    w16_load = (void *)GetProcAddress(h, "W16_LoadModule");
    w16_proc = (void *)GetProcAddress(h, "W16_GetProcAddress");
    w16_callqt = (void *)GetProcAddress(h, "W16_CallQT");
    w16_callft = (void *)GetProcAddress(h, "W16_CallBytes");
    if (!w16_init || !w16_load || !w16_proc || !w16_callft)
        return 0;
    if (w16_init(env_is("W98RW_W16TRACE", "1")))
        return 0;
    w16_state = 1;
    return 1;
}

/* a 16-bit DLL: its instance handle, or an error code below 32 */
EXPORT HINSTANCE WINAPI LoadLibrary16(LPCSTR name)
{
    if (!name || !w16())
        return (HINSTANCE)2;
    u16 h = w16_load(name);
    dbg("k32: LoadLibrary16 %s: %x\n", name, h);
    return (HINSTANCE)(u32)(h ? h : 2);
}

/* nothing is unloaded from the 16-bit world (our choice) */
EXPORT VOID WINAPI FreeLibrary16(HINSTANCE h) { (void)h; }

/* a 16:16 address; the name may be an ordinal */
EXPORT DWORD WINAPI GetProcAddress16(HINSTANCE h, LPCSTR name)
{
    if (!w16() || (u32)h < 32)
        return 0;
    return w16_proc((u16)(u32)h, name);
}

/* ----------------------------------------------------------- levels
 * KERNEL32's ordinals 93 to 98 (docs/cleanroom/win16-thunks.md 7.2): the
 * 32-bit half of a display driver holds the Win16 lock while it uses the
 * chip, so that no 16-bit code of its other half runs meanwhile. The lock
 * is W16HOST's; what GetpWin16Lock gives stands for it. Another pointer is
 * a level of the caller's own: it starts with a critical section. */
static struct syslevel { CRITICAL_SECTION cs; u32 level; } win16_level = { .level = 2 };
static u32 (WINAPI *w16_syslock)(int);

static u32 win16_lock(int step)         /* 1 take, -1 leave, 0 ask: how often this thread holds it */
{
    if (!w16())
        return 0;
    if (!w16_syslock)
        w16_syslock = (void *)GetProcAddress(GetModuleHandleA("W16HOST.DLL"), "W16_SysLock");
    return w16_syslock ? w16_syslock(step) : 0;
}

VOID WINAPI GetpWin16Lock(struct syslevel **p) { *p = &win16_level; }

VOID WINAPI _EnterSysLevel(struct syslevel *l)
{
    if (l == &win16_level)
        win16_lock(1);
    else
        EnterCriticalSection(&l->cs);
}

VOID WINAPI _LeaveSysLevel(struct syslevel *l)
{
    if (l == &win16_level)
        win16_lock(-1);
    else
        LeaveCriticalSection(&l->cs);
}

DWORD WINAPI _ConfirmWin16Lock(void) { return win16_lock(0); }

/* checks of the debugging Windows: is the level held, is it not */
VOID WINAPI _ConfirmSysLevel(struct syslevel *l) { (void)l; }
VOID WINAPI _CheckNotSysLevel(struct syslevel *l) { (void)l; }

/* Universal thunks are for Win32s: on Windows 98 a program gets nothing */
EXPORT BOOL WINAPI UTRegister(HMODULE m, LPCSTR dll16, LPCSTR init, LPCSTR proc, void **thunk, void *back, LPVOID buf)
{
    (void)m, (void)dll16, (void)init, (void)proc, (void)back, (void)buf;
    if (thunk)
        *thunk = NULL;
    return FALSE;
}
EXPORT VOID WINAPI UTUnRegister(HMODULE m) { (void)m; }

/* QT_Thunk's body: ra points at the caller's return address, the
 * arguments for the 16-bit routine are the bytes above it. Windows shows
 * the routine all of the caller's stack there, whatever EBP is (a
 * display driver's DLL calls with EBP as a general register), so the
 * copy is only bounded by the stack's top. */
#define QT_MAXARGS 0x200
u64 qt_call(u32 ra, struct w16qt qt, u32 target);
u64 qt_call(u32 ra, struct w16qt qt, u32 target)
{
    if (!w16() || !w16_callqt) {
        dbg("k32: QT_Thunk to %x without W16HOST\n", target);
        return 0;
    }
    u32 from = ra + 4, top, low, n = QT_MAXARGS;
    __asm__("movl %%fs:4, %0\n\tmovl %%fs:8, %1" : "=r"(top), "=r"(low));
    if (from < low || from > top)                   /* a stack of its own */
        top = (from + 0xFFF) & ~0xFFFu;
    if (n > top - from)
        n = top - from;
    u32 value = w16_callqt(target, (u8 *)from, n, &qt);
    return ((u64)qt.popped << 32) | value;
}

/* EDX = the 16:16 routine. Return DX:AX in EAX and DX in EDX.
 * A display callback may arrive with a Win16 selector in ES. String
 * operations in the C helper need flat ES. Keep ra at the original
 * return address so the saved selector never enters the arguments. */
__asm__(".globl _QT_Thunk\n"
        "_QT_Thunk:\n"
        "    push %es\n"
        "    push %ds\n"
        "    pop %es\n"
        "    leal 4(%esp), %eax\n"
        "    pushl %edx\n"
        "    pushl $0\n"                /* struct w16qt */
        "    pushl %ebp\n"
        "    pushl %ebx\n"
        "    pushl %esi\n"
        "    pushl %edi\n"
        "    pushl %eax\n"
        "    call _qt_call\n"
        "    addl $28, %esp\n"
        "    pop %es\n"
        "    popl %ecx\n"
        "    leal (%esp,%edx), %esp\n"   /* RETF's byte count from qt_call */
        "    movl %eax, %edx\n"
        "    shrl $16, %edx\n"
        "    jmp *%ecx\n");

/* ------------------------------------------------------- flat thunks */

/* the thunk data of the two halves (docs/cleanroom/win16-thunks.md 6.1) */
struct td_common { char magic[4]; u32 checksum; };
struct td_ls16 { struct td_common c; u32 target_table; u32 first_time; };
struct td_ls32 {
    struct td_common c;
    u32 *target_table;          /* flat address of the 16-bit side's table */
    char late_binding[4];
    u32 flags, reserved1, reserved2;
    u32 off_qt;                 /* QT_Thunk stub, from the start of this */
    u32 off_ft;                 /* FT_Prolog stub */
};

void QT_Thunk(void);
void FT_Prolog(void);
EXPORT void *WINAPI MapSL(DWORD p);

static u8 *put4(u8 *p, u32 v) { memcpy(p, &v, 4); return p + 4; }

/* xor ecx,ecx; mov cl,[ebp-4]; mov edx,[ecx*4+table]; mov eax,QT_Thunk;
 * jmp eax; the rest of the 32 bytes int 3 */
static void write_qt(u8 *p, u32 *table)
{
    u8 *e = p + 32;
    *p++ = 0x33; *p++ = 0xC9;
    *p++ = 0x8A; *p++ = 0x4D; *p++ = 0xFC;
    *p++ = 0x8B; *p++ = 0x14; *p++ = 0x8D; p = put4(p, (u32)table);
    *p++ = 0xB8; p = put4(p, (u32)QT_Thunk);
    *p++ = 0xFF; *p++ = 0xE0;
    while (p < e)
        *p++ = 0xCC;
}

/* movzx edx,cl; mov edx,[edx*4+table]; push FT_Prolog; ret */
static void write_ft(u8 *p, u32 *table)
{
    *p++ = 0x0F; *p++ = 0xB6; *p++ = 0xD1;
    *p++ = 0x8B; *p++ = 0x14; *p++ = 0x95; p = put4(p, (u32)table);
    *p++ = 0x68; p = put4(p, (u32)FT_Prolog);
    *p = 0xC3;
}

/* the 16-bit half: as named, else (no path given) next to the 32-bit
 * half, where installers unpack both (our choice) */
static u16 load16(const char *name, HINSTANCE h32)
{
    u16 h = (u16)(u32)LoadLibrary16(name);
    if (h >= 32 || !name)
        return h;
    for (const char *q = name; *q; q++)
        if (*q == '\\' || *q == ':')
            return h;
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(h32, path, sizeof path);
    while (n && path[n - 1] != '\\')
        n--;
    if (!n || n + strlen(name) >= sizeof path)
        return h;
    strcpy_(path + n, name);
    return (u16)(u32)LoadLibrary16(path);
}

/* 16 -> 32 ("SL01", docs/cleanroom/win16-thunks.md 6.5): the 32-bit
 * half's thunk data; its targets are a table of flat addresses at
 * offset_targets from the name of the 16-bit half's thunk data, which
 * the thunk compiler places right after the table. The 16-bit half's
 * data has at 10h the connection W16HOST made in ThunkConnect16 for all
 * processes: this table, the address of the 32-bit DLL it is of, and the
 * number of processes connected. */
struct td_sl32 {
    struct td_common c;
    u32 reserved1;
    u32 conn;                   /* the 16-bit half's connection, once connected */
    char late_binding[4];
    u32 flags, reserved2, reserved3;
    int off_targets;            /* from the name of the 16-bit thunk data */
};
#define SL16_CONN 0x10

/* the 16-bit half's thunk data: the same magic and checksum as ours, else
 * NULL and a note */
static void *thunk_half(const struct td_common *c, LPSTR table16, LPSTR name16, LPSTR name32, HINSTANCE h32)
{
    u16 h = load16(name16, h32);
    if (h < 32) {
        note("k32: ThunkConnect32: %s not loaded\n", name16 ? name16 : "?");
        return NULL;
    }
    u32 p = w16_proc(h, table16);
    struct td_common *c16 = p ? MapSL(p) : NULL;
    if (c16 && !memcmp(c16->magic, c->magic, 4) && c16->checksum == c->checksum)
        return c16;
    note("k32: ThunkConnect32: %s!%s does not match %s\n", name16, table16 ? table16 : "?", name32 ? name32 : "?");
    return NULL;
}

static BOOL connect_sl(struct td_sl32 *t, LPSTR table16, LPSTR name16, LPSTR name32, HINSTANCE h32, DWORD reason)
{
    if (reason == DLL_PROCESS_DETACH) {
        u32 *conn = (u32 *)t->conn;
        if (conn && (!conn[2] || !--conn[2]))
            conn[0] = 0;            /* the 16-bit calls fail from now on */
        t->conn = 0;
        return TRUE;
    }
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    u8 *t16 = table16 && w16() ? thunk_half(&t->c, table16, name16, name32, h32) : NULL;
    if (!t16)
        return FALSE;
    u32 conn = *(u32 *)(t16 + SL16_CONN);
    if (!conn) {
        note("k32: ThunkConnect32: %s did not call ThunkConnect16\n", name16 ? name16 : "?");
        return FALSE;
    }
    if (!t->conn)
        ((u32 *)conn)[2]++;
    ((u32 *)conn)[0] = (u32)(table16 + t->off_targets);
    ((u32 *)conn)[1] = (u32)h32;
    ((u32 *)conn)[3] = GetCurrentProcessId();
    u32 *known = (u32 *)conn + 4, k = 0;    /* struct sl_conn's (w16/kernel16.c) */
    while (k < 4 && known[k] && known[k] != ((u32 *)conn)[0])
        k++;
    if (k == 4)
        memmove(known, known + 1, (k = 3) * sizeof *known);
    known[k] = ((u32 *)conn)[0];
    t->conn = conn;
    dbg("k32: ThunkConnect32 %s <- %s: targets %x\n", name32 ? name32 : "?", name16, (u32)(table16 + t->off_targets));
    return TRUE;
}

/* ThunkConnect32(this half's thunk data, name of the 16-bit half's thunk
 * data export, 16-bit DLL, this DLL, its handle, DllMain reason): 1 when
 * connected. 32 -> 16 ("LS01") and 16 -> 32 ("SL01"). */
EXPORT BOOL WINAPI ThunkConnect32(void *td, LPSTR table16, LPSTR name16, LPSTR name32,
                                  HINSTANCE h32, DWORD reason)
{
    struct td_ls32 *t = td;
    if (!t || (memcmp(t->c.magic, "LS01", 4) && memcmp(t->c.magic, "SL01", 4))) {
        note("k32: ThunkConnect32: bad thunk data\n");
        return FALSE;
    }
    if (!memcmp(t->c.magic, "SL01", 4))
        return connect_sl(td, table16, name16, name32, h32, reason);
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    struct td_ls16 *t16 = w16() ? thunk_half(&t->c, table16, name16, name32, h32) : NULL;
    if (!t16)
        return FALSE;
    t->target_table = MapSL(t16->target_table);
    if (!t->target_table)
        return FALSE;
    write_qt((u8 *)t + t->off_qt, t->target_table);
    write_ft((u8 *)t + t->off_ft, t->target_table);
    dbg("k32: ThunkConnect32 %s -> %s: table %x\n", name32 ? name32 : "?", name16, (u32)t->target_table);
    return TRUE;
}

/* FT_Prolog: EDX = the 16:16 target, ECX = target number and flags.
 * Builds the frame the thunk code works in: EBP = the caller's frame,
 * [EBP-4] EBX, [-8] ESI, [-12] EDI, [-16] ECX, [-20] pointer map,
 * [-48] EAX, [-52] EDX, all else of the 64 bytes zero; ESP = EBP-64 */
__asm__(".globl _FT_Prolog\n"
        "_FT_Prolog:\n"
        "    xchgl %ebp, (%esp)\n"          /* EBP = return address, old EBP at the frame */
        "    subl $68, %esp\n"
        "    movl %ebp, (%esp)\n"
        "    leal 68(%esp), %ebp\n"
        "    movl %ebx, -4(%ebp)\n"
        "    movl %esi, -8(%ebp)\n"
        "    movl %edi, -12(%ebp)\n"
        "    movl %ecx, -16(%ebp)\n"
        "    movl $0, -20(%ebp)\n"
        "    movl $0, -24(%ebp)\n"
        "    movl $0, -28(%ebp)\n"
        "    movl $0, -32(%ebp)\n"
        "    movl $0, -36(%ebp)\n"
        "    movl $0, -40(%ebp)\n"
        "    movl $0, -44(%ebp)\n"
        "    movl %eax, -48(%ebp)\n"
        "    movl %edx, -52(%ebp)\n"
        "    movl $0, -56(%ebp)\n"
        "    movl $0, -60(%ebp)\n"
        "    movl $0, -64(%ebp)\n"
        "    ret\n");

/* FT_Thunk's body: the arguments are the bytes from argp up to EBP-64;
 * pointers that bit i of [EBP-20] marks (the dword at argp + 4i) point
 * into the arguments and become 16:16 pointers to the copy on the 16-bit
 * stack. out: EAX, EDX, ECX, bytes the caller's ESP moves up. */
void ft_call(u32 argp, u32 ebp, u32 *out);
void ft_call(u32 argp, u32 ebp, u32 *out)
{
    u32 n = ebp - 64 > argp ? ebp - 64 - argp : 0;
    if (n > 128)
        n = 128;
    out[3] = n;
    if (!w16()) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    struct w16regs r;
    memset(&r, 0, sizeof r);
    w16_callft(*(u32 *)(ebp - 52), (u8 *)argp, n, *(u32 *)(ebp - 20), &r);
    out[0] = (r.eax & 0xFFFF) | ((r.edx & 0xFFFF) << 16);
    out[1] = r.edx & 0xFFFF;
    out[2] = r.ecx;
}

/* the 16-bit routine pops its arguments: so does FT_Thunk */
__asm__(".globl _FT_Thunk\n"
        "_FT_Thunk:\n"
        "    subl $16, %esp\n"
        "    pushl %esp\n"
        "    pushl %ebp\n"
        "    leal 28(%esp), %eax\n"
        "    pushl %eax\n"
        "    call _ft_call\n"
        "    addl $12, %esp\n"
        "    movl 12(%esp), %ecx\n"         /* argument bytes */
        "    movl 16(%esp), %eax\n"         /* return address, moved up */
        "    movl %eax, 16(%esp,%ecx)\n"
        "    movl 8(%esp), %eax\n"
        "    movl %eax, 12(%esp,%ecx)\n"    /* ECX below it */
        "    movl (%esp), %eax\n"
        "    movl 4(%esp), %edx\n"
        "    leal 12(%esp,%ecx), %esp\n"
        "    popl %ecx\n"
        "    ret\n");

/* FT_ExitNN: the result (EBX) in EAX, the caller's EBX, ESI, EDI back,
 * the frame gone and NN bytes of arguments popped */
#define FT_EXIT(n)                                                          \
    __asm__(".globl _FT_Exit" #n "\n"                                       \
            "_FT_Exit" #n ":\n"                                             \
            "    movl %ebx, %eax\n"                                         \
            "    movl -4(%ebp), %ebx\n"                                     \
            "    movl -8(%ebp), %esi\n"                                     \
            "    movl -12(%ebp), %edi\n"                                    \
            "    leave\n"                                                   \
            "    ret $" #n "\n");
FT_EXIT(0) FT_EXIT(4) FT_EXIT(8) FT_EXIT(12) FT_EXIT(16) FT_EXIT(20) FT_EXIT(24) FT_EXIT(28)
FT_EXIT(32) FT_EXIT(36) FT_EXIT(40) FT_EXIT(44) FT_EXIT(48) FT_EXIT(52) FT_EXIT(56)

/* SMapLS: EAX = a flat pointer; EAX = EDX = its 16:16 alias (a value
 * below 10000h is not a pointer: EAX stays, EDX = 0). Other registers
 * are kept. SUnMapLS frees the alias in EAX, keeping all registers. */
__asm__(".globl _SMapLS\n"
        "_SMapLS:\n"
        "    xorl %edx, %edx\n"
        "    testl $0xFFFF0000, %eax\n"
        "    jz 1f\n"
        "    pushl %ecx\n"
        "    pushl %eax\n"
        "    call _MapLS@4\n"
        "    popl %ecx\n"
        "    movl %eax, %edx\n"
        "1:  ret\n"
        ".globl _SUnMapLS\n"
        "_SUnMapLS:\n"
        "    pushl %eax\n"
        "    pushl %ecx\n"
        "    pushl %edx\n"
        "    pushl %eax\n"
        "    call _UnMapLS@4\n"
        "    popl %edx\n"
        "    popl %ecx\n"
        "    popl %eax\n"
        "    ret\n");

/* SMapLS_IP_EBP_n: the pointer argument at [EBP+n] replaced by its alias
 * (also in EAX and EDX); SUnMapLS_IP_EBP_n frees it and zeroes the slot */
#define SMAP(n)                                                             \
    __asm__(".globl _SMapLS_IP_EBP_" #n "\n"                                \
            "_SMapLS_IP_EBP_" #n ":\n"                                      \
            "    movl " #n "(%ebp), %eax\n"                                 \
            "    call _SMapLS\n"                                            \
            "    movl %edx, " #n "(%ebp)\n"                                 \
            "    ret\n"                                                     \
            ".globl _SUnMapLS_IP_EBP_" #n "\n"                              \
            "_SUnMapLS_IP_EBP_" #n ":\n"                                    \
            "    pushl %eax\n"                                              \
            "    movl " #n "(%ebp), %eax\n"                                 \
            "    call _SUnMapLS\n"                                          \
            "    movl $0, " #n "(%ebp)\n"                                   \
            "    popl %eax\n"                                               \
            "    ret\n");
SMAP(8) SMAP(12) SMAP(16) SMAP(20) SMAP(24) SMAP(28) SMAP(32) SMAP(36) SMAP(40)

/* ------------------------------------------------- 16:16 <-> flat (thunks) */

/* MapSL: a 16:16 pointer (selector in the high word) as a flat one;
 * Windows 98 display drivers' 32-bit DirectDraw HAL DLLs use it on the
 * context their 16-bit half hands them */
EXPORT void *WINAPI MapSL(DWORD p)
{
    u32 sel = p >> 16, hi = 0, lo = 0, cf;
    if (!sel)
        return NULL;
    __asm__ volatile("int $0x31\n setc %%al\n movzbl %%al, %0"
                     : "=a"(cf), "=c"(hi), "=d"(lo) : "a"(0x0006), "b"(sel) : "memory", "cc");
    if (cf)
        return NULL;
    return (void *)(((hi & 0xFFFF) << 16 | (lo & 0xFFFF)) + (p & 0xFFFF));
}

/* MapLS: a 16:16 alias of flat memory (a 64 KiB data selector); UnMapLS
 * frees it. A selector that MapLS did not make stays: ATI3D1AG.DLL passes
 * the one of its 16-bit half's device, which it had put through MapSL. */
static u32 mapped_ls[8192 / 32];        /* a bit for each LDT entry MapLS made */

EXPORT DWORD WINAPI MapLS(const void *p)
{
    if (!p)
        return 0;
    u16 sel = dpmi_sel((u32)p, 0xFFFF, 0x00F2);
    if (sel)
        __atomic_fetch_or(&mapped_ls[sel >> 8], 1u << (sel >> 3 & 31), __ATOMIC_SEQ_CST);
    return sel ? (DWORD)sel << 16 : 0;
}

static void free_sel(u32 sel)
{
    u32 ax = 0x0001;
    __asm__ volatile("int $0x31" : "+a"(ax) : "b"(sel) : "memory", "cc");
}

EXPORT void WINAPI UnMapLS(DWORD p)
{
    u32 sel = p >> 16, bit = 1u << (sel >> 3 & 31);
    if (__atomic_fetch_and(&mapped_ls[sel >> 8], ~bit, __ATOMIC_SEQ_CST) & bit)
        free_sel(sel);
}

/* MapSLFix: MapSL that also fixes the segment in memory; our 16-bit
 * segments never move, so it is MapSL. UnMapSLFixArray(count, array)
 * undoes it for an array of pointers: nothing to do, and the thunk code
 * that calls it expects EAX kept (a register-preserving function). */
EXPORT void *WINAPI MapSLFix(DWORD p) { return MapSL(p); }
EXPORT __attribute__((naked)) void WINAPI UnMapSLFixArray(DWORD n, DWORD *p)
{
    __asm__ volatile("ret $8");
}

/* Called by flat-thunk code around a call into 16-bit code, to give up
 * and take back the Win16 lock; we have no Win16 lock. Every register is
 * kept. */
EXPORT __attribute__((naked)) void WINAPI K32Thk1632Prolog(void) { __asm__ volatile("ret"); }
EXPORT __attribute__((naked)) void WINAPI K32Thk1632Epilog(void) { __asm__ volatile("ret"); }

/* a selector's descriptor (DPMI 000Bh), for any thread of ours: they
 * share one LDT */
EXPORT BOOL WINAPI GetThreadSelectorEntry(HANDLE t, DWORD sel, LPLDT_ENTRY e)
{
    (void)t;
    u32 cf;
    if (!e)
        return fail(ERROR_INVALID_PARAMETER);
    if (!(sel & ~3u)) {                 /* the null selector: an empty entry */
        memset(e, 0, sizeof *e);
        return TRUE;
    }
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x31\n setc %%al\n movzbl %%al, %0\n pop %%es"
                     : "=a"(cf) : "a"(0x000B), "b"(sel), "D"(e) : "memory", "cc");
    if (cf)
        return fail(ERROR_INVALID_PARAMETER);
    return TRUE;
}

/* ---------------------------------------------- module handles for thunks
 * A 32-bit module's handle for 16-bit code is a selector of its image, made
 * the first time it is asked for. MapHInstLS, MapHInstSL and their _PN
 * forms take and return EAX and keep the other registers; they convert
 * instance handles in thunk code. Measured on Windows 98 SE
 * (docs/cleanroom/win16-thunks.md). */
struct hmap { u32 base; struct proc *owner; u16 sel; };     /* sel 0: free; no owner: a shared DLL */
static struct dyntab hm_tab = DYNTAB_INIT(struct hmap, 4096);
static u32 hm_top;
#define hmaps ((struct hmap *)hm_tab.base)

LOCALCALL void thunk_proc_end(struct proc *p)
{
    for (u32 i = 0; i < hm_top; i++)
        if (hmaps[i].sel && hmaps[i].owner == p) {
            free_sel(hmaps[i].sel);
            hmaps[i].sel = 0;
        }
}

EXPORT DWORD WINAPI MapHModuleLS(HMODULE h)
{
    u32 base = h ? (u32)h : cur->exe->base, i;
    struct module *m = mod_by_base(base);
    if (!m)
        return 0;
    struct proc *owner = m->shared ? NULL : cur;
    struct hmap *room = NULL;
    for (i = 0; i < hm_top; i++) {
        if (hmaps[i].sel && hmaps[i].base == base && hmaps[i].owner == owner)
            return hmaps[i].sel;
        if (!hmaps[i].sel && !room)
            room = &hmaps[i];
    }
    if (!room && tab_grow(&hm_tab, hm_top + 1))
        room = &hmaps[hm_top++];
    if (!room)
        return 0;
    *room = (struct hmap){ base, owner, dpmi_sel(base, 0xFFFF, 0x00F2) };
    return room->sel;
}

EXPORT HMODULE WINAPI MapHModuleSL(WORD w)
{
    if (!w)
        return (HMODULE)cur->exe->base;
    for (u32 i = 0; i < hm_top; i++)
        if (hmaps[i].sel == w && (!hmaps[i].owner || hmaps[i].owner == cur))
            return (HMODULE)hmaps[i].base;
    return NULL;
}

/* what is a 16-bit handle already stays */
LOCALCALL __attribute__((used)) u32 hinst_ls(u32 h)
{
    return h && h < 0x10000 ? h : MapHModuleLS((HMODULE)h);
}
LOCALCALL __attribute__((used)) u32 hinst_sl(u32 h) { return (u32)MapHModuleSL((WORD)h); }

/* _PN: 0 stays 0 ("pass null"); a 16-bit handle is AX alone */
#define HINST(name, fn, test)                                               \
    __asm__(".globl _" name "\n"                                            \
            "_" name ":\n"                                                  \
            test                                                            \
            "    pushl %ecx\n"                                              \
            "    pushl %edx\n"                                              \
            "    call _" fn "\n"                                            \
            "    popl %edx\n"                                               \
            "    popl %ecx\n"                                               \
            "1:  ret\n")
HINST("MapHInstLS", "hinst_ls", "");
HINST("MapHInstLS_PN", "hinst_ls", "    testl %eax, %eax\n    jz 1f\n");
HINST("MapHInstSL", "hinst_sl", "");
HINST("MapHInstSL_PN", "hinst_sl", "    movzwl %ax, %eax\n    testl %eax, %eax\n    jz 1f\n");
