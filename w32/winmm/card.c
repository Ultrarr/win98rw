/* The sound card, whatever chip it is: picks the driver (sb.c, wss.c,
 * ac97.c), owns the ring buffer the chip plays, and turns the chip's
 * position into the bytes it has played. Also the pieces the drivers
 * share: ISA DMA, PCI configuration space, the kernel's IRQ counter.
 *
 * The ring is in DOS memory: below 1 MiB, not across 64 KiB (an ISA DMA
 * channel cannot), and fine for a PCI bus master too. The chip plays it
 * over and over and tells each half it finishes, by an IRQ the kernel
 * counts for us (vendor API 403h-405h, kernel/kdrv.c) or by a counter of
 * its own; between two halves its position register says where it is.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/drvmod.h"
#include "../lib/ahead.h"
#include "../drivers/audio.h"
#include "../../common/vendor/drivers.h"

struct card card;
struct stream playing, rec = { .in = 1 };

const struct audio_host audio_services = {
    &card, &playing, &rec, dbgout, env_get, delay_ms, irq_take, irq_give, irq_count,
    stream_irq, dma_program, dma_off, dma_mask, dma_unmask,
    pci_read, pci_write, pci_find, vol_from, card_mixer_apply, card_ring_ready,
    card_table, arb_ports, arb_take, arb_give, parse_isa_sound, vendor,
    memset, memmove, snprintf_, strncpy_, strlen
};

/* The ring: 64 KiB, about 0.37 s of 44.1 kHz 16-bit stereo and more at
 * lower rates, so a program (or the whole system, while the kernel reads
 * a disk) that is late by that much is still heard without a gap. An
 * 8-bit ISA DMA channel cannot cross 64 KiB, so this one starts on a
 * 64 KiB boundary. Where DOS memory has no such room, 32 KiB as before. */
#define RING 65536u                     /* bytes; two halves */
#define RING_SMALL 32768u
static u32 ring_cap;                    /* RING or RING_SMALL, as allocated */

/* A WDM driver's filter first (the chip is the driver's then), AC'97 next (PCI, found for sure), then WSS (16-bit where an OPL3-SA or
 * a CS4231 also has SB Pro emulation), then the Sound Blaster family; the
 * PC speaker when nothing else answers. */
static const struct {
    const char *id, *file;
    const struct drv *native;
} drivers[] = {
    { "wdm", NULL, &wdm_drv }, { "native", NULL, &drv16_drv },
    { "ac97", "SOUND\\RWAC97.DLL", NULL }, { "wss", "SOUND\\RWWSS.DLL", NULL },
    { "sb", "SOUND\\RWSB.DLL", NULL }, { "spk", "SOUND\\RWSPK.DLL", NULL }
};

/* ------------------------------------------------------------- helpers */

int env_get(const char *name, char *b, u32 n)
{
    DWORD k = GetEnvironmentVariableA(name, b, n);
    if (!k || k >= n) {
        b[0] = 0;
        return 0;
    }
    return 1;
}

u32 vol_from(u32 l, u32 r, int bits)
{
    u32 max = (1u << bits) - 1;
    return (l * 0xFFFFu / max) | ((r * 0xFFFFu / max) << 16);
}

void delay_ms(u32 ms)
{
    u32 t = now_ms();
    while (now_ms() - t < ms + 1)
        ;
}

/* ----------------------------------------------------------- kernel IRQ */

int irq_take(u8 irq, const struct ackop *ops, u32 n)
{
    u32 b = irq, c = n;
    return vendor(W98RW_IRQ_CLAIM, &b, &c, NULL, (u32)ops) == 0;
}

void irq_give(u8 irq)
{
    u32 b = irq;
    vendor(W98RW_IRQ_RELEASE, &b, NULL, NULL, 0);
}

u32 irq_count(u8 irq)
{
    static const volatile u32 *(WINAPI *addr)(DWORD);
    static const volatile u32 *cnt[16];
    static u8 looked[16];
    if (irq < 16 && !looked[irq]) {             /* the kernel's hint page: no call */
        if (!addr)
            addr = (void *)kernel32("W98RW_IrqCountAddr");
        cnt[irq] = addr ? addr(irq) : NULL;
        looked[irq] = 1;
    }
    if (irq < 16 && cnt[irq])
        return *cnt[irq];
    u32 b = irq;
    return vendor(W98RW_IRQ_COUNT, &b, NULL, NULL, 0) == 0 ? b : 0;
}

void stream_irq(struct stream *s, const struct ackop *ops, u32 n)
{
    if (n) {
        s->have_irq = (u8)irq_take(card.irq, ops, n);
        s->irqs_at_start = s->have_irq ? irq_count(card.irq) : 0;
    } else if (s->have_irq) {
        irq_give(card.irq);
        s->have_irq = 0;
    }
}

/* -------------------------------------------------------------- ISA DMA */

static const u8 page_port[8] = { 0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A };

void dma_program(int ch, u32 phys, u32 len, int in)
{
    u8 mode = in ? 0x54 : 0x58;         /* single, auto-init, device to memory or memory to device */
    if (ch < 4) {
        outb(0x0A, (u8)(4 | ch));
        outb(0x0C, 0);
        outb(0x0B, (u8)(mode | ch));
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
        outb(0xD6, (u8)(mode | c));
        outb((u16)(0xC0 + c * 4), (u8)w);
        outb((u16)(0xC0 + c * 4), (u8)(w >> 8));
        outb(page_port[ch], (u8)((phys >> 16) & 0xFE));
        outb((u16)(0xC2 + c * 4), (u8)n);
        outb((u16)(0xC2 + c * 4), (u8)(n >> 8));
        outb(0xD4, (u8)c);
    }
}

void dma_mask(int ch) { outb(ch < 4 ? 0x0A : 0xD4, (u8)(4 | (ch & 3))); }
void dma_unmask(int ch) { outb(ch < 4 ? 0x0A : 0xD4, (u8)(ch & 3)); }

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

u32 dma_off(int ch, u32 size)
{
    u32 c = dma_count(ch), units = ch >= 4 ? size / 2 : size;
    u32 left = (c + 1) & 0xFFFF;        /* 0FFFFh at terminal count: wraps to 0 */
    u32 pos = left > units ? 0 : units - left;
    if (pos >= units)
        pos = 0;
    return ch >= 4 ? pos * 2 : pos;
}

/* ------------------------------------------------------------------ PCI */

u32 pci_read(u32 dev, u8 reg)
{
    outl(0xCF8, 0x80000000u | dev << 8 | (reg & 0xFC));
    return inl(0xCFC);
}

void pci_write(u32 dev, u8 reg, u32 v)
{
    outl(0xCF8, 0x80000000u | dev << 8 | (reg & 0xFC));
    outl(0xCFC, v);
}

/* configuration mechanism 1 (every PCI chipset of our notebooks) */
static int pci_present(void)
{
    static int have = -1;
    if (have < 0) {
        u32 old = inl(0xCF8);
        outl(0xCF8, 0x80000000u);
        have = inl(0xCF8) == 0x80000000u;
        outl(0xCF8, old);
    }
    return have;
}

int pci_find(const u32 *ids, u32 *dev, u32 *id)
{
    if (!pci_present())
        return 0;
    for (u32 bus = 0; bus < 4; bus++)
        for (u32 d = 0; d < 32; d++)
            for (u32 fn = 0; fn < 8; fn++) {
                u32 a = bus << 8 | d << 3 | fn, v = pci_read(a, 0);
                if ((v & 0xFFFF) == 0xFFFF) {
                    if (!fn)
                        break;          /* no device */
                    continue;
                }
                for (const u32 *p = ids; *p; p++)
                    if (*p == v) {
                        *dev = a;
                        *id = v;
                        return 1;
                    }
                if (!fn && !(pci_read(a, 0x0C) & 0x00800000u))
                    break;              /* single-function device */
            }
    return 0;
}

/* ------------------------------------------------- the card and DOS VMs
 * The kernel gives the card to WINMM or to one DOS VM (kernel/sndarb.c,
 * vendor API 418h-41Ah): we tell it the card's ports, and take the card
 * while we play, record or have the FM synthesizer open. A DOS VM that
 * has it makes us answer "allocated". */

void arb_ports(u32 base, u32 n)
{
    u32 b = base, c = n;
    vendor(W98RW_SOUND_TRAP_PORTS, &b, &c, NULL, 0);
}

int arb_take(void)
{
    u32 b = 0;
    if (vendor(W98RW_SOUND_ACQUIRE, &b, NULL, NULL, 0) != 170)
        return 1;                       /* ours (or a kernel without the arbiter) */
    dbgout("winmm: the sound card is in use by DOS VM %u\n", b);
    return 0;
}

void arb_give(void)
{
    vendor(W98RW_SOUND_RELEASE, NULL, NULL, NULL, 0);
}

/* ----------------------------------------------------------- the card */

#define DRIVERS (sizeof drivers / sizeof drivers[0])
u32 card_next;                          /* the drivers before it found nothing */

/* the first driver from card_next on that W98RW_SOUND lets us try; DRIVERS: none */
static u32 driver_wanted(void)
{
    char want[16];
    u32 i = card_next;
    env_get("W98RW_SOUND", want, sizeof want);  /* wdm, native, sb, wss, ac97, spk or none */
    if (want[0] && stricmp_(want, "auto"))
        while (i < DRIVERS && stricmp_(want, drivers[i].id))
            i++;
    return i;
}

/* tries the drivers that are left, at most n of them */
static int probe_some(u32 n)
{
    if (card.probed)
        return card.present;
    if (!arb_take())
        return 0;                       /* a DOS VM has the card: not now */
    card.probed = 1;
    card.probing = 1;
    while (n-- && (card_next = driver_wanted()) < DRIVERS) {
        u32 i = card_next;
        const struct drv *d = drivers[i].native;
        if (d ? !d->probe() : !(d = load_driver(drivers[i].file, "W98RW_Wave1", &audio_services, NULL))) {
            card_next++;
            continue;
        }
        card.drv = d;
        card.present = 1;
        dbgout("winmm: %s (%s)\n", card.name, d->id);
        if (!stricmp_(d->id, "sb")) {
            arb_ports(card.base, 16);
            if (card.mpu)
                arb_ports(card.mpu, 2);
        } else if (!stricmp_(d->id, "wss")) {
            arb_ports(card.base, 8);
        }
        break;
    }
    card.probing = 0;
    if (!card.present && driver_wanted() < DRIVERS)
        card.probed = 0;                /* the others another time */
    arb_give();
    return card.present;
}

int card_probe(void) { return card.probed ? card.present : probe_some(DRIVERS); }

/* The first use of sound since the start loads the drivers one after the
 * other until one finds its chip. In a call the program's own code made,
 * before it holds or changes anything (w32/lib/ahead.h): others may run
 * while the disk brings each driver's file, and between two of them the
 * search is where card_next says, whoever goes on with it. */
void card_ahead(void)
{
    u32 i;
    code_ahead(drivers, 3);             /* this and the other files' constants */
    while (!card.probed && (i = driver_wanted()) < DRIVERS) {
        if (drivers[i].file)
            driver_ahead(drivers[i].file);
        else if (drivers[i].native == &drv16_drv)
            drv16_files_ahead();
        if (drivers[i].native)
            code_ahead(drivers[i].native->probe, 1);
        if (card.probed || i != driver_wanted())
            continue;                   /* another thread went on */
        probe_some(1);
        if (!card.probed && i == driver_wanted())
            return;                     /* a DOS VM has the card */
    }
}

static int supports(const struct pcm *f, int in)
{
    if ((f->bits != 8 && f->bits != 16) || (f->ch != 1 && f->ch != 2) || f->rate < 4000)
        return 0;
    return card_probe() && (!in || card.drv->records) && card.drv->supports(f, in);
}
int card_supports(const struct pcm *f) { return supports(f, 0); }
int rec_card_supports(const struct pcm *f) { return supports(f, 1); }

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

static void dos_free(u16 sel)
{
    u32 a = 0x101, d = sel;
    __asm__ volatile("int $0x31" : "+a"(a), "+d"(d) :: "memory", "cc");
}

static u32 phys_of(void *p)
{
    u32 b = (u32)p;
    return vendor(W98RW_LINEAR_TO_PHYS, &b, NULL, NULL, 0) == 0 ? b : (u32)p;
}

static int crosses(u32 phys, u32 n) { return (phys >> 16) != ((phys + n - 1) >> 16); }

static u8 *seg_ptr(u16 seg) { return (u8 *)((u32)seg << 4); }

/* size bytes of ring that do not cross 64 KiB, plus extra after them. A block that does is freed, and a filler that ends
 * right before the next boundary makes DOS (first fit) put the second
 * try there; the filler goes again. Last, a block twice the size, which
 * holds an aligned ring somewhere. */
static u8 *ring_alloc(u32 size, u32 extra)
{
    u32 need = size + extra;
    u16 seg, sel, fseg, fsel, s2, l2;
    if (!dos_alloc(need, &seg, &sel))
        return NULL;
    if (!crosses(phys_of(seg_ptr(seg)), size))
        return seg_ptr(seg);
    u32 step = size >> 4, at = ((u32)seg + step) & ~(step - 1);  /* paragraphs */
    dos_free(sel);
    int filler = at - seg >= 2 && dos_alloc((at - seg - 1) << 4, &fseg, &fsel);
    if (filler && dos_alloc(need, &s2, &l2)) {
        dos_free(fsel);
        if (!crosses(phys_of(seg_ptr(s2)), size))
            return seg_ptr(s2);
        dos_free(l2);
    } else if (filler) {
        dos_free(fsel);
    }
    if (!dos_alloc(size * 2 + extra, &s2, &l2))
        return NULL;
    u8 *p = seg_ptr(s2);
    if (crosses(phys_of(p), size))
        p += size - (phys_of(p) & (size - 1));
    return p;
}

static int stream_ring(struct stream *s, u32 size, u32 extra)
{
    u8 *p = ring_alloc(size, extra);
    if (!p)
        return 0;
    s->ring = p;
    s->ring_phys = phys_of(p);
    s->ring_size = size;
    return 1;
}

/* the ring plus a page for the drivers' tables (AC'97's buffer
 * descriptors), kept for the life of the client */
int card_ring_ready(void)
{
    if (playing.ring)
        return 1;
    ring_cap = RING;
    if (stream_ring(&playing, RING, 4096))
        return 1;
    ring_cap = RING_SMALL;
    return stream_ring(&playing, RING_SMALL, 4096);
}

u8 *card_table(u32 *phys)               /* 4 KiB after the ring, 8-byte aligned */
{
    *phys = playing.ring_phys + ring_cap;
    return playing.ring + ring_cap;
}

/* the format, and the ring (cap bytes) silent: halves of whole frames and
 * even sample counts */
static void ring_format(struct stream *s, const struct pcm *f, u32 cap)
{
    u32 frame = pcm_frame(f);
    s->hw = *f;
    s->ring_size = cap / (frame * 4) * (frame * 4);
    memset(s->ring, f->bits == 8 ? 0x80 : 0, cap);
}

static int start_playback(const struct pcm *f, int directsound)
{
    if (directsound && card.drv == &drv16_drv) {
        /* a primary that has only some formats stays in the one it has, as
         * on Windows 98 SE (CM8338.VXD: 22050 Hz, 16-bit stereo) */
        static const struct pcm common = { .rate = 22050, .bits = 16, .ch = 2 };
        if (drv16_open_primary(f))
            return MMSYSERR_NOERROR;
        if (drv16_open_primary(&common)) {
            playing.hw = common;
            card.guard = 256;
            return MMSYSERR_NOERROR;
        }
    }
    if (!card_ring_ready())
        return MMSYSERR_NOMEM;
    ring_format(&playing, f, ring_cap);
    card.silenced = playing.ring_size;
    return card.drv->start(&playing);
}

int card_open(const struct pcm *f, int directsound)
{
    if (!card_probe())
        return MMSYSERR_NODRIVER;
    /* DirectSound keeps the card also between two of its rings */
    if (playing.open || (share.users && !directsound) || (rec.open && !card.drv->duplex))
        return MMSYSERR_ALLOCATED;
    if (!card_supports(f))
        return WAVERR_BADFORMAT;
    if (!arb_take())
        return MMSYSERR_ALLOCATED;
    playing.hw = *f;
    u32 frame = pcm_frame(f);
    card.guard = (256 + frame - 1) / frame * frame;
    playing.done = card.written = playing.last_off = 0;
    card.paused = 0;
    playing.owner = me();
    playing.open = 1;
    int r = start_playback(f, directsound);
    if (r) {
        playing.open = 0;
        playing.owner = 0;
        arb_give();
        return r;
    }
    playing.running = 1;
    return MMSYSERR_NOERROR;
}

/* The open card in another format, without closing it, for a DirectSound
 * driver whose own sound buffers must live on */
int card_reformat(const struct pcm *f)
{
    int r = drv16_reformat(f);
    if (r < 0)
        return r;
    if (r)
        playing.hw = *f;
    u32 frame = pcm_frame(&playing.hw);
    card.guard = (256 + frame - 1) / frame * frame;
    playing.done = card.written = playing.last_off = 0;
    return r;
}

void card_close(void)
{
    if (!playing.open)
        return;
    card.drv->stop(&playing);
    playing.open = playing.running = card.paused = 0;
    playing.owner = 0;
    arb_give();
}

void card_pause(int on)
{
    if (!playing.open || card.paused == on)
        return;
    stream_update(&playing);
    card.drv->pause(on);
    card.paused = (u8)on;
}

/* The halves the chip finished give the bytes up to the last
 * half; its position adds what it did of the next. Without a count
 * the position alone is followed, which needs a look at least every half
 * ring. */
void stream_update(struct stream *s)
{
    if (!s->running)
        return;
    const struct drv *d = card.drv;
    u32 r = s->ring_size, half = r / 2, h = 0;
    int counted = d->halves ? d->halves(s, &h) : s->have_irq;   /* first the count, then the position */
    if (!d->halves && counted)
        h = irq_count(card.irq) - s->irqs_at_start;
    u32 off = d->pos ? d->pos(s) : dma_off(s->dma, r);
    u32 np;
    if (counted) {
        u32 past = (off + r - (h & 1) * half) % r;
        if (past > r - r / 8)           /* the position is a little behind the count */
            past = 0;
        np = h * half + past;
    } else {
        np = s->done + (off + r - s->last_off) % r;
    }
    if ((int)(np - s->done) > 0)
        s->done = np;
    s->last_off = off;
}

/* What the hardware played: playing.done is what the driver took from the
 * ring, and a driver that is handed pieces ahead of its hardware (WDM)
 * still holds some of it. Positions and WOM_DONE follow this, as on
 * Windows 98 SE, where WDMAUD reports the pin's play position and a
 * buffer comes back after it was heard (docs/WDM.md). */
u32 card_heard(void)
{
    u32 a = playing.open && card.drv->ahead ? card.drv->ahead() : 0;
    return playing.done - a;
}

/* The ring of an open stream may go on alone for a quarter of its length. A driver
 * that is handed pieces ahead of its hardware runs dry sooner: WDM holds
 * three of 20 ms, a 16-bit driver 4 to 8 of 20 or 40 ms. */
u32 ring_look(const struct stream *s)
{
    u32 ms = (u32)((u64)(s->ring_size / 4) * 1000 / (s->hw.rate * pcm_frame(&s->hw)));
    u32 most = card.drv == &wdm_drv ? 10 : card.drv == &drv16_drv ? 20 : 1000;
    return ms < 1 ? 1 : ms < most ? ms : most;
}

int card_scale(u8 *d, const u8 *src, u32 nb, u8 hw_vol, u8 hw_mute)
{
    u32 g[2];
    for (int i = 0; i < 2; i++) {
        u32 m = hw_vol & 1 << VOL_MASTER ? 0xFFFF : card.vol[VOL_MASTER] >> 16 * i & 0xFFFF;
        u32 w = hw_vol & 1 << VOL_WAVE ? 0xFFFF : card.vol[VOL_WAVE] >> 16 * i & 0xFFFF;
        g[i] = card.mute & ~hw_mute & (1 << VOL_MASTER | 1 << VOL_WAVE) ? 0 :
               m == 0xFFFF && w == 0xFFFF ? 65536 : m * w / 0xFFFF;
    }
    if (playing.hw.ch != 2)
        g[1] = g[0];
    if (g[0] == 65536 && g[1] == 65536)
        return 0;
    if (playing.hw.bits == 16)
        for (u32 i = 0; i < nb / 2; i++)
            ((short *)d)[i] = (short)(((const short *)src)[i] * (int)g[i & 1] >> 16);
    else
        for (u32 i = 0; i < nb; i++)
            d[i] = (u8)(((int)src[i] - 128) * (int)g[i & 1] / 65536 + 128);
    return 1;
}

void card_mixer_apply(void)
{
    if (card_probe() && card.drv->mixer)
        card.drv->mixer();
}

/* -------------------------------------------------------- ring writing */

u32 ring_space(void)
{
    u32 lim = playing.done + playing.ring_size - card.guard;
    return (int)(lim - card.written) > 0 ? lim - card.written : 0;
}

/* n bytes of src (NULL: silence) into the ring at at */
static void ring_set(u32 at, const u8 *src, u32 n)
{
    u32 r = playing.ring_size, o = at % r;
    while (n) {
        u32 a = n < r - o ? n : r - o;
        if (src) {
            memcpy(playing.ring + o, src, a);
            src += a;
        } else {
            memset(playing.ring + o, playing.hw.bits == 8 ? 0x80 : 0, a);
        }
        n -= a;
        o = 0;
    }
}

void ring_put(const void *src, u32 n)
{
    ring_set(card.written, src, n);
    card.written += n;
    if ((int)(card.written - card.silenced) > 0)
        card.silenced = card.written;
}

void ring_fill_silence(void)
{
    u32 lim = playing.done + playing.ring_size - card.guard;
    u32 from = (int)(card.written - card.silenced) > 0 ? card.written : card.silenced;
    if ((int)(lim - from) <= 0)
        return;
    if (lim - from > playing.ring_size) /* far behind (the card played on while nobody wrote): the whole ring */
        from = lim - playing.ring_size;
    ring_set(from, NULL, lim - from);
    card.silenced = lim;
}

u32 ring_resync(void)
{
    u32 want = playing.done + card.guard;
    if ((int)(card.written - want) >= 0)
        return 0;
    u32 gap = want - card.written;
    card.written = want;
    if ((int)(card.written - card.silenced) > 0)
        card.silenced = card.written;   /* the slots behind it play anyway */
    return gap;
}

/* ----------------------------------------------------------- recording */

#define REC_RING 16384u                 /* bytes; two halves; kept for the life of the client too */

/* A chip that cannot play and record at once gives the recording side to
 * one process while nothing plays, as a half-duplex card does on
 * Windows 98. */
int rec_claim(void)
{
    if (!card_probe() || !card.drv->records)
        return MMSYSERR_NODRIVER;
    if (rec.open)
        return MMSYSERR_ALLOCATED;
    if ((playing.open || share.users) && !card.drv->duplex)
        return MMSYSERR_ALLOCATED;
    if (!card_ring_ready() || (!rec.ring && !stream_ring(&rec, REC_RING, 0)))
        return MMSYSERR_NOMEM;
    if (!arb_take())
        return MMSYSERR_ALLOCATED;
    rec.open = 1;
    rec.owner = me();
    return MMSYSERR_NOERROR;
}

void rec_release(void)
{
    rec_card_stop();
    if (rec.open)
        arb_give();
    rec.open = 0;
    rec.owner = 0;
}

int rec_card_start(const struct pcm *f)
{
    if (!rec.open)
        return MMSYSERR_ERROR;
    if (rec.running)
        return MMSYSERR_NOERROR;
    if (!rec_card_supports(f))
        return WAVERR_BADFORMAT;
    ring_format(&rec, f, REC_RING);
    rec.done = rec.last_off = 0;
    int r = card.drv->start(&rec);
    if (r)
        return r;
    rec.running = 1;
    return MMSYSERR_NOERROR;
}

void rec_card_stop(void)
{
    if (!rec.running)
        return;
    stream_update(&rec);
    card.drv->stop(&rec);
    rec.running = 0;
}
