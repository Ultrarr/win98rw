/* COMCTL32.DLL for win98rw: common controls, version 4.72 as shipped with
 * Windows 98.
 *
 * The control classes are registered once, as global classes, when the
 * DLL is attached (it is shared by all processes, see the Makefile), so
 * InitCommonControls(Ex) only has to exist: programs call it to make sure
 * the DLL is loaded. Each control is one file:
 *   status.c    msctls_statusbar32, CreateStatusWindow, DrawStatusText
 *   toolbar.c   ToolbarWindow32, CreateToolbarEx
 *   trackbar.c  msctls_trackbar32
 *   progress.c  msctls_progress32, msctls_updown32, msctls_hotkey32
 *   tab.c       SysTabControl32
 *   propsheet.c PropertySheet
 *   listview.c  SysListView32
 *   header.c    SysHeader32
 *   treeview.c  SysTreeView32
 *   tooltip.c   tooltips_class32
 *   imagelist.c image lists
 *   animate.c   SysAnimate32
 *   monthcal.c  SysMonthCal32
 *   datetime.c  SysDateTimePick32
 *   pager.c     SysPager
 * This one also has what several of them use (cc.h). mru.c and dpa.c are
 * the DLL's lists for programs: MRU, DPA and DSA.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

HINSTANCE cc_inst;

/* The window that gets a control's notifications: its parent, or for a
 * control made as a top-level window, the owner it was created with. */
HWND cc_parent(HWND h)
{
    HWND p = GetParent(h);
    return p ? p : GetWindow(h, GW_OWNER);
}

LRESULT cc_notify(HWND h, UINT code, NMHDR *nm)
{
    NMHDR local;
    if (!nm)
        nm = &local;
    nm->hwndFrom = h;
    nm->idFrom = (UINT_PTR)GetDlgCtrlID(h);
    nm->code = code;
    HWND p = cc_parent(h);
    return p ? SendMessageA(p, WM_NOTIFY, nm->idFrom, (LPARAM)nm) : 0;
}

/* Asks the parent whether it wants ANSI or Unicode notifications, as every
 * control does while it is being created. TRUE = Unicode. */
static BOOL wants_unicode(HWND h, HWND p)
{
    return p && SendMessageA(p, WM_NOTIFYFORMAT, (WPARAM)h, NF_QUERY) == NFR_UNICODE;
}

BOOL cc_notifyformat(HWND h) { return wants_unicode(h, cc_parent(h)); }

#ifndef WM_CHANGEUISTATE
#define WM_CHANGEUISTATE 0x127
#define WM_QUERYUISTATE 0x129
#define UIS_CLEAR 2
#define UISF_HIDEFOCUS 1
#endif

/* Nothing in Windows 98 hides the focus, so the answer does not matter; the
 * parents get the messages there all the same. */
BOOL cc_created(HWND h, HWND p)
{
    BOOL unicode = wants_unicode(h, p);
    if (p)
        SendMessageA(p, WM_QUERYUISTATE, 0, 0);
    return unicode;
}

void cc_key_used(HWND h)
{
    if (DATA(h))
        SendMessageA(cc_parent(h), WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS), 0);
}

HGDIOBJ cc_share(HGDIOBJ h)
{
    static HGDIOBJ (WINAPI *share)(HGDIOBJ);
    if (!share)
        share = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiShare");
    return share && h ? share(h) : h;
}

HFONT cc_font(void)
{
    static HFONT f;
    if (!f) {
        NONCLIENTMETRICSA nm;
        nm.cbSize = 340;              /* the structure as Windows 98 has it */
        if (SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, 340, &nm, 0))
            f = cc_share(CreateFontIndirectA(&nm.lfMessageFont));
        if (!f)
            f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (!f)
            f = (HFONT)GetStockObject(SYSTEM_FONT);
    }
    return f;
}

void cc_text(HDC dc, const char *s, RECT *r, UINT fmt, int disabled)
{
    int mode = SetBkMode(dc, TRANSPARENT);
    if (disabled) {
        COLORREF c = SetTextColor(dc, GetSysColor(COLOR_3DHILIGHT));
        RECT r2 = *r;
        OffsetRect(&r2, 1, 1);
        DrawTextA(dc, s, -1, &r2, fmt);
        SetTextColor(dc, GetSysColor(COLOR_3DSHADOW));
        DrawTextA(dc, s, -1, r, fmt);
        SetTextColor(dc, c);
    } else {
        DrawTextA(dc, s, -1, r, fmt);
    }
    SetBkMode(dc, mode);
}

void cc_fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

void cc_drawitem(HWND to, HWND h, UINT type, int i, UINT state, HDC dc, const RECT *r, ULONG_PTR data)
{
    DRAWITEMSTRUCT d = { type, (UINT)GetDlgCtrlID(h), (UINT)i, type ? ODA_DRAWENTIRE : 0, state, h, dc, *r, data };
    SendMessageA(to, WM_DRAWITEM, d.CtlID, (LPARAM)&d);
}

/* --------------------------------------------------------- measuring */

HDC cc_dc(HWND h, HFONT f, HGDIOBJ *old)
{
    HDC dc = GetDC(h);
    *old = SelectObject(dc, cc_use(f));
    return dc;
}

void cc_undc(HWND h, HDC dc, HGDIOBJ old)
{
    SelectObject(dc, old);
    ReleaseDC(h, dc);
}

int cc_text_width(HWND h, HFONT f, const char *s)
{
    if (!s || !*s)
        return 0;
    HGDIOBJ o;
    HDC dc = cc_dc(h, f, &o);
    SIZE z = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &z);
    cc_undc(h, dc, o);
    return z.cx;
}

int cc_font_height(HWND h, HFONT f, int *ave)
{
    HGDIOBJ o;
    HDC dc = cc_dc(h, f, &o);
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    cc_undc(h, dc, o);
    if (ave)
        *ave = tm.tmAveCharWidth;
    return tm.tmHeight;
}

/* ------------------------------------------------------------ memory */

char *cc_strdup(const char *s)
{
    if (!s || s == LPSTR_TEXTCALLBACKA)
        return NULL;
    char *d = mem_alloc(strlen(s) + 1);
    if (d)
        memcpy(d, s, strlen(s) + 1);
    return d;
}

char *cc_ansi(const WCHAR *s)
{
    int n = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
    char *a = mem_alloc((unsigned)imax(n, 1));      /* zeroed: "" if that failed */
    if (a)
        WideCharToMultiByte(CP_ACP, 0, s, -1, a, n, NULL, NULL);
    return a;
}

void *cc_grow(void *p, int *cap, int used, int need, unsigned size)
{
    if (need <= *cap)
        return p;
    int n = imax(*cap, 8);
    while (n < need)
        n = n > 0x100000 ? need : n * 2;
    void *now = mem_alloc((unsigned)n * size);
    if (!now)
        return NULL;
    if (used)
        memcpy(now, p, (unsigned)used * size);
    mem_free(p);
    *cap = n;
    return now;
}

/* ------------------------------------------------- tooltips, the mouse */

void cc_tool(TOOLINFOA *ti, HWND h, UINT flags, const char *text)
{
    memset(ti, 0, sizeof *ti);
    ti->cbSize = sizeof *ti;
    ti->uFlags = TTF_IDISHWND | flags;
    ti->hwnd = h;
    ti->uId = (UINT_PTR)h;
    ti->lpszText = (LPSTR)text;
}

HWND cc_make_tip(HWND h, DWORD ex, DWORD style, UINT flags, const char *text)
{
    HWND w = CreateWindowExA(ex, TOOLTIPS_CLASSA, NULL, style, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                             h, NULL, cc_inst, NULL);
    if (w && text) {
        TOOLINFOA ti;
        cc_tool(&ti, h, flags, text);
        SendMessageA(w, TTM_ADDTOOLA, 0, (LPARAM)&ti);
    }
    return w;
}

int cc_drags(HWND h, int right, int x, int y)
{
    int dx = GetSystemMetrics(SM_CXDRAG), dy = GetSystemMetrics(SM_CYDRAG), vk = right ? VK_RBUTTON : VK_LBUTTON;
    SetCapture(h);
    for (;;) {
        MSG m;
        if (!PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            /* an up that went elsewhere must not stop the program */
            if (MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT) == WAIT_TIMEOUT && GetAsyncKeyState(vk) >= 0)
                break;
            continue;
        }
        if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (m.hwnd == h && (m.message == WM_LBUTTONUP || m.message == WM_RBUTTONUP || m.message == WM_LBUTTONDOWN || m.message == WM_RBUTTONDOWN))
            break;
        if (m.hwnd == h && m.message == WM_MOUSEMOVE) {
            if (iabs(GET_X_LPARAM_(m.lParam) - x) > dx || iabs(GET_Y_LPARAM_(m.lParam) - y) > dy) {
                ReleaseCapture();
                return 1;
            }
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
        if (!IsWindow(h) || GetCapture() != h)
            return 0;
    }
    ReleaseCapture();
    return 0;
}

int cc_scroll(WPARAM wp, int pos, int line, int page, int thumb, int end)
{
    switch (LOWORD(wp)) {
    case SB_LINEUP: return pos - line;
    case SB_LINEDOWN: return pos + line;
    case SB_PAGEUP: return pos - page;
    case SB_PAGEDOWN: return pos + page;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: return thumb;
    case SB_TOP: return 0;
    case SB_BOTTOM: return end;
    }
    return pos;
}

/* ----------------------------------------------------------- classes */

static const struct {
    const char *name;
    WNDPROC proc;
    UINT style;
    int brush;
} classes[] = {
    { STATUSCLASSNAMEA, status_proc, CS_DBLCLKS | CS_VREDRAW | CS_HREDRAW, COLOR_3DFACE + 1 },
    { TOOLBARCLASSNAMEA, toolbar_proc, CS_DBLCLKS, COLOR_3DFACE + 1 },
    { TRACKBAR_CLASSA, trackbar_proc, 0, COLOR_3DFACE + 1 },
    { PROGRESS_CLASSA, progress_proc, CS_VREDRAW | CS_HREDRAW, COLOR_3DFACE + 1 },
    { UPDOWN_CLASSA, updown_proc, CS_VREDRAW | CS_HREDRAW, COLOR_3DFACE + 1 },
    { HOTKEY_CLASSA, hotkey_proc, 0, COLOR_WINDOW + 1 },
    { WC_TABCONTROLA, tab_proc, CS_DBLCLKS | CS_VREDRAW | CS_HREDRAW, COLOR_3DFACE + 1 },
    { TOOLTIPS_CLASSA, tooltip_proc, CS_SAVEBITS, COLOR_INFOBK + 1 },
    { WC_LISTVIEWA, listview_proc, CS_DBLCLKS, COLOR_WINDOW + 1 },
    { WC_HEADERA, header_proc, CS_DBLCLKS, COLOR_3DFACE + 1 },
    { WC_TREEVIEWA, treeview_proc, CS_DBLCLKS, 0 },
    { ANIMATE_CLASSA, animate_proc, CS_DBLCLKS, COLOR_3DFACE + 1 },
    { MONTHCAL_CLASSA, monthcal_proc, CS_DBLCLKS, COLOR_WINDOW + 1 },
    { DATETIMEPICK_CLASSA, datetime_proc, CS_DBLCLKS, COLOR_WINDOW + 1 },
    { WC_PAGESCROLLERA, pager_proc, CS_DBLCLKS, 0 },
};

static void register_classes(void)
{
    for (unsigned i = 0; i < sizeof classes / sizeof classes[0]; i++) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.style = classes[i].style | CS_GLOBALCLASS;
        wc.lpfnWndProc = classes[i].proc;
        wc.cbWndExtra = 8;
        wc.hInstance = cc_inst;
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(INT_PTR)classes[i].brush;
        wc.lpszClassName = classes[i].name;
        RegisterClassA(&wc);
    }
}

static void unregister_classes(void)
{
    for (unsigned i = 0; i < sizeof classes / sizeof classes[0]; i++)
        UnregisterClassA(classes[i].name, cc_inst);
}

EXPORT void WINAPI InitCommonControls(void) { }
EXPORT BOOL WINAPI InitCommonControlsEx(const INITCOMMONCONTROLSEX *i) { return i && i->dwSize >= 8; }

/* DLLVERSIONINFO from shlwapi.h, which this DLL does not otherwise need */
struct dllver { DWORD cbSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformID; };

EXPORT HRESULT WINAPI DllGetVersion(struct dllver *v)
{
    if (!v || v->cbSize < sizeof *v)
        return E_INVALIDARG;
    v->dwMajorVersion = 4;
    v->dwMinorVersion = 72;
    v->dwBuildNumber = 3110;
    v->dwPlatformID = 1 /* DLLVER_PLATFORM_WINDOWS */;
    return S_OK;
}

/* ---------------------------------------------------- small helpers */

EXPORT BOOL WINAPI _TrackMouseEvent(LPTRACKMOUSEEVENT t) { return TrackMouseEvent(t); }

EXPORT void WINAPI GetEffectiveClientRect(HWND h, LPRECT r, const INT *info)
{
    GetClientRect(h, r);
    /* info: pairs (menu id, control id) ending with 0; each visible
     * control's rectangle is taken away from the bottom or top */
    for (info += 2; info[0]; info += 2) {
        HWND c = GetDlgItem(h, info[1]);
        if (!c || !IsWindowVisible(c))
            continue;
        RECT cr;
        GetWindowRect(c, &cr);
        MapWindowPoints(NULL, h, (POINT *)&cr, 2);
        if (cr.top <= r->top + 2)
            r->top = imax(r->top, cr.bottom);
        else
            r->bottom = imin(r->bottom, cr.top);
    }
}

EXPORT void WINAPI MenuHelp(UINT m, WPARAM wp, LPARAM lp, HMENU main, HINSTANCE inst, HWND status, UINT *ids)
{
    if (!status || m != WM_MENUSELECT)
        return;
    if (HIWORD(wp) == 0xFFFF && !lp) {
        SendMessageA(status, SB_SIMPLE, FALSE, 0);
        return;
    }
    char t[256] = "";
    UINT id = LOWORD(wp);
    if (!(HIWORD(wp) & MF_POPUP) && ids)
        LoadStringA(inst, id + ids[0], t, sizeof t);
    SendMessageA(status, SB_SIMPLE, TRUE, 0);
    SendMessageA(status, SB_SETTEXTA, 255, (LPARAM)t);
}

EXPORT BOOL WINAPI ShowHideMenuCtl(HWND h, UINT_PTR id, LPINT info)
{
    if (!info)
        return FALSE;
    for (info += 2; info[0]; info += 2)
        if ((UINT_PTR)info[0] == id) {
            HWND c = GetDlgItem(h, info[1]);
            BOOL show = c && !IsWindowVisible(c);
            if (c)
                ShowWindow(c, show ? SW_SHOW : SW_HIDE);
            CheckMenuItem(GetMenu(h), (UINT)id, show ? MF_CHECKED : MF_UNCHECKED);
            return TRUE;
        }
    return FALSE;
}

EXPORT HBITMAP WINAPI CreateMappedBitmap(HINSTANCE inst, INT_PTR id, UINT flags, LPCOLORMAP map, int n)
{
    /* the standard grays map to the user's 3D colours, as documented */
    HBITMAP b = LoadBitmapA(inst, (LPCSTR)id);
    if (!b)
        return NULL;
    COLORMAP def[4] = {
        { RGB(0, 0, 0), 0 }, { RGB(128, 128, 128), 0 }, { RGB(192, 192, 192), 0 }, { RGB(255, 255, 255), 0 },
    };
    def[0].to = GetSysColor(COLOR_BTNTEXT);
    def[1].to = GetSysColor(COLOR_BTNSHADOW);
    def[2].to = GetSysColor(COLOR_BTNFACE);
    def[3].to = GetSysColor(COLOR_BTNHIGHLIGHT);
    if (!map) {
        map = def;
        n = 4;
    }
    BITMAP bm;
    GetObjectA(b, sizeof bm, &bm);
    HDC d = CreateCompatibleDC(NULL);
    HGDIOBJ o = SelectObject(d, b);
    for (int y = 0; y < bm.bmHeight; y++)
        for (int x = 0; x < bm.bmWidth; x++) {
            COLORREF c = GetPixel(d, x, y);
            for (int k = 0; k < n; k++)
                if (c == map[k].from) {
                    SetPixel(d, x, y, map[k].to);
                    break;
                }
        }
    SelectObject(d, o);
    DeleteDC(d);
    return b;
}

EXPORT HWND WINAPI CreateUpDownControl(DWORD style, int x, int y, int cx, int cy, HWND parent, int id,
                                       HINSTANCE inst, HWND buddy, int up, int low, int pos)
{
    HWND h = CreateWindowExA(0, UPDOWN_CLASSA, NULL, style, x, y, cx, cy, parent, (HMENU)(INT_PTR)id, inst, NULL);
    if (h) {
        SendMessageA(h, UDM_SETRANGE, 0, MAKELONG(up, low));
        if (buddy)
            SendMessageA(h, UDM_SETBUDDY, (WPARAM)buddy, 0);
        SendMessageA(h, UDM_SETPOS, 0, MAKELONG(pos, 0));
    }
    return h;
}

/* drag lists: a list box that the user rearranges; not offered */
EXPORT BOOL WINAPI MakeDragList(HWND h) { return FALSE; }
EXPORT void WINAPI DrawInsert(HWND p, HWND l, int i) { }
EXPORT int WINAPI LBItemFromPt(HWND l, POINT p, BOOL scroll)
{
    ScreenToClient(l, &p);
    LRESULT r = SendMessageA(l, LB_ITEMFROMPOINT, 0, MAKELPARAM(p.x, p.y));
    return HIWORD(r) ? -1 : LOWORD(r);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        cc_inst = h;
        register_classes();
    } else if (why == DLL_PROCESS_DETACH) {
        unregister_classes();
    }
    return TRUE;
}
