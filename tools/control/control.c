/* CONTROL.EXE - the win98rw control panel: display mode, sound device,
 * mouse, drivers, language and keyboard layouts, game controllers,
 * win98rw's own switches (settings.h cpl_opts) and a device manager. One
 * window with a page per section; the settings go to the registry (the
 * running one, saved as SYSTEM.DAT; see settings.h) and, where USER32
 * offers it, take effect at once. Drivers are installed from
 * Windows 95/98 INF files with the code of DRVINST.EXE.
 *
 *   CONTROL [display | sound | mouse | drivers | language | joystick | settings | devices]
 *   CONTROL /T    test: goes through the pages with a timer, changes the
 *                 mouse settings, installs TESTDRV.INF's second device,
 *                 changes the language, the joystick and two win98rw
 *                 settings and puts them back, opens the device manager
 *                 and a device's sheet with a 32-bit provider's page,
 *                 reads the Sound Blaster's resources, disables and
 *                 removes a device of its own, and
 *                 prints CONTROL: PASS to the QEMU debug console
 *   CONTROL /T:H1 ... /T:H5   Device Manager on the shell suite's reboot disk
 *
 * An ordinary Win32 GUI program on KERNEL32, USER32, GDI32 and MSVCRT.
 * Functions a minimal USER32 may lack (EnumDisplaySettings, ChangeDisplay-
 * Settings, SystemParametersInfo, SwapMouseButton, SetDoubleClickTime) are
 * looked up at run time. Standard controls (BUTTON, STATIC, EDIT,
 * LISTBOX) are used, and COMCTL32's tree view and property sheets (loaded
 * at run time); the strings are resources in English and Russian
 * (control.rc), picked by the user's language. The test does not look at
 * the strings, so it works in either.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <prsht.h>
#include <commctrl.h>
#include <commdlg.h>
#include <cfgmgr32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "cplres.h"
#include "../drvinst/install.h"
#include "../drvinst/match.h"
#include "../../common/joy.h"

#define W 590
#define H 380
#define NAV_W 150             /* room for the page icon and the longest name */
#define X0 (NAV_W + 20)
#define STATUS_H 30             /* two lines of the small font */

enum { PG_DISPLAY, PG_SOUND, PG_MOUSE, PG_DRIVERS, PG_LANG, PG_JOY, PG_SET, PG_DEVMGR, NPAGES };
/* the command line's page names (the window shows S_PAGE + page) */
static const char *const page_arg[NPAGES] = { "display", "sound", "mouse", "drivers", "language", "joystick", "settings", "devices" };

enum {
    ID_NAV = 100,               /* + page */
    ID_LIST = 200, ID_LIST2, ID_APPLY, ID_TEST, ID_EDIT, ID_EDIT2, ID_BROWSE, ID_INSTALL, ID_SWAP,
    ID_LANG_EN, ID_LANG_RU, ID_KEY_ALT, ID_KEY_CTRL, ID_KEY_NONE, ID_LAYOUT_RU, ID_RUDDER, ID_JOYSTATE,
    ID_JOYCAL, ID_FIND, ID_GRP_GEN, ID_GRP_ADV, ID_HELP, ID_DEFAULT, ID_VALUE, ID_PROPS, ID_TREE, ID_REMOVE,
    ID_WP_LIST, ID_WP_CENTER, ID_WP_TILE, ID_WP_STRETCH, ID_WP_COLOR,
};
enum { TIMER_TEST = 1, TIMER_JOY = 2 };

static HINSTANCE inst;
static HWND mainwnd, nav[NPAGES], ctl[24], status;
static HFONT font;
static int nctl, page = -1, installed;
static int note = LBN_SELCHANGE;       /* WM_COMMAND's notification (the test's calls: a change) */
static char windir[MAX_PATH];

/* page state */
static struct cpl_display modes[64], cur_mode;
static int nmodes;
#define MAXWP 48
static struct cpl_desktop desk;         /* the wallpaper and background the page shows */
static char wp_path[MAXWP][MAX_PATH];   /* the wallpaper list's files; 0 is (None) */
static int nwp;
static struct cpl_mouse mouse;
#define MAXDEVS 128
static struct cpl_dev devs[MAXDEVS];
static int ndevs;
static struct inf *cur_inf;
static struct drv_model *models;
static int nmodels;
static struct drv_ctx dctx;
static struct hw_dev *hwd;              /* "Find drivers": the devices and their matches */
static int nhwd, findmode;
static char packdir[MAX_PATH];
static struct cpl_lang lang;

/* ---------------------------------------------------------------- helpers */

static FARPROC user_fn(const char *name)
{
    HMODULE u = GetModuleHandleA("USER32.DLL");
    return u ? GetProcAddress(u, name) : NULL;
}

/* a string of control.rc; the last few stay valid */
static const char *T(UINT id)
{
    static char buf[6][256];
    static int next;
    char *b = buf[next++ % 6];
    if (LoadStringA(inst, id, b, sizeof buf[0]) <= 0)
        snprintf(b, sizeof buf[0], "#%u", id);
    return b;
}

static HWND child(const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, mainwnd,
                             (HMENU)(INT_PTR)id, inst, NULL);
    if (c && font)
        SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    return c;
}

static HWND add(const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = child(cls, text, style, x, y, w, h, id);
    if (c && nctl < (int)(sizeof ctl / sizeof ctl[0]))
        ctl[nctl++] = c;
    return c;
}

static HWND label(const char *text, int x, int y, int w)
{
    return add("STATIC", text, SS_LEFT, x, y, w, 18, -1);
}

static HWND item(int id) { return GetDlgItem(mainwnd, id); }

static void say(const char *s) { SetWindowTextA(status, s); }

static void lb_add(int id, const char *s) { SendMessageA(item(id), LB_ADDSTRING, 0, (LPARAM)s); }
static int lb_sel(int id) { return (int)SendMessageA(item(id), LB_GETCURSEL, 0, 0); }
static void lb_set(int id, int i) { SendMessageA(item(id), LB_SETCURSEL, (WPARAM)i, 0); }
static void lb_clear(int id) { SendMessageA(item(id), LB_RESETCONTENT, 0, 0); }

/* The registry is read again before each change, so changes DRVINST or
 * another program made in between are kept. */
static int reg_begin(void)
{
    if (cpl_load(windir) < 0)
        say(T(S_REG_PARTLY));
    return 1;
}

static int reg_end(void)
{
    if (cpl_save(windir)) {
        say(T(S_REG_WRITE));
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- display */

static void add_mode(int w, int h, int bpp)
{
    for (int i = 0; i < nmodes; i++)
        if (modes[i].w == w && modes[i].h == h && modes[i].bpp == bpp)
            return;
    if (nmodes < (int)(sizeof modes / sizeof modes[0]) && bpp >= 4)
        modes[nmodes++] = (struct cpl_display){ w, h, bpp };
}

/* The Display page is also the desktop's Properties (SHELL.EXE's
 * shortcut menu runs CONTROL display): the screen mode, and the wallpaper
 * with its layout and the background colour. The wallpaper list has the
 * .BMP files of the Windows directory, as Windows 98's has, and the one
 * in use; Browse adds another. Apply writes the registry and tells the
 * shell with SPI_SETDESKWALLPAPER and SetSysColors; the mode changes only
 * when another one is selected. */
static void wp_add(const char *path)
{
    for (int i = 1; i < nwp; i++)
        if (!_stricmp(wp_path[i], path))
            return;
    if (nwp >= MAXWP)
        return;
    snprintf(wp_path[nwp], sizeof wp_path[0], "%s", path);
    const char *n = path;
    if (!_strnicmp(path, windir, strlen(windir)) && !strchr(path + strlen(windir), '\\'))
        n = path + strlen(windir);          /* the Windows directory's: the name alone */
    lb_add(ID_WP_LIST, n);
    nwp++;
}

static int wp_find(const char *path)
{
    for (int i = 1; i < nwp; i++)
        if (!_stricmp(wp_path[i], path))
            return i;
    return 0;
}

static void wp_style_show(void)
{
    static const int id[3] = { ID_WP_CENTER, ID_WP_TILE, ID_WP_STRETCH };
    for (int i = 0; i < 3; i++)
        SendMessageA(item(id[i]), BM_SETCHECK, desk.style == i ? BST_CHECKED : BST_UNCHECKED, 0);
}

static void display_page(void)
{
    struct cpl_display cur;
    reg_begin();
    cpl_get_display(&cur);
    cpl_get_desktop(&desk);
    nmodes = 0;
    BOOL (WINAPI *enumds)(LPCSTR, DWORD, DEVMODEA *) =
        (BOOL (WINAPI *)(LPCSTR, DWORD, DEVMODEA *))(void *)user_fn("EnumDisplaySettingsA");
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    if (enumds && enumds(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth && dm.dmBitsPerPel) {
        cur.w = (int)dm.dmPelsWidth;    /* the mode on the screen, not only the registry's */
        cur.h = (int)dm.dmPelsHeight;
        cur.bpp = (int)dm.dmBitsPerPel;
    }
    cur_mode = cur;
    for (DWORD i = 0; enumds && i < 200; i++) {
        memset(&dm, 0, sizeof dm);
        dm.dmSize = sizeof dm;
        if (!enumds(NULL, i, &dm))
            break;
        add_mode((int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmBitsPerPel);
    }
    if (!nmodes) {              /* the VESA modes every target laptop has */
        static const int wh[3][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 } };
        static const int bpp[3] = { 8, 16, 24 };
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++)
                add_mode(wh[i][0], wh[i][1], bpp[k]);
    }
    label(T(S_DSP_LABEL), X0, 12, 380);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 32, 240, 100, ID_LIST);
    char b[MAX_PATH + 8];
    int sel = -1;
    for (int i = 0; i < nmodes; i++) {
        snprintf(b, sizeof b, T(S_DSP_MODE), modes[i].w, modes[i].h, modes[i].bpp);
        lb_add(ID_LIST, b);
        if (modes[i].w == cur.w && modes[i].h == cur.h && modes[i].bpp == cur.bpp)
            sel = i;
    }
    lb_set(ID_LIST, sel);
    snprintf(b, sizeof b, T(S_DSP_NOW), cur.w, cur.h, cur.bpp);
    label(b, X0, 134, 300);
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON, X0 + 260, 32, 140, 26, ID_APPLY);
    add("BUTTON", T(S_WP_COLOR), BS_PUSHBUTTON, X0 + 260, 66, 140, 26, ID_WP_COLOR);

    label(T(S_WP_LABEL), X0, 158, 240);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 178, 240, 112, ID_WP_LIST);
    nwp = 1;
    wp_path[0][0] = 0;
    lb_add(ID_WP_LIST, T(S_WP_NONE));
    WIN32_FIND_DATAA fd;
    snprintf(b, sizeof b, "%s*.BMP", windir);
    HANDLE f = FindFirstFileA(b, &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                snprintf(b, sizeof b, "%s%s", windir, fd.cFileName);
                wp_add(b);
            }
        } while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    if (desk.wallpaper[0])
        wp_add(desk.wallpaper);
    lb_set(ID_WP_LIST, wp_find(desk.wallpaper));
    add("BUTTON", T(S_WP_BROWSE), BS_PUSHBUTTON, X0 + 260, 178, 140, 26, ID_BROWSE);
    label(T(S_WP_HOW), X0 + 260, 212, 140);
    add("BUTTON", T(S_WP_CENTER), BS_RADIOBUTTON | WS_GROUP, X0 + 260, 230, 140, 18, ID_WP_CENTER);
    add("BUTTON", T(S_WP_TILE), BS_RADIOBUTTON, X0 + 260, 250, 140, 18, ID_WP_TILE);
    add("BUTTON", T(S_WP_STRETCH), BS_RADIOBUTTON, X0 + 260, 270, 140, 18, ID_WP_STRETCH);
    wp_style_show();
}

static void wp_browse(void)
{
    HMODULE m = LoadLibraryA("COMDLG32.DLL");
    BOOL (WINAPI *open)(LPOPENFILENAMEA) = m ? (BOOL (WINAPI *)(LPOPENFILENAMEA))(void *)GetProcAddress(m, "GetOpenFileNameA") : NULL;
    if (!open)
        return;
    char filter[128], file[MAX_PATH] = "";
    snprintf(filter, sizeof filter, "%s", T(S_WP_FILTER));
    for (char *p = filter; *p; p++)
        if (*p == '|')
            *p = 0;
    OPENFILENAMEA o;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = mainwnd;
    o.lpstrFilter = filter;
    o.lpstrFile = file;
    o.nMaxFile = sizeof file;
    o.lpstrInitialDir = windir;
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (!open(&o))
        return;
    wp_add(file);
    lb_set(ID_WP_LIST, wp_find(file));
}

static void wp_color(void)
{
    HMODULE m = LoadLibraryA("COMDLG32.DLL");
    BOOL (WINAPI *choose)(LPCHOOSECOLORA) = m ? (BOOL (WINAPI *)(LPCHOOSECOLORA))(void *)GetProcAddress(m, "ChooseColorA") : NULL;
    static COLORREF custom[16];
    if (!choose)
        return;
    CHOOSECOLORA c;
    memset(&c, 0, sizeof c);
    c.lStructSize = sizeof c;
    c.hwndOwner = mainwnd;
    c.rgbResult = (COLORREF)desk.color;
    c.lpCustColors = custom;
    c.Flags = CC_RGBINIT;
    if (choose(&c))
        desk.color = c.rgbResult;
}

static void display_apply(void)
{
    int i = lb_sel(ID_LIST), w = lb_sel(ID_WP_LIST);
    int mode = i >= 0 && i < nmodes &&
               (modes[i].w != cur_mode.w || modes[i].h != cur_mode.h || modes[i].bpp != cur_mode.bpp);
    snprintf(desk.wallpaper, sizeof desk.wallpaper, "%s", w > 0 && w < nwp ? wp_path[w] : "");
    reg_begin();
    if (mode)
        cpl_set_display(&modes[i]);
    cpl_set_desktop(&desk);
    if (!reg_end())
        return;
    /* the shell takes the colour and the picture at once */
    BOOL (WINAPI *setcol)(int, const INT *, const COLORREF *) =
        (BOOL (WINAPI *)(int, const INT *, const COLORREF *))(void *)user_fn("SetSysColors");
    BOOL (WINAPI *spi)(UINT, UINT, PVOID, UINT) =
        (BOOL (WINAPI *)(UINT, UINT, PVOID, UINT))(void *)user_fn("SystemParametersInfoA");
    INT idx = COLOR_BACKGROUND;
    COLORREF rgb = (COLORREF)desk.color;
    if (setcol && GetSysColor(COLOR_BACKGROUND) != rgb)
        setcol(1, &idx, &rgb);
    if (spi)
        spi(SPI_SETDESKWALLPAPER, 0, desk.wallpaper, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    if (!mode) {
        say(T(S_WP_SAVED));
        return;
    }
    LONG (WINAPI *change)(DEVMODEA *, DWORD) =
        (LONG (WINAPI *)(DEVMODEA *, DWORD))(void *)user_fn("ChangeDisplaySettingsA");
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    dm.dmPelsWidth = (DWORD)modes[i].w;
    dm.dmPelsHeight = (DWORD)modes[i].h;
    dm.dmBitsPerPel = (DWORD)modes[i].bpp;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    if (change && change(&dm, CDS_TEST) == DISP_CHANGE_SUCCESSFUL && change(&dm, 0) == DISP_CHANGE_SUCCESSFUL) {
        cur_mode = modes[i];
        say(T(S_DSP_CHANGED));
    } else
        say(T(S_DSP_NEXT));
}

/* ---------------------------------------------------------------- sound */

static void sound_page(void)
{
    reg_begin();
    ndevs = cpl_devices(devs, 64, "MEDIA");
    char pref[96], b[200];
    cpl_get_sound(pref, sizeof pref);
    label(T(S_SND_LABEL), X0, 16, 390);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 38, 370, 140, ID_LIST);
    int sel = ndevs ? 0 : -1;
    for (int i = 0; i < ndevs; i++) {
        snprintf(b, sizeof b, "%s (%s)", devs[i].desc[0] ? devs[i].desc : devs[i].id, devs[i].file);
        lb_add(ID_LIST, b);
        if (pref[0] && !strcmp(pref, devs[i].desc))
            sel = i;
    }
    if (!ndevs)
        lb_add(ID_LIST, T(S_SND_NONE));
    lb_set(ID_LIST, sel);
    add("BUTTON", T(S_SND_USE), BS_PUSHBUTTON, X0, 188, 140, 26, ID_APPLY);
    add("BUTTON", T(S_SND_TEST), BS_PUSHBUTTON, X0 + 150, 188, 110, 26, ID_TEST);
    const char *bl = getenv("BLASTER");
    snprintf(b, sizeof b, "BLASTER=%s", bl ? bl : T(S_SND_NOBLASTER));
    label(b, X0, 226, 390);
}

static void sound_apply(void)
{
    int i = lb_sel(ID_LIST);
    if (i < 0 || i >= ndevs) {
        say(T(S_SND_NOTCHOSEN));
        return;
    }
    reg_begin();
    cpl_set_sound(devs[i].desc);
    if (reg_end())
        say(T(S_SAVED));
}

static void sound_test(void)
{
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    BOOL (WINAPI *play)(LPCSTR, HMODULE, DWORD) =
        mm ? (BOOL (WINAPI *)(LPCSTR, HMODULE, DWORD))(void *)GetProcAddress(mm, "PlaySoundA") : NULL;
    if (play && play("SystemDefault", NULL, 0x10000 /* SND_ALIAS */ | 1 /* SND_ASYNC */))
        say(T(S_SND_PLAYING));
    else {
        MessageBeep(0);
        say(T(S_SND_BEEP));
    }
}

/* ---------------------------------------------------------------- mouse */

static void mouse_swap_text(void)
{
    SetWindowTextA(item(ID_SWAP), T(mouse.swap ? S_MOU_LEFT : S_MOU_RIGHT));
}

static void mouse_page(void)
{
    reg_begin();
    cpl_get_mouse(&mouse);
    label(T(S_MOU_SPEED), X0, 16, 240);
    add("LISTBOX", "", WS_BORDER | LBS_NOTIFY, X0, 38, 160, 60, ID_LIST);
    lb_add(ID_LIST, T(S_MOU_SLOW));
    lb_add(ID_LIST, T(S_MOU_MEDIUM));
    lb_add(ID_LIST, T(S_MOU_FAST));
    lb_set(ID_LIST, mouse.speed < 0 ? 0 : mouse.speed > 2 ? 2 : mouse.speed);
    label(T(S_MOU_DBLCLICK), X0, 112, 240);
    char b[16];
    snprintf(b, sizeof b, "%d", mouse.dblclick);
    add("EDIT", b, WS_BORDER | ES_AUTOHSCROLL, X0, 134, 80, 22, ID_EDIT);
    add("BUTTON", "", BS_PUSHBUTTON, X0, 172, 180, 26, ID_SWAP);
    mouse_swap_text();
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON, X0 + 260, 38, 100, 26, ID_APPLY);
}

static void mouse_apply(void)
{
    char b[16];
    GetWindowTextA(item(ID_EDIT), b, sizeof b);
    int dc = atoi(b);
    if (dc < 100 || dc > 5000) {
        say(T(S_MOU_RANGE));
        return;
    }
    int s = lb_sel(ID_LIST);
    mouse.speed = s < 0 ? 1 : s;
    mouse.dblclick = dc;
    reg_begin();
    cpl_set_mouse(&mouse);
    if (!reg_end())
        return;
    /* at once, where USER32 can */
    BOOL (WINAPI *swap)(BOOL) = (BOOL (WINAPI *)(BOOL))(void *)user_fn("SwapMouseButton");
    BOOL (WINAPI *dct)(UINT) = (BOOL (WINAPI *)(UINT))(void *)user_fn("SetDoubleClickTime");
    BOOL (WINAPI *spi)(UINT, UINT, PVOID, UINT) =
        (BOOL (WINAPI *)(UINT, UINT, PVOID, UINT))(void *)user_fn("SystemParametersInfoA");
    if (swap)
        swap(mouse.swap);
    if (dct)
        dct((UINT)dc);
    if (spi) {
        static const int acc[3][3] = { { 0, 0, 0 }, { 6, 10, 1 }, { 4, 12, 2 } };
        int a[3] = { acc[mouse.speed][0], acc[mouse.speed][1], acc[mouse.speed][2] };
        spi(SPI_SETMOUSE, 0, a, 0);
    }
    say(T(swap && dct ? S_MOU_APPLIED : S_SAVED));
}

/* ---------------------------------------------------------------- drivers */

static void fill_devices(void)
{
    char b[260];
    reg_begin();
    ndevs = cpl_devices(devs, MAXDEVS, NULL);
    lb_clear(ID_LIST);
    for (int i = 0; i < ndevs; i++) {
        snprintf(b, sizeof b, "%s - %s [%s]", devs[i].desc[0] ? devs[i].desc : "?", devs[i].id,
                 devs[i].file[0] ? devs[i].file : T(S_DRV_NOFILE));
        lb_add(ID_LIST, b);
    }
    if (!ndevs)
        lb_add(ID_LIST, T(S_DRV_NONE));
}

static void drivers_page(void)
{
    label(T(S_DRV_INSTALLED_DEVS), X0, 10, 380);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY, X0, 30, 390, 100, ID_LIST);
    fill_devices();
    add("BUTTON", T(S_DRV_PROPS), BS_PUSHBUTTON, X0 + 290, 132, 100, 22, ID_PROPS);
    label(T(S_DRV_INF), X0, 140, 380);
    add("EDIT", "", WS_BORDER | ES_AUTOHSCROLL, X0, 160, 280, 22, ID_EDIT);
    add("BUTTON", T(S_DRV_READ), BS_PUSHBUTTON, X0 + 290, 158, 100, 26, ID_BROWSE);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 190, 390, 64, ID_LIST2);
    add("BUTTON", T(S_DRV_FIND), BS_PUSHBUTTON, X0, 262, 160, 26, ID_FIND);
    add("BUTTON", T(S_DRV_INSTALL), BS_PUSHBUTTON, X0 + 290, 262, 100, 26, ID_INSTALL);
}

static void drop_inf(void);

/* The driver pack (docs/DRIVERPACK.md): C:\DRIVERS on the Windows drive */
static void drivers_find(void)
{
    char b[300];
    drop_inf();
    findmode = 1;
    lb_clear(ID_LIST2);
    snprintf(packdir, sizeof packdir, "%.2s\\DRIVERS", windir[1] == ':' ? windir : "C:");
    if (!hwd)
        hwd = calloc(64, sizeof *hwd);
    if (!hwd)
        return;
    nhwd = hw_scan(hwd, 64);
    reg_begin();
    hw_read_drivers(hwd, nhwd);
    if (drvpack_match(packdir, hwd, nhwd) < 0) {
        nhwd = 0;
        snprintf(b, sizeof b, T(S_DRV_NOPACK), packdir);
        say(b);
        return;
    }
    int found = 0;
    for (int i = 0; i < nhwd; i++) {
        const struct hw_dev *d = &hwd[i];
        found += d->ncand > 0;
        snprintf(b, sizeof b, "%s: %s%s%s%s", d->what, d->ncand ? d->cand[0].desc : T(S_DRV_NOMATCH),
                 d->driver[0] ? " (" : "", d->driver[0] ? T(S_DRV_HAS) : "", d->driver[0] ? ")" : "");
        lb_add(ID_LIST2, b);
    }
    snprintf(b, sizeof b, T(S_DRV_FOUND), packdir, found, nhwd);
    say(b);
}

static void drop_inf(void)
{
    free(models);
    models = NULL;
    nmodels = 0;
    inf_free(cur_inf);
    cur_inf = NULL;
}

static void drivers_read(void)
{
    char path[MAX_PATH], b[300];
    GetWindowTextA(item(ID_EDIT), path, sizeof path);
    drop_inf();
    lb_clear(ID_LIST2);
    memset(&dctx, 0, sizeof dctx);
    dctx.windir = windir;
    dctx.quiet = 1;
    dctx.sep = '\\';
    if (!path[0] || !(cur_inf = drv_open(&dctx, path))) {
        say(T(S_DRV_CANNOT_READ));
        return;
    }
    findmode = 0;
    models = drv_models(cur_inf, &nmodels);
    for (int i = 0; i < nmodels; i++) {
        snprintf(b, sizeof b, "%s: %s (%s)", models[i].mfg, models[i].desc,
                 models[i].nids ? models[i].ids[0] : T(S_DRV_NOID));
        lb_add(ID_LIST2, b);
    }
    lb_set(ID_LIST2, nmodels == 1 ? 0 : -1);
    snprintf(b, sizeof b, T(S_DRV_MODELS), nmodels);
    say(nmodels ? b : T(S_DRV_NOMODELS));
}

static void drivers_install(void)
{
    int i = lb_sel(ID_LIST2);
    char key[100], b[300];
    if (findmode) {
        if (i < 0 || i >= nhwd || !hwd[i].ncand) {
            say(T(S_DRV_CHOOSE));
            return;
        }
        memset(&dctx, 0, sizeof dctx);
        dctx.windir = windir;
        dctx.quiet = 1;
        dctx.sep = '\\';
        const char *err = drvpack_install(&dctx, packdir, &hwd[i], 0, key, sizeof key);
        installed = !err;
        if (err)
            snprintf(b, sizeof b, T(S_DRV_FAILED), err);
        else
            snprintf(b, sizeof b, T(S_DRV_DONE), key, dctx.copied, dctx.missing ? T(S_DRV_MISSING) : "");
        say(b);
        fill_devices();
        return;
    }
    if (!cur_inf || i < 0 || i >= nmodels) {
        say(T(S_DRV_CHOOSE));
        return;
    }
    dctx.missing = dctx.copied = 0;
    const char *err = drv_install(&dctx, &models[i], NULL, key, sizeof key);
    installed = !err;
    if (err)
        snprintf(b, sizeof b, T(S_DRV_FAILED), err);
    else
        snprintf(b, sizeof b, T(S_DRV_DONE), key, dctx.copied, dctx.missing ? T(S_DRV_MISSING) : "");
    say(b);
    fill_devices();
}

/* ------------------------------------------------------ device properties */

/* The Properties of an installed device: a property sheet (COMCTL32) with
 * our General page and the pages of the driver's property page provider,
 * the EnumPropPages value of its driver key ("file,function", Windows 98's
 * device manager convention). A 16-bit provider runs in W16HOST
 * (W16_EnumPropPages; docs/cleanroom/win16-thunks.md, section 9). */
static char gen_text[700], res_text[700], drv_text[900];
static const char *gen_id;              /* the sheet's device */
static int gen_was_disabled, props_restart;
static int props_tick_disable;          /* the test: the General page ticks "Disable" */

/* Keep the candidate separate from the Drivers page until the sheet accepts OK. */
static struct drv_ctx update_ctx;
static struct drv_model *update_models;
static const struct drv_model *pending;
static char update_id[200];

static void drop_update(void)
{
    pending = NULL;
    free(update_models);
    update_models = NULL;
    inf_free(update_ctx.inf);
    memset(&update_ctx, 0, sizeof update_ctx);
}

static void choose_update(HWND h)
{
    char path[MAX_PATH], preview[512];
    int count = 0;
    GetDlgItemTextA(h, 102, path, sizeof path);
    drop_update();
    update_ctx.windir = windir;
    update_ctx.sep = '\\';
    update_ctx.quiet = 1;
    update_ctx.require_files = 1;
    update_ctx.instance = gen_id;
    if (!*path || !drv_open(&update_ctx, path)) {
        SetDlgItemTextA(h, 100, T(S_DRV_CANNOT_READ));
        return;
    }
    update_models = drv_models(update_ctx.inf, &count);
    const char *id = cpl_hardware_id(gen_id);
    /* an enumerated device has several, the best first */
    for (size_t n; id && *id && !pending; id += n + (id[n] == ',')) {
        n = strcspn(id, ",");
        if (!n || n >= sizeof update_id)
            continue;
        snprintf(update_id, sizeof update_id, "%.*s", (int)n, id);
        pending = drv_find(update_models, count, update_id);
    }
    if (!pending) {
        SetDlgItemTextA(h, 100, T(S_DM_MISMATCH));
        return;
    }
    snprintf(preview, sizeof preview, T(S_DM_PENDING), pending->desc, update_id);
    SetDlgItemTextA(h, 100, preview);
}

/* our pages: a static text (id 100, the page's lParam), the General page
 * also the "Disable in this hardware profile" box (101) */
static INT_PTR CALLBACK text_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && LOWORD(wp) == 103 && HIWORD(wp) == BN_CLICKED) {
        choose_update(h);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == 102 && HIWORD(wp) == EN_CHANGE && pending) {
        drop_update();
        SetDlgItemTextA(h, 100, drv_text);
        return TRUE;
    }
    if (m == WM_INITDIALOG) {
        const PROPSHEETPAGEA *p = (const PROPSHEETPAGEA *)lp;
        SetDlgItemTextA(h, 100, (const char *)p->lParam);
        SendDlgItemMessageA(h, 100, WM_SETFONT, (WPARAM)font, 0);
        if (GetDlgItem(h, 102)) {
            SendDlgItemMessageA(h, 102, WM_SETFONT, (WPARAM)font, 0);
            SendDlgItemMessageA(h, 103, WM_SETFONT, (WPARAM)font, 0);
            SendDlgItemMessageA(h, 102, EM_LIMITTEXT, MAX_PATH - 1, 0);
        }
        if (GetDlgItem(h, 101)) {
            SendDlgItemMessageA(h, 101, WM_SETFONT, (WPARAM)font, 0);
            SendDlgItemMessageA(h, 101, BM_SETCHECK, gen_was_disabled || props_tick_disable ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        return TRUE;
    }
    if (m == WM_NOTIFY && ((NMHDR *)lp)->code == (UINT)PSN_APPLY && GetDlgItem(h, 101)) {
        int on = SendDlgItemMessageA(h, 101, BM_GETCHECK, 0, 0) == BST_CHECKED;
        if (on != gen_was_disabled && gen_id) {
            reg_begin();
            if (cpl_set_dev_disabled(gen_id, on) && reg_end())
                props_restart = 1;
        }
        SetWindowLongA(h, DWL_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

/* General has a checkbox, Driver an INF path and an Update button. */
static WORD *tmpl_item(WORD *w, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const char *text)
{
    w = (WORD *)(((UINT_PTR)w + 3) & ~(UINT_PTR)3);
    DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)w;
    it->style = style;
    it->x = x;
    it->y = y;
    it->cx = cx;
    it->cy = cy;
    it->id = id;
    w = (WORD *)(it + 1);
    *w++ = 0xFFFF;
    *w++ = cls;
    w += MultiByteToWideChar(CP_ACP, 0, text, -1, (WCHAR *)w, 80);
    *w++ = 0;                               /* no creation data */
    return w;
}

static const DLGTEMPLATE *page_template(WORD *buf, size_t size, int tab)
{
    memset(buf, 0, size);
    DLGTEMPLATE *t = (DLGTEMPLATE *)buf;
    t->style = WS_CHILD | DS_CONTROL;
    t->cdit = (WORD)(tab == 0 ? 2 : tab == 1 ? 4 : 1);
    t->cx = 220;
    t->cy = 150;
    WORD *w = (WORD *)(t + 1) + 3;          /* no menu, class, title */
    w = tmpl_item(w, WS_CHILD | WS_VISIBLE | SS_LEFT, 7, 7, 206, tab == 2 ? 136 : 118, 100, 0x0082, "");
    if (tab == 0) {
        char caption[100];
        snprintf(caption, sizeof caption, T(S_DM_DISABLE), cpl_profile());
        tmpl_item(w, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 7, 130, 206, 12, 101, 0x0080,
                  caption);
    }
    if (tab == 1) {
        w = tmpl_item(w, WS_CHILD | WS_VISIBLE | SS_LEFT, 7, 130, 18, 12, 104, 0x0082, "INF:");
        w = tmpl_item(w, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                      26, 128, 96, 14, 102, 0x0081, "");
        tmpl_item(w, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                  126, 127, 87, 16, 103, 0x0080, T(S_DM_UPDATE));
    }
    return t;
}

/* CFGMGR32 (loaded at run time) */
typedef CONFIGRET (WINAPI *cm_locate_fn)(PDEVINST, DEVINSTID_A, ULONG);
typedef CONFIGRET (WINAPI *cm_status_fn)(PULONG, PULONG, DEVINST, ULONG);
typedef CONFIGRET (WINAPI *cm_first_lc_fn)(PLOG_CONF, DEVINST, ULONG);
typedef CONFIGRET (WINAPI *cm_next_rd_fn)(PRES_DES, RES_DES, RESOURCEID, PRESOURCEID, ULONG);
typedef CONFIGRET (WINAPI *cm_rd_data_fn)(RES_DES, PVOID, ULONG, ULONG);
static struct {
    cm_locate_fn locate;
    cm_status_fn status;
    cm_first_lc_fn first_lc;
    cm_next_rd_fn next_rd;
    cm_rd_data_fn rd_data;
} cm;

static int cm_load(void)
{
    if (cm.locate)
        return 1;
    HMODULE m = LoadLibraryA("CFGMGR32.DLL");
    if (!m)
        return 0;
    cm.status = (cm_status_fn)(void *)GetProcAddress(m, "CM_Get_DevNode_Status");
    cm.first_lc = (cm_first_lc_fn)(void *)GetProcAddress(m, "CM_Get_First_Log_Conf");
    cm.next_rd = (cm_next_rd_fn)(void *)GetProcAddress(m, "CM_Get_Next_Res_Des");
    cm.rd_data = (cm_rd_data_fn)(void *)GetProcAddress(m, "CM_Get_Res_Des_Data");
    cm.locate = (cm_locate_fn)(void *)GetProcAddress(m, "CM_Locate_DevNodeA");
    return cm.locate && cm.status && cm.first_lc && cm.next_rd && cm.rd_data;
}

/* the device's node in this session, 0 if none */
static DEVINST dev_node(const char *id)
{
    DEVINST dn = 0;
    if (!cm_load() || cm.locate(&dn, (DEVINSTID_A)id, 0) != CR_SUCCESS)
        return 0;
    return dn;
}

/* Windows 98's General page status line */
static const char *dev_status(const struct cpl_dev *d, char *b, int cap)
{
    DEVINST dn = dev_node(d->id);
    ULONG st = 0, pr = 0;
    if (cpl_dev_disabled(d->id) && (!dn || cm.status(&st, &pr, dn, 0) || pr == CM_PROB_DISABLED))
        return T(S_DM_ST_DISABLED);
    if (!dn)
        return T(d->key[0] ? S_DM_ST_NONODE : S_DM_ST_NODRIVER);
    if (cm.status(&st, &pr, dn, 0) != CR_SUCCESS)
        return T(S_DM_ST_NONODE);
    if (!pr)
        return T(S_DM_ST_OK);
    snprintf(b, (size_t)cap, T(S_DM_ST_PROBLEM), (unsigned)pr);
    return b;
}

/* the Resources page: the node's allocated configuration */
static void dev_resources(const struct cpl_dev *d, char *out, int cap)
{
    DEVINST dn = dev_node(d->id);
    LOG_CONF lc = 0;
    int n = 0;
    out[0] = 0;
    if (!dn) {
        snprintf(out, (size_t)cap, "%s", T(S_DM_RES_NONODE));
        return;
    }
    if (cm.first_lc(&lc, dn, ALLOC_LOG_CONF) != CR_SUCCESS) {
        snprintf(out, (size_t)cap, "%s", T(S_DM_RES_NONE));
        return;
    }
    n = snprintf(out, (size_t)cap, "%s\r\n\r\n", T(S_DM_RES_HEAD));
    RES_DES rd = 0, cur = lc;
    RESOURCEID t = 0;
    union { MEM_DES m; IO_DES io; DMA_DES dma; IRQ_DES irq; char b[64]; } u;
    while (n < cap && cm.next_rd(&rd, cur, ResType_All, &t, 0) == CR_SUCCESS) {
        cur = rd;
        memset(&u, 0, sizeof u);
        if (cm.rd_data(rd, &u, sizeof u, 0) != CR_SUCCESS)
            continue;
        switch (t) {
        case ResType_Mem:
            n += snprintf(out + n, (size_t)(cap - n), T(S_DM_RES_MEM), (unsigned long)u.m.MD_Alloc_Base,
                          (unsigned long)u.m.MD_Alloc_End);
            break;
        case ResType_IO:
            n += snprintf(out + n, (size_t)(cap - n), T(S_DM_RES_IO), (unsigned)u.io.IOD_Alloc_Base,
                          (unsigned)u.io.IOD_Alloc_End);
            break;
        case ResType_DMA:
            n += snprintf(out + n, (size_t)(cap - n), T(S_DM_RES_DMA), (unsigned)u.dma.DD_Alloc_Chan);
            break;
        case ResType_IRQ:
            n += snprintf(out + n, (size_t)(cap - n), T(S_DM_RES_IRQ), (unsigned)u.irq.IRQD_Alloc_Num);
            break;
        }
    }
}

/* the Driver page: what DRVINST wrote to the driver key */
static void dev_driver(const struct cpl_dev *d, char *out, int cap)
{
    char files[300];
    if (!d->key[0]) {
        snprintf(out, (size_t)cap, "%s", T(S_DM_DRV_NONE));
        return;
    }
    const char *v[6];
    static const char *const name[6] = { "DriverDesc", "ProviderName", "DriverDate", "InfPath", "InfSection", "MatchingDeviceId" };
    for (int k = 0; k < 6; k++) {
        v[k] = cpl_driver_value(d->key, name[k]);
        if (!v[k] || !*v[k])
            v[k] = "-";
    }
    cpl_driver_files(d->key, files, sizeof files);
    snprintf(out, (size_t)cap, T(S_DM_DRV_TEXT), v[0], v[1], v[2], d->key, v[3], v[4], v[5], files[0] ? files : "-");
}

typedef HPROPSHEETPAGE (WINAPI *cpsp_fn)(LPCPROPSHEETPAGEA);
typedef BOOL (WINAPI *dpsp_fn)(HPROPSHEETPAGE);
typedef INT_PTR (WINAPI *ps_fn)(LPCPROPSHEETHEADERA);
typedef DWORD (WINAPI *dinew_fn)(const char *, const char *, const char *, void **);
typedef int (WINAPI *enum16_fn)(const char *, DWORD, void **, int);
typedef DWORD (WINAPI *done16_fn)(DWORD);
typedef BOOL (WINAPI *enum32_fn)(void *, LPFNADDPROPSHEETPAGE, LPARAM);

/* Shows device i's sheet; returns the number of the providers' pages, -1
 * if no sheet could be made. With autoclose (the test), the sheet closes
 * itself once shown. props_flags: the DEVICE_INFO's Flags afterwards. */
static int show_props(int i, int autoclose);
static void fill_tree(void);
static int props_autoclose;
static DWORD props_flags;
static int update_selected;
enum { TEST_UPDATE = 3, TEST_CANCEL };

static HWND auto_sheet;

/* the test's own buttons, once the sheet is shown: PSCB_INITIALIZED comes
 * before the sheet has a page */
static VOID CALLBACK auto_press(HWND w, UINT m, UINT_PTR id, DWORD t)
{
    (void)w, (void)m, (void)t;
    KillTimer(NULL, id);
    if (props_autoclose == TEST_UPDATE || props_autoclose == TEST_CANCEL) {
        HWND p = (HWND)SendMessageA(auto_sheet, PSM_GETCURRENTPAGEHWND, 0, 0);
        SetDlgItemTextA(p, 102, props_autoclose == TEST_UPDATE ? "C:\\UPDATE\\SBUPDATE.INF" : "C:\\TESTDRV.INF");
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(103, BN_CLICKED), (LPARAM)GetDlgItem(p, 103));
        update_selected = pending != NULL;
    }
    PostMessageA(auto_sheet, WM_COMMAND, props_autoclose == TEST_CANCEL ? IDCANCEL : IDOK, 0);
}

static int CALLBACK sheet_cb(HWND h, UINT m, LPARAM lp)
{
    (void)lp;
    if (m == PSCB_INITIALIZED && props_autoclose) {
        auto_sheet = h;
        SetTimer(NULL, 0, 1, auto_press);
    }
    return 0;
}

#define MAXPAGES 16
#define MAXMODS 4
struct pagelist {
    HPROPSHEETPAGE pages[MAXPAGES + 3];     /* + General, Driver, Resources */
    int n;
    HMODULE mods[MAXMODS];                  /* 32-bit providers, loaded until the sheet closes */
    int nmods;
    dpsp_fn destroy;
};

/* LPFNADDPROPSHEETPAGE for a 32-bit provider */
static BOOL CALLBACK add_page32(HPROPSHEETPAGE hp, LPARAM lp)
{
    struct pagelist *l = (struct pagelist *)lp;
    if (!hp || l->n >= MAXPAGES + 3)
        return FALSE;
    l->pages[l->n++] = hp;
    return TRUE;
}

/* A 32-bit provider ("file,function", function EnumPropPages if none):
 * BOOL EnumPropPages(info, lpfnAddPropSheetPage, lParam) as Windows 98's
 * device manager calls its EnumPropPages32 providers; info is the flat
 * address of the device's DEVICE_INFO (docs/cleanroom/win16-thunks.md,
 * section 9.1). Returns the number of pages it added, -1 if it could not
 * be loaded. */
static int pages32(const char *provider, void *info, struct pagelist *l)
{
    char file[MAX_PATH], func[64], path[MAX_PATH];
    const char *c = strchr(provider, ',');
    size_t n = c ? (size_t)(c - provider) : strlen(provider);
    if (n >= sizeof file || l->nmods >= MAXMODS)
        return -1;
    memcpy(file, provider, n);
    file[n] = 0;
    while (n && file[n - 1] == ' ')
        file[--n] = 0;
    for (c = c ? c + 1 : ""; *c == ' ' || *c == '"'; c++)
        ;
    snprintf(func, sizeof func, "%s", *c ? c : "EnumPropPages");
    for (char *e = func + strlen(func); e > func && (e[-1] == ' ' || e[-1] == '"');)
        *--e = 0;
    HMODULE m = NULL;
    if (strchr(file, '\\') || strchr(file, ':'))
        m = LoadLibraryA(file);
    else {
        static const char *const sub[] = { "SYSTEM\\", "" };
        for (int k = 0; k < 2 && !m; k++) {
            snprintf(path, sizeof path, "%s%s%s", windir, sub[k], file);
            if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
                m = LoadLibraryA(path);
        }
        if (!m)
            m = LoadLibraryA(file);
    }
    enum32_fn fn = m ? (enum32_fn)(void *)GetProcAddress(m, func) : NULL;
    if (!fn) {
        if (m)
            FreeLibrary(m);
        return -1;
    }
    l->mods[l->nmods++] = m;
    int before = l->n;
    if (!fn(info, add_page32, (LPARAM)l)) {          /* FALSE: no sheet from it */
        while (l->n > before)
            l->destroy(l->pages[--l->n]);
    }
    return l->n - before;
}

static int show_props(int i, int autoclose)
{
    props_flags = 0;
    if (i < 0 || i >= ndevs)
        return -1;
    const struct cpl_dev *d = &devs[i];
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    cpsp_fn cpsp = cc ? (cpsp_fn)(void *)GetProcAddress(cc, "CreatePropertySheetPageA") : NULL;
    dpsp_fn dpsp = cc ? (dpsp_fn)(void *)GetProcAddress(cc, "DestroyPropertySheetPage") : NULL;
    ps_fn ps = cc ? (ps_fn)(void *)GetProcAddress(cc, "PropertySheetA") : NULL;
    if (!cpsp || !dpsp || !ps)
        return -1;
    /* the providers, the class's first (Windows 98: the class key's
     * EnumPropPages for its devices' common pages), then the driver's;
     * EnumPropPages names a 16-bit one, EnumPropPages32 a 32-bit one */
    char prov[4][200], shown[420] = "";
    int is32[4], nprov = 0;
    static const char *const vname[2] = { "EnumPropPages", "EnumPropPages32" };
    reg_begin();
    for (int lvl = 0; lvl < 2; lvl++)
        for (int k = 0; k < 2; k++) {
            const char *v = lvl ? cpl_driver_value(d->key, vname[k]) : cpl_class_value(d->cls, vname[k]);
            if (!v || !*v)
                continue;
            snprintf(prov[nprov], sizeof prov[0], "%s", v);
            is32[nprov++] = k;
            snprintf(shown + strlen(shown), sizeof shown - strlen(shown), "%s%s", shown[0] ? "; " : "", v);
        }

    struct pagelist l;
    memset(&l, 0, sizeof l);
    l.destroy = dpsp;
    int drv = 0;
    char st[200];
    snprintf(gen_text, sizeof gen_text, T(S_DRV_GENTEXT), d->desc[0] ? d->desc : "?", d->cls[0] ? d->cls : "-", d->id,
             d->key[0] ? d->key : "-", d->file[0] ? d->file : T(S_DRV_NOFILE), shown[0] ? shown : T(S_DRV_PROPS_NONE),
             dev_status(d, st, sizeof st));
    dev_resources(d, res_text, sizeof res_text);
    dev_driver(d, drv_text, sizeof drv_text);
    gen_id = d->id;
    gen_was_disabled = cpl_dev_disabled(d->id);
    props_restart = 0;
    static WORD tmpl[3][200];
    static const UINT title[3] = { S_DRV_GENERAL, S_DM_DRIVER, S_DM_RESOURCES };
    char *text[3] = { gen_text, drv_text, res_text };
    for (int k = 0; k < 3; k++) {
        PROPSHEETPAGEA g;
        memset(&g, 0, sizeof g);
        g.dwSize = sizeof g;
        g.dwFlags = PSP_DLGINDIRECT | PSP_USETITLE;
        g.hInstance = inst;
        g.pResource = page_template(tmpl[k], sizeof tmpl[k], k);
        g.pszTitle = T(title[k]);
        g.pfnDlgProc = text_proc;
        g.lParam = (LPARAM)text[k];
        if ((l.pages[l.n] = cpsp(&g)))
            l.n++;
    }
    int ours = l.n;

    DWORD cookie = 0;
    done16_fn done = NULL;
    if (nprov) {
        HMODULE w16 = LoadLibraryA("W16HOST.DLL");
        dinew_fn dinew = w16 ? (dinew_fn)(void *)GetProcAddress(w16, "W16_DevInfoNew") : NULL;
        enum16_fn en = w16 ? (enum16_fn)(void *)GetProcAddress(w16, "W16_EnumPropPagesDi") : NULL;
        done = w16 ? (done16_fn)(void *)GetProcAddress(w16, "W16_PropPagesDone") : NULL;
        void *info = NULL;
        cookie = dinew ? dinew(d->id, d->cls, d->desc, &info) : 0;
        for (int k = 0; k < nprov && info; k++) {
            int got = -1;
            if (!is32[k] && en)
                got = en(prov[k], cookie, (void **)(l.pages + l.n), MAXPAGES + 3 - l.n);
            if (got < 0)                    /* not a 16-bit one: try it as a 32-bit one */
                got = pages32(prov[k], info, &l);
            else
                l.n += got;
            if (got > 0)
                drv += got;
        }
    }
    PROPSHEETHEADERA hd;
    memset(&hd, 0, sizeof hd);
    hd.dwSize = sizeof hd;
    hd.dwFlags = PSH_NOAPPLYNOW | PSH_USECALLBACK;
    hd.hwndParent = mainwnd;
    hd.hInstance = inst;
    hd.pszCaption = d->desc[0] ? d->desc : d->id;
    hd.nPages = (UINT)l.n;
    hd.phpage = l.pages;
    hd.pfnCallback = sheet_cb;
    if (autoclose == 1 && l.n > ours)
        hd.nStartPage = (UINT)l.n - 1;      /* the test: the last provider's page is shown */
    if (autoclose == TEST_UPDATE || autoclose == TEST_CANCEL)
        hd.nStartPage = 1;
    props_autoclose = autoclose;
    update_selected = 0;
    INT_PTR result = l.n ? ps(&hd) : -1;
    DWORD fl = cookie && done ? done(cookie) : 0;
    if (props_restart)
        fl |= 0x80;                         /* DI_NEEDRESTART: enabled or disabled */
    gen_id = NULL;
    for (int k = 0; k < l.nmods; k++)
        FreeLibrary(l.mods[k]);
    if (pending && result > 0) {
        const char *err = drv_install(&update_ctx, pending, update_id, NULL, 0);
        if (page == PG_DEVMGR)
            fill_tree();
        else
            fill_devices();
        if (err) {
            char msg[300];
            snprintf(msg, sizeof msg, T(S_DRV_FAILED), err);
            say(msg);
            drop_update();
            return -1;
        }
        fl |= 0x80;
    }
    drop_update();
    if (result < 0)
        return -1;
    props_flags = fl;
    char b[300];
    snprintf(b, sizeof b, T(S_DRV_PROPS_SHOWN), d->desc[0] ? d->desc : d->id, drv);
    say(fl & 0x180 ? T(S_DRV_RESTART) : b);      /* DI_NEEDRESTART, DI_NEEDREBOOT */
    return drv;
}

/* --------------------------------------------------------- device manager */

/* Windows 98's Device Manager view: every device of HKLM\Enum in a tree
 * by class (the class key's description), devices without a driver under
 * "Other devices"; Properties (or a double click) shows the device's
 * sheet as on the Drivers page. */
static HTREEITEM dm_item[MAXDEVS];

static LRESULT tv(UINT m, WPARAM wp, LPARAM lp) { return SendMessageA(item(ID_TREE), m, wp, lp); }

static HTREEITEM tv_add(HTREEITEM parent, const char *text, LPARAM lp)
{
    TVINSERTSTRUCTA is;
    memset(&is, 0, sizeof is);
    is.hParent = parent;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT | TVIF_PARAM;
    is.item.pszText = (char *)text;
    is.item.lParam = lp;
    return (HTREEITEM)tv(TVM_INSERTITEMA, 0, (LPARAM)&is);
}

static int cls_cmp(const void *a, const void *b)
{
    return _stricmp(devs[*(const int *)a].cls, devs[*(const int *)b].cls);
}

static void fill_tree(void)
{
    static int order[MAXDEVS];
    char b[300];
    tv(TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    reg_begin();
    ndevs = cpl_all_devices(devs, MAXDEVS);
    for (int i = 0; i < ndevs; i++) {
        order[i] = i;
        if (!devs[i].key[0])
            devs[i].cls[0] = 0;             /* no driver: Other devices */
    }
    qsort(order, (size_t)ndevs, sizeof order[0], cls_cmp);
    HTREEITEM cnode = NULL;
    for (int k = 0; k < ndevs; k++) {
        const struct cpl_dev *d = &devs[order[k]];
        if (!k || _stricmp(d->cls, devs[order[k - 1]].cls)) {
            const char *desc = d->cls[0] ? cpl_class_value(d->cls, "") : T(S_DM_OTHER);
            cnode = tv_add(TVI_ROOT, desc && *desc ? desc : d->cls, -1);
        }
        snprintf(b, sizeof b, "%s%s", d->desc[0] ? d->desc : d->id, d->key[0] ? "" : T(S_DM_NODRIVER));
        dm_item[order[k]] = tv_add(cnode, b, order[k]);
    }
    for (HTREEITEM h = (HTREEITEM)tv(TVM_GETNEXTITEM, TVGN_ROOT, 0); h; h = (HTREEITEM)tv(TVM_GETNEXTITEM, TVGN_NEXT, (LPARAM)h))
        tv(TVM_EXPAND, TVE_EXPAND, (LPARAM)h);
    snprintf(b, sizeof b, T(S_DM_COUNT), ndevs);
    say(b);
}

/* the device of the tree's selection, -1 for none or a class */
static int dm_sel(void)
{
    TVITEMA it;
    memset(&it, 0, sizeof it);
    it.hItem = (HTREEITEM)tv(TVM_GETNEXTITEM, TVGN_CARET, 0);
    it.mask = TVIF_PARAM;
    if (!it.hItem || !tv(TVM_GETITEMA, 0, (LPARAM)&it))
        return -1;
    return (int)it.lParam;
}

static void devmgr_page(void)
{
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *icc)(void) = cc ? (void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls") : NULL;
    if (icc)
        icc();
    label(T(S_DM_LABEL), X0, 10, 380);
    add(WC_TREEVIEWA, "", WS_BORDER | WS_TABSTOP | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
        X0, 30, 390, 222, ID_TREE);
    add("BUTTON", T(S_DM_REFRESH), BS_PUSHBUTTON, X0, 260, 100, 26, ID_APPLY);
    add("BUTTON", T(S_DM_REMOVE), BS_PUSHBUTTON, X0 + 145, 260, 100, 26, ID_REMOVE);
    add("BUTTON", T(S_DRV_PROPS), BS_PUSHBUTTON, X0 + 290, 260, 100, 26, ID_PROPS);
    fill_tree();
}

/* Remove: the driver as DRVINST /R removes it (the INF's uninstall
 * directives, the driver key, the device's key), or for a device without
 * a driver its key; then the hardware profile's flags. With ask, the user
 * confirms first. 1 if removed. */
static int devmgr_remove(int i, int ask)
{
    char b[400], id[200];
    if (i < 0 || i >= ndevs) {
        say(T(S_DM_PICK));
        return 0;
    }
    const struct cpl_dev *d = &devs[i];
    snprintf(id, sizeof id, "%s", d->id);
    snprintf(b, sizeof b, T(S_DM_CONFIRM), d->desc[0] ? d->desc : d->id);
    if (ask && MessageBoxA(mainwnd, b, T(S_TITLE), MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;
    const char *err = NULL;
    if (d->key[0]) {
        memset(&dctx, 0, sizeof dctx);
        dctx.windir = windir;
        dctx.quiet = 1;
        dctx.sep = '\\';
        err = drv_remove(&dctx, id);
    }
    if (!err) {
        reg_begin();
        cpl_remove_device_keys(id);
        if (!reg_end())
            err = T(S_REG_WRITE);
    }
    fill_tree();
    snprintf(b, sizeof b, err ? T(S_DM_REMOVE_FAILED) : T(S_DM_REMOVED), err ? err : id);
    say(b);
    return !err;
}

static void devmgr_props(void)
{
    int i = dm_sel();
    if (i < 0)
        say(T(S_DM_PICK));
    else
        show_props(i, 0);
}

/* ---------------------------------------------------------------- language */

static void check(int id, int on) { SendMessageA(item(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }
static int checked(int id) { return SendMessageA(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }

static void lang_show(void)
{
    check(ID_LANG_EN, lang.langid != 0x419);
    check(ID_LANG_RU, lang.langid == 0x419);
    check(ID_KEY_ALT, lang.hotkey == CPL_ALTSHIFT);
    check(ID_KEY_CTRL, lang.hotkey == CPL_CTRLSHIFT);
    check(ID_KEY_NONE, lang.hotkey == CPL_NOKEY);
    check(ID_LAYOUT_RU, lang.russian);
}

static void lang_page(void)
{
    char b[100];
    reg_begin();
    cpl_get_lang(&lang);
    label(T(S_LNG_UI), X0, 12, 250);
    add("BUTTON", T(S_LNG_ENGLISH), BS_AUTORADIOBUTTON | WS_GROUP, X0 + 10, 32, 200, 18, ID_LANG_EN);
    add("BUTTON", T(S_LNG_RUSSIAN), BS_AUTORADIOBUTTON, X0 + 10, 52, 200, 18, ID_LANG_RU);
    add("STATIC", T(S_LNG_SWITCH), SS_LEFT | WS_GROUP, X0, 84, 250, 18, -1);
    add("BUTTON", T(S_LNG_ALTSHIFT), BS_AUTORADIOBUTTON | WS_GROUP, X0 + 10, 104, 200, 18, ID_KEY_ALT);
    add("BUTTON", T(S_LNG_CTRLSHIFT), BS_AUTORADIOBUTTON, X0 + 10, 124, 200, 18, ID_KEY_CTRL);
    add("BUTTON", T(S_LNG_NOKEY), BS_AUTORADIOBUTTON, X0 + 10, 144, 200, 18, ID_KEY_NONE);
    add("BUTTON", T(S_LNG_LAYOUT), BS_AUTOCHECKBOX | WS_GROUP, X0, 176, 390, 18, ID_LAYOUT_RU);
    snprintf(b, sizeof b, T(S_LNG_CODEPAGES), lang.acp, lang.oemcp);
    label(b, X0, 208, 390);
    add("STATIC", T(S_LNG_NOTE), SS_LEFT, X0, 234, 390, 32, -1);
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON | WS_GROUP, X0 + 260, 30, 100, 26, ID_APPLY);
    lang_show();
}

static void lang_apply(void)
{
    lang.langid = checked(ID_LANG_RU) ? 0x419 : 0x409;
    lang.hotkey = checked(ID_KEY_CTRL) ? CPL_CTRLSHIFT : checked(ID_KEY_NONE) ? CPL_NOKEY : CPL_ALTSHIFT;
    lang.russian = checked(ID_LAYOUT_RU);
    reg_begin();
    int cp = cpl_set_lang(&lang);
    if (reg_end())
        say(T(cp ? S_LNG_SAVED_CP : S_LNG_SAVED));
}

/* ---------------------------------------------------------------- joystick */

/* joystick 1 of WINMM (looked up at run time: WINMM reads the registry
 * again after joyConfigChanged) */
static MMRESULT (WINAPI *j_pos)(UINT, LPJOYINFOEX);
static MMRESULT (WINAPI *j_changed)(DWORD);
static struct joy_hwconfig joycfg;
static int joycal;                      /* calibration step: 0 none, 1 center, 2 limits */
static DWORD cal_min[4], cal_max[4], cal_center[4];

static void joy_winmm(void)
{
    HMODULE m = LoadLibraryA("WINMM.DLL");
    if (m) {
        j_pos = (MMRESULT (WINAPI *)(UINT, LPJOYINFOEX))(void *)GetProcAddress(m, "joyGetPosEx");
        j_changed = (MMRESULT (WINAPI *)(DWORD))(void *)GetProcAddress(m, "joyConfigChanged");
    }
}

static int joy_read(JOYINFOEX *e, DWORD flags)
{
    memset(e, 0, sizeof *e);
    e->dwSize = sizeof *e;
    e->dwFlags = flags;
    return j_pos && j_pos(0, e) == JOYERR_NOERROR;
}

static void joy_page(void)
{
    reg_begin();
    if (!cpl_get_joy(1, &joycfg))
        memset(&joycfg, 0, sizeof joycfg);
    joycal = 0;
    joy_winmm();
    label(T(S_JOY_LABEL), X0, 12, 250);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 32, 250, 132, ID_LIST);
    lb_add(ID_LIST, T(S_JOY_NONE));
    for (int t = JOY_HW_2A_2B_GENERIC; t <= JOY_HW_4B_FLIGHTYOKETHROTTLE; t++)
        lb_add(ID_LIST, T(S_JOY_TYPE + t - JOY_HW_2A_2B_GENERIC));
    int sel = 0;
    if ((joycfg.usage & JOY_US_PRESENT) && joycfg.type >= JOY_HW_2A_2B_GENERIC &&
        joycfg.type <= JOY_HW_4B_FLIGHTYOKETHROTTLE)
        sel = (int)joycfg.type - JOY_HW_2A_2B_GENERIC + 1;
    lb_set(ID_LIST, sel);
    add("BUTTON", T(S_JOY_RUDDER), BS_AUTOCHECKBOX, X0, 172, 250, 18, ID_RUDDER);
    check(ID_RUDDER, (joycfg.usage & JOY_US_HASRUDDER) != 0);
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON, X0 + 270, 32, 120, 26, ID_APPLY);
    add("BUTTON", T(S_JOY_CAL), BS_PUSHBUTTON, X0 + 270, 66, 120, 26, ID_JOYCAL);
    add("STATIC", "", SS_LEFT, X0, 200, 390, 18, ID_JOYSTATE);
    add("STATIC", "", SS_LEFT, X0, 224, 390, 34, ID_TEST);
    SetTimer(mainwnd, TIMER_JOY, 100, NULL);
}

static void joy_apply(void)
{
    int s = lb_sel(ID_LIST);
    reg_begin();
    if (!cpl_get_joy(1, &joycfg))
        memset(&joycfg, 0, sizeof joycfg);
    if (s <= 0) {
        cpl_set_joy(1, NULL);
        memset(&joycfg, 0, sizeof joycfg);
    } else {
        uint32_t old = joycfg.type;
        joy_config_type(&joycfg, (uint32_t)(JOY_HW_2A_2B_GENERIC + s - 1), checked(ID_RUDDER));
        if (old != joycfg.type)
            joycfg.calflags = 0;        /* another stick: calibrate again */
        cpl_set_joy(1, &joycfg);
    }
    if (!reg_end())
        return;
    if (j_changed)
        j_changed(0);
    say(T(s <= 0 ? S_SAVED : S_JOY_SAVED));
}

/* the calibration button: start, then Next for each step */
static void joy_calibrate(void)
{
    JOYINFOEX e;
    if (!(joycfg.usage & JOY_US_PRESENT)) {
        say(T(S_JOY_NOTSET));
        return;
    }
    if (!joy_read(&e, JOY_RETURNALL | JOY_RETURNRAWDATA)) {
        say(T(S_JOY_UNPLUGGED));
        joycal = 0;
        SetWindowTextA(item(ID_JOYCAL), T(S_JOY_CAL));
        return;
    }
    const DWORD *raw = &e.dwXpos;
    if (joycal == 0) {
        joycal = 1;
        SetWindowTextA(item(ID_TEST), T(S_JOY_CENTER));
        SetWindowTextA(item(ID_JOYCAL), T(S_JOY_NEXT));
        return;
    }
    if (joycal == 1) {
        for (int i = 0; i < 4; i++)
            cal_center[i] = cal_min[i] = cal_max[i] = raw[i];
        joycal = 2;
        SetWindowTextA(item(ID_TEST), T(S_JOY_MOVE));
        return;
    }
    /* the limits seen (the timer widened them) */
    joycal = 0;
    reg_begin();
    cpl_get_joy(1, &joycfg);
    for (int i = 0; i < 4; i++) {
        joycfg.min[i] = cal_min[i];
        joycfg.max[i] = cal_max[i];
        joycfg.center[i] = cal_center[i];
    }
    joycfg.calflags = JOY_ISCAL_XY | ((joycfg.flags & JOY_HWS_HASZ) ? JOY_ISCAL_Z : 0) |
                      ((joycfg.usage & JOY_US_HASRUDDER) || (joycfg.flags & JOY_HWS_HASR) ? JOY_ISCAL_R : 0);
    cpl_set_joy(1, &joycfg);
    SetWindowTextA(item(ID_TEST), "");
    SetWindowTextA(item(ID_JOYCAL), T(S_JOY_CAL));
    if (!reg_end())
        return;
    if (j_changed)
        j_changed(0);
    say(T(S_JOY_DONE));
}

/* the live reading, every 100 ms while the page is shown */
static void joy_tick(void)
{
    JOYINFOEX e;
    char b[160], bt[40];
    if (!(joycfg.usage & JOY_US_PRESENT)) {
        SetWindowTextA(item(ID_JOYSTATE), "");
        return;
    }
    if (!joy_read(&e, JOY_RETURNALL | (joycal ? JOY_RETURNRAWDATA : 0))) {
        SetWindowTextA(item(ID_JOYSTATE), T(S_JOY_UNPLUGGED));
        return;
    }
    if (joycal == 2) {
        const DWORD *raw = &e.dwXpos;
        for (int i = 0; i < 4; i++) {
            if (raw[i] < cal_min[i])
                cal_min[i] = raw[i];
            if (raw[i] > cal_max[i])
                cal_max[i] = raw[i];
        }
    }
    int n = 0;
    bt[0] = 0;
    for (int i = 0; i < 4; i++)
        if (e.dwButtons & (1u << i))
            n += snprintf(bt + n, sizeof bt - (size_t)n, "%d ", i + 1);
    snprintf(b, sizeof b, T(S_JOY_STATE), (unsigned)e.dwXpos, (unsigned)e.dwYpos, (unsigned)e.dwZpos,
             (unsigned)e.dwRpos, n ? bt : T(S_JOY_NOBUTTON));
    SetWindowTextA(item(ID_JOYSTATE), b);
}

/* ------------------------------------------------------- win98rw settings */

static int opt_group, opt_row[64], nopt_rows;    /* the list's rows: indexes of cpl_opts */

static const struct cpl_opt *opt_cur(void)
{
    int i = lb_sel(ID_LIST);
    return i >= 0 && i < nopt_rows ? &cpl_opts[opt_row[i]] : NULL;
}

/* label i of a '|'-separated resource string */
static void opt_label(const struct cpl_opt *o, int i, char *out, int cap)
{
    const char *p = T((UINT)o->str + 2);
    while (p && i-- > 0) {
        p = strchr(p, '|');
        p = p ? p + 1 : NULL;
    }
    const char *e = p ? strchr(p, '|') : NULL;
    if (p)
        snprintf(out, (size_t)cap, "%.*s", (int)(e ? e - p : (int)strlen(p)), p);
    else
        cpl_opt_value(o, i, out, cap);
}

/* what the list shows for a switch's stored value */
static void opt_text(const struct cpl_opt *o, char *out, int cap)
{
    char v[128], l[96];
    int set = cpl_get_opt(o->name, v, sizeof v);
    if (o->kind == OPT_CHOICE) {
        int i = cpl_opt_choice(o, set ? v : NULL);
        if (i < 0)
            snprintf(out, (size_t)cap, "%s", v);
        else {
            opt_label(o, i, l, sizeof l);
            snprintf(out, (size_t)cap, "%s%s", l, i == o->def ? T(S_SET_DEFTAG) : "");
        }
    } else if (o->kind == OPT_NUMBER && !set)
        snprintf(out, (size_t)cap, "%d%s", o->def, T(S_SET_DEFTAG));
    else
        snprintf(out, (size_t)cap, "%s", set ? v : T(S_SET_NOTSET));
}

/* the DOS environment's own W98RW_<name> (GetEnvironmentVariable would
 * also give the registry's) */
static const char *opt_env(const char *name)
{
    size_t l = strlen(name);
    for (const char *e = GetEnvironmentStrings(); e && *e; e += strlen(e) + 1)
        if (!_strnicmp(e, "W98RW_", 6) && !_strnicmp(e + 6, name, l) && e[6 + l] == '=')
            return e + 7 + l;
    return NULL;
}

static void opt_fill(void)
{
    char b[300], v[160];
    int keep = lb_sel(ID_LIST);
    reg_begin();
    lb_clear(ID_LIST);
    nopt_rows = 0;
    for (int i = 0; i < cpl_nopts && nopt_rows < (int)(sizeof opt_row / sizeof opt_row[0]); i++) {
        if (cpl_opts[i].group != opt_group)
            continue;
        opt_text(&cpl_opts[i], v, sizeof v);
        snprintf(b, sizeof b, "%s: %s", T((UINT)cpl_opts[i].str), v);
        lb_add(ID_LIST, b);
        opt_row[nopt_rows++] = i;
    }
    lb_set(ID_LIST, keep >= 0 && keep < nopt_rows ? keep : 0);
}

/* the chosen switch: its help, its choices or its value */
static void opt_show(void)
{
    const struct cpl_opt *o = opt_cur();
    char v[128], l[120];
    if (!o)
        return;
    SetWindowTextA(item(ID_HELP), T((UINT)o->str + 1));
    int set = cpl_get_opt(o->name, v, sizeof v);
    int choice = o->kind == OPT_CHOICE;
    ShowWindow(item(ID_LIST2), choice ? SW_SHOW : SW_HIDE);
    ShowWindow(item(ID_EDIT), choice ? SW_HIDE : SW_SHOW);
    lb_clear(ID_LIST2);
    if (choice) {
        int n = 1;
        for (const char *p = o->values; *p; p++)
            n += *p == '|';
        for (int i = 0; i < n; i++) {
            char lb[100];
            opt_label(o, i, lb, sizeof lb);
            snprintf(l, sizeof l, "%s%s", lb, i == o->def ? T(S_SET_DEFTAG) : "");
            lb_add(ID_LIST2, l);
        }
        lb_set(ID_LIST2, cpl_opt_choice(o, set ? v : NULL));
    } else
        SetWindowTextA(item(ID_EDIT), set ? v : "");
    const char *env = opt_env(o->name);
    if (env) {
        snprintf(l, sizeof l, T(S_SET_ENV), o->name, env);
        say(l);
    } else
        say("");
}

static void settings_page(void)
{
    add("BUTTON", T(S_SET_GENERAL), BS_AUTORADIOBUTTON, X0, 8, 130, 20, ID_GRP_GEN);
    add("BUTTON", T(S_SET_ADVANCED), BS_AUTORADIOBUTTON, X0 + 140, 8, 260, 20, ID_GRP_ADV);
    check(opt_group == OPT_GENERAL ? ID_GRP_GEN : ID_GRP_ADV, 1);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 32, 400, 134, ID_LIST);
    add("STATIC", "", SS_LEFT, X0, 170, 400, 32, ID_HELP);
    label(T(S_SET_VALUE), X0, 206, 200);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 226, 260, 72, ID_LIST2);
    add("EDIT", "", WS_BORDER | ES_AUTOHSCROLL, X0, 226, 260, 22, ID_EDIT);
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON, X0 + 280, 226, 120, 26, ID_APPLY);
    add("BUTTON", T(S_SET_DEFAULT), BS_PUSHBUTTON, X0 + 280, 260, 120, 26, ID_DEFAULT);
    opt_fill();
    opt_show();
}

static void opt_group_set(int g)
{
    if (g == opt_group)
        return;
    opt_group = g;
    lb_clear(ID_LIST);
    opt_fill();
    lb_set(ID_LIST, 0);
    opt_show();
}

/* value 0: the default (the registry value goes) */
static void opt_store(const struct cpl_opt *o, const char *value)
{
    reg_begin();
    cpl_set_opt(o->name, value);
    if (!reg_end())
        return;
    opt_fill();
    opt_show();
    char b[200];
    const char *env = opt_env(o->name);
    if (env)
        snprintf(b, sizeof b, T(S_SET_ENV), o->name, env);
    say(env ? b : T(o->boot ? S_SET_BOOT : S_SET_PROG));
}

static void opt_apply(void)
{
    const struct cpl_opt *o = opt_cur();
    char v[128];
    if (!o) {
        say(T(S_SET_CHOOSE));
        return;
    }
    if (o->kind == OPT_CHOICE) {
        int i = lb_sel(ID_LIST2);
        if (i < 0) {
            say(T(S_SET_CHOOSE));
            return;
        }
        cpl_opt_value(o, i, v, sizeof v);
        opt_store(o, i == o->def ? NULL : v);
        return;
    }
    GetWindowTextA(item(ID_EDIT), v, sizeof v);
    char *s = v;
    while (*s == ' ')
        s++;
    for (char *e = s + strlen(s); e > s && e[-1] == ' ';)
        *--e = 0;
    if (o->kind == OPT_NUMBER && *s) {
        char *end;
        long n = strtol(s, &end, 10);
        if (*end || n < o->lo || n > o->hi) {
            char b[160];
            snprintf(b, sizeof b, T(S_SET_RANGE), o->lo, o->hi, o->def);
            say(b);
            return;
        }
        snprintf(v, sizeof v, "%ld", n);
        s = v;
        if (n == o->def)
            s = NULL;
    }
    opt_store(o, s && *s ? s : NULL);
}

/* ---------------------------------------------------------------- test */

static int test_step;
static struct cpl_lang test_lang;      /* the language settings before the test */
static struct joy_hwconfig test_joy;   /* the joystick before the test */
static int test_had_joy;

static void test_end(int n, const char *what)
{
    char b[160];
    if (n)
        snprintf(b, sizeof b, "CONTROL: FAIL %d: %s\r\n", n, what);
    else
        snprintf(b, sizeof b, "CONTROL: PASS\r\n");
    for (const char *p = b; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    PostQuitMessage(n);
}

static int lb_count(int id) { return (int)SendMessageA(item(id), LB_GETCOUNT, 0, 0); }

static void show_page(int p);
static void command(int id);

/* /T:H1 through /T:H5 run on successive boots of the same disposable disk.
 * No BLASTER override: compare CONFIGMG's allocations with the saved INF. */
static int hardware_step;

static int select_sound(void)
{
    fill_tree();
    for (int i = 0; i < ndevs; i++)
        if (!_stricmp(devs[i].id, "ROOT\\*PNPB003\\0000")) {
            tv(TVM_SELECTITEM, TVGN_CARET, (LPARAM)dm_item[i]);
            return dm_sel();
        }
    return -1;
}

static int sound_binding(int i, int updated)
{
    if (i < 0)
        return 0;
    const struct cpl_dev *d = &devs[i];
    dev_driver(d, drv_text, sizeof drv_text);
    return !_stricmp(d->key, "MEDIA\\0000") && !_stricmp(d->file, updated ? "sbupdate.vxd" : "testvxd.vxd") &&
           strstr(drv_text, updated ? "UpdateSB" : "TestSB") && strstr(drv_text, "*PNPB003");
}

static void test_hardware(void)
{
    int step = hardware_step;
    KillTimer(mainwnd, TIMER_TEST);
    show_page(PG_DEVMGR);
    int i = select_sound();
    if (!sound_binding(i, step != 1))
        return test_end(38, i < 0 ? "sound device missing" : drv_text);
    struct cpl_dev *d = &devs[i];
    ULONG st, problem;
    DEVINST dn = dev_node(d->id);
    if (strcmp(cpl_profile(), step == 3 || step == 4 ? "0002" : "0001") ||
        !dn || cm.status(&st, &problem, dn, 0) || problem != (step == 4 ? CM_PROB_DISABLED : 0) ||
        cpl_dev_disabled(d->id) != (step == 4))
        return test_end(39, "hardware profile status");
    dev_resources(d, res_text, sizeof res_text);
    char summary[300];
    snprintf(summary, sizeof summary, "H06 boot %d profile %s %s %s %s problem %lu\r\n",
             step, cpl_profile(), d->id, d->key, d->file, problem);
    for (const char *p = summary; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    if (step == 4) {
        /* CM_PROB_DISABLED keeps the binding but releases the allocation. */
        if (strcmp(res_text, T(S_DM_RES_NONE)))
            return test_end(40, res_text);
        return test_end(0, "");
    }
    for (const char *p = res_text; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    char irq[80], dma[80], high[80];
    snprintf(irq, sizeof irq, T(S_DM_RES_IRQ), 5u);
    snprintf(dma, sizeof dma, T(S_DM_RES_DMA), 1u);
    snprintf(high, sizeof high, T(S_DM_RES_DMA), 5u);
    if (!strstr(res_text, "0220-022F") || !strstr(res_text, irq) || !strstr(res_text, dma) ||
        !!strstr(res_text, high) != (step != 1) || !!strstr(res_text, "0330-0331") != (step != 1) ||
        !!strstr(res_text, "0388-038B") != (step != 1))
        return test_end(40, res_text);
    if (step <= 2) {
        if (show_props(i, step == 1 ? TEST_UPDATE : TEST_CANCEL) < 0 || !update_selected ||
            !!(props_flags & 0x80) != (step == 1) || !sound_binding(select_sound(), 1))
            return test_end(41, step == 1 ? "update driver" : "cancel update");
    } else if (step == 3) {
        props_tick_disable = 1;
        show_props(i, 2);
        props_tick_disable = 0;
        reg_begin();
        if (!(props_flags & 0x80) || !cpl_dev_disabled(d->id))
            return test_end(42, "second profile disable");
    }
    test_end(0, "");
}

static void test_tick(void)
{
    char b[200];
    struct cpl_mouse m;
    switch (test_step++) {
    case 0:
        show_page(PG_DISPLAY);
        if (nmodes < 1 || lb_count(ID_LIST) != nmodes)
            return test_end(1, "display modes");
        {   /* the wallpaper's layout and the background colour through the
             * page, the mode left as it is; then the user's settings back */
            struct cpl_desktop was = desk, now;
            if (lb_count(ID_WP_LIST) != nwp || nwp < 1)
                return test_end(36, "wallpaper list");
            command(ID_WP_STRETCH);
            desk.color = RGB(10, 20, 30);
            lb_set(ID_WP_LIST, 0);
            command(ID_APPLY);
            cpl_load(windir);
            cpl_get_desktop(&now);
            if (now.style != CPL_WP_STRETCH || now.color != RGB(10, 20, 30) || now.wallpaper[0] ||
                GetSysColor(COLOR_BACKGROUND) != RGB(10, 20, 30))
                return test_end(37, "wallpaper settings not saved");
            reg_begin();
            cpl_set_desktop(&was);
            reg_end();
            INT idx = COLOR_BACKGROUND;
            COLORREF rgb = (COLORREF)was.color;
            SetSysColors(1, &idx, &rgb);
        }
        break;
    case 1:
        show_page(PG_SOUND);
        if (ndevs < 1 || lb_count(ID_LIST) != ndevs)
            return test_end(2, "sound devices from the registry");
        lb_set(ID_LIST, 0);
        command(ID_APPLY);
        break;
    case 2: {
        show_page(PG_MOUSE);
        struct cpl_mouse was = mouse;
        lb_set(ID_LIST, 2);
        SetWindowTextA(item(ID_EDIT), "400");
        command(ID_SWAP);
        command(ID_APPLY);
        cpl_load(windir);
        cpl_get_mouse(&m);
        if (m.speed != 2 || m.dblclick != 400 || m.swap == was.swap)
            return test_end(3, "mouse settings not saved");
        /* the user's settings back: they take effect at once, and the
         * swapped buttons would stay for whatever runs next */
        lb_set(ID_LIST, was.speed);
        snprintf(b, sizeof b, "%d", was.dblclick);
        SetWindowTextA(item(ID_EDIT), b);
        command(ID_SWAP);
        command(ID_APPLY);
        break;
    }
    case 3:
        show_page(PG_DRIVERS);
        SetWindowTextA(item(ID_EDIT), "TESTDRV.INF");
        command(ID_BROWSE);
        if (nmodels != 2 || lb_count(ID_LIST2) != 2)
            return test_end(4, "models of TESTDRV.INF");
        lb_set(ID_LIST2, 1);
        command(ID_INSTALL);
        GetWindowTextA(status, b, sizeof b);
        if (!installed)
            return test_end(5, b);
        if (lb_count(ID_LIST) < 2)
            return test_end(6, "installed devices");
        break;
    case 4:                     /* the language page: change everything */
        show_page(PG_LANG);
        cpl_get_lang(&test_lang);
        if (!checked(test_lang.langid == 0x419 ? ID_LANG_RU : ID_LANG_EN) || checked(ID_LAYOUT_RU) != test_lang.russian)
            return test_end(7, "language page shows the registry");
        lang.langid = test_lang.langid == 0x419 ? 0x409 : 0x419;
        lang.hotkey = test_lang.hotkey == CPL_CTRLSHIFT ? CPL_NOKEY : CPL_CTRLSHIFT;
        lang.russian = !test_lang.russian;
        lang_show();
        command(ID_APPLY);
        cpl_load(windir);
        cpl_get_lang(&lang);
        if (lang.langid == test_lang.langid || lang.hotkey == test_lang.hotkey || lang.russian == test_lang.russian)
            return test_end(8, "language settings not saved");
        break;
    case 5:                     /* and back as they were */
        lang = test_lang;
        lang_show();
        command(ID_APPLY);
        cpl_load(windir);
        cpl_get_lang(&lang);
        if (lang.langid != test_lang.langid || lang.hotkey != test_lang.hotkey || lang.russian != test_lang.russian)
            return test_end(9, "language settings not restored");
        break;
    case 6:                     /* the joystick: a 2-axis, 2-button one with a rudder */
        show_page(PG_JOY);
        test_had_joy = cpl_get_joy(1, &test_joy);
        if (lb_count(ID_LIST) != 11)
            return test_end(10, "joystick types");
        lb_set(ID_LIST, 1);
        check(ID_RUDDER, 1);
        command(ID_APPLY);
        cpl_load(windir);
        {
            struct joy_hwconfig c;
            if (!cpl_get_joy(1, &c) || c.type != JOY_HW_2A_2B_GENERIC || c.nbuttons != 2 ||
                c.usage != (JOY_US_PRESENT | JOY_US_HASRUDDER))
                return test_end(11, "joystick settings not saved");
        }
        break;
    case 7:                     /* and back */
        reg_begin();
        cpl_set_joy(1, test_had_joy ? &test_joy : NULL);
        reg_end();
        if (j_changed)
            j_changed(0);
        cpl_load(windir);
        {
            struct joy_hwconfig c;
            if (cpl_get_joy(1, &c) != test_had_joy)
                return test_end(12, "joystick settings not restored");
        }
        break;
    case 8:                     /* win98rw settings: a number, through the page */
        show_page(PG_SET);
        {
            int n = 0, row = -1;
            char v[32];
            for (int i = 0; i < cpl_nopts; i++)
                if (cpl_opts[i].group == OPT_GENERAL) {
                    if (!strcmp(cpl_opts[i].name, "DMLATENCY"))
                        row = n;
                    n++;
                }
            if (lb_count(ID_LIST) != n || row < 0)
                return test_end(13, "win98rw settings list");
            lb_set(ID_LIST, row);
            command(ID_LIST);
            SetWindowTextA(item(ID_EDIT), "9999");
            command(ID_APPLY);
            if (cpl_load(windir) >= 0 && cpl_get_opt("DMLATENCY", v, sizeof v))
                return test_end(14, "a number out of range was saved");
            SetWindowTextA(item(ID_EDIT), "120");
            command(ID_APPLY);
            cpl_load(windir);
            if (!cpl_get_opt("DMLATENCY", v, sizeof v) || strcmp(v, "120"))
                return test_end(15, "win98rw setting not saved");
            /* KERNEL32 gives it to the DLLs as W98RW_DMLATENCY */
            if (!opt_env("DMLATENCY") && (!GetEnvironmentVariableA("W98RW_DMLATENCY", v, sizeof v) || strcmp(v, "120")))
                return test_end(16, "W98RW_DMLATENCY not read from the registry");
            command(ID_DEFAULT);
            cpl_load(windir);
            if (cpl_get_opt("DMLATENCY", v, sizeof v))
                return test_end(17, "win98rw setting not removed");
        }
        break;
    case 9:                     /* a choice, on the advanced list */
        command(ID_GRP_ADV);
        {
            int row = -1;
            char v[32];
            for (int i = 0; i < nopt_rows; i++)
                if (!strcmp(cpl_opts[opt_row[i]].name, "D3DSPAN"))
                    row = i;
            if (row < 0)
                return test_end(18, "advanced settings list");
            lb_set(ID_LIST, row);
            command(ID_LIST);
            if (lb_count(ID_LIST2) != 2 || lb_sel(ID_LIST2) != 0)
                return test_end(19, "the choices of a setting");
            lb_set(ID_LIST2, 1);
            command(ID_APPLY);
            cpl_load(windir);
            if (!cpl_get_opt("D3DSPAN", v, sizeof v) || strcmp(v, "generic"))
                return test_end(20, "win98rw choice not saved");
            lb_set(ID_LIST2, 0);    /* the default: no value */
            command(ID_APPLY);
            cpl_load(windir);
            if (cpl_get_opt("D3DSPAN", v, sizeof v))
                return test_end(21, "win98rw choice not removed");
            command(ID_GRP_GEN);
        }
        break;
    case 10:                    /* the device manager: the tree, and the sheet of TESTDRV.INF's second
                                   device (installed by step 3) with W32PROP.DLL's 32-bit page */
        show_page(PG_DEVMGR);
        {
            int t = -1;
            if (ndevs < 2 || (int)tv(TVM_GETCOUNT, 0, 0) < ndevs + 1)
                return test_end(22, "device manager tree");
            for (int i = 0; i < ndevs; i++)
                if (!_strnicmp(devs[i].id, "ROOT\\W98RW0001\\", 15))
                    t = i;
            if (t < 0)
                return test_end(23, "the installed test device in the tree");
            tv(TVM_SELECTITEM, TVGN_CARET, (LPARAM)dm_item[t]);
            if (dm_sel() != t)
                return test_end(24, "device manager selection");
            int np = show_props(t, 1);
            if (np < 1 || !(props_flags & 0x80)) {      /* DI_NEEDRESTART from W32PROP's page */
                snprintf(b, sizeof b, "32-bit property page provider: %d page(s), flags %lx", np, (unsigned long)props_flags);
                return test_end(25, b);
            }
        }
        break;
    case 11:                    /* the Resources page's text for the Sound Blaster node (BLASTER=A220 I5 D1) */
        {
            int t = -1;
            for (int i = 0; i < ndevs; i++)
                if (!_stricmp(devs[i].id, "ROOT\\*PNPB003\\0000"))
                    t = i;
            if (t < 0)
                return test_end(26, "the Sound Blaster in the device manager");
            char st[200];
            if (strcmp(dev_status(&devs[t], st, sizeof st), T(S_DM_ST_OK)))
                return test_end(27, dev_status(&devs[t], st, sizeof st));
            dev_resources(&devs[t], res_text, sizeof res_text);
            if (!strstr(res_text, "0220-022F") || !strstr(res_text, ": 05") || !strstr(res_text, ": 01"))
                return test_end(28, res_text);
            dev_driver(&devs[t], drv_text, sizeof drv_text);
            if (!strstr(drv_text, "testvxd.vxd"))
                return test_end(29, drv_text);
        }
        break;
    case 12:                    /* disable a device on its General page (a device of our own, no driver) */
        reg_begin();
        cpl_new_device("ROOT\\W98RWDEL\\0000", "win98rw test device to remove");
        reg_end();
        fill_tree();
        {
            int t = -1;
            for (int i = 0; i < ndevs; i++)
                if (!_stricmp(devs[i].id, "ROOT\\W98RWDEL\\0000"))
                    t = i;
            if (t < 0)
                return test_end(30, "a new device in the device manager");
            props_tick_disable = 1;
            show_props(t, 2);
            props_tick_disable = 0;
            cpl_load(windir);
            if (!cpl_dev_disabled("ROOT\\W98RWDEL\\0000") || !(props_flags & 0x80))
                return test_end(31, "Disable on the General page not saved");
            char st[200];
            if (strcmp(dev_status(&devs[t], st, sizeof st), T(S_DM_ST_DISABLED)))
                return test_end(32, "a disabled device's status");
        }
        break;
    case 13:                    /* and remove it */
        {
            int t = -1;
            for (int i = 0; i < ndevs; i++)
                if (!_stricmp(devs[i].id, "ROOT\\W98RWDEL\\0000"))
                    t = i;
            if (t < 0 || !devmgr_remove(t, 0))
                return test_end(33, "Remove");
            for (int i = 0; i < ndevs; i++)
                if (!_stricmp(devs[i].id, "ROOT\\W98RWDEL\\0000"))
                    return test_end(34, "a removed device still in the tree");
            cpl_load(windir);
            if (cpl_dev_disabled("ROOT\\W98RWDEL\\0000"))
                return test_end(35, "a removed device's flags left");
        }
        break;
    default:
        test_end(0, "");
    }
}

/* ---------------------------------------------------------------- window */

static void show_page(int p)
{
    if (p == page)
        return;
    for (int i = 0; i < nctl; i++)
        DestroyWindow(ctl[i]);
    nctl = 0;
    if (page == PG_JOY)
        KillTimer(mainwnd, TIMER_JOY);
    int old = page;
    page = p;
    if (old >= 0 && old < NPAGES)       /* the page buttons show which one is open */
        InvalidateRect(nav[old], NULL, FALSE);
    InvalidateRect(nav[p], NULL, FALSE);
    say("");
    switch (p) {
    case PG_DISPLAY: display_page(); break;
    case PG_SOUND: sound_page(); break;
    case PG_MOUSE: mouse_page(); break;
    case PG_DRIVERS: drivers_page(); break;
    case PG_LANG: lang_page(); break;
    case PG_JOY: joy_page(); break;
    case PG_SET: settings_page(); break;
    case PG_DEVMGR: devmgr_page(); break;
    }
    char t[100];
    snprintf(t, sizeof t, T(S_TITLE_PAGE), T(S_PAGE + p));
    SetWindowTextA(mainwnd, t);
}

static void command(int id)
{
    if (id >= ID_NAV && id < ID_NAV + NPAGES) {
        show_page(id - ID_NAV);
        return;
    }
    switch (page * 1000 + id) {
    case PG_DISPLAY * 1000 + ID_APPLY: display_apply(); break;
    case PG_DISPLAY * 1000 + ID_BROWSE: wp_browse(); break;
    case PG_DISPLAY * 1000 + ID_WP_COLOR: wp_color(); break;
    case PG_DISPLAY * 1000 + ID_WP_CENTER: desk.style = CPL_WP_CENTER; wp_style_show(); break;
    case PG_DISPLAY * 1000 + ID_WP_TILE: desk.style = CPL_WP_TILE; wp_style_show(); break;
    case PG_DISPLAY * 1000 + ID_WP_STRETCH: desk.style = CPL_WP_STRETCH; wp_style_show(); break;
    case PG_SOUND * 1000 + ID_APPLY: sound_apply(); break;
    case PG_SOUND * 1000 + ID_TEST: sound_test(); break;
    case PG_MOUSE * 1000 + ID_APPLY: mouse_apply(); break;
    case PG_MOUSE * 1000 + ID_SWAP: mouse.swap = !mouse.swap; mouse_swap_text(); break;
    case PG_DRIVERS * 1000 + ID_BROWSE: drivers_read(); break;
    case PG_DRIVERS * 1000 + ID_INSTALL: drivers_install(); break;
    case PG_DRIVERS * 1000 + ID_FIND: drivers_find(); break;
    case PG_DRIVERS * 1000 + ID_PROPS: show_props(lb_sel(ID_LIST), 0); break;
    case PG_DRIVERS * 1000 + ID_LIST:
        if (note == LBN_DBLCLK)
            show_props(lb_sel(ID_LIST), 0);
        break;
    case PG_LANG * 1000 + ID_APPLY: lang_apply(); break;
    case PG_JOY * 1000 + ID_APPLY: joy_apply(); break;
    case PG_JOY * 1000 + ID_JOYCAL: joy_calibrate(); break;
    case PG_SET * 1000 + ID_LIST:
        if (note == LBN_SELCHANGE)
            opt_show();
        break;
    case PG_SET * 1000 + ID_APPLY: opt_apply(); break;
    case PG_SET * 1000 + ID_DEFAULT:
        if (opt_cur())
            opt_store(opt_cur(), NULL);
        break;
    case PG_SET * 1000 + ID_GRP_GEN: opt_group_set(OPT_GENERAL); break;
    case PG_SET * 1000 + ID_GRP_ADV: opt_group_set(OPT_ADVANCED); break;
    case PG_DEVMGR * 1000 + ID_APPLY: fill_tree(); break;
    case PG_DEVMGR * 1000 + ID_PROPS: devmgr_props(); break;
    case PG_DEVMGR * 1000 + ID_REMOVE: devmgr_remove(dm_sel(), 1); break;
    }
}

/* a page button: its icon (control.rc, icons/) and name; the open page's
 * looks pressed */
static void nav_draw(const DRAWITEMSTRUCT *di)
{
    static const int icon[NPAGES] = { IDI_CPL_DISPLAY, IDI_CPL_SOUND, IDI_CPL_MOUSE, IDI_CPL_DRIVERS,
                                      IDI_CPL_LANGUAGE, IDI_CPL_JOY, IDI_CONTROL, IDI_CPL_DEVICES };
    static HICON icons[NPAGES];
    int p = (int)di->CtlID - ID_NAV, down = (di->itemState & ODS_SELECTED) || p == page;
    RECT r = di->rcItem;
    DrawFrameControl(di->hDC, &r, DFC_BUTTON, DFCS_BUTTONPUSH | (down ? DFCS_PUSHED : 0));
    if (!icons[p])
        icons[p] = LoadImageA(inst, MAKEINTRESOURCEA(icon[p]), IMAGE_ICON, 16, 16, LR_SHARED);
    int d = down ? 1 : 0;
    DrawIconEx(di->hDC, r.left + 6 + d, r.top + (r.bottom - r.top - 16) / 2 + d, icons[p], 16, 16, 0, NULL, DI_NORMAL);
    char t[64];
    GetWindowTextA(di->hwndItem, t, sizeof t);
    HGDIOBJ of = SelectObject(di->hDC, font);
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, GetSysColor(COLOR_BTNTEXT));
    RECT tr = { r.left + 27 + d, r.top + d, r.right - 4 + d, r.bottom + d };
    DrawTextA(di->hDC, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (di->itemState & ODS_FOCUS) {
        InflateRect(&r, -4, -4);
        SetBkColor(di->hDC, GetSysColor(COLOR_BTNFACE));
        DrawFocusRect(di->hDC, &r);
    }
    SelectObject(di->hDC, of);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_DRAWITEM:
        if (wp >= ID_NAV && wp < ID_NAV + NPAGES) {
            nav_draw((const DRAWITEMSTRUCT *)lp);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        note = HIWORD(wp);
        command(LOWORD(wp));
        note = LBN_SELCHANGE;
        return 0;
    case WM_NOTIFY:
        if (page == PG_DEVMGR && wp == ID_TREE && ((NMHDR *)lp)->code == NM_DBLCLK && dm_sel() >= 0) {
            devmgr_props();
            return 0;
        }
        break;
    case WM_TIMER:
        if (wp == TIMER_JOY)
            joy_tick();
        else if (hardware_step)
            test_hardware();
        else
            test_tick();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev;
    inst = hi;
    GetModuleFileNameA(NULL, windir, sizeof windir);
    char *s = strrchr(windir, '\\');
    if (s)
        s[1] = 0;
    else
        windir[0] = 0;

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconA(hi, MAKEINTRESOURCEA(IDI_CONTROL));
    wc.lpszClassName = "W98RWControl";
    if (!RegisterClassA(&wc))
        return 1;
    mainwnd = CreateWindowExA(0, wc.lpszClassName, T(S_TITLE),
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                              CW_USEDEFAULT, CW_USEDEFAULT, W, H, NULL, NULL, hi, NULL);
    if (!mainwnd)
        return 1;
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    for (int i = 0; i < NPAGES; i++)
        nav[i] = child("BUTTON", T(S_PAGE + i), BS_OWNERDRAW, 10, 12 + i * 36, NAV_W, 30, ID_NAV + i);
    RECT rc;
    GetClientRect(mainwnd, &rc);
    status = child("STATIC", "", SS_LEFT, 10, rc.bottom - STATUS_H - 4, rc.right - 20, STATUS_H, -1);

    int p = PG_DISPLAY;
    while (cmd && *cmd == ' ')
        cmd++;
    if (cmd && !_strnicmp(cmd, "/T:H", 4) && cmd[4] >= '1' && cmd[4] <= '5')
        hardware_step = cmd[4] - '0';
    if (cmd && (cmd[0] == '/' || cmd[0] == '-') && (cmd[1] | 0x20) == 't')
        SetTimer(mainwnd, TIMER_TEST, 200, NULL);
    for (int i = 0; cmd && i < NPAGES; i++)
        if (!_strnicmp(cmd, page_arg[i], strlen(page_arg[i])))
            p = i;
    show_page(p);
    ShowWindow(mainwnd, show);
    UpdateWindow(mainwnd);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    drop_inf();
    return 0;
}
