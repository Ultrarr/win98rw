/* Our WINMM.DLL: multimedia timers, wave and MIDI in and out, the mixer,
 * PlaySound, mmio, MCI, joysticks. Internal interfaces.
 *
 * The sound card is driven from ring 3 like a DOS game does it (the DPMI
 * client has IOPL 3); the kernel takes the card's IRQ for us and counts it
 * (vendor API 403h-405h, kernel/kdrv.c). The card plays a ring buffer in
 * DOS memory with auto-init DMA; we write ahead of its play position in
 * "the pump": on a thread of ours in the program's process, which sleeps
 * until there is something to do (core.c), and in the program's own calls
 * and waits (KERNEL32's idle hook) when that time has come.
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
#include "../lib/vendor.h"                  /* vendor(): the kernel's vendor API */
u32 now_ms(void);
DWORD me(void);                         /* current process id */
void pump(void);                        /* service everything of this process */
void pump_soon(void);                   /* this process has work: its thread looks when it is due */
void pump_later(void);                  /* the same without a thread (yet): from the next wait */
#define NEVER 0xFFFFFFFFu               /* the xxx_next: ms until the pump has work of that kind, at least 1 */
void cb_sync(int on);       /* core.c: callbacks of this thread's calls wait until called */
void notify(DWORD cbflags, DWORD_PTR cb, DWORD_PTR inst, HANDLE h, UINT msg,
            DWORD_PTR p1, DWORD_PTR p2);    /* WINMM's DriverCallback */
FARPROC user32(const char *fn);
FARPROC kernel32(const char *fn);
BOOL post_message(HWND w, UINT m, WPARAM a, LPARAM b);      /* USER32's PostMessageA; FALSE without a window */
void wide_from(WCHAR *d, const char *s, unsigned n);
void ansi_from(char *d, const WCHAR *s, unsigned n);

/* -------------------------------------------------------- card.c */
struct pcm { u32 rate; u16 bits, ch; };
static inline u32 pcm_frame(const struct pcm *f) { return (u32)f->bits / 8 * f->ch; }

#include "../lib/portio.h"

/* One direction of the card: the ring the chip plays (playing) or fills
 * (rec) over and over, in DOS memory (below 1 MiB, not across 64 KiB), and
 * how far it is. */
struct stream {
    u8 in;                              /* 1: recording */
    u8 open, running;
    u8 dma;                             /* the ISA channel in use */
    u8 have_irq;                        /* the kernel counts our IRQ, one for each half of the ring */
    DWORD owner;                        /* process that opened it */
    struct pcm hw;
    u8 *ring;
    u32 ring_phys, ring_size;
    u32 done;                           /* ring bytes the chip took (or wrote) since the start */
    u32 last_off, irqs_at_start;
};
extern struct stream playing, rec;

/* A sound chip's driver: runs a stream's ring over and over and says
 * where it is. */
struct drv {
    const char *id;                     /* for W98RW_SOUND=: sb, wss, ac97, spk */
    u8 records, duplex;                 /* it records; also while it plays */
    u8 bound;                           /* it plays with handles of the process that opened the card (playing.owner) */
    int (*probe)(void);                 /* finds the chip, fills card; 1 if found */
    int (*supports)(const struct pcm *f, int in);
    int (*start)(struct stream *s);     /* format s->hw, from the ring's start; MMSYSERR_* */
    void (*stop)(struct stream *s);
    /* byte offset in the ring the chip is at; NULL: s->dma's count says */
    u32 (*pos)(struct stream *s);
    /* halves finished since the start, if the chip counts them; NULL: by
     * the IRQ of s->have_irq, if set */
    int (*halves)(struct stream *s, u32 *n);
    void (*pause)(int on);              /* playing */
    void (*mixer)(void);                /* card.vol and mute to the chip */
    /* bytes of the ring before pos() that the hardware has not played yet
     * (a driver that is handed pieces ahead of its hardware), or NULL */
    u32 (*ahead)(void);
    /* waveOutReset: drops what the driver holds ahead of the hardware, or
     * NULL (it plays out) */
    void (*reset)(void);
};
extern const struct drv sb_drv, wss_drv, ac97_drv, spk_drv;
extern struct drv drv16_drv;            /* drv16.c: a native 16-bit Windows 98 driver */
#include "../lib/sndshare.h"
extern struct sndshare share;           /* sndapi.c: the processes with DirectSound open; .open: they have the ring */
extern u8 *drv16_primary;               /* VxD's ring while DirectSound owns it */
int drv16_open_primary(const struct pcm *f);
int drv16_reformat(const struct pcm *f);    /* 1: done, 0: it stays as it was, -1: close it and open it again */
int card_reformat(const struct pcm *f);     /* the same */
/* an operation (W98RW_DS_*) on the VxD's own sound buffers; out: EBX, ECX, EDX */
u32 drv16_buf(u32 op, u32 name, u32 d, u32 s, u32 out[3]);
int drv16_lock_primary(u32 off, u32 nb);
void drv16_unlock_primary(void);
void drv16_unload(void);
VOID WINAPI W98RW_ProcessEnd(DWORD pid);            /* wave.c */
extern struct drv wdm_drv;              /* wdm.c */

enum { VOL_MASTER, VOL_WAVE, VOL_MIDI, VOL_CD, VOL_LINE, NLINES };   /* the mixer's lines */

struct card {
    u8 probed, present;
    u8 probing;                         /* card_probe is starting a driver, which may call WINMM */
    const struct drv *drv;
    char name[40];
    char out_name[40], in_name[40];     /* the wave devices' own names (a native driver's), "" if none: "<name> Wave Out/In" */
    u16 mid, pid_wave, pid_mixer;       /* for the caps */
    u8 max_ch;                          /* 1 or 2 */
    u8 mix_steps;                       /* volume steps of the mixer, 0 if none */
    u8 dsp_major, dsp_minor;            /* sb.c */
    u8 ess;                             /* sb.c: ESS AudioDrive in its own mode */
    u16 ess_id;                         /* 1688, 1869, 1879... */
    u16 base, mpu, io2;
    u8 irq, dma8, dma16;
    u32 pci;                            /* bus << 8 | dev << 3 | fn, PCI chips */
    u8 paused;
    /* the data in the ring that plays */
    u32 guard;                          /* bytes before the chip's position that are not written */
    u32 written;                        /* ring bytes of data written */
    u32 silenced;                       /* ring is silence or data up to here */
    u32 vol[NLINES];                    /* 0xRRRRLLLL */
    u8 mute;                            /* bit per line */
};
extern struct card card;

/* one sample of 8-bit (unsigned) or 16-bit PCM as 16 bits */
static inline int pcm_smp(const u8 *p, int bits) { return bits == 8 ? (p[0] - 128) * 256 : *(const short *)p; }
/* The volume of a backend whose driver has no mixer of its own: nb bytes
 * of the playing format from src to d, scaled by the master and wave
 * lines the hardware does not do (hw_vol and hw_mute: a bit for each it
 * does). 0: they are at full volume, nothing was copied */
int card_scale(u8 *d, const u8 *src, u32 nb, u8 hw_vol, u8 hw_mute);

int card_probe(void);                   /* 1 if a card answers */
extern u32 card_next;                   /* the driver its search goes on with (0 again when a driver is unloaded) */
void card_ahead(void);                  /* its search with waits that let others run */
void drv16_files_ahead(void);
/* First in an exported function that will look for the card, with nothing
 * held or changed yet: card_ahead if the program's own code called it */
#define CARD_AHEAD() ((u32)__builtin_return_address(0) < 0xB8000000u && !card.probed ? (code_ahead(card_ahead, 2), card_ahead()) : (void)0)
void arb_ports(u32 base, u32 n);        /* the card's ports, for the kernel's arbiter */
int arb_take(void);                     /* 0: a DOS VM has the card */
void arb_give(void);
int card_supports(const struct pcm *f); /* plays this format natively */
int card_open(const struct pcm *f, int directsound);     /* starts the ring playing silence; 0 = MMSYSERR_NOERROR */
void card_close(void);
void card_pause(int on);
void stream_update(struct stream *s);    /* s->done from the chip's position */
u32 card_heard(void);                   /* playing.done less what a driver holds ahead of its hardware */
void card_mixer_apply(void);            /* card.vol and mute to the chip */
u32 ring_space(void);                   /* bytes that may be written after card.written */
void ring_put(const void *src, u32 n);  /* at card.written, wraps; advances it */
void ring_fill_silence(void);           /* silence ahead of written, up to the guard */
u32 ring_resync(void);                  /* after an underrun: written = played + guard; returns the gap */
int rec_card_supports(const struct pcm *f);    /* records this format natively */
int rec_claim(void);                    /* the recording side for this process; MMSYSERR_* */
void rec_release(void);
int rec_card_start(const struct pcm *f);    /* the chip records into rec.ring from its start */
void rec_card_stop(void);

/* for the drivers */
int env_get(const char *name, char *b, u32 n);
struct ackop { u8 op, pad; u16 port; u32 val; };            /* kernel IRQ acknowledge program */
int irq_take(u8 irq, const struct ackop *ops, u32 n);       /* the kernel counts it for us */
void stream_irq(struct stream *s, const struct ackop *ops, u32 n);     /* the card's IRQ for s; n 0: given back */
void irq_give(u8 irq);
u32 irq_count(u8 irq);
void dma_program(int ch, u32 phys, u32 len, int in);        /* ISA, auto-init; in: device to memory */
u32 dma_off(int ch, u32 size);          /* byte offset in a ring of size bytes */
void dma_mask(int ch);
void dma_unmask(int ch);
u32 pci_read(u32 dev, u8 reg);          /* config space, 32 bits */
void pci_write(u32 dev, u8 reg, u32 v);
int pci_find(const u32 *ids, u32 *dev, u32 *id);   /* vendor | device << 16 from a 0-ended list */
u32 vol_from(u32 l, u32 r, int bits);   /* chip levels to 0xRRRRLLLL */
int card_ring_ready(void);               /* the ring allocated (drivers probing with it) */
u8 *card_table(u32 *phys);              /* 4 KiB of DOS memory after the ring */
void delay_ms(u32 ms);

/* ----------------------------------------------------------- headers.c */
/* A wave stream, playing (wave.c) or recording (wavein.c). "Card" is the
 * format the card has, "app" the program's. */
struct wave {
    u32 magic;
    DWORD pid;
    struct pcm app, hw;
    u32 app_frame, hw_frame;
    DWORD cbflags;
    DWORD_PTR cb, inst;
    WAVEHDR *head, *tail;               /* queued, in the program's memory */
    u32 step, ph;                       /* rate conversion: source frames per frame made, 16.16; the phase */
    int prev[2];                        /* the source frame before the one being converted */
    /* playing */
    WAVEHDR *cur;                       /* being copied into the ring */
    u32 cur_off;
    WAVEHDR *loop;                      /* WHDR_BEGINLOOP header of the loop running */
    DWORD loops_left;
    u32 gaps, pos_base;                 /* ring bytes not of the program's data */
    u32 app_fed;                        /* app frames into the ring since the open or reset */
    u8 paused;
    /* recording */
    u8 running;
    u32 read;                           /* rec.done up to which we took the data */
    u32 run_start;                      /* rec.done when this run started */
    u32 pos_before;                     /* app frames of the runs before (since open or reset) */
    u32 lost;                           /* ring bytes the program did not take in time */
};
#define WAVE_DONE 64                    /* headers given back at once */
void wave_init(struct wave *w, u32 magic, const struct pcm *app, const struct pcm *hw, DWORD_PTR cb, DWORD_PTR inst,
               DWORD flags);
MMRESULT wave_prepare(WAVEHDR *p, UINT n, int on);  /* or unprepare; MMSYSERR_* */
MMRESULT wave_check(const WAVEHDR *p, UINT n);
void wave_queue(struct wave *w, WAVEHDR *p);
WAVEHDR *wave_pop(struct wave *w);
void wave_deliver(struct wave *w, UINT msg, WAVEHDR **done, u32 n);
void wave_return_all(struct wave *w, UINT msg);
MMRESULT wave_position(const struct wave *w, u32 frames, MMTIME *t);
void wave_caps(WAVEOUTCAPSA *c, UINT id, const char *own, const char *kind, int (*ok)(const struct pcm *));
MMRESULT caps_copy(void *to, UINT n, const void *caps, u32 size);
MMRESULT caps_wide(MMRESULT r, void *to, UINT n, const void *caps, u32 size);
MMRESULT id_answer(int ok, UINT *id, UINT v);       /* xxxGetID */
MMRESULT midi_prepare(MIDIHDR *p, UINT n);
MMRESULT midi_unprepare(MIDIHDR *p);
/* -------------------------------------------------------------- wave.c */
void wave_pump(void);
int wave_busy(void);                    /* this process has a wave device open */
u32 wave_next(void);
u32 ring_look(const struct stream *s);  /* the same for a ring: how long it may go on alone */
int pick_format(const struct pcm *a, struct pcm *hw, int (*ok)(const struct pcm *));  /* nearest the card has */
int pcm_of(const WAVEFORMATEX *f, struct pcm *p);
/* ------------------------------------------------------------ wavein.c */
void wavein_pump(void);
int wavein_busy(void);
u32 wavein_next(void);
void wavein_process_end(DWORD pid);
/* ------------------------------------------------------------ timers (core.c) */
void timer_pump(void);
int timers_busy(void);
/* ------------------------------------------------------------ sound.c */
void sound_pump(void);
int sound_busy(void);
/* what each file drops when a process ends (W98RW_ProcessEnd, wave.c) */
void ext_process_end(DWORD pid);        /* sndapi.c */
void cbq_process_end(DWORD pid);        /* core.c */
void timers_process_end(DWORD pid);
void sound_process_end(DWORD pid);
void midi_process_end(DWORD pid);
void mci_process_end(DWORD pid);        /* mciseq.c */
void driver_process_end(DWORD pid);     /* driver.c */
/* ------------------------------------------------------------ midi.c */
int mpu_probe(void);
void midi_long(HMIDIOUT h, const u8 *d, u32 n);     /* a system exclusive, at once */
/* ------------------------------------------------------------ mstream.c */
struct mstrm;
struct mstrm *mstream_of(HANDLE h);     /* a MIDI stream's handle, else NULL */
HMIDIOUT mstream_out(struct mstrm *s);
int streams_busy(void);
u32 streams_next(void);
void stream_pump(void);
void streams_process_end(DWORD pid);
/* ------------------------------------------------------------ spk.c */
void spk_note(u8 s, u8 d1, u8 d2);     /* a MIDI channel message: one note at a time */
void spk_all_off(void);
/* MIDI on a WDM driver's MIDI pin (wdm.c): the device, then the
 * handles of the process that opened it */
int wdm_midi_probe(void);               /* 1: there is one */
const char *wdm_midi_name(void);
u32 wdm_midi_tech(void);                /* MOD_FMSYNTH, MOD_MIDIPORT, ... */
u32 wdm_midi_voices(void);
int wdm_midi_has_volume(void);
int wdm_midi_open(void);                /* MMSYSERR_* */
void wdm_midi_close(void);
void wdm_midi_send(const u8 *b, u32 n);
void wdm_midi_set_volume(u32 v);        /* 0xRRRRLLLL */
u32 wdm_midi_get_volume(void);
/* MIDI output devices of a native 16-bit driver (drv16.c, modMessage) */
int n16_midi_count(void);               /* 0 unless the native backend plays */
void n16_midi_caps(int i, MIDIOUTCAPSA *c);
int n16_midi_open(int i);               /* MMSYSERR_* */
void n16_midi_close(int i);
void n16_midi_drop(int i);
void n16_midi_short(int i, u32 m);      /* a whole message, status first */
int n16_midi_long(int i, const u8 *d, u32 n);
void n16_midi_reset(int i);
int n16_midi_get_volume(int i, u32 *v);
int n16_midi_set_volume(int i, u32 v);
u32 n16_midi_message(int i, u32 m, u32 a, u32 b);
/* MIDI input devices of a native 16-bit driver (drv16.c, midMessage) */
int n16_midiin_count(void);
void n16_midiin_caps(int i, MIDIINCAPSA *c);
int n16_midiin_open(int i, u16 hdev);   /* MMSYSERR_*; input comes to midiin_from_driver */
int n16_midiin_close(int i);
int n16_midiin_start(int i);
int n16_midiin_stop(int i);
int n16_midiin_reset(int i);
u32 n16_midiin_add(int i, void *data, u32 len, int *err);  /* the 16:16 header the driver has */
int n16_midiin_done(int i, u32 hp);     /* bytes recorded in a header given back */
u32 n16_midiin_message(int i, u32 m, u32 a, u32 b);
/* ------------------------------------------------------------ midiin.c */
void WINAPI midiin_from_driver(u16 hdev, u16 msg, u32 user, u32 p1, u32 p2);
void midiin_pump(void);
int midiin_busy(void);
void midiin_process_end(DWORD pid);
/* ------------------------------------------------------------ fm.c */
int fm_probe(void);
int fm_voices(void);
int fm_opl3(void);
void fm_reset(void);
void fm_all_off(void);
void fm_msg(u8 s, u8 d1, u8 d2);
void fm_set_volume(u32 v);
u32 fm_get_volume(void);
#endif
