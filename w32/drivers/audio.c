/* A wave or MIDI driver. The PC speaker DLL provides both interfaces.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "audio.h"

static const struct audio_host *host;
#define card (*host->play)
#define rec (*host->capture)
#define dbgout host->dbgout
#define env_get host->env_get
#define delay_ms host->delay_ms
#define irq_take host->irq_take
#define irq_give host->irq_give
#define irq_count host->irq_count
#define dma_program host->dma_program
#define dma_program_in host->dma_program_in
#define dma_off host->dma_off
#define dma_off_in host->dma_off_in
#define dma_mask host->dma_mask
#define dma_unmask host->dma_unmask
#define pci_read host->pci_read
#define pci_write host->pci_write
#define pci_find host->pci_find
#define vol_from host->vol_from
#define card_mixer_apply host->card_mixer_apply
#define card_ring_ready host->card_ring_ready
#define card_table host->card_table
#define arb_ports host->arb_ports
#define arb_take host->arb_take
#define arb_give host->arb_give
#define parse_isa_sound host->parse_isa_sound
#define vendor(...) host->vendor(__VA_ARGS__)
#define memset host->memset
#define memmove host->memmove
#define snprintf_ host->snprintf_
#define strncpy_ host->strncpy_
#define strlen host->strlen
#include DRIVER_SOURCE

#ifdef WAVE_DRIVER
EXPORT const void *W98RW_Wave1(const void *services, void *request)
{
    host = services;
    return WAVE_DRIVER.probe() ? &WAVE_DRIVER : NULL;
}
#endif

#ifdef MIDI_DRIVER
EXPORT const void *W98RW_Midi1(const void *services, void *request)
{
    host = services;
#if MIDI_DRIVER == 1
    static const struct midi_driver midi = {
        .msg = fm_msg, .all_off = fm_all_off, .reset = fm_reset, .opl3 = fm_opl3,
        .voices = fm_voices, .get_volume = fm_get_volume, .set_volume = fm_set_volume
    };
    return fm_probe() ? &midi : NULL;
#elif MIDI_DRIVER == 2
    static const struct midi_driver midi = { .put = put };
    return mpu_probe() ? &midi : NULL;
#else
    static const struct midi_driver midi = { .msg = spk_note, .all_off = spk_all_off };
    return &midi;
#endif
}
#endif
