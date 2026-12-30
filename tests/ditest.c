/* DITEST.EXE - DirectInput checks for win98rw's DINPUT.DLL and DINPUT8.DLL
 * (stage DX-4): creation and versions, interfaces, enumeration, the
 * keyboard and mouse objects, data formats, properties, cooperative
 * levels, then real input: scripts/qemu-input.py sees "DITEST: input
 * keys" and "DITEST: input mouse" on the debug console and types keys and
 * moves the mouse through the QEMU monitor (sendkey, mouse_move,
 * mouse_button). Checked: immediate and buffered data, sequence numbers
 * and times, event notification, a DirectInput 8 action map, the
 * exclusive mouse, losing the foreground; the same keys as USER32's
 * window messages and GetAsyncKeyState. Joysticks: QEMU has no game
 * port, so a joystick is configured in the registry as the control panel
 * does it and must show in WINMM and DirectInput as not plugged in.
 *
 * "DITEST /T" runs the checks and exits (code = failed check, 0 = pass);
 * the input steps wait at most 20 s each. Without /T (interactive.img,
 * real hardware) it shows the keys, the mouse and the first joystick live
 * until Esc.
 * On Windows 98 it writes DITEST.LOG instead of the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <mmsystem.h>
#include <mmddk.h>
#include "../common/joy.h"
#define TEST "DITEST"
#define TEST_SCREEN
#include "lib/test.h"

/* dinput.h declares these only for DIRECTINPUT_VERSION < 0x0800 */
HRESULT WINAPI DirectInputCreateA(HINSTANCE, DWORD, LPDIRECTINPUTA *, LPUNKNOWN);
HRESULT WINAPI DirectInputCreateEx(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);

static HWND win, win2;
static HINSTANCE inst;

static ULONG refs(void *iface)
{
    IUnknown *u = iface;
    IUnknown_AddRef(u);
    return IUnknown_Release(u);
}

/* the window messages of t_keys' keys */
static int msg_a_down, msg_a_repeat, msg_a_up, msg_shift, msg_right_ext;
static char typed[64];
static WPARAM last_sc, last_wmsz;
static int n_enter, n_exit, n_moving, n_sizing;
static POINT out_at;                    /* a pixel of the outline, (x + y) even: inverted */
static COLORREF out_px[4];             /* it and its right neighbour before, then during */
static int ntyped;

static int same(const GUID *a, const GUID *b)
{
    const char *p = (const char *)a, *q = (const char *)b;
    for (int i = 0; i < 16; i++)
        if (p[i] != q[i])
            return 0;
    return 1;
}

/* ------------------------------------------------------ enumeration */

static int n_kbd, n_mouse, n_other;

static BOOL CALLBACK on_dev(LPCDIDEVICEINSTANCEA d, LPVOID ref)
{
    (void)ref;
    if (same(&d->guidInstance, &GUID_SysKeyboard)) {
        n_kbd++;
        CHECK(GET_DIDEVICE_TYPE(d->dwDevType) == DIDEVTYPE_KEYBOARD, "keyboard type %x", (unsigned)d->dwDevType);
    } else if (same(&d->guidInstance, &GUID_SysMouse)) {
        n_mouse++;
        CHECK(GET_DIDEVICE_TYPE(d->dwDevType) == DIDEVTYPE_MOUSE, "mouse type %x", (unsigned)d->dwDevType);
    } else {
        n_other++;
    }
    CHECK(d->dwSize == sizeof(DIDEVICEINSTANCEA), "instance size %u", (unsigned)d->dwSize);
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK on_dev8(LPCDIDEVICEINSTANCEA d, LPVOID ref)
{
    (void)ref;
    if (same(&d->guidInstance, &GUID_SysKeyboard)) {
        n_kbd++;
        CHECK(GET_DIDEVICE_TYPE(d->dwDevType) == DI8DEVTYPE_KEYBOARD, "DI8 keyboard type %x", (unsigned)d->dwDevType);
    } else if (same(&d->guidInstance, &GUID_SysMouse)) {
        n_mouse++;
        CHECK(GET_DIDEVICE_TYPE(d->dwDevType) == DI8DEVTYPE_MOUSE, "DI8 mouse type %x", (unsigned)d->dwDevType);
    }
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK on_stop(LPCDIDEVICEINSTANCEA d, LPVOID ref)
{
    (void)d;
    (*(int *)ref)++;
    return DIENUM_STOP;
}

static int n_objs, n_axes, n_buttons;

static BOOL CALLBACK on_obj(LPCDIDEVICEOBJECTINSTANCEA o, LPVOID ref)
{
    (void)ref;
    n_objs++;
    if (o->dwType & DIDFT_AXIS)
        n_axes++;
    if (o->dwType & DIDFT_BUTTON)
        n_buttons++;
    return DIENUM_CONTINUE;
}

/* ---------------------------------------------- static checks */

static IDirectInputA *di;
static IDirectInput8A *di8;
static IDirectInputDeviceA *kbd, *mouse;
static IDirectInputDevice8A *kbd8;

static void t_create(void)
{
    IDirectInputA *d = NULL;
    HR(DirectInputCreateA(NULL, 0x0700, &d, NULL), DIERR_INVALIDPARAM);
    HR(DirectInputCreateA(inst, 0x0900, &d, NULL), DIERR_OLDDIRECTINPUTVERSION);
    HR(DirectInputCreateA(inst, 0x0200, &d, NULL), DIERR_BETADIRECTINPUTVERSION);
    HR(DirectInputCreateA(inst, 0, &d, NULL), DIERR_NOTINITIALIZED);
    HR(DirectInputCreateA(inst, 0x0300, &d, NULL), DI_OK);
    IDirectInput2A *d2 = NULL;
    HR(IDirectInput_QueryInterface(d, &IID_IDirectInput2A, (void **)&d2), DI_OK);
    IDirectInput7W *d7w = NULL;
    HR(IDirectInput_QueryInterface(d, &IID_IDirectInput7W, (void **)&d7w), DI_OK);
    IDirectInput8A *bad = NULL;
    HR(IDirectInput_QueryInterface(d, &IID_IDirectInput8A, (void **)&bad), E_NOINTERFACE);
    CHECK(refs(d) == 3, "references %u", (unsigned)refs(d));
    IDirectInput7_Release(d7w);
    IDirectInput2_Release(d2);
    CHECK(IDirectInput_Release(d) == 0, "last release");
    void *dx = NULL;
    HR(DirectInputCreateEx(inst, 0x0700, &IID_IDirectInput7A, &dx, NULL), DI_OK);
    IUnknown_Release((IUnknown *)dx);
    HR(DirectInput8Create(inst, 0x0700, &IID_IDirectInput8A, (void **)&dx, NULL), DIERR_BETADIRECTINPUTVERSION);
    HR(DirectInput8Create(inst, 0x0800, &IID_IDirectInputA, (void **)&dx, NULL), DIERR_NOINTERFACE);
    HR(DirectInput8Create(inst, 0x0800, &IID_IDirectInput8A, (void **)&di8, NULL), DI_OK);
    HR(DirectInputCreateA(inst, 0x0700, &di, NULL), DI_OK);
    note("creation and versions: ok");
}

static void t_enum(void)
{
    HR(IDirectInput_EnumDevices(di, 0, on_dev, NULL, DIEDFL_ALLDEVICES), DI_OK);
    CHECK(n_kbd == 1 && n_mouse == 1, "devices: %d keyboards, %d mice", n_kbd, n_mouse);
    n_kbd = n_mouse = 0;
    HR(IDirectInput_EnumDevices(di, DIDEVTYPE_KEYBOARD, on_dev, NULL, DIEDFL_ATTACHEDONLY), DI_OK);
    CHECK(n_kbd == 1 && n_mouse == 0, "keyboards only: %d %d", n_kbd, n_mouse);
    int stops = 0;
    HR(IDirectInput_EnumDevices(di, 0, on_stop, &stops, 0), DI_OK);
    CHECK(stops == 1, "DIENUM_STOP: %d calls", stops);
    HR(IDirectInput_EnumDevices(di, 9, on_dev, NULL, 0), DIERR_INVALIDPARAM);
    n_kbd = n_mouse = 0;
    HR(IDirectInput8_EnumDevices(di8, DI8DEVCLASS_ALL, on_dev8, NULL, DIEDFL_ATTACHEDONLY), DI_OK);
    CHECK(n_kbd == 1 && n_mouse == 1, "DI8 devices: %d keyboards, %d mice", n_kbd, n_mouse);
    n_kbd = n_mouse = 0;
    HR(IDirectInput8_EnumDevices(di8, DI8DEVCLASS_POINTER, on_dev8, NULL, 0), DI_OK);
    CHECK(n_kbd == 0 && n_mouse == 1, "DI8 pointers: %d %d", n_kbd, n_mouse);
    HR(IDirectInput_GetDeviceStatus(di, &GUID_SysKeyboard), DI_OK);
    note("enumeration: ok");
}

static void t_keyboard(void)
{
    HR(IDirectInput_CreateDevice(di, &GUID_SysKeyboard, &kbd, NULL), DI_OK);
    IDirectInputDevice2A *k2 = NULL;
    HR(IDirectInputDevice_QueryInterface(kbd, &IID_IDirectInputDevice2A, (void **)&k2), DI_OK);
    HR(IDirectInputDevice2_Poll(k2), DIERR_NOTACQUIRED);
    IDirectInputDevice2_Release(k2);
    DIDEVCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c + 4;
    HR(IDirectInputDevice_GetCapabilities(kbd, &c), DIERR_INVALIDPARAM);
    c.dwSize = sizeof c;
    HR(IDirectInputDevice_GetCapabilities(kbd, &c), DI_OK);
    CHECK((c.dwFlags & DIDC_ATTACHED) && c.dwButtons >= 101 && !c.dwAxes, "keyboard caps %x %u %u",
          (unsigned)c.dwFlags, (unsigned)c.dwButtons, (unsigned)c.dwAxes);
    n_objs = n_axes = n_buttons = 0;
    HR(IDirectInputDevice_EnumObjects(kbd, on_obj, NULL, DIDFT_ALL), DI_OK);
    CHECK(n_objs == (int)c.dwButtons && n_buttons == n_objs, "keyboard objects %d buttons %d", n_objs, n_buttons);
    DIDEVICEOBJECTINSTANCEA oi;
    memset(&oi, 0, sizeof oi);
    oi.dwSize = sizeof oi;
    HR(IDirectInputDevice_GetObjectInfo(kbd, &oi, DIK_A, DIPH_BYOFFSET), DI_OK);
    CHECK(oi.dwOfs == DIK_A && same(&oi.guidType, &GUID_Key) && oi.tszName[0] == 'A', "object A: %u %s",
          (unsigned)oi.dwOfs, oi.tszName);
    HR(IDirectInputDevice_GetObjectInfo(kbd, &oi, DIK_RIGHT, DIPH_BYOFFSET), DI_OK);
    CHECK(DIDFT_GETINSTANCE(oi.dwType) == DIK_RIGHT, "object Right: type %x", (unsigned)oi.dwType);
    HR(IDirectInputDevice_Acquire(kbd), DIERR_INVALIDPARAM);           /* no data format */
    DIDATAFORMAT f = c_dfDIKeyboard;
    f.dwSize = 20;
    HR(IDirectInputDevice_SetDataFormat(kbd, &f), DIERR_INVALIDPARAM);
    HR(IDirectInputDevice_SetDataFormat(kbd, &c_dfDIKeyboard), DI_OK);
    HR(IDirectInputDevice_SetCooperativeLevel(kbd, win, DISCL_EXCLUSIVE | DISCL_BACKGROUND), DIERR_UNSUPPORTED);
    HR(IDirectInputDevice_SetCooperativeLevel(kbd, NULL, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND), DIERR_INVALIDPARAM);
    HR(IDirectInputDevice_SetCooperativeLevel(kbd, win, DISCL_NONEXCLUSIVE | DISCL_EXCLUSIVE), DIERR_INVALIDPARAM);
    HR(IDirectInputDevice_SetCooperativeLevel(kbd, win, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND), DI_OK);
    BYTE keys[256];
    HR(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys), DIERR_NOTACQUIRED);
    DIPROPDWORD p;
    p.diph.dwSize = sizeof p;
    p.diph.dwHeaderSize = sizeof p.diph;
    p.diph.dwObj = 0;
    p.diph.dwHow = DIPH_DEVICE;
    HR(IDirectInputDevice_GetProperty(kbd, DIPROP_BUFFERSIZE, &p.diph), DI_OK);
    CHECK(p.dwData == 0, "default buffer size %u", (unsigned)p.dwData);
    DIDEVICEOBJECTDATA od[4];
    DWORD n = 4;
    p.dwData = 32;
    HR(IDirectInputDevice_SetProperty(kbd, DIPROP_BUFFERSIZE, &p.diph), DI_OK);
    p.diph.dwHeaderSize = 8;
    HR(IDirectInputDevice_SetProperty(kbd, DIPROP_BUFFERSIZE, &p.diph), DIERR_INVALIDPARAM);
    p.diph.dwHeaderSize = sizeof p.diph;
    HR(IDirectInputDevice_Acquire(kbd), DI_OK);
    HR(IDirectInputDevice_Acquire(kbd), DI_NOEFFECT);
    HR(IDirectInputDevice_SetProperty(kbd, DIPROP_BUFFERSIZE, &p.diph), DIERR_ACQUIRED);
    HR(IDirectInputDevice_SetDataFormat(kbd, &c_dfDIKeyboard), DIERR_ACQUIRED);
    HR(IDirectInputDevice_GetDeviceState(kbd, 255, keys), DIERR_INVALIDPARAM);
    HR(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys), DI_OK);
    int down = 0;
    for (int i = 0; i < 256; i++)
        down += keys[i] != 0;
    CHECK(down == 0, "%d keys down at the start", down);
    HR(IDirectInputDevice_GetDeviceData(kbd, 12, od, &n, 0), DIERR_INVALIDPARAM);
    n = 4;
    HR(IDirectInputDevice_GetDeviceData(kbd, sizeof od[0], od, &n, 0), DI_OK);
    CHECK(n == 0, "%u events at the start", (unsigned)n);
    note("keyboard objects, formats, properties: ok");
}

static void t_mouse_static(void)
{
    HR(IDirectInput_CreateDevice(di, &GUID_SysMouse, &mouse, NULL), DI_OK);
    DIDEVCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof(DIDEVCAPS_DX3);
    HR(IDirectInputDevice_GetCapabilities(mouse, &c), DI_OK);
    CHECK(c.dwAxes == 3 && c.dwButtons == 3, "mouse caps %u axes %u buttons", (unsigned)c.dwAxes, (unsigned)c.dwButtons);
    n_objs = n_axes = n_buttons = 0;
    HR(IDirectInputDevice_EnumObjects(mouse, on_obj, NULL, DIDFT_AXIS), DI_OK);
    CHECK(n_objs == 3 && n_axes == 3, "mouse axes %d", n_axes);
    HR(IDirectInputDevice_SetDataFormat(mouse, &c_dfDIMouse2), DI_OK);
    DIPROPDWORD p;
    p.diph.dwSize = sizeof p;
    p.diph.dwHeaderSize = sizeof p.diph;
    p.diph.dwObj = 0;
    p.diph.dwHow = DIPH_DEVICE;
    HR(IDirectInputDevice_GetProperty(mouse, DIPROP_AXISMODE, &p.diph), DI_OK);
    CHECK(p.dwData == DIPROPAXISMODE_REL, "mouse axis mode %u", (unsigned)p.dwData);
    p.diph.dwObj = DIMOFS_Z;
    p.diph.dwHow = DIPH_BYOFFSET;
    HR(IDirectInputDevice_GetProperty(mouse, DIPROP_GRANULARITY, &p.diph), DI_OK);
    CHECK(p.dwData == WHEEL_DELTA, "wheel granularity %u", (unsigned)p.dwData);
    DIPROPRANGE r;
    r.diph.dwSize = sizeof r;
    r.diph.dwHeaderSize = sizeof r.diph;
    r.diph.dwObj = DIMOFS_X;
    r.diph.dwHow = DIPH_BYOFFSET;
    HR(IDirectInputDevice_GetProperty(mouse, DIPROP_RANGE, &r.diph), DI_OK);
    CHECK(r.lMin == DIPROPRANGE_NOMIN && r.lMax == DIPROPRANGE_NOMAX, "mouse range %d %d", (int)r.lMin, (int)r.lMax);
    r.lMin = 0;
    r.lMax = 100;
    HR(IDirectInputDevice_SetProperty(mouse, DIPROP_RANGE, &r.diph), DIERR_UNSUPPORTED);
    p.diph.dwObj = 0;
    p.diph.dwHow = DIPH_DEVICE;
    p.dwData = 64;
    HR(IDirectInputDevice_SetProperty(mouse, DIPROP_BUFFERSIZE, &p.diph), DI_OK);
    HR(IDirectInputDevice_SetCooperativeLevel(mouse, win, DISCL_EXCLUSIVE | DISCL_BACKGROUND), DIERR_UNSUPPORTED);
    HR(IDirectInputDevice_SetCooperativeLevel(mouse, win, DISCL_EXCLUSIVE | DISCL_FOREGROUND), DI_OK);
    note("mouse objects, formats, properties: ok");
}

/* A DirectX 3 program's mouse format: its dinput.h had 8-bit instances,
 * so "any instance" is 0000FF00h (Fallout's c_dfDIMouse). DirectX 3 takes
 * it, from DirectX 5 on FFh is a real instance the mouse does not have. */
static void t_dx3_format(void)
{
    static DIOBJECTDATAFORMAT o[7] = {
        { &GUID_XAxis, 0, 0x0000FF03, 0 }, { &GUID_YAxis, 4, 0x0000FF03, 0 },
        { &GUID_ZAxis, 8, 0x8000FF03, 0 }, { NULL, 12, 0x0000FF0C, 0 }, { NULL, 13, 0x0000FF0C, 0 },
        { NULL, 14, 0x8000FF0C, 0 }, { NULL, 15, 0x8000FF0C, 0 },
    };
    DIDATAFORMAT f = { sizeof f, sizeof o[0], DIDF_RELAXIS, 16, 7, o };
    IDirectInputA *d = NULL;
    IDirectInputDeviceA *m = NULL;
    HR(DirectInputCreateA(inst, 0x0300, &d, NULL), DI_OK);
    HR(IDirectInput_CreateDevice(d, &GUID_SysMouse, &m, NULL), DI_OK);
    HR(IDirectInputDevice_SetDataFormat(m, &f), DI_OK);
    IDirectInputDevice_Release(m);
    IDirectInput_Release(d);
    HR(DirectInputCreateA(inst, 0x0500, &d, NULL), DI_OK);
    HR(IDirectInput_CreateDevice(d, &GUID_SysMouse, &m, NULL), DI_OK);
    HR(IDirectInputDevice_SetDataFormat(m, &f), DIERR_INVALIDPARAM);
    IDirectInputDevice_Release(m);
    IDirectInput_Release(d);
    note("DirectX 3 data format: ok");
}

/* the DI8 keyboard with an action map: A and Right */
#define ACT_A 7
#define ACT_RIGHT 9
static DIACTIONA acts[2];
static DIACTIONFORMATA af;

static void t_actions(void)
{
    HR(IDirectInput8_CreateDevice(di8, &GUID_SysKeyboard, &kbd8, NULL), DI_OK);
    memset(acts, 0, sizeof acts);
    acts[0].uAppData = ACT_A;
    acts[0].dwSemantic = DIKEYBOARD_A;
    acts[0].lptszActionName = "A";
    acts[1].uAppData = ACT_RIGHT;
    acts[1].dwSemantic = DIKEYBOARD_RIGHT;
    acts[1].lptszActionName = "Right";
    memset(&af, 0, sizeof af);
    af.dwSize = sizeof af;
    af.dwActionSize = sizeof(DIACTIONA);
    af.dwDataSize = 8;
    af.dwNumActions = 2;
    af.rgoAction = acts;
    af.dwGenre = 0x01000000;   /* DIVIRTUAL_DRIVING_RACE */
    af.dwBufferSize = 16;
    HR(IDirectInputDevice8_BuildActionMap(kbd8, &af, NULL, 0), DI_OK);
    CHECK(acts[0].dwHow == DIAH_DEFAULT && same(&acts[0].guidInstance, &GUID_SysKeyboard) &&
          DIDFT_GETINSTANCE(acts[1].dwObjID) == DIK_RIGHT, "action map: how %x obj %x", (unsigned)acts[0].dwHow,
          (unsigned)acts[1].dwObjID);
    HR(IDirectInputDevice8_SetActionMap(kbd8, &af, NULL, 0), DI_OK);
    HR(IDirectInputDevice8_SetCooperativeLevel(kbd8, win, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND), DI_OK);
    HR(IDirectInputDevice8_Acquire(kbd8), DI_OK);
    HR(IDirectInput8_ConfigureDevices(di8, NULL, NULL, 0, NULL), DIERR_UNSUPPORTED);
    note("DirectInput 8 action map: ok");
}

/* ---------------------------------------------------------- real input */

static void t_keys(void)
{
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    IDirectInputDevice_Unacquire(kbd);
    HR(IDirectInputDevice_SetEventNotification(kbd, ev), DI_OK);
    HR(IDirectInputDevice_Acquire(kbd), DI_OK);
    note("input keys");
    /* qemu-input.py: sendkey a 1000, sendkey shift-b, sendkey right */
    static const BYTE want[8][2] = {
        { DIK_A, 0x80 }, { DIK_A, 0 }, { DIK_LSHIFT, 0x80 }, { DIK_B, 0x80 }, { DIK_B, 0 }, { DIK_LSHIFT, 0 },
        { DIK_RIGHT, 0x80 }, { DIK_RIGHT, 0 },
    };
    int got = 0, saw_held = 0, signalled = 0, saw_async = 0;
    msg_a_down = msg_a_repeat = msg_a_up = msg_shift = msg_right_ext = ntyped = 0;
    DWORD last_seq = 0, last_t = 0, t0 = GetTickCount();
    while (got < 8 && GetTickCount() - t0 < 20000) {
        if (WaitForSingleObject(ev, 50) == WAIT_OBJECT_0)
            signalled++;
        pump();
        BYTE keys[256];
        HR(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys), DI_OK);
        if (keys[DIK_A] == 0x80 && got == 1)
            saw_held = 1;
        if (got == 1 && (GetAsyncKeyState('A') & 0x8000))
            saw_async = 1;
        DIDEVICEOBJECTDATA od[8];
        DWORD n = 8;
        HRESULT r = IDirectInputDevice_GetDeviceData(kbd, sizeof od[0], od, &n, 0);
        CHECK(r == DI_OK, "GetDeviceData %x", (unsigned)r);
        for (DWORD i = 0; i < n; i++) {
            note("key %x %x at %u, sequence %u", (unsigned)od[i].dwOfs, (unsigned)od[i].dwData,
                 (unsigned)od[i].dwTimeStamp, (unsigned)od[i].dwSequence);
            CHECK(got < 8 && od[i].dwOfs == want[got][0] && (od[i].dwData & 0x80) == want[got][1],
                  "event %d: key %x %x, want %x %x", got, (unsigned)od[i].dwOfs, (unsigned)od[i].dwData,
                  got < 8 ? want[got][0] : 0, got < 8 ? want[got][1] : 0);
            CHECK(od[i].dwSequence > last_seq && od[i].dwTimeStamp >= last_t, "sequence/time order");
            CHECK(od[i].dwTimeStamp - t0 < 30000, "time stamp %u, start %u", (unsigned)od[i].dwTimeStamp,
                  (unsigned)t0);
            last_seq = od[i].dwSequence;
            last_t = od[i].dwTimeStamp;
            got++;
        }
    }
    CHECK(got == 8, "%d of 8 key events came", got);
    CHECK(saw_held, "A held down not seen by GetDeviceState");
    CHECK(signalled > 0, "the notification event was never set");
    /* and the window's messages: A repeats while held (the keyboard's
     * delay and speed), WM_CHAR a and B, Shift on its own, the grey Right
     * as an extended key; GetAsyncKeyState saw A down without a message */
    for (int i = 0; i < 10; i++) {
        pump();
        Sleep(20);
    }
    typed[ntyped] = 0;
    note("messages: A down %d, repeats %d, up %d, Shift %d, Right %d, typed \"%s\"", msg_a_down, msg_a_repeat,
         msg_a_up, msg_shift, msg_right_ext, typed);
    CHECK(msg_a_down == 1 && msg_a_repeat >= 3 && msg_a_up == 1, "WM_KEYDOWN/WM_KEYUP of A held for a second");
    CHECK(ntyped >= 4 && typed[0] == 'a' && typed[ntyped - 1] == 'B', "WM_CHAR: \"%s\"", typed);
    CHECK(msg_shift == 1 && msg_right_ext == 1, "Shift and the grey Right");
    CHECK(saw_async, "GetAsyncKeyState('A') while A was held");
    /* the same keys through the DI8 action map: A, A up, Right, Right up */
    DIDEVICEOBJECTDATA od[16];
    DWORD n = 16;
    HR(IDirectInputDevice8_GetDeviceData(kbd8, sizeof od[0], od, &n, 0), DI_OK);
    CHECK(n == 4, "%u events through the action map", (unsigned)n);
    CHECK(od[0].uAppData == ACT_A && od[0].dwOfs == 0 && od[0].dwData == 0x80 && od[2].uAppData == ACT_RIGHT &&
          od[2].dwOfs == 4, "action events %u/%u %u/%u", (unsigned)od[0].uAppData, (unsigned)od[0].dwOfs,
          (unsigned)od[2].uAppData, (unsigned)od[2].dwOfs);
    IDirectInputDevice_Unacquire(kbd);
    HR(IDirectInputDevice_SetEventNotification(kbd, NULL), DI_OK);
    CloseHandle(ev);
    note("keys: ok (%d notifications)", signalled);
}

static POINT cursor_before_mouse;

static void t_mouse(void)
{
    HR(IDirectInputDevice_Acquire(mouse), DI_OK);
    DIMOUSESTATE2 ms;
    HR(IDirectInputDevice_GetDeviceState(mouse, sizeof ms, &ms), DI_OK);
    GetCursorPos(&cursor_before_mouse);
    note("input mouse");
    /* qemu-input.py: mouse_move 10 20, mouse_move -5 0, mouse_button 1,
     * mouse_button 0, mouse_move 0 0 1 (the wheel away from the user) */
    LONG sx = 0, sy = 0, sz = 0, bx = 0, by = 0;
    int down = 0, up = 0;
    DWORD t0 = GetTickCount();
    while ((sx != 5 || sy != 20 || !down || !up || !sz) && GetTickCount() - t0 < 20000) {
        pump();
        Sleep(20);
        DIDEVICEOBJECTDATA od[16];
        DWORD n = 16;
        HR(IDirectInputDevice_GetDeviceData(mouse, sizeof od[0], od, &n, 0), DI_OK);
        for (DWORD i = 0; i < n; i++) {
            switch (od[i].dwOfs) {
            case DIMOFS_X: sx += (LONG)od[i].dwData; break;
            case DIMOFS_Y: sy += (LONG)od[i].dwData; break;
            case DIMOFS_Z: sz += (LONG)od[i].dwData; break;
            case DIMOFS_BUTTON0:
                if (od[i].dwData & 0x80) down++;
                else if (down) up++;
                break;
            }
        }
        HR(IDirectInputDevice_GetDeviceState(mouse, sizeof ms, &ms), DI_OK);
        bx += ms.lX;
        by += ms.lY;
    }
    note("mouse: buffered x %d y %d wheel %d, button down %d up %d; state x %d y %d", (int)sx, (int)sy, (int)sz,
         down, up, (int)bx, (int)by);
    CHECK(sx == 5 && sy == 20 && bx == 5 && by == 20, "mouse movement");
    CHECK(down == 1 && up == 1, "left button");
    CHECK(sz == WHEEL_DELTA, "wheel");
    /* exclusive: a second exclusive acquire of the mouse fails */
    IDirectInputDeviceA *m2 = NULL;
    HR(IDirectInput_CreateDevice(di, &GUID_SysMouse, &m2, NULL), DI_OK);
    HR(IDirectInputDevice_SetDataFormat(m2, &c_dfDIMouse), DI_OK);
    HR(IDirectInputDevice_SetCooperativeLevel(m2, win, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND), DI_OK);
    HR(IDirectInputDevice_Acquire(m2), DI_OK);                 /* non-exclusive goes with it */
    IDirectInputDevice_Release(m2);
    note("mouse: ok");
}

/* another window comes to the front: the foreground devices lose their
 * input, the background one keeps it */
static void t_foreground(void)
{
    HR(IDirectInputDevice_Acquire(kbd), DI_OK);
    win2 = CreateWindowExA(0, "ditest", "DITEST 2", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 160, 100, NULL, NULL,
                           inst, NULL);
    SetForegroundWindow(win2);
    pump();
    BYTE keys[256];
    HR(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys), DIERR_INPUTLOST);
    HR(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys), DIERR_NOTACQUIRED);
    HR(IDirectInputDevice_Acquire(kbd), DIERR_OTHERAPPHASPRIO);
    DIMOUSESTATE ms;
    HR(IDirectInputDevice_GetDeviceState(mouse, sizeof ms, &ms), DIERR_INPUTLOST);
    HR(IDirectInputDevice8_GetDeviceState(kbd8, 8, keys), DI_OK);
    SetForegroundWindow(win);
    pump();
    HR(IDirectInputDevice_Acquire(kbd), DI_OK);
    note("foreground: ok");
}

static void t_release(void)
{
    CHECK(IDirectInputDevice8_Release(kbd8) == 0, "DI8 keyboard release");
    CHECK(IDirectInput8_Release(di8) == 0, "DI8 release");
    CHECK(IDirectInputDevice_Release(mouse) == 0, "mouse release");
    CHECK(IDirectInputDevice_Release(kbd) == 0, "keyboard release");
    CHECK(IDirectInput_Release(di) == 0, "DirectInput release");
}

/* ---------------------------------------------------------- joysticks */

static int n_joy;
static GUID joy_guid;
static DWORD joy_type;

static BOOL CALLBACK on_joy(LPCDIDEVICEINSTANCEA d, LPVOID ref)
{
    (void)ref;
    if (!n_joy++) {
        joy_guid = d->guidInstance;
        joy_type = d->dwDevType;
    }
    return DIENUM_CONTINUE;
}

static int count_joys(IDirectInputA *d, DWORD flags)
{
    n_joy = 0;
    HR(IDirectInput_EnumDevices(d, DIDEVTYPE_JOYSTICK, on_joy, NULL, flags), DI_OK);
    return n_joy;
}

static int joy_reg(const JOYREGHWCONFIG *c)
{
    HKEY k;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, JOY_REG_CURRENT, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL))
        return 0;
    LONG r = c ? RegSetValueExA(k, "Joystick1Configuration", 0, REG_BINARY, (const BYTE *)c, sizeof *c)
               : RegDeleteValueA(k, "Joystick1Configuration");
    RegCloseKey(k);
    joyConfigChanged(0);
    return r == 0;
}

/* A configured joystick can be opened even when it is unplugged. */
static void joystick_status(MMRESULT pos)
{
    IDirectInputDeviceA *j = NULL;
    HRESULT status = pos == JOYERR_NOERROR ? DI_OK :
                     pos == JOYERR_UNPLUGGED ? DI_NOTATTACHED : DIERR_DEVICENOTREG;
    HR(IDirectInput_GetDeviceStatus(di, &GUID_Joystick), status);
    HR(IDirectInput_CreateDevice(di, &GUID_Joystick, &j, NULL), pos == JOYERR_PARMS ? DIERR_DEVICENOTREG : DI_OK);
    if (j)
        IDirectInputDevice_Release(j);
}

static void t_joystick(void)
{
    JOYCAPSA jc;
    JOYINFOEX ji;
    CHECK(joyGetNumDevs() == 16, "joyGetNumDevs %u", joyGetNumDevs());
    memset(&ji, 0, sizeof ji);
    ji.dwSize = sizeof ji;
    ji.dwFlags = JOY_RETURNALL;
    MMRESULT pos = joyGetPosEx(0, &ji);
    if (on_w98rw)
        joystick_status(pos);
    /* The interactive display must also start with a saved joystick
     * unplugged. Only /T on an empty setup may install a test device. */
    if (!test_mode || !on_w98rw || pos == JOYERR_NOERROR || pos == JOYERR_UNPLUGGED) {
        note("joystick 1: %u, %d DirectInput joysticks attached", pos, count_joys(di, DIEDFL_ATTACHEDONLY));
        return;
    }
    CHECK(pos == JOYERR_PARMS, "no joystick configured, no port: %u", pos);
    CHECK(joyGetDevCapsA(0, &jc, sizeof jc) == JOYERR_PARMS, "caps without a joystick");
    CHECK(joyGetDevCapsA((UINT_PTR)-1, &jc, sizeof jc) == JOYERR_NOERROR && !lstrcmpA(jc.szRegKey, JOY_REG_DRIVER),
          "registry key %s", jc.szRegKey);
    CHECK(count_joys(di, DIEDFL_ALLDEVICES) == 0, "DirectInput joysticks without one: %d", n_joy);

    /* a 3-axis, 4-button joystick as the control panel writes it */
    JOYREGHWCONFIG c;
    memset(&c, 0, sizeof c);
    c.hws.dwFlags = JOY_HWS_HASZ;
    c.hws.dwNumButtons = 4;
    c.dwUsageSettings = JOY_US_PRESENT;
    c.dwType = JOY_HW_3A_4B_GENERIC;
    c.hwv.dwCalFlags = JOY_ISCAL_XY | JOY_ISCAL_Z;
    CHECK(joy_reg(&c), "write the configuration");
    memset(&jc, 0, sizeof jc);
    HR(joyGetDevCapsA(0, &jc, sizeof jc), JOYERR_NOERROR);
    CHECK(jc.wNumAxes == 3 && jc.wNumButtons == 4 && (jc.wCaps & JOYCAPS_HASZ) && !(jc.wCaps & JOYCAPS_HASR) &&
          jc.wXmax == 65535 && !jc.wRmax && !lstrcmpA(jc.szPname, "3-axis, 4-button joystick"),
          "caps %u axes %u buttons %x %s", jc.wNumAxes, jc.wNumButtons, jc.wCaps, jc.szPname);
    JOYCAPSW jw;
    HR(joyGetDevCapsW(0, &jw, sizeof jw), JOYERR_NOERROR);
    CHECK(jw.wNumAxes == 3 && jw.szPname[0] == '3' && jw.szRegKey[0] == 'm', "caps W");
    CHECK(joyGetDevCapsA(1, &jc, sizeof jc) == JOYERR_PARMS, "joystick 2 (the port's second stick is used)");
    pos = joyGetPosEx(0, &ji);
    CHECK(pos == JOYERR_UNPLUGGED && ji.dwPOV == 0xFFFFFFFF, "configured, not plugged in");
    joystick_status(pos);
    JOYINFO jo;
    CHECK(joyGetPos(0, &jo) == JOYERR_UNPLUGGED, "joyGetPos unplugged");
    ji.dwSize = 20;
    CHECK(joyGetPosEx(0, &ji) == MMSYSERR_INVALPARAM, "JOYINFOEX size");
    ji.dwSize = sizeof ji;
    CHECK(joyGetPosEx(16, &ji) == JOYERR_PARMS, "joystick 17");
    UINT th = 0;
    CHECK(joySetThreshold(0, 500) == JOYERR_NOERROR && joyGetThreshold(0, &th) == JOYERR_NOERROR && th == 500,
          "threshold %u", th);
    CHECK(joySetCapture(win, 0, 50, TRUE) == JOYERR_UNPLUGGED, "capture unplugged");

    /* DirectInput sees it, not attached */
    CHECK(count_joys(di, DIEDFL_ALLDEVICES) == 1, "DirectInput joysticks %d", n_joy);
    CHECK(GET_DIDEVICE_SUBTYPE(joy_type) == DIDEVTYPEJOYSTICK_TRADITIONAL && joy_guid.Data1 == GUID_Joystick.Data1,
          "joystick type %x", (unsigned)joy_type);
    CHECK(count_joys(di, DIEDFL_ATTACHEDONLY) == 0, "attached joysticks %d", n_joy);
    HR(IDirectInput_GetDeviceStatus(di, &joy_guid), DI_NOTATTACHED);
    IDirectInputDeviceA *j = NULL;
    HR(IDirectInput_CreateDevice(di, &joy_guid, &j, NULL), DI_OK);
    if (!j)
        return;
    DIDEVCAPS dc;
    memset(&dc, 0, sizeof dc);
    dc.dwSize = sizeof dc;
    HR(IDirectInputDevice_GetCapabilities(j, &dc), DI_OK);
    CHECK(dc.dwAxes == 3 && dc.dwButtons == 4 && !dc.dwPOVs && (dc.dwFlags & DIDC_POLLEDDEVICE) &&
          !(dc.dwFlags & DIDC_ATTACHED), "joystick caps %u %u %x", (unsigned)dc.dwAxes, (unsigned)dc.dwButtons,
          (unsigned)dc.dwFlags);
    n_objs = n_axes = n_buttons = 0;
    HR(IDirectInputDevice_EnumObjects(j, on_obj, NULL, DIDFT_ALL), DI_OK);
    CHECK(n_objs == 7 && n_axes == 3 && n_buttons == 4, "joystick objects %d %d %d", n_objs, n_axes, n_buttons);
    HR(IDirectInputDevice_SetDataFormat(j, &c_dfDIJoystick), DI_OK);
    DIPROPRANGE r = { { sizeof r, sizeof(DIPROPHEADER), DIJOFS_X, DIPH_BYOFFSET }, -1000, 1000 };
    HR(IDirectInputDevice_SetProperty(j, DIPROP_RANGE, &r.diph), DI_OK);
    r.lMin = r.lMax = 0;
    HR(IDirectInputDevice_GetProperty(j, DIPROP_RANGE, &r.diph), DI_OK);
    CHECK(r.lMin == -1000 && r.lMax == 1000, "range %d %d", (int)r.lMin, (int)r.lMax);
    DIPROPDWORD p = { { sizeof p, sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, 0 };
    HR(IDirectInputDevice_GetProperty(j, DIPROP_JOYSTICKID, &p.diph), DI_OK);
    CHECK(p.dwData == 0, "joystick id %u", (unsigned)p.dwData);
    HR(IDirectInputDevice_SetCooperativeLevel(j, win, DISCL_EXCLUSIVE | DISCL_BACKGROUND), DI_OK);
    r.diph.dwHow = DIPH_DEVICE;
    HR(IDirectInputDevice_GetProperty(j, DIPROP_RANGE, &r.diph), E_NOTIMPL);
    p.diph.dwHow = DIPH_BYOFFSET;
    HR(IDirectInputDevice_GetProperty(j, DIPROP_DEADZONE, &p.diph), DI_OK);
    CHECK(p.dwData == 500, "dead zone %u", (unsigned)p.dwData);
    p.diph.dwObj = DIJOFS_Z;
    HR(IDirectInputDevice_GetProperty(j, DIPROP_DEADZONE, &p.diph), DI_OK);
    CHECK(p.dwData == 0, "the throttle's dead zone %u", (unsigned)p.dwData);
    p.diph.dwObj = 0;
    p.diph.dwHow = DIPH_DEVICE;
    p.dwData = 16;
    HR(IDirectInputDevice_SetProperty(j, DIPROP_BUFFERSIZE, &p.diph), DI_POLLEDDEVICE);
    /* as on Windows 98 SE: acquired all the same, lost at each Poll */
    HR(IDirectInputDevice_Acquire(j), DI_OK);
    DIJOYSTATE js;
    HR(IDirectInputDevice_GetDeviceState(j, sizeof js, &js), DI_OK);
    CHECK(js.rgdwPOV[0] == 0xFFFFFFFF && js.rgdwPOV[3] == 0xFFFFFFFF && !js.rglSlider[1], "no hat: %x",
          (unsigned)js.rgdwPOV[0]);
    IDirectInputDevice2A *j2 = NULL;
    HR(IDirectInputDevice_QueryInterface(j, &IID_IDirectInputDevice2A, (void **)&j2), DI_OK);
    if (j2) {
        HR(IDirectInputDevice2_Poll(j2), (HRESULT)DIERR_INPUTLOST);
        HR(IDirectInputDevice2_Poll(j2), (HRESULT)DIERR_INPUTLOST);
        IDirectInputDevice2_Release(j2);
    }
    HR(IDirectInputDevice_GetDeviceState(j, sizeof js, &js), (HRESULT)DIERR_INPUTLOST);
    HR(IDirectInputDevice_Unacquire(j), DI_NOEFFECT);
    CHECK(IDirectInputDevice_Release(j) == 0, "joystick release");
    HR(IDirectInput_CreateDevice(di, &GUID_Joystick, &j, NULL), DI_OK);
    if (j)
        IDirectInputDevice_Release(j);
    n_joy = 0;
    HR(IDirectInput8_EnumDevices(di8, DI8DEVCLASS_GAMECTRL, on_joy, NULL, DIEDFL_ALLDEVICES), DI_OK);
    CHECK(n_joy == 1 && GET_DIDEVICE_TYPE(joy_type) == DI8DEVTYPE_JOYSTICK, "DI8 game controllers %d type %x", n_joy,
          (unsigned)joy_type);

    CHECK(joy_reg(NULL), "remove the configuration");
    CHECK(joyGetDevCapsA(0, &jc, sizeof jc) == JOYERR_PARMS, "removed");
    note("joysticks (no device attached): ok");
}

/* ------------------------------------------------------ interactive */

static char line1[128], line2[128], line3[128];

/* USER32's cursor, from the same mouse as DirectInput's (the kernel's
 * PS/2 driver without a DOS mouse driver): stood still while DirectInput
 * had the mouse exclusively (t_mouse), and follows it now. qemu-input.py:
 * mouse_move 10 20, mouse_move -5 0. Enable level 1 for this check so
 * only the first move doubles. GUITEST 213 covers the SE defaults. */
static void t_cursor(void)
{
    IDirectInputDevice_Unacquire(mouse);
    POINT p0, p;
    GetCursorPos(&p0);
    CHECK(p0.x == cursor_before_mouse.x && p0.y == cursor_before_mouse.y,
          "the cursor moved (%d, %d -> %d, %d) while DirectInput had the mouse",
          (int)cursor_before_mouse.x, (int)cursor_before_mouse.y, (int)p0.x, (int)p0.y);
    int saved[3], params[3] = { 6, 10, 1 };
    CHECK(SystemParametersInfoA(SPI_GETMOUSE, 0, saved, 0), "read mouse thresholds");
    CHECK(SystemParametersInfoA(SPI_SETMOUSE, 0, params, 0), "enable mouse acceleration");
    note("input cursor");
    DWORD t0 = GetTickCount();
    do {
        pump();
        Sleep(20);
        GetCursorPos(&p);
    } while ((p.x - p0.x != 15 || p.y - p0.y != 40) && GetTickCount() - t0 < 20000);
    CHECK(SystemParametersInfoA(SPI_SETMOUSE, 0, saved, 0), "restore mouse thresholds");
    note("cursor: %d, %d -> %d, %d", (int)p0.x, (int)p0.y, (int)p.x, (int)p.y);
    CHECK(p.x - p0.x == 15 && p.y - p0.y == 40, "the cursor did not follow the mouse");
    note("cursor: ok");
}

/* moving and sizing (USER32's SC_MOVE and SC_SIZE loop): the mouse
 * drags the caption, then the bottom right corner (qemu-input.py's steps
 * "drag" and "size": left button down, two moves, up); the keyboard
 * moves the window (Move in the system menu: arrows, Enter) with the
 * outline, and Esc puts it back */
static void wait_exit(int n)
{
    DWORD t0 = GetTickCount();
    while (n_exit < n && GetTickCount() - t0 < 20000) {
        pump();
        Sleep(20);
    }
}

static void t_drag(void)
{
    RECT r0, r;
    POINT p0, p;
    SystemParametersInfoA(SPI_SETDRAGFULLWINDOWS, TRUE, NULL, 0);
    SetForegroundWindow(win);
    GetWindowRect(win, &r0);
    SetCursorPos(r0.left + 120, r0.top + GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CYCAPTION) / 2);
    pump();
    GetCursorPos(&p0);
    CHECK(SendMessageA(win, WM_NCHITTEST, 0, MAKELPARAM(p0.x, p0.y)) == HTCAPTION, "the pointer is not on the caption");
    n_enter = n_exit = n_moving = n_sizing = 0;
    note("input drag");
    wait_exit(1);
    GetCursorPos(&p);
    GetWindowRect(win, &r);
    note("drag: pointer %d, %d -> %d, %d, window %d, %d -> %d, %d", (int)p0.x, (int)p0.y, (int)p.x, (int)p.y,
         (int)r0.left, (int)r0.top, (int)r.left, (int)r.top);
    CHECK(n_enter == 1 && n_exit == 1, "WM_ENTERSIZEMOVE %d, WM_EXITSIZEMOVE %d", n_enter, n_exit);
    CHECK(last_sc == SC_MOVE + HTCAPTION, "WM_SYSCOMMAND %x, want SC_MOVE + HTCAPTION", (unsigned)last_sc);
    CHECK(n_moving >= 1, "no WM_MOVING");
    CHECK(p.x != p0.x && r.left - r0.left == p.x - p0.x && r.top - r0.top == p.y - p0.y,
          "the window did not follow the pointer");
    CHECK(r.right - r.left == r0.right - r0.left && r.bottom - r.top == r0.bottom - r0.top, "moving sized the window");

    /* the bottom right corner */
    r0 = r;
    SetCursorPos(r0.right - 2, r0.bottom - 2);
    pump();
    GetCursorPos(&p0);
    CHECK(SendMessageA(win, WM_NCHITTEST, 0, MAKELPARAM(p0.x, p0.y)) == HTBOTTOMRIGHT, "the pointer is not on the corner");
    n_enter = n_exit = n_moving = n_sizing = 0;
    note("input size");
    wait_exit(1);
    GetCursorPos(&p);
    GetWindowRect(win, &r);
    note("size: %d x %d -> %d x %d", (int)(r0.right - r0.left), (int)(r0.bottom - r0.top),
         (int)(r.right - r.left), (int)(r.bottom - r.top));
    CHECK(last_sc == SC_SIZE + WMSZ_BOTTOMRIGHT, "WM_SYSCOMMAND %x, want SC_SIZE + WMSZ_BOTTOMRIGHT", (unsigned)last_sc);
    CHECK(n_sizing >= 1 && last_wmsz == WMSZ_BOTTOMRIGHT, "WM_SIZING %d, edge %d", n_sizing, (int)last_wmsz);
    CHECK(r.left == r0.left && r.top == r0.top && r.right - r0.right == p.x - p0.x && r.bottom - r0.bottom == p.y - p0.y,
          "the corner did not follow the pointer");

    /* the keyboard, with the outline: 3 steps right, 1 down, Enter */
    SystemParametersInfoA(SPI_SETDRAGFULLWINDOWS, FALSE, NULL, 0);
    BOOL full = TRUE;
    SystemParametersInfoA(SPI_GETDRAGFULLWINDOWS, 0, &full, 0);
    CHECK(!full, "SPI_SETDRAGFULLWINDOWS FALSE did not hold");
    r0 = r;
    n_enter = n_exit = n_moving = 0;
    out_at.x = r0.left + 24 + 40; out_at.y = r0.top + 8 + 1;
    out_at.x += (out_at.x + out_at.y) & 1;
    HDC dc = GetDC(NULL);
    out_px[0] = GetPixel(dc, out_at.x, out_at.y);
    out_px[1] = GetPixel(dc, out_at.x + 1, out_at.y);
    ReleaseDC(NULL, dc);
    PostMessageA(win, WM_SYSCOMMAND, SC_MOVE, 0);
    keybd_event(VK_RIGHT, 0x4D, 0, 0);
    keybd_event(VK_RIGHT, 0x4D, 0, 0);
    keybd_event(VK_RIGHT, 0x4D, 0, 0);
    keybd_event(VK_DOWN, 0x50, 0, 0);
    keybd_event(VK_RETURN, 0x1C, 0, 0);
    wait_exit(1);
    GetWindowRect(win, &r);
    note("keys: window %d, %d -> %d, %d", (int)r0.left, (int)r0.top, (int)r.left, (int)r.top);
    CHECK(n_exit == 1 && n_moving == 4, "keyboard move: WM_EXITSIZEMOVE %d, WM_MOVING %d", n_exit, n_moving);
    CHECK(r.left - r0.left == 24 && r.top - r0.top == 8, "the keyboard did not move the window");
    note("outline: %x %x -> %x %x", (unsigned)out_px[0], (unsigned)out_px[1], (unsigned)out_px[2], (unsigned)out_px[3]);
    CHECK(out_px[2] != out_px[0] && out_px[3] == out_px[1], "no half-tone outline where the window goes");

    /* Esc: back where it was */
    r0 = r;
    n_exit = 0;
    PostMessageA(win, WM_SYSCOMMAND, SC_MOVE, 0);
    keybd_event(VK_LEFT, 0x4B, 0, 0);
    keybd_event(VK_ESCAPE, 0x01, 0, 0);
    wait_exit(1);
    GetWindowRect(win, &r);
    CHECK(n_exit == 1 && EqualRect(&r, &r0), "Esc did not put the window back");
    SystemParametersInfoA(SPI_SETDRAGFULLWINDOWS, TRUE, NULL, 0);
    note("drag: ok");
}

static void live(void)
{
    IDirectInputDevice_Unacquire(kbd);  /* the checks leave them acquired */
    IDirectInputDevice_Unacquire(mouse);
    HR(IDirectInputDevice_SetCooperativeLevel(kbd, win, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND), DI_OK);
    HR(IDirectInputDevice_Acquire(kbd), DI_OK);
    IDirectInputDevice_SetCooperativeLevel(mouse, win, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
    IDirectInputDevice_Acquire(mouse);
    LONG x = 0, y = 0, z = 0;
    IDirectInputDeviceA *j = NULL;
    IDirectInputDevice2A *j2 = NULL;
    if (count_joys(di, DIEDFL_ATTACHEDONLY) && SUCCEEDED(IDirectInput_CreateDevice(di, &joy_guid, &j, NULL))) {
        IDirectInputDevice_SetDataFormat(j, &c_dfDIJoystick);
        IDirectInputDevice_Acquire(j);
        IDirectInputDevice_QueryInterface(j, &IID_IDirectInputDevice2A, (void **)&j2);
    }
    for (;;) {
        pump();
        Sleep(30);
        BYTE keys[256];
        DIMOUSESTATE2 ms;
        if (FAILED(IDirectInputDevice_GetDeviceState(kbd, sizeof keys, keys)))
            break;
        if (keys[DIK_ESCAPE])
            break;
        memset(&ms, 0, sizeof ms);
        IDirectInputDevice_GetDeviceState(mouse, sizeof ms, &ms);
        x += ms.lX; y += ms.lY; z += ms.lZ;
        int n = wsprintfA(line1, "Keys down:");
        for (int i = 0; i < 256 && n < 110; i++)
            if (keys[i])
                n += wsprintfA(line1 + n, " %02X", i);
        wsprintfA(line2, "Mouse x %d y %d wheel %d buttons %d%d%d  (Esc ends)", (int)x, (int)y, (int)z,
                  ms.rgbButtons[0] ? 1 : 0, ms.rgbButtons[1] ? 1 : 0, ms.rgbButtons[2] ? 1 : 0);
        DIJOYSTATE js;
        memset(&js, 0, sizeof js);
        if (j2 && SUCCEEDED(IDirectInputDevice2_Poll(j2)) &&
            SUCCEEDED(IDirectInputDevice_GetDeviceState(j, sizeof js, &js)))
            wsprintfA(line3, "Joystick x %d y %d z %d rz %d buttons %d%d%d%d", (int)js.lX, (int)js.lY, (int)js.lZ,
                      (int)js.lRz, js.rgbButtons[0] ? 1 : 0, js.rgbButtons[1] ? 1 : 0, js.rgbButtons[2] ? 1 : 0,
                      js.rgbButtons[3] ? 1 : 0);
        else
            wsprintfA(line3, "No joystick (Control Panel, Game controllers)");
        HDC dc = GetDC(win);
        RECT rc = { 0, 0, 480, 66 };
        FillRect(dc, &rc, GetStockObject(WHITE_BRUSH));
        TextOutA(dc, 4, 4, line1, lstrlenA(line1));
        TextOutA(dc, 4, 24, line2, lstrlenA(line2));
        TextOutA(dc, 4, 44, line3, lstrlenA(line3));
        ReleaseDC(win, dc);
    }
    if (j2)
        IDirectInputDevice2_Release(j2);
    if (j)
        IDirectInputDevice_Release(j);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_SYSCOMMAND:
        if (h == win)
            last_sc = wp;
        break;
    case WM_APP: {                      /* inside the keyboard move: the outline */
        HDC dc = GetDC(NULL);
        out_px[2] = GetPixel(dc, out_at.x, out_at.y);
        out_px[3] = GetPixel(dc, out_at.x + 1, out_at.y);
        ReleaseDC(NULL, dc);
        return 0;
    }
    case WM_ENTERSIZEMOVE: n_enter += h == win; break;
    case WM_EXITSIZEMOVE: n_exit += h == win; break;
    case WM_MOVING:
        /* Posted messages run before pending keys. Request the sample
         * on the fourth arrow, after which the loop draws the outline. */
        if (h == win && ++n_moving == 4 && last_sc == SC_MOVE)
            PostMessageA(h, WM_APP, 0, 0);
        break;
    case WM_SIZING:
        if (h == win)
            n_sizing++, last_wmsz = wp;
        break;
    case WM_KEYDOWN:
        if (wp == 'A')
            (lp & 0x40000000) ? msg_a_repeat++ : msg_a_down++;
        msg_shift += wp == VK_SHIFT && !(lp & 0x40000000);
        msg_right_ext += wp == VK_RIGHT && (lp & 0x01000000);
        break;
    case WM_KEYUP:
        msg_a_up += wp == 'A';
        break;
    case WM_CHAR:
        if (ntyped < (int)sizeof typed - 1)
            typed[ntyped++] = (char)wp;
        break;
    }
    return DefWindowProcA(h, m, wp, lp);
}

void __stdcall start(void)
{
    test_start();
    inst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.lpszClassName = "ditest";
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "ditest", "DITEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 500, 140, NULL, NULL,
                          inst, NULL);
    CHECK(win != NULL, "CreateWindow");
    SetForegroundWindow(win);
    pump();
    t_create();
    t_enum();
    t_keyboard();
    t_mouse_static();
    t_dx3_format();
    t_joystick();
    if (!test_mode) {
        live();
        t_release();
        note("PASS");
        finish(0);
    }
    t_actions();
    t_keys();
    t_mouse();
    t_foreground();
    if (on_w98rw) {
        t_cursor();
        t_drag();
    }
    t_release();
    note("PASS");
    finish(0);
}
