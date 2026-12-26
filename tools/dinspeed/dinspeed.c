/* DINSPEED.EXE - what DirectInput's calls cost a game, on Windows 98 and
 * win98rw (docs/directx/dinput.md, "Speed against Windows 98 SE"):
 *
 *   make   the objects a game makes at its start: DINPUT.DLL loaded, the
 *          DirectInput object, the devices, their data format, level,
 *          buffer, Acquire, Unacquire, Release
 *   idle   GetDeviceState, GetDeviceData and Poll of the keyboard and
 *          the mouse, a thousand calls each, with nothing new
 *   input  the same while keys and the mouse come (the host sends them
 *          after the line "DINSPEED: input"): the calls that had news
 *   interrupt  what the mouse takes from a program that computes: its
 *          interrupt and the other threads it wakes (the cursor)
 *   event  SetEventNotification: how long after GetDeviceState of a second
 *          device has the news a thread waiting for the event has it too
 *          (0: before), and what waiting costs a program that computes
 *
 * Times are the processor's time stamp counter: nanoseconds under QEMU's
 * -icount, clocks on a machine. /8 measures DINPUT8.DLL. The log is
 * C:\DINSPEED.LOG and the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <initguid.h>
#include <dinput.h>
#include "../../tests/lib/probe.h"

#define SAY(...) do { char s_[300]; wsprintfA(s_, "DINSPEED: " __VA_ARGS__); note(s_); } while (0)
#define CALLS 1000
#define ROUNDS 16
#define NEWS 300
#define NEWS_MS 6000

typedef unsigned long long u64;
static inline u64 tsc(void)
{
    u64 t;
    __asm__ volatile ("rdtsc" : "=A"(t) :: "memory");
    return t;
}

static int is8;
static HWND win;
static void *di;                        /* IDirectInputA or IDirectInput8A: the methods used here are at the same places */
#define DI ((IDirectInputA *)di)
typedef IDirectInputDevice8A DEV;       /* DirectInput 3's devices have no Poll: asked for as version 2 */
static const char *const kind_name[2] = { "keyboard", "mouse" };

/* n times in order: a system's timer interrupt is in the worst ones only */
static void sort(DWORD *v, int n)
{
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) {
            DWORD t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
}

static void report(const char *what, const char *of, DWORD *v, int n)
{
    if (!n) {
        SAY("%s %s: none", what, of);
        return;
    }
    u64 sum = 0;
    for (int i = 0; i < n; i++)
        sum += v[i];
    DWORD mean = 0;                     /* sum / n without a 64-bit division */
    for (DWORD bit = 0x80000000u; bit; bit >>= 1)
        if ((u64)(mean | bit) * (DWORD)n <= sum)
            mean |= bit;
    sort(v, n);
    SAY("%s %s: median %lu mean %lu least %lu most %lu n %d", what, of, v[n / 2], mean, v[0], v[n - 1], n);
}

static HRESULT create(void)
{
    HMODULE m = LoadLibraryA(is8 ? "DINPUT8.DLL" : "DINPUT.DLL");
    if (is8) {
        HRESULT (WINAPI *f)(HINSTANCE, DWORD, REFIID, void **, IUnknown *) = (void *)GetProcAddress(m, "DirectInput8Create");
        return f ? f(GetModuleHandleA(NULL), 0x0800, &IID_IDirectInput8A, &di, NULL) : E_FAIL;
    }
    HRESULT (WINAPI *f)(HINSTANCE, DWORD, void **, IUnknown *) = (void *)GetProcAddress(m, "DirectInputCreateA");
    return f ? f(GetModuleHandleA(NULL), 0x0500, &di, NULL) : E_FAIL;
}

static HRESULT set_up(DEV *d, int kind, DWORD level, DWORD events)
{
    HRESULT r = IDirectInputDevice8_SetDataFormat(d, kind ? &c_dfDIMouse : &c_dfDIKeyboard);
    if (SUCCEEDED(r))
        r = IDirectInputDevice8_SetCooperativeLevel(d, win, level);
    DIPROPDWORD p = { { sizeof p, sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, events };
    if (SUCCEEDED(r) && events)
        r = IDirectInputDevice8_SetProperty(d, DIPROP_BUFFERSIZE, &p.diph);
    return r;
}

static DEV *new_dev(int kind)
{
    void *d1 = NULL, *d = NULL;
    HRESULT r = IDirectInput_CreateDevice(DI, kind ? &GUID_SysMouse : &GUID_SysKeyboard, (void *)&d1, NULL);
    if (is8 || FAILED(r))
        return d1;
    IUnknown_QueryInterface((IUnknown *)d1, &IID_IDirectInputDevice2A, &d);
    IUnknown_Release((IUnknown *)d1);
    return d;
}

static DEV *ready_dev(int kind, DWORD level, DWORD events)
{
    DEV *d = new_dev(kind);
    HRESULT r = d ? set_up(d, kind, level, events) : E_FAIL;
    if (SUCCEEDED(r))
        r = IDirectInputDevice8_Acquire(d);
    if (FAILED(r))
        SAY("%s level %lu: %lx", kind_name[kind], level, r);
    return d;
}

static BOOL CALLBACK count_dev(const DIDEVICEINSTANCEA *i, void *n)
{
    ++*(int *)n;
    return DIENUM_CONTINUE;
}

/* ================================================================= make */

static DWORD took[NEWS];
#define TIME(out, call) do { u64 t_ = tsc(); call; (out) = (DWORD)(tsc() - t_); } while (0)

/* what a level is good for: SetCooperativeLevel and Acquire of each */
static void part_levels(void)
{
    for (int k = 0; k < 2; k++)
        for (DWORD l = 1; l < 32; l++) {
            if ((l & 3) == 0 || (l & 3) == 3 || (l & 12) == 0 || (l & 12) == 12)
                continue;
            DEV *d = new_dev(k);
            IDirectInputDevice8_SetDataFormat(d, k ? &c_dfDIMouse : &c_dfDIKeyboard);
            HRESULT r = IDirectInputDevice8_SetCooperativeLevel(d, win, l);
            HRESULT q = IDirectInputDevice8_Acquire(d);
            SAY("level %s %lu: %lx, Acquire %lx", kind_name[k], l, r, q);
            IDirectInputDevice8_Release(d);
        }
}

static void part_make(void)
{
    static DWORD v[10][ROUNDS];
    static const char *const step[10] = {
        "CreateDevice", "SetDataFormat", "SetCooperativeLevel", "SetProperty", "Acquire", "first GetDeviceState",
        "Unacquire", "Acquire again", "GetCapabilities", "Release",
    };
    DWORD t;
    int n = 0;
    for (int i = 0; i < ROUNDS; i++) {
        IDirectInput_Release(DI);       /* the DLL stays */
        TIME(v[0][i], create());
    }
    report("make DirectInputCreate", "", v[0], ROUNDS);
    TIME(t, IDirectInput_EnumDevices(DI, 0, (void *)count_dev, &n, DIEDFL_ATTACHEDONLY));
    SAY("make EnumDevices first: %lu, %d devices", t, n);
    for (int i = 0; i < ROUNDS; i++)
        TIME(v[0][i], IDirectInput_EnumDevices(DI, 0, (void *)count_dev, &n, DIEDFL_ATTACHEDONLY));
    report("make EnumDevices", "", v[0], ROUNDS);
    for (int k = 0; k < 2; k++) {
        static BYTE st[256];
        for (int i = 0; i < ROUNDS; i++) {
            DEV *d;
            DIDEVCAPS c;
            c.dwSize = sizeof c;
            DIPROPDWORD p = { { sizeof p, sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, 32 };
            TIME(v[0][i], d = new_dev(k));
            TIME(v[1][i], IDirectInputDevice8_SetDataFormat(d, k ? &c_dfDIMouse : &c_dfDIKeyboard));
            TIME(v[2][i], IDirectInputDevice8_SetCooperativeLevel(d, win, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE));
            TIME(v[3][i], IDirectInputDevice8_SetProperty(d, DIPROP_BUFFERSIZE, &p.diph));
            TIME(v[4][i], IDirectInputDevice8_Acquire(d));
            TIME(v[5][i], IDirectInputDevice8_GetDeviceState(d, k ? sizeof(DIMOUSESTATE) : 256, st));
            TIME(v[6][i], IDirectInputDevice8_Unacquire(d));
            TIME(v[7][i], IDirectInputDevice8_Acquire(d));
            TIME(v[8][i], IDirectInputDevice8_GetCapabilities(d, &c));
            TIME(v[9][i], IDirectInputDevice8_Release(d));
            pump();
        }
        for (int s = 0; s < 10; s++) {
            char w[40];
            wsprintfA(w, "make %s", step[s]);
            report(w, kind_name[k], v[s], ROUNDS);
        }
    }
}

/* ================================================================= idle */

/* one call of kind w on device d: 0 state, 1 data, 2 Poll; the events it got, seq the newest one's number */
static int look(DEV *d, int kind, int w, HRESULT *r, DWORD *seq)
{
    static BYTE st[256];
    DIDEVICEOBJECTDATA ev[32];
    if (w == 2) {
        *r = IDirectInputDevice8_Poll(d);
        return 0;
    }
    if (w == 1) {
        DWORD n = 32;
        *r = IDirectInputDevice8_GetDeviceData(d, is8 ? sizeof ev[0] : sizeof(DIDEVICEOBJECTDATA_DX3), ev, &n, 0);
        if (*r == DI_OK && n)
            *seq = (is8 ? &ev[n - 1] : (DIDEVICEOBJECTDATA *)((DIDEVICEOBJECTDATA_DX3 *)ev + n - 1))->dwSequence;
        return (int)n;
    }
    *r = IDirectInputDevice8_GetDeviceState(d, kind ? sizeof(DIMOUSESTATE) : 256, st);
    return 0;
}

static const char *const call_name[3] = { "GetDeviceState", "GetDeviceData", "Poll" };
static const struct { DWORD level; const char *name; } levels[3] = {
    { DISCL_FOREGROUND | DISCL_NONEXCLUSIVE, "foreground" }, { DISCL_BACKGROUND | DISCL_NONEXCLUSIVE, "background" },
    { DISCL_FOREGROUND | DISCL_EXCLUSIVE, "exclusive" },
};

static void part_idle(void)
{
    for (int k = 0; k < 2; k++)
        for (int l = 0; l < 3; l++) {
            DEV *d = ready_dev(k, levels[l].level, 32);
            for (int w = 0; w < 3; w++) {
                char of[40];
                HRESULT r = 0;
                DWORD seq;
                look(d, k, w, &r, &seq);
                look(d, k, w, &r, &seq);
                /* rounds of 50 calls: most have no interrupt in them */
                for (int i = 0; i < CALLS / 50; i++) {
                    u64 t = tsc();
                    for (int j = 0; j < 50; j++)
                        look(d, k, w, &r, &seq);
                    took[i] = (DWORD)(tsc() - t) / 50;
                }
                wsprintfA(of, "%s %s (%lx)", kind_name[k], levels[l].name, r);
                char wh[40];
                wsprintfA(wh, "idle %s", call_name[w]);
                report(wh, of, took, CALLS / 50);
            }
            IDirectInputDevice8_Release(d);
            pump();
        }
}

/* ================================================================ input */

static int same(const BYTE *a, const BYTE *b, int n)
{
    while (n && *a == *b)
        a++, b++, n--;
    return !n;
}

static void part_input(void)
{
    SAY("input");
    for (int k = 0; k < 2; k++)
        for (int w = 0; w < 2; w++) {
            DEV *d = ready_dev(k, levels[0].level, 64);
            DWORD size = k ? sizeof(DIMOUSESTATE) : 256, t0 = GetTickCount(), polls = 0;
            int n = 0;
            static BYTE st[256], was[256];
            memset(was, 0, sizeof was);
            while (n < NEWS && GetTickCount() - t0 < NEWS_MS) {
                HRESULT r;
                DWORD seq;
                u64 t = tsc();
                int news;
                if (w) {
                    news = look(d, k, 1, &r, &seq);
                } else {
                    r = IDirectInputDevice8_GetDeviceState(d, size, st);
                    news = -1;
                }
                DWORD c = (DWORD)(tsc() - t);
                if (news < 0) {
                    news = !same(st, was, (int)size);
                    memcpy(was, st, sizeof was);
                }
                if (r == DI_OK && news)
                    took[n++] = c;
                for (int i = 0; i < 2000; i++)      /* the game's work */
                    __asm__ volatile ("");
                if (!(++polls & 63))
                    pump();
            }
            char wh[40];
            wsprintfA(wh, "input %s", call_name[w]);
            report(wh, kind_name[k], took, n);
            IDirectInputDevice8_Release(d);
            pump();
        }
}

/* ============================================================ interrupt */

/* The time that interrupts take from a program in ms: what is missing
 * between two looks at the clock. n: the device's events meanwhile. */
static u64 taken(DEV *d, DWORD ms, int *n)
{
    u64 sum = 0;
    HRESULT r;
    DWORD seq;
    *n = 0;
    for (DWORD t0 = GetTickCount(); GetTickCount() - t0 < ms;) {
        u64 a = tsc();
        for (int i = 0; i < 2000; i++) {
            u64 b = tsc();
            if (b - a > 400)
                sum += b - a;
            a = b;
        }
        *n += look(d, 1, 1, &r, &seq);
    }
    return sum;
}

/* What a mouse step costs in the interrupt: part of GetDeviceData's work
 * may be done there. With the timer's share, quiet, taken off. */
static u64 quiet_time;
static void part_interrupt(int input)
{
    int n;
    DEV *d = ready_dev(1, levels[0].level, 64);
    u64 t = taken(d, 2000, &n);
    IDirectInputDevice8_Release(d);
    if (!input)
        quiet_time = t;
    else if (n)
        SAY("interrupt mouse: %lu for %d events, without input %lu", (DWORD)(t - quiet_time), n, (DWORD)quiet_time);
}

/* ================================================================ event */

static HANDLE ev;
static volatile u64 ev_at;
static volatile LONG ev_seq, ev_stop;

static DWORD WINAPI waiter(void *p)
{
    DEV *d = p;
    while (WaitForSingleObject(ev, INFINITE) == WAIT_OBJECT_0 && !ev_stop) {
        HRESULT r;
        DWORD seq = 0;
        while (look(d, 1, 1, &r, &seq) == 32) ;
        if (!seq)
            continue;
        ev_at = tsc();
        ev_seq = (LONG)seq;
    }
    return 0;
}

/* how much a program computes in ms */
static DWORD work(DWORD ms)
{
    DWORD n = 0, t = GetTickCount(), s;
    while ((s = GetTickCount()) == t) ;
    while (GetTickCount() - s < ms)
        n++;
    return n;
}

static void part_event(void)
{
    static DWORD late[NEWS];
    DWORD tid, alone = work(2000);
    ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    DEV *d = new_dev(1);
    set_up(d, 1, levels[0].level, 64);
    HRESULT r = IDirectInputDevice8_SetEventNotification(d, ev);
    r = SUCCEEDED(r) ? IDirectInputDevice8_Acquire(d) : r;
    HANDLE t = CreateThread(NULL, 0, waiter, d, 0, &tid);
    DWORD beside = work(2000);
    SAY("event work alone %lu, beside a device with an event %lu (%lx)", alone, beside, r);
    for (int prio = 0; prio < 2; prio++) {
        SetThreadPriority(t, prio ? THREAD_PRIORITY_TIME_CRITICAL : THREAD_PRIORITY_NORMAL);
        DEV *s = ready_dev(1, levels[0].level, 64);
        int n = 0;
        DWORD t0 = GetTickCount();
        SAY("input events");
        while (n < 60 && GetTickCount() - t0 < NEWS_MS) {
            HRESULT q;
            DWORD seq = 0;
            u64 a = tsc();
            if (!look(s, 1, 1, &q, &seq))
                continue;
            while ((LONG)(ev_seq - seq) < 0 && tsc() - a < 100000000) ;
            late[n++] = (LONG)(ev_seq - seq) < 0 ? 100000000 : ev_at > a ? (DWORD)(ev_at - a) : 0;
            pump();
        }
        report("event", prio ? "time critical" : "normal", late, n);
        IDirectInputDevice8_Release(s);
    }
    ev_stop = 1;
    SetEvent(ev);
    WaitForSingleObject(t, 2000);
    IDirectInputDevice8_Release(d);
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    const char *c = GetCommandLineA();
    log_open("DINSPEED", CREATE_ALWAYS);
    for (is8 = 0; *c; c++)
        if (*c == '/' && c[1] == '8')
            is8 = 1;
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "DinSpeed";
    RegisterClassA(&wc);
    for (DWORD t = GetTickCount(); GetTickCount() - t < 6000; Sleep(20))
        pump();                         /* the shell comes up */
    win = CreateWindowExA(0, "DinSpeed", "DINSPEED", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, NULL, NULL,
                          wc.hInstance, NULL);
    SetForegroundWindow(win);
    for (int i = 0; i < 50; i++) {
        pump();
        Sleep(10);
    }
    HRESULT r;
    DWORD t;
    TIME(t, r = create());
    SAY("make first DirectInput%s: %lu (%lx)", is8 ? "8" : "", t, r);
    if (SUCCEEDED(r)) {
        part_levels();
        part_make();
        part_idle();
        part_interrupt(0);
        part_input();
        part_interrupt(1);
        part_event();
        IDirectInput_Release(DI);
    }
    note("DINSPEED done");
    ExitProcess(0);
}
