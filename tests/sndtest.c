/* SNDTEST.EXE - checks our WINMM.DLL on QEMU's Sound Blaster 16: the
 * multimedia timers, waveOut (formats, callbacks, position, pause, reset,
 * loops), PlaySound, mmio and the mixer. Each tone it plays is a sine of
 * its own frequency; scripts/wavcheck.py finds them in QEMU's recording
 * (-audiodev wav) afterwards. Prints "SNDTEST: PASS"; the exit code is the
 * number of the failed check. With /T the output also goes to the QEMU
 * debug console (port E9h). /W runs only the 16- and 8-bit wave checks
 * (no timers, which a slow emulator can fail on Windows 98 too, no mixer
 * or auxiliary devices, which depend on the driver), to compare a sound
 * driver with Windows 98. Without a sound card (no BLASTER) the wave
 * checks are skipped.
 *
 * On the PC speaker (no sound chip: QEMU's pcspk) the same wave checks run
 * at 8 bits mono, without the mixer, and check_speaker adds: the clock
 * against the RTC while samples play, the processor time the samples
 * cost, Beep, and notes on the speaker's MIDI device (with the MIDI
 * stream and MCI checks). The samples go to the speaker by pulse width,
 * which QEMU does not play: scripts/pcspk2wav.py rebuilds them from
 * QEMU's trace of port 42h; its recording has the square-wave tones.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/drivers.h"
#define TEST "SNDTEST"
#include "lib/say.h"
#include "lib/tone.h"

static int spk;                             /* the wave device is the PC speaker */
static int wdm;                             /* WINMM's WDM backend (docs/WDM.md) */
static volatile int tick_count, opens, dones, closes;

static void CALLBACK on_timer(UINT id, UINT m, DWORD_PTR user, DWORD_PTR a, DWORD_PTR b)
{
    (void)id; (void)m; (void)a; (void)b;
    tick_count += (int)user;
}

static void CALLBACK on_wave(HWAVEOUT h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    (void)h; (void)p2;
    if (inst != 0x1234)
        return;
    if (msg == WOM_OPEN) opens++;
    if (msg == WOM_DONE && (((WAVEHDR *)p1)->dwFlags & WHDR_DONE)) dones++;
    if (msg == WOM_CLOSE) closes++;
}

static char big[176400];                    /* one second of 44.1 kHz 16-bit stereo */

static void check_timers(void)
{
    DWORD t0 = timeGetTime(), t = t0, steps = 0, maxstep = 0;
    while (t - t0 < 60) {                   /* 1 ms resolution */
        DWORD u = timeGetTime();
        if (u != t) {
            if (u - t > maxstep)
                maxstep = u - t;
            steps++;
            t = u;
        }
    }
    if (!(steps >= 20 && maxstep <= 3)) { num("steps", (long)steps); num("maxstep", (long)maxstep); }
    CHECK(1, steps >= 20 && maxstep <= 3, "timeGetTime does not count milliseconds");
    LARGE_INTEGER f, c0, c1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c0);
    t0 = timeGetTime();
    Sleep(100);
    t = timeGetTime() - t0;
    QueryPerformanceCounter(&c1);
    num("Sleep(100) ms", (long)t);
    CHECK(2, t >= 99 && t < 250, "Sleep(100) took the wrong time");
    long qms = (long)((c1.QuadPart - c0.QuadPart) * 1000 / f.QuadPart);
    CHECK(3, f.QuadPart > 1000 && qms >= (long)t - 3 && qms <= (long)t + 3, "QueryPerformanceCounter disagrees with timeGetTime");
    TIMECAPS tc;
    CHECK(4, timeGetDevCaps(&tc, sizeof tc) == 0 && tc.wPeriodMin == 1, "timeGetDevCaps");
    timeBeginPeriod(1);
    UINT id = timeSetEvent(10, 1, on_timer, 1, TIME_PERIODIC);
    UINT one = timeSetEvent(50, 1, on_timer, 1000, TIME_ONESHOT);
    CHECK(5, id && one, "timeSetEvent");
    t0 = timeGetTime();
    while (timeGetTime() - t0 < 300)
        Sleep(1);
    CHECK(6, timeKillEvent(id) == 0, "timeKillEvent");
    int n = tick_count;
    num("timer ticks in 300 ms", n);
    CHECK(7, n >= 1000 + 25 && n <= 1000 + 32, "periodic 10 ms timer or one-shot timer");
    Sleep(30);
    CHECK(8, tick_count == n, "a killed timer still fires");
    CHECK(9, timeKillEvent(one) != 0, "a one-shot timer is still alive");
    timeEndPeriod(1);
}

/* 0.5 s of 1000 Hz, 22.05 kHz 16-bit mono, five buffers, function callback */
static int ours;    /* on win98rw: its INT 2Fh entry from Win32 code hangs Windows 98 SE */

/* who has the sound card (kernel/sndarb.c, vendor API 41Bh through the
 * "W98RW" entry): 0 nobody, FFFFh WINMM, else a DOS VM; ~0 unknown */
static unsigned arb_holder(void)
{
    static struct { unsigned off; unsigned short sel; } __attribute__((packed)) ep;
    if (!ep.sel) {
        unsigned eax = 0x168A, edi = 0;
        unsigned short es = 0;
        __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
        if ((eax & 0xFF) || !es)
            return ~0u;
        ep.sel = es;
        ep.off = edi;
    }
    unsigned a = W98RW_SOUND_OWNER, b = 0, c = 0, d = 0, si = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(si)
                     : [ep] "m"(ep) : "memory", "cc", "edi");
    return a ? ~0u : b;
}

static void check_play16(void)
{
    WAVEFORMATEX f;
    HWAVEOUT h;
    fmt(&f, 22050, 16, 1);
    CHECK(20, waveOutOpen(NULL, WAVE_MAPPER, &f, 0, 0, WAVE_FORMAT_QUERY) == 0, "format query");
    WAVEFORMATEX bad = f;
    bad.wFormatTag = 0x55;
    CHECK(21, waveOutOpen(&h, WAVE_MAPPER, &bad, 0, 0, 0) == WAVERR_BADFORMAT, "an MP3 format is accepted");
    CHECK(22, waveOutOpen(&h, WAVE_MAPPER, &f, (DWORD_PTR)on_wave, 0x1234, CALLBACK_FUNCTION) == 0, "waveOutOpen");
    HWAVEOUT h2;
    CHECK(23, waveOutOpen(&h2, 0, &f, 0, 0, 0) == MMSYSERR_ALLOCATED, "a second open of the device");
    CHECK(24, opens == 1, "WOM_OPEN");
    CHECK(124, !ours || arb_holder() == 0xFFFF, "the kernel does not know WINMM has the card");
    WAVEHDR hd[5];
    unsigned ph = 0, per = 22050 / 10;
    for (int i = 0; i < 5; i++) {
        tone(big + i * per * 2, per, 22050, 1000, 16, 1, &ph);
        hd[i].lpData = big + i * per * 2;
        hd[i].dwBufferLength = per * 2;
        hd[i].dwFlags = 0;
        hd[i].dwLoops = 0;
        CHECK(25, waveOutPrepareHeader(h, &hd[i], sizeof hd[i]) == 0, "waveOutPrepareHeader");
    }
    WAVEHDR raw = { 0 };
    raw.lpData = big;
    raw.dwBufferLength = 2;
    CHECK(26, waveOutWrite(h, &raw, sizeof raw) == WAVERR_UNPREPARED, "an unprepared header is accepted");
    DWORD t0 = timeGetTime();
    for (int i = 0; i < 5; i++)
        CHECK(27, waveOutWrite(h, &hd[i], sizeof hd[i]) == 0, "waveOutWrite");
    CHECK(28, waveOutClose(h) == WAVERR_STILLPLAYING, "close while playing");
    long lead = -1000;                      /* how far the position ran ahead of the time */
    while (dones < 5 && timeGetTime() - t0 < 3000) {
        MMTIME at;
        at.wType = TIME_SAMPLES;
        waveOutGetPosition(h, &at, sizeof at);
        long d = (long)(at.u.sample * 1000 / 22050) - (long)(timeGetTime() - t0);
        if (d > lead)
            lead = d;
        Sleep(5);
    }
    DWORD t = timeGetTime() - t0;
    num("0.5 s of 16-bit mono played in ms", (long)t);
    num("the position ahead of the time at most, ms", lead);
    /* a WDM driver holds pieces ahead of its hardware: the position and
     * WOM_DONE follow what was heard, as on Windows 98 SE (F02) */
    CHECK(36, !wdm || (lead <= 10 && t >= 500), "the position or WOM_DONE ran ahead of the sound");
    CHECK(29, dones == 5, "not all buffers came back");
    CHECK(30, t >= 450 && t <= 800, "playing took the wrong time");
    MMTIME mt;
    mt.wType = TIME_BYTES;
    CHECK(31, waveOutGetPosition(h, &mt, sizeof mt) == 0 && mt.wType == TIME_BYTES, "waveOutGetPosition");
    num("position in bytes", (long)mt.u.cb);
    CHECK(32, mt.u.cb == per * 2 * 5, "the position is not the end of the data");
    mt.wType = TIME_MS;
    waveOutGetPosition(h, &mt, sizeof mt);
    CHECK(33, mt.u.ms == 500, "the position in ms");
    for (int i = 0; i < 5; i++)
        CHECK(34, waveOutUnprepareHeader(h, &hd[i], sizeof hd[i]) == 0, "waveOutUnprepareHeader");
    CHECK(35, waveOutClose(h) == 0 && closes == 1, "waveOutClose, WOM_CLOSE");
    CHECK(125, !ours || arb_holder() == 0, "WINMM kept the card after closing");
}

/* 0.3 s of 500 Hz, 11.025 kHz 8-bit stereo, polling, then pause, reset, loops */
static void check_play8(void)
{
    WAVEFORMATEX f;
    HWAVEOUT h;
    fmt(&f, 11025, 8, 2);
    CHECK(40, waveOutOpen(&h, 0, &f, 0, 0, CALLBACK_NULL) == 0, "waveOutOpen 8-bit stereo");
    WAVEHDR hd = { 0 };
    unsigned ph = 0, n = 11025 * 3 / 10;
    tone(big, n, 11025, 500, 8, 2, &ph);
    hd.lpData = big;
    hd.dwBufferLength = n * 2;
    waveOutPrepareHeader(h, &hd, sizeof hd);
    DWORD t0 = timeGetTime();
    waveOutWrite(h, &hd, sizeof hd);
    while (!(hd.dwFlags & WHDR_DONE) && timeGetTime() - t0 < 3000)
        Sleep(2);
    DWORD t = timeGetTime() - t0;
    num("0.3 s of 8-bit stereo played in ms", (long)t);
    CHECK(41, (hd.dwFlags & WHDR_DONE) && t >= 270 && t <= 600, "8-bit stereo playing time");

    /* pause holds the position, restart goes on */
    tone(big, 11025, 11025, 500, 8, 2, &ph);    /* 1 s */
    hd.dwBufferLength = 11025 * 2;
    waveOutWrite(h, &hd, sizeof hd);
    Sleep(100);
    CHECK(42, waveOutPause(h) == 0, "waveOutPause");
    MMTIME a, b;
    a.wType = b.wType = TIME_SAMPLES;
    waveOutGetPosition(h, &a, sizeof a);
    Sleep(150);
    waveOutGetPosition(h, &b, sizeof b);
    num("samples played before the pause", (long)a.u.sample);
    /* (the speaker loses samples with the ticks QEMU drops) */
    /* (a WDM driver plays what it holds before the new buffer, docs/WDM.md) */
    CHECK(43, a.u.sample == b.u.sample && a.u.sample > 300 * 11025 / 1000 + (spk || wdm ? 0 : 11025 / 20),
          "the position moved while paused");
    waveOutRestart(h);
    Sleep(60);
    waveOutGetPosition(h, &b, sizeof b);
    CHECK(44, b.u.sample > a.u.sample, "the position did not move after waveOutRestart");
    /* reset returns the buffer at once and the position starts over */
    CHECK(45, waveOutReset(h) == 0 && (hd.dwFlags & WHDR_DONE) && !(hd.dwFlags & WHDR_INQUEUE), "waveOutReset");
    waveOutGetPosition(h, &b, sizeof b);
    CHECK(46, b.u.sample == 0, "the position after waveOutReset");
    /* a buffer played three times */
    hd.dwBufferLength = 11025 / 10 * 2;
    hd.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
    hd.dwLoops = 3;
    t0 = timeGetTime();
    waveOutWrite(h, &hd, sizeof hd);
    while (!(hd.dwFlags & WHDR_DONE) && timeGetTime() - t0 < 3000)
        Sleep(2);
    waveOutGetPosition(h, &b, sizeof b);
    num("samples played by a 3-loop buffer", (long)b.u.sample);
    CHECK(47, b.u.sample == 3 * (11025 / 10), "loops");
    waveOutUnprepareHeader(h, &hd, sizeof hd);
    CHECK(48, waveOutClose(h) == 0, "waveOutClose");
}

static void check_stream(UINT id);
static void check_mci(void);

/* -------------------------------------------------------- PC speaker */

static unsigned char cmos(unsigned char r)  /* interrupts off: the kernel looks at the RTC too */
{
    unsigned char v;
    __asm__ volatile("cli\n\toutb %1, $0x70\n\tinb $0x71, %0\n\tsti" : "=a"(v) : "a"(r));
    return v;
}

static unsigned char rtc_sec(void)          /* outside the RTC's update */
{
    while (cmos(0x0A) & 0x80)
        ;
    return cmos(0x00);
}

static DWORD next_sec(void)                 /* waits for the RTC's next second: its timeGetTime */
{
    unsigned char s = rtc_sec();
    DWORD t0 = timeGetTime();
    while (rtc_sec() == s && timeGetTime() - t0 < 3000)
        ;
    return timeGetTime();
}

/* The clock at a 1 ms period while the program sleeps, against two RTC
 * seconds: then only the timer interrupt reads it, and each has to count
 * as one period however late it is served. An emulator on a busy host
 * loses interrupts, hence three tries. */
static void check_clock(void)
{
    long off = 0;
    timeBeginPeriod(1);
    for (int i = 0; i < 3; i++) {
        DWORD t0 = next_sec();
        unsigned a = rtc_sec();
        Sleep(1500);
        DWORD t = next_sec() - t0;
        unsigned b = rtc_sec();
        a = (a >> 4) * 10 + (a & 15);
        b = (b >> 4) * 10 + (b & 15);
        off = (long)t - (long)((b + 60 - a) % 60 * 1000);
        num("the clock against the RTC, ms", off);
        if (off >= -100 && off <= 100)
            break;
    }
    timeEndPeriod(1);
    CHECK(12, off >= -100 && off <= 100, "the clock does not follow the RTC while the program sleeps");
}

static unsigned spin(void)                  /* loop rounds in 100 ms, the best of five: the processor left to us */
{
    unsigned best = 0;
    for (int i = 0; i < 5; i++) {
        unsigned n = 0;
        DWORD t0 = timeGetTime();
        while (timeGetTime() - t0 < 100) {
            for (volatile int k = 0; k < 5000; k++)     /* a look at the clock costs less while samples play */
                ;
            n++;
        }
        if (n > best)
            best = n;
    }
    return best;
}

/* Silence stops the carrier (kernel/pcspk.c), the position goes on by the
 * clock, and the tone behind it is heard in time: 1.5 s of silence, then
 * 1250 Hz for 0.3 s */
static void check_silence(unsigned before)
{
    WAVEFORMATEX f;
    HWAVEOUT h;
    WAVEHDR hd = { 0 };
    MMTIME p = { .wType = TIME_SAMPLES };
    unsigned ph = 0;
    fmt(&f, 11025, 8, 1);
    CHECK(134, waveOutOpen(&h, 0, &f, 0, 0, 0) == 0, "waveOutOpen on the speaker for silence");
    for (unsigned i = 0; i < 16538; i++)
        big[i] = (char)0x80;
    tone(big + 16538, 3308, 11025, 1250, 8, 1, &ph);
    hd.lpData = big;
    hd.dwBufferLength = 16538 + 3308;
    waveOutPrepareHeader(h, &hd, sizeof hd);
    DWORD t0 = timeGetTime();
    waveOutWrite(h, &hd, sizeof hd);
    Sleep(500);
    unsigned quiet = spin();
    long cost = before ? 100 - (long)((unsigned long long)quiet * 100 / before) : 0;
    num("processor taken by silence on the speaker, percent", cost);
    waveOutGetPosition(h, &p, sizeof p);
    long off = (long)(p.u.sample * 1000ull / 11025) - (long)(timeGetTime() - t0);
    num("the position in silence against the clock, ms", off);
    CHECK(131, off >= -150 && off <= 20, "the position does not go on in silence");
    while (!(hd.dwFlags & WHDR_DONE) && timeGetTime() - t0 < 4000)
        Sleep(10);
    long t = (long)(timeGetTime() - t0);
    num("1.8 s of silence and a tone, ms", t);
    CHECK(132, t >= 1750 && t <= 2050, "the time of silence and a tone");
    waveOutUnprepareHeader(h, &hd, sizeof hd);
    CHECK(133, waveOutClose(h) == 0, "waveOutClose after silence");
}

static void check_speaker(void)
{
    /* 7 s of next to silence on the speaker: the PIT ticks at the carrier now */
    WAVEFORMATEX f;
    HWAVEOUT h;
    fmt(&f, 11025, 8, 1);
    unsigned before = spin();
    CHECK(110, waveOutOpen(&h, 0, &f, 0, 0, 0) == 0, "waveOutOpen on the speaker");
    WAVEHDR hd = { 0 };
    for (unsigned i = 0; i < 11025 * 7; i++)
        big[i] = (char)(0x80 | (i >> 5 & 1));
    hd.lpData = big;
    hd.dwBufferLength = 11025 * 7;
    waveOutPrepareHeader(h, &hd, sizeof hd);
    waveOutWrite(h, &hd, sizeof hd);
    unsigned during = spin();
    long cost = before ? 100 - (long)((unsigned long long)during * 100 / before) : 0;
    num("processor taken by the speaker's samples, percent", cost);
    /* the clock while every tick is a sample: five RTC seconds. Ticks
     * lost make it slow, and the kernel puts it right at each RTC second
     * (within a slow tick, 55 ms); until then it is behind by what was
     * lost in that second: a few percent in QEMU, up to a fifth while it
     * traces the ports (test-qemu.sh). Without the RTC check a fifth would
     * be a whole second. */
    next_sec();
    DWORD t0 = next_sec(), t = 0;
    for (int i = 0; i < 5; i++)
        t = next_sec();
    t -= t0;
    num("five RTC seconds while the speaker plays, ms", (long)t);
    CHECK(111, t >= 4700 && t <= 5150, "the clock is wrong while the speaker plays");
    waveOutReset(h);
    waveOutUnprepareHeader(h, &hd, sizeof hd);
    CHECK(112, waveOutClose(h) == 0, "waveOutClose on the speaker");
    check_silence(before);

    /* Beep: 1500 Hz for 0.3 s */
    t0 = timeGetTime();
    CHECK(113, Beep(1500, 300), "Beep");
    t = timeGetTime() - t0;
    CHECK(113, t >= 290 && t < 600, "Beep's time");
    Sleep(100);

    /* the speaker's MIDI device: A4 (440 Hz) 0.4 s, C6 (1047 Hz) on top
     * of it 0.4 s, A4 again when C6 is let go 0.3 s; drums are not played */
    UINT n = midiOutGetNumDevs(), id = n;
    MIDIOUTCAPSA c;
    for (UINT i = 0; i < n; i++)
        if (midiOutGetDevCapsA(i, &c, sizeof c) == 0 && c.wTechnology == MOD_SQSYNTH)
            id = i;
    CHECK(114, id < n && c.wNotes == 1, "the speaker's MIDI device");
    HMIDIOUT m;
    CHECK(115, midiOutOpen(&m, id, 0, 0, 0) == 0, "midiOutOpen of the speaker");
    midiOutShortMsg(m, 0x7F4590);           /* A4 */
    Sleep(400);
    midiOutShortMsg(m, 0x7F5490);           /* C6 */
    midiOutShortMsg(m, 0x7F2499);           /* a bass drum: left out */
    Sleep(400);
    midiOutShortMsg(m, 0x005490);           /* C6 off: A4 again */
    Sleep(300);
    CHECK(116, midiOutReset(m) == 0 && midiOutClose(m) == 0, "midiOutClose of the speaker");
    say("SNDTEST: speaker notes played\r\n");
    check_stream(id);
    check_mci();
}

/* The FM synthesizer as a MIDI device: a flute at C6 (1047 Hz on the
 * chip's clock) for 0.6 s, then E5 (660 Hz) bent up two semitones to F#5
 * (740 Hz) halfway through. Skipped without one. */
static void check_fm(void)
{
    UINT n = midiOutGetNumDevs(), id = n;
    MIDIOUTCAPSA c;
    for (UINT i = 0; i < n; i++)
        if (midiOutGetDevCapsA(i, &c, sizeof c) == 0 && c.wTechnology == MOD_FMSYNTH)
            id = i;
    if (id == n) {
        say("SNDTEST: no FM synthesizer, MIDI checks skipped\r\n");
        return;
    }
    midiOutGetDevCapsA(id, &c, sizeof c);
    say("SNDTEST: MIDI device ");
    say(c.szPname);
    say("\r\n");
    CHECK(80, (c.wVoices == 9 || c.wVoices == 18) && (c.dwSupport & MIDICAPS_VOLUME), "FM synthesizer caps");
    HMIDIOUT h;
    CHECK(81, midiOutOpen(&h, id, 0, 0, 0) == 0, "midiOutOpen of the FM synthesizer");
    UINT got = 99;
    CHECK(82, midiOutGetID(h, &got) == 0 && got == id, "midiOutGetID");
    DWORD v = 0;
    CHECK(83, midiOutSetVolume(h, 0xFFFFFFFF) == 0 && midiOutGetVolume(h, &v) == 0 && (v & 0xFFFF) == 0xFFFF,
          "the FM volume");
    midiOutShortMsg(h, 0x49C0);         /* channel 1: flute */
    midiOutShortMsg(h, 0x7F5490);       /* C6 */
    Sleep(600);
    midiOutShortMsg(h, 0x005490);       /* off (velocity 0) */
    Sleep(150);
    midiOutShortMsg(h, 0x49C1);         /* channel 2: flute */
    midiOutShortMsg(h, 0x7F4C91);       /* E5 */
    Sleep(400);
    midiOutShortMsg(h, 0x7F7FE1);       /* bend all the way up: two semitones */
    Sleep(400);
    midiOutShortMsg(h, 0x404C81);
    midiOutShortMsg(h, 0x4000E1);
    Sleep(150);
    CHECK(84, midiOutReset(h) == 0 && midiOutClose(h) == 0, "midiOutClose");
    say("SNDTEST: FM notes played\r\n");
    check_stream(id);
    check_mci();
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static volatile LONG strm_done, strm_pos;
static void CALLBACK on_strm(HMIDISTRM h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    if (msg == MOM_DONE) strm_done++;
    if (msg == MOM_POSITIONCB) strm_pos++;
}

/* A MIDI stream at 96 ticks a quarter note: G5 (784 Hz) for a quarter at
 * 120 beats a minute (0.5 s), then a tempo of 240 and A5 (880 Hz) for two
 * quarters (0.5 s). The note-off of G5 asks for a position callback. */
static void check_stream(UINT id)
{
    static DWORD ev[] = {
        0, 0, 0x49C2,                       /* channel 3: flute */
        0, 0, 0x7F4F92,                     /* G5 on */
        96, 0, 0x40000000 | 0x004F92,       /* G5 off, with a callback */
        0, 0, 0x01000000 | 250000,          /* tempo: 250000 us a quarter */
        0, 0, 0x7F5192,                     /* A5 on */
        192, 0, 0x005192,                   /* A5 off */
    };
    HMIDISTRM hs;
    UINT dev = id;
    CHECK(85, midiStreamOpen(&hs, &dev, 1, (DWORD_PTR)on_strm, 0, CALLBACK_FUNCTION) == 0, "midiStreamOpen");
    MIDIPROPTIMEDIV td = { sizeof td, 0 };
    MIDIPROPTEMPO tp = { sizeof tp, 0 };
    CHECK(86, midiStreamProperty(hs, (LPBYTE)&tp, MIDIPROP_GET | MIDIPROP_TEMPO) == 0 && tp.dwTempo == 500000,
          "the stream's first tempo");
    td.dwTimeDiv = 96;
    CHECK(86, midiStreamProperty(hs, (LPBYTE)&td, MIDIPROP_SET | MIDIPROP_TIMEDIV) == 0, "the time division");
    MIDIHDR mh = { 0 };
    mh.lpData = (LPSTR)ev;
    mh.dwBufferLength = mh.dwBytesRecorded = sizeof ev;
    CHECK(87, midiStreamOut(hs, &mh, sizeof mh) == MIDIERR_UNPREPARED, "an unprepared stream buffer is taken");
    CHECK(87, midiOutPrepareHeader((HMIDIOUT)hs, &mh, sizeof mh) == 0 && midiStreamOut(hs, &mh, sizeof mh) == 0,
          "midiStreamOut");
    Sleep(100);                             /* paused until midiStreamRestart */
    CHECK(88, strm_pos == 0 && !(mh.dwFlags & MHDR_DONE), "a stream plays before midiStreamRestart");
    DWORD t0 = timeGetTime();
    CHECK(88, midiStreamRestart(hs) == 0, "midiStreamRestart");
    while (!strm_done && timeGetTime() - t0 < 3000)
        Sleep(5);
    DWORD t = timeGetTime() - t0;
    num("MIDI stream of 1 s played in ms", (long)t);
    CHECK(89, strm_done == 1 && strm_pos == 1 && (mh.dwFlags & MHDR_DONE), "stream callbacks");
    CHECK(90, t >= 950 && t <= 1400, "the stream's timing");
    MMTIME mt = { TIME_TICKS };
    CHECK(91, midiStreamPosition(hs, &mt, sizeof mt) == 0 && mt.wType == TIME_TICKS && mt.u.ticks == 288,
          "midiStreamPosition in ticks");
    CHECK(92, midiOutUnprepareHeader((HMIDIOUT)hs, &mh, sizeof mh) == 0 && midiStreamClose(hs) == 0,
          "midiStreamClose");
}

/* A format 1 file of two tracks at 120 ticks a quarter note: the tempo,
 * then a flute on E6 (1320 Hz) for 144 ticks (0.6 s) and 60 ticks of rest:
 * 0.85 s in all. */
static void check_mci(void)
{
    static const unsigned char mid[] = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 2, 0, 120,
        'M', 'T', 'r', 'k', 0, 0, 0, 11, 0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20, 0, 0xFF, 0x2F, 0,
        'M', 'T', 'r', 'k', 0, 0, 0, 16, 0, 0xC0, 73, 0, 0x90, 88, 127, 0x81, 0x10, 88, 0, 60, 0xFF, 0x2F, 0, 0,
    };
    HANDLE f = CreateFileA("SNDTEST.MID", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD w = 0;
    CHECK(93, f != INVALID_HANDLE_VALUE && WriteFile(f, mid, sizeof mid, &w, NULL) && w == sizeof mid, "writing a MIDI file");
    CloseHandle(f);
    char r[64];
    CHECK(94, mciSendStringA("open cdaudio alias cd", r, sizeof r, NULL) == 0 &&
              mciSendStringA("close cd", r, sizeof r, NULL) == 0, "an MCI CD player");
    /* device IDs as Windows 98 SE gives them (MCIPROBE): one row from 1
     * for every type, the lowest free ID; a CD drive opens once unless
     * every open is shareable */
    char r2[16], r3[16];
    CHECK(94, mciSendStringA("open cdaudio alias c1", r, sizeof r, NULL) == 0 && same(r, "1") &&
              mciSendStringA("open cdaudio alias c2", r2, sizeof r2, NULL) == MCIERR_MUST_USE_SHAREABLE &&
              mciSendStringA("open new type waveaudio alias w1", r2, sizeof r2, NULL) == 0 && same(r2, "2") &&
              mciSendStringA("close c1", r, sizeof r, NULL) == 0 &&
              mciSendStringA("open new type waveaudio alias w2", r3, sizeof r3, NULL) == 0 && same(r3, "1") &&
              mciSendStringA("close all", r, sizeof r, NULL) == 0, "MCI device IDs");
    CHECK(94, mciSendStringA("open SNDTEST.MID type sequencer alias tune", r, sizeof r, NULL) == 0, "MCI open");
    CHECK(95, mciSendStringA("status tune time format", r, sizeof r, NULL) == 0 && same(r, "song pointer"),
          "the sequencer's time format");
    CHECK(95, mciSendStringA("status tune length", r, sizeof r, NULL) == 0 && same(r, "4"), "the length in sixteenths");
    CHECK(95, mciSendStringA("status tune number of tracks", r, sizeof r, NULL) == 0 && same(r, "2") &&
              mciSendStringA("status tune division type", r, sizeof r, NULL) == 0 && same(r, "PPQN"), "tracks and division");
    CHECK(95, mciSendStringA("set tune time format milliseconds", r, sizeof r, NULL) == 0 &&
              mciSendStringA("status tune length", r, sizeof r, NULL) == 0 && same(r, "600"), "the length in ms");
    DWORD t0 = timeGetTime();
    CHECK(96, mciSendStringA("play tune wait", r, sizeof r, NULL) == 0, "MCI play");
    DWORD t = timeGetTime() - t0;
    num("MCI play of 0.6 s took ms", (long)t);
    CHECK(96, t >= 550 && t <= 1050, "the MCI play's timing");
    CHECK(97, mciSendStringA("status tune mode", r, sizeof r, NULL) == 0 && same(r, "stopped") &&
              mciSendStringA("status tune position", r, sizeof r, NULL) == 0 && same(r, "600"), "the mode after play");
    MCIDEVICEID id = mciGetDeviceIDA("tune");
    MCI_PLAY_PARMS pp = { 0, 100, 400 };
    CHECK(98, id && mciSendCommandA(id, MCI_PLAY, MCI_FROM | MCI_TO, (DWORD_PTR)&pp) == 0, "MCI_PLAY from, to");
    MCI_STATUS_PARMS sp = { 0, 0, MCI_STATUS_MODE, 0 };
    CHECK(98, mciSendCommandA(id, MCI_STATUS, MCI_STATUS_ITEM, (DWORD_PTR)&sp) == 0 && sp.dwReturn == MCI_MODE_PLAY,
          "the mode while playing");
    t0 = timeGetTime();
    while (sp.dwReturn == MCI_MODE_PLAY && timeGetTime() - t0 < 2000) {
        Sleep(10);
        mciSendCommandA(id, MCI_STATUS, MCI_STATUS_ITEM, (DWORD_PTR)&sp);
    }
    t = timeGetTime() - t0;
    num("MCI play of 0.3 s took ms", (long)t);
    CHECK(99, sp.dwReturn == MCI_MODE_STOP && t >= 250 && t <= 600, "MCI play from 100 to 400");
    CHECK(100, mciSendStringA("close tune", r, sizeof r, NULL) == 0 &&
               mciSendStringA("status tune mode", r, sizeof r, NULL) == MCIERR_INVALID_DEVICE_NAME, "MCI close");
    /* cut in the last track, without the second track, without an End of
     * Track: SE refuses these three, but opens the second with one track
     * promised */
    static const struct { int size, tracks; } damaged[] = { { sizeof mid - 3, 2 }, { 33, 2 }, { sizeof mid - 5, 2 }, { 33, 1 } };
    for (int i = 0; i < 4; i++) {
        unsigned char bad[sizeof mid];
        memcpy(bad, mid, sizeof mid);
        bad[11] = (unsigned char)damaged[i].tracks;
        if (i == 2)
            bad[40] = 11;       /* the second track's length, up to its End of Track */
        f = CreateFileA("SNDTEST.MID", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(f, bad, (DWORD)damaged[i].size, &w, NULL);
        CloseHandle(f);
        DWORD e = mciSendStringA("open SNDTEST.MID type sequencer alias bad", r, sizeof r, NULL);
        CHECK(101, e == (i < 3 ? MCIERR_INVALID_FILE : 0), "a damaged MIDI file");
        if (!e)
            mciSendStringA("close bad", r, sizeof r, NULL);
    }
    DeleteFileA("SNDTEST.MID");
    say("SNDTEST: MIDI stream and MCI sequencer played\r\n");
}

/* 0.25 s of 750 Hz through PlaySound from memory, synchronous and looped */
static void check_playsound(void)
{
    static char wav[44 + 22050 / 4 * 2];
    unsigned n = 22050 / 4, ph = 0;
    DWORD *d = (DWORD *)wav;
    d[0] = 0x46464952; d[1] = 36 + n * 2; d[2] = 0x45564157;    /* RIFF size WAVE */
    d[3] = 0x20746D66; d[4] = 16;                               /* "fmt " */
    fmt((WAVEFORMATEX *)(wav + 20), 22050, 16, 1);
    d[9] = 0x61746164; d[10] = n * 2;                           /* data */
    tone(wav + 44, n, 22050, 750, 16, 1, &ph);
    DWORD t0 = timeGetTime();
    CHECK(50, PlaySoundA(wav, NULL, SND_MEMORY | SND_SYNC | SND_NODEFAULT), "PlaySound");
    DWORD t = timeGetTime() - t0;
    num("PlaySound of 0.25 s took ms", (long)t);
    CHECK(51, t >= 230 && t <= 600, "PlaySound returned too early or too late");
    CHECK(52, !PlaySoundA("NOSUCH.WAV", NULL, SND_FILENAME | SND_NODEFAULT), "PlaySound of a missing file");
    CHECK(53, PlaySoundA(wav, NULL, SND_MEMORY | SND_ASYNC | SND_LOOP), "PlaySound looped");
    Sleep(400);
    HWAVEOUT h;
    WAVEFORMATEX f;
    fmt(&f, 22050, 16, 1);
    CHECK(54, waveOutOpen(&h, 0, &f, 0, 0, 0) == MMSYSERR_ALLOCATED, "PlaySound does not hold the device");
    CHECK(55, PlaySoundA(NULL, NULL, 0), "PlaySound(NULL) stops the sound");
    CHECK(56, waveOutOpen(&h, 0, &f, 0, 0, 0) == 0, "the device after PlaySound stopped");
    waveOutClose(h);
}

/* 0.6 s of 1400 Hz from a .WAV file through MCI waveaudio: played by a
 * command string that opens the file itself (0.4 s), then opened by
 * alias, its length in each time format, and played from the middle */
static void check_mciwave(void)
{
    static char wav[44 + 8820 * 2];
    unsigned n = 8820, ph = 0;
    DWORD *d = (DWORD *)wav;
    d[0] = 0x46464952; d[1] = 36 + n * 2; d[2] = 0x45564157;    /* RIFF size WAVE */
    d[3] = 0x20746D66; d[4] = 16;                               /* "fmt " */
    fmt((WAVEFORMATEX *)(wav + 20), 22050, 16, 1);
    d[9] = 0x61746164; d[10] = n * 2;                           /* data */
    tone(wav + 44, n, 22050, 1400, 16, 1, &ph);
    HANDLE f = CreateFileA("SNDTEST.WAV", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD w = 0;
    CHECK(57, f != INVALID_HANDLE_VALUE && WriteFile(f, wav, sizeof wav, &w, NULL) && w == sizeof wav, "writing a WAV file");
    CloseHandle(f);
    char r[64];
    DWORD t0 = timeGetTime();
    CHECK(57, mciSendStringA("play SNDTEST.WAV wait", r, sizeof r, NULL) == 0, "MCI play of a WAV file");
    DWORD t = timeGetTime() - t0;
    num("MCI play of 0.4 s of wave audio took ms", (long)t);
    CHECK(57, t >= 350 && t <= 900, "the MCI wave play's timing");
    CHECK(57, mciGetDeviceIDA("SNDTEST.WAV") == 0, "the device a play opened stays open");
    CHECK(58, mciSendStringA("open SNDTEST.WAV alias snd", r, sizeof r, NULL) == 0, "MCI open of a WAV file");
    CHECK(58, mciSendStringA("capability snd device type", r, sizeof r, NULL) == 0 && same(r, "waveaudio"),
          "the device type");
    CHECK(58, mciSendStringA("status snd length", r, sizeof r, NULL) == 0 && same(r, "400"), "the length in ms");
    CHECK(58, mciSendStringA("set snd time format samples", r, sizeof r, NULL) == 0 &&
              mciSendStringA("status snd length", r, sizeof r, NULL) == 0 && same(r, "8820"), "the length in samples");
    CHECK(58, mciSendStringA("set snd time format bytes", r, sizeof r, NULL) == 0 &&
              mciSendStringA("status snd length", r, sizeof r, NULL) == 0 && same(r, "17640"), "the length in bytes");
    CHECK(59, mciSendStringA("play snd from 8820", r, sizeof r, NULL) == 0 &&
              mciSendStringA("status snd mode", r, sizeof r, NULL) == 0 && same(r, "playing"), "MCI wave play from");
    t0 = timeGetTime();
    while (!same(r, "stopped") && timeGetTime() - t0 < 2000) {
        Sleep(10);
        mciSendStringA("status snd mode", r, sizeof r, NULL);
    }
    t = timeGetTime() - t0;
    num("MCI play of 0.2 s of wave audio took ms", (long)t);
    CHECK(59, same(r, "stopped") && t >= 150 && t <= 600, "MCI wave play from the middle");
    CHECK(59, mciSendStringA("status snd position", r, sizeof r, NULL) == 0 && same(r, "17640"), "the position at the end");
    CHECK(59, mciSendStringA("close snd", r, sizeof r, NULL) == 0, "MCI close");
    DeleteFileA("SNDTEST.WAV");
    /* files without anything in them, the codes of Windows 98 SE */
    static const struct { const char *name; MCIERROR err; } none[] = {
        { "SNDNONE.MID", MCIERR_OUT_OF_MEMORY }, { "SNDNONE.WAV", MCIERR_INVALID_FILE },
    };
    for (unsigned i = 0; i < 2; i++) {
        char cmd[64];
        CloseHandle(CreateFileA(none[i].name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
        wsprintfA(cmd, "open %s alias none", none[i].name);
        CHECK(59, mciSendStringA(cmd, r, sizeof r, NULL) == none[i].err, "MCI open of an empty file");
        DeleteFileA(none[i].name);
    }
    say("SNDTEST: MCI wave audio played\r\n");
}

static void check_mmio(void)
{
    HMMIO m = mmioOpenA("SNDTEST.TMP", NULL, MMIO_CREATE | MMIO_WRITE);
    CHECK(60, m != NULL, "mmioOpen to write");
    MMCKINFO riff = { 0 }, ck = { 0 };
    riff.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    CHECK(61, mmioCreateChunk(m, &riff, MMIO_CREATERIFF) == 0, "mmioCreateChunk RIFF");
    ck.ckid = mmioFOURCC('f', 'm', 't', ' ');
    mmioCreateChunk(m, &ck, 0);
    WAVEFORMATEX f;
    fmt(&f, 8000, 8, 1);
    mmioWrite(m, (char *)&f, 16);
    mmioAscend(m, &ck, 0);
    ck.ckid = mmioFOURCC('d', 'a', 't', 'a');
    mmioCreateChunk(m, &ck, 0);
    for (int i = 0; i < 1001; i++)
        big[i] = (char)i;
    for (int i = 0; i < 20; i++)
        mmioWrite(m, big, 1001);        /* more than mmio's own buffer of 8 KiB */
    mmioAscend(m, &ck, 0);
    mmioAscend(m, &riff, 0);
    mmioClose(m, 0);

    m = mmioOpenA("SNDTEST.TMP", NULL, MMIO_READ);
    CHECK(62, m != NULL, "mmioOpen to read");
    MMCKINFO r2 = { 0 }, c2 = { 0 };
    r2.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    CHECK(63, mmioDescend(m, &r2, NULL, MMIO_FINDRIFF) == 0 && r2.cksize == 4 + 8 + 16 + 8 + 20020, "mmioDescend RIFF");
    c2.ckid = mmioFOURCC('d', 'a', 't', 'a');
    CHECK(64, mmioDescend(m, &c2, &r2, MMIO_FINDCHUNK) == 0 && c2.cksize == 20020, "mmioDescend data");
    MMIOINFO in;
    mmioGetInfo(m, &in, 0);
    int ok = 1;
    for (int i = 0; i < 20020; i++) {       /* the way the DirectX samples read */
        if (in.pchNext == in.pchEndRead) {
            mmioAdvance(m, &in, MMIO_READ);
            if (in.pchNext == in.pchEndRead) { ok = 0; break; }
        }
        if (*in.pchNext++ != (char)(i % 1001)) ok = 0;
    }
    mmioSetInfo(m, &in, 0);
    CHECK(65, ok, "mmioGetInfo/mmioAdvance data");
    c2.ckid = mmioFOURCC('f', 'm', 't', ' ');
    mmioSeek(m, (LONG)r2.dwDataOffset + 4, SEEK_SET);
    WAVEFORMATEX g;
    CHECK(66, mmioDescend(m, &c2, &r2, MMIO_FINDCHUNK) == 0 && mmioRead(m, (char *)&g, 16) == 16 &&
              g.nSamplesPerSec == 8000, "mmioDescend fmt, mmioRead");
    mmioClose(m, 0);

    /* a file that the program has opened: from its position on, unbuffered */
    HANDLE file = CreateFileA("SNDTEST.TMP", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    MMIOINFO by = { 0 };
    char tag[4];
    SetFilePointer(file, 8, NULL, FILE_BEGIN);
    by.adwInfo[0] = (DWORD)file;
    m = mmioOpenA(NULL, &by, MMIO_READ);
    CHECK(67, m && mmioRead(m, tag, 4) == 4 && *(FOURCC *)tag == mmioFOURCC('W', 'A', 'V', 'E') &&
              SetFilePointer(file, 0, NULL, FILE_CURRENT) == 12, "mmioOpen of a file handle");
    CHECK(68, mmioClose(m, MMIO_FHOPEN) == 0 && SetFilePointer(file, 0, NULL, FILE_CURRENT) == 12, "mmioClose MMIO_FHOPEN");
    CloseHandle(file);
    DeleteFileA("SNDTEST.TMP");
}

static void check_mixer(void)
{
    CHECK(70, mixerGetNumDevs() == 1, "mixerGetNumDevs");
    /* the auxiliary devices: CD audio first, its volume the mixer's CD line */
    AUXCAPSA ac;
    DWORD av = 0, was = 0;
    CHECK(126, auxGetNumDevs() == 2 && auxGetDevCapsA(0, &ac, sizeof ac) == 0 &&
               ac.wTechnology == AUXCAPS_CDAUDIO && (ac.dwSupport & AUXCAPS_LRVOLUME), "auxGetDevCaps: CD audio");
    CHECK(126, auxGetVolume(0, &was) == 0 && auxSetVolume(0, 0x80004000) == 0 && auxGetVolume(0, &av) == 0 &&
               av == 0x80004000 && auxSetVolume(0, was) == 0, "auxSetVolume/auxGetVolume of the CD");
    CHECK(126, auxGetVolume(2, &av) == MMSYSERR_BADDEVICEID, "auxGetVolume of a device that is not there");
    HMIXER mx;
    CHECK(71, mixerOpen(&mx, 0, 0, 0, MIXER_OBJECTF_MIXER) == 0, "mixerOpen");
    MIXERLINEA l = { 0 };
    l.cbStruct = sizeof l;
    l.dwComponentType = MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT;
    CHECK(72, mixerGetLineInfoA((HMIXEROBJ)mx, &l, MIXER_OBJECTF_HMIXER | MIXER_GETLINEINFOF_COMPONENTTYPE) == 0 &&
              l.cControls == 2, "mixerGetLineInfo wave");
    /* without MIXER_OBJECTF_HMIXER the handle is taken too, as in Windows
     * 98 SE (Age of Empires has no music otherwise) */
    CHECK(76, mixerGetLineInfoA((HMIXEROBJ)mx, &l, MIXER_OBJECTF_MIXER | MIXER_GETLINEINFOF_COMPONENTTYPE) == 0,
          "mixerGetLineInfo with a handle and no flag for it");
    MIXERCONTROLA c;
    MIXERLINECONTROLSA lc = { 0 };
    lc.cbStruct = sizeof lc;
    lc.dwLineID = l.dwLineID;
    lc.dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
    lc.cControls = 1;
    lc.cbmxctrl = sizeof c;
    lc.pamxctrl = &c;
    CHECK(73, mixerGetLineControlsA((HMIXEROBJ)mx, &lc, MIXER_OBJECTF_HMIXER | MIXER_GETLINECONTROLSF_ONEBYTYPE) == 0 &&
              c.Bounds.dwMaximum == 0xFFFF, "mixerGetLineControls");
    MIXERCONTROLDETAILS_UNSIGNED v[2] = { { 0x8000 }, { 0x4000 } };
    MIXERCONTROLDETAILS d = { 0 };
    d.cbStruct = sizeof d;
    d.dwControlID = c.dwControlID;
    d.cChannels = 2;
    d.cbDetails = sizeof v[0];
    d.paDetails = v;
    CHECK(74, mixerSetControlDetails((HMIXEROBJ)mx, &d, MIXER_OBJECTF_HMIXER) == 0, "mixerSetControlDetails");
    DWORD vol = 0;
    waveOutGetVolume((HWAVEOUT)0, &vol);
    CHECK(75, vol == 0x40008000, "the wave volume after mixerSetControlDetails");
    waveOutSetVolume((HWAVEOUT)0, 0xFFFFFFFF);
    mixerClose(mx);
}

/* A native driver's MIDI output and mixer (native.img: W16MID.DRV, a
 * 16-bit test driver in C, tests/w16mid): messages reach the driver
 * whole, running status filled in; a system exclusive comes back done;
 * the volume is the driver's; the wave line's volume goes to its mixer.
 * The driver's own DRV_USER messages tell what it got. */
static void check_native_midi(void)
{
    UINT n = midiOutGetNumDevs(), id = n;
    MIDIOUTCAPSA c;
    for (UINT i = 0; i < n; i++)
        if (midiOutGetDevCapsA(i, &c, sizeof c) == 0 && !lstrcmpA(c.szPname, "W16MID synth"))
            id = i;
    if (id == n)
        return;
    midiOutGetDevCapsA(id, &c, sizeof c);
    CHECK(117, c.wVoices == 24 && c.wTechnology == MOD_SYNTH, "the native MIDI device's caps");
    HMIDIOUT h;
    CHECK(118, midiOutOpen(&h, id, 0, 0, 0) == 0, "midiOutOpen of the native MIDI device");
    midiOutShortMsg(h, 0x7F3C90);
    DWORD got = midiOutMessage(h, DRV_USER + 1, 0, 0);
    midiOutShortMsg(h, 0x403E);         /* running status */
    DWORD got2 = midiOutMessage(h, DRV_USER + 1, 0, 0);
    CHECK(119, got == 0x7F3C90 && got2 == 0x403E90, "short messages to the native driver");
    static char sx[6] = { (char)0xF0, 0x7E, 0x7F, 0x09, 0x01, (char)0xF7 };
    MIDIHDR mh = { 0 };
    mh.lpData = sx;
    mh.dwBufferLength = sizeof sx;
    CHECK(120, midiOutPrepareHeader(h, &mh, sizeof mh) == 0 && midiOutLongMsg(h, &mh, sizeof mh) == 0 &&
          (mh.dwFlags & MHDR_DONE) && midiOutMessage(h, DRV_USER + 2, 0, 0) == (6 << 8 | 0xF0),
          "a system exclusive to the native driver");
    midiOutUnprepareHeader(h, &mh, sizeof mh);
    DWORD v = 0;
    CHECK(121, midiOutSetVolume(h, 0x80004000) == 0 && midiOutGetVolume(h, &v) == 0 && v == 0x80004000,
          "the native MIDI device's volume");
    waveOutSetVolume((HWAVEOUT)0, 0x40008000);
    DWORD wl = midiOutMessage(h, DRV_USER + 3, 0, 0), sp = midiOutMessage(h, DRV_USER + 5, 0, 0);
    waveOutSetVolume((HWAVEOUT)0, 0xFFFFFFFF);
    CHECK(122, wl == 0x8000 && sp == 0xFFFF, "the wave volume through the native driver's mixer");
    CHECK(123, midiOutReset(h) == 0 && midiOutClose(h) == 0, "midiOutClose of the native MIDI device");
    say("SNDTEST: native MIDI device and mixer\r\n");
}

/* /M: a MIDI port that is a card of its own (native.img: W16MID.DRV on
 * TESTVXD.VXD's node without an IRQ, tests/drivers/MIDIPORT.INF) without a
 * 16-bit wave driver. The driver asked MMSYSTEM for its VxD's id
 * while it was enabled. */
static void check_midi_card(void)
{
    MIDIOUTCAPSA c;
    CHECK(127, midiOutGetNumDevs() == 1 && midiInGetNumDevs() == 1 && midiOutGetDevCapsA(0, &c, sizeof c) == 0 &&
          !lstrcmpA(c.szPname, "W16MID synth"), "the MIDI-only card's devices");
    HMIDIOUT h;
    CHECK(128, midiOutOpen(&h, 0, 0, 0, 0) == 0, "midiOutOpen of the MIDI-only card");
    midiOutShortMsg(h, 0x7F3C90);
    CHECK(129, midiOutMessage(h, DRV_USER + 1, 0, 0) == 0x7F3C90, "a message to the MIDI-only card");
    CHECK(130, midiOutMessage(h, DRV_USER + 6, 0, 0) == 0x01007A57, "DRV_QUERYDRIVERIDS from the driver");
    midiOutClose(h);
    say("SNDTEST: MIDI-only card: PASS\r\n");
}

static int midi_card;    /* /M */
static int wave_only;    /* /W: no timer checks (comparing a sound driver with Windows 98 on an emulator) */

void __stdcall start(void)
{
    testmode = has(GetCommandLineA(), 't');
    wave_only = has(GetCommandLineA(), 'w');
    midi_card = has(GetCommandLineA(), 'm');
    if (midi_card) {
        check_midi_card();
        ExitProcess(0);
    }
    ours = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_LoadDriver") != NULL;
    if (!wave_only) {
        check_timers();
        check_clock();
    }
    if (waveOutGetNumDevs() == 0) {
        say("SNDTEST: no sound card, wave checks skipped\r\n");
    } else {
        WAVEOUTCAPSA wc;
        CHECK(10, waveOutGetDevCapsA(0, &wc, sizeof wc) == 0 && (wc.dwFormats & WAVE_FORMAT_4S16), "waveOutGetDevCaps");
        /* A rejected PCI or ISA probe must release its shared DLL. */
        if (ours) {
            unsigned chips = !!GetModuleHandleA("RWAC97.DLL") + !!GetModuleHandleA("RWWSS.DLL") +
                             !!GetModuleHandleA("RWSB.DLL");
            CHECK(11, chips <= 1, "unused wave driver still loaded");
        }
        say("SNDTEST: device ");
        say(wc.szPname);
        say("\r\n");
        spk = wc.szPname[0] == 'P' && wc.szPname[3] == 'S' && wc.szPname[5] == 'e';  /* "PC Speaker" */
        wdm = wc.szPname[0] == 'W' && wc.szPname[1] == 'D' && wc.szPname[2] == 'M';  /* "WDM Audio" */
        if (!spk && !wave_only)
            check_mixer();
        check_play16();
        check_play8();
        if (wave_only) {
            say("SNDTEST: PASS (wave checks only)\r\n");
            ExitProcess(0);
        }
        check_playsound();
        check_mciwave();
        if (spk)
            check_speaker();
    }
    check_mmio();
    num("MIDI ports", (long)midiOutGetNumDevs());
    if (!spk)
        check_fm();
    check_native_midi();
    say("SNDTEST: PASS\r\n");
    ExitProcess(0);
}
