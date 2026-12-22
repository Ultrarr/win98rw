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
/* PCM out box */
#define BDBAR (NABM + 0x10)
#define CIV (NABM + 0x14)
#define LVI (NABM + 0x15)
#define CR (NABM + 0x1B)
#define GLOB_CNT (NABM + 0x2C)
#define GLOB_STA (NABM + 0x30)
#define CAS (NABM + 0x34)

/* PCM in box */
#define I_BDBAR (NABM + 0x00)
#define I_CIV (NABM + 0x04)
#define I_LVI (NABM + 0x05)
#define I_CR (NABM + 0x0B)

static u8 sis;                          /* SiS 7012: SR and PICB swapped, PICB in bytes */
static u8 vra;
static u32 civ_last, halves_done;
static u32 in_civ_last, in_halves;

static u16 sr_port(void) { return (u16)(NABM + (sis ? 0x18 : 0x16)); }
static u16 picb_port(void) { return (u16)(NABM + (sis ? 0x16 : 0x18)); }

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
    card.vol_master = card.vol_wave = card.vol_cd = card.vol_line = 0xFFFFFFFFu;
    card.vol_midi = 0;
    dbgout("winmm: %s at %x/%x, codec %08x, %s\n", card.name, card.base, card.io2, cid,
           vra ? "variable rate" : "48 kHz only");
    return 1;
}

static int ac97_supports(const struct pcm *f)
{
    if (f->bits != 16 || f->ch != 2)
        return 0;
    return vra ? f->rate >= 8000 && f->rate <= 48000 : f->rate == 48000;
}

/* ------------------------------------------------------------- stream */

static int ac97_start(const struct pcm *f)
{
    u32 half = card.ring_size / 2, tphys;
    u32 *bdl = (u32 *)card_table(&tphys);
    for (u32 i = 0; i < 32; i++) {
        bdl[i * 2] = card.ring_phys + (i & 1) * half;
        bdl[i * 2 + 1] = sis ? half : half / 2;     /* samples (ICH) or bytes (SiS) */
    }
    if (vra) {
        cwrite(0x2C, (u16)f->rate);
        if (cread(0x2C) != f->rate)
            return WAVERR_BADFORMAT;
    }
    outb(CR, 0);
    outb(CR, 2);                        /* reset the box */
    for (u32 i = 0; i < 1000 && (inb(CR) & 2); i++)
        ;
    outl(BDBAR, tphys);
    civ_last = inb(CIV) & 31;
    halves_done = 0;
    outb(LVI, (u8)((civ_last - 1) & 31));
    outw(sr_port(), 0x1C);              /* clear the status bits */
    card_mixer_apply();
    outb(CR, 1);                        /* run */
    return MMSYSERR_NOERROR;
}

static void ac97_stop(void)
{
    outb(CR, 0);
    outb(CR, 2);
}

static void ac97_pause(int on) { outb(CR, on ? 0 : 1); }

/* CIV and PICB of one moment; LVI kept 31 descriptors ahead, and a box
 * that stopped (nobody looked for 31 halves) started again */
static u32 ac97_pos(void)
{
    u32 civ, picb;
    for (int i = 0; i < 3; i++) {
        civ = inb(CIV) & 31;
        picb = inw(picb_port());
        if ((inb(CIV) & 31) == civ)
            break;
    }
    u32 d = (civ - civ_last) & 31;
    halves_done += d;
    civ_last = civ;
    outb(LVI, (u8)((civ - 1) & 31));
    if (!card.paused && (inw(sr_port()) & 1)) {
        outw(sr_port(), 0x1C);
        outb(CR, 1);
    }
    u32 half = card.ring_size / 2, left = sis ? picb : picb * 2;
    if (left > half)
        left = half;
    return (civ & 1) * half + (half - left);
}

static int ac97_halves(u32 *n)
{
    (void)ac97_pos();
    *n = halves_done;
    return 1;
}

/* ------------------------------------------------------------- mixer */

/* master: attenuation, 5 bits of 1.5 dB; PCM, CD, line: gain, 8 is 0 dB */
static u16 att(u32 v, int mute)
{
    u32 l = v & 0xFFFF, r = v >> 16;
    if (mute || (!l && !r))
        return 0x8000;
    return (u16)(((0xFFFF - l) >> 11) << 8 | (0xFFFF - r) >> 11);
}

static u16 gain(u32 v, int mute)
{
    u32 l = v & 0xFFFF, r = v >> 16;
    if (mute || (!l && !r))
        return 0x8000;
    return (u16)((8 + (0xFFFF - l) * 23 / 0xFFFF) << 8 | (8 + (0xFFFF - r) * 23 / 0xFFFF));
}

static void ac97_mixer(void)
{
    u16 m = att(card.vol_master, card.mute & 1);
    cwrite(0x02, m);
    cwrite(0x04, m);
    cwrite(0x18, gain(card.vol_wave, card.mute >> 1 & 1));
    cwrite(0x12, gain(card.vol_cd, card.mute >> 3 & 1));
    cwrite(0x10, gain(card.vol_line, card.mute >> 4 & 1));
}

/* ---------------------------------------------------------- recording */

static u16 in_sr(void) { return (u16)(NABM + (sis ? 0x08 : 0x06)); }
static u16 in_picb(void) { return (u16)(NABM + (sis ? 0x06 : 0x08)); }

static int ac97_rec_start(const struct pcm *f)
{
    u32 half = rec.ring_size / 2, tphys;
    u32 *bdl = (u32 *)(card_table(&tphys) + 512);
    tphys += 512;
    for (u32 i = 0; i < 32; i++) {
        bdl[i * 2] = rec.ring_phys + (i & 1) * half;
        bdl[i * 2 + 1] = sis ? half : half / 2;
    }
    if (vra) {
        cwrite(0x32, (u16)f->rate);     /* the ADC's rate */
        if (cread(0x32) != f->rate)
            return WAVERR_BADFORMAT;
    }
    cwrite(0x1A, 0x0000);               /* record select: microphone, both sides */
    /* record gain +12 dB, not muted (a notebook microphone is quiet; QEMU
     * takes the gain as a volume where 0 is silence) */
    cwrite(0x1C, 0x0808);
    cwrite(0x0E, (u16)(cread(0x0E) & ~0x8000u));    /* microphone on */
    outb(I_CR, 0);
    outb(I_CR, 2);
    for (u32 i = 0; i < 1000 && (inb(I_CR) & 2); i++)
        ;
    outl(I_BDBAR, tphys);
    in_civ_last = inb(I_CIV) & 31;
    in_halves = 0;
    outb(I_LVI, (u8)((in_civ_last - 1) & 31));
    outw(in_sr(), 0x1C);
    outb(I_CR, 1);
    return MMSYSERR_NOERROR;
}

static void ac97_rec_stop(void)
{
    outb(I_CR, 0);
    outb(I_CR, 2);
}

static u32 ac97_rec_pos(void)
{
    u32 civ, picb;
    for (int i = 0; i < 3; i++) {
        civ = inb(I_CIV) & 31;
        picb = inw(in_picb());
        if ((inb(I_CIV) & 31) == civ)
            break;
    }
    in_halves += (civ - in_civ_last) & 31;
    in_civ_last = civ;
    outb(I_LVI, (u8)((civ - 1) & 31));
    if (inw(in_sr()) & 1) {             /* stopped at LVI (nobody looked for 31 halves) */
        outw(in_sr(), 0x1C);
        outb(I_CR, 1);
    }
    u32 half = rec.ring_size / 2, left = sis ? picb : picb * 2;
    if (left > half)
        left = half;
    return (civ & 1) * half + (half - left);
}

static int ac97_rec_halves(u32 *n)
{
    (void)ac97_rec_pos();
    *n = in_halves;
    return 1;
}

const struct drv ac97_drv = {
    "ac97", ac97_probe, ac97_supports, ac97_start, ac97_stop, ac97_pause, ac97_pos, ac97_halves, ac97_mixer,
    ac97_supports, ac97_rec_start, ac97_rec_stop, ac97_rec_pos, ac97_rec_halves, 1, NULL, NULL,
};
