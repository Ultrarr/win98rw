/* SPDX-License-Identifier: GPL-2.0-or-later
 * The system's settings: what SystemParametersInfo answers, what it keeps
 * in the registry, whom it tells, and the system metrics that follow.
 * Every case makes a record. GUITEST compares a checksum of the records of
 * a group with the one of Windows 98 SE. PARTEST.EXE (PARAMS_MAIN) is only
 * this, for Windows 98 too, where GUITEST does not load, and prints the
 * records. It changes the settings and puts them back at the end. */
#include "guitest.h"
#ifdef PARAMS_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 267
#include "records.h"

#define N(a) ((int)(sizeof a / sizeof *a))
#define SPI(a, u, p, f) SystemParametersInfoA((UINT)(a), (UINT)(u), (void *)(p), f)
#define BOTH (SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)
#define NCM_SIZE 340                    /* the structures as Windows 98 has them */
#define DESK "Control Panel\\Desktop"
#define METRICS "Control Panel\\Desktop\\WindowMetrics"

static LONG (WINAPI *r_open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
static LONG (WINAPI *r_query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static LONG (WINAPI *r_close)(HKEY);
static int listening;

static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    /* SE's taskbar changes the work area when the titles do */
    if (m == WM_SETTINGCHANGE && listening && w != SPI_SETWORKAREA) {
        P1(" <%x ", w);
        put(l ? (const char *)l : "-");
        put(">");
    }
    return DefWindowProcA(h, m, w, l);
}

/* the value in the registry: text, or the bytes of a number or a font */
static void put_reg(const char *key, const char *name)
{
    HKEY k;
    BYTE b[100];
    DWORD type, cb = sizeof b - 1;
    put(" ");
    put(name);
    put("=");
    if (r_open(key[0] == 'D' ? HKEY_CURRENT_CONFIG : HKEY_CURRENT_USER, key, 0, KEY_READ, &k)) {
        put("no key");
        return;
    }
    if (r_query(k, name, NULL, &type, b, &cb))
        put("none");
    else if (type == REG_SZ) {
        b[cb] = 0;
        put((char *)b);
    } else {
        /* what follows a font's name is anything */
        int n = cb == 50 ? 18 : (int)cb;
        P1("%d:", type);
        for (int i = 0; i < n; i++)
            P1("%02x", b[i]);
    }
    r_close(k);
}

static int set(int a, int u, const void *p, UINT f)
{
    listening = 1;
    int r = SPI(a, u, p, f);
    listening = 0;
    return r;
}

/* the questions that are answered with a number; -1: not a number, or it
 * is another one on every machine */
static void answers(void)
{
    static const BYTE not[] = { SPI_GETMOUSE, SPI_SETBEEP, SPI_SETMOUSE, SPI_SETBORDER, SPI_SETKEYBOARDSPEED,
        SPI_LANGDRIVER, SPI_ICONHORIZONTALSPACING, SPI_GETSCREENSAVETIMEOUT, SPI_SETSCREENSAVETIMEOUT,
        SPI_GETSCREENSAVEACTIVE, SPI_SETSCREENSAVEACTIVE, SPI_SETGRIDGRANULARITY, SPI_SETDESKWALLPAPER,
        SPI_SETDESKPATTERN, SPI_SETKEYBOARDDELAY, SPI_ICONVERTICALSPACING, SPI_SETICONTITLEWRAP,
        SPI_SETMENUDROPALIGNMENT, SPI_SETDOUBLECLKWIDTH, SPI_SETDOUBLECLKHEIGHT, SPI_GETICONTITLELOGFONT,
        SPI_SETDOUBLECLICKTIME, SPI_SETMOUSEBUTTONSWAP, SPI_SETICONTITLELOGFONT, SPI_SETFASTTASKSWITCH,
        SPI_SETDRAGFULLWINDOWS, SPI_GETNONCLIENTMETRICS, SPI_SETNONCLIENTMETRICS, SPI_GETMINIMIZEDMETRICS,
        SPI_SETMINIMIZEDMETRICS, SPI_GETICONMETRICS, SPI_SETICONMETRICS, SPI_SETWORKAREA, SPI_GETWORKAREA,
        SPI_SETPENWINDOWS, SPI_GETHIGHCONTRAST, SPI_SETHIGHCONTRAST, SPI_GETANIMATION, SPI_SETANIMATION,
        SPI_GETFONTSMOOTHING, SPI_SETFONTSMOOTHING, SPI_GETDESKWALLPAPER,
        /* only the low word of these is written there */
        SPI_GETLOWPOWERTIMEOUT, SPI_GETPOWEROFFTIMEOUT, SPI_GETLOWPOWERACTIVE, SPI_GETPOWEROFFACTIVE,
        SPI_GETDEFAULTINPUTLANG, SPI_SETDEFAULTINPUTLANG, SPI_SETLANGTOGGLE, SPI_GETWINDOWSEXTENSION };
    SPI(SPI_SETBEEP, 1, 0, 0);
    SPI(SPI_SETKEYBOARDSPEED, 31, 0, 0);
    SPI(SPI_SETKEYBOARDDELAY, 1, 0, 0);
    SPI(SPI_SETDRAGFULLWINDOWS, 1, 0, 0);
    SPI(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, 200000, 0);
    for (int a = 0; a < 0x2008; a++) {
        int skip = a >= 73 && a < 0x1000 && (a & 1) && a < 130;
        for (int i = 0; i < N(not); i++)
            skip |= not[i] == a;
        if (a == 129)
            a = 0x1000;
        if (a == 0x1040)
            a = 0x2000;
        if (skip || (a >= 0x1000 && (a & 1)) || (a > 50 && a < 73) || (a >= 76 && a <= 78) || a == 82 || a == 86 || a == 88)
            continue;
        int v = 0x5A5A, r = SPI(a, 0, &v, 0);
        P4("%x: %d %x null %d", a, r, v, a < 73 ? SPI(a, 0, 0, 0) != 0 : 9);
        end_rec();
    }
    group("answers", 0xC63325BF);
}

static void numbers(void)
{
    static const struct { short set, get, metric; const char *key, *name; } t[] = {
        { SPI_SETBEEP, SPI_GETBEEP, -1, "Control Panel\\Sound", "Beep" },
        { SPI_SETICONTITLEWRAP, SPI_GETICONTITLEWRAP, -1, METRICS, "IconTitleWrap" },
        { SPI_SETMENUDROPALIGNMENT, SPI_GETMENUDROPALIGNMENT, SM_MENUDROPALIGNMENT, DESK, "MenuDropAlignment" },
        { SPI_SETMOUSEBUTTONSWAP, 0, SM_SWAPBUTTON, "Control Panel\\Mouse", "SwapMouseButtons" },
        { SPI_SETDRAGFULLWINDOWS, SPI_GETDRAGFULLWINDOWS, -1, DESK, "DragFullWindows" },
        { SPI_SETDOUBLECLKWIDTH, 0, SM_CXDOUBLECLK, DESK, "DoubleClickWidth" },
        { SPI_SETDOUBLECLKHEIGHT, 0, SM_CYDOUBLECLK, DESK, "DoubleClickHeight" },
        { SPI_SETDOUBLECLICKTIME, 0, -2, "Control Panel\\Mouse", "DoubleClickSpeed" },
        { SPI_SETDRAGWIDTH, 0, SM_CXDRAG, DESK, "DragWidth" },
        { SPI_SETDRAGHEIGHT, 0, SM_CYDRAG, DESK, "DragHeight" },
        { SPI_SETWHEELSCROLLLINES, SPI_GETWHEELSCROLLLINES, -1, DESK, "WheelScrollLines" },
        { SPI_SETMENUSHOWDELAY, SPI_GETMENUSHOWDELAY, -1, DESK, "MenuShowDelay" },
        { SPI_SETKEYBOARDDELAY, SPI_GETKEYBOARDDELAY, -1, "Control Panel\\Keyboard", "KeyboardDelay" },
        { SPI_SETICONS, 0, -1, DESK, "none" }, { SPI_SETCURSORS, 0, -1, DESK, "none" },
        { SPI_SETGRIDGRANULARITY, 0, -1, DESK, "none" }, { SPI_SETFASTTASKSWITCH, 0, -1, DESK, "none" },
        { SPI_SETPENWINDOWS, 0, -1, DESK, "none" }, { SPI_LANGDRIVER, 0, -1, DESK, "none" },
        { SPI_SETLOWPOWERACTIVE, 0, -1, DESK, "ScreenSaveLowPowerActive" },
        { SPI_SETPOWEROFFACTIVE, 0, -1, DESK, "ScreenSavePowerOffActive" },
    };
    static const int v[] = { 0, 1, 4, 400, 32767, 70000, -1 };
    for (int i = 0; i < N(t); i++)
        /* the switches get only 0 and 1, and end where they started */
        for (int k = 0, n = i < 5 || i >= 12 ? 3 : N(v); k < n; k++) {
            int u = n == 3 ? k & 1 : v[k], got = -1;
            P2("%x(%d):", t[i].set, u);
            P1(" %d", set(t[i].set, u, 0, k == 1 && n == 3 ? BOTH : k % 4 ? BOTH : SPIF_UPDATEINIFILE));
            if (t[i].get) {
                SPI(t[i].get, 0, &got, 0);
                P1(" get %d", got);
            }
            if (t[i].metric != -1)
                P1(" is %d", t[i].metric == -2 ? (int)GetDoubleClickTime() : GetSystemMetrics(t[i].metric));
            put_reg(t[i].key, t[i].name);
            end_rec();
        }
    /* only with both flags is anyone told */
    for (UINT f = 0; f < 4; f++) {
        P1("flags %d:", f);
        P1(" %d", set(SPI_SETWHEELSCROLLLINES, 3, 0, f));
        end_rec();
    }
    group("numbers", 0x9E3F679C);
}

static void clicks_and_mouse(void)
{
    static const int time[] = { 300, 0, 100000, 5000, 5001, 1, 500 };
    static const int speed[] = { 1, 0, 20, 21, 400, -1, 10 };
    for (int i = 0; i < N(time); i++) {
        SetDoubleClickTime((UINT)time[i]);      /* what it returns is anything there */
        P1("time %d:", time[i]);
        P1(" is %d", GetDoubleClickTime());
        end_rec();
    }
    for (int i = 1; i >= 0; i--) {
        P2("swap %d: was %d", i, SwapMouseButton(i) != 0);
        P1(" is %d", GetSystemMetrics(SM_SWAPBUTTON));
        end_rec();
    }
    for (int i = 0; i < N(speed); i++) {
        int got = 0;
        P2("speed %d: %d", speed[i], set(SPI_SETMOUSESPEED, 0, (void *)speed[i], BOTH));
        SPI(SPI_GETMOUSESPEED, 0, &got, 0);
        P1(" get %d", got);
        put_reg("Control Panel\\Mouse", "MouseSensitivity");
        end_rec();
    }
    static const int m[][3] = { { 6, 10, 1 }, { 70000, 10, 2 }, { 0, 0, 0 } };
    for (int i = 0; i < N(m); i++) {
        int got[3] = { 0, 0, 0 };
        put("mouse:");                          /* and here */
        set(SPI_SETMOUSE, 0, m[i], BOTH);
        SPI(SPI_GETMOUSE, 0, got, 0);
        P4(" get %d %d %d", got[0], got[1], got[2], 0);
        put_reg("Control Panel\\Mouse", "MouseThreshold1");
        put_reg("Control Panel\\Mouse", "MouseThreshold2");
        put_reg("Control Panel\\Mouse", "MouseSpeed");
        end_rec();
    }
    /* the time knows whether the screen saver is on */
    static const int s[][2] = { { 17, 1 }, { 15, 0 }, { 15, 60 }, { 17, 0 }, { 15, 60 }, { 15, 120 }, { 15, 0 },
                                { 17, 1 }, { 17, 0 }, { 15, 0 }, { 15, 5 }, { 17, 0 } };
    SPI(SPI_SETSCREENSAVETIMEOUT, 0, 0, 0);
    SPI(SPI_SETSCREENSAVETIMEOUT, 60, 0, SPIF_UPDATEINIFILE);
    for (int i = 0; i < N(s); i++) {
        int on = -1, t = -1;
        P4("saver %d %d: %d", s[i][0], s[i][1], set(s[i][0], s[i][1], 0, BOTH), 0);
        SPI(SPI_GETSCREENSAVEACTIVE, 0, &on, 0);
        SPI(SPI_GETSCREENSAVETIMEOUT, 0, &t, 0);
        P2(" on %d time %d", on, t);
        put_reg(DESK, "ScreenSaveTimeOut");
        put_reg(DESK, "ScreenSaveActive");
        end_rec();
    }
    group("mouse and screen saver", 0xC75CB2C6);
}

/* the switches of 1000h and the numbers of 2000h, in the pointer */
static void preferences(void)
{
    for (int a = 0x1000; a < 0x1012; a += 2)
        for (int k = 0; k < 2; k++) {
            int on = k ^ (a != SPI_GETKEYBOARDCUES), got = 7, r = set(a + 1, 0, (void *)on, BOTH);
            SPI(a, 0, &got, 0);
            P4("%x(%d): %d get %d", a, on, r, got);
            put_reg(DESK, "UserPreferencemask");
            end_rec();
        }
    static const int n[][2] = { { 0x2001, 5000 }, { 0x2001, 200000 }, { 0x2003, 300 }, { 0x2003, 0 }, { 0x2005, 7 },
                                { 0x2005, 3 }, { 0x2007, 3 } };
    for (int i = 0; i < N(n); i++) {
        int got = 7, r = set(n[i][0], 0, (void *)n[i][1], BOTH);
        SPI(n[i][0] - 1, 0, &got, 0);
        P4("%x(%d): %d get %d", n[i][0], n[i][1], r, got);
        put_reg(DESK, i < 2 ? "ForegroundLockTimeout" : i < 4 ? "ActiveWndTrkTimeout" : "ForegroundFlashCount");
        end_rec();
    }
    group("preferences", 0xD5ACC9CD);
}

static void put_font(const LOGFONTA *f)
{
    P4(" (%d %d %d %d", f->lfHeight, f->lfWidth, f->lfWeight, f->lfItalic);
    put(f->lfFaceName);
    put(")");
}

static void put_metrics(void)
{
    /* the sizes of a full or largest window have the screen and the taskbar
     * in them; the room for minimized windows grows wrong there */
    static const BYTE m[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 20, 21, 29, 30, 31, 32, 33, 35, 38, 39,
                              45, 46, 47, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 71, 72 };
    for (int i = 0; i < N(m); i++)
        P1(" %d", GetSystemMetrics(m[i]));
}

static NONCLIENTMETRICSA first, base;
static void ncm(const char *what, const NONCLIENTMETRICSA *m)
{
    static const char *const sizes[] = { "BorderWidth", "ScrollWidth", "ScrollHeight", "CaptionWidth", "CaptionHeight",
        "SmCaptionWidth", "SmCaptionHeight", "MenuWidth", "MenuHeight" };
    NONCLIENTMETRICSA g;
    put(what);
    P1(": %d", set(SPI_SETNONCLIENTMETRICS, 0, m, BOTH));
    zero(&g, sizeof g);
    g.cbSize = NCM_SIZE;
    P1(" get %d", SPI(SPI_GETNONCLIENTMETRICS, 0, &g, 0));
    P4(" %d %d %d %d", g.iBorderWidth, g.iScrollWidth, g.iScrollHeight, g.iCaptionWidth);
    P4(" %d %d %d %d", g.iCaptionHeight, g.iSmCaptionWidth, g.iSmCaptionHeight, g.iMenuWidth);
    P1(" %d", g.iMenuHeight);
    put_font(&g.lfCaptionFont);
    put_font(&g.lfSmCaptionFont);
    put_font(&g.lfMenuFont);
    put_font(&g.lfStatusFont);
    put_font(&g.lfMessageFont);
    end_rec();
    put_metrics();
    end_rec();
    for (int i = 0; i < N(sizes); i++)
        put_reg(METRICS, sizes[i]);
    put_reg(METRICS, "CaptionFont");
    put_reg(METRICS, "MessageFont");
    end_rec();
    /* the frame of a window follows */
    RECT r = { 100, 100, 200, 200 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    P4("frame %d %d %d %d", 100 - r.left, 100 - r.top, r.right - 200, r.bottom - 200);
    end_rec();
}

static void window_metrics(void)
{
    static const struct { short at, v; } c[] = { { 0, 3 }, { 0, 0 }, { 0, 60 }, { 1, 17 }, { 1, 0 }, { 2, 20 }, { 2, 0 },
        { 3, 30 }, { 3, 0 }, { 4, 25 }, { 4, 0 }, { 5, 20 }, { 5, 0 }, { 6, 22 }, { 6, 0 }, { 7, 30 }, { 7, 0 }, { 8, 25 }, { 8, 0 } };
    static const int fonts[] = { -5, -9, -10, -12, 13 };
    NONCLIENTMETRICSA m = base;
    ncm("standard", &m);
    for (int i = 0; i < N(c); i++) {
        m = base;
        int *f[] = { &m.iBorderWidth, &m.iScrollWidth, &m.iScrollHeight, &m.iCaptionWidth, &m.iCaptionHeight,
                     &m.iSmCaptionWidth, &m.iSmCaptionHeight, &m.iMenuWidth, &m.iMenuHeight };
        *f[c[i].at] = c[i].v;
        ncm("size", &m);
    }
    /* the message font holds nothing: any height, and points in the registry */
    for (int i = 0; i < N(fonts); i++) {
        m = base;
        m.lfMessageFont.lfHeight = fonts[i];
        m.lfMessageFont.lfWeight = 700;
        ncm("font", &m);
    }
    static const int size[] = { 0, 4, 339, 341, 344, 500 };
    for (int i = 0; i < N(size); i++) {
        m = base;
        m.cbSize = (UINT)size[i];
        P4("size %d: get %d set %d", size[i], SPI(SPI_GETNONCLIENTMETRICS, 0, &m, 0), set(SPI_SETNONCLIENTMETRICS, 0, &m, BOTH), 0);
        end_rec();
    }
    ncm("standard", &base);
    group("window metrics", in_font(0xDA986B13));
}

static void icons(void)
{
    static const int s[] = { 74, 10, 75 };
    for (int v = 0; v < 2; v++)
        for (int i = 0; i < N(s); i++) {
            int a = v ? SPI_ICONVERTICALSPACING : SPI_ICONHORIZONTALSPACING, got = 0;
            P2("spacing %d: %d", s[i], set(a, s[i], 0, BOTH));
            SPI(a, 0, &got, 0);
            P2(" get %d is %d", got, GetSystemMetrics(v ? SM_CYICONSPACING : SM_CXICONSPACING));
            put_reg(METRICS, v ? "IconVerticalSpacing" : "IconSpacing");
            end_rec();
        }
    ICONMETRICSA first_icons = { sizeof first_icons }, im;
    SPI(SPI_GETICONMETRICS, 0, &first_icons, 0);
    static const int c[][4] = { { 60, 61, 0, 76 }, { 5, 5, 1, 76 }, { 50, 50, 1, 4 }, { 75, 75, 1, 76 } };
    for (int i = 0; i < N(c); i++) {
        im = first_icons;
        im.iHorzSpacing = c[i][0];
        im.iVertSpacing = c[i][1];
        im.iTitleWrap = c[i][2];
        im.lfFont = base.lfMessageFont;
        im.lfFont.lfHeight -= i;
        im.cbSize = (UINT)c[i][3];
        P1("icons: %d", set(SPI_SETICONMETRICS, 0, &im, BOTH));
        im.cbSize = sizeof im;
        P1(" get %d", SPI(SPI_GETICONMETRICS, 0, &im, 0));
        P4(" %d %d %d", im.iHorzSpacing, im.iVertSpacing, im.iTitleWrap, 0);
        put_font(&im.lfFont);
        put_reg(METRICS, "IconSpacing");
        put_reg(METRICS, "IconVerticalSpacing");
        put_reg(METRICS, "IconTitleWrap");
        put_reg(METRICS, "IconFont");
        end_rec();
    }
    P1("font: %d", set(SPI_SETICONTITLELOGFONT, sizeof(LOGFONTA), &base.lfCaptionFont, BOTH));
    LOGFONTA f;
    P1(" get %d", SPI(SPI_GETICONTITLELOGFONT, sizeof f, &f, 0) != 0);
    put_font(&f);
    put_reg(METRICS, "IconFont");
    end_rec();
    SPI(SPI_SETICONMETRICS, 0, &first_icons, SPIF_UPDATEINIFILE);

    MINIMIZEDMETRICS first_min = { sizeof first_min }, k;
    SPI(SPI_GETMINIMIZEDMETRICS, 0, &first_min, 0);
    static const int mm[][5] = { { 180, 1, 2, 5, 20 }, { -1, -1, -1, -1, 20 }, { 1, 1, 1, 1, 24 }, { 154, 0, 0, 8, 20 } };
    for (int i = 0; i < N(mm); i++) {
        MINIMIZEDMETRICS q = { (UINT)mm[i][4], mm[i][0], mm[i][1], mm[i][2], mm[i][3] };
        P1("minimized: %d", set(SPI_SETMINIMIZEDMETRICS, 0, &q, BOTH));
        k.cbSize = sizeof k;
        SPI(SPI_GETMINIMIZEDMETRICS, 0, &k, 0);
        P4(" get %d %d %d %d", k.iWidth, k.iHorzGap, k.iVertGap, k.iArrange);
        P4(" is %d %d %d %d", GetSystemMetrics(SM_CXMINSPACING), GetSystemMetrics(SM_CYMINSPACING),
           GetSystemMetrics(SM_ARRANGE), GetSystemMetrics(SM_CXMINIMIZED));
        put_reg(METRICS, "MinWidth");
        put_reg(METRICS, "MinHorzGap");
        put_reg(METRICS, "MinVertGap");
        put_reg(METRICS, "MinArrange");
        end_rec();
    }
    SPI(SPI_SETMINIMIZEDMETRICS, 0, &first_min, SPIF_UPDATEINIFILE);

    ANIMATIONINFO first_an = { sizeof first_an, 0 };
    SPI(SPI_GETANIMATION, 0, &first_an, 0);
    for (int i = 5; i >= 0; i -= 5) {
        ANIMATIONINFO an = { sizeof an, i };
        P1("animation: %d", set(SPI_SETANIMATION, 0, &an, BOTH));
        an.iMinAnimate = 9;
        SPI(SPI_GETANIMATION, 0, &an, 0);
        P1(" get %d", an.iMinAnimate);
        put_reg(METRICS, "MinAnimate");
        end_rec();
    }
    SPI(SPI_SETANIMATION, 0, &first_an, SPIF_UPDATEINIFILE);
    group("icons", 0x31E3EE3E);
}

static void work_area(void)
{
    RECT was, r;
    SPI(SPI_GETWORKAREA, 0, &was, 0);
    static const RECT t[] = { { 10, 20, 300, 400 }, { -5, 20, 300, 400 }, { 10, 20, 9000, 400 }, { 10, 20, 300, 9000 },
                              { 300, 20, 200, 400 }, { 10, 100, 300, 100 } };
    for (int i = 0; i < N(t); i++) {
        SPI(SPI_SETWORKAREA, 0, &t[i], 0);
        put("work:");
        SPI(SPI_GETWORKAREA, 0, &r, 0);
        P4(" %d %d %d %d", r.left, r.top, r.right, r.bottom);
        P4(" full %d %d zoomed %d %d", GetSystemMetrics(SM_CXFULLSCREEN), GetSystemMetrics(SM_CYFULLSCREEN),
           GetSystemMetrics(SM_CXMAXIMIZED), GetSystemMetrics(SM_CYMAXIMIZED));
        end_rec();
    }
    P1("whole: %d", SPI(SPI_SETWORKAREA, 0, 0, 0));
    SPI(SPI_GETWORKAREA, 0, &r, 0);
    P2(" %d %d", r.right == GetSystemMetrics(SM_CXSCREEN), r.bottom == GetSystemMetrics(SM_CYSCREEN));
    end_rec();
    SPI(SPI_SETWORKAREA, 0, &was, 0);

    static const char *const names[] = { NULL, "", "DISPLAY", "display1", "\\\\.\\DISPLAY1", "\\\\.\\display1",
                                         "\\\\.\\DISPLAY2", "\\\\.\\DISPLAY1\\Monitor0" };
    for (int i = 0; i < N(names); i++) {
        DEVMODEA d;
        zero(&d, sizeof d);
        d.dmSize = sizeof d;
        int ok = EnumDisplaySettingsA(names[i], ENUM_CURRENT_SETTINGS, &d);
        P4("display %d: %d place %d", i, ok, (d.dmFields & DM_POSITION) != 0, 0);
        end_rec();
    }
    group("work area and display", 0x01B492CD);
}

void test_params(void)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    *(FARPROC *)&r_open = GetProcAddress(a, "RegOpenKeyExA");
    *(FARPROC *)&r_query = GetProcAddress(a, "RegQueryValueExA");
    *(FARPROC *)&r_close = GetProcAddress(a, "RegCloseKey");
    WNDCLASSA wc = { 0, par_proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "PARTEST" };
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(0, "PARTEST", "settings", WS_POPUP, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);
    int dragfull = 0, wheel = 3, delay = 0, lock = 0, beep = 1, keys = 31, wait = 1, wrap = 1;
    SPI(SPI_GETDRAGFULLWINDOWS, 0, &dragfull, 0);
    SPI(SPI_GETWHEELSCROLLLINES, 0, &wheel, 0);
    SPI(SPI_GETMENUSHOWDELAY, 0, &delay, 0);
    SPI(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &lock, 0);
    SPI(SPI_GETBEEP, 0, &beep, 0);
    SPI(SPI_GETKEYBOARDSPEED, 0, &keys, 0);
    SPI(SPI_GETKEYBOARDDELAY, 0, &wait, 0);
    SPI(SPI_GETICONTITLEWRAP, 0, &wrap, 0);
    UINT click = GetDoubleClickTime();
    first.cbSize = NCM_SIZE;
    SPI(SPI_GETNONCLIENTMETRICS, 0, &first, 0);
    base = first;
    base.iBorderWidth = 1;
    base.iScrollWidth = base.iScrollHeight = 16;
    base.iCaptionWidth = base.iCaptionHeight = base.iMenuWidth = base.iMenuHeight = 18;
    base.iSmCaptionWidth = 13;
    base.iSmCaptionHeight = 15;
    base.lfSmCaptionFont = base.lfMenuFont = base.lfStatusFont = base.lfMessageFont;
    SPI(SPI_SETNONCLIENTMETRICS, 0, &base, 0);
    SPI(SPI_ICONHORIZONTALSPACING, 75, 0, 0);
    SPI(SPI_ICONVERTICALSPACING, 75, 0, 0);
    answers();
    numbers();
    clicks_and_mouse();
    preferences();
    window_metrics();
    icons();
    work_area();
    SPI(SPI_SETNONCLIENTMETRICS, 0, &first, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDRAGFULLWINDOWS, dragfull, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETWHEELSCROLLLINES, wheel, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETMENUSHOWDELAY, delay, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, lock, SPIF_UPDATEINIFILE);
    SPI(SPI_SETBEEP, beep, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETKEYBOARDSPEED, keys, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETKEYBOARDDELAY, wait, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETICONTITLEWRAP, wrap, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDOUBLECLKWIDTH, 4, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDOUBLECLKHEIGHT, 4, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDOUBLECLICKTIME, click, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDRAGWIDTH, 2, 0, SPIF_UPDATEINIFILE);
    SPI(SPI_SETDRAGHEIGHT, 2, 0, SPIF_UPDATEINIFILE);
    DestroyWindow(w);
    pump();
}

#ifdef PARAMS_MAIN
RECORDS_MAIN("PARTEST", test_params)
#endif
