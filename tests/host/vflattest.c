/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32, uptr;
typedef uint16_t u16;
typedef uint8_t u8;

#define PAGE 0x5000u                    /* stands in while a DOS program has the screen */
static u32 base, tables[2][1024], tlb[512], pages, no_tables;
static long faults;
static u8 index_reg, gr[256];

static u8 inb(u16 port)
{
    assert(port == 0x3ce || port == 0x3cf);
    return port == 0x3ce ? index_reg : gr[index_reg];
}

static void outb(u16 port, u8 value)
{
    assert(port == 0x3ce || port == 0x3cf);
    if (port == 0x3ce)
        index_reg = value;
    else
        gr[index_reg] = value;
}

static void outw(u16 port, u16 value)
{
    assert(port == 0x3ce);
    outb(port, (u8)value);
    outb(port + 1, (u8)(value >> 8));
}

/* the range may go on in a second page table */
static u32 *mm_ptes(u32 lin)
{
    assert(lin >= base && lin < base + (pages << 12));
    return no_tables ? NULL : tables[(lin >> 22) - (base >> 22)];
}

static void mm_flush(void) { memset(tlb, 0, sizeof tlb); }

#include "../../common/vendor/bankwin.h"
static struct { struct w98rw_bankwin bank; } sched_hint;
#include "../../kernel/vflat.h"

static u32 *pte(u32 page)
{
    u32 lin = base + (page << 12);
    return &tables[(lin >> 22) - (base >> 22)][(lin >> 12) & 1023];
}

/* what the CPU does: an entry it keeps is used without a look at the table */
static u32 look(u32 off)
{
    u32 n = off >> 12;
    while (!tlb[n]) {
        if (*pte(n) & 1) {
            *pte(n) |= 0x20;
            tlb[n] = *pte(n);
        } else {
            faults++;
            assert(vflat_map(base + off));
            assert(*pte(n) & 1);
        }
    }
    return tlb[n] & ~4095u;
}

static void access_byte(u32 off)
{
    u32 aperture = look(off) - 0xa0000 + (off & 4095);
    assert(aperture < 0x10000);
    u32 bank = gr[9 + (aperture >> 15)];
    assert(off == (bank << ((gr[11] & 32) ? 14 : 12)) + (aperture & 32767));
    assert(index_reg == 0x31 && (gr[11] & 1));
    /* and GDI32 is told where the windows are */
    assert(sched_hint.bank.base == base && sched_hint.bank.size == vflat.size && sched_hint.bank.mode == gr[11]);
    assert(sched_hint.bank.at[0] == vflat.mapped[0] && sched_hint.bank.at[1] == vflat.mapped[1]);
    assert(sched_hint.bank.at[aperture >> 15] && off - (sched_hint.bank.at[aperture >> 15] - 1) < 0x8000);
}

/* one instruction with these operands ends after a few faults */
static void instruction(u32 a, u32 b)
{
    u32 at[4] = { a, a + 3, b, b + 3 };
    for (int n = 0, i = 0; i < 4; i++)
        if (!(*pte(at[i] >> 12) & 1)) {
            assert(++n < 12);
            /* the second half is reported by where its page starts */
            assert(vflat_map(base + ((i & 1) ? at[i] & ~4095u : at[i])));
            i = -1;
        }
    for (int i = 0; i < 4; i++)
        access_byte(at[i]);
}

static void nothing_shown(void)
{
    for (u32 i = 0; i < pages; i++)
        assert(!*pte(i) && !tlb[i]);
    assert(!sched_hint.bank.base);
}

static long since(void)
{
    long n = faults;
    faults = 0;
    return n;
}

/* The faults of drawing: this is what it costs. 640 x 480 at 8 bits a
 * pixel has ten banks, two of which are there at a time. */
static void costs(void)
{
    enum { W = 640, H = 480, LINES = 100 };
    vflat_invalidate();
    since();
    for (int i = 0; i < LINES; i++)     /* down */
        for (u32 y = 0; y < H; y++)
            access_byte(y * W + 300);
    long down = since();
    for (int i = 0; i < LINES; i++)     /* up */
        for (u32 y = H; y-- > 0;)
            access_byte(y * W + 300);
    long up = since();
    for (int i = 0; i < LINES; i++)     /* a zigzag */
        for (u32 y = 0; y < H; y++)
            access_byte((i & 1 ? H - 1 - y : y) * W + 300);
    long zigzag = since();
    assert(down <= 5 * LINES + 4 && up <= 5 * LINES + 4 && zigzag <= 6 * LINES + 4);
    /* lines within two banks, wherever the last long one went */
    for (int i = 0; i < LINES; i++)
        for (u32 y = 30; y < 90; y++)
            access_byte(y * W + 300);
    assert(since() <= 3);
    /* copies: the source and the destination are both wanted, at any distance */
    long worst = 0;
    for (u32 from = 0; from < 240; from += 7)
        for (u32 to = 0; to < 240; to += 7) {
            for (u32 y = 0; y < H; y++)     /* whatever was before */
                access_byte(y * W);
            since();
            for (u32 y = 0; y < 240; y++)
                for (u32 x = 0; x < W; x += 160) {
                    access_byte((from + y) * W + x);
                    access_byte((to + y) * W + x);
                }
            long n = since();
            worst = n > worst ? n : worst;
        }
    printf("vflat: faults of %d lines: down %ld, up %ld, zigzag %ld; of a copy of half the screen: at most %ld\n",
           LINES, down, up, zigzag, worst);
    assert(worst <= 40);
}

int main(void)
{
    /* A DPMI mapping starts on a page, not necessarily on a bank. */
    static const u32 bases[] = { 0xb8266000u, 0xb83f3000u };
    /* 512: 2 MiB, which needs steps of 16 KiB whatever the driver chose */
    static const u32 sizes[] = { 253, 256, 509, 512 };
    for (int round = 0; round < 8; round++) {
        pages = sizes[round & 3];
        base = bases[round >> 2];
        memset(&vflat, 0, sizeof vflat);
        no_tables = 1;
        assert(!vflat_begin(base, pages) && !vflat.base);
        no_tables = 0;
        assert(vflat_begin(base, pages));
        index_reg = 0x31;
        gr[11] = round & 1 ? 0 : 0x20;
        assert(!vflat_map(base - 1) && !vflat_map(base + vflat.size));
        for (u32 i = 0; i < vflat.size; i += 4096) {
            access_byte(i);
            if (i)
                access_byte(i - 1);
        }
        access_byte(vflat.size - 1);
        access_byte(0);
        access_byte(65535);
        access_byte(65536);
        access_byte(65535);
        assert(*pte(15) && *pte(16));
        vflat_invalidate();
        nothing_shown();
        access_byte(17);
        /* away: every page of it is the one page, the card is left alone */
        u8 was[256];
        memcpy(was, gr, sizeof was);
        vflat_stand_in(PAGE);
        nothing_shown();
        for (u32 i = 0; i < vflat.size; i += 4096)
            assert(look(i) == PAGE && !sched_hint.bank.base);
        assert(!memcmp(was, gr, sizeof was) && index_reg == 0x31);
        vflat_stand_in(0);
        nothing_shown();
        access_byte(17);
        access_byte(vflat.size - 1);
        costs();
        /* operands across the edges of banks, near and far from each other */
        for (u32 a = 4096; a < vflat.size - 4096; a += 4096)
            for (u32 b = 4096; b < vflat.size - 4096; b += 4096)
                for (u32 d = 0; d < 4; d++)
                    instruction(a - d, b - 2);
        /* anything at all */
        u32 seed = 1;
        for (int i = 0; i < 300000; i++) {
            seed = seed * 1664525 + 1013904223;
            u32 off = (seed >> 8) % vflat.size;
            for (int k = 0; k < 4; k++, off = (off + (seed & 0x7fff)) % vflat.size)
                access_byte(off);
        }
        vflat_invalidate();
        nothing_shown();
    }
    return 0;
}
