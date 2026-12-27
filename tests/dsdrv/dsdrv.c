/* The driver of DSDRV.VXD: the interfaces of the DirectX 5 DDK's dsdriver.h
 * that a sound VxD registers with DSOUND_RegisterDeviceDriver. Nothing
 * is heard: every buffer plays by the clock, and DSDRV_LOOK tells what
 * DirectSound made of it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dsdrv.h"

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
#define STD __attribute__((stdcall))
#define NULL ((void *)0)
#define KEEP __attribute__((used))

#define E_INVALIDARG 0x80070057u
#define DSERR_ALLOCATED 0x8878000Au
#define DSERR_UNSUPPORTED 0x80004001u
#define DSBCAPS_PRIMARYBUFFER 1
#define USESYSTEMMEMORY 4

void *pages(u32 n, u32 *handle);
u32 page_free(u32 h, u32 flags);
void *heap_allocate(u32 n, u32 flags);
u32 heap_free(void *p, u32 flags);
u32 dsound_register(const void *drv, u32 flags);
u32 dsound_deregister(const void *drv, u32 flags);
u32 now(void);

struct format { u16 tag, ch; u32 rate, bytes; u16 frame, bits; };

struct mem { u32 ref; u8 *p; int ours; };
struct buf {
    const void *const *vt;
    u32 ref, primary;
    struct mem *mem;
    struct format f;
    u32 bytes, rate, frame, pos, since; /* pos: where it was at the time since */
    struct dsdrv_buf *see;
};

static struct dsdrv_setup set;
static struct dsdrv_state st;
static u32 registered, ring_h;
static u8 *ring;

void *memset(void *d, int c, __SIZE_TYPE__ n)
{
    u8 *p = d;
    while (n--)
        *p++ = (u8)c;
    return d;
}
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n)
{
    u8 *p = d;
    const u8 *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

/* ------------------------------------------------------ a sound buffer */

/* A sound that does not loop stays at its end, as CTPCI9X.VXD's and
 * YDSXG.VXD's do */
static u32 where(const struct buf *b)
{
    if (!b->see->playing)
        return b->pos;
    u32 at = b->pos + (now() - b->since) * (b->rate / 100) / 10 * b->frame;
    if (b->see->looping)
        return at % b->bytes;
    return at < b->bytes ? at : b->bytes;
}

static void settle(struct buf *b)
{
    b->pos = where(b);
    b->since = now();
}

static u32 STD b_qi(struct buf *b, const void *iid, void **out)
{
    (void)b, (void)iid;
    *out = NULL;
    return 0x80004002u;
}
static u32 STD b_addref(struct buf *b) { return ++b->ref; }
static u32 STD b_release(struct buf *b)
{
    if (--b->ref)
        return b->ref;
    if (b->primary) {
        st.primaries--;
        heap_free(b->see, 0);
    } else {
        st.live--;
        b->see->used = 0;
        if (!--b->mem->ref) {
            if (b->mem->ours)
                heap_free(b->mem->p, 0);
            heap_free(b->mem, 0);
        }
    }
    heap_free(b, 0);
    return 0;
}
static u32 STD b_lock(struct buf *b, void **p1, u32 *n1, void **p2, u32 *n2, u32 off, u32 n, u32 fl)
{
    (void)fl;
    if (off >= b->bytes || n > b->bytes)
        return E_INVALIDARG;
    u32 a = n < b->bytes - off ? n : b->bytes - off;
    u8 *m = b->primary ? ring : b->mem->p;
    *p1 = m + off;
    *n1 = a;
    *p2 = a < n ? m : NULL;
    *n2 = n - a;
    return 0;
}
static u32 STD b_unlock(struct buf *b, void *p1, u32 n1, void *p2, u32 n2)
{
    (void)p1, (void)p2;
    b->see->unlocked = n1 + n2;
    b->see->unlocks++;
    return 0;
}
static u32 STD b_format(struct buf *b, const void *f) { (void)b, (void)f; return DSERR_UNSUPPORTED; }
static u32 STD b_frequency(struct buf *b, u32 hz)
{
    if (hz < 100 || hz > set.max_rate)
        return E_INVALIDARG;
    settle(b);
    b->rate = b->see->rate = hz;
    return 0;
}
static u32 STD b_volume(struct buf *b, const u32 *v)    /* DSVOLUMEPAN */
{
    b->see->left = v[0];
    b->see->right = v[1];
    b->see->volume = (int)v[2];
    b->see->pan = (int)v[4];
    return 0;
}
static u32 STD b_setpos(struct buf *b, u32 at)
{
    b->pos = at;
    b->since = now();
    return 0;
}
static u32 STD b_position(struct buf *b, u32 *play, u32 *write)
{
    u32 at = where(b);
    if (play)
        *play = at;
    if (write)
        *write = at;
    return 0;
}
static u32 STD b_play(struct buf *b, u32 r1, u32 r2, u32 fl)
{
    (void)r1, (void)r2;
    if (b->see->playing && b->see->looping != (fl & 1))
        return 0x80004005u;             /* YDSXG.VXD wants a Stop first */
    settle(b);
    b->see->playing = 1;
    b->see->looping = fl & 1;
    return 0;
}
static u32 STD b_stop(struct buf *b)
{
    settle(b);
    b->see->playing = 0;
    return 0;
}

static const void *const buf_vt[] = { b_qi, b_addref, b_release, b_lock, b_unlock, b_format, b_frequency,
                                      b_volume, b_setpos, b_position, b_play, b_stop };

/* ----------------------------------------------------------- the driver */

struct driver { const void *const *vt; };

static u32 STD d_qi(struct driver *d, const void *iid, void **out)
{
    (void)d, (void)iid;
    *out = NULL;
    return 0x80004002u;
}
static u32 STD d_ref(struct driver *d) { (void)d; return 1; }

static u32 STD d_desc(struct driver *d, u32 *desc)      /* DSDRIVERDESC */
{
    (void)d;
    desc[0] = set.flags;
    memcpy(desc + 1, "DSDRV", 6);
    memcpy(desc + 65, "dsdrv.vxd", 10);
    desc[129] = set.node;
    return 0;
}
static u32 STD d_open(struct driver *d) { (void)d; st.open++; return 0; }
static u32 STD d_close(struct driver *d) { (void)d; st.open--; return 0; }
static u32 STD d_caps(struct driver *d, u32 *c)         /* DSDRIVERCAPS */
{
    (void)d;
    memset(c, 0, 76);
    c[0] = 0xF1F;
    c[1] = 100;
    c[2] = set.max_rate;
    c[3] = 1;
    for (int i = 0; i < 3; i++) {
        c[4 + i] = set.voices;
        c[7 + i] = set.voices - st.live;
    }
    return 0;
}

static struct buf *voice(const struct format *f, u32 flags, u32 bytes)
{
    if (st.live >= set.voices || st.live >= DSDRV_BUFS)
        return NULL;
    u32 i = st.last;
    do
        i = (i + 1) % DSDRV_BUFS;
    while (st.b[i].used);
    struct buf *b = heap_allocate(sizeof *b, 1);
    if (!b)
        return NULL;
    b->vt = buf_vt;
    b->ref = 1;
    b->f = *f;
    b->frame = f->frame;
    b->rate = f->rate;
    b->bytes = bytes;
    b->see = &st.b[st.last = i];
    memset(b->see, 0, sizeof *b->see);
    b->see->used = 1;
    b->see->flags = flags;
    b->see->bytes = bytes;
    b->see->rate = f->rate;
    st.live++;
    st.made++;
    return b;
}

static u32 STD d_create(struct driver *d, const struct format *f, u32 flags, u32 card, u32 *size, u8 **ptr, struct buf **out)
{
    (void)d, (void)card;
    if (flags & DSBCAPS_PRIMARYBUFFER) {
        if (st.primaries)
            return DSERR_ALLOCATED;
        struct buf *b = heap_allocate(sizeof *b, 1);
        if (!b)
            return E_INVALIDARG;
        b->see = heap_allocate(sizeof *b->see, 1);
        b->vt = buf_vt;
        b->ref = b->primary = 1;
        b->frame = f->frame;
        b->rate = st.primary_rate = f->rate;
        *size = b->bytes = 32768;
        *ptr = ring;
        *out = b;
        st.primaries++;
        return 0;
    }
    if (f->rate > set.max_rate)
        return E_INVALIDARG;
    struct mem *m = heap_allocate(sizeof *m, 1);
    m->ref = 1;
    m->ours = !(set.flags & USESYSTEMMEMORY);
    m->p = m->ours ? heap_allocate(*size, 0) : *ptr;
    struct buf *b = m->p ? voice(f, flags, *size) : NULL;
    if (!b) {
        if (m->p && m->ours)
            heap_free(m->p, 0);
        heap_free(m, 0);
        return DSERR_ALLOCATED;
    }
    b->mem = m;
    *ptr = m->p;
    *out = b;
    return 0;
}

static u32 STD d_duplicate(struct driver *d, struct buf *of, struct buf **out)
{
    (void)d;
    struct buf *b = voice(&of->f, of->see->flags, of->bytes);
    if (!b)
        return DSERR_ALLOCATED;
    b->mem = of->mem;
    b->mem->ref++;
    *out = b;
    return 0;
}

static const void *const drv_vt[] = { d_qi, d_ref, d_ref, d_desc, d_open, d_close, d_caps, d_create, d_duplicate };
static struct driver drv = { drv_vt };

/* ------------------------------------------------------ DeviceIoControl */

KEEP void gone(void)
{
    if (registered)
        dsound_deregister(&drv, 0);
    registered = 0;
    if (ring_h)
        page_free(ring_h, 0);
    ring_h = 0;
}

KEEP u32 dioc(const u32 *p)             /* DIOCParams */
{
    u32 code = p[3], nin = p[5], nout = p[7];
    const void *in = (const void *)p[4];
    if (!code || code == ~0u)
        return 0;
    if (code == DSDRV_REGISTER && nin == sizeof set) {
        gone();
        set = *(const struct dsdrv_setup *)in;
        memset(&st, 0, sizeof st);
        ring = pages(8, &ring_h);
        if (!ring || dsound_register(&drv, 0))
            return 31;                  /* ERROR_GEN_FAILURE */
        registered = 1;
        return 0;
    }
    if (code == DSDRV_REMOVE) {
        gone();
        return 0;
    }
    if (code == DSDRV_LOOK && nout == sizeof st) {
        *(struct dsdrv_state *)p[6] = st;
        *(u32 *)p[8] = sizeof st;
        return 0;
    }
    return 1;
}
