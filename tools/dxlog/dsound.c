/* DSOUND.DLL of the call logger: DirectSound and DirectSoundCapture.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxlog.h"
#define REAL(fn) ((void *)dxlog_real("DSOUND", fn))

#define CREATE(name, type, iid)                                               \
    EXPORT HRESULT WINAPI name(const GUID *g, type *out, IUnknown *outer)     \
    {                                                                         \
        HRESULT (WINAPI *f)(const GUID *, type *, IUnknown *) = REAL(#name);  \
        HRESULT r = f ? f(g, out, outer) : E_FAIL;                            \
        if (SUCCEEDED(r) && out && *out)                                      \
            *out = dxlog_wrap_iid(iid, *out);                                 \
        dxlog(#name "(%s) = %s", log_guid(g), dxlog_hr(r));                   \
        return r;                                                             \
    }
CREATE(DirectSoundCreate, LPDIRECTSOUND, &IID_IDirectSound)
CREATE(DirectSoundCreate8, LPDIRECTSOUND8, &IID_IDirectSound8)
CREATE(DirectSoundCaptureCreate, LPDIRECTSOUNDCAPTURE, &IID_IDirectSoundCapture)
CREATE(DirectSoundCaptureCreate8, LPDIRECTSOUNDCAPTURE, &IID_IDirectSoundCapture)

#define ENUM(name, cb)                                                       \
    EXPORT HRESULT WINAPI name(cb fn, void *ctx)                             \
    {                                                                        \
        HRESULT (WINAPI *f)(cb, void *) = REAL(#name);                       \
        HRESULT r = f ? f(fn, ctx) : E_FAIL;                                 \
        dxlog(#name "() = %s", dxlog_hr(r));                                 \
        return r;                                                            \
    }
ENUM(DirectSoundEnumerateA, LPDSENUMCALLBACKA)
ENUM(DirectSoundEnumerateW, LPDSENUMCALLBACKW)
ENUM(DirectSoundCaptureEnumerateA, LPDSENUMCALLBACKA)
ENUM(DirectSoundCaptureEnumerateW, LPDSENUMCALLBACKW)

EXPORT HRESULT WINAPI DirectSoundFullDuplexCreate(const GUID *cap, const GUID *ren, LPCDSCBUFFERDESC cd,
                                                  LPCDSBUFFERDESC rd, HWND w, DWORD level,
                                                  LPDIRECTSOUNDFULLDUPLEX *fd, LPDIRECTSOUNDCAPTUREBUFFER8 *cb,
                                                  LPDIRECTSOUNDBUFFER8 *rb, IUnknown *outer)
{
    HRESULT (WINAPI *f)(const GUID *, const GUID *, LPCDSCBUFFERDESC, LPCDSBUFFERDESC, HWND, DWORD,
                        LPDIRECTSOUNDFULLDUPLEX *, LPDIRECTSOUNDCAPTUREBUFFER8 *, LPDIRECTSOUNDBUFFER8 *,
                        IUnknown *) = REAL("DirectSoundFullDuplexCreate");
    HRESULT r = f ? f(cap, ren, cd, rd, w, level, fd, cb, rb, outer) : E_FAIL;
    if (SUCCEEDED(r)) {
        if (fd && *fd)
            *fd = dxlog_wrap_iid(&IID_IDirectSoundFullDuplex, *fd);
        if (cb && *cb)
            *cb = dxlog_wrap_iid(&IID_IDirectSoundCaptureBuffer8, *cb);
        if (rb && *rb)
            *rb = dxlog_wrap_iid(&IID_IDirectSoundBuffer8, *rb);
    }
    dxlog("DirectSoundFullDuplexCreate(%s, %s, %s, %lx) = %s", log_guid(cap), log_guid(ren), log_dsbd(rd), level,
          dxlog_hr(r));
    return r;
}

EXPORT HRESULT WINAPI GetDeviceID(const GUID *src, GUID *dst)
{
    HRESULT (WINAPI *f)(const GUID *, GUID *) = REAL("GetDeviceID");
    HRESULT r = f ? f(src, dst) : E_FAIL;
    dxlog("GetDeviceID(%s) = %s", log_guid(src), dxlog_hr(r));
    return r;
}

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **out)
{
    return dxlog_class_object("DSOUND", c, r, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
