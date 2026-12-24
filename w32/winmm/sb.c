/* Sound Blaster 2.0, Pro and 16 (and compatibles in their SB modes), and
 * ESS AudioDrive chips (ES688, ES1688, ES18xx) in their own extended mode.
 *
 * The Sound Blaster is programmed as Creative's hardware programming guide
 * documents it: DSP reset and version, sample rate or time constant,
 * 8-bit and 16-bit auto-init DMA on the ring, the mixer chip.
 *
 * ESS chips answer as a DSP 3.01 (SB Pro) and identify themselves to
 * command E7h. In extended mode (command C6h) their "Audio 1" channel
 * plays 8 or 16 bits, mono or stereo, up to 48 kHz on the 8-bit DMA
 * channel, set up through the controller registers A0h-BFh (ESS data
 * sheets; Linux's es1688 and es18xx drivers for the details).
 *
 * The kernel takes the card's IRQ and counts it (one per half ring); the
 * position comes from the DMA controller's count register.
 *
 * Recording goes the same way the other direction (DSP commands for
 * input, the DMA channel writing memory), one direction at a time: the
 * DSP of these chips plays or records.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../../common/isasound.h"

/* ---------------------------------------------------------------- DSP */

static int dsp_write(u8 v)
{
    for (u32 i = 0; i < 100000; i++)
        if (!(inb(card.base + 0xC) & 0x80)) {
            outb(card.base + 0xC, v);
            return 1;
        }
    return 0;
}

static int dsp_read(void)
{
    for (u32 i = 0; i < 100000; i++)
        if (inb(card.base + 0xE) & 0x80)
            return inb(card.base + 0xA);
    return -1;
}

/* reset; ESS chips take 3 (also resets their extended state) and go back
 * to extended mode with C6h */
static int dsp_reset(void)
{
    outb(card.base + 6, card.ess ? 3 : 1);
    for (int i = 0; i < 16; i++)        /* at least 3 microseconds */
        (void)inb(card.base + 6);
    outb(card.base + 6, 0);
    for (int i = 0; i < 64; i++)
        if (dsp_read() == 0xAA) {
            if (card.ess)
                dsp_write(0xC6);
            return 1;
        }
    return 0;
}

static u8 mix_read(u8 r) { outb(card.base + 4, r); return inb(card.base + 5); }
static void mix_write(u8 r, u8 v) { outb(card.base + 4, r); outb(card.base + 5, v); }

/* ESS controller registers, through the DSP */
static void ess_write(u8 r, u8 v) { dsp_write(r); dsp_write(v); }
static u8 ess_read(u8 r)
{
    dsp_write(0xC0);
    dsp_write(r);
    int v = dsp_read();
    return v < 0 ? 0 : (u8)v;
}

/* ----------------------------------------------------------- probing */

/* The SB16 mixer's levels are 2 dB apart, so a volume is not its top five
 * bits: half of it would be 32 dB down. This is the level Windows 98 SE's
 * SB16 driver writes for each 800h of a volume (measured: auxSetVolume
 * and the mixer's registers 30h-39h; docs/testing/sound.md). */
static const u8 sb16_level[32] = {
    0, 12, 16, 18, 20, 21, 22, 23, 24, 25, 25, 26, 26, 27, 27, 27,
    28, 28, 28, 29, 29, 29, 30, 30, 30, 30, 30, 31, 31, 31, 31, 31,
};

/* the lowest volume that gives register value r (levels between two of
 * the curve count as the lower one) */
static u32 sb16_volume(u8 r)
{
    u32 n = 0;
    while (n < 31 && sb16_level[n + 1] <= r >> 3)
        n++;
    while (n && sb16_level[n - 1] == sb16_level[n])
        n--;
    return n == 27 ? 0xFFFF : n << 11;
}

static const u8 sbpro_reg[NLINES] = { 0x22, 0x04, 0x26, 0x28, 0x2E };   /* the SB Pro mixer's levels */

static void sb_mixer(void);

static u32 sb16_read(u8 reg)
{
    u8 l = mix_read(reg), r = mix_read((u8)(reg + 1));
    return sb16_volume(l) | sb16_volume(r) << 16;
}

static void read_mixer(void)
{
    if (card.dsp_major >= 4) {
        /* The first time in a session every line starts half way up, as in
         * SE: the chip itself starts with CD and line in silent. The atom
         * outlives WINMM, which goes when the last program with sound
         * ends; after that the registers hold what was set. */
        static const char mark[] = "W98RW_SB16_MIXER";
        if (!GlobalFindAtomA(mark)) {
            GlobalAddAtomA(mark);
            for (int i = 0; i < NLINES; i++)
                card.vol[i] = 0x80008000u;
            sb_mixer();
            return;
        }
        for (int i = 0; i < NLINES; i++)
            card.vol[i] = sb16_read((u8)(0x30 + i * 2));
    } else if (card.dsp_major == 3) {
        /* SB Pro: levels in bits 7-5 and 3-1; ESS: whole nibbles */
        for (int i = 0; i < NLINES; i++) {
            u8 m = mix_read(sbpro_reg[i]);
            card.vol[i] = card.ess ? vol_from(m >> 4, m & 15, 4) : vol_from(m >> 5, (m >> 1) & 7, 3);
        }
    } else {
        memset(card.vol, 0xFF, sizeof card.vol);
    }
}

/* ESS: E7h answers 68h 8xh. ES18xx chips also give their number from
 * mixer register 40h, read twice (then twice more for their control
 * port). */
static void ess_identify(void)
{
    if (!dsp_write(0xE7))
        return;
    int hi = dsp_read(), lo = hi < 0 ? -1 : dsp_read();
    if (hi != 0x68 || lo < 0 || (lo & 0xF0) != 0x80) {
        dsp_reset();
        return;
    }
    card.ess = 1;
    card.ess_id = (lo & 0x0F) < 8 ? 0x688 : 0x1688;
    if (card.ess_id == 0x1688) {
        outb(card.base + 4, 0x40);
        u8 a = inb(card.base + 5), b = inb(card.base + 5);
        if (a != b) {
            card.ess_id = (u16)(a << 8 | b);
            (void)inb(card.base + 5);
            (void)inb(card.base + 5);
        }
    }
    dsp_reset();                        /* into extended mode */
}

/* the ES18xx with the 793.8/768 kHz sample rate clocks */
static int ess_new_rate(void) { return card.ess_id == 0x1869 || card.ess_id == 0x1878 || card.ess_id == 0x1879; }

/* Yamaha DS-XG (YMF724/740/744/754, PCI: the VAIO Z505 and C1 notebooks)
 * emulates an SB Pro when the BIOS turns its legacy audio on (PCI config
 * 40h bit 0); the port, IRQ and DMA it chose are in its configuration
 * registers (as Linux's ymfpci driver reads them). Its own mode needs
 * Yamaha's DSP microcode and is not done; with legacy audio off it stays
 * silent. Returns 1 if a DS-XG with legacy audio on was found. */
static int dsxg_legacy(int have_env)
{
    static const u32 ids[] = { 0x00041073, 0x000D1073, 0x000A1073, 0x000C1073, 0x00101073, 0x00121073, 0 };
    u32 dev, id;
    if (!pci_find(ids, &dev, &id))
        return 0;
    u32 leg = pci_read(dev, 0x40) & 0xFFFF, eleg = pci_read(dev, 0x40) >> 16;
    u16 devid = (u16)(id >> 16);
    int newer = devid == 0x0010 || devid == 0x0012;       /* 744/754: ports in their own registers */
    snprintf_(card.name, sizeof card.name, "Yamaha DS-XG YMF7%02x", devid == 0x0004 || devid == 0x000D ? 24
              : devid == 0x000A || devid == 0x000C ? 40 : devid == 0x0010 ? 44 : 54);
    if (!(leg & 1) || (leg & 0x8000)) {
        dbgout("winmm: %s with its SB Pro emulation off (turn on legacy audio in the BIOS)\n", card.name);
        card.name[0] = 0;
        return 0;
    }
    if (!have_env) {
        u32 sb = newer ? pci_read(dev, 0x60) >> 16 & 0xFFFF : 0x220 + ((eleg >> 2) & 3) * 0x20;
        static const u8 irqs[8] = { 5, 7, 9, 10, 11, 5, 5, 5 };
        static const u8 dmas[4] = { 0, 1, 1, 3 };
        card.base = (u16)(sb ? sb : 0x220);
        card.irq = irqs[(leg >> 8) & 7];
        card.dma8 = card.dma16 = dmas[(leg >> 6) & 3];
    }
    return 1;
}

static int sb_probe(void)
{
    char b[96];
    int have_env = env_get("BLASTER", b, sizeof b);
    struct isa_sound cfg = parse_isa_sound(b, SOUND_FIRST);
    card.base = (u16)sound_get(&cfg, SOUND_BASE, 0x220);
    card.irq = (u8)sound_get(&cfg, SOUND_IRQ, 5);
    card.dma8 = (u8)sound_get(&cfg, SOUND_DMA8, 1);
    card.dma16 = (u8)sound_get(&cfg, SOUND_DMA16, card.dma8);
    card.mpu = (u16)sound_get(&cfg, SOUND_MPU, 0x330);
    card.ess = 0;
    card.name[0] = 0;
    int dsxg = dsxg_legacy(have_env);
    if (!dsp_reset() || !dsp_write(0xE1))
        return 0;
    int maj = dsp_read(), min = dsp_read();
    if (maj < 2 || min < 0)
        return 0;                       /* DSP 1.x has no auto-init DMA */
    card.dsp_major = (u8)maj;
    card.dsp_minor = (u8)min;
    if (maj == 3)
        ess_identify();
    if (maj >= 4 && !have_env) {        /* the SB16 tells its resources */
        u8 i = mix_read(0x80), d = mix_read(0x81);
        card.irq = i & 1 ? 2 : i & 2 ? 5 : i & 4 ? 7 : i & 8 ? 10 : 5;
        card.dma8 = d & 1 ? 0 : d & 2 ? 1 : d & 8 ? 3 : 1;
        card.dma16 = d & 0x20 ? 5 : d & 0x40 ? 6 : d & 0x80 ? 7 : card.dma8;
    }
    if (card.irq == 2)
        card.irq = 9;
    if (card.dma16 < 4)
        card.dma16 = card.dma8;
    card.max_ch = maj >= 3 ? 2 : 1;
    card.mix_steps = maj >= 4 ? 32 : card.ess ? 16 : maj == 3 ? 8 : 0;
    if (card.ess) {
        snprintf_(card.name, sizeof card.name, "ESS AudioDrive ES%x", card.ess_id);
        card.mid = MM_ESS;
        card.pid_wave = MM_ESS_AMWAVEOUT;
        card.pid_mixer = MM_ESS_MIXER;
    } else {
        if (dsxg)
            strncpy_(card.name + strlen(card.name), " (SB Pro)", sizeof card.name - strlen(card.name));
        else
            strncpy_(card.name, maj >= 4 ? "Sound Blaster 16" : maj == 3 ? "Sound Blaster Pro" : "Sound Blaster 2.0",
                     sizeof card.name);
        card.mid = MM_CREATIVE;
        card.pid_wave = maj >= 4 ? MM_CREATIVE_SBP16_WAVEOUT : maj == 3 ? MM_CREATIVE_SBPRO_WAVEOUT
                                                                         : MM_CREATIVE_SB20_WAVEOUT;
        card.pid_mixer = maj >= 4 ? MM_CREATIVE_SB16_MIXER : MM_CREATIVE_SBPRO_MIXER;
    }
    read_mixer();
    dbgout("winmm: %s at %x, IRQ %u, DMA %u/%u, DSP %u.%02u\n", card.name, card.base, card.irq,
           card.dma8, card.dma16, card.dsp_major, card.dsp_minor);
    return 1;
}

static int sb_supports(const struct pcm *f, int in)
{
    if (card.ess)
        return f->rate <= 48000;
    if (card.dsp_major >= 4)
        return f->rate >= (in ? 5000u : 0u) && f->rate <= 44100;
    if (f->bits != 8)
        return 0;
    if (card.dsp_major == 3)            /* SB Pro: stereo up to 22.05 kHz */
        return f->ch == 1 ? f->rate <= 44100 : f->rate >= 11025 && f->rate <= 22050;
    return f->ch == 1 && f->rate <= (card.dsp_minor ? 44100u : in ? 13000u : 22050u);
}

/* ----------------------------------------------------------- stream */

/* ESS Audio 1: rate, filter, format, count, then the DMA starts; in:
 * as the ADC (B8h bit 3) with the DMA writing memory (bit 1) */
static void ess_start(const struct pcm *f, u32 half, int in)
{
    u32 rate = f->rate, v;
    if (ess_new_rate()) {               /* 793.8 kHz / (128 - v) or 768 kHz / (256 - v) */
        u32 d1 = (793800 + rate / 2) / rate, d2 = (768000 + rate / 2) / rate;
        if (d1 < 1) d1 = 1;
        if (d1 > 128) d1 = 128;
        if (d2 < 1) d2 = 1;
        if (d2 > 128) d2 = 128;
        u32 e1 = 793800 / d1 > rate ? 793800 / d1 - rate : rate - 793800 / d1;
        u32 e2 = 768000 / d2 > rate ? 768000 / d2 - rate : rate - 768000 / d2;
        v = e1 <= e2 ? 128 - d1 : 256 - d2;
    } else if (rate > 22000) {          /* 795.5 kHz / (256 - v), v >= 80h */
        u32 d = (795500 + rate / 2) / rate;
        v = 256 - (d > 128 ? 128 : d);
    } else {                            /* 397.7 kHz / (128 - v) */
        u32 d = (397700 + rate / 2) / rate;
        v = 128 - (d > 128 ? 128 : d);
    }
    u32 filt = 256 - 143200000u / (656 * rate);   /* the low-pass filter clock */
    u32 count = 0x10000 - half;
    int st = f->ch == 2, w16 = f->bits == 16;
    ess_write(0xB8, in ? 0x0E : 0x04);  /* auto-init, direction, stopped */
    ess_write(0xA8, (u8)((ess_read(0xA8) & ~3u) | (st ? 1 : 2)));
    ess_write(0xB9, 2);                 /* demand transfer, 4 bytes per request */
    ess_write(0xA1, (u8)v);
    ess_write(0xA2, (u8)filt);
    ess_write(0xA4, (u8)count);
    ess_write(0xA5, (u8)(count >> 8));
    ess_write(0xB6, w16 ? 0x00 : 0x80); /* signed 16, unsigned 8 */
    ess_write(0xB7, w16 ? 0x71 : 0x51);
    ess_write(0xB7, (u8)(0x90 | (st ? 0x08 : 0x40) | (w16 ? 0x24 : 0)));
    u8 irqsel = card.irq == 9 ? 0 : card.irq == 5 ? 1 : card.irq == 7 ? 2 : card.irq == 10 ? 3 : 0;
    u8 dmasel = card.dma8 == 0 ? 1 : card.dma8 == 1 ? 2 : card.dma8 == 3 ? 3 : 0;
    if (card.ess_id <= 0x1688) {        /* ES688/ES1688 route IRQ and DMA here; ES18xx by PnP */
        ess_write(0xB1, (u8)(0x50 | irqsel << 2));
        ess_write(0xB2, (u8)(0x50 | dmasel << 2));
    } else {
        ess_write(0xB1, (u8)((ess_read(0xB1) & 0x0F) | 0x50));
        ess_write(0xB2, (u8)((ess_read(0xB2) & 0x0F) | 0x50));
    }
    dsp_write(in ? 0xD3 : 0xD1);        /* DAC on (off while recording) */
    ess_write(0xB8, in ? 0x0F : 0x05);  /* go */
}

/* a DSP command with a 16-bit argument, low byte first */
static void dsp_command(u8 c, u32 v)
{
    dsp_write(c);
    dsp_write((u8)v);
    dsp_write((u8)(v >> 8));
}

static int sb_start(struct stream *s)
{
    const struct pcm *f = &s->hw;
    int use16 = f->bits == 16 && !card.ess, stereo = f->ch == 2;
    s->dma = use16 ? card.dma16 : card.dma8;

    /* the kernel acknowledges the DSP's interrupt for us and counts it */
    struct ackop ack[2] = { { 1, 0, (u16)(card.base + 0xE), 0 }, { 1, 0, (u16)(card.base + 0xF), 0 } };
    stream_irq(s, ack, card.dsp_major >= 4 ? 2 : 1);

    u32 half = s->ring_size / 2;
    dsp_reset();
    dma_program(s->dma, s->ring_phys, s->ring_size, s->in);
    if (card.ess) {
        ess_start(f, half, s->in);
    } else if (card.dsp_major >= 4) {
        if (s->in) {                    /* from microphone, CD and line on both sides */
            mix_write(0x3D, 0x15);
            mix_write(0x3E, 0x0B);
        }
        dsp_write(s->in ? 0x42 : 0x41); /* the rate, high byte first */
        dsp_write((u8)(f->rate >> 8));
        dsp_write((u8)f->rate);
        dsp_write((u8)((use16 ? 0xB6 : 0xC6) | (s->in ? 8 : 0)));       /* auto-init, FIFO on; A/D */
        dsp_command((u8)((stereo ? 0x20 : 0) | (use16 ? 0x10 : 0)), (use16 ? half / 2 : half) - 1);
    } else {
        u32 rate = f->ch * f->rate;
        dsp_write(s->in ? 0xD3 : 0xD1); /* speaker on, off while recording */
        if (card.dsp_major == 3 && s->in) {
            mix_write(0x0C, (u8)(mix_read(0x0C) & ~0x06u));     /* source: microphone */
            dsp_write(stereo ? 0xA8 : 0xA0);                    /* stereo or mono input */
        } else if (card.dsp_major == 3) {
            mix_write(0x0E, (u8)((mix_read(0x0E) & ~2u) | (stereo ? 2 : 0)));
        }
        dsp_write(0x40);                /* time constant */
        dsp_write((u8)(256 - 1000000 / rate));
        dsp_command(0x48, half - 1);    /* block size; then auto-init, high speed or normal */
        dsp_write(s->in ? (rate > 13000 ? 0x98 : 0x2C) : rate > 23000 ? 0x90 : 0x1C);
    }
    return MMSYSERR_NOERROR;
}

static void sb_stop(struct stream *s)
{
    int use16 = s->dma != card.dma8;
    if (card.ess) {
        ess_write(0xB8, s->in ? 0x0E : 0x04);   /* stop the DMA */
        if (!s->in)
            dsp_write(0xD3);
    } else if (card.dsp_major >= 4) {
        dsp_write(use16 ? 0xD5 : 0xD0); /* pause, then end auto-init */
        dsp_write(use16 ? 0xD9 : 0xDA);
    }
    dsp_reset();                        /* also leaves high-speed mode */
    if (card.dsp_major < 4 && !card.ess && !s->in)
        dsp_write(0xD3);                /* speaker off */
    else if (card.dsp_major == 3 && !card.ess)
        dsp_write(0xA0);                /* back to mono input */
    dma_mask(s->dma);
    stream_irq(s, NULL, 0);
}

/* Pause: the SB16 has commands for it; older DSPs (and the ESS in demand
 * mode) stop when their DMA channel is masked. */
static void sb_pause(int on)
{
    int use16 = playing.dma != card.dma8;
    if (card.dsp_major >= 4)
        dsp_write(on ? (use16 ? 0xD5 : 0xD0) : (use16 ? 0xD6 : 0xD4));
    else if (on)
        dma_mask(playing.dma);
    else
        dma_unmask(playing.dma);
}

/* ------------------------------------------------------------- mixer */

static u8 lvl(u32 v, int bits) { return (u8)((v & 0xFFFF) >> (16 - bits)); }

static void sb_mixer(void)
{
    if (card.dsp_major < 3)
        return;
    u32 v[NLINES];
    for (int i = 0; i < NLINES; i++)
        v[i] = card.mute & 1u << i ? 0 : card.vol[i];
    if (card.dsp_major >= 4) {
        for (int i = 0; i < NLINES; i++) {
            mix_write((u8)(0x30 + i * 2), (u8)(sb16_level[lvl(v[i], 5)] << 3));
            mix_write((u8)(0x31 + i * 2), (u8)(sb16_level[lvl(v[i] >> 16, 5)] << 3));
        }
        return;
    }
    /* SB Pro takes bits 7-5 and 3-1 of a nibble each; the ESS the whole
     * nibble */
    for (int i = 0; i < NLINES; i++)
        mix_write(sbpro_reg[i], (u8)(lvl(v[i], 4) << 4 | lvl(v[i] >> 16, 4)));
    if (card.ess && card.ess_id >= 0x1869) {
        /* ES18xx: the master also has hardware volume registers (6 bits,
         * bit 6 mutes) */
        mix_write(0x60, (u8)(v[0] & 0xFFFF ? lvl(v[0], 6) : 0x40));
        mix_write(0x62, (u8)(v[0] >> 16 ? lvl(v[0] >> 16, 6) : 0x40));
    }
}

const struct drv sb_drv = {
    .id = "sb", .records = 1, .probe = sb_probe, .supports = sb_supports, .start = sb_start, .stop = sb_stop,
    .pause = sb_pause, .mixer = sb_mixer,
};
