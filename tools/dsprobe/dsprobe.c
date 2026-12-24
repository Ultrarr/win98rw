/* DSPROBE.EXE - DirectSound's deferred 3D settings and window focus on
 * Windows 98 and win98rw (docs/testing/sound.md).
 *
 * /3 sets 3D positions, distances and listener values with DS3D_DEFERRED
 * and DS3D_IMMEDIATE around CommitDeferredSettings, and logs what the
 * getters say after each step. A looping 500 Hz tone plays meanwhile, so
 * the recording shows when a value is heard: left, right or far away.
 * /F plays three looping buffers, 400 Hz made without a focus flag,
 * 1000 Hz with DSBCAPS_GLOBALFOCUS and 2300 Hz with DSBCAPS_STICKYFOCUS,
 * and moves the foreground between its own window, a second one, and the
 * window of another process (this program with /C), which later opens
 * DirectSound itself. Each step logs status, how far the cursors went
 * and the notifications that came.
 * /G is the rest of it: the window of another thread, a level that was
 * never set or names no window, a second DirectSound object, and a primary
 * buffer the program writes.
 *
 * Both begin with 0.2 s of 3000 Hz. "@ms name" lines count from there:
 * tools/dsprobe/steps.py finds the tone in the emulator's recording and
 * gives the level of each tone, left and right, for every step.
 * The log is C:\DSPROBE.LOG and the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>
#include <dsound.h>
#include "../../tests/lib/probe.h"
#include "../../tests/lib/tone.h"

int _fltused;
#define STEP_MS 600
#define FOCUS_MS 1000
#define RATE 22050

static LPDIRECTSOUND ds;
static LPDIRECTSOUNDBUFFER prim;
static DWORD t0;

#define SAY(...) do { char s_[400]; wsprintfA(s_, __VA_ARGS__); note(s_); } while (0)

/* messages go on being handled */
static void rest(DWORD ms)
{
    DWORD t = GetTickCount();
    while (GetTickCount() - t < ms) {
        pump();
        Sleep(10);
    }
}

static LPDIRECTSOUNDBUFFER sound(DWORD flags, unsigned hz, unsigned ms)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    LPDIRECTSOUNDBUFFER b = NULL;
    fmt(&f, RATE, 16, 1);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = flags | DSBCAPS_GETCURRENTPOSITION2;
    d.dwBufferBytes = RATE * ms / 1000 * 2;
    d.lpwfxFormat = &f;
    HRESULT r = IDirectSound_CreateSoundBuffer(ds, &d, &b, NULL);
    if (r) {
        SAY("CreateSoundBuffer %lx: %lx", flags, r);
        return NULL;
    }
    void *p, *p2;
    DWORD n, n2;
    unsigned ph = 0;
    IDirectSoundBuffer_Lock(b, 0, 0, &p, &n, &p2, &n2, DSBLOCK_ENTIREBUFFER);
    tone(p, n / 2, RATE, hz, 16, 1, &ph);
    for (DWORD i = 0; i < n / 2; i++)
        ((short *)p)[i] >>= 1;                  /* three together do not clip */
    IDirectSoundBuffer_Unlock(b, p, n, p2, n2);
    return b;
}

static int start(HWND w)
{
    DSBUFFERDESC d;
    WAVEFORMATEX f;
    HRESULT r = DirectSoundCreate(NULL, &ds, NULL);
    SAY("DirectSoundCreate %lx", r);
    if (r)
        return 0;
    SAY("SetCooperativeLevel %lx", IDirectSound_SetCooperativeLevel(ds, w, DSSCL_PRIORITY));
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D;
    SAY("primary %lx", IDirectSound_CreateSoundBuffer(ds, &d, &prim, NULL));
    fmt(&f, RATE, 16, 2);
    SAY("SetFormat %lx", IDirectSoundBuffer_SetFormat(prim, &f));
    IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING);
    rest(300);
    LPDIRECTSOUNDBUFFER m = sound(DSBCAPS_GLOBALFOCUS, 3000, 200);
    t0 = GetTickCount();
    SAY("marker Play %lx", IDirectSoundBuffer_Play(m, 0, 0, 0));
    rest(500);
    IDirectSoundBuffer_Release(m);
    return 1;
}

static void at(const char *what) { SAY("@%lu %s", GetTickCount() - t0, what); }

static HWND window(const char *title, int x)
{
    static int once;
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = DefWindowProcA;
    c.hInstance = GetModuleHandleA(NULL);
    c.lpszClassName = "DSPROBE";
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    if (!once++)
        RegisterClassA(&c);
    HWND w = CreateWindowA("DSPROBE", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 40, 200, 120, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(w);
    pump();
    return w;
}

/* ------------------------------------------------------------ 3D settings */

static LPDIRECTSOUND3DBUFFER b3;
static LPDIRECTSOUND3DLISTENER li;
#define T(v) ((int)((v) * 10))

static void step3(const char *what)
{
    D3DVECTOR p, l;
    D3DVALUE mn, roll;
    DWORD mode;
    DS3DBUFFER a;
    DS3DLISTENER la;
    at(what);
    a.dwSize = sizeof a;
    la.dwSize = sizeof la;
    IDirectSound3DBuffer_GetPosition(b3, &p);
    IDirectSound3DBuffer_GetMinDistance(b3, &mn);
    IDirectSound3DBuffer_GetMode(b3, &mode);
    IDirectSound3DBuffer_GetAllParameters(b3, &a);
    IDirectSound3DListener_GetPosition(li, &l);
    IDirectSound3DListener_GetRolloffFactor(li, &roll);
    IDirectSound3DListener_GetAllParameters(li, &la);
    SAY("  x %d z %d min %d mode %lu | all x %d z %d min %d mode %lu | listener x %d roll %d | all x %d roll %d",
        T(p.x), T(p.z), T(mn), mode, T(a.vPosition.x), T(a.vPosition.z), T(a.flMinDistance), a.dwMode, T(l.x), T(roll),
        T(la.vPosition.x), T(la.flRolloffFactor));
    rest(STEP_MS);
}

#define DEF DS3D_DEFERRED
#define NOW DS3D_IMMEDIATE
#define R(call) SAY(#call " = %lx", (HRESULT)(call))
#define POS(x, z, a) R(IDirectSound3DBuffer_SetPosition(b3, x, 0.0f, z, a))
#define LPOS(x, a) R(IDirectSound3DListener_SetPosition(li, x, 0.0f, 0.0f, a))
#define COMMIT R(IDirectSound3DListener_CommitDeferredSettings(li))

static void probe_3d(void)
{
    LPDIRECTSOUNDBUFFER b = sound(DSBCAPS_CTRL3D | DSBCAPS_GLOBALFOCUS, 500, 500), b2 = NULL;
    IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSound3DBuffer, (void **)&b3);
    IDirectSoundBuffer_QueryInterface(prim, &IID_IDirectSound3DListener, (void **)&li);
    POS(0.0f, 1.0f, NOW);
    R(IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING));
    step3("front");
    POS(-3.0f, 0.0f, DEF);
    step3("left deferred");
    COMMIT;
    step3("committed");
    POS(3.0f, 0.0f, NOW);
    step3("right immediate");
    COMMIT;
    step3("second commit");

    /* the same value deferred, then set at once: does the old one come back? */
    POS(-3.0f, 0.0f, DEF);
    POS(0.0f, 1.0f, NOW);
    step3("left deferred, front immediate");
    COMMIT;
    step3("committed");
    POS(3.0f, 0.0f, NOW);

    /* another value set at once: does it publish the pending position? */
    POS(-3.0f, 0.0f, DEF);
    R(IDirectSound3DBuffer_SetMinDistance(b3, 2.0f, NOW));
    step3("left deferred, minimum distance immediate");
    COMMIT;
    step3("committed");
    R(IDirectSound3DBuffer_SetMinDistance(b3, 1.0f, NOW));

    LPOS(-6.0f, DEF);
    step3("listener past it deferred");
    R(IDirectSound3DListener_SetRolloffFactor(li, 0.5f, NOW));
    step3("listener rolloff immediate");
    POS(-9.0f, 0.0f, NOW);
    step3("buffer immediate");
    COMMIT;
    step3("committed");
    LPOS(0.0f, NOW);

    /* a deferred listener rolloff alone: 0 is no loss with distance */
    R(IDirectSound3DListener_SetRolloffFactor(li, 0.0f, DEF));
    step3("rolloff 0 deferred");
    COMMIT;
    step3("committed");
    R(IDirectSound3DListener_SetRolloffFactor(li, 1.0f, NOW));

    /* all parameters at once */
    DS3DBUFFER a;
    a.dwSize = sizeof a;
    IDirectSound3DBuffer_GetAllParameters(b3, &a);
    a.vPosition.x = 3.0f;
    a.flMinDistance = 2.0f;
    R(IDirectSound3DBuffer_SetAllParameters(b3, &a, DEF));
    step3("all deferred: right, minimum 2");
    POS(0.0f, 1.0f, NOW);
    step3("front immediate");
    COMMIT;
    step3("committed");

    R(IDirectSound3DBuffer_SetMode(b3, DS3DMODE_DISABLE, DEF));
    POS(-3.0f, 0.0f, NOW);
    step3("mode disable deferred, left immediate");
    COMMIT;
    step3("committed");
    R(IDirectSound3DBuffer_SetMode(b3, DS3DMODE_NORMAL, NOW));

    /* Stop and Play with a pending position */
    POS(3.0f, 0.0f, DEF);
    R(IDirectSoundBuffer_Stop(b));
    rest(100);
    R(IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING));
    step3("right deferred, Stop and Play");

    /* a duplicate of a buffer with a pending position */
    R(IDirectSound_DuplicateSoundBuffer(ds, b, &b2));
    if (b2) {
        LPDIRECTSOUND3DBUFFER d3;
        D3DVECTOR p;
        IDirectSoundBuffer_QueryInterface(b2, &IID_IDirectSound3DBuffer, (void **)&d3);
        IDirectSound3DBuffer_GetPosition(d3, &p);
        SAY("  duplicate x %d", T(p.x));
        COMMIT;
        IDirectSound3DBuffer_GetPosition(d3, &p);
        SAY("  duplicate x %d after the commit", T(p.x));
    }
    step3("committed");
    POS(-3.0f, 0.0f, 2);                /* neither flag */

    /* all parameters at once over a pending position, and the reverse */
    POS(-3.0f, 0.0f, DEF);
    IDirectSound3DBuffer_GetAllParameters(b3, &a);
    a.vPosition.x = 0.0f;
    a.vPosition.z = 1.0f;
    a.flMinDistance = 1.0f;
    R(IDirectSound3DBuffer_SetAllParameters(b3, &a, NOW));
    step3("left deferred, all immediate: front");
    COMMIT;
    step3("committed");
    IDirectSoundBuffer_Stop(b);
}

/* ----------------------------------------------------------------- focus */

#define NB 3
static LPDIRECTSOUNDBUFFER fb[NB];
static HANDLE ev[NB];
static const DWORD fflags[NB] = { 0, DSBCAPS_GLOBALFOCUS, DSBCAPS_STICKYFOCUS };
static const unsigned fhz[NB] = { 400, 1000, 2300 };
static HWND win_a, win_b, win_c;        /* ours, our second, the other process's */

static void focus_step(const char *what)
{
    DWORD c0[NB], c1, st[NB], t = GetTickCount();
    int hits[NB] = { 0 };
    HWND fg = GetForegroundWindow();
    at(what);
    for (int i = 0; i < NB; i++) {
        IDirectSoundBuffer_GetCurrentPosition(fb[i], &c0[i], NULL);
        ResetEvent(ev[i]);
    }
    while (GetTickCount() - t < FOCUS_MS) {
        pump();
        for (int i = 0; i < NB; i++)
            if (WaitForSingleObject(ev[i], 0) == WAIT_OBJECT_0)
                hits[i]++;
        Sleep(5);
    }
    t = GetTickCount() - t;
    char s[300];
    int n = wsprintfA(s, "  foreground %s, %lu ms:", fg == win_a ? "A" : fg == win_b ? "B" : fg == win_c ? "C" : "other", t);
    for (int i = 0; i < NB; i++) {
        IDirectSoundBuffer_GetCurrentPosition(fb[i], &c1, NULL);
        st[i] = 0;
        IDirectSoundBuffer_GetStatus(fb[i], &st[i]);
        /* the loop is 0.4 s: whole turns are left out */
        DWORD size = RATE * 400 / 1000 * 2;
        n += wsprintfA(s + n, " [%u Hz status %lx, cursor +%lu ms, %d notifications]", fhz[i], st[i],
                       ((c1 + size - c0[i]) % size) * 1000 / (RATE * 2), hits[i]);
    }
    note(s);
}

/* the other process: its window comes to the front when A asks, and gives
 * the foreground back; it opens DirectSound on request */
enum { C_FRONT = WM_USER + 1, C_BACK, C_SOUND, C_PLAY, C_QUIT };
static void to_c(void) { SetForegroundWindow(win_c); rest(300); }
static void to_a(void) { SendMessageA(win_c, C_BACK, (WPARAM)win_a, 0); rest(300); }

static LRESULT CALLBACK child_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    static LPDIRECTSOUNDBUFFER own;
    switch (m) {
    case C_BACK:
        return SetForegroundWindow((HWND)wp);
    case C_SOUND: {
        if (!ds) {
            HRESULT r = DirectSoundCreate(NULL, &ds, NULL);
            SAY("  C: DirectSoundCreate %lx", r);
            if (r)
                return 0;
        }
        SAY("  C: SetCooperativeLevel(%u) %lx", (unsigned)wp, IDirectSound_SetCooperativeLevel(ds, w, (DWORD)wp));
        return 1;
    }
    case C_PLAY:
        if (!own && ds)
            own = sound(0, 700, 400);
        if (own)
            SAY("  C: Play %lx", IDirectSoundBuffer_Play(own, 0, 0, DSBPLAY_LOOPING));
        return 0;
    case C_QUIT:
        if (ds)
            IDirectSound_Release(ds);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void child(void)
{
    WNDCLASSA c;
    MSG m;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = child_proc;
    c.hInstance = GetModuleHandleA(NULL);
    c.lpszClassName = "DSPROBEC";
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&c);
    CreateWindowA("DSPROBEC", "C", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 420, 40, 200, 120, NULL, NULL, c.hInstance, NULL);
    while (GetMessageA(&m, NULL, 0, 0) > 0)
        DispatchMessageA(&m);
}

static void play_all(void)
{
    for (int i = 0; i < NB; i++) {
        HRESULT r = IDirectSoundBuffer_Play(fb[i], 0, 0, DSBPLAY_LOOPING);
        if (r)
            SAY("  Play %u Hz: %lx", fhz[i], r);
    }
}

static void level(const char *what, HWND w)
{
    SAY("  SetCooperativeLevel(%s) %lx", what, IDirectSound_SetCooperativeLevel(ds, w, DSSCL_PRIORITY));
    rest(100);
}

static PROCESS_INFORMATION pi;
static void focus_start(void)
{
    char me[MAX_PATH], line[MAX_PATH + 8];
    win_b = window("B", 220);
    SetForegroundWindow(win_a);
    GetModuleFileNameA(NULL, me, sizeof me);
    wsprintfA(line, "%s /C", me);
    if (!spawn(me, line, NULL, &pi))
        note("no second process");
    for (int i = 0; i < 100 && !win_c; i++) {
        rest(100);
        win_c = FindWindowA("DSPROBEC", NULL);
    }
    rest(500);
    for (int i = 0; i < NB; i++) {
        DSBPOSITIONNOTIFY n;
        LPDIRECTSOUNDNOTIFY nt;
        fb[i] = sound(fflags[i] | DSBCAPS_CTRLPOSITIONNOTIFY, fhz[i], 400);
        ev[i] = CreateEventA(NULL, FALSE, FALSE, NULL);
        n.dwOffset = 4000;
        n.hEventNotify = ev[i];
        IDirectSoundBuffer_QueryInterface(fb[i], &IID_IDirectSoundNotify, (void **)&nt);
        IDirectSoundNotify_SetNotificationPositions(nt, 1, &n);
        IDirectSoundNotify_Release(nt);
    }
}

static void child_end(void)
{
    PostMessageA(win_c, C_QUIT, 0, 0);
    WaitForSingleObject(pi.hProcess, 3000);
    rest(300);
}

static void probe_focus(void)
{
    focus_start();
    to_a();
    play_all();
    focus_step("own window A");
    to_c();
    focus_step("other process C");
    to_a();
    focus_step("back to A");
    SetForegroundWindow(win_b);
    rest(300);
    focus_step("second window B of the process");
    SetForegroundWindow(win_a);
    rest(300);
    ShowWindow(win_a, SW_MINIMIZE);
    rest(300);
    focus_step("A minimized");
    ShowWindow(win_a, SW_RESTORE);
    SetForegroundWindow(win_a);
    rest(300);
    focus_step("A restored");

    /* Stop and Play while away, and a one-shot whose end is reached there */
    to_c();
    for (int i = 0; i < NB; i++)
        IDirectSoundBuffer_Stop(fb[i]);
    play_all();
    focus_step("started while C is in front");
    LPDIRECTSOUNDBUFFER once = sound(0, 1600, 300);
    DWORD t = GetTickCount(), s = 1;
    SAY("  one-shot Play %lx", IDirectSoundBuffer_Play(once, 0, 0, 0));
    while (GetTickCount() - t < 1500 && IDirectSoundBuffer_GetStatus(once, &s) == DS_OK && (s & DSBSTATUS_PLAYING))
        rest(10);
    SAY("  one-shot of 300 ms ended after %lu ms, status %lx", GetTickCount() - t, s);
    to_a();
    focus_step("back to A");

    /* which window the level names */
    HWND kid = CreateWindowA("DSPROBE", "", WS_CHILD | WS_VISIBLE, 0, 0, 50, 50, win_a, NULL, GetModuleHandleA(NULL), NULL);
    level("child window of A", kid);
    focus_step("level on a child window, A in front");
    to_c();
    focus_step("level on a child window, C in front");
    to_a();
    level("B", win_b);
    focus_step("level on B, A in front");
    level("C, of the other process", win_c);
    focus_step("level on C, A in front");
    level("desktop", GetDesktopWindow());
    focus_step("level on the desktop, A in front");
    to_c();
    focus_step("level on the desktop, C in front");
    to_a();
    level("NULL", NULL);
    focus_step("level NULL, A in front");
    to_c();
    focus_step("level NULL, C in front");
    to_a();
    level("A", win_a);

    /* the other process uses DirectSound too */
    if (SendMessageA(win_c, C_SOUND, DSSCL_PRIORITY, 0)) {
        focus_step("C has DirectSound, A in front");
        to_c();
        focus_step("C has DirectSound, C in front");
        SendMessageA(win_c, C_PLAY, 0, 0);
        focus_step("C plays, C in front");
        SendMessageA(win_c, C_SOUND, DSSCL_EXCLUSIVE, 0);
        focus_step("C exclusive, C in front");
        to_a();
        focus_step("C exclusive, A in front");
    }
    child_end();
    SetForegroundWindow(win_a);
    rest(300);
    focus_step("C ended");
    level("B", win_b);
    DestroyWindow(win_b);
    SetForegroundWindow(win_a);
    rest(300);
    focus_step("level on a destroyed window, A in front");
    for (int i = 0; i < NB; i++)
        IDirectSoundBuffer_Stop(fb[i]);
}

/* a window of another thread of this process */
static HWND win_t;
static DWORD WINAPI other_thread(LPVOID arg)
{
    MSG m;
    win_t = CreateWindowA("DSPROBE", "T", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 200, 200, 120, NULL, NULL,
                          GetModuleHandleA(NULL), NULL);
    while (GetMessageA(&m, NULL, 0, 0) > 0)
        DispatchMessageA(&m);
    return 0;
}

/* the primary buffer in DSSCL_WRITEPRIMARY: what is left of it while C is in front */
static void primary_step(const char *what)
{
    void *p, *p2;
    DWORD n, n2, st = 0, c = 0, c2 = 0;
    at(what);
    HRESULT rs = IDirectSoundBuffer_GetStatus(prim, &st), rc = IDirectSoundBuffer_GetCurrentPosition(prim, &c, NULL);
    rest(50);
    IDirectSoundBuffer_GetCurrentPosition(prim, &c2, NULL);
    HRESULT rl = IDirectSoundBuffer_Lock(prim, 0, 0, &p, &n, &p2, &n2, DSBLOCK_ENTIREBUFFER);
    if (!rl) {
        unsigned ph = 0;
        tone(p, n / 4, RATE, 700, 16, 2, &ph);
        for (DWORD i = 0; i < n / 2; i++)
            ((short *)p)[i] >>= 1;
        IDirectSoundBuffer_Unlock(prim, p, n, p2, n2);
    }
    SAY("  primary status %lx %lx, position %lx %s, Lock %lx", rs, st, rc, c == c2 ? "stands" : "moves", rl);
    rest(500);
}

static void probe_more(void)
{
    LPDIRECTSOUND d2;
    DSBUFFERDESC d;
    DWORD tid;
    focus_start();
    CloseHandle(CreateThread(NULL, 0, other_thread, NULL, 0, &tid));
    rest(500);
    to_a();
    SetForegroundWindow(win_a);
    rest(300);
    play_all();
    focus_step("own window A");
    SetForegroundWindow(win_t);
    rest(300);
    SAY("  foreground is T: %d", GetForegroundWindow() == win_t);
    focus_step("window T of another thread in front");
    level("T", win_t);
    focus_step("level on T, T in front");
    SetForegroundWindow(win_a);
    rest(300);
    focus_step("level on T, A in front");
    level("B", win_b);
    DestroyWindow(win_b);
    SetForegroundWindow(win_a);
    to_c();
    focus_step("level on a destroyed window, C in front");
    to_a();
    level("no window, 1234h", (HWND)0x1234);
    level("A", win_a);

    /* a second object of the process whose window is C */
    LPDIRECTSOUND first = ds;
    SAY("  second DirectSoundCreate %lx", DirectSoundCreate(NULL, &d2, NULL));
    ds = d2;
    LPDIRECTSOUNDBUFFER b2 = sound(0, 700, 400);
    if (b2)
        SAY("  Play without a level %lx", IDirectSoundBuffer_Play(b2, 0, 0, DSBPLAY_LOOPING));
    focus_step("700 Hz: second object without a level, A in front");
    level("second object: C", win_c);
    if (b2)
        SAY("  Play %lx", IDirectSoundBuffer_Play(b2, 0, 0, DSBPLAY_LOOPING));
    focus_step("700 Hz: second object on C, A in front");
    to_c();
    focus_step("700 Hz: second object on C, C in front");
    to_a();
    if (b2)
        IDirectSoundBuffer_Release(b2);
    IDirectSound_Release(d2);
    ds = first;
    focus_step("second object released, A in front");

    /* a program that writes the primary buffer */
    memset(&d, 0, sizeof d);
    IDirectSoundBuffer_Stop(prim);
    SAY("  SetCooperativeLevel(WRITEPRIMARY) %lx", IDirectSound_SetCooperativeLevel(ds, win_a, DSSCL_WRITEPRIMARY));
    focus_step("level WRITEPRIMARY");
    SAY("  Play %lx", IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING));
    primary_step("700 Hz: primary written");
    primary_step("700 Hz: primary, A in front");
    to_c();
    primary_step("700 Hz: primary, C in front");
    SAY("  Restore %lx", IDirectSoundBuffer_Restore(prim));
    SAY("  Play %lx", IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING));
    to_a();
    primary_step("700 Hz: primary, back to A");
    SAY("  Restore %lx", IDirectSoundBuffer_Restore(prim));
    SAY("  Play %lx", IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING));
    primary_step("700 Hz: primary restored");
    SAY("  SetCooperativeLevel(PRIORITY) %lx", IDirectSound_SetCooperativeLevel(ds, win_a, DSSCL_PRIORITY));
    SAY("  Play 1000 Hz %lx", IDirectSoundBuffer_Play(fb[1], 0, 0, DSBPLAY_LOOPING));
    SAY("  Restore %lx", IDirectSoundBuffer_Restore(fb[1]));
    SAY("  Play %lx", IDirectSoundBuffer_Play(fb[1], 0, 0, DSBPLAY_LOOPING));
    to_c();
    SAY("  SetCooperativeLevel(WRITEPRIMARY) %lx", IDirectSound_SetCooperativeLevel(ds, win_a, DSSCL_WRITEPRIMARY));
    SAY("  Play %lx", IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING));
    primary_step("700 Hz: WRITEPRIMARY set while C is in front");
    to_a();
    SAY("  Play %lx", IDirectSoundBuffer_Play(prim, 0, 0, DSBPLAY_LOOPING));
    primary_step("700 Hz: back to A");
    child_end();
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    const char *cmd = GetCommandLineA();
    if (has(cmd, 'c')) {
        log_open("DSPROBE", OPEN_ALWAYS);
        child();
        ExitProcess(0);
    }
    log_open("DSPROBE", CREATE_ALWAYS);
    win_a = window("A", 20);
    rest(500);
    if (!start(win_a))
        ExitProcess(1);
    if (has(cmd, 'f'))
        probe_focus();
    else if (has(cmd, 'g'))
        probe_more();
    else
        probe_3d();
    IDirectSoundBuffer_Release(prim);
    IDirectSound_Release(ds);
    note("DSPROBE done");
    ExitProcess(0);
}
