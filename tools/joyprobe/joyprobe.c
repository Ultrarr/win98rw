/* JOYPROBE.EXE - a game port joystick through WINMM and DirectInput, on
 * Windows 98 and win98rw (docs/directx/dinput.md, "Joysticks
 * against Windows 98 SE"):
 *
 *   first   what the joysticks are: joyGetDevCaps, what joyGetPosEx says
 *           to odd calls, the configuration in the registry, DirectInput's
 *           devices, objects and properties
 *   Space   one line of readings: joyGetPosEx scaled, raw and with the
 *           dead zone, joyGetPos, DirectInput's state in both versions of
 *           the format, and how long the reads take
 *   C       joySetCapture for 400 ms, all moves and then only those
 *           beyond the threshold: the messages
 *   A       DirectInput acquires the joystick again (it was unplugged)
 *   G       the static part again (another configuration)
 *   Esc     the end
 *
 * Whoever moves the stick (a person, or 86Box's automation) presses the
 * key when it is in place. The log is C:\JOYPROBE.LOG and the emulator
 * debug console. Times are clocks of the time stamp counter.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0700
#include <windows.h>
#include <initguid.h>
#include <dinput.h>
#include <mmsystem.h>
#include <mmddk.h>
#include "../../tests/lib/probe.h"

#define SAY(...) do { char s_[500]; wsprintfA(s_, __VA_ARGS__); note(s_); } while (0)
#define READS 16

typedef unsigned long long u64;
static inline u64 tsc(void)
{
    u64 t;
    __asm__ volatile ("rdtsc" : "=A"(t) :: "memory");
    return t;
}

static HWND win;
static LPDIRECTINPUTA di;
static LPDIRECTINPUTDEVICE2A joy;
static GUID guid;
static int found;
static DWORD msg_n[6], msg_w[6];
static LPARAM msg_l[6];

/* --------------------------------------------------- what is configured */

static void hexval(HKEY k, const char *name, DWORD type, const BYTE *b, DWORD n)
{
    char s[300];
    int p = wsprintfA(s, "    %s (%lu, %lu bytes):", name, type, n);
    if (type == REG_SZ)
        wsprintfA(s + p, " %s", (const char *)b);
    else
        for (DWORD i = 0; i + 4 <= n && p < 280; i += 4)
            p += wsprintfA(s + p, " %lx", *(const DWORD *)(b + i));
    note(s);
}

static void keys(HKEY root, const char *path, int depth)
{
    HKEY k;
    char name[128], sub[300];
    BYTE b[512];
    if (RegOpenKeyExA(root, path, 0, KEY_READ, &k))
        return;
    SAY("  %s", path);
    for (DWORD i = 0;; i++) {
        DWORD nn = sizeof name, n = sizeof b - 1, t;
        if (RegEnumValueA(k, i, name, &nn, NULL, &t, b, &n))
            break;
        b[n] = 0;
        hexval(k, name, t, b, n);
    }
    for (DWORD i = 0; depth && !RegEnumKeyA(k, i, name, sizeof name); i++) {
        wsprintfA(sub, "%s\\%s", path, name);
        keys(root, sub, depth - 1);
    }
    RegCloseKey(k);
}

static void caps(void)
{
    SAY("joyGetNumDevs %u", joyGetNumDevs());
    for (int id = -1; id < 3; id++) {
        JOYCAPSA c;
        memset(&c, 0, sizeof c);
        MMRESULT r = joyGetDevCapsA((UINT_PTR)id, &c, sizeof c);
        UINT th = 77;
        MMRESULT t = joyGetThreshold((UINT)id, &th);
        SAY("joyGetDevCaps(%d) %u: %x:%x '%s' key '%s' oem '%s'", id, r, c.wMid, c.wPid, c.szPname, c.szRegKey, c.szOEMVxD);
        SAY("  X %u-%u Y %u-%u Z %u-%u R %u-%u U %u-%u V %u-%u; buttons %u of %u, axes %u of %u, caps %x, period %u-%u; "
            "threshold %u: %u", c.wXmin, c.wXmax, c.wYmin, c.wYmax, c.wZmin, c.wZmax, c.wRmin, c.wRmax, c.wUmin, c.wUmax,
            c.wVmin, c.wVmax, c.wNumButtons, c.wMaxButtons, c.wNumAxes, c.wMaxAxes, c.wCaps, c.wPeriodMin, c.wPeriodMax, t, th);
    }
    JOYINFOEX e;
    JOYINFO i;
    memset(&e, 0, sizeof e);
    e.dwFlags = JOY_RETURNALL;
    MMRESULT a = joyGetPosEx(0, &e);
    e.dwSize = sizeof e;
    MMRESULT b = joyGetPosEx(1, &e), c = joyGetPosEx(2, &e), d = joyGetPosEx(16, &e);
    SAY("joyGetPosEx: size 0: %u; joystick 2: %u, 3: %u, 17: %u; joyGetPos of 1: %u, 2: %u, 3: %u, 17: %u", a, b, c, d,
        joyGetPos(0, &i), joyGetPos(1, &i), joyGetPos(2, &i), joyGetPos(16, &i));
    /* what stays untouched when it was not asked for */
    memset(&e, 0x55, sizeof e);
    e.dwSize = sizeof e;
    e.dwFlags = JOY_RETURNX;
    a = joyGetPosEx(0, &e);
    SAY("only X: %u flags %lx x %lu y %lx z %lx r %lx u %lx v %lx b %lx n %lx pov %lx", a, e.dwFlags, e.dwXpos, e.dwYpos,
        e.dwZpos, e.dwRpos, e.dwUpos, e.dwVpos, e.dwButtons, e.dwButtonNumber, e.dwPOV);
}

/* ---------------------------------------------------------- DirectInput */

static void guidtext(char *s, const GUID *g)
{
    wsprintfA(s, "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", g->Data1, g->Data2, g->Data3, g->Data4[0], g->Data4[1],
              g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

static BOOL CALLBACK on_dev(LPCDIDEVICEINSTANCEA d, LPVOID p)
{
    char a[40], b[40];
    guidtext(a, &d->guidInstance);
    guidtext(b, &d->guidProduct);
    SAY("  device type %lx '%s' / '%s' instance %s product %s usage %x:%x", d->dwDevType, d->tszInstanceName, d->tszProductName,
        a, b, d->wUsagePage, d->wUsage);
    if (p && !found++)
        guid = d->guidInstance;
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK on_obj(LPCDIDEVICEOBJECTINSTANCEA o, LPVOID p)
{
    SAY("  object ofs %lx type %lx flags %lx '%s' guid %lx usage %x:%x", o->dwOfs, o->dwType, o->dwFlags, o->tszName,
        o->guidType.Data1, o->wUsagePage, o->wUsage);
    return DIENUM_CONTINUE;
}

static void prop(const char *name, REFGUID g, DWORD how, DWORD obj)
{
    DIPROPRANGE r;
    memset(&r, 0, sizeof r);
    int range = g == DIPROP_RANGE;
    r.diph.dwSize = range ? sizeof r : sizeof(DIPROPDWORD);
    r.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    r.diph.dwObj = obj;
    r.diph.dwHow = how;
    HRESULT h = IDirectInputDevice2_GetProperty(joy, g, &r.diph);
    if (range)
        SAY("  %s(%lx): %lx, %ld to %ld", name, obj, h, r.lMin, r.lMax);
    else
        SAY("  %s(%lx): %lx, %ld", name, obj, h, r.lMin);
}

static void dinput(void)
{
    if (joy) {
        IDirectInputDevice2_Unacquire(joy);
        IDirectInputDevice2_Release(joy);
        joy = NULL;
    }
    found = 0;
    note("DirectInput, all joysticks:");
    IDirectInput_EnumDevices(di, DIDEVTYPE_JOYSTICK, on_dev, NULL, DIEDFL_ALLDEVICES);
    note("attached:");
    IDirectInput_EnumDevices(di, DIDEVTYPE_JOYSTICK, on_dev, &found, DIEDFL_ATTACHEDONLY);
    if (!found)
        return;
    LPDIRECTINPUTDEVICEA d;
    HRESULT h = IDirectInput_CreateDevice(di, &guid, &d, NULL);
    if (h) {
        SAY("CreateDevice %lx", h);
        return;
    }
    IDirectInputDevice_QueryInterface(d, &IID_IDirectInputDevice2A, (void **)&joy);
    IDirectInputDevice_Release(d);
    DIDEVCAPS c;
    c.dwSize = sizeof c;
    h = IDirectInputDevice2_GetCapabilities(joy, &c);
    SAY("GetCapabilities %lx: flags %lx type %lx axes %lu buttons %lu POVs %lu", h, c.dwFlags, c.dwDevType, c.dwAxes, c.dwButtons,
        c.dwPOVs);
    IDirectInputDevice2_EnumObjects(joy, on_obj, NULL, DIDFT_ALL);
    h = IDirectInputDevice2_SetDataFormat(joy, &c_dfDIJoystick);
    HRESULT l = IDirectInputDevice2_SetCooperativeLevel(joy, win, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    SAY("SetDataFormat %lx, SetCooperativeLevel %lx", h, l);
    prop("RANGE", DIPROP_RANGE, DIPH_BYOFFSET, DIJOFS_X);
    prop("RANGE", DIPROP_RANGE, DIPH_BYOFFSET, DIJOFS_Z);
    prop("RANGE", DIPROP_RANGE, DIPH_DEVICE, 0);
    prop("DEADZONE", DIPROP_DEADZONE, DIPH_BYOFFSET, DIJOFS_X);
    prop("SATURATION", DIPROP_SATURATION, DIPH_BYOFFSET, DIJOFS_X);
    prop("GRANULARITY", DIPROP_GRANULARITY, DIPH_BYOFFSET, DIJOFS_X);
    prop("CALIBRATIONMODE", DIPROP_CALIBRATIONMODE, DIPH_BYOFFSET, DIJOFS_X);
    prop("BUFFERSIZE", DIPROP_BUFFERSIZE, DIPH_DEVICE, 0);
    prop("AXISMODE", DIPROP_AXISMODE, DIPH_DEVICE, 0);
    prop("JOYSTICKID", DIPROP_JOYSTICKID, DIPH_DEVICE, 0);
    /* what a game sets: -1000 to 1000, a dead zone of 10 % */
    DIPROPRANGE r;
    r.diph.dwSize = sizeof r;
    r.diph.dwHeaderSize = sizeof r.diph;
    r.diph.dwObj = DIJOFS_Y;
    r.diph.dwHow = DIPH_BYOFFSET;
    r.lMin = -1000;
    r.lMax = 1000;
    h = IDirectInputDevice2_SetProperty(joy, DIPROP_RANGE, &r.diph);
    DIPROPDWORD z;
    z.diph = r.diph;
    z.diph.dwSize = sizeof z;
    z.dwData = 1000;
    HRESULT h2 = IDirectInputDevice2_SetProperty(joy, DIPROP_DEADZONE, &z.diph);
    z.dwData = 32;
    z.diph.dwObj = 0;
    z.diph.dwHow = DIPH_DEVICE;
    HRESULT h3 = IDirectInputDevice2_SetProperty(joy, DIPROP_BUFFERSIZE, &z.diph);
    SAY("Y -1000 to 1000: %lx, its dead zone 10 %%: %lx, a buffer of 32: %lx, Acquire %lx", h, h2, h3,
        IDirectInputDevice2_Acquire(joy));
}

/* -------------------------------------------------------- the readings */

static DWORD median(DWORD *v)
{
    for (int i = 1; i < READS; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) {
            DWORD t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
    return v[READS / 2];
}

static void pos(JOYINFOEX *e, DWORD flags, MMRESULT *r)
{
    memset(e, 0, sizeof *e);
    e->dwSize = sizeof *e;
    e->dwFlags = flags;
    *r = joyGetPosEx(0, e);
}

static void step(int n)
{
    JOYINFOEX e;
    JOYINFO i;
    MMRESULT r;
    DWORD t[READS], t2[READS], lo = 0xFFFFFFFF, hi = 0;
    for (int k = 0; k < READS; k++) {
        u64 a = tsc();
        pos(&e, JOY_RETURNALL, &r);
        t[k] = (DWORD)(tsc() - a);
        if (e.dwXpos < lo)
            lo = e.dwXpos;
        if (e.dwXpos > hi)
            hi = e.dwXpos;
    }
    SAY("STEP %d: posex %u x %lu y %lu z %lu r %lu u %lu v %lu buttons %lx/%lu pov %lx, x over %d reads %lu to %lu", n, r,
        e.dwXpos, e.dwYpos, e.dwZpos, e.dwRpos, e.dwUpos, e.dwVpos, e.dwButtons, e.dwButtonNumber, e.dwPOV, READS, lo, hi);
    pos(&e, JOY_RETURNALL | JOY_RETURNRAWDATA, &r);
    SAY("  raw %u x %lu y %lu z %lu r %lu buttons %lx", r, e.dwXpos, e.dwYpos, e.dwZpos, e.dwRpos, e.dwButtons);
    pos(&e, JOY_RETURNALL | JOY_RETURNCENTERED | JOY_USEDEADZONE, &r);
    SAY("  dead zone %u x %lu y %lu z %lu r %lu", r, e.dwXpos, e.dwYpos, e.dwZpos, e.dwRpos);
    memset(&i, 0, sizeof i);
    r = joyGetPos(0, &i);
    SAY("  pos %u x %u y %u z %u buttons %x", r, i.wXpos, i.wYpos, i.wZpos, i.wButtons);
    if (joy) {
        DIJOYSTATE s;
        HRESULT p = 0, g = 0;
        memset(&s, 0, sizeof s);
        g = IDirectInputDevice2_GetDeviceState(joy, sizeof s, &s);
        SAY("  DirectInput without Poll %lx x %ld y %ld buttons %x", g, s.lX, s.lY, s.rgbButtons[0]);
        for (int k = 0; k < READS; k++) {
            memset(&s, 0, sizeof s);
            u64 a = tsc();
            p = IDirectInputDevice2_Poll(joy);
            g = IDirectInputDevice2_GetDeviceState(joy, sizeof s, &s);
            t2[k] = (DWORD)(tsc() - a);
        }
        SAY("  DirectInput Poll %lx state %lx x %ld y %ld z %ld rx %ld ry %ld rz %ld pov %lx buttons %x %x %x %x", p, g, s.lX, s.lY,
            s.lZ, s.lRx, s.lRy, s.lRz, s.rgdwPOV[0], s.rgbButtons[0], s.rgbButtons[1], s.rgbButtons[2], s.rgbButtons[3]);
        DIDEVICEOBJECTDATA d[32];
        DWORD m = 32;
        g = IDirectInputDevice2_GetDeviceData(joy, sizeof d[0], d, &m, 0);
        char l[400];
        int c = wsprintfA(l, "  events %lx %lu:", g, m);
        for (DWORD k = 0; !(g & 0x80000000) && k < m && k < 12; k++)
            c += wsprintfA(l + c, " %lx=%ld", d[k].dwOfs, d[k].dwData);
        note(l);
        SAY("  clocks: joyGetPosEx %lu, Poll and GetDeviceState %lu", median(t), median(t2));
    } else
        SAY("  clocks: joyGetPosEx %lu", median(t));
    SAY("STEP %d done", n);
}

/* ------------------------------------------------------------- capture */

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int k = m == MM_JOY1MOVE ? 0 : m == MM_JOY1ZMOVE ? 1 : m == MM_JOY1BUTTONDOWN ? 2 : m == MM_JOY1BUTTONUP ? 3 : -1;
    if (k >= 0) {
        msg_n[k]++;
        msg_w[k] = (DWORD)wp;
        msg_l[k] = lp;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void run_for(DWORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    do {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(5);
    } while (GetTickCount() - t < ms);
}

static void capture(void)
{
    for (int changed = 0; changed < 2; changed++) {
        memset(msg_n, 0, sizeof msg_n);
        joySetThreshold(0, changed ? 1000 : 0);
        MMRESULT r = joySetCapture(win, 0, 20, changed), again = joySetCapture(win, 0, 20, changed);
        run_for(400);
        SAY("capture changed=%d: %u, again %u; moves %lu (w %lx l %lx), Z %lu (w %lx l %lx), down %lu (w %lx), up %lu (w %lx); "
            "release %u, again %u", changed, r, again, msg_n[0], msg_w[0], msg_l[0], msg_n[1], msg_w[1], msg_l[1], msg_n[2],
            msg_w[2], msg_n[3], msg_w[3], joyReleaseCapture(0), joyReleaseCapture(0));
    }
    joySetThreshold(0, 0);
    note("CAPTURE done");
}

static DWORD cap_flags(void)
{
    DIDEVCAPS c;
    c.dwSize = sizeof c;
    return IDirectInputDevice2_GetCapabilities(joy, &c) ? 0xFFFFFFFF : c.dwFlags;
}

static void all(void)
{
    HRESULT hr;
    caps();
    note("the registry:");
    keys(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\MediaResources\\Joystick", 3);
    keys(HKEY_CURRENT_USER, "System\\CurrentControlSet\\Control\\MediaResources\\Joystick", 3);
    keys(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\Winmm", 2);
    dinput();
    if (joy) {
        HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
        IDirectInputDevice2_Unacquire(joy);
        hr = IDirectInputDevice2_SetEventNotification(joy, ev);
        SAY("SetEventNotification %lx, GetCapabilities now flags %lx", hr, cap_flags());
        IDirectInputDevice2_SetEventNotification(joy, NULL);
        CloseHandle(ev);
        IDirectInputDevice2_Acquire(joy);
    }
    note("READY");
}

/* the key was pressed since the last look */
static int hit(int vk)
{
    static BYTE down[256];
    int d = GetAsyncKeyState(vk) < 0, was = down[vk];
    down[vk] = (BYTE)d;
    return d && !was;
}

void WINAPI start(void)
{
    if (!log_open("JOYPROBE", CREATE_ALWAYS))
        note("no log file");
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.lpszClassName = "JOYPROBE";
    c.hbrBackground = GetStockObject(WHITE_BRUSH);
    RegisterClassA(&c);
    win = CreateWindowA("JOYPROBE", "Joystick probe: Space, C, A, G, Esc", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 400, 100, NULL,
                        NULL, inst, NULL);
    HRESULT h = DirectInputCreateA(inst, 0x0500, &di, NULL);
    if (h) {
        SAY("DirectInputCreate %lx", h);
        ExitProcess(1);
    }
    all();
    for (int n = 1; !hit(VK_ESCAPE);) {
        run_for(10);
        if (hit(VK_SPACE))
            step(n++);
        if (hit('C'))
            capture();
        if (hit('G'))
            all();
        if (hit('A'))
            SAY("Acquire %lx", joy ? IDirectInputDevice2_Acquire(joy) : 0);
    }
    if (joy) {
        IDirectInputDevice2_Unacquire(joy);
        IDirectInputDevice2_Release(joy);
    }
    IDirectInput_Release(di);
    note("END");
    ExitProcess(0);
}
