/* USER32.DLL for win98rw: display settings and the monitor. EnumDisplaySettings lists the
 * desktop modes of GDI32's display driver part (the card's VESA modes from
 * 640x480 up, one 16 bpp mode per size; with a hosted Windows 98 driver
 * the registry modes it validates), the current one and the one in the
 * registry; ChangeDisplaySettings sets a mode at once (GDI32's
 * W98RW_GdiSetMode), tells every top-level window with WM_DISPLAYCHANGE
 * and repaints the desktop, and with CDS_UPDATEREGISTRY keeps it in
 * HKLM\Config\0001\Display\Settings (Resolution "640,480", BitsPerPixel
 * "16"), where Windows 98 keeps it and GDI32 reads it at start.
 * Written from the Win32 SDK documentation of these functions.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/w98disp.h"

#define MAX_DMODES 96
static struct { WORD w, h, bpp; } dmodes[MAX_DMODES];
static int ndmodes = -1;
static int driver_list;             /* the modes are the display driver's */

static void add_mode(const struct w98rw_mode *m)
{
    if (ndmodes == MAX_DMODES)
        return;
    dmodes[ndmodes].w = m->w;
    dmodes[ndmodes].h = m->h;
    dmodes[ndmodes++].bpp = m->bpp;
}

static void list_modes(void)
{
    if (ndmodes >= 0)
        return;
    ndmodes = 0;
    W98RW_DISPMODES get = GDI_PROC("DispModes"), drv = GDI_PROC("DispDriverModes");
    static struct w98rw_mode m[96];
    /* A hosted Windows 98 driver: its registry list as Windows 98 gives
     * it, sorted by depth and size, including a mode served by another
     * driver (VGA.DRV at 4 bpp, which needs a restart). */
    int n = drv ? drv(m, 96) : -1;
    if (n >= 0) {
        driver_list = 1;
        for (int i = 0; i < n && i < 96; i++)
            add_mode(&m[i]);
        return;
    }
    n = get ? get(m, 96) : 0;
    if (n > 96)
        n = 96;
    for (int i = 0; i < n; i++) {
        if (m[i].w < 640 || m[i].h < 480 || (m[i].flags & (W98RW_MODE_13H | W98RW_MODE_X)))
            continue;
        int dup = 0;
        for (int k = 0; k < ndmodes; k++)
            if (dmodes[k].w == m[i].w && dmodes[k].h == m[i].h && dmodes[k].bpp == m[i].bpp)
                dup = 1;            /* 5-5-5 and 5-6-5: one 16 bpp mode */
        if (!dup)
            add_mode(&m[i]);
    }
}

#define SETTINGS_KEY "Config\\0001\\Display\\Settings"        /* of HKLM */

static int num(const char **p)
{
    int v = 0;
    while (**p == ' ') (*p)++;
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return v;
}

/* the mode the registry names; 640x480x8 where it says nothing */
static void registry_mode(int *w, int *h, int *bpp)
{
    *w = 640; *h = 480; *bpp = 8;
    HMODULE a = reg_begin();
    if (!a)
        return;
    char b[32];
    if (reg_str(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "Resolution", b, sizeof b)) {
        const char *p = b;
        int cx = num(&p), cy = 0;
        if (*p == ',') { p++; cy = num(&p); }
        if (cx >= 320 && cy >= 200) { *w = cx; *h = cy; }
    }
    if (reg_str(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "BitsPerPixel", b, sizeof b)) {
        const char *p = b;
        int v = num(&p);
        if (v == 8 || v == 16 || v == 24 || v == 32) *bpp = v;
    }
    reg_end(a);
}

static int screen_bpp(void)
{
    HDC dc = GetDC(NULL);
    int b = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
    return b;
}

static void fill_dm(DEVMODEA *dm, int w, int h, int bpp)
{
    /* the fields up to the display frequency, whatever dmSize the caller
     * put in (Windows writes no further and sets dmSize itself) */
    WORD size = (WORD)__builtin_offsetof(DEVMODEA, dmICMMethod);
    memset(dm, 0, size);
    dm->dmSize = size;
    dm->dmSpecVersion = DM_SPECVERSION;
    strncpy_((char *)dm->dmDeviceName, "DISPLAY", sizeof dm->dmDeviceName);
    dm->dmFields = DM_POSITION | DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFLAGS | DM_DISPLAYFREQUENCY;
    dm->dmBitsPerPel = (DWORD)bpp;
    dm->dmPelsWidth = (DWORD)w;
    dm->dmPelsHeight = (DWORD)h;
    dm->dmDisplayFrequency = 60;
}

/* the names of the display adapter: none, or its device name in any case.
 * "DISPLAY", "" and a monitor's name are no adapter (Windows 98 SE). */
#define DEVICE_NAME "\\\\.\\Display1"
static int our_display(LPCSTR dev) { return !dev || !stricmp_(dev, DEVICE_NAME); }

/* modes 0, 1, ... of the card; ENUM_CURRENT_SETTINGS the screen now,
 * ENUM_REGISTRY_SETTINGS what the registry says */
EXPORT BOOL WINAPI EnumDisplaySettingsA(LPCSTR dev, DWORD mode, DEVMODEA *dm)
{
    if (!dm || !our_display(dev))
        return FALSE;
    wnd_init();
    if (mode == ENUM_CURRENT_SETTINGS) {
        fill_dm(dm, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), screen_bpp());
        list_modes();
        if (driver_list)
            dm->dmDisplayFrequency = 0;     /* as Windows 98 SE on CIRRUSMM.DRV */
        return TRUE;
    }
    if (mode == ENUM_REGISTRY_SETTINGS) {
        int w, h, bpp;
        registry_mode(&w, &h, &bpp);
        fill_dm(dm, w, h, bpp);
        return TRUE;
    }
    list_modes();
    if (!ndmodes && mode == 0) {        /* no VESA list (13h, a native driver): the screen's mode */
        fill_dm(dm, scr_w, scr_h, screen_bpp());
        return TRUE;
    }
    if (mode >= (DWORD)ndmodes)
        return FALSE;
    fill_dm(dm, dmodes[mode].w, dmodes[mode].h, dmodes[mode].bpp);
    if (driver_list) {
        /* Windows 98 SE on CIRRUSMM.DRV: no refresh rate, and these
         * fields (docs/cleanroom/win16-display.md, "Display modes of the
         * driver") */
        dm->dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_POSITION;
        dm->dmDisplayFrequency = 0;
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnumDisplaySettingsExA(LPCSTR dev, DWORD mode, DEVMODEA *dm, DWORD flags)
{
    return EnumDisplaySettingsA(dev, mode, dm);
}

/* The hardware key (below HKLM\Enum) and driver key (below
 * Services\Class) of the display adapter or its monitor: the
 * Configuration Manager node whose hardware key is of class Display or
 * Monitor, as the kernel writes it (docs/cleanroom/configmg.md). 0 if
 * there is none. */
static int device_keys(const char *what, char *hw, DWORD nhw, char *drv, DWORD ndrv)
{
    static const char nodes[] = "Config Manager\\Enum";
    char node[32], path[300], cls[16];
    int found = 0;
    for (DWORD i = 0; !found && i < 512 && reg_subkey(HKEY_DYN_DATA, nodes, i, node, sizeof node); i++) {
        snprintf_(path, sizeof path, "%s\\%s", nodes, node);
        if (!reg_str(HKEY_DYN_DATA, path, "HardWareKey", hw, nhw) || strlen(hw) + 6 >= sizeof path)
            continue;
        snprintf_(path, sizeof path, "Enum\\%s", hw);
        found = reg_str(HKEY_LOCAL_MACHINE, path, "Class", cls, sizeof cls) && !stricmp_(cls, what) &&
                reg_str(HKEY_LOCAL_MACHINE, path, "Driver", drv, ndrv);
    }
    return found;
}

/* The one display adapter. As on Windows 98 SE, DeviceString is its
 * driver's description, DeviceID its hardware key and DeviceKey its driver
 * key, and the adapter is VGA compatible (docs/cleanroom/configmg.md). With the
 * adapter's name the call describes its monitor instead: the name from
 * its EDID, or its driver's; "Default Monitor" when there is none. */
static void monitor_device(LPCSTR adapter, PDISPLAY_DEVICEA d)
{
    char hw[200] = "MONITOR\\DEFAULT_MONITOR\\0001", drv[64] = "Monitor\\0001", name[128] = "", path[212];
    HMODULE a = reg_begin();
    if (a) {
        char h[200], v[64];
        if (device_keys("Monitor", h, sizeof h, v, sizeof v)) {
            strncpy_(hw, h, sizeof hw);
            strncpy_(drv, v, sizeof drv);
            snprintf_(path, sizeof path, "Enum\\%s", hw);
            if (!reg_str(HKEY_LOCAL_MACHINE, path, "FriendlyName", name, sizeof name) &&
                !reg_str(HKEY_LOCAL_MACHINE, path, "DeviceDesc", name, sizeof name))
                name[0] = 0;
        }
        reg_end(a);
    }
    strncpy_(d->DeviceName, adapter, sizeof d->DeviceName);
    strncpy_(d->DeviceName + strlen(d->DeviceName), "\\Monitor1", sizeof d->DeviceName - strlen(d->DeviceName));
    strncpy_(d->DeviceString, name[0] ? name : "Default Monitor", sizeof d->DeviceString);
    d->StateFlags = DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_VGA_COMPATIBLE;
    if (d->cb >= sizeof *d) {
        strncpy_(d->DeviceID, hw, sizeof d->DeviceID);
        snprintf_(d->DeviceKey, sizeof d->DeviceKey, "System\\CurrentControlSet\\Services\\Class\\%s", drv);
    }
}

EXPORT BOOL WINAPI EnumDisplayDevicesA(LPCSTR device, DWORD i, PDISPLAY_DEVICEA d, DWORD flags)
{
    if (!our_display(device) || i || !d || d->cb < sizeof *d - 2 * 128)
        return FALSE;
    DWORD cb = d->cb;
    memset(d, 0, cb < sizeof *d ? cb : sizeof *d);
    d->cb = cb;
    if (device) {
        monitor_device(device, d);
        return TRUE;
    }
    strncpy_(d->DeviceName, DEVICE_NAME, sizeof d->DeviceName);
    strncpy_(d->DeviceString, "VESA display", sizeof d->DeviceString);
    d->StateFlags = DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_VGA_COMPATIBLE;
    char hw[200], drv[64], key[120], desc[128];
    HMODULE a = reg_begin();
    if (!a)
        return TRUE;
    int found = device_keys("Display", hw, sizeof hw, drv, sizeof drv);
    if (found) {
        snprintf_(key, sizeof key, "System\\CurrentControlSet\\Services\\Class\\%s", drv);
        if (reg_str(HKEY_LOCAL_MACHINE, key, "DriverDesc", desc, sizeof desc))
            strncpy_(d->DeviceString, desc, sizeof d->DeviceString);
    }
    reg_end(a);
    if (found && cb >= sizeof *d) {
        strncpy_(d->DeviceID, hw, sizeof d->DeviceID);
        strncpy_(d->DeviceKey, key, sizeof d->DeviceKey);
    }
    return TRUE;
}

static LONG set_mode(int w, int h, int bpp, BOOL test)
{
    LONG (WINAPI *set)(int, int, int, BOOL) = GDI_PROC("GdiSetMode");
    return set ? set(w, h, bpp, test) : DISP_CHANGE_FAILED;
}

/* The effective desktop can come from the driver or W98RW_VIDEO even
 * when there is no registry setting. Keep it across temporary changes.
 * A deferred registry update replaces the target without switching. */
struct desktop_mode { int w, h, bpp; };
static struct desktop_mode pending;

/* DirectDraw has returned the display to GDI. It sends WM_DISPLAYCHANGE
 * and repaints once, after the final desktop mode is in place. */
EXPORT void WINAPI W98RW_UserRestoreDesktop(void)
{
    if (pending.bpp && set_mode(pending.w, pending.h, pending.bpp, FALSE) == DISP_CHANGE_SUCCESSFUL)
        pending.bpp = 0;
}

EXPORT LONG WINAPI ChangeDisplaySettingsA(DEVMODEA *dm, DWORD flags)
{
    wnd_init();
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN), bpp = screen_bpp();
    struct desktop_mode old = { w, h, bpp };
    BOOL reset = !dm;
    /* 3dfx's Glide passes an empty structure while a program's mode is on */
    if (dm && dm->dmSize < FIELD_OFFSET(DEVMODEA, dmDisplayFrequency))
        return DISP_CHANGE_BADMODE;
    if (reset) {
        registry_mode(&w, &h, &bpp);    /* back to the registry's mode */
        flags &= ~CDS_UPDATEREGISTRY;
    } else {
        /* what is not given is the desktop's, not a temporary mode's, and
         * half a size counts as none (SE) */
        const DWORD size = DM_PELSWIDTH | DM_PELSHEIGHT;
        if (pending.bpp) {
            w = pending.w;
            h = pending.h;
            bpp = pending.bpp;
        }
        if ((dm->dmFields & size) == size && dm->dmPelsWidth && dm->dmPelsHeight) {
            w = (int)dm->dmPelsWidth;
            h = (int)dm->dmPelsHeight;
        }
        if ((dm->dmFields & DM_BITSPERPEL) && dm->dmBitsPerPel)
            bpp = (int)dm->dmBitsPerPel;
    }
    if ((flags & CDS_UPDATEREGISTRY) && (flags & CDS_FULLSCREEN))
        return DISP_CHANGE_BADFLAGS;
    BOOL defer = (flags & CDS_NORESET) != 0;
    if (defer && !(flags & CDS_UPDATEREGISTRY))
        return DISP_CHANGE_BADFLAGS;
    if (!scr_bpp)
        scr_bpp = old.bpp;
    LONG r = set_mode(w, h, bpp, defer || (flags & CDS_TEST));
    if (r != DISP_CHANGE_SUCCESSFUL || (flags & CDS_TEST))
        return r;
    if (flags & CDS_UPDATEREGISTRY) {
        char b[32];
        snprintf_(b, sizeof b, "%d,%d", w, h);
        int ok = reg_put_str(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "Resolution", b);
        snprintf_(b, sizeof b, "%d", bpp);
        if (!reg_put_str(HKEY_LOCAL_MACHINE, SETTINGS_KEY, "BitsPerPixel", b) || !ok)
            r = DISP_CHANGE_NOTUPDATED;
    }
    if (defer) {
        if (r == DISP_CHANGE_SUCCESSFUL)
            pending = (struct desktop_mode){ w, h, bpp };
        return r;
    }
    if (reset || ((flags & CDS_UPDATEREGISTRY) && r == DISP_CHANGE_SUCCESSFUL))
        pending.bpp = 0;
    else if (!pending.bpp && (w != old.w || h != old.h || bpp != old.bpp))
        pending = old;
    display_change(w, h, bpp, 1, !reset && (flags & CDS_FULLSCREEN));
    mouse_restore();
    RedrawWindow(GetDesktopWindow(), NULL, NULL, RDW_WHOLE);
    return r;
}

EXPORT LONG WINAPI ChangeDisplaySettingsExA(LPCSTR dev, DEVMODEA *dm, HWND hwnd, DWORD flags, LPVOID lp)
{
    return ChangeDisplaySettingsA(dm, flags);
}

/* The Unicode forms (Wine's tests and newer programs call them): the
 * modes as the ANSI forms give them, the names widened. */
static void widen(WCHAR *to, const char *s, int max)
{
    int i = 0;
    for (; i < max - 1 && s[i]; i++)
        to[i] = (BYTE)s[i];
    to[i] = 0;
}

static void dm_a2w(const DEVMODEA *a, DEVMODEW *w)
{
    memset(w, 0, FIELD_OFFSET(DEVMODEW, dmICMMethod));
    w->dmSize = FIELD_OFFSET(DEVMODEW, dmICMMethod);
    widen(w->dmDeviceName, (const char *)a->dmDeviceName, CCHDEVICENAME);
    w->dmSpecVersion = a->dmSpecVersion;
    w->dmFields = a->dmFields;
    w->dmBitsPerPel = a->dmBitsPerPel;
    w->dmPelsWidth = a->dmPelsWidth;
    w->dmPelsHeight = a->dmPelsHeight;
    w->dmDisplayFlags = a->dmDisplayFlags;
    w->dmDisplayFrequency = a->dmDisplayFrequency;
}

EXPORT BOOL WINAPI EnumDisplaySettingsW(LPCWSTR dev, DWORD mode, DEVMODEW *dm)
{
    DEVMODEA a;
    if (!dm)
        return FALSE;
    memset(&a, 0, sizeof a);
    a.dmSize = sizeof a;
    if (!EnumDisplaySettingsA(NULL, mode, &a))
        return FALSE;
    dm_a2w(&a, dm);
    return TRUE;
}

EXPORT BOOL WINAPI EnumDisplaySettingsExW(LPCWSTR dev, DWORD mode, DEVMODEW *dm, DWORD flags)
{
    return EnumDisplaySettingsW(dev, mode, dm);
}

EXPORT LONG WINAPI ChangeDisplaySettingsW(DEVMODEW *dm, DWORD flags)
{
    DEVMODEA a;
    if (!dm)
        return ChangeDisplaySettingsA(NULL, flags);
    if (dm->dmSize < FIELD_OFFSET(DEVMODEW, dmDisplayFrequency))
        return DISP_CHANGE_BADMODE;
    memset(&a, 0, sizeof a);
    a.dmSize = sizeof a;
    a.dmFields = dm->dmFields;
    a.dmBitsPerPel = dm->dmBitsPerPel;
    a.dmPelsWidth = dm->dmPelsWidth;
    a.dmPelsHeight = dm->dmPelsHeight;
    a.dmDisplayFlags = dm->dmDisplayFlags;
    a.dmDisplayFrequency = dm->dmDisplayFrequency;
    return ChangeDisplaySettingsA(&a, flags);
}

EXPORT LONG WINAPI ChangeDisplaySettingsExW(LPCWSTR dev, DEVMODEW *dm, HWND hwnd, DWORD flags, LPVOID lp)
{
    return ChangeDisplaySettingsW(dm, flags);
}

EXPORT BOOL WINAPI EnumDisplayDevicesW(LPCWSTR device, DWORD i, PDISPLAY_DEVICEW d, DWORD flags)
{
    DISPLAY_DEVICEA a;
    char name[32];
    int n = 0;
    if (!d || d->cb < FIELD_OFFSET(DISPLAY_DEVICEW, DeviceID))
        return FALSE;
    for (; device && device[n] && n < (int)sizeof name - 1; n++)
        name[n] = device[n] < 0x80 ? (char)device[n] : '?';
    name[n] = 0;
    a.cb = sizeof a;
    if (!EnumDisplayDevicesA(device ? name : NULL, i, &a, flags))
        return FALSE;
    DWORD cb = d->cb;
    memset(d, 0, cb < sizeof *d ? cb : sizeof *d);
    d->cb = cb;
    widen(d->DeviceName, a.DeviceName, 32);
    widen(d->DeviceString, a.DeviceString, 128);
    d->StateFlags = a.StateFlags;
    if (cb >= sizeof *d) {
        widen(d->DeviceID, a.DeviceID, 128);
        widen(d->DeviceKey, a.DeviceKey, 128);
    }
    return TRUE;
}

/* ------------------------------------------------------- the monitor */

#define THE_MONITOR ((HMONITOR)0x12340042)
/* One monitor, the screen: a point or rectangle off it has none unless
 * the flags ask for the nearest or the primary one (MONITOR_DEFAULTTONULL
 * is 0); an empty rectangle counts as its top left corner */
static HMONITOR monitor_or_default(int on, DWORD f)
{
    return on || f != MONITOR_DEFAULTTONULL ? THE_MONITOR : NULL;
}
EXPORT HMONITOR WINAPI MonitorFromPoint(POINT p, DWORD f)
{
    return monitor_or_default(p.x >= 0 && p.y >= 0 && p.x < GetSystemMetrics(SM_CXSCREEN) &&
                              p.y < GetSystemMetrics(SM_CYSCREEN), f);
}
EXPORT HMONITOR WINAPI MonitorFromRect(LPCRECT r, DWORD f)
{
    if (!r)
        return monitor_or_default(0, f);
    if (r->right <= r->left || r->bottom <= r->top) {
        POINT p = { r->left, r->top };
        return MonitorFromPoint(p, f);
    }
    RECT screen, both;
    SetRect(&screen, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    return monitor_or_default(IntersectRect(&both, &screen, r), f);
}
EXPORT HMONITOR WINAPI MonitorFromWindow(HWND h, DWORD f)
{
    RECT r;
    if (!IsWindow(h) || !GetWindowRect(h, &r))
        return monitor_or_default(0, f);
    if (IsIconic(h)) {
        WINDOWPLACEMENT wp;
        memset(&wp, 0, sizeof wp);
        wp.length = sizeof wp;
        if (GetWindowPlacement(h, &wp))
            r = wp.rcNormalPosition;
    }
    return MonitorFromRect(&r, f);
}
EXPORT BOOL WINAPI GetMonitorInfoA(HMONITOR m, LPMONITORINFO mi)
{
    if (m != THE_MONITOR || !mi || mi->cbSize < sizeof(MONITORINFO))
        return FALSE;
    SetRect(&mi->rcMonitor, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &mi->rcWork, 0);
    mi->dwFlags = MONITORINFOF_PRIMARY;
    if (mi->cbSize >= sizeof(MONITORINFOEXA))
        strncpy_(((MONITORINFOEXA *)mi)->szDevice, "\\\\.\\Display1", CCHDEVICENAME);
    return TRUE;
}
EXPORT BOOL WINAPI GetMonitorInfoW(HMONITOR m, LPMONITORINFO mi)
{
    if (!mi || mi->cbSize < sizeof(MONITORINFO))
        return FALSE;
    DWORD cb = mi->cbSize;
    MONITORINFOEXA a;
    a.cbSize = sizeof a;
    if (!GetMonitorInfoA(m, (LPMONITORINFO)&a))
        return FALSE;
    memcpy(mi, &a, sizeof(MONITORINFO));
    mi->cbSize = cb;
    if (cb >= sizeof(MONITORINFOEXW))
        widen(((MONITORINFOEXW *)mi)->szDevice, a.szDevice, CCHDEVICENAME);
    return TRUE;
}
EXPORT BOOL WINAPI EnumDisplayMonitors(HDC dc, LPCRECT clip, MONITORENUMPROC fn, LPARAM lp)
{
    RECT r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    return fn ? fn(THE_MONITOR, dc, &r, lp) : FALSE;
}

/* DirectDraw set a display mode of w x h at bpp bits, or gave the display
 * back to GDI (w 0; W98RW_UserScreenRestored follows), or
 * ChangeDisplaySettings set another desktop mode: the screen size for
 * metrics, the desktop window and the mouse, and WM_DISPLAYCHANGE for the
 * top-level windows, as Windows does on a mode change */
int scr_bpp;
EXPORT void WINAPI W98RW_UserDisplayChange(int w, int h, int bpp) { display_change(w, h, bpp, 1, w > 0); }
/* the same with every window's WM_DISPLAYCHANGE posted: for DDRAW giving
 * the screen back while its process ends (DLL_PROCESS_DETACH), when the
 * program's window procedures may be gone with their DLLs */
EXPORT void WINAPI W98RW_UserDisplayChangePosted(int w, int h, int bpp) { display_change(w, h, bpp, 0, 0); }
static int depth_now(void)
{
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return bpp;
}
/* centre: a program's own mode (SetDisplayMode, CDS_FULLSCREEN) puts the
 * pointer in the middle, be it only another depth; the desktop's mode
 * leaves it where it is. Either ends ClipCursor's rectangle. */
void display_change(int w, int h, int bpp, int send, int centre)
{
    wnd_init();
    if (!scr_bpp)
        scr_bpp = depth_now();
    if (w <= 0 || h <= 0) {
        gdi_screen_size(&w, &h);
        bpp = depth_now();
    }
    if (w == scr_w && h == scr_h && bpp == scr_bpp)
        return;
    scr_w = w; scr_h = h; scr_bpp = bpp;
    saves_drop();
    rc_set(&desktop->wr, 0, 0, w, h);
    desktop->cr = desktop->wr;
    mouse_screen(centre);
    /* The calling thread's own windows get it sent, before the mode change
     * returns, as from Windows 98's ChangeDisplaySettings: DirectDraw
     * wrappers (Age of Wonders' DCPACK) raise a flag around their own
     * SetDisplayMode and take a WM_DISPLAYCHANGE that comes without the
     * flag for someone else's change, and leave full screen. The other
     * threads' windows get it posted (no cross-process round trip). */
    HWND own[64];
    int n = 0;
    for (struct wnd *c = desktop->child; c; c = c->next)
        if (send && c->tid == MET() && n < 64)
            own[n++] = c->h;
        else
            post(c->h, WM_DISPLAYCHANGE, (WPARAM)bpp, MAKELPARAM(w, h));
    for (int i = 0; i < n; i++)
        if (W(own[i]))
            SendMessageA(own[i], WM_DISPLAYCHANGE, (WPARAM)bpp, MAKELPARAM(w, h));
}
