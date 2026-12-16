/* SERTEST.EXE - the kernel's serial port (kernel/com.c, docs/SERIAL.md) on
 * QEMU's 16550 at COM1, whose far end is scripts/serpeer.py
 * (scripts/test-qemu.sh, group "serial"):
 *   - 458h: the port at 3F8h, by IRQ, with a FIFO, the kernel log on;
 *   - a line out through 459h (the peer's file must have it);
 *   - an echo: the kernel log off (45Bh), the line "SERTEST: echo", then
 *     ECHO_N bytes that the peer sends back; all of them must come back
 *     unchanged and in order, through the interrupt-driven receive ring
 *     (counters of 45Bh: interrupts, no bytes lost), then the log on again.
 * "SERTEST /T /G", after SERDOS.COM drove the port from DOS: the kernel
 * has given the port up (458h EBX = 0, 459h error 21).
 * "SERTEST /T /K", started by the test agent (W98AGENT, scripts/agenttest.py):
 * the keys K, O (vendor 45Ch) and a mouse move of 5, 20 (45Dh) the agent
 * makes for the other computer reach the kernel's input queue.
 * Restarts (scripts/test-qemu.sh, run "serial-restart"): "SERTEST /T /W"
 * arms the kernel's watchdog for 2 s and never calls it again, "/P" makes
 * the kernel panic (with W98RW_PANICREBOOT=1), "/B" waits while the far
 * end sends three breaks: each time the machine must restart within 30 s.
 * "SERTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass. Without /T it reports the port (real hardware).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/drivers.h"
#include "../common/vendor/serial.h"

typedef unsigned int u32;
typedef unsigned char u8;

#define ECHO_N 32768

static int check_no, test_mode;

static void out(const char *s)
{
    if (test_mode)
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "SERTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

static struct { u32 off; unsigned short sel; } __attribute__((packed)) ventry;

static int vendor_init(void)
{
    u32 eax = 0x168A, edi = 0;
    unsigned short es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return 0;
    ventry.sel = es;
    ventry.off = edi;
    return 1;
}

struct vr { u32 a, b, c, d, s, di; };

static u32 vcall(struct vr *r)
{
    __asm__ volatile("lcall *%[ep]" : "+a"(r->a), "+b"(r->b), "+c"(r->c), "+d"(r->d), "+S"(r->s), "+D"(r->di)
                     : [ep] "m"(ventry) : "memory", "cc");
    return r->a;
}

static u8 pat(u32 i) { return (u8)(i * 7 + 3 + (i >> 8) * 13); }

static u8 back[ECHO_N];

/* A small disk can boot as far as SERTEST before com_tick first queues
 * the kernel log. Before writing anything ourselves, wait for the boot
 * text in the ring to go out. COM1 inserts CR before a bare LF. */
static int boot_log_sent(void)
{
    struct vr log = { W98RW_COM_CONTROL, 4, sizeof back, 0, (u32)back, 0 };
    if (vcall(&log) || !log.c)
        return 0;
    u32 bytes = log.c;
    for (u32 i = 0; i < log.c; i++)
        if (back[i] == '\n' && (!i || back[i - 1] != '\r'))
            bytes++;
    u32 start = GetTickCount();
    do {
        struct vr counters = { W98RW_COM_CONTROL, 2, 0, 0, 0, 0 };
        if (vcall(&counters))
            return 0;
        if (counters.di >= bytes)
            return 1;
        Sleep(10);
    } while (GetTickCount() - start < 5000);
    note("COM1 did not send %u bytes of boot log", bytes);
    return 0;
}

struct ev { u32 seq, ms; u8 type, code; short dx, dy, dz; };

/* the keys and the mouse the agent was asked to make */
static void keys_mouse(void)
{
    static u8 st[52];
    struct vr r = { W98RW_INPUT_STATE, 0, 0, 0, (u32)st, 0 };
    CHECK(vcall(&r) == 0, "412h failed");
    int sx0 = *(int *)(st + 36), sy0 = *(int *)(st + 40);
    r = (struct vr){ W98RW_INPUT_VERSION, 0, 0, 0, 0, 0 };
    vcall(&r);
    u32 seq = r.c;
    int want = 0, moved = 0;        /* bits: K down, K up, O down, O up */
    note("waiting for K, O and a mouse move");
    for (u32 t = 0; t < 300 && (want != 15 || !moved); t++) {
        Sleep(100);
        static struct ev evs[64];
        r = (struct vr){ W98RW_INPUT_READ, seq, 64, 0, (u32)evs, 0 };
        vcall(&r);
        seq = r.b;
        for (u32 i = 0; i < r.c; i++)
            if (evs[i].type == 1 || evs[i].type == 2)
                want |= evs[i].code == 0x25 ? (evs[i].type == 1 ? 1 : 2) : evs[i].code == 0x18 ? (evs[i].type == 1 ? 4 : 8) : 0;
        r = (struct vr){ W98RW_INPUT_STATE, 0, 0, 0, (u32)st, 0 };
        vcall(&r);
        moved = *(int *)(st + 36) - sx0 == 5 && *(int *)(st + 40) - sy0 == 20;
    }
    CHECK(want == 15, "keys seen: %x of 15", want);
    CHECK(moved, "the mouse moved %d, %d (want 5, 20)", *(int *)(st + 36) - sx0, *(int *)(st + 40) - sy0);
    note("keys and mouse from the agent: PASS");
    ExitProcess(0);
}

void __stdcall start(void)
{
    const char *cl = GetCommandLineA();
    int given = 0, keys = 0, restart = 0;
    for (const char *p = cl; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            test_mode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'g')
            given = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'k')
            keys = 1;
        else if (p[0] == '/' && ((p[1] | 0x20) == 'w' || (p[1] | 0x20) == 'p' || (p[1] | 0x20) == 'b'))
            restart = p[1] | 0x20;
    CHECK(vendor_init(), "no W98RW vendor entry");
    if (keys)
        keys_mouse();
    if (restart) {
        struct vr w = { W98RW_COM_CONTROL, restart == 'w' ? 5 : 6, 2, 0, 0, 0 };
        if (restart == 'b')
            note("waiting for three breaks");
        else {
            note(restart == 'w' ? "the watchdog: 2 s, never called again" : "a test panic");
            CHECK(vcall(&w) == 0, "45Bh %u failed", w.b);
        }
        Sleep(30000);
        CHECK(0, "still running after 30 s");
    }
    struct vr r = { W98RW_COM_STATUS, 0, 0, 0, 0, 0 };
    CHECK(vcall(&r) == 0, "458h failed");
    if (given) {
        CHECK(r.b == 0, "458h: the port %x is still the kernel's after SERDOS", r.b);
        struct vr w = { W98RW_COM_WRITE, 0, 1, 0, (u32)"x", 0 };
        CHECK(vcall(&w) == 21 && w.c == 0, "459h on a given-up port: %u, %u bytes", w.a, w.c);
        note("the port is the DOS program's: PASS");
        ExitProcess(0);
    }
    if (!test_mode) {
        if (!r.b)
            note("no serial port (or a DOS program has it)");
        else
            note("port %x, %u baud, flags %x, %u bytes waiting", r.b, r.s, r.d, r.c);
        ExitProcess(0);
    }
    CHECK(r.b == 0x3F8 && r.s == 115200, "458h: port %x, %u baud", r.b, r.s);
    CHECK((r.d & 0xD) == 0xD, "458h flags %x: want log, IRQ, FIFO", r.d);

    CHECK(boot_log_sent(), "the boot log did not reach COM1");
    static const char hello[] = "SERTEST: out of COM1\r\n";
    struct vr w = { W98RW_COM_WRITE, 0, sizeof hello - 1, 0, (u32)hello, 0 };
    CHECK(vcall(&w) == 0 && w.c == sizeof hello - 1, "459h took %u", w.c);

    /* the echo: the log stops, so only our bytes go out from here */
    struct vr l = { W98RW_COM_CONTROL, 0, 0, 0, 0, 0 };
    CHECK(vcall(&l) == 0, "45Bh 0 failed");
    Sleep(300);                     /* what the log still had in the buffer goes out */
    struct vr c0 = { W98RW_COM_CONTROL, 2, 0, 0, 0, 0 };
    vcall(&c0);
    static const char mark[] = "SERTEST: echo\r\n";
    w = (struct vr){ W98RW_COM_WRITE, 0, sizeof mark - 1, 0, (u32)mark, 0 };
    CHECK(vcall(&w) == 0 && w.c == sizeof mark - 1, "459h took %u of the mark", w.c);
    static u8 data[1024];
    u32 sent = 0, got = 0, t0 = GetTickCount(), idle = GetTickCount();
    while (got < ECHO_N) {
        if (sent < ECHO_N) {
            u32 n = ECHO_N - sent > sizeof data ? sizeof data : ECHO_N - sent;
            for (u32 i = 0; i < n; i++)
                data[i] = pat(sent + i);
            w = (struct vr){ W98RW_COM_WRITE, 0, n, 0, (u32)data, 0 };
            CHECK(vcall(&w) == 0, "459h failed at %u", sent);
            sent += w.c;
        }
        struct vr rd = { W98RW_COM_READ, 0, ECHO_N - got, 0, (u32)(back + got), 0 };
        CHECK(vcall(&rd) == 0, "45Ah failed");
        got += rd.c;
        if (rd.c)
            idle = GetTickCount();
        CHECK(GetTickCount() - idle < 5000, "the echo stopped: %u of %u bytes sent, %u back", sent, ECHO_N, got);
        Sleep(rd.c ? 0 : 10);
    }
    u32 ms = GetTickCount() - t0;
    for (u32 i = 0; i < ECHO_N; i++)
        CHECK(back[i] == pat(i), "echo byte %u: %x, want %x", i, back[i], pat(i));
    struct vr c1 = { W98RW_COM_CONTROL, 2, 0, 0, 0, 0 };
    vcall(&c1);
    struct vr lost = { W98RW_COM_CONTROL, 3, 0, 0, 0, 0 };
    vcall(&lost);
    CHECK(c1.c > c0.c, "no interrupts during the echo");
    CHECK(lost.c == 0, "%u bytes lost in the receive ring", lost.c);
    note("echo of %u bytes in %u ms, %u interrupts, %u line errors", ECHO_N, ms, c1.c - c0.c, c1.d - c0.d);
    l = (struct vr){ W98RW_COM_CONTROL, 1, 0, 0, 0, 0 };
    CHECK(vcall(&l) == 0, "45Bh 1 failed");
    note("PASS");
    ExitProcess(0);
}
