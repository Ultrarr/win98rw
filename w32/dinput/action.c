/* DirectInput 8 action maps without their user interface: the device
 * semantics of the keyboard (DIKEYBOARD_*) and the mouse (DIMOUSE_*) are
 * mapped to their objects; genre semantics (DIAXIS_*, DIBUTTON_*) have no
 * default mapping file here and stay unmapped (our choice, see
 * docs/directx/dinput.md). ConfigureDevices answers DIERR_UNSUPPORTED.
 * DIACTION and DIACTIONFORMAT have the same layout in ANSI and Unicode up
 * to the names, so one code serves both.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"

/* the object a device semantic names on d's kind, or -1 */
static int semantic_obj(const struct didev *d, DWORD sem)
{
    DWORD dev = sem >> 24, ofs = sem & 0xFF, what = sem & 0x0000FF00u;
    if (dev == 0x81 && d->k == &kind_keyboard) {
        for (int i = 0; i < d->k->nobj; i++)
            if (d->k->obj[i].ofs == ofs)
                return i;
    } else if (dev == 0x82 && d->k == &kind_mouse) {
        for (int i = 0; i < d->k->nobj; i++) {
            const struct diobj *o = &d->k->obj[i];
            if (o->ofs != ofs)
                continue;
            if (what == 0x0400 ? (o->type & DIDFT_BUTTON) != 0 : (o->type & DIDFT_AXIS) != 0)
                return i;
        }
    }
    return -1;
}

static int format_ok(const DIACTIONFORMATA *af)
{
    return af && (af->dwSize == sizeof(DIACTIONFORMATA) || af->dwSize == sizeof(DIACTIONFORMATW)) &&
           af->dwActionSize == sizeof(DIACTIONA) && (!af->dwNumActions || af->rgoAction);
}

HRESULT dev_build_action_map(struct didev *d, void *p, const void *user, DWORD flags, int wide)
{
    DIACTIONFORMATA *af = p;
    (void)user; (void)wide;
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!format_ok(af))
        return DIERR_INVALIDPARAM;
    if (flags & ~(DWORD)(DIDBAM_PRESERVE | DIDBAM_INITIALIZE | DIDBAM_HWDEFAULTS))
        return DIERR_INVALIDPARAM;
    int mapped = 0;
    for (DWORD j = 0; j < af->dwNumActions; j++) {
        DIACTIONA *a = &af->rgoAction[j];
        if (flags & DIDBAM_INITIALIZE) {
            a->dwHow = DIAH_UNMAPPED;
            memset(&a->guidInstance, 0, sizeof a->guidInstance);
        }
        if (a->dwHow != DIAH_UNMAPPED) {
            if (same_guid(&a->guidInstance, d->k->guid))
                mapped = 1;         /* already ours (mapped by the program or before) */
            continue;
        }
        int i = semantic_obj(d, a->dwSemantic);
        if (i < 0)
            continue;
        a->guidInstance = *d->k->guid;
        a->dwObjID = d->k->obj[i].type;
        a->dwHow = DIAH_DEFAULT;
        mapped = 1;
    }
    return mapped ? DI_OK : DI_NOEFFECT;
}

/* The program's data become one DWORD per action (dwDataSize bytes), the
 * buffer and axis range come from the format; uAppData goes with each
 * buffered event. */
HRESULT dev_set_action_map(struct didev *d, void *p, const void *user, DWORD flags, int wide)
{
    DIACTIONFORMATA *af = p;
    (void)user; (void)wide;
    if (!d->k)
        return DIERR_NOTINITIALIZED;
    if (!format_ok(af) || af->dwDataSize < af->dwNumActions * 4)
        return DIERR_INVALIDPARAM;
    if (flags & ~(DWORD)(DIDSAM_NOUSER | DIDSAM_FORCESAVE))
        return DIERR_INVALIDPARAM;
    if (d->acquired)
        return DIERR_ACQUIRED;
    DIOBJECTDATAFORMAT *of = mem_alloc(sizeof *of * (af->dwNumActions + 1));
    UINT_PTR *app = mem_alloc(sizeof *app * (af->dwNumActions + 1));
    if (!of || !app) {
        mem_free(of);
        mem_free(app);
        return DIERR_OUTOFMEMORY;
    }
    DWORD n = 0;
    for (DWORD j = 0; j < af->dwNumActions; j++) {
        const DIACTIONA *a = &af->rgoAction[j];
        if (a->dwHow == DIAH_UNMAPPED || (a->dwHow & DIAH_ERROR) || !same_guid(&a->guidInstance, d->k->guid))
            continue;
        of[n].pguid = NULL;
        of[n].dwOfs = j * 4;
        of[n].dwType = a->dwObjID | DIDFT_OPTIONAL;
        of[n].dwFlags = 0;
        app[n] = a->uAppData;
        n++;
    }
    DIDATAFORMAT f = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, af->dwDataSize, n, of };
    if (d->k->joy)
        f.dwFlags = DIDF_ABSAXIS;
    HRESULT r = dev_set_format(d, &f);
    if (SUCCEEDED(r)) {
        for (int i = 0; i < d->k->nobj; i++) {
            d->appdata[i] = (UINT_PTR)-1;
            for (DWORD m = 0; m < n; m++)
                if (d->ofs[i] == (int)of[m].dwOfs)
                    d->appdata[i] = app[m];
        }
        DIPROPDWORD pd = { { sizeof pd, sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, af->dwBufferSize };
        dev_set_prop(d, DIPROP_BUFFERSIZE, &pd.diph);
        if (d->k->joy && af->lAxisMin < af->lAxisMax) {
            DIPROPRANGE pr = { { sizeof pr, sizeof(DIPROPHEADER), 0, DIPH_DEVICE }, af->lAxisMin, af->lAxisMax };
            dev_set_prop(d, DIPROP_RANGE, &pr.diph);
        }
    }
    mem_free(of);
    mem_free(app);
    return r;
}

HRESULT di_enum_semantics(struct di *di, const void *user, void *p, void *cb, void *ref, DWORD flags, int wide)
{
    DIACTIONFORMATA *af = p;
    if (!di->version)
        return DIERR_NOTINITIALIZED;
    if (!format_ok(af) || !cb)
        return DIERR_INVALIDPARAM;
    if (flags & ~(DWORD)DIEDBSFL_VALID)
        return DIERR_INVALIDPARAM;
    const struct dikind *list[8];
    int n = dev_kinds(list, 8), m = 0;
    const struct dikind *use[8];
    for (int i = 0; i < n; i++)
        if (list[i]->attached(list[i]) && !(flags & DIEDBSFL_FORCEFEEDBACK))
            use[m++] = list[i];
    for (int i = 0; i < m; i++) {
        void *dev;
        if (FAILED(dev_create(di, use[i]->guid, wide, &dev, 1)))
            continue;
        struct didev *d = ((struct iface *)dev)->obj;
        HRESULT r = dev_build_action_map(d, af, user, 0, wide);
        union { DIDEVICEINSTANCEA a; DIDEVICEINSTANCEW w; } inst;
        di_instance(use[i], &inst, wide, 1, wide ? sizeof inst.w : sizeof inst.a);
        DWORD fl = r == DI_OK ? DIEDBS_MAPPEDPRI1 : 0;
        BOOL go = wide ? ((LPDIENUMDEVICESBYSEMANTICSCBW)cb)(&inst.w, dev, fl, (DWORD)(m - i - 1), ref)
                       : ((LPDIENUMDEVICESBYSEMANTICSCBA)cb)(&inst.a, dev, fl, (DWORD)(m - i - 1), ref);
        dev_release(dev);
        if (go == DIENUM_STOP)
            break;
    }
    return DI_OK;
}
