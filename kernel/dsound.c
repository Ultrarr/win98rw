/* SPDX-License-Identifier: GPL-2.0-or-later
 * Primary playback on a DirectSound VxD. The objects stay in ring 0.
 * WINMM owns the card and maps just the primary's DMA pages for the
 * DSOUND mixer. See docs/cleanroom/vxd-services.md section 20. */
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
struct ds_format { u16 tag, channels; u32 rate, bytes; u16 frame, bits, extra; } PACKED;

_Static_assert(sizeof(struct ds_desc) == 556 && sizeof(struct ds_caps) == 76 &&
               sizeof(struct ds_format) == 18, "DirectSound driver ABI");
#define DSDDESC_DONTNEEDPRIMARYLOCK 8
struct ds_driver {
    u32 unknown[3];
    u32 desc, open, close, caps, create;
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
} primary;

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

void dsound_close(void)
{
    unlock_primary();
    if (primary.playing)
        CALL(primary.buffer->stop, primary.buf);
    if (primary.mapping)
        dpmi_unmap_shared(primary.mapping);
    if (primary.buffer)
        CALL(primary.buffer->release, primary.buf);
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

static int start_primary(u32 node, u32 rate, u16 bits, u16 ch)
{
    if (primary.drv || !node || rate < 4000 || rate > 192000 ||
        (ch != 1 && ch != 2) || (bits != 8 && bits != 16))
        return 0;
    u16 frame = ch * (bits / 8);
    struct ds_format fmt = { 1, ch, rate, rate * frame, frame, bits, 0 };
    u32 want = (ch == 1 ? 1 : 2) | (bits == 8 ? 4 : 8);   /* DSCAPS_PRIMARY* */
    struct ds_desc desc;
    struct ds_caps caps = {0};
    const char *what = "Open";
    u32 drv;
    const struct ds_driver *d = driver_of(node, &drv, &desc);
    if (!d)
        return 0;
    u32 e = CALL(d->open, drv);           /* one that wants the wave device open first refuses without it */
    if (e)
        goto refused;
    primary.drv = drv;
    primary.driver = d;
    what = "GetCaps";
    e = CALL(d->caps, drv, P(caps));
    if (e || !caps.primaries || (caps.flags & want) != want)
        goto refused;
    u32 ptr = 0, size = 32768, buf = 0;
    what = "CreateSoundBuffer";
    e = CALL(d->create, drv, P(fmt), 1, 0, P(size), P(ptr), P(buf));     /* DSBCAPS_PRIMARYBUFFER */
    if (e || buf < KBASE)
        goto refused;
    const struct ds_buffer *b = *(const struct ds_buffer **)buf;
    what = "its buffer";
    if ((u32)b < KBASE || !b->release)
        goto refused;
    primary.buf = buf;
    primary.buffer = b;
    if (!b->position || !b->play || !b->stop)
        goto refused;
    primary.mapping = map_primary(ptr, size);
    if (!primary.mapping)
        goto refused;
    primary.bytes = size;
    primary.ring = ptr;
    primary.locks = !(desc.flags & DSDDESC_DONTNEEDPRIMARYLOCK) && b->lock && b->unlock;
    int locked = lock_primary(0, size);
    memset((void *)ptr, bits == 8 ? 0x80 : 0, size);
    if (locked)
        unlock_primary();
    what = "Play";
    e = CALL(b->play, buf, 0, 0, 1);      /* DSBPLAY_LOOPING */
    if (e)
        goto refused;
    primary.playing = 1;
    kprintf("dsound: VxD %x primary %u bytes, %u Hz %u-bit %u ch\n", desc.id, size, rate, bits, ch);
    return 1;
refused:
    kprintf("dsound: VxD %x, flags %x: no primary at %u Hz %u-bit %u ch: %s, error %x, caps %x\n", desc.id,
            desc.flags, rate, bits, ch, what, e, caps.flags);
    dsound_close();
    return 0;
}

/* Vendor API 41Dh, EBX operation. OPEN: ECX DEVNODE, EDX sample rate,
 * ESI bits:channels -> EBX shared address, ECX bytes. POSITION -> EBX
 * play cursor in bytes. FLAGS: ECX DEVNODE -> EBX DSDDESC_* of its driver.
 * LOCK: ECX offset, EDX bytes -> EBX 1 if locked, 0 if the driver needs
 * none (ECX 0 then: do not ask again); UNLOCK ends it.
 * No client-supplied object or function pointers. */
void dsound_vendor_call(struct regs *r)
{
    u32 buf = primary.buf;
    const struct ds_buffer *b = primary.buffer;
    r->eax = 87;
    if (r->ebx == W98RW_DS_OPEN) {
        if (!start_primary(r->ecx, r->edx, r->esi >> 16, (u16)r->esi))
            return;
        r->ebx = primary.mapping;
        r->ecx = primary.bytes;
    } else if (r->ebx == W98RW_DS_FLAGS) {
        struct ds_desc desc;
        u32 drv;
        if (!driver_of(r->ecx, &drv, &desc))
            return;
        r->ebx = desc.flags;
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
    } else if (r->ebx == W98RW_DS_CLOSE) {
        dsound_close();
    } else {
        return;
    }
    r->eax = 0;
}
