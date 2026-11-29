/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel log. DOS owns the screen while it runs in VM 1, so normal messages
 * go only to the QEMU debug console (test mode) and to an in-memory ring.
 * panic() also writes to the text screen. */
#include "kernel.h"

static int use_e9;
static char ring[4096];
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
