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

/* call, with the device to itself */
#define LOCKED(d, call) ({ \
    EnterCriticalSection(&(d)->cs); \
    HRESULT r_ = (call); \
    LeaveCriticalSection(&(d)->cs); \
    r_; })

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
    return NULL;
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
    DIDEVICEINSTANCEW *w = out;
    put_name(wide ? (void *)w->tszInstanceName : a->tszInstanceName, k->name, wide);
    put_name(wide ? (void *)w->tszProductName : a->tszProductName, k->name, wide);
    if (size < (wide ? sizeof *w : sizeof *a))
        return;
    *(wide ? &w->wUsagePage : &a->wUsagePage) = k->usage_page;
    *(wide ? &w->wUsage : &a->wUsage) = k->usage;
}

/* ======================================================== the objects */

static const void *const dev_vtA[], *const dev_vtW[];

/* bind an uninitialized device to its kind */
static HRESULT dev_bind(struct didev *d, const struct dikind *k)
{
    d->o = mem_alloc(sizeof *d->o * (unsigned)k->nobj);
    if (!d->o)
        return DIERR_OUTOFMEMORY;
    for (int i = 0; i < k->nobj; i++)
        d->o[i] = (struct objstate){ .ofs = -1, .appdata = (UINT_PTR)-1, .val = k->obj[i].type & DIDFT_POV ? -1 : 0,
                                     .lmax = 0xFFFF, .sat = 10000 };
    d->k = k;
    d->absaxis = k != &kind_mouse;
    return DI_OK;
}

static struct didev *dev_new(int is8)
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
    return d;
}

static HRESULT WINAPI v_qi(void *self, REFIID iid, void **out);
static ULONG WINAPI v_release(void *self);

HRESULT dev_create(struct di *di, REFGUID g, int wide, void **out)
{
    const struct dikind *k = dev_kind(g);
    if (!k)
        return DIERR_DEVICENOTREG;
    struct didev *d = dev_new(di->is8);
    if (!d)
        return DIERR_OUTOFMEMORY;
    d->version = di->version;
    d->di = di;
    InterlockedIncrement(&di->ref);
    HRESULT r = dev_bind(d, k);
    if (FAILED(r))
        v_release(&d->ia);
    else
        *out = wide ? &d->iw : &d->ia;
    return r;
}

HRESULT dev_create_uninit(int is8, REFIID iid, void **out)
{
    struct didev *d = dev_new(is8);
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
    mem_free(d->o);
    mem_free(d->buf);
    DeleteCriticalSection(&d->cs);
    if (d->di)
        di_release(d->di);
    mem_free(d);
    InterlockedDecrement(&di_objects);
    return 0;
}

/* ======================================================= input arrives */

static LONG axis_scale(const struct objstate *a, LONG raw)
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

/* A change of object i: buttons 0 or 80h, relative axes the movement,
 * absolute axes (joysticks) a value 0..65535, POVs hundredths of a
 * degree or -1. Goes to the state and, when the object is in the data
 * format and there is a buffer, into the buffer. */
void di_input(struct didev *d, int i, LONG value, DWORD ms, DWORD seq)
{
    struct objstate *o = &d->o[i];
    DWORD type = d->k->obj[i].type;
    if (type & DIDFT_RELAXIS) {
        if (!value)
            return;
        o->val += value;            /* the position, for absolute mode */
        o->acc += value;
        if (d->absaxis)
            value = o->val;
    } else {
        if (type & DIDFT_ABSAXIS)
            value = axis_scale(o, value);
        if (o->val == value)
            return;
        o->val = value;
    }
    if (!d->acquired || o->ofs < 0 || !d->bufsize)
        return;
    if (d->count == d->bufsize) {
        d->overflow = 1;            /* the newest is lost (our choice) */
        return;
    }
    d->buf[(d->head + d->count++) % d->bufsize] = (DIDEVICEOBJECTDATA){
        .dwOfs = (DWORD)o->ofs, .dwData = (DWORD)value, .dwTimeStamp = ms, .dwSequence = seq, .uAppData = o->appdata,
    };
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
    int gone = (d->coop & DISCL_FOREGROUND) && !top_is_foreground(d->hwnd);
    if (!gone) {
        d->k->poll(d);
        gone = d->dropped;
        d->dropped = 0;
    }
    if (gone) {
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
    int lost = d->lost;
    d->lost = 0;
    return lost ? DIERR_INPUTLOST : DIERR_NOTACQUIRED;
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

/* can object o be the one the format's entry e asks for? */
static int entry_fits(const DIOBJECTDATAFORMAT *e, DWORD inst, const struct diobj *o)
{
    DWORD asp = e->dwFlags & DIDOI_ASPECTMASK, oasp = o->flags & DIDOI_ASPECTMASK;
    return (!(e->dwType & 0xFF) || (o->type & e->dwType & 0xFF)) &&
           (inst == 0xFFFF || inst == inst_of(o->type)) &&
           !(e->dwType & (DIDFT_FFACTUATOR | DIDFT_FFEFFECTTRIGGER | DIDFT_OUTPUT)) &&  /* no such objects */
           (!e->pguid || same_guid(e->pguid, o->guid)) && (!asp || !oasp || asp == oasp);
}

/* the offset of each of the device's objects, in ofs */
static HRESULT place_objects(const struct didev *d, const DIDATAFORMAT *f, int *ofs)
{
    int n = d->k->nobj;
    for (int i = 0; i < n; i++)
        ofs[i] = -1;
    for (DWORD j = 0; j < f->dwNumObjs; j++) {
        const DIOBJECTDATAFORMAT *e = &f->rgodf[j];
        DWORD inst = inst_of(e->dwType);
        /* DirectX 3's dinput.h had 8-bit instances: its DIDFT_ANYINSTANCE
         * is 0000FF00h (Fallout's c_dfDIMouse), DirectX 5 made it 00FFFF00h */
        if (d->version < 0x0500 && inst == 0x00FF)
            inst = 0xFFFF;
        int i = 0;
        while (i < n && (ofs[i] >= 0 || !entry_fits(e, inst, &d->k->obj[i])))
            i++;
        if (i == n) {
            if (e->dwType & DIDFT_OPTIONAL)
                continue;
            return DIERR_INVALIDPARAM;
        }
        DWORD sz = d->k->obj[i].type & (DIDFT_AXIS | DIDFT_POV) ? 4 : 1;
        if (e->dwOfs + sz > f->dwDataSize || (sz == 4 && (e->dwOfs & 3)))
            return DIERR_INVALIDPARAM;
        ofs[i] = (int)e->dwOfs;
    }
    return DI_OK;
}

static void empty_buffer(struct didev *d)
{
    d->count = d->head = 0;
    d->overflow = 0;
}

static HRESULT set_format(struct didev *d, const DIDATAFORMAT *f)
{
    if (d->acquired)
        return DIERR_ACQUIRED;
    int *ofs = mem_alloc_raw(sizeof *ofs * (unsigned)d->k->nobj);
    if (!ofs)
        return DIERR_OUTOFMEMORY;
    HRESULT r = place_objects(d, f, ofs);
    if (SUCCEEDED(r)) {
        for (int i = 0; i < d->k->nobj; i++)
            d->o[i].ofs = ofs[i];
        d->dsize = f->dwDataSize;
        d->fmt_set = 1;
        if (f->dwFlags)
            d->absaxis = (f->dwFlags & DIDF_ABSAXIS) != 0;
        empty_buffer(d);
    }
    mem_free(ofs);
    return r;
}

static HRESULT WINAPI v_set_data_format(void *self, LPCDIDATAFORMAT f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!f)
        return E_POINTER;
    if (f->dwSize != sizeof(DIDATAFORMAT) || f->dwObjSize != sizeof(DIOBJECTDATAFORMAT) ||
        (f->dwDataSize & 3) || f->dwDataSize > 0x10000 || (f->dwNumObjs && !f->rgodf) ||
        (f->dwFlags & ~(DWORD)(DIDF_ABSAXIS | DIDF_RELAXIS)))
        return DIERR_INVALIDPARAM;
    return LOCKED(d, set_format(d, f));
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

static HRESULT acquire(struct didev *d)
{
    if (d->acquired)
        return DI_NOEFFECT;
    if (!d->fmt_set)
        return DIERR_INVALIDPARAM;
    if ((d->coop & DISCL_FOREGROUND) && !top_is_foreground(d->hwnd))
        return DIERR_OTHERAPPHASPRIO;
    for (int i = 0; i < d->k->nobj; i++)
        d->o[i].acc = 0;
    HRESULT r = d->k->acquire(d);
    if (SUCCEEDED(r)) {
        d->acquired = 1;
        d->lost = 0;
        empty_buffer(d);
        start_thread(d);
    }
    return r;
}

static HRESULT WINAPI v_acquire(void *self)
{
    struct didev *d = DEV(self);
    return d->k ? LOCKED(d, acquire(d)) : DIERR_NOTINITIALIZED;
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

static HRESULT get_state(struct didev *d, DWORD n, u8 *p)
{
    poll_dev(d);
    if (!d->acquired)
        return not_acquired(d);
    if (n != d->dsize)
        return DIERR_INVALIDPARAM;
    memset(p, 0, n);
    for (int i = 0; i < d->k->nobj; i++) {
        struct objstate *o = &d->o[i];
        DWORD t = d->k->obj[i].type;
        if (o->ofs < 0)
            continue;
        if (t & (DIDFT_AXIS | DIDFT_POV))
            *(LONG *)(p + o->ofs) = (t & DIDFT_RELAXIS) && !d->absaxis ? o->acc : o->val;
        else
            p[o->ofs] = (u8)o->val;
        o->acc = 0;
    }
    return DI_OK;
}

static HRESULT WINAPI v_get_device_state(void *self, DWORD n, LPVOID data)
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
    poll_dev(d);
    if (!d->acquired)
        return not_acquired(d);
    if (!d->bufsize)
        return DIERR_NOTBUFFERED;
    DWORD n = d->count < *inout ? d->count : *inout;
    if (out)
        for (DWORD i = 0; i < n; i++)
            memcpy((u8 *)out + i * cb, &d->buf[(d->head + i) % d->bufsize], cb);
    *inout = n;
    HRESULT r = d->overflow ? DI_BUFFEROVERFLOW : DI_OK;
    if (!peek) {
        d->head = (d->head + n) % d->bufsize;
        d->count -= n;
        d->overflow = 0;
    }
    return r;
}

static HRESULT WINAPI v_get_device_data(void *self, DWORD cb, LPDIDEVICEOBJECTDATA out, LPDWORD inout, DWORD f)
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
    return d->fmt_set && d->o[i].ofs >= 0 ? (DWORD)d->o[i].ofs : d->k->obj[i].ofs;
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
    DIDEVICEOBJECTINSTANCEW *w = out;
    put_name(wide ? (void *)w->tszName : a->tszName, o->name, wide);
    if (size >= (wide ? sizeof *w : sizeof *a))
        *(wide ? &w->wUsagePage : &a->wUsagePage) = d->k->usage_page;
}

static HRESULT enum_objects(void *self, enum_cb cb, void *ref, DWORD f, int wide)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!cb)
        return DIERR_INVALIDPARAM;
    if (f & (DIDFT_FFACTUATOR | DIDFT_FFEFFECTTRIGGER | DIDFT_OUTPUT | DIDFT_ALIAS | DIDFT_VENDORDEFINED))
        return DI_OK;               /* no object of ours has these */
    for (int i = 0; i < d->k->nobj; i++) {
        if ((f & 0xFF) && !(d->k->obj[i].type & f & 0xFF))
            continue;
        union { DIDEVICEOBJECTINSTANCEA a; DIDEVICEOBJECTINSTANCEW w; } oi;
        obj_instance(d, i, &oi, wide ? sizeof oi.w : sizeof oi.a, wide);
        if (cb(&oi, ref) == DIENUM_STOP)
            break;
    }
    return DI_OK;
}

static HRESULT WINAPI v_enum_objectsA(void *self, enum_cb cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, cb, ref, f, 0);
}

static HRESULT WINAPI v_enum_objectsW(void *self, enum_cb cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, cb, ref, f, 1);
}

/* the object a DIPROPHEADER (or GetObjectInfo) names: -2 the device */
static int find_obj(const struct didev *d, DWORD obj, DWORD how)
{
    switch (how) {
    case DIPH_DEVICE:
        return obj ? -1 : -2;
    case DIPH_BYOFFSET:
        for (int i = 0; i < d->k->nobj; i++)
            if (d->fmt_set ? d->o[i].ofs == (int)obj : d->k->obj[i].ofs == obj)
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
    if ((wide ? size != sizeof(DIDEVICEOBJECTINSTANCE_DX3W) && size != sizeof(DIDEVICEOBJECTINSTANCEW)
              : size != sizeof(DIDEVICEOBJECTINSTANCE_DX3A) && size != sizeof(DIDEVICEOBJECTINSTANCEA)) ||
        how > DIPH_BYUSAGE)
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

/* what GetProperty and SetProperty check first; the object of h in *obj
 * (-2: the device) */
static HRESULT prop_args(const struct didev *d, REFGUID g, const DIPROPHEADER *h, int *obj)
{
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (PROP(g) > 0xFFFF)
        return DIERR_UNSUPPORTED;   /* no vendor properties */
    if (!h)
        return E_POINTER;
    if (h->dwHeaderSize != sizeof(DIPROPHEADER) || h->dwSize != prop_size(PROP(g)) || h->dwHow > DIPH_BYUSAGE)
        return DIERR_INVALIDPARAM;
    *obj = find_obj(d, h->dwObj, h->dwHow);
    return *obj == -1 ? DIERR_OBJECTNOTFOUND : DI_OK;
}

static HRESULT get_prop(const struct didev *d, UINT_PTR p, int i, DIPROPHEADER *h)
{
    const struct dikind *k = d->k;
    const struct diobj *obj = i >= 0 ? &k->obj[i] : NULL;
    const struct objstate *o = &d->o[i >= 0 ? i : 0];
    int relaxis = obj && (obj->type & DIDFT_RELAXIS);
    DWORD *out = &((DIPROPDWORD *)h)->dwData;
    WCHAR *str = ((DIPROPSTRING *)h)->wsz;
    switch (p) {                    /* what the property belongs to */
    case PROP(DIPROP_BUFFERSIZE): case PROP(DIPROP_AXISMODE): case PROP(DIPROP_GUIDANDPATH):
    case PROP(DIPROP_INSTANCENAME): case PROP(DIPROP_PRODUCTNAME):
        if (obj)
            return DIERR_INVALIDPARAM;
        break;
    case PROP(DIPROP_GRANULARITY): case PROP(DIPROP_RANGE):
        if (!is_axis(d, i))
            return DIERR_INVALIDPARAM;
        break;
    case PROP(DIPROP_DEADZONE): case PROP(DIPROP_SATURATION):
        if (!is_axis(d, i) || relaxis)
            return DIERR_UNSUPPORTED;
        break;
    case PROP(DIPROP_CALIBRATIONMODE): case PROP(DIPROP_JOYSTICKID):
        if (!k->joy)
            return DIERR_UNSUPPORTED;
        break;
    case PROP(DIPROP_KEYNAME): case PROP(DIPROP_SCANCODE):
        if (!obj || k != &kind_keyboard)
            return DIERR_INVALIDPARAM;
        break;
    case PROP(DIPROP_APPDATA):
        if (!obj)
            return DIERR_INVALIDPARAM;
        break;
    }
    switch (p) {
    case PROP(DIPROP_BUFFERSIZE): *out = d->bufsize; break;
    case PROP(DIPROP_AXISMODE): *out = d->absaxis ? DIPROPAXISMODE_ABS : DIPROPAXISMODE_REL; break;
    case PROP(DIPROP_GRANULARITY): *out = k == &kind_mouse && obj->ofs == DIMOFS_Z ? WHEEL_DELTA : 1; break;
    case PROP(DIPROP_RANGE):
        ((DIPROPRANGE *)h)->lMin = relaxis ? DIPROPRANGE_NOMIN : o->lmin;
        ((DIPROPRANGE *)h)->lMax = relaxis ? DIPROPRANGE_NOMAX : o->lmax;
        break;
    case PROP(DIPROP_DEADZONE): *out = o->dead; break;
    case PROP(DIPROP_SATURATION): *out = o->sat; break;
    case PROP(DIPROP_CALIBRATIONMODE): *out = DIPROPCALIBRATIONMODE_COOKED; break;
    case PROP(DIPROP_JOYSTICKID): *out = (DWORD)k->joy - 1; break;
    case PROP(DIPROP_GUIDANDPATH):
        ((DIPROPGUIDANDPATH *)h)->guidClass = *k->guid;
        ((DIPROPGUIDANDPATH *)h)->wszPath[0] = 0;
        break;
    case PROP(DIPROP_INSTANCENAME): case PROP(DIPROP_PRODUCTNAME): wide_from(str, k->name, MAX_PATH); break;
    case PROP(DIPROP_KEYNAME): wide_from(str, obj->name, MAX_PATH); break;
    case PROP(DIPROP_SCANCODE): *out = obj->scan; break;
    case PROP(DIPROP_USERNAME):
        str[0] = 0;
        return DI_NOEFFECT;         /* no user has the device */
    case PROP(DIPROP_APPDATA):
        if (o->appdata == (UINT_PTR)-1)
            return DIERR_OBJECTNOTFOUND;
        ((DIPROPPOINTER *)h)->uData = o->appdata;
        break;
    default:
        return DIERR_UNSUPPORTED;   /* VIDPID, force feedback ... */
    }
    return DI_OK;
}

static HRESULT WINAPI v_get_property(void *self, REFGUID g, LPDIPROPHEADER h)
{
    struct didev *d = DEV(self);
    int i;
    HRESULT r = prop_args(d, g, h, &i);
    return FAILED(r) ? r : LOCKED(d, get_prop(d, PROP(g), i, h));
}

/* DIPROP_RANGE, DEADZONE and SATURATION, of an axis or of all */
static HRESULT set_axes(struct didev *d, UINT_PTR p, int i, const DIPROPHEADER *h)
{
    const DIPROPRANGE *range = (const DIPROPRANGE *)h;
    DWORD v = ((const DIPROPDWORD *)h)->dwData;
    if (!d->k->joy)
        return DIERR_UNSUPPORTED;
    if ((i >= 0 && !is_axis(d, i)) || (p == PROP(DIPROP_RANGE) ? range->lMin >= range->lMax : v > 10000))
        return DIERR_INVALIDPARAM;
    for (int j = 0; j < d->k->nobj; j++) {
        struct objstate *o = &d->o[j];
        if (!(d->k->obj[j].type & DIDFT_ABSAXIS) || (i >= 0 && j != i))
            continue;
        if (p == PROP(DIPROP_RANGE)) {
            o->lmin = range->lMin;
            o->lmax = range->lMax;
        } else {
            *(p == PROP(DIPROP_DEADZONE) ? &o->dead : &o->sat) = v;
        }
        o->val = axis_scale(o, 32768);  /* until the next reading */
    }
    memset(d->jraw, 0xFF, sizeof d->jraw);  /* the next poll reports every axis again */
    return DI_OK;
}

static HRESULT set_prop(struct didev *d, UINT_PTR p, int i, const DIPROPHEADER *h)
{
    DWORD v = ((const DIPROPDWORD *)h)->dwData;
    switch (p) {
    case PROP(DIPROP_BUFFERSIZE): {
        if (i != -2)
            return DIERR_INVALIDPARAM;
        if (d->acquired)
            return DIERR_ACQUIRED;
        DWORD n = v > MAXBUF ? MAXBUF : v;
        DIDEVICEOBJECTDATA *b = n ? mem_alloc(sizeof *b * n) : NULL;
        if (n && !b)
            return DIERR_OUTOFMEMORY;
        mem_free(d->buf);
        d->buf = b;
        d->bufsize = n;
        empty_buffer(d);
        return v > MAXBUF ? DI_PROPNOEFFECT : DI_OK;    /* our limit (our choice) */
    }
    case PROP(DIPROP_AXISMODE):
        if (i != -2 || v > DIPROPAXISMODE_REL)
            return DIERR_INVALIDPARAM;
        if (d->acquired)
            return DIERR_ACQUIRED;
        d->absaxis = v == DIPROPAXISMODE_ABS;
        return DI_OK;
    case PROP(DIPROP_RANGE): case PROP(DIPROP_DEADZONE): case PROP(DIPROP_SATURATION):
        return set_axes(d, p, i, h);
    case PROP(DIPROP_CALIBRATIONMODE):
        return !d->k->joy ? DIERR_UNSUPPORTED : v > DIPROPCALIBRATIONMODE_RAW ? DIERR_INVALIDPARAM : DI_OK;
    case PROP(DIPROP_APPDATA):
        if (i < 0)
            return DIERR_INVALIDPARAM;
        d->o[i].appdata = ((const DIPROPPOINTER *)h)->uData;
        return DI_OK;
    }
    return DIERR_UNSUPPORTED;
}

static HRESULT WINAPI v_set_property(void *self, REFGUID g, LPCDIPROPHEADER h)
{
    struct didev *d = DEV(self);
    int i;
    HRESULT r = prop_args(d, g, h, &i);
    return FAILED(r) ? r : LOCKED(d, set_prop(d, PROP(g), i, h));
}

/* ============================================================== other */

static HRESULT WINAPI v_run_control_panel(void *self, HWND h, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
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

/* the methods with a fixed answer once the device is initialized */
#define FIXED(name, params, answer) \
    static HRESULT WINAPI name params { return DEV(self)->k ? (answer) : DIERR_NOTINITIALIZED; }

/* force feedback: none of our devices has it */
static HRESULT WINAPI v_create_effect(void *self, REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT *out, LPUNKNOWN u)
{
    if (!DEV(self)->k)
        return DIERR_NOTINITIALIZED;
    if (out)
        *out = NULL;
    return DIERR_UNSUPPORTED;
}
FIXED(v_enum_effects, (void *self, void *cb, void *ref, DWORD type), DI_OK)
FIXED(v_get_effect_info, (void *self, void *info, REFGUID g), DIERR_DEVICENOTREG)
FIXED(v_get_ff_state, (void *self, DWORD *out), DIERR_UNSUPPORTED)
FIXED(v_send_ff_command, (void *self, DWORD f), DIERR_UNSUPPORTED)
static HRESULT WINAPI v_enum_created_effects(void *self, void *cb, void *ref, DWORD f)
{
    if (f)
        return DIERR_INVALIDPARAM;
    return DEV(self)->k ? DI_OK : DIERR_NOTINITIALIZED;
}
FIXED(v_escape, (void *self, void *e), DIERR_UNSUPPORTED)
FIXED(v_enum_effects_in_file, (void *self, const void *file, void *cb, void *ref, DWORD f), DIERR_UNSUPPORTED)
FIXED(v_write_effect_to_file, (void *self, const void *file, DWORD n, void *e, DWORD f), DIERR_UNSUPPORTED)

FIXED(v_get_image_info, (void *self, void *info), DIERR_NOTFOUND)       /* no device images */

static HRESULT WINAPI v_send_device_data(void *self, DWORD cb, LPCDIDEVICEOBJECTDATA data, LPDWORD inout, DWORD f)
{
    struct didev *d = DEV(self);
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!d->acquired)
        return DIERR_NOTACQUIRED;
    if (inout)
        *inout = 0;
    return DIERR_UNSUPPORTED;       /* no outputs (keyboard lights: not ours) */
}

/* ANSI and Unicode action formats are the same up to the names, which are
 * not used here */
static HRESULT WINAPI v_build_action_map(void *self, DIACTIONFORMATA *af, const void *user, DWORD f)
{
    return dev_build_action_map(DEV(self), af, f);
}

static HRESULT WINAPI v_set_action_map(void *self, const DIACTIONFORMATA *af, const void *user, DWORD f)
{
    return dev_set_action_map(DEV(self), af, f);
}

/* One table for DirectInputDevice 1, 2, 7 and 8: each version adds
 * methods at the end of the one before. */
#define DEV_METHODS(AW) \
    v_qi, v_addref, v_release, v_get_capabilities, v_enum_objects##AW, v_get_property, v_set_property, \
    v_acquire, v_unacquire, v_get_device_state, v_get_device_data, v_set_data_format, \
    v_set_event_notification, v_set_cooperative_level, v_get_object_info##AW, v_get_device_info##AW, \
    v_run_control_panel, v_initialize, \
    v_create_effect, v_enum_effects, v_get_effect_info, v_get_ff_state, v_send_ff_command, \
    v_enum_created_effects, v_escape, v_poll, v_send_device_data, \
    v_enum_effects_in_file, v_write_effect_to_file, \
    v_build_action_map, v_set_action_map, v_get_image_info
static const void *const dev_vtA[] = { DEV_METHODS(A) };
static const void *const dev_vtW[] = { DEV_METHODS(W) };

/* for action.c */
HRESULT dev_set_format(struct didev *d, const DIDATAFORMAT *f) { return v_set_data_format(&d->ia, f); }
HRESULT dev_set_prop(struct didev *d, REFGUID g, const DIPROPHEADER *h) { return v_set_property(&d->ia, g, h); }
ULONG dev_release(void *iface) { return v_release(iface); }
