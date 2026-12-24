/* USER32.DLL for win98rw: Windows 98 calls that programs of the time
 * import and we did not have (tools/apigap.py lists what is still
 * missing): wsprintfW and MessageBoxW (Windows 98 has these Unicode calls
 * for real), the unsuffixed names of old import libraries, keyboard
 * layout and window information calls, window arrangement, SendInput,
 * directory lists in list and combo boxes. Written from the Win32 SDK
 * reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------------------- wsprintfW
 * The format of wsprintfA (draw.c) on wide strings: %s is a wide string
 * here and %S / %hs a narrow one; at most 1024 characters, as Windows. */
static int put_num(WCHAR *t, unsigned v, int base, int upper, int prec)
{
    char d[16];
    int k = 0;
    do {
        unsigned g = v % (unsigned)base;
        d[k++] = (char)(g < 10 ? '0' + g : (upper ? 'A' : 'a') + g - 10);
        v /= (unsigned)base;
    } while (v);
    while (prec > k && k < 15)
        d[k++] = '0';
    for (int j = 0; j < k; j++)
        t[j] = (WCHAR)d[k - 1 - j];
    return k;
}

EXPORT_TURN int WINAPI wvsprintfW(LPWSTR out, LPCWSTR f, va_list ap)
{
    USER_TURN;
    WCHAR *o = out;
    const int max = 1024;
    for (; *f && o - out < max - 1; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        int left = 0, zero = 0, alt = 0, w = 0, prec = -1, narrow = 0, wide = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        if (*f == '.') { prec = 0; f++; while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        if (*f == 'h') { narrow = 1; f++; }
        else if (*f == 'l') { wide = 1; f++; }
        WCHAR tmp[40];
        const WCHAR *s = tmp;
        const char *ns = NULL;
        int n = 0;
        switch (*f) {
        case 'c': case 'C':
            tmp[0] = (WCHAR)va_arg(ap, int);
            if ((*f == 'C' && !wide) || narrow) {
                char c = (char)tmp[0];
                MultiByteToWideChar(CP_ACP, 0, &c, 1, tmp, 1);
            }
            n = 1;
            break;
        case 's': case 'S':
            if ((*f == 'S' && !wide) || narrow) {
                ns = va_arg(ap, const char *);
                if (!ns) ns = "(null)";
                n = (int)strlen(ns);
            } else {
                s = va_arg(ap, const WCHAR *);
                if (!s) s = L"(null)";
                n = lstrlenW(s);
            }
            if (prec >= 0 && n > prec) n = prec;
            break;
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            unsigned v = va_arg(ap, unsigned);
            int neg = (*f == 'd' || *f == 'i') && (int)v < 0;
            int base = (*f == 'x' || *f == 'X') ? 16 : 10;
            int pre = 0;
            if (neg) { tmp[pre++] = '-'; v = -v; }
            else if (alt && base == 16) { tmp[pre++] = '0'; tmp[pre++] = *f; }
            n = pre + put_num(tmp + pre, v, base, *f == 'X', prec);
            if (zero && !left && w > n) {
                int pad = w - n;
                memmove(tmp + pre + pad, tmp + pre, (unsigned)(n - pre) * 2);
                for (int j = 0; j < pad; j++) tmp[pre + j] = '0';
                n = w;
            }
            break;
        }
        case 'p':
            n = put_num(tmp, va_arg(ap, unsigned), 16, 1, 8);
            break;
        case '%': tmp[0] = '%'; n = 1; break;
        case 0: f--; continue;
        default: tmp[0] = *f; n = 1; break;
        }
        int pad = w > n ? w - n : 0;
        if (!left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
        if (ns) {
            int k = MultiByteToWideChar(CP_ACP, 0, ns, n, o, (int)(max - 1 - (o - out)));
            o += k;
        } else
            for (int j = 0; j < n && o - out < max - 1; j++) *o++ = s[j];
        if (left) while (pad-- > 0 && o - out < max - 1) *o++ = ' ';
    }
    *o = 0;
    return (int)(o - out);
}

EXPORT_TURN int WINAPIV wsprintfW(LPWSTR out, LPCWSTR f, ...)
{
    USER_TURN;
    va_list ap;
    va_start(ap, f);
    int r = wvsprintfW(out, f, ap);
    va_end(ap);
    return r;
}

/* ---------------------------------------------------------- MessageBoxW */

static char *narrow(LPCWSTR w)
{
    if (!w)
        return NULL;
    int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = mem_alloc((unsigned)(n > 0 ? n : 1));
    if (s && n > 0)
        WideCharToMultiByte(CP_ACP, 0, w, -1, s, n, NULL, NULL);
    return s;
}

EXPORT int WINAPI MessageBoxExW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type, WORD lang)
{
    char *t = narrow(text), *c = narrow(caption);
    int r = MessageBoxExA(owner, t, c, type, lang);
    mem_free(t);
    mem_free(c);
    return r;
}

EXPORT int WINAPI MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type)
{
    return MessageBoxExW(owner, text, caption, type, 0);
}

/* ------------------------------------------- names of old import libraries */
#undef IsDialogMessage
#undef TranslateAccelerator
#undef CallMsgFilter
EXPORT BOOL WINAPI IsDialogMessage(HWND d, LPMSG m) { return IsDialogMessageA(d, m); }
EXPORT int WINAPI TranslateAccelerator(HWND h, HACCEL a, LPMSG m) { return TranslateAcceleratorA(h, a, m); }
EXPORT BOOL WINAPI CallMsgFilter(LPMSG m, int code) { return CallMsgFilterA(m, code); }

/* Win32 queues grow as needed: the size a program asks for is enough */
EXPORT BOOL WINAPI SetMessageQueue(int n) { return n > 0; }

EXPORT VOID WINAPI SetLastErrorEx(DWORD e, DWORD type) { (void)type; SetLastError(e); }

/* the last value set for the thread's messages (GetMessageExtraInfo) */
static LPARAM extra_info;
EXPORT LPARAM WINAPI SetMessageExtraInfo(LPARAM v)
{
    LPARAM old = extra_info;
    extra_info = v;
    return old;
}
LPARAM msg_extra_info(void) { return extra_info; }

EXPORT DWORD WINAPI InSendMessageEx(LPVOID r)
{
    (void)r;
    return InSendMessage() ? ISMEX_SEND : ISMEX_NOSEND;
}

EXPORT LPSTR WINAPI CharPrevExA(WORD cp, LPCSTR start, LPCSTR cur, DWORD flags)
{
    (void)cp; (void)flags;
    return CharPrevA(start, cur);   /* our code pages are single-byte */
}

/* ---------------------------------------------------- keyboard layout
 * One layout at a time (kbd.c): the HKL argument names it. */
EXPORT UINT WINAPI MapVirtualKeyExA(UINT c, UINT t, HKL l) { (void)l; return MapVirtualKeyA(c, t); }
EXPORT SHORT WINAPI VkKeyScanExA(CHAR c, HKL l) { (void)l; return VkKeyScanA(c); }
EXPORT int WINAPI ToAsciiEx(UINT vk, UINT sc, const BYTE *ks, LPWORD out, UINT f, HKL l)
{
    (void)l;
    return ToAscii(vk, sc, ks, out, f);
}
EXPORT UINT WINAPI GetKBCodePage(void) { return GetOEMCP(); }

/* the scan code and shift state of an OEM character (-1: not on the keyboard) */
EXPORT DWORD WINAPI OemKeyScan(WORD oem)
{
    char o = (char)oem, a;
    OemToCharBuffA(&o, &a, 1);
    SHORT v = VkKeyScanA(a);
    if (v == -1)
        return 0xFFFFFFFF;
    UINT sc = MapVirtualKeyA(v & 0xFF, 0);
    if (!sc)
        return 0xFFFFFFFF;
    return sc | (DWORD)(v & 0xFF00) << 8;
}

/* ------------------------------------------------- input from programs */

EXPORT UINT WINAPI SendInput(UINT n, LPINPUT in, int size)
{
    if (!in || size != (int)sizeof(INPUT)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (UINT i = 0; i < n; i++) {
        if (in[i].type == INPUT_KEYBOARD) {
            const KEYBDINPUT *k = &in[i].ki;
            BYTE vk = (BYTE)k->wVk, sc = (BYTE)k->wScan;
            if (!vk && sc)
                vk = (BYTE)MapVirtualKeyA(sc, 1);
            else if (!sc)
                sc = (BYTE)MapVirtualKeyA(vk, 0);
            keybd_event(vk, sc, k->dwFlags, k->dwExtraInfo);
        } else if (in[i].type == INPUT_MOUSE) {
            const MOUSEINPUT *m = &in[i].mi;
            mouse_event(m->dwFlags, (DWORD)m->dx, (DWORD)m->dy, m->mouseData, m->dwExtraInfo);
        }
        /* INPUT_HARDWARE: nothing to give it to */
    }
    return n;
}

/* ----------------------------------------------------- about windows */

/* a visible child, disabled or transparent ones too; a group box only when
 * there is nothing else, then the lowest */
EXPORT HWND WINAPI RealChildWindowFromPoint(HWND h, POINT p)
{
    struct wnd *w = W(h), *group = NULL;
    if (!w)
        return NULL;
    p.x += w->cr.left;
    p.y += w->cr.top;
    if (!PtInRect(&w->wr, p))
        return NULL;
    for (struct wnd *c = w->child; c; c = c->next) {
        if (!ISVIS(c) || !PtInRect(&c->wr, p))
            continue;
        if (!is_groupbox(c))
            return c->h;
        group = c;
    }
    return group ? group->h : h;
}
EXPORT UINT WINAPI RealGetWindowClassA(HWND h, LPSTR out, UINT n) { return (UINT)GetClassNameA(h, out, (int)n); }
#undef RealGetWindowClass
EXPORT UINT WINAPI RealGetWindowClass(HWND h, LPSTR out, UINT n) { return RealGetWindowClassA(h, out, n); }

EXPORT UINT WINAPI GetWindowModuleFileNameA(HWND h, LPSTR out, UINT n)
{
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    /* only the caller's own modules can be named (as Windows 98) */
    if (w->pid != GetCurrentProcessId())
        return 0;
    return GetModuleFileNameA(w->inst, out, n);
}

EXPORT BOOL WINAPI AnyPopup(void)
{
    for (struct wnd *w = desktop->child; w; w = w->next)
        if (ISVIS(w) && (w->owner || (w->style & WS_POPUP)))
            return TRUE;
    return FALSE;
}

EXPORT BOOL WINAPI GetWindowInfo(HWND h, PWINDOWINFO wi)
{
    struct wnd *w = W(h);
    if (!w || !wi) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    wi->rcWindow = w->wr;
    wi->rcClient = w->cr;
    wi->dwStyle = w->style;
    wi->dwExStyle = w->exstyle;
    wi->dwWindowStatus = GetActiveWindow() == h ? WS_ACTIVECAPTION : 0;
    int thick = (w->style & WS_THICKFRAME) != 0, dlg = (w->style & WS_DLGFRAME) || (w->exstyle & WS_EX_DLGMODALFRAME);
    wi->cxWindowBorders = (UINT)((w->cr.left - w->wr.left));
    wi->cyWindowBorders = (UINT)((w->wr.bottom - w->cr.bottom));
    (void)thick; (void)dlg;
    wi->atomWindowType = w->cls ? w->cls->atom : 0;
    wi->wCreatorVersion = 0x0400;
    return TRUE;
}

EXPORT BOOL WINAPI GetTitleBarInfo(HWND h, PTITLEBARINFO ti)
{
    struct wnd *w = W(h);
    if (!w || !ti || ti->cbSize != sizeof *ti) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    memset(ti->rgstate, 0, sizeof ti->rgstate);
    ti->rcTitleBar = w->wr;
    if ((w->style & WS_CAPTION) != WS_CAPTION) {
        ti->rcTitleBar.bottom = ti->rcTitleBar.top;
        ti->rgstate[0] = STATE_SYSTEM_INVISIBLE;
        for (int i = 2; i < 6; i++)
            ti->rgstate[i] = STATE_SYSTEM_INVISIBLE;
        return TRUE;
    }
    int bx = (int)GetSystemMetrics(w->style & WS_THICKFRAME ? SM_CXFRAME : SM_CXDLGFRAME);
    int by = (int)GetSystemMetrics(w->style & WS_THICKFRAME ? SM_CYFRAME : SM_CYDLGFRAME);
    int cap = (int)GetSystemMetrics(w->exstyle & WS_EX_TOOLWINDOW ? SM_CYSMCAPTION : SM_CYCAPTION) - 1;
    ti->rcTitleBar.left += bx;
    ti->rcTitleBar.right -= bx;
    ti->rcTitleBar.top += by;
    ti->rcTitleBar.bottom = ti->rcTitleBar.top + cap;
    ti->rgstate[0] = GetActiveWindow() == h ? STATE_SYSTEM_FOCUSABLE : 0;
    ti->rgstate[2] = w->style & WS_MINIMIZEBOX ? 0 : STATE_SYSTEM_INVISIBLE;   /* minimize */
    ti->rgstate[3] = w->style & WS_MAXIMIZEBOX ? 0 : STATE_SYSTEM_INVISIBLE;   /* maximize */
    ti->rgstate[4] = STATE_SYSTEM_INVISIBLE;                                   /* help */
    ti->rgstate[5] = w->style & WS_SYSMENU ? 0 : STATE_SYSTEM_INVISIBLE;       /* close */
    return TRUE;
}

EXPORT BOOL WINAPI GetGUIThreadInfo(DWORD tid, LPGUITHREADINFO gi)
{
    if (!gi || gi->cbSize != sizeof *gi) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HWND fg = GetForegroundWindow();
    if (tid && fg && GetWindowThreadProcessId(fg, NULL) != tid && tid != GetCurrentThreadId()) {
        memset(&gi->flags, 0, sizeof *gi - sizeof gi->cbSize);
        return TRUE;
    }
    gi->flags = 0;
    gi->hwndActive = tid == GetCurrentThreadId() ? GetActiveWindow() : fg;
    gi->hwndFocus = GetFocus();
    gi->hwndCapture = GetCapture();
    gi->hwndMenuOwner = menu_owner(tid ? tid : GetCurrentThreadId(), &gi->flags);
    gi->hwndMoveSize = NULL;
    POINT cp;
    gi->hwndCaret = NULL;
    memset(&gi->rcCaret, 0, sizeof gi->rcCaret);
    if (GetCaretPos(&cp) && gi->hwndFocus) {
        gi->hwndCaret = gi->hwndFocus;
        gi->flags |= GUI_CARETBLINKING;
        gi->rcCaret.left = gi->rcCaret.right = cp.x;
        gi->rcCaret.top = gi->rcCaret.bottom = cp.y;
    }
    return TRUE;
}

/* the items that a column of a list box has room for */
EXPORT DWORD WINAPI GetListBoxInfo(HWND h)
{
    struct wnd *w = W(h);
    if (!w || !w->cls || w->cls->wc.lpfnWndProc != listbox_proc) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return 0;
    }
    return (DWORD)list_rows(w);
}

/* Windows 98 asks the taskbar for this; the caller's own Alt+Tab list is
 * not shown by ours, so there is none to describe: FALSE and no error
 * set, as there. Its name has no A on Windows 98; the header adds one. */
EXPORT BOOL WINAPI GetAltTabInfoA(HWND h, int i, PALTTABINFO a, LPSTR t, UINT n)
{
    (void)h; (void)i; (void)a; (void)t; (void)n;
    return FALSE;
}
#undef GetAltTabInfo
EXPORT BOOL WINAPI GetAltTabInfo(HWND h, int i, PALTTABINFO a, LPSTR t, UINT n) { return GetAltTabInfoA(h, i, a, t, n); }

EXPORT BOOL WINAPI FlashWindowEx(PFLASHWINFO f)
{
    if (!f || f->cbSize != sizeof *f) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return FlashWindow(f->hwnd, f->dwFlags != FLASHW_STOP);    /* once */
}

EXPORT VOID WINAPI SwitchToThisWindow(HWND h, BOOL alt)
{
    (void)alt;
    if (IsIconic(h))
        ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

/* no animation: the window simply appears where it goes (Windows 98
 * also skips it when the user has turned window animation off) */
EXPORT BOOL WINAPI DrawAnimatedRects(HWND h, int id, const RECT *from, const RECT *to)
{
    (void)h; (void)id; (void)from; (void)to;
    return TRUE;
}

EXPORT_TURN BOOL WINAPI PaintDesktop(HDC dc)
{
    USER_TURN;
    RECT r;
    if (GetClipBox(dc, &r) == ERROR)
        return FALSE;
    FillRect(dc, &r, GetSysColorBrush(COLOR_DESKTOP));
    return TRUE;
}

/* the mouse moves more than SM_CXDRAG/SM_CYDRAG from p with the left
 * button down: TRUE; the button goes up or Esc: FALSE */
EXPORT BOOL WINAPI DragDetect(HWND h, POINT p)
{
    /* p is in h's client area, whatever the documentation says (SE): the
     * place in the messages is compared with it as it is */
    int dx = GetSystemMetrics(SM_CXDRAG), dy = GetSystemMetrics(SM_CYDRAG);
    MSG m;
    if (GetKeyState(VK_LBUTTON) >= 0 && GetKeyState(VK_RBUTTON) >= 0 && GetKeyState(VK_MBUTTON) >= 0)
        return FALSE;                   /* nothing is held: no release would end the wait */
    SetCapture(h);
    for (;;) {
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (m.message == WM_LBUTTONUP)
            break;
        if (m.message == WM_MOUSEMOVE) {
            if (iabs((short)LOWORD(m.lParam) - p.x) >= dx || iabs((short)HIWORD(m.lParam) - p.y) >= dy) {
                ReleaseCapture();
                return TRUE;
            }
        } else if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE)
            break;
        else
            DispatchMessageA(&m);
    }
    ReleaseCapture();
    return FALSE;
}

/* --------------------------------------------- arranging windows
 * Tile and cascade the visible, not minimized children of parent (the
 * top-level windows when it is NULL) in rect (its client area by
 * default), as the MDI Window menu does. */
static int arrange_list(HWND parent, UINT how, UINT n, const HWND *kids, HWND *out, int max)
{
    int k = 0;
    struct wnd *p = parent ? W(parent) : desktop, *w = p && !kids ? p->child : NULL;
    for (UINT i = 0; p && k < max; i++) {
        if (kids) {
            if (i >= n)
                break;
            if (!(w = W(kids[i])) || w->parent != p)
                continue;
        } else if (i && !(w = w->next))
            break;
        if (!w)
            break;
        /* only those with a caption */
        if (ISVIS(w) && !w->iconic && (w->style & WS_CAPTION) == WS_CAPTION && !((how & MDITILE_SKIPDISABLED) && (w->style & WS_DISABLED)) &&
            (kids || (!w->owner && !(w->exstyle & WS_EX_TOPMOST))) && w->tid)
            out[k++] = w->h;
    }
    return k;
}

static void arrange_area(HWND parent, const RECT *r, RECT *a)
{
    if (r)
        *a = *r;
    else if (parent)
        GetClientRect(parent, a);
    else
        SystemParametersInfoA(SPI_GETWORKAREA, 0, a, 0);
}

/* from one title bar to the next */
int arrange_step(void) { return GetSystemMetrics(SM_CYSIZE) + GetSystemMetrics(SM_CYFRAME); }

#define ARRANGED (SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOCOPYBITS)

/* The k-th place for a minimized window in area: from the corner ARW_*
 * names, along the row or up the column, then the next one */
void icon_slot(const RECT *area, int k, POINT *p)
{
    int width, hgap, vgap, how;
    icon_metrics(&width, &hgap, &vgap, &how);
    int w = GetSystemMetrics(SM_CXMINIMIZED), h = GetSystemMetrics(SM_CYMINIMIZED);
    int cols = (area->right - area->left) / (w + hgap), rows = (area->bottom - area->top) / (h + vgap);
    int col, row;
    if (how & ARW_UP) {                 /* ARW_DOWN: the same bit */
        rows = imax(rows, 1);
        col = k / rows, row = k % rows;
    } else {
        cols = imax(cols, 1);
        col = k % cols, row = k / cols;
    }
    p->x = how & ARW_STARTRIGHT ? area->right - (col + 1) * (w + hgap) : area->left + hgap + col * (w + hgap);
    p->y = how & ARW_STARTTOP ? area->top + vgap + row * (h + vgap) : area->bottom - (row + 1) * (h + vgap);
}

/* The minimized children back in line, in the order they lie in: the rows
 * from the bottom up, each from the left; how many there are */
static UINT arrange_icons(struct wnd *p, HDWP *d)
{
    struct wnd *in[64];
    int n = 0;
    RECT a;
    if (p == desktop)
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0);
    else
        GetClientRect(p->h, &a);
    for (struct wnd *w = p->child; w && n < 64; w = w->next)
        if (w->iconic && ISVIS(w) && !PARKED(w)) {
            int i = n++;
            for (; i > 0 && (w->wr.top > in[i - 1]->wr.top || (w->wr.top == in[i - 1]->wr.top && w->wr.left < in[i - 1]->wr.left)); i--)
                in[i] = in[i - 1];
            in[i] = w;
        }
    for (int i = 0; i < n; i++) {
        POINT at;
        icon_slot(&a, i, &at);
        *d = DeferWindowPos(*d, in[i]->h, NULL, at.x, at.y, GetSystemMetrics(SM_CXMINIMIZED), GetSystemMetrics(SM_CYMINIMIZED), ARRANGED);
    }
    return (UINT)n;
}

EXPORT UINT WINAPI ArrangeIconicWindows(HWND parent)
{
    struct wnd *p = W(parent);
    if (!p)
        return 0;
    HDWP d = BeginDeferWindowPos(8);
    UINT n = arrange_icons(p, &d);
    EndDeferWindowPos(d);
    return n;
}

/* Cascade or tile, as Windows 98 SE does (docs/testing/win32.md, "MDI
 * windows"). Without a rectangle the minimized ones are put in line first
 * and their row stays free. A maximized one is restored; one without a
 * sizing border keeps its size. */
WORD arrange_windows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids, int tile)
{
    HWND list[64];
    RECT a, at;
    int k = arrange_list(parent, how, n, kids, list, 64);
    if (!k)
        return 0;
    for (int i = 0; i < k; i++)
        if (IsZoomed(list[i]))
            ShowWindow(list[i], SW_RESTORE);
    arrange_area(parent, r, &a);
    HDWP d = BeginDeferWindowPos(k);
    if (!r && parent && arrange_icons(W(parent), &d))
        a.bottom -= GetSystemMetrics(SM_CYMINIMIZED);
    /* columns, filled from the top; the last ones have one more. The square
     * root of the number, cut, is the number of columns, or without
     * MDITILE_HORIZONTAL of the rows. */
    int root = 1, w = a.right - a.left, h = a.bottom - a.top;
    while ((root + 1) * (root + 1) <= k)
        root++;
    int cols = how & MDITILE_HORIZONTAL ? root : k / root;
    /* as many steps as three times their height fits into the area */
    int step = arrange_step(), steps = imax(h / (3 * step), 0);
    for (int i = 0, c = 0, row = 0; i < k; i++) {
        HWND x = list[tile ? i : k - 1 - i];    /* the cascade begins with the lowest */
        if (tile) {
            int rows = k / cols + (c >= cols - k % cols);
            rc_set(&at, c * (w / cols), row * (h / rows), w / cols, h / rows);
            if (++row == rows)
                row = 0, c++;
        } else
            rc_set(&at, i % (steps + 1) * step, i % (steps + 1) * step, w - steps * step, h - steps * step);
        d = DeferWindowPos(d, x, NULL, a.left + at.left, a.top + at.top, at.right, at.bottom,
                           ARRANGED | (GetWindowLongA(x, GWL_STYLE) & WS_THICKFRAME ? 0 : SWP_NOSIZE));
    }
    EndDeferWindowPos(d);
    return (WORD)k;
}

EXPORT WORD WINAPI CascadeWindows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids)
{
    return arrange_windows(parent, how, r, n, kids, 0);
}

EXPORT WORD WINAPI TileWindows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids)
{
    return arrange_windows(parent, how, r, n, kids, 1);
}

EXPORT WORD WINAPI CascadeChildWindows(HWND parent, UINT how) { return CascadeWindows(parent, how, NULL, 0, NULL); }
EXPORT WORD WINAPI TileChildWindows(HWND parent, UINT how) { return TileWindows(parent, how, NULL, 0, NULL); }

/* ------------------------------------------- ChangeMenu (Windows 3.0) */
EXPORT BOOL WINAPI ChangeMenuA(HMENU m, UINT cmd, LPCSTR item, UINT cmdins, UINT f)
{
    if (f & MF_APPEND)
        return AppendMenuA(m, f & ~MF_APPEND, cmdins, item);
    if (f & MF_DELETE)
        return DeleteMenu(m, cmd, f & ~MF_DELETE);
    if (f & MF_CHANGE)
        return ModifyMenuA(m, cmd, f & ~MF_CHANGE, cmdins, item);
    if (f & MF_REMOVE)
        return RemoveMenu(m, f & MF_BYPOSITION ? cmd : cmdins, f & ~MF_REMOVE);
    return InsertMenuA(m, cmd, f, cmdins, item);
}

/* ------------------------------------------- directory lists
 * DlgDirList and DlgDirListComboBox fill a list or combo box with the
 * files of a path (LB_DIR / CB_DIR, list.c), change to its directory and
 * show the directory in a static control; DlgDirSelectEx reads the
 * selection back: "[dir]" and "[-c-]" mean a directory or a drive. */
static int dir_list(HWND dlg, LPSTR path, int id, int idstatic, UINT attr, int combo)
{
    HWND c = id ? GetDlgItem(dlg, id) : NULL;
    char spec[MAX_PATH] = "*.*";
    if (path && *path) {
        char *last = NULL;
        for (char *p = path; *p; p++)
            if (*p == '\\' || *p == '/' || *p == ':')
                last = p;
        const char *file = last ? last + 1 : path;
        int wild = 0;
        for (const char *p = file; *p; p++)
            wild |= *p == '*' || *p == '?';
        if (!wild && *file) {               /* must be a directory */
            if (!SetCurrentDirectoryA(path)) {
                SetLastError(ERROR_NO_WILDCARD_CHARACTERS);
                return FALSE;
            }
            file = "";
        } else if (last) {
            char dir[MAX_PATH];
            unsigned n = (unsigned)(last - path) + (*last == ':' ? 1 : 0);
            if (n >= sizeof dir)
                return FALSE;
            memcpy(dir, path, n);
            dir[n] = 0;
            if (!n)
                dir[0] = '\\', dir[1] = 0;
            if (!SetCurrentDirectoryA(dir))
                return FALSE;
        }
        if (*file)
            strncpy_(spec, file, sizeof spec);
        CharUpperA(spec);
        lstrcpyA(path, spec);
    }
    if ((attr & ~DDL_POSTMSGS) == DDL_DRIVES)
        attr |= DDL_EXCLUSIVE;
    if (c) {
        SendMessageA(c, combo ? CB_RESETCONTENT : LB_RESETCONTENT, 0, 0);
        SendMessageA(c, combo ? CB_DIR : LB_DIR, attr & ~DDL_POSTMSGS, (LPARAM)spec);
    }
    if (idstatic) {
        char cwd[MAX_PATH];
        GetCurrentDirectoryA(sizeof cwd, cwd);
        CharLowerA(cwd);
        SetDlgItemTextA(dlg, idstatic, cwd);
    }
    return TRUE;
}

EXPORT int WINAPI DlgDirListA(HWND d, LPSTR path, int id, int st, UINT attr) { return dir_list(d, path, id, st, attr, 0); }
EXPORT int WINAPI DlgDirListComboBoxA(HWND d, LPSTR path, int id, int st, UINT attr) { return dir_list(d, path, id, st, attr, 1); }

static BOOL dir_select(HWND dlg, LPSTR out, int n, int id, int combo)
{
    HWND c = GetDlgItem(dlg, id);
    char t[MAX_PATH];
    int i = (int)SendMessageA(c, combo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0);
    if (!c || i < 0 || SendMessageA(c, combo ? CB_GETLBTEXT : LB_GETTEXT, (WPARAM)i, (LPARAM)t) <= 0)
        return FALSE;
    int len = lstrlenA(t);
    BOOL dir = FALSE;
    if (t[0] == '[' && len > 2 && t[len - 1] == ']') {
        dir = TRUE;
        if (t[1] == '-' && len == 5) {      /* [-c-] */
            t[0] = t[2];
            t[1] = ':';
            t[2] = 0;
        } else {
            memmove(t, t + 1, (unsigned)len - 2);
            t[len - 2] = '\\';
            t[len - 1] = 0;
        }
    } else {                                /* a name without a point gets one, as on SE */
        const char *p = t;
        while (*p && *p != '.')
            p++;
        if (!*p && len + 1 < (int)sizeof t)
            lstrcpyA(t + len, ".");
    }
    if (out && n > 0)
        lstrcpynA(out, t, n);
    return dir;
}

EXPORT BOOL WINAPI DlgDirSelectExA(HWND d, LPSTR out, int n, int id) { return dir_select(d, out, n, id, 0); }
EXPORT BOOL WINAPI DlgDirSelectComboBoxExA(HWND d, LPSTR out, int n, int id) { return dir_select(d, out, n, id, 1); }

/* ------------------------------------------------ the message loop, W */

/* Windows 98 runs a message loop written with the W calls (Wine's own
 * tests do: PeekMessageW, DispatchMessageW). Messages are kept in ANSI:
 * a character message is handed out as its Unicode character, and text
 * goes through the ANSI code page for the few messages that carry it. */
static void char_to_w(MSG *m)
{
    if (m->message == WM_CHAR || m->message == WM_SYSCHAR || m->message == WM_DEADCHAR ||
        m->message == WM_SYSDEADCHAR) {
        char c = (char)m->wParam;
        WCHAR w = 0;
        if (MultiByteToWideChar(CP_ACP, 0, &c, 1, &w, 1) == 1)
            m->wParam = w;
    }
}
static WPARAM char_to_a(UINT msg, WPARAM wp)
{
    if (msg == WM_CHAR || msg == WM_SYSCHAR || msg == WM_DEADCHAR || msg == WM_SYSDEADCHAR) {
        WCHAR w = (WCHAR)wp;
        char c = 0;
        if (WideCharToMultiByte(CP_ACP, 0, &w, 1, &c, 1, NULL, NULL) == 1)
            return (BYTE)c;
    }
    return wp;
}

EXPORT BOOL WINAPI PeekMessageW(LPMSG m, HWND h, UINT lo, UINT hi, UINT rm)
{
    BOOL r = PeekMessageA(m, h, lo, hi, rm);
    if (r)
        char_to_w(m);
    return r;
}
EXPORT BOOL WINAPI GetMessageW(LPMSG m, HWND h, UINT lo, UINT hi)
{
    BOOL r = GetMessageA(m, h, lo, hi);
    if (r > 0)
        char_to_w(m);
    return r;
}
EXPORT LRESULT WINAPI DispatchMessageW(const MSG *m)
{
    if (!m)
        return 0;
    MSG a = *m;
    a.wParam = char_to_a(m->message, m->wParam);
    return USER_WAITS() ? dispatch_w(&a) : DispatchMessageA(&a);
}
EXPORT_TURN BOOL WINAPI PostMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    return PostMessageA(h, msg, char_to_a(msg, wp), lp);
}
EXPORT_TURN BOOL WINAPI PostThreadMessageW(DWORD tid, UINT msg, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    return PostThreadMessageA(tid, msg, char_to_a(msg, wp), lp);
}
EXPORT BOOL WINAPI IsDialogMessageW(HWND dlg, LPMSG m)
{
    if (!m)
        return FALSE;
    MSG a = *m;
    a.wParam = char_to_a(m->message, m->wParam);
    return IsDialogMessageA(dlg, &a);
}

/* WM_SETTEXT and WM_GETTEXT carry text: through the ANSI code page */
static LRESULT send_w(HWND h, UINT msg, WPARAM wp, LPARAM lp, int def)
{
    if (def && msg == WM_NOTIFYFORMAT && lp == NF_QUERY)
        return NFR_UNICODE;         /* a Unicode window procedure asks for Unicode */
    if (msg == WM_SETTEXT && lp) {
        char *s = narrow((LPCWSTR)lp);
        LRESULT r = def ? DefWindowProcA(h, msg, wp, (LPARAM)s) : SendMessageA(h, msg, wp, (LPARAM)s);
        mem_free(s);
        return r;
    }
    if (msg == WM_GETTEXT && lp && wp) {
        char *s = mem_alloc((unsigned)wp * 2 + 1);
        if (!s)
            return 0;
        LRESULT r = def ? DefWindowProcA(h, msg, wp * 2, (LPARAM)s) : SendMessageA(h, msg, wp * 2, (LPARAM)s);
        int n = MultiByteToWideChar(CP_ACP, 0, s, -1, (LPWSTR)lp, (int)wp);
        if (n <= 0) {
            ((LPWSTR)lp)[wp - 1] = 0;
            n = (int)wp;
        }
        mem_free(s);
        (void)r;
        return n - 1;
    }
    wp = char_to_a(msg, wp);
    return def ? DefWindowProcA(h, msg, wp, lp) : SendMessageA(h, msg, wp, lp);
}
EXPORT LRESULT WINAPI SendMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT r = send_w(h, msg, wp, lp, 0);
    if (USER_WAITS())
        take_turn();
    return r;
}
EXPORT LRESULT WINAPI DefWindowProcW(HWND h, UINT msg, WPARAM wp, LPARAM lp) { return send_w(h, msg, wp, lp, 1); }
