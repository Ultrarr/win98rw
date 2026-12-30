/* W16TEST.EXE - loads the hand-made 16-bit DLL W16TEST.DRV through
 * W16HOST.DLL and calls its functions: Pascal arguments and results, the
 * automatic data segment and LibMain, KERNEL imports (by ordinal, by
 * name, a fixup chain, constants such as __A000H). Prints
 * "W16TEST: PASS"; the exit code is the number of the failed check.
 * With /T the output also goes to the QEMU debug console, /V traces the
 * host. It also connects W16TEST.DRV as the 16-bit half of a flat thunk
 * (KERNEL32's ThunkConnect32, QT_Thunk and FT_Thunk calls through the
 * stubs it writes, SMapLS_IP_EBP_8) and installs a small INF with the
 * built-in SETUPX (GenInstall through the copy queue), and talks DDE
 * with the 16-bit program W16APP in both directions.
 * "W16TEST /L file.drv" only loads a driver and reports (local
 * experiments with real drivers; nothing is checked). "/F file" also
 * saves results and the host's trace (/V) between stages and on exit.
 * "/D" after an enable also makes the
 * DirectDraw escapes and loads the driver's 32-bit HAL DLL (observation).
 * "/D" without /L uses the screen already enabled by GDI32. The HAL
 * can then call back into the same driver through GDI during startup.
 * "/P" with /E reads back both rectangles on a linear 16 bpp PDEVICE
 * and retries the copy from a CPU fill if the source wasn't red.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <prsht.h>
#include "lib/guest.h"

typedef unsigned short u16;
typedef unsigned int u32;

/* the property sheet of check 66 presses OK as soon as it is shown */
static int CALLBACK sheet_ok(HWND h, UINT m, LPARAM lp)
{
    (void)lp;
    if (m == PSCB_INITIALIZED)
        PostMessageA(h, PSM_PRESSBUTTON, PSBTN_OK, 0);
    return 0;
}

/* checks 107-112: DDE with the 16-bit program W16APP ("dde"). We are a
 * DDEML server it talks to with WM_DDE_* messages and with Win16's
 * DDEML, then a client of its DDEML server and of its window that
 * answers the messages by hand */
#include <ddeml.h>
static DWORD dde_inst;
static int dde_pokes, dde_execs, dde_reqs, dde_bad;

static int same(const char *a, const char *b);

static HDDEDATA CALLBACK dde_cb(UINT type, UINT fmt, HCONV conv, HSZ s1, HSZ s2, HDDEDATA data, ULONG_PTR d1,
                                ULONG_PTR d2)
{
    char b[64];
    (void)conv; (void)s1; (void)d1; (void)d2;
    switch (type) {
    case XTYP_CONNECT:
        return (HDDEDATA)TRUE;
    case XTYP_REQUEST:
        dde_reqs++;
        return fmt == CF_TEXT ? DdeCreateDataHandle(dde_inst, (LPBYTE)"thirty-two", 11, 0, s2, CF_TEXT, 0) : NULL;
    case XTYP_POKE:
        b[0] = 0;
        DdeGetData(data, (LPBYTE)b, sizeof b - 1, 0);
        if (same(b, "poke16"))
            dde_pokes++;
        else
            dde_bad++;
        return (HDDEDATA)DDE_FACK;
    case XTYP_EXECUTE:
        b[0] = 0;
        DdeGetData(data, (LPBYTE)b, sizeof b - 1, 0);
        if (same(b, "[Hello(16)]"))
            dde_execs++;
        else
            dde_bad++;
        return (HDDEDATA)DDE_FACK;
    }
    return NULL;
}

static void pump_for(DWORD ms)
{
    MSG m;
    MsgWaitForMultipleObjects(0, NULL, FALSE, ms, QS_ALLINPUT);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static int testmode;
static HANDLE out;
static char said[16384];
static int nsaid;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    for (const char *q = s; *q && nsaid < (int)sizeof said; q++)
        said[nsaid++] = *q;
    if (testmode)
        debug_out(s);
}

static void hex(u32 v)
{
    char b[11] = "0x";
    for (int i = 0; i < 8; i++)
        b[2 + i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0;
    say(b);
}

/* MiscTest reopens its own DLL to read the version resource. */
static int made_import_dir;

static void clean_import_dir(void)
{
    if (made_import_dir) {
        DeleteFileA("W16IMP\\SYSTEM\\W16DLG.DLL");
        DeleteFileA("W16IMP\\W16TEST.DRV");
        RemoveDirectoryA("W16IMP\\SYSTEM");
        RemoveDirectoryA("W16IMP");
    }
}

static void fail(int n, const char *what, u32 got)
{
    char b[4] = { (char)('0' + n / 100), (char)('0' + n / 10 % 10), (char)('0' + n % 10), 0 };
    say("W16TEST: FAIL ");
    say(n >= 100 ? b : b + 1);
    say(": ");
    say(what);
    say(", got ");
    hex(got);
    say("\r\n");
    clean_import_dir();
    ExitProcess((UINT)n);
}

typedef int (WINAPI *init_fn)(int);
typedef u16 (WINAPI *load_fn)(const char *);
typedef u32 (WINAPI *proc_fn)(u16, const char *);
typedef u32 (WINAPI *call_fn)(u32, const u16 *, int, void *);
typedef void *(WINAPI *mapsl_fn)(u32);
typedef u32 (WINAPI *mapls_fn)(const void *, u32);
typedef const char *(WINAPI *getlog_fn)(u32 *);
struct w16regs { u32 eax, ebx, ecx, edx, esi, edi; u16 ds, es; u32 ebp; };

static char logpath[128];

/* /E /P on a DIBENGINE screen (w16/dibeng.c). The blitter can still
 * be running after BitBlt returns. Ask the driver for CPU access first. */
static int check_rectangles(const u16 *de, u32 pd, mapsl_fn map, call_fn call, int prepare_copy)
{
    if (de[0] != 0x5250 || de[1] < 501 || de[2] < 321 || (de[4] >> 8) != 16) {
        say("W16TEST: readback needs a 16 bpp DIBENGINE screen\r\n");
        return 0;
    }
    u32 delta = de[7] | (u32)de[8] << 16, off = de[11] | (u32)de[12] << 16;
    u32 base = (u32)map((u32)de[13] << 16);
    u32 begin = de[18] | (u32)de[19] << 16, end = de[20] | (u32)de[21] << 16;
    if (!delta)
        delta = de[3];
    if (!base || base + off < base || delta < 2u * de[1] || delta > 0x100000 ||
        base + off > 0xFFFFFFFFu - delta * 321) {
        say("W16TEST: no readable linear screen\r\n");
        return 0;
    }
    u16 a[7] = { (u16)(pd >> 16), (u16)pd, 39, 39, 501, 321, 1 };
    if ((de[14] & 1) && begin)
        call(begin, a, 7, 0);
    int readable = !IsBadReadPtr((void *)(base + off), delta * 321);
    u16 red = (de[14] & 0x40) ? 0xF800 : 0x7C00;
    u32 bad[2] = { 0, 0 }, edge[2] = { 0, 0 };
    u16 sample[2] = { 0, 0 };
    for (int k = 0; readable && k < 2; k++) {
        int left = k ? 300 : 40, top = k ? 200 : 40;
        for (int y = -1; y <= 120; y++) {
            const volatile u16 *row = (const volatile u16 *)(base + off + (top + y) * delta);
            for (int x = -1; x <= 200; x++) {
                u16 v = row[left + x];
                if (!x && !y)
                    sample[k] = v;
                if (x < 0 || x == 200 || y < 0 || y == 120)
                    edge[k] += v == red;
                else
                    bad[k] += v != red;
            }
        }
    }
    /* A black source copied onto a black destination tells us nothing
     * about SRCCOPY. Set up a separate control before ending access.
     * Leave the original counts and samples intact. */
    int retry = prepare_copy && readable && bad[0] &&
                !IsBadWritePtr((void *)(base + off), delta * 321);
    if (retry) {
        for (int y = 0; y < 120; y++) {
            volatile u16 *src = (volatile u16 *)(base + off + (40 + y) * delta);
            volatile u16 *dst = (volatile u16 *)(base + off + (200 + y) * delta);
            for (int x = 0; x < 200; x++) {
                src[40 + x] = red;
                dst[300 + x] = 0;
            }
        }
    }
    if ((de[14] & 1) && begin && end) {
        a[2] = 1;
        call(end, a, 3, 0);
    }
    if (!readable) {
        say("W16TEST: screen is not readable\r\n");
        return 0;
    }
    say("W16TEST: readback at "); hex(base + off);
    say(" expected "); hex(red);
    say(" first pixels "); hex(sample[0]); say(" "); hex(sample[1]);
    say(" non-red inside "); hex(bad[0]); say(" "); hex(bad[1]);
    say(" red outside "); hex(edge[0]); say(" "); hex(edge[1]); say("\r\n");
    return retry;
}

/* Some drivers fault before returning to the probe. Leave the last
 * completed results and the pending stage on disk in that case.
 * Only do file I/O on the Win32 side, outside the Win16 call. */
static void write_log(HMODULE h, const char *next)
{
    if (!logpath[0])
        return;
    HANDLE f = CreateFileA(logpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        say("W16TEST: cannot create the log file\r\n");
        return;
    }
    DWORD w;
    WriteFile(f, said, (DWORD)nsaid, &w, NULL);
    if (next) {
        static const char prefix[] = "W16TEST: entering ";
        WriteFile(f, prefix, sizeof prefix - 1, &w, NULL);
        WriteFile(f, next, (DWORD)len(next), &w, NULL);
        WriteFile(f, "\r\n", 2, &w, NULL);
    }
    getlog_fn W16_GetLog = h ? (getlog_fn)GetProcAddress(h, "W16_GetLog") : 0;
    u32 n = 0;
    const char *t = W16_GetLog ? W16_GetLog(&n) : 0;
    if (t && n) {
        WriteFile(f, "--- trace ---\r\n", 15, &w, NULL);
        WriteFile(f, t, n, &w, NULL);
    }
    if (next)
        FlushFileBuffers(f);
    CloseHandle(f);
}

typedef int (WINAPI *escape_fn)(int, u32, u32);
struct display_target {
    call_fn call;
    u32 control, pdev;
    escape_fn escape;
};

/* Keep the same Win16 input and output pointers for both paths. */
static u32 display_escape(const struct display_target *t, u16 code, u32 in, u32 outbuf)
{
    if (t->escape)
        return (u16)t->escape(code, in, outbuf);
    u16 a[7] = { (u16)(t->pdev >> 16), (u16)t->pdev, code,
                 (u16)(in >> 16), (u16)in, (u16)(outbuf >> 16), (u16)outbuf };
    return t->call(t->control, a, 7, 0);
}

/* /D: the DirectDraw escapes of a display driver (docs/cleanroom/ddhal.md).
 * The direct /L probe continues even if a driver omits an entry. With
 * GDI32 require a new SetInfo during object creation, as DDRAW.DLL does. */
typedef u32 *(WINAPI *halinfo_fn)(void);
static int dd_escapes(HMODULE h, u16 m, u32 pd)
{
    proc_fn W16_GetProcAddress = (proc_fn)GetProcAddress(h, "W16_GetProcAddress");
    call_fn W16_CallProc = (call_fn)GetProcAddress(h, "W16_CallProc");
    mapls_fn W16_MapLS = (mapls_fn)GetProcAddress(h, "W16_MapLS");
    load_fn W16_LoadModule = (load_fn)GetProcAddress(h, "W16_LoadModule");
    halinfo_fn W16_DDHalInfo = (halinfo_fn)GetProcAddress(h, "W16_DDHalInfo");
    struct display_target t = { W16_CallProc, 0, pd, 0 };
    if (m) {
        t.control = W16_GetProcAddress(m, (const char *)3);
    } else {
        HMODULE gdi = GetModuleHandleA("GDI32.DLL");
        t.escape = gdi ? (escape_fn)GetProcAddress(gdi, "W98RW_GdiEscape16") : 0;
        if (!t.escape) {
            say("W16TEST: GDI32 Win16 Escape unavailable\r\n");
            return 0;
        }
        say("W16TEST: using the GDI32 display driver\r\n");
    }
    static u16 qin = 3075;                  /* QUERYESCSUPPORT(DCICOMMAND) */
    static u32 cmd[5], out[128];
    u32 pq = W16_MapLS(&qin, 2), pc = W16_MapLS(cmd, sizeof cmd), po = W16_MapLS(out, sizeof out);
    u32 r = display_escape(&t, 8, pq, 0);
    say("W16TEST: QUERYESCSUPPORT(DCICOMMAND) ");
    hex(r);
    say("\r\n");
    /* DCICMD: dwCommand, dwParam1, dwParam2, dwVersion (DD_VERSION), dwReserved */
    if (!m && (short)r <= 0)
        return 0;
    cmd[0] = 13; cmd[1] = 0x0700; cmd[3] = 0x200;  /* DDVERSIONINFO */
    write_log(h, "DDVERSIONINFO");
    r = display_escape(&t, 3075, pc, po);
    say("W16TEST: DDVERSIONINFO ");
    hex(r);
    say(" HAL version ");
    hex(out[0]);
    say("\r\n");
    for (int i = 0; i < 128; i++)
        out[i] = 0;
    cmd[0] = 11; cmd[1] = 0;                      /* DDGET32BITDRIVERNAME */
    write_log(h, "DDGET32BITDRIVERNAME");
    r = display_escape(&t, 3075, pc, po);
    ((char *)out)[259] = ((char *)out)[323] = 0;
    const char *name = (const char *)out, *entry = (const char *)out + 260;
    u32 context = out[(260 + 64) / 4];
    say("W16TEST: DDGET32BITDRIVERNAME ");
    hex(r);
    say(" ");
    say(name);
    say(" ");
    say(entry);
    say(" context ");
    hex(context);
    say("\r\n");
    if (!m && ((short)r <= 0 || !name[0]))
        return 0;
    if ((u16)r && name[0]) {
        write_log(h, "LoadLibrary for the HAL");
        HMODULE d = LoadLibraryA(name);
        if (!d) {                   /* DDRAW.DLL looks in the system folder too */
            char path[300];
            UINT n = GetSystemDirectoryA(path, 260);
            if (n && n < 260) {
                path[n++] = '\\';
                for (int i = 0; name[i] && n < sizeof path - 1; i++)
                    path[n++] = name[i];
                path[n] = 0;
                d = LoadLibraryA(path);
            }
        }
        typedef u32 (WINAPI *init32)(u32);
        init32 fn = d ? (init32)GetProcAddress(d, entry) : 0;
        DWORD error = fn ? 0 : GetLastError();
        if (!fn) {
            say(d ? "W16TEST: HAL GetProcAddress error " : "W16TEST: HAL LoadLibrary error ");
            hex(error);
            say("\r\n");
            if (!m)
                return 0;
        } else {
            write_log(h, "DriverInit");
        }
        say("W16TEST: DriverInit ");
        hex((u32)fn);
        if (fn) {
            say(" returned ");
            hex(fn(context));
        }
        say("\r\n");
    }
    u16 dh = W16_LoadModule("W16DDHAL");
    static u32 fns[4];
    fns[0] = 16;
    for (int i = 1; i <= 3; i++)
        fns[i] = dh ? W16_GetProcAddress(dh, (const char *)(u32)i) : 0;
    if (!m && !fns[1])
        return 0;
    cmd[0] = 12; cmd[1] = W16_MapLS(fns, sizeof fns);   /* DDNEWCALLBACKFNS */
    write_log(h, "DDNEWCALLBACKFNS");
    r = display_escape(&t, 3075, pc, po);
    say("W16TEST: DDNEWCALLBACKFNS ");
    hex(r);
    say("\r\n");
    if (!m && (short)r <= 0)
        return 0;
    u32 *hi = W16_DDHalInfo ? W16_DDHalInfo() : 0;
    u32 before = hi ? hi[0] : 0;
    out[0] = 0;
    cmd[0] = 10; cmd[1] = 0;                      /* DDCREATEDRIVEROBJECT */
    write_log(h, "DDCREATEDRIVEROBJECT");
    r = display_escape(&t, 3075, pc, po);
    say("W16TEST: DDCREATEDRIVEROBJECT ");
    hex(r);
    say(" hInstance ");
    hex(out[0]);
    say("\r\n");
    hi = W16_DDHalInfo ? W16_DDHalInfo() : 0;
    if (!hi || hi[0] == before) {
        say("W16TEST: no DDHAL_SetInfo call\r\n");
        return 0;
    }
    const u32 *info = hi + 2;                     /* after calls and reset */
    static const char *const names[] = { "size", "ddcb", "surfcb", "palcb", "fpPrimary", "vmi flags",
                                         "width", "height", "pitch" };
    for (int i = 0; i < 9; i++) {
        say(i ? ", " : "W16TEST: DDHALINFO ");
        say(names[i]);
        say(" ");
        hex(info[i]);
    }
    say("\r\nW16TEST: heaps ");
    hex(info[(16 + 72) / 4]);
    say(", caps ");
    hex(info[(96 + 4) / 4]);
    say(" ");
    hex(info[(96 + 8) / 4]);
    say(", ckey ");
    hex(info[(96 + 12) / 4]);
    say(", fx ");
    hex(info[(96 + 16) / 4]);
    say(", vidmem ");
    hex(info[(96 + 60) / 4]);
    say(", modes ");
    hex(info[428 / 4]);
    say(", mode index ");
    hex(info[420 / 4]);
    say(", flags ");
    hex(info[436 / 4]);
    say(", GetDriverInfo ");
    hex(info[416 / 4]);
    say("\r\n");
    const u32 *cb = (const u32 *)info[1], *sc = (const u32 *)info[2];
    say("W16TEST: DD callbacks");
    for (int i = 0; cb && i < (int)(cb[0] / 4); i++) {
        say(" ");
        hex(cb[i]);
    }
    say("\r\nW16TEST: surface callbacks");
    for (int i = 0; sc && i < (int)(sc[0] / 4); i++) {
        say(" ");
        hex(sc[i]);
    }
    say("\r\n");
    const u32 *mi = (const u32 *)info[432 / 4];
    for (u32 i = 0; mi && i < info[428 / 4]; i++, mi += 9) {
        say("W16TEST: mode ");
        hex(mi[0]);
        say(" ");
        hex(mi[1]);
        say(" pitch ");
        hex(mi[2]);
        say(" bpp ");
        hex(mi[3]);
        say(" flags/refresh ");
        hex(mi[4]);
        say(" masks ");
        hex(mi[5]);
        say(" ");
        hex(mi[6]);
        say(" ");
        hex(mi[7]);
        say("\r\n");
    }
    const u32 *vm = (const u32 *)info[(16 + 76) / 4];
    for (u32 i = 0; vm && i < info[(16 + 72) / 4]; i++, vm += 6) {
        say("W16TEST: heap ");
        for (int k = 0; k < 6; k++) {
            hex(vm[k]);
            say(" ");
        }
        say("\r\n");
    }
    return (short)r > 0;
}

/* ------------------------------------------------- flat thunk pieces */

/* the 32-bit half's thunk data, as the thunk compiler lays it out; the
 * QT_Thunk and FT_Prolog stubs go in the space after it */
static struct {
    char magic[4];
    u32 checksum;
    u32 *table;
    char late[4];
    u32 flags, r1, r2, off_qt, off_ft;
    unsigned char qt[32], ft[16];
} td32 = { "LS01", 0x13572468, 0, "", 0, 0, 0, 36, 68, { 0 }, { 0 } };

void *qt_stub, *ft_stub, *ft_thunk, *ft_exit4, *smap8, *sunmap8;
u32 mapped_at;
static mapsl_fn mapsl;
void check_mapped(u32 p);
void check_mapped(u32 p) { mapped_at = (u32)mapsl(p); }

/* WORD Sub(a, b) through the QT_Thunk stub: target 0 in [EBP-4], the
 * 16-bit arguments below the 40h bytes the thunk keeps */
u32 WINAPI qt_sub(u32 a, u32 b);
__asm__(".globl _qt_sub@8\n"
        "_qt_sub@8:\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    subl $0x40, %esp\n"
        "    movl $0, -4(%ebp)\n"
        "    pushw 8(%ebp)\n"
        "    pushw 12(%ebp)\n"
        "    call *_qt_stub\n"
        "    movzwl %ax, %eax\n"
        "    leave\n"
        "    ret $8\n");

/* the same with QT_Thunk called directly and a meaningless EBP below the
 * stack, as a display driver's DLL does: the arguments still arrive */
void *qt_direct;
u32 qt_target;
u32 qt_low_ebp(void);
__asm__(".globl _qt_low_ebp\n"
        "_qt_low_ebp:\n"
        "    pushl %ebp\n"
        "    pushl %ebx\n"
        "    movl %esp, %ebx\n"
        "    pushl $0x4444aaaa\n"
        "    pushw $50\n"
        "    pushw $8\n"
        "    movl _qt_target, %edx\n"
        "    leal -0x200(%esp), %ebp\n"
        "    call *_qt_direct\n"
        "    movzwl %ax, %eax\n"
        "    cmpl $0x4444aaaa, (%esp)\n"
        "    je 1f\n"
        "    orl $0x80000000, %eax\n"
        "1:  movl %ebx, %esp\n"
        "    popl %ebx\n"
        "    popl %ebp\n"
        "    ret\n");

/* Sub pops four bytes. A saved DWORD below the thunk scratch area
 * must be at ESP afterwards, even though we passed eight bytes in all. */
u32 qt_saved(void);
__asm__(".globl _qt_saved\n"
        "_qt_saved:\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    subl $0x40, %esp\n"
        "    movl $0, -4(%ebp)\n"
        "    pushl $0x4444aaaa\n"
        "    pushw $50\n"
        "    pushw $8\n"
        "    call *_qt_stub\n"
        "    movl (%esp), %eax\n"
        "    leave\n"
        "    ret\n");

/* The caller's registers in its frame and its flat DS, for t_frame: ESI
 * xor EDI, less the DWORD that t_frame puts on our stack */
u32 qt_frame(void);
__asm__(".globl _qt_frame\n"
        "_qt_frame:\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    pushl %ebx\n"
        "    pushl %esi\n"
        "    pushl %edi\n"
        "    pushl $0\n"
        "    movl %esp, %ebx\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    subl $0x40, %esp\n"
        "    movl $0x11112222, %esi\n"
        "    movl $0x33334444, %edi\n"
        "    movl _qt_target, %edx\n"
        "    call *_qt_direct\n"
        "    leave\n"
        "    subl (%esp), %eax\n"
        "    addl $4, %esp\n"
        "    popl %edi\n"
        "    popl %esi\n"
        "    popl %ebx\n"
        "    popl %ebp\n"
        "    ret\n");

/* Repeat the call with a Win16 data selector in ES. Return the selector
 * we got back in the high word, restoring our own ES before C resumes. */
u32 WINAPI qt_sub_es(u32 sel);
__asm__(".globl _qt_sub_es@4\n"
        "_qt_sub_es@4:\n"
        "    push %es\n"
        "    movw 8(%esp), %es\n"
        "    pushl $9\n"
        "    pushl $52\n"
        "    call _qt_sub@8\n"
        "    movw %es, %dx\n"
        "    pop %es\n"
        "    shll $16, %edx\n"
        "    orl %edx, %eax\n"
        "    ret $4\n");

/* StrLen("abc") through FT_Prolog / FT_Thunk / FT_Exit4: the string is in
 * the argument bytes and bit 0 of the map turns the pointer to it into a
 * 16:16 one; the 16-bit routine's change to it comes back. Returns the
 * routine's result, and the first character in bits 16-23. */
u32 WINAPI ft_strlen(u32 unused);
__asm__(".globl _ft_strlen@4\n"
        "_ft_strlen@4:\n"
        "    movl $0x401, %ecx\n"           /* target 1, one dword */
        "    call *_ft_stub\n"
        "    pushl $0\n"
        "    pushl $0\n"
        "    pushl $0x00636261\n"
        "    pushl %esp\n"
        "    movl $1, -20(%ebp)\n"
        "    call *_ft_thunk\n"
        "    movzwl %ax, %ebx\n"
        "    movzbl -76(%ebp), %ecx\n"
        "    shll $16, %ecx\n"
        "    orl %ecx, %ebx\n"
        "    jmp *_ft_exit4\n");

/* SMapLS_IP_EBP_8 and SUnMapLS_IP_EBP_8 on our own argument: the 16:16
 * alias (check_mapped looks at it) back, 0 if the slot was not cleared */
u32 WINAPI smap_arg(void *p);
__asm__(".globl _smap_arg@4\n"
        "_smap_arg@4:\n"
        "    pushl %ebp\n"
        "    movl %esp, %ebp\n"
        "    pushl %ebx\n"
        "    call *_smap8\n"
        "    movl 8(%ebp), %ebx\n"
        "    pushl %ebx\n"
        "    call _check_mapped\n"
        "    addl $4, %esp\n"
        "    call *_sunmap8\n"
        "    movl %ebx, %eax\n"
        "    cmpl $0, 8(%ebp)\n"
        "    je 1f\n"
        "    xorl %eax, %eax\n"
        "1:  popl %ebx\n"
        "    popl %ebp\n"
        "    ret $4\n");

/* a 16 -> 32 flat thunk: our half of THK_SLDATA16. The target table
 * sits right before the name of the 16-bit thunk data, as the thunk
 * compiler lays them out; target 1 stays unconnected. */
u32 sl_sub(void);
__asm__(".globl _sl_sub\n"                 /* WORD Sub(a, b): 5Ah:(a - b) */
        "_sl_sub:\n"
        "    movzwl 0x18(%ebx), %eax\n"
        "    subw 0x16(%ebx), %ax\n"
        "    movl $0x5A, %edx\n"
        "    movb $4, %cl\n"
        "    movl %ebp, %esp\n"
        "    ret\n");
static struct {
    u32 targets[2];
    char name[16];
} sltab = { { (u32)sl_sub, 0 }, "THK_SLDATA16" };
static struct {
    char magic[4];
    u32 checksum, r1, conn;
    char late[4];
    u32 flags, r2, r3;
    int off;
} sl32 = { "SL01", 0x2468ACE0, 0, 0, "LB01", 0, 0, 0, -8 };

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void put_file(const char *name, const char *text)
{
    HANDLE f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) {
        WriteFile(f, text, (DWORD)len(text), &w, NULL);
        CloseHandle(f);
    }
}

static int file_text(const char *name, const char *expected)
{
    char b[32];
    DWORD n;
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    int ok = ReadFile(h, b, sizeof b - 1, &n, NULL) && n == (DWORD)len(expected);
    CloseHandle(h);
    if (!ok)
        return 0;
    b[n] = 0;
    return same(b, expected);
}

/* a line continued with a backslash, a comment, "" in a quoted string,
 * a disk id the caller sets */
#define SX_BLOCK "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX"
static const char sx_inf[] =
    "[Version]\r\nSignature=\"$CHICAGO$\"\r\n\r\n"
    "[Install]\r\nCopyFiles=Files\r\nAddReg=Reg\r\nUpdateInis=Inis   ; comment\r\n\r\n"
    "[Move]\r\nRenFiles=Names\r\n\r\n"
    "[Names]\r\nNEW.DAT,OLD.DAT\r\n\r\n"
    "[MaskDest]\r\nRenFiles=WildDest\r\n[WildDest]\r\nNE?.DAT,OLD.DAT\r\n"
    "[MaskSrc]\r\nRenFiles=WildSrc\r\n[WildSrc]\r\nNEW.DAT,O*.DAT\r\n"
    "[MaskDel]\r\nDelFiles=WildDel\r\n[WildDel]\r\nNE?.DAT\r\n"
    "[MaskCopy]\r\nCopyFiles=WildCopy\r\n[WildCopy]\r\nNE?.DAT,W16SX.INF,,4\r\n"
    "[MaskInput]\r\nCopyFiles=WildIn\r\n[WildIn]\r\nNEW.DAT,W16S?.INF,,4\r\n"
    "[LongRen]\r\nRenFiles=TooLongR\r\n[TooLongR]\r\n%Long%,OLD.DAT\r\n"
    "[LongDel]\r\nDelFiles=TooLongD\r\n[TooLongD]\r\n%Long%\r\n"
    "[LongCopy]\r\nCopyFiles=TooLongC\r\n[TooLongC]\r\n%Long%,W16SX.INF,,4\r\n"
    "[DestinationDirs]\r\nFiles=40000,W16SX\r\nNames=40000,W16SX\r\n"
    "TooLongR=40000,W16SX\r\nTooLongD=40000,W16SX\r\nTooLongC=40000,W16SX\r\n"
    "WildDel=40000,W16SX\r\nWildCopy=40000,W16SX\r\nWildIn=40000,W16SX\r\n"
    "WildDest=40000,W16SX\r\nWildSrc=40000,W16SX\r\n\r\n"
    "[Files]\r\nW16SX.OUT,W16SX.INF,,0\r\n\r\n"
    "[Reg]\r\nHKLM,Software\\win98rw\\W16TEST, \\\r\n  Name,,\"%Greeting% %40000%\"\r\n"
    "HKLM,Software\\win98rw\\W16TEST,Bin,1,12,34\r\n\r\n"
    "[Inis]\r\n%40000%\\W16SX.INI,Sect,,\"Key=%Greeting%\"\r\n\r\n"
    "[Strings]\r\nGreeting=\"hello, \"\"you\"\"\"\r\n"
    "Long=" SX_BLOCK SX_BLOCK SX_BLOCK SX_BLOCK "XXXXXXXXXXXX\r\n";
#undef SX_BLOCK

static u16 hiw(u32 v) { return (u16)(v >> 16); }

/* The call result is DX:AX. Check the full EAX separately, as seen by
 * a 386 Win16 caller (docs/cleanroom/win16-thunks.md, section 7.6). */
static void generic_thunks(u16 kern, proc_fn proc, call_fn call, mapls_fn map)
{
    static const char dll[] = "KERNEL32.DLL", name[] = "QT_Thunk", missing[] = "NonexistentW98RWProcedure";
    const struct w16regs seed = { .eax = 0xA55A1234, .edx = 0x5AA54321 };
    struct w16regs regs = seed;
    u32 load = proc(kern, (const char *)513), free32 = proc(kern, (const char *)514);
    u32 lookup = proc(kern, (const char *)515), pointer = proc(kern, (const char *)516);
    u32 d = map(dll, sizeof dll), p = map(name, sizeof name), bad = map(missing, sizeof missing);
    if (!load || !free32 || !lookup || !pointer || !d || !p || !bad)
        fail(100, "generic thunk imports or strings", 0);
    u16 lib[] = { hiw(d), (u16)d, 0, 0, 0, 0 };
    u32 h = call(load, lib, 6, &regs);
    if (!h || h != (u32)GetModuleHandleA(dll) || regs.eax != h)
        fail(101, "LoadLibraryEx32W EAX and DX:AX", regs.eax);
    u16 fn[] = { hiw(h), (u16)h, hiw(p), (u16)p };
    regs = seed;
    u32 entry = call(lookup, fn, 4, &regs);
    if (!entry || entry != (u32)GetProcAddress((HMODULE)h, name) || regs.eax != entry)
        fail(102, "GetProcAddress32W EAX and DX:AX", regs.eax);
    fn[2] = hiw(bad);
    fn[3] = (u16)bad;
    regs = seed;
    if (call(lookup, fn, 4, &regs) || regs.eax)
        fail(103, "GetProcAddress32W missing name", regs.eax);
    u16 ptr[] = { hiw(d), (u16)d, 1 };
    regs = seed;
    if (call(pointer, ptr, 3, &regs) != (u32)dll || hiw(regs.eax) != hiw(seed.eax))
        fail(104, "GetVDMPointer32W DX:AX and upper EAX", regs.eax);
    regs = seed;
    call(free32, fn, 2, &regs);
    if (regs.eax != 1)
        fail(105, "FreeLibrary32W EAX", regs.eax);
}

/* Win16 GlobalFlags only counts locks on discardable blocks. Exercise
 * both a replacement selector run and a flag-only GlobalReAlloc. */
static void global_flags(u16 kern, proc_fn proc, call_fn call)
{
    u32 alloc = proc(kern, (const char *)15), resize = proc(kern, (const char *)16);
    u32 release = proc(kern, (const char *)17), lock = proc(kern, (const char *)18);
    u32 unlock = proc(kern, (const char *)19), size = proc(kern, (const char *)20);
    u32 flags = proc(kern, (const char *)22);
    u32 wire = proc(kern, (const char *)111), unwire = proc(kern, (const char *)112);
    u16 a[] = { 0x102, 0, 36 };
    u16 h = (u16)call(alloc, a, 3, 0);
    u32 f = call(flags, &h, 1, 0);
    if (!h || f != 0x100)
        fail(86, "discardable GlobalAlloc", f);
    u32 p = call(lock, &h, 1, 0);
    if (!p || call(lock, &h, 1, 0) != p || call(flags, &h, 1, 0) != 0x102)
        fail(87, "two GlobalLock calls", p);
    if (call(unlock, &h, 1, 0) != 1 || call(flags, &h, 1, 0) != 0x101)
        fail(88, "first GlobalUnlock", h);
    u16 grow[] = { h, 1, 1, 2 };
    h = (u16)call(resize, grow, 4, 0);
    if (!h || call(flags, &h, 1, 0) != 0x101 || call(unlock, &h, 1, 0) ||
        call(unlock, &h, 1, 0) || call(flags, &h, 1, 0) != 0x100)
        fail(89, "lock count across GlobalReAlloc", h);
    u16 modify[] = { h, 0, 99, 0x80 };
    if (call(resize, modify, 4, 0) != h || call(size, &h, 1, 0) != 65568 ||
        !call(lock, &h, 1, 0) || call(flags, &h, 1, 0) || call(unlock, &h, 1, 0))
        fail(90, "GMEM_MODIFY size and flags", h);
    p = call(wire, &h, 1, 0);
    if (!p || call(wire, &h, 1, 0) != p || call(flags, &h, 1, 0) != 2 ||
        call(unwire, &h, 1, 0) || call(flags, &h, 1, 0) != 1 ||
        call(unwire, &h, 1, 0) != 0xFFFF || call(flags, &h, 1, 0))
        fail(91, "GlobalWire count and GlobalUnWire", h);
    modify[2] = 0;
    modify[3] = 0x180;
    if (call(resize, modify, 4, 0) != h || call(flags, &h, 1, 0) != 0x100)
        fail(92, "GMEM_MODIFY discardable", h);
    for (int i = 0; i < 255; i++)
        call(lock, &h, 1, 0);
    if (call(flags, &h, 1, 0) != 0x1FF || !call(lock, &h, 1, 0) ||
        call(flags, &h, 1, 0) != 0x100 || call(release, &h, 1, 0))
        fail(93, "GlobalLock byte count", h);
    a[2] = 0;
    h = (u16)call(alloc, a, 3, 0);
    if (!h || call(lock, &h, 1, 0) || call(flags, &h, 1, 0) != 0x4100 || call(release, &h, 1, 0))
        fail(94, "empty discardable block", h);
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA(), *load = 0;
    int trace = 0, enable = 0, ddesc = 0, pixels = 0;
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'v')
            trace = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'e')
            enable = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'i')
            enable = 2;             /* InquireInfo only */
        else if (p[0] == '/' && (p[1] | 0x20) == 'n')
            enable = 3;             /* enable, but do not draw */
        else if (p[0] == '/' && (p[1] | 0x20) == 'p')
            pixels = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'd')
            ddesc = 1;              /* then the DirectDraw escapes */
        else if (p[0] == '/' && (p[1] | 0x20) == 'f') {
            const char *q = p + 2;
            int n = 0;
            while (*q == ' ')
                q++;
            while (*q && *q != ' ' && n < (int)sizeof logpath - 1)
                logpath[n++] = *q++;
            logpath[n] = 0;
        } else if (p[0] == '/' && (p[1] | 0x20) == 'l') {
            load = p + 2;
            while (*load == ' ')
                load++;
        }
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        fail(1, "W16HOST.DLL not loaded", 0);
    init_fn W16_Init = (init_fn)GetProcAddress(h, "W16_Init");
    load_fn W16_LoadModule = (load_fn)GetProcAddress(h, "W16_LoadModule");
    proc_fn W16_GetProcAddress = (proc_fn)GetProcAddress(h, "W16_GetProcAddress");
    call_fn W16_CallProc = (call_fn)GetProcAddress(h, "W16_CallProc");
    mapsl_fn W16_MapSL = (mapsl_fn)GetProcAddress(h, "W16_MapSL");
    if (!W16_Init || !W16_LoadModule || !W16_GetProcAddress || !W16_CallProc || !W16_MapSL)
        fail(2, "W16HOST.DLL exports", 0);
    if (W16_Init(trace))
        fail(3, "W16_Init", 0);

    if (ddesc && !load) {
        write_log(h, "GetDC");
        HDC dc = GetDC(NULL);
        if (!dc)
            fail(75, "GetDC", 0);
        write_log(h, "QUERYESCSUPPORT(DCICOMMAND)");
        int ok = dd_escapes(h, 0, 0);
        ReleaseDC(NULL, dc);
        say(ok ? "W16TEST: GDI driver object: PASS\r\n" : "W16TEST: GDI driver object: FAIL\r\n");
        write_log(h, NULL);
        ExitProcess(ok ? 0 : 1);
    }

    if (load) {
        char path[128];
        int n = 0;
        while (load[n] && load[n] != ' ' && n < 127) {
            path[n] = load[n];
            n++;
        }
        path[n] = 0;
        write_log(h, "LoadModule");
        u16 m = W16_LoadModule(path);
        say("W16TEST: ");
        say(path);
        say(m ? " loaded, handle " : " not loaded ");
        hex(m);
        say("\r\n");
        if (m && enable) {
            /* Match GDI's primary display call, including all three NULLs. */
            mapls_fn W16_MapLS = (mapls_fn)GetProcAddress(h, "W16_MapLS");
            static unsigned char info[256];
            u32 pi = W16_MapLS(info, sizeof info);
            u16 a[9] = { (u16)(pi >> 16), (u16)pi, 1 };
            write_log(h, "Enable(InquireInfo)");
            u32 r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), a, 9, 0);
            const short *gi = (const short *)info;
            say("W16TEST: Enable(InquireInfo) returned ");
            hex(r);
            say(", version ");
            hex((u16)gi[0]);
            say(", size ");
            hex((u16)gi[4]);
            say("x");
            hex((u16)gi[5]);
            say(", bpp ");
            hex((u16)gi[6]);
            say(", PDEVICE size ");
            hex((u16)gi[13]);
            say("\r\n");
            /* then Enable(lpDevice, EnableDevice, ...) into a PDEVICE */
            static unsigned char pdev[8192];
            if (enable != 2 && (u16)gi[13] && (u16)gi[13] <= sizeof pdev) {
                u32 pd = W16_MapLS(pdev, sizeof pdev);
                u16 b[9] = { (u16)(pd >> 16), (u16)pd, 0 };
                write_log(h, "Enable(EnableDevice)");
                r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), b, 9, 0);
                const u16 *de = (const u16 *)pdev;
                say("W16TEST: Enable(EnableDevice) returned ");
                hex(r);
                say(", type ");
                hex(de[0]);
                say(", ");
                hex(de[1]);
                say("x");
                hex(de[2]);
                say(", pitch ");
                hex(de[3]);
                say(", bpp ");
                hex(((const unsigned char *)pdev)[9]);
                say("\r\n");
                if ((u16)r && enable == 1) {
                    write_log(h, "drawing");
                    /* draw through the driver: a red brush, PATCOPY, then
                     * a screen to screen copy */
                    static unsigned char lb[12] = { 0, 0, 0xFF, 0, 0, 0 }, pb[1024];
                    static short dm[16] = { 13 };
                    u32 pl = W16_MapLS(lb, sizeof lb), pp = W16_MapLS(pb, sizeof pb), pm = W16_MapLS(dm, sizeof dm);
                    u16 ro[9] = { (u16)(pd >> 16), (u16)pd, 2, (u16)(pl >> 16), (u16)pl, (u16)(pp >> 16), (u16)pp, 0, 0 };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)10), ro, 9, 0);
                    say("W16TEST: RealizeObject returned ");
                    hex(r);
                    u16 bb[16] = { (u16)(pd >> 16), (u16)pd, 40, 40, 0, 0, 0, 0, 200, 120,
                                   0x00F0, 0x0021, (u16)(pp >> 16), (u16)pp, (u16)(pm >> 16), (u16)pm };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)1), bb, 16, 0);
                    say(", BitBlt(PATCOPY) ");
                    hex(r);
                    u16 cc[16] = { (u16)(pd >> 16), (u16)pd, 300, 200, (u16)(pd >> 16), (u16)pd, 40, 40, 200, 120,
                                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)1), cc, 16, 0);
                    say(", BitBlt(SRCCOPY) ");
                    hex(r);
                    say("\r\n");
                    if (pixels && check_rectangles(de, pd, W16_MapSL, W16_CallProc, 1)) {
                        write_log(h, "SRCCOPY from CPU fill");
                        u32 copy = W16_CallProc(W16_GetProcAddress(m, (const char *)1), cc, 16, 0);
                        say("W16TEST: SRCCOPY from CPU fill returned ");
                        hex(copy);
                        say("\r\n");
                        check_rectangles(de, pd, W16_MapSL, W16_CallProc, 0);
                    }
                }
                if ((u16)r && ddesc) {
                    write_log(h, "QUERYESCSUPPORT(DCICOMMAND)");
                    dd_escapes(h, m, pd);
                }
            }
        }
        write_log(h, NULL);
        ExitProcess(m ? 0 : 1);
    }

    /* A failed name lookup logs even without /V. A later process
     * appends through the same W16HOST pointer. */
    HANDLE (WINAPI *shared)(void) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SharedHeap");
    if (shared) {
        getlog_fn getlog = (getlog_fn)GetProcAddress(h, "W16_GetLog");
        u32 len = 0;
        W16_LoadModule("W16MISS.DRV");
        const char *buf = getlog ? getlog(&len) : NULL;
        if (!buf || !len || !HeapValidate(shared(), 0, buf))
            fail(78, "W16HOST log on the shared heap", len);
    }

    /* Give the driver a private Windows directory. Its static import
     * W16DLG is in SYSTEM and absent from the driver's directory. */
    char windir[MAX_PATH], root[MAX_PATH];
    DWORD old = GetEnvironmentVariableA("WINDIR", windir, sizeof windir);
    DWORD nroot = GetFullPathNameA("W16IMP", sizeof root, root, NULL);
    made_import_dir = CreateDirectoryA("W16IMP", NULL);
    if (!made_import_dir || old >= sizeof windir || !nroot || nroot >= sizeof root ||
        !CreateDirectoryA("W16IMP\\SYSTEM", NULL) ||
        !CopyFileA("W16TEST.DRV", "W16IMP\\W16TEST.DRV", TRUE) ||
        !CopyFileA("W16DLG.DLL", "W16IMP\\SYSTEM\\W16DLG.DLL", TRUE) ||
        !SetEnvironmentVariableA("WINDIR", root))
        fail(81, "prepare Win16 system import", GetLastError());
    u16 m = W16_LoadModule("W16IMP\\W16TEST.DRV");
    SetEnvironmentVariableA("WINDIR", old ? windir : NULL);
    if (!m)
        fail(4, "W16TEST.DRV not loaded", 0);
    if (!W16_LoadModule("W16DLG"))
        fail(82, "static Win16 import from system directory", 0);
    u32 test1 = W16_GetProcAddress(m, "TEST1");
    if (!test1 || test1 != W16_GetProcAddress(m, (const char *)1))
        fail(5, "GetProcAddress by name and ordinal", test1);
    /* NE segments of 30, 31 and 65535 bytes. Check the actual descriptor
     * as well as GlobalSize, including the high word at the 64 KiB edge. */
    {
        static const u32 sizes[] = { 32, 64, 65568 };
        u16 kern = W16_LoadModule("KERNEL");
        u32 gsize = W16_GetProcAddress(kern, (const char *)20);
        u32 getlimit = W16_GetProcAddress(kern, (const char *)188);
        for (unsigned i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
            u16 sel = W16_GetProcAddress(m, (const char *)(14 + i)) >> 16;
            u32 limit = W16_CallProc(getlimit, &sel, 1, 0);
            if (limit != sizes[i] - 1)
                fail(79, "NE segment limit", limit);
            u32 size = W16_CallProc(gsize, &sel, 1, 0);
            if (size != sizes[i])
                fail(80, "NE segment GlobalSize", size);
        }
    }
    u16 a1[3] = { 5, 0x0001, 0x0FFF };      /* Test1(5, 0x00010FFF) */
    u32 r = W16_CallProc(test1, a1, 3, 0);
    if (r != 0x00011004)
        fail(6, "Pascal arguments", r);
    r = W16_CallProc(W16_GetProcAddress(m, "GETINIT"), 0, 0, 0);
    if ((r & 0xFFFF) != 0x1234)
        fail(7, "LibMain and the patched prologue", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)3), 0, 0, 0);
    if ((r & 0xFFFF) != 1)
        fail(8, "KERNEL imports", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)13), 0, 0, 0);
    if ((r & 0xFFFF) != 0x5F03)
        fail(72, "Win16 import and internal pointer in USE32 code", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)17), 0, 0, 0);
    if ((r & 0xFFFF) < 0x200 || (r & 0xFFFF) > 0x280)
        fail(114, "BIOS data at 0:413h from USE32 code of a 16-bit module", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)4), 0, 0, 0);
    if (r != 0xA0000)
        fail(9, "__A000H", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), 0, 0, 0);
    const char *s = W16_MapSL(r), *want = "hello from 16 bits";
    for (int i = 0; !s || want[i] || s[i]; i++)
        if (!s || s[i] != want[i])
            fail(10, "internal selector fixup", r);
    u16 a6[1] = { 77 };
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)6), a6, 1, 0);
    if ((r & 0xFFFF) != 77)
        fail(11, "GetPrivateProfileInt", r);
    /* the VDD's protected mode API, as display drivers call it: INT 2Fh
     * AX=1684h BX=0Ah, then VDD_GET_DISPLAY_CONFIG (85h) into ES:DI */
    u32 es = 0, di = 0;
    __asm__ volatile("push %%es\n int $0x2f\n movw %%es, %w0\n pop %%es"
                     : "=r"(es), "=D"(di) : "a"(0x1684), "b"(0x0A), "D"(0) : "memory", "cc");
    es &= 0xFFFF;
    if (!es)
        fail(12, "no VDD protected mode entry", 0);
    struct w16regs rg = { 0x85, 1, 50, 0, 0, 0, 0, 0 };
    static u16 dinfo[25];
    mapls_fn W16_MapLS = (mapls_fn)GetProcAddress(h, "W16_MapLS");
    rg.es = (u16)(W16_MapLS(dinfo, sizeof dinfo) >> 16);
    W16_CallProc((es << 16) | (di & 0xFFFF), 0, 0, &rg);
    /* DISPLAYINFO: size, flags, devnode (2 words), name (8), x, y, dpi, planes/bpp */
    if (dinfo[0] < 50 || dinfo[12] == 0 || dinfo[13] == 0 || (dinfo[15] >> 8) == 0)
        fail(13, "VDD_GET_DISPLAY_CONFIG", dinfo[12] | (u32)dinfo[13] << 16);
    /* the monitor (docs/cleanroom/vdd.md, "Monitor data"): with a node 85h
     * has its rates or says why not, and 8085h does not look at the
     * driver's RefreshRate, which QEMU's card without one has not */
    if (dinfo[22] | dinfo[23]) {
        if ((dinfo[1] & 0x40) || (!(dinfo[1] & 0x80) && (!dinfo[16] || dinfo[17] > dinfo[16])))
            fail(129, "VDD_GET_DISPLAY_CONFIG with a monitor", dinfo[1]);
        u16 was = dinfo[1];
        rg = (struct w16regs){ 0x8085, 1, 50, 0, 0, 0, 0, 0 };
        rg.es = (u16)(W16_MapLS(dinfo, sizeof dinfo) >> 16);
        W16_CallProc((es << 16) | (di & 0xFFFF), 0, 0, &rg);
        if (dinfo[0] != 50 || (dinfo[1] & 0x140) || dinfo[17] > dinfo[16] || (!(was & 0x280) && dinfo[1]))
            fail(129, "VDD_GET_DISPLAY_CONFIG2 flags", dinfo[1]);
        say("W16TEST: monitor data ");
        hex(dinfo[1]);
        say(", refresh and kHz ");
        hex(dinfo[17] | (u32)dinfo[16] << 16);
        hex(dinfo[18] | (u32)dinfo[19] << 16);
        say("\r\n");
    } else if (dinfo[1] != 0xC0 || dinfo[16] || dinfo[17]) {
        fail(129, "VDD_GET_DISPLAY_CONFIG without a monitor", dinfo[1]);
    }
    /* the built-in DIB engine on a 16x8 32 bpp bottom-up memory DIB:
     * CreateDIBPDevice, ColorInfo, RealizeObject (brush), Output
     * (rectangle), BitBlt (SRCCOPY within the surface) */
    u16 dib = W16_LoadModule("DIBENG");
    if (!dib)
        fail(14, "DIBENG not loaded", 0);
    /* InquireInfo replaces all 110 bytes, even on a prefilled GDIINFO.
     * The display driver will supply its own mode afterwards. */
    {
        static u16 gi[56];
        for (int i = 0; i < 56; i++)
            gi[i] = 0xA5A5;
        gi[6] = 16;
        u32 pi = W16_MapLS(gi, sizeof gi), pt = W16_MapLS("DISPLAY", 8);
        u16 inq[] = { (u16)(pi >> 16), (u16)pi, 1, (u16)(pt >> 16), (u16)pt, 0, 0, 0, 0 };
        r = W16_CallProc(W16_GetProcAddress(dib, (const char *)5), inq, 9, 0);
        if ((u16)r != 110)
            fail(74, "DIB_Enable InquireInfo size", r);
        for (int i = 0; i < 55; i++)
            if (gi[i] == 0xA5A5)
                fail(74, "DIB_Enable untouched word at offset", 2 * i);
        if (gi[0] != 0x400 || gi[1] != 1 || gi[4] != 640 || gi[5] != 480 ||
            gi[6] != 24 || gi[7] != 1 || gi[13] != 0x30)
            fail(74, "DIB_Enable initial mode", gi[6]);
        if (gi[23] != 102 || gi[37] != 1625 || gi[44] != 96 || gi[45] != 96 || gi[47] != 0x110)
            fail(74, "DIB_Enable mapping and caps", gi[47]);
        if (gi[54] || gi[55] != 0xA5A5)
            fail(74, "DIB_Enable end of GDIINFO", gi[54] | (u32)gi[55] << 16);
    }
    static u32 bmi[10] = { 40, 16, 8, 0x00200001, 0 };
    static u32 bits[16 * 8], phys;
    static unsigned char de[0x30], logbr[8] = { 0, 0, 0xFF, 0, 0, 0 }, pbr[512];
    static short rect[4] = { 2, 1, 6, 4 }, dm[24] = { 13 };   /* DRAWMODE with StretchBltMode */
    u32 pb = W16_MapLS(bmi, sizeof bmi), pd = W16_MapLS(de, sizeof de);
    u32 pbits = W16_MapLS(bits, sizeof bits);
    u16 c[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd >> 16), (u16)pd, (u16)(pbits >> 16), (u16)pbits, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c, 7, 0);
    if (r != 0x30 || de[0] != 0x50 || de[1] != 0x52)
        fail(15, "CreateDIBPDevice", r);
    /* the same bottom-up description with VRAM (8000h) is a screen: top
     * down, as BOXV9X's frame buffer on Windows 98 (win16-display.md) */
    {
        static unsigned char dev[0x30];
        u32 pv = W16_MapLS(dev, sizeof dev);
        u16 cv[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pv >> 16), (u16)pv, (u16)(pbits >> 16), (u16)pbits, 0x8000 };
        W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), cv, 7, 0);
        LONG dv = *(const LONG *)(dev + 14), dm = *(const LONG *)(de + 14);
        u32 ov = *(const u32 *)(dev + 22), om = *(const u32 *)(de + 22);
        if (dv != 64 || dm != -64 || ov != (u16)pbits || om != (u16)pbits + 7u * 64)
            fail(120, "CreateDIBPDevice: VRAM top-down, memory DIB bottom-up (deltas)", (u32)dv << 16 | (u16)dm);
    }
    /* DIB_SetPaletteExt takes red, green, blue, flags (as GDI hands a
     * driver's SetPalette its colours) and keeps them in the DIB's colour
     * table blue first, with NONSTATIC and MAPTOWHITE for R + 2G + B >= 508;
     * DIB_GetPaletteExt gives red first back with no flags (SE, DIBPROBE) */
    {
        static u32 bmi8[10 + 256] = { 40, 4, 4, 0x00080001, 0, 0, 0, 0, 256 };
        static unsigned char de8[0x30], bits8[16], in[12] = { 0x11, 0x22, 0x33, 0, 127, 127, 127, 4, 0, 126, 255, 1 };
        static unsigned char back[12];
        static const unsigned char want[12] = { 0x33, 0x22, 0x11, 0x80, 127, 127, 127, 0x81, 255, 126, 0, 0x80 };
        static const unsigned char want_back[12] = { 0x11, 0x22, 0x33, 0, 127, 127, 127, 0, 0, 126, 255, 0 };
        u32 p8 = W16_MapLS(bmi8, sizeof bmi8), d8 = W16_MapLS(de8, sizeof de8), b8 = W16_MapLS(bits8, sizeof bits8);
        u32 pin = W16_MapLS(in, sizeof in), pback = W16_MapLS(back, sizeof back);
        u16 c8[7] = { (u16)(p8 >> 16), (u16)p8, (u16)(d8 >> 16), (u16)d8, (u16)(b8 >> 16), (u16)b8, 0 };
        W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c8, 7, 0);
        u16 sp[6] = { 1, 3, (u16)(pin >> 16), (u16)pin, (u16)(d8 >> 16), (u16)d8 };
        W16_CallProc(W16_GetProcAddress(dib, (const char *)405), sp, 6, 0);
        const unsigned char *tab = (const unsigned char *)&bmi8[10 + 1];
        int bad = bmi8[10] != 0;
        for (int i = 0; i < 12; i++)
            bad |= tab[i] != want[i];
        if (bad)
            fail(117, "DIB_SetPaletteExt colour table (blue first, flags)", bmi8[11]);
        u16 gp[6] = { 1, 3, (u16)(pback >> 16), (u16)pback, (u16)(d8 >> 16), (u16)d8 };
        W16_CallProc(W16_GetProcAddress(dib, (const char *)406), gp, 6, 0);
        bad = 0;
        for (int i = 0; i < 12; i++)
            bad |= back[i] != want_back[i];
        if (bad)
            fail(117, "DIB_GetPaletteExt (red first, no flags)", *(u32 *)back);
    }
    u32 pp = W16_MapLS(&phys, 4);
    u16 ci[6] = { (u16)(pd >> 16), (u16)pd, 0, 0xFF, (u16)(pp >> 16), (u16)pp };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)2), ci, 6, 0);
    if ((r & 0xFFFFFF) != 0xFF || phys != 0xFF0000)
        fail(16, "DIB_ColorInfo", phys);
    u32 pl = W16_MapLS(logbr, sizeof logbr), pr = W16_MapLS(pbr, sizeof pbr);
    u16 ro[9] = { (u16)(pd >> 16), (u16)pd, 2, (u16)(pl >> 16), (u16)pl, (u16)(pr >> 16), (u16)pr, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)10), ro, 9, 0);
    if (!r)
        fail(17, "DIB_RealizeObject (brush)", r);
    u32 pt = W16_MapLS(rect, sizeof rect), pm = W16_MapLS(dm, sizeof dm);
    u16 o[14] = { (u16)(pd >> 16), (u16)pd, 6, 2, (u16)(pt >> 16), (u16)pt, 0, 0,
                  (u16)(pr >> 16), (u16)pr, (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)8), o, 14, 0);
#define PX(x, y) bits[(7 - (y)) * 16 + (x)]
    if ((r & 0xFFFF) != 1 || PX(2, 1) != 0xFF0000 || PX(5, 3) != 0xFF0000 ||
        PX(6, 3) || PX(5, 4) || PX(1, 1) || PX(2, 0))
        fail(18, "DIB_Output (rectangle)", PX(2, 1));
    u16 bb[16] = { (u16)(pd >> 16), (u16)pd, 10, 4, (u16)(pd >> 16), (u16)pd, 2, 1, 4, 3,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)1), bb, 16, 0);
    if (PX(10, 4) != 0xFF0000 || PX(13, 6) != 0xFF0000 || PX(14, 6) || PX(10, 7) || PX(9, 4))
        fail(19, "DIB_BitBlt (SRCCOPY)", PX(10, 4));
    /* DIB_ExtTextOut: "AB" in a two character font 4 pixels high (A 3
     * wide, B 2 wide) at (9, 0), clipped from x = 10 */
    static unsigned char fi[112];
    static short tdm[16] = { 13, 1, 0, 0, 0x3456, 0x0012 }, clip[4] = { 10, 0, 16, 8 };
    static char ab[2] = { 'A', 'B' };
    fi[22] = 4;                                 /* dfPixHeight */
    fi[29] = 'A';                               /* dfFirstChar, dfLastChar */
    fi[30] = 'B';
    fi[82] = 3; fi[84] = 100;                   /* A: width, glyph offset */
    fi[88] = 2; fi[90] = 104;                   /* B */
    fi[96] = 106;                               /* the entry after the last */
    fi[100] = 0xE0; fi[101] = 0xA0; fi[102] = 0xE0; fi[103] = 0xA0;
    fi[104] = 0xC0; fi[106] = 0xC0;
    u32 pf = W16_MapLS(fi, sizeof fi), ps = W16_MapLS(ab, 2), pc = W16_MapLS(clip, sizeof clip);
    u32 ptd = W16_MapLS(tdm, sizeof tdm);
    u16 et[20] = { (u16)(pd >> 16), (u16)pd, 9, 0, (u16)(pc >> 16), (u16)pc, (u16)(ps >> 16), (u16)ps, 2,
                   (u16)(pf >> 16), (u16)pf, (u16)(ptd >> 16), (u16)ptd, 0, 0, 0, 0, 0, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)14), et, 20, 0);
    if (r != 0x00040005 || PX(10, 0) != 0x123456 || PX(9, 0) || PX(10, 1) || PX(11, 1) != 0x123456 ||
        PX(12, 0) != 0x123456 || PX(12, 1) || PX(13, 2) != 0x123456 || PX(14, 0))
        fail(20, "DIB_ExtTextOut", r);
    /* DIB_StretchBlt on a second 16x8 32 bpp DIB: a 2x2 block made 4x4,
     * mirrored, then shrunk again with a clip rectangle */
    static u32 bits2[16 * 8], bits3[16 * 8];
    static unsigned char de2[0x30], de3[0x30];
#define P2(x, y) bits2[(7 - (y)) * 16 + (x)]
#define P3(x, y) bits3[(7 - (y)) * 16 + (x)]
    P2(0, 0) = 1; P2(1, 0) = 2; P2(0, 1) = 3; P2(1, 1) = 4;
    u32 pd2 = W16_MapLS(de2, sizeof de2), pd3 = W16_MapLS(de3, sizeof de3);
    u32 pbits2 = W16_MapLS(bits2, sizeof bits2), pbits3 = W16_MapLS(bits3, sizeof bits3);
    u16 c2[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd2 >> 16), (u16)pd2, (u16)(pbits2 >> 16), (u16)pbits2, 0 };
    u16 c3[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd3 >> 16), (u16)pd3, (u16)(pbits3 >> 16), (u16)pbits3, 0 };
    if (W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c2, 7, 0) != 0x30 ||
        W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c3, 7, 0) != 0x30)
        fail(21, "CreateDIBPDevice (second and third DIB)", 0);
    u32 stretchblt = W16_GetProcAddress(dib, (const char *)27);
    u16 sb[20] = { (u16)(pd2 >> 16), (u16)pd2, 4, 0, 4, 4, (u16)(pd2 >> 16), (u16)pd2, 0, 0, 2, 2,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(stretchblt, sb, 20, 0);
    if ((r & 0xFFFF) != 1 || P2(4, 0) != 1 || P2(5, 1) != 1 || P2(6, 0) != 2 || P2(7, 3) != 4 ||
        P2(4, 2) != 3 || P2(8, 0) || P2(4, 4))
        fail(22, "DIB_StretchBlt (2x)", P2(6, 0));
    u16 sm[20] = { (u16)(pd2 >> 16), (u16)pd2, 12, 0, (u16)-2, 1, (u16)(pd2 >> 16), (u16)pd2, 0, 0, 2, 1,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, 0, 0 };
    W16_CallProc(stretchblt, sm, 20, 0);
    static short sclip[4] = { 0, 4, 1, 8 };
    u32 psc = W16_MapLS(sclip, sizeof sclip);
    u16 ss[20] = { (u16)(pd2 >> 16), (u16)pd2, 0, 4, 2, 2, (u16)(pd2 >> 16), (u16)pd2, 4, 0, 4, 4,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, (u16)(psc >> 16), (u16)psc };
    W16_CallProc(stretchblt, ss, 20, 0);
    if (P2(10, 0) != 2 || P2(11, 0) != 1 || P2(12, 0) || P2(9, 0) ||
        P2(0, 4) != 1 || P2(0, 5) != 3 || P2(1, 4) || P2(1, 5))
        fail(23, "DIB_StretchBlt (mirrored, shrunk, clipped)", P2(10, 0) | P2(0, 5) << 8);
    /* DIB_StretchDIBits: a bottom-up 2x2 8 bpp DIB (red, blue) made 4x4 */
    static u32 bmi8[12] = { 40, 2, 2, 0x00080001, 0, 0, 0, 0, 2, 0, 0x00FF0000, 0x000000FF };
    static unsigned char dib8[8] = { 1, 0, 0, 0, 0, 1, 0, 0 };     /* bottom line first */
    u32 pi8 = W16_MapLS(bmi8, sizeof bmi8), pb8 = W16_MapLS(dib8, sizeof dib8);
    u16 sd[25] = { (u16)(pd2 >> 16), (u16)pd2, 0, 12, 4, 4, 4, 0, 0, 2, 2,
                   (u16)(pb8 >> 16), (u16)pb8, (u16)(pi8 >> 16), (u16)pi8, 0, 0, 0x00CC, 0x0020, 0, 0,
                   (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)28), sd, 25, 0);
    if ((r & 0xFFFF) != 1 || P2(12, 4) != 0xFF0000 || P2(13, 5) != 0xFF0000 || P2(14, 4) != 0xFF ||
        P2(12, 6) != 0xFF || P2(15, 7) != 0xFF0000 || P2(11, 4))
        fail(24, "DIB_StretchDIBits", P2(12, 4));
    /* the software cursor on the third DIB: an 8x2 monochrome shape with
     * its hot spot at (1, 1): white, black, screen, inverted pixels */
    for (int i = 0; i < 16 * 8; i++)
        bits3[i] = 0x112233;
    static unsigned char shape[12 + 8] = { 1, 0, 1, 0, 8, 0, 2, 0, 2, 0, 1, 1,
                                           0x0F, 0xFF, 0xFF, 0xFF,           /* AND */
                                           0xC4, 0x00, 0x80, 0x00 };         /* XOR */
    u32 psh = W16_MapLS(shape, sizeof shape);
    u16 sc[4] = { (u16)(psh >> 16), (u16)psh, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)102), sc, 4, 0);
    u16 mc[4] = { 5, 3, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)103), mc, 4, 0);
    if (P3(4, 2) != 0xFFFFFF || P3(5, 2) != 0xFFFFFF || P3(6, 2) || P3(7, 2) || P3(8, 2) != 0x112233 ||
        P3(9, 2) != 0xEEDDCC || P3(4, 3) != 0xEEDDCC || P3(5, 3) != 0x112233 || P3(0, 0) != 0x112233)
        fail(25, "DIB_SetCursorExt, DIB_MoveCursorExt", P3(4, 2));
    /* drawing over it takes it off and puts it back on the new pixels */
    u16 bc[16] = { (u16)(pd3 >> 16), (u16)pd3, 0, 0, 0, 0, 0, 0, 16, 8,
                   0x00F0, 0x0021, (u16)(pr >> 16), (u16)pr, (u16)(pm >> 16), (u16)pm };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)1), bc, 16, 0);
    if (P3(4, 2) != 0xFFFFFF || P3(8, 2) != 0xFF0000 || P3(9, 2) != 0x00FFFF || P3(0, 0) != 0xFF0000 ||
        P3(6, 2))
        fail(26, "cursor exclusion around BitBlt", P3(9, 2));
    u16 mc2[4] = { 12, 6, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)103), mc2, 4, 0);
    u16 ba[7] = { (u16)(pd3 >> 16), (u16)pd3, 10, 4, 14, 8, 0x0009 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)105), ba, 7, 0);
    u32 during = P3(11, 5);
    u16 ea[3] = { (u16)(pd3 >> 16), (u16)pd3, 0x0009 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)106), ea, 3, 0);
    if (P3(4, 2) != 0xFF0000 || P3(6, 2) != 0xFF0000 || during != 0xFF0000 || P3(11, 5) != 0xFFFFFF)
        fail(27, "DIB_BeginAccess/DIB_EndAccess (CURSOREXCLUDE)", during);
    u16 hc[4] = { 0, 0, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)102), hc, 4, 0);
    if (P3(11, 5) != 0xFF0000 || P3(12, 5) != 0xFF0000)
        fail(28, "DIB_SetCursorExt (hide)", P3(11, 5));
    /* a fourth 16x8 32 bpp DIB: DIB_ScanLR, DIB_GetCharWidth, DIB_StrBlt,
     * DIB_BitmapBits, DIB_DibBlt and DIB_DibBltExt */
    static u32 bits4[16 * 8];
    static unsigned char de4[0x30];
#define P4(x, y) bits4[(7 - (y)) * 16 + (x)]
    u32 pd4 = W16_MapLS(de4, sizeof de4), pbits4 = W16_MapLS(bits4, sizeof bits4);
    u16 c4[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd4 >> 16), (u16)pd4, (u16)(pbits4 >> 16), (u16)pbits4, 0 };
    if (W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c4, 7, 0) != 0x30)
        fail(47, "CreateDIBPDevice (fourth DIB)", 0);
    P4(5, 2) = 0x77;
    u32 scanlr = W16_GetProcAddress(dib, (const char *)12);
    u16 sl1[7] = { (u16)(pd4 >> 16), (u16)pd4, 0, 2, 0, 0x77, 1 };       /* right, to the colour */
    u16 sl2[7] = { (u16)(pd4 >> 16), (u16)pd4, 5, 2, 0, 0x77, 0 };       /* right, off the colour */
    u16 sl3[7] = { (u16)(pd4 >> 16), (u16)pd4, 15, 2, 0, 0x77, 3 };      /* left, to the colour */
    u16 sl4[7] = { (u16)(pd4 >> 16), (u16)pd4, 0, 3, 0, 0x77, 1 };       /* not there */
    u16 sl5[7] = { (u16)(pd4 >> 16), (u16)pd4, 20, 2, 0, 0x77, 1 };      /* off the surface */
    u32 s1 = W16_CallProc(scanlr, sl1, 7, 0) & 0xFFFF, s2 = W16_CallProc(scanlr, sl2, 7, 0) & 0xFFFF;
    u32 s3 = W16_CallProc(scanlr, sl3, 7, 0) & 0xFFFF, s4 = W16_CallProc(scanlr, sl4, 7, 0) & 0xFFFF;
    u32 s5 = W16_CallProc(scanlr, sl5, 7, 0) & 0xFFFF;
    if (s1 != 5 || s2 != 6 || s3 != 5 || s4 != 0xFFFF || s5 != 0x8000)
        fail(48, "DIB_ScanLR", s1 | s2 << 8 | s3 << 16 | s4 << 24);
    static u16 cw[3];
    u32 pcw = W16_MapLS(cw, sizeof cw);
    u16 gw[14] = { (u16)(pd4 >> 16), (u16)pd4, (u16)(pcw >> 16), (u16)pcw, 'A', 'C',
                   (u16)(pf >> 16), (u16)pf, (u16)(ptd >> 16), (u16)ptd, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)15), gw, 12, 0);
    if ((r & 0xFFFF) != 1 || cw[0] != 3 || cw[1] != 2 || cw[2] != 3)
        fail(49, "DIB_GetCharWidth", cw[0] | cw[1] << 8 | (u32)cw[2] << 16);
    u16 sb4[15] = { (u16)(pd4 >> 16), (u16)pd4, 0, 4, 0, 0, (u16)(ps >> 16), (u16)ps, 2,
                    (u16)(pf >> 16), (u16)pf, (u16)(ptd >> 16), (u16)ptd, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)11), sb4, 15, 0);
    if (r != 0x00040005 || P4(0, 4) != 0x123456 || P4(2, 4) != 0x123456 || P4(1, 5) || P4(4, 4) != 0x123456)
        fail(50, "DIB_StrBlt", r);
    static u32 raw[32];
    P4(3, 0) = 0xABCDEF;
    u32 praw = W16_MapLS(raw, sizeof raw), bitmapbits = W16_GetProcAddress(dib, (const char *)30);
    u16 bg[8] = { (u16)(pd4 >> 16), (u16)pd4, 0, 2, 0, 128, (u16)(praw >> 16), (u16)praw };
    r = W16_CallProc(bitmapbits, bg, 8, 0);
    raw[17] = 0x55;
    u16 bs[8] = { (u16)(pd4 >> 16), (u16)pd4, 0, 1, 0, 128, (u16)(praw >> 16), (u16)praw };
    u32 rs = W16_CallProc(bitmapbits, bs, 8, 0);
    if (r != 128 || rs != 128 || raw[3] != 0xABCDEF || raw[16 + 5] != P4(5, 1) || P4(1, 1) != 0x55)
        fail(51, "DIB_BitmapBits (get, set)", r | rs << 16);
    u16 db[13] = { (u16)(pd4 >> 16), (u16)pd4, 0, 0, 2, (u16)(pb8 >> 16), (u16)pb8,
                   (u16)(pi8 >> 16), (u16)pi8, (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)19), db, 13, 0);
    if ((r & 0xFFFF) != 2 || P4(0, 1) != 0xFF || P4(1, 1) != 0xFF0000 || P4(0, 0) != 0xFF0000 || P4(1, 0) != 0xFF)
        fail(52, "DIB_DibBlt (set)", P4(0, 1));
    static u32 bmi24[10] = { 40, 2, 2, 0x00180001 };
    static unsigned char dib24[16];
    u32 pi24 = W16_MapLS(bmi24, sizeof bmi24), pb24 = W16_MapLS(dib24, sizeof dib24);
    u16 dx[15] = { (u16)(pd4 >> 16), (u16)pd4, 1, 0, 2, (u16)(pb24 >> 16), (u16)pb24,
                   (u16)(pi24 >> 16), (u16)pi24, (u16)(pm >> 16), (u16)pm, 0, 0, (u16)(pd4 >> 16), (u16)pd4 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)401), dx, 15, 0);
    if ((r & 0xFFFF) != 2 || dib24[0] != 0xFF || dib24[2] || dib24[3] || dib24[5] != 0xFF ||
        dib24[8] || dib24[10] != 0xFF || dib24[11] != 0xFF)
        fail(53, "DIB_DibBltExt (get)", dib24[0] | dib24[5] << 8);
    /* the DirectDraw escapes (docs/cleanroom/ddhal.md) of W16TEST.DRV's
     * Control, its 32-bit HAL W16THAL.DLL and W16HOST's DDHAL_SetInfo */
    typedef u16 (WINAPI *modds_fn)(u16);
    modds_fn W16_ModuleDS = (modds_fn)GetProcAddress(h, "W16_ModuleDS");
    /* KERNEL's local heap in W16TEST.DRV's data segment (heap 400h):
     * LocalAlloc, LocalSize, LocalReAlloc in place and moved, LocalFree */
    {
        u16 kern = W16_LoadModule("KERNEL");
        struct w16regs lr;
        for (unsigned i = 0; i < sizeof lr; i++) ((unsigned char *)&lr)[i] = 0;
        lr.ds = W16_ModuleDS(m);
        u16 la1[2] = { 0x40, 0x20 }, la2[2] = { 0x40, 0x10 };
        u32 a1 = W16_CallProc(W16_GetProcAddress(kern, (const char *)5), la1, 2, &lr) & 0xFFFF;
        lr.ds = W16_ModuleDS(m);
        u32 a2 = W16_CallProc(W16_GetProcAddress(kern, (const char *)5), la2, 2, &lr) & 0xFFFF;
        lr.ds = W16_ModuleDS(m);
        u16 ls[1] = { (u16)a1 };
        u32 sz = W16_CallProc(W16_GetProcAddress(kern, (const char *)10), ls, 1, &lr) & 0xFFFF;
        lr.ds = W16_ModuleDS(m);
        u16 lra[3] = { (u16)a1, 0x100, 0x42 };      /* grow, moveable, zeroed */
        u32 a3 = W16_CallProc(W16_GetProcAddress(kern, (const char *)6), lra, 3, &lr) & 0xFFFF;
        lr.ds = W16_ModuleDS(m);
        u16 lf[1] = { (u16)a2 };
        u32 fr = W16_CallProc(W16_GetProcAddress(kern, (const char *)7), lf, 1, &lr) & 0xFFFF;
        if (!a1 || !a2 || a1 == a2 || sz != 0x20 || !a3 || a3 == a1 || fr)
            fail(54, "KERNEL LocalAlloc/LocalSize/LocalReAlloc/LocalFree", a1 | a2 << 16);
    }
    global_flags(W16_LoadModule("KERNEL"), W16_GetProcAddress, W16_CallProc);
    generic_thunks(W16_LoadModule("KERNEL"), W16_GetProcAddress, W16_CallProc, W16_MapLS);
    /* KERNEL.189 returns zero even on success. An empty selector
     * needs a segment type before GetSelectorLimit can read it. */
    {
        u16 kern = W16_LoadModule("KERNEL");
        u16 arg = 0;
        u16 sel = (u16)W16_CallProc(W16_GetProcAddress(kern, (const char *)175), &arg, 1, 0);
        if (!sel)
            fail(68, "AllocSelector", sel);
        u16 set[3] = { sel, 1, 0x2345 };
        u32 limit = W16_GetProcAddress(kern, (const char *)189);
        u32 getlimit = W16_GetProcAddress(kern, (const char *)188);
        struct w16regs regs = { .edx = 0x7777 };
        r = W16_CallProc(limit, set, 3, &regs);
        if (r != 0x77770000)
            fail(69, "SetSelectorLimit result", r);
        r = W16_CallProc(getlimit, &sel, 1, 0);
        if (r)
            fail(83, "limit of an empty selector", r);
        u16 change[2] = { (u16)(test1 >> 16), sel };
        r = W16_CallProc(W16_GetProcAddress(kern, (const char *)177), change, 2, 0);
        if ((u16)r != sel)
            fail(84, "PrestoChangoSelector", r);
        r = W16_CallProc(limit, set, 3, 0);
        if ((u16)r)
            fail(69, "SetSelectorLimit on a data alias", r);
        r = W16_CallProc(getlimit, &sel, 1, 0);
        if (r != 0x12345)
            fail(70, "GetSelectorLimit", r);
        /* A VxD can rebase a selector without going through W16HOST.
         * Use DPMI Set Segment Base Address to change the same LDT entry. */
        static char moved[8];
        u32 base = (u32)moved, ax = 7;
        __asm__ volatile("int $0x31\n sbbl %%eax, %%eax"
                         : "+a"(ax) : "b"((u32)sel), "c"(base >> 16), "d"(base & 0xFFFF) : "memory", "cc");
        if (ax || W16_MapSL(((u32)sel << 16) | 3) != moved + 3)
            fail(73, "MapSL after an external selector base change", ax);
        regs.es = sel;
        W16_CallProc(W16_GetProcAddress(kern, (const char *)176), &sel, 1, &regs);
        if (regs.es)
            fail(85, "FreeSelector left ES loaded", regs.es);
        /* GlobalDOSFree of the block in ES (the S3 Trio64 driver,
         * S3MM.DRV, during DirectDrawCreate): ES comes back 0, as after
         * FreeSelector, not the freed selector that faults on POP ES */
        {
            u16 para[2] = { 0, 64 };        /* DWORD 64 bytes, high word first */
            u32 dos = W16_CallProc(W16_GetProcAddress(kern, (const char *)184), para, 2, 0);
            u16 dsel = (u16)dos;
            struct w16regs dr = { .es = dsel };
            u32 fr = dsel ? W16_CallProc(W16_GetProcAddress(kern, (const char *)185), &dsel, 1, &dr) & 0xFFFF : 1;
            if (!dsel || fr || dr.es)
                fail(118, "GlobalDOSFree of the block in ES (result, ES)", fr | (u32)dr.es << 16);
        }
        /* GlobalFree of a GlobalDOSAlloc block gives its DOS memory back,
         * as GlobalDOSFree does (Windows 98 SE, DOSPROBE): the Yamaha
         * DS-XG driver takes hundreds of 1000-byte blocks and frees them
         * so. 800 of them do not fit in conventional memory at once. The
         * size is rounded up to 32 bytes (GlobalSize 1024 on SE). */
        {
            u32 bad = 0;
            for (int i = 0; i < 800 && !bad; i++) {
                u16 para[2] = { 0, 1000 };
                u16 dsel = (u16)W16_CallProc(W16_GetProcAddress(kern, (const char *)184), para, 2, 0);
                u32 sz = dsel ? W16_CallProc(W16_GetProcAddress(kern, (const char *)20), &dsel, 1, 0) : 0;
                u32 fr = dsel ? W16_CallProc(W16_GetProcAddress(kern, (const char *)17), &dsel, 1, 0) & 0xFFFF : 1;
                if (!dsel || sz != 1024 || fr)
                    bad = (u32)i << 16 | (sz & 0xFFFF) | (fr ? 0x8000 : 0);
            }
            if (bad)
                fail(119, "GlobalFree of GlobalDOSAlloc blocks (block << 16 | GlobalSize, 8000h: GlobalFree failed)", bad);
        }
        W16_CallProc(limit, set, 3, 0);
        r = W16_CallProc(getlimit, &sel, 1, 0);
        if (r)
            fail(71, "limit of a freed selector", r);
        /* registers as Windows 98 SE leaves them (VDSPROBE, ES1688.DRV):
         * GlobalAlloc's DX = the flags, a shared block moveable;
         * AllocSelector leaves DX alone; PrestoChangoSelector with source
         * 0 returns 0 and both clear ES */
        u16 ga[3] = { 0x2040, 0, 0x7E };
        u32 h = W16_CallProc(W16_GetProcAddress(kern, (const char *)15), ga, 3, 0);
        regs = (struct w16regs){ .edx = 0xBEEF };
        u16 s2 = (u16)(r = W16_CallProc(W16_GetProcAddress(kern, (const char *)175), &arg, 1, &regs));
        u16 nul[2] = { 0, s2 };
        regs = (struct w16regs){ .edx = 0xBEEF, .es = (u16)(test1 >> 16) };
        u32 p0 = W16_CallProc(W16_GetProcAddress(kern, (const char *)177), nul, 2, &regs);
        if (!(u16)h || h >> 16 != 0x2042 || r >> 16 != 0xBEEF || p0 || regs.es)
            fail(116, "GlobalAlloc/AllocSelector/PrestoChangoSelector(0) registers as in SE", p0 | (u32)regs.es << 16);
        W16_CallProc(W16_GetProcAddress(kern, (const char *)176), &s2, 1, 0);
        u16 hf = (u16)h;
        W16_CallProc(W16_GetProcAddress(kern, (const char *)17), &hf, 1, 0);
    }
    u32 control = W16_GetProcAddress(m, "CONTROL");
    static u16 qin = 3075;
    static u32 dcmd[5] = { 13, 0x700, 0, 0x200, 0 }, out[96];
    u32 pq = W16_MapLS(&qin, 2), pdc = W16_MapLS(dcmd, sizeof dcmd), po = W16_MapLS(out, sizeof out);
    u16 q[7] = { 0, 0, 8, (u16)(pq >> 16), (u16)pq, 0, 0 };
    u16 e[7] = { 0, 0, 3075, (u16)(pdc >> 16), (u16)pdc, (u16)(po >> 16), (u16)po };
    r = W16_CallProc(control, q, 7, 0);
    u32 r2 = W16_CallProc(control, e, 7, 0);
    if (r != 1 || r2 != 0xFFFFFFFF)
        fail(29, "QUERYESCSUPPORT(DCICOMMAND), DDVERSIONINFO", r | r2 << 16);
    dcmd[0] = 11;                                /* DDGET32BITDRIVERNAME */
    r = W16_CallProc(control, e, 7, 0);
    const char *hn = (const char *)out, *he = (const char *)out + 260, *wn = "W16THAL.DLL", *we = "DriverInit";
    for (int i = 0; wn[i] || hn[i]; i++)
        if (hn[i] != wn[i])
            fail(30, "DDGET32BITDRIVERNAME (name)", r);
    for (int i = 0; we[i] || he[i]; i++)
        if (he[i] != we[i])
            fail(30, "DDGET32BITDRIVERNAME (entry)", r);
    u32 context = out[81];
    HMODULE hal = LoadLibraryA(hn);
    typedef u32 (WINAPI *init32)(u32);
    typedef u32 (WINAPI *cb32)(void *);
    typedef u32 (WINAPI *calls_fn)(void);
    init32 dinit = hal ? (init32)GetProcAddress(hal, he) : 0;
    calls_fn hcalls = hal ? (calls_fn)GetProcAddress(hal, "W16THAL_Calls") : 0;
    if ((u16)r != 1 || (context >> 16) != W16_ModuleDS(m) || !dinit || !hcalls)
        fail(31, "DDGET32BITDRIVERNAME (context), W16THAL.DLL", context);
    r = dinit(context);
    if (!r || r != (u32)W16_MapSL(context))
        fail(32, "DriverInit (KERNEL32 MapSL)", r);
    u16 dh = W16_LoadModule("W16DDHAL");
    static u32 fns[4] = { 16 };
    for (int i = 1; i <= 3; i++)
        fns[i] = W16_GetProcAddress(dh, (const char *)(u32)i);
    dcmd[0] = 12;                                /* DDNEWCALLBACKFNS */
    dcmd[1] = W16_MapLS(fns, sizeof fns);
    r = W16_CallProc(control, e, 7, 0);
    dcmd[0] = 10;                                /* DDCREATEDRIVEROBJECT */
    dcmd[1] = 0;
    out[0] = 0;
    r2 = W16_CallProc(control, e, 7, 0);
    halinfo_fn W16_DDHalInfo = (halinfo_fn)GetProcAddress(h, "W16_DDHalInfo");
    u32 *hb = W16_DDHalInfo ? W16_DDHalInfo() : 0;
    if (!fns[1] || r != 1 || (u16)r2 != 1 || out[0] != W16_ModuleDS(m) || !hb || hb[0] != 1)
        fail(33, "DDNEWCALLBACKFNS, DDCREATEDRIVEROBJECT, DDHAL_SetInfo", r2);
    const u32 *hi = hb + 2;                     /* DDHALINFO with flat pointers */
    const u32 *cb = (const u32 *)hi[1], *scb = (const u32 *)hi[2];
    static u32 csd[6];
    if (hi[0] != 460 || !cb || cb[0] != 48 || cb[1] != 2 || (cb[2] >> 16) == 0 || !scb || scb[1] != 0x20 ||
        hi[3] || ((cb32)cb[3])(csd) != 1 || ((cb32)scb[7])(csd) != 1 || hcalls() != 0x101)
        fail(34, "DDHALINFO callbacks", hcalls());
    const u32 *heap = (const u32 *)hi[23], *modes = (const u32 *)hi[108], *fcc = (const u32 *)hi[106];
    if (hi[4] != 0x12340000 || hi[6] != 320 || hi[7] != 200 || hi[22] != 1 || !heap || heap[0] != 1 ||
        heap[1] != 0x20000000 || heap[2] != 0x2000FFFF || hi[107] != 1 || !modes || modes[0] != 320 ||
        modes[3] != 8 || hi[43] != 1 || !fcc || fcc[0] != 0x32595559 || hi[25] != 1 || hi[109] != 1)
        fail(35, "DDHALINFO heaps, modes, FOURCCs, caps", hi[22]);
    /* A later SetInfo can name a FOURCC list that is no longer mapped.
     * The optional list must disappear without losing the new mode data. */
    {
        static u32 desc[115], mode[9] = { 640, 480 };
        void (WINAPI *unmap)(u32) = (void *)GetProcAddress(h, "W16_UnMapLS");
        desc[0] = sizeof desc;
        desc[43] = 6;
        desc[106] = W16_MapLS((void *)0xA0000000, 24);  /* unmapped, as in W32TEST 86 */
        desc[107] = 1;
        desc[108] = W16_MapLS(mode, sizeof mode);
        u32 p = W16_MapLS(desc, sizeof desc);
        if (!p || !desc[106] || !desc[108] || !unmap)
            fail(121, "map SetInfo test data", p);
        u16 args[3] = { (u16)(p >> 16), (u16)p, 1 };
        r = W16_CallProc(fns[1], args, 3, 0);
        if ((u16)r != 1 || hb[0] != 2 || !hb[1] || hi[43] || hi[106] ||
            hi[107] != 1 || !hi[108] || *(const u32 *)hi[108] != 640)
            fail(122, "SetInfo with an unreadable FOURCC list", r);
        unmap(p);
        unmap(desc[108]);
        unmap(desc[106]);
    }
    /* a flat thunk: KERNEL32 connects our thunk data to W16TEST.DRV's
     * THK_THUNKDATA16 and writes the QT_Thunk and FT_Prolog stubs */
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    typedef BOOL (WINAPI *tc32_fn)(void *, LPSTR, LPSTR, LPSTR, HINSTANCE, DWORD);
    tc32_fn tc32 = (tc32_fn)GetProcAddress(k32, "ThunkConnect32");
    ft_thunk = (void *)GetProcAddress(k32, "FT_Thunk");
    ft_exit4 = (void *)GetProcAddress(k32, "FT_Exit4");
    smap8 = (void *)GetProcAddress(k32, "SMapLS_IP_EBP_8");
    sunmap8 = (void *)GetProcAddress(k32, "SUnMapLS_IP_EBP_8");
    mapsl = W16_MapSL;
    if (!tc32 || !ft_thunk || !ft_exit4 || !smap8 || !sunmap8 ||
        !tc32(&td32, "THK_THUNKDATA16", "W16TEST.DRV", "W16TEST.EXE", GetModuleHandleA(NULL), DLL_PROCESS_ATTACH) ||
        !td32.table || td32.qt[0] != 0x33 || td32.ft[0] != 0x0F)
        fail(36, "ThunkConnect32", (u32)td32.table);
    qt_stub = td32.qt;
    ft_stub = td32.ft;
    r = qt_sub(50, 8);
    if (r != 42)
        fail(37, "QT_Thunk through the stub", r);
    r = qt_saved();
    if (r != 0x4444aaaa)
        fail(123, "QT_Thunk: stack after RETF 4", r);
    qt_direct = (void *)GetProcAddress(k32, "QT_Thunk");
    qt_target = td32.table[0];
    r = qt_low_ebp();
    if (r != 42)
        fail(127, "QT_Thunk with EBP below the stack", r);
    qt_target = td32.table[2];
    r = qt_frame();
    if (r != (0x11112222u ^ 0x33334444u) - 0x12345678u)
        fail(155, "QT_Thunk: the caller's registers and flat DS", r);
    r = qt_sub_es(hiw(pq));
    if ((u16)r != 43 || hiw(r) != hiw(pq))
        fail(106, "QT_Thunk with a Win16 selector in ES", r);
    r = ft_strlen(0);
    if (r != 0x411003)
        fail(38, "FT_Prolog, FT_Thunk (mapped pointer), FT_Exit4", r);
    static char mapme[4] = "xyz";
    r = smap_arg(mapme);
    if (!(r >> 16) || mapped_at != (u32)mapme)
        fail(39, "SMapLS_IP_EBP_8, SUnMapLS_IP_EBP_8", r);
    /* UnMapLS frees what MapLS made, not the selector of the 16-bit side */
    typedef DWORD(WINAPI * maplsk_fn)(const void *);
    typedef void(WINAPI * unmaplsk_fn)(DWORD);
    maplsk_fn mapls_k = (maplsk_fn)GetProcAddress(k32, "MapLS");
    unmaplsk_fn unmapls_k = (unmaplsk_fn)GetProcAddress(k32, "UnMapLS");
    mapsl_fn mapsl_k = (mapsl_fn)GetProcAddress(k32, "MapSL");     /* asks for the selector itself */
    r = W16_MapLS(mapme, sizeof mapme);
    unmapls_k(r);
    if (!r || mapsl_k(r) != mapme)
        fail(166, "UnMapLS freed a selector that MapLS did not make", r);
    r = mapls_k(mapme);
    if (!r || mapsl_k(r) != mapme)
        fail(167, "MapLS", r);
    unmapls_k(r);
    if (mapsl_k(r) == mapme)
        fail(168, "UnMapLS did not free the selector of MapLS", r);
    /* 16 -> 32: ThunkConnect16 from the 16-bit DLL, a call before our
     * half is connected (the stub is rewritten, the API database's error
     * value comes back), ThunkConnect32, calls through the new stub */
    u32 slsub = W16_GetProcAddress(m, "SLSUB"), slnone = W16_GetProcAddress(m, "SLNONE");
    r = W16_CallProc(W16_GetProcAddress(m, "SLCONN"), 0, 0, 0);
    u16 sa[2] = { 50, 8 };
    u32 r2s = W16_CallProc(slsub, sa, 2, 0);
    if ((u16)r != 1 || !slsub || !slnone || r2s != 0xDEAD)
        fail(47, "ThunkConnect16 (SL01), C16ThkSL01 before ThunkConnect32", r2s);
    if (!tc32(&sl32, sltab.name, "W16TEST.DRV", "W16TEST.EXE", GetModuleHandleA(NULL), DLL_PROCESS_ATTACH) ||
        !sl32.conn || *(u32 *)sl32.conn != (u32)sltab.targets)
        fail(48, "ThunkConnect32 (SL01)", sl32.conn);
    /* Every process that has the 16-bit DLL uses the one connection, so
     * it cannot be in this process's own memory. */
    if ((u32)sl32.conn < 0x80000000u)
        fail(48, "ThunkConnect32 (SL01): the connection is not in shared memory", (u32)sl32.conn);
    r = W16_CallProc(slsub, sa, 2, 0);
    u16 sb2[2] = { 1000, 1 };
    r2s = W16_CallProc(slsub, sb2, 2, 0);
    u16 sn[1] = { 7 };
    u32 r3s = W16_CallProc(slnone, sn, 1, 0);
    if (r != 0x5A002A || r2s != 0x5A03E7 || (u16)r3s != 0xBEEF)
        fail(49, "C16ThkSL01 to 32-bit targets", r);
    /* A stub that keeps the target table's address (Rendition's
     * CSVERITE.DLL makes them) works while we are connected and gives the
     * API database's error value afterwards. */
    u32 slold = W16_GetProcAddress(m, "SLOLD");
    BYTE *slcode = mapsl(slold);
    if (!slcode || slcode[3] != 0x66 || slcode[9] != 0x66 || slcode[10] != 0xBA)
        fail(49, "SLOLD's code", (u32)slcode);
    *(u32 *)(slcode + 11) = (u32)sltab.targets;
    r = W16_CallProc(slold, sa, 2, 0);
    tc32(&sl32, sltab.name, "W16TEST.DRV", "W16TEST.EXE", GetModuleHandleA(NULL), DLL_PROCESS_DETACH);
    r2s = W16_CallProc(slold, sb2, 2, 0);
    r3s = W16_CallProc(slsub, sb2, 2, 0);
    if (r != 0x5A002A || r2s != 0xDEAD || r3s != 0xDEAD)
        fail(49, "16-bit stubs after DLL_PROCESS_DETACH", r2s);
    /* SETUPX: an INF installed through the copy queue */
    static char dir[MAX_PATH], expect[MAX_PATH + 32], text[MAX_PATH + 32], fs[300];
    DWORD dl = GetCurrentDirectoryA(MAX_PATH - 16, dir);
    if (dl > 3 && dir[dl - 1] == '\\')
        dir[--dl] = 0;
    put_file("W16SX.INF", sx_inf);
    u16 sx = W16_LoadModule("SETUPX");
    mapls_fn W16_MapLS2 = (mapls_fn)GetProcAddress(h, "W16_MapLS");
    static u16 hinf;
    u32 pn = W16_MapLS2("W16SX.INF", 10), ph = W16_MapLS2(&hinf, 2), pdir = W16_MapLS2(dir, sizeof dir);
    u32 psec = W16_MapLS2("Install", 8), pfs = W16_MapLS2(fs, sizeof fs);
    u16 o1[4] = { hiw(pn), (u16)pn, hiw(ph), (u16)ph };
    u16 l1[3] = { 40000, hiw(pdir), (u16)pdir };
    u16 v1[4] = { 0, 0, 0, 0 };
    if (!sx || W16_CallProc(W16_GetProcAddress(sx, "IpOpen"), o1, 4, 0) & 0xFFFF || !hinf ||
        W16_CallProc(W16_GetProcAddress(sx, (const char *)508), l1, 3, 0) & 0xFFFF ||
        W16_CallProc(W16_GetProcAddress(sx, (const char *)200), v1, 4, 0) & 0xFFFF)
        fail(40, "IpOpen, CtlSetLddPath, VcpOpen", hinf);
    u16 g1[4] = { hinf, hiw(psec), (u16)psec, 7 };     /* files, INI, registry */
    r = W16_CallProc(W16_GetProcAddress(sx, (const char *)101), g1, 4, 0) & 0xFFFF;
    int early = GetFileAttributesA("W16SX\\W16SX.OUT") != INVALID_FILE_ATTRIBUTES;
    u16 c1[3] = { 0x1A, 0, 0 };                        /* VCPFL_ALL */
    u32 r2c = W16_CallProc(W16_GetProcAddress(sx, (const char *)201), c1, 3, 0) & 0xFFFF;
    if (r || early || r2c || GetFileAttributesA("W16SX\\W16SX.OUT") == INVALID_FILE_ATTRIBUTES)
        fail(41, "GenInstall, VcpClose (CopyFiles)", r | early << 8 | r2c << 16);
    /* RenFiles must preserve an existing destination even if the
     * source disappears while the operation is queued. */
    {
        const char *old = "W16SX\\OLD.DAT", *dest = "W16SX\\NEW.DAT";
        u32 pm = W16_MapLS2("Move", 5);
        u16 move[4] = { hinf, hiw(pm), (u16)pm, 1 };
        u32 gen = W16_GetProcAddress(sx, (const char *)101);
        put_file(dest, "keep");
        put_file(old, "source");
        if ((u16)W16_CallProc(W16_GetProcAddress(sx, (const char *)200), v1, 4, 0) ||
            (u16)W16_CallProc(gen, move, 4, 0) || !DeleteFileA(old))
            fail(156, "queue RenFiles", 0);
        r = (u16)W16_CallProc(W16_GetProcAddress(sx, (const char *)201), c1, 3, 0);
        if (r != 301 || !file_text(dest, "keep"))
            fail(157, "RenFiles missing source at VcpClose", r);
        r = (u16)W16_CallProc(gen, move, 4, 0);
        if (r != 301 || !file_text(dest, "keep"))
            fail(158, "RenFiles missing source at GenInstall", r);
        put_file(old, "replace");
        const char *other = "W16SX\\NET.DAT";
        DeleteFileA(other);
        for (int queued = 0; queued < 2; queued++) {
            if (queued)
                put_file(other, "second");
            const char *masks[] = { "MaskSrc", "MaskDest", "MaskDel", "MaskCopy", "MaskInput" };
            for (u32 i = 0; i < sizeof masks / sizeof masks[0]; i++) {
                u32 mask = W16_MapLS2(masks[i], len(masks[i]) + 1);
                u16 bad[4] = { hinf, hiw(mask), (u16)mask, 1 };
                if (queued && (u16)W16_CallProc(W16_GetProcAddress(sx, (const char *)200), v1, 4, 0))
                    fail(161, "open queue for file mask", 0);
                r = (u16)W16_CallProc(gen, bad, 4, 0);
                if (queued) {
                    if (r)
                        fail(162, "queue file mask", r);
                    r = (u16)W16_CallProc(W16_GetProcAddress(sx, (const char *)201), c1, 3, 0);
                }
                if (r != 301 || !file_text(old, "replace") || !file_text(dest, "keep") ||
                    (queued && !file_text(other, "second")))
                    fail(163, "file operation must not resolve a mask", r | i << 16);
            }
        }
        DeleteFileA(other);
        /* The first 259 characters form a different, existing file. */
        char prefix[MAX_PATH];
        DWORD used = GetFullPathNameA("W16SX\\X", sizeof prefix, prefix, NULL);
        if (!used || used >= sizeof prefix)
            fail(164, "RenFiles prefix path", used);
        memset(prefix + used, 'X', sizeof prefix - 1 - used);
        prefix[sizeof prefix - 1] = 0;
        put_file(prefix, "keep");
        const char *long_ops[] = { "LongRen", "LongDel", "LongCopy" };
        for (int i = 0; i < 3; i++) {
            u32 sec = W16_MapLS2(long_ops[i], len(long_ops[i]) + 1);
            u16 bad[4] = { hinf, hiw(sec), (u16)sec, 1 };
            r = (u16)W16_CallProc(gen, bad, 4, 0);
            if (r != 301 || !file_text(prefix, "keep") || !file_text(old, "replace"))
                fail(165, "truncated file operation", r | (u32)i << 16);
        }
        DeleteFileA(prefix);
        HANDLE locked = CreateFileA(old, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        r = (u16)W16_CallProc(gen, move, 4, 0);
        if (locked == INVALID_HANDLE_VALUE || !CloseHandle(locked) || r != 301 ||
            !file_text(dest, "keep") || !file_text(old, "replace"))
            fail(159, "RenFiles rolls back a failed move", r);
        r = (u16)W16_CallProc(gen, move, 4, 0);
        if (r || !file_text(dest, "replace") || GetFileAttributesA(old) != INVALID_FILE_ATTRIBUTES)
            fail(160, "RenFiles replaces an existing file", r);
        DeleteFileA(dest);
    }
    /* the same file in use: the new one waits next to it and WININIT.INI
     * tells the next start to put it in place (docs/cleanroom/wininit.md) */
    {
        static char out[MAX_PATH], tmp[MAX_PATH], ini[MAX_PATH + 16];
        int had;
        GetWindowsDirectoryA(ini, MAX_PATH);
        if (GetFileAttributesA(ini) == INVALID_FILE_ATTRIBUTES)
            CreateDirectoryA(ini, NULL);
        lstrcatA(ini, "\\WININIT.INI");
        had = GetFileAttributesA(ini) != INVALID_FILE_ATTRIBUTES;
        HANDLE busy = CreateFileA("W16SX\\W16SX.OUT", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        W16_CallProc(W16_GetProcAddress(sx, (const char *)200), v1, 4, 0);
        g1[3] = 1;                                     /* files */
        r = W16_CallProc(W16_GetProcAddress(sx, (const char *)101), g1, 4, 0) & 0xFFFF;
        r2c = W16_CallProc(W16_GetProcAddress(sx, (const char *)201), c1, 3, 0) & 0xFFFF;
        CloseHandle(busy);
        GetShortPathNameA("W16SX\\W16SX.OUT", out, sizeof out);
        if (out[1] != ':')
            GetFullPathNameA("W16SX\\W16SX.OUT", sizeof out, out, NULL);
        GetPrivateProfileStringA("rename", out, "", tmp, sizeof tmp, ini);
        if (busy == INVALID_HANDLE_VALUE || r || r2c || !tmp[0] ||
            GetFileAttributesA(tmp) == INVALID_FILE_ATTRIBUTES)
            fail(128, "GenInstall of a file in use (WININIT.INI)", r | r2c << 16);
        DeleteFileA(tmp);
        WritePrivateProfileStringA("rename", out, NULL, ini);
        if (!had)
            DeleteFileA(ini);
    }
    HKEY k;
    DWORD type = 0, n = sizeof text;
    wsprintfA(expect, "hello, \"you\" %s", dir);
    text[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\W16TEST", 0, KEY_ALL_ACCESS, &k) ||
        RegQueryValueExA(k, "Name", NULL, &type, (BYTE *)text, &n) || type != REG_SZ || !same(text, expect))
        fail(42, "GenInstall (AddReg string)", type);
    unsigned char bin[4] = { 0 };
    n = sizeof bin;
    if (RegQueryValueExA(k, "Bin", NULL, &type, bin, &n) || type != REG_BINARY || n != 2 || bin[0] != 0x12 ||
        bin[1] != 0x34)
        fail(43, "GenInstall (AddReg binary)", n);
    /* KERNEL.217 and .225 use distinct errors for missing keys and
     * values. Only the type is cleared when a value is absent. */
    {
        u16 kern = W16_LoadModule("KERNEL");
        static char value[16] = "Absent";
        static u32 sub, kind, data, bytes;
        u32 name16 = W16_MapLS2(value, sizeof value);
        u32 out16 = W16_MapLS2(&sub, sizeof sub);
        u32 type16 = W16_MapLS2(&kind, sizeof kind);
        u32 data16 = W16_MapLS2(&data, sizeof data);
        u32 size16 = W16_MapLS2(&bytes, sizeof bytes);
        u16 open[6] = { hiw((u32)k), (u16)(u32)k, hiw(name16), (u16)name16, hiw(out16), (u16)out16 };
        r = W16_CallProc(W16_GetProcAddress(kern, (const char *)217), open, 6, 0);
        if (r != ERROR_CANTOPEN)
            fail(76, "RegOpenKey missing key", r);
        u16 query[12] = { hiw((u32)k), (u16)(u32)k, hiw(name16), (u16)name16, 0, 0,
                          hiw(type16), (u16)type16, hiw(data16), (u16)data16, hiw(size16), (u16)size16 };
        kind = data = 0xA5A5A5A5;
        bytes = sizeof data;
        u32 queryex = W16_GetProcAddress(kern, (const char *)225);
        r = W16_CallProc(queryex, query, 12, 0);
        if (r != ERROR_CANTREAD || kind != REG_NONE || data != 0xA5A5A5A5 || bytes != sizeof data)
            fail(77, "RegQueryValueEx missing value", r);

        /* Short reads report the required size on a stored value but
         * preserve the input capacity on a Config Manager device. */
        lstrcpyA(value, "Name");
        bytes = 1;
        r = W16_CallProc(queryex, query, 12, 0);
        if (r != ERROR_MORE_DATA || kind != REG_SZ || data != 0xA5A5A5A5 || bytes != (u32)len(expect) + 1)
            fail(95, "RegQueryValueEx short stored value", bytes);

        HKEY nodes, node;
        char id[32];
        if (RegOpenKeyA(HKEY_DYN_DATA, "Config Manager\\Enum", &nodes) ||
            RegEnumKeyA(nodes, 0, id, sizeof id) || RegOpenKeyA(nodes, id, &node))
            fail(96, "Config Manager device key", 0);
        RegCloseKey(nodes);
        lstrcpyA(value, "HardWareKey");
        query[0] = hiw((u32)node);
        query[1] = (u16)(u32)node;
        kind = 0;
        bytes = 1;
        r = W16_CallProc(queryex, query, 12, 0);
        if (r != ERROR_MORE_DATA || kind != REG_SZ || data != 0xA5A5A5A5 || bytes != 1)
            fail(97, "RegQueryValueEx short HardWareKey", bytes);
        query[8] = query[9] = 0;
        r = W16_CallProc(queryex, query, 12, 0);
        if (r || bytes <= 1 || kind != REG_SZ)
            fail(98, "RegQueryValueEx HardWareKey length", bytes);
        for (int i = 0; i < 2; i++) {
            const char *field = i ? "Status" : "Problem";
            n = 0;
            if (RegQueryValueExA(node, field, NULL, &type, NULL, &n) || type != REG_BINARY || n != 4)
                fail(99, field, type);
        }
        RegCloseKey(node);
    }
    RegCloseKey(k);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\W16TEST");
    wsprintfA(fs, "%s\\W16SX.INI", dir);
    GetPrivateProfileStringA("Sect", "Key", "", text, sizeof text, fs);
    if (!same(text, "hello, \"you\""))
        fail(44, "GenInstall (UpdateInis)", (u32)text[0]);
    /* GenFormStrWithoutPlaceHolders and IpGetProfileString */
    static char tmpl[] = "%Greeting%-%%-%10%\\X-%24%\\Y-%30%";
    u32 ptm = W16_MapLS2(tmpl, sizeof tmpl);
    u16 f1[5] = { hiw(pfs), (u16)pfs, hiw(ptm), (u16)ptm, hinf };
    W16_CallProc(W16_GetProcAddress(sx, (const char *)103), f1, 5, 0);
    char win[MAX_PATH];
    UINT wl = GetWindowsDirectoryA(win, sizeof win);
    if (wl > 3 && win[wl - 1] == '\\')
        win[wl - 1] = 0;
    wsprintfA(expect, "hello, \"you\"-%%-%s\\X-%c:\\Y-%c:\\", win, win[0], win[0]);
    if (!same(fs, expect))
        fail(45, "GenFormStrWithoutPlaceHolders", (u32)fs[0]);
    u32 pst = W16_MapLS2("Strings", 8), pkey = W16_MapLS2("Greeting", 9);
    u16 p1[8] = { hinf, hiw(pst), (u16)pst, hiw(pkey), (u16)pkey, hiw(pfs), (u16)pfs, sizeof fs };
    r = W16_CallProc(W16_GetProcAddress(sx, (const char *)210), p1, 8, 0) & 0xFFFF;
    u16 x1[1] = { hinf };
    u32 rc = W16_CallProc(W16_GetProcAddress(sx, (const char *)4), x1, 1, 0) & 0xFFFF;
    if (r || rc || !same(fs, "hello, \"you\""))
        fail(46, "IpGetProfileString, IpClose", r | rc << 16);
    DeleteFileA("W16SX\\W16SX.OUT");
    RemoveDirectoryA("W16SX");
    DeleteFileA("W16SX.INF");
    wsprintfA(fs, "%s\\W16SX.INI", dir);
    DeleteFileA(fs);
    /* the argument sizes of the built-in entries agree with the known
     * Win16 interface (Wine's .spec files, w16/spec16.c) */
    typedef int (WINAPI *chk_fn)(void);
    chk_fn W16_CheckTables = (chk_fn)GetProcAddress(h, "W16_CheckTables");
    int bad = W16_CheckTables ? W16_CheckTables() : -1;
    if (bad)
        fail(55, "built-in argument sizes (W16_CheckTables)", (u32)bad);
    /* a 16-bit DLL in C (tests/w16dlg): a dialog box, GDI, KERNEL, VER,
     * LZEXPAND, MMSYSTEM timers and a call to a stubbed function */
    u16 wd = W16_LoadModule("W16DLG.DLL");
    if (!wd)
        fail(56, "W16DLG.DLL not loaded", 0);
    /* A missing fixture would also make both loads fail. */
    if (GetFileAttributesA("W16FAIL.DLL") == INVALID_FILE_ATTRIBUTES)
        fail(115, "missing W16FAIL.DLL", GetLastError());
    /* A failed LibMain must leave no handle for the next load. */
    if (W16_LoadModule("W16FAIL.DLL") || W16_LoadModule("W16FAIL.DLL"))
        fail(115, "W16FAIL.DLL loaded although its LibMain failed", 0);
    u16 dp[1] = { 0 };
    r = W16_CallProc(W16_GetProcAddress(wd, "DLGTEST"), dp, 1, 0) & 0xFFFF;
    if (r != 42)
        fail(57, "W16DLG DlgTest (42, or 100 + the failed check)", r);
    r = W16_CallProc(W16_GetProcAddress(wd, "DRAWTEST"), 0, 0, 0) & 0xFFFF;
    if (r)
        fail(58, "W16DLG DrawTest", r);
    r = W16_CallProc(W16_GetProcAddress(wd, "MISCTEST"), 0, 0, 0) & 0xFFFF;
    DeleteFileA("W16LZ.TX_");
    if (r)
        fail(59, "W16DLG MiscTest", r);
    r = W16_CallProc(W16_GetProcAddress(wd, "SHOWTEST"), 0, 0, 0) & 0xFFFF;
    if (r)
        fail(127, "W16DLG ShowTest (AccessResource, fonts, mciSendCommand)", r);
    r = W16_CallProc(W16_GetProcAddress(wd, "APITEST"), 0, 0, 0) & 0xFFFF;
    if (r)
        fail(67, "W16DLG ApiTest (rectangles, files, IsTask, OpenDriver)", r);
    /* a 16-bit Windows program (tests/w16app) through CreateProcess: a
     * Win16 task in a W16RUN.EXE process of its own */
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    static char appcmd[] = "W16APP.EXE hello 16";
    DWORD code = 0;
    if (!CreateProcessA(NULL, appcmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(60, "CreateProcess of a 16-bit program", GetLastError());
    WaitForSingleObject(pi.hProcess, 20000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (code != 42)
        fail(61, "the 16-bit program's exit code (42, or 10 + the failed check)", code);
    /* LFNPROBE checks INT 21h AX=71xxh, the long file name functions, of
     * 16-bit code against what Windows 98 SE answers (tools/lfnprobe) */
    static char lfncmd[] = "LFNPROBE.EXE /C";
    code = 0xFFFF;
    if (!CreateProcessA(NULL, lfncmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(140, "CreateProcess of LFNPROBE.EXE", GetLastError());
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (code)
        fail(141, "long file names of 16-bit code (LFNPROBE's lines above)", code);
    /* TIMEPRBW the same for AH=57h, the times of open files (tools/timeprob) */
    static char timecmd[] = "TIMEPRBW.EXE /C";
    code = 0xFFFF;
    if (!CreateProcessA(NULL, timecmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(151, "CreateProcess of TIMEPRBW.EXE", GetLastError());
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (code)
        fail(152, "times of 16-bit code's files (TIMEPRBW's lines above)", code);
    /* NODEV16: printing and ports without a printer and a modem (tools/nodev16) */
    static char nodevcmd[] = "NODEV16.EXE /C";
    code = 0xFFFF;
    if (!CreateProcessA(NULL, nodevcmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(153, "CreateProcess of NODEV16.EXE", GetLastError());
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (code)
        fail(154, "printers and ports of 16-bit code (NODEV16's lines above)", code);
    /* two programs with one module name, from two directories, at once and
     * then again: each has its own path and data (InstallShield setups) */
    CreateDirectoryA("W16PAIR", NULL);
    if (!CopyFileA("W16APP.EXE", "W16PAIR\\W16APP.EXE", FALSE))
        fail(124, "a copy of W16APP.EXE", GetLastError());
    for (int round = 0; round < 2; round++) {
        static const char *const names[2] = { "W16APP.EXE", "W16PAIR\\W16APP.EXE" };
        HANDLE hp[2];
        char full[MAX_PATH], pcmd[2 * MAX_PATH + 8];
        for (int i = 0; i < 2; i++) {
            GetFullPathNameA(names[i], sizeof full, full, NULL);
            wsprintfA(pcmd, "%s pair %s", full, full);
            if (!CreateProcessA(NULL, pcmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
                fail(125, "CreateProcess of a second 16-bit program", GetLastError());
            hp[i] = pi.hProcess;
        }
        for (int i = 0; i < 2; i++) {
            WaitForSingleObject(hp[i], 20000);
            code = 0;
            GetExitCodeProcess(hp[i], &code);
            if (code != 45)
                fail(126, "two 16-bit programs of one name (45, or the failed check)", code | (u32)i << 8 | (u32)round << 12);
            CloseHandle(hp[i]);
        }
    }
    DeleteFileA("W16PAIR\\W16APP.EXE");
    RemoveDirectoryA("W16PAIR");
    /* SETUPX's device installation from a 16-bit program: W16APP finds
     * TESTDRV.INF's second device, builds its driver lists and installs the
     * best driver again (through DRVINST); the install writes
     * Software\win98rw\Test's Value, removed here first */
    HKEY tk;
    char tv[64];
    DWORD tn = sizeof tv;
    if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Test", 0, KEY_ALL_ACCESS, &tk)) {
        RegDeleteValueA(tk, "Value");
        RegCloseKey(tk);
    }
    static char devcmd[] = "W16APP.EXE devices";
    code = 0;
    if (!CreateProcessA(NULL, devcmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(62, "CreateProcess of the 16-bit program for SETUPX", GetLastError());
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    if (code != 43)
        fail(63, "SETUPX Di* functions (43, or 50 + the failed check)", code);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Test", 0, KEY_READ, &tk) ||
        RegQueryValueExA(tk, "Value", NULL, NULL, (BYTE *)tv, &tn) || lstrcmpA(tv, "Hello from TESTDRV.INF"))
        fail(64, "the driver installed by DiCallClassInstaller (TESTDRV.INF's registry value)", 0);
    /* a 16-bit property page provider (W16DLG's EnumPropPages) as the
     * control panel's device Properties run it: its page in a COMCTL32
     * sheet that presses OK by itself; the page sets DI_NEEDRESTART in the
     * DEVICE_INFO when it saw the device, PSN_SETACTIVE and its checkbox */
    typedef int (WINAPI *enumpp_fn)(const char *, const char *, const char *, const char *, void **, int, DWORD *);
    typedef DWORD (WINAPI *ppdone_fn)(DWORD);
    enumpp_fn W16_EnumPropPages = (enumpp_fn)GetProcAddress(h, "W16_EnumPropPages");
    ppdone_fn W16_PropPagesDone = (ppdone_fn)GetProcAddress(h, "W16_PropPagesDone");
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    typedef INT_PTR (WINAPI *ps_fn)(LPCPROPSHEETHEADERA);
    ps_fn psheet = cc ? (ps_fn)GetProcAddress(cc, "PropertySheetA") : 0;
    char prov[160];
    GetFullPathNameA("W16DLG.DLL", 140, prov, NULL);
    lstrcatA(prov, ",EnumPropPages");
    void *pages[4];
    DWORD cookie = 0;
    int np = W16_EnumPropPages && psheet ? W16_EnumPropPages(prov, "ROOT\\W98RW0001\\0000", "MEDIA", "W16TEST device",
                                                          pages, 4, &cookie) : -2;
    if (np != 1)
        fail(65, "W16_EnumPropPages: one page from the 16-bit provider", (u32)np);
    PROPSHEETHEADERA hd;
    for (unsigned k = 0; k < sizeof hd; k++)
        ((volatile char *)&hd)[k] = 0;
    hd.dwSize = sizeof hd;
    hd.dwFlags = PSH_NOAPPLYNOW | PSH_USECALLBACK;
    hd.pszCaption = "W16TEST";
    hd.nPages = 1;
    hd.phpage = (HPROPSHEETPAGE *)pages;
    hd.pfnCallback = sheet_ok;
    psheet(&hd);
    DWORD fl = W16_PropPagesDone(cookie);
    r = W16_CallProc(W16_GetProcAddress(wd, "PAGERESULT"), 0, 0, 0) & 0xFFFF;
    if (r || !(fl & 0x80))
        fail(66, "the 16-bit page in the sheet (its check, 0 = DI_NEEDRESTART not set)", r);
    {
    /* DDE between a 16-bit program and us, both ways */
    if (DdeInitializeA(&dde_inst, dde_cb, APPCLASS_STANDARD, 0) != DMLERR_NO_ERROR)
        fail(107, "DdeInitialize", 0);
    HSZ hs = DdeCreateStringHandleA(dde_inst, "W16Dde", CP_WINANSI);
    HSZ ht = DdeCreateStringHandleA(dde_inst, "T", CP_WINANSI);
    HSZ hit = DdeCreateStringHandleA(dde_inst, "Item", CP_WINANSI);
    DdeNameService(dde_inst, hs, 0, DNS_REGISTER);
    static char ddecmd[] = "W16APP.EXE dde";
    if (!CreateProcessA(NULL, ddecmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(108, "CreateProcess of the 16-bit program for DDE", GetLastError());
    DWORD t0 = GetTickCount();
    code = STILL_ACTIVE;
    /* its client half: a request, a poke and an execute by messages, then
     * the same through DDEML */
    while (dde_execs < 2 && GetTickCount() - t0 < 30000 && code == STILL_ACTIVE) {
        pump_for(50);
        GetExitCodeProcess(pi.hProcess, &code);
    }
    if (dde_execs != 2 || dde_pokes != 2 || dde_reqs != 2 || dde_bad)
        fail(109, "the 16-bit client's transactions (requests << 8 | pokes << 4 | executes; exit code << 16)",
             (u32)(dde_reqs << 8 | dde_pokes << 4 | dde_execs) | code << 16 | (u32)dde_bad << 12);
    /* its server half */
    HSZ h16 = DdeCreateStringHandleA(dde_inst, "W16Srv", CP_WINANSI);
    HSZ hraw = DdeCreateStringHandleA(dde_inst, "W16Raw", CP_WINANSI);
    HCONV cv = NULL;
    while (!cv && GetTickCount() - t0 < 40000) {
        pump_for(100);
        cv = DdeConnect(dde_inst, h16, ht, NULL);
    }
    if (!cv)
        fail(110, "DdeConnect to the 16-bit DDEML server", DdeGetLastError(dde_inst));
    char  dtext[32] = "";
    DWORD res = 0;
    HDDEDATA hdat = DdeClientTransaction(NULL, 0, cv, hit, CF_TEXT, XTYP_REQUEST, 5000, NULL);
    if (hdat)
        DdeGetData(hdat, (LPBYTE)dtext, sizeof  dtext - 1, 0);
    if (!hdat || !same(dtext, "sixteen") ||
        !DdeClientTransaction((LPBYTE)"poke32", 7, cv, hit, CF_TEXT, XTYP_POKE, 5000, &res) ||
        !DdeClientTransaction((LPBYTE)"[Run(32)]", 10, cv, 0, 0, XTYP_EXECUTE, 5000, &res))
        fail(111, "a request, a poke and an execute to the 16-bit DDEML server", DdeGetLastError(dde_inst));
    DdeFreeDataHandle(hdat);
    DdeDisconnect(cv);
    cv = DdeConnect(dde_inst, hraw, ht, NULL);
    if (!cv || !DdeClientTransaction((LPBYTE)"[Quit]", 7, cv, 0, 0, XTYP_EXECUTE, 5000, &res))
        fail(112, "an execute to the 16-bit window that answers WM_DDE_* itself", DdeGetLastError(dde_inst));
    DdeDisconnect(cv);
    while (GetTickCount() - t0 < 60000) {
        pump_for(50);
        GetExitCodeProcess(pi.hProcess, &code);
        if (code != STILL_ACTIVE)
            break;
    }
    if (code != 44)
        fail(113, "the 16-bit program's exit code after DDE (44, or 60 + the failed check)", code);
    DdeUninitialize(dde_inst);
    }
    clean_import_dir();
    say("W16TEST: PASS\r\n");
    ExitProcess(0);
}
