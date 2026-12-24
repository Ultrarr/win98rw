/*
 * Implementation of IDirect3DRMDevice Interface
 *
 * Copyright 2011, 2012 André Hentschel
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "objects.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

RM_IMPL(IDirect3DRMDevice, d3drm_device)
RM_IMPL(IDirect3DRMDevice2, d3drm_device)
RM_IMPL(IDirect3DRMDevice3, d3drm_device)

void d3drm_device_destroy(struct d3drm_device *device)
{
    d3drm_object_cleanup((IDirect3DRMObject *)&device->IDirect3DRMDevice_iface, &device->obj);
    d3drm_device_detach(device);
    if (device->device)
    {
        TRACE("Releasing attached ddraw interfaces.\n");
        IDirect3DDevice_Release(device->device);
    }
    if (device->render_target)
        IDirectDrawSurface_Release(device->render_target);
    if (device->primary_surface)
    {
        TRACE("Releasing primary surface and attached clipper.\n");
        IDirectDrawSurface_Release(device->primary_surface);
        IDirectDrawClipper_Release(device->clipper);
    }
    if (device->ddraw)
    {
        IDirectDraw_Release(device->ddraw);
        IDirect3DRM_Release(device->d3drm);
    }
    free(device);
}

RM_IMPL(IDirect3DRMWinDevice, d3drm_device)

HRESULT d3drm_device_create_surfaces_from_clipper(struct d3drm_device *object, IDirectDraw *ddraw, IDirectDrawClipper *clipper, int width, int height, IDirectDrawSurface **surface)
{
    DDSURFACEDESC surface_desc;
    IDirectDrawSurface *primary_surface, *render_target;
    HWND window;
    HRESULT hr;

    hr = IDirectDrawClipper_GetHWnd(clipper, &window);
    if (FAILED(hr))
        return hr;

    hr = IDirectDraw_SetCooperativeLevel(ddraw, window, DDSCL_NORMAL);
    if (FAILED(hr))
        return hr;

    memset(&surface_desc, 0, sizeof(surface_desc));
    surface_desc.dwSize = sizeof(surface_desc);
    surface_desc.dwFlags = DDSD_CAPS;
    surface_desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    hr = IDirectDraw_CreateSurface(ddraw, &surface_desc, &primary_surface, NULL);
    if (FAILED(hr))
        return hr;
    hr = IDirectDrawSurface_SetClipper(primary_surface, clipper);
    if (FAILED(hr))
    {
        IDirectDrawSurface_Release(primary_surface);
        return hr;
    }

    memset(&surface_desc, 0, sizeof(surface_desc));
    surface_desc.dwSize = sizeof(surface_desc);
    surface_desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    /* win98rw: our renderer reads what it drew: not from the card */
    surface_desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY;
    surface_desc.dwWidth = width;
    surface_desc.dwHeight = height;
    {
        /* win98rw: on a palette desktop (8 bits) the RGB device cannot draw
         * in the desktop's format: draw in 16 bits in system memory, and
         * Update converts (d3drm_device_update) */
        DDSURFACEDESC pd;
        memset(&pd, 0, sizeof(pd));
        pd.dwSize = sizeof(pd);
        if (SUCCEEDED(IDirectDrawSurface_GetSurfaceDesc(primary_surface, &pd))
                && pd.ddpfPixelFormat.dwRGBBitCount < 16)
        {
            surface_desc.dwFlags |= DDSD_PIXELFORMAT;
            surface_desc.ddpfPixelFormat.dwSize = sizeof(surface_desc.ddpfPixelFormat);
            surface_desc.ddpfPixelFormat.dwFlags = DDPF_RGB;
            surface_desc.ddpfPixelFormat.dwRGBBitCount = 16;
            surface_desc.ddpfPixelFormat.dwRBitMask = 0xf800;
            surface_desc.ddpfPixelFormat.dwGBitMask = 0x07e0;
            surface_desc.ddpfPixelFormat.dwBBitMask = 0x001f;
        }
    }

    hr = IDirectDraw_CreateSurface(ddraw, &surface_desc, &render_target, NULL);
    if (FAILED(hr))
    {
        IDirectDrawSurface_Release(primary_surface);
        return hr;
    }

    object->primary_surface = primary_surface;
    object->clipper = clipper;
    IDirectDrawClipper_AddRef(clipper);
    *surface = render_target;

    return D3DRM_OK;
}

HRESULT d3drm_device_init(struct d3drm_device *device, UINT version, IDirectDraw *ddraw, IDirectDrawSurface *surface,
            BOOL create_z_surface, const GUID *guid)
{
    /* win98rw: the device the program asked for (RGB by default), always
     * made through IDirect3D2 or 3 so that it answers for IDirect3DDevice2 */
    const GUID *dg = guid ? guid : &IID_IDirect3DRGBDevice;
    DDSCAPS caps = { DDSCAPS_ZBUFFER };
    IDirectDrawSurface *ds = NULL;
    IDirect3DDevice *device1 = NULL;
    IDirect3DDevice2 *device2 = NULL;
    IDirect3DDevice3 *device3 = NULL;
    IDirect3D2 *d3d2 = NULL;
    IDirect3D3 *d3d3 = NULL;
    DDSURFACEDESC desc, surface_desc;
    HRESULT hr;

    device->ddraw = ddraw;
    IDirectDraw_AddRef(ddraw);
    IDirect3DRM_AddRef(device->d3drm);
    device->render_target = surface;
    IDirectDrawSurface_AddRef(surface);

    desc.dwSize = sizeof(desc);
    hr = IDirectDrawSurface_GetSurfaceDesc(surface, &desc);
    if (FAILED(hr))
        return hr;

    if (!(desc.ddsCaps.dwCaps & DDSCAPS_3DDEVICE))
        return DDERR_INVALIDCAPS;

    hr = IDirectDrawSurface_GetAttachedSurface(surface, &caps, &ds);
    if (SUCCEEDED(hr))
    {
        create_z_surface = FALSE;
        IDirectDrawSurface_Release(ds);
        ds = NULL;
    }

    if (create_z_surface)
    {
        memset(&surface_desc, 0, sizeof(surface_desc));
        surface_desc.dwSize = sizeof(surface_desc);
        surface_desc.dwFlags = DDSD_CAPS | DDSD_ZBUFFERBITDEPTH | DDSD_WIDTH | DDSD_HEIGHT;
        surface_desc.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
        surface_desc.dwZBufferBitDepth = 16;
        surface_desc.dwWidth = desc.dwWidth;
        surface_desc.dwHeight = desc.dwHeight;
        hr = IDirectDraw_CreateSurface(ddraw, &surface_desc, &ds, NULL);
        if (FAILED(hr))
            return hr;

        hr = IDirectDrawSurface_AddAttachedSurface(surface, ds);
        IDirectDrawSurface_Release(ds);
        if (FAILED(hr))
            return hr;
    }

    if (version <= 2)
    {
        version = 2;
        if (FAILED(hr = IDirectDraw_QueryInterface(ddraw, &IID_IDirect3D2, (void**)&d3d2)))
            return hr;
        hr = IDirect3D2_CreateDevice(d3d2, dg, surface, &device2);
        if (FAILED(hr) && dg != &IID_IDirect3DRGBDevice)
            hr = IDirect3D2_CreateDevice(d3d2, &IID_IDirect3DRGBDevice, surface, &device2);
        IDirect3D2_Release(d3d2);
    }
    else
    {
        IDirectDrawSurface4 *surface4 = NULL;

        IDirectDrawSurface_QueryInterface(surface, &IID_IDirectDrawSurface4, (void**)&surface4);
        IDirectDraw_QueryInterface(ddraw, &IID_IDirect3D3, (void**)&d3d3);
        hr = IDirect3D3_CreateDevice(d3d3, dg, surface4, &device3, NULL);
        if (FAILED(hr) && dg != &IID_IDirect3DRGBDevice)
            hr = IDirect3D3_CreateDevice(d3d3, &IID_IDirect3DRGBDevice, surface4, &device3, NULL);
        IDirectDrawSurface4_Release(surface4);
        IDirect3D3_Release(d3d3);
    }
    if (FAILED(hr))
    {
        IDirectDrawSurface_DeleteAttachedSurface(surface, 0, ds);
        return hr;
    }

    if (version == 2)
    {
        hr = IDirect3DDevice2_QueryInterface(device2, &IID_IDirect3DDevice, (void**)&device1);
        IDirect3DDevice2_Release(device2);
        if (FAILED(hr))
        {
            IDirectDrawSurface_DeleteAttachedSurface(surface, 0, ds);
            return hr;
        }
    }
    else if (version == 3)
    {
        hr = IDirect3DDevice3_QueryInterface(device3, &IID_IDirect3DDevice, (void**)&device1);
        IDirect3DDevice3_Release(device3);
        if (FAILED(hr))
        {
            IDirectDrawSurface_DeleteAttachedSurface(surface, 0, ds);
            return hr;
        }
    }
    device->device = device1;
    device->width = desc.dwWidth;
    device->height = desc.dwHeight;

    return d3drm_device_attach(device);
}

static HRESULT d3drm_device_set_ddraw_device_d3d(struct d3drm_device *device, IDirect3D *d3d, IDirect3DDevice *d3d_device)
{
    IDirectDraw *ddraw;
    IDirectDrawSurface *surface;
    IDirect3DDevice2 *d3d_device2 = NULL;
    DDSURFACEDESC desc;
    HRESULT hr;

    /* AddRef these interfaces beforehand for the intentional leak on reinitialization. */
    if (FAILED(hr = IDirect3D_QueryInterface(d3d, &IID_IDirectDraw, (void **)&ddraw)))
        return hr;
    IDirect3DRM_AddRef(device->d3drm);
    IDirect3DDevice_AddRef(d3d_device);

    /* Fetch render target and get width/height from there */
    if (FAILED(hr = IDirect3DDevice_QueryInterface(d3d_device, &IID_IDirectDrawSurface, (void **)&surface)))
    {
        if (FAILED(hr = IDirect3DDevice_QueryInterface(d3d_device, &IID_IDirect3DDevice2, (void **)&d3d_device2)))
            return hr;
        hr = IDirect3DDevice2_GetRenderTarget(d3d_device2, &surface);
        IDirect3DDevice2_Release(d3d_device2);
        if (FAILED(hr))
            return hr;
    }

    if (device->ddraw)
    {
        if (d3d_device2)
            IDirectDrawSurface_Release(surface);
        return D3DRMERR_BADOBJECT;
    }

    desc.dwSize = sizeof(desc);
    hr = IDirectDrawSurface_GetSurfaceDesc(surface, &desc);
    if (FAILED(hr))
    {
        IDirectDrawSurface_Release(surface);
        return hr;
    }

    device->ddraw = ddraw;
    device->width = desc.dwWidth;
    device->height = desc.dwHeight;
    device->device = d3d_device;
    device->render_target = surface;

    return d3drm_device_attach(device);
}

RM_QUERY(d3drm_device3, IDirect3DRMDevice3, CLASS_E_CLASSNOTAVAILABLE,
        RM_IID(d3drm_device, IDirect3DRMDevice, IDirect3DRMDevice),
        RM_IID(d3drm_device, IDirect3DRMObject, IDirect3DRMDevice),
        RM_IID(d3drm_device, IUnknown, IDirect3DRMDevice),
        RM_IID(d3drm_device, IDirect3DRMDevice2, IDirect3DRMDevice2),
        RM_IID(d3drm_device, IDirect3DRMDevice3, IDirect3DRMDevice3),
        RM_IID(d3drm_device, IDirect3DRMWinDevice, IDirect3DRMWinDevice))

static HRESULT WINAPI d3drm_device2_QueryInterface(IDirect3DRMDevice2 *iface, REFIID riid, void **out)
{
    return d3drm_device3_QueryInterface(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, riid, out);
}

static HRESULT WINAPI d3drm_device1_QueryInterface(IDirect3DRMDevice *iface, REFIID riid, void **out)
{
    return d3drm_device3_QueryInterface(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, riid, out);
}

RM_ADDREF(d3drm_device3, IDirect3DRMDevice3, obj.ref)

static ULONG WINAPI d3drm_device2_AddRef(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_AddRef(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static ULONG WINAPI d3drm_device1_AddRef(IDirect3DRMDevice *iface)
{
    return d3drm_device3_AddRef(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static ULONG WINAPI d3drm_device3_Release(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);
    ULONG refcount = InterlockedDecrement(&device->obj.ref);

    TRACE("%p decreasing refcount to %lu.\n", iface, refcount);

    if (!refcount)
        d3drm_device_destroy(device);

    return refcount;
}

static ULONG WINAPI d3drm_device2_Release(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_Release(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static ULONG WINAPI d3drm_device1_Release(IDirect3DRMDevice *iface)
{
    return d3drm_device3_Release(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

RM_OBJECT_METHODS(d3drm_device3, IDirect3DRMDevice3)

RM_OBJECT_METHODS(d3drm_device2, IDirect3DRMDevice2)

RM_OBJECT_METHODS(d3drm_device1, IDirect3DRMDevice)

static HRESULT WINAPI d3drm_device3_Init(IDirect3DRMDevice3 *iface, ULONG width, ULONG height)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    FIXME("iface %p, width %lu, height %lu stub!\n", iface, width, height);

    device->height = height;
    device->width = width;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_Init(IDirect3DRMDevice2 *iface, ULONG width, ULONG height)
{
    return d3drm_device3_Init(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, width, height);
}

static HRESULT WINAPI d3drm_device1_Init(IDirect3DRMDevice *iface, ULONG width, ULONG height)
{
    return d3drm_device3_Init(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, width, height);
}

static HRESULT WINAPI d3drm_device3_InitFromD3D(IDirect3DRMDevice3 *iface,
        IDirect3D *d3d, IDirect3DDevice *d3d_device)
{
    FIXME("iface %p, d3d %p, d3d_device %p stub!\n", iface, d3d, d3d_device);

    if (!d3d || !d3d_device)
        return D3DRMERR_BADVALUE;

    return E_NOINTERFACE;
}

static HRESULT WINAPI d3drm_device2_InitFromD3D(IDirect3DRMDevice2 *iface, IDirect3D *d3d,
        IDirect3DDevice *d3d_device)
{
    return d3drm_device3_InitFromD3D(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, d3d, d3d_device);
}

static HRESULT WINAPI d3drm_device1_InitFromD3D(IDirect3DRMDevice *iface,
        IDirect3D *d3d, IDirect3DDevice *d3d_device)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice(iface);

    TRACE("iface %p, d3d %p, d3d_device %p.\n", iface, d3d, d3d_device);

    if (!d3d || !d3d_device)
        return D3DRMERR_BADVALUE;

    return d3drm_device_set_ddraw_device_d3d(device, d3d, d3d_device);
}

static HRESULT WINAPI d3drm_device3_InitFromClipper(IDirect3DRMDevice3 *iface,
        IDirectDrawClipper *clipper, GUID *guid, int width, int height)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    FIXME("iface %p, clipper %p, guid %s, width %d, height %d stub!\n",
            iface, clipper, debugstr_guid(guid), width, height);

    device->height = height;
    device->width = width;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_InitFromClipper(IDirect3DRMDevice2 *iface,
        IDirectDrawClipper *clipper, GUID *guid, int width, int height)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice2(iface);

    TRACE("iface %p, clipper %p, guid %s, width %d, height %d.\n",
            iface, clipper, debugstr_guid(guid), width, height);

    return d3drm_device3_InitFromClipper(&device->IDirect3DRMDevice3_iface,
            clipper, guid, width, height);
}

static HRESULT WINAPI d3drm_device1_InitFromClipper(IDirect3DRMDevice *iface,
        IDirectDrawClipper *clipper, GUID *guid, int width, int height)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice(iface);

    TRACE("iface %p, clipper %p, guid %s, width %d, height %d.\n",
        iface, clipper, debugstr_guid(guid), width, height);

    return d3drm_device3_InitFromClipper(&device->IDirect3DRMDevice3_iface,
        clipper, guid, width, height);
}

static HRESULT WINAPI d3drm_device3_Update(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return d3drm_device_update(device);
}

static HRESULT WINAPI d3drm_device2_Update(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_Update(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static HRESULT WINAPI d3drm_device1_Update(IDirect3DRMDevice *iface)
{
    return d3drm_device3_Update(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static HRESULT WINAPI d3drm_device3_AddUpdateCallback(IDirect3DRMDevice3 *iface,
        D3DRMUPDATECALLBACK cb, void *ctx)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    if (!cb)
        return D3DRMERR_BADVALUE;
    if (!d3drm_array_reserve((void **)&device->update_cbs, &device->update_cbs_size, device->nb_update_cbs + 1,
            sizeof(*device->update_cbs)))
        return E_OUTOFMEMORY;
    device->update_cbs[device->nb_update_cbs].cb = cb;
    device->update_cbs[device->nb_update_cbs].ctx = ctx;
    device->nb_update_cbs++;
    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_AddUpdateCallback(IDirect3DRMDevice2 *iface, D3DRMUPDATECALLBACK cb, void *ctx)
{
    return d3drm_device3_AddUpdateCallback(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, cb, ctx);
}

static HRESULT WINAPI d3drm_device1_AddUpdateCallback(IDirect3DRMDevice *iface, D3DRMUPDATECALLBACK cb, void *ctx)
{
    return d3drm_device3_AddUpdateCallback(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, cb, ctx);
}

static HRESULT WINAPI d3drm_device3_DeleteUpdateCallback(IDirect3DRMDevice3 *iface,
        D3DRMUPDATECALLBACK cb, void *ctx)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);
    SIZE_T i;

    for (i = 0; i < device->nb_update_cbs; ++i)
        if (device->update_cbs[i].cb == cb && device->update_cbs[i].ctx == ctx)
        {
            memmove(&device->update_cbs[i], &device->update_cbs[i + 1],
                    (device->nb_update_cbs - i - 1) * sizeof(*device->update_cbs));
            device->nb_update_cbs--;
            return D3DRM_OK;
        }
    return D3DRMERR_NOTFOUND;
}

static HRESULT WINAPI d3drm_device2_DeleteUpdateCallback(IDirect3DRMDevice2 *iface, D3DRMUPDATECALLBACK cb, void *ctx)
{
    return d3drm_device3_DeleteUpdateCallback(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, cb,
            ctx);
}

static HRESULT WINAPI d3drm_device1_DeleteUpdateCallback(IDirect3DRMDevice *iface, D3DRMUPDATECALLBACK cb, void *ctx)
{
    return d3drm_device3_DeleteUpdateCallback(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, cb, ctx);
}

static HRESULT WINAPI d3drm_device3_SetBufferCount(IDirect3DRMDevice3 *iface, DWORD count)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p, count %lu.\n", iface, count);

    /* how many buffers the program flips between: we redraw each viewport
     * in full, so nothing depends on it */
    if (!count)
        return D3DRMERR_BADVALUE;
    device->buffers = count;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_SetBufferCount(IDirect3DRMDevice2 *iface, DWORD count)
{
    return d3drm_device3_SetBufferCount(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, count);
}

static HRESULT WINAPI d3drm_device1_SetBufferCount(IDirect3DRMDevice *iface, DWORD count)
{
    return d3drm_device3_SetBufferCount(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, count);
}

static DWORD WINAPI d3drm_device3_GetBufferCount(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->buffers;
}

static DWORD WINAPI d3drm_device2_GetBufferCount(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetBufferCount(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetBufferCount(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetBufferCount(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static HRESULT WINAPI d3drm_device3_SetDither(IDirect3DRMDevice3 *iface, BOOL enable)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p, enable %#x.\n", iface, enable);

    device->dither = enable;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_SetDither(IDirect3DRMDevice2 *iface, BOOL enable)
{
    return d3drm_device3_SetDither(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, enable);
}

static HRESULT WINAPI d3drm_device1_SetDither(IDirect3DRMDevice *iface, BOOL enable)
{
    return d3drm_device3_SetDither(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, enable);
}

RM_STUB(d3drm_device3_SetShades, (IDirect3DRMDevice3 *iface, DWORD count))

static HRESULT WINAPI d3drm_device2_SetShades(IDirect3DRMDevice2 *iface, DWORD count)
{
    return d3drm_device3_SetShades(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, count);
}

static HRESULT WINAPI d3drm_device1_SetShades(IDirect3DRMDevice *iface, DWORD count)
{
    return d3drm_device3_SetShades(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, count);
}

static HRESULT WINAPI d3drm_device3_SetQuality(IDirect3DRMDevice3 *iface, D3DRMRENDERQUALITY quality)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p, quality %lu.\n", iface, quality);

    device->quality = quality;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_SetQuality(IDirect3DRMDevice2 *iface, D3DRMRENDERQUALITY quality)
{
    return d3drm_device3_SetQuality(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, quality);
}

static HRESULT WINAPI d3drm_device1_SetQuality(IDirect3DRMDevice *iface, D3DRMRENDERQUALITY quality)
{
    return d3drm_device3_SetQuality(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, quality);
}

static HRESULT WINAPI d3drm_device3_SetTextureQuality(IDirect3DRMDevice3 *iface, D3DRMTEXTUREQUALITY quality)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    device->texture_quality = quality;
    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_SetTextureQuality(IDirect3DRMDevice2 *iface, D3DRMTEXTUREQUALITY quality)
{
    return d3drm_device3_SetTextureQuality(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, quality);
}

static HRESULT WINAPI d3drm_device1_SetTextureQuality(IDirect3DRMDevice *iface, D3DRMTEXTUREQUALITY quality)
{
    return d3drm_device3_SetTextureQuality(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, quality);
}

RM_STUB(d3drm_device3_GetViewports, (IDirect3DRMDevice3 *iface, IDirect3DRMViewportArray **array))

static HRESULT WINAPI d3drm_device2_GetViewports(IDirect3DRMDevice2 *iface, IDirect3DRMViewportArray **array)
{
    return d3drm_device3_GetViewports(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, array);
}

static HRESULT WINAPI d3drm_device1_GetViewports(IDirect3DRMDevice *iface, IDirect3DRMViewportArray **array)
{
    return d3drm_device3_GetViewports(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, array);
}

static BOOL WINAPI d3drm_device3_GetDither(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->dither;
}

static BOOL WINAPI d3drm_device2_GetDither(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetDither(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static BOOL WINAPI d3drm_device1_GetDither(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetDither(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device3_GetShades(IDirect3DRMDevice3 *iface)
{
    FIXME("iface %p stub!\n", iface);

    return E_NOTIMPL;
}

static DWORD WINAPI d3drm_device2_GetShades(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetShades(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetShades(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetShades(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device3_GetHeight(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->height;
}

static DWORD WINAPI d3drm_device2_GetHeight(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetHeight(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetHeight(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetHeight(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device3_GetWidth(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->width;
}

static DWORD WINAPI d3drm_device2_GetWidth(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetWidth(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetWidth(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetWidth(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device3_GetTrianglesDrawn(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    return device->triangles;
}

static DWORD WINAPI d3drm_device2_GetTrianglesDrawn(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetTrianglesDrawn(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetTrianglesDrawn(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetTrianglesDrawn(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device3_GetWireframeOptions(IDirect3DRMDevice3 *iface)
{
    FIXME("iface %p stub!\n", iface);

    return E_NOTIMPL;
}

static DWORD WINAPI d3drm_device2_GetWireframeOptions(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetWireframeOptions(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static DWORD WINAPI d3drm_device1_GetWireframeOptions(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetWireframeOptions(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static D3DRMRENDERQUALITY WINAPI d3drm_device3_GetQuality(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->quality;
}

static D3DRMRENDERQUALITY WINAPI d3drm_device2_GetQuality(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetQuality(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static D3DRMRENDERQUALITY WINAPI d3drm_device1_GetQuality(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetQuality(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static D3DCOLORMODEL WINAPI d3drm_device3_GetColorModel(IDirect3DRMDevice3 *iface)
{
    return D3DCOLOR_RGB;
}

static D3DCOLORMODEL WINAPI d3drm_device2_GetColorModel(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetColorModel(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static D3DCOLORMODEL WINAPI d3drm_device1_GetColorModel(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetColorModel(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static D3DRMTEXTUREQUALITY WINAPI d3drm_device3_GetTextureQuality(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    return device->texture_quality;
}

static D3DRMTEXTUREQUALITY WINAPI d3drm_device2_GetTextureQuality(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetTextureQuality(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static D3DRMTEXTUREQUALITY WINAPI d3drm_device1_GetTextureQuality(IDirect3DRMDevice *iface)
{
    return d3drm_device3_GetTextureQuality(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface);
}

static HRESULT WINAPI d3drm_device3_GetDirect3DDevice(IDirect3DRMDevice3 *iface, IDirect3DDevice **d3d_device)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);
    TRACE("iface %p, d3d_device %p!\n", iface, d3d_device);

    *d3d_device = device->device;
    IDirect3DDevice_AddRef(*d3d_device);

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_GetDirect3DDevice(IDirect3DRMDevice2 *iface, IDirect3DDevice **d3d_device)
{
    return d3drm_device3_GetDirect3DDevice(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface,
            d3d_device);
}

static HRESULT WINAPI d3drm_device1_GetDirect3DDevice(IDirect3DRMDevice *iface, IDirect3DDevice **d3d_device)
{
    return d3drm_device3_GetDirect3DDevice(&impl_from_IDirect3DRMDevice(iface)->IDirect3DRMDevice3_iface, d3d_device);
}

static HRESULT WINAPI d3drm_device3_InitFromD3D2(IDirect3DRMDevice3 *iface,
        IDirect3D2 *d3d, IDirect3DDevice2 *d3d_device)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);
    IDirect3D *d3d1;
    IDirect3DDevice *d3d_device1;
    HRESULT hr;

    TRACE("iface %p, d3d %p, d3d_device %p.\n", iface, d3d, d3d_device);

    if (!d3d || !d3d_device)
        return D3DRMERR_BADVALUE;

    if (FAILED(hr = IDirect3D2_QueryInterface(d3d, &IID_IDirect3D, (void **)&d3d1)))
        return hr;
    if (FAILED(hr = IDirect3DDevice2_QueryInterface(d3d_device, &IID_IDirect3DDevice, (void **)&d3d_device1)))
    {
        IDirect3D_Release(d3d1);
        return hr;
    }

    hr = d3drm_device_set_ddraw_device_d3d(device, d3d1, d3d_device1);
    IDirect3D_Release(d3d1);
    IDirect3DDevice_Release(d3d_device1);

    return hr;
}

static HRESULT WINAPI d3drm_device2_InitFromD3D2(IDirect3DRMDevice2 *iface, IDirect3D2 *d3d,
        IDirect3DDevice2 *d3d_device)
{
    return d3drm_device3_InitFromD3D2(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, d3d,
            d3d_device);
}

RM_STUB(d3drm_device3_InitFromSurface, (IDirect3DRMDevice3 *iface, GUID *guid, IDirectDraw *ddraw,
        IDirectDrawSurface *backbuffer))

static HRESULT WINAPI d3drm_device2_InitFromSurface(IDirect3DRMDevice2 *iface, GUID *guid, IDirectDraw *ddraw,
        IDirectDrawSurface *backbuffer)
{
    return d3drm_device3_InitFromSurface(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, guid, ddraw,
            backbuffer);
}

static HRESULT WINAPI d3drm_device3_SetRenderMode(IDirect3DRMDevice3 *iface, DWORD flags)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p, flags %#lx.\n", iface, flags);

    device->rendermode = flags;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_SetRenderMode(IDirect3DRMDevice2 *iface, DWORD flags)
{
    return d3drm_device3_SetRenderMode(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface, flags);
}

static DWORD WINAPI d3drm_device3_GetRenderMode(IDirect3DRMDevice3 *iface)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p.\n", iface);

    return device->rendermode;
}

static DWORD WINAPI d3drm_device2_GetRenderMode(IDirect3DRMDevice2 *iface)
{
    return d3drm_device3_GetRenderMode(&impl_from_IDirect3DRMDevice2(iface)->IDirect3DRMDevice3_iface);
}

static HRESULT WINAPI d3drm_device3_GetDirect3DDevice2(IDirect3DRMDevice3 *iface, IDirect3DDevice2 **d3d_device)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);

    TRACE("iface %p, d3d_device %p.\n", iface, d3d_device);

    if (FAILED(IDirect3DDevice_QueryInterface(device->device, &IID_IDirect3DDevice2, (void**)d3d_device)))
        return D3DRMERR_BADOBJECT;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_device2_GetDirect3DDevice2(IDirect3DRMDevice2 *iface, IDirect3DDevice2 **d3d_device)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice2(iface);

    TRACE("iface %p, d3d_device %p.\n", iface, d3d_device);

    IDirect3DDevice_QueryInterface(device->device, &IID_IDirect3DDevice2, (void**)d3d_device);

    /* d3drm returns D3DRM_OK even if the call fails. */
    return D3DRM_OK;
}

struct find_format
{
    DWORD bitdepths, flags;
    DDPIXELFORMAT *pf;
    BOOL found, alpha;
};

static HRESULT CALLBACK find_format_cb(DDSURFACEDESC *desc, void *ctx)
{
    const DDPIXELFORMAT *pf = &desc->ddpfPixelFormat;
    struct find_format *f = ctx;
    BOOL palettized = !!(pf->dwFlags & (DDPF_PALETTEINDEXED1 | DDPF_PALETTEINDEXED2 | DDPF_PALETTEINDEXED4
            | DDPF_PALETTEINDEXED8));
    BOOL alpha = !!(pf->dwFlags & (DDPF_ALPHAPIXELS | DDPF_ALPHA));
    DWORD depth;

    if (pf->dwFlags & DDPF_FOURCC)
        return D3DENUMRET_OK;
    switch (pf->dwRGBBitCount)
    {
        case 1: depth = DDBD_1; break;
        case 2: depth = DDBD_2; break;
        case 4: depth = DDBD_4; break;
        case 8: depth = DDBD_8; break;
        case 16: depth = DDBD_16; break;
        case 24: depth = DDBD_24; break;
        case 32: depth = DDBD_32; break;
        default: return D3DENUMRET_OK;
    }
    if ((f->bitdepths && !(f->bitdepths & depth))
            || ((f->flags & D3DRMFPTF_ALPHA) && !alpha) || ((f->flags & D3DRMFPTF_NOALPHA) && alpha)
            || ((f->flags & D3DRMFPTF_PALETTIZED) && !palettized)
            || ((f->flags & D3DRMFPTF_NOTPALETTIZED) && palettized))
        return D3DENUMRET_OK;
    /* the smallest depth that fits; of one depth, the format without alpha
     * (Windows 98 SE) */
    if (!f->found || pf->dwRGBBitCount < f->pf->dwRGBBitCount
            || (pf->dwRGBBitCount == f->pf->dwRGBBitCount && f->alpha && !alpha))
    {
        *f->pf = *pf;
        f->alpha = alpha;
    }
    f->found = TRUE;
    return D3DENUMRET_OK;
}

static HRESULT WINAPI d3drm_device3_FindPreferredTextureFormat(IDirect3DRMDevice3 *iface,
        DWORD bitdepths, DWORD flags, DDPIXELFORMAT *pf)
{
    struct d3drm_device *device = impl_from_IDirect3DRMDevice3(iface);
    struct find_format f = { bitdepths, flags, pf, FALSE, FALSE };
    HRESULT hr;

    TRACE("iface %p, bitdepths %#lx, flags %#lx, pf %p.\n", iface, bitdepths, flags, pf);

    if (!pf || (bitdepths & ~(DDBD_4 | DDBD_8 | DDBD_16 | DDBD_24 | DDBD_32))
            || (flags & (D3DRMFPTF_ALPHA | D3DRMFPTF_NOALPHA)) == (D3DRMFPTF_ALPHA | D3DRMFPTF_NOALPHA)
            || (flags & (D3DRMFPTF_PALETTIZED | D3DRMFPTF_NOTPALETTIZED)) == (D3DRMFPTF_PALETTIZED | D3DRMFPTF_NOTPALETTIZED))
        return E_INVALIDARG;
    if (!device->dev2)
        return D3DRMERR_BADOBJECT;
    if (FAILED(hr = IDirect3DDevice2_EnumTextureFormats(device->dev2, find_format_cb, &f)))
        return hr;
    return f.found ? D3DRM_OK : D3DRMERR_TEXTUREFORMATNOTFOUND;
}

RM_STUB(d3drm_device3_RenderStateChange, (IDirect3DRMDevice3 *iface, D3DRENDERSTATETYPE state, DWORD value,
        DWORD flags))
RM_STUB(d3drm_device3_LightStateChange, (IDirect3DRMDevice3 *iface, D3DLIGHTSTATETYPE state, DWORD value,
        DWORD flags))
RM_STUB(d3drm_device3_GetStateChangeOptions, (IDirect3DRMDevice3 *iface, DWORD state_class, DWORD state_idx,
        DWORD *flags))
RM_STUB(d3drm_device3_SetStateChangeOptions, (IDirect3DRMDevice3 *iface, DWORD state_class, DWORD state_idx,
        DWORD flags))

static const struct IDirect3DRMDevice3Vtbl d3drm_device3_vtbl =
{
    RM_OBJECT_VTBL(d3drm_device3),
    d3drm_device3_Init,
    d3drm_device3_InitFromD3D,
    d3drm_device3_InitFromClipper,
    d3drm_device3_Update,
    d3drm_device3_AddUpdateCallback,
    d3drm_device3_DeleteUpdateCallback,
    d3drm_device3_SetBufferCount,
    d3drm_device3_GetBufferCount,
    d3drm_device3_SetDither,
    d3drm_device3_SetShades,
    d3drm_device3_SetQuality,
    d3drm_device3_SetTextureQuality,
    d3drm_device3_GetViewports,
    d3drm_device3_GetDither,
    d3drm_device3_GetShades,
    d3drm_device3_GetHeight,
    d3drm_device3_GetWidth,
    d3drm_device3_GetTrianglesDrawn,
    d3drm_device3_GetWireframeOptions,
    d3drm_device3_GetQuality,
    d3drm_device3_GetColorModel,
    d3drm_device3_GetTextureQuality,
    d3drm_device3_GetDirect3DDevice,
    d3drm_device3_InitFromD3D2,
    d3drm_device3_InitFromSurface,
    d3drm_device3_SetRenderMode,
    d3drm_device3_GetRenderMode,
    d3drm_device3_GetDirect3DDevice2,
    d3drm_device3_FindPreferredTextureFormat,
    d3drm_device3_RenderStateChange,
    d3drm_device3_LightStateChange,
    d3drm_device3_GetStateChangeOptions,
    d3drm_device3_SetStateChangeOptions,
};

static const struct IDirect3DRMDevice2Vtbl d3drm_device2_vtbl =
{
    RM_OBJECT_VTBL(d3drm_device2),
    d3drm_device2_Init,
    d3drm_device2_InitFromD3D,
    d3drm_device2_InitFromClipper,
    d3drm_device2_Update,
    d3drm_device2_AddUpdateCallback,
    d3drm_device2_DeleteUpdateCallback,
    d3drm_device2_SetBufferCount,
    d3drm_device2_GetBufferCount,
    d3drm_device2_SetDither,
    d3drm_device2_SetShades,
    d3drm_device2_SetQuality,
    d3drm_device2_SetTextureQuality,
    d3drm_device2_GetViewports,
    d3drm_device2_GetDither,
    d3drm_device2_GetShades,
    d3drm_device2_GetHeight,
    d3drm_device2_GetWidth,
    d3drm_device2_GetTrianglesDrawn,
    d3drm_device2_GetWireframeOptions,
    d3drm_device2_GetQuality,
    d3drm_device2_GetColorModel,
    d3drm_device2_GetTextureQuality,
    d3drm_device2_GetDirect3DDevice,
    d3drm_device2_InitFromD3D2,
    d3drm_device2_InitFromSurface,
    d3drm_device2_SetRenderMode,
    d3drm_device2_GetRenderMode,
    d3drm_device2_GetDirect3DDevice2,
};

static const struct IDirect3DRMDeviceVtbl d3drm_device1_vtbl =
{
    RM_OBJECT_VTBL(d3drm_device1),
    d3drm_device1_Init,
    d3drm_device1_InitFromD3D,
    d3drm_device1_InitFromClipper,
    d3drm_device1_Update,
    d3drm_device1_AddUpdateCallback,
    d3drm_device1_DeleteUpdateCallback,
    d3drm_device1_SetBufferCount,
    d3drm_device1_GetBufferCount,
    d3drm_device1_SetDither,
    d3drm_device1_SetShades,
    d3drm_device1_SetQuality,
    d3drm_device1_SetTextureQuality,
    d3drm_device1_GetViewports,
    d3drm_device1_GetDither,
    d3drm_device1_GetShades,
    d3drm_device1_GetHeight,
    d3drm_device1_GetWidth,
    d3drm_device1_GetTrianglesDrawn,
    d3drm_device1_GetWireframeOptions,
    d3drm_device1_GetQuality,
    d3drm_device1_GetColorModel,
    d3drm_device1_GetTextureQuality,
    d3drm_device1_GetDirect3DDevice,
};

static HRESULT WINAPI d3drm_device_win_QueryInterface(IDirect3DRMWinDevice *iface, REFIID riid, void **out)
{
    return d3drm_device3_QueryInterface(&impl_from_IDirect3DRMWinDevice(iface)->IDirect3DRMDevice3_iface, riid, out);
}

static ULONG WINAPI d3drm_device_win_AddRef(IDirect3DRMWinDevice *iface)
{
    return d3drm_device3_AddRef(&impl_from_IDirect3DRMWinDevice(iface)->IDirect3DRMDevice3_iface);
}

static ULONG WINAPI d3drm_device_win_Release(IDirect3DRMWinDevice *iface)
{
    return d3drm_device3_Release(&impl_from_IDirect3DRMWinDevice(iface)->IDirect3DRMDevice3_iface);
}

RM_OBJECT_METHODS(d3drm_device_win, IDirect3DRMWinDevice)

static HRESULT WINAPI d3drm_device_win_HandlePaint(IDirect3DRMWinDevice *iface, HDC dc)
{
    struct d3drm_device *device = impl_from_IDirect3DRMWinDevice(iface);

    return d3drm_device_update(device);
}

static HRESULT WINAPI d3drm_device_win_HandleActivate(IDirect3DRMWinDevice *iface, WORD wparam)
{
    FIXME("iface %p, wparam %#x stub!\n", iface, wparam);

    return D3DRM_OK;
}

static const struct IDirect3DRMWinDeviceVtbl d3drm_device_win_vtbl =
{
    RM_OBJECT_VTBL(d3drm_device_win),
    d3drm_device_win_HandlePaint,
    d3drm_device_win_HandleActivate,
};

struct d3drm_device *unsafe_impl_from_IDirect3DRMDevice3(IDirect3DRMDevice3 *iface)
{
    if (!iface)
        return NULL;
    assert(iface->lpVtbl == &d3drm_device3_vtbl);

    return impl_from_IDirect3DRMDevice3(iface);
}

HRESULT d3drm_device_create(struct d3drm_device **device, IDirect3DRM *d3drm)
{
    static const char classname[] = "Device";
    struct d3drm_device *object;

    TRACE("device %p, d3drm %p.\n", device, d3drm);

    if (!(object = calloc(1, sizeof(*object))))
        return E_OUTOFMEMORY;

    object->IDirect3DRMDevice_iface.lpVtbl = &d3drm_device1_vtbl;
    object->IDirect3DRMDevice2_iface.lpVtbl = &d3drm_device2_vtbl;
    object->IDirect3DRMDevice3_iface.lpVtbl = &d3drm_device3_vtbl;
    object->IDirect3DRMWinDevice_iface.lpVtbl = &d3drm_device_win_vtbl;
    object->d3drm = d3drm;
    object->buffers = 1;
    object->quality = D3DRMRENDER_FLAT;
    object->texture_quality = D3DRMTEXTURE_NEAREST;
    d3drm_object_init(&object->obj, classname);

    *device = object;

    return D3DRM_OK;
}
