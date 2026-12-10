/* DDRAW.DLL for win98rw: palettes (IDirectDrawPalette). A palette set on
 * the visible 8 bpp primary is the DAC: SetEntries reaches the hardware at
 * once, which is what palette animation needs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

static const void *const pal_vt[7];

struct palette *pal_from(IDirectDrawPalette *p)
{
    if (!p || p->lpVtbl != (void *)pal_vt)
        return NULL;
    return CONTAINING_RECORD(p, struct palette, iface);
}

static struct palette *P(void *This) { return CONTAINING_RECORD(This, struct palette, iface); }

static int pal_size(DWORD caps)
{
    switch (caps & (DDPCAPS_1BIT | DDPCAPS_2BIT | DDPCAPS_4BIT | DDPCAPS_8BIT)) {
    case DDPCAPS_1BIT: return 2;
    case DDPCAPS_2BIT: return 4;
    case DDPCAPS_4BIT: return 16;
    case DDPCAPS_8BIT: return 256;
    }
    return 0;
}

/* without DDPCAPS_ALLOW256, entry 0 stays black and 255 white (the
 * system's colours) */
static void reserve(struct palette *p)
{
    if (p->n != 256 || (p->caps & DDPCAPS_ALLOW256))
        return;
    memset(&p->e[0], 0, sizeof p->e[0]);
    p->e[255].peRed = p->e[255].peGreen = p->e[255].peBlue = 255;
    p->e[255].peFlags = 0;
}

static void to_dac(struct palette *p, int first, int n, const DDGAMMARAMP *ramp)
{
    PALETTEENTRY e[256];
    for (int i = 0; i < n; i++) {
        e[i] = p->e[first + i];
        if (ramp) {
            e[i].peRed = (BYTE)(ramp->red[e[i].peRed] >> 8);
            e[i].peGreen = (BYTE)(ramp->green[e[i].peGreen] >> 8);
            e[i].peBlue = (BYTE)(ramp->blue[e[i].peBlue] >> 8);
        }
    }
    hel_set_palette(first, n, e);
}

void pal_to_dac(struct palette *p, const DDGAMMARAMP *ramp)
{
    if (p->n == 256 && !(p->caps & DDPCAPS_8BITENTRIES))
        to_dac(p, 0, 256, ramp);
}

static struct surface *screen_of(struct palette *p)
{
    struct surface *s = surf_primary();
    return s && s->pal == p && disp.bpp == 8 ? s : NULL;
}

static HRESULT WINAPI p_QueryInterface(void *This, REFIID riid, void **out)
{
    DD_LOCK();
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IDirectDrawPalette))
        return E_NOINTERFACE;
    P(This)->ref++;
    *out = This;
    return S_OK;
}

static ULONG WINAPI p_AddRef(void *This)
{
    DD_LOCK();
    return (ULONG)++P(This)->ref;
}

static void pal_free(struct palette *p)
{
    TRACE("palette %p goes\n", p);
    IUnknown *ddi = p->dd_iface;
    p->iface.lpVtbl = NULL;
    HeapFree(GetProcessHeap(), 0, p);
    if (ddi)
        IUnknown_Release(ddi);
}

/* A palette set on a surface holds a reference (SetPalette adds one), and
 * the surface gives it back when it lets go of the palette. Some programs
 * release a palette once more than they own while it is still set
 * (Dungeon Keeper: CreatePalette, SetPalette on the primary, two Releases,
 * then the primary's Release). On Windows 98 that goes unnoticed; here
 * such a palette stays as long as a surface has it, with no references
 * left, and goes with the last surface. */
static ULONG WINAPI p_Release(void *This)
{
    DD_LOCK();
    struct palette *p = P(This);
    if (p->ref <= 0)
        return 0;
    ULONG r = (ULONG)--p->ref;
    TRACE("palette %p Release -> %u\n", p, r);
    if (!r && !p->attached)
        pal_free(p);
    return r;
}

void pal_attach(struct palette *p)
{
    p->ref++;
    p->attached++;
}

void pal_detach(struct palette *p)
{
    p->attached--;
    if (p->ref > 0)
        p->ref--;
    if (!p->ref && !p->attached)
        pal_free(p);
}

static HRESULT WINAPI p_GetCaps(void *This, DWORD *caps)
{
    DD_LOCK();
    if (!caps)
        return DDERR_INVALIDPARAMS;
    *caps = P(This)->caps;
    return DD_OK;
}

static HRESULT WINAPI p_GetEntries(void *This, DWORD flags, DWORD base, DWORD n, PALETTEENTRY *out)
{
    DD_LOCK();
    struct palette *p = P(This);
    if (flags || !out || base + n > (DWORD)p->n || base + n < base)
        return DDERR_INVALIDPARAMS;
    if (p->caps & DDPCAPS_8BITENTRIES) {
        for (DWORD i = 0; i < n; i++)
            ((BYTE *)out)[i] = p->e[base + i].peRed;
    } else
        memcpy(out, &p->e[base], n * sizeof *out);
    return DD_OK;
}

static HRESULT WINAPI p_SetEntries(void *This, DWORD flags, DWORD base, DWORD n, PALETTEENTRY *in)
{
    DD_LOCK();
    struct palette *p = P(This);
    if (flags || !in || base + n > (DWORD)p->n || base + n < base)
        return DDERR_INVALIDPARAMS;
    if (p->caps & DDPCAPS_8BITENTRIES) {
        for (DWORD i = 0; i < n; i++)
            p->e[base + i].peRed = ((BYTE *)in)[i];
    } else
        memcpy(&p->e[base], in, n * sizeof *in);
    reserve(p);
    pal_gen++;
    struct surface *s = screen_of(p);
    if (s && n && !(p->caps & DDPCAPS_8BITENTRIES))
        to_dac(p, (int)base, (int)n, s->has_ramp ? &s->ramp : NULL);
    return DD_OK;
}

static HRESULT WINAPI p_Initialize(void *This, IDirectDraw *dd, DWORD flags, PALETTEENTRY *e)
{
    DD_LOCK();
    return DDERR_ALREADYINITIALIZED;
}

static const void *const pal_vt[7] = { p_QueryInterface, p_AddRef, p_Release, p_GetCaps, p_GetEntries,
                                       p_Initialize, p_SetEntries };

HRESULT pal_create(struct ddraw *dd, int ver, DWORD flags, const PALETTEENTRY *e, IDirectDrawPalette **out)
{
    int n = pal_size(flags);
    DWORD bits = flags & (DDPCAPS_1BIT | DDPCAPS_2BIT | DDPCAPS_4BIT | DDPCAPS_8BIT);
    if (!n || (bits & (bits - 1)) || !e)
        return DDERR_INVALIDPARAMS;
    if ((flags & DDPCAPS_8BITENTRIES) && n == 256)
        return DDERR_INVALIDPARAMS;
    struct palette *p = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *p);
    if (!p)
        return DDERR_OUTOFMEMORY;
    p->iface.lpVtbl = (void *)pal_vt;
    p->ref = 1;
    p->dd = dd;
    p->caps = flags & ~DDPCAPS_INITIALIZE;
    p->n = n;
    if (flags & DDPCAPS_8BITENTRIES)
        for (int i = 0; i < n; i++)
            p->e[i].peRed = ((const BYTE *)e)[i];
    else
        memcpy(p->e, e, (unsigned)n * sizeof *e);
    reserve(p);
    if (ver == DD4 || ver == DD7) {
        p->dd_iface = dd_iface(dd, ver);
        IUnknown_AddRef(p->dd_iface);
    }
    TRACE("palette %p, caps %x\n", p, p->caps);
    *out = &p->iface;
    return DD_OK;
}
