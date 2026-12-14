/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel log. DOS owns the screen while it runs in VM 1, so normal messages
 * go only to the QEMU debug console (test mode) and to an in-memory ring.
 * panic() also writes to the text screen. */
#include "kernel.h"
#include "usb.h"

static int use_e9;
static char ring[32768];            /* the boot's log until klog.c opens its file */
static u32 ring_pos;

void con_init(int debugcon)
{
    use_e9 = debugcon;
}

static void emit(const char *s)
{
    for (; *s; s++) {
        ring[ring_pos++ % sizeof ring] = *s;
        if (use_e9)
            outb(0xE9, (u8)*s);
    }
}

u32 con_ring_end(void) { return ring_pos; }

/* the log from *pos on (at most n bytes, from what the ring still holds);
 * *pos moves past them */
u32 con_ring_copy(u32 *pos, char *buf, u32 n)
{
    if (ring_pos - *pos > sizeof ring)
        *pos = ring_pos - sizeof ring;
    u32 k = 0;
    while (k < n && *pos != ring_pos)
        buf[k++] = ring[(*pos)++ % sizeof ring];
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
    if (use_e9)
        outb(0xF4, 0x7F);           /* QEMU isa-debug-exit: fail */
    for (;;)
        hlt();
}
