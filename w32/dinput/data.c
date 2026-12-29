/* What a DirectInput device gives the program: input arrives as changes of
 * objects (di_input) and goes to the state, which is kept as the program's
 * data format has it, and to the buffer; GetDeviceState, GetDeviceData,
 * Poll and event notification. Semantics: DirectX SDK documentation
 * ("Buffered and Immediate Data", IDirectInputDevice reference) and Wine's
 * dinput tests. Our choices are marked.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dev.h"
#include "../../common/vendor/process.h"

/* ======================================================= input arrives */

LONG axis_scale(const struct objstate *a, LONG raw)
{
    /* raw 0..65535, centre 32768; dead zone and saturation in 1/10000
     * of the half range around the centre, then the program's range */
    LONG c = raw - 32768, m = c < 0 ? -c : c;
    LONG dz = (LONG)(a->dead * 32768u / 10000u), sat = (LONG)(a->sat * 32768u / 10000u);
    if (sat <= dz)
        sat = dz + 1;
    LONG v;                         /* -32768..32768 after both */
    if (m <= dz)
        v = 0;
    else if (m >= sat)
        v = 32768;
    else
        v = (LONG)((s64)(m - dz) * 32768 / (sat - dz));
    if (c < 0)
        v = -v;
    s64 span = (s64)a->lmax - a->lmin;
    return a->lmin + (LONG)((span * (v + 32768) + 32768) / 65536);
}

/* An object in the program's structure: axes and POVs four bytes, buttons
 * one. A relative axis has the movement since the last GetDeviceState, in
 * absolute mode its position. */
static void put_state(struct didev *d, const struct objstate *o, DWORD type, LONG value)
{
    BYTE *at = d->state + o->ofs;
    if (!(type & (DIDFT_AXIS | DIDFT_POV))) {
        *at = (BYTE)value;
    } else if (!(type & DIDFT_RELAXIS) || d->absaxis) {
        *(LONG *)at = value;
    } else {
        *(LONG *)at += value;
        d->moved = 1;
    }
}

void state_begin(struct didev *d)
{
    if (!d->state)
        return;
    memset(d->state, 0, d->dsize);
    for (int i = 0; i < d->nohat; i++)
        *(LONG *)(d->state + d->hat[i]) = -1;
    for (int i = 0; i < d->k->nobj; i++) {
        const struct objstate *o = &d->o[i];
        DWORD type = d->k->obj[i].type;
        if (o->val && o->ofs >= 0 && (!(type & DIDFT_RELAXIS) || d->absaxis))
            put_state(d, o, type, o->val);
    }
    d->moved = 0;
}

void empty_buffer(struct didev *d)
{
    d->count = d->head = 0;
    d->overflow = 0;
}

/* A change of object i: buttons 0 or 80h, relative axes the movement,
 * absolute axes (joysticks) a value 0..65535, POVs hundredths of a
 * degree or -1. When the object is in the data format of an acquired
 * device it goes to the state and, if there is one, into the buffer. */
void di_input(struct didev *d, int i, LONG value, DWORD ms, DWORD seq)
{
    struct objstate *o = &d->o[i];
    DWORD type = d->k->obj[i].type;
    if (type & DIDFT_RELAXIS) {
        if (!value)
            return;
        o->val += value;            /* the position, for absolute mode */
        if (d->absaxis)
            value = o->val;
    } else {
        if (type & DIDFT_ABSAXIS)
            value = axis_scale(o, value);
        if (o->val == value)
            return;
        o->val = value;
    }
    if (!d->acquired || o->ofs < 0)
        return;
    put_state(d, o, type, value);
    if (!d->bufsize)
        return;
    if (d->count == d->bufsize) {
        d->overflow = 1;            /* the newest is lost (our choice) */
        return;
    }
    DWORD at = d->head + d->count++;
    d->buf[at < d->bufsize ? at : at - d->bufsize] = (DIDEVICEOBJECTDATA){
        .dwOfs = (DWORD)o->ofs, .dwData = (DWORD)value, .dwTimeStamp = ms, .dwSequence = seq, .uAppData = o->appdata,
    };
    if (d->event)
        SetEvent(d->event);
}

/* nothing came to an acquired device since the last look */
static inline int quiet(const struct didev *d) { return d->next && *d->next == d->kseq; }

static inline int in_front(const struct didev *d)
{
    return !(d->coop & DISCL_FOREGROUND) || d->hwnd == GetForegroundWindow() || top_is_foreground(d->hwnd);
}

/* take what came; poll: the program called Poll. A joystick is read by
 * Poll alone, the calls that give the data only see it lose the foreground. */
static void poll_dev(struct didev *d, int poll)
{
    if (!d->acquired)
        return;
    int gone = !in_front(d);
    if (!gone && (quiet(d) || (d->k->polled && !poll)))
        return;
    if (!gone) {
        d->k->poll(d);
        gone = d->dropped;
        d->dropped = 0;
    }
    if (gone) {
        dev_unacquire(d);
        d->lost = 1;
        if (d->event)
            SetEvent(d->event);
    }
}

/* the error a call gets on an unacquired device: input lost once, then
 * not acquired; a joystick's stays lost until Acquire or Unacquire */
static HRESULT not_acquired(struct didev *d)
{
    int lost = d->lost;
    if (!d->k->polled)
        d->lost = 0;
    return lost ? DIERR_INPUTLOST : DIERR_NOTACQUIRED;
}

/* SetEventNotification: a thread of ours takes the input as it comes while
 * the device is acquired. It waits in the kernel for the next event of the
 * input queue and goes before the program's threads, or an event would wait
 * until a program that computes has used up its quantum. Input without the
 * queue (INT 33h) is looked for every 8 ms (our choice). The time also
 * bounds how late the loss of the foreground is noticed. A joystick has no
 * thread: Poll sets its event. */
#define LOOK_MS 8
#define GUARD_MS 50

static DWORD (WINAPI *k_wait)(DWORD ms, DWORD how, DWORD seen);
static void (WINAPI *k_wake)(DWORD tid);

static DWORD WINAPI notify_thread(LPVOID p)
{
    struct didev *d = p;
    for (;;) {
        EnterCriticalSection(&d->cs);
        poll_dev(d, 0);
        int on = d->running = d->notifying;
        DWORD seen = d->kseq;
        LeaveCriticalSection(&d->cs);
        if (!on)
            return 0;
        if (k_wait && d->next)
            k_wait(GUARD_MS, W98RW_WAIT_INPUT, seen);
        else
            Sleep(LOOK_MS);
    }
}

/* the thread that was told to stop is past the device's lock */
void notify_end(struct didev *d)
{
    if (!d->thread)
        return;
    WaitForSingleObject(d->thread, 1000);
    CloseHandle(d->thread);
    d->thread = NULL;
}

void notify_start(struct didev *d)
{
    if (!d->event || d->k->polled)
        return;
    int runs = d->thread && d->running;
    d->notifying = 1;
    if (runs)
        return;                     /* it had not looked since: it goes on */
    notify_end(d);
    if (!k_wait) {
        HMODULE k = GetModuleHandleA("KERNEL32.DLL");
        k_wake = (void *)GetProcAddress(k, "W98RW_Wake");
        k_wait = (void *)GetProcAddress(k, "W98RW_WaitMessage");
    }
    d->thread = CreateThread(NULL, 0, notify_thread, d, 0, &d->thread_id);
    d->running = d->thread != NULL;
    if (d->thread)
        SetThreadPriority(d->thread, THREAD_PRIORITY_TIME_CRITICAL);
}

void notify_stop(struct didev *d)
{
    d->notifying = 0;
    if (d->thread && k_wake)
        k_wake(d->thread_id);
}

HRESULT WINAPI v_set_event_notification(void *self, HANDLE h)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    EnterCriticalSection(&d->cs);
    HRESULT r = d->k->polled ? DI_POLLEDDEVICE : DI_OK;
    if (d->acquired)
        r = DIERR_ACQUIRED;
    else if (h && WaitForSingleObject(h, 0) == WAIT_FAILED)
        r = DIERR_INVALIDPARAM;     /* not an event */
    else
        d->event = h;
    LeaveCriticalSection(&d->cs);
    return r;
}

/* ================================================================ data */

static HRESULT get_state(struct didev *d, DWORD n, u8 *p)
{
    poll_dev(d, 0);
    if (!d->acquired)
        return not_acquired(d);
    if (n != d->dsize)
        return DIERR_INVALIDPARAM;
    memcpy(p, d->state, n);
    if (d->moved) {                 /* relative axes start again */
        d->moved = 0;
        for (int i = 0; i < d->k->nobj; i++)
            if ((d->k->obj[i].type & DIDFT_RELAXIS) && d->o[i].ofs >= 0)
                *(LONG *)(d->state + d->o[i].ofs) = 0;
    }
    return DI_OK;
}

HRESULT WINAPI v_get_device_state(void *self, DWORD n, LPVOID data)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!data)
        return E_POINTER;
    return LOCKED(d, get_state(d, n, data));
}

static HRESULT get_data(struct didev *d, DWORD cb, void *out, DWORD *inout, int peek)
{
    poll_dev(d, 0);
    if (!d->acquired)
        return not_acquired(d);
    if (!d->bufsize)
        return DIERR_NOTBUFFERED;
    DWORD n = d->count < *inout ? d->count : *inout;
    DWORD at = d->head;
    for (DWORD i = 0; i < n; i++) {
        if (out)
            memcpy((u8 *)out + i * cb, &d->buf[at], cb);
        if (++at == d->bufsize)
            at = 0;
    }
    *inout = n;
    HRESULT r = d->overflow ? DI_BUFFEROVERFLOW : DI_OK;
    if (!peek) {
        d->head = at;
        d->count -= n;
        d->overflow = 0;
    }
    return r;
}

HRESULT WINAPI v_get_device_data(void *self, DWORD cb, LPDIDEVICEOBJECTDATA out, LPDWORD inout, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!inout)
        return E_POINTER;
    if ((cb != sizeof(DIDEVICEOBJECTDATA_DX3) && cb != sizeof(DIDEVICEOBJECTDATA)) || (f & ~(DWORD)DIGDD_PEEK))
        return DIERR_INVALIDPARAM;
    return LOCKED(d, get_data(d, cb, out, inout, f != 0));
}

/* For a keyboard or a mouse there is nothing to do: the calls that give the
 * data look themselves. Windows 98 SE answers DI_OK then too, not
 * DI_NOEFFECT as documented. */
HRESULT WINAPI v_poll(void *self)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!d->k->polled && d->acquired && in_front(d))
        return DI_OK;
    EnterCriticalSection(&d->cs);
    poll_dev(d, 1);
    HRESULT r = d->acquired ? DI_OK : not_acquired(d);
    LeaveCriticalSection(&d->cs);
    return r;
}
