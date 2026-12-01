/* COMDLG32.DLL for win98rw: ChooseColor and ChooseFont.
 *
 * ChooseColor: the 48 basic colours and the program's 16 custom colours
 * as swatches, a sample, and red/green/blue fields; "Add to Custom
 * Colors" stores the current colour in the next custom slot (the
 * program's lpCustColors array is updated, as documented).
 *
 * ChooseFont: the screen font families (EnumFontFamilies), Regular /
 * Italic / Bold / Bold Italic, a point size, underline and strikeout,
 * and a sample. It fills lpLogFont (height from the size at the screen's
 * LOGPIXELSY) and iPointSize in tenths of a point.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

/* ---------------------------------------------------------- ChooseColor */

static const COLORREF basic[48] = {
    RGB(255,128,128), RGB(255,255,128), RGB(128,255,128), RGB(0,255,128), RGB(128,255,255), RGB(0,128,255), RGB(255,128,192), RGB(255,128,255),
    RGB(255,0,0), RGB(255,255,0), RGB(128,255,0), RGB(0,255,64), RGB(0,255,255), RGB(0,128,192), RGB(128,128,192), RGB(255,0,255),
    RGB(128,64,64), RGB(255,128,64), RGB(0,255,0), RGB(0,128,128), RGB(0,64,128), RGB(128,128,255), RGB(128,0,64), RGB(255,0,128),
    RGB(128,0,0), RGB(255,128,0), RGB(0,128,0), RGB(0,128,64), RGB(0,0,255), RGB(0,0,160), RGB(128,0,128), RGB(128,0,255),
    RGB(64,0,0), RGB(128,64,0), RGB(0,64,0), RGB(0,64,64), RGB(0,0,128), RGB(0,0,64), RGB(64,0,64), RGB(64,0,128),
    RGB(0,0,0), RGB(128,128,0), RGB(128,128,64), RGB(128,128,128), RGB(64,128,128), RGB(192,192,192), RGB(64,0,64), RGB(255,255,255),
};

struct cc {
    CHOOSECOLORA *c;
    COLORREF cur;
    int next_custom;
};

/* swatch i (cols x rows grid) inside r */
static void cell(const RECT *r, int cols, int rows, int i, RECT *out)
{
    int w = (r->right - r->left) / cols, h = (r->bottom - r->top) / rows;
    out->left = r->left + (i % cols) * w + 2;
    out->top = r->top + (i / cols) * h + 2;
    out->right = out->left + w - 4;
    out->bottom = out->top + h - 4;
}

static void swatches(HDC dc, const RECT *r, const COLORREF *c, int n, int cols, COLORREF cur)
{
    int rows = (n + cols - 1) / cols;
    for (int i = 0; i < n; i++) {
        RECT s;
        cell(r, cols, rows, i, &s);
        DrawEdge(dc, &s, EDGE_SUNKEN, BF_RECT);
        InflateRect(&s, -2, -2);
        HBRUSH b = CreateSolidBrush(c[i]);
        FillRect(dc, &s, b);
        DeleteObject(b);
        if (c[i] == cur) {
            InflateRect(&s, 3, 3);
            DrawFocusRect(dc, &s);
        }
    }
}

static void cc_show(HWND d, struct cc *c)
{
    SetDlgItemInt(d, IDC_CC_R, GetRValue(c->cur), FALSE);
    SetDlgItemInt(d, IDC_CC_G, GetGValue(c->cur), FALSE);
    SetDlgItemInt(d, IDC_CC_B, GetBValue(c->cur), FALSE);
    InvalidateRect(GetDlgItem(d, IDC_CC_GRID), NULL, FALSE);
    InvalidateRect(GetDlgItem(d, IDC_CC_CUSTOM), NULL, FALSE);
    InvalidateRect(GetDlgItem(d, IDC_CC_SAMPLE), NULL, FALSE);
}

static int busy;

static INT_PTR CALLBACK cc_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct cc *c = (struct cc *)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG:
        c = (struct cc *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)c);
        busy = 1;
        cc_show(d, c);
        busy = 0;
        return TRUE;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
        RECT r = di->rcItem;
        FillRect(di->hDC, &r, GetSysColorBrush(COLOR_3DFACE));
        if (wp == IDC_CC_GRID)
            swatches(di->hDC, &r, basic, 48, 8, c->cur);
        else if (wp == IDC_CC_CUSTOM)
            swatches(di->hDC, &r, c->c->lpCustColors, 16, 8, c->cur);
        else if (wp == IDC_CC_SAMPLE) {
            DrawEdge(di->hDC, &r, EDGE_SUNKEN, BF_RECT);
            InflateRect(&r, -2, -2);
            HBRUSH b = CreateSolidBrush(c->cur);
            FillRect(di->hDC, &r, b);
            DeleteObject(b);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_CC_GRID:
        case IDC_CC_CUSTOM: {
            HWND s = GetDlgItem(d, LOWORD(wp));
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(s, &p);
            RECT r;
            GetClientRect(s, &r);
            int n = LOWORD(wp) == IDC_CC_GRID ? 48 : 16, rows = n / 8;
            for (int i = 0; i < n; i++) {
                RECT cr;
                cell(&r, 8, rows, i, &cr);
                InflateRect(&cr, 2, 2);
                if (PtInRect(&cr, p)) {
                    c->cur = LOWORD(wp) == IDC_CC_GRID ? basic[i] : c->c->lpCustColors[i];
                    if (LOWORD(wp) == IDC_CC_CUSTOM)
                        c->next_custom = i;
                    busy = 1;
                    cc_show(d, c);
                    busy = 0;
                    if (HIWORD(wp) == STN_DBLCLK)
                        SendMessageA(d, WM_COMMAND, IDOK, 0);
                    break;
                }
            }
            return TRUE;
        }
        case IDC_CC_R:
        case IDC_CC_G:
        case IDC_CC_B:
            if (HIWORD(wp) == EN_CHANGE && !busy) {
                int r = (int)GetDlgItemInt(d, IDC_CC_R, NULL, FALSE);
                int g = (int)GetDlgItemInt(d, IDC_CC_G, NULL, FALSE);
                int b = (int)GetDlgItemInt(d, IDC_CC_B, NULL, FALSE);
                c->cur = RGB(imin(r, 255), imin(g, 255), imin(b, 255));
                InvalidateRect(GetDlgItem(d, IDC_CC_SAMPLE), NULL, FALSE);
            }
            return TRUE;
        case IDC_CC_ADD:
            c->c->lpCustColors[c->next_custom] = c->cur;
            c->next_custom = (c->next_custom + 1) % 16;
            InvalidateRect(GetDlgItem(d, IDC_CC_CUSTOM), NULL, FALSE);
            return TRUE;
        case IDOK:
            c->c->rgbResult = c->cur;
            EndDialog(d, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI ChooseColorA(LPCHOOSECOLORA cc)
{
    cd_error(0);
    if (!cc || cc->lStructSize < sizeof *cc || !cc->lpCustColors) {
        cd_error(CDERR_STRUCTSIZE);
        return FALSE;
    }
    struct cc c = { cc, (cc->Flags & CC_RGBINIT) ? cc->rgbResult : RGB(0, 0, 0), 0 };
    return DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(IDD_COLOR), cc->hwndOwner, cc_proc, (LPARAM)&c) == 1;
}

/* ----------------------------------------------------------- ChooseFont */

struct cf {
    CHOOSEFONTA *f;
    LOGFONTA lf;
    int pt;                 /* points */
    HFONT sample;
};

static int CALLBACK add_face(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    HWND c = (HWND)lp;
    if (SendMessageA(c, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)lf->lfFaceName) < 0)
        SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)lf->lfFaceName);
    return 1;
}

static void cf_update(HWND d, struct cf *c)
{
    char t[LF_FACESIZE];
    HWND face = GetDlgItem(d, IDC_CF_FACE);
    int i = (int)SendMessageA(face, CB_GETCURSEL, 0, 0);
    if (i >= 0) {
        SendMessageA(face, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
        strncpy_(c->lf.lfFaceName, t, LF_FACESIZE);
    }
    int st = (int)SendDlgItemMessageA(d, IDC_CF_STYLE, CB_GETCURSEL, 0, 0);
    c->lf.lfWeight = (st == 2 || st == 3) ? FW_BOLD : FW_NORMAL;
    c->lf.lfItalic = (st == 1 || st == 3);
    char sz[16];
    GetDlgItemTextA(d, IDC_CF_SIZE, sz, sizeof sz);
    int pt = 0;
    for (char *p = sz; *p >= '0' && *p <= '9'; p++)
        pt = pt * 10 + (*p - '0');
    if (pt > 0 && pt < 1000)
        c->pt = pt;
    c->lf.lfUnderline = IsDlgButtonChecked(d, IDC_CF_UNDER) == BST_CHECKED;
    c->lf.lfStrikeOut = IsDlgButtonChecked(d, IDC_CF_STRIKE) == BST_CHECKED;
    HDC dc = GetDC(d);
    c->lf.lfHeight = -MulDiv(c->pt, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(d, dc);
    if (c->sample)
        DeleteObject(c->sample);
    c->sample = CreateFontIndirectA(&c->lf);
    InvalidateRect(GetDlgItem(d, IDC_CF_SAMPLE), NULL, TRUE);
}

static INT_PTR CALLBACK cf_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct cf *c = (struct cf *)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG: {
        c = (struct cf *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)c);
        HWND face = GetDlgItem(d, IDC_CF_FACE);
        HDC dc = GetDC(d);
        EnumFontFamiliesA(dc, NULL, add_face, (LPARAM)face);
        ReleaseDC(d, dc);
        int i = c->lf.lfFaceName[0] ? (int)SendMessageA(face, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)c->lf.lfFaceName) : 0;
        SendMessageA(face, CB_SETCURSEL, (WPARAM)(i < 0 ? 0 : i), 0);
        static const char *styles[4] = { "Regular", "Italic", "Bold", "Bold Italic" };
        for (int k = 0; k < 4; k++)
            SendDlgItemMessageA(d, IDC_CF_STYLE, CB_ADDSTRING, 0, (LPARAM)styles[k]);
        SendDlgItemMessageA(d, IDC_CF_STYLE, CB_SETCURSEL,
                            (WPARAM)((c->lf.lfWeight >= FW_BOLD ? 2 : 0) + (c->lf.lfItalic ? 1 : 0)), 0);
        static const int sizes[] = { 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72 };
        for (unsigned k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
            char t[8];
            snprintf_(t, sizeof t, "%d", sizes[k]);
            SendDlgItemMessageA(d, IDC_CF_SIZE, CB_ADDSTRING, 0, (LPARAM)t);
        }
        SetDlgItemInt(d, IDC_CF_SIZE, (UINT)c->pt, FALSE);
        CheckDlgButton(d, IDC_CF_UNDER, c->lf.lfUnderline ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(d, IDC_CF_STRIKE, c->lf.lfStrikeOut ? BST_CHECKED : BST_UNCHECKED);
        if (!(c->f->Flags & CF_EFFECTS)) {
            ShowWindow(GetDlgItem(d, IDC_CF_UNDER), SW_HIDE);
            ShowWindow(GetDlgItem(d, IDC_CF_STRIKE), SW_HIDE);
        }
        cf_update(d, c);
        return TRUE;
    }
    case WM_DRAWITEM:
        if (wp == IDC_CF_SAMPLE) {
            DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
            RECT r = di->rcItem;
            FillRect(di->hDC, &r, GetSysColorBrush(COLOR_WINDOW));
            DrawEdge(di->hDC, &r, EDGE_SUNKEN, BF_RECT);
            HGDIOBJ o = SelectObject(di->hDC, c->sample);
            SetBkMode(di->hDC, TRANSPARENT);
            SetTextColor(di->hDC, (c->f->Flags & CF_EFFECTS) ? c->f->rgbColors : RGB(0, 0, 0));
            DrawTextA(di->hDC, "AaBbYyZz", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(di->hDC, o);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_CF_FACE: case IDC_CF_STYLE: case IDC_CF_SIZE:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                if (LOWORD(wp) == IDC_CF_SIZE) {
                    char t[16];
                    int i = (int)SendDlgItemMessageA(d, IDC_CF_SIZE, CB_GETCURSEL, 0, 0);
                    SendDlgItemMessageA(d, IDC_CF_SIZE, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
                    SetDlgItemTextA(d, IDC_CF_SIZE, t);
                }
                cf_update(d, c);
            } else if (HIWORD(wp) == CBN_EDITCHANGE) {
                cf_update(d, c);
            }
            return TRUE;
        case IDC_CF_UNDER: case IDC_CF_STRIKE:
            cf_update(d, c);
            return TRUE;
        case IDOK:
            cf_update(d, c);
            EndDialog(d, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        if (c && c->sample) {
            DeleteObject(c->sample);
            c->sample = NULL;
        }
        break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI ChooseFontA(LPCHOOSEFONTA f)
{
    cd_error(0);
    if (!f || f->lStructSize < sizeof *f || !f->lpLogFont) {
        cd_error(CDERR_STRUCTSIZE);
        return FALSE;
    }
    struct cf c;
    memset(&c, 0, sizeof c);
    c.f = f;
    if (f->Flags & CF_INITTOLOGFONTSTRUCT)
        c.lf = *f->lpLogFont;
    else
        strncpy_(c.lf.lfFaceName, "MS Sans Serif", LF_FACESIZE);
    c.pt = f->iPointSize ? f->iPointSize / 10 : 10;
    if ((f->Flags & CF_INITTOLOGFONTSTRUCT) && c.lf.lfHeight) {
        HDC dc = GetDC(NULL);
        c.pt = MulDiv(iabs(c.lf.lfHeight), 72, GetDeviceCaps(dc, LOGPIXELSY));
        ReleaseDC(NULL, dc);
    }
    if (c.pt <= 0)
        c.pt = 10;
    c.lf.lfCharSet = DEFAULT_CHARSET;
    if (DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(IDD_FONT), f->hwndOwner, cf_proc, (LPARAM)&c) != 1)
        return FALSE;
    *f->lpLogFont = c.lf;
    f->iPointSize = c.pt * 10;
    f->nFontType = (WORD)(SCREEN_FONTTYPE | (c.lf.lfWeight >= FW_BOLD ? BOLD_FONTTYPE : REGULAR_FONTTYPE) |
                          (c.lf.lfItalic ? ITALIC_FONTTYPE : 0));
    return TRUE;
}
