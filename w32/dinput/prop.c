/* What a DirectInput device says of itself (capabilities, objects, names)
 * and its properties. Semantics: DirectX SDK documentation
 * (IDirectInputDevice reference) and Wine's dinput tests. Our choices are
 * marked.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dev.h"

#define PROP(g) ((UINT_PTR)(g))
#define MAXBUF 4096                 /* our limit on DIPROP_BUFFERSIZE */

/* ===================================================== capabilities */

HRESULT WINAPI v_get_capabilities(void *self, LPDIDEVCAPS c)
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
        c->dwFlags |= DIDC_POLLEDDEVICE | (d->fmt_set ? DIDC_POLLEDDATAFORMAT : 0);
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

HRESULT WINAPI v_enum_objectsA(void *self, enum_cb cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, cb, ref, f, 0);
}

HRESULT WINAPI v_enum_objectsW(void *self, enum_cb cb, LPVOID ref, DWORD f)
{
    return enum_objects(self, cb, ref, f, 1);
}

static int obj_of_type(const struct didev *d, DWORD t)
{
    for (int i = 0; i < d->k->nobj; i++) {
        DWORD ot = d->k->obj[i].type;
        if ((ot & t & 0xFF) && inst_of(ot) == inst_of(t))
            return i;
    }
    return -1;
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

HRESULT WINAPI v_get_object_infoA(void *self, LPDIDEVICEOBJECTINSTANCEA o, DWORD obj, DWORD how)
{
    return obj_info(self, o, obj, how, 0);
}

HRESULT WINAPI v_get_object_infoW(void *self, LPDIDEVICEOBJECTINSTANCEW o, DWORD obj, DWORD how)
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

HRESULT WINAPI v_get_device_infoA(void *self, LPDIDEVICEINSTANCEA o) { return dev_info(self, o, 0); }
HRESULT WINAPI v_get_device_infoW(void *self, LPDIDEVICEINSTANCEW o) { return dev_info(self, o, 1); }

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
        if (!obj && k->joy && p == PROP(DIPROP_RANGE))
            return E_NOTIMPL;       /* as Windows 98 SE for a joystick's axes together */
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
    case PROP(DIPROP_INSTANCENAME): case PROP(DIPROP_PRODUCTNAME): wide_ascii(str, k->name, MAX_PATH); break;
    case PROP(DIPROP_KEYNAME): wide_ascii(str, obj->name, MAX_PATH); break;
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

HRESULT WINAPI v_get_property(void *self, REFGUID g, LPDIPROPHEADER h)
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
    state_begin(d);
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
        return v > MAXBUF ? DI_PROPNOEFFECT :           /* our limit (our choice) */
               d->k->polled ? DI_POLLEDDEVICE : DI_OK;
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

HRESULT WINAPI v_set_property(void *self, REFGUID g, LPCDIPROPHEADER h)
{
    struct didev *d = DEV(self);
    int i;
    HRESULT r = prop_args(d, g, h, &i);
    return FAILED(r) ? r : LOCKED(d, set_prop(d, PROP(g), i, h));
}
