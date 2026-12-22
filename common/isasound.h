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

/* "IO 220-22F,388-38B,330-331 IRQ 7 DMA 1": a legacy device's resources
 * as DRVINST writes them (the Enum key's Resources value; hex ports,
 * decimal IRQ and DMA). At most 4 port ranges and 2 DMA channels; a port
 * range is required, irq is 0xFF without one. 1 if it reads, else 0. */
struct isa_res {
    uint16_t io[4], iolen[4];
    uint8_t nio, irq, dma[2], ndma;
};
int parse_isa_resources(const char *s, struct isa_res *r);

static inline uint32_t sound_get(const struct isa_sound *cfg, enum sound_field field, uint32_t fallback)
{
    return cfg->valid & (1u << field) ? cfg->value[field] : fallback;
}
#endif
