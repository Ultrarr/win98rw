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
#define DSDDESC_DOMMSYSTEMSETFORMAT 2
#define DSDDESC_DONTNEEDPRIMARYLOCK 8
#define DS_CALL __attribute__((stdcall))
struct ds_driver {
    u32 unknown[3];
    u32 (DS_CALL *desc)(u32, struct ds_desc *);
    u32 (DS_CALL *open)(u32);
    u32 (DS_CALL *close)(u32);
    u32 (DS_CALL *caps)(u32, struct ds_caps *);
    u32 (DS_CALL *create)(u32, struct ds_format *, u32, u32, u32 *, u32 *, u32 *);
};
struct ds_buffer {
    u32 query, addref;
    u32 (DS_CALL *release)(u32);
    u32 lock, unlock, format, frequency, volume, setpos;
    u32 (DS_CALL *position)(u32, u32 *, u32 *);
    u32 (DS_CALL *play)(u32, u32, u32, u32);
    u32 (DS_CALL *stop)(u32);
};

static struct {
    const struct ds_driver *driver;
    const struct ds_buffer *buffer;
    u32 drv, buf, mapping, bytes;
    int playing;
} primary;

int dsound_in_use(u32 drv) { return primary.drv == drv; }

void dsound_close(void)
{
    if (primary.playing)
        primary.buffer->stop(primary.buf);
    if (primary.mapping)
        dpmi_unmap_shared(primary.mapping);
    if (primary.buffer)
        primary.buffer->release(primary.buf);
    if (primary.drv)
        primary.driver->close(primary.drv);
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

static int start_primary(u32 node, u32 rate, u16 bits, u16 ch)
{
    if (primary.drv || !node || rate < 4000 || rate > 192000 ||
        (ch != 1 && ch != 2) || (bits != 8 && bits != 16))
        return 0;
    u16 frame = ch * (bits / 8);
    struct ds_format fmt = { 1, ch, rate, rate * frame, frame, bits, 0 };
    u32 want = (ch == 1 ? 1 : 2) | (bits == 8 ? 4 : 8);   /* DSCAPS_PRIMARY* */
    for (int i = 0; ; i++) {
        u32 drv = dsound_vxd_driver(i, NULL);
        if (!drv)
            return 0;
        if (drv < KBASE)
            continue;
        const struct ds_driver *d = *(const struct ds_driver **)drv;
        struct ds_desc desc = {0};
        if ((u32)d < KBASE || !d->desc || !d->open || !d->close || !d->caps || !d->create ||
            d->desc(drv, &desc))
            continue;
        /* First wave device of this node, formatted by Create. */
        if (desc.node != node || desc.device || !(desc.flags & DSDDESC_DONTNEEDPRIMARYLOCK) ||
            (desc.flags & DSDDESC_DOMMSYSTEMSETFORMAT) || d->open(drv))
            continue;
        primary.drv = drv;
        primary.driver = d;
        struct ds_caps caps = {0};
        if (d->caps(drv, &caps) || !caps.primaries || (caps.flags & want) != want)
            break;
        u32 ptr = 0, size = 32768, buf = 0;
        if (d->create(drv, &fmt, 1, 0, &size, &ptr, &buf) || buf < KBASE)
            break;                        /* DSBCAPS_PRIMARYBUFFER */
        const struct ds_buffer *b = *(const struct ds_buffer **)buf;
        if ((u32)b < KBASE || !b->release)
            break;
        primary.buf = buf;
        primary.buffer = b;
        if (!b->position || !b->play || !b->stop)
            break;
        primary.mapping = map_primary(ptr, size);
        if (!primary.mapping)
            break;
        primary.bytes = size;
        memset((void *)ptr, bits == 8 ? 0x80 : 0, size);
        if (b->play(buf, 0, 0, 1))         /* DSBPLAY_LOOPING */
            break;
        primary.playing = 1;
        kprintf("dsound: VxD %x primary %u bytes, %u Hz %u-bit %u ch\n", desc.id, size, rate, bits, ch);
        return 1;
    }
    dsound_close();
    return 0;
}

/* Vendor API 41Dh, EBX operation. OPEN: ECX DEVNODE, EDX sample rate,
 * ESI bits:channels -> EBX shared address, ECX bytes. POSITION -> EBX
 * play cursor in bytes. No client-supplied object or function pointers. */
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
    } else if (!buf) {
        return;
    } else if (r->ebx == W98RW_DS_POSITION) {
        u32 play = 0, write = 0;
        if (b->position(buf, &play, &write))
            return;
        r->ebx = play % primary.bytes;
    } else if (r->ebx == W98RW_DS_PAUSE) {
        if (primary.playing && b->stop(buf))
            return;
        primary.playing = 0;
    } else if (r->ebx == W98RW_DS_RESUME) {
        if (!primary.playing && b->play(buf, 0, 0, 1))
            return;
        primary.playing = 1;
    } else if (r->ebx == W98RW_DS_CLOSE) {
        dsound_close();
    } else {
        return;
    }
    r->eax = 0;
}
