/* Our WINMM.DLL: multimedia timers, waveOut, mixer, midiOut, PlaySound,
 * mmio, and stubs for the rest. Internal interfaces.
 *
 * The sound card is driven from ring 3 like a DOS game does it (the DPMI
 * client has IOPL 3); the kernel takes the card's IRQ for us and counts it
 * (vendor API 403h-405h, kernel/kdrv.c). The card plays a ring buffer in
 * DOS memory with auto-init DMA; we write ahead of its play position from
 * the program's own calls and waits ("the pump", run from KERNEL32's idle
 * hook and from our API calls) until there are threads for it.
 *
 * WINMM sits in the shared arena: its data is shared by all processes.
 * State that points into a program's memory (wave headers, callbacks)
 * carries that program's pid, and the pump only touches the state of the
 * process it runs in.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINMM_H
#define WINMM_H
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include "../lib/mini.h"

#ifndef MIXER_OBJECTF_HANDLE
#define MIXER_OBJECTF_HANDLE 0x80000000
#endif

/* ---------------------------------------------------------------- core.c */
u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 esi);  /* kernel vendor API, EAX result */
u32 now_ms(void);
DWORD me(void);                         /* current process id */
void pump(void);                        /* service everything of this process */
void pump_soon(void);                   /* there is work: pump from the next wait */
void notify(DWORD cbflags, DWORD_PTR cb, DWORD_PTR inst, HANDLE h, UINT msg,
            DWORD_PTR p1, DWORD_PTR p2);    /* WINMM's DriverCallback */
FARPROC user32(const char *fn);
FARPROC kernel32(const char *fn);
void wide_from(WCHAR *d, const char *s, unsigned n);
void ansi_from(char *d, const WCHAR *s, unsigned n);

/* ------------------------------------------------------------------ sb.c */
struct pcm { u32 rate; u16 bits, ch; };
static inline u32 pcm_frame(const struct pcm *f) { return (u32)f->bits / 8 * f->ch; }

struct card {
    u8 probed, present;
    u8 dsp_major, dsp_minor;
    u16 base, mpu;
    u8 irq, dma8, dma16;
    u8 have_irq;                        /* the kernel counts our IRQ */
    char name[32];
    /* the ring buffer (DOS memory, below 1 MiB, does not cross 64 KiB) */
    u8 *ring;
    u32 ring_phys, ring_size, guard;
    /* the stream playing now */
    u8 open, running, paused, use16;
    DWORD owner;                        /* process that opened it */
    struct pcm hw;
    u32 played;                         /* ring bytes the card took since open */
    u32 written;                        /* ring bytes of data written */
    u32 silenced;                       /* ring is silence or data up to here */
    u32 last_off, irqs_at_start, last_irqs;
    u32 vol_master, vol_wave, vol_midi, vol_cd, vol_line;   /* 0xRRRRLLLL */
    u8 mute;                            /* bit per mixer line */
};
extern struct card card;

int sb_probe(void);                     /* 1 if a card answers */
int sb_supports(const struct pcm *f);   /* plays this format natively */
int sb_open(const struct pcm *f);       /* starts the ring playing silence; 0 = MMSYSERR_NOERROR */
void sb_close(void);
void sb_pause(int on);
void sb_update(void);                   /* card.played from the DMA position and IRQ count */
void sb_mixer_apply(void);              /* card.vol_* and mute to the chip */
u32 ring_space(void);                   /* bytes that may be written after card.written */
void ring_put(const void *src, u32 n);  /* at card.written, wraps; advances it */
void ring_fill_silence(void);           /* silence ahead of written, up to the guard */
u32 ring_resync(void);                  /* after an underrun: written = played + guard; returns the gap */

/* -------------------------------------------------------------- wave.c */
void wave_pump(void);
int wave_busy(void);                    /* this process has a wave device open */
/* ------------------------------------------------------------ timers (core.c) */
int timers_busy(void);
/* ------------------------------------------------------------ sound.c */
void sound_pump(void);
int sound_busy(void);
/* ------------------------------------------------------------ midi.c */
int mpu_probe(void);
#endif
