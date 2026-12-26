/* DSCOST.EXE - what DirectSound and DirectMusic cost a game, on Windows 98
 * and win98rw (docs/testing/sound.md, "The cost of DirectSound calls
 * against Windows 98 SE").
 *
 * /C times the calls games make in their loops: Lock and Unlock, Play,
 * Stop, GetCurrentPosition, GetStatus, volume, pan and frequency, the 3D
 * settings, making and duplicating buffers; once with nothing else to
 * hear and once with eight looping buffers.
 * /V counts what is left of the processor while 0 to 32 buffers play, by
 * format, against DirectSound closed.
 * /M does so while the software synthesizer of DirectMusic plays 0 to 32
 * notes of program 80. For the same instrument on both systems put Windows'
 * GM.DLS on the disk as C:\DSCOST.DLS; without it the notes play an
 * instrument made here, which Windows 98's DirectMusic refuses.
 * Without a switch it does all three.
 *
 * The clock is QueryPerformanceCounter: under QEMU's -icount the numbers
 * are instructions and repeat. The log is C:\DSCOST.LOG and the emulator's
 * debug console; the last line is "DSCOST: done".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>
#include <dsound.h>
#include <dmusici.h>
#include "../../tests/lib/probe.h"
#include "../../tests/lib/tone.h"
#include "../../tests/lib/dmusic.h"

int _fltused;
#define RATE 22050
#define CALL_MS 60                      /* each call is repeated for this long */
#define SPIN_MS 2000                    /* one measure of the processor left */
#define MAXV 32

#define SAY(...) do { char s_[400]; wsprintfA(s_, __VA_ARGS__); note(s_); } while (0)

static HWND win;
static LPDIRECTSOUND ds;
static LPDIRECTSOUNDBUFFER prim;
static LARGE_INTEGER hz;

static LONGLONG now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

static void rest(DWORD ms)
{
    DWORD t = GetTickCount();
    while (GetTickCount() - t < ms) {
        pump();
        Sleep(10);
    }
}

/* ------------------------------------------------------- the buffers */

static LPDIRECTSOUNDBUFFER sound(DWORD flags, unsigned rate, int bits, int ch, unsigned ms)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    LPDIRECTSOUNDBUFFER b = NULL;
    fmt(&f, rate, bits, ch);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = flags | DSBCAPS_GLOBALFOCUS | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_LOCSOFTWARE;
    d.dwBufferBytes = f.nAvgBytesPerSec * ms / 1000 / f.nBlockAlign * f.nBlockAlign;
    d.lpwfxFormat = &f;
    HRESULT r = IDirectSound_CreateSoundBuffer(ds, &d, &b, NULL);
    if (r) {
        SAY("CreateSoundBuffer: %lx", r);
        return NULL;
    }
    void *p, *p2;
    DWORD n, n2;
    unsigned ph = 0;
    if (IDirectSoundBuffer_Lock(b, 0, 0, &p, &n, &p2, &n2, DSBLOCK_ENTIREBUFFER) == DS_OK) {
        tone(p, n / f.nBlockAlign, rate, 440, bits, ch, &ph);
        IDirectSoundBuffer_Unlock(b, p, n, p2, n2);
    }
    return b;
}

static int open_ds(unsigned rate)
{
    DSBUFFERDESC d;
    WAVEFORMATEX f;
    HRESULT r = DirectSoundCreate(NULL, &ds, NULL);
    if (r) {
        SAY("DirectSoundCreate: %lx", r);
        return 0;
    }
    IDirectSound_SetCooperativeLevel(ds, win, DSSCL_PRIORITY);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D;
    IDirectSound_CreateSoundBuffer(ds, &d, &prim, NULL);
    fmt(&f, rate, 16, 2);
    IDirectSoundBuffer_SetFormat(prim, &f);
    IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING);
    return 1;
}

static void close_ds(void)
{
    IDirectSoundBuffer_Release(prim);
    IDirectSound_Release(ds);
}

/* ------------------------------------------------------------ /C: calls */

static LPDIRECTSOUNDBUFFER b;           /* the one the calls go to */
static LPDIRECTSOUND3DBUFFER b3;
static LPDIRECTSOUND3DLISTENER li;
static unsigned turn;                   /* counts the calls: other values each time */

static void c_none(void) { }
static void c_lock(DWORD off, DWORD bytes)
{
    void *p, *p2;
    DWORD n, n2;
    if (IDirectSoundBuffer_Lock(b, off, bytes, &p, &n, &p2, &n2, 0) == DS_OK)
        IDirectSoundBuffer_Unlock(b, p, n, p2, n2);
}
static void c_lock1(void) { c_lock(turn % 8 * 2048, 2048); }
static void c_lock2(void) { c_lock(43000, 4096); }     /* over the buffer's end */
static void c_pos(void) { DWORD p, w; IDirectSoundBuffer_GetCurrentPosition(b, &p, &w); }
static void c_status(void) { DWORD s; IDirectSoundBuffer_GetStatus(b, &s); }
static void c_vol(void) { IDirectSoundBuffer_SetVolume(b, -(LONG)(turn % 1000)); }
static void c_samevol(void) { IDirectSoundBuffer_SetVolume(b, -500); }
static void c_pan(void) { IDirectSoundBuffer_SetPan(b, (LONG)(turn % 1000)); }
static void c_freq(void) { IDirectSoundBuffer_SetFrequency(b, 20000 + turn % 1000); }
static void c_setpos(void) { IDirectSoundBuffer_SetCurrentPosition(b, turn % 1000 * 4); }
static void c_play(void) { IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING); }
static void c_playstop(void)
{
    IDirectSoundBuffer_SetCurrentPosition(b, 0);
    IDirectSoundBuffer_Play(b, 0, 0, 0);
    IDirectSoundBuffer_Stop(b);
}
static void c_dup(void)
{
    LPDIRECTSOUNDBUFFER d;
    if (IDirectSound_DuplicateSoundBuffer(ds, b, &d) == DS_OK)
        IDirectSoundBuffer_Release(d);
}
static void c_create(void)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    LPDIRECTSOUNDBUFFER n;
    fmt(&f, RATE, 16, 1);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRLFREQUENCY | DSBCAPS_LOCSOFTWARE;
    d.dwBufferBytes = 22050;
    d.lpwfxFormat = &f;
    if (IDirectSound_CreateSoundBuffer(ds, &d, &n, NULL) == DS_OK)
        IDirectSoundBuffer_Release(n);
}
static void c_3dpos(void) { IDirectSound3DBuffer_SetPosition(b3, (float)(turn % 100), 1, 2, DS3D_IMMEDIATE); }
static void c_3dlater(void) { IDirectSound3DBuffer_SetPosition(b3, (float)(turn % 100), 1, 2, DS3D_DEFERRED); }
static void c_lispos(void) { IDirectSound3DListener_SetPosition(li, (float)(turn % 100), 1, 2, DS3D_IMMEDIATE); }
static void c_commit(void)
{
    IDirectSound3DBuffer_SetPosition(b3, (float)(turn % 100), 1, 2, DS3D_DEFERRED);
    IDirectSound3DListener_SetPosition(li, 0, 0, (float)(turn % 50), DS3D_DEFERRED);
    IDirectSound3DListener_CommitDeferredSettings(li);
}

/* ns of one call */
static DWORD timed(void (*fn)(void))
{
    LONGLONG t0 = now(), end = t0 + hz.QuadPart * CALL_MS / 1000, t;
    DWORD n = 0;
    do {
        for (int i = 0; i < 8; i++, turn++)
            fn();
        n += 8;
    } while ((t = now()) < end);
    return (DWORD)(((unsigned long long)(t - t0) * 1000000 / (DWORD)hz.QuadPart) * 1000 / n);
}

static void calls(const char *when)
{
    static const struct { const char *name; void (*fn)(void); int three; } c[] = {
        { "Lock+Unlock", c_lock1, 0 }, { "Lock+Unlock, two pieces", c_lock2, 0 },
        { "GetCurrentPosition", c_pos, 0 }, { "GetStatus", c_status, 0 },
        { "SetVolume", c_vol, 0 }, { "SetVolume, the same", c_samevol, 0 }, { "SetPan", c_pan, 0 },
        { "SetFrequency", c_freq, 0 }, { "SetCurrentPosition", c_setpos, 0 },
        { "Play while it plays", c_play, 0 }, { "SetCurrentPosition+Play+Stop", c_playstop, 0 },
        { "DuplicateSoundBuffer+Release", c_dup, 0 }, { "CreateSoundBuffer+Release", c_create, 0 },
        { "3D SetPosition", c_3dpos, 1 }, { "3D SetPosition, deferred", c_3dlater, 1 },
        { "listener SetPosition", c_lispos, 1 }, { "deferred settings and commit", c_commit, 1 },
    };
    LPDIRECTSOUNDBUFFER flat = sound(DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRLFREQUENCY, RATE, 16, 1, 1000);
    LPDIRECTSOUNDBUFFER round = sound(DSBCAPS_CTRLVOLUME | DSBCAPS_CTRL3D, RATE, 16, 1, 1000);
    if (!flat || !round)
        return;
    IDirectSoundBuffer_QueryInterface(round, &IID_IDirectSound3DBuffer, (void **)&b3);
    DWORD none = timed(c_none);
    for (int on = 0; on < 2; on++)
        for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
            b = c[i].three ? round : flat;
            IDirectSoundBuffer_Stop(flat);
            IDirectSoundBuffer_Stop(round);
            if (on)
                IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
            rest(60);
            DWORD t = timed(c[i].fn);
            SAY("CALL %s, %s: %s %lu ns", when, on ? "playing" : "stopped", c[i].name, t > none ? t - none : 0);
        }
    IDirectSound3DBuffer_Release(b3);
    IDirectSoundBuffer_Release(flat);
    IDirectSoundBuffer_Release(round);
}

static void all_calls(void)
{
    LPDIRECTSOUNDBUFFER o[8];
    LONGLONG t = now();
    if (!open_ds(RATE))
        return;
    SAY("CALL DirectSoundCreate to Play of the primary: %lu us", (DWORD)((now() - t) * 1000000 / hz.QuadPart));
    IDirectSoundBuffer_QueryInterface(prim, &IID_IDirectSound3DListener, (void **)&li);
    calls("alone");
    for (int i = 0; i < 8; i++)
        if ((o[i] = sound(0, i & 1 ? 11025 : RATE, i & 2 ? 16 : 8, 1, 700)) != NULL)
            IDirectSoundBuffer_Play(o[i], 0, 0, DSBPLAY_LOOPING);
    calls("8 others");
    for (int i = 0; i < 8; i++)
        if (o[i])
            IDirectSoundBuffer_Release(o[i]);
    IDirectSound3DListener_Release(li);
    close_ds();
}

/* ------------------------------------------- the processor that is left */

static DWORD spin(void)
{
    volatile int x;
    DWORD n = 0;
    LONGLONG end = now() + hz.QuadPart * SPIN_MS / 1000;
    do {
        for (x = 0; x < 2000; x++)
            ;
        n++;
    } while (now() < end);
    return n;
}

static DWORD whole;                     /* spin() without sound */

/* hundredths of a per cent that are gone */
static void share(const char *what, int n)
{
    rest(300);
    DWORD s = spin(), gone = s < whole ? (whole - s) * 10000 / whole : 0;
    SAY("CPU %s, %d: %lu.%02lu%%", what, n, gone / 100, gone % 100);
}

static void voices(unsigned prate, unsigned rate, int bits, int ch, DWORD flags, const char *what, const int *counts)
{
    LPDIRECTSOUNDBUFFER v[MAXV];
    int n = 0;
    if (!open_ds(prate))
        return;
    for (; *counts >= 0; counts++) {
        for (; n < *counts; n++) {
            if (!(v[n] = sound(flags, rate, bits, ch, 500 + 10 * n)))
                break;
            if (flags & DSBCAPS_CTRLVOLUME)
                IDirectSoundBuffer_SetVolume(v[n], -100 - 50 * n);
            IDirectSoundBuffer_Play(v[n], 0, 0, DSBPLAY_LOOPING);
        }
        share(what, n);
    }
    while (n--)
        IDirectSoundBuffer_Release(v[n]);
    close_ds();
}

static void all_voices(void)
{
    static const int many[] = { 0, 1, 4, 16, 32, -1 }, few[] = { 8, -1 };
    voices(22050, 22050, 16, 1, DSBCAPS_CTRLVOLUME, "22 kHz 16-bit mono at 22 kHz", many);
    voices(22050, 11025, 8, 1, DSBCAPS_CTRLVOLUME, "11 kHz 8-bit mono at 22 kHz", many);
    voices(22050, 22050, 16, 2, 0, "22 kHz 16-bit stereo at 22 kHz, full volume", few);
    voices(22050, 22050, 8, 1, 0, "22 kHz 8-bit mono at 22 kHz, full volume", few);
    voices(22050, 44100, 16, 2, DSBCAPS_CTRLVOLUME, "44 kHz 16-bit stereo at 22 kHz", few);
    voices(44100, 22050, 16, 1, DSBCAPS_CTRLVOLUME, "22 kHz 16-bit mono at 44 kHz", few);
    voices(44100, 44100, 16, 2, DSBCAPS_CTRLVOLUME, "44 kHz 16-bit stereo at 44 kHz", few);
}

/* ------------------------------------------------------ /M: DirectMusic */

/* a MIDI file with n notes of program 80 held for 8 s at 120 beats */
static int make_midi(unsigned char *midi, int n)
{
    static const unsigned char head[] = { 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 0x60, 'M', 'T', 'r', 'k',
                                          0, 0, 0, 0, 0, 0xC1, 80 };
    int k = sizeof head;
    memcpy(midi, head, sizeof head);
    for (int off = 0; off < 2; off++)
        for (int i = 0; i < n; i++) {
            if (off && !i)
                midi[k++] = 0x8C;       /* 1536 ticks = 8 s */
            midi[k++] = 0;
            midi[k++] = 0x91;
            midi[k++] = (unsigned char)(40 + i);
            midi[k++] = off ? 0 : 60;
        }
    midi[k++] = 0x60;
    midi[k++] = 0xFF;
    midi[k++] = 0x2F;
    midi[k++] = 0;
    midi[20] = (unsigned char)((k - 22) >> 8);
    midi[21] = (unsigned char)(k - 22);
    return k;
}

static IDirectMusicLoader8 *loader;

static HRESULT get(REFGUID cls, const void *mem, int n, REFIID iid, void **o)
{
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY;
    d.guidClass = *cls;
    d.pbMemData = (LPBYTE)mem;
    d.llMemLength = n;
    return IDirectMusicLoader8_GetObject(loader, &d, iid, o);
}

static void notes(IDirectMusic *dm, IDirectMusicCollection *coll, DWORD effects, const char *what)
{
    static const int counts[] = { 0, 1, 16, 32 };
    IDirectMusicPerformance *pf = NULL;
    IDirectMusicPort *port = NULL;
    DMUS_PORTPARAMS8 pp;
    HRESULT r = create(&CLSID_DirectMusicPerformance, "DMIME.DLL", &IID_IDirectMusicPerformance, (void **)&pf);
    memset(&pp, 0, sizeof pp);
    pp.dwSize = sizeof pp;
    pp.dwValidParams = DMUS_PORTPARAMS_CHANNELGROUPS | DMUS_PORTPARAMS_VOICES | DMUS_PORTPARAMS_SAMPLERATE |
                       DMUS_PORTPARAMS_AUDIOCHANNELS | DMUS_PORTPARAMS_EFFECTS;
    pp.dwChannelGroups = 1;
    pp.dwVoices = 32;
    pp.dwSampleRate = RATE;
    pp.dwAudioChannels = 2;
    pp.dwEffectFlags = effects;
    if (r || (r = IDirectMusicPerformance_Init(pf, &dm, NULL, win)) != S_OK ||
        FAILED(r = IDirectMusic_CreatePort(dm, &CLSID_DirectMusicSynth, &pp, &port, NULL)) ||
        FAILED(r = IDirectMusicPerformance_AddPort(pf, port)) ||
        FAILED(r = IDirectMusicPerformance_AssignPChannelBlock(pf, 0, port, 1))) {
        SAY("DirectMusic: %lx", r);
        return;
    }
    IDirectMusic_Activate(dm, TRUE);
    for (unsigned i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        IDirectMusicSegment *s = NULL;
        DMUS_SYNTHSTATS st;
        static unsigned char midi[4][600];      /* one each: the loader knows a file by its address */
        int n = make_midi(midi[i], counts[i]);
        if (counts[i]) {
            if (FAILED(r = get(&CLSID_DirectMusicSegment, midi[i], n, &IID_IDirectMusicSegment, (void **)&s))) {
                SAY("segment: %lx", r);
                continue;
            }
            IDirectMusicSegment_SetParam(s, &GUID_StandardMIDIFile, 0xFFFFFFFF, 0, 0, pf);
            IDirectMusicSegment_SetParam(s, &GUID_ConnectToDLSCollection, 0xFFFFFFFF, 0, 0, coll);
            r = IDirectMusicSegment_SetParam(s, &GUID_Download, 0xFFFFFFFF, 0, 0, pf);
            if (FAILED(r))
                SAY("download: %lx", r);
            if (FAILED(r = IDirectMusicPerformance_PlaySegment(pf, s, 0, 0, NULL)))
                SAY("PlaySegment: %lx", r);
            rest(700);
        }
        share(what, counts[i]);
        memset(&st, 0, sizeof st);
        st.dwSize = sizeof st;
        IDirectMusicPort_GetRunningStats(port, &st);
        SAY("  voices %lu, the synthesizer says %lu.%02lu%%", st.dwVoices, st.dwTotalCPU / 100, st.dwTotalCPU % 100);
        if (s) {
            IDirectMusicPerformance_Stop(pf, NULL, NULL, 0, 0);
            rest(300);
            IDirectMusicSegment_SetParam(s, &GUID_Unload, 0xFFFFFFFF, 0, 0, pf);
            IDirectMusicSegment_Release(s);
        }
    }
    IDirectMusicPerformance_CloseDown(pf);
    IDirectMusicPerformance_Release(pf);
    IDirectMusicPort_Release(port);
}

static void all_notes(void)
{
    IDirectMusic *dm = NULL;
    IDirectMusicCollection *coll = NULL;
    CoInitialize(NULL);
    HRESULT r = create(&CLSID_DirectMusic, "DMUSIC.DLL", &IID_IDirectMusic, (void **)&dm);
    if (!r)
        r = IDirectMusic_SetDirectSound(dm, NULL, win);
    if (!r)
        r = create(&CLSID_DirectMusicLoader, "DMLOADER.DLL", &IID_IDirectMusicLoader8, (void **)&loader);
    if (!r) {
        DMUS_OBJECTDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH;
        d.guidClass = CLSID_DirectMusicCollection;
        lstrcpyW(d.wszFileName, L"C:\\DSCOST.DLS");
        r = IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicCollection, (void **)&coll);
        SAY("DirectMusic instruments: %s", r ? "made here" : "C:\\DSCOST.DLS");
        if (r)
            r = get(&CLSID_DirectMusicCollection, dls, make_dls(), &IID_IDirectMusicCollection, (void **)&coll);
    }
    if (r) {
        SAY("DirectMusic objects: %lx", r);
        return;
    }
    notes(dm, coll, DMUS_EFFECT_NONE, "synthesizer notes");
    notes(dm, coll, DMUS_EFFECT_REVERB, "synthesizer notes with reverb");
}

void __stdcall start(void)
{
    const char *c = GetCommandLineA();
    int calls_ = has(c, 'c'), voices_ = has(c, 'v'), notes_ = has(c, 'm');
    if (!calls_ && !voices_ && !notes_)
        calls_ = voices_ = notes_ = 1;
    log_open("DSCOST", CREATE_ALWAYS);
    QueryPerformanceFrequency(&hz);
    win = CreateWindowA("STATIC", "DSCOST", WS_POPUP | WS_VISIBLE, 0, 0, 80, 40, NULL, NULL, NULL, NULL);
    SetForegroundWindow(win);
    rest(1500);                         /* the desktop comes to rest */
    timeBeginPeriod(10);
    whole = spin();
    for (int i = 0; i < 2; i++) {
        DWORD s = spin();
        if (s > whole)
            whole = s;
    }
    SAY("DSCOST: %lu rounds without sound", whole);
    if (calls_)
        all_calls();
    if (voices_)
        all_voices();
    if (notes_)
        all_notes();
    note("DSCOST: done");
    ExitProcess(0);
}
