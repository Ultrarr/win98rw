/* SNDGAP.EXE - sound that must go on by itself: a program starts it and
 * then only sleeps, waits for an event or leaves everything to callbacks,
 * while another program is the one that rests the processor last, or takes
 * all of it. Checks waveOut, PlaySound, MIDI streams, waveIn and that
 * DirectSound plays on; the losses are read from waveOutGetPosition, which
 * counts what was played, against the clock.
 *
 * It starts itself again as the other program: "/I" sleeps 10 ms at a
 * time, "/B" never stops. Runs on Windows 98 as well. Prints
 * "SNDGAP: PASS"; with /T also to the debug console, /N only measures.
 * Each case has a tone of its own, for a recording.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#define TEST "SNDGAP"
static void stop_other(void);
#define TEST_CLEANUP stop_other()
#include "lib/say.h"
#include "lib/tone.h"

#define RATE 44100                          /* 16-bit stereo: WINMM's ring holds 0.37 s of it */
#define SLOTS 4
#define SLOT (RATE / 20)                    /* 50 ms */
#define RUN_MS 1000                         /* one sleep, almost three rings */
#define LONG_FR (RATE / 2 * 3)              /* the longest sound, 1.5 s */
#define SHORT_FR (RATE / 10 * 7)            /* 0.7 s */
#define EVENTS 9                            /* of the MIDI stream, 0.1 s apart */

static int measure;                         /* /N: no failures */
static PROCESS_INFORMATION other;
static const char *with;                    /* what the other program does */

static void stop_other(void)
{
    if (!other.hProcess)
        return;
    TerminateProcess(other.hProcess, 0);
    WaitForSingleObject(other.hProcess, 2000);
    CloseHandle(other.hProcess);
    CloseHandle(other.hThread);
    other.hProcess = NULL;
}

static void start_other(const char *arg)
{
    char me[MAX_PATH + 8];
    STARTUPINFOA si = { .cb = sizeof si };
    GetModuleFileNameA(NULL, me, MAX_PATH);
    lstrcatA(me, arg);
    CHECK(1, CreateProcessA(NULL, me, NULL, NULL, FALSE, 0, NULL, NULL, &si, &other), "the other program does not start");
    Sleep(300);
}

/* "SNDGAP: idle, what v", and the check that v is at most max */
static void result(int n, const char *what, long v, long max)
{
    say(TEST ": ");
    say(with);
    say(", ");
    say(what);
    say(" ");
    say_num(v, 1);
    say("\r\n");
    CHECK(n, measure || v <= max, what);
}

/* ------------------------------------------------------------ waveOut */

static int data[RATE * 2];                  /* frames */
static WAVEHDR hd[SLOTS];
static HWAVEOUT wo;
static HANDLE ev;
static volatile LONG run, late, rounds;
static volatile DWORD last;

static DWORD played(void)
{
    MMTIME t = { .wType = TIME_SAMPLES };
    waveOutGetPosition(wo, &t, sizeof t);
    return (DWORD)((unsigned long long)t.u.sample * 1000 / RATE);
}

/* writes the headers that came back again */
static void refill(void)
{
    for (int i = 0; i < SLOTS; i++)
        if (run && hd[i].dwFlags & WHDR_DONE) {
            DWORD now = GetTickCount();
            if (rounds++ && (LONG)(now - last) > late)
                late = (LONG)(now - last);  /* the longest time without a header */
            last = now;
            waveOutWrite(wo, &hd[i], sizeof hd[i]);
        }
}

static void CALLBACK on_wave(HWAVEOUT h, UINT msg, DWORD_PTR inst, DWORD_PTR a, DWORD_PTR b)
{
    if (msg == WOM_DONE)
        refill();
}

static void open_wave(unsigned hz, DWORD cb, DWORD flags)
{
    WAVEFORMATEX f;
    unsigned ph = 0;
    fmt(&f, RATE, 16, 2);
    tone(data, LONG_FR, RATE, hz, 16, 2, &ph);
    run = 0;
    CHECK(2, waveOutOpen(&wo, WAVE_MAPPER, &f, cb, 0, flags) == 0, "waveOutOpen");
}

static void close_wave(int n)
{
    run = 0;
    waveOutReset(wo);
    for (int i = 0; i < n; i++)
        waveOutUnprepareHeader(wo, &hd[i], sizeof hd[i]);
    CHECK(3, waveOutClose(wo) == 0, "waveOutClose");
}

static void queue(int i, int *p, unsigned n)
{
    hd[i] = (WAVEHDR){ .lpData = (LPSTR)p, .dwBufferLength = n * 4 };
    waveOutPrepareHeader(wo, &hd[i], sizeof hd[i]);
    waveOutWrite(wo, &hd[i], sizeof hd[i]);
}

/* one long buffer and one long sleep */
static void check_long(unsigned hz)
{
    open_wave(hz, 0, 0);
    queue(0, data, LONG_FR);
    Sleep(200);
    DWORD p = played(), t = GetTickCount();
    Sleep(RUN_MS);
    long gone = (long)(played() - p), slept = (long)(GetTickCount() - t);
    result(10, "one buffer and Sleep: ms lost", slept - gone, 60);
    close_wave(1);
}

/* four short buffers, written again from the main thread's wait for the
 * event, or from the callback while the main thread sleeps */
static void check_short(unsigned hz, int callback)
{
    open_wave(hz, callback ? (DWORD)(DWORD_PTR)on_wave : (DWORD)(DWORD_PTR)ev, callback ? CALLBACK_FUNCTION : CALLBACK_EVENT);
    late = rounds = 0;
    run = 1;
    for (int i = 0; i < SLOTS; i++)
        queue(i, data + i * SLOT, SLOT);
    DWORD t = GetTickCount(), p, e;
    if (callback)
        Sleep(200);
    else
        while (GetTickCount() - t < 200)
            if (WaitForSingleObject(ev, 500) == 0)
                refill();
    p = played();
    t = GetTickCount();
    if (callback)
        Sleep(RUN_MS);
    else
        while (GetTickCount() - t < RUN_MS)
            if (WaitForSingleObject(ev, 500) == 0)
                refill();
    e = GetTickCount() - t;
    p = played() - p;
    result(callback ? 13 : 11, callback ? "callbacks: ms lost" : "events: ms lost", (long)(e - p), 60);
    result(callback ? 14 : 12, callback ? "callbacks: longest time between two, ms" : "events: longest time between two, ms", late, 160);
    close_wave(SLOTS);
}

/* ---------------------------------------------------------- PlaySound */

static void check_playsound(unsigned hz)
{
    static struct {
        char riff[4]; DWORD n; char wave[8]; DWORD fn; WORD tag, ch; DWORD rate, avg; WORD block, bits;
        char data[4]; DWORD dn; int s[SHORT_FR];
    } __attribute__((packed)) w = {
        { 'R', 'I', 'F', 'F' }, sizeof w - 8, { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' }, 16, 1, 2, RATE, RATE * 4, 4, 16,
        { 'd', 'a', 't', 'a' }, SHORT_FR * 4, { 0 } };
    unsigned ph = 0;
    WAVEFORMATEX f;
    tone(w.s, SHORT_FR, RATE, hz, 16, 2, &ph);
    CHECK(20, PlaySoundA((LPCSTR)&w, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT), "PlaySound");
    Sleep(RUN_MS);
    fmt(&f, RATE, 16, 1);
    DWORD t = GetTickCount();
    while (waveOutOpen(&wo, 0, &f, 0, 0, 0) && GetTickCount() - t < 3000)
        Sleep(10);
    result(21, "PlaySound of 0.7 s: ms that the device stays taken after 1 s", (long)(GetTickCount() - t), 30);
    waveOutClose(wo);
}

/* --------------------------------------------------------- MIDI stream */

/* The callbacks are messages to this thread: their time says when the event
 * was played, however late they are read. */
static void check_stream(void)
{
    static DWORD e[EVENTS * 3];
    HMIDISTRM s;
    UINT dev = 0;
    MIDIPROPTIMEDIV td = { sizeof td, 500 };    /* a tick is 1 ms */
    MIDIHDR h = { .lpData = (LPSTR)e, .dwBufferLength = sizeof e, .dwBytesRecorded = sizeof e };
    MSG m;
    LONG notes = 0;
    DWORD first = 0;
    long worst = 0;
    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);  /* the thread has a queue */
    if (!midiOutGetNumDevs() || midiStreamOpen(&s, &dev, 1, GetCurrentThreadId(), 0, CALLBACK_THREAD)) {
        say(TEST ": no MIDI device\r\n");
        return;
    }
    for (int i = 0; i < EVENTS; i++) {
        e[i * 3] = i ? 100 : 0;
        e[i * 3 + 2] = MEVT_F_CALLBACK | (i & 1 ? 0x004F90 : 0x7F4F90);
    }
    midiStreamProperty(s, (LPBYTE)&td, MIDIPROP_SET | MIDIPROP_TIMEDIV);
    midiOutPrepareHeader((HMIDIOUT)s, &h, sizeof h);
    midiStreamOut(s, &h, sizeof h);
    midiStreamRestart(s);
    Sleep(RUN_MS);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        if (m.message == MOM_POSITIONCB) {
            if (!notes)
                first = m.time;
            long d = (long)(m.time - first) - notes++ * 100;
            if ((d < 0 ? -d : d) > worst)
                worst = d < 0 ? -d : d;
        }
    result(30, "MIDI stream: events missing", EVENTS - notes, 0);
    result(31, "MIDI stream: an event late or early by ms", worst, 60);
    midiStreamStop(s);
    midiOutUnprepareHeader((HMIDIOUT)s, &h, sizeof h);
    midiStreamClose(s);
}

/* ------------------------------------------------------------- waveIn */

static void check_record(void)
{
    WAVEFORMATEX f;
    HWAVEIN w;
    WAVEHDR r[2];
    fmt(&f, RATE, 16, 2);
    if (!waveInGetNumDevs() || waveInOpen(&w, 0, &f, 0, 0, 0)) {
        say(TEST ": no recording\r\n");
        return;
    }
    for (int i = 0; i < 2; i++) {
        r[i] = (WAVEHDR){ .lpData = (LPSTR)(data + i * RATE), .dwBufferLength = RATE * 4 };
        waveInPrepareHeader(w, &r[i], sizeof r[i]);
        waveInAddBuffer(w, &r[i], sizeof r[i]);
    }
    waveInStart(w);
    Sleep(RUN_MS);
    waveInStop(w);
    long got = (long)((r[0].dwBytesRecorded + (unsigned long long)r[1].dwBytesRecorded) * 1000 / (RATE * 4));
    if (got)
        result(40, "recording: ms lost", RUN_MS - got, 120);
    else
        say(TEST ": nothing recorded\r\n");
    waveInReset(w);
    for (int i = 0; i < 2; i++)
        waveInUnprepareHeader(w, &r[i], sizeof r[i]);
    waveInClose(w);
}

/* -------------------------------------------------------- DirectSound */

/* a one-shot buffer of 1 s behind one sleep; what is lost shows only in
 * a recording, here that it ended in time */
#include <dsound.h>
static void check_dsound(unsigned hz)
{
    HMODULE m = LoadLibraryA("DSOUND.DLL");
    HRESULT (WINAPI *create)(const GUID *, IDirectSound **, IUnknown *) =
        m ? (void *)GetProcAddress(m, "DirectSoundCreate") : NULL;
    IDirectSound *ds;
    IDirectSoundBuffer *b;
    WAVEFORMATEX f;
    DSBUFFERDESC d = { .dwSize = 20, .dwFlags = DSBCAPS_GLOBALFOCUS, .dwBufferBytes = RATE * 4, .lpwfxFormat = &f };
    void *p, *p2;
    DWORD n, n2, st = 0;
    unsigned ph = 0;
    fmt(&f, RATE, 16, 2);
    if (!create || create(NULL, &ds, NULL)) {
        say(TEST ": no DirectSound\r\n");
        return;
    }
    IDirectSound_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_NORMAL);
    CHECK(50, IDirectSound_CreateSoundBuffer(ds, &d, &b, NULL) == 0, "CreateSoundBuffer");
    CHECK(51, IDirectSoundBuffer_Lock(b, 0, d.dwBufferBytes, &p, &n, &p2, &n2, 0) == 0, "Lock");
    tone(p, n / 4, RATE, hz, 16, 2, &ph);
    IDirectSoundBuffer_Unlock(b, p, n, p2, n2);
    IDirectSoundBuffer_Play(b, 0, 0, 0);
    DWORD t = GetTickCount();
    Sleep(700);
    while (IDirectSoundBuffer_GetStatus(b, &st) == 0 && st & DSBSTATUS_PLAYING && GetTickCount() - t < 4000)
        Sleep(5);
    result(52, "DirectSound buffer of 1 s: ms over", (long)(GetTickCount() - t) - 1000, 200);
    IDirectSoundBuffer_Release(b);
    IDirectSound_Release(ds);
    FreeLibrary(m);
}

/* what needs no thread of WINMM's from the program's side comes first: a
 * callback function has one from its open on, for good */
static void all(int callbacks, const char *name, const char *arg, unsigned hz)
{
    with = name;
    start_other(arg);
    if (callbacks) {
        check_short(hz + 200, 1);
    } else {
        check_long(hz);
        check_short(hz + 100, 0);
        check_playsound(hz + 300);
        check_stream();
        check_record();
        check_dsound(hz + 400);
    }
    stop_other();
}

void __stdcall start(void)
{
    const char *c = GetCommandLineA();
    if (has(c, 'i'))
        for (;;)
            Sleep(10);
    if (has(c, 'b'))
        for (volatile unsigned n = 0;; n++)
            ;
    testmode = has(c, 't');
    measure = has(c, 'n');
    if (!waveOutGetNumDevs()) {
        say(TEST ": no sound card\r\n" TEST ": PASS\r\n");
        ExitProcess(0);
    }
    ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    all(0, "idle", " /I", 600);
    all(0, "busy", " /B", 1600);
    all(1, "idle", " /I", 600);
    all(1, "busy", " /B", 1600);
    say(measure ? TEST ": measured\r\n" : TEST ": PASS\r\n");
    ExitProcess(0);
}
