/* The PC speaker as a wave device, for machines without a sound chip (the
 * Libretto 20CT): 8-bit mono up to the carrier's rate (18643 Hz), played
 * by pulse width from the kernel's IRQ 0 (kernel/pcspk.c, vendor API
 * 406h-40Bh). It is the last driver card.c tries, so it is picked only
 * when no sound chip answers; W98RW_SOUND=spk picks it anyway.
 *
 * W98RW_PCSPK=n sets the PIT counts of a carrier tick (40-149, default
 * 64): a larger n is a lower carrier and fewer interrupts (less work for a
 * slow processor), with a lower top rate and a carrier more likely to be
 * heard. W98RW_PCSPK=0 turns the speaker off as a wave device.
 * W98RW_PCSPKTAP=n (the tests) copies the first n counts of each sound to
 * the kernel log (vendor API 40Bh).
 *
 * The MIDI side (spk_note) plays one note at a time as a square wave
 * (vendor API 40Ah), while no samples play.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../../common/vendor/drivers.h"

static u32 pdiv = 64, played, fresh;

static u32 carrier(void) { return 1193182 / pdiv; }

static int env_number(const char *name, u32 *n)
{
    char e[16];
    if (!env_get(name, e, sizeof e))
        return 0;
    *n = 0;
    for (const char *p = e; *p >= '0' && *p <= '9'; p++)
        *n = *n * 10 + (u32)(*p - '0');
    return 1;
}

static int spk_probe(void)
{
    u32 n;
    if (env_number("W98RW_PCSPK", &n)) {
        if (!n)
            return 0;
        if (n >= 40 && n <= 149)        /* 29829 to 8008 Hz: 8 kHz sound still plays */
            pdiv = n;
    }
    u32 b = 0, c = 0, d = 0;
    if (vendor(W98RW_SPK_STATUS, &b, &c, &d, 0))   /* a kernel without the speaker API */
        return 0;
    strncpy_(card.name, "PC Speaker", sizeof card.name);
    card.mid = MM_MICROSOFT;
    card.pid_wave = MM_MSFT_GENERIC_WAVEOUT;
    card.max_ch = 1;
    card.mix_steps = 0;
    memset(card.vol, 0xFF, sizeof card.vol);
    return 1;
}

static int spk_supports(const struct pcm *f, int in)
{
    return f->bits == 8 && f->ch == 1 && f->rate <= carrier();
}

/* the wave volume (one channel) times the master's: 0-256 */
static u32 volume(void)
{
    u32 w = card.vol[VOL_WAVE] & 0xFFFF, m = card.vol[VOL_MASTER] & 0xFFFF;
    return (u32)((u64)w * m * 256 / (0xFFFFu * 0xFFFFu));
}

static int spk_start(struct stream *s)
{
    u32 b = s->ring_phys, c = s->ring_size, d = s->hw.rate | volume() << 16;
    played = fresh = 0;
    if (vendor(W98RW_SPK_PLAY, &b, &c, &d, pdiv))
        return MMSYSERR_NODRIVER;
    u32 n;
    if (env_number("W98RW_PCSPKTAP", &n) && n)          /* the tests: the counts to the kernel log */
        vendor(W98RW_SPK_TAP, &n, NULL, NULL, 0);       /* after 406h, which ends a tap still going */
    return MMSYSERR_NOERROR;
}

static void spk_stop(struct stream *s) { vendor(W98RW_SPK_STOP, NULL, NULL, NULL, 0); }

static void spk_pause(int on)
{
    u32 b = volume(), c = (u32)on;
    vendor(W98RW_SPK_CONTROL, &b, &c, NULL, 0);
}

static void query(void)
{
    u32 b = 0;
    if (!vendor(W98RW_SPK_STATUS, &b, NULL, NULL, 0))
        played = b;
}

/* stream_update asks for the halves first, then the position: one look at
 * the kernel's count serves both */
static int spk_halves(struct stream *s, u32 *n)
{
    query();
    fresh = 1;
    *n = played / (s->ring_size / 2);
    return 1;
}

static u32 spk_pos(struct stream *s)
{
    if (!fresh)
        query();
    fresh = 0;
    return played % s->ring_size;
}

static void spk_mixer(void)
{
    if (playing.open && card.drv == &spk_drv)
        spk_pause(card.paused);
}

const struct drv spk_drv = {
    .id = "spk", .probe = spk_probe, .supports = spk_supports, .start = spk_start, .stop = spk_stop, .pos = spk_pos,
    .halves = spk_halves, .pause = spk_pause, .mixer = spk_mixer,
};

/* ---------------------------------------------------------------- MIDI */

/* the notes held (key << 4 | channel), the last on top: the speaker plays
 * the top one; drums (channel 10) are left out */
static u8 held[16][2], nheld, sounding = 0xFF;

static u32 note_hz(u8 key)              /* equal temperament, A4 (69) = 440 Hz */
{
    static const u32 c4[12] = { 261626, 277183, 293665, 311127, 329628, 349228,
                                369994, 391995, 415305, 440000, 466164, 493883 };   /* mHz */
    int oct = key / 12 - 5;
    u32 f = c4[key % 12];
    f = oct >= 0 ? f << oct : f >> -oct;
    return (f + 500) / 1000;
}

static void sound_top(void)
{
    u8 key = nheld ? held[nheld - 1][0] : 0xFF;
    if (key == sounding)
        return;
    sounding = key;
    u32 hz = key == 0xFF ? 0 : note_hz(key), ms = 0xFFFFFFFFu;
    if (hz && (hz < 19 || hz > 20000))
        hz = 0;
    vendor(W98RW_SPK_TONE, &hz, &ms, NULL, 0);
}

static void drop(u8 key, u8 ch)
{
    for (u32 i = 0; i < nheld; i++)
        if (held[i][0] == key && held[i][1] == ch) {
            memmove(held[i], held[i + 1], (nheld - i - 1) * 2);
            nheld--;
            return;
        }
}

void spk_note(u8 s, u8 d1, u8 d2)
{
    u8 ch = s & 15;
    switch (s & 0xF0) {
    case 0x90:
        if (d2 && ch != 9) {
            drop(d1, ch);
            if (nheld == 16)
                drop(held[0][0], held[0][1]);
            held[nheld][0] = d1;
            held[nheld][1] = ch;
            nheld++;
            break;
        }
        /* velocity 0 is a note off */
        __attribute__((fallthrough));
    case 0x80:
        drop(d1, ch);
        break;
    case 0xB0:
        if (d1 == 120 || d1 == 123)     /* all sound off, all notes off */
            for (u32 i = nheld; i--;)
                if (held[i][1] == ch)
                    drop(held[i][0], ch);
        break;
    default:
        return;
    }
    sound_top();
}

void spk_all_off(void)
{
    nheld = 0;
    sound_top();
}
