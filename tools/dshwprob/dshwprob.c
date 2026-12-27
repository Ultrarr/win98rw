/* DSHWPROB.EXE - a sound driver's own mixing (hardware) buffers in
 * DirectSound, on Windows 98 and win98rw (docs/testing/sound.md): what
 * GetCaps says, which buffers the driver gets, when each is heard, and
 * what Stop, SetCurrentPosition, SetFrequency, Lock and the notifications
 * do with them. Without such a driver it says so and goes on in software.
 * The log is C:\DSHWPROB.LOG and the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>
#include <dsound.h>
#include "../../tests/lib/probe.h"
#include "../../tests/lib/tone.h"

int _fltused;
static LPDIRECTSOUND ds;
static HWND win;
#define SAY(...) do { char s_[400]; wsprintfA(s_, __VA_ARGS__); note(s_); } while (0)

static DWORD us(void)
{
    static LARGE_INTEGER f, t0;
    LARGE_INTEGER t;
    if (!f.QuadPart) {
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
    }
    QueryPerformanceCounter(&t);
    return (DWORD)((t.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart);
}

static HRESULT make(LPDIRECTSOUNDBUFFER *b, DWORD flags, DWORD rate, int bits, int ch, DWORD bytes, unsigned hz)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    void *p, *p2;
    DWORD n = 0, n2 = 0;
    unsigned ph = 0;
    fmt(&f, rate, bits, ch);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = flags;
    d.dwBufferBytes = bytes;
    d.lpwfxFormat = &f;
    *b = NULL;
    HRESULT r = IDirectSound_CreateSoundBuffer(ds, &d, b, NULL);
    if (r || !hz)
        return r;
    r = IDirectSoundBuffer_Lock(*b, 0, 0, &p, &n, &p2, &n2, DSBLOCK_ENTIREBUFFER);
    if (r)
        SAY("  Lock %lx", r);
    else {
        tone(p, n / f.nBlockAlign, rate, hz, bits, ch, &ph);
        IDirectSoundBuffer_Unlock(*b, p, n, p2, n2);
    }
    return DS_OK;
}

static void caps(const char *when)
{
    DSCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c;
    HRESULT r = IDirectSound_GetCaps(ds, &c);
    SAY("%s: GetCaps %lx, flags %lx, rates %lu to %lu, primaries %lu", when, r, c.dwFlags, c.dwMinSecondarySampleRate,
        c.dwMaxSecondarySampleRate, c.dwPrimaryBuffers);
    SAY("  mixing all/static/streaming: most %lu/%lu/%lu, free %lu/%lu/%lu", c.dwMaxHwMixingAllBuffers,
        c.dwMaxHwMixingStaticBuffers, c.dwMaxHwMixingStreamingBuffers, c.dwFreeHwMixingAllBuffers,
        c.dwFreeHwMixingStaticBuffers, c.dwFreeHwMixingStreamingBuffers);
    SAY("  3D: most %lu/%lu/%lu, free %lu/%lu/%lu; memory %lu, free %lu, in one piece %lu; transfer %lu, CPU %lu",
        c.dwMaxHw3DAllBuffers, c.dwMaxHw3DStaticBuffers, c.dwMaxHw3DStreamingBuffers, c.dwFreeHw3DAllBuffers,
        c.dwFreeHw3DStaticBuffers, c.dwFreeHw3DStreamingBuffers, c.dwTotalHwMemBytes, c.dwFreeHwMemBytes,
        c.dwMaxContigFreeHwMemBytes, c.dwUnlockTransferRateHwBuffers, c.dwPlayCpuOverheadSwBuffers);
}

static DWORD left(void)
{
    DSCAPS c;
    c.dwSize = sizeof c;
    return IDirectSound_GetCaps(ds, &c) ? 0 : c.dwFreeHwMixingAllBuffers;
}

/* where a buffer is: H, S or -; its size */
static char where(LPDIRECTSOUNDBUFFER b, DWORD *size, DWORD *flags)
{
    DSBCAPS c;
    c.dwSize = sizeof c;
    c.dwFlags = c.dwBufferBytes = 0;
    IDirectSoundBuffer_GetCaps(b, &c);
    if (size)
        *size = c.dwBufferBytes;
    if (flags)
        *flags = c.dwFlags;
    return c.dwFlags & DSBCAPS_LOCHARDWARE ? c.dwFlags & DSBCAPS_LOCSOFTWARE ? '2' : 'H' : c.dwFlags & DSBCAPS_LOCSOFTWARE ? 'S' : '-';
}

static void flags_step(const char *name, DWORD flags, DWORD rate, int bits, int ch, DWORD bytes)
{
    LPDIRECTSOUNDBUFFER b;
    DWORD size = 0, fl = 0, was = left(), t = us();
    HRESULT r = make(&b, flags, rate, bits, ch, bytes, 0);
    t = us() - t;
    if (r) {
        SAY("%s, %lu/%d/%d, %lu bytes: %lx", name, rate, bits, ch, bytes, r);
        return;
    }
    char c = where(b, &size, &fl);
    SAY("%s, %lu/%d/%d, %lu bytes: %c, flags %lx, %lu bytes, free %lu to %lu, %lu us", name, rate, bits, ch, bytes, c, fl,
        size, was, left(), t);
    IDirectSoundBuffer_Release(b);
}

static void which(void)
{
#define F(x, ...) flags_step(#x, x, __VA_ARGS__)
    F(0, 22050, 16, 1, 8820);
    F(DSBCAPS_STATIC, 22050, 16, 1, 8820);
    F(DSBCAPS_LOCHARDWARE, 22050, 16, 1, 8820);
    F(DSBCAPS_LOCSOFTWARE, 22050, 16, 1, 8820);
    F(DSBCAPS_LOCHARDWARE | DSBCAPS_LOCSOFTWARE, 22050, 16, 1, 8820);
    F(DSBCAPS_LOCDEFER, 22050, 16, 1, 8820);
    F(DSBCAPS_GETCURRENTPOSITION2, 22050, 16, 1, 8820);
    F(DSBCAPS_GLOBALFOCUS, 22050, 16, 1, 8820);
    F(DSBCAPS_STICKYFOCUS, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLVOLUME, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLPAN, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLFREQUENCY, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLDEFAULT, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLPOSITIONNOTIFY, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_LOCHARDWARE, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRL3D, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRL3D | DSBCAPS_LOCHARDWARE, 22050, 16, 1, 8820);
    F(DSBCAPS_CTRL3D | DSBCAPS_STATIC, 22050, 16, 1, 8820);
    F(0, 11025, 8, 1, 3307);
    F(0, 22050, 8, 2, 8820);
    F(0, 22050, 16, 2, 8820);
    F(0, 44100, 16, 2, 176400);
    F(0, 48000, 16, 2, 192000);
    F(0, 100000, 16, 2, 40000);
    F(0, 4000, 8, 1, 4000);
    F(0, 1000, 8, 1, 4000);
    F(0, 100, 8, 1, 4000);
    F(0, 22050, 16, 1, 4);
    F(0, 22050, 16, 1, 16);
    F(0, 22050, 16, 1, 64);
    F(0, 22050, 16, 1, 256);
    F(0, 22050, 16, 1, 1002);
    F(0, 22050, 16, 1, 1000000);
    F(0, 22050, 16, 1, 4000000);
    F(DSBCAPS_LOCHARDWARE, 22050, 16, 1, 4);
}

#define MOST 72
static LPDIRECTSOUNDBUFFER many[MOST];
static void drop(void)
{
    for (int i = 0; i < MOST; i++)
        if (many[i]) {
            IDirectSoundBuffer_Release(many[i]);
            many[i] = NULL;
        }
}

static void fill(const char *name, DWORD flags, int dup)
{
    char s[MOST + 1];
    HRESULT r = 0;
    int i;
    for (i = 0; i < MOST && !r; i++) {
        r = i && dup ? IDirectSound_DuplicateSoundBuffer(ds, many[0], &many[i]) : make(&many[i], flags, 22050, 16, 1, 8820, 0);
        s[i] = r ? 'x' : where(many[i], NULL, NULL);
        if (r)
            many[i] = NULL;
    }
    s[i] = 0;
    SAY("%s, one after another: %s, the last %lx, free %lu", name, s, r, left());
    if (i > 4 && many[2]) {             /* one goes: who gets its place */
        IDirectSoundBuffer_Release(many[2]);
        many[2] = NULL;
        LPDIRECTSOUNDBUFFER b;
        r = make(&b, flags, 22050, 16, 1, 8820, 0);
        SAY("  after a Release: %lx, %c, free %lu", r, r ? '-' : where(b, NULL, NULL), left());
        if (!r)
            IDirectSoundBuffer_Release(b);
    }
    drop();
}

/* the cursors right after Play, and the end of a sound */
static void shot(const char *name, DWORD flags, DWORD rate, int bits, DWORD ms, int say)
{
    LPDIRECTSOUNDBUFFER b;
    DWORD p, w, s = 0, last = 0, t0, t = 0, first = 0, wmin = ~0u, wmax = 0, back = 0, n = 0, at[12], pos[12];
    DWORD fr = (DWORD)bits / 8, size = rate * ms / 1000 * fr;
    HRESULT r = make(&b, flags | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS, rate, bits, 1, size, 500);
    if (r) {
        SAY("%s: %lx", name, r);
        return;
    }
    char c = where(b, NULL, NULL);
    t0 = us();
    r = IDirectSoundBuffer_Play(b, 0, 0, 0);
    DWORD call = us() - t0;
    for (;;) {
        IDirectSoundBuffer_GetStatus(b, &s);
        t = us() - t0;
        if (!(s & DSBSTATUS_PLAYING) || t > 3000000)
            break;
        IDirectSoundBuffer_GetCurrentPosition(b, &p, &w);
        DWORD lead = (w + size - p) % size;
        if (lead < wmin) wmin = lead;
        if (lead > wmax) wmax = lead;
        if (p < last)
            back++;
        if (p != last && !first)
            first = t;
        if (p != last && n < 12) {
            at[n] = t / 1000;
            pos[n++] = p * 1000 / (rate * fr);
        }
        last = p;
        Sleep(1);
    }
    IDirectSoundBuffer_GetCurrentPosition(b, &p, &w);
    SAY("%s, %lu Hz %d bits, %lu ms, %c: Play took %lu us, first move %lu us, end %lu us, last cursor %lu of %lu, back %lu, "
        "write ahead %lu to %lu bytes, at the end %lu/%lu, status %lx",
        name, rate, bits, ms, c, call, first, t, last, size, back, wmin, wmax, p, w, s);
    if (say) {
        char l[300];
        int k = wsprintfA(l, "  ms:cursor");
        for (DWORD i = 0; i < n; i++)
            k += wsprintfA(l + k, " %lu:%lu", at[i], pos[i]);
        note(l);
    }
    IDirectSoundBuffer_Release(b);
}

#define R(call) SAY("  " #call " = %lx", (HRESULT)(call))
static void cur(LPDIRECTSOUNDBUFFER b, const char *what)
{
    DWORD p = 0, w = 0, s = 0;
    HRESULT r = IDirectSoundBuffer_GetCurrentPosition(b, &p, &w);
    IDirectSoundBuffer_GetStatus(b, &s);
    SAY("  %s: %lx, play %lu, write %lu, status %lx", what, r, p, w, s);
}

static void moves(DWORD loc)
{
    LPDIRECTSOUNDBUFFER b, d = NULL;
    HRESULT r = make(&b, loc | DSBCAPS_CTRLDEFAULT | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS, 22050, 16, 1, 44100, 700);
    SAY("a loop of 1 s, flags %lx: %lx, %c", loc, r, r ? '-' : where(b, NULL, NULL));
    if (r)
        return;
    cur(b, "new");
    R(IDirectSoundBuffer_SetCurrentPosition(b, 4410));
    cur(b, "set to 4410");
    R(IDirectSoundBuffer_SetCurrentPosition(b, 4411));
    cur(b, "set to 4411");
    R(IDirectSoundBuffer_SetCurrentPosition(b, 44100));
    R(IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING));
    cur(b, "at once");
    Sleep(200);
    cur(b, "200 ms on");
    R(IDirectSoundBuffer_SetCurrentPosition(b, 22050));
    cur(b, "set to 22050");
    Sleep(100);
    cur(b, "100 ms on");
    R(IDirectSoundBuffer_Stop(b));
    cur(b, "stopped");
    Sleep(100);
    cur(b, "100 ms on");
    R(IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING));
    cur(b, "at once");
    Sleep(100);
    cur(b, "100 ms on");
    R(IDirectSoundBuffer_SetFrequency(b, 44100));
    cur(b, "44100 Hz");
    Sleep(100);
    cur(b, "100 ms on");
    R(IDirectSoundBuffer_SetFrequency(b, 100000));
    R(IDirectSoundBuffer_SetFrequency(b, 100));
    cur(b, "100 Hz");
    Sleep(100);
    cur(b, "100 ms on");
    R(IDirectSoundBuffer_SetFrequency(b, 0));
    R(IDirectSoundBuffer_SetVolume(b, -1000));
    R(IDirectSoundBuffer_SetPan(b, 10000));
    /* looping off while it plays: it ends at the end of the data */
    DWORD t = us(), s = 1;
    R(IDirectSoundBuffer_Play(b, 0, 0, 0));
    cur(b, "Play without the loop");
    while (us() - t < 2500000 && !IDirectSoundBuffer_GetStatus(b, &s) && (s & 1))
        Sleep(1);
    SAY("  ended after %lu us", us() - t);
    cur(b, "ended");
    R(IDirectSoundBuffer_SetPan(b, 0));
    /* two duplicates of it, apart */
    R(IDirectSound_DuplicateSoundBuffer(ds, b, &d));
    if (d) {
        LONG v = 1, pan = 1;
        IDirectSoundBuffer_GetVolume(d, &v);
        IDirectSoundBuffer_GetPan(d, &pan);
        SAY("  the duplicate: %c, volume %ld, pan %ld", where(d, NULL, NULL), v, pan);
        R(IDirectSoundBuffer_Play(d, 0, 0, 0));
        Sleep(100);
        cur(b, "the first");
        cur(d, "the duplicate 100 ms on");
        /* written through the duplicate: the first has it */
        void *p;
        DWORD n;
        R(IDirectSoundBuffer_Lock(d, 40000, 4, &p, &n, NULL, NULL, 0));
        *(DWORD *)p = 0x12345678;
        IDirectSoundBuffer_Unlock(d, p, n, NULL, 0);
        R(IDirectSoundBuffer_Lock(b, 40000, 4, &p, &n, NULL, NULL, 0));
        SAY("  read back through the first: %lx", *(DWORD *)p);
        IDirectSoundBuffer_Unlock(b, p, n, NULL, 0);
        IDirectSoundBuffer_Release(b);
        cur(d, "the first released");
        IDirectSoundBuffer_Release(d);
    } else {
        IDirectSoundBuffer_Release(b);
    }
}

static void notes(DWORD loc)
{
    LPDIRECTSOUNDBUFFER b;
    LPDIRECTSOUNDNOTIFY nt = NULL;
    HRESULT r = make(&b, loc | DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS, 22050, 16, 1, 22050, 900);
    SAY("notifications, flags %lx: %lx, %c", loc, r, r ? '-' : where(b, NULL, NULL));
    if (r)
        return;
    DSBPOSITIONNOTIFY n[4];
    static const DWORD off[4] = { 0, 11024, 22048, DSBPN_OFFSETSTOP };
    for (int i = 0; i < 4; i++) {
        n[i].dwOffset = off[i];
        n[i].hEventNotify = CreateEventA(NULL, FALSE, FALSE, NULL);
    }
    r = IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSoundNotify, (void **)&nt);
    SAY("  IDirectSoundNotify %lx", r);
    if (!r) {
        SAY("  SetNotificationPositions %lx, now %c", IDirectSoundNotify_SetNotificationPositions(nt, 4, n), where(b, NULL, NULL));
        IDirectSoundNotify_Release(nt);
    }
    HANDLE h[4] = { n[0].hEventNotify, n[1].hEventNotify, n[2].hEventNotify, n[3].hEventNotify };
    DWORD t0 = us();
    IDirectSoundBuffer_Play(b, 0, 0, 0);
    for (int i = 0; i < 8; i++) {
        DWORD k = WaitForMultipleObjects(4, h, FALSE, 1000);
        if (k >= 4)
            break;
        SAY("  %ld after %lu us", (LONG)off[k], us() - t0);
    }
    IDirectSoundBuffer_Release(b);
}

/* 40 sounds at once, and how long the calls take */
static void crowd(DWORD flags)
{
    char s[41];
    DWORD t, c, on = 0;
    for (int i = 0; i < 40; i++) {
        if (make(&many[i], flags | DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLVOLUME, 11025, 8, 1, 3307, 300 + 50 * i))
            many[i] = NULL;
        s[i] = many[i] ? where(many[i], NULL, NULL) : 'x';
        if (many[i])
            IDirectSoundBuffer_SetVolume(many[i], -2500);
    }
    s[40] = 0;
    t = us();
    for (int i = 0; i < 40; i++)
        if (many[i])
            IDirectSoundBuffer_Play(many[i], 0, 0, DSBPLAY_LOOPING);
    t = us() - t;
    Sleep(50);
    for (int i = 0; i < 40; i++)
        if (many[i] && !IDirectSoundBuffer_GetStatus(many[i], &c) && (c & 1))
            on++;
    c = us();
    for (int i = 0; i < 40; i++)
        if (many[i]) {
            DWORD p;
            IDirectSoundBuffer_GetCurrentPosition(many[i], &p, NULL);
        }
    c = us() - c;
    SAY("40 loops, flags %lx: %s, %lu play; 40 Play %lu us, 40 GetCurrentPosition %lu us", flags, s, on, t, c);
    drop();
}

/* how much of the CPU the sounds take: a counting loop against none */
static DWORD count_ms(DWORD ms)
{
    volatile DWORD n = 0;
    DWORD t = us();
    while (us() - t < ms * 1000)
        for (int i = 0; i < 200; i++)
            n++;
    return n / 200;
}
static void cost(DWORD flags, int k)
{
    DWORD a = count_ms(1000);
    for (int i = 0; i < k; i++) {
        if (make(&many[i], flags | DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLVOLUME, 22050, 16, 1, 22050, 300 + 50 * i))
            many[i] = NULL;
        else {
            IDirectSoundBuffer_SetVolume(many[i], -2500);
            IDirectSoundBuffer_Play(many[i], 0, 0, DSBPLAY_LOOPING);
        }
    }
    DWORD b = count_ms(1000);
    SAY("%d loops, flags %lx, %c: %lu of 1000 of the CPU left", k, flags, many[0] ? where(many[0], NULL, NULL) : 'x', (DWORD)MulDiv(b, 1000, a));
    drop();
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    log_open("DSHWPROB", CREATE_ALWAYS);
    timeBeginPeriod(1);
    win = CreateWindowExA(0, "STATIC", "DSHWPROB", WS_OVERLAPPED | WS_VISIBLE, 10, 10, 200, 60, NULL, NULL, NULL, NULL);
    SetForegroundWindow(win);
    pump();
    HRESULT r = DirectSoundCreate(NULL, &ds, NULL);
    SAY("DirectSoundCreate %lx", r);
    if (!r) {
        caps("before a level");
        SAY("SetCooperativeLevel %lx", IDirectSound_SetCooperativeLevel(ds, win, DSSCL_PRIORITY));
        LPDIRECTSOUNDBUFFER pr = NULL;
        DSBUFFERDESC d;
        WAVEFORMATEX f;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DSBCAPS_PRIMARYBUFFER;
        fmt(&f, 22050, 16, 2);
        SAY("primary %lx", IDirectSound_CreateSoundBuffer(ds, &d, &pr, NULL));
        if (pr)
            SAY("SetFormat %lx", IDirectSoundBuffer_SetFormat(pr, &f));
        caps("priority level");
        which();
        fill("no flags", 0, 0);
        fill("LOCHARDWARE", DSBCAPS_LOCHARDWARE, 0);
        fill("STATIC", DSBCAPS_STATIC, 0);
        fill("duplicates", 0, 1);
        for (int i = 0; i < 3; i++)
            shot("no flags", 0, 11025, 8, 300, !i);
        shot("no flags", 0, 22050, 16, 300, 1);
        shot("no flags", 0, 22050, 16, 20, 1);
        shot("no flags", 0, 22050, 16, 1000, 0);
        shot("LOCSOFTWARE", DSBCAPS_LOCSOFTWARE, 11025, 8, 300, 1);
        shot("LOCSOFTWARE", DSBCAPS_LOCSOFTWARE, 22050, 16, 20, 1);
        moves(0);
        moves(DSBCAPS_LOCSOFTWARE);
        notes(0);
        notes(DSBCAPS_LOCSOFTWARE);
        crowd(0);
        crowd(DSBCAPS_LOCSOFTWARE);
        cost(0, 0);
        cost(0, 8);
        cost(DSBCAPS_LOCSOFTWARE, 8);
        cost(0, 32);
        cost(DSBCAPS_LOCSOFTWARE, 32);
        caps("at the end");
        IDirectSound_Release(ds);
    }
    note("DSHWPROB: END");
    ExitProcess(0);
}
