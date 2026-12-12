/* ISA sound resources from BLASTER and W98RW_WSS.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef COMMON_ISASOUND_H
#define COMMON_ISASOUND_H
#include <stdint.h>

enum sound_field { SOUND_BASE, SOUND_IRQ, SOUND_DMA8, SOUND_DMA16, SOUND_MPU, SOUND_FIELDS };
struct isa_sound {
    uint32_t value[SOUND_FIELDS];
    unsigned valid;
};

/* WINMM and the sound arbiter use the first occurrence even if malformed.
 * CONFIGMG takes the last occurrence with a numeric value. */
enum sound_policy { SOUND_FIRST, SOUND_LAST_VALID };
struct isa_sound parse_isa_sound(const char *s, enum sound_policy policy);

static inline uint32_t sound_get(const struct isa_sound *cfg, enum sound_field field, uint32_t fallback)
{
    return cfg->valid & (1u << field) ? cfg->value[field] : fallback;
}
#endif
