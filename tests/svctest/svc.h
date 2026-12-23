/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the C parts of SVCTEST.VXD and DEVTEST.VXD share: registers of a
 * service call (svc.inc) and the lines on port 0E9h. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

struct regs { u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, fl; };
#define CF(r) ((r).fl & 1)

/* ------------------------------------------------------------- output */

static void ch(char c) { __asm__ volatile("outb %0, $0xE9" :: "a"(c)); }
static void str(const char *s) { while (*s) ch(*s++); }
static void hex(u32 v)
{
    int on = 0;
    ch(' ');
    for (int i = 28; i >= 0; i -= 4) {
        u32 d = v >> i & 15;
        if (d || on || !i) {
            ch("0123456789abcdef"[d]);
            on = 1;
        }
    }
}
static void line(const char *s, u32 n, ...)
{
    __builtin_va_list ap;
    str("SVC ");
    str(s);
    ch(':');
    __builtin_va_start(ap, n);
    while (n--)
        hex(__builtin_va_arg(ap, u32));
    __builtin_va_end(ap);
    str("\r\n");
}

static u32 bad;                     /* checks that failed */
#define WANT(x) want(!!(x), __LINE__)
static void want(int ok, u32 at)
{
    if (!ok) {
        bad++;
        line("NOT AS EXPECTED, " LINE_FILE " line", 1, (at / 1000) << 12 | (at / 100 % 10) << 8 | (at / 10 % 10) << 4 | at % 10);
    }
}
