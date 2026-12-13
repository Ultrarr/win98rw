/* WINMM owns the card, the recording stream and the hardware services.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../winmm/winmm.h"
#include "../../common/isasound.h"

struct audio_host {
    struct card *play;
    struct rec *capture;
    __typeof__(&dbgout) dbgout;
    __typeof__(&env_get) env_get;
    __typeof__(&delay_ms) delay_ms;
    __typeof__(&irq_take) irq_take;
    __typeof__(&irq_give) irq_give;
    __typeof__(&irq_count) irq_count;
    __typeof__(&dma_program) dma_program;
    __typeof__(&dma_program_in) dma_program_in;
    __typeof__(&dma_off) dma_off;
    __typeof__(&dma_off_in) dma_off_in;
    __typeof__(&dma_mask) dma_mask;
    __typeof__(&dma_unmask) dma_unmask;
    __typeof__(&pci_read) pci_read;
    __typeof__(&pci_write) pci_write;
    __typeof__(&pci_find) pci_find;
    __typeof__(&vol_from) vol_from;
    __typeof__(&card_mixer_apply) card_mixer_apply;
    __typeof__(&card_ring_ready) card_ring_ready;
    __typeof__(&card_table) card_table;
    __typeof__(&arb_ports) arb_ports;
    __typeof__(&arb_take) arb_take;
    __typeof__(&arb_give) arb_give;
    __typeof__(&parse_isa_sound) parse_isa_sound;
    __typeof__(&vendor) vendor;
    __typeof__(&memset) memset;
    __typeof__(&memmove) memmove;
    __typeof__(&snprintf_) snprintf_;
    __typeof__(&strncpy_) strncpy_;
    __typeof__(&strlen) strlen;
};
extern const struct audio_host audio_services;

struct midi_driver {
    void (*msg)(u8, u8, u8);
    void (*all_off)(void);
    void (*reset)(void);
    int (*opl3)(void);
    int (*voices)(void);
    u32 (*get_volume)(void);
    void (*set_volume)(u32);
    void (*put)(u8);
};
