/* DDRAW.DLL for win98rw: the DirectDraw object, IDirectDraw, 2, 4 and 7.
 *
 * One object carries the four interfaces, each with its own reference
 * count; the object goes when all four reach zero (the rules Wine's ddraw
 * tests check on Windows). One function implements each method for every
 * version; it learns the version from the vtable the call came through.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"
#include "../lib/ahead.h"

struct ddraw *excl_owner;

/* The global object's dwFlags as on Windows 98 SE. A display driver reads
 * them: BASE for the Rage Pro moves Direct3D's pixel centres by half a
 * pixel outside full screen. */
#define GBL_EMULATION 0x00004000        /* the HEL is up */
#define GBL_GDIDRV    0x00800000        /* the driver is GDI's too */
#define GBL_DESKTOP   0x01000000        /* and shows the desktop */
void dd_tell_driver(void)
{
    dd_gbl.dwFlags = DDRAWI_DISPLAYDRV | GBL_EMULATION | GBL_GDIDRV | GBL_DESKTOP |
                     (excl_owner && !excl_owner->away ? DDRAWI_FULLSCREEN : 0);
}
struct ddraw *all_dd;
DWORD dd_creation;
static unsigned initialized_objects;

static const void *dd_vt[DD_NIF];

struct ddraw *dd_from(void *iface, int *ver)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    struct ddraw *dd = NULL;
    int v = -1;
    if (vt == dd_vt[DD1]) { dd = CONTAINING_RECORD(iface, struct ddraw, i1); v = DD1; }
    else if (vt == dd_vt[DD2]) { dd = CONTAINING_RECORD(iface, struct ddraw, i2); v = DD2; }
    else if (vt == dd_vt[DD4]) { dd = CONTAINING_RECORD(iface, struct ddraw, i4); v = DD4; }
    else if (vt == dd_vt[DD7]) { dd = CONTAINING_RECORD(iface, struct ddraw, i7); v = DD7; }
    if (ver)
        *ver = v;
    return dd;
}

void *dd_iface(struct ddraw *dd, int ver)
{
    switch (ver) {
    case DD1: return &dd->i1;
    case DD2: return &dd->i2;
    case DD4: return &dd->i4;
    default: return &dd->i7;
    }
}

static int ddver_number(int slot) { static const int n[] = { 1, 2, 4, 7 }; return n[slot]; }

void dd_fill_format(DDPIXELFORMAT *pf, int bpp, DWORD r, DWORD g, DWORD b)
{
    memset(pf, 0, sizeof *pf);
    pf->dwSize = sizeof *pf;
    pf->dwFlags = DDPF_RGB;
    pf->dwRGBBitCount = (DWORD)bpp;
    if (bpp <= 8) {
        pf->dwFlags |= bpp == 8 ? DDPF_PALETTEINDEXED8 : bpp == 4 ? DDPF_PALETTEINDEXED4 :
                       bpp == 2 ? DDPF_PALETTEINDEXED2 : DDPF_PALETTEINDEXED1;
        return;
    }
    if (!r) {
        if (bpp == 16) { r = 0xF800; g = 0x7E0; b = 0x1F; }
        else { r = 0xFF0000; g = 0xFF00; b = 0xFF; }
    }
    pf->dwRBitMask = r; pf->dwGBitMask = g; pf->dwBBitMask = b;
}

static int surf_slot(int ver) { return surf_slot_of_ddver(ddver_number(ver)); }

/* The start of a method that needs an initialized object: takes the lock
 * and gives dd and ver, the interface slot the call came through. */
#define DD_METHOD()                                     \
    DD_LOCK();                                          \
    int ver __attribute__((unused)) = DD1;              \
    struct ddraw *dd = dd_from(This, &ver);             \
    if (!dd->initialized)                               \
        return DDERR_NOTINITIALIZED

/* ------------------------------------------------------------ IUnknown */

static HRESULT WINAPI dd_QueryInterface(void *This, REFIID riid, void **out)
{
    DD_LOCK();
    int ver = DD1;
    struct ddraw *dd = dd_from(This, &ver);
    if (!out)
        return E_POINTER;
    *out = NULL;
    int want = -1;
    if (IsEqualGUID(riid, &IID_IUnknown)) want = ver;
    else if (IsEqualGUID(riid, &IID_IDirectDraw)) want = DD1;
    else if (IsEqualGUID(riid, &IID_IDirectDraw2)) want = DD2;
    else if (IsEqualGUID(riid, &IID_IDirectDraw4)) want = DD4;
    else if (IsEqualGUID(riid, &IID_IDirectDraw7)) want = DD7;
    else if (d3d_iid(riid) == 1) {
        const struct w98rw_d3dhooks *h = d3d_hooks();
        if (h)
            return h->ddraw_qi(This, ddver_number(ver), &dd->d3d, riid, out);
    }
    if (want < 0) {
        TRACE("QueryInterface for an interface we do not have\n");
        return E_NOINTERFACE;
    }
    dd->ref[want]++;
    *out = dd_iface(dd, want);
    return S_OK;
}

static ULONG WINAPI dd_AddRef(void *This)
{
    DD_LOCK();
    int ver = DD1;
    struct ddraw *dd = dd_from(This, &ver);
    return (ULONG)++dd->ref[ver];
}

/* ------------------------------------------------- losing the focus */

/* The window of an exclusive mode object: its procedure is replaced by
 * dd_wndproc, which sees WM_ACTIVATEAPP. When the program is deactivated
 * (Alt+Tab, another program's window activated) the desktop's mode comes
 * back, every surface is lost and the window is minimized; when it is
 * activated again its mode is set again before the program's own
 * procedure hears of it, so that it can Restore its surfaces there, as
 * the DirectX documentation describes. */
/* Exclusive mode sets SPI_SETSCREENSAVERRUNNING, which keeps Alt+Tab and
 * Ctrl+Esc from the user. Their release reaches dd_wndproc, which then has
 * USER32 do what was asked. A program that eats Tab in a keyboard hook, as
 * Need for Speed II SE does, cannot be left (Windows 98 SE, SCRPROBE /D). */
static void hold_keys(int on)
{
    SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, on, NULL, 0);
}

static void switch_key(int vk)
{
    static void (WINAPI *go)(int);
    if (!go)
        go = user32_entry("W98RW_UserSwitchKey");
    if (go)
        go(vk);
}

#define MAX_HOOKS 8
static struct hook { HWND h; WNDPROC old; struct ddraw *dd; } hooks[MAX_HOOKS];

/* the hook on h, or with NULL a free one */
static struct hook *hook_of(HWND h)
{
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].h == h)
            return &hooks[i];
    return NULL;
}

static LRESULT CALLBACK dd_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct hook *k = hook_of(h);
    if (!k)
        return DefWindowProcA(h, m, wp, lp);
    WNDPROC old = k->old;
    struct ddraw *dd = k->dd;
    if (m == WM_ACTIVATEAPP && dd) {
        EnterCriticalSection(&dd_cs);
        int minimize = 0, separate = (dd->coop & DDSCL_SETDEVICEWINDOW) != 0;
        if (!wp && excl_owner == dd && !dd->away) {
            TRACE("deactivated: the desktop comes back\n");
            dd->away_mode = dd->set_mode && disp_owned ? dd_gbl.dwModeIndex : HEL_MODE_DESKTOP;
            dd->away = 1;
            dd_tell_driver();
            hold_keys(0);           /* another window came up by itself; SE keeps them from it too */
            surf_lose_vram(dd);
            minimize = !(dd->coop & DDSCL_NOWINDOWCHANGES);     /* in the desktop's own mode too (FSPROBE) */
            if (dd->away_mode != HEL_MODE_DESKTOP) {
                dd_restore_mode(dd);
            } else {
                gamma_suspend(dd);
                hel_gdi_dac();      /* the desktop shows in its own colours */
            }
        } else if (wp && dd->away && dd->displaced && separate) {
            /* The presentation window gets the activation. The SE hook
             * still reports deactivation to the displaced focus window
             * until Reset releases it. */
            wp = FALSE;
        } else if (wp && dd->away) {
            int shown = 1;
            dd->away = 0;
            dd_tell_driver();
            if (excl_owner == dd && dd->away_mode != HEL_MODE_DESKTOP) {
                TRACE("activated again: mode %u\n", (unsigned)dd->away_mode);
                DDHAL_SETMODEDATA sm = { &dd_gbl, dd->away_mode, DD_OK, NULL, TRUE, FALSE };
                ddrv->cb.SetMode(&sm);
                shown = SUCCEEDED(sm.ddRVal);
                if (shown)
                    dd->set_mode = 1;
            }
            if (excl_owner == dd) {
                hold_keys(1);
                if (shown && !dd->displaced && !(dd->coop & DDSCL_NOWINDOWCHANGES)) {
                    if (IsIconic(h))
                        ShowWindow(h, SW_RESTORE);
                    SetWindowPos(dd->hwnd, HWND_TOPMOST, 0, 0, disp.w, disp.h,
                                 SWP_NOACTIVATE | (dd->own_window ? SWP_SHOWWINDOW : 0));
                }
            }
            gamma_resume(dd);
        }
        LeaveCriticalSection(&dd_cs);
        LRESULT r = CallWindowProcA(old, h, m, wp, lp);
        if (minimize && dd->own_window && IsWindow(dd->hwnd))
            ShowWindow(dd->hwnd, SW_HIDE);
        if (minimize && IsWindow(h)) {
            int top = separate && (GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_TOPMOST);
            if (!separate)
                SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ShowWindow(h, SW_SHOWMINNOACTIVE);
            if (top && IsWindow(h) && !(GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
                SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return r;
    }
    if ((m == WM_KEYUP || m == WM_SYSKEYUP) && (wp == VK_TAB || wp == VK_ESCAPE) && dd && excl_owner == dd) {
        LRESULT r = CallWindowProcA(old, h, m, wp, lp);
        switch_key((int)wp);
        return r;
    }
    if (m == WM_NCDESTROY) {            /* the window goes: so does the hook */
        k->h = NULL;
        if (dd) {
            DD_LOCK();
            if (excl_owner == dd)
                hold_keys(0);
            gamma_suspend(dd);
            dd->hwnd = dd->focus = NULL;
            dd->own_window = 0;         /* it goes with its owner */
        }
    }
    return CallWindowProcA(old, h, m, wp, lp);
}

static int dd_hook(struct ddraw *dd, HWND h)
{
    /* only our own windows: a hook on another process's window (the
     * desktop's, say) would call into this DLL after the process ends */
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(h, &pid) || pid != GetCurrentProcessId())
        return 0;
    struct hook *k = hook_of(h);
    /* A subclass above ours can consume WM_NCDESTROY. The same handle
     * can later identify a fresh window with its original procedure. */
    if (k && !k->dd && (WNDPROC)GetWindowLongA(h, GWL_WNDPROC) == k->old)
        SetWindowLongA(h, GWL_WNDPROC, (LONG)dd_wndproc);
    if (!k) {
        k = hook_of(NULL);
        if (!k || !(k->old = (WNDPROC)GetWindowLongA(h, GWL_WNDPROC)))
            return 0;
        k->h = h;
        k->dd = dd;
        SetWindowLongA(h, GWL_WNDPROC, (LONG)dd_wndproc);
    }
    k->dd = dd;
    return 1;
}

/* the object leaves exclusive mode or goes; a program that put its own
 * procedure over ours keeps the hook, which then only passes messages on */
void dd_unhook(struct ddraw *dd)
{
    dd->away = 0;
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (hooks[i].dd != dd || !hooks[i].h)
            continue;
        hooks[i].dd = NULL;
        if ((WNDPROC)GetWindowLongA(hooks[i].h, GWL_WNDPROC) == dd_wndproc) {
            SetWindowLongA(hooks[i].h, GWL_WNDPROC, (LONG)hooks[i].old);
            hooks[i].h = NULL;
        }
    }
}

/* the process ends: its windows get their own procedures back */
void dd_unhook_all(void)
{
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].h) {
            if ((WNDPROC)GetWindowLongA(hooks[i].h, GWL_WNDPROC) == dd_wndproc)
                SetWindowLongA(hooks[i].h, GWL_WNDPROC, (LONG)hooks[i].old);
            hooks[i].h = NULL;
            hooks[i].dd = NULL;
        }
}

/* DDSCL_CREATEDEVICEWINDOW: the full screen window that DirectDraw makes.
 * The focus window owns it and keeps the focus and the messages of the
 * keyboard (Windows 98 SE, tools/coopwin). */
#define OWN_CLASS "DirectDrawDeviceWnd"

static HWND own_window(HWND focus)
{
    HINSTANCE inst = GetModuleHandleA("DDRAW.DLL");
    WNDCLASSA wc = { .style = CS_DBLCLKS, .lpfnWndProc = DefWindowProcA, .hInstance = inst,
                     .hbrBackground = GetStockObject(BLACK_BRUSH), .lpszClassName = OWN_CLASS };
    RegisterClassA(&wc);                /* it may be there already */
    HWND h = CreateWindowExA(WS_EX_TOPMOST, OWN_CLASS, OWN_CLASS, WS_POPUP | WS_VISIBLE, 0, 0, disp.w, disp.h, focus,
                             NULL, inst, NULL);
    if (h)
        SetForegroundWindow(focus);
    return h;
}

static void own_window_goes(struct ddraw *dd)
{
    if (!dd->own_window)
        return;
    HWND h = dd->hwnd;
    dd->own_window = 0;
    dd->hwnd = NULL;
    if (IsWindow(h) && !dd_detaching)
        DestroyWindow(h);
}

static void dd_destroy(struct ddraw *dd)
{
    TRACE("DirectDraw object %p goes\n", dd);
    dd_unhook(dd);
    if (excl_owner == dd) {
        fc_end();
        excl_owner = NULL;
        dd_tell_driver();
        if (!dd_detaching)              /* USER32 does it when the process ends */
            hold_keys(0);
    }
    if (dd->d3d && d3d_hooks())
        d3d_hooks()->ddraw_gone(dd->d3d);
    dd_restore_mode(dd);
    own_window_goes(dd);
    while (dd->surfaces) {
        struct surface *s = dd->surfaces;
        dd->surfaces = s->next;
        surf_kill(s);
    }
    for (struct ddraw **p = &all_dd; *p; p = &(*p)->next)
        if (*p == dd) {
            *p = dd->next;
            break;
        }
    if (dd->initialized && !--initialized_objects)
        dd_creation = 0;
    HeapFree(GetProcessHeap(), 0, dd);
}

static ULONG WINAPI dd_Release(void *This)
{
    DD_LOCK();
    int ver = DD1;
    struct ddraw *dd = dd_from(This, &ver);
    if (dd->ref[ver] <= 0)
        return 0;
    ULONG r = (ULONG)--dd->ref[ver];
    if (!dd->ref[DD1] && !dd->ref[DD2] && !dd->ref[DD4] && !dd->ref[DD7])
        dd_destroy(dd);
    return r;
}

/* ------------------------------------------------------------- objects */

static HRESULT WINAPI dd_Compact(void *This)
{
    DD_METHOD();
    return DD_OK;
}

static HRESULT WINAPI dd_CreateClipper(void *This, DWORD flags, IDirectDrawClipper **out, IUnknown *outer)
{
    DD_METHOD();
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return clip_create(flags, out, 1);
}

static HRESULT WINAPI dd_CreatePalette(void *This, DWORD flags, PALETTEENTRY *e, IDirectDrawPalette **out, IUnknown *outer)
{
    DD_METHOD();
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (!dd->coop)
        return DDERR_NOCOOPERATIVELEVELSET;
    return pal_create(dd, ver, flags, e, out);
}

static HRESULT create_surface(void *This, void *desc, void **out, IUnknown *outer, int texture8)
{
    /* it may get system memory: at most about so much */
    const DWORD *size = desc;           /* dwSize, dwFlags, dwHeight, dwWidth in every version */
    if (desc && !IsBadReadPtr(desc, 16) && (size[1] & DDSD_HEIGHT) && (size[1] & DDSD_WIDTH) && size[2] <= 4096 && size[3] <= 4096)
        room_ahead(DLL_WAITS(), size[2] * size[3] * 2);
    DD_METHOD();
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (!desc)
        return DDERR_INVALIDPARAMS;
    if (!dd->coop)
        return DDERR_NOCOOPERATIVELEVELSET;
    if (!desc_ok(ver >= DD4, desc))
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 d2;
    desc_get(&d2, ver >= DD4, desc);
    struct surface *s;
    HRESULT hr = surf_create(dd, ddver_number(ver), &d2, &s, texture8);
    if (FAILED(hr)) {
        TRACE("CreateSurface %ux%u flags %x caps %x/%x back buffers %u pixel format %x %u bits: error %x\n",
              d2.dwWidth, d2.dwHeight, d2.dwFlags, d2.ddsCaps.dwCaps, d2.ddsCaps.dwCaps2, d2.dwBackBufferCount,
              d2.ddpfPixelFormat.dwFlags, d2.ddpfPixelFormat.dwRGBBitCount, hr);
        return hr;
    }
    *out = surf_iface(s, surf_slot(ver));
    return DD_OK;
}

static HRESULT WINAPI dd_CreateSurface(void *This, void *desc, void **out, IUnknown *outer)
{
    return create_surface(This, desc, out, outer, 0);
}

/* Private to D3D8. Only its 2D texture mip chains accept arbitrary sides. */
EXPORT HRESULT WINAPI W98RW_DDCreateTexture8(void *This, DDSURFACEDESC2 *desc, void **out)
{
    return create_surface(This, desc, out, NULL, 1);
}

static HRESULT WINAPI dd_DuplicateSurface(void *This, void *src, void **out)
{
    DD_METHOD();
    if (out)
        *out = NULL;
    return DDERR_CANTDUPLICATE;
}

/* ------------------------------------------------------------ modes */

static void mode_desc(DDSURFACEDESC2 *d, const DDHALMODEINFO *m)
{
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
    d->dwFlags = DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
    d->dwWidth = m->dwWidth;
    d->dwHeight = m->dwHeight;
    d->lPitch = m->lPitch;
    d->dwRefreshRate = 0;
    dd_fill_format(&d->ddpfPixelFormat, (int)m->dwBPP, m->dwRBitMask, m->dwGBitMask, m->dwBBitMask);
}

static HRESULT WINAPI dd_EnumDisplayModes(void *This, DWORD flags, void *filter, void *ctx, void *cb)
{
    DD_METHOD();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 f = { 0 };
    if (filter)
        desc_get(&f, ver >= DD4, filter);
    for (int i = 0; i < hel_nmodes(); i++) {
        const DDHALMODEINFO *m = hel_mode(i);
        if ((m->wFlags & DDMODEINFO_MODEX) && !(dd->coop & DDSCL_ALLOWMODEX)) continue;
        /* a size has one 16-bit mode, the one SetDisplayMode sets, even
         * where the BIOS offers both 5-5-5 and 5-6-5 */
        if (m->dwBPP == 16 && hel_find_mode(m->dwWidth, m->dwHeight, 16) != i) continue;
        if ((f.dwFlags & DDSD_WIDTH) && f.dwWidth != m->dwWidth) continue;
        if ((f.dwFlags & DDSD_HEIGHT) && f.dwHeight != m->dwHeight) continue;
        if ((f.dwFlags & DDSD_PIXELFORMAT) && f.ddpfPixelFormat.dwRGBBitCount != m->dwBPP) continue;
        if ((f.dwFlags & DDSD_REFRESHRATE) && f.dwRefreshRate && f.dwRefreshRate != m->wRefreshRate) continue;
        DDSURFACEDESC2 d, given;        /* room for either descriptor */
        mode_desc(&d, m);
        desc_put(ver >= DD4, &given, &d);
        if (((LPDDENUMMODESCALLBACK2)cb)(&given, ctx) == DDENUMRET_CANCEL)
            break;
    }
    return DD_OK;
}

static HRESULT WINAPI dd_GetDisplayMode(void *This, void *out)
{
    DD_METHOD();
    if (!desc_ok(ver >= DD4, out))
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 d;
    mode_desc(&d, &dd_mode);
    desc_put(ver >= DD4, out, &d);
    return DD_OK;
}

static void leave_display(struct ddraw *dd, int restore)
{
    d3d_sync(NULL);
    for (struct surface *s = dd->surfaces; s; s = s->next)
        if (s->is_primary && s->chain)
            surf_gdi_page(s);
    gamma_suspend(dd);
    if (!restore && dd->set_mode)
        return;
    if (!dd->set_mode) {
        if (!excl_owner || excl_owner == dd)
            hel_desktop_palette();
        return;
    }
    dd->set_mode = 0;
    if (!disp_owned)
        return;
    int old_w = disp.w, old_h = disp.h, kept = hel_desktop_kept() && !dd_detaching;
    DDHAL_SETMODEDATA m = { &dd_gbl, HEL_MODE_DESKTOP, DD_OK, NULL, FALSE, FALSE };
    ddrv->cb.SetMode(&m);
    hel_desktop_palette();
    /* the window SetDisplayMode sized to the screen is sized to the
     * desktop again (SE, FSPROBE /B: 800x600 back to 640x480) */
    RECT r;
    if (dd->hwnd && !dd->displaced && !(dd->coop & DDSCL_NOWINDOWCHANGES) && (old_w != disp.w || old_h != disp.h) &&
        GetWindowRect(dd->hwnd, &r) && !r.left && !r.top && r.right == old_w && r.bottom == old_h)
        SetWindowPos(dd->hwnd, NULL, 0, 0, disp.w, disp.h, SWP_NOZORDER | SWP_NOACTIVATE);
    /* the primary stays valid: the program finds its window's background
     * in it as soon as the call returns (SE, SCRPROBE) */
    if (kept && dd->hwnd && GetWindowThreadProcessId(dd->hwnd, NULL) == GetCurrentThreadId())
        RedrawWindow(dd->hwnd, NULL, NULL, RDW_ERASENOW);
    TRACE("display mode restored\n");
}

void dd_restore_mode(struct ddraw *dd)
{
    leave_display(dd, 1);
}

/* Called from GDI before changing a validated desktop mode. A later
 * Release must not restore over the application's new desktop. */
EXPORT void WINAPI W98RW_DDYieldDisplay(void)
{
    DD_LOCK();
    struct ddraw *dd = excl_owner;
    if (!dd || !disp_owned || !dd->set_mode || dd->displaced || dd_detaching)
        return;
    dd->displaced = 1;
    surf_lose_vram(dd);
    dd_restore_mode(dd);
}

static HRESULT set_mode(struct ddraw *dd, DWORD w, DWORD h, DWORD bpp, DWORD refresh, DWORD flags)
{
    if (!dd->initialized)
        return DDERR_NOTINITIALIZED;
    if (!w || !h)
        return DDERR_INVALIDPARAMS;
    if (!dd->coop)
        return DDERR_NOCOOPERATIVELEVELSET;
    if (excl_owner && excl_owner != dd)
        return DDERR_NOEXCLUSIVEMODE;
    d3d_sync(NULL);
    if (!bpp)
        bpp = (DWORD)disp.bpp;
    int i = hel_find_mode(w, h, bpp);
    if (i >= 0 && (hel_mode(i)->wFlags & DDMODEINFO_MODEX) && !(dd->coop & DDSCL_ALLOWMODEX))
        i = -1;                         /* Mode X only for programs that ask for it */
    if (i < 0) {
        TRACE("SetDisplayMode %ux%ux%u: no such mode\n", w, h, bpp);
        return DDERR_INVALIDMODE;
    }
    if ((DWORD)i != dd_gbl.dwModeIndex || !disp_owned) {
        if (!disp_owned && (DWORD)i == dd_gbl.dwModeIndex && !(dd->coop & DDSCL_EXCLUSIVE)) {
            /* the desktop's mode already: nothing to change */
        } else {
            /* An exclusive program takes the display even in the
             * desktop's own mode, as with any other mode: its flip
             * chain then lies in video memory and Flip moves the
             * display start instead of copying the back buffer. */
            DDHAL_SETMODEDATA m = { &dd_gbl, (DWORD)i, DD_OK, NULL, (dd->coop & DDSCL_EXCLUSIVE) != 0, FALSE };
            ddrv->cb.SetMode(&m);
            if (FAILED(m.ddRVal))
                return m.ddRVal;
            dd->set_mode = disp_owned;
            for (struct ddraw *o = all_dd; o; o = o->next)
                if (o != dd)
                    o->set_mode = 0;
        }
    }
    dd->displaced = 0;
    TRACE("SetDisplayMode %ux%ux%u\n", w, h, bpp);
    if ((dd->coop & DDSCL_EXCLUSIVE) && dd->hwnd && !(dd->coop & DDSCL_NOWINDOWCHANGES) && IsWindow(dd->hwnd)) {
        /* SE's steps (DDWIN): the size, a hidden window is shown, topmost */
        SetWindowPos(dd->hwnd, NULL, 0, 0, (int)w, (int)h, SWP_NOZORDER | SWP_NOACTIVATE);
        if ((dd->coop & DDSCL_SETDEVICEWINDOW) && (dd->focus != dd->hwnd || IsWindowVisible(dd->hwnd)))
            return DD_OK;  /* sizing a distinct device window preserves its visibility */
        if (!IsWindowVisible(dd->hwnd))
            ShowWindow(dd->hwnd, SW_SHOW);
        SetWindowPos(dd->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    return DD_OK;
}

static HRESULT WINAPI dd_SetDisplayMode1(void *This, DWORD w, DWORD h, DWORD bpp)
{
    DD_LOCK();
    return set_mode(dd_from(This, NULL), w, h, bpp, 0, 0);
}

static HRESULT WINAPI dd_SetDisplayMode(void *This, DWORD w, DWORD h, DWORD bpp, DWORD refresh, DWORD flags)
{
    DD_LOCK();
    return set_mode(dd_from(This, NULL), w, h, bpp, refresh, flags);
}

static HRESULT WINAPI dd_RestoreDisplayMode(void *This)
{
    DD_METHOD();
    if (excl_owner && excl_owner != dd)
        return DDERR_NOEXCLUSIVEMODE;
    /* exclusive in the desktop's own mode there is none to restore: the
     * display stays the program's and every surface valid (SE, SCRPROBE) */
    if (excl_owner != dd || !hel_desktop_kept())
        dd_restore_mode(dd);
    gamma_resume(dd);
    return DD_OK;
}

/* The object as display drivers know it: a surface's lpSurfMore names it
 * (ATI3DRAA.DLL reads HASEXCLUSIVEMODE from there in CreateSurface). */
void dd_lcl(struct ddraw *dd)
{
    dd->lcl.lpGbl = &dd_gbl;
    dd->lcl.dwLocalFlags = (excl_owner == dd ? DDRAWILCL_HASEXCLUSIVEMODE : 0) |
                           (dd->coop & DDSCL_FULLSCREEN ? DDRAWILCL_ISFULLSCREEN : 0) |
                           (dd->coop ? DDRAWILCL_SETCOOPCALLED : 0) |
                           (dd->coop & DDSCL_ALLOWMODEX ? DDRAWILCL_ALLOWMODEX : 0) |
                           (dd->coop & DDSCL_FPUPRESERVE ? DDRAWILCL_FPUPRESERVE : 0);
    dd->lcl.dwLocalRefCnt = 1;
    dd->lcl.dwProcessId = GetCurrentProcessId();
    dd->lcl.hWnd = (ULONG_PTR)dd->hwnd;
    dd->iface.lpVtbl = (void *)dd->i1.lpVtbl;
    dd->iface.lpLcl = &dd->lcl;
    dd->iface.dwIntRefCnt = 1;
}

#define COOP_ALL (DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT | DDSCL_NOWINDOWCHANGES | DDSCL_NORMAL | \
                  DDSCL_EXCLUSIVE | DDSCL_ALLOWMODEX | DDSCL_SETFOCUSWINDOW | DDSCL_SETDEVICEWINDOW | \
                  DDSCL_CREATEDEVICEWINDOW | DDSCL_MULTITHREADED | DDSCL_FPUSETUP | DDSCL_FPUPRESERVE)

/* The flags for a window other than the program's main one, as SE takes
 * them (tools/coopwin, tools/ddrules): a focus window is named alone (or
 * with DDSCL_NOWINDOWCHANGES, which changes nothing), or together with
 * exclusive mode and a window of DirectDraw's own; a device window needs
 * a focus window named before. */
static HRESULT window_flags(struct ddraw *dd, HWND hwnd, DWORD flags)
{
    const DWORD full = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    switch (flags & (DDSCL_SETFOCUSWINDOW | DDSCL_SETDEVICEWINDOW | DDSCL_CREATEDEVICEWINDOW)) {
    case 0:
        return DD_OK;
    case DDSCL_SETFOCUSWINDOW:
        return flags & ~(DDSCL_SETFOCUSWINDOW | DDSCL_NOWINDOWCHANGES) ? DDERR_INVALIDPARAMS :
               excl_owner == dd ? DDERR_HWNDALREADYSET : DD_OK;
    case DDSCL_SETDEVICEWINDOW:
        return !(flags & DDSCL_NORMAL) && (flags & full) != full ? DDERR_INVALIDPARAMS :
               dd->focus ? DD_OK : DDERR_NOFOCUSWINDOW;
    case DDSCL_CREATEDEVICEWINDOW:
        return (flags & full) != full || hwnd ? DDERR_INVALIDPARAMS : dd->focus ? DD_OK : DDERR_NOFOCUSWINDOW;
    case DDSCL_SETFOCUSWINDOW | DDSCL_CREATEDEVICEWINDOW:
        return (flags & full) != full || !hwnd ? DDERR_INVALIDPARAMS : DD_OK;
    default:
        return DDERR_INVALIDPARAMS;
    }
}

static HRESULT WINAPI dd_SetCooperativeLevel(void *This, HWND hwnd, DWORD flags)
{
    DD_METHOD();
    TRACE("SetCooperativeLevel %p %x\n", hwnd, flags);
    if (flags & ~COOP_ALL)
        return DDERR_INVALIDPARAMS;
    if (hwnd && !IsWindow(hwnd))
        return DDERR_INVALIDPARAMS;
    HRESULT hr = window_flags(dd, hwnd, flags);
    if (FAILED(hr))
        return hr;
    if ((flags & ~DDSCL_NOWINDOWCHANGES) == DDSCL_SETFOCUSWINDOW) {
        dd->focus = hwnd;
        return DD_OK;
    }
    /* Windows 98 accepts NORMAL together with FULLSCREEN or EXCLUSIVE:
     * EXCLUSIVE wins, FULLSCREEN alone is NORMAL */
    if (flags & DDSCL_EXCLUSIVE)
        flags &= ~DDSCL_NORMAL;
    else if (flags & DDSCL_NORMAL)
        flags &= ~DDSCL_FULLSCREEN;
    int entering = 0, make = (flags & DDSCL_CREATEDEVICEWINDOW) != 0;
    if (flags & DDSCL_EXCLUSIVE) {
        if (!(flags & DDSCL_FULLSCREEN) || (!hwnd && !make))
            return DDERR_INVALIDPARAMS;
        if (excl_owner && excl_owner != dd)
            return DDERR_EXCLUSIVEMODEALREADYSET;
        if (dd->displaced && (dd->away || disp.bpp == 8)) {
            /* SE cannot reset while away or over a palettized desktop.
             * It drops the hook on a failed fullscreen Reset. */
            dd_unhook(dd);
            if (dd->hwnd && !(dd->coop & DDSCL_NOWINDOWCHANGES))
                SetWindowPos(dd->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return DDERR_WRONGMODE;
        }
        /* Windows 98 keeps an exclusive object on its window: another
         * window is refused, with or without surfaces, palettes or
         * clippers and even when the first window is gone, until the
         * object goes back to NORMAL. The mode and window stay as they
         * were (Worms starts a match this way and goes on). DirectDraw's
         * own window gives way to its focus window. */
        if (excl_owner == dd && (make ? !dd->own_window : dd->hwnd != hwnd && !(dd->own_window && dd->focus == hwnd)))
            return DDERR_HWNDALREADYSET;
        if (make && !dd->own_window) {
            HWND focus = hwnd ? hwnd : dd->focus, own = own_window(focus);
            if (!own)
                return DDERR_GENERIC;
            dd->focus = focus;
            dd->own_window = 1;
            hwnd = own;
        } else if (make)
            hwnd = dd->hwnd;
        else if (dd->own_window) {
            own_window_goes(dd);
        }
        entering = excl_owner != dd;
        if (entering)
            surf_lose_vram(dd);
        excl_owner = dd;
        dd_tell_driver();
        dd->coop_ver = ver;
        dd->hwnd = hwnd;
        HWND hook = make || (flags & DDSCL_SETDEVICEWINDOW) ? dd->focus : hwnd;
        if (dd_hook(dd, hook) && !dd->away)
            hold_keys(1);
        gamma_resume(dd);
    } else if (flags & DDSCL_NORMAL) {
        if (excl_owner == dd) {
            fc_end();
            excl_owner = NULL;
            dd_tell_driver();
            hold_keys(0);
            /* SE takes the window out of the topmost band (FSPROBE) */
            if (dd->hwnd && !dd->own_window && IsWindow(dd->hwnd) && !(dd->coop & DDSCL_NOWINDOWCHANGES))
                SetWindowPos(dd->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            /* On Windows 98, an IDirectDraw (v1) cooperative level
             * transition leaves the mode for RestoreDisplayMode or
             * final Release. SetDisplayMode's interface is immaterial. */
            leave_display(dd, (dd->coop_ver != DD1 && ver != DD1) || hel_desktop_kept());
            dd_unhook(dd);
            own_window_goes(dd);
        }
        dd->hwnd = hwnd;
        dd->displaced = 0;
        dd->focus = NULL;
    } else
        return DDERR_INVALIDPARAMS;
    dd->coop = flags;
    dd_lcl(dd);
    /* SE covers the screen with an exclusive object's window and brings it
     * to the front, hidden or not; a repeated request makes it topmost
     * instead (DDWIN). PowerVR's SGL draws nothing until its own window
     * hears WM_ACTIVATEAPP. */
    if (flags & DDSCL_EXCLUSIVE) {
        if (!(flags & DDSCL_NOWINDOWCHANGES)) {
            SetWindowPos(hwnd, NULL, 0, 0, disp.w, disp.h, SWP_NOZORDER | SWP_NOACTIVATE);
            if (!entering)
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (entering && !make)
            SetForegroundWindow(hwnd);
    }
    return DD_OK;
}

/* --------------------------------------------------------------- caps */

static void fill_caps(DDCAPS_DX7 *c, const DDCORECAPS *k)
{
    memset(c, 0, sizeof *c);
    c->dwSize = sizeof *c;
    c->dwCaps = k->dwCaps;
    /* Compatibility policy for every advertised HAL and HEL. Keep the
     * driver's own caps intact and leave a disabled HEL empty. */
    c->dwCaps2 = k->dwCaps2 | DDCAPS2_CERTIFIED;
    c->dwCKeyCaps = k->dwCKeyCaps;
    c->dwFXCaps = k->dwFXCaps;
    c->dwAlphaBltConstBitDepths = k->dwAlphaBltConstBitDepths;
    c->dwPalCaps = k->dwPalCaps;
    c->dwZBufferBitDepths = k->dwZBufferBitDepths;
    if (dd_creation != DDCREATE_EMULATIONONLY && (k != &hel.caps || !native_active())) {
        c->dwVidMemTotal = vram_total();
        c->dwVidMemFree = vram_free_bytes();
        native_vidmem(0, &c->dwVidMemTotal, &c->dwVidMemFree);
    }
    memcpy(c->dwRops, k->dwRops, sizeof c->dwRops);
    c->ddsOldCaps.dwCaps = k->ddsCaps.dwCaps;
    c->ddsCaps.dwCaps = k->ddsCaps.dwCaps;
    c->dwSVBCaps = k->dwSVBCaps; c->dwSVBCKeyCaps = k->dwSVBCKeyCaps; c->dwSVBFXCaps = k->dwSVBFXCaps;
    memcpy(c->dwSVBRops, k->dwSVBRops, sizeof c->dwSVBRops);
    c->dwVSBCaps = k->dwVSBCaps; c->dwVSBCKeyCaps = k->dwVSBCKeyCaps; c->dwVSBFXCaps = k->dwVSBFXCaps;
    memcpy(c->dwVSBRops, k->dwVSBRops, sizeof c->dwVSBRops);
    c->dwSSBCaps = k->dwSSBCaps; c->dwSSBCKeyCaps = k->dwSSBCKeyCaps; c->dwSSBFXCaps = k->dwSSBFXCaps;
    memcpy(c->dwSSBRops, k->dwSSBRops, sizeof c->dwSSBRops);
    c->dwMaxVisibleOverlays = k->dwMaxVisibleOverlays;
    c->dwCurrVisibleOverlays = k->dwCurrVisibleOverlays;
    c->dwNumFourCCCodes = k->dwNumFourCCCodes;
    c->dwAlignBoundarySrc = k->dwAlignBoundarySrc; c->dwAlignSizeSrc = k->dwAlignSizeSrc;
    c->dwAlignBoundaryDest = k->dwAlignBoundaryDest; c->dwAlignSizeDest = k->dwAlignSizeDest;
    c->dwMinOverlayStretch = k->dwMinOverlayStretch;
    c->dwMaxOverlayStretch = k->dwMaxOverlayStretch;
}

/* With one side disabled the runtime still reports its VGA modes. */
static void disabled_caps(DDCAPS_DX7 *c, int hardware)
{
    memset(c, 0, sizeof *c);
    if (hardware) {
        c->dwCaps = DDCAPS_NOHARDWARE;
        if (disp.flags & W98RW_DISP_BANKED)     /* SE with MGA.DRV on the Impression Plus */
            c->dwCaps |= DDCAPS_BANKSWITCHED;
        c->dwCaps2 = DDCAPS2_CANRENDERWINDOWED | DDCAPS2_CERTIFIED;
        if (dd_primary_gamma())
            c->dwCaps2 |= DDCAPS2_PRIMARYGAMMA;
    }
    c->ddsOldCaps.dwCaps = c->ddsCaps.dwCaps = hel_vga_caps();
}

/* DDCAPS of DirectX 1 to 7: the sizes differ, the start is the same (DX1's
 * size is not in our headers: any size from DX3's minus its SVB fields up
 * to DX7's is taken, our choice) */
static int caps_size_ok(DWORD n) { return n >= 272 && n <= sizeof(DDCAPS_DX7) && !(n & 3); }

static HRESULT WINAPI dd_GetCaps(void *This, DDCAPS *drv, DDCAPS *helc)
{
    DD_METHOD();
    if (!drv && !helc)
        return DDERR_INVALIDPARAMS;
    if ((drv && !caps_size_ok(drv->dwSize)) || (helc && !caps_size_ok(helc->dwSize)))
        return DDERR_INVALIDPARAMS;
    DDCAPS_DX7 c;
    if (drv) {                          /* the driver: a chip's, or the HEL when there is none */
        DWORD n = drv->dwSize;
        if (dd_creation == DDCREATE_EMULATIONONLY)
            disabled_caps(&c, 1);
        else {
            fill_caps(&c, &ddrv->caps);
            /* SE adds this to every device, the disabled one included */
            c.dwCaps2 |= DDCAPS2_CANRENDERWINDOWED;
            c.dwCaps2 &= ~DDCAPS2_PRIMARYGAMMA;
            if (dd_primary_gamma())
                c.dwCaps2 |= DDCAPS2_PRIMARYGAMMA;
            if (soft_hal()) {
                c.dwCaps |= DDCAPS_3D;
                c.ddsCaps.dwCaps |= DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER | DDSCAPS_MIPMAP;
            }
        }
        memcpy(drv, &c, n);
        drv->dwSize = n;
    }
    if (helc) {
        DWORD n = helc->dwSize;
        if (dd_creation == DDCREATE_HARDWAREONLY)
            disabled_caps(&c, 0);
        else {
            fill_caps(&c, &hel.caps);
            /* SE lists 16 bits even when a 32-bit system buffer works. */
            c.dwZBufferBitDepths = DDBD_16;
            c.dwCKeyCaps = c.dwSSBCKeyCaps = c.dwSVBCKeyCaps = c.dwVSBCKeyCaps = hel_key_caps();
            /* The HEL describes CreatePalette formats. PRIMARYSURFACE
             * belongs to the device result, even on the software driver. */
            c.dwPalCaps = DD_PAL_SIZES | DDPCAPS_8BITENTRIES | DDPCAPS_ALLOW256;
            /* SE's active HEL reports certification alone: windowed
             * rendering, wide surfaces and page locking describe a device. */
            c.dwCaps2 = DDCAPS2_CERTIFIED;
        }
        memcpy(helc, &c, n);
        helc->dwSize = n;
    }
    return DD_OK;
}

static HRESULT WINAPI dd_GetFourCCCodes(void *This, DWORD *n, DWORD *codes)
{
    DD_METHOD();
    if (!n)
        return DDERR_INVALIDPARAMS;
    DWORD count = ddrv->nfourcc;
    if (codes) {
        if (*n < count)
            count = *n;
        if (count)
            memcpy(codes, ddrv->fourcc, count * sizeof *codes);
    }
    *n = count;
    return DD_OK;
}

static HRESULT WINAPI dd_GetGDISurface(void *This, void **out)
{
    DD_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    for (struct surface *s = dd->surfaces; s; s = s->next) {
        /* SE finds the desktop in the front or first back buffer.
         * FlipToGDISurface can still reach a later page. */
        if (s->root && s->root->hal_flip && s != s->root->chain)
            continue;
        if ((s->desc.ddsCaps.dwCaps & (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_BACKBUFFER | DDSCAPS_FRONTBUFFER)) &&
            s->bits == disp.fb && !surf_is_lost(s)) {
            *out = surf_give(s, surf_slot(ver));
            return DD_OK;
        }
    }
    return DDERR_NOTFOUND;
}

static HRESULT WINAPI dd_FlipToGDISurface(void *This)
{
    DD_METHOD();
    /* Windows 98 SE (FLIPPROBE, with and without its HAL): no primary
     * surface of this object is DDERR_NOTFOUND, a primary that is not
     * a flip chain DDERR_NOTFLIPPABLE, a flip chain DD_OK. */
    struct surface *p = NULL;
    for (struct surface *s = dd->surfaces; s && !p; s = s->next)
        if (s->is_primary)
            p = s;
    if (!p)
        return DDERR_NOTFOUND;
    if (surf_is_lost(p))
        return DD_OK;                       /* nothing on the screen to give back */
    if (!(p->desc.ddsCaps.dwCaps & DDSCAPS_FLIP) || !p->chain)
        return DDERR_NOTFLIPPABLE;
    HRESULT hr = surf_gdi_page(p);
    return p->hal_flip ? hr : DD_OK;
}

static HRESULT WINAPI dd_GetMonitorFrequency(void *This, DWORD *f)
{
    DD_METHOD();
    if (!f)
        return DDERR_INVALIDPARAMS;
    *f = 60;                                /* VBE does not tell (our choice) */
    return DD_OK;
}

static HRESULT WINAPI dd_GetScanLine(void *This, DWORD *line)
{
    DD_METHOD();
    if (!line)
        return DDERR_INVALIDPARAMS;
    DDHAL_GETSCANLINEDATA d = { &dd_gbl, 0, DD_OK, NULL };
    ddrv->cb.GetScanLine(&d);
    *line = d.dwScanLine;
    return d.ddRVal;
}

static HRESULT WINAPI dd_GetVerticalBlankStatus(void *This, WINBOOL *in)
{
    DD_METHOD();
    if (!in)
        return DDERR_INVALIDPARAMS;
    DDHAL_WAITFORVERTICALBLANKDATA d = { &dd_gbl, DDWAITVB_I_TESTVB, 0, 0, DD_OK, NULL };
    ddrv->cb.WaitForVerticalBlank(&d);
    *in = d.bIsInVB != 0;
    return DD_OK;
}

static HRESULT WINAPI dd_WaitForVerticalBlank(void *This, DWORD flags, HANDLE ev)
{
    DD_METHOD();
    if (flags != DDWAITVB_BLOCKBEGIN && flags != DDWAITVB_BLOCKEND && flags != DDWAITVB_BLOCKBEGINEVENT)
        return DDERR_INVALIDPARAMS;
    DDHAL_WAITFORVERTICALBLANKDATA d = { &dd_gbl, flags, 0, (ULONG_PTR)ev, DD_OK, NULL };
    ddrv->cb.WaitForVerticalBlank(&d);
    return d.ddRVal;
}

/* An installed display driver without a DirectDraw HAL: on Windows 98 SE
 * the default device then answers every question as an emulation-only
 * one does (NOHAL.EXE; docs/directx/ddraw.md, "A display driver without
 * a HAL"). Not on the VBE desktop, where our HEL is the device itself,
 * nor with the software renderer standing in for a 3D chip, which
 * offers textures in video memory. */
void dd_no_hardware(void)
{
    if (!dd_creation && driver_desktop && ddrv == &hel && !soft_hal())
        dd_creation = DDCREATE_EMULATIONONLY;
}

/* The first initialized object selects the display driver. Windows 98
 * shares that choice across objects, including COM Initialize. Opening
 * the default device can add the HEL to a hardware-only session. It
 * stays available until the last initialized object goes away. */
static HRESULT initialize(struct ddraw *dd, GUID *guid)
{
    if (dd->initialized)
        return DDERR_ALREADYINITIALIZED;
    DWORD request = (DWORD)guid;
    if (request > 0xFFFF && IsEqualGUID(guid, &GUID_NULL))
        request = 0;    /* a GUID of zeros is the primary display too, as on SE */
    if (request > DDCREATE_EMULATIONONLY)
        return DDERR_INVALIDDIRECTDRAWGUID;
    if (!initialized_objects) {
        if (!hel_init(request == DDCREATE_EMULATIONONLY))
            return DDERR_NODIRECTDRAWHW;
        if (request == DDCREATE_HARDWAREONLY && ddrv == &hel)
            return DDERR_NODIRECTDRAWHW;
        dd_creation = request;
        dd_no_hardware();
    } else if (request == DDCREATE_EMULATIONONLY && dd_creation != DDCREATE_EMULATIONONLY)
        return E_FAIL;
    else if (!request && dd_creation == DDCREATE_HARDWAREONLY)
        dd_creation = 0;
    initialized_objects++;
    dd->initialized = 1;
    return DD_OK;
}

static HRESULT WINAPI dd_Initialize(void *This, GUID *guid)
{
    DD_LOCK();
    return initialize(dd_from(This, NULL), guid);
}

static HRESULT WINAPI dd_GetAvailableVidMem(void *This, DDSCAPS2 *caps, DWORD *total, DWORD *freeb)
{
    DD_METHOD();
    if (dd_creation == DDCREATE_EMULATIONONLY)
        return DDERR_NODIRECTDRAWHW;
    DWORD flags = caps ? caps->dwCaps : 0;
    if ((!total && !freeb) || (flags & DDSCAPS_SYSTEMMEMORY))
        return DDERR_INVALIDPARAMS;
    /* A nonlocal query succeeds even without an AGP heap, but none of
     * the local bytes count towards it. */
    if (flags & DDSCAPS_NONLOCALVIDMEM) {
        int nl = native_nonlocal();
        if (total) *total = nl ? agp_total() : 0;
        if (freeb) *freeb = nl ? agp_free_bytes() : 0;
        return DD_OK;
    }
    DWORD all = vram_total(), avail = vram_free_bytes();
    native_vidmem(flags, &all, &avail);
    if (total) *total = all;
    if (freeb) *freeb = avail;
    return DD_OK;
}

static HRESULT WINAPI dd_GetSurfaceFromDC(void *This, HDC hdc, void **out)
{
    DD_METHOD();
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    for (struct surface *s = dd->surfaces; s; s = s->next)
        if (s->dc && s->dc == hdc) {
            *out = surf_give(s, surf_slot(ver));
            return DD_OK;
        }
    return DDERR_NOTFOUND;
}

static HRESULT WINAPI dd_RestoreAllSurfaces(void *This)
{
    DD_METHOD();
    /* In the order the surfaces were made, up to the first that cannot
     * be restored: its error is the result and the later ones stay lost,
     * as on Windows 98 SE (LOSTPROBE). */
    for (struct surface *s = dd->surfaces; s; s = s->next)
        if (!s->root && surf_is_lost(s)) {
            HRESULT hr = IDirectDrawSurface7_Restore(&s->i7);
            if (FAILED(hr))
                return hr;
        }
    return DD_OK;
}

static HRESULT WINAPI dd_TestCooperativeLevel(void *This)
{
    DD_METHOD();
    if (excl_owner && excl_owner != dd)
        return DDERR_EXCLUSIVEMODEALREADYSET;
    if (dd->displaced && disp.bpp == 8)
        return DDERR_WRONGMODE;
    if (dd->away)
        return DDERR_NOEXCLUSIVEMODE;   /* Alt+Tab took it away */
    /* back in normal mode with a primary made in another mode (SE,
     * FSPROBE /B: after leaving 800x600 with the surfaces kept) */
    if (!(dd->coop & DDSCL_EXCLUSIVE))
        for (struct surface *s = dd->surfaces; s; s = s->next)
            if (s->is_primary && !fits_screen(s))
                return DDERR_WRONGMODE;
    return DD_OK;
}

/* the hex number after what in a PCI hardware ID */
static DWORD id_number(const char *id, const char *what)
{
    for (; *id; id++) {
        size_t n = 0;
        while (what[n] && id[n] == what[n])
            n++;
        if (what[n])
            continue;
        DWORD v = 0;
        for (id += n;; id++) {
            int c = *id >= 'a' ? *id - 32 : *id;
            if (c >= '0' && c <= '9')
                v = v << 4 | (DWORD)(c - '0');
            else if (c >= 'A' && c <= 'F')
                v = v << 4 | (DWORD)(c - 'A' + 10);
            else
                return v;
        }
    }
    return 0;
}

/* A driver: its DLL and the file's version, the card's name and PCI
 * numbers. The GUID is made of those numbers, as on Windows 98 SE:
 * two cards or two versions of a driver never share one. */
static void identify_driver(DDDEVICEIDENTIFIER2 *d, const char *dll)
{
    static const GUID base = { 0xD7B70EE0, 0x4340, 0x11CF, { 0xB0, 0x63, 0x00, 0x20, 0xAF, 0xC2, 0xCD, 0x35 } };
    strncpy_(d->szDriver, dll, sizeof d->szDriver);
    for (char *p = d->szDriver; *p; p++)
        if (*p >= 'A' && *p <= 'Z')
            *p += 32;
    DISPLAY_DEVICEA card = { .cb = sizeof card };
    if (EnumDisplayDevicesA(NULL, 0, &card, 0)) {
        strncpy_(d->szDescription, card.DeviceString, sizeof d->szDescription);
        const char *id = (const char *)card.DeviceID;
        d->dwVendorId = id_number(id, "VEN_");
        d->dwDeviceId = id_number(id, "DEV_");
        d->dwSubSysId = id_number(id, "SUBSYS_");
        d->dwRevision = id_number(id, "REV_");
    }
    HMODULE m = GetModuleHandleA(dll);
    HRSRC r = m ? FindResourceA(m, MAKEINTRESOURCEA(VS_VERSION_INFO), (LPCSTR)RT_VERSION) : NULL;
    const DWORD *v = r ? LoadResource(m, r) : NULL;
    for (DWORD i = 0; v && i + sizeof(VS_FIXEDFILEINFO) / 4 <= SizeofResource(m, r) / 4; i++)
        if (v[i] == VS_FFI_SIGNATURE) {
            const VS_FIXEDFILEINFO *f = (const void *)(v + i);
            d->liDriverVersion.u.HighPart = (LONG)f->dwFileVersionMS;
            d->liDriverVersion.u.LowPart = f->dwFileVersionLS;
            break;
        }
    DWORD g[4];
    memcpy(g, &base, sizeof g);
    g[0] ^= d->dwVendorId;
    g[1] ^= d->dwDeviceId;
    g[2] ^= d->dwSubSysId ^ d->liDriverVersion.u.LowPart;
    g[3] ^= d->dwRevision ^ (DWORD)d->liDriverVersion.u.HighPart;
    memcpy(&d->guidDeviceIdentifier, g, sizeof g);
}

static HRESULT WINAPI dd_GetDeviceIdentifier(void *This, void *id, DWORD flags)
{
    DD_METHOD();
    if (!id)
        return DDERR_INVALIDPARAMS;
    if (flags & ~DDGDI_GETHOSTIDENTIFIER)
        return DDERR_INVALIDPARAMS;
    DDDEVICEIDENTIFIER2 d;
    memset(&d, 0, sizeof d);
    const char *dll = native_dll();
    if (dll) {
        identify_driver(&d, dll);
    } else {        /* the chip drivers and the HEL are in this DLL */
        d.liDriverVersion.QuadPart = ((u64)4 << 48) | ((u64)10 << 32) | 1;
        identify_driver(&d, "ddraw.dll");
        strncpy_(d.szDescription, hal_name() ? hal_name() : "win98rw DirectDraw HEL", sizeof d.szDescription);
    }
    d.dwWHQLLevel = 1;              /* same compatibility answer as GetCaps */
    memcpy(id, &d, ver == DD7 ? sizeof(DDDEVICEIDENTIFIER2) : sizeof(DDDEVICEIDENTIFIER));
    return DD_OK;
}

static HRESULT WINAPI dd_EnumSurfaces(void *This, DWORD flags, void *desc, void *ctx, void *cb)
{
    DD_METHOD();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    if (!(flags & DDENUMSURFACES_DOESEXIST))
        return DDERR_UNSUPPORTED;          /* CANBECREATED */
    DDSURFACEDESC2 f = { 0 };
    if (desc && !(flags & DDENUMSURFACES_ALL))
        desc_get(&f, ver >= DD4, desc);
    for (struct surface *s = dd->surfaces, *n; s; s = n) {
        n = s->next;
        if ((f.dwFlags & DDSD_CAPS) && (s->desc.ddsCaps.dwCaps & f.ddsCaps.dwCaps) != f.ddsCaps.dwCaps) continue;
        if ((f.dwFlags & DDSD_WIDTH) && s->desc.dwWidth != f.dwWidth) continue;
        if ((f.dwFlags & DDSD_HEIGHT) && s->desc.dwHeight != f.dwHeight) continue;
        if (surf_enum_call(s, surf_slot(ver), cb, ctx) == DDENUMRET_CANCEL)
            break;
    }
    return DD_OK;
}

static HRESULT WINAPI dd_StartModeTest(void *This, SIZE *modes, DWORD n, DWORD flags) { return DDERR_UNSUPPORTED; }
static HRESULT WINAPI dd_EvaluateMode(void *This, DWORD flags, DWORD *timeout) { return DDERR_UNSUPPORTED; }

/* ------------------------------------------------------------- vtables */

#define DD_COMMON dd_QueryInterface, dd_AddRef, dd_Release, dd_Compact, dd_CreateClipper, dd_CreatePalette, \
    dd_CreateSurface, dd_DuplicateSurface, dd_EnumDisplayModes, dd_EnumSurfaces, dd_FlipToGDISurface, \
    dd_GetCaps, dd_GetDisplayMode, dd_GetFourCCCodes, dd_GetGDISurface, dd_GetMonitorFrequency, \
    dd_GetScanLine, dd_GetVerticalBlankStatus, dd_Initialize, dd_RestoreDisplayMode, dd_SetCooperativeLevel
static const void *const vt1[] = { DD_COMMON, dd_SetDisplayMode1, dd_WaitForVerticalBlank };
static const void *const vt2[] = { DD_COMMON, dd_SetDisplayMode, dd_WaitForVerticalBlank, dd_GetAvailableVidMem };
static const void *const vt4[] = { DD_COMMON, dd_SetDisplayMode, dd_WaitForVerticalBlank, dd_GetAvailableVidMem,
                                   dd_GetSurfaceFromDC, dd_RestoreAllSurfaces, dd_TestCooperativeLevel,
                                   dd_GetDeviceIdentifier };
static const void *const vt7[] = { DD_COMMON, dd_SetDisplayMode, dd_WaitForVerticalBlank, dd_GetAvailableVidMem,
                                   dd_GetSurfaceFromDC, dd_RestoreAllSurfaces, dd_TestCooperativeLevel,
                                   dd_GetDeviceIdentifier, dd_StartModeTest, dd_EvaluateMode };
static const void *dd_vt[DD_NIF] = { vt1, vt2, vt4, vt7 };

/* a new object with one reference on interface ver; init 0 for
 * CoCreateInstance (Initialize comes later) */
HRESULT dd_create(int ver, int init, GUID *guid, void **out)
{
    struct ddraw *dd = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *dd);
    if (!dd)
        return DDERR_OUTOFMEMORY;
    dd->i1.lpVtbl = (void *)vt1;
    dd->i2.lpVtbl = (void *)vt2;
    dd->i4.lpVtbl = (void *)vt4;
    dd->i7.lpVtbl = (void *)vt7;
    DDRAWI_DIRECTDRAW_INT *const seen[] = { &dd->i1_int, &dd->i2_int, &dd->i4_int, &dd->i7_int };
    for (int i = 0; i < 4; i++) {
        seen[i]->lpLcl = &dd->lcl;
        seen[i]->dwIntRefCnt = 1;
    }
    dd_lcl(dd);
    if (init) {
        HRESULT hr = initialize(dd, guid);
        if (FAILED(hr)) {
            HeapFree(GetProcessHeap(), 0, dd);
            return hr;
        }
    }
    dd->ref[ver] = 1;
    dd->next = all_dd;
    all_dd = dd;
    *out = dd_iface(dd, ver);
    TRACE("DirectDraw object %p (interface %d)\n", dd, ddver_number(ver));
    return DD_OK;
}
