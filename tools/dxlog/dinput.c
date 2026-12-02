/* DINPUT.DLL and DINPUT8.DLL of the call logger (DINPUT8 when built with
 * -DDXLOG_DINPUT8).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxlog.h"
#ifdef DXLOG_DINPUT8
#define DLL "DINPUT8"
#else
#define DLL "DINPUT"
#endif
#define REAL(fn) ((void *)dxlog_real(DLL, fn))

#ifdef DXLOG_DINPUT8
EXPORT HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID iid, void **out, IUnknown *outer)
{
    HRESULT (WINAPI *f)(HINSTANCE, DWORD, REFIID, void **, IUnknown *) = REAL("DirectInput8Create");
    HRESULT r = f ? f(h, v, iid, out, outer) : E_FAIL;
    if (SUCCEEDED(r) && out && *out && !outer)
        *out = dxlog_wrap_iid(iid, *out);
    dxlog("DirectInput8Create(%lx, %s) = %s", v, log_guid(iid), dxlog_hr(r));
    return r;
}
#else
#define CREATE(name, type, iid)                                                  \
    EXPORT HRESULT WINAPI name(HINSTANCE h, DWORD v, type *out, IUnknown *outer) \
    {                                                                            \
        HRESULT (WINAPI *f)(HINSTANCE, DWORD, type *, IUnknown *) = REAL(#name); \
        HRESULT r = f ? f(h, v, out, outer) : E_FAIL;                            \
        if (SUCCEEDED(r) && out && *out)                                         \
            *out = dxlog_wrap_iid(iid, *out);                                    \
        dxlog(#name "(%lx) = %s", v, dxlog_hr(r));                               \
        return r;                                                                \
    }
CREATE(DirectInputCreateA, LPDIRECTINPUTA, &IID_IDirectInputA)
CREATE(DirectInputCreateW, LPDIRECTINPUTW, &IID_IDirectInputW)

EXPORT HRESULT WINAPI DirectInputCreateEx(HINSTANCE h, DWORD v, REFIID iid, void **out, IUnknown *outer)
{
    HRESULT (WINAPI *f)(HINSTANCE, DWORD, REFIID, void **, IUnknown *) = REAL("DirectInputCreateEx");
    HRESULT r = f ? f(h, v, iid, out, outer) : E_FAIL;
    if (SUCCEEDED(r) && out && *out && !outer)
        *out = dxlog_wrap_iid(iid, *out);
    dxlog("DirectInputCreateEx(%lx, %s) = %s", v, log_guid(iid), dxlog_hr(r));
    return r;
}
#endif

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **out)
{
    return dxlog_class_object(DLL, c, r, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
