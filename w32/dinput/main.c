/* DirectInput objects: DirectInputCreateA/W/Ex (DINPUT.DLL),
 * DirectInput8Create (DINPUT8.DLL), IDirectInput 1/2/7 and 8 in ANSI and
 * Unicode, device enumeration, the class factory and COM registration.
 * Semantics follow the DirectX SDK documentation (DirectInput reference)
 * and Wine's dinput tests; the version rules are documented in
 * docs/directx/dinput.md. Both DLLs are built from these sources; DI8BUILD
 * makes DINPUT8.DLL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "di.h"

DEFINE_GUID(IID_IUnknown_, 0x00000000, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
DEFINE_GUID(IID_IClassFactory_, 0x00000001, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

LONG di_objects;

int same_guid(const GUID *a, const GUID *b) { return a && b && !memcmp(a, b, sizeof(GUID)); }

void wide_from(WCHAR *d, const char *s, unsigned n)
{
    unsigned i = 0;
    for (; n && s[i] && i + 1 < n; i++)
        d[i] = (u8)s[i];
    if (n)
        d[i] = 0;
}

/* the name fields of an ANSI or a Unicode structure (MAX_PATH characters) */
void put_name(void *d, const char *s, int wide)
{
    if (wide)
        wide_from(d, s, MAX_PATH);
    else
        strncpy_(d, s, MAX_PATH);
}

/* The versions a program may ask for: DINPUT.DLL 3.0 to 7.0, DINPUT8.DLL
 * 8.0. Newer than ours: "old DirectInput" (the program needs a newer
 * one); older or between the releases we know: a prerelease. */
HRESULT di_check_version(DWORD v, int is8)
{
    if (!v)
        return DIERR_NOTINITIALIZED;
    if (v > (is8 ? 0x0800 : 0x0700))
        return DIERR_OLDDIRECTINPUTVERSION;
    return v < (is8 ? 0x0800 : 0x0300) ? DIERR_BETADIRECTINPUTVERSION : DI_OK;
}

/* =========================================================== IDirectInput */

#define DI(p) ((struct di *)((struct iface *)(p))->obj)

static const void *const di_vtA[], *const di_vtW[], *const di8_vtA[], *const di8_vtW[];

static HRESULT WINAPI d_qi(void *self, REFIID iid, void **out)
{
    struct di *d = DI(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (d->is8) {
        if (same_guid(iid, &IID_IUnknown_) || same_guid(iid, &IID_IDirectInput8A))
            *out = &d->ia;
        else if (same_guid(iid, &IID_IDirectInput8W))
            *out = &d->iw;
    } else if (same_guid(iid, &IID_IUnknown_)) {
        *out = self;
    } else if (same_guid(iid, &IID_IDirectInputA) || same_guid(iid, &IID_IDirectInput2A) ||
               same_guid(iid, &IID_IDirectInput7A)) {
        *out = &d->ia;
    } else if (same_guid(iid, &IID_IDirectInputW) || same_guid(iid, &IID_IDirectInput2W) ||
               same_guid(iid, &IID_IDirectInput7W)) {
        *out = &d->iw;
    }
    if (!*out)
        return E_NOINTERFACE;
    InterlockedIncrement(&d->ref);
    return S_OK;
}

static ULONG WINAPI d_addref(void *self) { return (ULONG)InterlockedIncrement(&DI(self)->ref); }

static ULONG WINAPI d_release(void *self)
{
    struct di *d = DI(self);
    LONG r = InterlockedDecrement(&d->ref);
    if (!r) {
        mem_free(d);
        InterlockedDecrement(&di_objects);
    }
    return (ULONG)r;
}

ULONG di_release(struct di *d) { return d_release(&d->ia); }

static struct di *di_new(int is8)
{
    struct di *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->is8 = is8;
    d->ia.vt = is8 ? di8_vtA : di_vtA;
    d->iw.vt = is8 ? di8_vtW : di_vtW;
    d->ia.obj = d->iw.obj = d;
    d->ref = 1;
    InterlockedIncrement(&di_objects);
    return d;
}

static HRESULT WINAPI d_initialize(void *self, HINSTANCE h, DWORD v)
{
    struct di *d = DI(self);
    if (!h)
        return DIERR_INVALIDPARAM;
    HRESULT r = di_check_version(v, d->is8);
    if (FAILED(r))
        return r;
    d->version = v;
    kbm_init();
    return DI_OK;
}

static HRESULT WINAPI d_create_device(void *self, REFGUID g, void **out, IUnknown *outer)
{
    struct di *d = DI(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!g)
        return E_POINTER;
    if (outer)
        return DIERR_NOAGGREGATION;
    if (!d->version)
        return DIERR_NOTINITIALIZED;
    return dev_create(d, g, self == &d->iw, out);
}

/* IDirectInput7::CreateDeviceEx: the interface asked for by IID */
static HRESULT WINAPI d_create_device_ex(void *self, REFGUID g, REFIID iid, void **out, IUnknown *outer)
{
    void *dev;
    if (!out)
        return E_POINTER;
    *out = NULL;
    HRESULT r = d_create_device(self, g, &dev, outer);
    if (FAILED(r))
        return r;
    r = ((IUnknown *)dev)->lpVtbl->QueryInterface((IUnknown *)dev, iid, out);
    ((IUnknown *)dev)->lpVtbl->Release((IUnknown *)dev);
    return r;
}

/* does a device of kind k go to EnumDevices with type t? */
static int type_matches(const struct dikind *k, DWORD t, int is8)
{
    if (!t)
        return 1;
    if (!is8)
        return GET_DIDEVICE_TYPE(k->type7) == t;
    DWORD dt = GET_DIDEVICE_TYPE(k->type8);
    switch (t) {
    case DI8DEVCLASS_DEVICE: return dt == DI8DEVTYPE_DEVICE;
    case DI8DEVCLASS_POINTER: return dt == DI8DEVTYPE_MOUSE || dt == DI8DEVTYPE_SCREENPOINTER;
    case DI8DEVCLASS_KEYBOARD: return dt == DI8DEVTYPE_KEYBOARD;
    case DI8DEVCLASS_GAMECTRL: return dt >= DI8DEVTYPE_JOYSTICK && dt <= DI8DEVTYPE_FLIGHT;
    }
    return dt == t;
}

static HRESULT enum_devices(void *self, DWORD type, enum_cb cb, void *ref, DWORD flags, int wide)
{
    struct di *d = DI(self);
    if (!cb)
        return DIERR_INVALIDPARAM;
    if (!d->version)
        return DIERR_NOTINITIALIZED;
    DWORD ok_flags = DIEDFL_ATTACHEDONLY | DIEDFL_FORCEFEEDBACK | DIEDFL_INCLUDEALIASES | DIEDFL_INCLUDEPHANTOMS |
                     (d->is8 ? DIEDFL_INCLUDEHIDDEN : 0);
    if (flags & ~ok_flags)
        return DIERR_INVALIDPARAM;
    if (d->is8 ? (type > DI8DEVCLASS_GAMECTRL && (type < DI8DEVTYPE_DEVICE || type > DI8DEVTYPE_SUPPLEMENTAL))
               : type > DIDEVTYPE_JOYSTICK)
        return DIERR_INVALIDPARAM;
    const struct dikind *list[8];
    int n = dev_kinds(list, 8);
    for (int i = 0; i < n; i++) {
        const struct dikind *k = list[i];
        if (!type_matches(k, type, d->is8) || ((flags & DIEDFL_ATTACHEDONLY) && !k->attached(k)) ||
            (flags & DIEDFL_FORCEFEEDBACK))     /* none of ours has it */
            continue;
        union { DIDEVICEINSTANCEA a; DIDEVICEINSTANCEW w; } inst;
        di_instance(k, &inst, wide, d->is8, wide ? sizeof inst.w : sizeof inst.a);
        if (cb(&inst, ref) == DIENUM_STOP)
            break;
    }
    return DI_OK;
}

static HRESULT WINAPI d_enum_devicesA(void *self, DWORD t, enum_cb cb, void *ref, DWORD f)
{
    return enum_devices(self, t, cb, ref, f, 0);
}

static HRESULT WINAPI d_enum_devicesW(void *self, DWORD t, enum_cb cb, void *ref, DWORD f)
{
    return enum_devices(self, t, cb, ref, f, 1);
}

static HRESULT WINAPI d_get_device_status(void *self, REFGUID g)
{
    struct di *d = DI(self);
    if (!d->version)
        return DIERR_NOTINITIALIZED;
    if (!g)
        return E_POINTER;
    const struct dikind *k = dev_kind(g);
    if (!k)
        return DIERR_DEVICENOTREG;
    return k->attached(k) ? DI_OK : DI_NOTATTACHED;
}

/* the game controllers page of our control panel */
static HRESULT WINAPI d_run_control_panel(void *self, HWND h, DWORD f)
{
    struct di *d = DI(self);
    if (!d->version)
        return DIERR_NOTINITIALIZED;
    if (f)
        return DIERR_INVALIDPARAM;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    char cmd[] = "CONTROL.EXE";
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return DI_OK;
}

static HRESULT WINAPI d_find_device(void *self, REFGUID cls, const void *name, GUID *out)
{
    if (!DI(self)->version)
        return DIERR_NOTINITIALIZED;
    if (!out)
        return E_POINTER;
    return DIERR_DEVICENOTREG;      /* no HID devices */
}

static HRESULT WINAPI d8_enum_semanticsA(void *self, LPCSTR user, void *af, void *cb, void *ref, DWORD f)
{
    return di_enum_semantics(DI(self), af, cb, ref, f, 0);
}

static HRESULT WINAPI d8_enum_semanticsW(void *self, LPCWSTR user, void *af, void *cb, void *ref, DWORD f)
{
    return di_enum_semantics(DI(self), af, cb, ref, f, 1);
}

/* There is no user interface for action maps (docs/directx/dinput.md). */
static HRESULT WINAPI d8_configure(void *self, LPDICONFIGUREDEVICESCALLBACK cb, void *p, DWORD f, void *ref)
{
    return DIERR_UNSUPPORTED;
}

#define DI_METHODS(AW) \
    d_qi, d_addref, d_release, d_create_device, d_enum_devices##AW, d_get_device_status, d_run_control_panel, \
    d_initialize, d_find_device
static const void *const di_vtA[] = { DI_METHODS(A), d_create_device_ex };
static const void *const di_vtW[] = { DI_METHODS(W), d_create_device_ex };
static const void *const di8_vtA[] = { DI_METHODS(A), d8_enum_semanticsA, d8_configure };
static const void *const di8_vtW[] = { DI_METHODS(W), d8_enum_semanticsW, d8_configure };

/* ============================================================ creation */

static HRESULT create(HINSTANCE h, DWORD v, REFIID iid, void **out, IUnknown *outer, int is8)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return DIERR_NOAGGREGATION;
    if (!h)
        return DIERR_INVALIDPARAM;
    HRESULT r = di_check_version(v, is8);
    if (FAILED(r))
        return r;
    struct di *d = di_new(is8);
    if (!d)
        return DIERR_OUTOFMEMORY;
    d->version = v;
    kbm_init();
    r = d_qi(&d->ia, iid, out);
    d_release(&d->ia);
    return r == E_NOINTERFACE ? DIERR_NOINTERFACE : r;
}

#ifndef DI8BUILD
EXPORT HRESULT WINAPI DirectInputCreateA(HINSTANCE h, DWORD v, LPDIRECTINPUTA *out, LPUNKNOWN outer)
{
    return create(h, v, &IID_IDirectInputA, (void **)out, outer, 0);
}

EXPORT HRESULT WINAPI DirectInputCreateW(HINSTANCE h, DWORD v, LPDIRECTINPUTW *out, LPUNKNOWN outer)
{
    return create(h, v, &IID_IDirectInputW, (void **)out, outer, 0);
}

EXPORT HRESULT WINAPI DirectInputCreateEx(HINSTANCE h, DWORD v, REFIID iid, LPVOID *out, LPUNKNOWN outer)
{
    if (!iid)
        return E_POINTER;
    return create(h, v, iid, out, outer, 0);
}
#else
EXPORT HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID iid, LPVOID *out, LPUNKNOWN outer)
{
    if (!iid)
        return E_POINTER;
    return create(h, v, iid, out, outer, 1);
}
#endif

/* ======================================================= class factory */

#ifdef DI8BUILD
#define CLS_DI CLSID_DirectInput8
#define CLS_DEV CLSID_DirectInputDevice8
#define IS8 1
#else
#define CLS_DI CLSID_DirectInput
#define CLS_DEV CLSID_DirectInputDevice
#define IS8 0
#endif

struct factory { const void *vt; int dev; };

static HRESULT WINAPI f_qi(void *self, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (same_guid(iid, &IID_IUnknown_) || same_guid(iid, &IID_IClassFactory_)) {
        *out = self;
        InterlockedIncrement(&di_objects);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI f_addref(void *self) { InterlockedIncrement(&di_objects); return 2; }
static ULONG WINAPI f_release(void *self) { InterlockedDecrement(&di_objects); return 1; }

/* An object made through COM is not initialized: IDirectInput::Initialize
 * (and IDirectInputDevice::Initialize) does that. */
static HRESULT WINAPI f_create(void *self, IUnknown *outer, REFIID iid, void **out)
{
    struct factory *f = self;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (f->dev)
        return dev_create_uninit(IS8, iid, out);
    struct di *d = di_new(IS8);
    if (!d)
        return E_OUTOFMEMORY;
    HRESULT r = d_qi(&d->ia, iid, out);
    d_release(&d->ia);
    return r;
}

static HRESULT WINAPI f_lock(void *self, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&di_objects);
    else
        InterlockedDecrement(&di_objects);
    return S_OK;
}

static const void *const factory_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };
static struct factory fac_di = { factory_vt, 0 }, fac_dev = { factory_vt, 1 };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID cls, REFIID iid, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    struct factory *f = same_guid(cls, &CLS_DI) ? &fac_di : same_guid(cls, &CLS_DEV) ? &fac_dev : NULL;
    if (!f)
        return CLASS_E_CLASSNOTAVAILABLE;
    return f_qi(f, iid, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return di_objects ? S_FALSE : S_OK; }

/* HKCR\CLSID\{...}\InprocServer32 for our two classes */
static void guid_text(char *b, const GUID *g)
{
    snprintf_(b, 40, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2,
              g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
              g->Data4[7]);
}

static HRESULT reg_class(const GUID *g, const char *desc, int on)
{
    char id[40], key[96], sub[96];
    guid_text(id, g);
    snprintf_(key, sizeof key, "CLSID\\%s", id);
    snprintf_(sub, sizeof sub, "%s\\InprocServer32", key);
    if (!on) {
        RegDeleteKeyA(HKEY_CLASSES_ROOT, sub);
        RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
        return S_OK;
    }
    HKEY k;
    const char *dll = IS8 ? "DINPUT8.DLL" : "DINPUT.DLL";
    if (RegSetValueA(HKEY_CLASSES_ROOT, key, REG_SZ, desc, strlen(desc) + 1) ||
        RegSetValueA(HKEY_CLASSES_ROOT, sub, REG_SZ, dll, strlen(dll) + 1) ||
        RegOpenKeyA(HKEY_CLASSES_ROOT, sub, &k))
        return E_FAIL;
    RegSetValueExA(k, "ThreadingModel", 0, REG_SZ, (const BYTE *)"Both", 5);
    RegCloseKey(k);
    return S_OK;
}

EXPORT HRESULT WINAPI DllRegisterServer(void)
{
    HRESULT r = reg_class(&CLS_DI, IS8 ? "DirectInput8 Object" : "DirectInput Object", 1);
    if (SUCCEEDED(r))
        r = reg_class(&CLS_DEV, IS8 ? "DirectInputDevice8 Object" : "DirectInputDevice Object", 1);
    return r;
}

EXPORT HRESULT WINAPI DllUnregisterServer(void)
{
    reg_class(&CLS_DI, NULL, 0);
    reg_class(&CLS_DEV, NULL, 0);
    return S_OK;
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
