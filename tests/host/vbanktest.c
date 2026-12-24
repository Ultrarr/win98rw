/* SPDX-License-Identifier: GPL-2.0-or-later */
/* kernel/vflatbank.h: real instructions on a range whose pages show one
 * window of a chip. The page table entries are mappings of a memory file,
 * a page fault is SIGSEGV and the single step is SIGTRAP. */
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

typedef uint32_t u32, uptr;
typedef uint16_t u16;
typedef uint8_t u8;
struct regs { u32 edi, esi, ecx, eip, eflags, cs, ds, es; };
#define EFL_TF 0x100u

#define BASE 0x20000000u
#define RAM 0x21000000u                 /* the kernel's copies */
#define PAGES 64u
#define COPIES 4u
#define WINDOW 0x40000000u              /* physical address of the chip's window */
static u32 tables[1024], bank, win;
static int fd;                          /* PAGES of the chip, then the copies */
static u8 *chip;
static long faults, steps;

static u32 *mm_ptes(u32 lin) { assert(lin - BASE < PAGES * 4096); return tables; }
static u32 mm_lin2phys(u32 lin) { return lin - RAM < COPIES * 4096 ? lin - RAM + PAGES * 4096 : lin; }
static int dpmi_ss_big(u16 sel) { (void)sel; return 1; }
static u32 dpmi_sel_base(u16 sel) { (void)sel; return 0; }

/* the CPU looks at the entry again */
static void invlpg(u32 lin)
{
    lin &= ~4095u;
    u32 e = tables[(lin >> 12) & 1023], phys = e & ~4095u;
    int prot = !(e & 1) ? PROT_NONE : phys >= WINDOW || (e & 0x40) ? PROT_READ | PROT_WRITE : PROT_READ;
    off_t at = !(e & 1) ? 0 : phys >= WINDOW ? bank * win + (phys - WINDOW) : phys;
    assert(mmap((void *)(uintptr_t)lin, 4096, prot, MAP_SHARED | MAP_FIXED, fd, at) != MAP_FAILED);
}

static void vbank_call(const u8 *code, u32 n)
{
    assert(code[0] == 0xC3);
    bank = n;
    for (u32 i = 0; i < PAGES; i++)
        if (tables[((BASE >> 12) + i) & 1023] >= WINDOW)
            invlpg(BASE + i * 4096);
}

#include "../../kernel/vflatbank.h"

static void on_fault(int sig, siginfo_t *info, void *context)
{
    greg_t *g = ((ucontext_t *)context)->uc_mcontext.gregs;
    struct regs r = { .edi = (u32)g[REG_RDI], .esi = (u32)g[REG_RSI], .ecx = (u32)g[REG_RCX], .eip = (u32)g[REG_RIP],
                      .eflags = (u32)g[REG_EFL], .cs = 0x1b };
    if (sig == SIGTRAP) {
        steps++;
        assert(vbank_step(&r));
        assert(!vbank.ncopies);
    } else {
        u32 lin = (u32)(uintptr_t)info->si_addr, *e = &tables[(lin >> 12) & 1023];
        assert((uintptr_t)info->si_addr - BASE < PAGES * 4096);
        assert(++faults < 50000000);
        if (*e & 1) {                   /* the first write to a copy: its dirty bit */
            assert(*e < WINDOW && !(*e & 0x40));
            *e |= 0x40;
            invlpg(lin);
            return;
        }
        assert(vbank_map(lin, &r));
    }
    g[REG_RDI] = r.edi;
    g[REG_RSI] = r.esi;
    g[REG_RCX] = r.ecx;
    g[REG_RIP] = r.eip;
    g[REG_EFL] = r.eflags;
}

/* one instruction with its operands at offsets of mem */
static u32 run(int op, uintptr_t mem, u32 s, u32 d, u32 n, u32 v)
{
    uintptr_t si = mem + s, di = mem + d;
    uint64_t c = n;
#define DO(text) __asm__ volatile(text : "+S"(si), "+D"(di), "+c"(c), "+a"(v) :: "memory", "cc")
    switch (op) {
    case 0: DO("rep movsb"); break;
    case 1: DO("rep movsw"); break;
    case 2: DO("rep movsl"); break;
    case 3: DO("std\n rep movsb\n cld"); break;
    case 4: DO("std\n rep movsl\n cld"); break;
    case 5: DO("movsl"); break;
    case 6: DO("xorl %%eax, (%%rdi)"); break;
    case 7: DO("xchgl %%eax, (%%rdi)"); break;
    case 8: DO("movl (%%rsi), %%eax"); break;
    case 9: DO("rep stosl"); break;
    case 10: DO("cmpl %%eax, %%eax\n repe cmpsb"); break;
    case 11: DO("pushfq\n popq %%rax\n movw %%ax, (%%rdi)\n pushfq\n popq %%rax"); v = 0; break;
    }
    return v ^ (u32)(si - mem) * 3 ^ (u32)(di - mem) * 5 ^ (u32)c * 7;
}

int main(void)
{
    static u8 ref[PAGES * 4096];
    u32 size = PAGES * 4096;
    fd = memfd_create("chip", 0);
    assert(fd >= 0 && !ftruncate(fd, size + COPIES * 4096));
    chip = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(chip != MAP_FAILED);
    assert(mmap((void *)(uintptr_t)RAM, COPIES * 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED_NOREPLACE, fd, size) ==
           (void *)(uintptr_t)RAM);
    struct sigaction sa = { .sa_sigaction = on_fault, .sa_flags = SA_SIGINFO | SA_NODEFER };
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGTRAP, &sa, NULL);
    srand(8);
    for (win = 4096; win <= 65536; win *= 4) {
        memset(&vbank, 0, sizeof vbank);
        vbank.base = BASE;
        vbank.size = size;
        vbank.bytes = win;
        vbank.phys = WINDOW;
        vbank.ram = RAM;
        vbank.code[0] = 0xC3;
        vbank_stand_in(0);
        for (u32 i = 0; i < size; i++)
            chip[i] = ref[i] = (u8)rand();
        for (int i = 0; i < 6000; i++) {
            int op = rand() % 12;
            u32 n = (u32)rand() % (rand() & 7 ? 200 : 5000), room = n * 4 + 8, s, d;
            s = room + (u32)rand() % (size - 2 * room);
            d = rand() & 1 ? room + (u32)rand() % (size - 2 * room) : s + (u32)rand() % 40;
            if (rand() & 1)             /* about the end of a page */
                d = (d & ~4095u) + 4096 - (u32)rand() % 5;
            if (rand() & 1)
                s = (s & ~4095u) + 4096 - (u32)rand() % 5;
            if (s < room || d < room || s > size - room || d > size - room)
                continue;
            if (op == 10)               /* something to compare */
                memcpy(chip + d, chip + s, 4), memcpy(ref + d, ref + s, 4);
            u32 v = (u32)rand();
            u32 a = run(op, BASE, s, d, n, v), b = run(op, (uintptr_t)ref, s, d, n, v);
            u32 at = 0;
            while (at < size && chip[at] == ref[at])
                at++;
            if (a != b || at < size || vbank.steps || vbank.ncopies) {
                printf("vbanktest: window %u, instruction %d, %x to %x, count %u: result %x for %x, memory differs at %x\n", win, op,
                       s, d, n, a, b, at);
                return 1;
            }
        }
        /* a DOS program has the screen: the range is another page, no fault */
        vbank_stand_in(size);
        long before = faults;
        *(volatile u8 *)(uintptr_t)(BASE + 5) = 1;
        *(volatile u8 *)(uintptr_t)(BASE + 7 * 4096 + 5) = 2;
        assert(*(volatile u8 *)(uintptr_t)(BASE + 5) == 2 && faults - before <= 2 && !memcmp(chip, ref, size));
        vbank_stand_in(0);
        assert(*(volatile u8 *)(uintptr_t)(BASE + 5) == ref[5]);
    }
    assert(steps > 100);
    printf("vbanktest: OK, %ld faults, %ld single steps\n", faults, steps);
    return 0;
}
