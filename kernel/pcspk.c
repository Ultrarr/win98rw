/* SPDX-License-Identifier: GPL-2.0-or-later
 * The PC speaker: tones, and 8-bit samples by pulse width modulation, for
 * the machines without a sound chip (the Libretto 20CT). Vendor API
 * functions 406h-40Bh (INT 2Fh AX=168Ah "W98RW", see kdrv.c); WINMM's
 * speaker driver (w32/winmm/spk.c) and KERNEL32's Beep use them.
 *
 * The speaker is either on or off: it has no levels. A level is made by
 * switching it fast: the PIT runs at a carrier of about 18.6 kHz (channel
 * 0, its IRQ 0), and at each tick channel 2 (the speaker's) is started in
 * mode 0 with a count. Its output is low for that count and high for the
 * rest of the tick, and the speaker cone, too slow to follow the carrier,
 * settles at the average: the sample. This is the classic way DOS players
 * did it (and Linux's pcsp driver); our code is our own.
 *
 * Each tick costs an interrupt, so the work per tick is a few
 * instructions in the fast path of IRQ 0 (isr.asm): take the sample from
 * the ring buffer the driver fills, look up its count, write it to port
 * 42h, step through the ring at the stream's rate (the carrier is faster:
 * samples are held), and end the IRQ. Only every pcspk.k-th tick goes on
 * to the kernel's timer as usual, so the VMs and the clock see the period
 * they asked for (vtd.c). On an emulated 486 DX4/75 a tick is some 600
 * cycles, most of them the interrupt itself and the two port writes: about
 * an eighth of the processor while samples play (docs/testing/sound.md).
 *
 * Silence costs nothing: programs leave their sound running when there is
 * nothing to hear (DirectSound's primary buffer). After QUIET_AFTER ms of
 * silent samples the carrier stops and the PIT goes back to its normal
 * period; the place in the ring moves on by the clock, and the timer, now
 * at least every 5 ms, looks AHEAD ms further for sound. The speaker is
 * left high then, not at the middle, so the middle moves there and back in
 * small steps (lean): at once it would click. A pause does the same without
 * the steps, as its last count runs out anyway.
 *
 *   406h  play: EBX = physical address of the ring (RAM, 8-bit unsigned
 *         mono samples), ECX = its size in bytes, DX = the samples' rate
 *         in Hz (at most the carrier's), high word of EDX = volume 0-256,
 *         ESI = PIT counts a carrier tick (40-255; 0: 64, 18643 Hz). The
 *         ring plays over and over from its start. EAX = 0.
 *   407h  stop playing (also ends a tone)
 *   408h  EBX = samples taken from the ring since 406h, ECX = 1 if playing,
 *         EDX = the carrier's PIT counts
 *   409h  EBX = volume 0-256, ECX = 1 to pause, 0 to go on
 *   40Ah  tone: EBX = Hz (0 ends it), ECX = ms (0FFFFFFFFh: until ended).
 *         EAX = 5 while samples play (the speaker is taken).
 *   40Bh  for the tests: the next EBX counts written to channel 2 (at
 *         most 65536) go to the kernel log as "pcspk tap:" lines in hex
 *         when the samples stop (writing them takes longer than many ticks:
 *         the sound would lose those); scripts/pcspk2wav.py makes a WAVE
 *         file of them. In QEMU, whose speaker does not play
 *         them, that is how the tests hear the samples.
 * Errors: EAX = 87 (bad argument).
 *
 * A tick that comes while interrupts are off for longer than a tick (or
 * while QEMU is busy) is lost, and the clock, counted in ticks, falls
 * behind. So while samples play, the slow tick watches the RTC's seconds
 * too and puts the clock ahead when a second ends before the clock says
 * so; it stays within a slow tick (55 ms) of the RTC. Port 70h of the
 * VMs is trapped for that: the RTC index a VM chose is written back after
 * the kernel's look, in case the VM was between its write to 70h and its
 * read of 71h. When more than 40 % of the ticks are lost in three seconds
 * of sound running, the machine cannot serve them (QEMU in real time, above
 * all on a Windows host): then the samples are given up until the next
 * start, and the sound's position goes by the clock, as in silence. (Our
 * choice; the clock of Windows 9x counts timer ticks.) */
#include "kernel.h"
#include "../common/vendor/drivers.h"

struct pcspk_fast pcspk = { .k = 1 };
u32 spk_period;                         /* PIT counts: how often pcspk_timer must come (vtd.c), 0: any */
/* isr.asm's PS_* offsets */
_Static_assert(__builtin_offsetof(struct pcspk_fast, pass) == 36 &&
               __builtin_offsetof(struct pcspk_fast, table) == 40 &&
               __builtin_offsetof(struct pcspk_fast, tap_left) == 300 &&
               __builtin_offsetof(struct sched_hint, clock.sub) == 164, "struct pcspk_fast and isr.asm");
u32 pcspk_div;                          /* the carrier's PIT counts while it runs (vtd.c) */
static u32 carrier_div, hz;             /* the same also while it rests, and the samples' rate */
static u32 vol = 256;
static u8 tone_on;
#define QUIET_AFTER 200u                /* ms */
#define AHEAD 15u
#define LEAN_MS 4u                      /* a step of the middle's way, each LEAN_STEP counts */
#define LEAN_STEP 2u
#define TIMER_5MS 5965u
static u8 resting, rested;              /* playing, but the carrier does not run; it did not once before */
static u8 paused;                       /* by the program */
static u8 silent;                       /* since silent_at */
static u32 silent_at, lean_at, lean;    /* how far the middle is moved, counts, and since when */
static u32 rest_frac;                   /* of a sample, in 1193182ths */
static u64 rest_at;                     /* vtd_counts() that pos belongs to */
static u32 tone_end;                    /* vtd_ms() at its end, 0: none */
static u8 cmos_hooked, cmos_index;      /* the RTC index the VMs chose last */
static int rtc_last = -1;               /* the RTC's second at the last look, -1: none yet */
static u8 anchored;
static u8 *tapbuf;
static u32 tap_n;                       /* counts asked of the tap, 0: none */
static u32 anchor_ms, edges;            /* the clock at a second's start, and seconds since */
static u32 edge_ms, look_ms;            /* the clock when the last one ended, and at the last look */
static u8 bad;                          /* seconds of sound running that lost more */
static u8 hopeless;                     /* the machine cannot serve the carrier: no samples until it restarts */
#define LOOK_FROM 900u                  /* ms after an edge: every tick looks */
#define LOOK_STEP 20u                   /* before that, for when most ticks are lost */
#define LAG_MAX 400u                    /* ms of a second lost: so many ticks out of a thousand */
#define BAD_MAX 3                       /* such seconds running, and the samples are given up */

static u32 cmos_in(u16 port, int size)
{
    u32 v = inb(port);
    if (size > 1)
        v |= (u32)inb((u16)(port + 1)) << 8;
    return v;
}

static void cmos_out(u16 port, u32 v, int size)
{
    cmos_index = (u8)v;
    outb(port, (u8)v);
    if (size > 1)
        outb((u16)(port + 1), (u8)(v >> 8));
}

static int rtc_second(void)             /* -1 while the RTC updates */
{
    int s = -1;
    outb(0x70, 0x0A);
    if (!(inb(0x71) & 0x80)) {
        outb(0x70, 0x00);
        s = inb(0x71);
    }
    outb(0x70, cmos_index);
    return s;
}

/* A new RTC second: where the clock should be */
static void rtc_check(void)
{
    u32 now = vtd_ms();
    if (now - edge_ms < LOOK_FROM && now - look_ms < LOOK_STEP)
        return;                         /* a look is six port accesses */
    look_ms = now;
    int s = rtc_second();
    if (s < 0)
        return;
    s = (s >> 4) * 10 + (s & 15);
    if (s == rtc_last)
        return;
    int first = rtc_last < 0;
    u32 ended = (u32)(s + 60 - rtc_last) % 60;
    rtc_last = s;
    if (first)
        return;                         /* the start of a second is not known yet */
    edge_ms = now;
    edges += ended;
    int lag = (int)(anchor_ms + edges * 1000 - now);
    if (!anchored || ended > 3 || lag < -3000) {    /* or the RTC was set */
        anchored = 1;
        anchor_ms = now;
        edges = 0;
        return;
    }
    bad = lag > (int)(LAG_MAX * ended) ? (u8)(bad + 1) : 0;
    if (bad >= BAD_MAX)
        hopeless = 1;
    if (lag > 0) {
        vtd_add_ms((u32)lag);
        edge_ms += (u32)lag;
    }
}

static void speaker(int on)             /* port 61h: bit 0 channel 2's gate, bit 1 to the speaker */
{
    u8 v = inb(0x61);
    outb(0x61, on ? (u8)(v | 3) : (u8)(v & ~3u));
}

/* sample -> count: low for the count, high for the rest of the tick;
 * 128 is half and half */
static void make_table(void)
{
    u32 d = carrier_div;
    for (u32 s = 0; s < 256; s++) {
        int v = ((int)s - 128) * (int)vol / 256;
        int c = (int)d / 2 - v * ((int)d - 2) / 256 - (int)lean;
        if (c < 1)
            c = 1;
        if (c > (int)d - 1)
            c = (int)d - 1;
        pcspk.table[s] = (u8)c;
    }
}

static void tone_off(void)
{
    if (!tone_on)
        return;
    tone_on = 0;
    speaker(0);
}

static void tap_dump(u32 div)
{
    u32 n = tap_n - pcspk.tap_left;
    static const char hex[] = "0123456789abcdef";
    pcspk.tap_left = 0;
    tap_n = 0;
    kprintf("pcspk tap: %u counts of %u\n", n, div);
    for (u32 i = 0; i < n; i += 96) {
        char line[2 * 96 + 1];
        u32 k = n - i < 96 ? n - i : 96;
        for (u32 j = 0; j < k; j++) {
            line[2 * j] = hex[tapbuf[i + j] >> 4];
            line[2 * j + 1] = hex[tapbuf[i + j] & 15];
        }
        line[2 * k] = 0;
        kprintf("pcspk tap: %s\n", line);
    }
}

static int playing(void) { return pcspk.on || resting; }

static void timer_period(u32 p)
{
    if (spk_period != p) {
        spk_period = p;
        vtd_recalc();
    }
}

/* Channel 2 at the sample at pos, and the carrier runs */
static void carrier_on(void)
{
    resting = 0;
    rtc_last = -1;
    anchored = 0;
    pcspk.frac = 0;
    make_table();
    outb(0x43, 0x90);                   /* channel 2: low byte only, mode 0 */
    outb(0x42, pcspk.table[pcspk.ring[pcspk.pos]]);
    pcspk.on = 1;
    vtd_speaker_rate(carrier_div);      /* the fast path starts with the next tick */
}

static void carrier_off(void)
{
    pcspk.on = 0;
    vtd_speaker_rate(0);
    resting = 1;
    rest_frac = 0;
    rest_at = vtd_counts();
}

/* The place in the ring while the carrier rests */
static void rest_advance(void)
{
    u64 now = vtd_counts();
    u32 d = now - rest_at > 1193182 ? 1193182 : (u32)(now - rest_at);
    rest_at = now;
    if (paused)
        return;
    while (d) {                         /* parts whose product fits */
        u32 part = d < 65536 ? d : 65536, t = rest_frac + part * hz, n = t / 1193182;
        rest_frac = t % 1193182;
        pcspk.played += n;
        pcspk.pos = (pcspk.pos + n) % pcspk.size;
        d -= part;
    }
}

/* Is there sound in the next AHEAD ms of the ring? */
static int sound_ahead(void)
{
    u32 n = hz * AHEAD / 1000, at = pcspk.pos;
    if (n > pcspk.size)
        n = pcspk.size;
    while (n) {
        if (at >= pcspk.size)
            at = 0;
        if (n >= 4 && pcspk.size - at >= 4) {
            if (*(u32 *)(pcspk.ring + at) != 0x80808080u)
                return 1;
            at += 4;
            n -= 4;
        } else {
            if (pcspk.ring[at] != 0x80)
                return 1;
            at++;
            n--;
        }
    }
    return 0;
}

static void silence_check(void)
{
    u32 full = carrier_div / 2 - 1, now;    /* the middle at a count of 1: high all the time */
    if (resting) {
        rest_advance();
        if (!paused && !hopeless && sound_ahead()) {
            silent = 0;
            lean = full;
            lean_at = vtd_ms();
            carrier_on();
        }
        return;
    }
    if (sound_ahead()) {
        silent = 0;
        if (!lean) {
            timer_period(0);
            return;
        }
    } else {
        now = vtd_ms();
        if (!silent) {
            silent = 1;
            silent_at = now;
        }
        if (now - silent_at < QUIET_AFTER && !lean)
            return;
        timer_period(TIMER_5MS);
        if (now - silent_at >= QUIET_AFTER && lean >= full) {
            carrier_off();
            if (!rested)
                kprintf("pcspk: silence, the carrier rests\n");
            rested = 1;
            return;
        }
    }
    now = vtd_ms();
    if (now - lean_at < LEAN_MS)
        return;
    lean_at = now;
    if (silent && now - silent_at >= QUIET_AFTER)
        lean = lean + LEAN_STEP > full ? full : lean + LEAN_STEP;
    else
        lean = lean > LEAN_STEP ? lean - LEAN_STEP : 0;
    make_table();
}

static void stop(void)
{
    tone_off();
    if (!playing())
        return;
    if (resting)
        rest_advance();
    pcspk.on = 0;
    resting = rested = paused = silent = 0;
    lean = 0;
    vtd_speaker_rate(0);
    timer_period(0);
    speaker(0);
    outb(0x43, 0xB6);                   /* channel 2 as the BIOS keeps it: square wave */
    kprintf("pcspk: stopped, %u samples\n", pcspk.played);
    if (tap_n)
        tap_dump(carrier_div);
}

void pcspk_timer(void)
{
    if (pcspk.on)
        rtc_check();
    if (hopeless && pcspk.on) {
        kprintf("pcspk: most of the timer's interrupts are lost, no samples from now on\n");
        carrier_off();
        timer_period(TIMER_5MS);
    }
    if (playing())
        silence_check();
    if (tone_on && tone_end && (int)(vtd_ms() - tone_end) >= 0)
        tone_off();
}

void pcspk_client_gone(void) { stop(); }

void pcspk_vendor_call(struct regs *r)
{
    switch (r->eax) {
    case W98RW_SPK_PLAY: {
        u32 phys = r->ebx, n = r->ecx, rate = r->edx & 0xFFFF, v = r->edx >> 16, div = r->esi ? r->esi : 64;
        u32 top = mm_total_frames() * 4096;
        if (!n || phys >= top || n > top - phys || div < 40 || div > 255 || !rate || v > 256)
            break;
        u32 carrier = 1193182 / div;
        if (rate > carrier)
            break;
        stop();
        if (!cmos_hooked) {
            cmos_hooked = 1;
            cmos_index = 0x0D;          /* the BIOS leaves D (status) selected */
            v86_port_hook(0x70, cmos_in, cmos_out);
        }
        pcspk.ring = (u8 *)P2V(phys);
        pcspk.size = n;
        pcspk.pos = pcspk.played = 0;
        pcspk.step = rate >= carrier ? 0xFFFF : rate * 65536 / carrier;
        carrier_div = div;
        hz = rate;
        vol = v;
        speaker(1);
        if (hopeless) {
            carrier_off();
            timer_period(TIMER_5MS);
        } else {
            carrier_on();
        }
        kprintf("pcspk: %u Hz samples on a %u Hz carrier\n", rate, carrier);
        r->eax = 0;
        return;
    }
    case W98RW_SPK_STOP:
        stop();
        r->eax = 0;
        return;
    case W98RW_SPK_STATUS:
        if (resting)
            rest_advance();
        r->ebx = pcspk.played;
        r->ecx = (u32)playing();
        r->edx = playing() ? carrier_div : 0;
        r->eax = 0;
        return;
    case W98RW_SPK_CONTROL:
        if (r->ebx > 256)
            break;
        vol = r->ebx;
        if (playing()) {
            if (resting)
                rest_advance();         /* up to now with the old state */
            paused = r->ecx != 0;
            if (pcspk.on)
                make_table();
            if (paused && !resting)
                carrier_off();          /* channel 2 runs out, the speaker stays put */
            timer_period(resting ? TIMER_5MS : spk_period);
        }
        r->eax = 0;
        return;
    case W98RW_SPK_TAP:
        if (!r->ebx || r->ebx > 65536 || tap_n || !playing())
            break;
        if (!tapbuf && !(tapbuf = heap_alloc(65536, 0)))
            break;
        pcspk.tap = tapbuf;
        tap_n = r->ebx;
        pcspk.tap_left = r->ebx;
        r->eax = 0;
        return;
    case W98RW_SPK_TONE: {
        if (playing()) {
            r->eax = 5;
            return;
        }
        u32 hz = r->ebx;
        if (!hz) {
            tone_off();
            r->eax = 0;
            return;
        }
        if (hz < 19 || hz > 20000)
            break;
        u32 d = 1193182 / hz;
        outb(0x43, 0xB6);               /* channel 2: low and high byte, square wave */
        outb(0x42, (u8)d);
        outb(0x42, (u8)(d >> 8));
        speaker(1);
        tone_on = 1;
        tone_end = r->ecx == 0xFFFFFFFFu ? 0 : vtd_ms() + (r->ecx ? r->ecx : 1);
        if (!tone_end && r->ecx != 0xFFFFFFFFu)
            tone_end = 1;
        r->eax = 0;
        return;
    }
    }
    r->eax = 87;
}
