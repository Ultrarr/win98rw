/* USER32.DLL for win98rw: system colours and metrics, rectangles, text
 * drawing, 3D edges, wsprintf, character helpers, cursors and icons (until
 * resources), the clipboard.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------------------- system colours */

static COLORREF colors[31] = {
    RGB(192, 192, 192), RGB(0, 128, 128), RGB(0, 0, 128), RGB(128, 128, 128),      /* scrollbar, desktop, captions */
    RGB(192, 192, 192), RGB(255, 255, 255), RGB(0, 0, 0), RGB(0, 0, 0),            /* menu, window, frame, menu text */
    RGB(0, 0, 0), RGB(255, 255, 255), RGB(192, 192, 192), RGB(192, 192, 192),      /* window text, caption text, borders */
    RGB(128, 128, 128), RGB(0, 0, 128), RGB(255, 255, 255), RGB(192, 192, 192),    /* app workspace, highlight, 3D face */
    RGB(128, 128, 128), RGB(128, 128, 128), RGB(0, 0, 0), RGB(192, 192, 192),      /* shadow, gray text, button text, inactive caption text */
    RGB(255, 255, 255), RGB(0, 0, 0), RGB(192, 192, 192), RGB(0, 0, 0),            /* 3D highlight, dark shadow, light, info text */
    RGB(255, 255, 225), RGB(192, 192, 192), RGB(0, 0, 255), RGB(16, 132, 208),     /* info, -, hot light, gradient active */
    RGB(181, 181, 181), RGB(0, 0, 128), RGB(192, 192, 192),                         /* gradient inactive, menu highlight, menu bar */
};
static HBRUSH brushes[31];

COLORREF syscolor(int i) { return i >= 0 && i < 31 ? colors[i] : 0; }

HBRUSH sysbrush(int i)
{
    if (i < 0 || i >= 31)
        return NULL;
    if (!brushes[i] || GetObjectType(brushes[i]) != OBJ_BRUSH)
        brushes[i] = CreateSolidBrush(colors[i]);
    return brushes[i];
}

EXPORT DWORD WINAPI GetSysColor(int i) { return syscolor(i); }
EXPORT HBRUSH WINAPI GetSysColorBrush(int i) { return sysbrush(i); }
EXPORT BOOL WINAPI SetSysColors(int n, const INT *idx, const COLORREF *c)
{
    for (int i = 0; i < n; i++)
        if (idx[i] >= 0 && idx[i] < 31) {
            colors[idx[i]] = c[i];
            if (brushes[idx[i]]) {
                DeleteObject(brushes[idx[i]]);
                brushes[idx[i]] = NULL;
            }
        }
    InvalidateRect(NULL, NULL, TRUE);
    return TRUE;
}

/* ------------------------------------------------------ system metrics */

static RECT work;
static int work_set;

EXPORT int WINAPI GetSystemMetrics(int i)
{
    if (i == SM_CXMAXTRACK || i == SM_CYMAXTRACK || i == SM_CXMAXIMIZED || i == SM_CYMAXIMIZED ||
        i == SM_CXFULLSCREEN || i == SM_CYFULLSCREEN)
        wnd_init();
    switch (i) {
    /* only the screen size needs the screen (and sets the video mode) */
    case SM_CXSCREEN: case SM_CXVIRTUALSCREEN: wnd_init(); return scr_w;
    case SM_CYSCREEN: case SM_CYVIRTUALSCREEN: wnd_init(); return scr_h;
    case SM_XVIRTUALSCREEN: case SM_YVIRTUALSCREEN: return 0;
    case SM_CXVSCROLL: case SM_CYHSCROLL: case SM_CYVSCROLL: case SM_CXHSCROLL: return 16;
    case SM_CYVTHUMB: case SM_CXHTHUMB: return 16;
    case SM_CYCAPTION: return 18;
    case SM_CYSMCAPTION: return 14;
    case SM_CXBORDER: case SM_CYBORDER: return 1;
    case SM_CXDLGFRAME: case SM_CYDLGFRAME: return 3;
    case SM_CXFRAME: case SM_CYFRAME: return 4;
    case SM_CXEDGE: case SM_CYEDGE: return 2;
    case SM_CXICON: case SM_CYICON: case SM_CXCURSOR: case SM_CYCURSOR: return 32;
    case SM_CXSMICON: case SM_CYSMICON: return 16;
    case SM_CYMENU: return 18;
    case SM_CXSIZE: case SM_CYSIZE: return 16;
    case SM_CXSMSIZE: case SM_CYSMSIZE: return 12;
    case SM_CXMENUSIZE: case SM_CYMENUSIZE: return 18;
    case SM_CXMIN: case SM_CXMINTRACK: return 112;
    case SM_CYMIN: case SM_CYMINTRACK: return 27;
    case SM_CXMAXTRACK: return scr_w + 12;
    case SM_CYMAXTRACK: return scr_h + 12;
    case SM_CXMAXIMIZED: return (work_set ? work.right - work.left : scr_w) + 8;
    case SM_CYMAXIMIZED: return (work_set ? work.bottom - work.top : scr_h) + 8;
    case SM_CXFULLSCREEN: return work_set ? work.right - work.left : scr_w;
    case SM_CYFULLSCREEN: return (work_set ? work.bottom - work.top : scr_h) - 18;
    case SM_CXDOUBLECLK: case SM_CYDOUBLECLK: return 4;
    case SM_CXDRAG: case SM_CYDRAG: return 2;
    case SM_CXICONSPACING: case SM_CYICONSPACING: return 75;
    case SM_CXMINSPACING: return 160;
    case SM_CYMINSPACING: return 24;
    case SM_CXMINIMIZED: return 160;
    case SM_CYMINIMIZED: return 24;
    case SM_CXMENUCHECK: case SM_CYMENUCHECK: return 13;
    case SM_MOUSEPRESENT: { POINT p; GetCursorPos(&p); return mouse_ok; }
    case SM_CMOUSEBUTTONS: return mouse_ok ? 2 : 0;
    case SM_CMONITORS: return 1;
    case SM_SAMEDISPLAYFORMAT: return 1;
    case SM_ARRANGE: return ARW_HIDE;
    }
    return 0;
}

/* ------------------------------------------------------------ wallpaper */
/* The wallpaper's file name, one for all programs (USER32's data is
 * shared). Windows 98 keeps it in HKCU\Control Panel\Desktop Wallpaper,
 * "(None)" or "" for none; the way it is laid out (TileWallpaper,
 * WallpaperStyle) is in the same key, where the display settings write
 * it. The shell draws it: SPI_SETDESKWALLPAPER tells every top-level
 * window with WM_SETTINGCHANGE, and the shell reads the key again. */
#define DESKTOP_KEY "Control Panel\\Desktop"
static char wallpaper[MAX_PATH];
static int wallpaper_read;

static HKEY desktop_key(int create)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = a ? (void *)GetProcAddress(a, "RegOpenKeyExA") : NULL;
    LONG (WINAPI *mk)(HKEY, LPCSTR, PHKEY) = a ? (void *)GetProcAddress(a, "RegCreateKeyA") : NULL;
    HKEY k = NULL;
    if (create ? !mk || mk(HKEY_CURRENT_USER, DESKTOP_KEY, &k) : !open || open(HKEY_CURRENT_USER, DESKTOP_KEY, 0, KEY_READ, &k))
        return NULL;
    return k;
}

static void desktop_key_close(HKEY k)
{
    LONG (WINAPI *close)(HKEY) = (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegCloseKey");
    if (close)
        close(k);
}

static void wallpaper_set(const char *s)
{
    int i = 0;
    if (s && lstrcmpiA(s, "(None)"))
        for (; s[i] && i < MAX_PATH - 1; i++)
            wallpaper[i] = s[i];
    wallpaper[i] = 0;
}

/* the registry's wallpaper (at the first question, and for
 * SPI_SETDESKWALLPAPER with no name, as in Windows 98) */
static void wallpaper_load(void)
{
    char b[MAX_PATH];
    HKEY k = desktop_key(0);
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) =
        k ? (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegQueryValueExA") : NULL;
    DWORD type = 0, cb = sizeof b - 1;
    if (!query || query(k, "Wallpaper", NULL, &type, (BYTE *)b, &cb) || type != REG_SZ)
        cb = 0;
    b[cb < sizeof b ? cb : sizeof b - 1] = 0;
    if (k)
        desktop_key_close(k);
    wallpaper_set(b);
    wallpaper_read = 1;
}

static BOOL wallpaper_change(const char *s, UINT wi)
{
    if (!s || s == (const char *)-1)        /* SETWALLPAPER_DEFAULT: the registry's again */
        wallpaper_load();
    else {
        wallpaper_set(s);
        wallpaper_read = 1;
    }
    if (s && s != (const char *)-1 && (wi & SPIF_UPDATEINIFILE)) {
        HKEY k = desktop_key(1);
        LONG (WINAPI *set)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD) =
            k ? (void *)GetProcAddress(GetModuleHandleA("ADVAPI32.DLL"), "RegSetValueExA") : NULL;
        const char *v = wallpaper[0] ? wallpaper : "(None)";
        BOOL ok = set && !set(k, "Wallpaper", 0, REG_SZ, (const BYTE *)v, (DWORD)lstrlenA(v) + 1);
        if (k)
            desktop_key_close(k);
        if (!ok)
            return FALSE;
    }
    if (wi & SPIF_SENDCHANGE) {
        DWORD_PTR r;
        SendMessageTimeoutA(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETDESKWALLPAPER, 0, SMTO_ABORTIFHUNG, 2000, &r);
    }
    return TRUE;
}

EXPORT BOOL WINAPI SystemParametersInfoA(UINT a, UINT ui, PVOID pv, UINT wi)
{
    wnd_init();
    switch (a) {
    case SPI_SETDESKWALLPAPER:
        return wallpaper_change(pv, wi);
    case SPI_GETDESKWALLPAPER:          /* ui: the buffer's size */
        if (!pv || !ui)
            return FALSE;
        if (!wallpaper_read)
            wallpaper_load();
        lstrcpynA(pv, wallpaper, (int)ui);
        return TRUE;
    case SPI_GETWORKAREA:
        if (work_set) *(RECT *)pv = work;
        else rc_set((RECT *)pv, 0, 0, scr_w, scr_h);
        return TRUE;
    case SPI_SETWORKAREA:
        if (pv) { work = *(RECT *)pv; work_set = 1; }
        else work_set = 0;
        return TRUE;
    case SPI_GETNONCLIENTMETRICS: {
        NONCLIENTMETRICSA *m = pv;
        UINT sz = m->cbSize ? m->cbSize : sizeof *m;
        memset(m, 0, sz);
        m->cbSize = sz;
        m->iBorderWidth = 1; m->iScrollWidth = m->iScrollHeight = 16;
        m->iCaptionWidth = m->iCaptionHeight = 18; m->iSmCaptionWidth = m->iSmCaptionHeight = 14;
        m->iMenuWidth = m->iMenuHeight = 18;
        GetObjectA(GetStockObject(SYSTEM_FONT), sizeof(LOGFONTA), &m->lfCaptionFont);
        GetObjectA(GetStockObject(DEFAULT_GUI_FONT), sizeof(LOGFONTA), &m->lfSmCaptionFont);
        m->lfMenuFont = m->lfStatusFont = m->lfMessageFont = m->lfSmCaptionFont;
        return TRUE;
    }
    case SPI_GETICONTITLELOGFONT:
        GetObjectA(GetStockObject(DEFAULT_GUI_FONT), sizeof(LOGFONTA), pv);
        return TRUE;
    case SPI_GETSCREENSAVEACTIVE: case SPI_GETBEEP: case SPI_GETFONTSMOOTHING: case SPI_GETSHOWSOUNDS:
    case SPI_GETMENUDROPALIGNMENT: case SPI_GETLOWPOWERACTIVE: case SPI_GETPOWEROFFACTIVE: case SPI_GETSCREENREADER:
        if (pv) *(BOOL *)pv = FALSE;
        return TRUE;
    case SPI_GETDRAGFULLWINDOWS:
        if (pv) *(BOOL *)pv = drag_full_windows();
        return TRUE;
    case SPI_SETDRAGFULLWINDOWS:
        set_drag_full_windows((int)ui);
        return TRUE;
    case SPI_GETKEYBOARDDELAY: if (pv) *(int *)pv = 1; return TRUE;
    case SPI_GETKEYBOARDSPEED: if (pv) *(DWORD *)pv = 31; return TRUE;
    case SPI_GETWHEELSCROLLLINES: if (pv) *(UINT *)pv = 3; return TRUE;
    case SPI_GETMOUSE:
        if (!pv) return FALSE;
        memcpy(pv, mouse_params, sizeof mouse_params);
        return TRUE;
    case SPI_SETMOUSE:
        if (!pv) return FALSE;
        memcpy(mouse_params, pv, sizeof mouse_params);
        return TRUE;
    case SPI_GETMOUSESPEED:
        if (!pv) return FALSE;
        *(int *)pv = 10;
        return TRUE;
    case SPI_GETBORDER: if (pv) *(int *)pv = 1; return TRUE;
    case SPI_GETICONMETRICS: case SPI_GETANIMATION: case SPI_GETMINIMIZEDMETRICS:
        if (pv) memset((u32 *)pv + 1, 0, *(UINT *)pv - 4);
        return TRUE;
    case SPI_GETHIGHCONTRAST:
        return FALSE;
    case SPI_GETSCREENSAVETIMEOUT: if (pv) *(int *)pv = 0; return TRUE;
    case SPI_SETSCREENSAVEACTIVE: case SPI_SETBEEP:
    case SPI_SETKEYBOARDDELAY: case SPI_SETKEYBOARDSPEED: case SPI_SETDOUBLECLICKTIME:
    case SPI_SETSCREENSAVETIMEOUT: case SPI_SETICONTITLELOGFONT:
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------ rectangles */

EXPORT BOOL WINAPI SetRect(RECT *r, int l, int t, int ri, int b) { if (!r) return FALSE; rc_set(r, l, t, ri, b); return TRUE; }
EXPORT BOOL WINAPI SetRectEmpty(RECT *r) { if (!r) return FALSE; rc_set(r, 0, 0, 0, 0); return TRUE; }
EXPORT BOOL WINAPI CopyRect(RECT *d, const RECT *s) { if (!d || !s) return FALSE; *d = *s; return TRUE; }
EXPORT BOOL WINAPI IsRectEmpty(const RECT *r) { return !r || rc_empty(r); }
EXPORT BOOL WINAPI EqualRect(const RECT *a, const RECT *b)
{
    return a && b && a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
EXPORT BOOL WINAPI PtInRect(const RECT *r, POINT p) { return r && rc_in(r, p.x, p.y); }
EXPORT BOOL WINAPI OffsetRect(RECT *r, int dx, int dy) { if (!r) return FALSE; rc_off(r, dx, dy); return TRUE; }
EXPORT BOOL WINAPI InflateRect(RECT *r, int dx, int dy)
{
    if (!r) return FALSE;
    r->left -= dx; r->right += dx; r->top -= dy; r->bottom += dy;
    return TRUE;
}
EXPORT BOOL WINAPI IntersectRect(RECT *d, const RECT *a, const RECT *b) { return rc_and(d, a, b); }
EXPORT BOOL WINAPI UnionRect(RECT *d, const RECT *a, const RECT *b) { rc_union(d, a, b); return !rc_empty(d); }
EXPORT BOOL WINAPI SubtractRect(RECT *d, const RECT *a, const RECT *b)
{
    RECT x;
    *d = *a;
    if (!rc_and(&x, a, b))
        return !rc_empty(d);
    if (x.top == a->top && x.bottom == a->bottom) {
        if (x.left == a->left) d->left = x.right;
        else if (x.right == a->right) d->right = x.left;
    } else if (x.left == a->left && x.right == a->right) {
        if (x.top == a->top) d->top = x.bottom;
        else if (x.bottom == a->bottom) d->bottom = x.top;
    }
    return !rc_empty(d);
}

/* --------------------------------------------------------------- drawing */

static HBRUSH real_brush(HBRUSH b)
{
    if ((u32)b && (u32)b <= 31)
        return sysbrush((int)(u32)b - 1);
    return b;
}

EXPORT int WINAPI FillRect(HDC dc, const RECT *r, HBRUSH b)
{
    b = real_brush(b);
    if (gdi_fill)
        return gdi_fill(dc, r, b);
    HBRUSH o = SelectObject(dc, b);
    PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, PATCOPY);
    SelectObject(dc, o);
    return 1;
}

EXPORT int WINAPI FrameRect(HDC dc, const RECT *r, HBRUSH b)
{
    if (rc_empty(r))
        return 0;
    RECT e[4];
    rc_set(&e[0], r->left, r->top, r->right, r->top + 1);
    rc_set(&e[1], r->left, r->bottom - 1, r->right, r->bottom);
    rc_set(&e[2], r->left, r->top, r->left + 1, r->bottom);
    rc_set(&e[3], r->right - 1, r->top, r->right, r->bottom);
    for (int i = 0; i < 4; i++)
        FillRect(dc, &e[i], b);
    return 1;
}

EXPORT BOOL WINAPI InvertRect(HDC dc, const RECT *r)
{
    return PatBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, DSTINVERT);
}

EXPORT BOOL WINAPI DrawFocusRect(HDC dc, const RECT *r)
{
    /* dotted, by inverting every other pixel */
    for (int x = r->left; x < r->right; x += 2) {
        PatBlt(dc, x, r->top, 1, 1, DSTINVERT);
        PatBlt(dc, x, r->bottom - 1, 1, 1, DSTINVERT);
    }
    for (int y = r->top + 2; y < r->bottom - 1; y += 2) {
        PatBlt(dc, r->left, y, 1, 1, DSTINVERT);
        PatBlt(dc, r->right - 1, y, 1, 1, DSTINVERT);
    }
    return TRUE;
}

static void hline(HDC dc, int x0, int x1, int y, int c)
{
    if (x1 > x0) { RECT r; rc_set(&r, x0, y, x1, y + 1); FillRect(dc, &r, sysbrush(c)); }
}
static void vline(HDC dc, int x, int y0, int y1, int c)
{
    if (y1 > y0) { RECT r; rc_set(&r, x, y0, x + 1, y1); FillRect(dc, &r, sysbrush(c)); }
}

/* one border: top/left in colour a, bottom/right in colour b */
static void border(HDC dc, RECT *r, int a, int b, UINT f)
{
    if (f & BF_TOP) hline(dc, r->left, r->right, r->top, a);
    if (f & BF_LEFT) vline(dc, r->left, r->top, r->bottom, a);
    if (f & BF_BOTTOM) hline(dc, r->left, r->right, r->bottom - 1, b);
    if (f & BF_RIGHT) vline(dc, r->right - 1, r->top, r->bottom, b);
    if (f & BF_TOP) r->top++;
    if (f & BF_LEFT) r->left++;
    if (f & BF_BOTTOM) r->bottom--;
    if (f & BF_RIGHT) r->right--;
}

void draw_edge(HDC dc, RECT *rc, UINT edge, UINT f)
{
    RECT r = *rc;
    if (f & BF_MONO) {
        if (edge & (BDR_RAISEDOUTER | BDR_SUNKENOUTER)) border(dc, &r, COLOR_WINDOWFRAME, COLOR_WINDOWFRAME, f);
        if (edge & (BDR_RAISEDINNER | BDR_SUNKENINNER)) border(dc, &r, COLOR_WINDOW, COLOR_WINDOW, f);
    } else if (f & BF_FLAT) {
        if (edge & (BDR_RAISEDOUTER | BDR_SUNKENOUTER)) border(dc, &r, COLOR_BTNSHADOW, COLOR_BTNSHADOW, f);
        if (edge & (BDR_RAISEDINNER | BDR_SUNKENINNER)) border(dc, &r, COLOR_BTNFACE, COLOR_BTNFACE, f);
    } else {
        if (edge & BDR_RAISEDOUTER) border(dc, &r, COLOR_3DLIGHT, COLOR_3DDKSHADOW, f);
        else if (edge & BDR_SUNKENOUTER) border(dc, &r, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT, f);
        if (edge & BDR_RAISEDINNER) border(dc, &r, COLOR_BTNHIGHLIGHT, COLOR_BTNSHADOW, f);
        else if (edge & BDR_SUNKENINNER) border(dc, &r, COLOR_3DDKSHADOW, COLOR_3DLIGHT, f);
    }
    if (f & BF_MIDDLE)
        FillRect(dc, &r, sysbrush(COLOR_BTNFACE));
    if (f & BF_ADJUST)
        *rc = r;
}

EXPORT BOOL WINAPI DrawEdge(HDC dc, RECT *r, UINT edge, UINT f)
{
    draw_edge(dc, r, edge, f);
    return TRUE;
}

void draw_button_face(HDC dc, const RECT *rc, int pressed, int focus)
{
    RECT r = *rc;
    if (pressed) {
        FrameRect(dc, &r, sysbrush(COLOR_WINDOWFRAME));
        InflateRect(&r, -1, -1);
        FrameRect(dc, &r, sysbrush(COLOR_BTNSHADOW));
        InflateRect(&r, -1, -1);
        FillRect(dc, &r, sysbrush(COLOR_BTNFACE));
        return;
    }
    if (focus) {
        FrameRect(dc, &r, sysbrush(COLOR_WINDOWFRAME));
        InflateRect(&r, -1, -1);
    }
    draw_edge(dc, &r, EDGE_RAISED, BF_RECT | BF_MIDDLE);
}

EXPORT BOOL WINAPI DrawFrameControl(HDC dc, RECT *r, UINT type, UINT state)
{
    if (type == DFC_BUTTON) {
        if ((state & 0x1F) == DFCS_BUTTONPUSH) {
            draw_button_face(dc, r, (state & DFCS_PUSHED) != 0, 0);
            return TRUE;
        }
        RECT b = *r;
        int s = imin(r->right - r->left, r->bottom - r->top);
        if (s > 13) s = 13;
        b.right = b.left + s; b.bottom = b.top + s;
        draw_edge(dc, &b, EDGE_SUNKEN, BF_RECT | BF_ADJUST);
        FillRect(dc, &b, sysbrush(state & DFCS_INACTIVE ? COLOR_BTNFACE : COLOR_WINDOW));
        if (state & DFCS_CHECKED) {
            if ((state & 0x1F) == DFCS_BUTTONRADIO || (state & 0x1F) == DFCS_BUTTONRADIOIMAGE) {
                RECT d = b;
                InflateRect(&d, -2, -2);
                FillRect(dc, &d, sysbrush(COLOR_WINDOWTEXT));
            } else {
                HPEN p = CreatePen(PS_SOLID, 1, syscolor(COLOR_WINDOWTEXT)), o = SelectObject(dc, p);
                for (int i = 0; i < 3; i++) {
                    MoveToEx(dc, b.left + 1, b.top + 3 + i, NULL);
                    LineTo(dc, b.left + 3, b.top + 5 + i);
                    LineTo(dc, b.left + 8, b.top + i);
                }
                SelectObject(dc, o);
                DeleteObject(p);
            }
        }
        return TRUE;
    }
    if (type == DFC_CAPTION || type == DFC_SCROLL) {
        draw_button_face(dc, r, (state & DFCS_PUSHED) != 0, 0);
        return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------- DrawText */

/* text is measured with the DC's font: proportional faces have a width
 * for each character */
static int ext(HDC dc, const char *b, int k)
{
    SIZE z;
    if (k <= 0 || !GetTextExtentPoint32A(dc, b, k, &z))
        return 0;
    return z.cx;
}

static int tab_w(HDC dc)
{
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    return 8 * (tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : 8);
}

/* the characters of s[0..n) as drawn: '&' prefixes out, "&&" one '&';
 * *ul is the index in b of the underlined one or -1 */
static int strip(const char *s, int n, UINT f, char *b, int cap, int *ul)
{
    int k = 0;
    *ul = -1;
    for (int i = 0; i < n && k < cap; i++) {
        if (s[i] == '&' && !(f & DT_NOPREFIX)) {
            if (i + 1 < n && s[i + 1] == '&') { b[k++] = '&'; i++; continue; }
            *ul = k;
            continue;
        }
        b[k++] = s[i];
    }
    return k;
}

/* walks b[0..k) in runs between tabs (expanded with DT_EXPANDTABS):
 * draws them at x, y when out, gives the x offset of character j in
 * *xj, returns the width */
static int runs(HDC dc, const char *b, int k, UINT f, int x, int y, const RECT *clip, int out, int j, int *xj)
{
    int tw = (f & DT_EXPANDTABS) ? tab_w(dc) : 0, cx = 0, a = 0;
    for (int i = 0; i <= k; i++) {
        if (i < k && !(tw && b[i] == '\t'))
            continue;
        if (xj && j >= a && j < i)
            *xj = cx + ext(dc, b + a, j - a);
        if (out && i > a)
            ExtTextOutA(dc, x + cx, y, (f & DT_NOCLIP) ? 0 : ETO_CLIPPED, clip, b + a, (UINT)(i - a), NULL);
        cx += ext(dc, b + a, i - a);
        if (i < k)
            cx = (cx / tw + 1) * tw;
        a = i + 1;
    }
    return cx;
}

static int line_w(HDC dc, const char *s, int n, UINT f)
{
    char b[512];
    int ul, k = strip(s, n, f, b, sizeof b, &ul);
    return runs(dc, b, k, f, 0, 0, NULL, 0, -1, NULL);
}

/* one line of up to n characters at x, y with '&' prefixes */
static void out_line(HDC dc, int x, int y, const char *s, int n, UINT f, const RECT *clip)
{
    if (f & DT_CALCRECT)
        return;
    char b[512];
    int ul, k = strip(s, n, f, b, sizeof b, &ul), ux = 0;
    runs(dc, b, k, f, x, y, clip, 1, ul, &ux);
    if (ul >= 0 && ul < k && !(f & DT_HIDEPREFIX)) {
        TEXTMETRICA tm;
        GetTextMetricsA(dc, &tm);
        HPEN p = CreatePen(PS_SOLID, 1, GetTextColor(dc)), o = SelectObject(dc, p);
        MoveToEx(dc, x + ux, y + tm.tmAscent + 1, NULL);
        LineTo(dc, x + ux + ext(dc, b + ul, 1), y + tm.tmAscent + 1);
        SelectObject(dc, o);
        DeleteObject(p);
    }
}

EXPORT int WINAPI DrawTextExA(HDC dc, LPSTR s, int n, RECT *r, UINT f, DRAWTEXTPARAMS *p)
{
    if (!s || !r)
        return 0;
    if (n < 0)
        n = (int)strlen(s);
    if (USER_WAITS())
        gdi_text_ahead(dc, s, n);
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    int lh = tm.tmHeight;
    int width = r->right - r->left;
    int y = r->top, maxw = 0, lines = 0;
    int i = 0;
    /* split into lines first, to know the height for DT_VCENTER/DT_BOTTOM */
    struct { int a, n; } ln[128];
    while (i < n && lines < 128) {
        int start = i, end = i, last_space = -1;
        while (end < n && s[end] != '\n' && s[end] != '\r') {
            if (!(f & DT_SINGLELINE) && (f & DT_WORDBREAK)) {
                if (s[end] == ' ')
                    last_space = end;
                if (end > start && line_w(dc, s + start, end - start + 1, f) > width) {
                    if (last_space > start) end = last_space;
                    break;
                }
            }
            end++;
        }
        if (f & DT_SINGLELINE) {
            end = start;
            while (end < n) end++;
        }
        ln[lines].a = start;
        ln[lines].n = end - start;
        if ((f & DT_SINGLELINE))
            for (int k = start; k < end; k++)
                if (s[k] == '\r' || s[k] == '\n') { ln[lines].n = k - start; break; }
        lines++;
        i = end;
        if (i < n && s[i] == ' ' && (f & DT_WORDBREAK)) i++;
        if (i < n && s[i] == '\r') i++;
        if (i < n && s[i] == '\n') i++;
        if (f & DT_SINGLELINE) break;
    }
    if (!lines) lines = 1, ln[0].a = 0, ln[0].n = 0;
    int total = lines * lh;
    if (f & DT_SINGLELINE) {
        if (f & DT_VCENTER) y = r->top + (r->bottom - r->top - lh) / 2;
        else if (f & DT_BOTTOM) y = r->bottom - lh;
    }
    for (int k = 0; k < lines; k++) {
        int w = line_w(dc, s + ln[k].a, ln[k].n, f);
        maxw = imax(maxw, w);
        int x = r->left;
        if (f & DT_CENTER) x = r->left + (width - w) / 2;
        else if (f & DT_RIGHT) x = r->right - w;
        out_line(dc, x, y, s + ln[k].a, ln[k].n, f, r);
        y += lh;
    }
    if (f & DT_CALCRECT) {
        r->right = r->left + maxw;
        r->bottom = r->top + total;
    }
    return total;
}

EXPORT int WINAPI DrawTextA(HDC dc, LPCSTR s, int n, RECT *r, UINT f)
{
    if (USER_WAITS() && s)
        gdi_text_ahead(dc, s, n < 0 ? (int)strlen(s) : n);
    return DrawTextExA(dc, (LPSTR)s, n, r, f, NULL);
}

EXPORT BOOL WINAPI GrayStringA(HDC dc, HBRUSH b, GRAYSTRINGPROC fn, LPARAM lp, int n, int x, int y, int w, int h)
{
    if (fn)
        return fn(dc, lp, n);
    COLORREF o = SetTextColor(dc, syscolor(COLOR_GRAYTEXT));
    TextOutA(dc, x, y, (LPCSTR)lp, n ? n : (int)strlen((LPCSTR)lp));
    SetTextColor(dc, o);
    return TRUE;
}

/* the next tab stop after cx (relative to org): one entry repeats, more
 * are positions; past them, or with none, every 8 average characters */
static int next_tab(HDC dc, int cx, int org, int nt, const INT *tabs)
{
    int d = cx - org;
    if (nt == 1 && tabs && tabs[0] > 0)
        return org + (d / tabs[0] + 1) * tabs[0];
    for (int i = 0; nt > 1 && tabs && i < nt; i++)
        if (tabs[i] > d)
            return org + tabs[i];
    int tw = tab_w(dc);
    return org + (d / tw + 1) * tw;
}

static LONG tabbed(HDC dc, int x, int y, LPCSTR s, int n, int nt, const INT *tabs, int org, int out)
{
    int cx = x, a = 0;
    for (int i = 0; i <= n; i++) {
        if (i < n && s[i] != '\t')
            continue;
        if (out && i > a)
            TextOutA(dc, cx, y, s + a, i - a);
        cx += ext(dc, s + a, i - a);
        if (i < n)
            cx = next_tab(dc, cx, org, nt, tabs);
        a = i + 1;
    }
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    return MAKELONG(cx - x, tm.tmHeight);
}

EXPORT LONG WINAPI TabbedTextOutA(HDC dc, int x, int y, LPCSTR s, int n, int nt, const INT *tabs, int org)
{
    return tabbed(dc, x, y, s, n, nt, tabs, org, 1);
}
EXPORT DWORD WINAPI GetTabbedTextExtentA(HDC dc, LPCSTR s, int n, int nt, const INT *t)
{
    return (DWORD)tabbed(dc, 0, 0, s, n, nt, t, 0, 0);
}

/* --------------------------------------------------------------- wsprintf */

EXPORT int WINAPI wvsprintfA(LPSTR out, LPCSTR f, va_list ap)
{
    char *o = out;
    const int max = 1024;
    for (; *f && o - out < max - 1; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        int left = 0, zero = 0, alt = 0, w = 0, prec = -1, longw = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        if (*f == '.') { prec = 0; f++; while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        if (*f == 'l' || *f == 'h') { longw = *f == 'l'; f++; }
        char tmp[40];
        const char *s = tmp;
        int n = 0;
        switch (*f) {
        case 'c': tmp[0] = (char)va_arg(ap, int); n = 1; break;
        case 'C': tmp[0] = (char)va_arg(ap, int); n = 1; break;
        case 's':
            if (longw) {
                const WCHAR *ws = va_arg(ap, const WCHAR *);
                if (!ws) ws = L"(null)";
                char *t = tmp;
                while (*ws && t - tmp < 39) *t++ = (char)*ws++;
                n = (int)(t - tmp);
                break;
            }
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            n = (int)strlen(s);
            if (prec >= 0 && n > prec) n = prec;
            break;
        case 'S': {
            const WCHAR *ws = va_arg(ap, const WCHAR *);
            if (!ws) ws = L"(null)";
            char *t = tmp;
            while (*ws && t - tmp < 39) *t++ = (char)*ws++;
            n = (int)(t - tmp);
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            unsigned v = va_arg(ap, unsigned);
            int neg = 0;
            unsigned base = (*f == 'x' || *f == 'X') ? 16 : 10;
            if ((*f == 'd' || *f == 'i') && (int)v < 0) { neg = 1; v = -v; }
            char d[16];
            int k = 0;
            do { unsigned g = v % base; d[k++] = (char)(g < 10 ? '0' + g : (*f == 'X' ? 'A' : 'a') + g - 10); v /= base; } while (v);
            while (prec > k) d[k++] = '0';
            if (alt && base == 16) { d[k++] = *f; d[k++] = '0'; }
            if (neg) d[k++] = '-';
            for (int j = 0; j < k; j++) tmp[j] = d[k - 1 - j];
            n = k;
            if (zero && !left && w > n) {
                int pad = w - n, sgn = neg ? 1 : 0;
                memmove(tmp + sgn + pad, tmp + sgn, (unsigned)(n - sgn));
                for (int j = 0; j < pad; j++) tmp[sgn + j] = '0';
                n = w;
            }
            break;
        }
        case 'p': {
            unsigned v = va_arg(ap, unsigned);
            for (int j = 0; j < 8; j++) { unsigned g = v >> (28 - 4 * j) & 15; tmp[j] = (char)(g < 10 ? '0' + g : 'A' + g - 10); }
            n = 8;
            break;
        }
        case '%': tmp[0] = '%'; n = 1; break;
        case 0: f--; continue;
        default: tmp[0] = *f; n = 1; break;
        }
        int pad = w > n ? w - n : 0;
        if (!left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
        for (int j = 0; j < n && o - out < max - 1; j++) *o++ = s[j];
        if (left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
    }
    *o = 0;
    return (int)(o - out);
}

EXPORT int WINAPIV wsprintfA(LPSTR out, LPCSTR f, ...)
{
    va_list ap;
    va_start(ap, f);
    int r = wvsprintfA(out, f, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------ characters */

/* the case and type tables of the ANSI code page, from our KERNEL32
 * (W98RW_NlsTables, nls.c); Latin-1 rules without it */
struct nls_tables { u8 upper[256], lower[256]; u16 ctype[256]; };
static const struct nls_tables *nls;
static const struct nls_tables *tables(void)
{
    static struct nls_tables own;
    if (nls)
        return nls;
    const struct nls_tables *(WINAPI *fn)(void) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_NlsTables");
    if (fn && (nls = fn()))
        return nls;
    for (int c = 0; c < 256; c++) {
        int up = (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7);
        int lo = (c >= 'a' && c <= 'z') || (c >= 0xDF && c != 0xF7);
        own.upper[c] = (u8)((c >= 'a' && c <= 'z') || (c >= 0xE0 && c != 0xF7 && c != 0xFF) ? c - 32 : c);
        own.lower[c] = (u8)(up && c != 0xDF ? c + 32 : c);
        own.ctype[c] = (u16)((up ? C1_UPPER | C1_ALPHA : 0) | (lo ? C1_LOWER | C1_ALPHA : 0) |
                             (c >= '0' && c <= '9' ? C1_DIGIT : 0));
    }
    return nls = &own;
}
static int is_up(u8 c) { return (tables()->ctype[c] & C1_UPPER) != 0; }
static int is_lo(u8 c) { return (tables()->ctype[c] & C1_LOWER) != 0; }
static u8 to_up(u8 c) { return tables()->upper[c]; }
static u8 to_lo(u8 c) { return tables()->lower[c]; }

EXPORT LPSTR WINAPI CharUpperA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_up((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_up((u8)*p);
    return s;
}
EXPORT LPSTR WINAPI CharLowerA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_lo((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_lo((u8)*p);
    return s;
}
EXPORT DWORD WINAPI CharUpperBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_up((u8)s[i]); return n; }
EXPORT DWORD WINAPI CharLowerBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_lo((u8)s[i]); return n; }
EXPORT LPSTR WINAPI CharNextA(LPCSTR s) { return (LPSTR)(*s ? s + 1 : s); }
EXPORT LPSTR WINAPI CharPrevA(LPCSTR start, LPCSTR s) { return (LPSTR)(s > start ? s - 1 : start); }
EXPORT LPSTR WINAPI CharNextExA(WORD cp, LPCSTR s, DWORD f) { return CharNextA(s); }
EXPORT BOOL WINAPI IsCharAlphaA(CHAR c) { return (tables()->ctype[(u8)c] & C1_ALPHA) != 0; }
EXPORT BOOL WINAPI IsCharAlphaNumericA(CHAR c) { return (tables()->ctype[(u8)c] & (C1_ALPHA | C1_DIGIT)) != 0; }
EXPORT BOOL WINAPI IsCharUpperA(CHAR c) { return is_up((u8)c); }
EXPORT BOOL WINAPI IsCharLowerA(CHAR c) { return is_lo((u8)c); }

/* ANSI <-> OEM code page, through Unicode (KERNEL32) */
static void cp_convert(UINT from, UINT to, LPCSTR s, LPSTR d, DWORD n)
{
    WCHAR w[256];
    while (n) {
        int k = n > 256 ? 256 : (int)n;
        MultiByteToWideChar(from, 0, s, k, w, k);
        WideCharToMultiByte(to, 0, w, k, d, k, NULL, NULL);
        s += k, d += k, n -= (DWORD)k;
    }
}
EXPORT BOOL WINAPI CharToOemBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_ACP, CP_OEMCP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI OemToCharBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_OEMCP, CP_ACP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI CharToOemA(LPCSTR s, LPSTR d) { return s && CharToOemBuffA(s, d, strlen(s) + 1); }
EXPORT BOOL WINAPI OemToCharA(LPCSTR s, LPSTR d) { return s && OemToCharBuffA(s, d, strlen(s) + 1); }

/* The sound of the event for t (the registry's sound scheme) through
 * WINMM, else the default sound; when neither plays, a beep on the PC
 * speaker (KERNEL32's W98RW_SpeakerTone), as the SDK describes it.
 * 0FFFFFFFFh asks for the speaker beep alone. */
EXPORT BOOL WINAPI MessageBeep(UINT t)
{
    if (t != 0xFFFFFFFFu) {
        const char *a = t == MB_ICONHAND ? "SystemHand" : t == MB_ICONQUESTION ? "SystemQuestion" :
                        t == MB_ICONEXCLAMATION ? "SystemExclamation" :
                        t == MB_ICONASTERISK ? "SystemAsterisk" : "SystemDefault";
        HMODULE w = LoadLibraryA("WINMM.DLL");
        BOOL (WINAPI *play)(LPCSTR, HMODULE, DWORD) = w ? (void *)GetProcAddress(w, "PlaySoundA") : NULL;
        if (play && play(a, NULL, 0x00010000 | 0x0001))     /* SND_ALIAS | SND_ASYNC */
            return TRUE;
    }
    BOOL (WINAPI *tone)(DWORD, DWORD) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SpeakerTone");
    if (tone)
        tone(880, 150);
    return TRUE;
}

/* ------------------------------------------------------------- clipboard
 * One clipboard for all processes (USER32's data is shared): up to 16
 * formats, the memory ones copied to the shared heap, the GDI ones
 * (bitmap, palette, metafiles) kept as handles, which GDI32 shares.
 * As the SDK describes: the window that empties the clipboard owns it;
 * SetClipboardData with no handle promises the format (WM_RENDERFORMAT
 * when it is asked for, WM_RENDERALLFORMATS when the owner goes,
 * WM_DESTROYCLIPBOARD when it is emptied again); CF_TEXT, CF_OEMTEXT and
 * CF_UNICODETEXT are made from each other on request; a clipboard viewer
 * chain gets WM_DRAWCLIPBOARD after a change. */

#define NCLIP 16
static struct { UINT fmt; HANDLE h; u8 promised; } clip[NCLIP];
static int clip_open;
static DWORD clip_tid;              /* the thread that has it open */
static HWND clip_opener, clip_owner, clip_viewer;
static u8 clip_changed;
static DWORD clip_seq;

static int gdi_format(UINT f)
{
    return f == CF_BITMAP || f == CF_PALETTE || f == CF_ENHMETAFILE || f == CF_METAFILEPICT ||
           f == CF_DSPBITMAP || f == CF_DSPENHMETAFILE || f == CF_DSPMETAFILEPICT;
}

static void clip_drop(int i)
{
    if (clip[i].h) {
        if (gdi_format(clip[i].fmt))
            clip[i].fmt == CF_ENHMETAFILE || clip[i].fmt == CF_DSPENHMETAFILE ? DeleteEnhMetaFile(clip[i].h)
                                                                              : DeleteObject(clip[i].h);
        else
            mem_free(clip[i].h);
    }
    clip[i].fmt = 0;
    clip[i].h = NULL;
    clip[i].promised = 0;
}

static int clip_find(UINT f)
{
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt == f)
            return i;
    return -1;
}

EXPORT BOOL WINAPI OpenClipboard(HWND h)
{
    if (clip_open && clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    clip_open = 1;
    clip_tid = GetCurrentThreadId();
    clip_opener = h;
    return TRUE;
}

EXPORT BOOL WINAPI CloseClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return FALSE;
    }
    clip_open = 0;
    clip_tid = 0;
    if (clip_changed) {
        clip_changed = 0;
        if (clip_viewer && IsWindow(clip_viewer))
            SendMessageA(clip_viewer, WM_DRAWCLIPBOARD, 0, 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI EmptyClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return FALSE;
    }
    if (clip_owner && IsWindow(clip_owner))
        SendMessageA(clip_owner, WM_DESTROYCLIPBOARD, 0, 0);
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt)
            clip_drop(i);
    clip_owner = clip_opener;
    clip_changed = 1;
    clip_seq++;
    return TRUE;
}

EXPORT HANDLE WINAPI SetClipboardData(UINT f, HANDLE h)
{
    if (!f || (!clip_open && !h)) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int k = clip_find(f);
    if (k < 0)
        k = clip_find(0);
    if (k < 0) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    HANDLE c = NULL;
    if (h && gdi_format(f) && f != CF_METAFILEPICT && f != CF_DSPMETAFILEPICT)
        c = h;                      /* the GDI object itself goes to the clipboard */
    else if (h) {                   /* memory: copied where every process reads it */
        SIZE_T n = GlobalSize(h);
        if (n == (SIZE_T)-1)
            n = 0;
        c = mem_alloc((unsigned)n);
        if (!c)
            return NULL;
        memcpy(c, GlobalLock(h), (unsigned)n);
        GlobalUnlock(h);
        GlobalFree(h);
    }
    if (clip[k].fmt == f)
        clip_drop(k);
    clip[k].fmt = f;
    clip[k].h = c;
    clip[k].promised = !h;
    clip_changed = 1;
    clip_seq++;
    return c ? c : h;
}

/* CF_TEXT, CF_OEMTEXT and CF_UNICODETEXT from one another */
static HANDLE clip_text(UINT want)
{
    static const UINT order[3] = { CF_UNICODETEXT, CF_TEXT, CF_OEMTEXT };
    for (int j = 0; j < 3; j++) {
        int i = order[j] == want ? -1 : clip_find(order[j]);
        if (i < 0 || !clip[i].h)
            continue;
        UINT from = order[j];
        WCHAR *w;
        int wn;
        if (from == CF_UNICODETEXT) {
            w = clip[i].h;
            wn = lstrlenW(w) + 1;
        } else {
            const char *s = clip[i].h;
            UINT cp = from == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            wn = MultiByteToWideChar(cp, 0, s, -1, NULL, 0);
            if (!(w = mem_alloc((unsigned)wn * 2)))
                return NULL;
            MultiByteToWideChar(cp, 0, s, -1, w, wn);
        }
        void *out;
        unsigned n;
        if (want == CF_UNICODETEXT) {
            n = (unsigned)wn * 2;
            if ((out = mem_alloc(n)))
                memcpy(out, w, n);
        } else {
            UINT cp = want == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            n = (unsigned)WideCharToMultiByte(cp, 0, w, wn, NULL, 0, NULL, NULL);
            if ((out = mem_alloc(n ? n : 1)))
                WideCharToMultiByte(cp, 0, w, wn, out, (int)n, NULL, NULL);
        }
        if (w != clip[i].h)
            mem_free(w);
        int k = clip_find(0);
        if (!out || k < 0) {
            mem_free(out);
            return NULL;
        }
        clip[k].fmt = want;         /* kept until the clipboard is emptied */
        clip[k].h = out;
        return out;
    }
    return NULL;
}

EXPORT HANDLE WINAPI GetClipboardData(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int i = clip_find(f);
    if (i >= 0 && clip[i].promised && clip_owner && IsWindow(clip_owner)) {
        clip_open = 0;              /* the owner opens it to put the data */
        SendMessageA(clip_owner, WM_RENDERFORMAT, f, 0);
        clip_open = 1;
        clip_tid = GetCurrentThreadId();
        i = clip_find(f);
    }
    if (i >= 0)
        return clip[i].h;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_text(f);
    return NULL;
}

EXPORT BOOL WINAPI IsClipboardFormatAvailable(UINT f)
{
    if (clip_find(f) >= 0)
        return TRUE;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_find(CF_TEXT) >= 0 || clip_find(CF_OEMTEXT) >= 0 || clip_find(CF_UNICODETEXT) >= 0;
    return FALSE;
}
EXPORT int WINAPI CountClipboardFormats(void) { int n = 0; for (int i = 0; i < NCLIP; i++) n += clip[i].fmt != 0; return n; }
EXPORT UINT WINAPI EnumClipboardFormats(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return 0;
    }
    int found = f == 0;
    for (int i = 0; i < NCLIP; i++) {
        if (!clip[i].fmt) continue;
        if (found) return clip[i].fmt;
        if (clip[i].fmt == f) found = 1;
    }
    SetLastError(ERROR_SUCCESS);
    return 0;
}
EXPORT int WINAPI GetPriorityClipboardFormat(UINT *list, int n)
{
    if (!CountClipboardFormats())
        return 0;
    for (int i = 0; i < n; i++)
        if (IsClipboardFormatAvailable(list[i]))
            return (int)list[i];
    return -1;
}
EXPORT HWND WINAPI GetClipboardOwner(void) { return clip_owner && IsWindow(clip_owner) ? clip_owner : NULL; }
EXPORT HWND WINAPI GetOpenClipboardWindow(void) { return clip_open ? clip_opener : NULL; }
EXPORT DWORD WINAPI GetClipboardSequenceNumber(void) { return clip_seq; }

EXPORT int WINAPI GetClipboardFormatNameA(UINT f, LPSTR out, int n)
{
    const char *s = f >= 0xC000 ? regmsg_name(f) : NULL;
    if (!s || !out || n <= 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    lstrcpynA(out, s, n);
    return lstrlenA(out);
}

/* the clipboard viewer chain: each viewer passes WM_DRAWCLIPBOARD and
 * WM_CHANGECBCHAIN on to the one SetClipboardViewer gave it */
EXPORT HWND WINAPI SetClipboardViewer(HWND h)
{
    HWND prev = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    clip_viewer = h;
    if (h)
        SendMessageA(h, WM_DRAWCLIPBOARD, 0, 0);
    return prev;
}
EXPORT HWND WINAPI GetClipboardViewer(void) { return clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL; }
EXPORT BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND v = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    if (v == remove)
        clip_viewer = next;
    else if (v)
        SendMessageA(v, WM_CHANGECBCHAIN, (WPARAM)remove, (LPARAM)next);
    return TRUE;
}

/* wnd.c: window w is destroyed: promised formats are rendered first, the
 * viewer chain loses it */
void clip_window_gone(HWND w)
{
    if (w == clip_owner) {
        int promised = 0;
        for (int i = 0; i < NCLIP; i++)
            promised |= clip[i].fmt && clip[i].promised;
        if (promised && !clip_open) {
            SendMessageA(w, WM_RENDERALLFORMATS, 0, 0);
            clip_open = 0;
        }
        for (int i = 0; i < NCLIP; i++)
            if (clip[i].fmt && clip[i].promised)
                clip_drop(i);
        clip_owner = NULL;
    }
    if (w == clip_viewer)
        clip_viewer = NULL;
    if (w == clip_opener && clip_open)
        clip_open = 0;
}
