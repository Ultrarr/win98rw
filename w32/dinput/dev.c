/* DirectInput devices: IDirectInputDevice 1/2/7/8 in ANSI and Unicode,
 * one implementation for every kind of device (keyboard, mouse,
 * joystick: struct dikind). The program's data format is translated to
 * the device's objects once, in SetDataFormat; what comes then is in
 * data.c, the properties in prop.c.
 * Semantics: DirectX SDK documentation (IDirectInputDevice reference,
 * "Device Data Formats", "Buffered and Immediate Data", "Cooperative
 * Levels") and Wine's dinput tests. Our choices are marked.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dev.h"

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
    for (int i = 0; i < k->nobj; i++) {
        DWORD type = k->obj[i].type;
        /* a stick's dead zone is 5 % as on Windows 98 SE, whose throttle and rudder have none */
        int stick = (type & DIDFT_ABSAXIS) && inst_of(type) < 2;
        d->o[i] = (struct objstate){ .ofs = -1, .appdata = (UINT_PTR)-1, .val = type & DIDFT_POV ? -1 : 0,
                                     .lmax = 0xFFFF, .dead = stick ? 500 : 0, .sat = 10000 };
    }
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
    com_add();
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
    if (!iid)
        return E_NOINTERFACE;
    if (is_unknown(iid))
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

static ULONG WINAPI v_release(void *self)
{
    struct didev *d = DEV(self);
    LONG r = InterlockedDecrement(&d->ref);
    if (r)
        return (ULONG)r;
    EnterCriticalSection(&d->cs);
    dev_unacquire(d);
    LeaveCriticalSection(&d->cs);
    notify_end(d);
    mem_free(d->o);
    mem_free(d->state);
    mem_free(d->buf);
    DeleteCriticalSection(&d->cs);
    if (d->di)
        di_release(d->di);
    mem_free(d);
    com_del();
    return 0;
}

/* ======================================================== data format */

/* can object o be the one the format's entry e asks for? */
static int entry_fits(const DIOBJECTDATAFORMAT *e, DWORD inst, const struct diobj *o)
{
    DWORD asp = e->dwFlags & DIDOI_ASPECTMASK, oasp = o->flags & DIDOI_ASPECTMASK;
    return (!(e->dwType & 0xFF) || (o->type & e->dwType & 0xFF)) &&
           (inst == 0xFFFF || inst == inst_of(o->type)) &&
           !(e->dwType & (DIDFT_FFACTUATOR | DIDFT_FFEFFECTTRIGGER | DIDFT_OUTPUT)) &&  /* no such objects */
           (!e->pguid || same_guid(e->pguid, o->guid)) && (!asp || !oasp || asp == oasp);
}

/* The offset of each of the device's objects, in ofs. The keyboard's usual
 * format has an entry for each of 256 key codes: the objects of an instance
 * are found by its number, not by looking at all. */
static HRESULT place_objects(struct didev *d, const DIDATAFORMAT *f, int *ofs)
{
    int nohat = 0;
    WORD hat[sizeof d->hat / sizeof d->hat[0]];
    int n = d->k->nobj;
    BYTE first[256], next[256];     /* the objects of an instance, + 1; no kind has 255 */
    memset(first, 0, sizeof first);
    for (int i = n; i-- > 0;) {
        ofs[i] = -1;
        BYTE *at = &first[inst_of(d->k->obj[i].type) & 0xFF];
        next[i] = *at;
        *at = (BYTE)(i + 1);
    }
    for (DWORD j = 0; j < f->dwNumObjs; j++) {
        const DIOBJECTDATAFORMAT *e = &f->rgodf[j];
        DWORD inst = inst_of(e->dwType);
        /* DirectX 3's dinput.h had 8-bit instances: its DIDFT_ANYINSTANCE
         * is 0000FF00h (Fallout's c_dfDIMouse), DirectX 5 made it 00FFFF00h */
        if (d->version < 0x0500 && inst == 0x00FF)
            inst = 0xFFFF;
        int any = inst == 0xFFFF, i = any ? 0 : first[inst & 0xFF] - 1;
        while (i >= 0 && i < n && (ofs[i] >= 0 || !entry_fits(e, inst, &d->k->obj[i])))
            i = any ? i + 1 : next[i] - 1;
        if (i < 0 || i == n) {
            if (e->dwType & DIDFT_OPTIONAL) {
                /* a hat that is not there is centred, not 0 (up) */
                if ((e->dwType & 0xFF) == DIDFT_POV && nohat < (int)(sizeof hat / sizeof hat[0]) && !(e->dwOfs & 3) &&
                    e->dwOfs + 4 <= f->dwDataSize)
                    hat[nohat++] = (WORD)e->dwOfs;
                continue;
            }
            return DIERR_INVALIDPARAM;
        }
        DWORD sz = d->k->obj[i].type & (DIDFT_AXIS | DIDFT_POV) ? 4 : 1;
        if (e->dwOfs + sz > f->dwDataSize || (sz == 4 && (e->dwOfs & 3)))
            return DIERR_INVALIDPARAM;
        ofs[i] = (int)e->dwOfs;
    }
    d->nohat = nohat;
    memcpy(d->hat, hat, sizeof hat);
    return DI_OK;
}

static HRESULT set_format(struct didev *d, const DIDATAFORMAT *f)
{
    if (d->acquired)
        return DIERR_ACQUIRED;
    int *ofs = mem_alloc_raw(sizeof *ofs * (unsigned)d->k->nobj);
    BYTE *state = mem_alloc(f->dwDataSize);
    HRESULT r = ofs && state ? place_objects(d, f, ofs) : DIERR_OUTOFMEMORY;
    if (SUCCEEDED(r)) {
        BYTE *was = d->state;
        d->state = state;
        state = was;
        for (int i = 0; i < d->k->nobj; i++)
            d->o[i].ofs = ofs[i];
        d->dsize = f->dwDataSize;
        d->fmt_set = 1;
        if (f->dwFlags)
            d->absaxis = (f->dwFlags & DIDF_ABSAXIS) != 0;
        empty_buffer(d);
    }
    mem_free(ofs);
    mem_free(state);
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

/* the window of a foreground device has the activation, or the window at
 * the top of its parents and owners */
int top_is_foreground(HWND h)
{
    HWND f = GetForegroundWindow();
    while (h != f && (h = GetParent(h)) != NULL)
        ;
    return h != NULL;
}

void dev_unacquire(struct didev *d)
{
    if (!d->acquired)
        return;
    d->acquired = 0;
    notify_stop(d);
    if (d->k->unacquire)
        d->k->unacquire(d);
}

static HRESULT acquire(struct didev *d)
{
    if (d->acquired)
        return DI_NOEFFECT;
    if (!d->fmt_set)
        return DIERR_INVALIDPARAM;
    if ((d->coop & DISCL_FOREGROUND) && !top_is_foreground(d->hwnd))
        return DIERR_OTHERAPPHASPRIO;
    HRESULT r = d->k->acquire(d);
    if (SUCCEEDED(r)) {
        state_begin(d);
        d->acquired = 1;
        d->lost = 0;
        empty_buffer(d);
        notify_start(d);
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
    dev_unacquire(d);
    d->lost = 0;
    LeaveCriticalSection(&d->cs);
    return r;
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
