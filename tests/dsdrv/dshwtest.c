/* DSHWTEST.EXE - DirectSound with a driver that mixes sound buffers itself
 * (hardware buffers, w32/dsound/hw.c), without such a card: DSDRV.VXD
 * (dsdrv.c, next to it) registers a DirectSound driver that plays by the
 * clock and tells what it was asked. Which buffers become the driver's, the
 * cursors and the end of a sound, volume, pan, focus and 3D, duplicates,
 * another primary format under playing buffers, DSBCAPS_LOCDEFER and what
 * a program that ends leaves behind. Everything twice: with memory of the
 * driver's, as CTPCI9X.VXD (Sound Blaster PCI128) has it, and with ours,
 * as YDSXG.VXD (Yamaha DS-XG).
 * It needs a wave driver on a device node (W98RW_SOUND=native): it puts
 * W16SND.DRV on the one of tests/drivers/MIDIPORT.INF for as long as it runs.
 * "DSHWTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass. /C is the second program it starts.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>              /* the dsound.h GUIDs only */
#include <dsound.h>
#include "dsdrv.h"
#include "../../common/vendor/devices.h"
static void clean_up(void);
#define TEST "DSHWTEST"
#define TEST_CLEANUP clean_up()
#include "../lib/say.h"
#include "../lib/tone.h"
#include "../lib/vendor.h"

#define NODE "ROOT\\*W98RW02\\0000"
#define CLASS "System\\CurrentControlSet\\Services\\Class\\"
#define OK(n, hr, what) CHECK(n, (hr) == DS_OK, what)

static HANDLE vxd;
static LPDIRECTSOUND ds;
static struct dsdrv_state st;
static char wave_key[160];

/* the wave driver under the card's class key, or away again */
static int wave_driver(int on)
{
    char drv[64] = "", key[128];
    DWORD n = sizeof drv;
    HKEY k, w;
    if (RegOpenKeyA(HKEY_LOCAL_MACHINE, "Enum\\" NODE, &k))
        return 0;
    RegQueryValueExA(k, "Driver", NULL, NULL, (LPBYTE)drv, &n);
    RegCloseKey(k);
    lstrcpyA(key, CLASS);
    lstrcatA(key, drv);
    lstrcatA(key, "\\Drivers\\wave");
    lstrcpyA(wave_key, key);
    lstrcatA(wave_key, "\\w16snd.drv");
    if (!on) {
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, wave_key);
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, key);
        return 1;
    }
    if (!drv[0] || RegCreateKeyA(HKEY_LOCAL_MACHINE, wave_key, &w))
        return 0;
    RegSetValueExA(w, "Driver", 0, REG_SZ, (const BYTE *)"w16snd.drv", 11);
    RegCloseKey(w);
    return 1;
}

static void clean_up(void)
{
    if (wave_key[0])
        wave_driver(0);
}

static void look(void)
{
    DWORD n = 0;
    CHECK(1, DeviceIoControl(vxd, DSDRV_LOOK, NULL, 0, &st, sizeof st, &n, NULL) && n == sizeof st, "DSDRV_LOOK");
}
/* the driver's side of the newest buffer */
static struct dsdrv_buf *newest(void)
{
    look();
    return &st.b[st.last];
}

static HRESULT create(DWORD flags, unsigned rate, DWORD bytes, LPDIRECTSOUNDBUFFER *b)
{
    WAVEFORMATEX f;
    DSBUFFERDESC d;
    memset(&d, 0, sizeof d);
    fmt(&f, rate, 16, 1);
    d.dwSize = sizeof(DSBUFFERDESC1);
    d.dwFlags = flags;
    d.dwBufferBytes = bytes;
    d.lpwfxFormat = &f;
    *b = NULL;
    return IDirectSound_CreateSoundBuffer(ds, &d, b, NULL);
}

static DWORD place(LPDIRECTSOUNDBUFFER b)
{
    DSBCAPS c = { .dwSize = sizeof c };
    IDirectSoundBuffer_GetCaps(b, &c);
    return c.dwFlags & (DSBCAPS_LOCHARDWARE | DSBCAPS_LOCSOFTWARE);
}

static LPDIRECTSOUNDBUFFER make(int n, DWORD flags, DWORD bytes)
{
    LPDIRECTSOUNDBUFFER b;
    void *p;
    DWORD k;
    unsigned ph = 0;
    OK(n, create(flags, 22050, bytes, &b), "CreateSoundBuffer");
    OK(n, IDirectSoundBuffer_Lock(b, 0, bytes, &p, &k, NULL, NULL, 0), "Lock");
    tone(p, k / 2, 22050, 440, 16, 1, &ph);
    *(DWORD *)p = 0x12345678;
    OK(n, IDirectSoundBuffer_Unlock(b, p, k, NULL, 0), "Unlock");
    return b;
}

/* a buffer with these flags goes where Windows 98 SE puts it, or fails */
static void rule(DWORD flags, unsigned rate, HRESULT want, DWORD where, const char *what)
{
    LPDIRECTSOUNDBUFFER b;
    HRESULT e = create(flags, rate, 4410, &b);
    CHECK(3, e == want, what);
    if (e)
        return;
    CHECK(3, place(b) == where, what);
    IDirectSoundBuffer_Release(b);
}

static void check_rules(const struct dsdrv_setup *s)
{
    const DWORD hw = DSBCAPS_LOCHARDWARE, sw = DSBCAPS_LOCSOFTWARE;
    DSCAPS c = { .dwSize = sizeof c };
    OK(2, IDirectSound_GetCaps(ds, &c), "GetCaps");
    CHECK(2, c.dwMaxHwMixingAllBuffers == s->voices && c.dwFreeHwMixingAllBuffers == s->voices &&
                 c.dwMaxSecondarySampleRate == s->max_rate && c.dwMinSecondarySampleRate == 100 &&
                 !(c.dwFlags & DSCAPS_EMULDRIVER), "GetCaps: the driver's buffers and rates");
    rule(0, 22050, DS_OK, hw, "a plain buffer is a hardware one");
    rule(DSBCAPS_STATIC, 22050, DS_OK, hw, "a static buffer is a hardware one");
    rule(hw, 22050, DS_OK, hw, "DSBCAPS_LOCHARDWARE");
    rule(sw, 22050, DS_OK, sw, "DSBCAPS_LOCSOFTWARE");
    rule(hw | sw, 22050, DSERR_INVALIDPARAM, 0, "both places");
    rule(DSBCAPS_CTRL3D, 22050, DS_OK, hw, "a 3D buffer is a hardware one");
    rule(DSBCAPS_CTRLPOSITIONNOTIFY, 22050, DS_OK, sw, "a buffer with notifications is a software one");
    rule(DSBCAPS_CTRLPOSITIONNOTIFY | hw, 22050, DSERR_CONTROLUNAVAIL, 0, "notifications of a hardware buffer");
    rule(DSBCAPS_LOCDEFER, 22050, DS_OK, 0, "DSBCAPS_LOCDEFER: no place yet");
    rule(0, s->max_rate + 1000, DS_OK, sw, "a rate that the driver has not");
    LPDIRECTSOUNDBUFFER b[8];
    look();
    CHECK(4, st.live == 0, "released buffers are the driver's again");
    for (unsigned i = 0; i < s->voices; i++) {
        OK(4, create(0, 22050, 4410, &b[i]), "buffers up to the driver's last");
        CHECK(4, place(b[i]) == hw, "buffers up to the driver's last are hardware ones");
    }
    IDirectSound_GetCaps(ds, &c);
    CHECK(4, c.dwFreeHwMixingAllBuffers == 0, "GetCaps: no hardware buffer is free");
    rule(0, 22050, DS_OK, sw, "one more is a software buffer");
    rule(hw, 22050, DSERR_INVALIDCALL, 0, "one more with DSBCAPS_LOCHARDWARE");
    LPDIRECTSOUNDBUFFER d;
    OK(4, IDirectSound_DuplicateSoundBuffer(ds, b[0], &d), "a duplicate without a hardware buffer");
    CHECK(4, place(d) == sw, "it is a software buffer");
    IDirectSoundBuffer_Release(b[0]);
    void *p;
    DWORD n;
    OK(4, IDirectSoundBuffer_Lock(d, 0, 4, &p, &n, NULL, NULL, 0), "its data stay when the first goes");
    *(DWORD *)p = 1;
    IDirectSoundBuffer_Unlock(d, p, n, NULL, 0);
    IDirectSoundBuffer_Release(d);
    for (unsigned i = 1; i < s->voices; i++)
        IDirectSoundBuffer_Release(b[i]);
    look();
    CHECK(4, st.live == 0, "all released");
}

static DWORD status(LPDIRECTSOUNDBUFFER b)
{
    DWORD s = ~0u;
    IDirectSoundBuffer_GetStatus(b, &s);
    return s;
}

static void check_play(const struct dsdrv_setup *s)
{
    LPDIRECTSOUNDBUFFER b = make(5, DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLFREQUENCY, 4410);     /* 100 ms */
    DWORD play, write, t;
    struct dsdrv_buf *v = newest();
    if (s->flags & 0x10)
        CHECK(5, !v->unlocks, "a driver that needs no Lock gets none");
    else
        CHECK(5, v->unlocks == 1 && v->unlocked == 4410, "the driver hears of what was written");
    OK(5, IDirectSoundBuffer_GetCurrentPosition(b, &play, &write), "GetCurrentPosition");
    CHECK(5, !play && !write, "the cursors of a new buffer");
    OK(6, IDirectSoundBuffer_Play(b, 0, 0, 0), "Play");
    t = timeGetTime();
    CHECK(6, newest()->playing && !newest()->looping, "the driver plays it at once");
    CHECK(6, status(b) == DSBSTATUS_PLAYING, "its status");
    Sleep(30);
    OK(6, IDirectSoundBuffer_GetCurrentPosition(b, &play, &write), "GetCurrentPosition of a playing buffer");
    t = timeGetTime() - t;
    CHECK(6, t > 80 || (play >= 440 && play <= 44 * (t + 12)), "the play cursor is the driver's");
    CHECK(6, t > 80 || (write - play == 442 && !(play & 1)), "the write cursor is 10 ms on");
    while (status(b) && t < 400) {
        Sleep(5);
        t = timeGetTime() - (timeGetTime() - t) + 5;
    }
    CHECK(7, status(b) == 0, "it ends");
    IDirectSoundBuffer_GetCurrentPosition(b, &play, &write);
    CHECK(7, !play && !write && !newest()->playing, "with its cursors at 0");
    OK(8, IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING), "Play in a loop");
    Sleep(150);
    CHECK(8, status(b) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING), "a loop goes on");
    OK(8, IDirectSoundBuffer_SetFrequency(b, 44100), "SetFrequency");
    CHECK(8, newest()->rate == 44100, "the driver has the frequency");
    CHECK(8, FAILED(IDirectSoundBuffer_SetFrequency(b, s->max_rate + 1000)), "a frequency that the driver has not");
    IDirectSoundBuffer_GetFrequency(b, &t);
    CHECK(8, t == 44100, "the frequency stays");
    IDirectSoundBuffer_SetFrequency(b, 0);
    CHECK(8, newest()->rate == 22050, "the original frequency");
    OK(9, IDirectSoundBuffer_SetCurrentPosition(b, 2001), "SetCurrentPosition");
    OK(9, IDirectSoundBuffer_Stop(b), "Stop");
    IDirectSoundBuffer_GetCurrentPosition(b, &play, &write);
    CHECK(9, play >= 2000 && play < 4410 && !(play & 1) && write == play && !newest()->playing, "Stop leaves the cursor there");
    t = play;
    Sleep(20);
    IDirectSoundBuffer_GetCurrentPosition(b, &play, NULL);
    CHECK(9, play == t && !status(b), "it stays");
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    OK(9, IDirectSoundBuffer_Play(b, 0, 0, 0), "Play without the loop while it loops");
    CHECK(9, newest()->playing && !newest()->looping && status(b) == DSBSTATUS_PLAYING, "it plays to its end");
    Sleep(200);
    CHECK(9, !status(b), "and ends");
    IDirectSoundBuffer_Release(b);
    look();
    CHECK(9, st.live == 0, "Release");
}

static void check_deferred(void)
{
    LPDIRECTSOUNDBUFFER b = make(10, DSBCAPS_GLOBALFOCUS | DSBCAPS_LOCDEFER, 4410);
    look();
    CHECK(10, st.live == 0, "DSBCAPS_LOCDEFER takes no hardware buffer");
    OK(10, IDirectSoundBuffer_SetCurrentPosition(b, 1000), "SetCurrentPosition");
    OK(10, IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING), "Play");
    CHECK(10, status(b) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING | DSBSTATUS_LOCHARDWARE) && newest()->playing,
          "Play does");
    IDirectSoundBuffer_Stop(b);
    void *p;
    DWORD n;
    OK(10, IDirectSoundBuffer_Lock(b, 0, 4, &p, &n, NULL, NULL, 0), "Lock");
    CHECK(10, *(DWORD *)p == 0x12345678, "with its data");
    IDirectSoundBuffer_Unlock(b, p, n, NULL, 0);
    IDirectSoundBuffer_GetCurrentPosition(b, &n, NULL);
    CHECK(10, n >= 1000, "from its position");
    IDirectSoundBuffer_Release(b);
}

static void check_volume(LPDIRECTSOUNDBUFFER prim)
{
    LPDIRECTSOUNDBUFFER b = make(11, DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN, 4410);
    struct dsdrv_buf *v;
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    v = newest();
    CHECK(11, v->left == 0xFFFF && v->right == 0xFFFF && !v->volume && !v->pan, "full volume");
    IDirectSoundBuffer_SetVolume(b, -602);
    v = newest();
    CHECK(11, v->volume == -602 && v->left > 0x7F00 && v->left < 0x8100 && v->left == v->right, "SetVolume");
    IDirectSoundBuffer_SetPan(b, 2000);
    v = newest();
    CHECK(11, v->pan == 2000 && v->right > 0x7F00 && v->left > v->right / 11 && v->left < v->right / 9, "SetPan");
    IDirectSoundBuffer_SetPan(b, 0);
    OK(11, IDirectSoundBuffer_SetVolume(prim, -602), "SetVolume of the primary buffer");
    Sleep(60);
    v = newest();
    CHECK(11, v->volume == -1204 && v->left > 0x3F00 && v->left < 0x4100, "it is in the driver's volume");
    IDirectSoundBuffer_SetVolume(prim, 0);
    IDirectSoundBuffer_Release(b);

    LPDIRECTSOUND3DBUFFER d3;
    b = make(12, DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRL3D, 4410);
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    OK(12, IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSound3DBuffer, (void **)&d3), "IDirectSound3DBuffer");
    IDirectSound3DBuffer_SetPosition(d3, 4.0f, 0.0f, 0.0f, DS3D_IMMEDIATE);
    v = newest();
    CHECK(12, v->right > v->left && v->right > 0x1000 && v->right < 0x8000 && v->pan > 0 && v->volume < -600,
          "a 3D position: volume and pan");
    IDirectSound3DBuffer_Release(d3);
    IDirectSoundBuffer_Release(b);
}

/* only the buffers of the window in front are heard */
static void check_focus(HWND w)
{
    LPDIRECTSOUNDBUFFER b = make(13, 0, 4410);
    SetForegroundWindow(w);
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    CHECK(13, newest()->left == 0xFFFF, "heard in front");
    ShowWindow(w, SW_HIDE);
    DestroyWindow(w);
    Sleep(60);
    CHECK(13, newest()->left == 0 && newest()->volume == -10000 && newest()->playing, "silent behind, but playing");
    IDirectSoundBuffer_Release(b);
}

static void check_duplicate(void)
{
    LPDIRECTSOUNDBUFFER b = make(14, DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLVOLUME, 4410), d;
    look();
    unsigned first = st.last;
    IDirectSoundBuffer_SetVolume(b, -300);
    OK(14, IDirectSound_DuplicateSoundBuffer(ds, b, &d), "DuplicateSoundBuffer");
    CHECK(14, place(d) == DSBCAPS_LOCHARDWARE, "the duplicate is a hardware buffer");
    IDirectSoundBuffer_Play(d, 0, 0, DSBPLAY_LOOPING);
    CHECK(14, newest()->playing && newest()->volume == -300 && !st.b[first].playing, "it plays alone, as loud");
    IDirectSoundBuffer_Release(b);
    void *p;
    DWORD n;
    OK(14, IDirectSoundBuffer_Lock(d, 0, 4, &p, &n, NULL, NULL, 0), "Lock after the first is released");
    CHECK(14, *(DWORD *)p == 0x12345678 && newest()->playing, "it has the data and plays on");
    IDirectSoundBuffer_Unlock(d, p, n, NULL, 0);
    IDirectSoundBuffer_Release(d);
    look();
    CHECK(14, st.live == 0, "both are released");
}

static void check_format(LPDIRECTSOUNDBUFFER prim)
{
    LPDIRECTSOUNDBUFFER b = make(15, DSBCAPS_GLOBALFOCUS, 4410), s = make(15, DSBCAPS_GLOBALFOCUS | DSBCAPS_LOCSOFTWARE, 4410);
    WAVEFORMATEX f, g;
    DWORD p1, p2;
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    IDirectSoundBuffer_Play(s, 0, 0, DSBPLAY_LOOPING);
    fmt(&f, 44100, 16, 2);
    OK(15, IDirectSoundBuffer_SetFormat(prim, &f), "SetFormat of the primary buffer");
    IDirectSoundBuffer_GetFormat(prim, &g, sizeof g, NULL);
    look();
    CHECK(15, st.primary_rate == 44100 && g.nSamplesPerSec == 44100 && st.open == 1 && st.primaries == 1, "the card has it");
    CHECK(15, newest()->playing && status(b) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING), "a hardware buffer plays on");
    Sleep(60);
    IDirectSoundBuffer_GetCurrentPosition(s, &p1, NULL);
    Sleep(20);
    IDirectSoundBuffer_GetCurrentPosition(s, &p2, NULL);
    CHECK(15, p1 != p2, "a software buffer too");
    IDirectSoundBuffer_Release(b);
    IDirectSoundBuffer_Release(s);
}

/* DSHWTEST /C: ends in the middle of its sound */
static void second(void)
{
    LPDIRECTSOUNDBUFFER b;
    if (DirectSoundCreate(NULL, &ds, NULL) || IDirectSound_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_NORMAL))
        ExitProcess(1);
    if (create(DSBCAPS_LOCHARDWARE | DSBCAPS_GLOBALFOCUS, 22050, 4410, &b) || IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING))
        ExitProcess(2);
    ExitProcess(77);
}

static void check_second(void)
{
    char cmd[MAX_PATH + 8];
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    DWORD rc = 0;
    LPDIRECTSOUNDBUFFER b = make(16, DSBCAPS_GLOBALFOCUS, 4410);
    IDirectSoundBuffer_Play(b, 0, 0, DSBPLAY_LOOPING);
    GetModuleFileNameA(NULL, cmd, MAX_PATH);
    lstrcatA(cmd, " /C");
    look();
    DWORD made = st.made, ours = st.last;
    CHECK(16, CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "a second program");
    WaitForSingleObject(pi.hProcess, 10000);
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CHECK(16, rc == 77, "it plays a hardware buffer");
    look();
    CHECK(16, st.made == made + 1 && st.live == 1 && st.open == 1, "which goes with the program");
    CHECK(16, st.b[ours].playing && status(b) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING), "ours plays on");
    IDirectSoundBuffer_Release(b);
}

static void run(const struct dsdrv_setup *s, const char *name)
{
    DWORD n;
    DSBUFFERDESC pd = { .dwSize = sizeof(DSBUFFERDESC1), .dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRLVOLUME };
    LPDIRECTSOUNDBUFFER prim;
    CHECK(1, DeviceIoControl(vxd, DSDRV_REGISTER, (void *)s, sizeof *s, NULL, 0, &n, NULL), "DSDRV_REGISTER");
    HWND w = CreateWindowA("STATIC", TEST, WS_POPUP | WS_VISIBLE, 0, 0, 80, 40, NULL, NULL, GetModuleHandleA(NULL), NULL);
    OK(1, DirectSoundCreate(NULL, &ds, NULL), "DirectSoundCreate");
    OK(1, IDirectSound_SetCooperativeLevel(ds, w, DSSCL_PRIORITY), "SetCooperativeLevel");
    OK(1, IDirectSound_CreateSoundBuffer(ds, &pd, &prim, NULL), "the primary buffer");
    look();
    CHECK(1, st.open == 1 && st.primaries == 1, "the driver's primary buffer");
    check_rules(s);
    check_play(s);
    check_deferred();
    check_volume(prim);
    check_focus(w);
    check_duplicate();
    check_format(prim);
    check_second();
    LPDIRECTSOUNDBUFFER left = make(17, DSBCAPS_GLOBALFOCUS, 4410);
    IDirectSoundBuffer_Play(left, 0, 0, DSBPLAY_LOOPING);
    IDirectSoundBuffer_Release(prim);
    IDirectSound_Release(ds);
    look();
    CHECK(17, !st.open && !st.primaries && !st.live, "the last Release closes the driver");
    void *p;
    CHECK(17, IDirectSoundBuffer_Lock(left, 0, 4, &p, &n, NULL, NULL, 0) == DSERR_BUFFERLOST, "a buffer left over is lost");
    IDirectSoundBuffer_Release(left);
    DeviceIoControl(vxd, DSDRV_REMOVE, NULL, 0, NULL, 0, &n, NULL);
    say(TEST ": ");
    say(name);
    say(": PASS\r\n");
}

void __stdcall start(void)
{
    static struct dsdrv_setup s = { .flags = 0x10, .voices = 6, .max_rate = 100000 };
    const char *cmd = GetCommandLineA();
    int child = 0;
    for (; *cmd; cmd++) {
        testmode |= cmd[0] == '/' && (cmd[1] == 'T' || cmd[1] == 't');
        child |= cmd[0] == '/' && (cmd[1] == 'C' || cmd[1] == 'c');
    }
    if (child)
        second();
    vxd = CreateFileA("\\\\.\\DSDRV.VXD", 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    CHECK(1, vxd != INVALID_HANDLE_VALUE, "\\\\.\\DSDRV.VXD");
    CHECK(1, vendor_have() && !vendor(W98RW_CM_LOCATE_DEVNODE, &s.node, NULL, NULL, (unsigned)NODE) && s.node, "the device node " NODE);
    CHECK(1, wave_driver(1), "the wave driver in the registry");
    run(&s, "memory of the driver's");
    s.flags = 0x0C;
    s.voices = 5;
    s.max_rate = 50000;
    run(&s, "memory of ours");
    clean_up();
    CloseHandle(vxd);
    say(TEST ": PASS\r\n");
    ExitProcess(0);
}
