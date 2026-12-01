/* The DirectSound software mixer: playing secondary buffers are resampled
 * (linear interpolation; nearest on a 486), scaled by volume, pan and 3D
 * gains in Q15 fixed point, summed in 32 bits and written into the card's
 * ring a little ahead of its play position ("the lead", which grows when
 * the program lets the mixer run late). It runs from WINMM's pump and
 * from our own calls.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"

#define BLOCK 256                       /* frames mixed at a time */
#define LEAD_MS 40
#define LEAD_STEP_MS 20

/* 10^(-i/2000) for one 6.02 dB step, as 2^30 fixed point */
static u32 dbtab[602];

static void dbtab_init(void)
{
    u64 v = 1u << 30;
    for (int i = 0; i < 602; i++) {
        dbtab[i] = (u32)v;
        v = v * 1072506344u >> 30;      /* times 10^(-1/2000) */
    }
}

s32 db_gain(LONG mb)
{
    if (mb >= 0)
        return 32768;
    if (mb <= -10000)
        return 0;
    u32 x = (u32)-mb;
    return (s32)((dbtab[x % 602] >> (x / 602)) >> 15);
}

static int is_486(void)
{
#ifdef __MMX__
    return 0;                           /* the Pentium MMX and Pentium II builds */
#endif
    u32 a, b;
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\t"
                     "pushl %0\n\tpopfl\n\tpushfl\n\tpopl %0\n\tpushl %1\n\tpopfl"
                     : "=&r"(a), "=&r"(b) :: "cc");
    if (!((a ^ b) & 0x200000))
        return 1;                       /* no CPUID */
    u32 eax = 1, ebx, ecx, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return ((eax >> 8) & 15) == 4;
}

void mix_init(struct dsdev *d)
{
    static int once;
    if (!once) {
        dbtab_init();
        once = 1;
    }
    d->ring = snd.ring(&d->ring_size, &d->guard);
    d->hw_frame = d->pfmt.nBlockAlign;
    u32 p = snd.played() + d->guard;
    d->mixed = (p + d->hw_frame - 1) / d->hw_frame * d->hw_frame;
    d->lead = d->pfmt.nAvgBytesPerSec * LEAD_MS / 1000 / d->hw_frame * d->hw_frame;
    d->nearest = (u8)is_486();
    /* silence from here on */
    memset(d->ring, d->pfmt.wBitsPerSample == 8 ? 0x80 : 0, d->ring_size);
}

static u32 step_of(struct dsbuf *b, struct dsdev *d)
{
    return (u32)((u64)b->freq * 65536 / d->pfmt.nSamplesPerSec);
}

static void sample(const struct dsbuf *b, u32 i, int *l, int *r)
{
    const u8 *p = b->data->mem + i * b->frame;
    if (b->fmt.wBitsPerSample == 8) {
        *l = (p[0] - 128) << 8;
        *r = b->fmt.nChannels == 2 ? (p[1] - 128) << 8 : *l;
    } else {
        *l = ((const short *)p)[0];
        *r = b->fmt.nChannels == 2 ? ((const short *)p)[1] : *l;
    }
}

/* the buffer reached its end while mixing: it plays out until the card
 * gets to at (ring position) */
static void ended(struct dsbuf *b, u32 at)
{
    b->ending = 1;
    b->end_at = at;
    b->pos = 0;
    b->frac = 0;
}

/* mixes n frames of b into acc (stereo pairs); at = ring position of acc[0] */
static void mix_one(struct dsdev *d, struct dsbuf *b, s32 *acc, u32 n, u32 at)
{
    s32 gl = db_gain(b->vol + (b->pan > 0 ? -b->pan : 0));
    s32 gr = db_gain(b->vol + (b->pan < 0 ? b->pan : 0));
    if (b->flags & DSBCAPS_CTRL3D) {
        gl = gl * b->g3l >> 15;
        gr = gr * b->g3r >> 15;
    }
    u32 step = step_of(b, d), idx = b->pos, frac = b->frac, nf = b->frames;
    int lerp = !d->nearest && step != 65536;
    for (u32 i = 0; i < n; i++) {
        int l, r;
        sample(b, idx, &l, &r);
        if (lerp && frac) {
            u32 j = idx + 1 < nf ? idx + 1 : b->looping ? 0 : idx;
            int l2, r2;
            sample(b, j, &l2, &r2);
            l += (int)((s32)(l2 - l) * (s32)(frac >> 2) >> 14);
            r += (int)((s32)(r2 - r) * (s32)(frac >> 2) >> 14);
        }
        acc[2 * i] += l * gl >> 15;
        acc[2 * i + 1] += r * gr >> 15;
        frac += step;
        idx += frac >> 16;
        frac &= 0xFFFF;
        if (idx >= nf) {
            if (!b->looping) {
                ended(b, at + (i + 1) * d->hw_frame);
                return;
            }
            idx %= nf;
        }
    }
    b->pos = idx;
    b->frac = frac;
}

/* the card went on without us: playing buffers move on by n frames */
static void skip(struct dsdev *d, struct dsbuf *b, u32 n, u32 at)
{
    u64 f = (u64)b->frac + (u64)n * step_of(b, d);
    u64 idx = b->pos + (f >> 16);
    b->frac = (u32)f & 0xFFFF;
    if (idx >= b->frames) {
        if (!b->looping) {
            ended(b, at);
            return;
        }
        idx %= b->frames;
    }
    b->pos = (u32)idx;
}

static void put(struct dsdev *d, const s32 *acc, u32 n)
{
    s32 g = db_gain(d->master);
    u32 r = d->ring_size, o = d->mixed % r;
    int bits = d->pfmt.wBitsPerSample, ch = d->pfmt.nChannels;
    for (u32 i = 0; i < n; i++) {
        s32 l = acc[2 * i], rr = acc[2 * i + 1];
        if (g != 32768) {
            l = l * g >> 15;
            rr = rr * g >> 15;
        }
        if (ch == 1)
            l = (l + rr) >> 1;
        for (int c = 0; c < ch; c++) {
            s32 v = c ? rr : l;
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            if (bits == 8) {
                d->ring[o] = (u8)((v >> 8) + 128);
                o++;
            } else {
                *(short *)(d->ring + o) = (short)v;
                o += 2;
            }
            if (o >= r)
                o = 0;
        }
    }
    d->mixed += n * d->hw_frame;
}

static void check_notify(struct dsbuf *b, u32 now)
{
    if (!b->nnotify)
        return;
    static BOOL (WINAPI *set)(HANDLE);
    if (!set)
        set = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetEvent");
    u32 from = b->last_play, to = now * b->frame;
    b->last_play = to;
    if (from == to || !set)
        return;
    for (u32 i = 0; i < b->nnotify; i++) {
        u32 o = b->notify[i].dwOffset;
        if (o == (DWORD)DSBPN_OFFSETSTOP)
            continue;
        int hit = from < to ? o >= from && o < to : o >= from || o < to;
        if (hit && b->notify[i].hEventNotify)
            set(b->notify[i].hEventNotify);
    }
}

void buf_signal_stop(struct dsbuf *b)
{
    BOOL (WINAPI *set)(HANDLE) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetEvent");
    for (u32 i = 0; set && i < b->nnotify; i++)
        if (b->notify[i].dwOffset == (DWORD)DSBPN_OFFSETSTOP && b->notify[i].hEventNotify)
            set(b->notify[i].hEventNotify);
}

u32 buf_play_cursor(struct dsbuf *b)
{
    struct dsdev *d = b->dev;
    if (!b->playing || !d->open)
        return b->pos;
    u32 p = snd.played();
    if (b->ending) {
        if ((int)(p - b->end_at) >= 0)
            return 0;
    }
    if ((int)(p - b->started_at) < 0)
        return b->start_pos;
    u32 lag = (d->mixed - p) / d->hw_frame;
    u32 back = (u32)((u64)lag * step_of(b, d) >> 16);
    if (b->ending) {                    /* counted back from the end of the data */
        u32 left = (b->end_at - p) / d->hw_frame;
        u32 in = (u32)((u64)left * step_of(b, d) >> 16);
        return in < b->frames ? b->frames - in : 0;
    }
    if (back <= b->pos)
        return b->pos - back;
    return b->looping ? (b->pos + b->frames - back % b->frames) % b->frames : 0;
}

void mix_update(struct dsdev *d)
{
    if (!d || !d->open || !d->ring || (d->level == DSSCL_WRITEPRIMARY))
        return;
    u32 p = snd.played();
    /* buffers that played out */
    for (struct dsbuf *b = d->bufs; b; b = b->next) {
        if (b->playing && b->ending && (int)(p - b->end_at) >= 0) {
            b->playing = b->ending = 0;
            b->pos = 0;
            buf_signal_stop(b);
        }
    }
    u32 low = p + d->guard;
    if ((int)(d->mixed - low) < 0) {    /* late: the card played old data */
        u32 n = (low - d->mixed + d->hw_frame - 1) / d->hw_frame;
        for (struct dsbuf *b = d->bufs; b; b = b->next)
            if (b->playing && !b->ending && !b->primary)
                skip(d, b, n, low);
        d->mixed += n * d->hw_frame;
        u32 max = d->ring_size / 2 / d->hw_frame * d->hw_frame;
        u32 more = d->pfmt.nAvgBytesPerSec * LEAD_STEP_MS / 1000 / d->hw_frame * d->hw_frame;
        if (d->lead + more <= max)
            d->lead += more;
    }
    u32 target = p + d->guard + d->lead;
    s32 acc[2 * BLOCK];
    while ((int)(target - d->mixed) >= (int)d->hw_frame) {
        u32 n = (target - d->mixed) / d->hw_frame;
        if (n > BLOCK)
            n = BLOCK;
        memset(acc, 0, n * 8);
        for (struct dsbuf *b = d->bufs; b; b = b->next)
            if (b->playing && !b->ending && !b->primary)
                mix_one(d, b, acc, n, d->mixed);
        put(d, acc, n);
    }
    for (struct dsbuf *b = d->bufs; b; b = b->next)
        if (b->playing && !b->primary)
            check_notify(b, buf_play_cursor(b));
}

CRITICAL_SECTION ds_cs;

/* from WINMM's pump: a thread inside a DSOUND method holds the lock and
 * mixes itself, so this one does not wait for it */
void WINAPI ds_pump(void)
{
    if (!TryEnterCriticalSection(&ds_cs))
        return;
    mix_update(the_dev);
    LeaveCriticalSection(&ds_cs);
}

/* ------------------------------------------------------------- 3D sound */

static float fsqrt(float x)
{
    float r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

/* Distance and direction to gains (our model, cheaper than the original
 * one): beyond the minimum distance the gain falls as
 * 1 / (1 + rolloff * (distance / min - 1)), up to the maximum distance;
 * the side the sound is on (along the listener's right axis) takes the
 * other channel down. No Doppler, cones or HRTF yet. */
void buf_3d(struct dsbuf *b)
{
    struct dsdev *d = b->dev;
    const DS3DBUFFER *s = &b->p3d;
    const DS3DLISTENER *l = &d->lis;
    if (s->dwMode == DS3DMODE_DISABLE) {
        b->g3l = b->g3r = 32768;
        return;
    }
    float x = s->vPosition.x, y = s->vPosition.y, z = s->vPosition.z;
    if (s->dwMode != DS3DMODE_HEADRELATIVE) {
        x -= l->vPosition.x;
        y -= l->vPosition.y;
        z -= l->vPosition.z;
    }
    float dist = fsqrt(x * x + y * y + z * z) * (l->flDistanceFactor > 0 ? l->flDistanceFactor : 1);
    float mn = s->flMinDistance > 0 ? s->flMinDistance : 1, mx = s->flMaxDistance;
    if (dist > mx)
        dist = mx;
    float g = 1;
    if (dist > mn)
        g = 1 / (1 + l->flRolloffFactor * (dist / mn - 1));
    /* the listener's right: top x front */
    const D3DVECTOR *f = &l->vOrientFront, *t = &l->vOrientTop;
    float rx = t->y * f->z - t->z * f->y, ry = t->z * f->x - t->x * f->z, rz = t->x * f->y - t->y * f->x;
    float rl = fsqrt(rx * rx + ry * ry + rz * rz), len = fsqrt(x * x + y * y + z * z);
    float side = 0;
    if (s->dwMode == DS3DMODE_HEADRELATIVE)
        side = len > 0 ? x / len : 0;
    else if (rl > 0 && len > 0)
        side = (x * rx + y * ry + z * rz) / (rl * len);
    float gl = side > 0 ? 1 - side : 1, gr = side < 0 ? 1 + side : 1;
    b->g3l = (s32)(g * gl * 32768);
    b->g3r = (s32)(g * gr * 32768);
}
