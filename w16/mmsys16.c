/* The built-in Win16 MMSYSTEM, TOOLHELP and WIN87EM modules: what 16-bit
 * sound drivers and their helpers call (DriverCallback, mmio, the MIDI
 * and timer functions) on top of our WINMM, the ToolHelp module list and
 * memory figures, and the floating point emulator's entry (every CPU we
 * run on has an FPU). Specification: docs/cleanroom/win16-thunks.md,
 * sections 5 and 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include <mmsystem.h>

/* WINMM's clock without its pump: a sound driver asks the time in the
 * middle of a call, or in its interrupt callback, and the pump would call
 * the same driver again */
static u32 timeGetTime16(struct w16frame *f)
{
    (void)f;
    return GetTickCount();
}

/* DriverCallback(dwCallback, uFlags, hDevice, uMessage, dwUser, dwParam1,
 * dwParam2): a driver tells its client that something happened, by the
 * kind of callback in the low bits of uFlags: none, a window message
 * (wParam the device, lParam dwParam1), a 16-bit function (hDevice,
 * uMessage, dwUser, dwParam1, dwParam2) or a Win32 event to set. TRUE if
 * the client was told. Task callbacks are not supported: no Win16 task
 * here opens a device. */
static u32 DriverCallback16(struct w16frame *f)
{
    u32 cb = D(f, 18), p1 = D(f, 4), p2 = D(f, 0), user = D(f, 8);
    u16 flags = A(f, 16), hdev = A(f, 14), msg = A(f, 12);
    if (w16_trace)
        w16_log("DriverCallback %x flags %x dev %x msg %x %x %x", cb, flags, hdev, msg, p1, p2);
    switch (flags & 7) {
    case 0:                                     /* DCB_NULL */
        return 1;
    case 1:                                     /* DCB_WINDOW */
        return (u32)U(BOOL, PostMessageA, (HWND, UINT, WPARAM, LPARAM), (HWND)(cb & 0xFFFF), msg, hdev, p1);
    case 3: {                                   /* DCB_FUNCTION */
        if (!cb)
            return 0;
        u16 a[8] = { hdev, msg, (u16)(user >> 16), (u16)user, (u16)(p1 >> 16), (u16)p1, (u16)(p2 >> 16), (u16)p2 };
        w16_call(cb, NULL, a, 8);
        return 1;
    }
    case 5:                                     /* DCB_EVENT */
        return SetEvent((HANDLE)cb) ? 1 : 0;
    }
    return 0;
}

/* MIDI input of a native driver (WINMM's drv16.c): WINMM opens the
 * driver's input device with DCB_FUNCTION and this entry as the callback
 * (W98RW_MIDIINCB, a private ordinal of our MMSYSTEM). The driver calls it
 * through DriverCallback, often at interrupt time, with (hDevice, msg,
 * dwUser, p1, p2); it goes to WINMM's hook as it is, which only queues it. */
static void (WINAPI *midiin_hook)(u16 hdev, u16 msg, u32 user, u32 p1, u32 p2);

EXPORT void WINAPI W16_SetMidiInHook(void (WINAPI *fn)(u16, u16, u32, u32, u32)) { midiin_hook = fn; }

static u32 MidiInCb16(struct w16frame *f)
{
    if (midiin_hook)
        midiin_hook(A(f, 14), A(f, 12), D(f, 8), D(f, 4), D(f, 0));
    return 0;
}

/* mmio: the 16-bit calls on WINMM's buffered file I/O. A 16-bit HMMIO is
 * a slot of the handle table above; MMIOINFO is not passed on (drivers
 * read their own files with a name and flags), MMCKINFO has the same
 * layout in both worlds. */
static u32 mmioOpen16(struct w16frame *f)  /* (name, info, flags) */
{
    char *name = P(f, 8);
    u32 fl = D(f, 0);
    u32 h = (u32)M(HMMIO, mmioOpenA, (LPSTR, LPMMIOINFO, DWORD), name, NULL, fl);
    if (w16_trace)
        w16_log("mmioOpen %s %x: %x", name ? name : "", fl, h);
    return h ? h16(h) : 0;
}

static u32 mmioClose16(struct w16frame *f) { return (u16)M(MMRESULT, mmioClose, (HMMIO, UINT), (HMMIO)h32(A(f, 2)), A(f, 0)); }

static u32 mmioRead16(struct w16frame *f)  /* (h, buffer, bytes) */
{
    return (u32)M(LONG, mmioRead, (HMMIO, HPSTR, LONG), (HMMIO)h32(A(f, 8)), P(f, 4), (LONG)D(f, 0));
}

static u32 mmioWrite16(struct w16frame *f)
{
    return (u32)M(LONG, mmioWrite, (HMMIO, const char *, LONG), (HMMIO)h32(A(f, 8)), P(f, 4), (LONG)D(f, 0));
}

static u32 mmioSeek16(struct w16frame *f)  /* (h, offset, origin) */
{
    return (u32)M(LONG, mmioSeek, (HMMIO, LONG, int), (HMMIO)h32(A(f, 6)), (LONG)D(f, 2), S(f, 0));
}

static u32 mmioDescend16(struct w16frame *f)   /* (h, ck, parent, flags) */
{
    return (u16)M(MMRESULT, mmioDescend, (HMMIO, LPMMCKINFO, const MMCKINFO *, UINT), (HMMIO)h32(A(f, 10)),
                  (LPMMCKINFO)P(f, 6), (const MMCKINFO *)P(f, 2), A(f, 0));
}

static u32 mmioAscend16(struct w16frame *f)    /* (h, ck, flags) */
{
    return (u16)M(MMRESULT, mmioAscend, (HMMIO, LPMMCKINFO, UINT), (HMMIO)h32(A(f, 6)), (LPMMCKINFO)P(f, 2), A(f, 0));
}

static u32 midiOutGetNumDevs16(struct w16frame *f)
{
    (void)f;
    return (u16)M(UINT, midiOutGetNumDevs, (void));
}

/* (device, MIDIOUTCAPS16 *, size): the 16-bit structure is the 32-bit
 * one with 16-bit UINTs (50 bytes) */
static u32 midiOutGetDevCaps16(struct w16frame *f)
{
    MIDIOUTCAPSA c;
    u8 *d = (u8 *)P(f, 2);
    u16 size = A(f, 0);
    u32 r = M(MMRESULT, midiOutGetDevCapsA, (UINT_PTR, LPMIDIOUTCAPSA, UINT), (s16)A(f, 6), &c, sizeof c);
    if (r || !d)
        return r ? r : MMSYSERR_INVALPARAM;
    u8 t[50];
    *(u16 *)t = c.wMid;
    *(u16 *)(t + 2) = c.wPid;
    *(u16 *)(t + 4) = (u16)c.vDriverVersion;
    memcpy(t + 6, c.szPname, 32);
    *(u16 *)(t + 38) = c.wTechnology;
    *(u16 *)(t + 40) = c.wVoices;
    *(u16 *)(t + 42) = c.wNotes;
    *(u16 *)(t + 44) = c.wChannelMask;
    *(u32 *)(t + 46) = c.dwSupport;
    memcpy(d, t, size < sizeof t ? size : sizeof t);
    return 0;
}


/* --------------------------------------------- MIDI from 16-bit code */

/* A 16-bit client's callback (CALLBACK_FUNCTION) is called on WINMM's
 * callback thread with the 16-bit device handle; a window callback goes
 * as it is; others are dropped (no Win16 tasks here) */
#define NCB 16
static struct { u32 h32; u16 h16; segptr fn; u32 inst; } cbs[NCB];

static void CALLBACK cb_thunk(HANDLE h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    int i = (int)inst;
    if (i < 0 || i >= NCB || !cbs[i].fn)
        return;
    u32 u = cbs[i].inst;
    u16 a[8] = { h16((u32)h), (u16)msg, (u16)(u >> 16), (u16)u, (u16)(p1 >> 16), (u16)p1, (u16)(p2 >> 16), (u16)p2 };
    w16_call(cbs[i].fn, NULL, a, 8);
}

/* the 32-bit callback, instance and flags for an open from 16-bit code */
static int cb_open(u32 cb, u32 inst, u32 *flags, DWORD_PTR *cb32, DWORD_PTR *inst32)
{
    *cb32 = cb;
    *inst32 = inst;
    switch (*flags & CALLBACK_TYPEMASK) {
    case CALLBACK_FUNCTION:
        for (int i = 0; i < NCB; i++)
            if (!cbs[i].fn) {
                cbs[i].fn = cb;
                cbs[i].inst = inst;
                *cb32 = (DWORD_PTR)cb_thunk;
                *inst32 = (DWORD_PTR)i;
                return i;
            }
        w16_log("MMSYSTEM: too many 16-bit callbacks");
        *flags &= ~CALLBACK_TYPEMASK;
        *cb32 = 0;
        return -1;
    case CALLBACK_WINDOW:
        *cb32 = cb & 0xFFFF;
        return -1;
    case CALLBACK_NULL:
        return -1;
    }
    w16_log("MMSYSTEM: callback type %x not supported", *flags & CALLBACK_TYPEMASK);
    *flags &= ~CALLBACK_TYPEMASK;
    *cb32 = 0;
    return -1;
}

static void cb_close(u32 h)
{
    for (int i = 0; i < NCB; i++)
        if (cbs[i].fn && cbs[i].h32 == h)
            cbs[i].fn = 0;
}

/* midiOutOpen / midiInOpen(LPHMIDI16, device, callback, instance, flags) */
static u32 midi_open(struct w16frame *f, int in)
{
    u16 *ph = (u16 *)P(f, 14);
    u32 flags = D(f, 0);
    DWORD_PTR cb, inst;
    int slot = cb_open(D(f, 8), D(f, 4), &flags, &cb, &inst);
    HANDLE h = 0;
    UINT dev = (UINT)(int)(s16)A(f, 12);
    MMRESULT r = in ? M(MMRESULT, midiInOpen, (LPHMIDIIN, UINT, DWORD_PTR, DWORD_PTR, DWORD), (LPHMIDIIN)&h, dev, cb,
                        inst, flags)
                    : M(MMRESULT, midiOutOpen, (LPHMIDIOUT, UINT, DWORD_PTR, DWORD_PTR, DWORD), (LPHMIDIOUT)&h, dev,
                        cb, inst, flags);
    if (slot >= 0) {
        if (r)
            cbs[slot].fn = 0;
        else
            cbs[slot].h32 = (u32)h;
    }
    if (!r && ph)
        *ph = h16((u32)h);
    return r;
}
static u32 midiOutOpen16(struct w16frame *f) { return midi_open(f, 0); }
static u32 midiInOpen16(struct w16frame *f) { return midi_open(f, 1); }

#define HMO(f, o) ((HMIDIOUT)h32(A(f, o)))
#define HMI(f, o) ((HMIDIIN)h32(A(f, o)))

static u32 midiOutClose16(struct w16frame *f)
{
    u32 h = h32(A(f, 0));
    MMRESULT r = M(MMRESULT, midiOutClose, (HMIDIOUT), (HMIDIOUT)h);
    if (!r) {
        cb_close(h);
        h16_drop(h);
    }
    return r;
}

static u32 midiInClose16(struct w16frame *f)
{
    u32 h = h32(A(f, 0));
    MMRESULT r = M(MMRESULT, midiInClose, (HMIDIIN), (HMIDIIN)h);
    if (!r) {
        cb_close(h);
        h16_drop(h);
    }
    return r;
}

static u32 midiOutShortMsg16(struct w16frame *f) { return M(MMRESULT, midiOutShortMsg, (HMIDIOUT, DWORD), HMO(f, 4), D(f, 0)); }
static u32 midiOutReset16(struct w16frame *f) { return M(MMRESULT, midiOutReset, (HMIDIOUT), HMO(f, 0)); }
static u32 midiInStart16(struct w16frame *f) { return M(MMRESULT, midiInStart, (HMIDIIN), HMI(f, 0)); }
static u32 midiInStop16(struct w16frame *f) { return M(MMRESULT, midiInStop, (HMIDIIN), HMI(f, 0)); }
static u32 midiInReset16(struct w16frame *f) { return M(MMRESULT, midiInReset, (HMIDIIN), HMI(f, 0)); }
static u32 midiInGetNumDevs16(struct w16frame *f) { (void)f; return (u16)M(UINT, midiInGetNumDevs, (void)); }

/* (error, buffer, size) */
static u32 midiOutGetErrorText16(struct w16frame *f)
{
    char *b = P(f, 2);
    return b ? M(MMRESULT, midiOutGetErrorTextA, (MMRESULT, LPSTR, UINT), A(f, 6), b, A(f, 0)) : MMSYSERR_INVALPARAM;
}

/* (device, MIDIINCAPS16 *, size): wMid, wPid, vDriverVersion, szPname[32], dwSupport */
static u32 midiInGetDevCaps16(struct w16frame *f)
{
    MIDIINCAPSA c;
    u8 *d = (u8 *)P(f, 2);
    u16 size = A(f, 0);
    u32 r = M(MMRESULT, midiInGetDevCapsA, (UINT_PTR, LPMIDIINCAPSA, UINT), (s16)A(f, 6), &c, sizeof c);
    if (r || !d)
        return r ? r : MMSYSERR_INVALPARAM;
    u8 t[42];
    *(u16 *)t = c.wMid;
    *(u16 *)(t + 2) = c.wPid;
    *(u16 *)(t + 4) = (u16)c.vDriverVersion;
    memcpy(t + 6, c.szPname, 32);
    *(u32 *)(t + 38) = c.dwSupport;
    memcpy(d, t, size < sizeof t ? size : sizeof t);
    return 0;
}

/* DRV_QUERYDRIVERIDS (804h): midiOutMessage(device, 804h, WORD FAR *ids,
 * count FAR *) gives a driver the id of the VxD of its card. SE writes one
 * id and the count 1 however much room there is, and nothing for a count
 * of 0. WINMM knows the devices (drv16.c), also while it enables one.
 * midiInMessage answers the same for the input devices. */
#define DRV_QUERYDRIVERIDS 0x804
static u32 (WINAPI *driver_id_hook)(int in, u32 dev, u16 *id);

EXPORT void WINAPI W16_SetDriverIdHook(u32 (WINAPI *fn)(int, u32, u16 *)) { driver_id_hook = fn; }

static u32 query_driver_ids(int in, u16 dev, u16 *ids, u16 *count)
{
    u16 id;
    if (!driver_id_hook || !ids || !count)
        return MMSYSERR_NOTSUPPORTED;
    u32 r = driver_id_hook(in, dev, &id);
    if (r || !*count)
        return r;
    *ids = id;
    *count = 1;
    return 0;
}

/* midiOutMessage / midiInMessage(handle or device, message, p1, p2): the
 * driver messages a client sends past MMSYSTEM. Parameters that are
 * pointers would be 16:16 ones, which WINMM's drivers cannot take, so
 * only messages without them go through (DRV_QUERYDEVICEINTERFACESIZE
 * and the like are answered "not supported") */
static u32 midi_message(struct w16frame *f, int in)
{
    u16 h = A(f, 10), msg = A(f, 8);
    u32 p1 = D(f, 4), p2 = D(f, 0);
    if (w16_trace)
        w16_log("midi%sMessage %x msg %x %x %x", in ? "In" : "Out", h, msg, p1, p2);
    if (msg == DRV_QUERYDRIVERIDS)
        return query_driver_ids(in, h, (u16 *)P(f, 4), (u16 *)P(f, 0));
    if (SELOF(p1) || SELOF(p2))
        if (w16_lin(p1) || w16_lin(p2))
            return MMSYSERR_NOTSUPPORTED;
    u32 h32_ = h32(h);
    return in ? M(MMRESULT, midiInMessage, (HMIDIIN, UINT, DWORD_PTR, DWORD_PTR), (HMIDIIN)h32_, msg, p1, p2)
              : M(MMRESULT, midiOutMessage, (HMIDIOUT, UINT, DWORD_PTR, DWORD_PTR), (HMIDIOUT)h32_, msg, p1, p2);
}
static u32 midiOutMessage16(struct w16frame *f) { return midi_message(f, 0); }
static u32 midiInMessage16(struct w16frame *f) { return midi_message(f, 1); }

/* ------------------------------------------------------------ timers */

/* timeSetEvent(delay, resolution, callback, user, flags): the 16-bit
 * callback (id, msg, user, 0, 0) runs on WINMM's timer thread under the
 * Win16 lock */
#define NTEV 16
static struct { UINT id; segptr fn; u32 user; } tev[NTEV];

static void CALLBACK tev_thunk(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR p1, DWORD_PTR p2)
{
    (void)p1; (void)p2;
    int i = (int)user;
    if (i < 0 || i >= NTEV || !tev[i].fn)
        return;
    u32 u = tev[i].user;
    u16 a[8] = { (u16)id, (u16)msg, (u16)(u >> 16), (u16)u, 0, 0, 0, 0 };
    w16_call(tev[i].fn, NULL, a, 8);
}

static u32 timeSetEvent16(struct w16frame *f)
{
    u16 flags = A(f, 0);
    segptr cb = D(f, 6);
    int i = 0;
    while (i < NTEV && tev[i].fn)
        i++;
    if (i == NTEV || !cb)
        return 0;
    tev[i].fn = cb;
    tev[i].user = D(f, 2);
    UINT id = M(UINT, timeSetEvent, (UINT, UINT, LPTIMECALLBACK, DWORD_PTR, UINT), A(f, 12), A(f, 10), tev_thunk,
                (DWORD_PTR)i, flags & 1);   /* TIME_ONESHOT 0 / TIME_PERIODIC 1 */
    if (!id) {
        tev[i].fn = 0;
        return 0;
    }
    tev[i].id = id;
    return (u16)id;
}

static u32 timeKillEvent16(struct w16frame *f)
{
    u16 id = A(f, 0);
    for (int i = 0; i < NTEV; i++)
        if (tev[i].fn && (u16)tev[i].id == id) {
            MMRESULT r = M(MMRESULT, timeKillEvent, (UINT), tev[i].id);
            tev[i].fn = 0;
            return r;
        }
    return TIMERR_NOCANDO;
}

static u32 timeBeginPeriod16(struct w16frame *f) { return M(MMRESULT, timeBeginPeriod, (UINT), A(f, 0)); }
static u32 timeEndPeriod16(struct w16frame *f) { return M(MMRESULT, timeEndPeriod, (UINT), A(f, 0)); }

static u32 timeGetDevCaps16(struct w16frame *f)    /* (TIMECAPS16 *, size): two words */
{
    TIMECAPS c;
    u16 *o = (u16 *)P(f, 2);
    MMRESULT r = M(MMRESULT, timeGetDevCaps, (LPTIMECAPS, UINT), &c, sizeof c);
    if (r || !o || A(f, 0) < 4)
        return r ? r : TIMERR_NOCANDO;
    o[0] = (u16)c.wPeriodMin;
    o[1] = (u16)(c.wPeriodMax > 0xFFFF ? 0xFFFF : c.wPeriodMax);
    return 0;
}

static u32 timeGetSystemTime16(struct w16frame *f) /* (MMTIME16 *, size): wType, then the value */
{
    u8 *o = (u8 *)P(f, 2);
    if (!o || A(f, 0) < 6)
        return TIMERR_NOCANDO;
    *(u16 *)o = TIME_MS;
    *(u32 *)(o + 2) = M(DWORD, timeGetTime, (void));
    return 0;
}

/* mciDriverYield(device): nothing waits on a break key here */
static u32 mciDriverYield16(struct w16frame *f) { (void)f; return 0; }

/* StackEnter / StackLeave: MMSYSTEM's switch to its own stack around
 * interrupt-time callbacks; our callbacks already run on a thread */
static u32 nothing16(struct w16frame *f) { (void)f; return 0; }

/* mciSendString(command, return buffer, its size, callback window) */
static u32 mciSendString16(struct w16frame *f)
{
    return M(MCIERROR, mciSendStringA, (LPCSTR, LPSTR, UINT, HWND), P(f, 8), P(f, 4), A(f, 2), HW(f, 0));
}

u32 mciSendCommand16(struct w16frame *f), mciGetDeviceID16(struct w16frame *f), mciExecute16(struct w16frame *f);  /* mci16.c */

static u32 mciGetErrorString16(struct w16frame *f)     /* (error, buffer, size) */
{
    return (u16)M(BOOL, mciGetErrorStringA, (MCIERROR, LPSTR, UINT), D(f, 6), P(f, 2), A(f, 0));
}

static u32 mixerGetNumDevs16(struct w16frame *f) { (void)f; return (u16)M(UINT, mixerGetNumDevs, (void)); }

/* mixerOpen(HMIXER16 *, id, callback, instance, flags): a window gets
 * MM_MIXM_ messages as from WINMM; a 16-bit callback function cannot be
 * called from WINMM's thread, so it is refused (MMSYSERR_INVALFLAG) */
static u32 mixerOpen16(struct w16frame *f)
{
    u32 fl = D(f, 0), cb = D(f, 8);
    u16 *o = (u16 *)P(f, 14);
    HMIXER h = 0;
    if ((fl & CALLBACK_TYPEMASK) == CALLBACK_FUNCTION)
        return MMSYSERR_INVALFLAG;
    if ((fl & CALLBACK_TYPEMASK) == CALLBACK_WINDOW)
        cb = (u32)(u16)cb;
    MMRESULT r = M(MMRESULT, mixerOpen, (LPHMIXER, UINT, DWORD_PTR, DWORD_PTR, DWORD), &h, A(f, 12), cb, D(f, 4), fl);
    if (o)
        *o = r ? 0 : h16((u32)h);
    return (u16)r;
}

static u32 mixerClose16(struct w16frame *f)
{
    HMIXER h = (HMIXER)h32(A(f, 0));
    MMRESULT r = M(MMRESULT, mixerClose, (HMIXER), h);
    if (!r)
        h16_drop((u32)h);
    return (u16)r;
}

static const struct w16entry mmsystem_e[] = {
    { 701, 12, "mciSendCommand", mciSendCommand16, 0 },
    { 702, 12, "mciSendString", mciSendString16, 0 },
    { 703, 4, "mciGetDeviceID", mciGetDeviceID16, 0 },
    { 712, 4, "mciExecute", mciExecute16, 0 },
    { 706, 10, "mciGetErrorString", mciGetErrorString16, 0 },
    { 800, 0, "mixerGetNumDevs", mixerGetNumDevs16, 0 },
    { 802, 18, "mixerOpen", mixerOpen16, 0 },
    { 803, 2, "mixerClose", mixerClose16, 0 },
    { 201, 0, "midiOutGetNumDevs", midiOutGetNumDevs16, 0 },
    { 202, 8, "midiOutGetDevCaps", midiOutGetDevCaps16, 0 },
    { 1210, 12, "mmioOpen", mmioOpen16, 0 },
    { 1211, 4, "mmioClose", mmioClose16, 0 },
    { 1212, 10, "mmioRead", mmioRead16, 0 },
    { 1213, 10, "mmioWrite", mmioWrite16, 0 },
    { 1214, 8, "mmioSeek", mmioSeek16, 0 },
    { 1223, 12, "mmioDescend", mmioDescend16, 0 },
    { 1224, 8, "mmioAscend", mmioAscend16, 0 },
    { 31, 22, "DriverCallback", DriverCallback16, 0 },
    { 2001, 16, "W98RW_MIDIINCB", MidiInCb16, 0 },
    { 607, 0, "timeGetTime", timeGetTime16, 0 },
    { 32, 0, "StackEnter", nothing16, 0 },
    { 33, 0, "StackLeave", nothing16, 0 },
    { 203, 8, "midiOutGetErrorText", midiOutGetErrorText16, 0 },
    { 204, 18, "midiOutOpen", midiOutOpen16, 0 },
    { 205, 2, "midiOutClose", midiOutClose16, 0 },
    { 208, 6, "midiOutShortMsg", midiOutShortMsg16, 0 },
    { 210, 2, "midiOutReset", midiOutReset16, 0 },
    { 216, 12, "midiOutMessage", midiOutMessage16, 0 },
    { 301, 0, "midiInGetNumDevs", midiInGetNumDevs16, 0 },
    { 302, 8, "midiInGetDevCaps", midiInGetDevCaps16, 0 },
    { 303, 8, "midiInGetErrorText", midiOutGetErrorText16, 0 },
    { 304, 18, "midiInOpen", midiInOpen16, 0 },
    { 305, 2, "midiInClose", midiInClose16, 0 },
    { 309, 2, "midiInStart", midiInStart16, 0 },
    { 310, 2, "midiInStop", midiInStop16, 0 },
    { 311, 2, "midiInReset", midiInReset16, 0 },
    { 313, 12, "midiInMessage", midiInMessage16, 0 },
    { 601, 6, "timeGetSystemTime", timeGetSystemTime16, 0 },
    { 602, 14, "timeSetEvent", timeSetEvent16, 0 },
    { 603, 2, "timeKillEvent", timeKillEvent16, 0 },
    { 604, 6, "timeGetDevCaps", timeGetDevCaps16, 0 },
    { 605, 2, "timeBeginPeriod", timeBeginPeriod16, 0 },
    { 606, 2, "timeEndPeriod", timeEndPeriod16, 0 },
    { 710, 2, "mciDriverYield", mciDriverYield16, 0 },
};
const struct w16builtin w16_mmsystem = { "MMSYSTEM", mmsystem_e, sizeof mmsystem_e / sizeof mmsystem_e[0] };

/* TimerCount(TIMERINFO FAR *): dwSize, ms since Windows started, ms of
 * this VM (the same here) */
static u32 TimerCount16(struct w16frame *f)
{
    u32 *t = (u32 *)P(f, 0);
    if (!t || t[0] < 12)
        return 0;
    t[1] = t[2] = GetTickCount();
    return 1;
}


/* MemManInfo(MEMMANINFO FAR *): dwSize, then the free largest block,
 * pages available and lockable, linear space, unlocked, free and total
 * pages, free linear space, swap file pages (DWORDs) and wPageSize */
static u32 MemManInfo16(struct w16frame *f)
{
    u32 *o = (u32 *)P(f, 0);
    if (!o || o[0] < 42)
        return 0;
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    u32 freep = (u32)(ms.dwAvailPhys >> 12), total = (u32)(ms.dwTotalPhys >> 12);
    o[1] = (u32)ms.dwAvailPhys;
    o[2] = freep;
    o[3] = freep;
    o[4] = (u32)(ms.dwTotalVirtual >> 12);
    o[5] = freep;
    o[6] = freep;
    o[7] = total;
    o[8] = (u32)(ms.dwAvailVirtual >> 12);
    o[9] = 0;
    *(u16 *)(o + 10) = 4096;
    return 1;
}

/* ModuleFirst / ModuleNext(MODULEENTRY FAR *): dwSize, szModule[10],
 * hModule, wcUsage, szExePath[256], wNext: our loaded NE modules */
static u32 module_entry(u8 *o, int from)
{
    for (int i = from; i < W16_MAXMOD; i++)
        if (w16_mods[i].name[0]) {
            memset(o + 4, 0, 10);
            strncpy_((char *)o + 4, w16_mods[i].name, 10);
            *(u16 *)(o + 14) = w16_mods[i].hmod;
            *(u16 *)(o + 16) = w16_mods[i].refs ? w16_mods[i].refs : 1;
            strncpy_((char *)o + 18, w16_mods[i].path[0] ? w16_mods[i].path : w16_mods[i].name, 256);
            *(u16 *)(o + 274) = (u16)(i + 1);
            return 1;
        }
    return 0;
}

static u32 ModuleFirst16(struct w16frame *f)
{
    u8 *o = (u8 *)P(f, 0);
    return o && *(u32 *)o >= 276 ? module_entry(o, 0) : 0;
}

static u32 ModuleNext16(struct w16frame *f)
{
    u8 *o = (u8 *)P(f, 0);
    return o && *(u32 *)o >= 276 ? module_entry(o, *(u16 *)(o + 274)) : 0;
}

static const struct w16entry toolhelp_e[] = {
    { 80, 4, "TimerCount", TimerCount16, 0 },
    { 59, 4, "ModuleFirst", ModuleFirst16, 0 },
    { 60, 4, "ModuleNext", ModuleNext16, 0 },
    { 72, 4, "MemManInfo", MemManInfo16, 0 },
};
const struct w16builtin w16_toolhelp = { "TOOLHELP", toolhelp_e, sizeof toolhelp_e / sizeof toolhelp_e[0] };

/* __fpMath: the floating point emulator's register-based entry; every
 * CPU we run on has an FPU, so the requests (BX = function) are done */
static u32 fpMath16(struct w16frame *f)
{
    (void)f;
    return 0;
}

static const struct w16entry win87em_e[] = {
    { 1, 0, "__fpMath", fpMath16, 0 },
};
const struct w16builtin w16_win87em = { "WIN87EM", win87em_e, sizeof win87em_e / sizeof win87em_e[0] };
