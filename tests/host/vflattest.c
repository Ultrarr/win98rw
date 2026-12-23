/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t u32, uptr;
typedef uint16_t u16;
typedef uint8_t u8;

/* A DPMI mapping starts on a page, not necessarily on a bank. */
#define BASE 0xb8266000u
#define PAGE 0x5000u                    /* stands in while a DOS program has the screen */
static u32 pte[256], pages, fail;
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

static int mm_window(u32 lin, u32 phys, u32 step, u32 n)
{
    u32 i = (lin - BASE) >> 12;
    assert(!(lin & 4095) && i < pages && n && n <= pages - i);
    for (; n--; i++, phys += phys ? step : 0) {
        assert(!phys || phys == PAGE || (phys >= 0xa0000 && phys < 0xb0000));
        if (phys && fail == BASE + (i << 12))
            return 0;
        pte[i] = phys;
    }
    return 1;
}

#include "../../kernel/vflat.h"

static void access_byte(u32 off)
{
    if (!pte[off >> 12])
        assert(vflat_map(BASE + off));
    u32 aperture = pte[off >> 12] - 0xa0000 + (off & 4095);
    u32 bank = gr[9 + (aperture >> 15)];
    assert(off == (bank << ((gr[11] & 32) ? 14 : 12)) + (aperture & 32767));
    assert(index_reg == 0x31 && (gr[11] & 1));
}

/* one instruction with these operands ends after a few faults */
static void instruction(u32 a, u32 b)
{
    u32 at[4] = { a, a + 3, b, b + 3 };
    for (int faults = 0, i = 0; i < 4; i++)
        if (!pte[at[i] >> 12]) {
            assert(++faults < 12);
            /* the second half is reported by where its page starts */
            assert(vflat_map(BASE + ((i & 1) ? at[i] & ~4095u : at[i])));
            i = -1;
        }
    for (int i = 0; i < 4; i++)
        access_byte(at[i]);
}

int main(void)
{
    for (pages = 253; pages <= 256; pages += 3) {
        flat.base = BASE;
        flat.size = pages << 12;
        index_reg = 0x31;
        gr[11] = pages == 253 ? 0x20 : 0;
        assert(!vflat_map(BASE - 1) && !vflat_map(BASE + flat.size));
        for (u32 i = 0; i < flat.size; i += 4096) {
            access_byte(i);
            if (i) {
                assert(pte[(i - 1) >> 12]);
                access_byte(i - 1);
            }
        }
        access_byte(flat.size - 1);
        access_byte(0);
        access_byte(65535);
        access_byte(65536);
        assert(pte[15] && pte[16]);
        vflat_invalidate();
        fail = BASE + 8192;
        assert(!vflat_map(BASE));
        for (u32 i = 0; i < pages; i++)
            assert(!pte[i]);
        fail = 0;
        access_byte(17);
        /* away: every page of it is the one page, the card is left alone */
        u8 was[256];
        memcpy(was, gr, sizeof was);
        vflat_stand_in(PAGE);
        for (u32 i = 0; i < pages; i++)
            assert(!pte[i]);
        for (u32 i = 0; i < flat.size; i += 4096) {
            if (!pte[i >> 12])
                assert(vflat_map(BASE + i));
            assert(pte[i >> 12] == PAGE);
        }
        assert(!memcmp(was, gr, sizeof was) && index_reg == 0x31);
        vflat_stand_in(0);
        access_byte(17);
        access_byte(flat.size - 1);
        /* operands across the edges of banks, near and far from each other */
        for (u32 a = 4096; a < flat.size - 4096; a += 4096)
            for (u32 b = 4096; b < flat.size - 4096; b += 4096)
                for (u32 d = 0; d < 4; d++)
                    instruction(a - d, b - 2);
        vflat_invalidate();
    }
    return 0;
}
