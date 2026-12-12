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
