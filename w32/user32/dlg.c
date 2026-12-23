/* USER32.DLL for win98rw: dialogs from templates (DLGTEMPLATE and
 * DLGTEMPLATEEX): CreateDialog*, DialogBox*. Dialog units use the system
 * font's base units (GetDialogBaseUnits).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* a template string or ordinal: 0 (none), FFFF + id, or WCHARs ending in 0 */
static const WORD *sz_or_ord(const WORD *p, char *out, int n, u32 *ord)
{
    *ord = 0;
    out[0] = 0;
    if (*p == 0)
        return p + 1;
    if (*p == 0xFFFF) {
        *ord = p[1];
        return p + 2;
    }
    int len = 0;
    while (p[len])
        len++;
    int k = len ? WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)p, len < n - 1 ? len : n - 1, out, n - 1, NULL, NULL) : 0;
    out[k] = 0;
    return p + len + 1;
}

static const char *ctl_class(u32 ord)
{
    switch (ord) {
    case 0x80: return "Button";
    case 0x81: return "Edit";
    case 0x82: return "Static";
    case 0x83: return "ListBox";
    case 0x84: return "ScrollBar";
    case 0x85: return "ComboBox";
    }
    return "Static";
}

static int base_x = 8, base_y = 16;     /* of the dialog being made */
/* to the nearest pixel, a half up: 3 units of 6/4 pixels are 5 pixels, -1 is -1 */
static int dlu_x(int x) { return (x * base_x + 2) / 4; }
static int dlu_y(int y) { return (y * base_y + 4) / 8; }

/* the template's font (DS_SETFONT): point size, weight, italic and face;
 * the same request gives the same font, kept for later dialogs. Its
 * average width and height are the dialog's base units. */
static HFONT dlg_font(const WORD *p, int ex, const WORD **after)
{
    static struct { int pt, weight, italic; char face[32]; HFONT f; int bx, by; } cache[8];
    static int ncache;
    int pt = (short)p[0], weight = ex ? p[1] : FW_NORMAL, italic = ex ? (p[2] & 0xFF) : 0;
    char face[32];
    u32 ord;
    *after = sz_or_ord(p + (ex ? 3 : 1), face, sizeof face, &ord);
    for (int i = 0; i < ncache; i++)
        if (cache[i].pt == pt && cache[i].weight == weight && cache[i].italic == italic &&
            !stricmp_(cache[i].face, face)) {
            base_x = cache[i].bx;
            base_y = cache[i].by;
            return cache[i].f;
        }
    HFONT f = CreateFontA(-(pt * 96 + 36) / 72, 0, 0, 0, weight ? weight : FW_NORMAL, (DWORD)italic, 0, 0,
                          DEFAULT_CHARSET, 0, 0, 0, 0, face);
    if (!f)
        return NULL;
    HDC dc = GetDC(NULL);
    HGDIOBJ o = SelectObject(dc, f);
    TEXTMETRICA tm;
    SIZE sz;
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    GetTextMetricsA(dc, &tm);
    GetTextExtentPoint32A(dc, abc, 52, &sz);
    SelectObject(dc, o);
    ReleaseDC(NULL, dc);
    base_x = imax((sz.cx / 26 + 1) / 2, 1);
    base_y = imax(tm.tmHeight, 1);
    if (ncache < 8) {
        cache[ncache].pt = pt;
        cache[ncache].weight = weight;
        cache[ncache].italic = italic;
        strncpy_(cache[ncache].face, face, sizeof cache[ncache].face);
        cache[ncache].f = f;
        cache[ncache].bx = base_x;
        cache[ncache].by = base_y;
        ncache++;
    }
    return f;
}

/* a child window owns no dialog: the first window above it that is none does */
static HWND dlg_owner(HWND owner)
{
    while (owner && IS_CHILD_STYLE(GetWindowLongA(owner, GWL_STYLE)))
        owner = GetAncestor(owner, GA_PARENT);
    return owner;
}

static HWND create(HINSTANCE inst, const void *tmpl, HWND owner, DLGPROC proc, LPARAM lp)
{
    const WORD *p = tmpl;
    if (!p)
        return NULL;
    wnd_init();
    int ex = p[0] == 1 && p[1] == 0xFFFF;
    DWORD style, exstyle;
    int n, x, y, cx, cy;
    if (ex) {
        exstyle = *(const DWORD *)(p + 4);
        style = *(const DWORD *)(p + 6);
        n = p[8];
        x = (short)p[9], y = (short)p[10], cx = (short)p[11], cy = (short)p[12];
        p += 13;
    } else {
        style = *(const DWORD *)p;
        exstyle = 0;                    /* the template's is not looked at, as on Windows 98 SE */
        n = p[4];
        x = (short)p[5], y = (short)p[6], cx = (short)p[7], cy = (short)p[8];
        p += 9;
    }
    char menu[64], cls[64], title[256];
    u32 menu_id, cls_id, title_id;
    p = sz_or_ord(p, menu, sizeof menu, &menu_id);
    p = sz_or_ord(p, cls, sizeof cls, &cls_id);
    p = sz_or_ord(p, title, sizeof title, &title_id);
    HFONT font = NULL;
    base_x = 8;
    base_y = 16;
    if (style & DS_SETFONT)
        font = dlg_font(p, ex, &p);
    if (!font)
        font = (HFONT)GetStockObject(SYSTEM_FONT), base_x = 8, base_y = 16;
    int bx = base_x, by = base_y;
    HMENU hm = menu_id ? LoadMenuA(inst, MAKEINTRESOURCEA(menu_id)) : menu[0] ? LoadMenuA(inst, menu) : NULL;

    /* the window: the template's size is the client area */
    if (!IS_CHILD_STYLE(style))
        owner = dlg_owner(owner);
    if (GetProcessVersion(0) >= 0x40000)
        style |= DS_3DLOOK;             /* every dialog of a program made for Windows 4.0 has it */
    DWORD ws = style & ~WS_VISIBLE, wex = exstyle;
    if (style & DS_MODALFRAME)
        wex |= WS_EX_DLGMODALFRAME;
    if (style & DS_CONTEXTHELP)
        wex |= WS_EX_CONTEXTHELP;
    if (style & DS_CONTROL)             /* a dialog inside a dialog: tab into it */
        wex = (wex | WS_EX_CONTROLPARENT) & ~WS_EX_DLGMODALFRAME, ws &= ~(WS_CAPTION | WS_SYSMENU | WS_THICKFRAME);
    /* With DS_3DLOOK a top-level dialog gets WS_CLIPSIBLINGS and
     * WS_EX_CONTROLPARENT, and below each control's WS_BORDER becomes
     * WS_EX_CLIENTEDGE. */
    int child = IS_CHILD_STYLE(ws), look3d = (style & DS_3DLOOK) != 0;
    if (look3d && !child)
        ws |= WS_CLIPSIBLINGS, wex |= WS_EX_CONTROLPARENT;
    RECT r = { 0, 0, dlu_x(cx), dlu_y(cy) };
    AdjustWindowRectEx(&r, ws, hm != NULL, wex);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    POINT at = { dlu_x(x), dlu_y(y) };
    if (child)
        ;                               /* in the parent's client area */
    else if (style & DS_CENTER) {
        at.x = (scr_w - ww) / 2;
        at.y = (scr_h - wh) / 2;
    } else if (owner && !(style & DS_ABSALIGN))
        ClientToScreen(owner, &at);
    if (!child) {
        if (at.x + ww > scr_w) at.x = scr_w - ww;
        if (at.y + wh > scr_h) at.y = scr_h - wh;
        if (at.x < 0) at.x = 0;
        if (at.y < 0) at.y = 0;
    }
    HWND d = CreateWindowExA(wex, cls_id ? (LPCSTR)cls_id : cls[0] ? cls : "#32770", title, ws, at.x, at.y, ww, wh,
                             owner, hm, inst, NULL);
    if (!d)
        return NULL;
    SetWindowLongA(d, DWL_DLGPROC, (LONG)proc);
    SetWindowLongA(d, DWL_BASE_, MAKELONG(bx, by));
    /* WM_GETFONT already returns the template font during WM_SETFONT. */
    if (style & DS_SETFONT)
        SetWindowLongA(d, DWL_FONT_, (LONG)font);
    if ((style & DS_SETFONT) && proc) { /* without a dialog procedure it hears neither this nor WM_INITDIALOG */
        SendMessageA(d, WM_SETFONT, (WPARAM)font, 0);
    }

    /* the controls, each on a DWORD boundary */
    for (int i = 0; i < n && IsWindow(d); i++) {
        base_x = bx;                    /* a control may have made a dialog of its own */
        base_y = by;
        p = (const WORD *)(((u32)p + 3) & ~3u);
        DWORD cs, cex;
        u32 id;
        if (ex) {
            cex = *(const DWORD *)(p + 2);
            cs = *(const DWORD *)(p + 4);
            x = (short)p[6], y = (short)p[7], cx = (short)p[8], cy = (short)p[9];
            id = *(const DWORD *)(p + 10);
            p += 12;
        } else {
            cs = *(const DWORD *)p;
            cex = 0;
            x = (short)p[4], y = (short)p[5], cx = (short)p[6], cy = (short)p[7];
            id = p[8];
            p += 9;
        }
        char ccls[64], text[256];
        u32 ccls_id, text_id;
        p = sz_or_ord(p, ccls, sizeof ccls, &ccls_id);
        p = sz_or_ord(p, text, sizeof text, &text_id);
        WORD extra = *p;
        const void *data = extra ? p : NULL;
        p = (const WORD *)((const BYTE *)(p + 1) + extra);
        if (cs & WS_BORDER)
            cs &= ~WS_BORDER, cex |= WS_EX_CLIENTEDGE;
        HWND c = CreateWindowExA(cex | WS_EX_NOPARENTNOTIFY, ccls_id ? ctl_class(ccls_id) : ccls,
                                 text_id ? (LPCSTR)text_id : text, cs | WS_CHILD, dlu_x(x), dlu_y(y), dlu_x(cx),
                                 dlu_y(cy), d, (HMENU)id, inst, (LPVOID)data);
        if (!c) {
            if (style & DS_NOFAILCREATE)
                continue;
            DestroyWindow(d);
            return NULL;
        }
        SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
        if ((SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_DEFPUSHBUTTON) && !GetWindowLongA(d, DWL_DEFID_))
            SetWindowLongA(d, DWL_DEFID_, (LONG)id);
    }
    if (!IsWindow(d))
        return NULL;
    /* a page of another dialog (DS_CONTROL) names no control and leaves the focus where it is */
    int page = (style & DS_CONTROL) != 0;
    W(d)->dialog = 1;
    if (proc && SendMessageA(d, WM_INITDIALOG, page ? 0 : (WPARAM)dlg_first_control(d), lp) && !page && IsWindow(d) &&
        !(GetWindowWord(d, DWL_ENDED_) & DLG_ENDED)) {
        HWND c = dlg_first_control(d);
        if (c && c != d)
            dlg_go_to(d, c);
        else
            dlg_first_focus(d);
    }
    if (IsWindow(d) && (style & WS_VISIBLE) && !(GetWindowWord(d, DWL_ENDED_) & DLG_ENDED)) {
        ShowWindow(d, SW_SHOW);
        UpdateWindow(d);
    }
    return IsWindow(d) ? d : NULL;
}

EXPORT HWND WINAPI CreateDialogIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return create(inst, t, owner, proc, lp);
}

EXPORT HWND WINAPI CreateDialogIndirectParamW(HINSTANCE inst, LPCDLGTEMPLATEW t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return create(inst, t, owner, proc, lp);
}

EXPORT HWND WINAPI CreateDialogParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_DIALOG);
    return r ? create(inst, LoadResource(inst, r), owner, proc, lp) : NULL;
}

EXPORT HWND WINAPI CreateDialogParamW(HINSTANCE inst, LPCWSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceW(inst, name, (LPCWSTR)RT_DIALOG);
    return r ? create(inst, LoadResource(inst, r), owner, proc, lp) : NULL;
}

static INT_PTR run_modal(HINSTANCE inst, const void *t, HWND owner, DLGPROC proc, LPARAM lp)
{
    if (!t)
        return -1;
    owner = dlg_owner(owner);
    HWND focus = GetFocus();
    int locked = dlg_lock_owner(owner);
    HWND d = create(inst, t, owner, proc, lp);
    if (!d) {                           /* or destroyed in WM_INITDIALOG */
        if (locked == 1) {
            EnableWindow(owner, TRUE);
            if (focus && GetActiveWindow() == owner)
                SetFocus(focus);
        }
        return -1;
    }
    if (GetWindowWord(d, DWL_ENDED_) & DLG_ENDED) {         /* EndDialog in WM_INITDIALOG */
        INT_PTR r = GetWindowLongA(d, DWL_RESULT_);
        ev(EVENT_SYSTEM_DIALOGEND, d, OBJID_WINDOW, 0);
        DestroyWindow(d);
        return r;
    }
    SetWindowWord(d, DWL_ENDED_, DLG_MODAL);
    return modal_loop(d, owner, !(GetWindowLongA(d, GWL_STYLE) & DS_NOIDLEMSG));
}

EXPORT INT_PTR WINAPI DialogBoxIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return run_modal(inst, t, owner, proc, lp);
}

EXPORT INT_PTR WINAPI DialogBoxIndirectParamW(HINSTANCE inst, LPCDLGTEMPLATEW t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return run_modal(inst, t, owner, proc, lp);
}

EXPORT INT_PTR WINAPI DialogBoxParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_DIALOG);
    return r ? run_modal(inst, LoadResource(inst, r), owner, proc, lp) : -1;
}

EXPORT INT_PTR WINAPI DialogBoxParamW(HINSTANCE inst, LPCWSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceW(inst, name, (LPCWSTR)RT_DIALOG);
    return r ? run_modal(inst, LoadResource(inst, r), owner, proc, lp) : -1;
}
