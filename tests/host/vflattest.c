/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t u32, uptr;
typedef uint16_t u16;
typedef uint8_t u8;

/* A DPMI mapping starts on a page, not necessarily on a bank. */
#define BASE 0xb8266000u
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

static int mm_map_user(u32 lin, u32 phys, int writable)
{
    u32 i = (lin - BASE) >> 12;
    assert(!(lin & 4095) && i < pages && writable && !pte[i]);
    assert(phys >= 0xa0000 && phys < 0xb0000);
    if (fail == lin)
        return 0;
    pte[i] = phys;
    return 1;
}

static void mm_unmap_n(u32 lin, u32 n, int release)
{
    u32 i = (lin - BASE) >> 12;
    assert(!release && i < pages && n <= pages - i);
    memset(pte + i, 0, n * sizeof *pte);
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
        vflat_invalidate();
    }
    return 0;
}
