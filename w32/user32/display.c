/* USER32.DLL for win98rw: display settings. EnumDisplaySettings lists the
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

static void list_modes(void)
{
    if (ndmodes >= 0)
        return;
    ndmodes = 0;
    HMODULE g = GetModuleHandleA("GDI32.DLL");
    W98RW_DISPMODES get = (W98RW_DISPMODES)(void *)GetProcAddress(g, "W98RW_DispModes");
    W98RW_DISPMODES drv = (W98RW_DISPMODES)(void *)GetProcAddress(g, "W98RW_DispDriverModes");
    static struct w98rw_mode m[96];
    /* A hosted Windows 98 driver: its registry list as Windows 98 gives
     * it, sorted by depth and size, including a mode served by another
     * driver (VGA.DRV at 4 bpp, which needs a restart). */
    int n = drv ? drv(m, 96) : -1;
    if (n >= 0) {
        driver_list = 1;
        for (int i = 0; i < n && i < 96 && ndmodes < MAX_DMODES; i++) {
            dmodes[ndmodes].w = m[i].w; dmodes[ndmodes].h = m[i].h; dmodes[ndmodes].bpp = m[i].bpp;
            ndmodes++;
        }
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
        if (!dup && ndmodes < MAX_DMODES) {
            dmodes[ndmodes].w = m[i].w; dmodes[ndmodes].h = m[i].h; dmodes[ndmodes].bpp = m[i].bpp;
            ndmodes++;
        }
    }
}

static HKEY settings_key(int create)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = a ? (void *)GetProcAddress(a, "RegOpenKeyExA") : NULL;
    LONG (WINAPI *mk)(HKEY, LPCSTR, PHKEY) = a ? (void *)GetProcAddress(a, "RegCreateKeyA") : NULL;
    HKEY k = NULL;
    const char *path = "Config\\0001\\Display\\Settings";
    if (create ? !mk || mk(HKEY_LOCAL_MACHINE, path, &k) : !open || open(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k))
        return NULL;
    return k;
}

static void reg_close(HKEY k)
{
    LONG (WINAPI *close)(HKEY) = (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegCloseKey");
    if (close)
        close(k);
}

static int reg_get(HKEY k, const char *name, char *out, DWORD n)
{
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) =
        (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegQueryValueExA");
    DWORD type = 0, cb = n - 1;
    if (!query || query(k, name, NULL, &type, (BYTE *)out, &cb) || type != REG_SZ)
        return 0;
    out[cb < n ? cb : n - 1] = 0;
    return 1;
}

static int reg_put(HKEY k, const char *name, const char *v)
{
    LONG (WINAPI *set)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD) =
        (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegSetValueExA");
    return set && !set(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)strlen(v) + 1);
}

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
    HKEY k = settings_key(0);
    if (!k)
        return;
    char b[32];
    if (reg_get(k, "Resolution", b, sizeof b)) {
        const char *p = b;
        int a = num(&p), c = 0;
        if (*p == ',') { p++; c = num(&p); }
        if (a >= 320 && c >= 200) { *w = a; *h = c; }
    }
    if (reg_get(k, "BitsPerPixel", b, sizeof b)) {
        const char *p = b;
        int v = num(&p);
        if (v == 8 || v == 16 || v == 24 || v == 32) *bpp = v;
    }
    reg_close(k);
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

/* The display adapter's hardware key (below HKLM\Enum) and driver key
 * (below Services\Class): the Configuration Manager node whose hardware
 * key is of class Display, as the kernel writes it (docs/cleanroom/
 * configmg.md). 0 if there is none. */
static int display_keys(char *hw, DWORD nhw, char *drv, DWORD ndrv)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = a ? (void *)GetProcAddress(a, "RegOpenKeyExA") : NULL;
    LONG (WINAPI *enumk)(HKEY, DWORD, LPSTR, DWORD) = a ? (void *)GetProcAddress(a, "RegEnumKeyA") : NULL;
    HKEY e, k;
    char node[32], path[300], cls[16];
    int found = 0;
    if (!open || !enumk || open(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &e))
        return 0;
    for (DWORD i = 0; !found && i < 512 && !enumk(e, i, node, sizeof node); i++) {
        if (open(e, node, 0, KEY_READ, &k))
            continue;
        int ok = reg_get(k, "HardWareKey", hw, nhw);
        reg_close(k);
        if (!ok || strlen(hw) + 6 >= sizeof path)
            continue;
        strncpy_(path, "Enum\\", sizeof path);
        strncpy_(path + 5, hw, sizeof path - 5);
        if (open(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k))
            continue;
        found = reg_get(k, "Class", cls, sizeof cls) && !stricmp_(cls, "Display") && reg_get(k, "Driver", drv, ndrv);
        reg_close(k);
    }
    reg_close(e);
    return found;
}

/* The one display adapter. As on Windows 98 SE, DeviceString is its
 * driver's description, DeviceID its hardware key and DeviceKey its driver
 * key, and the adapter is VGA compatible (docs/cleanroom/configmg.md). With the
 * adapter's name the call describes its monitor instead: the one Windows 98
 * SE has when none was recognised, "Default Monitor". */
#define MONITOR_KEY "System\\CurrentControlSet\\Services\\Class\\Monitor\\0001"
static void monitor_device(LPCSTR adapter, PDISPLAY_DEVICEA d)
{
    strncpy_(d->DeviceName, adapter, sizeof d->DeviceName);
    strncpy_(d->DeviceName + strlen(d->DeviceName), "\\Monitor1", sizeof d->DeviceName - strlen(d->DeviceName));
    strncpy_(d->DeviceString, "Default Monitor", sizeof d->DeviceString);
    d->StateFlags = DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_VGA_COMPATIBLE;
    if (d->cb >= sizeof *d) {
        strncpy_(d->DeviceID, "MONITOR\\DEFAULT_MONITOR\\0001", sizeof d->DeviceID);
        strncpy_(d->DeviceKey, MONITOR_KEY, sizeof d->DeviceKey);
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
    if (!display_keys(hw, sizeof hw, drv, sizeof drv))
        return TRUE;
    strncpy_(key, "System\\CurrentControlSet\\Services\\Class\\", sizeof key);
    strncpy_(key + strlen(key), drv, sizeof key - strlen(key));
    HMODULE a = GetModuleHandleA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = a ? (void *)GetProcAddress(a, "RegOpenKeyExA") : NULL;
    HKEY k;
    if (open && !open(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k)) {
        if (reg_get(k, "DriverDesc", desc, sizeof desc))
            strncpy_(d->DeviceString, desc, sizeof d->DeviceString);
        reg_close(k);
    }
    if (cb >= sizeof *d) {
        strncpy_(d->DeviceID, hw, sizeof d->DeviceID);
        strncpy_(d->DeviceKey, key, sizeof d->DeviceKey);
    }
    return TRUE;
}

static LONG set_mode(int w, int h, int bpp, BOOL test)
{
    LONG (WINAPI *set)(int, int, int, BOOL) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiSetMode");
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
    BOOL reset = !dm || !dm->dmSize;
    if (reset) {
        registry_mode(&w, &h, &bpp);    /* back to the registry's mode */
        flags &= ~CDS_UPDATEREGISTRY;
    } else {
        if (dm->dmFields & DM_PELSWIDTH) w = (int)dm->dmPelsWidth;
        if (dm->dmFields & DM_PELSHEIGHT) h = (int)dm->dmPelsHeight;
        if ((dm->dmFields & DM_BITSPERPEL) && dm->dmBitsPerPel) bpp = (int)dm->dmBitsPerPel;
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
        HKEY k = settings_key(1);
        char b[32];
        int ok = k != NULL;
        if (k) {
            wsprintfA(b, "%d,%d", w, h);
            ok = reg_put(k, "Resolution", b);
            wsprintfA(b, "%d", bpp);
            ok = reg_put(k, "BitsPerPixel", b) && ok;
            reg_close(k);
        }
        if (!ok)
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
    RedrawWindow(GetDesktopWindow(), NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    return r;
}

EXPORT LONG WINAPI ChangeDisplaySettingsExA(LPCSTR dev, DEVMODEA *dm, HWND hwnd, DWORD flags, LPVOID lp)
{
    return ChangeDisplaySettingsA(dm, flags);
}

/* The Unicode forms (Wine's tests and newer programs call them): the
 * modes as the ANSI forms give them, the names widened. */
static void dm_a2w(const DEVMODEA *a, DEVMODEW *w)
{
    memset(w, 0, FIELD_OFFSET(DEVMODEW, dmICMMethod));
    w->dmSize = FIELD_OFFSET(DEVMODEW, dmICMMethod);
    for (int i = 0; i < CCHDEVICENAME && a->dmDeviceName[i]; i++)
        w->dmDeviceName[i] = a->dmDeviceName[i];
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
    if (!dm || !dm->dmSize)
        return ChangeDisplaySettingsA(NULL, flags);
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
    for (int k = 0; k < 32 && a.DeviceName[k]; k++)
        d->DeviceName[k] = (BYTE)a.DeviceName[k];
    for (int k = 0; k < 128 && a.DeviceString[k]; k++)
        d->DeviceString[k] = (BYTE)a.DeviceString[k];
    d->StateFlags = a.StateFlags;
    if (cb >= sizeof *d)
        for (int k = 0; k < 128; k++) {
            d->DeviceID[k] = (BYTE)a.DeviceID[k];
            d->DeviceKey[k] = (BYTE)a.DeviceKey[k];
        }
    return TRUE;
}
