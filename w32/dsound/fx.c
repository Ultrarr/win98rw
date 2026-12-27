/* DirectSound 8 effects on a sound buffer (docs/cleanroom/dsfx.md):
 * IDirectSoundBuffer8::SetFX, GetObjectInPath and AcquireResources, and
 * running the effects as the mixer reads the buffer. Each effect is a DMO
 * made by COM from its class (DSDMO.DLL serves the standard ones; a
 * program may register its own); it gets the buffer's format as its input
 * and output type. The mixer reads a buffer with effects from a copy that
 * the effects processed in place, a little ahead of where it mixes.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"
#include <mediaerr.h>

/* DSDMO.DLL serves the standard effects even where COM is not initialized */
static const GUID *const std_fx[] = {
    &GUID_DSFX_STANDARD_GARGLE, &GUID_DSFX_STANDARD_CHORUS, &GUID_DSFX_STANDARD_FLANGER,
    &GUID_DSFX_STANDARD_ECHO, &GUID_DSFX_STANDARD_DISTORTION, &GUID_DSFX_STANDARD_COMPRESSOR,
    &GUID_DSFX_STANDARD_PARAMEQ, &GUID_DSFX_STANDARD_I3DL2REVERB, &GUID_DSFX_WAVES_REVERB,
};

struct dsfx {
    GUID clsid;
    IMediaObject *mo;
    IMediaObjectInPlace *ip;            /* NULL: through ProcessInput/ProcessOutput */
};

/* ------------------------------------------------------- making a DMO */

static HRESULT (WINAPI *co_create)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);

static HRESULT from_dsdmo(const GUID *c, IMediaObject **out)
{
    static HMODULE m;
    if (!m)
        m = LoadLibraryA("DSDMO.DLL");
    HRESULT (WINAPI *get)(REFCLSID, REFIID, LPVOID *) = m ? (void *)GetProcAddress(m, "DllGetClassObject") : NULL;
    if (!get)
        return REGDB_E_CLASSNOTREG;
    IClassFactory *cf;
    HRESULT r = get(c, &com_iid_factory, (void **)&cf);
    if (r != S_OK)
        return REGDB_E_CLASSNOTREG;
    r = cf->lpVtbl->CreateInstance(cf, NULL, &IID_IMediaObject, (void **)out);
    cf->lpVtbl->Release(cf);
    return r;
}

/* the effect's DMO by COM; the standard ones also without COM (a program
 * that never called CoInitialize: our choice, COM would refuse it) */
static HRESULT make_dmo(const GUID *c, IMediaObject **out)
{
    *out = NULL;
    if (!co_create) {
        HMODULE m = LoadLibraryA("OLE32.DLL");
        co_create = m ? (void *)GetProcAddress(m, "CoCreateInstance") : NULL;
    }
    HRESULT r = co_create ? co_create(c, NULL, CLSCTX_INPROC_SERVER, &IID_IMediaObject, (void **)out) : REGDB_E_CLASSNOTREG;
    if (r == S_OK)
        return r;
    for (u32 i = 0; i < sizeof std_fx / sizeof std_fx[0]; i++)
        if (same_guid(c, std_fx[i]))
            return from_dsdmo(c, out);
    return r;
}

/* the buffer's format as a media type: PCM or float, a WAVEFORMATEX */
static void media_type(struct dsbuf *b, DMO_MEDIA_TYPE *mt, WAVEFORMATEX *f)
{
    *f = b->fmt;
    f->wFormatTag = b->isfloat ? WAVE_FORMAT_FLOAT_ : WAVE_FORMAT_PCM;
    f->cbSize = 0;
    memset(mt, 0, sizeof *mt);
    mt->majortype = TYPE_AUDIO;
    mt->subtype = b->isfloat ? SUBTYPE_FLOAT : SUBTYPE_PCM;
    mt->bFixedSizeSamples = TRUE;
    mt->lSampleSize = f->nBlockAlign;
    mt->formattype = FORMAT_WAVE;
    mt->cbFormat = sizeof(WAVEFORMATEX);
    mt->pbFormat = (BYTE *)f;
}

static void release_one(struct dsfx *x)
{
    if (x->ip)
        x->ip->lpVtbl->Release(x->ip);
    if (x->mo)
        x->mo->lpVtbl->Release(x->mo);
    x->ip = NULL;
    x->mo = NULL;
}

void fx_release(struct dsbuf *b)
{
    for (u32 i = 0; i < b->nfx; i++)
        release_one(&b->fx[i]);
    mem_free(b->fx);
    mem_free(b->fxmem);
    b->fx = NULL;
    b->fxmem = NULL;
    b->nfx = 0;
}

/* a format effects work on: PCM of 8 or 16 bits or 32-bit float, one or
 * two channels (our choice for what DSBCAPS_CTRLFX takes) */
int fx_format_ok(const WAVEFORMATEX *f, int isfloat)
{
    if (f->nChannels > 2)
        return 0;
    return isfloat ? f->wBitsPerSample == 32 : f->wBitsPerSample == 8 || f->wBitsPerSample == 16;
}

HRESULT fx_set(struct dsbuf *b, DWORD n, LPDSEFFECTDESC d, LPDWORD res)
{
    if (b->primary || !(b->flags & DSBCAPS_CTRLFX))
        return DSERR_CONTROLUNAVAIL;
    if ((n && !d) || (!n && (d || res)))
        return DSERR_INVALIDPARAM;
    for (u32 i = 0; i < n; i++)
        if (d[i].dwSize != sizeof(DSEFFECTDESC))
            return DSERR_INVALIDPARAM;
    if (b->playing || b->nlk)
        return DSERR_INVALIDCALL;
    fx_release(b);
    if (!n)
        return DS_OK;
    struct dsfx *fx = b->fx = mem_alloc(n * sizeof *fx);
    b->fxmem = mem_alloc(b->data->size);
    if (!fx || !b->fxmem) {
        fx_release(b);
        return DSERR_OUTOFMEMORY;
    }
    b->nfx = n;
    HRESULT err = DS_OK;
    DMO_MEDIA_TYPE mt;
    WAVEFORMATEX f;
    media_type(b, &mt, &f);
    for (u32 i = 0; i < n; i++) {
        struct dsfx *x = &fx[i];
        HRESULT r;
        x->clsid = d[i].guidDSFXClass;
        if (d[i].dwFlags & DSFX_LOCHARDWARE)
            r = DSERR_FXUNAVAILABLE;    /* there are no effects in hardware */
        else if ((r = make_dmo(&x->clsid, &x->mo)) == S_OK &&
                 (r = x->mo->lpVtbl->SetInputType(x->mo, 0, &mt, 0)) == S_OK &&
                 (r = x->mo->lpVtbl->SetOutputType(x->mo, 0, &mt, 0)) == S_OK) {
            if (x->mo->lpVtbl->QueryInterface(x->mo, &IID_IMediaObjectInPlace, (void **)&x->ip) != S_OK)
                x->ip = NULL;
        }
        if (r != S_OK) {
            release_one(x);
            if (err == DS_OK)
                err = r;
        }
        if (res)
            res[i] = r != S_OK ? (r == DSERR_FXUNAVAILABLE ? DSFXR_FAILED : DSFXR_UNKNOWN) : DSFXR_LOCSOFTWARE;
    }
    if (err != DS_OK) {                 /* all or none: the ones that worked are let go */
        for (u32 i = 0; i < n; i++)
            if (res && fx[i].mo)
                res[i] = DSFXR_PRESENT;
        fx_release(b);
        return err;
    }
    b->fx_next = b->pos;
    return DS_OK;
}

HRESULT fx_getobj(struct dsbuf *b, REFGUID g, DWORD idx, REFGUID iid, LPVOID *out)
{
    if (!out || !g || !iid)
        return DSERR_INVALIDPARAM;
    if (b->primary || !(b->flags & DSBCAPS_CTRLFX))
        return DSERR_CONTROLUNAVAIL;
    const struct dsfx *fx = b->fx;
    for (u32 i = 0, k = 0; i < b->nfx; i++) {
        if (!same_guid(g, &GUID_All_Objects) && !same_guid(g, &fx[i].clsid))
            continue;
        if (k++ == idx)
            return fx[i].mo->lpVtbl->QueryInterface(fx[i].mo, iid, out);
    }
    return DSERR_OBJECTNOTFOUND;
}

HRESULT fx_acquire(struct dsbuf *b, DWORD flags, DWORD n, LPDWORD res)
{
    if (b->primary || !(b->flags & DSBCAPS_LOCDEFER) || b->playing)
        return DSERR_INVALIDCALL;
    if (n && (!res || n != b->nfx))
        return DSERR_INVALIDPARAM;
    if (!b->acquired)
        hw_acquire(b);
    b->acquired = 1;
    for (u32 i = 0; i < n; i++)
        res[i] = DSFXR_LOCSOFTWARE;
    return DS_OK;
}

/* ------------------------------------------------- running the effects */

/* an IMediaBuffer over a piece of our copy, for DMOs without in-place */
struct mbuf {
    const void *const *vt;
    BYTE *data;
    DWORD len, max;
};
static HRESULT WINAPI mb_qi(void *s, REFIID iid, void **o)
{
    if (is_unknown(iid) || same_guid(iid, &IID_IMediaBuffer)) {
        *o = s;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI mb_addref(void *s) { return 2; }
static ULONG WINAPI mb_release(void *s) { return 1; }
static HRESULT WINAPI mb_setlen(void *s, DWORD n)
{
    struct mbuf *m = s;
    if (n > m->max)
        return E_INVALIDARG;
    m->len = n;
    return S_OK;
}
static HRESULT WINAPI mb_getmax(void *s, DWORD *n)
{
    if (!n)
        return E_POINTER;
    *n = ((struct mbuf *)s)->max;
    return S_OK;
}
static HRESULT WINAPI mb_get(void *s, BYTE **p, DWORD *n)
{
    struct mbuf *m = s;
    if (!p && !n)
        return E_POINTER;
    if (p)
        *p = m->data;
    if (n)
        *n = m->len;
    return S_OK;
}
static const void *const mb_vt[] = { mb_qi, mb_addref, mb_release, mb_setlen, mb_getmax, mb_get };

static void run_stream(IMediaObject *mo, BYTE *p, u32 bytes)
{
    struct mbuf in = { mb_vt, p, bytes, bytes };
    static BYTE tmp[4096];
    if (mo->lpVtbl->ProcessInput(mo, 0, (IMediaBuffer *)&in, 0, 0, 0) != S_OK)
        return;
    u32 done = 0;
    for (;;) {
        struct mbuf out = { mb_vt, tmp, 0, sizeof tmp };
        DMO_OUTPUT_DATA_BUFFER ob;
        memset(&ob, 0, sizeof ob);
        ob.pBuffer = (IMediaBuffer *)&out;
        DWORD st;
        HRESULT r = mo->lpVtbl->ProcessOutput(mo, 0, 1, &ob, &st);
        u32 k = out.len < bytes - done ? out.len : bytes - done;
        memcpy(p + done, tmp, k);
        done += k;
        if (r != S_OK || !(ob.dwStatus & DMO_OUTPUT_DATA_BUFFERF_INCOMPLETE) || !out.len)
            break;
    }
}

static void run_piece(struct dsbuf *b, u32 frame0, u32 frames)
{
    u32 off = frame0 * b->frame, bytes = frames * b->frame;
    BYTE *p = b->fxmem + off;
    memcpy(p, b->data->mem + off, bytes);
    const struct dsfx *fx = b->fx;
    for (u32 i = 0; i < b->nfx; i++) {
        if (fx[i].ip)
            fx[i].ip->lpVtbl->Process(fx[i].ip, bytes, p, 0, DMO_INPLACE_NORMAL);
        else
            run_stream(fx[i].mo, p, bytes);
    }
}

/* the copy processed for the next `need` frames from the mix position */
void fx_ahead(struct dsbuf *b, u32 need)
{
    u32 fr = b->frames;
    if (need > fr - 1)
        need = fr - 1;
    u32 have = (b->fx_next + fr - b->pos) % fr;
    while (have < need) {
        u32 n = need - have, room = fr - b->fx_next;
        if (n > room)
            n = room;
        run_piece(b, b->fx_next, n);
        b->fx_next = (b->fx_next + n) % fr;
        have += n;
    }
}

/* playing starts (Play) or goes on from elsewhere: the effects start
 * again from the new place, told of the break on Play */
void fx_restart(struct dsbuf *b, int play)
{
    b->fx_next = b->pos;
    if (!play)
        return;
    const struct dsfx *fx = b->fx;
    for (u32 i = 0; i < b->nfx; i++)
        fx[i].mo->lpVtbl->Discontinuity(fx[i].mo, 0);
}
