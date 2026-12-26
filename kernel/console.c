/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel log. DOS owns the screen while it runs in VM 1, so normal messages
 * go only to the QEMU debug console (test mode) and to an in-memory ring.
 * panic() also writes to the text screen. */
#include "kernel.h"
#include "pccard.h"
#include "usb.h"

static int use_e9;
static u32 panic_restart_s;         /* W98RW_PANICREBOOT: restart this long after a panic */
/* The log's last part. All of the boot's until klog.c has opened its file
 * and VM 1 starts, then only RING_KEPT of it stay (con_ring_shrink). */
#define RING_KEPT 16384u
static char ring[32768] __attribute__((aligned(4096)));
static u32 ring_pos, ring_size = sizeof ring;

INIT void con_init(int debugcon)
{
    use_e9 = debugcon;
}

static void emit(const char *s)
{
    for (; *s; s++) {
        ring[ring_pos++ % ring_size] = *s;
        if (use_e9)
            outb(0xE9, (u8)*s);
    }
}

u32 con_ring_end(void) { return ring_pos; }

/* The log file has the boot's log: the ring keeps its newest RING_KEPT
 * bytes, moved to its start. What is behind that goes (its pages are
 * *from to *to). */
void con_ring_shrink(u32 *from, u32 *to)
{
    u32 end = ring_pos % sizeof ring, part = end & ~(RING_KEPT - 1);
    for (u32 i = 0; i < RING_KEPT; i++)     /* each byte's place in its part stays */
        ring[i] = ring[((i < end - part ? part : part - RING_KEPT) + i) % sizeof ring];
    ring_size = RING_KEPT;
    *from = (u32)ring + RING_KEPT;
    *to = (u32)ring + sizeof ring;
}

/* the log from *pos on (at most n bytes, from what the ring still holds);
 * *pos moves past them */
u32 con_ring_copy(u32 *pos, char *buf, u32 n)
{
    if (*pos > ring_pos)
        *pos = 0;                   /* a position in the log before a restart */
    if (ring_pos - *pos > ring_size)
        *pos = ring_pos - ring_size;
    u32 k = 0;
    while (k < n && *pos != ring_pos)
        buf[k++] = ring[(*pos)++ % ring_size];
    return k;
}

void kprintf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    emit(buf);
}

/* the settings (after the registry is read, v86.c) */
INIT void con_settings(void)
{
    const char *v = vmm_getenv("W98RW_PANICREBOOT");
    u32 s = 0;
    while (v && *v >= '0' && *v <= '9' && s < 100000)
        s = s * 10 + (u32)(*v++ - '0');
    panic_restart_s = s > 3600 ? 3600 : s;
    if (panic_restart_s)
        kprintf("console: a panic restarts the machine after %u s\n", panic_restart_s);
}

/* The machine starts again: the keyboard controller's reset line, then
 * the reset control register of PCI chipsets (CF9h), then a triple fault. */
static NORETURN void hw_reset(void)
{
    cli();
    pccard_off();
    for (u32 i = 0; i < 100000 && (inb(0x64) & 2); i++)
        io_wait();
    outb(0x64, 0xFE);
    for (u32 i = 0; i < 100000; i++)
        io_wait();
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);
    for (u32 i = 0; i < 100000; i++)
        io_wait();
    static const struct { u16 limit; u32 base; } PACKED none = { 0, 0 };
    __asm__ volatile("lidt %0\n\tint3" :: "m"(none));
    for (;;)
        hlt();
}

/* A restart the kernel decides on (the watchdog, a break on the serial
 * line: com.c): the reason in the log, the log out of the serial ports
 * and into C:\W98RW.LOG as for a panic, then the reset. The disk cache's
 * other changes are lost, as with the reset button. */
NORETURN void kernel_restart(const char *why)
{
    cli();
    kprintf("restart: %s\n", why);
    usbser_panic(why);
    com_panic();
    klog_panic();
    hw_reset();
}

NORETURN void panic(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    cli();
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    emit("PANIC: ");
    emit(buf);
    emit("\n");
    usbser_panic(buf);              /* out of a USB serial adapter too (usbser.c) */
    com_panic();                    /* and the serial port (com.c) */
    klog_panic();                   /* and into C:\W98RW.LOG (klog.c) */
    /* text screen, row 0, white on red */
    volatile u16 *vga = (volatile u16 *)P2V(0xB8000);
    const char *msg = "win98rw PANIC: ";
    int i = 0;
    for (; *msg && i < 80; i++)
        vga[i] = 0x4F00 | (u8)*msg++;
    for (const char *p = buf; *p && i < 160; i++)
        vga[i] = 0x4F00 | (u8)*p++;
    if (panic_restart_s) {
        /* row 1: the count down; vtd_ms reads the PIT, so it runs with
         * interrupts off as long as it is read often */
        static const char m2[] = "Restarting in ";
        u32 t0 = vtd_ms(), left = panic_restart_s + 1;
        for (;;) {
            u32 s = (vtd_ms() - t0) / 1000;
            if (s >= panic_restart_s)
                break;
            if (panic_restart_s - s != left) {
                left = panic_restart_s - s;
                char row[40];
                snprintf(row, sizeof row, "%s%u s ", m2, left);
                for (int k = 0; row[k] && k < 40; k++)
                    vga[160 + k] = 0x4F00 | (u8)row[k];
            }
        }
        hw_reset();                 /* also in test mode: the tests look for the reset */
    }
    if (use_e9)
        outb(0xF4, 0x7F);           /* QEMU isa-debug-exit: fail */
    for (;;)
        hlt();
}
