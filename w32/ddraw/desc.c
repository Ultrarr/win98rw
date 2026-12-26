/* DDRAW.DLL for win98rw: a surface's description for the program. Inside it is
 * always a DDSURFACEDESC2; up to interface version 3 programs know the shorter
 * DDSURFACEDESC.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* every Lock fills one: full optimisation */
#pragma GCC optimize("O2")
#include "surf.h"

static void desc_from1(DDSURFACEDESC2 *d, const DDSURFACEDESC *s)
{
    memset(d, 0, sizeof *d);
    memcpy(d, s, offsetof(DDSURFACEDESC, ddsCaps));
    d->dwSize = sizeof *d;
    d->ddsCaps.dwCaps = s->ddsCaps.dwCaps;
    if ((s->dwFlags & DDSD_ZBUFFERBITDEPTH) && !(s->dwFlags & DDSD_PIXELFORMAT)) {
        memset(&d->ddpfPixelFormat, 0, sizeof d->ddpfPixelFormat);
        d->ddpfPixelFormat.dwSize = sizeof d->ddpfPixelFormat;
        d->ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
        d->ddpfPixelFormat.dwZBufferBitDepth = s->dwZBufferBitDepth;
        d->dwFlags |= DDSD_PIXELFORMAT;
    }
    /* The old descriptor can give just a depth, even when expressed
     * through DDPF_ZBUFFER. DDSURFACEDESC2 requires the mask. */
    DDPIXELFORMAT *pf = &d->ddpfPixelFormat;
    if ((d->dwFlags & DDSD_PIXELFORMAT) && (pf->dwFlags & DDPF_ZBUFFER) && !pf->dwZBitMask) {
        DWORD bits = pf->dwZBufferBitDepth;
        pf->dwZBitMask = bits >= 32 ? 0xFFFFFFFF : (1u << bits) - 1;
    }
}

static void desc_to1(DDSURFACEDESC *d, const DDSURFACEDESC2 *s)
{
    /* The old descriptor ends after the first caps word of the new one. */
    _Static_assert(offsetof(DDSURFACEDESC2, ddsCaps) + sizeof(DWORD) == sizeof *d &&
                   offsetof(DDSURFACEDESC, ddsCaps) == offsetof(DDSURFACEDESC2, ddsCaps),
                   "DirectDraw descriptor prefix");
    memcpy(d, s, sizeof *d);
    d->dwSize = sizeof *d;
    if ((s->ddsCaps.dwCaps & DDSCAPS_ZBUFFER) && (s->ddpfPixelFormat.dwFlags & DDPF_ZBUFFER)) {
        d->dwFlags = (d->dwFlags & ~DDSD_PIXELFORMAT) | DDSD_ZBUFFERBITDEPTH;
        d->dwZBufferBitDepth = s->ddpfPixelFormat.dwZBufferBitDepth;
    }
}

int desc_ok(int two, const void *desc)
{
    return desc && *(const DWORD *)desc == (two ? sizeof(DDSURFACEDESC2) : sizeof(DDSURFACEDESC));
}

void desc_get(DDSURFACEDESC2 *d, int two, const void *desc)
{
    if (two)
        *d = *(const DDSURFACEDESC2 *)desc;
    else
        desc_from1(d, desc);
}

void desc_put(int two, void *desc, const DDSURFACEDESC2 *d)
{
    if (two)
        *(DDSURFACEDESC2 *)desc = *d;
    else
        desc_to1(desc, d);
}

void public_desc(const struct surface *s, int slot, void *desc)
{
    desc_put(slot_desc2(slot), desc, &s->desc);
    if (s->fourcc_tex)              /* the format's place is common to both descriptors */
        ((DDSURFACEDESC *)desc)->ddpfPixelFormat.dwYUVBitCount = s->fourcc_bits;
}

/* Fill the caller's descriptor directly. Win98 SE never reports
 * DDSD_LPSURFACE: GetSurfaceDesc gives lpSurface NULL and Lock gives the
 * address without the flag, for primary, system memory and caller's
 * memory surfaces alike, even when SetSurfaceDesc or CreateSurface was
 * given DDSD_LPSURFACE (LOCKPROBE, docs/directx/ddraw.md). */
void describe(const struct surface *s, int slot, void *desc, const DDHAL_LOCKDATA *lock)
{
    DDSURFACEDESC *out = desc;          /* the fields up to the caps are common to both */
    public_desc(s, slot, desc);
    out->dwFlags &= ~DDSD_LPSURFACE;
    out->lpSurface = lock ? lock->lpSurfData : NULL;
}

HRESULT WINAPI s_GetSurfaceDesc(void *This, void *desc)
{
    S_METHOD();
    if (!desc_ok(slot_desc2(slot), desc))
        return DDERR_INVALIDPARAMS;
    describe(s, slot, desc, NULL);
    return DD_OK;
}
