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

static int dlu_x(int x) { return x * LOWORD(GetDialogBaseUnits()) / 4; }
static int dlu_y(int y) { return y * HIWORD(GetDialogBaseUnits()) / 8; }

static HWND create(HINSTANCE inst, const void *tmpl, HWND owner, DLGPROC proc, LPARAM lp, int modal)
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
        exstyle = *(const DWORD *)(p + 2);
        n = p[4];
        x = (short)p[5], y = (short)p[6], cx = (short)p[7], cy = (short)p[8];
        p += 9;
    }
    char menu[64], cls[64], title[256];
    u32 menu_id, cls_id, title_id;
    p = sz_or_ord(p, menu, sizeof menu, &menu_id);
    p = sz_or_ord(p, cls, sizeof cls, &cls_id);
    p = sz_or_ord(p, title, sizeof title, &title_id);
    if (style & DS_SETFONT) {           /* one font for now: the system font */
        p += ex ? 3 : 1;
        while (*p++)
            ;
    }
    HMENU hm = menu_id ? LoadMenuA(inst, MAKEINTRESOURCEA(menu_id)) : menu[0] ? LoadMenuA(inst, menu) : NULL;

    /* the window: the template's size is the client area */
    if (owner && (GetWindowLongA(owner, GWL_STYLE) & WS_CHILD) && !(style & WS_CHILD))
        owner = GetAncestor(owner, GA_ROOT);
    DWORD ws = style & ~WS_VISIBLE, wex = exstyle;
    if (style & DS_MODALFRAME)
        wex |= WS_EX_DLGMODALFRAME;
    if (modal)
        ws &= ~WS_CHILD, ws |= WS_POPUP;
    RECT r = { 0, 0, dlu_x(cx), dlu_y(cy) };
    AdjustWindowRectEx(&r, ws, hm != NULL, wex);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    POINT at = { dlu_x(x), dlu_y(y) };
    if (ws & WS_CHILD)
        ;                               /* in the parent's client area */
    else if (style & DS_CENTER) {
        at.x = (scr_w - ww) / 2;
        at.y = (scr_h - wh) / 2;
    } else if (owner && !(style & DS_ABSALIGN))
        ClientToScreen(owner, &at);
    if (!(ws & WS_CHILD)) {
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
    HFONT font = (HFONT)GetStockObject(SYSTEM_FONT);
    SendMessageA(d, WM_SETFONT, (WPARAM)font, 0);

    /* the controls, each on a DWORD boundary */
    for (int i = 0; i < n && IsWindow(d); i++) {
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
            cex = *(const DWORD *)(p + 2);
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
    HWND first = GetNextDlgTabItem(d, NULL, FALSE);
    if (SendMessageA(d, WM_INITDIALOG, (WPARAM)first, lp) && IsWindow(d)) {
        first = GetNextDlgTabItem(d, NULL, FALSE);
        if (first) {
            SetFocus(first);
            if (SendMessageA(first, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
                SendMessageA(first, EM_SETSEL, 0, -1);
        }
    }
    if (IsWindow(d) && (style & WS_VISIBLE) && !GetWindowLongA(d, DWL_ENDED_))
        ShowWindow(d, SW_SHOW);
    return IsWindow(d) ? d : NULL;
}

EXPORT HWND WINAPI CreateDialogIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return create(inst, t, owner, proc, lp, 0);
}

EXPORT HWND WINAPI CreateDialogIndirectParamW(HINSTANCE inst, LPCDLGTEMPLATEW t, HWND owner, DLGPROC proc, LPARAM lp)
{
    return create(inst, t, owner, proc, lp, 0);
}

EXPORT HWND WINAPI CreateDialogParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_DIALOG);
    return r ? create(inst, LoadResource(inst, r), owner, proc, lp, 0) : NULL;
}

EXPORT HWND WINAPI CreateDialogParamW(HINSTANCE inst, LPCWSTR name, HWND owner, DLGPROC proc, LPARAM lp)
{
    HRSRC r = FindResourceW(inst, name, (LPCWSTR)RT_DIALOG);
    return r ? create(inst, LoadResource(inst, r), owner, proc, lp, 0) : NULL;
}

static INT_PTR run_modal(HINSTANCE inst, const void *t, HWND owner, DLGPROC proc, LPARAM lp)
{
    if (owner && (GetWindowLongA(owner, GWL_STYLE) & WS_CHILD))
        owner = GetAncestor(owner, GA_ROOT);
    HWND d = t ? create(inst, t, owner, proc, lp, 1) : NULL;
    if (!d)
        return -1;
    if (GetWindowLongA(d, DWL_ENDED_)) {        /* EndDialog in WM_INITDIALOG */
        INT_PTR r = GetWindowLongA(d, DWL_RESULT_);
        DestroyWindow(d);
        return r;
    }
    return modal_loop(d, owner);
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
