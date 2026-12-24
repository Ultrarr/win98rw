/* USER32.DLL for win98rw: the two questions that stand above every
 * program: SysErrorBox, the white box of Windows itself ("a disk is
 * missing"), and EndTask, which ends a program after a warning. The
 * place, the look and the keys of the first and the results of both are
 * Windows 98 SE's; the words of the second are our own.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------------------- SysErrorBox */

#define BOX_CLASS "W98RWSysErrorBox"
#define BOX_W 519                       /* or as wide as the text needs */
#define BOX_H 166
#define BTN_W 107
#define BTN_H 32

struct box {
    const char *text, *caption;
    struct { RECT r; int id; } b[3];    /* id 0: not there */
    int focus;                          /* -1: none, and Enter does nothing */
    int down;                           /* pressed with the mouse */
    int in;                             /* and the pointer is on it */
    int answer;
};

static void paint(struct box *b, HWND h, HDC dc)
{
    RECT c;
    GetClientRect(h, &c);
    HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    RECT t = { 0, 19, c.right, 19 + 16 };
    if (b->caption)
        DrawTextA(dc, b->caption, -1, &t, DT_CENTER | DT_NOPREFIX | DT_SINGLELINE | DT_NOCLIP);
    t.top = 67;
    t.bottom = 112;
    if (b->text)
        DrawTextA(dc, b->text, -1, &t, DT_CENTER | DT_NOPREFIX | DT_NOCLIP);
    for (int i = 0; i < 3; i++) {
        if (!b->b[i].id)
            continue;
        RECT r = b->b[i].r;
        int in = b->down == i && b->in;
        FillRect(dc, &r, sysbrush(COLOR_BTNFACE));
        draw_edge(dc, &r, in ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT | BF_SOFT);
        if (in)
            rc_off(&r, 1, 1);
        DrawTextA(dc, box_word(b->b[i].id), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (b->focus == i) {
            r = b->b[i].r;
            InflateRect(&r, -2, -2);
            SetBkColor(dc, syscolor(COLOR_BTNFACE));
            DrawFocusRect(dc, &r);
        }
    }
    SelectObject(dc, of);
}

static int button_at(struct box *b, LPARAM lp)
{
    for (int i = 0; i < 3; i++)
        if (b->b[i].id && rc_in(&b->b[i].r, (short)LOWORD(lp), (short)HIWORD(lp)))
            return i;
    return -1;
}

static void key(struct box *b, int vk)
{
    switch (vk) {
    case VK_TAB: case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: {
        int back = vk == VK_LEFT || vk == VK_UP || (vk == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        int i = b->focus < 0 ? (back ? 0 : 2) : b->focus;
        for (int k = 0; k < 3; k++) {
            i = (i + (back ? 2 : 1)) % 3;
            if (b->b[i].id) {
                b->focus = i;
                break;
            }
        }
        return;
    }
    case VK_RETURN: case VK_SPACE:
        if (b->focus >= 0)
            b->answer = b->focus + 1;
        return;
    case VK_ESCAPE:
        for (int i = 0; i < 3; i++)
            if (b->b[i].id == IDCANCEL)
                b->answer = i + 1;
        return;
    }
    for (int i = 0; i < 3; i++)         /* the letter that is underlined */
        for (const char *s = b->b[i].id ? box_word(b->b[i].id) : ""; *s; s++)
            if (*s == '&' && s[1] && (VkKeyScanA(s[1]) & 0xFF) == vk) {
                b->answer = i + 1;
                break;
            }
}

static LRESULT CALLBACK box_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct box *b = (struct box *)GetWindowLongA(h, GWL_USERDATA);
    if (!b)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(b, h, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        key(b, (int)wp);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if ((b->down = button_at(b, lp)) >= 0) {
            b->focus = b->down;
            b->in = 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        int in = b->down >= 0 && button_at(b, lp) == b->down;
        if (b->down >= 0 && in != b->in) {
            b->in = in;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (b->down >= 0) {
            if (button_at(b, lp) == b->down)
                b->answer = b->down + 1;
            b->down = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CLOSE:                      /* it waits for an answer */
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* up to three buttons of any kind, SEB_* with 8000h for the default one;
 * returns which, 1 to 3 */
EXPORT int WINAPI SysErrorBox(LPCSTR text, LPCSTR caption, UINT b1, UINT b2, UINT b3)
{
    static const u8 ids[] = { 0, IDOK, IDCANCEL, IDYES, IDNO, IDRETRY, IDABORT, IDIGNORE, IDCLOSE };
    static int registered;
    UINT s[3] = { b1, b2, b3 };
    struct box b;
    int any = 0;
    wnd_init();
    memset(&b, 0, sizeof b);
    b.text = text;
    b.caption = caption;
    b.focus = b.down = -1;
    dbgout("user32: SysErrorBox \"%s\": %s\n", caption ? caption : "", text ? text : "");
    HINSTANCE inst = GetModuleHandleA("USER32.DLL");
    if (!registered) {
        WNDCLASSA wc = { CS_GLOBALCLASS, box_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                         GetStockObject(WHITE_BRUSH), NULL, BOX_CLASS };
        registered = RegisterClassA(&wc) != 0;
    }
    int wide = BOX_W;
    HDC dc = GetDC(NULL);
    HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    for (int i = 0; i < 2; i++) {
        RECT r = { 0, 0, 0, 0 };
        if (i ? text : caption)
            DrawTextA(dc, i ? text : caption, -1, &r, DT_CALCRECT | DT_NOPREFIX | (i ? 0 : DT_SINGLELINE));
        wide = imax(wide, r.right + 32);
    }
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);
    for (int i = 0; i < 3; i++) {
        UINT k = s[i] & 0x7FFF;
        if (!k || k >= sizeof ids)
            continue;
        any = 1;
        b.b[i].id = ids[k];
        int x = (i + 1) * (wide / 4) - 53;      /* in the client area: past the frame's 3 */
        rc_set(&b.b[i].r, x, 112, x + BTN_W, 112 + BTN_H);
        if (s[i] & 0x8000)
            b.focus = i;
    }
    if (!any)
        return 0;                       /* Windows 98 waits for ever */
    HWND cap = GetCapture();
    if (cap)
        ReleaseCapture();
    HWND was = GetActiveWindow();
    HWND h = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_DLGMODALFRAME, BOX_CLASS, caption, WS_POPUP,
                             imax((scr_w - wide) / 2, 0), (scr_h - BOX_H) / 2, wide, BOX_H, NULL, NULL, inst, NULL);
    if (!h)
        return 0;
    SetWindowLongA(h, GWL_USERDATA, (LONG)&b);
    ShowWindow(h, SW_SHOWNA);
    activate(W(h), ACT_USER);
    SetFocus(h);
    MSG m;
    while (!b.answer && W(h) && GetMessageA(&m, NULL, 0, 0)) {
        /* the program's own windows hear neither keys nor the mouse meanwhile */
        if (m.hwnd != h && ((m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) ||
                            (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) ||
                            (m.message >= WM_NCMOUSEMOVE && m.message <= WM_NCMBUTTONDBLCLK)))
            continue;
        DispatchMessageA(&m);
    }
    if (!b.answer && m.message == WM_QUIT)
        PostQuitMessage((int)m.wParam);
    if (W(h)) {
        SetWindowLongA(h, GWL_USERDATA, 0);
        DestroyWindow(h);
    }
    if (W(was))
        activate(W(was), ACT_USER);
    return b.answer;
}

/* -------------------------------------------------------------- EndTask */

#define END_CLASS "W98RWEndTask"
#define ID_END 101

static LRESULT CALLBACK end_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && (LOWORD(wp) == ID_END || LOWORD(wp) == IDCANCEL)) {
        int *answer = (int *)GetWindowLongA(h, GWL_USERDATA);
        if (answer)
            *answer = LOWORD(wp);
        return 0;
    }
    if (m == WM_CLOSE) {
        PostMessageA(h, WM_COMMAND, IDCANCEL, 0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* It always asks first, whatever the flags and whether the program
 * responds or not (Windows 98 SE). 2: the user would rather not; 3: ended. */
EXPORT BOOL WINAPI EndTask(HWND target, BOOL down, BOOL force)
{
    static int registered;
    struct wnd *w = W(target);
    (void)down;
    (void)force;
    if (!w || w == desktop)
        return FALSE;
    DWORD pid = w->pid;
    HINSTANCE inst = GetModuleHandleA("USER32.DLL");
    if (!registered) {
        WNDCLASSA wc = { CS_GLOBALCLASS, end_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                         (HBRUSH)(COLOR_BTNFACE + 1), NULL, END_CLASS };
        registered = RegisterClassA(&wc) != 0;
    }
    int cw = 360, ch = 158, answer = 0;
    char title[128];
    lstrcpynA(title, w->text, sizeof title);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    RECT r = { 0, 0, cw, ch };
    AdjustWindowRectEx(&r, style, FALSE, ex);
    cw = r.right - r.left;
    ch = r.bottom - r.top;
    HWND h = CreateWindowExA(ex, END_CLASS, title, style, (scr_w - cw) / 2, (scr_h - ch) / 2, cw, ch, NULL, NULL, inst, NULL);
    if (!h)
        return FALSE;
    SetWindowLongA(h, GWL_USERDATA, (LONG)&answer);
    HWND ic = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE | SS_ICON, 14, 14, 32, 32, h, NULL, inst, NULL);
    SendMessageA(ic, STM_SETICON, (WPARAM)LoadIconA(NULL, (LPCSTR)IDI_EXCLAMATION), 0);
    HWND t = CreateWindowExA(0, "STATIC", end_word(END_TEXT), WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 60, 14, 286, 94, h, NULL, inst, NULL);
    HWND b1 = CreateWindowExA(0, "BUTTON", end_word(END_BUTTON), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                              132, 122, 105, 23, h, (HMENU)ID_END, inst, NULL);
    HWND b2 = CreateWindowExA(0, "BUTTON", end_word(END_CANCEL), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              245, 122, 101, 23, h, (HMENU)IDCANCEL, inst, NULL);
    HGDIOBJ font = GetStockObject(DEFAULT_GUI_FONT);
    HWND parts[] = { t, b1, b2 };
    for (int i = 0; i < 3; i++)
        SendMessageA(parts[i], WM_SETFONT, (WPARAM)font, 0);
    ShowWindow(h, SW_SHOWNA);
    activate(W(h), ACT_USER);
    SetFocus(b1);
    MSG m;
    while (!answer && W(h) && GetMessageA(&m, NULL, 0, 0)) {
        if (m.message == WM_KEYDOWN && (m.hwnd == h || IsChild(h, m.hwnd))) {
            HWND f = GetFocus();
            if (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE) {
                answer = m.wParam == VK_RETURN && f != b2 ? ID_END : IDCANCEL;
                continue;
            }
            if (m.wParam == VK_TAB || m.wParam == VK_LEFT || m.wParam == VK_RIGHT) {
                SetFocus(f == b1 ? b2 : b1);
                continue;
            }
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    if (!answer && m.message == WM_QUIT)
        PostQuitMessage((int)m.wParam);
    if (W(h)) {
        SetWindowLongA(h, GWL_USERDATA, 0);
        DestroyWindow(h);
    }
    SetLastError(ERROR_SUCCESS);
    if (answer != ID_END)
        return 2;
    HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (p) {
        TerminateProcess(p, 0);
        WaitForSingleObject(p, 2000);
        CloseHandle(p);
        SetLastError(ERROR_SUCCESS);
    }
    return 3;
}
