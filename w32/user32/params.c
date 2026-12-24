/* USER32.DLL for win98rw: the system's settings: SystemParametersInfo,
 * GetSystemMetrics and the calls that change one of them alone
 * (SetDoubleClickTime, SwapMouseButton). The settings are one set for all
 * programs (USER32's data is shared). They come from HKCU\Control Panel at
 * the first question and go back there when a program asks for it
 * (SPIF_UPDATEINIFILE), under the names and in the form Windows 98 keeps
 * them in: sizes as twips below zero ("-270" is 18 pixels), fonts as a
 * 16-bit LOGFONT with the height in points. What each action answers was
 * measured on Windows 98 SE: docs/testing/win32.md#system-parameters.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* the sizes of Windows 98's structures: a program built for a later
 * Windows asks for more and is refused, as there */
#define NCM_SIZE 340
#define ICM_SIZE 76

#define DESKTOP_KEY "Control Panel\\Desktop"
#define METRICS_KEY "Control Panel\\Desktop\\WindowMetrics"
#define MOUSE_KEY "Control Panel\\Mouse"
#define KEYBOARD_KEY "Control Panel\\Keyboard"
#define SOUND_KEY "Control Panel\\Sound"
#define DISPLAY_KEY "Display\\Settings"         /* of HKEY_CURRENT_CONFIG */

/* the fonts and the smallest sizes are 8 points (11 pixels) here: the
 * reference has 4 and 6 for small titles and icons, but draws them with
 * MS Sans Serif's smallest bitmap, which is 8 */
#define GUI_FONT(weight) { -11, 0, 0, 0, weight, 0, 0, 0, 0, 0, 0, 0, 0, "MS Sans Serif" }

static struct {
    int border, scroll_w, scroll_h, cap_w, cap_h, smcap_w, smcap_h, menu_w, menu_h;
    LOGFONTA cap_font, smcap_font, menu_font, status_font, message_font, icon_font;
    int icon_x, icon_y, icon_wrap;
    MINIMIZEDMETRICS min;
    int animate;
    int beep, key_speed, key_delay;
    int saver_ms;                       /* seconds; below zero while the screen saver is off */
    int drop_right, dbl_w, dbl_h, dbl_ms, swap, drag_w, drag_h;
    int wheel, menu_delay, trails, mouse_speed;
    u32 prefs;                          /* UserPreferencemask */
    int fg_lock, track_ms, flashes;
    int drag_full;                      /* -1: not in the registry */
} par = {
    1, 16, 16, 18, 18, 13, 15, 18, 18,
    GUI_FONT(FW_BOLD), GUI_FONT(FW_NORMAL), GUI_FONT(FW_NORMAL), GUI_FONT(FW_NORMAL), GUI_FONT(FW_NORMAL), GUI_FONT(FW_NORMAL),
    75, 75, 1,
    { sizeof(MINIMIZEDMETRICS), 154, 0, 0, ARW_HIDE },
    .beep = 1, .key_speed = 31, .key_delay = 1,
    .dbl_w = 4, .dbl_h = 4, .dbl_ms = 500, .drag_w = 2, .drag_h = 2,
    .wheel = 3, .mouse_speed = 10, .prefs = 0x20, .fg_lock = 200000, .flashes = 3, .drag_full = -1,
};

/* ---------------------------------------------------------- the registry */

static struct {
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
    LONG (WINAPI *create)(HKEY, LPCSTR, PHKEY);
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    LONG (WINAPI *set)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
    LONG (WINAPI *close)(HKEY);
} reg;

/* ADVAPI32, for this call: the caller frees the library */
static HMODULE reg_begin(void)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (a && !reg.close) {
        reg.open = (void *)GetProcAddress(a, "RegOpenKeyExA");
        reg.create = (void *)GetProcAddress(a, "RegCreateKeyA");
        reg.query = (void *)GetProcAddress(a, "RegQueryValueExA");
        reg.set = (void *)GetProcAddress(a, "RegSetValueExA");
        reg.close = (void *)GetProcAddress(a, "RegCloseKey");
    }
    return a;
}

static HKEY key_root(const char *key) { return key[0] == 'D' ? HKEY_CURRENT_CONFIG : HKEY_CURRENT_USER; }

/* a value of key: its size, -1 if there is none */
static int reg_get(const char *key, const char *name, DWORD *type, void *b, DWORD cb)
{
    HKEY k;
    if (reg.open(key_root(key), key, 0, KEY_READ, &k))
        return -1;
    LONG e = reg.query(k, name, NULL, type, b, &cb);
    reg.close(k);
    return e ? -1 : (int)cb;
}

static int reg_text(const char *key, const char *name, char *b, int cap)
{
    DWORD type;
    int n = reg_get(key, name, &type, b, (DWORD)cap - 1);
    if (n < 0 || type != REG_SZ)
        return 0;
    b[n] = 0;
    return b[0] != 0;
}

static int number(const char *s)
{
    int neg = *s == '-', v = 0;
    for (s += neg; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + *s - '0';
    return neg ? -v : v;
}

static void reg_int(const char *key, const char *name, int *v)
{
    char b[32];
    if (reg_text(key, name, b, sizeof b))
        *v = number(b);
}

static void reg_put(const char *key, const char *name, DWORD type, const void *b, DWORD cb)
{
    HKEY k;
    HMODULE a = reg_begin();
    if (!a)
        return;
    if (!reg.create(key_root(key), key, &k)) {
        reg.set(k, name, 0, type, b, cb);
        reg.close(k);
    }
    FreeLibrary(a);
}

static void put_text(const char *key, const char *name, const char *s)
{
    reg_put(key, name, REG_SZ, s, (DWORD)strlen(s) + 1);
}

static void put_int(const char *key, const char *name, int v)
{
    char b[16];
    snprintf_(b, sizeof b, "%d", v);
    put_text(key, name, b);
}

/* sizes: twips below zero, or pixels */
#define TWIPS 15                        /* of a pixel, at 96 to the inch */
static void reg_size(const char *name, int *v)
{
    reg_int(METRICS_KEY, name, v);
    if (*v < 0)
        *v = -*v / TWIPS;
}
static void put_size(const char *name, int v) { put_int(METRICS_KEY, name, -v * TWIPS); }

/* a font as 16-bit Windows has it; a height below zero is that of the
 * characters, kept in points above zero */
#pragma pack(push, 1)
struct font16 { short height, width, escapement, orientation, weight; BYTE b[8]; char face[LF_FACESIZE]; };
#pragma pack(pop)

static void reg_font(const char *name, LOGFONTA *f)
{
    struct font16 g;
    DWORD type;
    if (reg_get(METRICS_KEY, name, &type, &g, sizeof g) != sizeof g || type != REG_BINARY)
        return;
    f->lfHeight = g.height > 0 ? -((g.height * 96 + 36) / 72) : g.height;
    f->lfWidth = g.width;
    f->lfEscapement = g.escapement;
    f->lfOrientation = g.orientation;
    f->lfWeight = g.weight;
    memcpy(&f->lfItalic, g.b, sizeof g.b);
    memcpy(f->lfFaceName, g.face, LF_FACESIZE);
    f->lfFaceName[LF_FACESIZE - 1] = 0;
}

static void put_font(const char *name, const LOGFONTA *f)
{
    struct font16 g;
    memset(&g, 0, sizeof g);
    g.height = (short)(f->lfHeight < 0 ? (-f->lfHeight * 72 + 48) / 96 : f->lfHeight);
    g.width = (short)f->lfWidth;
    g.escapement = (short)f->lfEscapement;
    g.orientation = (short)f->lfOrientation;
    g.weight = (short)f->lfWeight;
    memcpy(g.b, &f->lfItalic, sizeof g.b);
    lstrcpynA(g.face, f->lfFaceName, LF_FACESIZE);
    reg_put(METRICS_KEY, name, REG_BINARY, &g, sizeof g);
}

static void reg_bits(const char *name, void *v)
{
    DWORD type, d;
    if (reg_get(DESKTOP_KEY, name, &type, &d, sizeof d) == sizeof d && (type == REG_BINARY || type == REG_DWORD))
        *(DWORD *)v = d;
}

/* --------------------------------------------- what may not be too small */

#define FONTS 3                         /* 0: the title's, 1: the small title's, 2: the menu's */
static HFONT fonts[FONTS + 1];          /* 3: the message font */
static struct { int height, lead, ave; } fsize[FONTS];     /* height 0: not measured yet */

static const LOGFONTA *font_of(int i)
{
    return i == 0 ? &par.cap_font : i == 1 ? &par.smcap_font : i == 2 ? &par.menu_font : &par.message_font;
}

static HFONT font(int i)
{
    if (!fonts[i])
        fonts[i] = CreateFontIndirectA(font_of(i));
    return fonts[i] ? fonts[i] : GetStockObject(DEFAULT_GUI_FONT);
}
HFONT caption_font(int small) { return font(small != 0); }
HFONT menu_font(void) { return font(2); }
HFONT message_font(void) { return font(3); }

static void fonts_drop(void)
{
    for (int i = 0; i <= FONTS; i++) {
        HFONT f = fonts[i];
        fonts[i] = NULL;
        if (f)
            DeleteObject(f);
    }
    memset(fsize, 0, sizeof fsize);
    menu_font_changed();
}

static LOGFONTA title;                  /* the standard title font */
static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

/* In a call the program's own code made, with nothing begun (USER_WAITS):
 * the letters font_measure is about to ask the title font for */
void title_font_ahead(void)
{
    if (!fsize[0].height)
        gdi_text_ahead(NULL, letters, sizeof letters - 1);
}

static void font_measure(int i)
{
    TEXTMETRICA tm;
    HDC dc;
    if (fsize[i].height || !(dc = CreateCompatibleDC(NULL)))
        return;
    HGDIOBJ o = SelectObject(dc, font(i));
    if (GetTextMetricsA(dc, &tm)) {
        fsize[i].lead = tm.tmExternalLeading;
        /* of the letters, by their widths and not by the font's own word;
         * only the title's is asked for (SM_CXMIN) */
        SIZE s;
        if (!i && GetTextExtentPoint32A(dc, letters, sizeof letters - 1, &s))
            fsize[i].ave = (s.cx / 26 + 1) / 2;
        fsize[i].height = tm.tmHeight;
    }
    SelectObject(dc, o);
    DeleteDC(dc);
}

/* a title and a menu bar hold their text, and nothing is narrower than 8 */
static void sizes_fit(void)
{
    for (int i = 0; i < FONTS; i++)
        font_measure(i);
    par.border = imin(imax(par.border, 1), 50);
    par.scroll_w = imax(par.scroll_w, 8);
    par.scroll_h = imax(par.scroll_h, 8);
    par.cap_w = imax(par.cap_w, 8);
    par.smcap_w = imax(par.smcap_w, 8);
    par.menu_w = imax(par.menu_w, 8);
    par.cap_h = imax(par.cap_h, fsize[0].height + 2);
    par.smcap_h = imax(par.smcap_h, fsize[1].height + 2);
    par.menu_h = imax(par.menu_h, fsize[2].height + fsize[2].lead + 2);
}

static void min_fit(void)
{
    par.min.cbSize = sizeof par.min;
    par.min.iWidth = imax(par.min.iWidth, 0);
    par.min.iHorzGap = imax(par.min.iHorzGap, 0);
    par.min.iVertGap = imax(par.min.iVertGap, 0);
    par.min.iArrange &= 15;
}

/* ------------------------------------------------------------ the values */

/* settings that are a number: the actions that read and change it (0: no
 * such action), what is kept of it, and its value in the registry */
enum { AS_IS, CLICK_MS, WORD16, SHORT16, BIT, LOW5, LOW2 };
static const struct simple {
    u8 get, set, keep;
    int *v;
    const char *key, *name;
} simples[] = {
    { SPI_GETBORDER, 0, AS_IS, &par.border, NULL, NULL },
    { SPI_GETKEYBOARDSPEED, SPI_SETKEYBOARDSPEED, LOW5, &par.key_speed, KEYBOARD_KEY, "KeyboardSpeed" },
    { SPI_GETKEYBOARDDELAY, SPI_SETKEYBOARDDELAY, LOW2, &par.key_delay, KEYBOARD_KEY, "KeyboardDelay" },
    { SPI_GETICONTITLEWRAP, SPI_SETICONTITLEWRAP, BIT, &par.icon_wrap, METRICS_KEY, "IconTitleWrap" },
    { SPI_GETMENUDROPALIGNMENT, SPI_SETMENUDROPALIGNMENT, BIT, &par.drop_right, DESKTOP_KEY, "MenuDropAlignment" },
    { 0, SPI_SETDOUBLECLKWIDTH, SHORT16, &par.dbl_w, DESKTOP_KEY, "DoubleClickWidth" },
    { 0, SPI_SETDOUBLECLKHEIGHT, SHORT16, &par.dbl_h, DESKTOP_KEY, "DoubleClickHeight" },
    { 0, SPI_SETDOUBLECLICKTIME, CLICK_MS, &par.dbl_ms, MOUSE_KEY, "DoubleClickSpeed" },
    { 0, SPI_SETMOUSEBUTTONSWAP, BIT, &par.swap, MOUSE_KEY, "SwapMouseButtons" },
    { 0, SPI_SETDRAGWIDTH, SHORT16, &par.drag_w, DESKTOP_KEY, "DragWidth" },
    { 0, SPI_SETDRAGHEIGHT, SHORT16, &par.drag_h, DESKTOP_KEY, "DragHeight" },
    { SPI_GETMOUSETRAILS, SPI_SETMOUSETRAILS, AS_IS, &par.trails, DISPLAY_KEY, "MouseTrails" },
    { SPI_GETWHEELSCROLLLINES, SPI_SETWHEELSCROLLLINES, WORD16, &par.wheel, DESKTOP_KEY, "WheelScrollLines" },
    { SPI_GETMENUSHOWDELAY, SPI_SETMENUSHOWDELAY, WORD16, &par.menu_delay, DESKTOP_KEY, "MenuShowDelay" },
};
#define SIMPLES (int)(sizeof simples / sizeof *simples)

static int kept(int keep, int v)
{
    return keep == CLICK_MS ? imin((u16)v, 5000) : keep == WORD16 ? (u16)v : keep == SHORT16 ? (s16)v : keep == BIT ? v != 0 : keep == LOW5 ? v & 31 :
           keep == LOW2 ? v & 3 : v;
}

int mouse_params[3];                    /* two thresholds and the acceleration (msg.c, mouse_relative) */

/* the registry's values, once, at the first question of any program */
static void par_read(void)
{
    static volatile LONG busy;
    static DWORD reader;
    static int done;
    if (done || (busy && reader == GetCurrentThreadId()))
        return;                         /* what the reading itself asks gets the values as they are */
    while (InterlockedExchange((LONG *)&busy, 1))
        Sleep(1);
    reader = GetCurrentThreadId();
    HMODULE a = done ? NULL : reg_begin();
    if (a) {
        LOGFONTA *all[] = { &par.cap_font, &par.smcap_font, &par.menu_font, &par.status_font, &par.message_font, &par.icon_font };
        LOGFONTA gui;
        /* the characters of the system's code page (Cyrillic) */
        if (GetObjectA(GetStockObject(DEFAULT_GUI_FONT), sizeof gui, &gui))
            for (int i = 0; i < 6; i++)
                all[i]->lfCharSet = gui.lfCharSet;
        title = par.cap_font;
        char b[8];
        int beep_no = reg_text(SOUND_KEY, "Beep", b, sizeof b) && (b[0] == 'N' || b[0] == 'n');
        par.beep = !beep_no;
        for (int i = 0; i < SIMPLES; i++)
            if (simples[i].name) {
                reg_int(simples[i].key, simples[i].name, simples[i].v);
                *simples[i].v = kept(simples[i].keep, *simples[i].v);
            }
        reg_int(MOUSE_KEY, "MouseThreshold1", &mouse_params[0]);
        reg_int(MOUSE_KEY, "MouseThreshold2", &mouse_params[1]);
        reg_int(MOUSE_KEY, "MouseSpeed", &mouse_params[2]);
        reg_int(MOUSE_KEY, "MouseSensitivity", &par.mouse_speed);
        par.mouse_speed = imin(imax(par.mouse_speed, 1), 20);
        int on = 0;
        reg_int(DESKTOP_KEY, "ScreenSaveTimeOut", &par.saver_ms);
        reg_int(DESKTOP_KEY, "ScreenSaveActive", &on);
        if (!on)
            par.saver_ms = -par.saver_ms;
        reg_int(DESKTOP_KEY, "DragFullWindows", &par.drag_full);
        reg_bits("UserPreferencemask", &par.prefs);
        reg_bits("ForegroundLockTimeout", &par.fg_lock);
        reg_bits("ActiveWndTrkTimeout", &par.track_ms);
        reg_bits("ForegroundFlashCount", &par.flashes);
        reg_int(METRICS_KEY, "MinAnimate", &par.animate);
        reg_size("IconSpacing", &par.icon_x);
        reg_size("IconVerticalSpacing", &par.icon_y);
        par.icon_x = imax(par.icon_x, 32);
        par.icon_y = imax(par.icon_y, 32);
        reg_font("IconFont", &par.icon_font);
        reg_size("MinWidth", &par.min.iWidth);
        reg_size("MinHorzGap", &par.min.iHorzGap);
        reg_size("MinVertGap", &par.min.iVertGap);
        reg_int(METRICS_KEY, "MinArrange", &par.min.iArrange);
        min_fit();
        int was[9];
        memcpy(was, &par.border, sizeof was);
        reg_size("BorderWidth", &par.border);
        reg_size("ScrollWidth", &par.scroll_w);
        reg_size("ScrollHeight", &par.scroll_h);
        reg_size("CaptionWidth", &par.cap_w);
        reg_size("CaptionHeight", &par.cap_h);
        reg_size("SmCaptionWidth", &par.smcap_w);
        reg_size("SmCaptionHeight", &par.smcap_h);
        reg_size("MenuWidth", &par.menu_w);
        reg_size("MenuHeight", &par.menu_h);
        LOGFONTA f = par.cap_font, s = par.smcap_font, m = par.menu_font;
        reg_font("CaptionFont", &par.cap_font);
        reg_font("SmCaptionFont", &par.smcap_font);
        reg_font("MenuFont", &par.menu_font);
        reg_font("StatusFont", &par.status_font);
        reg_font("MessageFont", &par.message_font);
        /* the standard sizes and fonts fit: nothing to measure at the start */
        if (memcmp(was, &par.border, sizeof was) || memcmp(&f, &par.cap_font, sizeof f) ||
            memcmp(&s, &par.smcap_font, sizeof s) || memcmp(&m, &par.menu_font, sizeof m))
            sizes_fit();
        FreeLibrary(a);
    }
    done = 1;
    reader = 0;
    busy = 0;
}

/* ------------------------------------------------------ the work area */

static RECT work;                       /* what the taskbar leaves of the screen */
static int work_set;                    /* 0: all of it */

static void work_area(RECT *r)
{
    if (work_set) *r = work;
    else rc_set(r, 0, 0, scr_w, scr_h);
}

/* ------------------------------------------------------ system metrics */

void icon_metrics(int *width, int *hgap, int *vgap, int *arrange)
{
    par_read();
    *width = par.min.iWidth;
    *hgap = par.min.iHorzGap;
    *vgap = par.min.iVertGap;
    *arrange = par.min.iArrange;
}

EXPORT int WINAPI GetSystemMetrics(int i)
{
    RECT a;
    par_read();
    int frame = 3 + par.border;
    if (i == SM_CXMAXTRACK || i == SM_CYMAXTRACK || i == SM_CXMAXIMIZED || i == SM_CYMAXIMIZED ||
        i == SM_CXFULLSCREEN || i == SM_CYFULLSCREEN) {
        wnd_init();
        work_area(&a);
    }
    switch (i) {
    /* only the screen size needs the screen (and sets the video mode) */
    case SM_CXSCREEN: case SM_CXVIRTUALSCREEN: wnd_init(); return scr_w;
    case SM_CYSCREEN: case SM_CYVIRTUALSCREEN: wnd_init(); return scr_h;
    case SM_XVIRTUALSCREEN: case SM_YVIRTUALSCREEN: return 0;
    case SM_CXVSCROLL: case SM_CYHSCROLL: return par.scroll_w;
    case SM_CYVSCROLL: case SM_CXHSCROLL: case SM_CYVTHUMB: case SM_CXHTHUMB: return par.scroll_h;
    case SM_CYCAPTION: return par.cap_h + 1;        /* the title and the line under it */
    case SM_CYSMCAPTION: return par.smcap_h + 1;
    case SM_CXBORDER: case SM_CYBORDER: return 1;
    case SM_CXDLGFRAME: case SM_CYDLGFRAME: return 3;
    case SM_CXFRAME: case SM_CYFRAME: return frame;
    case SM_CXEDGE: case SM_CYEDGE: return 2;
    case SM_CXICON: case SM_CYICON: case SM_CXCURSOR: case SM_CYCURSOR: return 32;
    case SM_CXSMICON: case SM_CYSMICON: return (imin(par.cap_w, par.cap_h) - 2) & ~1;
    case SM_CYMENU: return par.menu_h + 1;          /* the bar and the line under it */
    case SM_CXSIZE: return par.cap_w;
    case SM_CYSIZE: return par.cap_h;
    case SM_CXSMSIZE: return par.smcap_w;
    case SM_CYSMSIZE: return par.smcap_h;
    case SM_CXMENUSIZE: return par.menu_w;
    case SM_CYMENUSIZE: return par.menu_h;
    case SM_CXMIN: case SM_CXMINTRACK:  /* three buttons, the icon and four letters */
        font_measure(0);
        return 3 * par.cap_w + par.cap_h + 4 * fsize[0].ave + 2 * frame + 4;
    case SM_CYMIN: case SM_CYMINTRACK: return par.cap_h + 1 + 2 * frame;
    case SM_CXMAXTRACK: return scr_w + 4 + 2 * frame;
    case SM_CYMAXTRACK: return scr_h + 4 + 2 * frame;
    case SM_CXMAXIMIZED: return a.right - a.left + 2 * frame;
    case SM_CYMAXIMIZED: return a.bottom - a.top + 2 * frame;
    case SM_CXFULLSCREEN: return a.right - a.left;
    case SM_CYFULLSCREEN: return a.bottom - a.top - par.cap_h - 1;
    case SM_CXDOUBLECLK: return par.dbl_w;
    case SM_CYDOUBLECLK: return par.dbl_h;
    case SM_CXDRAG: return par.drag_w;
    case SM_CYDRAG: return par.drag_h;
    case SM_CXICONSPACING: return par.icon_x;
    case SM_CYICONSPACING: return par.icon_y;
    case SM_CXMINSPACING: return par.min.iWidth + 6 + par.min.iHorzGap;
    case SM_CYMINSPACING: return par.cap_h + 6 + par.min.iVertGap;
    case SM_CXMINIMIZED: return par.min.iWidth + 6;
    case SM_CYMINIMIZED: return par.cap_h + 6;
    case SM_CXMENUCHECK: case SM_CYMENUCHECK:
        font_measure(2);
        return ((fsize[2].height + fsize[2].lead + 1) & ~1) - 1;
    case SM_MOUSEPRESENT: case SM_MOUSEWHEELPRESENT: { POINT p; GetCursorPos(&p); return mouse_ok; }
    case SM_CMOUSEBUTTONS: return mouse_ok ? 2 : 0;
    case SM_SWAPBUTTON: return par.swap;
    case SM_MENUDROPALIGNMENT: return par.drop_right;
    case SM_CMONITORS: return 1;
    case SM_SAMEDISPLAYFORMAT: return 1;
    case SM_ARRANGE: return par.min.iArrange;
    }
    return 0;
}

EXPORT UINT WINAPI GetDoubleClickTime(void)
{
    par_read();
    return par.dbl_ms ? (UINT)par.dbl_ms : 500;
}
/* these two change what the system does and leave the registry alone */
EXPORT BOOL WINAPI SetDoubleClickTime(UINT t)
{
    par_read();
    par.dbl_ms = (int)(t > 5000 ? 5000 : t);
    return TRUE;
}
EXPORT BOOL WINAPI SwapMouseButton(BOOL s)
{
    par_read();
    BOOL was = par.swap;
    par.swap = s != 0;
    return was;
}

/* for msg.c, menu.c and activate.inc */
int mouse_swapped(void) { par_read(); return par.swap; }
int mouse_speed(void) { par_read(); return par.mouse_speed; }
int menu_delay(void) { par_read(); return par.menu_delay; }
/* HKCU\Control Panel\Desktop DragFullWindows, -1: not there */
int drag_full_kept(void) { par_read(); return par.drag_full; }
int beep_wanted(void) { par_read(); return par.beep; }
DWORD fg_lock_ms(void) { par_read(); return (DWORD)par.fg_lock; }
DWORD key_delay_ms(void) { par_read(); return 250 * (DWORD)(par.key_delay + 1); }
DWORD key_repeat_ms(void) { par_read(); return 400 / (DWORD)(par.key_speed + 1) + 20; }    /* 31: about 30 a second, 0: 2.5 */

/* ------------------------------------------------- telling the programs */

/* WM_SETTINGCHANGE to every top-level window, with the WIN.INI section
 * Windows 98 names. SPIF_SENDCHANGE alone tells nobody: there has to be a
 * change of the registry to tell. */
static void tell(UINT a, UINT wi, const char *section)
{
    DWORD_PTR r;
    if ((wi & 3) == (SPIF_UPDATEINIFILE | SPIF_SENDCHANGE))
        SendMessageTimeoutA(HWND_BROADCAST, WM_SETTINGCHANGE, a, (LPARAM)section, SMTO_ABORTIFHUNG, 2000, &r);
}

static int with_frame(const struct wnd *w)
{
    return (w->style & (WS_CAPTION | WS_THICKFRAME | WS_VSCROLL | WS_HSCROLL)) != 0;
}

static int frames(struct wnd *from, HWND *out, int n, int max)
{
    for (struct wnd *w = from; w; w = w->next) {
        if (with_frame(w)) {
            if (n < max && out)
                out[n] = w->h;
            n++;
        }
        n = frames(w->child, out, n, max);
    }
    return n;
}

/* the sizes changed: every window works its frame out again */
static void frames_again(void)
{
    if (!desktop)
        return;
    int n = frames(desktop->child, NULL, 0, 0), got;
    HWND *h = mem_alloc((unsigned)(n + 1) * sizeof *h);
    if (!h)
        return;
    got = imin(frames(desktop->child, h, 0, n), n);
    for (int i = 0; i < got; i++)
        if (W(h[i]))
            SetWindowPos(h[i], NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    mem_free(h);
}

/* ------------------------------------------------------------ wallpaper */
/* The wallpaper's file name. Windows 98 keeps it in HKCU\Control
 * Panel\Desktop Wallpaper, "(None)" or "" for none; the way it is laid out
 * (TileWallpaper, WallpaperStyle) is in the same key, where the display
 * settings write it. The shell draws it: SPI_SETDESKWALLPAPER tells every
 * top-level window with WM_SETTINGCHANGE, and the shell reads the key
 * again. */
static char wallpaper[MAX_PATH];
static int wallpaper_read;

static void wallpaper_set(const char *s)
{
    lstrcpynA(wallpaper, s && lstrcmpiA(s, "(None)") ? s : "", sizeof wallpaper);
    wallpaper_read = 1;
}

/* the registry's wallpaper (at the first question, and for
 * SPI_SETDESKWALLPAPER with no name, as in Windows 98) */
static void wallpaper_load(void)
{
    char b[MAX_PATH] = "";
    HMODULE a = reg_begin();
    if (a) {
        if (!reg_text(DESKTOP_KEY, "Wallpaper", b, sizeof b))
            b[0] = 0;
        FreeLibrary(a);
    }
    wallpaper_set(b);
}

static BOOL wallpaper_change(const char *s, UINT wi)
{
    if (!s || s == (const char *)-1)        /* SETWALLPAPER_DEFAULT: the registry's again */
        wallpaper_load();
    else {
        wallpaper_set(s);
        if (wi & SPIF_UPDATEINIFILE)
            put_text(DESKTOP_KEY, "Wallpaper", wallpaper[0] ? wallpaper : "(None)");
    }
    tell(SPI_SETDESKWALLPAPER, wi, NULL);
    return TRUE;
}

/* ------------------------------------------------ SystemParametersInfo */

static void icon_spacing(int *v, const char *name, int px, UINT wi)
{
    *v = imax(px, 32);
    if (wi & SPIF_UPDATEINIFILE)
        put_size(name, *v);
}

static BOOL get_ncm(NONCLIENTMETRICSA *m)
{
    if (!m || m->cbSize != NCM_SIZE)
        return FALSE;
    m->iBorderWidth = par.border;
    m->iScrollWidth = par.scroll_w;
    m->iScrollHeight = par.scroll_h;
    m->iCaptionWidth = par.cap_w;
    m->iCaptionHeight = par.cap_h;
    m->lfCaptionFont = par.cap_font;
    m->iSmCaptionWidth = par.smcap_w;
    m->iSmCaptionHeight = par.smcap_h;
    m->lfSmCaptionFont = par.smcap_font;
    m->iMenuWidth = par.menu_w;
    m->iMenuHeight = par.menu_h;
    m->lfMenuFont = par.menu_font;
    m->lfStatusFont = par.status_font;
    m->lfMessageFont = par.message_font;
    return TRUE;
}

static BOOL set_ncm(const NONCLIENTMETRICSA *m, UINT wi)
{
    if (!m || m->cbSize != NCM_SIZE)
        return FALSE;
    par.border = m->iBorderWidth;
    par.scroll_w = m->iScrollWidth;
    par.scroll_h = m->iScrollHeight;
    par.cap_w = m->iCaptionWidth;
    par.cap_h = m->iCaptionHeight;
    par.cap_font = m->lfCaptionFont;
    par.smcap_w = m->iSmCaptionWidth;
    par.smcap_h = m->iSmCaptionHeight;
    par.smcap_font = m->lfSmCaptionFont;
    par.menu_w = m->iMenuWidth;
    par.menu_h = m->iMenuHeight;
    par.menu_font = m->lfMenuFont;
    par.status_font = m->lfStatusFont;
    par.message_font = m->lfMessageFont;
    fonts_drop();
    sizes_fit();
    if (wi & SPIF_UPDATEINIFILE) {
        put_size("BorderWidth", par.border);
        put_size("ScrollWidth", par.scroll_w);
        put_size("ScrollHeight", par.scroll_h);
        put_size("CaptionWidth", par.cap_w);
        put_size("CaptionHeight", par.cap_h);
        put_size("SmCaptionWidth", par.smcap_w);
        put_size("SmCaptionHeight", par.smcap_h);
        put_size("MenuWidth", par.menu_w);
        put_size("MenuHeight", par.menu_h);
        put_font("CaptionFont", &par.cap_font);
        put_font("SmCaptionFont", &par.smcap_font);
        put_font("MenuFont", &par.menu_font);
        put_font("StatusFont", &par.status_font);
        put_font("MessageFont", &par.message_font);
    }
    frames_again();
    tell(SPI_SETNONCLIENTMETRICS, wi, "Windows");
    InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

static BOOL set_icons(const ICONMETRICSA *m, UINT wi)
{
    if (!m || m->cbSize != ICM_SIZE)
        return FALSE;
    par.icon_font = m->lfFont;
    par.icon_wrap = m->iTitleWrap != 0;
    icon_spacing(&par.icon_x, "IconSpacing", m->iHorzSpacing, wi);
    icon_spacing(&par.icon_y, "IconVerticalSpacing", m->iVertSpacing, wi);
    if (wi & SPIF_UPDATEINIFILE) {
        put_font("IconFont", &par.icon_font);
        put_int(METRICS_KEY, "IconTitleWrap", par.icon_wrap);
    }
    tell(SPI_SETICONMETRICS, wi, "Windows");
    InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

static BOOL set_minimized(const MINIMIZEDMETRICS *m, UINT wi)
{
    if (!m || m->cbSize != sizeof par.min)
        return FALSE;
    par.min = *m;
    min_fit();
    if (wi & SPIF_UPDATEINIFILE) {
        put_size("MinWidth", par.min.iWidth);
        put_size("MinHorzGap", par.min.iHorzGap);
        put_size("MinVertGap", par.min.iVertGap);
        put_int(METRICS_KEY, "MinArrange", par.min.iArrange);
    }
    tell(SPI_SETMINIMIZEDMETRICS, wi, "Windows");
    InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

/* it has to be a part of the screen */
static BOOL set_work(const RECT *r, UINT wi)
{
    if (r) {
        if (r->left < 0 || r->top < 0 || r->right > scr_w || r->bottom > scr_h || r->left >= r->right || r->top >= r->bottom)
            return FALSE;
        work = *r;
    }
    work_set = r != NULL;
    tell(SPI_SETWORKAREA, wi, "Windows");
    return TRUE;
}

/* the questions of a later Windows fail, with 0 for an answer */
static BOOL unknown(UINT a, PVOID pv)
{
    if (pv && !(a & 1))
        *(int *)pv = 0;
    return FALSE;
}

/* SPI_GETACTIVEWINDOWTRACKING (1000h) to 100Fh: a bit each, the new value
 * in the pointer; 2000h to 2005h: a number, given the same way */
static BOOL preference(UINT a, PVOID pv, UINT wi)
{
    static const struct { int *v; const char *name; } numbers[3] = {
        { &par.fg_lock, "ForegroundLockTimeout" }, { &par.track_ms, "ActiveWndTrkTimeout" },
        { &par.flashes, "ForegroundFlashCount" },
    };
    int number = a >= 0x2000;
    if (a >= (number ? 0x2006u : 0x1010u))
        return unknown(a, number ? NULL : pv);
    u32 bit = 1u << ((a & 15) >> 1);
    int *v = numbers[number ? (a & 7) >> 1 : 0].v;
    if (!(a & 1)) {
        if (pv)
            *(DWORD *)pv = number ? (DWORD)*v : (par.prefs & bit) != 0;
        return TRUE;
    }
    if (number)
        *v = (int)pv;
    else
        par.prefs = pv ? par.prefs | bit : par.prefs & ~bit;
    if (wi & SPIF_UPDATEINIFILE)
        reg_put(DESKTOP_KEY, number ? numbers[(a & 7) >> 1].name : "UserPreferencemask", REG_BINARY,
                number ? (void *)v : (void *)&par.prefs, 4);
    tell(a, wi, "Windows");
    if (a == SPI_SETGRADIENTCAPTIONS || a == SPI_SETKEYBOARDCUES)
        InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

EXPORT BOOL WINAPI SystemParametersInfoA(UINT a, UINT ui, PVOID pv, UINT wi)
{
    int save = (wi & SPIF_UPDATEINIFILE) != 0;
    wnd_init();
    par_read();
    if (a >= 0x1000)
        return a < 0x3000 ? preference(a, pv, wi) : FALSE;
    for (int i = 0; i < SIMPLES && a; i++) {
        const struct simple *s = &simples[i];
        if (a == s->get) {
            if (pv)
                *(int *)pv = *s->v;
            return TRUE;
        }
        if (a == s->set) {
            *s->v = kept(s->keep, (int)ui);
            if (save)                   /* as it came, in 16 bits */
                put_int(s->key, s->name, s->keep == BIT ? *s->v : (s16)ui);
            tell(a, wi, a == SPI_SETICONTITLEWRAP ? "Desktop" : "Windows");
            return TRUE;
        }
    }
    switch (a) {
    case SPI_GETBEEP:
        if (pv) *(int *)pv = par.beep;
        return TRUE;
    case SPI_SETBEEP:
        par.beep = (int)ui;
        if (save) put_text(SOUND_KEY, "Beep", ui ? "Yes" : "No");
        break;
    case SPI_GETMOUSE:
        if (pv) memcpy(pv, mouse_params, sizeof mouse_params);
        return TRUE;
    case SPI_SETMOUSE:
        if (!pv) return FALSE;
        /* kept in 16 bits, as Windows 98 does: Unreal asks for level 10000h
         * while it has the mouse and gets none */
        for (int i = 0; i < 3; i++)
            mouse_params[i] = (s16)((int *)pv)[i];
        if (save) {
            put_int(MOUSE_KEY, "MouseThreshold1", mouse_params[0]);
            put_int(MOUSE_KEY, "MouseThreshold2", mouse_params[1]);
            put_int(MOUSE_KEY, "MouseSpeed", mouse_params[2]);
        }
        break;
    case SPI_SETBORDER:
        par.border = imin(imax((int)ui, 1), 50);
        if (save) put_int(METRICS_KEY, "BorderWidth", (int)ui);
        frames_again();
        tell(a, wi, "Windows");
        InvalidateRect(NULL, NULL, TRUE);
        return TRUE;
    case SPI_ICONHORIZONTALSPACING: case SPI_ICONVERTICALSPACING: {
        int *v = a == SPI_ICONHORIZONTALSPACING ? &par.icon_x : &par.icon_y;
        if (pv) {
            *(int *)pv = *v;
            return TRUE;
        }
        icon_spacing(v, v == &par.icon_x ? "IconSpacing" : "IconVerticalSpacing", (int)ui, wi);
        tell(a, wi, "Desktop");
        return TRUE;
    }
    /* The time is there while the screen saver is off, and tells when it is
     * on; a time of 0 forgets that it was off. */
    case SPI_GETSCREENSAVETIMEOUT:
        if (pv) *(int *)pv = par.saver_ms < 0 ? -par.saver_ms : par.saver_ms;
        return TRUE;
    case SPI_SETSCREENSAVETIMEOUT:
        par.saver_ms = par.saver_ms < 0 ? -(int)ui : (int)ui;
        if (save) put_int(DESKTOP_KEY, "ScreenSaveTimeOut", (int)ui);
        break;
    case SPI_GETSCREENSAVEACTIVE:
        if (pv) *(int *)pv = par.saver_ms > 0;
        return TRUE;
    case SPI_SETSCREENSAVEACTIVE:
        if ((ui != 0) != (par.saver_ms > 0))
            par.saver_ms = -par.saver_ms;
        if (save) put_int(DESKTOP_KEY, "ScreenSaveActive", ui != 0);
        break;
    case SPI_SETDESKWALLPAPER:
        return wallpaper_change(pv, wi);
    case SPI_GETDESKWALLPAPER:          /* ui: the buffer's size */
        if (!pv || !ui)
            return FALSE;
        if (!wallpaper_read)
            wallpaper_load();
        lstrcpynA(pv, wallpaper, (int)ui);
        return TRUE;
    case SPI_SETDESKPATTERN:            /* none here: only taking it away works */
        if (ui || pv)
            return FALSE;
        tell(a, wi, "Desktop");
        InvalidateRect(NULL, NULL, TRUE);
        return TRUE;
    case SPI_GETICONTITLELOGFONT:
        if (pv) *(LOGFONTA *)pv = par.icon_font;
        return TRUE;
    case SPI_SETICONTITLELOGFONT: {
        LOGFONTA standard = title;
        standard.lfWeight = FW_NORMAL;
        par.icon_font = pv ? *(const LOGFONTA *)pv : standard;
        if (save && pv) put_font("IconFont", &par.icon_font);
        tell(a, wi, "Desktop");
        return TRUE;
    }
    case SPI_GETDRAGFULLWINDOWS:
        if (pv) *(int *)pv = drag_full_windows();
        return TRUE;
    case SPI_SETDRAGFULLWINDOWS:
        set_drag_full_windows((int)ui);
        if (save) put_int(DESKTOP_KEY, "DragFullWindows", ui != 0);
        break;
    case SPI_GETNONCLIENTMETRICS: return get_ncm(pv);
    case SPI_SETNONCLIENTMETRICS: return set_ncm(pv, wi);
    case SPI_GETMINIMIZEDMETRICS:
        if (!pv || *(UINT *)pv != sizeof par.min)
            return FALSE;
        *(MINIMIZEDMETRICS *)pv = par.min;
        return TRUE;
    case SPI_SETMINIMIZEDMETRICS: return set_minimized(pv, wi);
    case SPI_GETICONMETRICS: {
        ICONMETRICSA *m = pv;
        if (!m || m->cbSize != ICM_SIZE)
            return FALSE;
        m->iHorzSpacing = par.icon_x;
        m->iVertSpacing = par.icon_y;
        m->iTitleWrap = par.icon_wrap;
        m->lfFont = par.icon_font;
        return TRUE;
    }
    case SPI_SETICONMETRICS: return set_icons(pv, wi);
    case SPI_GETANIMATION: case SPI_SETANIMATION: {
        ANIMATIONINFO *m = pv;
        if (!m || m->cbSize != sizeof *m)
            return FALSE;
        if (a == SPI_GETANIMATION) {
            m->iMinAnimate = par.animate;
            return TRUE;
        }
        par.animate = m->iMinAnimate;
        if (save) put_int(METRICS_KEY, "MinAnimate", par.animate);
        break;
    }
    case SPI_GETWORKAREA:
        if (pv) work_area(pv);
        return TRUE;
    case SPI_SETWORKAREA: return set_work(pv, wi);
    case SPI_GETMOUSESPEED:
        if (pv) *(int *)pv = par.mouse_speed;
        return TRUE;
    case SPI_SETMOUSESPEED:             /* the value is in the pointer */
        if ((UINT)pv < 1 || (UINT)pv > 20)
            return FALSE;
        par.mouse_speed = (int)pv;
        if (save) put_int(MOUSE_KEY, "MouseSensitivity", par.mouse_speed);
        break;
    case SPI_GETDEFAULTINPUTLANG:
        if (pv) *(HKL *)pv = GetKeyboardLayout(0);
        return TRUE;
    /* the monitor's power saving: no times, and the switches are only kept
     * in the registry */
    case SPI_GETLOWPOWERTIMEOUT: case SPI_GETPOWEROFFTIMEOUT:
    case SPI_GETLOWPOWERACTIVE: case SPI_GETPOWEROFFACTIVE:
    case SPI_GETFONTSMOOTHING: case SPI_GETSCREENSAVERRUNNING:
        if (pv) *(int *)pv = 0;
        return TRUE;
    case SPI_SETLOWPOWERACTIVE: case SPI_SETPOWEROFFACTIVE:
        if (save)
            put_int(DESKTOP_KEY, a == SPI_SETLOWPOWERACTIVE ? "ScreenSaveLowPowerActive" : "ScreenSavePowerOffActive", ui != 0);
        return TRUE;
    case SPI_SETPENWINDOWS:             /* there are none to load */
        return !ui;
    /* accepted, with nothing to change */
    case SPI_SETGRIDGRANULARITY: case SPI_SETFASTTASKSWITCH: case SPI_SETFONTSMOOTHING:
    case SPI_SETLOWPOWERTIMEOUT: case SPI_SETPOWEROFFTIMEOUT:
        return TRUE;
    case SPI_SETSCREENSAVERRUNNING:     /* games keep the user in with it */
        if (pv) *(BOOL *)pv = keys_locked != 0;
        keys_locked = ui ? GetCurrentProcessId() : 0;
        return TRUE;
    case SPI_SETCURSORS:
        cursors_back();
        break;
    case SPI_SETHANDHELD: case SPI_SETICONS:
        break;
    case SPI_GETGRIDGRANULARITY: case SPI_GETFASTTASKSWITCH:
        if (pv) *(int *)pv = 1;
        return TRUE;
    default:
        return a > SPI_GETSCREENSAVERRUNNING && a <= 0x80 ? unknown(a, pv) : FALSE;
    }
    tell(a, wi, "Windows");
    return TRUE;
}
