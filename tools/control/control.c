/* CONTROL.EXE - the win98rw control panel: display mode, sound device,
 * mouse, drivers, language and keyboard layouts. One window with a page per section; the settings go
 * to the registry (the running one, saved as SYSTEM.DAT; see settings.h) and,
 * where USER32 offers it, take effect at once. Drivers are installed from
 * Windows 95/98 INF files with the code of DRVINST.EXE.
 *
 *   CONTROL [display | sound | mouse | drivers | language]
 *   CONTROL /T    test: goes through the pages with a timer, changes the
 *                 mouse settings, installs TESTDRV.INF's second device,
 *                 changes the language settings and puts them back, and
 *                 prints CONTROL: PASS to the QEMU debug console
 *
 * An ordinary Win32 GUI program on KERNEL32, USER32, GDI32 and MSVCRT.
 * Functions a minimal USER32 may lack (EnumDisplaySettings, ChangeDisplay-
 * Settings, SystemParametersInfo, SwapMouseButton, SetDoubleClickTime) are
 * looked up at run time. Only standard controls (BUTTON, STATIC, EDIT,
 * LISTBOX) are used; the strings are resources in English and Russian
 * (control.rc), picked by the user's language. The test does not look at
 * the strings, so it works in either.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "cplres.h"
#include "../drvinst/install.h"

#define W 560
#define H 380
#define NAV_W 120
#define X0 (NAV_W + 20)
#define STATUS_H 30             /* two lines of the small font */

enum { PG_DISPLAY, PG_SOUND, PG_MOUSE, PG_DRIVERS, PG_LANG, NPAGES };
/* the command line's page names (the window shows S_PAGE + page) */
static const char *const page_arg[NPAGES] = { "display", "sound", "mouse", "drivers", "language" };

enum {
    ID_NAV = 100,               /* + page */
    ID_LIST = 200, ID_LIST2, ID_APPLY, ID_TEST, ID_EDIT, ID_EDIT2, ID_BROWSE, ID_INSTALL, ID_SWAP,
    ID_LANG_EN, ID_LANG_RU, ID_KEY_ALT, ID_KEY_CTRL, ID_KEY_NONE, ID_LAYOUT_RU,
};

static HINSTANCE inst;
static HWND mainwnd, nav[NPAGES], ctl[24], status;
static HFONT font;
static int nctl, page = -1, installed;
static char windir[MAX_PATH];

/* page state */
static struct cpl_display modes[64];
static int nmodes;
static struct cpl_mouse mouse;
static struct cpl_dev devs[64];
static int ndevs;
static struct inf *cur_inf;
static struct drv_model *models;
static int nmodels;
static struct drv_ctx dctx;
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

static void display_page(void)
{
    struct cpl_display cur;
    reg_begin();
    cpl_get_display(&cur);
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
    label(T(S_DSP_LABEL), X0, 16, 380);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 38, 240, 200, ID_LIST);
    char b[64];
    int sel = -1;
    for (int i = 0; i < nmodes; i++) {
        snprintf(b, sizeof b, T(S_DSP_MODE), modes[i].w, modes[i].h, modes[i].bpp);
        lb_add(ID_LIST, b);
        if (modes[i].w == cur.w && modes[i].h == cur.h && modes[i].bpp == cur.bpp)
            sel = i;
    }
    lb_set(ID_LIST, sel);
    snprintf(b, sizeof b, T(S_DSP_NOW), cur.w, cur.h, cur.bpp);
    label(b, X0, 248, 300);
    add("BUTTON", T(S_APPLY), BS_PUSHBUTTON, X0 + 260, 38, 100, 26, ID_APPLY);
}

static void display_apply(void)
{
    int i = lb_sel(ID_LIST);
    if (i < 0 || i >= nmodes) {
        say(T(S_DSP_CHOOSE));
        return;
    }
    reg_begin();
    cpl_set_display(&modes[i]);
    if (!reg_end())
        return;
    LONG (WINAPI *change)(DEVMODEA *, DWORD) =
        (LONG (WINAPI *)(DEVMODEA *, DWORD))(void *)user_fn("ChangeDisplaySettingsA");
    DEVMODEA dm;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    dm.dmPelsWidth = (DWORD)modes[i].w;
    dm.dmPelsHeight = (DWORD)modes[i].h;
    dm.dmBitsPerPel = (DWORD)modes[i].bpp;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    if (change && change(&dm, CDS_TEST) == DISP_CHANGE_SUCCESSFUL && change(&dm, 0) == DISP_CHANGE_SUCCESSFUL)
        say(T(S_DSP_CHANGED));
    else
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
    ndevs = cpl_devices(devs, 64, NULL);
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
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | WS_HSCROLL, X0, 30, 390, 100, ID_LIST);
    fill_devices();
    label(T(S_DRV_INF), X0, 140, 380);
    add("EDIT", "", WS_BORDER | ES_AUTOHSCROLL, X0, 160, 280, 22, ID_EDIT);
    add("BUTTON", T(S_DRV_READ), BS_PUSHBUTTON, X0 + 290, 158, 100, 26, ID_BROWSE);
    add("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY, X0, 190, 390, 64, ID_LIST2);
    add("BUTTON", T(S_DRV_INSTALL), BS_PUSHBUTTON, X0 + 290, 262, 100, 26, ID_INSTALL);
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
    if (!cur_inf || i < 0 || i >= nmodels) {
        say(T(S_DRV_CHOOSE));
        return;
    }
    char key[100], b[300];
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

/* ---------------------------------------------------------------- test */

static int test_step;
static struct cpl_lang test_lang;      /* the language settings before the test */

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

static void test_tick(void)
{
    char b[200];
    struct cpl_mouse m;
    switch (test_step++) {
    case 0:
        show_page(PG_DISPLAY);
        if (nmodes < 1 || lb_count(ID_LIST) != nmodes)
            return test_end(1, "display modes");
        break;
    case 1:
        show_page(PG_SOUND);
        if (ndevs < 1 || lb_count(ID_LIST) != ndevs)
            return test_end(2, "sound devices from the registry");
        lb_set(ID_LIST, 0);
        command(ID_APPLY);
        break;
    case 2:
        show_page(PG_MOUSE);
        lb_set(ID_LIST, 2);
        SetWindowTextA(item(ID_EDIT), "400");
        command(ID_SWAP);
        command(ID_APPLY);
        cpl_load(windir);
        cpl_get_mouse(&m);
        if (m.speed != 2 || m.dblclick != 400 || !m.swap)
            return test_end(3, "mouse settings not saved");
        break;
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
    page = p;
    say("");
    switch (p) {
    case PG_DISPLAY: display_page(); break;
    case PG_SOUND: sound_page(); break;
    case PG_MOUSE: mouse_page(); break;
    case PG_DRIVERS: drivers_page(); break;
    case PG_LANG: lang_page(); break;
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
    case PG_SOUND * 1000 + ID_APPLY: sound_apply(); break;
    case PG_SOUND * 1000 + ID_TEST: sound_test(); break;
    case PG_MOUSE * 1000 + ID_APPLY: mouse_apply(); break;
    case PG_MOUSE * 1000 + ID_SWAP: mouse.swap = !mouse.swap; mouse_swap_text(); break;
    case PG_DRIVERS * 1000 + ID_BROWSE: drivers_read(); break;
    case PG_DRIVERS * 1000 + ID_INSTALL: drivers_install(); break;
    case PG_LANG * 1000 + ID_APPLY: lang_apply(); break;
    }
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        command(LOWORD(wp));
        return 0;
    case WM_TIMER:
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
        nav[i] = child("BUTTON", T(S_PAGE + i), BS_PUSHBUTTON, 10, 12 + i * 36, NAV_W, 30, ID_NAV + i);
    RECT rc;
    GetClientRect(mainwnd, &rc);
    status = child("STATIC", "", SS_LEFT, 10, rc.bottom - STATUS_H - 4, rc.right - 20, STATUS_H, -1);

    int p = PG_DISPLAY;
    while (cmd && *cmd == ' ')
        cmd++;
    if (cmd && (cmd[0] == '/' || cmd[0] == '-') && (cmd[1] | 0x20) == 't')
        SetTimer(mainwnd, 1, 200, NULL);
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
