/* DirectInput devices: IDirectInputDevice 1/2/7/8 in ANSI and Unicode,
 * one implementation for every kind of device (keyboard, mouse,
 * joystick: struct dikind). The program's data format is translated to
 * the device's objects once, in SetDataFormat; input arrives as changes
 * of objects (di_input) and goes to the state and the buffer.
 * Semantics: DirectX SDK documentation (IDirectInputDevice reference,
 * "Device Data Formats", "Buffered and Immediate Data", "Cooperative
 * Levels") and Wine's dinput tests. Our choices are marked.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"


#define DEV(p) ((struct didev *)((struct iface *)(p))->obj)
#define PROP(g) ((UINT_PTR)(g))
#define MAXBUF 4096                 /* our limit on DIPROP_BUFFERSIZE */

/* ============================================================== kinds */

int dev_kinds(const struct dikind **list, int max)
{
    int n = 0;
    if (n < max) list[n++] = &kind_mouse;
    if (n < max) list[n++] = &kind_keyboard;
    return n + joy_kinds(list + n, max - n);
}

const struct dikind *dev_kind(REFGUID g)
{
    const struct dikind *list[8];
    int n = dev_kinds(list, 8);
    for (int i = 0; i < n; i++)
        if (same_guid(g, list[i]->guid))
            return list[i];
    return joy_by_guid(g);
}

static DWORD inst_of(DWORD t) { return DIDFT_GETINSTANCE(t); }

/* DIDEVICEINSTANCE A or W (the DirectX 3 size or the full one) */
void di_instance(const struct dikind *k, void *out, int wide, int is8, DWORD size)
{
    memset(out, 0, size);
    DIDEVICEINSTANCEA *a = out;     /* the fields before the names are the same in A and W */
    a->dwSize = size;
    a->guidInstance = *k->guid;
    a->guidProduct = *k->guid;
    a->dwDevType = is8 ? k->type8 : k->type7;
    if (wide) {
        DIDEVICEINSTANCEW *w = out;
        wide_from(w->tszInstanceName, k->name, MAX_PATH);
        wide_from(w->tszProductName, k->name, MAX_PATH);
        if (size >= sizeof *w) {
            w->wUsagePage = k->usage_page;
            w->wUsage = k->usage;
        }
    } else {
        strncpy_(a->tszInstanceName, k->name, MAX_PATH);
        strncpy_(a->tszProductName, k->name, MAX_PATH);
        if (size >= sizeof *a) {
            a->wUsagePage = k->usage_page;
            a->wUsage = k->usage;
        }
    }
}

/* ======================================================== the objects */

static void dev_free(struct didev *d)
{
    mem_free(d->ofs);
    mem_free(d->appdata);
    mem_free(d->val);
    mem_free(d->acc);
    mem_free(d->ax);
    mem_free(d->buf);
    d->ofs = NULL; d->appdata = NULL; d->val = d->acc = NULL; d->ax = NULL; d->buf = NULL;
}

/* bind an uninitialized device to its kind */
static HRESULT dev_bind(struct didev *d, const struct dikind *k)
{
    int n = k->nobj;
    d->ofs = mem_alloc(sizeof(int) * (unsigned)n);
    d->appdata = mem_alloc(sizeof(UINT_PTR) * (unsigned)n);
    d->val = mem_alloc(sizeof(LONG) * (unsigned)n);
    d->acc = mem_alloc(sizeof(LONG) * (unsigned)n);
    d->ax = mem_alloc(sizeof(struct axis) * (unsigned)n);
    if (!d->ofs || !d->appdata || !d->val || !d->acc || !d->ax) {
        dev_free(d);
        return DIERR_OUTOFMEMORY;
    }
    for (int i = 0; i < n; i++) {
        d->ofs[i] = -1;
        d->appdata[i] = (UINT_PTR)-1;
        d->ax[i].lmin = 0;
        d->ax[i].lmax = 0xFFFF;
        d->ax[i].sat = 10000;
        if (k->obj[i].type & DIDFT_POV)
            d->val[i] = -1;
    }
    d->k = k;
    d->absaxis = !(k == &kind_mouse);
    return DI_OK;
}

static struct didev *dev_new(int is8, int wide)
{
    struct didev *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->ia.vt = dev_vtA;
    d->iw.vt = dev_vtW;
    d->ia.obj = d->iw.obj = d;
    d->ref = 1;
    d->is8 = is8;
    d->coop = DISCL_NONEXCLUSIVE | DISCL_BACKGROUND;
    InitializeCriticalSection(&d->cs);
    InterlockedIncrement(&di_objects);
    (void)wide;
    return d;
}

HRESULT dev_create(struct di *di, REFGUID g, int wide, void **out, int iface8)
{
    const struct dikind *k = dev_kind(g);
    if (!k)
        return DIERR_DEVICENOTREG;
    struct didev *d = dev_new(di->is8, wide);
    if (!d)
        return DIERR_OUTOFMEMORY;
    HRESULT r = dev_bind(d, k);
    if (FAILED(r)) {
        DeleteCriticalSection(&d->cs);
        mem_free(d);
        InterlockedDecrement(&di_objects);
        return r;
    }
    d->version = di->version;
    d->di = di;
    InterlockedIncrement(&di->ref);
    (void)iface8;
    *out = wide ? (void *)&d->iw : (void *)&d->ia;
    return DI_OK;
}

static HRESULT WINAPI v_qi(void *self, REFIID iid, void **out);
static ULONG WINAPI v_release(void *self);

HRESULT dev_create_uninit(int is8, REFIID iid, void **out)
{
    struct didev *d = dev_new(is8, 0);
    if (!d)
        return E_OUTOFMEMORY;
    HRESULT r = v_qi(&d->ia, iid, out);
    v_release(&d->ia);
    return r;
}

/* ============================================================ IUnknown */

static HRESULT WINAPI v_qi(void *self, REFIID iid, void **out)
{
    struct didev *d = DEV(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same_guid(iid, &IID_IUnknown_))
        *out = self;
    else if (d->is8 ? same_guid(iid, &IID_IDirectInputDevice8A)
                    : same_guid(iid, &IID_IDirectInputDeviceA) || same_guid(iid, &IID_IDirectInputDevice2A) ||
                      same_guid(iid, &IID_IDirectInputDevice7A))
        *out = &d->ia;
    else if (d->is8 ? same_guid(iid, &IID_IDirectInputDevice8W)
                    : same_guid(iid, &IID_IDirectInputDeviceW) || same_guid(iid, &IID_IDirectInputDevice2W) ||
                      same_guid(iid, &IID_IDirectInputDevice7W))
        *out = &d->iw;
    if (!*out)
        return E_NOINTERFACE;
    InterlockedIncrement(&d->ref);
    return S_OK;
}

static ULONG WINAPI v_addref(void *self) { return (ULONG)InterlockedIncrement(&DEV(self)->ref); }

static void unacquire(struct didev *d);

static ULONG WINAPI v_release(void *self)
{
    struct didev *d = DEV(self);
    LONG r = InterlockedDecrement(&d->ref);
    if (r)
        return (ULONG)r;
    EnterCriticalSection(&d->cs);
    unacquire(d);
    LeaveCriticalSection(&d->cs);
    if (d->thread) {
        WaitForSingleObject(d->thread, 1000);
        CloseHandle(d->thread);
    }
    dev_free(d);
    DeleteCriticalSection(&d->cs);
    if (d->di)
        di_release(d->di);
    mem_free(d);
    InterlockedDecrement(&di_objects);
    return 0;
}

/* ======================================================= input arrives */

static DWORD axis_scale(const struct axis *a, LONG raw)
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
    return (DWORD)(a->lmin + (LONG)((span * (v + 32768) + 32768) / 65536));
}

/* A change of object i: buttons 0 or 80h, relative axes the movement,
 * absolute axes (joysticks) a value 0..65535, POVs hundredths of a
 * degree or -1. Goes to the state and, when the object is in the data
 * format and there is a buffer, into the buffer. */
void di_input(struct didev *d, int i, LONG value, DWORD ms, DWORD seq)
{
    const struct diobj *o = &d->k->obj[i];
    DWORD data;
    if (o->type & DIDFT_RELAXIS) {
        d->val[i] += value;         /* the position, for absolute mode */
        d->acc[i] += value;
        data = d->absaxis ? (DWORD)d->val[i] : (DWORD)value;
        if (!value)
            return;
    } else if (o->type & DIDFT_ABSAXIS) {
        LONG v = (LONG)axis_scale(&d->ax[i], value);
        if (v == d->val[i])
            return;
        d->val[i] = v;
        data = (DWORD)v;
    } else {
        if (d->val[i] == value)
            return;
        d->val[i] = value;
        data = (DWORD)value;
    }
    if (!d->acquired || d->ofs[i] < 0 || !d->bufsize)
        return;
    if (d->count == d->bufsize) {
        d->overflow = 1;            /* the newest is lost (our choice) */
        return;
    }
    DIDEVICEOBJECTDATA *e = &d->buf[(d->head + d->count) % d->bufsize];
    e->dwOfs = (DWORD)d->ofs[i];
    e->dwData = data;
    e->dwTimeStamp = ms;
    e->dwSequence = seq;
    e->uAppData = d->appdata[i];
    d->count++;
    if (d->event)
        SetEvent(d->event);
}

/* the window of a foreground device lost the activation */
static int top_is_foreground(HWND h)
{
    HWND f = GetForegroundWindow(), p;
    while ((p = GetParent(h)) != NULL)
        h = p;
    return f == h;
}

static void unacquire(struct didev *d)
{
    if (!d->acquired)
        return;
    d->acquired = 0;
    d->thread_stop = 1;
    if (d->k && d->k->unacquire)
        d->k->unacquire(d);
}

static void poll_dev(struct didev *d)
{
    if (!d->acquired)
        return;
    if ((d->coop & DISCL_FOREGROUND) && !top_is_foreground(d->hwnd)) {
        unacquire(d);
        d->lost = 1;
        if (d->event)
            SetEvent(d->event);
        return;
    }
    d->k->poll(d);
    if (d->dropped) {
        d->dropped = 0;
        unacquire(d);
        d->lost = 1;
        if (d->event)
            SetEvent(d->event);
    }
}

/* the error a call gets on an unacquired device: input lost once, then
 * not acquired */
static HRESULT not_acquired(struct didev *d)
{
    if (d->lost) {
        d->lost = 0;
        return DIERR_INPUTLOST;
    }
    return DIERR_NOTACQUIRED;
}

/* SetEventNotification: a thread of ours looks for input while the
 * device is acquired (our choice: the kernel queue has no wake-up) */
static DWORD WINAPI notify_thread(LPVOID p)
{
    struct didev *d = p;
    for (;;) {
        Sleep(8);
        EnterCriticalSection(&d->cs);
        int stop = d->thread_stop || !d->acquired || !d->event;
        if (!stop)
            poll_dev(d);
        LeaveCriticalSection(&d->cs);
        if (stop)
            return 0;
    }
}

static void start_thread(struct didev *d)
{
    if (!d->event || !d->acquired)
        return;
    d->thread_stop = 0;
    if (d->thread) {
        if (WaitForSingleObject(d->thread, 0) != WAIT_OBJECT_0)
            return;                 /* still running: it goes on */
        CloseHandle(d->thread);
    }
    DWORD tid;
    d->thread = CreateThread(NULL, 0, notify_thread, d, 0, &tid);
}

/* ======================================================== data format */

static int obj_of_type(const struct didev *d, DWORD t)
{
    for (int i = 0; i < d->k->nobj; i++) {
        DWORD ot = d->k->obj[i].type;
        if ((ot & t & 0xFF) && inst_of(ot) == inst_of(t))
            return i;
    }
    return -1;
}

static int size_of(DWORD type) { return (type & (DIDFT_AXIS | DIDFT_POV)) ? 4 : 1; }

static HRESULT WINAPI v_set_data_format(void *self, LPCDIDATAFORMAT f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!f)
        return E_POINTER;
    if (f->dwSize != sizeof(DIDATAFORMAT) || f->dwObjSize != sizeof(DIOBJECTDATAFORMAT) ||
        (f->dwDataSize & 3) || f->dwDataSize > 0x10000 || (f->dwNumObjs && !f->rgodf))
        return DIERR_INVALIDPARAM;
    if (f->dwFlags & ~(DWORD)(DIDF_ABSAXIS | DIDF_RELAXIS))
        return DIERR_INVALIDPARAM;
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
    if (d->acquired) {
        r = DIERR_ACQUIRED;
        goto out;
    }
    int n = d->k->nobj;
    int *ofs = mem_alloc(sizeof(int) * (unsigned)n);
    if (!ofs) {
        r = DIERR_OUTOFMEMORY;
        goto out;
    }
    for (int i = 0; i < n; i++)
        ofs[i] = -1;
    for (DWORD j = 0; j < f->dwNumObjs; j++) {
        const DIOBJECTDATAFORMAT *e = &f->rgodf[j];
        DWORD et = e->dwType, inst = inst_of(et);
        /* DirectX 3's dinput.h had 8-bit instances: its DIDFT_ANYINSTANCE
         * is 0000FF00h (Fallout's c_dfDIMouse), DirectX 5 made it 00FFFF00h */
        if (d->version < 0x0500 && inst == 0x00FF)
            inst = 0xFFFF;
        int found = -1;
        for (int i = 0; i < n && found < 0; i++) {
            const struct diobj *o = &d->k->obj[i];
            if (ofs[i] >= 0)
                continue;
            if ((et & 0xFF) && !(o->type & et & 0xFF))
                continue;
            if (inst != 0xFFFF && inst != inst_of(o->type))
                continue;
            if (et & (DIDFT_FFACTUATOR | DIDFT_FFEFFECTTRIGGER | DIDFT_OUTPUT))
                continue;           /* no force feedback, no outputs */
            if (e->pguid && !same_guid(e->pguid, o->guid))
                continue;
            if ((e->dwFlags & DIDOI_ASPECTMASK) && (o->flags & DIDOI_ASPECTMASK) &&
                (e->dwFlags & DIDOI_ASPECTMASK) != (o->flags & DIDOI_ASPECTMASK))
                continue;
            found = i;
        }
        if (found < 0) {
            if (et & DIDFT_OPTIONAL)
                continue;
            r = DIERR_INVALIDPARAM;
            break;
        }
        int sz = size_of(d->k->obj[found].type);
        if (e->dwOfs + (DWORD)sz > f->dwDataSize || (sz == 4 && (e->dwOfs & 3))) {
            r = DIERR_INVALIDPARAM;
            break;
        }
        ofs[found] = (int)e->dwOfs;
    }
    if (FAILED(r)) {
        mem_free(ofs);
        goto out;
    }
    mem_free(d->ofs);
    d->ofs = ofs;
    d->dsize = f->dwDataSize;
    d->fmt_set = 1;
    if (f->dwFlags & DIDF_ABSAXIS)
        d->absaxis = 1;
    else if (f->dwFlags & DIDF_RELAXIS)
        d->absaxis = 0;
    d->count = d->head = 0;
    d->overflow = 0;
out:
    LeaveCriticalSection(&d->cs);
    return r;
}

/* ============================================= cooperation, acquiring */

static HRESULT WINAPI v_set_cooperative_level(void *self, HWND h, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    DWORD ex = f & (DISCL_EXCLUSIVE | DISCL_NONEXCLUSIVE), fg = f & (DISCL_FOREGROUND | DISCL_BACKGROUND);
    if (f & ~(DWORD)(DISCL_EXCLUSIVE | DISCL_NONEXCLUSIVE | DISCL_FOREGROUND | DISCL_BACKGROUND | DISCL_NOWINKEY))
        return DIERR_INVALIDPARAM;
    if ((ex != DISCL_EXCLUSIVE && ex != DISCL_NONEXCLUSIVE) || (fg != DISCL_FOREGROUND && fg != DISCL_BACKGROUND))
        return DIERR_INVALIDPARAM;
    if (!h ? ex == DISCL_EXCLUSIVE || fg == DISCL_FOREGROUND : !IsWindow(h))
        return DIERR_INVALIDPARAM;
    if (ex == DISCL_EXCLUSIVE && fg == DISCL_BACKGROUND && !d->k->joy)
        return DIERR_UNSUPPORTED;   /* keyboard and mouse: not exclusive in the background */
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
    if (d->acquired)
        r = DIERR_ACQUIRED;
    else {
        d->hwnd = h;
        d->coop = f;
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_acquire(void *self)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
    if (d->acquired)
        r = DI_NOEFFECT;
    else if (!d->fmt_set)
        r = DIERR_INVALIDPARAM;
    else if ((d->coop & DISCL_FOREGROUND) && !top_is_foreground(d->hwnd))
        r = DIERR_OTHERAPPHASPRIO;
    else {
        for (int i = 0; i < d->k->nobj; i++)
            d->acc[i] = 0;
        r = d->k->acquire ? d->k->acquire(d) : DI_OK;
        if (SUCCEEDED(r)) {
            d->acquired = 1;
            d->lost = 0;
            d->count = d->head = 0;
            d->overflow = 0;
            start_thread(d);
        }
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_unacquire(void *self)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    EnterCriticalSection(&d->cs);
    HRESULT r = d->acquired ? DI_OK : DI_NOEFFECT;
    unacquire(d);
    d->lost = 0;
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_set_event_notification(void *self, HANDLE h)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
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

static HRESULT WINAPI v_get_device_state(void *self, DWORD n, LPVOID data)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!data)
        return E_POINTER;
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
    poll_dev(d);
    if (!d->acquired)
        r = not_acquired(d);
    else if (n != d->dsize)
        r = DIERR_INVALIDPARAM;
    else {
        u8 *p = data;
        memset(p, 0, n);
        for (int i = 0; i < d->k->nobj; i++) {
            int o = d->ofs[i];
            if (o < 0)
                continue;
            DWORD t = d->k->obj[i].type;
            if (t & DIDFT_RELAXIS) {
                LONG v = d->absaxis ? d->val[i] : d->acc[i];
                memcpy(p + o, &v, 4);
                d->acc[i] = 0;
            } else if (t & (DIDFT_ABSAXIS | DIDFT_POV)) {
                memcpy(p + o, &d->val[i], 4);
            } else {
                p[o] = (u8)d->val[i];
            }
        }
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_get_device_data(void *self, DWORD cb, LPDIDEVICEOBJECTDATA out, LPDWORD inout, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!inout)
        return E_POINTER;
    if (cb != sizeof(DIDEVICEOBJECTDATA_DX3) && cb != sizeof(DIDEVICEOBJECTDATA))
        return DIERR_INVALIDPARAM;
    if (f & ~(DWORD)DIGDD_PEEK)
        return DIERR_INVALIDPARAM;
    EnterCriticalSection(&d->cs);
    HRESULT r = DI_OK;
    poll_dev(d);
    if (!d->acquired) {
        r = not_acquired(d);
        goto out;
    }
    if (!d->bufsize) {
        r = DIERR_NOTBUFFERED;
        goto out;
    }
    DWORD want = *inout, n = d->count < want ? d->count : want;
    if (out)
        for (DWORD i = 0; i < n; i++)
            memcpy((u8 *)out + i * cb, &d->buf[(d->head + i) % d->bufsize], cb);
    *inout = n;
    if (d->overflow)
        r = DI_BUFFEROVERFLOW;
    if (!(f & DIGDD_PEEK)) {
        d->head = (d->head + n) % d->bufsize;
        d->count -= n;
        d->overflow = 0;
    }
out:
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_poll(void *self)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    EnterCriticalSection(&d->cs);
    poll_dev(d);
    HRESULT r = !d->acquired ? not_acquired(d) : d->k->polled ? DI_OK : DI_NOEFFECT;
    LeaveCriticalSection(&d->cs);
    return r;
}

/* ===================================================== capabilities */

static HRESULT WINAPI v_get_capabilities(void *self, LPDIDEVCAPS c)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!c)
        return E_POINTER;
    if (c->dwSize != sizeof(DIDEVCAPS_DX3) && c->dwSize != sizeof(DIDEVCAPS))
        return DIERR_INVALIDPARAM;
    DWORD size = c->dwSize;
    memset(c, 0, size);
    c->dwSize = size;
    c->dwFlags = d->k->attached(d->k) ? DIDC_ATTACHED : 0;
    if (d->k->polled)
        c->dwFlags |= DIDC_POLLEDDEVICE | DIDC_POLLEDDATAFORMAT;
    c->dwDevType = d->is8 ? d->k->type8 : d->k->type7;
    c->dwAxes = d->k->axes;
    c->dwButtons = d->k->buttons;
    c->dwPOVs = d->k->povs;
    return DI_OK;
}

/* the offset an object has for the program: in its data format, else in
 * the device's own (our choice for objects outside the format) */
static DWORD obj_ofs(const struct didev *d, int i)
{
    return d->fmt_set && d->ofs[i] >= 0 ? (DWORD)d->ofs[i] : d->k->obj[i].ofs;
}

static void obj_instance(const struct didev *d, int i, void *out, DWORD size, int wide)
{
    const struct diobj *o = &d->k->obj[i];
    memset(out, 0, size);
    DIDEVICEOBJECTINSTANCEA *a = out;   /* the same fields before the name */
    a->dwSize = size;
    a->guidType = *o->guid;
    a->dwOfs = obj_ofs(d, i);
    a->dwType = o->type;
    a->dwFlags = o->flags;
    if (wide) {
        DIDEVICEOBJECTINSTANCEW *w = out;
        wide_from(w->tszName, o->name, MAX_PATH);
        if (size >= sizeof *w) {
            w->wUsagePage = d->k->usage_page;
        }
    } else {
        strncpy_(a->tszName, o->name, MAX_PATH);
        if (size >= sizeof *a) {
            a->wUsagePage = d->k->usage_page;
        }
    }
}

static int inst_size_ok(DWORD s, int wide)
{
    return wide ? s == sizeof(DIDEVICEOBJECTINSTANCE_DX3W) || s == sizeof(DIDEVICEOBJECTINSTANCEW)
                : s == sizeof(DIDEVICEOBJECTINSTANCE_DX3A) || s == sizeof(DIDEVICEOBJECTINSTANCEA);
}

static HRESULT enum_objects(void *self, void *cb, void *ref, DWORD f, int wide)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!cb)
        return DIERR_INVALIDPARAM;
    DWORD types = f & 0xFF;
    for (int i = 0; i < d->k->nobj; i++) {
        const struct diobj *o = &d->k->obj[i];
        if (types && !(o->type & types))
            continue;
        if (f & (DIDFT_FFACTUATOR | DIDFT_FFEFFECTTRIGGER | DIDFT_OUTPUT | DIDFT_ALIAS | DIDFT_VENDORDEFINED))
            continue;               /* no object of ours has these */
        union { DIDEVICEOBJECTINSTANCEA a; DIDEVICEOBJECTINSTANCEW w; } oi;
        obj_instance(d, i, &oi, wide ? sizeof oi.w : sizeof oi.a, wide);
        BOOL r = wide ? ((LPDIENUMDEVICEOBJECTSCALLBACKW)cb)(&oi.w, ref)
                      : ((LPDIENUMDEVICEOBJECTSCALLBACKA)cb)(&oi.a, ref);
        if (r == DIENUM_STOP)
            break;
    }
    return DI_OK;
}

static HRESULT WINAPI v_enum_objectsA(void *self, LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, (void *)cb, ref, f, 0);
}

static HRESULT WINAPI v_enum_objectsW(void *self, LPDIENUMDEVICEOBJECTSCALLBACKW cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, (void *)cb, ref, f, 1);
}

/* the object a DIPROPHEADER (or GetObjectInfo) names: -2 the device */
static int find_obj(const struct didev *d, DWORD obj, DWORD how)
{
    switch (how) {
    case DIPH_DEVICE:
        return obj ? -1 : -2;
    case DIPH_BYOFFSET:
        for (int i = 0; i < d->k->nobj; i++)
            if (d->fmt_set ? d->ofs[i] == (int)obj : d->k->obj[i].ofs == obj)
                return i;
        return -1;
    case DIPH_BYID:
        return obj_of_type(d, obj);
    }
    return -1;
}

static HRESULT obj_info(void *self, void *out, DWORD obj, DWORD how, int wide)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!out)
        return E_POINTER;
    DWORD size = *(DWORD *)out;
    if (!inst_size_ok(size, wide) || how > DIPH_BYUSAGE)
        return DIERR_INVALIDPARAM;
    int i = find_obj(d, obj, how);
    if (i == -2)
        return DIERR_INVALIDPARAM;
    if (i < 0)
        return DIERR_OBJECTNOTFOUND;
    obj_instance(d, i, out, size, wide);
    return DI_OK;
}

static HRESULT WINAPI v_get_object_infoA(void *self, LPDIDEVICEOBJECTINSTANCEA o, DWORD obj, DWORD how)
{
    return obj_info(self, o, obj, how, 0);
}

static HRESULT WINAPI v_get_object_infoW(void *self, LPDIDEVICEOBJECTINSTANCEW o, DWORD obj, DWORD how)
{
    return obj_info(self, o, obj, how, 1);
}

static HRESULT dev_info(void *self, void *out, int wide)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!out)
        return E_POINTER;
    DWORD s = *(DWORD *)out;
    if (wide ? s != sizeof(DIDEVICEINSTANCE_DX3W) && s != sizeof(DIDEVICEINSTANCEW)
             : s != sizeof(DIDEVICEINSTANCE_DX3A) && s != sizeof(DIDEVICEINSTANCEA))
        return DIERR_INVALIDPARAM;
    di_instance(d->k, out, wide, d->is8, s);
    return DI_OK;
}

static HRESULT WINAPI v_get_device_infoA(void *self, LPDIDEVICEINSTANCEA o) { return dev_info(self, o, 0); }
static HRESULT WINAPI v_get_device_infoW(void *self, LPDIDEVICEINSTANCEW o) { return dev_info(self, o, 1); }

/* ========================================================= properties */

static HRESULT prop_header(const DIPROPHEADER *h, DWORD size)
{
    if (!h)
        return E_POINTER;
    if (h->dwHeaderSize != sizeof(DIPROPHEADER) || h->dwSize != size || h->dwHow > DIPH_BYUSAGE)
        return DIERR_INVALIDPARAM;
    return DI_OK;
}

static DWORD prop_size(UINT_PTR p)
{
    switch (p) {
    case PROP(DIPROP_RANGE): return sizeof(DIPROPRANGE);
    case PROP(DIPROP_GUIDANDPATH): return sizeof(DIPROPGUIDANDPATH);
    case PROP(DIPROP_INSTANCENAME): case PROP(DIPROP_PRODUCTNAME): case PROP(DIPROP_KEYNAME):
    case PROP(DIPROP_USERNAME): case PROP(DIPROP_TYPENAME): case PROP(DIPROP_GETPORTDISPLAYNAME):
        return sizeof(DIPROPSTRING);
    case PROP(DIPROP_APPDATA): return sizeof(DIPROPPOINTER);
    case PROP(DIPROP_CALIBRATION): return sizeof(DIPROPCAL);
    }
    return sizeof(DIPROPDWORD);
}

static int is_axis(const struct didev *d, int i) { return i >= 0 && (d->k->obj[i].type & DIDFT_AXIS); }

static HRESULT WINAPI v_get_property(void *self, REFGUID g, LPDIPROPHEADER h)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    UINT_PTR p = PROP(g);
    if (p > 0xFFFF)
        return DIERR_UNSUPPORTED;   /* no vendor properties */
    HRESULT r = prop_header(h, prop_size(p));
    if (FAILED(r))
        return r;
    int i = find_obj(d, h->dwObj, h->dwHow);
    if (i == -1)
        return DIERR_OBJECTNOTFOUND;
    DIPROPDWORD *dw = (DIPROPDWORD *)h;
    EnterCriticalSection(&d->cs);
    r = DI_OK;
    switch (p) {
    case PROP(DIPROP_BUFFERSIZE):
        if (i != -2) r = DIERR_INVALIDPARAM;
        else dw->dwData = d->bufsize;
        break;
    case PROP(DIPROP_AXISMODE):
        if (i != -2) r = DIERR_INVALIDPARAM;
        else dw->dwData = d->absaxis ? DIPROPAXISMODE_ABS : DIPROPAXISMODE_REL;
        break;
    case PROP(DIPROP_GRANULARITY):
        if (!is_axis(d, i)) r = DIERR_INVALIDPARAM;
        else dw->dwData = same_guid(d->k->obj[i].guid, &GUID_ZAxis) && d->k == &kind_mouse ? WHEEL_DELTA : 1;
        break;
    case PROP(DIPROP_RANGE): {
        DIPROPRANGE *pr = (DIPROPRANGE *)h;
        if (!is_axis(d, i)) r = DIERR_INVALIDPARAM;
        else if (d->k->obj[i].type & DIDFT_RELAXIS) { pr->lMin = DIPROPRANGE_NOMIN; pr->lMax = DIPROPRANGE_NOMAX; }
        else { pr->lMin = d->ax[i].lmin; pr->lMax = d->ax[i].lmax; }
        break;
    }
    case PROP(DIPROP_DEADZONE): case PROP(DIPROP_SATURATION):
        if (!is_axis(d, i) || (d->k->obj[i].type & DIDFT_RELAXIS)) r = DIERR_UNSUPPORTED;
        else dw->dwData = p == PROP(DIPROP_DEADZONE) ? d->ax[i].dead : d->ax[i].sat;
        break;
    case PROP(DIPROP_CALIBRATIONMODE):
        if (!d->k->joy) r = DIERR_UNSUPPORTED;
        else dw->dwData = DIPROPCALIBRATIONMODE_COOKED;
        break;
    case PROP(DIPROP_JOYSTICKID):
        if (!d->k->joy) r = DIERR_UNSUPPORTED;
        else dw->dwData = (DWORD)d->k->joy - 1;
        break;
    case PROP(DIPROP_GUIDANDPATH): {
        DIPROPGUIDANDPATH *gp = (DIPROPGUIDANDPATH *)h;
        if (i != -2) { r = DIERR_INVALIDPARAM; break; }
        memset(&gp->guidClass, 0, sizeof gp->guidClass);
        gp->guidClass = *d->k->guid;
        gp->wszPath[0] = 0;
        break;
    }
    case PROP(DIPROP_INSTANCENAME): case PROP(DIPROP_PRODUCTNAME): {
        DIPROPSTRING *s = (DIPROPSTRING *)h;
        if (i != -2) r = DIERR_INVALIDPARAM;
        else wide_from(s->wsz, d->k->name, MAX_PATH);
        break;
    }
    case PROP(DIPROP_KEYNAME): {
        DIPROPSTRING *s = (DIPROPSTRING *)h;
        if (i < 0 || d->k != &kind_keyboard) r = DIERR_INVALIDPARAM;
        else wide_from(s->wsz, d->k->obj[i].name, MAX_PATH);
        break;
    }
    case PROP(DIPROP_SCANCODE):
        if (i < 0 || d->k != &kind_keyboard) r = DIERR_INVALIDPARAM;
        else dw->dwData = d->k->obj[i].scan;
        break;
    case PROP(DIPROP_USERNAME): {
        DIPROPSTRING *s = (DIPROPSTRING *)h;
        s->wsz[0] = 0;
        r = DI_NOEFFECT;            /* no user has the device */
        break;
    }
    case PROP(DIPROP_APPDATA): {
        DIPROPPOINTER *pp = (DIPROPPOINTER *)h;
        if (i < 0) r = DIERR_INVALIDPARAM;
        else if (d->appdata[i] == (UINT_PTR)-1) r = DIERR_OBJECTNOTFOUND;
        else pp->uData = d->appdata[i];
        break;
    }
    default:
        r = DIERR_UNSUPPORTED;      /* VIDPID, force feedback ... */
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

static HRESULT WINAPI v_set_property(void *self, REFGUID g, LPCDIPROPHEADER h)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    UINT_PTR p = PROP(g);
    if (p > 0xFFFF)
        return DIERR_UNSUPPORTED;
    HRESULT r = prop_header(h, prop_size(p));
    if (FAILED(r))
        return r;
    int i = find_obj(d, h->dwObj, h->dwHow);
    if (i == -1)
        return DIERR_OBJECTNOTFOUND;
    const DIPROPDWORD *dw = (const DIPROPDWORD *)h;
    EnterCriticalSection(&d->cs);
    r = DI_OK;
    switch (p) {
    case PROP(DIPROP_BUFFERSIZE): {
        if (i != -2) { r = DIERR_INVALIDPARAM; break; }
        if (d->acquired) { r = DIERR_ACQUIRED; break; }
        DWORD n = dw->dwData > MAXBUF ? MAXBUF : dw->dwData;
        DIDEVICEOBJECTDATA *b = n ? mem_alloc(sizeof *b * n) : NULL;
        if (n && !b) { r = DIERR_OUTOFMEMORY; break; }
        mem_free(d->buf);
        d->buf = b;
        d->bufsize = n;
        d->head = d->count = 0;
        d->overflow = 0;
        if (dw->dwData > MAXBUF)
            r = DI_PROPNOEFFECT;    /* our limit (our choice) */
        break;
    }
    case PROP(DIPROP_AXISMODE):
        if (i != -2 || dw->dwData > DIPROPAXISMODE_REL) { r = DIERR_INVALIDPARAM; break; }
        if (d->acquired) { r = DIERR_ACQUIRED; break; }
        d->absaxis = dw->dwData == DIPROPAXISMODE_ABS;
        break;
    case PROP(DIPROP_RANGE): case PROP(DIPROP_DEADZONE): case PROP(DIPROP_SATURATION): {
        if (!d->k->joy) { r = DIERR_UNSUPPORTED; break; }
        if (i >= 0 && !is_axis(d, i)) { r = DIERR_INVALIDPARAM; break; }
        if (p == PROP(DIPROP_RANGE)) {
            const DIPROPRANGE *pr = (const DIPROPRANGE *)h;
            if (pr->lMin >= pr->lMax) { r = DIERR_INVALIDPARAM; break; }
        } else if (dw->dwData > 10000) {
            r = DIERR_INVALIDPARAM;
            break;
        }
        for (int j = 0; j < d->k->nobj; j++) {
            if (!(d->k->obj[j].type & DIDFT_ABSAXIS) || (i >= 0 && j != i))
                continue;
            if (p == PROP(DIPROP_RANGE)) {
                d->ax[j].lmin = ((const DIPROPRANGE *)h)->lMin;
                d->ax[j].lmax = ((const DIPROPRANGE *)h)->lMax;
            } else if (p == PROP(DIPROP_DEADZONE)) {
                d->ax[j].dead = dw->dwData;
            } else {
                d->ax[j].sat = dw->dwData;
            }
            d->val[j] = (LONG)axis_scale(&d->ax[j], 32768);    /* until the next reading */
        }
        for (int j = 0; j < 8; j++)
            d->jraw[j] = 0xFFFFFFFFu;  /* the next poll reports every axis again */
        break;
    }
    case PROP(DIPROP_CALIBRATIONMODE):
        if (!d->k->joy) r = DIERR_UNSUPPORTED;
        else if (dw->dwData > DIPROPCALIBRATIONMODE_RAW) r = DIERR_INVALIDPARAM;
        break;
    case PROP(DIPROP_APPDATA):
        if (i < 0) r = DIERR_INVALIDPARAM;
        else d->appdata[i] = ((const DIPROPPOINTER *)h)->uData;
        break;
    default:
        r = DIERR_UNSUPPORTED;
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

/* ============================================================== other */

static HRESULT WINAPI v_run_control_panel(void *self, HWND h, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    (void)h;
    if (f)
        return DIERR_INVALIDPARAM;
    return DI_OK;
}

static HRESULT WINAPI v_initialize(void *self, HINSTANCE hi, DWORD v, REFGUID g)
{
    struct didev *d = DEV(self);
    if (!hi)
        return DIERR_INVALIDPARAM;
    HRESULT r = di_check_version(v, d->is8);
    if (FAILED(r))
        return r;
    if (!g)
        return E_POINTER;
    const struct dikind *k = dev_kind(g);
    if (!k)
        return DIERR_DEVICENOTREG;
    EnterCriticalSection(&d->cs);
    if (d->k) {
        r = d->k == k ? S_FALSE : DIERR_ACQUIRED;
        if (d->acquired)
            r = DIERR_ACQUIRED;
    } else {
        kbm_init();
        r = dev_bind(d, k);
        d->version = v;
    }
    LeaveCriticalSection(&d->cs);
    return r;
}

/* force feedback: none of our devices has it */
static HRESULT WINAPI v_create_effect(void *self, REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT *out, LPUNKNOWN u)
{
    (void)g; (void)e; (void)u;
    if (!DEV(self)->k)
        return DIERR_NOTINITIALIZED;
    if (out)
        *out = NULL;
    return DIERR_UNSUPPORTED;
}

static HRESULT WINAPI v_enum_effects(void *self, void *cb, LPVOID ref, DWORD t)
{
    (void)cb; (void)ref; (void)t;
    return DEV(self)->k ? DI_OK : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_get_effect_info(void *self, void *ei, REFGUID g)
{
    (void)ei; (void)g;
    return DEV(self)->k ? DIERR_DEVICENOTREG : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_get_ff_state(void *self, LPDWORD out)
{
    (void)out;
    return DEV(self)->k ? DIERR_UNSUPPORTED : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_send_ff_command(void *self, DWORD f)
{
    (void)f;
    return DEV(self)->k ? DIERR_UNSUPPORTED : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_enum_created_effects(void *self, LPDIENUMCREATEDEFFECTOBJECTSCALLBACK cb, LPVOID ref, DWORD f)
{
    (void)cb; (void)ref;
    if (f)
        return DIERR_INVALIDPARAM;
    return DEV(self)->k ? DI_OK : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_escape(void *self, LPDIEFFESCAPE e)
{
    (void)e;
    return DEV(self)->k ? DIERR_UNSUPPORTED : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_send_device_data(void *self, DWORD cb, LPCDIDEVICEOBJECTDATA data, LPDWORD inout, DWORD f)
{
    (void)cb; (void)data; (void)f;
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!d->acquired)
        return DIERR_NOTACQUIRED;
    if (inout)
        *inout = 0;
    return DIERR_UNSUPPORTED;       /* no outputs (keyboard lights: not ours) */
}

static HRESULT WINAPI v_enum_effects_in_file(void *self, const void *file, void *cb, LPVOID ref, DWORD f)
{
    (void)file; (void)cb; (void)ref; (void)f;
    return DEV(self)->k ? DIERR_UNSUPPORTED : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_write_effect_to_file(void *self, const void *file, DWORD n, LPDIFILEEFFECT e, DWORD f)
{
    (void)file; (void)n; (void)e; (void)f;
    return DEV(self)->k ? DIERR_UNSUPPORTED : DIERR_NOTINITIALIZED;
}

static HRESULT WINAPI v_build_action_mapA(void *self, LPDIACTIONFORMATA af, LPCSTR user, DWORD f)
{
    return dev_build_action_map(DEV(self), af, user, f, 0);
}

static HRESULT WINAPI v_build_action_mapW(void *self, LPDIACTIONFORMATW af, LPCWSTR user, DWORD f)
{
    return dev_build_action_map(DEV(self), af, user, f, 1);
}

static HRESULT WINAPI v_set_action_mapA(void *self, LPDIACTIONFORMATA af, LPCSTR user, DWORD f)
{
    return dev_set_action_map(DEV(self), af, user, f, 0);
}

static HRESULT WINAPI v_set_action_mapW(void *self, LPDIACTIONFORMATW af, LPCWSTR user, DWORD f)
{
    return dev_set_action_map(DEV(self), af, user, f, 1);
}

static HRESULT WINAPI v_get_image_info(void *self, void *ii)
{
    (void)ii;
    return DEV(self)->k ? DIERR_NOTFOUND : DIERR_NOTINITIALIZED;   /* no device images */
}

/* One table for DirectInputDevice 1, 2, 7 and 8: each version adds
 * methods at the end of the one before. */
const void *const dev_vtA[] = {
    v_qi, v_addref, v_release, v_get_capabilities, v_enum_objectsA, v_get_property, v_set_property,
    v_acquire, v_unacquire, v_get_device_state, v_get_device_data, v_set_data_format,
    v_set_event_notification, v_set_cooperative_level, v_get_object_infoA, v_get_device_infoA,
    v_run_control_panel, v_initialize,
    v_create_effect, v_enum_effects, v_get_effect_info, v_get_ff_state, v_send_ff_command,
    v_enum_created_effects, v_escape, v_poll, v_send_device_data,
    v_enum_effects_in_file, v_write_effect_to_file,
    v_build_action_mapA, v_set_action_mapA, v_get_image_info,
};
const void *const dev_vtW[] = {
    v_qi, v_addref, v_release, v_get_capabilities, v_enum_objectsW, v_get_property, v_set_property,
    v_acquire, v_unacquire, v_get_device_state, v_get_device_data, v_set_data_format,
    v_set_event_notification, v_set_cooperative_level, v_get_object_infoW, v_get_device_infoW,
    v_run_control_panel, v_initialize,
    v_create_effect, v_enum_effects, v_get_effect_info, v_get_ff_state, v_send_ff_command,
    v_enum_created_effects, v_escape, v_poll, v_send_device_data,
    v_enum_effects_in_file, v_write_effect_to_file,
    v_build_action_mapW, v_set_action_mapW, v_get_image_info,
};

/* for action.c */
HRESULT dev_set_format(struct didev *d, const DIDATAFORMAT *f) { return v_set_data_format(&d->ia, f); }
HRESULT dev_set_prop(struct didev *d, REFGUID g, const DIPROPHEADER *h) { return v_set_property(&d->ia, g, h); }
ULONG dev_release(void *iface) { return v_release(iface); }
