/* DSTEST.EXE - checks our DSOUND.DLL on QEMU's Sound Blaster 16: devices,
 * the primary buffer and its format, secondary buffers (looping, one-shot,
 * streaming through the write cursor with wrapped locks), two buffers
 * mixed, frequency, volume and pan, duplicates, 3D buffers and the
 * listener, notification events, DirectSound8, and that WINMM gets the
 * card back afterwards. Each sound is a sine of its own frequency;
 * scripts/wavcheck.py finds them in QEMU's recording afterwards:
 *   440 Hz looping 0.6 s, 440 + 1500 Hz mixed 0.5 s, 880 Hz (440 Hz data
 *   played at twice the rate) 0.5 s, 2000 Hz streamed 0.7 s, 1200 Hz
 *   one-shot 0.3 s.
 * Then the mixer measures itself (W98RW_DsMixBench, no card needed): 16
 * and 32 buffers at 22050 and 44100 Hz, in ms of CPU per second of sound
 * (wall clock here; docs/directx/dsound.md has the numbers under
 * -icount), and on a CPU with MMX the MMX and integer kernels must make
 * the same sound. SET W98RW_DSCPU=pentium (or 486) plays everything with
 * the integer kernels. IKsPropertySet on a buffer answers that it has no
 * property sets. Capture is RECTEST's.
 * DirectSound 8 effects: a buffer with DSBCAPS_CTRLFX takes all nine
 * standard effects at once (SetFX), gives each one's DMO and parameter
 * interface (GetObjectInPath), plays 0.3 s of 660 Hz through them, and
 * each effect alone measures itself (W98RW_FxBench in DSDMO.DLL, no card
 * needed: 22050 Hz stereo, ms of CPU per second of sound).
 * Prints "DSTEST: PASS"; the exit code is the number of the failed check.
 * With /T the output also goes to the QEMU debug console (port E9h).
 * /H requires the primary on a registered DirectSound VxD. Otherwise
 * without a sound card the checks that play are skipped.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>              /* the dsound.h GUIDs only */
#include <dsound.h>
#ifndef E_PROP_ID_UNSUPPORTED
#define E_PROP_ID_UNSUPPORTED ((HRESULT)0x80070490)
#endif

static int testmode, require_hal;
static HANDLE out;

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void num(const char *what, long v)
{
    char b[80], t[16];
    int n = 0, i = 0, neg = v < 0;
    unsigned long u = neg ? -(unsigned long)v : (unsigned long)v;
    do t[n++] = (char)('0' + u % 10); while (u /= 10);
    for (const char *p = what; *p && i < 60; p++) b[i++] = *p;
    b[i++] = ' ';
    if (neg) b[i++] = '-';
    while (n) b[i++] = t[--n];
    b[i++] = '\r'; b[i++] = '\n'; b[i] = 0;
    say("DSTEST: ");
    say(b);
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("DSTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}

#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)
#define OK(n, hr, what) CHECK(n, (hr) == DS_OK, what)

/* sine from a 64-entry quarter table, no FPU needed */
static const short q[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039,
    11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159,
    20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245,
    27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113, 31356, 31580,
    31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767 };

static int sine(unsigned ph)                /* ph: 0..65535 is one period */
{
    unsigned i = (ph >> 8) & 255, k = i & 63;
    int v = (i & 64) ? q[64 - k] : q[k];
    return i & 128 ? -v : v;
}

/* n bytes of a tone at hz (half amplitude) in 16-bit mono or 8-bit mono */
static void tone(void *buf, unsigned n, unsigned rate, unsigned hz, int bits, unsigned *ph)
{
    unsigned step = (unsigned)((unsigned long long)hz * 65536 / rate);
    unsigned char *b = buf;
    short *s = buf;
    for (unsigned i = 0; i < n / (unsigned)(bits / 8); i++, *ph += step) {
        int v = sine(*ph & 0xFFFF) / 2;
        if (bits == 8)
            *b++ = (unsigned char)((v >> 8) + 128);
        else
            *s++ = (short)v;
    }
}

static void fmt(WAVEFORMATEX *f, unsigned rate, int bits, int ch)
{
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(ch * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
    f->cbSize = 0;
}

static LPDIRECTSOUND ds;
static LPDIRECTSOUNDBUFFER prim;

/* a secondary buffer of the given format and size, filled with a tone */
static LPDIRECTSOUNDBUFFER make(int n, DWORD flags, unsigned rate, int bits, DWORD bytes, unsigned hz)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    LPDIRECTSOUNDBUFFER b = NULL;
    fmt(&f, rate, bits, 1);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = flags;
    d.dwBufferBytes = bytes;
    d.lpwfxFormat = &f;
    OK(n, IDirectSound_CreateSoundBuffer(ds, &d, &b, NULL), "CreateSoundBuffer");
    void *p1, *p2;
    DWORD n1, n2;
    OK(n, IDirectSoundBuffer_Lock(b, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER), "Lock of the whole buffer");
    CHECK(n, n1 == bytes && !p2 && !n2, "Lock of the whole buffer: sizes");
    unsigned ph = 0;
    tone(p1, n1, rate, hz, bits, &ph);
    OK(n, IDirectSoundBuffer_Unlock(b, p1, n1, p2, n2), "Unlock");
    return b;
}

static int devices, spk;                    /* spk: the PC speaker (8-bit mono, up to 18.6 kHz) */

static BOOL CALLBACK on_dev(LPGUID g, LPCSTR desc, LPCSTR mod, LPVOID ctx)
{
    (void)mod;
    (void)ctx;
    if (devices++ == 0)
        CHECK(2, g == NULL, "the first device is the primary driver (NULL GUID)");
    else {
        say("DSTEST: device ");
        say(desc);
        for (const char *s = desc; *s; s++)
            if (s[0] == 'S' && s[1] == 'p' && s[2] == 'e' && s[3] == 'a')
                spk = 1;
        say("\r\n");
    }
    return TRUE;
}

static void check_devices(void)
{
    OK(1, DirectSoundEnumerateA(on_dev, NULL), "DirectSoundEnumerateA");
    num("devices", devices);
}

static void check_create(void)
{
    DSCAPS c;
    LPDIRECTSOUND8 d8;
    OK(3, DirectSoundCreate(NULL, &ds, NULL), "DirectSoundCreate");
    CHECK(4, IDirectSound_QueryInterface(ds, &IID_IDirectSound8, (void **)&d8) == E_NOINTERFACE,
          "IDirectSound8 from DirectSoundCreate");
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c;
    OK(5, IDirectSound_GetCaps(ds, &c), "GetCaps");
    /* A native card may have a DirectSound HAL or just a wave driver. */
    LPCSTR (WINAPI *driver)(void) = (void *)GetProcAddress(GetModuleHandleA("WINMM.DLL"), "W98RW_SndDriver");
    LPCSTR id = driver ? driver() : NULL;
    int emul = id && !lstrcmpiA(id, "native");
    if (id) {
        say("DSTEST: driver ");
        say(id);
        say("\r\n");
    }
    CHECK(5, !require_hal || (id && !lstrcmpiA(id, "dsound")), "DirectSound VxD required");
    DWORD want = spk ? DSCAPS_PRIMARY8BIT | DSCAPS_PRIMARYMONO : DSCAPS_PRIMARY16BIT;
    CHECK(5, (c.dwFlags & want) == want && !(c.dwFlags & DSCAPS_EMULDRIVER) == !emul &&
          c.dwMaxSecondarySampleRate >= 44100, "GetCaps: flags, rates, DSCAPS_EMULDRIVER only over waveOut");
    OK(6, IDirectSound_SetCooperativeLevel(ds, NULL, DSSCL_PRIORITY), "SetCooperativeLevel(PRIORITY)");

    DSBUFFERDESC d;
    WAVEFORMATEX f, g;
    DWORD n = 0;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRLVOLUME;
    OK(7, IDirectSound_CreateSoundBuffer(ds, &d, &prim, NULL), "primary buffer");
    fmt(&f, 22050, 16, 2);
    OK(8, IDirectSoundBuffer_SetFormat(prim, &f), "primary SetFormat 22050/16/2");
    OK(8, IDirectSoundBuffer_GetFormat(prim, &g, sizeof g, &n), "primary GetFormat");
    /* a card that plays only 48 kHz (AC'97 without VRA) keeps its rate */
    /* the PC speaker plays 8-bit mono at 16 kHz, the nearest rate below */
    if (spk)
        CHECK(8, n >= 16 && g.nSamplesPerSec == 16000 && g.wBitsPerSample == 8 && g.nChannels == 1,
              "the speaker's primary format");
    else
        CHECK(8, n >= 16 && (g.nSamplesPerSec == 22050 || g.nSamplesPerSec == 48000) && g.wBitsPerSample == 16 &&
              g.nChannels == 2, "the primary format is what we set");

    if (require_hal) {
        DSBCAPS caps;
        DWORD a, b;
        caps.dwSize = sizeof caps;
        OK(8, IDirectSoundBuffer_GetCaps(prim, &caps), "primary GetCaps");
        CHECK(8, (caps.dwFlags & DSBCAPS_LOCHARDWARE) && caps.dwBufferBytes, "hardware primary");
        OK(8, IDirectSound_SetCooperativeLevel(ds, NULL, DSSCL_WRITEPRIMARY), "WRITEPRIMARY");
        OK(8, IDirectSoundBuffer_Stop(prim), "pause primary");
        OK(8, IDirectSoundBuffer_GetCurrentPosition(prim, &a, NULL), "paused position");
        Sleep(60);
        OK(8, IDirectSoundBuffer_GetCurrentPosition(prim, &b, NULL), "still paused");
        CHECK(8, a == b, "primary moved while paused");
        OK(8, IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING), "resume primary");
        Sleep(60);
        OK(8, IDirectSoundBuffer_GetCurrentPosition(prim, &b, NULL), "resumed position");
        CHECK(8, a != b, "primary did not resume");
        OK(8, IDirectSound_SetCooperativeLevel(ds, NULL, DSSCL_PRIORITY), "back to PRIORITY");
    }

    /* while DirectSound has the card, waveOut does not */
    HWAVEOUT wo;
    MMRESULT r = waveOutOpen(&wo, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL);
    num("waveOutOpen while DirectSound plays", (long)r);
    CHECK(9, r == MMSYSERR_ALLOCATED, "waveOutOpen while DirectSound has the card");
}

static DWORD status(LPDIRECTSOUNDBUFFER b)
{
    DWORD s = 0xDEAD;
    IDirectSoundBuffer_GetStatus(b, &s);
    return s;
}

/* 440 Hz looping, then 1500 Hz mixed in; frequency, volume, pan */
static void check_loop(void)
{
    /* 0.1 s at 22050: 44 periods of 440 Hz, 150 of 1500 Hz, so the loops
     * are seamless */
    LPDIRECTSOUNDBUFFER a = make(10, DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN |
                                 DSBCAPS_GETCURRENTPOSITION2, 22050, 16, 4410, 440);
    LPDIRECTSOUNDBUFFER b = make(11, DSBCAPS_GETCURRENTPOSITION2, 22050, 8, 2205, 1500);
    DSBCAPS c;
    c.dwSize = sizeof c;
    OK(12, IDirectSoundBuffer_GetCaps(a, &c), "buffer GetCaps");
    CHECK(12, c.dwBufferBytes == 4410 && (c.dwFlags & DSBCAPS_LOCSOFTWARE), "buffer GetCaps: size, software");
    CHECK(13, status(a) == 0, "status before Play");
    DWORD t0 = timeGetTime();
    OK(14, IDirectSoundBuffer_Play(a, 0, 0, DSBPLAY_LOOPING), "Play looping");
    CHECK(14, status(a) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING), "status playing and looping");
    DWORD play, write, last = 0, moves = 0;
    while (timeGetTime() - t0 < 600) {
        Sleep(10);
        OK(15, IDirectSoundBuffer_GetCurrentPosition(a, &play, &write), "GetCurrentPosition");
        CHECK(15, play < 4410 && write < 4410 && !(play & 1), "positions in the buffer");
        if (play != last)
            moves++;
        last = play;
    }
    num("play cursor moves in 0.6 s", (long)moves);
    CHECK(16, moves >= 20, "the play cursor does not move");

    OK(17, IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING), "Play of the second buffer");
    Sleep(500);
    OK(18, IDirectSoundBuffer_Stop(b), "Stop of the second buffer");
    CHECK(18, status(b) == 0, "status after Stop");

    DWORD fr = 0;
    OK(19, IDirectSoundBuffer_SetFrequency(a, 44100), "SetFrequency 44100");
    OK(19, IDirectSoundBuffer_GetFrequency(a, &fr), "GetFrequency");
    CHECK(19, fr == 44100, "the frequency is what we set");
    CHECK(20, IDirectSoundBuffer_SetFrequency(a, 50) == DSERR_INVALIDPARAM, "SetFrequency below DSBFREQUENCY_MIN");
    CHECK(20, IDirectSoundBuffer_SetFrequency(b, 11025) == DSERR_CONTROLUNAVAIL,
          "SetFrequency without DSBCAPS_CTRLFREQUENCY");
    Sleep(500);
    OK(21, IDirectSoundBuffer_SetFrequency(a, DSBFREQUENCY_ORIGINAL), "SetFrequency(ORIGINAL)");
    IDirectSoundBuffer_GetFrequency(a, &fr);
    CHECK(21, fr == 22050, "DSBFREQUENCY_ORIGINAL gives the format's rate");

    LONG v = 1, p = 1;
    OK(22, IDirectSoundBuffer_SetVolume(a, -600), "SetVolume");
    OK(22, IDirectSoundBuffer_GetVolume(a, &v), "GetVolume");
    OK(22, IDirectSoundBuffer_SetPan(a, 2000), "SetPan");
    OK(22, IDirectSoundBuffer_GetPan(a, &p), "GetPan");
    CHECK(22, v == -600 && p == 2000, "volume and pan are what we set");
    CHECK(23, IDirectSoundBuffer_SetVolume(a, 10) == DSERR_INVALIDPARAM, "SetVolume above 0");
    CHECK(23, IDirectSoundBuffer_SetVolume(b, -100) == DSERR_CONTROLUNAVAIL, "SetVolume without CTRLVOLUME");

    /* a duplicate shares the memory */
    LPDIRECTSOUNDBUFFER dup = NULL;
    OK(24, IDirectSound_DuplicateSoundBuffer(ds, a, &dup), "DuplicateSoundBuffer");
    void *p1, *p2, *q1, *q2;
    DWORD n1, n2, m1, m2;
    OK(24, IDirectSoundBuffer_Lock(a, 0, 16, &p1, &n1, &p2, &n2, 0), "Lock of the original");
    OK(24, IDirectSoundBuffer_Lock(dup, 0, 16, &q1, &m1, &q2, &m2, 0), "Lock of the duplicate");
    CHECK(24, p1 == q1, "a duplicate has the same memory");
    IDirectSoundBuffer_Unlock(a, p1, n1, p2, n2);
    IDirectSoundBuffer_Unlock(dup, q1, m1, q2, m2);
    CHECK(25, status(dup) == 0, "a duplicate does not play");

    OK(26, IDirectSoundBuffer_Stop(a), "Stop");
    OK(26, IDirectSoundBuffer_GetCurrentPosition(a, &play, NULL), "GetCurrentPosition after Stop");
    Sleep(50);
    DWORD play2;
    IDirectSoundBuffer_GetCurrentPosition(a, &play2, NULL);
    CHECK(26, play == play2, "the position stays after Stop");
    OK(27, IDirectSoundBuffer_SetCurrentPosition(a, 1000), "SetCurrentPosition");
    IDirectSoundBuffer_GetCurrentPosition(a, &play, NULL);
    CHECK(27, play == 1000, "the position is what we set");
    CHECK(28, IDirectSoundBuffer_Release(dup) == 0, "Release of the duplicate");
    CHECK(28, IDirectSoundBuffer_Release(b) == 0, "Release");
    CHECK(28, IDirectSoundBuffer_Release(a) == 0, "Release");
}

/* What the mixer has not reached yet is silence in the card's ring, so a
 * mixer held up past its lead lets the card play silence, not the sound
 * of one ring ago. A loud buffer (a constant level) plays for longer than
 * the ring lasts; then the half of the ring the card comes to after the
 * mixed part, up to the guard behind its position, must be silent. */
static void check_silence(void)
{
    typedef LPBYTE (WINAPI *ring_fn)(LPDWORD, LPDWORD);
    ring_fn ring = (ring_fn)GetProcAddress(GetModuleHandleA("WINMM.DLL"), "W98RW_SndRing");
    CHECK(29, ring != NULL, "W98RW_SndRing");
    LPDIRECTSOUNDBUFFER a = make(29, 0, 22050, 16, 4410, 440);
    void *p1, *p2;
    DWORD n1, n2;
    OK(29, IDirectSoundBuffer_Lock(a, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER), "Lock");
    for (DWORD i = 0; i < n1 / 2; i++)
        ((short *)p1)[i] = 0x2000;
    IDirectSoundBuffer_Unlock(a, p1, n1, p2, n2);
    OK(29, IDirectSoundBuffer_Play(a, 0, 0, DSBPLAY_LOOPING), "Play of a loud buffer");
    DWORD t0 = timeGetTime(), play = 0, write = 0, size = 0, guard = 0;
    while (timeGetTime() - t0 < 1200)   /* the ring around at least once */
        Sleep(10);
    OK(29, IDirectSoundBuffer_GetCurrentPosition(prim, &play, &write), "primary GetCurrentPosition");
    LPBYTE r = ring(&size, &guard);
    CHECK(29, r && size && size < 0x100000, "the card's ring");
    BYTE z = spk ? 0x80 : 0;
    DWORD loud = 0, stale = 0;
    for (DWORD o = play; o != write; o = (o + 1) % size)
        loud += r[o] != z;
    for (DWORD k = size / 2; k + guard + 1024 < size; k++)
        stale += r[(play + k) % size] != z;
    IDirectSoundBuffer_Stop(a);
    IDirectSoundBuffer_Release(a);
    num("ring bytes", (long)size);
    num("loud bytes between the play and the write cursor", (long)loud);
    num("bytes not silent ahead of the mixer", (long)stale);
    CHECK(29, loud > 0, "the loud buffer is in the ring");
    CHECK(29, stale == 0, "old sound in the ring ahead of the mixer");
}

/* 2000 Hz streamed into a 0.5 s buffer behind the play cursor, as games
 * and players do: the locks wrap around the end */
static void check_stream(void)
{
    const DWORD size = 22050;           /* 0.5 s of 22050 Hz 16-bit mono */
    LPDIRECTSOUNDBUFFER s = make(30, DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_CTRLPOSITIONNOTIFY, 22050, 16, size, 2000);
    unsigned ph = 0;
    void *p1, *p2;
    DWORD n1, n2, play, write, next = 0, wraps = 0, fed = 0;
    /* the first half again, so the phase runs on from the end of the buffer */
    OK(31, IDirectSoundBuffer_Lock(s, 0, size, &p1, &n1, &p2, &n2, 0), "Lock");
    tone(p1, n1, 22050, 2000, 16, &ph);
    IDirectSoundBuffer_Unlock(s, p1, n1, p2, n2);
    next = 0;
    /* a lock across the end comes back in two parts */
    OK(31, IDirectSoundBuffer_Lock(s, size - 1000, 2000, &p1, &n1, &p2, &n2, 0), "Lock across the end");
    CHECK(31, n1 == 1000 && p2 && n2 == 1000, "the parts of a lock across the end");
    IDirectSoundBuffer_Unlock(s, p1, n1, p2, n2);

    LPDIRECTSOUNDNOTIFY nt = NULL;
    OK(32, IDirectSoundBuffer_QueryInterface(s, &IID_IDirectSoundNotify, (void **)&nt), "IDirectSoundNotify");
    HANDLE ev_half = CreateEventA(NULL, FALSE, FALSE, NULL), ev_stop = CreateEventA(NULL, FALSE, FALSE, NULL);
    CHECK(32, ev_half && ev_stop, "CreateEvent");
    DSBPOSITIONNOTIFY pn[2] = { { size / 2, ev_half }, { DSBPN_OFFSETSTOP, ev_stop } };
    OK(32, IDirectSoundNotify_SetNotificationPositions(nt, 2, pn), "SetNotificationPositions");
    DSBPOSITIONNOTIFY bad = { size + 2, ev_half };
    CHECK(32, IDirectSoundNotify_SetNotificationPositions(nt, 1, &bad) == DSERR_INVALIDPARAM,
          "a notification past the end");
    IDirectSoundNotify_Release(nt);

    DWORD t0 = timeGetTime();
    OK(33, IDirectSoundBuffer_Play(s, 0, 0, DSBPLAY_LOOPING), "Play of the stream");
    /* until the refills went once through the end, or 2 s. Not a fixed
     * 0.7 s: with the PC speaker the clock counts its IRQ 0 ticks, and when
     * ticks are lost (QEMU under load, interrupts off too long) the kernel
     * puts the clock ahead by the RTC once a second, so timeGetTime can jump
     * by 100 ms or more while the play cursor moves at the sound's pace */
    while (timeGetTime() - t0 < 2000 && (fed < size + 2048 || !wraps)) {
        Sleep(20);
        OK(34, IDirectSoundBuffer_GetCurrentPosition(s, &play, &write), "GetCurrentPosition");
        /* refill everything from where we stopped up to the play cursor */
        DWORD n = (play + size - next) % size & ~1u;
        if (n < 2048)
            continue;
        OK(35, IDirectSoundBuffer_Lock(s, next, n, &p1, &n1, &p2, &n2, 0), "Lock behind the play cursor");
        CHECK(35, n1 + n2 == n && (p2 ? n1 == size - next : n1 == n), "Lock sizes");
        if (p2 || next + n == size)     /* through the end (a refill can stop right at it) */
            wraps++;
        tone(p1, n1, 22050, 2000, 16, &ph);
        if (p2)
            tone(p2, n2, 22050, 2000, 16, &ph);
        OK(35, IDirectSoundBuffer_Unlock(s, p1, n1, p2, n2), "Unlock");
        next = (next + n) % size;
        fed += n;
    }
    num("bytes streamed", (long)fed);
    num("wrapped locks", (long)wraps);
    CHECK(36, fed >= 22050 && wraps >= 1, "the stream was not fed through the end");
    /* 0.7 s of a 0.5 s buffer passed its middle at least once */
    CHECK(38, WaitForSingleObject(ev_half, 0) == WAIT_OBJECT_0, "the notification at the middle");
    CHECK(38, WaitForSingleObject(ev_stop, 0) == WAIT_TIMEOUT, "the stop notification before Stop");
    OK(37, IDirectSoundBuffer_Stop(s), "Stop");
    CHECK(39, WaitForSingleObject(ev_stop, 0) == WAIT_OBJECT_0, "the stop notification");
    CloseHandle(ev_half);
    CloseHandle(ev_stop);
    IDirectSoundBuffer_Release(s);
}

/* 1200 Hz once: the buffer stops at its end */
static void check_oneshot(void)
{
    LPDIRECTSOUNDBUFFER o = make(40, DSBCAPS_GETCURRENTPOSITION2, 11025, 8, 3307, 1200);
    DWORD t0 = timeGetTime();
    OK(41, IDirectSoundBuffer_Play(o, 0, 0, 0), "Play once");
    CHECK(41, status(o) == DSBSTATUS_PLAYING, "status playing, not looping");
    while ((status(o) & DSBSTATUS_PLAYING) && timeGetTime() - t0 < 2000)
        Sleep(5);
    DWORD t = timeGetTime() - t0;
    num("0.3 s one-shot ended in ms", (long)t);
    /* the speaker plays slower when QEMU drops ticks (see SNDTEST) */
    CHECK(42, t >= 280 && t < (spk ? 800u : 500u), "a one-shot buffer did not stop at its end");
    IDirectSoundBuffer_Release(o);
}

/* A timer callback that suspends the program's main thread and then calls
 * DirectSound, as the Miles Sound System of MechWarrior 2 does. The main
 * thread meanwhile calls WINMM all the time (timeGetTime ran WINMM's
 * pump, which mixed for DirectSound while holding its lock): mixing must
 * never be left half done by a thread the program suspended, or the
 * callback waits for the lock for ever and the main thread stays
 * suspended. */
static HANDLE sus_main;
static LPDIRECTSOUNDBUFFER sus_buf[8];
static volatile LONG sus_calls, sus_moves;
static DWORD sus_last;

static void CALLBACK sus_tick(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR a, DWORD_PTR b)
{
    DWORD play = 0, write = 0;
    SuspendThread(sus_main);
    if (IDirectSoundBuffer_GetCurrentPosition(sus_buf[0], &play, &write) == DS_OK && play != sus_last) {
        sus_last = play;
        sus_moves++;
    }
    ResumeThread(sus_main);
    sus_calls++;
}

/* eight re-pitched voices, so that the main thread is often inside the
 * mixing when the callback suspends it */
static void check_suspend(void)
{
    for (int i = 0; i < 8; i++) {
        sus_buf[i] = make(98, DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_CTRLFREQUENCY, 22050, 16, 22050, 300 + 70 * i);
        IDirectSoundBuffer_SetFrequency(sus_buf[i], 11025 + 1500 * i);
    }
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &sus_main, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    CHECK(98, sus_main != NULL, "a handle of the main thread");
    for (int i = 0; i < 8; i++)
        OK(98, IDirectSoundBuffer_Play(sus_buf[i], 0, 0, DSBPLAY_LOOPING), "Play");
    UINT id = timeSetEvent(5, 1, sus_tick, 0, TIME_PERIODIC);
    CHECK(98, id != 0, "timeSetEvent");
    DWORD t0 = timeGetTime(), calls = 0;
    while (timeGetTime() - t0 < 3000)
        calls++;
    timeKillEvent(id);
    for (int i = 0; i < 8; i++) {
        IDirectSoundBuffer_Stop(sus_buf[i]);
        IDirectSoundBuffer_Release(sus_buf[i]);
    }
    CloseHandle(sus_main);
    num("timer callbacks that suspended the main thread", sus_calls);
    num("play cursor moves seen by them", sus_moves);
    CHECK(98, calls > 0 && sus_calls >= 100, "the timer callbacks stopped");
    CHECK(98, sus_moves >= 20, "the buffer did not play under the callbacks");
}

/* 3D: a mono buffer with CTRL3D, the listener on the primary buffer */
static void check_3d(void)
{
    const DWORD size = 4410;
    LPDIRECTSOUNDBUFFER b = make(50, DSBCAPS_CTRL3D | DSBCAPS_CTRLVOLUME, 22050, 16, size, 440);
    LPDIRECTSOUND3DBUFFER b3 = NULL;
    LPDIRECTSOUND3DLISTENER l = NULL;
    OK(51, IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSound3DBuffer, (void **)&b3), "IDirectSound3DBuffer");
    OK(52, IDirectSound3DBuffer_SetPosition(b3, 3.0f, 0.0f, 4.0f, DS3D_IMMEDIATE), "3D SetPosition");
    D3DVECTOR v;
    OK(52, IDirectSound3DBuffer_GetPosition(b3, &v), "3D GetPosition");
    CHECK(52, v.x == 3.0f && v.z == 4.0f, "3D position is what we set");
    D3DVALUE mn = 0;
    IDirectSound3DBuffer_GetMinDistance(b3, &mn);
    CHECK(53, mn == DS3D_DEFAULTMINDISTANCE, "the default minimum distance");
    CHECK(54, IDirectSoundBuffer_QueryInterface(prim, &IID_IDirectSound3DListener, (void **)&l) == E_NOINTERFACE,
          "a listener from a primary buffer without CTRL3D");
    DSBUFFERDESC d;
    LPDIRECTSOUNDBUFFER p3 = NULL;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D;
    OK(55, IDirectSound_CreateSoundBuffer(ds, &d, &p3, NULL), "primary buffer with CTRL3D");
    CHECK(55, p3 == prim, "one primary buffer");
    OK(56, IDirectSoundBuffer_QueryInterface(p3, &IID_IDirectSound3DListener, (void **)&l), "the listener");
    OK(56, IDirectSound3DListener_SetRolloffFactor(l, 2.0f, DS3D_IMMEDIATE), "SetRolloffFactor");
    D3DVALUE r = 0;
    IDirectSound3DListener_GetRolloffFactor(l, &r);
    CHECK(56, r == 2.0f, "the rolloff factor is what we set");
    CHECK(57, IDirectSound3DListener_SetRolloffFactor(l, 11.0f, DS3D_IMMEDIATE) == DSERR_INVALIDPARAM,
          "rolloff above DS3D_MAXROLLOFFFACTOR");
    /* The device can still be playing earlier samples when Play returns.
     * Watch the secondary cursor move during this 100 ms one-shot. */
    DWORD play = 0, state = 0;
    OK(58, IDirectSoundBuffer_GetCurrentPosition(b, &play, NULL), "initial 3D play cursor");
    CHECK(58, play == 0, "a new 3D buffer starts at zero");
    OK(58, IDirectSoundBuffer_Play(b, 0, 0, 0), "Play of a 3D buffer");
    DWORD t0 = timeGetTime();
    do {
        OK(58, IDirectSoundBuffer_GetCurrentPosition(b, &play, NULL), "3D play cursor");
        OK(58, IDirectSoundBuffer_GetStatus(b, &state), "3D buffer status");
        CHECK(58, state == DSBSTATUS_PLAYING, "a 3D buffer plays once");
        if (play)
            break;
        Sleep(5);
    } while (timeGetTime() - t0 < 1000);
    num("3D play cursor in bytes", (long)play);
    CHECK(58, play && play < size && !(play & 1), "the 3D play cursor advances by whole samples");
    /* no property sets (an EAX program asks this and goes on without) */
    static const GUID eax20 = { 0x0306A6A8, 0xB224, 0x11D2, { 0x99, 0xE5, 0x00, 0x00, 0xE8, 0xD8, 0xC7, 0x22 } };
    LPKSPROPERTYSET ks = NULL;
    ULONG sup = 1;
    OK(45, IDirectSoundBuffer_QueryInterface(b, &IID_IKsPropertySet, (void **)&ks), "IKsPropertySet of a 3D buffer");
    CHECK(45, IKsPropertySet_QuerySupport(ks, &eax20, 1, &sup) == E_PROP_ID_UNSUPPORTED && sup == 0,
          "IKsPropertySet QuerySupport");
    CHECK(45, IKsPropertySet_Set(ks, &eax20, 1, NULL, 0, &sup, 4) == E_PROP_ID_UNSUPPORTED, "IKsPropertySet Set");
    IKsPropertySet_Release(ks);
    /* a 3D primary buffer (the listener's) has one too, as on Windows 98 */
    ks = NULL;
    OK(45, IDirectSoundBuffer_QueryInterface(prim, &IID_IKsPropertySet, (void **)&ks), "IKsPropertySet of the 3D primary buffer");
    if (ks)
        IKsPropertySet_Release(ks);
    /* no place for the object: DSOUND's class factory has an answer of its own */
    HRESULT (WINAPI *get_class)(REFCLSID, REFIID, void **) =
        (void *)GetProcAddress(GetModuleHandleA("DSOUND.DLL"), "DllGetClassObject");
    static const GUID iid_factory = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    IClassFactory *cf;
    CHECK(45, get_class(&CLSID_DirectSound, &iid_factory, NULL) == DSERR_INVALIDPARAM, "DllGetClassObject to NULL");
    OK(45, get_class(&CLSID_DirectSound, &iid_factory, (void **)&cf), "DllGetClassObject");
    CHECK(45, cf->lpVtbl->CreateInstance(cf, NULL, &IID_IDirectSound, NULL) == DSERR_INVALIDPARAM, "CreateInstance to NULL");
    cf->lpVtbl->Release(cf);
    OK(58, IDirectSoundBuffer_Stop(b), "Stop of the 3D buffer");
    CHECK(58, status(b) == 0, "3D buffer stopped");
    IDirectSound3DListener_Release(l);
    IDirectSound3DBuffer_Release(b3);
    IDirectSoundBuffer_Release(p3);
    CHECK(59, IDirectSoundBuffer_Release(b) == 0, "Release of the 3D buffer");
    /* DirectSound 1-7 takes a stereo 3D buffer (DirectSound 8 does not,
     * see below) */
    WAVEFORMATEX f;
    fmt(&f, 22050, 16, 2);
    d.dwFlags = DSBCAPS_CTRL3D;
    d.dwBufferBytes = 4096;
    d.lpwfxFormat = &f;
    b = NULL;
    OK(59, IDirectSound_CreateSoundBuffer(ds, &d, &b, NULL), "a stereo 3D buffer");
    if (b)
        IDirectSoundBuffer_Release(b);
}

static void check_release(void)
{
    IDirectSoundBuffer_Release(prim);
    CHECK(60, IDirectSound_Release(ds) == 0, "Release of the device");
    /* the card is WINMM's again */
    WAVEFORMATEX f;
    HWAVEOUT wo;
    fmt(&f, 22050, 16, 2);
    CHECK(61, waveOutOpen(&wo, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) == 0, "waveOutOpen after DirectSound");
    waveOutClose(wo);

    LPDIRECTSOUND8 d8 = NULL;
    LPDIRECTSOUND d1 = NULL;
    OK(62, DirectSoundCreate8(NULL, &d8, NULL), "DirectSoundCreate8");
    OK(62, IDirectSound8_QueryInterface(d8, &IID_IDirectSound, (void **)&d1), "IDirectSound from IDirectSound8");
    DWORD cert = 0;
    OK(63, IDirectSound8_VerifyCertification(d8, &cert), "VerifyCertification");
    /* DirectSound 8 wants a 3D buffer mono */
    OK(63, IDirectSound8_SetCooperativeLevel(d8, NULL, DSSCL_PRIORITY), "SetCooperativeLevel of DirectSound8");
    WAVEFORMATEX sf;
    DSBUFFERDESC sd;
    LPDIRECTSOUNDBUFFER sb = NULL;
    fmt(&sf, 22050, 16, 2);
    memset(&sd, 0, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DSBCAPS_CTRL3D;
    sd.dwBufferBytes = 4096;
    sd.lpwfxFormat = &sf;
    CHECK(63, IDirectSound8_CreateSoundBuffer(d8, &sd, &sb, NULL) == DSERR_INVALIDPARAM, "a stereo 3D buffer of DirectSound8");
    IDirectSound_Release(d1);
    CHECK(64, IDirectSound8_Release(d8) == 0, "Release of DirectSound8");
    /* one more device while another process may have the card: an
     * uninitialized object reports so */
    LPDIRECTSOUND u = NULL;
    CHECK(65, DirectSoundCreate((LPCGUID)&IID_IDirectSound, &u, NULL) == DSERR_NODRIVER, "a GUID that is no device");
}

/* DirectSound 8 effects on a buffer: SetFX with the nine standard ones,
 * their interfaces, a change of parameters, and playing through them */
static const GUID *const fx_class[9] = {
    &GUID_DSFX_STANDARD_GARGLE, &GUID_DSFX_STANDARD_CHORUS, &GUID_DSFX_STANDARD_FLANGER,
    &GUID_DSFX_STANDARD_ECHO, &GUID_DSFX_STANDARD_DISTORTION, &GUID_DSFX_STANDARD_COMPRESSOR,
    &GUID_DSFX_STANDARD_PARAMEQ, &GUID_DSFX_STANDARD_I3DL2REVERB, &GUID_DSFX_WAVES_REVERB,
};
static const GUID *const fx_iid[9] = {
    &IID_IDirectSoundFXGargle, &IID_IDirectSoundFXChorus, &IID_IDirectSoundFXFlanger,
    &IID_IDirectSoundFXEcho, &IID_IDirectSoundFXDistortion, &IID_IDirectSoundFXCompressor,
    &IID_IDirectSoundFXParamEq, &IID_IDirectSoundFXI3DL2Reverb, &IID_IDirectSoundFXWavesReverb,
};
static const char *const fx_name[9] = {
    "effect gargle, ms per s", "effect chorus, ms per s", "effect flanger, ms per s", "effect echo, ms per s",
    "effect distortion, ms per s", "effect compressor, ms per s", "effect parametric EQ, ms per s",
    "effect I3DL2 reverb, ms per s", "effect Waves reverb, ms per s",
};

static const GUID iid_unknown = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static void check_effects(void)
{
    LPDIRECTSOUND8 d8;
    OK(75, DirectSoundCreate8(NULL, &d8, NULL), "DirectSoundCreate8 for effects");
    OK(76, IDirectSound8_SetCooperativeLevel(d8, NULL, DSSCL_PRIORITY), "SetCooperativeLevel for effects");
    WAVEFORMATEX f;
    fmt(&f, 22050, 16, 2);
    DSBUFFERDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_CTRLFX | DSBCAPS_GLOBALFOCUS;
    d.dwBufferBytes = f.nAvgBytesPerSec / 10;
    d.lpwfxFormat = &f;
    LPDIRECTSOUNDBUFFER b;
    CHECK(77, IDirectSound8_CreateSoundBuffer(d8, &d, &b, NULL) == DSERR_BUFFERTOOSMALL, "an effects buffer under 150 ms");
    d.dwBufferBytes = f.nAvgBytesPerSec / 2;
    OK(78, IDirectSound8_CreateSoundBuffer(d8, &d, &b, NULL), "CreateSoundBuffer with DSBCAPS_CTRLFX");
    LPDIRECTSOUNDBUFFER8 b8;
    OK(79, IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSoundBuffer8, (void **)&b8), "IDirectSoundBuffer8");
    DSEFFECTDESC e[9];
    DWORD res[9];
    memset(e, 0, sizeof e);
    for (int i = 0; i < 9; i++) {
        e[i].dwSize = sizeof e[i];
        e[i].guidDSFXClass = *fx_class[i];
        res[i] = 0xDEAD;
    }
    OK(80, IDirectSoundBuffer8_SetFX(b8, 9, e, res), "SetFX with the nine standard effects");
    for (int i = 0; i < 9; i++) {
        CHECK(81, res[i] == DSFXR_LOCSOFTWARE, "an effect not in software");
        IUnknown *u;
        OK(82, IDirectSoundBuffer8_GetObjectInPath(b8, fx_class[i], 0, fx_iid[i], (void **)&u), "GetObjectInPath");
        u->lpVtbl->Release(u);
    }
    IDirectSoundFXEcho *echo;
    OK(83, IDirectSoundBuffer8_GetObjectInPath(b8, &GUID_All_Objects, 3, &IID_IDirectSoundFXEcho, (void **)&echo),
       "the fourth effect's IDirectSoundFXEcho");
    DSFXEcho ep;
    OK(84, IDirectSoundFXEcho_GetAllParameters(echo, &ep), "echo GetAllParameters");
    ep.fLeftDelay = 120;
    ep.fRightDelay = 180;
    OK(85, IDirectSoundFXEcho_SetAllParameters(echo, &ep), "echo SetAllParameters");
    ep.fFeedback = 101;
    CHECK(86, IDirectSoundFXEcho_SetAllParameters(echo, &ep) == E_INVALIDARG, "echo feedback above 100");
    IDirectSoundFXEcho_Release(echo);
    void *p1, *p2;
    DWORD n1, n2;
    OK(87, IDirectSoundBuffer8_Lock(b8, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER), "Lock");
    unsigned ph = 0;
    short *s = p1;
    for (DWORD i = 0; i < n1 / 4; i++) {
        ph += 660u * 65536u / 22050u;
        s[2 * i] = s[2 * i + 1] = (short)(sine(ph) / 2);
    }
    CHECK(88, IDirectSoundBuffer8_SetFX(b8, 0, NULL, NULL) == DSERR_INVALIDCALL, "SetFX on a locked buffer");
    OK(89, IDirectSoundBuffer8_Unlock(b8, p1, n1, p2, n2), "Unlock");
    OK(90, IDirectSoundBuffer8_Play(b8, 0, 0, DSBPLAY_LOOPING), "Play through the effects");
    Sleep(300);
    DWORD st;
    OK(91, IDirectSoundBuffer8_GetStatus(b8, &st), "GetStatus");
    CHECK(92, st & DSBSTATUS_PLAYING, "the buffer with effects stopped");
    OK(93, IDirectSoundBuffer8_Stop(b8), "Stop");
    OK(94, IDirectSoundBuffer8_SetFX(b8, 0, NULL, NULL), "SetFX: no effects");
    IUnknown *u;
    CHECK(95, IDirectSoundBuffer8_GetObjectInPath(b8, &GUID_All_Objects, 0, &iid_unknown, (void **)&u) ==
              DSERR_OBJECTNOTFOUND, "an effect left after SetFX(0)");
    IDirectSoundBuffer8_Release(b8);
    CHECK(96, IDirectSoundBuffer_Release(b) == 0, "Release of the effects buffer");
    CHECK(97, IDirectSound8_Release(d8) == 0, "Release of DirectSound8 (effects)");
    say("DSTEST: effects checked\r\n");
}

/* each effect's own measure (W98RW_FxBench of DSDMO.DLL): 22050 Hz
 * stereo, its default parameters; the sound must change */
static void check_fx_bench(void)
{
    typedef DWORD (WINAPI *fxb_fn)(DWORD, DWORD, DWORD, DWORD, LPDWORD);
    HMODULE m = LoadLibraryA("DSDMO.DLL");
    fxb_fn fb = m ? (fxb_fn)GetProcAddress(m, "W98RW_FxBench") : NULL;
    CHECK(72, fb != NULL, "W98RW_FxBench in DSDMO.DLL");
    for (DWORD k = 0; k < 9; k++) {
        DWORD changed = 0, us = fb(k, 22050, 2, 250, &changed);
        CHECK(73, us != 0xFFFFFFFFu, "W98RW_FxBench");
        num(fx_name[k], (long)(us * 4 / 1000));
        CHECK(74, changed, "an effect left the sound as it was");
    }
}

/* The mixer's own measure (W98RW_DsMixBench): 16 and 32 buffers mixed
 * at 22050 and 44100 Hz, with the kernels this CPU uses; with MMX also
 * the integer ones, which must make the same sound. The time is per
 * second of sound, so 100 ms is 10 % of the CPU. */
static void check_mixer(void)
{
    typedef DWORD (WINAPI *bench_fn)(DWORD, DWORD, DWORD, DWORD, LPDWORD);
    bench_fn bench = (bench_fn)GetProcAddress(GetModuleHandleA("DSOUND.DLL"), "W98RW_DsMixBench");
    CHECK(70, bench != NULL, "W98RW_DsMixBench");
    static const DWORD voices[2] = { 16, 32 }, rates[2] = { 22050, 44100 };
    for (int i = 0; i < 4; i++) {
        DWORD v = voices[i / 2], r = rates[i % 2], s3 = 0, s2 = 0;
        DWORD us = bench(v, r, 250, 0, NULL);
        DWORD mmx = bench(v, r, 250, 3, &s3);
        num(v == 16 ? (r == 22050 ? "mixer, 16 voices at 22050 Hz, ms per s" : "mixer, 16 voices at 44100 Hz, ms per s")
                    : (r == 22050 ? "mixer, 32 voices at 22050 Hz, ms per s" : "mixer, 32 voices at 44100 Hz, ms per s"),
            (long)(us * 4 / 1000));
        if (mmx != 0xFFFFFFFFu) {
            DWORD in = bench(v, r, 250, 2, &s2);
            num("  the same with the integer kernels", (long)(in * 4 / 1000));
            CHECK(71, s2 == s3, "the MMX mixer makes other sound than the integer one");
        }
    }
    say("DSTEST: mixer kernels checked\r\n");
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'h')
            require_hal = 1;
    check_devices();
    if (devices < 2 || waveOutGetNumDevs() == 0) {
        CHECK(2, !require_hal, "no sound card for the DirectSound VxD test");
        say("DSTEST: no sound card, DirectSound checks skipped\r\n");
    } else {
        check_create();
        check_loop();
        check_silence();
        check_stream();
        check_oneshot();
        check_suspend();
        check_3d();
        check_release();
        check_effects();
    }
    check_mixer();
    check_fx_bench();
    char e[16];
    DWORD n = GetEnvironmentVariableA("W98RW_DSCPU", e, sizeof e);
    if (n && n < sizeof e) {
        say("DSTEST: mixer forced by W98RW_DSCPU=");
        say(e);
        say(": PASS\r\n");
    }
    say("DSTEST: PASS\r\n");
    ExitProcess(0);
}
