/* DDRAW.DLL for win98rw: palettes (IDirectDrawPalette). A palette set on
 * the visible 8 bpp primary is the DAC: SetEntries reaches the hardware at
 * once, which is what palette animation needs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

static const void *const pal_vt[7];
static DWORD serial;                    /* also distinguishes reused allocations */

struct palette *pal_from(IDirectDrawPalette *p)
{
    if (!p || p->lpVtbl != (void *)pal_vt)
        return NULL;
    return CONTAINING_RECORD(p, struct palette, iface);
}

static struct palette *P(void *This) { return CONTAINING_RECORD(This, struct palette, iface); }

static int pal_size(DWORD caps)
{
    switch (caps & DD_PAL_SIZES) {
    case DDPCAPS_1BIT: return 2;
    case DDPCAPS_2BIT: return 4;
    case DDPCAPS_4BIT: return 16;
    case DDPCAPS_8BIT: return 256;
    }
    return 0;
}

/* With no ALLOW256, indices 0 and 255 stay black and white. */
static int reserved(const struct palette *p)
{
    return p->n == 256 && !(p->caps & DDPCAPS_ALLOW256);
}

static void to_dac(struct palette *p, int first, int n, const DDGAMMARAMP *ramp)
{
    if (!ramp) {
        hel_set_palette(first, n, &p->e[first]);
        return;
    }
    PALETTEENTRY e[256];
    for (int i = 0; i < n; i++) {
        e[i] = p->e[first + i];
        e[i].peRed = (BYTE)(ramp->red[e[i].peRed] >> 8);
        e[i].peGreen = (BYTE)(ramp->green[e[i].peGreen] >> 8);
        e[i].peBlue = (BYTE)(ramp->blue[e[i].peBlue] >> 8);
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
    if (!p->attached || disp.bpp != 8 || (p->caps & DDPCAPS_8BITENTRIES))
        return NULL;
    struct surface *s = surf_primary();
    return s && s->pal == p ? s : NULL;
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
    if (!n)
        return DD_OK;
    int keep = reserved(p);
    DWORD first = base + n, end = base;
    for (DWORD i = base; i < base + n; i++) {
        if (keep && (i == 0 || i == 255))
            continue;
        PALETTEENTRY *old = &p->e[i], e = *old;
        if (p->caps & DDPCAPS_8BITENTRIES)
            e.peRed = ((const BYTE *)in)[i - base];
        else
            e = in[i - base];
        if (e.peRed == old->peRed && e.peGreen == old->peGreen && e.peBlue == old->peBlue && e.peFlags == old->peFlags)
            continue;
        *old = e;
        if (i < first)
            first = i;
        end = i + 1;
    }
    if (first < end) {
        p->global.dwContentsStamp = p->generation = ++serial;
        dd_changes++;
    }
    /* GDI may have realized other colours on the shared desktop. In
     * exclusive mode just animate the span that actually changed. */
    if (!disp_owned || first < end) {
        struct surface *s = screen_of(p);
        if (s)
            to_dac(p, disp_owned ? (int)first : (int)base, disp_owned ? (int)(end - first) : (int)n,
                   s->has_ramp ? &s->ramp : NULL);
    }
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
    if (!n || !e)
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
    if (reserved(p)) {
        memset(&p->e[0], 0, sizeof p->e[0]);
        p->e[255].peRed = p->e[255].peGreen = p->e[255].peBlue = 255;
        p->e[255].peFlags = 0;
    }
    p->driver.lpLcl = &p->local;
    p->local.lpGbl = &p->global;
    p->global.lpColorTable = p->e;
    p->global.dwProcessId = GetCurrentProcessId();
    p->global.dwFlags = n == 256 ? DDRAWIPAL_256 : n == 16 ? DDRAWIPAL_16 : n == 4 ? DDRAWIPAL_4 : DDRAWIPAL_2;
    p->global.dwFlags |= (flags & DDPCAPS_8BITENTRIES) ? DDRAWIPAL_STORED_8INDEX : DDRAWIPAL_STORED_24;
    if (flags & DDPCAPS_ALLOW256)
        p->global.dwFlags |= DDRAWIPAL_ALLOW256;
    if (flags & DDPCAPS_ALPHA)
        p->global.dwFlags |= DDRAWIPAL_ALPHA;
    p->global.dwContentsStamp = p->generation = ++serial;
    if (ver == DD4 || ver == DD7) {
        p->dd_iface = dd_iface(dd, ver);
        IUnknown_AddRef(p->dd_iface);
    }
    TRACE("palette %p, caps %x\n", p, p->caps);
    *out = &p->iface;
    return DD_OK;
}
