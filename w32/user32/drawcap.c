/* USER32.DLL for win98rw: title bars and menu bars drawn into any DC, for
 * programs that draw their own frame: DrawCaption, DrawCaptionTempA and
 * DrawMenuBarTemp (menu.c has the menu's part). The places and the
 * results are Windows 98 SE's (APIPROBE, group user, part captions).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* from one colour to another, column by column */
static void slide(HDC dc, const RECT *r, COLORREF a, COLORREF b)
{
    int n = r->right - r->left;
    for (int x = 0; x < n; x++) {
        COLORREF c = 0;
        for (int s = 0; s < 24; s += 8) {
            int from = (int)(a >> s & 255), to = (int)(b >> s & 255);
            c |= (COLORREF)(from + (to - from) * x / n) << s;
        }
        SetBkColor(dc, c);
        RECT col = { r->left + x, r->top, r->left + x + 1, r->bottom };
        ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &col, NULL, 0, NULL);
    }
}

/* the pressed look of an active button on the taskbar: every other pixel */
static HBRUSH dither(void)
{
    static const WORD bits[8] = { 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA };
    HBITMAP m = CreateBitmap(8, 8, 1, 1, bits);
    HBRUSH b = CreatePatternBrush(m);
    DeleteObject(m);
    return b;
}

static BOOL draw(HDC dc, const RECT *rc, HFONT font, HICON ic, LPCSTR text, int bare, UINT f)
{
    if (!dc || !rc)
        return FALSE;
    int act = (f & DC_ACTIVE) != 0, small = (f & DC_SMALLCAP) != 0;
    if (small)
        f &= ~(UINT)DC_ICON;
    if (!(f & (DC_ICON | DC_TEXT)))
        return TRUE;                    /* nothing asked for */
    RECT r = *rc, side;                 /* side: the square of the icon, there or not */
    int h = r.bottom - r.top;
    side = r;
    side.right = r.left + (small || bare ? 0 : h);
    RECT ground = r;
    if (!(f & DC_ICON))
        ground.left = side.right;
    else if (!(f & DC_TEXT) && !bare)
        ground.right = side.right;
    int obk = GetBkMode(dc);
    COLORREF ob = GetBkColor(dc), of = GetTextColor(dc);
    if ((f & DC_INBUTTON) && act) {
        HBRUSH b = dither();
        SetTextColor(dc, syscolor(COLOR_BTNFACE));
        SetBkColor(dc, syscolor(COLOR_BTNHIGHLIGHT));
        FillRect(dc, &ground, b);
        DeleteObject(b);
    } else if (f & DC_INBUTTON)
        FillRect(dc, &ground, sysbrush(COLOR_BTNFACE));
    else if (f & DC_GRADIENT) {
        COLORREF from = syscolor(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
        RECT s = ground;
        s.right = imin(ground.right, imax(ground.left, side.right));
        HBRUSH b = CreateSolidBrush(from);
        FillRect(dc, &s, b);
        DeleteObject(b);
        s.left = s.right;
        s.right = ground.right;
        slide(dc, &s, from, syscolor(act ? COLOR_GRADIENTACTIVECAPTION : COLOR_GRADIENTINACTIVECAPTION));
    } else
        FillRect(dc, &ground, sysbrush(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION));
    BOOL ok = TRUE;
    if ((f & DC_ICON) && ic && !bare) {
        int n = GetSystemMetrics(SM_CXSMICON), off = (h - n) / 2;
        DrawIconEx(dc, r.left + off, r.top + off, ic, n, n, 0, NULL, DI_NORMAL);
    }
    if ((f & DC_TEXT) && text) {
        RECT t = r;
        t.left = side.right + (side.right > r.left ? 1 : 2);
        t.right -= 2;
        HGDIOBJ o = SelectObject(dc, font ? font : caption_font(small));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, syscolor(f & DC_INBUTTON ? COLOR_BTNTEXT : act ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT));
        if (t.right <= t.left)
            ok = FALSE;                 /* no place for it */
        else
            DrawTextA(dc, text, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, o);
    }
    SetBkMode(dc, obk);
    SetBkColor(dc, ob);
    SetTextColor(dc, of);
    return ok;
}

EXPORT_TURN BOOL WINAPI DrawCaption(HWND h, HDC dc, const RECT *r, UINT f)
{
    USER_TURN;
    struct wnd *w = W(h);
    return draw(dc, r, NULL, w ? mdi_icon(w) : NULL, w ? w->text : NULL, !w, f);
}

/* the same with a font, an icon or a text of the caller's */
EXPORT_TURN BOOL WINAPI DrawCaptionTempA(HWND h, HDC dc, const RECT *r, HFONT font, HICON ic, LPCSTR text, UINT f)
{
    USER_TURN;
    struct wnd *w = W(h);
    return draw(dc, r, font, ic ? ic : w ? mdi_icon(w) : NULL, text ? text : w ? w->text : NULL, !w && !ic, f);
}
