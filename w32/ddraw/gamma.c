/* DDRAW.DLL for win98rw: IDirectDrawGammaControl.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "surf.h"

static struct surface *gamma_owner;         /* its ramp is on the screen instead of desktop_ramp */
static DDGAMMARAMP desktop_ramp;

static struct surface *of_gamma(void *This) { return CONTAINING_RECORD(This, struct surface, gamma); }

static HRESULT WINAPI g_QueryInterface(void *This, REFIID riid, void **out)
{
    DD_LOCK();
    return s_QueryInterface(&of_gamma(This)->i7, riid, out);
}
static ULONG WINAPI g_AddRef(void *This)
{
    DD_LOCK();
    return (ULONG)++of_gamma(This)->gamma_ref;
}
static ULONG WINAPI g_Release(void *This)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    return release_any(s, &s->gamma_ref);
}

/* Keep the application's full request on the primary. The driver
 * may discard the low bits when programming the screen. */
static BOOL gamma_apply(struct surface *s, DDGAMMARAMP *r)
{
    if (!s->dd->hwnd)
        return FALSE;
    if (!gamma_owner && !dd_screen_gamma(FALSE, &desktop_ramp))
        return FALSE;
    if (!dd_screen_gamma(TRUE, r))
        return FALSE;
    gamma_owner = s;
    return TRUE;
}

void gamma_suspend(struct ddraw *dd)
{
    if (gamma_owner && gamma_owner->dd == dd) {
        gamma_owner = NULL;
        dd_screen_gamma(TRUE, &desktop_ramp);
    }
}

/* the surface goes */
void gamma_forget(struct surface *s)
{
    if (gamma_owner == s)
        gamma_suspend(s->dd);
}

/* A mode change ends the override without writing either ramp. The
 * driver keeps its own state and the next SetGammaRamp saves whatever
 * is on the new screen then. Restore preserves the primary's copy. */
void gamma_mode_changed(void)
{
    gamma_owner = NULL;
}

/* The game gets its colours back on activation before it calls Restore. */
void gamma_resume(struct ddraw *dd)
{
    if (excl_owner != dd || dd->away || gamma_owner || !driver_desktop)
        return;
    for (struct surface *s = dd->surfaces; s; s = s->next)
        if (s->is_primary && s->has_ramp && fits_screen(s)) {
            gamma_apply(s, &s->ramp);
            return;
        }
}

/* QueryInterface succeeds even where the methods fail. A mode without
 * driver support takes precedence over a lost primary on Windows 98.
 * The built-in desktop applies a ramp only through the 8-bit palette;
 * at higher depths it fails like a driver without gamma support. */
static HRESULT gamma_status(struct surface *s)
{
    if (!s->is_primary || (driver_desktop ? !dd_screen_gamma(FALSE, NULL) : disp.bpp > 8))
        return DDERR_INVALIDPARAMS;
    return surf_is_lost(s) ? DDERR_SURFACELOST : DD_OK;
}

static HRESULT WINAPI g_GetGammaRamp(void *This, DWORD flags, DDGAMMARAMP *r)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    if (!r)
        return DDERR_INVALIDPARAMS;
    HRESULT hr = gamma_status(s);
    if (FAILED(hr))
        return hr;
    if (s->has_ramp)
        *r = s->ramp;
    else if (driver_desktop)
        return dd_screen_gamma(FALSE, r) ? DD_OK : DDERR_INVALIDPARAMS;
    else
        for (int i = 0; i < 256; i++)
            r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 0x101);
    return DD_OK;
}

static HRESULT WINAPI g_SetGammaRamp(void *This, DWORD flags, DDGAMMARAMP *r)
{
    DD_LOCK();
    struct surface *s = of_gamma(This);
    HRESULT hr = gamma_status(s);
    if (FAILED(hr))
        return hr;
    if (r) {
        if (driver_desktop && s->dd == excl_owner && !s->dd->away && !gamma_apply(s, r))
            return DDERR_INVALIDPARAMS;
        s->ramp = *r;
        s->has_ramp = 1;
    } else {
        if (gamma_owner == s)
            gamma_suspend(s->dd);
        s->has_ramp = 0;
    }
    if (!driver_desktop && s->pal && on_screen(s))
        pal_to_dac(s->pal, s->has_ramp ? &s->ramp : NULL);
    return DD_OK;
}

const void *const gamma_vt[5] = { g_QueryInterface, g_AddRef, g_Release, g_GetGammaRamp, g_SetGammaRamp };
