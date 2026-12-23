/* The DirectSound software mixer: playing secondary buffers are resampled
 * (linear interpolation; nearest on a 486), scaled by volume, pan and 3D
 * gains in Q15 fixed point, summed in 32 bits and written into the card's
 * ring a little ahead of its play position ("the lead", which grows when
 * the program lets the mixer run late). It runs on a thread of its own
 * (mix_run) and from the program's DirectSound calls. The loops over the samples are the kernels of
 * mixk.c (integer) and mixmmx.c (MMX), picked here when DSOUND loads.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"
#include "mixk.h"

#define BLOCK 256                       /* frames mixed at a time */
#define LEAD_MS 40
#define LEAD_STEP_MS 20
#define LEAD_MAX 16384                  /* bytes: the lead grows no further, so Stop is heard soon */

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

/* CPUID leaf 1: family and feature bits; 0 without CPUID (a 486) */
static int cpu_info(u32 *family, u32 *features)
{
    u32 a, b;
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\t"
                     "pushl %0\n\tpopfl\n\tpushfl\n\tpopl %0\n\tpushl %1\n\tpopfl"
                     : "=&r"(a), "=&r"(b) :: "cc");
    if (!((a ^ b) & 0x200000))
        return 0;
    u32 eax = 1, ebx, ecx, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    *family = (eax >> 8) & 15;
    *features = edx;
    return 1;
}

/* The kernels for this CPU: a 486 mixes without interpolation (nearest
 * frame), the Pentium interpolates, and with MMX the MMX kernels do it.
 * W98RW_DSCPU=486 or =pentium picks the smaller ones (for tests and
 * comparisons). */
static mixk_fn kern = mixk_c;
static putk_fn putk = putk_c;
static u8 nearest, have_mmx;
static const char *kern_name = "integer";

static void pick_kernels(void)
{
    u32 fam = 4, feat = 0;
    if (!cpu_info(&fam, &feat))
        fam = 4;
    nearest = fam <= 4;
    have_mmx = (feat >> 23) & 1;
    char e[16];
    DWORD n = GetEnvironmentVariableA("W98RW_DSCPU", e, sizeof e);
    int force = n && n < sizeof e;
    if (force && !stricmp_(e, "486"))
        nearest = 1, have_mmx = 0;
    else if (force && !stricmp_(e, "pentium"))
        nearest = 0, have_mmx = 0;
    kern = mixk_c;
    putk = putk_c;
    kern_name = nearest ? "integer, nearest frame" : "integer";
    if (have_mmx) {
        kern = mixk_mmx;
        putk = putk_mmx;
        kern_name = "MMX";
    }
}

void mix_init(void)
{
    static int once;
    if (!once) {
        dbtab_init();
        pick_kernels();
        dbgout("dsound: mixer %s\n", kern_name);
        once = 1;
    }
    card.ring = snd.ring(&card.ring_size, &card.guard);
    card.hw_frame = card.pfmt.nBlockAlign;
    u32 p = snd.played() + card.guard;
    card.mixed = (p + card.hw_frame - 1) / card.hw_frame * card.hw_frame;
    card.lead = card.pfmt.nAvgBytesPerSec * LEAD_MS / 1000 / card.hw_frame * card.hw_frame;
    if (card.lead > card.ring_size / 2)  /* a VxD can give us a smaller ring */
        card.lead = card.ring_size / 2;
    card.nearest = nearest;
    /* silence from here on */
    int locked = snd.lock && snd.lock(0, card.ring_size);
    memset(card.ring, card.pfmt.wBitsPerSample == 8 ? 0x80 : 0, card.ring_size);
    if (locked)
        snd.unlock();
    card.silenced = p - card.guard + card.ring_size;
}

/* Silence after what was mixed, up to the guard behind the card's
 * position: when the mixer runs late (the program or the system held
 * it up), the card plays this and not the sound of one ring ago. Only
 * what the card freed since the last call is written. */
static void silence_ahead(u32 p)
{
    u32 r = card.ring_size, lim = p + r - card.guard;
    u32 from = (int)(card.mixed - card.silenced) > 0 ? card.mixed : card.silenced;
    if ((int)(lim - from) <= 0)
        return;
    if (lim - from > r)
        from = lim - r;
    u8 z = card.pfmt.wBitsPerSample == 8 ? 0x80 : 0;
    u32 n = lim - from, o = from % r, a = n < r - o ? n : r - o;
    memset(card.ring + o, z, a);
    if (n > a)
        memset(card.ring, z, n - a);
    card.silenced = lim;
}

static u32 step_of(struct dsbuf *b)
{
    return (u32)((u64)b->freq * 65536 / card.pfmt.nSamplesPerSec);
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
static void mix_one(struct dsbuf *b, s32 *acc, u32 n, u32 at)
{
    s32 gl = db_gain(b->vol + (b->pan > 0 ? -b->pan : 0));
    s32 gr = db_gain(b->vol + (b->pan < 0 ? b->pan : 0));
    if (b->flags & DSBCAPS_CTRL3D) {
        gl = gl * b->g3l >> 15;
        gr = gr * b->g3r >> 15;
    }
    struct mixsrc s;
    s.mem = b->data->mem;
    if (b->nfx) {                       /* the effects' copy, processed as far as this block reads */
        fx_ahead(b, (u32)(((u64)b->frac + (u64)n * step_of(b)) >> 16) + 2);
        s.mem = b->fxmem;
    }
    s.frames = b->frames;
    s.idx = b->pos;
    s.frac = b->frac;
    s.step = step_of(b);
    s.gl = gl;
    s.gr = gr;
    s.bits = b->isfloat ? MIXK_FLOAT : (u8)b->fmt.wBitsPerSample;
    s.ch = (u8)b->fmt.nChannels;
    s.looping = b->looping;
    s.lerp = !card.nearest && s.step != 65536;
    u32 done = kern(&s, acc, n);
    if (s.ended) {
        ended(b, at + done * card.hw_frame);
        return;
    }
    b->pos = s.idx;
    b->frac = s.frac;
}

/* the card went on without us: playing buffers move on by n frames */
static void skip(struct dsbuf *b, u32 n, u32 at)
{
    u64 f = (u64)b->frac + (u64)n * step_of(b);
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
    if (b->nfx)
        fx_restart(b, 0);
}

static void put(s32 *acc, u32 n)
{
    s32 g = db_gain(card.master);
    if (g != 32768)
        for (u32 i = 0; i < 2 * n; i++)
            acc[i] = (s32)((s64)acc[i] * g >> 15);
    u32 r = card.ring_size, o = card.mixed % r, f = card.hw_frame;
    card.mixed += n * f;
    int bits = card.pfmt.wBitsPerSample, ch = card.pfmt.nChannels;
    while (n) {                         /* up to the end of the ring, then from its start */
        u32 k = (r - o) / f;
        if (k > n)
            k = n;
        putk(acc, card.ring + o, k, bits, ch);
        acc += 2 * k;
        n -= k;
        o = (o + k * f) % r;
    }
}

static void check_notify(struct dsbuf *b, u32 now)
{
    if (!b->nnotify)
        return;
    static BOOL (WINAPI *set)(HANDLE);
    if (!set)
        set = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetEvent");
    u32 from = b->last_play, to = now * b->frame;
    if (to == from - b->frame)          /* still on the frame Play started at (buf_signal_start) */
        return;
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

/* Play: the play cursor is at its start position already, so an offset
 * in the frame it starts on is reached now */
void buf_signal_start(struct dsbuf *b)
{
    BOOL (WINAPI *set)(HANDLE) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetEvent");
    u32 at = b->pos * b->frame;
    for (u32 i = 0; set && i < b->nnotify; i++) {
        u32 o = b->notify[i].dwOffset;
        if (o != (DWORD)DSBPN_OFFSETSTOP && o >= at && o < at + b->frame && b->notify[i].hEventNotify)
            set(b->notify[i].hEventNotify);
    }
    b->last_play = at + b->frame;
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
    u32 p = snd.heard();
    if (b->ending) {
        if ((int)(p - b->end_at) >= 0)
            return 0;
    }
    if ((int)(p - b->started_at) < 0)
        return b->start_pos;
    u32 lag = (card.mixed - p) / card.hw_frame;
    u32 back = (u32)((u64)lag * step_of(b) >> 16);
    if (b->ending) {                    /* counted back from the end of the data */
        u32 left = (b->end_at - p) / card.hw_frame;
        u32 in = (u32)((u64)left * step_of(b) >> 16);
        return in < b->frames ? b->frames - in : 0;
    }
    if (back <= b->pos)
        return b->pos - back;
    return b->looping ? (b->pos + b->frames - back % b->frames) % b->frames : 0;
}

/* every buffer of every DirectSound object that holds the card */
#define EACH_BUF(b) for (struct dsdev *d_ = card.devs; d_; d_ = d_->next) \
                        if (d_->open) for (struct dsbuf *b = d_->bufs; b; b = b->next)

int card_writeprimary(void)
{
    for (struct dsdev *d = card.devs; d; d = d->next)
        if (d->open && d->level == DSSCL_WRITEPRIMARY)
            return 1;
    return 0;
}

void mix_update(void)
{
    if (!card.users || !card.ring || card_writeprimary())
        return;
    u32 p = snd.played(), heard = snd.heard();
    /* buffers that the hardware played out */
    EACH_BUF(b) {
        if (b->playing && b->ending && (int)(heard - b->end_at) >= 0) {
            check_notify(b, b->frames);   /* the offsets up to its end were passed */
            b->playing = b->ending = 0;
            b->pos = 0;
            buf_signal_stop(b);
        }
    }
    u32 low = p + card.guard;
    if ((int)(card.mixed - low) < 0) {    /* late: the card played silence (silence_ahead) */
        u32 n = (low - card.mixed + card.hw_frame - 1) / card.hw_frame;
        EACH_BUF(b)
            if (b->playing && !b->ending && !b->primary)
                skip(b, n, low);
        card.mixed += n * card.hw_frame;
        u32 max = (card.ring_size / 2 < LEAD_MAX ? card.ring_size / 2 : LEAD_MAX) / card.hw_frame * card.hw_frame;
        u32 more = card.pfmt.nAvgBytesPerSec * LEAD_STEP_MS / 1000 / card.hw_frame * card.hw_frame;
        if (card.lead + more <= max)
            card.lead += more;
    }
    u32 target = p + card.guard + card.lead;
    /* all that is written below: the mixed part and the silence after it */
    u32 room = p + card.ring_size - card.guard - card.mixed;
    int locked = snd.lock && (int)room > 0 && snd.lock(card.mixed % card.ring_size, room);
    s32 acc[2 * BLOCK];
    while ((int)(target - card.mixed) >= (int)card.hw_frame) {
        u32 n = (target - card.mixed) / card.hw_frame;
        if (n > BLOCK)
            n = BLOCK;
        memset(acc, 0, n * 8);
        EACH_BUF(b)
            if (b->playing && !b->ending && !b->primary)
                mix_one(b, acc, n, card.mixed);
        put(acc, n);
    }
    silence_ahead(p);
    if (locked)
        snd.unlock();
    EACH_BUF(b)
        if (b->playing && !b->primary)
            check_notify(b, buf_play_cursor(b));
}

/* DSTEST's measure of the mixer (exported): ms of sound of `voices`
 * buffers mixed into a 16-bit stereo ring at `rate` by the kernels of
 * `mode`: 0 the ones picked for this CPU, 1 integer without
 * interpolation (the 486's), 2 integer, 3 MMX. The buffers are of all
 * four formats, at rates that need resampling (every third at the
 * ring's), with volumes and pans. Returns the microseconds it took, or
 * 0FFFFFFFFh if this CPU has no such kernels; *sum gets a checksum of
 * the sound, the same for modes 2 and 3. */
static void bench_run(struct mixsrc *src, u32 voices, mixk_fn k, putk_fn pk, u32 frames, u32 *sum)
{
    static s32 acc[2 * BLOCK];
    static u8 out[BLOCK * 4];
    for (u32 done = 0; done < frames;) {
        u32 n = frames - done < BLOCK ? frames - done : BLOCK;
        memset(acc, 0, n * 8);
        for (u32 v = 0; v < voices; v++)
            k(&src[v], acc, n);
        pk(acc, out, n, 16, 2);
        for (u32 i = 0; sum && i < n * 4; i += 4)
            *sum = *sum * 31 + *(u32 *)(out + i);
        done += n;
    }
}

EXPORT DWORD WINAPI W98RW_DsMixBench(DWORD voices, DWORD rate, DWORD ms, DWORD mode, LPDWORD sum)
{
    static int once;
    if (!once) {
        dbtab_init();
        pick_kernels();
        once = 1;
    }
    if (mode == 3 && !have_mmx)
        return 0xFFFFFFFFu;
    if (voices > 64 || !rate || mode > 3)
        return 0xFFFFFFFFu;
    mixk_fn k = mode == 0 ? kern : mode == 3 ? mixk_mmx : mixk_c;
    putk_fn pk = mode == 0 ? putk : mode == 3 ? putk_mmx : putk_c;
    int lerp = mode == 0 ? !nearest : mode != 1;
    struct mixsrc src[64];
    u8 *mem[64];
    u32 seed = 1;
    for (u32 v = 0; v < voices; v++) {
        struct mixsrc *s = &src[v];
        memset(s, 0, sizeof *s);
        s->bits = v & 1 ? 16 : 8;
        s->ch = v & 2 ? 2 : 1;
        s->frames = 2205 + 7 * v;
        u32 bytes = s->frames * s->bits / 8 * s->ch;
        mem[v] = HeapAlloc(GetProcessHeap(), 0, bytes);
        if (!mem[v]) {
            while (v--)
                HeapFree(GetProcessHeap(), 0, mem[v]);
            return 0xFFFFFFFFu;
        }
        for (u32 i = 0; i < bytes; i++) {
            seed = seed * 1103515245u + 12345u;
            mem[v][i] = (u8)(seed >> 16);
        }
        s->mem = mem[v];
        u32 freq = v % 3 == 0 ? rate : 11025 + 997 * v;
        s->step = (u32)((u64)freq * 65536 / rate);
        s->lerp = (u8)(lerp && s->step != 65536);
        s->looping = 1;
        LONG vol = -(LONG)(v * 150 % 2000), pan = (LONG)(v * 733 % 4000) - 2000;
        s->gl = db_gain(vol + (pan > 0 ? -pan : 0));
        s->gr = db_gain(vol + (pan < 0 ? pan : 0));
    }
    struct mixsrc start[64];
    memcpy(start, src, voices * sizeof src[0]);
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    bench_run(src, voices, k, pk, rate * ms / 1000, NULL);
    QueryPerformanceCounter(&t1);
    u32 h = 0;                          /* then the first 0.1 s again, for the checksum */
    bench_run(start, voices, k, pk, rate / 10, &h);
    for (u32 v = 0; v < voices; v++)
        HeapFree(GetProcessHeap(), 0, mem[v]);
    if (sum)
        *sum = h;
    return (DWORD)((u64)(t1.QuadPart - t0.QuadPart) * 1000000 / (u64)f.QuadPart);
}

CRITICAL_SECTION ds_cs;

/* from the mixer's thread: a thread inside a DSOUND method holds the lock
 * and mixes itself, so this one does not wait for it */
static void ds_pump(void)
{
    if (!TryEnterCriticalSection(&ds_cs))
        return;
    mix_update();
    LeaveCriticalSection(&ds_cs);
}

/* The mixer's own thread, as Windows 98's DirectSound has one: it mixes
 * every MIX_MS while the card is open. Mixing never runs on a thread of
 * the program outside the program's own DirectSound calls: a program may
 * suspend its other threads from a timer callback and then call
 * DirectSound there (the Miles Sound System of MechWarrior 2 does), and a
 * thread suspended while it mixed would hold the lock for ever. */
#define MIX_MS 10
static HANDLE mix_th;
static volatile LONG mix_on;

static DWORD WINAPI mix_thread(LPVOID arg)
{
    (void)arg;
    while (mix_on) {
        ds_pump();
        Sleep(MIX_MS);
    }
    return 0;
}

/* The thread runs while the card is open and has ended when the card is
 * closed, before the program may unload DSOUND.DLL (MechWarrior 2 does,
 * between its menus and the simulation). */
void mix_run(int on)
{
    if (on == (mix_th != NULL))
        return;
    if (on) {
        mix_on = 1;
        mix_th = CreateThread(NULL, 0, mix_thread, NULL, CREATE_SUSPENDED, NULL);
        if (!mix_th) {
            mix_on = 0;
            return;                     /* the program's own calls still mix */
        }
        SetThreadPriority(mix_th, THREAD_PRIORITY_TIME_CRITICAL);
        timeBeginPeriod(MIX_MS);        /* the Sleep above wakes on time */
        ResumeThread(mix_th);
    } else {
        mix_on = 0;                     /* it only tries the lock, so it ends even while we hold it */
        WaitForSingleObject(mix_th, 1000);
        CloseHandle(mix_th);
        mix_th = NULL;
        timeEndPeriod(MIX_MS);
    }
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
