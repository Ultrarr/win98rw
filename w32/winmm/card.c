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

const struct audio_host audio_services = {
    &card, &rec, dbgout, env_get, delay_ms, irq_take, irq_give, irq_count,
    dma_program, dma_program_in, dma_off, dma_off_in, dma_mask, dma_unmask,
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

/* -------------------------------------------------------------- ISA DMA */

static const u8 page_port[8] = { 0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A };

/* mode: 58h single, auto-init, memory to device (playing); 54h the same
 * device to memory (recording) */
static void dma_set(int ch, u32 phys, u32 len, u8 mode)
{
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

void dma_program(int ch, u32 phys, u32 len) { dma_set(ch, phys, len, 0x58); }
void dma_program_in(int ch, u32 phys, u32 len) { dma_set(ch, phys, len, 0x54); }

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

u32 dma_off(int ch) { return dma_off_in(ch, card.ring_size); }

u32 dma_off_in(int ch, u32 size)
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

int card_supports(const struct pcm *f)
{
    if ((f->bits != 8 && f->bits != 16) || (f->ch != 1 && f->ch != 2) || f->rate < 4000)
        return 0;
    return card_probe() && card.drv->supports(f);
}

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

/* size bytes of ring that do not cross 64 KiB, plus a page for the
 * drivers' tables. A block that does is freed, and a filler that ends
 * right before the next boundary makes DOS (first fit) put the second
 * try there; the filler goes again. Last, a block twice the size, which
 * holds an aligned ring somewhere. */
static u8 *ring_alloc(u32 size)
{
    u32 need = size + 4096;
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
    if (!dos_alloc(size * 2 + 4096, &s2, &l2))
        return NULL;
    u8 *p = seg_ptr(s2);
    if (crosses(phys_of(p), size))
        p += size - (phys_of(p) & (size - 1));
    return p;
}

/* the ring plus a page for the drivers' tables (AC'97's buffer
 * descriptors), kept for the life of the client */
int card_ring_ready(void)
{
    if (card.ring)
        return 1;
    u8 *p = ring_alloc(RING);
    ring_cap = RING;
    if (!p) {
        p = ring_alloc(RING_SMALL);
        ring_cap = RING_SMALL;
    }
    if (!p)
        return 0;
    card.ring = p;
    card.ring_phys = phys_of(p);
    card.ring_size = ring_cap;
    return 1;
}

u8 *card_table(u32 *phys)               /* 4 KiB after the ring, 8-byte aligned */
{
    *phys = card.ring_phys + ring_cap;
    return card.ring + ring_cap;
}

static u8 silence(void) { return card.hw.bits == 8 ? 0x80 : 0; }

static int start_playback(const struct pcm *f, int directsound)
{
    if (directsound && card.drv == &drv16_drv) {
        /* a primary that has only some formats stays in the one it has, as
         * on Windows 98 SE (CM8338.VXD: 22050 Hz, 16-bit stereo) */
        static const struct pcm common = { .rate = 22050, .bits = 16, .ch = 2 };
        if (drv16_open_primary(f))
            return MMSYSERR_NOERROR;
        if (drv16_open_primary(&common)) {
            card.hw = common;
            card.guard = 256;
            return MMSYSERR_NOERROR;
        }
    }
    if (!card_ring_ready())
        return MMSYSERR_NOMEM;
    u32 frame = pcm_frame(f);
    card.ring_size = ring_cap / (frame * 4) * (frame * 4);  /* halves of whole frames, even sample counts */
    memset(card.ring, silence(), ring_cap);
    card.silenced = card.ring_size;
    return card.drv->start(f);
}

int card_open(const struct pcm *f, int directsound)
{
    if (!card_probe())
        return MMSYSERR_NODRIVER;
    if (card.open || (rec.open && !card.drv->duplex))
        return MMSYSERR_ALLOCATED;
    if (!card_supports(f))
        return WAVERR_BADFORMAT;
    if (!arb_take())
        return MMSYSERR_ALLOCATED;
    card.hw = *f;
    u32 frame = pcm_frame(f);
    card.guard = (256 + frame - 1) / frame * frame;
    card.played = card.written = card.last_off = 0;
    card.paused = 0;
    card.owner = me();
    card.open = 1;
    int r = start_playback(f, directsound);
    if (r) {
        card.open = 0;
        card.owner = 0;
        arb_give();
        return r;
    }
    card.running = 1;
    return MMSYSERR_NOERROR;
}

void card_close(void)
{
    if (!card.open)
        return;
    card.drv->stop();
    card.open = card.running = card.paused = 0;
    card.owner = 0;
    arb_give();
}

void card_pause(int on)
{
    if (!card.open || card.paused == on)
        return;
    card_update();
    card.drv->pause(on);
    card.paused = (u8)on;
}

/* The halves the chip finished give the played bytes up to the last
 * half; its position adds what it played of the next. Without a count
 * the position alone is followed, which needs a look at least every half
 * ring. */
void card_update(void)
{
    if (!card.open)
        return;
    u32 r = card.ring_size, half = r / 2, h;
    int counted = card.drv->halves && card.drv->halves(&h);     /* first the count, then the position */
    u32 off = card.drv->pos();
    u32 np;
    if (counted) {
        u32 base = h * half, bo = (h & 1) * half;
        u32 d = (off + r - bo) % r;
        if (d > r - r / 8)              /* the position is a little behind the count */
            d = 0;
        np = base + d;
    } else {
        np = card.played + (off + r - card.last_off) % r;
    }
    if ((int)(np - card.played) > 0)
        card.played = np;
    card.last_off = off;
}

/* What the hardware played: card.played is what the driver took from the
 * ring, and a driver that is handed pieces ahead of its hardware (WDM)
 * still holds some of it. Positions and WOM_DONE follow this, as on
 * Windows 98 SE, where WDMAUD reports the pin's play position and a
 * buffer comes back after it was heard (docs/WDM.md). */
u32 card_heard(void)
{
    u32 a = card.open && card.drv->ahead ? card.drv->ahead() : 0;
    return card.played - a;
}

void card_scale(u8 *d, const u8 *src, u32 nb, u32 l, u32 r)
{
    int stereo = card.hw.ch == 2;
    if (card.hw.bits == 16) {
        const short *s = (const short *)src;
        short *o = (short *)d;
        for (u32 i = 0; i < nb / 2; i++)
            o[i] = (short)(s[i] * (int)(stereo && (i & 1) ? r : l) >> 16);
    } else {
        for (u32 i = 0; i < nb; i++)
            d[i] = (u8)(((int)src[i] - 128) * (int)(stereo && (i & 1) ? r : l) / 65536 + 128);
    }
}

void card_mixer_apply(void)
{
    if (card_probe() && card.drv->mixer)
        card.drv->mixer();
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
    u32 r = card.ring_size;
    if (lim - from > r)                 /* far behind (the card played on while nobody wrote): the whole ring */
        from = lim - r;
    u32 n = lim - from, o = from % r, a = n < r - o ? n : r - o;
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

/* ----------------------------------------------------------- recording */

struct rec rec;

#define REC_RING 16384u                 /* bytes; two halves */

int rec_card_supports(const struct pcm *f)
{
    if ((f->bits != 8 && f->bits != 16) || (f->ch != 1 && f->ch != 2) || f->rate < 4000)
        return 0;
    return card_probe() && card.drv->rec_start && card.drv->rec_supports(f);
}

/* DOS memory for the recording ring, not across 64 KiB, kept for the
 * life of the client like the playing ring */
static int rec_ring_ready(void)
{
    if (rec.ring)
        return 1;
    u16 seg, sel;
    if (!dos_alloc(REC_RING, &seg, &sel))
        return 0;
    u8 *p = (u8 *)((u32)seg << 4);
    if (crosses(phys_of(p), REC_RING)) {
        if (!dos_alloc(REC_RING * 2, &seg, &sel))   /* twice the size holds an aligned ring */
            return 0;
        p = (u8 *)((u32)seg << 4);
        if (crosses(phys_of(p), REC_RING))
            p += REC_RING - (phys_of(p) & (REC_RING - 1));
    }
    rec.ring = p;
    rec.ring_phys = phys_of(p);
    rec.ring_size = REC_RING;
    return 1;
}

/* A chip that cannot play and record at once gives the recording side to
 * one process while nothing plays, as a half-duplex card does on
 * Windows 98. */
int rec_claim(void)
{
    if (!card_probe() || !card.drv->rec_start)
        return MMSYSERR_NODRIVER;
    if (rec.open)
        return MMSYSERR_ALLOCATED;
    if (card.open && !card.drv->duplex)
        return MMSYSERR_ALLOCATED;
    if (!card_ring_ready() || !rec_ring_ready())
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
    rec.hw = *f;
    u32 frame = pcm_frame(f);
    rec.ring_size = REC_RING / (frame * 4) * (frame * 4);
    memset(rec.ring, f->bits == 8 ? 0x80 : 0, REC_RING);
    rec.got = rec.last_off = 0;
    int r = card.drv->rec_start(f);
    if (r)
        return r;
    rec.running = 1;
    return MMSYSERR_NOERROR;
}

void rec_card_stop(void)
{
    if (!rec.running)
        return;
    rec_update();
    card.drv->rec_stop();
    rec.running = 0;
}

/* as card_update(), for the recording ring */
void rec_update(void)
{
    if (!rec.running)
        return;
    u32 r = rec.ring_size, half = r / 2, h;
    int counted = card.drv->rec_halves && card.drv->rec_halves(&h);
    u32 off = card.drv->rec_pos();
    u32 np;
    if (counted) {
        u32 base = h * half, bo = (h & 1) * half;
        u32 d = (off + r - bo) % r;
        if (d > r - r / 8)
            d = 0;
        np = base + d;
    } else {
        np = rec.got + (off + r - rec.last_off) % r;
    }
    if ((int)(np - rec.got) > 0)
        rec.got = np;
    rec.last_off = off;
}
