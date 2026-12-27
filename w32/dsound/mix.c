/* The DirectSound software mixer: playing secondary buffers are resampled
 * (linear interpolation; nearest on a 486), scaled by volume, pan and 3D
 * gains in Q15 fixed point, summed in 32 bits and written into the card's
 * ring a little ahead of its play position ("the lead", which grows when
 * the program lets the mixer run late). It runs on a thread of its own
 * (mix_run) and from the program's DirectSound calls. The loops over the
 * samples are the kernels of mixk.c (integer) and mixmmx.c (MMX), picked
 * here on the first use.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"
#include "mixk.h"

#define BLOCK 256                       /* frames mixed at a time */
#define GRAIN 16                        /* and always so many times over: the MMX loops take them in eights */
#define LEAD_MS 40
#define LEAD_STEP_MS 20
#define SPARE_MS 25                     /* so much of the lead left: a program's call need not mix */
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

/* hundredths of dB (<= 0) to Q15 */
s32 db_gain(LONG mb)
{
    if (mb >= 0)
        return 32768;
    if (mb <= -10000)
        return 0;
    u32 x = (u32)-mb;
    return (s32)((dbtab[x % 602] >> (x / 602)) >> 15);
}

/* and back: the least attenuation that gives no more than g */
LONG gain_db(s32 g)
{
    LONG lo = 0, hi = 10000;
    while (lo < hi) {
        LONG mid = (lo + hi) / 2;
        if (db_gain(-mid) > g)
            lo = mid + 1;
        else
            hi = mid;
    }
    return -lo;
}

/* 32768 is a gain only for both sides (mixk.h) */
static void both_or_less(s32 *l, s32 *r)
{
    if (*l != *r) {
        *l = *l < 32768 ? *l : 32767;
        *r = *r < 32768 ? *r : 32767;
    }
}

/* volume and pan (hundredths of dB) to the two sides' gains */
static void side_gains(LONG vol, LONG pan, s32 *l, s32 *r)
{
    *l = db_gain(vol - (pan > 0 ? pan : 0));
    *r = pan ? db_gain(vol + (pan < 0 ? pan : 0)) : *l;
    both_or_less(l, r);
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
static twice_fn twice = twice_c;
static u8 nearest, have_mmx;

/* once: the kernels and the table of gains */
static void mix_setup(void)
{
    static int once;
    if (once)
        return;
    once = 1;
    dbtab_init();
    u32 fam = 4, feat = 0;
    if (!cpu_info(&fam, &feat))
        fam = 4;
    char e[16];
    DWORD n = GetEnvironmentVariableA("W98RW_DSCPU", e, sizeof e);
    if (n && n < sizeof e) {
        if (!stricmp_(e, "486"))
            fam = 4, feat = 0;
        else if (!stricmp_(e, "pentium"))
            fam = 5, feat = 0;
    }
    nearest = fam <= 4;
    have_mmx = (feat >> 23) & 1;
    if (have_mmx) {
        kern = mixk_mmx;
        putk = putk_mmx;
        twice = twice_mmx;
    }
    dbgout("dsound: mixer %s\n", have_mmx ? "MMX" : nearest ? "integer, nearest frame" : "integer");
}

/* silence in n bytes of the ring from off on */
static void silence(u32 off, u32 n)
{
    u32 r = card.ring_size, o = off % r, a = n < r - o ? n : r - o;
    int z = card.pfmt.wBitsPerSample == 8 ? 0x80 : 0;
    memset(card.ring + o, z, a);
    memset(card.ring, z, n - a);
}

/* ms of the card's sound in bytes, whole frames */
static u32 ms_bytes(u32 ms) { return card.pfmt.nAvgBytesPerSec * ms / 1000 / card.hw_frame * card.hw_frame; }

/* Looks at the card once: card.heard is what the hardware played. Returns
 * what the card took of the ring. */
static u32 look(void)
{
    card.heard = snd.heard();
    return snd.share->played;
}

/* the first ring byte the mixer may write now, on a whole frame */
static u32 first_free(void) { return (look() + card.guard + card.hw_frame - 1) / card.hw_frame * card.hw_frame; }

/* the ring as it was opened last, by this process or another: the buffers
 * that play go on from where they are */
static void attach(void)
{
    card.epoch = snd.share->epoch;
    snd.format(&card.pfmt);
    card.ring = snd.ring(&card.ring_size, &card.guard);
    card.hw_frame = card.pfmt.nBlockAlign;
    card.mixed = first_free();
    card.lead = ms_bytes(LEAD_MS);
    if (card.lead > card.ring_size / 2)  /* a VxD can give us a smaller ring */
        card.lead = card.ring_size / 2;
    for (struct dsdev *d = card.devs; d; d = d->next)
        for (struct dsbuf *b = d->bufs; b; b = b->next) {
            b->started_at = card.mixed;
            b->start_pos = b->pos;
            b->end_at = card.mixed;     /* one that has ended: its last piece went with the old ring */
        }
}

int mix_open(const WAVEFORMATEX *f, int again)
{
    mix_setup();
    card.nearest = nearest;
    MMRESULT r = again ? snd.reopen(f) : snd.open(f, NULL);     /* we mix on our own thread (mix_run) */
    if (snd.share->open && (!r || card.epoch != snd.share->epoch))
        attach();                       /* also after a format that failed: it has the old one again */
    return (int)r;
}

/* Silence after what was mixed, up to the guard behind the card's
 * position: when the mixer runs late (the program or the system held
 * it up), the card plays this and not the sound of one ring ago. Only
 * what the card freed since the last call is written. With other
 * processes WINMM does it (snd.silence). */
static void silence_ahead(u32 p)
{
    u32 r = card.ring_size, lim = p + r - card.guard;
    u32 from = (int)(card.mixed - snd.share->silenced) > 0 ? card.mixed : snd.share->silenced;
    if ((int)(lim - from) <= 0)
        return;
    if (lim - from > r)
        from = lim - r;
    silence(from, lim - from);
    snd.share->silenced = lim;
}

/* frames of b for one of the card, 16.16. One DIV: the quotient fits, as
 * no rate is 65536 times another. */
static u32 step_of(const struct dsbuf *b)
{
    u32 q, r;
    __asm__("divl %4" : "=a"(q), "=d"(r) : "a"(b->freq << 16), "d"(b->freq >> 16), "rm"(card.pfmt.nSamplesPerSec) : "cc");
    return q;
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

/* what the mixer multiplies the two sides by (mixk.h) */
void buf_gains(const struct dsbuf *b, s32 *l, s32 *r)
{
    side_gains(b->vol, b->pan, l, r);
    if (b->flags & DSBCAPS_CTRL3D) {
        *l = *l * b->g3l >> 15;
        *r = *r * b->g3r >> 15;
        both_or_less(l, r);
    }
}

/* n frames being mixed: acc, stereo pairs, and half,
 * the buffers at half the card's rate, frame by frame. 11 kHz sounds on a
 * 22 kHz card are what most games play: they are summed first and
 * interpolated once, all together (twice). */
struct block {
    s32 acc[2 * BLOCK], half[BLOCK + 2];
    u32 n, at;                          /* at: ring position of acc[0] */
    int halves;                         /* half is in use */
};

/* mixes b with the gains gl and gr */
static void mix_one(struct dsbuf *b, struct block *k, s32 gl, s32 gr)
{
    struct mixsrc s;
    u32 step = step_of(b), n = k->n;
    s.mem = b->data->mem;
    if (b->nfx) {                       /* the effects' copy, processed as far as this block reads */
        fx_ahead(b, (u32)(((u64)b->frac + (u64)n * step) >> 16) + 2);
        s.mem = b->fxmem;
    }
    s.frames = b->frames;
    s.idx = b->pos;
    s.frac = b->frac;
    s.gl = gl;
    s.gr = gr;
    s.bits = b->isfloat ? MIXK_FLOAT : (u8)b->fmt.wBitsPerSample;
    s.ch = (u8)b->fmt.nChannels;
    s.looping = b->looping;
    int half = step == 32768 && !b->frac;
    u32 done;
    if (half) {
        if (!k->halves)
            memset(k->half, 0, (n + 2) * 4);
        k->halves = 1;
        s.step = 65536;
        s.lerp = 0;
        done = kern(&s, k->half, n / 2);
        if (!s.ended)                   /* the frame after them, for the interpolation */
            mixk_one(&s, k->half + n);
    } else {
        s.step = step;
        s.lerp = !card.nearest && step != 65536;
        done = kern(&s, k->acc, n);
    }
    if (s.ended) {
        ended(b, k->at + (done << half) * card.hw_frame);
        return;
    }
    b->pos = s.idx;
    b->frac = s.frac;
}

/* a playing buffer moves on by n frames that are not heard. at: where the
 * data ended if its end is among them */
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
        idx -= b->frames;
        if (idx >= b->frames)
            idx %= b->frames;
    }
    b->pos = (u32)idx;
    if (b->nfx)
        fx_restart(b, 0);
}

/* output frames until b's data ends, at most n */
static u32 frames_left(const struct dsbuf *b, u32 n)
{
    u32 step = step_of(b);
    u64 k = (((u64)(b->frames - b->pos) << 16) - b->frac + step - 1) / step;
    return k < n ? (u32)k : n;
}

/* n frames of the sum to the ring. shared: another process plays too, and
 * WINMM adds them to its sound; heard: there is something in them */
static void put(s32 *acc, u32 n, int shared, int heard)
{
    s32 g = db_gain(snd.share->volume);
    u32 r = card.ring_size, o = card.mixed % r, f = card.hw_frame, at = card.mixed;
    card.mixed += n * f;
    if (!heard) {                       /* there is silence, or the others' sound */
        if (shared)
            return;
        if ((int)(snd.share->silenced - card.mixed) < 0)
            silence(at, n * f);
        snd.share->written = card.mixed;
        return;
    }
    if (g != 32768)
        for (u32 i = 0; i < 2 * n; i++)
            acc[i] = (s32)((s64)acc[i] * g >> 15);
    int bits = card.pfmt.wBitsPerSample, ch = card.pfmt.nChannels;
    if (shared) {
        u8 out[BLOCK * 4];
        putk(acc, out, n, bits, ch);
        snd.add(card.epoch, at, out, n * f);
        return;
    }
    while (n) {                         /* up to the end of the ring, then from its start */
        u32 k = (r - o) / f;
        if (k > n)
            k = n;
        putk(acc, card.ring + o, k, bits, ch);
        acc += 2 * k;
        n -= k;
        o = (o + k * f) % r;
    }
    snd.share->written = card.mixed;
}

static void check_notify(struct dsbuf *b, u32 now)
{
    u32 from = b->last_play, to = now * b->frame;
    if (to == from - b->frame)          /* still on the frame Play started at (buf_signal_start) */
        return;
    b->last_play = to;
    if (from == to)
        return;
    for (u32 i = 0; i < b->nnotify; i++) {
        u32 o = b->notify[i].dwOffset;
        if (o == (DWORD)DSBPN_OFFSETSTOP)
            continue;
        int hit = from < to ? o >= from && o < to : o >= from || o < to;
        if (hit && b->notify[i].hEventNotify)
            SetEvent(b->notify[i].hEventNotify);
    }
}

/* Play: the play cursor is at its start position already, so an offset
 * in the frame it starts on is reached now */
void buf_signal_start(struct dsbuf *b)
{
    u32 at = b->pos * b->frame;
    for (u32 i = 0; i < b->nnotify; i++) {
        u32 o = b->notify[i].dwOffset;
        if (o != (DWORD)DSBPN_OFFSETSTOP && o >= at && o < at + b->frame && b->notify[i].hEventNotify)
            SetEvent(b->notify[i].hEventNotify);
    }
    b->last_play = at + b->frame;
}

void buf_signal_stop(struct dsbuf *b)
{
    for (u32 i = 0; i < b->nnotify; i++)
        if (b->notify[i].dwOffset == (DWORD)DSBPN_OFFSETSTOP && b->notify[i].hEventNotify)
            SetEvent(b->notify[i].hEventNotify);
}

u32 buf_play_cursor(const struct dsbuf *b)
{
    if (!b->playing || !b->dev->open)
        return b->pos;
    u32 p = card.heard;
    if (b->ending && (int)(p - b->end_at) >= 0)
        return 0;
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

/* The foreground window decides which buffers are heard, as on Windows 98
 * SE (docs/directx/dsound.md "Deferred 3D settings and focus"). USER32
 * only if the program has it: one without has no window. */
static HWND (WINAPI *get_foreground)(void);
static DWORD (WINAPI *get_window_thread)(HWND, DWORD *);
static HWND (WINAPI *get_desktop)(void);

static DWORD thread_of(HWND h) { return h && h != get_desktop() ? get_window_thread(h, NULL) : 0; }

/* for SetCooperativeLevel, which finds the functions */
DWORD window_thread(HWND h)
{
    if (!get_desktop && GetModuleHandleA("USER32.DLL")) {
        HMODULE u = LoadLibraryA("USER32.DLL");     /* it stays as long as we do */
        get_foreground = (void *)GetProcAddress(u, "GetForegroundWindow");
        get_window_thread = (void *)GetProcAddress(u, "GetWindowThreadProcessId");
        get_desktop = (void *)GetProcAddress(u, "GetDesktopWindow");
    }
    return get_desktop ? thread_of(h) : 0;
}

/* the thread of the foreground window. The three functions only read
 * USER32's tables, so the mixer's thread never waits in them. */
static DWORD focus_thread(void) { return get_desktop ? thread_of(get_foreground()) : 0; }

int focus_has(const struct dsdev *d) { return d->tid && d->tid == focus_thread(); }

/* the DirectSound object, of any process, with a level and a window of
 * thread fg; writes: one that writes the primary buffer */
static const struct sndobj *object_of(DWORD fg, int writes)
{
    const struct sndshare *s = snd.share;
    for (u32 i = 0; fg && i < s->nobjs; i++)
        if (s->objs[i].tid == fg && s->objs[i].pid && (!writes || s->objs[i].level == DSSCL_WRITEPRIMARY))
            return &s->objs[i];
    return NULL;
}

const struct sndobj *ring_writer(void) { return object_of(focus_thread(), 1); }

/* a buffer that is heard now, fg being the foreground window's thread. A
 * sticky one goes silent when that window is another DirectSound object's. */
static int audible(const struct dsbuf *b, DWORD fg)
{
    if ((b->flags & DSBCAPS_GLOBALFOCUS) || (fg && b->dev->tid == fg))
        return 1;
    return (b->flags & DSBCAPS_STICKYFOCUS) && !object_of(fg, 0);
}

int buf_heard(const struct dsbuf *b) { return audible(b, focus_thread()); }

/* Several processes have the one card. It has the primary format of the
 * one that was in front last, the leader; when another opened it anew,
 * this one goes on in the new ring. 0: it is not open now */
static int mix_sync(DWORD fg)
{
    struct sndshare *s = snd.share;
    if (s->leader != card.pid) {
        int front = !s->leader;
        for (struct dsdev *d = card.devs; d && !front; d = d->next)
            front = d->open && d->tid && d->tid == fg;
        if (front) {
            s->leader = card.pid;
            if (s->wants != card.pid)
                s->wants = 0;
        }
    }
    if (s->wants && s->wants != card.pid) {
        snd.give();
        if (!s->open)
            return 0;                   /* that process opens it */
    }
    if (s->leader == card.pid && card.wants && !s->foreign && s->open && memcmp(&card.want, &card.pfmt, sizeof card.want)) {
        /* a driver's primary may have only some formats: asked once */
        if (card.epoch == s->epoch && mix_open(&card.want, 1) != MMSYSERR_ALLOCATED)
            card.want = card.pfmt;
    }
    if (!s->open && mix_open(&card.want, 0))
        return 0;
    if (card.epoch != s->epoch)
        attach();
    return 1;
}

/* A program writes the ring itself: nothing is mixed, and every sound
 * buffer and every other object's primary buffer is lost until its
 * Restore. */
static void ring_held(void)
{
    card.held = 1;
    for (struct dsdev *d = card.devs; d; d = d->next)
        for (struct dsbuf *b = d->bufs; b; b = b->next) {
            if (b->lost || (b->primary && d->level == DSSCL_WRITEPRIMARY))
                continue;
            b->lost = 1;
            if (b->primary) {
                primary_plays(b, 0);
                continue;
            }
            if (b->hw)
                hw_stop(b);
            else
                b->pos = buf_play_cursor(b);
            b->frac = 0;
            b->playing = b->ending = 0;
        }
    if (!snd.share->foreign)            /* it has not restored its primary yet */
        snd.silence();
}

/* The objects of this process that write the ring lose the primary buffer
 * with the foreground. */
static void primary_focus(DWORD fg)
{
    for (struct dsdev *d = card.devs; d; d = d->next) {
        if (!d->open || d->level != DSSCL_WRITEPRIMARY || d->lost || (fg && d->tid == fg))
            continue;
        d->lost = 1;
        if (d->primary)
            primary_plays(d->primary, 0);
    }
}

/* the buffers that the hardware played out */
static void played_out(void)
{
    EACH_BUF(b)
        if (b->playing && b->ending && (int)(card.heard - b->end_at) >= 0) {
            if (b->nnotify)
                check_notify(b, b->frames);     /* the offsets up to its end were passed */
            b->playing = b->ending = 0;
            b->pos = 0;
            buf_signal_stop(b);
        }
}

/* the offsets that the play cursors reached */
static void notify_all(void)
{
    EACH_BUF(b)
        if (b->playing && b->nnotify && !b->primary)
            check_notify(b, buf_play_cursor(b));
}

/* The mixer comes after p + guard: the card played silence there
 * (silence_ahead). The buffers go on without it, and the lead grows. */
static void late(u32 low)
{
    u32 n = ((low - card.mixed + card.hw_frame - 1) / card.hw_frame + 1) & ~1u;
    int any = 0;
    EACH_BUF(b)
        if (b->playing && !b->ending && !b->primary && !b->hw) {
            skip(b, n, low);
            any = 1;
        }
    card.mixed += n * card.hw_frame;
    if (!any)
        return;
    u32 max = (card.ring_size / 2 < LEAD_MAX ? card.ring_size / 2 : LEAD_MAX) / card.hw_frame * card.hw_frame;
    u32 more = ms_bytes(LEAD_STEP_MS);
    if (card.lead + more <= max)
        card.lead += more;
}

/* n frames, a multiple of GRAIN and at most BLOCK, of all buffers into the ring */
static void mix_block(u32 n, DWORD fg, int shared)
{
    static struct block k __attribute__((aligned(8)));     /* under ds_cs */
    k.n = n;
    k.at = card.mixed;
    k.halves = 0;
    int any = 0;
    EACH_BUF(b) {
        if (!b->playing || b->ending || b->primary || b->hw)
            continue;
        s32 l = 0, r = 0;
        if (audible(b, fg))
            buf_gains(b, &l, &r);
        if (l | r | (s32)b->nfx) {      /* effects run on, as the sound does */
            if (!any)
                memset(k.acc, 0, n * 8);
            any = 1;
            mix_one(b, &k, l, r);
        } else {
            skip(b, n, k.at + frames_left(b, n) * card.hw_frame);
        }
    }
    if (k.halves)
        twice(k.half, k.acc, n, !card.nearest);
    put(k.acc, n, shared, any);
}

/* the driver's buffers follow the focus and the primary buffer's volume */
static void hw_focus(DWORD fg)
{
    EACH_BUF(b)
        if (b->hw && b->playing && (b->hw_heard != audible(b, fg) || b->hw_all != snd.share->volume))
            hw_volume(b);
}

void mix_update(void)
{
    if (!card.users)
        return;
    DWORD fg = focus_thread();
    if (!mix_sync(fg))
        return;
    primary_focus(fg);
    u32 p = look();
    if (object_of(fg, 1)) {
        ring_held();
        return;
    }
    if (snd.share->foreign)
        snd.take();
    if (card.held) {                    /* the mixer has the ring again */
        card.held = 0;
        card.mixed = first_free();
    }
    int shared = snd.share->users > 1;
    hw_focus(fg);
    played_out();
    u32 low = p + card.guard, target = low + card.lead;
    if ((int)(card.mixed - low) < 0) {
        late(low);
        target = low + card.lead;
    }
    /* all that is written below: the mixed part and the silence after it */
    u32 room = p + card.ring_size - card.guard - card.mixed;
    int locked = !shared && snd.lock && (int)room > 0 && snd.lock(card.mixed % card.ring_size, room);
    while ((int)(target - card.mixed) >= (int)(GRAIN * card.hw_frame)) {
        u32 n = (target - card.mixed) / card.hw_frame / GRAIN * GRAIN;
        mix_block(n < BLOCK ? n : BLOCK, fg, shared);
    }
    if (shared)
        snd.silence();
    else
        silence_ahead(p);
    if (locked)
        snd.unlock();
    notify_all();
}

/* no other program has DirectSound open, and no object writes the ring */
static int alone(void)
{
    const struct sndshare *s = snd.share;
    if (!s->open || s->users != 1 || s->leader != card.pid || s->foreign || card.epoch != s->epoch || card.held)
        return 0;
    for (u32 i = 0; i < s->nobjs; i++)
        if (s->objs[i].level == DSSCL_WRITEPRIMARY)
            return 0;
    return 1;
}

/* For the program's calls, which a game makes many times a frame: the
 * mixer's thread comes by every MIX_MS and mixes for them. They mix
 * themselves only when it did not come (something held it up). */
void mix_look(void)
{
    if (!card.users)
        return;
    if (alone()) {
        u32 spare = ms_bytes(SPARE_MS);
        u32 p = look();
        if ((int)(card.mixed - p - card.guard) >= (int)(spare < card.lead ? spare : card.lead / 2)) {
            played_out();
            notify_all();
            return;
        }
    }
    mix_update();
}

void mix_watch(void)
{
    if (card.users && !alone())
        mix_update();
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
    mix_setup();
    if (voices > 64 || !rate || mode > 3 || (mode == 3 && !have_mmx))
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
        mem[v] = mem_alloc_raw(bytes);
        if (!mem[v]) {
            while (v--)
                mem_free(mem[v]);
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
        side_gains(vol, pan, &s->gl, &s->gr);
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
        mem_free(mem[v]);
    if (sum)
        *sum = h;
    return (DWORD)((u64)(t1.QuadPart - t0.QuadPart) * 1000000 / (u64)f.QuadPart);
}

CRITICAL_SECTION ds_cs;

/* The mixer's own thread, as Windows 98's DirectSound has one: it mixes
 * every MIX_MS while the card is open. Mixing never runs on a thread of
 * the program outside the program's own DirectSound calls: a program may
 * suspend its other threads from a timer callback and then call
 * DirectSound there (the Miles Sound System of MechWarrior 2 does), and a
 * thread suspended while it mixed would hold the lock for ever. */
#define MIX_MS 10
#define IDLE_MS 20                      /* while nothing plays: Play has the lead to be heard in */
static HANDLE mix_th;
static volatile LONG mix_on;

/* Mixes, and returns the ms to the next time. A thread inside a DSOUND
 * method holds the lock and looks after the mixing itself, so this one
 * does not wait for it. */
static DWORD pump(void)
{
    if (!TryEnterCriticalSection(&ds_cs))
        return MIX_MS;
    mix_update();
    int any = 0;
    EACH_BUF(b)
        any |= b->playing && !b->hw;
    LeaveCriticalSection(&ds_cs);
    return any ? MIX_MS : IDLE_MS;
}

static DWORD WINAPI mix_thread(LPVOID arg)
{
    (void)arg;
    while (mix_on)
        Sleep(pump());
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
