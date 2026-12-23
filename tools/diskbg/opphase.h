/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the probes that time operations share: the debug port, and with
 * PHASE the marker of tools/qprof. The compiler calls memset for {0}. */
void *memset(void *d, int c, size_t n)
{
    for (BYTE *p = d; n--; )
        *p++ = (BYTE)c;
    return d;
}

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

/* MOV EAX, 4D5250xxh: written as code since it is an immediate */
static void phase(int n)
{
#ifdef PHASE
    static BYTE code[] = { 0xB8, 0, 0x50, 0x52, 0x4D, 0xC3 };
    static BYTE *at;
    if (!at) {
        at = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        for (int i = 0; i < 32; i++)
            for (int k = 0; k < 6; k++)
                at[i * 16 + k] = k == 1 ? (BYTE)i : code[k];
    }
    ((void (*)(void))(at + n * 16))();
#else
    (void)n;
#endif
}
