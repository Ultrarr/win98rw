/* AC'97 on Intel's ICH audio controller and the controllers that copy its
 * registers (SiS 7012, nVidia nForce, AMD 768/8111; QEMU's AC97 is an
 * 82801AA). Written from Intel's ICH data sheets and AC'97 programmer's
 * reference and the AC'97 2.3 specification; Linux's intel8x0 driver for
 * the differences between controllers.
 *
 * The controller is a PCI bus master: its PCM out engine walks a list of
 * 32 buffer descriptors. Each points at one half of the ring, so it plays
 * the ring over and over as long as its last valid index (LVI) stays ahead
 * of the current one (CIV); every position read moves LVI along. CIV also
 * counts the halves, so no IRQ is needed. PCM out is 16-bit stereo; the
 * codec plays 48 kHz, or any rate from 8 kHz up if it has variable rate
 * audio (VRA). Recording is the PCM in engine (registers at NABM + 0)
 * the same way, on its own descriptors and ring, at the same time as
 * playing: 16-bit stereo from the codec's record select (microphone by
 * default, as on a notebook).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

static const u32 ids[] = {
    0x24158086, 0x24258086, 0x24458086, 0x24858086, 0x24C58086, 0x24D58086, 0x25A68086,
    0x266E8086, 0x27DE8086, 0x71958086,                             /* Intel */
    0x70121039,                                                     /* SiS 7012 */
    0x01B110DE, 0x006A10DE, 0x00DA10DE, 0x00EA10DE, 0x008A10DE, 0x003A10DE, 0x005910DE,
    0x026B10DE,                                                     /* nVidia */
    0x746D1022, 0x74451022,                                         /* AMD */
    0,
};

#define NAM card.base                   /* codec registers */
#define NABM card.io2                   /* bus master registers */
#define GLOB_CNT (NABM + 0x2C)
#define GLOB_STA (NABM + 0x30)
#define CAS (NABM + 0x34)
/* the registers of a box: PCM in at NABM, PCM out 10h after it */
#define BOX(s) (NABM + ((s)->in ? 0 : 0x10))
#define BDBAR(s) (BOX(s) + 0x0)
#define CIV(s) (BOX(s) + 0x4)
#define LVI(s) (BOX(s) + 0x5)
#define SR(s) ((u16)(BOX(s) + (sis ? 0x8 : 0x6)))
#define PICB(s) ((u16)(BOX(s) + (sis ? 0x6 : 0x8)))
#define CR(s) (BOX(s) + 0xB)

static u8 sis;                          /* SiS 7012: SR and PICB swapped, PICB in bytes */
static u8 vra;
static struct { u32 civ, halves; } seen[2];     /* by stream.in: the last CIV, and the halves done */

/* ---------------------------------------------------------------- codec */

static void cas_wait(void)
{
    for (u32 i = 0; i < 10000; i++)     /* the read takes the semaphore */
        if (!(inb(CAS) & 1))
            return;
}

static u16 cread(u8 r) { cas_wait(); return inw((u16)(NAM + r)); }
static void cwrite(u8 r, u16 v) { cas_wait(); outw((u16)(NAM + r), v); }

static int codec_init(void)
{
    u32 g = inl(GLOB_CNT);
    if (!(g & 2)) {                     /* the AC-link in cold reset: take it out */
        outl(GLOB_CNT, (g & ~0x00300008u) | 2);
        delay_ms(1);
    } else {
        outl(GLOB_CNT, g & ~0x00300009u);   /* 2 channels, no IRQ */
    }
    for (u32 i = 0; i < 600 && !(inl(GLOB_STA) & 0x100); i++)
        delay_ms(1);                    /* primary codec ready */
    cwrite(0x00, 0);                    /* codec reset */
    delay_ms(2);
    cwrite(0x26, 0);                    /* power up everything, external amplifier on */
    for (u32 i = 0; i < 500 && (cread(0x26) & 0x0F) != 0x0F; i++)
        delay_ms(1);
    if (cread(0x7C) == 0xFFFF && cread(0x02) == 0xFFFF)
        return 0;                       /* no codec answers */
    char e[8];
    env_get("W98RW_AC97", e, sizeof e);  /* "48": fixed 48 kHz (a codec whose VRA is broken) */
    vra = (cread(0x28) & 1) && !(e[0] == '4' && e[1] == '8');
    if (vra)
        cwrite(0x2A, (u16)(cread(0x2A) | 1));
    cwrite(0x2C, 48000);
    cwrite(0x02, 0x0000);               /* master 0 dB */
    cwrite(0x04, 0x0000);               /* headphones (notebooks) */
    cwrite(0x06, 0x0000);               /* mono out */
    cwrite(0x18, 0x0808);               /* PCM out 0 dB */
    return 1;
}

/* ------------------------------------------------------------- probing */

static int ac97_probe(void)
{
    u32 dev, id;
    if (!pci_find(ids, &dev, &id))
        return 0;
    u32 b0 = pci_read(dev, 0x10), b1 = pci_read(dev, 0x14);
    u16 vendor = (u16)id, devid = (u16)(id >> 16);
    if (vendor == 0x8086 && (devid == 0x24C5 || devid == 0x24D5 || devid == 0x25A6 || devid == 0x266E ||
                             devid == 0x27DE))
        pci_write(dev, 0x40, pci_read(dev, 0x40) | 0x100);  /* ICH4 and later: I/O BARs on (IOSE) */
    if (!(b0 & 1) || !(b1 & 1) || (b0 & ~3u) == 0 || (b1 & ~3u) == 0) {
        dbgout("winmm: AC'97 controller %04x:%04x has no I/O ports assigned\n", vendor, devid);
        return 0;
    }
    pci_write(dev, 0x04, (pci_read(dev, 0x04) & 0xFFFF) | 5);  /* I/O space, bus master */
    card.pci = dev;
    card.base = (u16)(b0 & ~3u);
    card.io2 = (u16)(b1 & ~3u);
    sis = vendor == 0x1039;
    if (!codec_init()) {
        dbgout("winmm: AC'97 controller %04x:%04x, but no codec\n", vendor, devid);
        return 0;
    }
    const char *chip = vendor == 0x8086 ? (devid == 0x2415 ? "Intel 82801AA" : devid == 0x2425 ? "Intel 82801AB"
                                           : devid == 0x2445 ? "Intel ICH2" : devid == 0x2485 ? "Intel ICH3"
                                           : devid == 0x24C5 ? "Intel ICH4" : devid == 0x24D5 ? "Intel ICH5"
                                           : devid == 0x7195 ? "Intel 440MX" : "Intel ICH")
                     : vendor == 0x1039 ? "SiS 7012" : vendor == 0x10DE ? "nVidia nForce" : "AMD";
    u32 cid = (u32)cread(0x7C) << 16 | cread(0x7E);    /* vendor letters and a part number */
    snprintf_(card.name, sizeof card.name, "%s AC'97", chip);
    card.mid = vendor == 0x8086 ? MM_INTEL : MM_MICROSOFT;
    card.pid_wave = MM_MSFT_GENERIC_WAVEOUT;
    card.pid_mixer = MM_MSFT_WSS_OEM_MIXER;
    card.max_ch = 2;
    card.mix_steps = 32;
    card.irq = (u8)pci_read(dev, 0x3C);
    memset(card.vol, 0xFF, sizeof card.vol);
    card.vol[VOL_MIDI] = 0;
    dbgout("winmm: %s at %x/%x, codec %08x, %s\n", card.name, card.base, card.io2, cid,
           vra ? "variable rate" : "48 kHz only");
    return 1;
}

static int ac97_supports(const struct pcm *f, int in)
{
    if (f->bits != 16 || f->ch != 2)
        return 0;
    return vra ? f->rate >= 8000 && f->rate <= 48000 : f->rate == 48000;
}

/* ------------------------------------------------------------- stream */

static int ac97_start(struct stream *s)
{
    u32 half = s->ring_size / 2, tphys;
    u32 *bdl = (u32 *)(card_table(&tphys) + s->in * 512);
    for (u32 i = 0; i < 32; i++) {
        bdl[i * 2] = s->ring_phys + (i & 1) * half;
        bdl[i * 2 + 1] = sis ? half : half / 2;     /* samples (ICH) or bytes (SiS) */
    }
    if (vra) {
        u8 reg = s->in ? 0x32 : 0x2C;   /* the ADC's or the DAC's rate */
        cwrite(reg, (u16)s->hw.rate);
        if (cread(reg) != s->hw.rate)
            return WAVERR_BADFORMAT;
    }
    if (s->in) {
        cwrite(0x1A, 0x0000);           /* record select: microphone, both sides */
        /* record gain +12 dB, not muted (a notebook microphone is quiet;
         * QEMU takes the gain as a volume where 0 is silence) */
        cwrite(0x1C, 0x0808);
        cwrite(0x0E, (u16)(cread(0x0E) & ~0x8000u));    /* microphone on */
    }
    outb(CR(s), 0);
    outb(CR(s), 2);                     /* reset the box */
    for (u32 i = 0; i < 1000 && (inb(CR(s)) & 2); i++)
        ;
    outl(BDBAR(s), tphys + s->in * 512);
    u32 civ = inb(CIV(s)) & 31;
    seen[s->in].civ = civ;
    seen[s->in].halves = 0;
    outb(LVI(s), (u8)((civ - 1) & 31));
    outw(SR(s), 0x1C);                  /* clear the status bits */
    if (!s->in)
        card_mixer_apply();
    outb(CR(s), 1);                     /* run */
    return MMSYSERR_NOERROR;
}

static void ac97_stop(struct stream *s)
{
    outb(CR(s), 0);
    outb(CR(s), 2);
}

static void ac97_pause(int on) { outb(CR(&playing), on ? 0 : 1); }

/* CIV and PICB of one moment; LVI kept 31 descriptors ahead, and a box
 * that stopped (nobody looked for 31 halves) started again */
static u32 ac97_pos(struct stream *s)
{
    u32 civ, picb;
    for (int i = 0; i < 3; i++) {
        civ = inb(CIV(s)) & 31;
        picb = inw(PICB(s));
        if ((inb(CIV(s)) & 31) == civ)
            break;
    }
    seen[s->in].halves += (civ - seen[s->in].civ) & 31;
    seen[s->in].civ = civ;
    outb(LVI(s), (u8)((civ - 1) & 31));
    if ((s->in || !card.paused) && (inw(SR(s)) & 1)) {
        outw(SR(s), 0x1C);
        outb(CR(s), 1);
    }
    u32 half = s->ring_size / 2, left = sis ? picb : picb * 2;
    if (left > half)
        left = half;
    return (civ & 1) * half + (half - left);
}

static int ac97_halves(struct stream *s, u32 *n)
{
    (void)ac97_pos(s);
    *n = seen[s->in].halves;
    return 1;
}

/* ------------------------------------------------------------- mixer */

/* master: attenuation, 5 bits of 1.5 dB; PCM, CD, line: gain, 8 is 0 dB */
static u16 att(int line)
{
    u32 l = card.vol[line] & 0xFFFF, r = card.vol[line] >> 16;
    if (card.mute >> line & 1 || (!l && !r))
        return 0x8000;
    return (u16)(((0xFFFF - l) >> 11) << 8 | (0xFFFF - r) >> 11);
}

static u16 gain(int line)
{
    u32 l = card.vol[line] & 0xFFFF, r = card.vol[line] >> 16;
    if (card.mute >> line & 1 || (!l && !r))
        return 0x8000;
    return (u16)((8 + (0xFFFF - l) * 23 / 0xFFFF) << 8 | (8 + (0xFFFF - r) * 23 / 0xFFFF));
}

static void ac97_mixer(void)
{
    u16 m = att(VOL_MASTER);
    cwrite(0x02, m);
    cwrite(0x04, m);
    cwrite(0x18, gain(VOL_WAVE));
    cwrite(0x12, gain(VOL_CD));
    cwrite(0x10, gain(VOL_LINE));
}

const struct drv ac97_drv = {
    .id = "ac97", .records = 1, .duplex = 1, .probe = ac97_probe, .supports = ac97_supports, .start = ac97_start,
    .stop = ac97_stop, .pos = ac97_pos, .halves = ac97_halves, .pause = ac97_pause, .mixer = ac97_mixer,
};
