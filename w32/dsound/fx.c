/* DirectSound 8 effects on a sound buffer (docs/cleanroom/dsfx.md):
 * IDirectSoundBuffer8::SetFX, GetObjectInPath and AcquireResources, and
 * running the effects as the mixer reads the buffer. Each effect is a DMO
 * made by COM from its class (DSDMO.DLL serves the standard ones; a
 * program may register its own); it gets the buffer's format as its input
 * and output type. The mixer reads a buffer with effects from a copy that
 * the effects processed in place, a little ahead of where it mixes.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"
#include <mediaobj.h>
#include <mediaerr.h>

static const GUID mt_audio = { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID mt_pcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID mt_float = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID fmt_wfx = { 0x05589F81, 0xC356, 0x11CE, { 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A } };
static const GUID iid_mo = { 0xD8AD0F58, 0x5494, 0x4102, { 0x97, 0xC5, 0xEC, 0x79, 0x8E, 0x59, 0xBC, 0xF4 } };
static const GUID iid_ip = { 0x651B9AD0, 0x0FC7, 0x4AA9, { 0x95, 0x38, 0xD8, 0x99, 0x31, 0x01, 0x07, 0x41 } };
static const GUID iid_cf = { 0x00000001, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID iid_mbuf = { 0x59EFF8B9, 0x938C, 0x4A26, { 0x82, 0xF2, 0x95, 0xCB, 0x84, 0xCD, 0xC8, 0x37 } };
static const GUID iid_unk = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
/* GUID_All_Objects (dsound.h) */
static const GUID all_objects = { 0xAA114DE5, 0xC262, 0x4169, { 0xA1, 0xC8, 0x23, 0xD6, 0x98, 0xCC, 0x73, 0xB5 } };
/* the standard effects' classes start with these: DSDMO.DLL serves them
 * even where COM is not initialized (GUID_DSFX_*) */
static const GUID std_fx[] = {
    { 0xDAFD8210, 0x5711, 0x4B91, { 0x9F, 0xE3, 0xF7, 0x5B, 0x7A, 0xE2, 0x79, 0xBF } },
    { 0xEFE6629C, 0x81F7, 0x4281, { 0xBD, 0x91, 0xC9, 0xD6, 0x04, 0xA9, 0x5A, 0xF6 } },
    { 0xEFCA3D92, 0xDFD8, 0x4672, { 0xA6, 0x03, 0x74, 0x20, 0x89, 0x4B, 0xAD, 0x98 } },
    { 0xEF3E932C, 0xD40B, 0x4F51, { 0x8C, 0xCF, 0x3F, 0x98, 0xF1, 0xB2, 0x9D, 0x5D } },
    { 0xEF114C90, 0xCD1D, 0x484E, { 0x96, 0xE5, 0x09, 0xCF, 0xAF, 0x91, 0x2A, 0x21 } },
    { 0xEF011F79, 0x4000, 0x406D, { 0x87, 0xAF, 0xBF, 0xFB, 0x3F, 0xC3, 0x9D, 0x57 } },
    { 0x120CED89, 0x3BF4, 0x4173, { 0xA1, 0x32, 0x3C, 0xB4, 0x06, 0xCF, 0x32, 0x31 } },
    { 0xEF985E71, 0xD5C7, 0x42D4, { 0xBA, 0x4D, 0x2D, 0x07, 0x3E, 0x2E, 0x96, 0xF4 } },
    { 0x87FC0268, 0x9A55, 0x4360, { 0x95, 0xAA, 0x00, 0x4A, 0x1D, 0x9D, 0xE2, 0x6C } },
};

static int same(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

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
    HRESULT r = get(c, &iid_cf, (void **)&cf);
    if (r != S_OK)
        return REGDB_E_CLASSNOTREG;
    r = cf->lpVtbl->CreateInstance(cf, NULL, &iid_mo, (void **)out);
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
    HRESULT r = co_create ? co_create(c, NULL, CLSCTX_INPROC_SERVER, &iid_mo, (void **)out) : REGDB_E_CLASSNOTREG;
    if (r == S_OK)
        return r;
    for (u32 i = 0; i < sizeof std_fx / sizeof std_fx[0]; i++)
        if (same(c, &std_fx[i]))
            return from_dsdmo(c, out);
    return r;
}

/* the buffer's format as a media type: PCM or float, a WAVEFORMATEX */
static void media_type(struct dsbuf *b, DMO_MEDIA_TYPE *mt, WAVEFORMATEX *f)
{
    *f = b->fmt;
    f->wFormatTag = b->isfloat ? 3 : WAVE_FORMAT_PCM;
    f->cbSize = 0;
    memset(mt, 0, sizeof *mt);
    mt->majortype = mt_audio;
    mt->subtype = b->isfloat ? mt_float : mt_pcm;
    mt->bFixedSizeSamples = TRUE;
    mt->lSampleSize = f->nBlockAlign;
    mt->formattype = fmt_wfx;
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
    struct dsfx *fx = b->fx;
    for (u32 i = 0; i < b->nfx; i++)
        release_one(&fx[i]);
    zfree_(b->fx);
    zfree_(b->fxmem);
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
    struct dsfx *fx = zalloc_(n * sizeof *fx);
    b->fxmem = zalloc_(b->data->size);
    if (!fx || !b->fxmem) {
        zfree_(fx);
        zfree_(b->fxmem);
        b->fxmem = NULL;
        return DSERR_OUTOFMEMORY;
    }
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
            if (x->mo->lpVtbl->QueryInterface(x->mo, &iid_ip, (void **)&x->ip) != S_OK)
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
        for (u32 i = 0; i < n; i++) {
            if (res && fx[i].mo)
                res[i] = DSFXR_PRESENT;
            release_one(&fx[i]);
        }
        zfree_(fx);
        zfree_(b->fxmem);
        b->fxmem = NULL;
        return err;
    }
    b->fx = fx;
    b->nfx = n;
    b->fx_next = b->pos;
    return DS_OK;
}

HRESULT fx_getobj(struct dsbuf *b, REFGUID g, DWORD idx, REFGUID iid, LPVOID *out)
{
    if (!out || !g || !iid)
        return DSERR_INVALIDPARAM;
    if (b->primary || !(b->flags & DSBCAPS_CTRLFX))
        return DSERR_CONTROLUNAVAIL;
    struct dsfx *fx = b->fx;
    for (u32 i = 0, k = 0; i < b->nfx; i++) {
        if (!same(g, &all_objects) && !same(g, &fx[i].clsid))
            continue;
        if (k++ == idx)
            return fx[i].mo->lpVtbl->QueryInterface(fx[i].mo, iid, out);
    }
    return DSERR_OBJECTNOTFOUND;
}

HRESULT fx_acquire(struct dsbuf *b, DWORD flags, DWORD n, LPDWORD res)
{
    if (b->primary || !(b->flags & DSBCAPS_LOCDEFER))
        return DSERR_INVALIDCALL;
    if (b->playing)
        return DSERR_INVALIDCALL;
    if (n && (!res || n != b->nfx))
        return DSERR_INVALIDPARAM;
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
    if (same(iid, &iid_unk) || same(iid, &iid_mbuf)) {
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
    struct dsfx *fx = b->fx;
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
    struct dsfx *fx = b->fx;
    for (u32 i = 0; i < b->nfx; i++)
        fx[i].mo->lpVtbl->Discontinuity(fx[i].mo, 0);
}
