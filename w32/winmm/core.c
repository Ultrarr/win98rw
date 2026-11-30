/* WINMM core: the DLL, the kernel vendor API, the pump, callbacks,
 * multimedia timers (timeGetTime, timeSetEvent ...), error texts and the
 * stubs for the parts we do not have (MCI, joystick, aux, wave input, MIDI
 * input and streams, installable drivers).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

/* ---------------------------------------------------------- vendor API */

static struct { u32 off; u16 sel; } __attribute__((packed)) ventry;
static int vstate;                      /* 0 not looked, 1 have it, -1 none */

u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 esi)
{
    if (!vstate) {
        u32 eax = 0x168A, edi = 0;
        u16 es = 0;
        __asm__ volatile("push %%es\n\t"
                         "int $0x2f\n\t"
                         "movw %%es, %w1\n\t"
                         "pop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi)
                         : "S"("W98RW")
                         : "memory", "cc");
        vstate = (eax & 0xFF) || !es ? -1 : 1;
        ventry.sel = es;
        ventry.off = edi;
    }
    if (vstate < 0)
        return 1;
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

u32 now_ms(void)
{
    u32 ms;
    if (vendor(0x401, &ms, NULL, NULL, 0) == 0)
        return ms;
    return GetTickCount();
}

DWORD me(void) { return GetCurrentProcessId(); }

FARPROC user32(const char *fn)
{
    HMODULE m = GetModuleHandleA("USER32.DLL");
    return m ? GetProcAddress(m, fn) : NULL;
}

FARPROC kernel32(const char *fn)
{
    return GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), fn);
}

void wide_from(WCHAR *d, const char *s, unsigned n)
{
    unsigned i = 0;
    for (; n && s[i] && i + 1 < n; i++)
        d[i] = (u8)s[i];
    if (n)
        d[i] = 0;
}

void ansi_from(char *d, const WCHAR *s, unsigned n)
{
    unsigned i = 0;
    for (; n && s[i] && i + 1 < n; i++)
        d[i] = s[i] < 256 ? (char)s[i] : '?';
    if (n)
        d[i] = 0;
}

/* --------------------------------------------------------------- pump */

/* Processes inside the pump now (callbacks may wait and let others run). */
static DWORD in_pump[8];
static u32 last_pump;
static volatile u32 want;               /* some process has work */

void pump_soon(void) { want = 1; }

void pump(void)
{
    DWORD pid = me();
    u32 slot = 8;
    for (u32 i = 0; i < 8; i++) {
        if (in_pump[i] == pid)
            return;
        if (!in_pump[i] && slot == 8)
            slot = i;
    }
    if (slot == 8)
        return;
    in_pump[slot] = pid;
    last_pump = now_ms();
    wave_pump();
    extern void (WINAPI *ext_pump)(void);
    extern DWORD ext_pid;
    if (ext_pump && ext_pid == pid)
        ext_pump();                     /* DirectSound's mixer */
    sound_pump();
    /* timers last: their callbacks see the wave state up to date */
    extern void timer_pump(void);
    timer_pump();
    in_pump[slot] = 0;
}

static void WINAPI idle_hook(void)
{
    extern DWORD ext_pid;
    if (want && (wave_busy() || timers_busy() || sound_busy() || ext_pid == me()))
        pump();
}

void notify(DWORD flags, DWORD_PTR cb, DWORD_PTR inst, HANDLE h, UINT msg, DWORD_PTR p1, DWORD_PTR p2)
{
    switch (flags & CALLBACK_TYPEMASK) {
    case CALLBACK_FUNCTION:
        if (cb)
            ((void (CALLBACK *)(HANDLE, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR))cb)(h, msg, inst, p1, p2);
        break;
    case CALLBACK_WINDOW: {
        static BOOL (WINAPI *post)(HWND, UINT, WPARAM, LPARAM);
        if (!post)
            post = (void *)user32("PostMessageA");
        if (post && cb)
            post((HWND)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    }
    case CALLBACK_THREAD: {
        static BOOL (WINAPI *post)(DWORD, UINT, WPARAM, LPARAM);
        if (!post)
            post = (void *)user32("PostThreadMessageA");
        if (post && cb)
            post((DWORD)cb, msg, (WPARAM)h, (LPARAM)p1);
        break;
    }
    case CALLBACK_EVENT: {
        static BOOL (WINAPI *set)(HANDLE);
        if (!set)
            set = (void *)kernel32("SetEvent");
        if (set && cb)
            set((HANDLE)cb);
        break;
    }
    }
}

EXPORT BOOL WINAPI DriverCallback(DWORD_PTR cb, DWORD flags, HDRVR dev, DWORD msg, DWORD_PTR inst,
                                  DWORD_PTR p1, DWORD_PTR p2)
{
    notify(flags << 16, cb, inst, (HANDLE)dev, msg, p1, p2);
    return TRUE;
}

/* ------------------------------------------------------------- timers */

EXPORT DWORD WINAPI timeGetTime(void)
{
    u32 t = now_ms();
    if (want && t - last_pump >= 2)
        idle_hook();
    return t;
}

EXPORT MMRESULT WINAPI timeGetSystemTime(LPMMTIME t, UINT size)
{
    if (!t || size < sizeof *t)
        return MMSYSERR_INVALPARAM;
    t->wType = TIME_MS;
    t->u.ms = timeGetTime();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI timeGetDevCaps(LPTIMECAPS c, UINT size)
{
    if (!c || size < sizeof *c)
        return MMSYSERR_INVALPARAM;
    c->wPeriodMin = 1;
    c->wPeriodMax = 1000000;
    return MMSYSERR_NOERROR;
}

/* The kernel's clock already counts milliseconds: nothing to change. */
EXPORT MMRESULT WINAPI timeBeginPeriod(UINT p) { return p ? TIMERR_NOERROR : TIMERR_NOCANDO; }
EXPORT MMRESULT WINAPI timeEndPeriod(UINT p) { return p ? TIMERR_NOERROR : TIMERR_NOCANDO; }

#define MAX_TIMERS 32
static struct mmtimer {
    UINT id;                            /* 0 = free */
    DWORD pid;
    UINT delay, flags;
    u32 due;
    LPTIMECALLBACK fn;
    DWORD_PTR user;
} timers[MAX_TIMERS];
static UINT next_id = 1;

int timers_busy(void)
{
    DWORD pid = me();
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].id && timers[i].pid == pid)
            return 1;
    return 0;
}

EXPORT MMRESULT WINAPI timeSetEvent(UINT delay, UINT res, LPTIMECALLBACK fn, DWORD_PTR user, UINT flags)
{
    (void)res;
    if (!fn || delay < 1 || delay > 1000000)
        return 0;
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (!timers[i].id) {
            struct mmtimer *t = &timers[i];
            t->pid = me();
            t->delay = delay;
            t->flags = flags;
            t->fn = fn;
            t->user = user;
            t->due = now_ms() + delay;
            if (!next_id)
                next_id = 1;
            t->id = next_id++;
            pump_soon();
            return t->id;
        }
    return 0;
}

EXPORT MMRESULT WINAPI timeKillEvent(UINT id)
{
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (id && timers[i].id == id && timers[i].pid == me()) {
            timers[i].id = 0;
            return TIMERR_NOERROR;
        }
    return MMSYSERR_INVALPARAM;
}

void timers_process_end(DWORD pid)
{
    for (u32 i = 0; i < MAX_TIMERS; i++)
        if (timers[i].pid == pid)
            timers[i].id = 0;
    extern void midi_process_end(DWORD pid);
    midi_process_end(pid);
}

/* Due timers of this process. A periodic timer that fell behind fires up
 * to four times to catch up, then skips (our choice). */
void timer_pump(void)
{
    DWORD pid = me();
    for (u32 i = 0; i < MAX_TIMERS; i++) {
        struct mmtimer *t = &timers[i];
        for (int n = 0; n < 4 && t->id && t->pid == pid; n++) {
            u32 now = now_ms();
            if ((int)(now - t->due) < 0)
                break;
            UINT id = t->id;
            if (t->flags & TIME_PERIODIC)
                t->due += t->delay;
            else
                t->id = 0;
            switch (t->flags & 0x30) {
            case TIME_CALLBACK_EVENT_SET:
            case TIME_CALLBACK_EVENT_PULSE: {
                BOOL (WINAPI *ev)(HANDLE) = (void *)kernel32(
                    (t->flags & 0x30) == TIME_CALLBACK_EVENT_SET ? "SetEvent" : "PulseEvent");
                if (ev)
                    ev((HANDLE)t->fn);
                break;
            }
            default:
                t->fn(id, 0, t->user, 0, 0);
            }
            if (t->id == id && (t->flags & TIME_PERIODIC) && n == 3 && (int)(now_ms() - t->due) > 0)
                t->due = now_ms() + t->delay;
        }
    }
}

/* ------------------------------------------------------- errors, misc */

EXPORT UINT WINAPI mmsystemGetVersion(void) { return 0x030A; }

static const char *const errs[] = {
    "The specified command was carried out.",
    "Undefined external error.",
    "A device ID has been used that is out of range for your system.",
    "The driver was not enabled.",
    "The specified device is already in use. Wait until it is free, and then try again.",
    "The specified device handle is invalid.",
    "There is no driver installed on your system.",
    "There is not enough memory available for this task.",
    "This function is not supported.",
    "An error number was specified that is not defined in the system.",
    "An invalid flag was passed to a system function.",
    "An invalid parameter was passed to a system function.",
};

static MMRESULT err_text(UINT e, char *buf, UINT n, int wave)
{
    const char *s = NULL;
    if (e < sizeof errs / sizeof errs[0])
        s = errs[e];
    else if (wave && e == WAVERR_BADFORMAT)
        s = "The specified format is not supported or cannot be translated.";
    else if (wave && e == WAVERR_STILLPLAYING)
        s = "Cannot perform this operation while media data is still playing.";
    else if (wave && e == WAVERR_UNPREPARED)
        s = "The wave header was not prepared.";
    else if (!wave && e == MIDIERR_NODEVICE)
        s = "No MIDI port was found.";
    if (!buf || !n)
        return MMSYSERR_INVALPARAM;
    strncpy_(buf, s ? s : "Unknown error.", n);
    return s ? MMSYSERR_NOERROR : MMSYSERR_BADERRNUM;
}

static MMRESULT err_textw(UINT e, WCHAR *buf, UINT n, int wave)
{
    char b[128];
    MMRESULT r = err_text(e, b, sizeof b, wave);
    if (!buf || !n)
        return MMSYSERR_INVALPARAM;
    wide_from(buf, b, n);
    return r;
}

EXPORT MMRESULT WINAPI waveOutGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveOutGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveInGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 1); }
EXPORT MMRESULT WINAPI waveInGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 1); }
EXPORT MMRESULT WINAPI midiOutGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiOutGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiInGetErrorTextA(MMRESULT e, LPSTR b, UINT n) { return err_text(e, b, n, 0); }
EXPORT MMRESULT WINAPI midiInGetErrorTextW(MMRESULT e, LPWSTR b, UINT n) { return err_textw(e, b, n, 0); }

/* ------------------------------------------------- wave input: none yet */

EXPORT UINT WINAPI waveInGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI waveInGetDevCapsA(UINT_PTR d, LPWAVEINCAPSA c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI waveInGetDevCapsW(UINT_PTR d, LPWAVEINCAPSW c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI waveInOpen(LPHWAVEIN h, UINT d, LPCWAVEFORMATEX f, DWORD_PTR cb, DWORD_PTR i, DWORD fl)
{
    if (h)
        *h = NULL;
    return MMSYSERR_BADDEVICEID;
}
EXPORT MMRESULT WINAPI waveInClose(HWAVEIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInPrepareHeader(HWAVEIN h, LPWAVEHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInUnprepareHeader(HWAVEIN h, LPWAVEHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInAddBuffer(HWAVEIN h, LPWAVEHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInStart(HWAVEIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInStop(HWAVEIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInReset(HWAVEIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInGetPosition(HWAVEIN h, LPMMTIME t, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInGetID(HWAVEIN h, LPUINT id) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI waveInMessage(HWAVEIN h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_INVALHANDLE; }

/* ---------------------------------------------------- MIDI input: none */

EXPORT UINT WINAPI midiInGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI midiInGetDevCapsA(UINT_PTR d, LPMIDIINCAPSA c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI midiInGetDevCapsW(UINT_PTR d, LPMIDIINCAPSW c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI midiInOpen(LPHMIDIIN h, UINT d, DWORD_PTR cb, DWORD_PTR i, DWORD fl)
{
    if (h)
        *h = NULL;
    return MMSYSERR_BADDEVICEID;
}
EXPORT MMRESULT WINAPI midiInClose(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInStart(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInStop(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInReset(HMIDIIN h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInPrepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInAddBuffer(HMIDIIN h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInGetID(HMIDIIN h, LPUINT id) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiInMessage(HMIDIIN h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_INVALHANDLE; }

/* ------------------------------------------- MIDI streams: not supported */

EXPORT MMRESULT WINAPI midiStreamOpen(LPHMIDISTRM h, LPUINT d, DWORD c, DWORD_PTR cb, DWORD_PTR i, DWORD fl)
{
    if (h)
        *h = NULL;
    return MMSYSERR_NODRIVER;
}
EXPORT MMRESULT WINAPI midiStreamClose(HMIDISTRM h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamOut(HMIDISTRM h, LPMIDIHDR p, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamPause(HMIDISTRM h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamRestart(HMIDISTRM h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamStop(HMIDISTRM h) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamPosition(HMIDISTRM h, LPMMTIME t, UINT n) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiStreamProperty(HMIDISTRM h, LPBYTE p, DWORD f) { return MMSYSERR_INVALHANDLE; }
EXPORT MMRESULT WINAPI midiConnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiDisconnect(HMIDI a, HMIDIOUT b, LPVOID r) { return MMSYSERR_NOTSUPPORTED; }

/* ------------------------------------------- auxiliary devices: none */

EXPORT UINT WINAPI auxGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI auxGetDevCapsA(UINT_PTR d, LPAUXCAPSA c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxGetDevCapsW(UINT_PTR d, LPAUXCAPSW c, UINT n) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxGetVolume(UINT d, LPDWORD v) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxSetVolume(UINT d, DWORD v) { return MMSYSERR_BADDEVICEID; }
EXPORT MMRESULT WINAPI auxOutMessage(UINT d, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_BADDEVICEID; }

/* ------------------------- joysticks: stage DX-4 (docs/directx/plan.md) */

EXPORT UINT WINAPI joyGetNumDevs(void) { return 0; }
EXPORT MMRESULT WINAPI joyGetDevCapsA(UINT_PTR d, LPJOYCAPSA c, UINT n) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyGetDevCapsW(UINT_PTR d, LPJOYCAPSW c, UINT n) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyGetPos(UINT d, LPJOYINFO j) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyGetPosEx(UINT d, LPJOYINFOEX j) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyGetThreshold(UINT d, LPUINT t) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joySetThreshold(UINT d, UINT t) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joySetCapture(HWND h, UINT d, UINT p, BOOL c) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyReleaseCapture(UINT d) { return MMSYSERR_NODRIVER; }
EXPORT MMRESULT WINAPI joyConfigChanged(DWORD f) { return MMSYSERR_NOERROR; }

/* ------------------- MCI: no devices (CD audio is an open question) */

EXPORT MCIERROR WINAPI mciSendCommandA(MCIDEVICEID id, UINT m, DWORD_PTR f, DWORD_PTR p)
{
    return m == MCI_OPEN ? MCIERR_DEVICE_NOT_INSTALLED : MCIERR_INVALID_DEVICE_ID;
}
EXPORT MCIERROR WINAPI mciSendCommandW(MCIDEVICEID id, UINT m, DWORD_PTR f, DWORD_PTR p)
{
    return mciSendCommandA(id, m, f, p);
}
EXPORT MCIERROR WINAPI mciSendStringA(LPCSTR cmd, LPSTR ret, UINT n, HWND cb)
{
    if (ret && n)
        ret[0] = 0;
    return MCIERR_DEVICE_NOT_INSTALLED;
}
EXPORT MCIERROR WINAPI mciSendStringW(LPCWSTR cmd, LPWSTR ret, UINT n, HWND cb)
{
    if (ret && n)
        ret[0] = 0;
    return MCIERR_DEVICE_NOT_INSTALLED;
}
EXPORT BOOL WINAPI mciGetErrorStringA(MCIERROR e, LPSTR b, UINT n)
{
    if (!b || !n)
        return FALSE;
    strncpy_(b, e == MCIERR_DEVICE_NOT_INSTALLED ? "The specified device is not installed." :
                "The specified command failed.", n);
    return TRUE;
}
EXPORT BOOL WINAPI mciGetErrorStringW(MCIERROR e, LPWSTR b, UINT n)
{
    char a[64];
    if (!b || !n || !mciGetErrorStringA(e, a, sizeof a))
        return FALSE;
    wide_from(b, a, n);
    return TRUE;
}
EXPORT MCIDEVICEID WINAPI mciGetDeviceIDA(LPCSTR n) { return 0; }
EXPORT MCIDEVICEID WINAPI mciGetDeviceIDW(LPCWSTR n) { return 0; }
EXPORT BOOL WINAPI mciSetYieldProc(MCIDEVICEID id, YIELDPROC p, DWORD d) { return FALSE; }
EXPORT YIELDPROC WINAPI mciGetYieldProc(MCIDEVICEID id, LPDWORD d) { return NULL; }
EXPORT HTASK WINAPI mciGetCreatorTask(MCIDEVICEID id) { return NULL; }
EXPORT BOOL WINAPI mciExecute(LPCSTR cmd) { return FALSE; }

/* ---------------------------------------- installable drivers: none */

EXPORT HDRVR WINAPI OpenDriver(LPCWSTR d, LPCWSTR s, LPARAM p) { return NULL; }
EXPORT HDRVR WINAPI OpenDriverA(LPCSTR d, LPCSTR s, LPARAM p) { return NULL; }
EXPORT LRESULT WINAPI CloseDriver(HDRVR h, LPARAM a, LPARAM b) { return 0; }
EXPORT LRESULT WINAPI SendDriverMessage(HDRVR h, UINT m, LPARAM a, LPARAM b) { return 0; }
EXPORT HMODULE WINAPI DrvGetModuleHandle(HDRVR h) { return NULL; }
EXPORT HMODULE WINAPI GetDriverModuleHandle(HDRVR h) { return NULL; }
EXPORT LRESULT WINAPI DefDriverProc(DWORD_PTR id, HDRVR h, UINT m, LPARAM a, LPARAM b)
{
    switch (m) {
    case DRV_LOAD: case DRV_FREE: case DRV_OPEN: case DRV_CLOSE:
    case DRV_ENABLE: case DRV_DISABLE:
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------- DLL */

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        BOOL (WINAPI *add)(void (WINAPI *)(void)) = (void *)kernel32("W98RW_AddIdleHook");
        if (add)
            add(idle_hook);
    }
    return TRUE;
}
