/* The FM synthesizer of the Sound Blasters, ESS AudioDrives, OPL3-SA and
 * the DS-XG legacy block (Yamaha OPL2 YM3812 or OPL3 YMF262 at 388h) as a
 * General MIDI device. Written from Yamaha's OPL2/OPL3 data sheets and
 * the AdLib programming guide; the instruments are our own, one for each
 * of the 16 GM families, and six drums.
 *
 * Each MIDI note takes one two-operator voice: 9 on the OPL2, 18 on the
 * OPL3 (in stereo). A new note takes a free voice, else the one released
 * longest ago, else the oldest. Drums sound at fixed pitches and fade on
 * their own. QEMU's AdLib reads as an OPL3 (no bits 1 and 2 in its
 * status) but has only the first nine voices; W98RW_FM=2 takes the chip
 * as an OPL2, W98RW_FM=0 leaves it alone. PORTCLS.SYS builds the same
 * file as its FM synthesizer miniport (ntkern/portcls).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef FM_KERNEL                        /* in PORTCLS.SYS: ntkern/portcls/midiports.cpp */
#include "fmkern.h"
#define arb_take() 1                    /* the kernel's arbiter is WINMM's business */
#define arb_give() ((void)0)
#define arb_ports(b, n) ((void)0)
#else
#include "winmm.h"
#define FM 0x388
#endif

/* modulator then carrier: 20h AM/VIB/EGT/KSR/MULT, 40h KSL/TL, 60h AR/DR,
 * 80h SL/RR, E0h waveform; C0h feedback and connection */
struct patch { u8 m20, c20, m40, c40, m60, c60, m80, c80, me0, ce0, c0; };

static const struct patch fam[16] = {
    { 0x01, 0x01, 0x1A, 0x00, 0xF3, 0xF2, 0x54, 0x45, 0, 0, 0x0A },   /* piano */
    { 0x05, 0x01, 0x25, 0x00, 0xF6, 0xF4, 0x33, 0x35, 0, 0, 0x06 },   /* chromatic percussion */
    { 0x22, 0x21, 0x08, 0x00, 0xF0, 0xF0, 0x07, 0x07, 1, 0, 0x01 },   /* organ */
    { 0x01, 0x01, 0x18, 0x00, 0xF4, 0xF3, 0x46, 0x45, 1, 0, 0x0C },   /* guitar */
    { 0x00, 0x01, 0x14, 0x00, 0xF5, 0xF4, 0x26, 0x26, 0, 0, 0x0A },   /* bass */
    { 0x61, 0x61, 0x1E, 0x00, 0x75, 0x64, 0x14, 0x15, 0, 0, 0x0E },   /* strings */
    { 0x61, 0x61, 0x22, 0x00, 0x64, 0x53, 0x15, 0x16, 0, 0, 0x0E },   /* ensemble */
    { 0x21, 0x21, 0x16, 0x00, 0x95, 0x84, 0x14, 0x16, 0, 0, 0x0E },   /* brass */
    { 0x22, 0x21, 0x1C, 0x00, 0xA5, 0x95, 0x15, 0x16, 1, 0, 0x08 },   /* reed */
    { 0x61, 0x21, 0x2C, 0x00, 0x75, 0x85, 0x16, 0x17, 0, 0, 0x02 },   /* pipe */
    { 0x21, 0x21, 0x10, 0x00, 0xF1, 0xF1, 0x05, 0x06, 2, 0, 0x0E },   /* synth lead */
    { 0x61, 0x61, 0x1A, 0x00, 0x52, 0x41, 0x13, 0x14, 0, 0, 0x0C },   /* synth pad */
    { 0xE3, 0x61, 0x18, 0x00, 0x63, 0x52, 0x14, 0x15, 0, 0, 0x0A },   /* synth effects */
    { 0x03, 0x01, 0x1C, 0x00, 0xF5, 0xF3, 0x55, 0x55, 1, 0, 0x0C },   /* ethnic */
    { 0x04, 0x01, 0x1A, 0x00, 0xF8, 0xF6, 0x77, 0x77, 0, 0, 0x06 },   /* percussive */
    { 0x2F, 0x21, 0x08, 0x00, 0xF4, 0xF3, 0x35, 0x36, 0, 0, 0x0E },   /* sound effects */
};

enum { KICK, SNARE, HIHAT, TOM, CYMBAL, BLOCK };
static const struct patch kit[6] = {
    { 0x00, 0x00, 0x0D, 0x00, 0xF9, 0xF6, 0x0A, 0x46, 0, 0, 0x08 },
    { 0x0F, 0x00, 0x00, 0x00, 0xF8, 0xF7, 0x58, 0x68, 0, 0, 0x0E },
    { 0x0F, 0x0F, 0x00, 0x03, 0xFA, 0xFA, 0x8A, 0x8B, 0, 0, 0x0E },
    { 0x01, 0x00, 0x0A, 0x00, 0xF8, 0xF5, 0x47, 0x56, 0, 0, 0x06 },
    { 0x0F, 0x0E, 0x00, 0x04, 0xF4, 0xF3, 0x33, 0x34, 0, 0, 0x0E },
    { 0x07, 0x02, 0x14, 0x00, 0xFA, 0xF8, 0x88, 0x78, 0, 0, 0x04 },
};

/* GM drum notes 35 to 81: the kit piece and the note it sounds at */
static const u8 drums[47][2] = {
    { KICK, 26 }, { KICK, 28 }, { BLOCK, 72 }, { SNARE, 60 }, { SNARE, 66 }, { SNARE, 64 },
    { TOM, 41 }, { HIHAT, 84 }, { TOM, 45 }, { HIHAT, 82 }, { TOM, 48 }, { CYMBAL, 86 },
    { TOM, 52 }, { TOM, 55 }, { CYMBAL, 84 }, { TOM, 59 }, { CYMBAL, 90 }, { CYMBAL, 80 },
    { BLOCK, 96 }, { HIHAT, 92 }, { CYMBAL, 88 }, { BLOCK, 79 }, { CYMBAL, 82 }, { HIHAT, 70 },
    { CYMBAL, 92 }, { TOM, 72 }, { TOM, 67 }, { TOM, 70 }, { TOM, 69 }, { TOM, 62 },
    { TOM, 74 }, { TOM, 68 }, { BLOCK, 91 }, { BLOCK, 86 }, { HIHAT, 94 }, { HIHAT, 96 },
    { BLOCK, 96 }, { BLOCK, 93 }, { HIHAT, 78 }, { HIHAT, 76 }, { BLOCK, 88 }, { BLOCK, 84 },
    { BLOCK, 79 }, { TOM, 76 }, { TOM, 73 }, { BLOCK, 100 }, { CYMBAL, 100 },
};

/* attenuation in 0.75 dB steps for a MIDI level: 40 log10(127 / v) dB */
static const u8 att[128] = {
    63, 63, 63, 63, 63, 63, 63, 63, 63, 61, 59, 57, 55, 53, 51, 49, 48, 47, 45, 44, 43, 42, 41, 40, 39, 38,
    37, 36, 35, 34, 33, 33, 32, 31, 31, 30, 29, 29, 28, 27, 27, 26, 26, 25, 25, 24, 24, 23, 23, 22, 22, 21,
    21, 20, 20, 19, 19, 19, 18, 18, 17, 17, 17, 16, 16, 16, 15, 15, 14, 14, 14, 13, 13, 13, 13, 12, 12, 12,
    11, 11, 11, 10, 10, 10, 10, 9, 9, 9, 8, 8, 8, 8, 7, 7, 7, 7, 6, 6, 6, 6, 6, 5, 5, 5, 5, 4, 4, 4, 4, 4,
    3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 0, 0, 0,
};

/* F-numbers of C to B at block 4 (C4 = 261.6 Hz; the chip runs at 49716 Hz) */
static const u16 fnums[13] = { 345, 365, 387, 410, 435, 460, 488, 517, 547, 580, 615, 651, 690 };

static struct chan {
    u8 prog, vol, expr, pan, sus, rpn_lsb, rpn_msb, range;
    s16 bend;
} ch[16];

static struct voice {
    u8 ch, note, vel, on, held, keyed;  /* ch 0xFF: free; keyed: its key-on bit is set */
    const struct patch *p, *loaded;
    u8 pitch;                           /* the note it sounds at (drums: fixed) */
    u32 age;
} v[18];

static u8 state;                        /* 0 not probed, 1 OPL2, 2 OPL3, 3 none */
static u8 nv;
static u32 clock;
static u32 master = 0xFFFFFFFFu;        /* midiOutSetVolume, 0xRRRRLLLL */

static void wr(u32 bank, u8 r, u8 d)
{
    u16 p = (u16)(FM + bank * 2);
    outb(p, r);
    for (int i = 0; i < (state == 2 ? 2 : 6); i++)     /* 3.3 us on the OPL2 */
        (void)inb(FM);
    outb((u16)(p + 1), d);
    for (int i = 0; i < (state == 2 ? 2 : 35); i++)    /* 23 us on the OPL2 */
        (void)inb(FM);
}

static int probe_chip(const char *e);

int fm_probe(void)
{
    if (state)
        return state < 3;
    char e[8] = "";
    if (env_get("W98RW_FM", e, sizeof e) && e[0] == '0') {
        state = 3;
        return 0;
    }
    if (!arb_take())
        return 0;                       /* a DOS VM has the card: not now */
    state = 3;
    int ok = probe_chip(e);
    arb_give();
    return ok;
}

static int probe_chip(const char *e)
{
    wr(0, 4, 0x60);                     /* both timers off, then the IRQ flags cleared */
    wr(0, 4, 0x80);
    u8 s1 = inb(FM);
    wr(0, 2, 0xFF);                     /* timer 1 runs out after 80 us */
    wr(0, 4, 0x21);
    delay_ms(1);
    u8 s2 = inb(FM);
    wr(0, 4, 0x60);
    wr(0, 4, 0x80);
    if ((s1 & 0xE0) || (s2 & 0xE0) != 0xC0)
        return 0;
    state = (s1 & 0x06) || e[0] == '2' ? 1 : 2;     /* the OPL3 has no bits 1 and 2; W98RW_FM=2: an OPL2 */
    nv = state == 2 ? 18 : 9;
    dbgout("winmm: %s FM synthesizer at %x\n", state == 2 ? "OPL3" : "OPL2", FM);
    arb_ports(FM, 4);
    fm_reset();
    return 1;
}

int fm_voices(void) { return fm_probe() ? nv : 0; }
int fm_opl3(void) { return fm_probe() && state == 2; }

static u8 op_off(u32 i) { u32 c = i % 9; return (u8)(c % 3 + c / 3 * 8); }

static void key_off(u32 i)
{
    struct voice *o = &v[i];
    wr(i / 9, (u8)(0xB0 + i % 9), 0);   /* key off: the release runs */
    o->on = o->held = o->keyed = 0;
    o->age = ++clock;
}

static void set_level(u32 i)
{
    struct voice *o = &v[i];
    struct chan *c = &ch[o->ch];
    const struct patch *p = o->p;
    u32 l = master & 0xFFFF, r = master >> 16, m = (l > r ? l : r) >> 9;   /* 0..127 */
    u32 a = att[o->vel] + att[c->vol] + att[c->expr] + att[m];
    u32 bank = i / 9, op = op_off(i);
    u32 t = (p->c40 & 63) + a;
    wr(bank, (u8)(0x43 + op), (u8)((p->c40 & 0xC0) | (t > 63 ? 63 : t)));
    if (p->c0 & 1) {                    /* additive: the modulator is heard too */
        t = (p->m40 & 63) + a;
        wr(bank, (u8)(0x40 + op), (u8)((p->m40 & 0xC0) | (t > 63 ? 63 : t)));
    }
}

static void set_c0(u32 i)
{
    struct voice *o = &v[i];
    u8 c0 = (u8)(o->p->c0 & 0x0F);
    if (state == 2) {
        u8 pan = ch[o->ch].pan;
        c0 |= pan < 43 ? 0x10 : pan > 85 ? 0x20 : 0x30;
    }
    wr(i / 9, (u8)(0xC0 + i % 9), c0);
}

static void load(u32 i)
{
    struct voice *o = &v[i];
    const struct patch *p = o->p;
    u32 bank = i / 9, op = op_off(i);
    if (o->loaded != p) {
        wr(bank, (u8)(0x20 + op), p->m20);
        wr(bank, (u8)(0x23 + op), p->c20);
        wr(bank, (u8)(0x40 + op), p->m40);
        wr(bank, (u8)(0x60 + op), p->m60);
        wr(bank, (u8)(0x63 + op), p->c60);
        wr(bank, (u8)(0x80 + op), p->m80);
        wr(bank, (u8)(0x83 + op), p->c80);
        wr(bank, (u8)(0xE0 + op), (u8)(p->me0 & (state == 2 ? 7 : 3)));
        wr(bank, (u8)(0xE3 + op), (u8)(p->ce0 & (state == 2 ? 7 : 3)));
        o->loaded = p;
    }
    set_c0(i);
    set_level(i);
}

/* the pitch in 1/64 semitones, the bend added (drums are not bent) */
static void set_pitch(u32 i, int key)
{
    struct voice *o = &v[i];
    struct chan *c = &ch[o->ch];
    int p = o->pitch * 64;
    if (o->ch != 9)
        p += c->bend * c->range * 64 / 8192;
    if (p < 0)
        p = 0;
    int n = p >> 6, f = p & 63, s = n % 12, b = n / 12 - 1;
    u32 fn = fnums[s] + (u32)((fnums[s + 1] - fnums[s]) * f / 64);
    for (; b < 0; b++)
        fn >>= 1;
    for (; b > 7; b--)
        fn <<= 1;
    if (fn > 1023)
        fn = 1023;
    wr(i / 9, (u8)(0xA0 + i % 9), (u8)fn);
    wr(i / 9, (u8)(0xB0 + i % 9), (u8)((key ? 0x20 : 0) | b << 2 | fn >> 8));
}

static u32 pick(void)
{
    u32 best = 0, score = 0xFFFFFFFFu;
    for (u32 i = 0; i < nv; i++) {
        struct voice *o = &v[i];
        u32 s = o->ch == 0xFF ? 0 : !o->on ? 0x40000000u + o->age : 0x80000000u + (o->age & 0x3FFFFFFF);
        if (s < score)
            score = s, best = i;
    }
    return best;
}

static void note_on(u8 c, u8 n, u8 vel)
{
    const struct patch *p;
    u8 pitch = n;
    if (c == 9) {
        if (n < 35 || n > 81)
            return;
        p = &kit[drums[n - 35][0]];
        pitch = drums[n - 35][1];
    } else {
        p = &fam[ch[c].prog >> 3];
    }
    for (u32 i = 0; i < nv; i++)        /* the same note again: restart it */
        if (v[i].ch == c && v[i].note == n && v[i].keyed)
            key_off(i);
    u32 i = pick();
    struct voice *o = &v[i];
    if (o->keyed)                       /* the envelope starts again only from a key off */
        key_off(i);
    o->ch = c;
    o->note = n;
    o->vel = vel;
    o->p = p;
    o->pitch = pitch;
    o->on = c != 9;                     /* a drum counts as released at once */
    o->held = 0;
    o->age = ++clock;
    load(i);
    set_pitch(i, 1);
    o->keyed = 1;
}

static void note_off(u8 c, u8 n)
{
    if (c == 9)                         /* drums fade on their own */
        return;
    for (u32 i = 0; i < nv; i++) {
        struct voice *o = &v[i];
        if (o->ch == c && o->note == n && o->on && !o->held) {
            if (ch[c].sus)
                o->held = 1;
            else
                key_off(i);
        }
    }
}

static void each(u8 c, void (*f)(u32))
{
    for (u32 i = 0; i < nv; i++)
        if (v[i].ch == c && v[i].on)
            f(i);
}

static void bend_one(u32 i) { set_pitch(i, 1); }

static void chan_reset(u8 c)
{
    struct chan *k = &ch[c];
    k->vol = 100;
    k->expr = 127;
    k->pan = 64;
    k->sus = 0;
    k->bend = 0;
    k->range = 2;
    k->rpn_lsb = k->rpn_msb = 0x7F;
}

void fm_reset(void)
{
    if (state != 1 && state != 2)
        return;
    if (state == 2) {
        wr(1, 5, 1);                    /* OPL3 mode */
        wr(1, 4, 0);                    /* no four-operator voices */
    }
    wr(0, 1, 0x20);                     /* waveforms on (OPL2) */
    wr(0, 8, 0);
    wr(0, 0xBD, 0);                     /* melodic mode */
    for (u32 i = 0; i < nv; i++) {
        wr(i / 9, (u8)(0xB0 + i % 9), 0);
        u32 op = op_off(i);
        wr(i / 9, (u8)(0x40 + op), 63);
        wr(i / 9, (u8)(0x43 + op), 63);
        v[i].ch = 0xFF;
        v[i].on = v[i].held = v[i].keyed = 0;
        v[i].loaded = NULL;
    }
    for (u8 c = 0; c < 16; c++) {
        ch[c].prog = 0;
        chan_reset(c);
    }
}

void fm_all_off(void)
{
    for (u32 i = 0; i < nv; i++)
        if (v[i].keyed)
            key_off(i);
}

void fm_msg(u8 s, u8 d1, u8 d2)
{
    if (!fm_probe())
        return;
    u8 c = s & 15;
    struct chan *k = &ch[c];
    switch (s & 0xF0) {
    case 0x90:
        if (d2)
            note_on(c, d1 & 127, d2 & 127);
        else                            /* velocity 0 is a note off */
            note_off(c, d1 & 127);
        break;
    case 0x80:
        note_off(c, d1 & 127);
        break;
    case 0xC0:
        k->prog = d1 & 127;
        break;
    case 0xE0:
        k->bend = (s16)(((d2 & 127) << 7 | (d1 & 127)) - 8192);
        each(c, bend_one);
        break;
    case 0xB0:
        d2 &= 127;
        switch (d1) {
        case 7: k->vol = d2; each(c, set_level); break;
        case 11: k->expr = d2; each(c, set_level); break;
        case 10: k->pan = d2; each(c, set_c0); break;
        case 64:
            k->sus = d2 >= 64;
            if (!k->sus)
                for (u32 i = 0; i < nv; i++)
                    if (v[i].ch == c && v[i].held)
                        key_off(i);
            break;
        case 100: k->rpn_lsb = d2; break;
        case 101: k->rpn_msb = d2; break;
        case 98: case 99: k->rpn_lsb = k->rpn_msb = 0x7F; break;    /* NRPN: none of ours */
        case 6:
            if (!k->rpn_lsb && !k->rpn_msb)     /* pitch bend range, in semitones */
                k->range = d2 > 24 ? 24 : d2;
            break;
        case 120: case 123:             /* all sound off, all notes off */
            for (u32 i = 0; i < nv; i++)
                if (v[i].ch == c && v[i].keyed)
                    key_off(i);
            break;
        case 121: chan_reset(c); each(c, set_level); break;
        }
        break;
    }
}

void fm_set_volume(u32 vol)
{
    master = vol;
    for (u32 i = 0; i < nv; i++)
        if (v[i].on)
            set_level(i);
}

u32 fm_get_volume(void) { return master; }
