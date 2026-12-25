/* SPDX-License-Identifier: GPL-2.0-or-later
 * The serial port: a 16550-compatible UART (8250/16450 work too, a byte
 * at a time) as the kernel's link to another computer over a null-modem
 * cable (docs/SERIAL.md). Written from the National Semiconductor
 * PC16550D data sheet: the registers at base + 0 to 7, the divisor latch
 * (LCR bit 7), the FIFO control and the interrupt identification.
 *
 * Which port: SET W98RW_COM=COM1 to COM4 (3F8h IRQ 4, 2F8h IRQ 3, 3E8h
 * IRQ 4, 2E8h IRQ 3), ON or nothing (the first of COM1, COM2 that
 * answers the loopback test), OFF (the kernel leaves the ports alone).
 * Line: W98RW_COMBAUD (default 115200), 8 data bits, no parity, one stop
 * bit, DTR and RTS on.
 *
 * Flow control (W98RW_COMFLOW): AUTO (default) sends while the far end
 * holds CTS up, but only once CTS has been seen up: a cable without the
 * RTS/CTS wires, or a far end that never raises RTS, still gets every
 * byte. ON always waits for CTS, OFF never does. The kernel drops its RTS
 * while its receive buffer is three quarters full.
 *
 * The port's IRQ is the kernel's (vpicd_kernel_line) when no VxD or VM
 * owns it: received bytes go into a ring, the transmitter is refilled
 * when its FIFO is empty. Without the IRQ the timer tick does the same,
 * a FIFO at a time. The kernel log (console.c's ring) goes out of the
 * port from the timer tick, lines ending in CR LF; SET W98RW_COMLOG=OFF
 * keeps it off. A panic's message goes out at once, by polling.
 *
 * DOS programs: the port's registers are trapped for every VM. The first
 * VM that touches one gets the port: the kernel stops using it (log, IRQ)
 * and the registers are the hardware's again, for a mouse driver or a
 * null-modem game.
 *
 * Restarts (docs/SERIAL.md, "Restarts"): three breaks on the line within
 * 3 s (the other computer holds its TX line at 0, w98link "reset")
 * restart the machine, also when no program answers any more; SET
 * W98RW_COMBREAK=OFF turns that off. A watchdog that a program arms with
 * vendor 45Bh EBX=5 (the test agent: W98RW_COMWATCHDOG or w98link
 * "watchdog") restarts it when nobody calls again in time.
 *
 * Programs use the link through the vendor API (458h-45Dh, below). */
#include "kernel.h"
#include "bootinfo.h"
#include "byteq.h"
#include "../common/vendor/serial.h"

u32 con_ring_copy(u32 *pos, char *buf, u32 n);  /* console.c */

static const struct { u16 base; u8 irq; } std[4] = {
    { 0x3F8, 4 }, { 0x2F8, 3 }, { 0x3E8, 4 }, { 0x2E8, 3 },
};

enum { UNSET, ON, NONE };
static u8 state;                    /* UNSET until com_init */
static u16 base;
static u8 irq, num;                 /* num: 1-4 */
static u8 by_irq, fifo, flow, cts_seen, given, in_panic, log_on;
static u8 mcr;
static u32 baud;
BYTEQ(tx, 8192);
BYTEQ(rx, 16384);
static u32 log_pos, crlf;
static u32 n_irqs, n_errs, n_lost, n_sent, n_got;
static u8 log_set;                  /* W98RW_COMLOG is not OFF */
static u8 break_on;
static u32 brk[3];                  /* when the last three breaks came */
static u8 brk_wait;                 /* a break came, nothing since */
static u32 brk_at, rx_at;           /* when; when anything last came in */
static u32 wd_ms, wd_at;            /* the watchdog: its time, when it was last called */

enum { FLOW_AUTO, FLOW_ON, FLOW_OFF };

/* the UART answers the loopback test: MCR bit 4 joins its outputs to its
 * inputs, MSR's upper four bits are then DTR, RTS, OUT1, OUT2 */
static int present(u16 b)
{
    if (inb(b + 5) == 0xFF)
        return 0;                   /* nothing on the bus */
    u8 old = inb(b + 4);
    outb(b + 4, 0x1A);              /* loop, RTS, OUT2 */
    int ok = (inb(b + 6) & 0xF0) == 0x90;   /* CTS, DCD */
    outb(b + 4, 0x15);              /* loop, DTR, OUT1 */
    ok = ok && (inb(b + 6) & 0xF0) == 0x60; /* DSR, RI */
    outb(b + 4, old);
    return ok;
}

static void line_setup(void)
{
    u32 div = 115200 / baud;
    outb(base + 1, 0);              /* no interrupts */
    outb(base + 3, 0x80);
    outb(base + 0, (u8)div);
    outb(base + 1, (u8)(div >> 8));
    outb(base + 3, 0x03);           /* 8N1 */
    outb(base + 2, 0x87);           /* FIFOs on and emptied, receive interrupt at 8 bytes */
    fifo = (inb(base + 2) & 0xC0) == 0xC0;
    if (!fifo)
        outb(base + 2, 0);          /* a 16550 without working FIFOs, or older */
    mcr = 0x0B;                     /* DTR, RTS, OUT2 (the IRQ line's gate on PC boards) */
    outb(base + 4, mcr);
    (void)inb(base + 5);
    (void)inb(base + 0);
    (void)inb(base + 2);
    (void)inb(base + 6);
}

static int cts_ok(void)
{
    u8 cts = inb(base + 6) & 0x10;
    if (cts)
        cts_seen = 1;
    return cts || flow == FLOW_OFF || (flow == FLOW_AUTO && !cts_seen);
}

/* A break: the line held at 0 for longer than a character. So does a far
 * end at a lower speed with every 0 byte it sends, so only a break with
 * nothing else around it counts: BRK_ALONE ms of silence before it and
 * after it (break_tick). */
enum { BRK_ALONE = 200 };

static void got_break(u32 now)
{
    brk_wait = now - rx_at >= BRK_ALONE;
    brk_at = now;
}

static void break_tick(void)
{
    u32 now = vtd_ms();
    if (!brk_wait || now - brk_at < BRK_ALONE)
        return;
    brk_wait = 0;
    brk[0] = brk[1];
    brk[1] = brk[2];
    brk[2] = brk_at | 1;
    kprintf("com: a break on the line\n");
    if (break_on && brk[0] && brk[2] - brk[0] < 3000)
        kernel_restart("three breaks on the serial line within 3 s");
}

static void rx_put(u8 c)
{
    if (!bq_room(&rx)) {            /* full: the oldest byte goes */
        bq_get(&rx);
        n_lost++;
    }
    bq_put(&rx, c);
    n_got++;
    if (rx.n >= rx.size * 3 / 4 && (mcr & 2) && flow != FLOW_OFF)
        outb(base + 4, mcr &= (u8)~2u);     /* RTS down: the far end waits */
}

/* the transmitter's interrupt is on while there is something to send */
static void ier_update(void)
{
    if (by_irq)
        outb(base + 1, (u8)(0x09 | (tx.n ? 0x02 : 0)));   /* received data, modem status, (THR empty) */
}

/* Everything the UART has: received bytes, line errors, CTS; the
 * transmitter refilled. With interrupts off (an interrupt handler, the
 * timer, or cli). Until IIR says nothing is pending, so the IRQ line
 * (edge-triggered) goes down and the next event raises it again. */
static void service(void)
{
    for (u32 guard = 0; guard < 8; guard++) {
        u8 lsr = inb(base + 5);
        u32 k = 0, now = lsr & 0x01 ? vtd_ms() : 0;
        while ((lsr & 0x01) && k++ < 64) {
            u8 c = inb(base + 0);
            if (lsr & 0x10)
                got_break(now);     /* its 0 byte is not data */
            else {
                brk_wait = 0;
                if (lsr & 0x0E)
                    n_errs++;       /* overrun, parity, framing */
                rx_put(c);
            }
            rx_at = now;
            lsr = inb(base + 5);
        }
        if (lsr & 0x0E)
            n_errs++;
        if ((lsr & 0x20) && tx.n && cts_ok()) {
            u32 n = fifo ? 16 : 1;
            while (n-- && tx.n) {
                outb(base + 0, bq_get(&tx));
                n_sent++;
            }
            ier_update();
        }
        (void)inb(base + 6);        /* modem status read: its interrupt is over */
        u8 iir = inb(base + 2);     /* (reading it ends a THR-empty interrupt) */
        if (iir & 1)
            return;
    }
}

static void tx_put(const u8 *p, u32 n)
{
    for (u32 i = 0; i < n && bq_room(&tx); i++)
        bq_put(&tx, p[i]);
}

/* ------------------------------------------------------ a DOS program */

static u32 port_in(u16 port, int size);
static void port_out(u16 port, u32 v, int size);

static void hooks(int on)
{
    for (u16 p = base; p < base + 8; p++)
        if (on)
            v86_port_hook(p, port_in, port_out);
        else
            v86_port_unhook(p);
}

/* the VM that runs now touched the port: it is that program's now */
static void give(void)
{
    if (given)
        return;
    given = 1;
    kprintf("com: VM %u uses COM%u: the port is the program's now, the kernel leaves it\n",
            vm_cur ? vm_cur->id : 0, num);
    outb(base + 1, 0);
    if (by_irq) {
        by_irq = 0;
        vpicd_kernel_line(irq, 0);
    }
    hooks(0);
    tx.n = 0;
}

static u32 port_in(u16 port, int size)
{
    give();
    return in_size(port, size);
}

static void port_out(u16 port, u32 v, int size)
{
    give();
    out_size(port, v, size);
}

/* ---------------------------------------------------------------- start */

static INIT u32 num_of(const char *v, u32 def)
{
    u32 n = 0;
    if (!v || *v < '0' || *v > '9')
        return def;
    while (*v >= '0' && *v <= '9' && n < 1000000)
        n = n * 10 + (u32)(*v++ - '0');
    return n;
}

static INIT int choose(const char *v)
{
    if (setting_is_off(v))
        return -1;
    if (v && (v[0] | 0x20) == 'c' && (v[1] | 0x20) == 'o' && (v[2] | 0x20) == 'm' &&
        v[3] >= '1' && v[3] <= '4' && !v[4])
        return v[3] - '1';
    for (int i = 0; i < 2; i++)
        if (present(std[i].base))
            return i;
    return -1;
}

INIT void com_init(void)
{
    if (state != UNSET)
        return;
    state = NONE;
    int i = choose(vmm_getenv("W98RW_COM"));
    if (i < 0 || !present(std[i].base)) {
        if (i >= 0)
            kprintf("com: no UART at %x\n", std[i].base);
        return;
    }
    base = std[i].base;
    irq = std[i].irq;
    num = (u8)(i + 1);
    baud = num_of(vmm_getenv("W98RW_COMBAUD"), 115200);
    if (!baud || baud > 115200 || 115200 % baud)
        baud = 115200;
    const char *f = vmm_getenv("W98RW_COMFLOW");
    flow = setting_is_off(f) ? FLOW_OFF : setting_is_on(f) ? FLOW_ON : FLOW_AUTO;
    log_on = log_set = !setting_is_off(vmm_getenv("W98RW_COMLOG"));
    break_on = !setting_is_off(vmm_getenv("W98RW_COMBREAK"));
    line_setup();
    if (!vpicd_line_busy(irq) && !(kdrv_lines() >> irq & 1)) {
        by_irq = 1;
        vpicd_kernel_line(irq, 1);
    }
    ier_update();
    hooks(1);
    state = ON;
    log_pos = 0;                    /* what the ring still holds of the boot */
    kprintf("com: COM%u at %x, %u baud, %s, %s, IRQ %u%s%s\n", num, base, baud,
            fifo ? "16550 FIFO" : "no FIFO",
            flow == FLOW_ON ? "RTS/CTS" : flow == FLOW_OFF ? "no flow control" : "RTS/CTS once CTS is seen",
            irq, by_irq ? "" : " taken: polled", log_on ? ", the kernel log goes out of it" : "");
}

/* ----------------------------------------------- interrupt and timer */

int com_irq(u32 line)
{
    if (state != ON || !by_irq || line != irq)
        return 0;
    n_irqs++;
    service();
    return 1;
}

/* the kernel log into the transmit buffer, newlines as CR LF */
static void feed_log(void)
{
    char buf[256];
    while (bq_room(&tx) >= 2 * sizeof buf) {
        u32 n = con_ring_copy(&log_pos, buf, sizeof buf);
        if (!n)
            break;
        for (u32 i = 0; i < n; i++) {
            if (buf[i] == '\n' && !crlf)
                tx_put((const u8 *)"\r", 1);
            crlf = buf[i] == '\r';
            tx_put((const u8 *)&buf[i], 1);
        }
    }
}

void com_tick(void)
{
    if (wd_ms && vtd_ms() - wd_at > wd_ms) {
        static char why[64];
        snprintf(why, sizeof why, "the watchdog was not called for %u s", wd_ms / 1000);
        kernel_restart(why);
    }
    if (state != ON || given)
        return;
    if (log_on)
        feed_log();
    service();
    break_tick();
    if (tx.n)
        ier_update();
}

/* panic(): the transmit buffer, the rest of the log and the message, by
 * polling, with interrupts off. While the test agent keeps the log off the
 * port, only the log's end goes out: the other computer has read the rest,
 * or can. Before com_init the default port is tried at the default speed. */
enum { PANIC_LOG = 2048 };
u32 con_ring_end(void);             /* console.c */

static void poll_out(u8 c)
{
    for (u32 i = 0; i < 20000 && !(inb(base + 5) & 0x20); i++)
        io_wait();                  /* about 20 ms at most: the port may be dead */
    outb(base + 0, c);
}

void com_panic(void)
{
    if (in_panic || given)
        return;
    in_panic = 1;
    if (state == UNSET) {
        if (!present(std[0].base))
            return;
        base = std[0].base;
        baud = 115200;
        line_setup();
        state = ON;
        log_on = log_set = 1;
    }
    if (state != ON)
        return;
    outb(base + 1, 0);
    outb(base + 4, mcr | 0x03);
    while (tx.n) {
        poll_out(bq_get(&tx));
    }
    if (!log_set)
        return;
    if (!log_on) {
        u32 end = con_ring_end();
        log_pos = end > PANIC_LOG ? end - PANIC_LOG : 0;
        poll_out('\r');
        poll_out('\n');
    }
    char buf[256];
    u32 n;
    while ((n = con_ring_copy(&log_pos, buf, sizeof buf)) != 0)
        for (u32 i = 0; i < n; i++) {
            if (buf[i] == '\n' && !crlf)
                poll_out('\r');
            crlf = buf[i] == '\r';
            poll_out((u8)buf[i]);
        }
    for (u32 i = 0; i < 20000 && !(inb(base + 5) & 0x40); i++)
        io_wait();                  /* the last byte out of the shift register */
}

/* ---------------------------------------------------------- vendor API
 *
 *   458h  EAX = 0, EBX = the port's base (0: none or given to a VM),
 *         ECX = bytes received and not read, EDX = bits: 1 the kernel
 *         log goes out, 2 CTS is up, 4 by IRQ, 8 FIFO; ESI = baud,
 *         EDI = room in the transmit buffer
 *   459h  write: ESI = data, ECX = bytes -> ECX = bytes taken (as much as
 *         the transmit buffer holds, no wait)
 *   45Ah  read: ESI = buffer, ECX = room -> ECX = bytes read (no wait)
 *   45Bh  EBX = 0: the kernel log stops going out, 1: it goes again
 *         (from where it stopped); EBX = 2: the counters: ECX interrupts,
 *         EDX line errors, ESI bytes received, EDI bytes sent; EBX = 3:
 *         ECX = bytes lost because the receive ring was full; EBX = 4:
 *         the kernel log from position EDX (0: what the ring still holds)
 *         into ESI, ECX = room -> ECX = bytes, EDX = the next position
 *         EBX = 5: the watchdog: ECX = seconds (0: off); armed, it
 *         restarts the machine when this call does not come again within
 *         that time; EBX = 6: a panic, for the tests (W98RW /T only)
 *   45Ch  keys: ESI = scan codes (set 1, with E0h prefixes), ECX = bytes
 *         (at most 32): typed through the keyboard controller, as from
 *         the keyboard, to whoever has it (desktop or DOS VM); error 8 if
 *         the queue is full
 *   45Dh  the mouse moves: EBX = dx, ECX = dy, EDX = buttons (1 left,
 *         2 right, 4 middle), ESI = wheel, as from a mouse
 * Error 21 (not ready): no port (458h-45Ah). */

void com_vendor_call(struct regs *r)
{
    uptr buf = dpmi_sel_base((u16)r->ds) + r->esi;
    int up = state == ON && !given;
    switch (r->eax) {
    case W98RW_COM_STATUS:
        r->ebx = up ? base : 0;
        r->ecx = up ? rx.n : 0;
        r->edx = up ? (u32)(log_on ? 1 : 0) | (inb(base + 6) & 0x10 ? 2 : 0) | (by_irq ? 4 : 0) | (fifo ? 8 : 0) : 0;
        r->esi = up ? baud : 0;
        r->edi = up ? bq_room(&tx) : 0;
        r->eax = 0;
        return;
    case W98RW_COM_WRITE: {
        u32 n = r->ecx;
        if (!mm_user_ok(buf, n, 0))
            break;
        if (!up) {
            r->ecx = 0;
            r->eax = 21;
            return;
        }
        if (n > bq_room(&tx))
            n = bq_room(&tx);
        tx_put((const u8 *)buf, n);
        service();
        ier_update();
        r->ecx = n;
        r->eax = 0;
        return;
    }
    case W98RW_COM_READ: {
        u32 n = r->ecx;
        if (!mm_user_ok(buf, n, 1))
            break;
        if (!up) {
            r->ecx = 0;
            r->eax = 21;
            return;
        }
        service();
        r->ecx = bq_read(&rx, (u8 *)buf, n);
        if (rx.n < rx.size / 2 && !(mcr & 2))
            outb(base + 4, mcr |= 2);   /* room again: RTS up */
        r->eax = 0;
        return;
    }
    case W98RW_COM_CONTROL:
        if (r->ebx == 2) {
            r->ecx = n_irqs;
            r->edx = n_errs;
            r->esi = n_got;
            r->edi = n_sent;
        } else if (r->ebx == 3) {
            r->ecx = n_lost;
        } else if (r->ebx == 5) {
            if (r->ecx > 3600)
                break;
            if (r->ecx * 1000 != wd_ms) {
                if (r->ecx)
                    kprintf("com: watchdog armed, %u s\n", r->ecx);
                else
                    kprintf("com: watchdog off\n");
            }
            wd_ms = r->ecx * 1000;
            wd_at = vtd_ms();
        } else if (r->ebx == 6 && boot.testmode) {
            panic("test panic (vendor 45Bh EBX=6, W98RW /T only)");
        } else if (r->ebx == 4) {
            if (!mm_user_ok(buf, r->ecx, 1))
                break;
            u32 pos = r->edx;
            r->ecx = con_ring_copy(&pos, (char *)buf, r->ecx);
            r->edx = pos;
        } else if (r->ebx <= 1) {
            log_on = (u8)r->ebx;
        } else
            break;
        r->eax = 0;
        return;
    case W98RW_COM_KEYS: {
        u32 n = r->ecx;
        u8 k[32];
        if (n > sizeof k || !mm_user_ok(buf, n, 0))
            break;
        memcpy(k, (const void *)buf, n);
        r->eax = kbd_inject(k, n) ? 0 : 8;
        return;
    }
    case W98RW_COM_MOUSE:
        input_mouse((s32)r->ebx, (s32)r->ecx, (s32)r->esi, (u8)(r->edx & 7));
        r->eax = 0;
        return;
    }
    r->eax = 87;
}
