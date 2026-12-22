/* Windows Sound System codecs: AD1848, CS4231 and the codecs compatible
 * with them, such as the one inside Yamaha's OPL3-SA2/SA3 (YMF711,
 * YMF715, YMF719: the Libretto 70CT) and QEMU's cs4231a. Written from the
 * AD1848 and CS4231A data sheets and Yamaha's OPL3-SA2 data sheet.
 *
 * The codec sits at base+4 of a WSS block (530h, 604h, E80h or F40h):
 * index register (bit 6 MCE allows format changes, bit 7 reads 1 while the
 * codec initialises), data register, status (bit 0: interrupt; any write
 * clears it). Playback reads 8-bit unsigned or 16-bit signed samples,
 * mono or stereo, at one of the 14 rates its two crystals give, from an
 * 8-bit ISA DMA channel, and interrupts each time its count (I14/I15)
 * runs out. The count is set to half the ring, so the kernel counts one
 * IRQ per half, as with the Sound Blaster.
 *
 * Recording uses the same DMA channel (single DMA mode), so the codec
 * plays or records: capture on (I9 bit 1) with the capture format (I28
 * on the CS4231, the shared I8 on the AD1848) and count (I30/I31 on the
 * CS4231), from the microphone input (I0/I1).
 *
 * Plug and Play hands out the codec's IRQ and DMA (on the OPL3-SA too),
 * and nothing in the codec tells them, so W98RW_WSS=A530 I9 D3 names them,
 * or they are found by playing a little silence: the DMA channel whose
 * count moves, then the IRQ that comes.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../../common/isasound.h"

#define IDX (card.base + 4)
#define DATA (card.base + 5)
#define STATUS (card.base + 6)

#define MCE 0x40
#define INIT 0x80

static u8 mode2;                        /* CS4231 extended register set on */
static u16 sa_ctrl;                     /* OPL3-SA control port, 0 if none */

static void wait_init(void)
{
    for (u32 i = 0; i < 200000 && (inb(IDX) & INIT); i++)
        ;
}

static u8 rd(u8 r) { wait_init(); outb(IDX, r); return inb(DATA); }
static void wr(u8 r, u8 v) { wait_init(); outb(IDX, r); outb(DATA, v); }
static void wr_mce(u8 r, u8 v) { wait_init(); outb(IDX, (u8)(MCE | r)); outb(DATA, v); }

/* leaving MCE starts the autocalibration (ACAL in I9): wait for it */
static void mce_off(void)
{
    wait_init();
    outb(IDX, 0);
    for (u32 i = 0; i < 2000; i++)      /* ACI comes up a few samples after */
        if (rd(11) & 0x20)
            break;
    for (u32 i = 0; i < 2000000 && (rd(11) & 0x20); i++)
        ;
}

/* the 14 rates: I8 bit 0 picks the crystal (24.576 or 16.9344 MHz),
 * bits 3-1 the divider */
static const struct { u32 rate; u8 bits; } rates[] = {
    { 5512, 0x01 }, { 6615, 0x0F }, { 8000, 0x00 }, { 9600, 0x0E }, { 11025, 0x03 }, { 16000, 0x02 },
    { 18900, 0x05 }, { 22050, 0x07 }, { 27429, 0x04 }, { 32000, 0x06 }, { 33075, 0x0D }, { 37800, 0x09 },
    { 44100, 0x0B }, { 48000, 0x0C },
};

static int rate_bits(u32 rate)
{
    for (u32 i = 0; i < sizeof rates / sizeof rates[0]; i++)
        if (rates[i].rate == rate || (rate > 5000 && (rates[i].rate * 1000 / rate) - 995 <= 10))
            return rates[i].bits;
    return -1;
}

/* ------------------------------------------------------------- OPL3-SA */

static u8 sa_rd(u8 r) { outb(sa_ctrl, r); return inb((u16)(sa_ctrl + 1)); }
static void sa_wr(u8 r, u8 v) { outb(sa_ctrl, r); outb((u16)(sa_ctrl + 1), v); }

/* The OPL3-SA2/SA3 control registers: 0Ah has a read-only chip version
 * in bits 2-0, 07h/08h the master volume (bit 7 mutes). Looked for only
 * once a codec answered. */
static void sa_find(void)
{
    static const u16 ports[] = { 0x370, 0x100, 0x538, 0xF86 };
    for (u32 i = 0; i < sizeof ports / sizeof ports[0]; i++) {
        sa_ctrl = ports[i];
        u8 a = sa_rd(0x0A);
        if (a == 0xFF || !(a & 7))
            continue;
        sa_wr(0x0A, (u8)(a ^ 7));
        u8 b = sa_rd(0x0A);
        sa_wr(0x0A, a);
        if ((a & 7) == (b & 7)) {
            snprintf_(card.name, sizeof card.name, "Yamaha OPL3-SA%u", (a & 7) == 1 ? 2 : 3);
            card.mid = MM_YAMAHA;
            return;
        }
    }
    sa_ctrl = 0;
}

/* ------------------------------------------------------------- probing */

static int codec_at(u16 base)
{
    card.base = base;
    if (inb(IDX) == 0xFF)
        return 0;
    wait_init();
    if (inb(IDX) & INIT)
        return 0;
    /* the input gain registers keep what is written to them */
    u8 a = rd(0), b = rd(1);
    wr(0, 0xAA);
    wr(1, 0x45);
    int ok = rd(0) == 0xAA && rd(1) == 0x45;
    wr(0, 0x8A);
    wr(1, 0x45);
    ok = ok && rd(0) == 0x8A && rd(1) == 0x45;
    wr(0, a);
    wr(1, b);
    return ok;
}

static u32 from_gain(u8 g)
{
    u32 a = g & 31;
    return a <= 8 ? 0xFFFF : (31 - a) * 0xFFFFu / 23;
}

static void read_mixer(void)
{
    /* I6/I7: DAC attenuation, 6 bits of 1.5 dB, bit 7 mutes */
    u8 l = rd(6), r = rd(7);
    card.vol_wave = vol_from(63 - (l & 63), 63 - (r & 63), 6);
    card.vol_master = sa_ctrl ? vol_from(15 - (sa_rd(7) & 15), 15 - (sa_rd(8) & 15), 4) : 0xFFFFFFFFu;
    /* I2/I3 aux 1 (FM synth or CD), I4/I5 aux 2: 5 bits */
    card.vol_midi = from_gain(rd(2)) | from_gain(rd(3)) << 16;
    card.vol_cd = from_gain(rd(4)) | from_gain(rd(5)) << 16;
    card.vol_line = mode2 ? from_gain(rd(18)) | from_gain(rd(19)) << 16 : 0xFFFFFFFFu;
}

/* Plays silence for a moment and finds the DMA channel the codec takes,
 * then the IRQ it raises. The first look is short; a second, longer one
 * is for emulators that move the DMA in bursts. */
static int find_resources(u32 slow)
{
    static const u8 dmas[] = { 1, 0, 3 };
    static const u8 irqs[] = { 5, 7, 9, 10, 11 };
    u8 *p = card.ring;
    u32 n = 256;
    memset(p, 0x80, n);
    wr_mce(8, 0x00);                    /* 8 kHz, 8-bit mono */
    wr_mce(9, 0x0C);                    /* single DMA, autocalibrate */
    mce_off();
    wr(15, 63);                         /* an IRQ each 64 samples */
    wr(14, 0);
    outb(STATUS, 0);
    /* every channel it may take is ready at once, so the codec never runs
     * without its DMA (after that QEMU's codec takes data ahead for a while) */
    u32 c0[sizeof dmas];
    u8 want = card.dma8;
    for (u32 i = 0; i < sizeof dmas; i++)
        if (want == 0xFF || want == dmas[i]) {
            dma_program(dmas[i], card.ring_phys, n);
            c0[i] = dma_off(dmas[i]);
        }
    wr(9, 0x0D);                        /* playback on */
    int found = 0;
    for (u32 t = 0; t < (slow ? 60u : 8u) && !found; t += 4) {
        delay_ms(4);
        for (u32 i = 0; i < sizeof dmas && !found; i++)
            if ((want == 0xFF || want == dmas[i]) && dma_off(dmas[i]) != c0[i]) {
                card.dma8 = dmas[i];
                found = 1;
            }
    }
    wr(9, 0x0C);
    for (u32 i = 0; i < sizeof dmas; i++)
        if (want == 0xFF || want == dmas[i])
            dma_mask(dmas[i]);
    if (!found)
        return 0;
    if (card.irq != 0xFF)
        return 1;
    struct ackop ack = { 4, 0, (u16)STATUS, 0 };
    u8 took[sizeof irqs];
    for (u32 i = 0; i < sizeof irqs; i++)
        took[i] = (u8)irq_take(irqs[i], &ack, 1);
    u32 before[sizeof irqs];
    for (u32 i = 0; i < sizeof irqs; i++)
        before[i] = took[i] ? irq_count(irqs[i]) : 0;
    wr(10, (u8)(rd(10) | 2));           /* interrupts on */
    dma_program(card.dma8, card.ring_phys, n);
    wr(9, 0x0D);
    delay_ms(40);                       /* 320 samples: 5 IRQs */
    for (u32 t = 40; slow && t < 120; t += 8) {
        u32 most = 0;
        for (u32 i = 0; i < sizeof irqs; i++)
            if (took[i] && irq_count(irqs[i]) - before[i] > most)
                most = irq_count(irqs[i]) - before[i];
        if (most >= 2)
            break;
        delay_ms(8);
    }
    wr(9, 0x0C);
    dma_mask(card.dma8);
    wr(10, (u8)(rd(10) & ~2u));
    outb(STATUS, 0);
    for (u32 i = 0; i < sizeof irqs; i++) {
        if (!took[i])
            continue;
        if (irq_count(irqs[i]) - before[i] >= 2 && card.irq == 0xFF)
            card.irq = irqs[i];
        irq_give(irqs[i]);
    }
    return card.irq != 0xFF;
}

static int wss_probe(void)
{
    char b[64];
    int have_env = env_get("W98RW_WSS", b, sizeof b);
    struct isa_sound cfg = parse_isa_sound(b, SOUND_FIRST);
    static const u16 bases[] = { 0x530, 0x604, 0xE80, 0xF40 };
    u16 want = (u16)sound_get(&cfg, SOUND_BASE, 0);
    int found = 0;
    for (u32 i = 0; i < sizeof bases / sizeof bases[0] && !found; i++)
        if (!want || want == bases[i])
            found = codec_at(bases[i]);
    if (!found && want)
        found = codec_at(want);
    if (!found)
        return 0;
    card.irq = (u8)sound_get(&cfg, SOUND_IRQ, 0xFF);
    card.dma8 = (u8)sound_get(&cfg, SOUND_DMA8, 0xFF);
    if (card.irq == 2)
        card.irq = 9;

    /* CS4231: mode 2 has the extra registers (I16-I31), among them the
     * line input and the alternate feature status */
    u8 id = rd(12);
    wr(12, (u8)(id | 0x40));
    mode2 = (rd(12) & 0x40) != 0;
    strncpy_(card.name, mode2 ? "Crystal CS4231" : "Analog Devices AD1848", sizeof card.name);
    card.mid = mode2 ? MM_CRYSTAL : MM_ANALOGDEVICES;
    card.pid_wave = MM_MSFT_WSS_OEM_WAVEOUT;
    card.pid_mixer = MM_MSFT_WSS_OEM_MIXER;
    sa_find();
    card.max_ch = 2;
    card.mix_steps = 64;

    if ((card.irq == 0xFF || card.dma8 == 0xFF) && (!card_ring_ready() || (!find_resources(0) && !find_resources(1)))) {
        dbgout("winmm: WSS codec at %x, but its IRQ/DMA were not found (set W98RW_WSS)\n", card.base + 4);
        return 0;
    }
    read_mixer();
    dbgout("winmm: %s codec at %x, IRQ %u, DMA %u%s\n", card.name, card.base + 4, card.irq, card.dma8,
           have_env ? " (W98RW_WSS)" : "");
    return 1;
}

static int wss_supports(const struct pcm *f) { return rate_bits(f->rate) >= 0; }

static int wss_start(const struct pcm *f)
{
    u32 frames = card.ring_size / 2 / pcm_frame(f) - 1;
    u8 fmt = (u8)(rate_bits(f->rate) | (f->ch == 2 ? 0x10 : 0) | (f->bits == 16 ? 0x40 : 0));
    card.dma = card.dma8;
    wr(9, 0);
    wr_mce(8, fmt);
    if (mode2)
        wr_mce(28, (u8)(fmt & 0xF0));   /* CS4231 capture format: kept equal */
    wr_mce(9, 0x0C);                    /* single DMA, autocalibrate, playback off */
    mce_off();
    wr(15, (u8)frames);
    wr(14, (u8)(frames >> 8));

    struct ackop ack = { 4, 0, (u16)STATUS, 0 };
    card.have_irq = (u8)irq_take(card.irq, &ack, 1);
    card.irqs_at_start = card.have_irq ? irq_count(card.irq) : 0;
    outb(STATUS, 0);
    if (mode2)
        wr(24, 0);
    wr(10, (u8)(rd(10) | 2));           /* interrupts on */
    dma_program(card.dma, card.ring_phys, card.ring_size);
    card_mixer_apply();
    wr(9, 0x0D);                        /* playback on */
    return MMSYSERR_NOERROR;
}

static void wss_stop(void)
{
    wr(9, (u8)(rd(9) & ~1u));
    wr(10, (u8)(rd(10) & ~2u));
    dma_mask(card.dma);
    outb(STATUS, 0);
    wr(6, (u8)(rd(6) | 0x80));          /* DAC muted until the next open: no clicks */
    wr(7, (u8)(rd(7) | 0x80));
    if (card.have_irq) {
        irq_give(card.irq);
        card.have_irq = 0;
    }
}

static void wss_pause(int on) { wr(9, (u8)(on ? rd(9) & ~1u : rd(9) | 1)); }

static u32 wss_pos(void) { return dma_off(card.dma); }

static int wss_halves(u32 *n)
{
    if (!card.have_irq)
        return 0;
    *n = irq_count(card.irq) - card.irqs_at_start;
    return 1;
}

static u8 att(u32 v, int bits, int mute) { return (u8)(mute || !(v & 0xFFFF) ? 0x80 : ((0xFFFF - (v & 0xFFFF)) >> (16 - bits))); }

/* the aux and line inputs have gain: 0 is +12 dB, 8 is 0 dB, 31 is
 * -34.5 dB; full volume is 0 dB */
static u8 gain(u32 v, int mute)
{
    v &= 0xFFFF;
    return (u8)(mute || !v ? 0x80 : 8 + (0xFFFF - v) * 23 / 0xFFFF);
}

static void wss_mixer(void)
{
    int mw = card.mute >> 1 & 1;
    wr(6, att(card.vol_wave, 6, mw));
    wr(7, att(card.vol_wave >> 16, 6, mw));
    int mm = card.mute >> 2 & 1, mc = card.mute >> 3 & 1;
    wr(2, gain(card.vol_midi, mm));
    wr(3, gain(card.vol_midi >> 16, mm));
    wr(4, gain(card.vol_cd, mc));
    wr(5, gain(card.vol_cd >> 16, mc));
    if (mode2) {
        int ml = card.mute >> 4 & 1;
        wr(18, gain(card.vol_line, ml));
        wr(19, gain(card.vol_line >> 16, ml));
    }
    if (sa_ctrl) {                      /* OPL3-SA master: 4 bits of 2 dB */
        int m = card.mute & 1;
        sa_wr(7, att(card.vol_master, 4, m));
        sa_wr(8, att(card.vol_master >> 16, 4, m));
    }
}

/* ---------------------------------------------------------- recording */

static int wss_rec_start(const struct pcm *f)
{
    u32 frames = rec.ring_size / 2 / pcm_frame(f) - 1;
    u8 fmt = (u8)(rate_bits(f->rate) | (f->ch == 2 ? 0x10 : 0) | (f->bits == 16 ? 0x40 : 0));
    rec.dma = card.dma8;
    wr(9, 0);
    wr_mce(8, fmt);                     /* the rate is I8's on both chips */
    if (mode2)
        wr_mce(28, (u8)(fmt & 0xF0));
    wr_mce(9, 0x0C);
    mce_off();
    if (mode2) {
        wr(31, (u8)frames);
        wr(30, (u8)(frames >> 8));
    } else {
        wr(15, (u8)frames);
        wr(14, (u8)(frames >> 8));
    }
    wr(0, 0xA0);                        /* microphone, +20 dB, gain 0 */
    wr(1, 0xA0);
    struct ackop ack = { 4, 0, (u16)STATUS, 0 };
    rec.have_irq = (u8)irq_take(card.irq, &ack, 1);
    rec.irqs_at_start = rec.have_irq ? irq_count(card.irq) : 0;
    outb(STATUS, 0);
    if (mode2)
        wr(24, 0);
    wr(10, (u8)(rd(10) | 2));
    dma_program_in(rec.dma, rec.ring_phys, rec.ring_size);
    wr(9, 0x0E);                        /* single DMA, autocalibrate, capture on */
    return MMSYSERR_NOERROR;
}

static void wss_rec_stop(void)
{
    wr(9, (u8)(rd(9) & ~2u));
    wr(10, (u8)(rd(10) & ~2u));
    dma_mask(rec.dma);
    outb(STATUS, 0);
    if (rec.have_irq) {
        irq_give(card.irq);
        rec.have_irq = 0;
    }
}

static u32 wss_rec_pos(void) { return dma_off_in(rec.dma, rec.ring_size); }

static int wss_rec_halves(u32 *n)
{
    if (!rec.have_irq)
        return 0;
    *n = irq_count(card.irq) - rec.irqs_at_start;
    return 1;
}

const struct drv wss_drv = {
    "wss", wss_probe, wss_supports, wss_start, wss_stop, wss_pause, wss_pos, wss_halves, wss_mixer,
    wss_supports, wss_rec_start, wss_rec_stop, wss_rec_pos, wss_rec_halves, 0, NULL, NULL,
};
