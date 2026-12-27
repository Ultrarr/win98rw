/* SPDX-License-Identifier: GPL-2.0-or-later
 * Primary playback on a DirectSound VxD. The objects stay in ring 0.
 * WINMM owns the card and maps the primary's DMA pages for the DSOUND
 * mixer, and the memory of the sound buffers that the driver mixes
 * itself ("hardware" buffers). See docs/cleanroom/vxd-services.md section 20. */
#include "vmmint.h"
#include "../common/vendor/drivers.h"
#pragma GCC optimize("Os")

/* The stdcall interfaces in dsdriver.h, up to the last method we use. */
struct ds_desc {
    u32 flags;
    char name[256], file[256];
    u32 node;
    u16 id, reserved;
    u32 device, heap, rest[6];
};
struct ds_caps { u32 flags, min_rate, max_rate, primaries, rest[15]; };
#define CAPS_WORDS (sizeof(struct ds_caps) / 4)
/* amplification 0 to FFFFh and hundredths of a dB (DSVOLUMEPAN) */
struct ds_volume { u32 left, right; int volume; u32 vol_amp; int pan; u32 pan_left, pan_right; };
struct ds_format { u16 tag, channels; u32 rate, bytes; u16 frame, bits, extra; } PACKED;

_Static_assert(sizeof(struct ds_desc) == 556 && sizeof(struct ds_caps) == 76 &&
               sizeof(struct ds_format) == 18, "DirectSound driver ABI");
#define DSDDESC_DOMMSYSTEMSETFORMAT 2
#define DSDDESC_USESYSTEMMEMORY 4
#define DSDDESC_DONTNEEDPRIMARYLOCK 8
#define DSDDESC_DONTNEEDSECONDARYLOCK 0x10
struct ds_driver {
    u32 unknown[3];
    u32 desc, open, close, caps, create, duplicate;
};
struct ds_buffer {
    u32 query, addref, release, lock, unlock, format, frequency, volume, setpos, position, play, stop;
};

/* Calls a method: stdcall, the object first. The driver is not trusted to
 * keep EBX, ESI, EDI or the stack as C wants them, and it may wait for its
 * own interrupt: YDSXG.VXD's Release does (docs/cleanroom/vxd-services.md
 * section 20). */
static u32 method(u32 fn, int n, const u32 *args)
{
    u32 r;
    __asm__ volatile("pushl %%ebx\n\tpushl %%esi\n\tpushl %%edi\n\tpushl %%ebp\n\t"
                     "pushfl\n\tsti\n\tmovl %%esp, %%ebp\n\t"
                     "1: decl %%ecx\n\tjs 2f\n\tpushl (%%edx,%%ecx,4)\n\tjmp 1b\n"
                     "2: call *%%eax\n\t"
                     "movl %%ebp, %%esp\n\tpopfl\n\t"
                     "popl %%ebp\n\tpopl %%edi\n\tpopl %%esi\n\tpopl %%ebx"
                     : "=a"(r), "+d"(args), "+c"(n) : "0"(fn) : "memory", "cc");
    return r;
}
#define CALL(fn, ...) ({ u32 a_[] = { __VA_ARGS__ }; method(fn, sizeof a_ / 4, a_); })
#define P(p) ((u32)&(p))

static struct {
    const struct ds_driver *driver;
    const struct ds_buffer *buffer;
    u32 drv, buf, mapping, bytes;
    u32 ring;                       /* the VxD's address of what is mapped */
    int playing;
    int locks, locked;              /* the driver wants Lock and Unlock; between the two */
    u32 p1, n1, p2, n2;             /* what Lock gave, for Unlock */
    u32 needs;                      /* the driver's DSDDESC_* */
    struct ds_format fmt;
} primary;

/* A sound buffer of the driver's. A program names it by its place in bufs
 * and a count, so that one released is not taken for the next. */
#define BUFS 256u
#define DSERR_INVALIDPARAM 0x80070057u
#define DSERR_OUTOFMEMORY 0x8007000Eu
#define DSERR_UNSUPPORTED 0x80004001u
struct hwbuf {
    const struct ds_buffer *f;
    u32 obj, name, pid;
    u32 mapping;                    /* what the program sees of its memory; 0: a duplicate */
    u32 ptr, bytes;                 /* the memory for the driver */
    u32 frames;                     /* pages of it that are ours: DSDDESC_USESYSTEMMEMORY */
};
static struct hwbuf *bufs[BUFS];
static u32 bufs_top, buf_count;

int dsound_in_use(u32 drv) { return primary.drv == drv; }

static void unlock_primary(void)
{
    if (primary.locked)
        CALL(primary.buffer->unlock, primary.buf, primary.p1, primary.n1, primary.p2, primary.n2);
    primary.locked = 0;
}

/* Before the mixer writes n bytes from off, round the end of the ring.
 * The program writes through its own mapping, so only an answer inside
 * the ring that is mapped will do. */
static int lock_primary(u32 off, u32 n)
{
    unlock_primary();
    if (!primary.locks || off >= primary.bytes || !n || n > primary.bytes)
        return 0;
    primary.p1 = primary.n1 = primary.p2 = primary.n2 = 0;
    u32 e = CALL(primary.buffer->lock, primary.buf, P(primary.p1), P(primary.n1), P(primary.p2), P(primary.n2),
                 off, n, 0);
    if (e) {
        kprintf("dsound: the driver's Lock failed (%x), not asked again\n", e);
        primary.locks = 0;
        return 0;
    }
    primary.locked = 1;
    if (primary.p1 != primary.ring + off) {
        kprintf("dsound: the driver's Lock gives other memory (%x for %x), not asked again\n", primary.p1,
                primary.ring + off);
        unlock_primary();
        primary.locks = 0;
        return 0;
    }
    return 1;
}

/* ------------------------------------------------- the driver's buffers */

static struct hwbuf *buf_named(u32 name)
{
    struct hwbuf *b = bufs[name % BUFS];
    return name && b && b->name == name ? b : NULL;
}

static struct hwbuf *buf_place(u32 pid)
{
    u32 i = 0;
    while (i < BUFS && bufs[i])
        i++;
    struct hwbuf *b = i < BUFS ? heap_alloc(sizeof *b, 1) : NULL;
    if (!b)
        return NULL;
    if (i >= bufs_top)
        bufs_top = i + 1;
    buf_count = (buf_count + 1) % 0xFFFFFFu;
    b->name = (buf_count + 1) * BUFS + i;
    b->pid = pid;
    return bufs[i] = b;
}

static void buf_free(struct hwbuf *b)
{
    bufs[b->name % BUFS] = NULL;
    while (bufs_top && !bufs[bufs_top - 1])
        bufs_top--;
    if (b->mapping)
        dpmi_unmap_shared(b->mapping);
    if (b->obj) {
        CALL(b->f->stop, b->obj);
        CALL(b->f->release, b->obj);
    }
    if (b->frames)
        frame_free_contig(V2P(b->ptr), b->frames);
    heap_free(b);
}

/* those of a process, 0: all */
static void bufs_free(u32 pid)
{
    for (u32 i = bufs_top; i--;)
        if (i < bufs_top && bufs[i] && (!pid || bufs[i]->pid == pid))
            buf_free(bufs[i]);
}

/* the driver's object is one with all the methods we call */
static int buf_usable(struct hwbuf *b)
{
    if (b->obj < KBASE)
        return 0;
    const struct ds_buffer *f = *(const struct ds_buffer **)b->obj;
    if ((u32)f < KBASE || !f->release)
        return 0;
    b->f = f;
    return f->frequency && f->volume && f->setpos && f->position && f->play && f->stop;
}

/* bytes of memory in a format of the driver's, with these DSBCAPS_*. The
 * driver gives the memory, or it has us give it (locked, and seen from
 * every process, as it reads it in its interrupt). */
static u32 buf_new(const struct ds_format *fmt, u32 flags, u32 bytes, struct hwbuf **out)
{
    if (primary.needs & DSDDESC_DOMMSYSTEMSETFORMAT || !bytes || bytes > 0x4000000)
        return DSERR_UNSUPPORTED;
    struct hwbuf *b = buf_place(0);
    if (!b)
        return DSERR_OUTOFMEMORY;
    u32 size = bytes, ptr = 0, e = DSERR_OUTOFMEMORY;
    if (primary.needs & DSDDESC_USESYSTEMMEMORY) {
        u32 n = PAGES(bytes), phys = frame_alloc_aligned(n, 1, 0, 0xFFFFFFFFu);
        if (!phys)
            goto failed;
        b->frames = n;
        b->ptr = ptr = (u32)P2V(phys);
    }
    e = CALL(primary.driver->create, primary.drv, (u32)fmt, flags, 0, P(size), P(ptr), P(b->obj));
    if (e)
        b->obj = 0;
    else if (!buf_usable(b) || size < bytes || (b->frames ? ptr != b->ptr : ptr < KBASE))
        e = DSERR_UNSUPPORTED;
    if (e)
        goto failed;
    b->ptr = ptr;
    b->bytes = bytes;
    memset((void *)ptr, fmt->bits == 8 ? 0x80 : 0, bytes);
    b->mapping = dpmi_map_vxd(ptr, bytes);
    e = DSERR_OUTOFMEMORY;
    if (!b->mapping)
        goto failed;
    *out = b;
    return 0;
failed:
    if (b->obj && !b->f)
        b->obj = 0;                 /* not an object we can release */
    buf_free(b);
    return e;
}

static u32 buf_dup(struct hwbuf *of, u32 pid, struct hwbuf **out)
{
    struct hwbuf *b = primary.driver->duplicate ? buf_place(pid) : NULL;
    if (!b)
        return DSERR_OUTOFMEMORY;
    u32 e = CALL(primary.driver->duplicate, primary.drv, of->obj, P(b->obj));
    if (e || !buf_usable(b)) {
        if (e || !b->f)
            b->obj = 0;
        buf_free(b);
        return e ? e : DSERR_UNSUPPORTED;
    }
    b->ptr = of->ptr;
    b->bytes = of->bytes;
    *out = b;
    return 0;
}

/* The program wrote n bytes from off, round the end. A driver without
 * DSDDESC_DONTNEEDSECONDARYLOCK hears of it: its Lock gives the memory the
 * program wrote already, and Unlock is what it acts on. */
static u32 buf_wrote(struct hwbuf *b, u32 off, u32 n)
{
    u32 p1 = 0, n1 = 0, p2 = 0, n2 = 0;
    if (primary.needs & DSDDESC_DONTNEEDSECONDARYLOCK || !b->f->lock || !b->f->unlock)
        return 0;
    if (off >= b->bytes || !n || n > b->bytes)
        return DSERR_INVALIDPARAM;
    u32 e = CALL(b->f->lock, b->obj, P(p1), P(n1), P(p2), P(n2), off, n, 0);
    return e ? e : CALL(b->f->unlock, b->obj, p1, n1, p2, n2);
}

/* sides: the amplification of the right side and, in the low half, the
 * left one; db: pan and volume the same way */
static u32 buf_volume(struct hwbuf *b, u32 sides, u32 db)
{
    struct ds_volume v = { .left = (u16)sides, .right = sides >> 16, .volume = (s16)db, .pan = (s16)(db >> 16) };
    v.vol_amp = v.left > v.right ? v.left : v.right;
    v.pan_left = v.vol_amp ? v.left * 0xFFFFu / v.vol_amp : 0xFFFF;
    v.pan_right = v.vol_amp ? v.right * 0xFFFFu / v.vol_amp : 0xFFFF;
    return CALL(b->f->volume, b->obj, P(v));
}

/* The sound buffers' operations of vendor API 41Dh: ECX the buffer's name,
 * EAX 0 or the driver's HRESULT, 87 if there is no such buffer.
 * CAPS: ECX 0 asks the driver -> EBX, ECX, EDX the first words of its
 *   DSDRIVERCAPS; ECX n: the words from n on, of the last answer;
 *   ECX CAPS_NEEDS -> EBX the driver's DSDDESC_*
 * BUF_NEW: ECX rate, EDX bytes, ESI DSBCAPS_* << 16 | bits << 8 | channels
 *   -> EBX name, ECX the shared address of its memory; BUF_OWNER says whose
 * BUF_DUP: EDX process -> EBX name; it plays the same memory
 * BUF_OWNER: EDX process
 * BUF_FREE: ECX 0: all of process EDX, of everybody for 0
 * BUF_PLAY: EDX DSBPLAY_*; BUF_STOP; BUF_SETPOS: EDX offset
 * BUF_POS -> EBX play, ECX write cursor
 * BUF_RATE: EDX Hz; BUF_VOLUME: EDX and ESI as buf_volume says
 * BUF_WROTE: EDX offset, ESI bytes the program wrote */
static void buf_call(struct regs *r)
{
    static struct ds_caps caps;
    struct hwbuf *b = NULL;
    u32 op = r->ebx;
    if (op == W98RW_DS_CAPS && r->ecx == W98RW_DS_CAPS_NEEDS) {
        r->ebx = primary.needs;
        r->eax = 0;
        return;
    }
    if (op == W98RW_DS_CAPS) {
        if (!r->ecx) {
            memset(&caps, 0, sizeof caps);
            if (CALL(primary.driver->caps, primary.drv, P(caps)))
                return;
        }
        if (r->ecx > CAPS_WORDS - 3)
            return;
        const u32 *w = (const u32 *)&caps + r->ecx;
        r->ebx = w[0];
        r->ecx = w[1];
        r->edx = w[2];
        r->eax = 0;
        return;
    }
    if (op == W98RW_DS_BUF_NEW) {
        u16 ch = r->esi & 0xFF, bits = r->esi >> 8 & 0xFF, frame = ch * (bits / 8);
        struct ds_format fmt = { 1, ch, r->ecx, r->ecx * frame, frame, bits, 0 };
        r->eax = buf_new(&fmt, r->esi >> 16, r->edx, &b);
        if (!r->eax) {
            r->ebx = b->name;
            r->ecx = b->mapping;
        }
        return;
    }
    if (op == W98RW_DS_BUF_FREE && !r->ecx) {
        bufs_free(r->edx);
        r->eax = 0;
        return;
    }
    struct hwbuf *of = buf_named(r->ecx);
    if (!of)
        return;
    switch (op) {
    case W98RW_DS_BUF_DUP:
        r->eax = buf_dup(of, r->edx, &b);
        if (!r->eax)
            r->ebx = b->name;
        return;
    case W98RW_DS_BUF_OWNER:
        of->pid = r->edx;
        r->eax = 0;
        return;
    case W98RW_DS_BUF_FREE:
        buf_free(of);
        r->eax = 0;
        return;
    case W98RW_DS_BUF_PLAY:
        r->eax = CALL(of->f->play, of->obj, 0, 0, r->edx);
        return;
    case W98RW_DS_BUF_STOP:
        r->eax = CALL(of->f->stop, of->obj);
        return;
    case W98RW_DS_BUF_SETPOS:
        r->eax = CALL(of->f->setpos, of->obj, r->edx);
        return;
    case W98RW_DS_BUF_POS: {
        u32 play = 0, write = 0;
        r->eax = CALL(of->f->position, of->obj, P(play), P(write));
        r->ebx = play;
        r->ecx = write;
        return;
    }
    case W98RW_DS_BUF_RATE:
        r->eax = CALL(of->f->frequency, of->obj, r->edx);
        return;
    case W98RW_DS_BUF_VOLUME:
        r->eax = buf_volume(of, r->edx, r->esi);
        return;
    case W98RW_DS_BUF_WROTE:
        r->eax = buf_wrote(of, r->edx, r->esi);
        return;
    }
}

/* ------------------------------------------------------------ the primary */

/* its buffer goes, the driver stays open */
static void drop_primary(void)
{
    unlock_primary();
    if (primary.playing)
        CALL(primary.buffer->stop, primary.buf);
    if (primary.mapping)
        dpmi_unmap_shared(primary.mapping);
    if (primary.buffer)
        CALL(primary.buffer->release, primary.buf);
    primary.playing = 0;
    primary.mapping = primary.buf = 0;
    primary.buffer = NULL;
}

void dsound_close(void)
{
    bufs_free(0);
    drop_primary();
    if (primary.drv)
        CALL(primary.driver->close, primary.drv);
    memset(&primary, 0, sizeof primary);
}

/* Only complete, contiguous DMA pages in the kernel's direct map. The
 * VxD owns these pages until Release. */
static u32 map_primary(u32 ptr, u32 size)
{
    if (ptr < KBASE || !size || size > 65536 || ((ptr | size) & 4095))
        return 0;
    if ((V2P(ptr) + size) / 4096 > mm_top_frame())
        return 0;
    for (u32 i = 0; i < size; i += 4096)
        if (mm_lin_to_phys(ptr + i) != V2P(ptr) + i)
            return 0;
    return dpmi_map_shared(V2P(ptr), size, 0, 0);
}

/* The driver of the first wave device of a node, NULL if there is none.
 * Its description says what it needs (DSDDESC_*). */
static const struct ds_driver *driver_of(u32 node, u32 *drv, struct ds_desc *desc)
{
    for (int i = 0; node && (*drv = dsound_vxd_driver(i, NULL)); i++) {
        if (*drv < KBASE)
            continue;
        const struct ds_driver *d = *(const struct ds_driver **)*drv;
        memset(desc, 0, sizeof *desc);
        if ((u32)d >= KBASE && d->desc && d->open && d->close && d->caps && d->create && !CALL(d->desc, *drv, (u32)desc) &&
            desc->node == node && !desc->device)
            return d;
    }
    return NULL;
}

struct refusal { const char *what; u32 error; };

/* The open driver's primary buffer in this format, playing round */
static int make_primary(const struct ds_format *fmt, struct refusal *why)
{
    u32 ptr = 0, size = 32768, buf = 0;
    why->what = "CreateSoundBuffer";
    why->error = CALL(primary.driver->create, primary.drv, (u32)fmt, 1, 0, P(size), P(ptr), P(buf)); /* DSBCAPS_PRIMARYBUFFER */
    if (why->error || buf < KBASE)
        return 0;
    const struct ds_buffer *b = *(const struct ds_buffer **)buf;
    why->what = "its buffer";
    if ((u32)b < KBASE || !b->release)
        return 0;
    primary.buf = buf;
    primary.buffer = b;
    if (!b->position || !b->play || !b->stop)
        return 0;
    primary.mapping = map_primary(ptr, size);
    if (!primary.mapping)
        return 0;
    primary.bytes = size;
    primary.ring = ptr;
    primary.locks = !(primary.needs & DSDDESC_DONTNEEDPRIMARYLOCK) && b->lock && b->unlock;
    int locked = lock_primary(0, size);
    memset((void *)ptr, fmt->bits == 8 ? 0x80 : 0, size);
    if (locked)
        unlock_primary();
    why->what = "Play";
    why->error = CALL(b->play, buf, 0, 0, 1);      /* DSBPLAY_LOOPING */
    if (why->error)
        return 0;
    primary.playing = 1;
    primary.fmt = *fmt;
    return 1;
}

static int format_of(struct ds_format *f, u32 rate, u32 bits_ch)
{
    u16 bits = bits_ch >> 16, ch = (u16)bits_ch, frame = ch * (bits / 8);
    *f = (struct ds_format){ 1, ch, rate, rate * frame, frame, bits, 0 };
    return rate >= 4000 && rate <= 192000 && (ch == 1 || ch == 2) && (bits == 8 || bits == 16);
}

static int start_primary(u32 node, u32 rate, u32 bits_ch)
{
    struct ds_format fmt;
    if (primary.drv || !node || !format_of(&fmt, rate, bits_ch))
        return 0;
    u32 want = (fmt.channels == 1 ? 1 : 2) | (fmt.bits == 8 ? 4 : 8);   /* DSCAPS_PRIMARY* */
    struct ds_desc desc;
    struct ds_caps caps = {0};
    struct refusal why = { "Open", 0 };
    u32 drv;
    const struct ds_driver *d = driver_of(node, &drv, &desc);
    if (!d)
        return 0;
    why.error = CALL(d->open, drv);       /* one that wants the wave device open first refuses without it */
    if (why.error)
        goto refused;
    primary.drv = drv;
    primary.driver = d;
    primary.needs = desc.flags;
    why.what = "GetCaps";
    why.error = CALL(d->caps, drv, P(caps));
    if (why.error || !caps.primaries || (caps.flags & want) != want || !make_primary(&fmt, &why))
        goto refused;
    kprintf("dsound: VxD %x primary %u bytes, %u Hz %u-bit %u ch\n", desc.id, primary.bytes, rate, fmt.bits,
            fmt.channels);
    return 1;
refused:
    kprintf("dsound: VxD %x, flags %x: no primary at %u Hz %u-bit %u ch: %s, error %x, caps %x\n", desc.id,
            desc.flags, rate, fmt.bits, fmt.channels, why.what, why.error, caps.flags);
    dsound_close();
    return 0;
}

/* Another format while the driver's sound buffers live: closing it would
 * take them, so only the primary goes and comes again. */
static int change_format(u32 rate, u32 bits_ch)
{
    struct ds_format fmt, old = primary.fmt;
    struct refusal why;
    if (!bufs_top || !format_of(&fmt, rate, bits_ch))
        return 0;
    drop_primary();
    if (make_primary(&fmt, &why))
        return 1;
    kprintf("dsound: no primary at %u Hz %u-bit %u ch beside sound buffers: %s, error %x\n", rate, fmt.bits,
            fmt.channels, why.what, why.error);
    drop_primary();
    if (!make_primary(&old, &why)) {
        /* the mixers and the programs go on writing: the buffers stay, and
         * a ring that nobody plays */
        drop_primary();
        u32 phys = frame_alloc_aligned(8, 1, 0, 0xFFFFFFFFu);
        primary.mapping = phys ? dpmi_map_shared(phys, 32768, 0, 1) : 0;
        primary.bytes = 32768;
        primary.fmt = old;
    }
    return 0;
}

/* Vendor API 41Dh, EBX operation. OPEN: ECX DEVNODE, EDX sample rate,
 * ESI bits:channels -> EBX shared address, ECX bytes. POSITION -> EBX
 * play cursor in bytes. FLAGS: ECX DEVNODE -> EBX DSDDESC_* of its driver.
 * LOCK: ECX offset, EDX bytes -> EBX 1 if locked, 0 if the driver needs
 * none (ECX 0 then: do not ask again); UNLOCK ends it.
 * FORMAT: EDX and ESI as in OPEN, while sound buffers live (87 without)
 * -> EBX, ECX as in OPEN, the ring may have moved; EDX 1: refused, the old
 * format stays.
 * From CAPS on: the driver's own sound buffers (buf_call).
 * No client-supplied object or function pointers. */
void dsound_vendor_call(struct regs *r)
{
    u32 buf = primary.buf;
    const struct ds_buffer *b = primary.buffer;
    r->eax = 87;
    if (r->ebx == W98RW_DS_OPEN) {
        if (!start_primary(r->ecx, r->edx, r->esi))
            return;
        r->ebx = primary.mapping;
        r->ecx = primary.bytes;
    } else if (r->ebx == W98RW_DS_FLAGS) {
        struct ds_desc desc;
        u32 drv;
        if (!driver_of(r->ecx, &drv, &desc))
            return;
        r->ebx = desc.flags;
    } else if (r->ebx == W98RW_DS_CLOSE && primary.drv) {
        dsound_close();
    } else if (r->ebx >= W98RW_DS_CAPS && primary.drv) {
        buf_call(r);
        return;
    } else if (r->ebx == W98RW_DS_FORMAT && bufs_top) {
        u32 same = !change_format(r->edx, r->esi);
        r->ebx = primary.mapping;
        r->ecx = primary.bytes;
        r->edx = same;
    } else if (!buf) {
        return;
    } else if (r->ebx == W98RW_DS_POSITION) {
        u32 play = 0, write = 0;
        if (CALL(b->position, buf, P(play), P(write)))
            return;
        r->ebx = play % primary.bytes;
    } else if (r->ebx == W98RW_DS_PAUSE) {
        if (primary.playing && CALL(b->stop, buf))
            return;
        primary.playing = 0;
    } else if (r->ebx == W98RW_DS_RESUME) {
        if (!primary.playing && CALL(b->play, buf, 0, 0, 1))
            return;
        primary.playing = 1;
    } else if (r->ebx == W98RW_DS_LOCK) {
        r->ebx = (u32)lock_primary(r->ecx, r->edx);
        r->ecx = (u32)primary.locks;
    } else if (r->ebx == W98RW_DS_UNLOCK) {
        unlock_primary();
    } else {
        return;
    }
    r->eax = 0;
}
