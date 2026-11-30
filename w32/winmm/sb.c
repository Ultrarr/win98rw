/* Sound Blaster 2.0, Pro and 16 (and compatibles in their SB modes),
 * programmed from ring 3 as documented in Creative's hardware programming
 * guide: DSP reset and version, sample rate or time constant, 8-bit and
 * 16-bit auto-init DMA on a ring buffer, the mixer chip. The kernel takes
 * the card's IRQ and counts it (kernel/kdrv.c); the play position comes
 * from the DMA controller's count register, checked against that count.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

struct card card;

#define RING 32768u                     /* bytes; two halves, an IRQ per half */

static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }

static const u8 page_port[8] = { 0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A };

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

static int dsp_reset(void)
{
    outb(card.base + 6, 1);
    for (int i = 0; i < 16; i++)        /* at least 3 microseconds */
        (void)inb(card.base + 6);
    outb(card.base + 6, 0);
    for (int i = 0; i < 64; i++)
        if (dsp_read() == 0xAA)
            return 1;
    return 0;
}

static u8 mix_read(u8 r) { outb(card.base + 4, r); return inb(card.base + 5); }
static void mix_write(u8 r, u8 v) { outb(card.base + 4, r); outb(card.base + 5, v); }

/* ----------------------------------------------------------- probing */

static u32 field(const char *s, char key, int hex, u32 def)
{
    for (const char *p = s; *p; p++) {
        if ((*p | 0x20) != (key | 0x20) || (p != s && p[-1] != ' '))
            continue;
        u32 v = 0;
        int any = 0;
        for (p++; *p && *p != ' '; p++, any = 1) {
            u8 c = (u8)(*p | 0x20);
            u32 d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
            if (d == 99)
                break;
            v = v * (hex ? 16 : 10) + d;
        }
        return any ? v : def;
    }
    return def;
}

static u32 vol_from(u8 l, u8 r, int bits)     /* chip levels to 0xRRRRLLLL */
{
    u32 max = (1u << bits) - 1;
    return (l * 0xFFFFu / max) | ((r * 0xFFFFu / max) << 16);
}

static void read_mixer(void)
{
    if (card.dsp_major >= 4) {
        card.vol_master = vol_from(mix_read(0x30) >> 3, mix_read(0x31) >> 3, 5);
        card.vol_wave = vol_from(mix_read(0x32) >> 3, mix_read(0x33) >> 3, 5);
        card.vol_midi = vol_from(mix_read(0x34) >> 3, mix_read(0x35) >> 3, 5);
        card.vol_cd = vol_from(mix_read(0x36) >> 3, mix_read(0x37) >> 3, 5);
        card.vol_line = vol_from(mix_read(0x38) >> 3, mix_read(0x39) >> 3, 5);
    } else if (card.dsp_major == 3) {
        u8 m = mix_read(0x22), w = mix_read(0x04), f = mix_read(0x26), c = mix_read(0x28), l = mix_read(0x2E);
        card.vol_master = vol_from(m >> 5, (m >> 1) & 7, 3);
        card.vol_wave = vol_from(w >> 5, (w >> 1) & 7, 3);
        card.vol_midi = vol_from(f >> 5, (f >> 1) & 7, 3);
        card.vol_cd = vol_from(c >> 5, (c >> 1) & 7, 3);
        card.vol_line = vol_from(l >> 5, (l >> 1) & 7, 3);
    } else {
        card.vol_master = card.vol_wave = card.vol_midi = card.vol_cd = card.vol_line = 0xFFFFFFFFu;
    }
}

int sb_probe(void)
{
    if (card.probed)
        return card.present;
    card.probed = 1;
    char b[96];
    DWORD n = GetEnvironmentVariableA("BLASTER", b, sizeof b);
    int have_env = n && n < sizeof b;
    if (!have_env)
        b[0] = 0;
    card.base = (u16)field(b, 'A', 1, 0x220);
    card.irq = (u8)field(b, 'I', 0, 5);
    card.dma8 = (u8)field(b, 'D', 0, 1);
    card.dma16 = (u8)field(b, 'H', 0, card.dma8);
    card.mpu = (u16)field(b, 'P', 1, 0x330);
    if (!dsp_reset() || !dsp_write(0xE1))
        return 0;
    int maj = dsp_read(), min = dsp_read();
    if (maj < 2 || min < 0)
        return 0;                       /* DSP 1.x has no auto-init DMA */
    card.dsp_major = (u8)maj;
    card.dsp_minor = (u8)min;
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
    strncpy_(card.name, maj >= 4 ? "Sound Blaster 16" : maj == 3 ? "Sound Blaster Pro" : "Sound Blaster 2.0",
             sizeof card.name);
    read_mixer();
    card.present = 1;
    dbgout("winmm: %s at %x, IRQ %u, DMA %u/%u, DSP %u.%02u\n", card.name, card.base, card.irq,
           card.dma8, card.dma16, card.dsp_major, card.dsp_minor);
    return 1;
}

int sb_supports(const struct pcm *f)
{
    if ((f->bits != 8 && f->bits != 16) || (f->ch != 1 && f->ch != 2) || f->rate < 4000)
        return 0;
    if (card.dsp_major >= 4)
        return f->rate <= 44100;
    if (f->bits != 8)
        return 0;
    if (card.dsp_major == 3)
        return f->ch == 1 ? f->rate <= 44100 : f->rate >= 11025 && f->rate <= 22050;
    return f->ch == 1 && f->rate <= (card.dsp_minor ? 44100u : 22050u);
}

/* --------------------------------------------------------- DMA buffer */

static int dos_alloc(u32 bytes, u16 *seg, u16 *sel)
{
    u32 a = 0x100, b = (bytes + 15) >> 4, d = 0;
    u8 cf;
    __asm__ volatile("int $0x31\n\tsetc %3" : "+a"(a), "+b"(b), "+d"(d), "=q"(cf) :: "memory", "cc");
    if (cf)
        return 0;
    *seg = (u16)a;
    *sel = (u16)d;
    return 1;
}

static u32 phys_of(void *p)
{
    u32 b = (u32)p;
    return vendor(0x402, &b, NULL, NULL, 0) == 0 ? b : (u32)p;
}

static int crosses(u32 phys, u32 n) { return (phys >> 16) != ((phys + n - 1) >> 16); }

/* RING bytes of DOS memory that do not cross a 64 KiB boundary (an ISA
 * DMA channel cannot), kept for the life of the client. */
static int ring_alloc(void)
{
    if (card.ring)
        return 1;
    u16 seg, sel;
    if (!dos_alloc(RING, &seg, &sel))
        return 0;
    u8 *p = (u8 *)((u32)seg << 4);
    if (crosses(phys_of(p), RING)) {
        u16 seg2, sel2;                 /* twice the size holds an aligned half */
        if (!dos_alloc(RING * 2, &seg2, &sel2))
            return 0;
        p = (u8 *)((u32)seg2 << 4);
        if (crosses(phys_of(p), RING))
            p += RING - (phys_of(p) & (RING - 1));
    }
    card.ring = p;
    card.ring_phys = phys_of(p);
    card.ring_size = RING;
    return 1;
}

static void dma_program(int ch, u32 phys, u32 len)
{
    if (ch < 4) {
        outb(0x0A, (u8)(4 | ch));
        outb(0x0C, 0);
        outb(0x0B, (u8)(0x58 | ch));    /* single, auto-init, memory to device */
        outb((u16)(ch * 2), (u8)phys);
        outb((u16)(ch * 2), (u8)(phys >> 8));
        outb(page_port[ch], (u8)(phys >> 16));
        outb((u16)(ch * 2 + 1), (u8)(len - 1));
        outb((u16)(ch * 2 + 1), (u8)((len - 1) >> 8));
        outb(0x0A, (u8)ch);
    } else {
        int c = ch - 4;
        u32 w = (phys >> 1) & 0xFFFF, n = len / 2 - 1;
        outb(0xD4, (u8)(4 | c));
        outb(0xD8, 0);
        outb(0xD6, (u8)(0x58 | c));
        outb((u16)(0xC0 + c * 4), (u8)w);
        outb((u16)(0xC0 + c * 4), (u8)(w >> 8));
        outb(page_port[ch], (u8)((phys >> 16) & 0xFE));
        outb((u16)(0xC2 + c * 4), (u8)n);
        outb((u16)(0xC2 + c * 4), (u8)(n >> 8));
        outb(0xD4, (u8)c);
    }
}

static void dma_mask(int ch)
{
    if (ch < 4)
        outb(0x0A, (u8)(4 | ch));
    else
        outb(0xD4, (u8)(4 | (ch - 4)));
}

static u32 dma_count(int ch)            /* the channel's count register */
{
    u16 p = ch < 4 ? (u16)(ch * 2 + 1) : (u16)(0xC2 + (ch - 4) * 4);
    u16 ff = ch < 4 ? 0x0C : 0xD8;
    u32 prev = 0x10000;
    for (int i = 0; i < 4; i++) {       /* the two bytes are read apart: agree twice */
        outb(ff, 0);
        u32 lo = inb(p), hi = inb(p);
        u32 v = lo | hi << 8;
        if (prev != 0x10000 && (prev >> 8) == hi)
            return v;
        prev = v;
    }
    return prev;
}

/* where in the ring the DMA controller is, in bytes */
static u32 dma_off(void)
{
    int ch = card.use16 ? card.dma16 : card.dma8;
    u32 c = dma_count(ch), units = ch >= 4 ? card.ring_size / 2 : card.ring_size;
    u32 left = (c + 1) & 0xFFFF;        /* 0FFFFh at terminal count: wraps to 0 */
    u32 pos = left > units ? 0 : units - left;
    if (pos >= units)
        pos = 0;
    return ch >= 4 ? pos * 2 : pos;
}

/* ----------------------------------------------------------- stream */

static u8 silence(void) { return card.hw.bits == 8 ? 0x80 : 0; }

static u32 irq_count(void)
{
    u32 b = card.irq;
    return vendor(0x405, &b, NULL, NULL, 0) == 0 ? b : 0;
}

int sb_open(const struct pcm *f)
{
    if (!sb_probe())
        return MMSYSERR_NODRIVER;
    if (card.open)
        return MMSYSERR_ALLOCATED;
    if (!sb_supports(f))
        return WAVERR_BADFORMAT;
    if (!ring_alloc())
        return MMSYSERR_NOMEM;
    card.hw = *f;
    card.use16 = f->bits == 16;
    u32 frame = pcm_frame(f);
    card.guard = (256 + frame - 1) / frame * frame;
    card.ring_size = RING / (frame * 2) * (frame * 2);
    memset(card.ring, silence(), RING);
    card.played = card.written = card.last_off = 0;
    card.silenced = card.ring_size;
    card.paused = 0;
    card.owner = me();
    card.open = 1;

    /* the kernel acknowledges the DSP's interrupt for us and counts it */
    struct { u8 op, pad; u16 port; u32 val; } ack[2] = {
        { 1, 0, (u16)(card.base + 0xE), 0 }, { 1, 0, (u16)(card.base + 0xF), 0 } };
    u32 irq = card.irq, nops = card.dsp_major >= 4 ? 2 : 1;
    card.have_irq = vendor(0x403, &irq, &nops, NULL, (u32)ack) == 0;
    card.irqs_at_start = card.last_irqs = card.have_irq ? irq_count() : 0;

    int ch = card.use16 ? card.dma16 : card.dma8;
    u32 half = card.ring_size / 2;
    dsp_reset();
    dma_program(ch, card.ring_phys, card.ring_size);
    if (card.dsp_major >= 4) {
        dsp_write(0x41);                /* output rate */
        dsp_write((u8)(f->rate >> 8));
        dsp_write((u8)f->rate);
        u32 n = (card.use16 ? half / 2 : half) - 1;
        dsp_write(card.use16 ? 0xB6 : 0xC6);        /* auto-init, FIFO on */
        dsp_write((u8)((f->ch == 2 ? 0x20 : 0) | (card.use16 ? 0x10 : 0)));
        dsp_write((u8)n);
        dsp_write((u8)(n >> 8));
    } else {
        dsp_write(0xD1);                /* speaker on */
        if (card.dsp_major == 3)
            mix_write(0x0E, (u8)((mix_read(0x0E) & ~2u) | (f->ch == 2 ? 2 : 0)));
        u32 tc = 256 - 1000000 / (f->ch * f->rate);
        dsp_write(0x40);
        dsp_write((u8)tc);
        dsp_write(0x48);                /* block size */
        dsp_write((u8)(half - 1));
        dsp_write((u8)((half - 1) >> 8));
        dsp_write(f->ch * f->rate > 23000 ? 0x90 : 0x1C);  /* high speed or normal auto-init */
    }
    card.running = 1;
    return MMSYSERR_NOERROR;
}

void sb_close(void)
{
    if (!card.open)
        return;
    int ch = card.use16 ? card.dma16 : card.dma8;
    if (card.dsp_major >= 4) {
        dsp_write(card.use16 ? 0xD5 : 0xD0);        /* pause, then end auto-init */
        dsp_write(card.use16 ? 0xD9 : 0xDA);
    }
    dsp_reset();                        /* also leaves high-speed mode */
    if (card.dsp_major < 4)
        dsp_write(0xD3);                /* speaker off */
    dma_mask(ch);
    if (card.have_irq) {
        u32 irq = card.irq;
        vendor(0x404, &irq, NULL, NULL, 0);
        card.have_irq = 0;
    }
    card.open = card.running = card.paused = 0;
    card.owner = 0;
}

/* Pause: the SB16 has commands for it; older DSPs stop when their DMA
 * channel is masked (high-speed mode ignores commands). */
void sb_pause(int on)
{
    if (!card.open || card.paused == on)
        return;
    sb_update();
    int ch = card.use16 ? card.dma16 : card.dma8;
    if (card.dsp_major >= 4)
        dsp_write(on ? (card.use16 ? 0xD5 : 0xD0) : (card.use16 ? 0xD6 : 0xD4));
    else if (on)
        dma_mask(ch);
    else
        outb(ch < 4 ? 0x0A : 0xD4, (u8)(ch & 3));
    card.paused = (u8)on;
}

void sb_update(void)
{
    if (!card.open)
        return;
    u32 r = card.ring_size, half = r / 2;
    u32 irqs = card.have_irq ? irq_count() : 0;     /* first the count, then the position */
    u32 off = dma_off();
    u32 np;
    if (card.have_irq) {
        u32 h = irqs - card.irqs_at_start;
        u32 base = h * half, bo = (h & 1) * half;
        u32 d = (off + r - bo) % r;
        if (d > r - r / 8)              /* the DMA is a little behind the IRQ */
            d = 0;
        np = base + d;
    } else {
        np = card.played + (off + r - card.last_off) % r;
    }
    if ((int)(np - card.played) > 0)
        card.played = np;
    card.last_off = off;
    card.last_irqs = irqs;
}

/* ------------------------------------------------------------- mixer */

static u8 lvl(u32 v, int bits) { return (u8)((v & 0xFFFF) >> (16 - bits)); }

void sb_mixer_apply(void)
{
    if (!sb_probe() || card.dsp_major < 3)
        return;
    u32 v[5] = { card.vol_master, card.vol_wave, card.vol_midi, card.vol_cd, card.vol_line };
    for (int i = 0; i < 5; i++)
        if (card.mute & (1u << i))
            v[i] = 0;
    if (card.dsp_major >= 4) {
        for (int i = 0; i < 5; i++) {
            mix_write((u8)(0x30 + i * 2), (u8)(lvl(v[i], 5) << 3));
            mix_write((u8)(0x31 + i * 2), (u8)(lvl(v[i] >> 16, 5) << 3));
        }
    } else {
        static const u8 reg[5] = { 0x22, 0x04, 0x26, 0x28, 0x2E };
        for (int i = 0; i < 5; i++)
            mix_write(reg[i], (u8)(lvl(v[i], 3) << 5 | 0x10 | lvl(v[i] >> 16, 3) << 1 | 1));
    }
}

/* -------------------------------------------------------- ring writing */

u32 ring_space(void)
{
    u32 lim = card.played + card.ring_size - card.guard;
    return (int)(lim - card.written) > 0 ? lim - card.written : 0;
}

void ring_put(const void *src, u32 n)
{
    u32 r = card.ring_size, o = card.written % r, a = n < r - o ? n : r - o;
    memcpy(card.ring + o, src, a);
    if (n > a)
        memcpy(card.ring, (const u8 *)src + a, n - a);
    card.written += n;
    if ((int)(card.written - card.silenced) > 0)
        card.silenced = card.written;
}

void ring_fill_silence(void)
{
    u32 lim = card.played + card.ring_size - card.guard;
    u32 from = (int)(card.written - card.silenced) > 0 ? card.written : card.silenced;
    if ((int)(lim - from) <= 0)
        return;
    u32 n = lim - from, r = card.ring_size, o = from % r, a = n < r - o ? n : r - o;
    memset(card.ring + o, silence(), a);
    if (n > a)
        memset(card.ring, silence(), n - a);
    card.silenced = lim;
}

u32 ring_resync(void)
{
    u32 want = card.played + card.guard;
    if ((int)(card.written - want) >= 0)
        return 0;
    u32 gap = want - card.written;
    card.written = want;
    if ((int)(card.written - card.silenced) > 0)
        card.silenced = card.written;   /* the slots behind it play anyway */
    return gap;
}
