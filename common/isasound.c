/* BLASTER=A220 I5 D1 H5 P330 T6 and W98RW_WSS=A530 I9 D3.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "isasound.h"

struct isa_sound parse_isa_sound(const char *s, enum sound_policy policy)
{
    struct isa_sound cfg = { 0 };
    unsigned seen = 0;
    for (const char *p = s; p && *p; p++) {
        if (p != s && p[-1] != ' ')
            continue;
        enum sound_field field;
        switch (*p & 0xDF) {
        case 'A': field = SOUND_BASE; break;
        case 'I': field = SOUND_IRQ; break;
        case 'D': field = SOUND_DMA8; break;
        case 'H': field = SOUND_DMA16; break;
        case 'P': field = SOUND_MPU; break;
        default: continue;
        }
        unsigned bit = 1u << field;
        if (policy == SOUND_FIRST && (seen & bit))
            continue;
        seen |= bit;
        unsigned base = field == SOUND_BASE || field == SOUND_MPU ? 16 : 10;
        uint32_t value = 0;
        const char *start = ++p;
        while (*p) {
            int c = *p | 0x20;
            if (c >= '0' && c <= '9')
                value = value * base + (c - '0');
            else if (base == 16 && c >= 'a' && c <= 'f')
                value = value * base + (c - 'a' + 10);
            else
                break;
            p++;
        }
        if (p != start) {
            cfg.value[field] = value;
            cfg.valid |= bit;
        }
        if (!*p)
            break;
    }
    return cfg;
}

static int word_is(const char *s, const char *w)
{
    for (; *w; s++, w++)
        if ((*s | 0x20) != (*w | 0x20))
            return 0;
    return *s == ' ';
}

static uint32_t digit(char c, uint32_t base)
{
    uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0')
               : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (uint32_t)((c | 0x20) - 'a' + 10) : 99;
    return d < base ? d : 99;
}

static const char *number(const char *s, uint32_t base, uint32_t *v)
{
    const char *start = s;
    for (*v = 0; digit(*s, base) != 99 && *v < 0x100000; s++)
        *v = *v * base + digit(*s, base);
    return s == start ? 0 : s;
}

int parse_isa_resources(const char *s, struct isa_res *r)
{
    struct isa_res z = { .irq = 0xFF };
    *r = z;
    int what = 0;                   /* 1 IO, 2 IRQ, 3 DMA */
    while (s && *s) {
        while (*s == ' ' || *s == ',')
            s++;
        if (!*s)
            break;
        if (word_is(s, "IO")) { what = 1; s += 3; continue; }
        if (word_is(s, "IRQ")) { what = 2; s += 4; continue; }
        if (word_is(s, "DMA")) { what = 3; s += 4; continue; }
        uint32_t a, b;
        if (!what || !(s = number(s, what == 1 ? 16 : 10, &a)))
            return 0;
        b = a;
        if (what == 1 && *s == '-' && !(s = number(s + 1, 16, &b)))
            return 0;
        if (*s && *s != ' ' && *s != ',')
            return 0;
        if (what == 1 && r->nio < 4 && b >= a && b < 0x10000)
            r->io[r->nio] = (uint16_t)a, r->iolen[r->nio++] = (uint16_t)(b - a + 1);
        else if (what == 2 && a < 16 && r->irq == 0xFF)
            r->irq = (uint8_t)a;
        else if (what == 3 && a < 8 && r->ndma < 2)
            r->dma[r->ndma++] = (uint8_t)a;
        else
            return 0;
    }
    return r->nio != 0;             /* an AdLib (MIDI.INF *PNPB020) has ports only */
}
