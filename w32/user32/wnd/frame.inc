/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------- non-client area */

static void caption_buttons(struct wnd *w, RECT *close, RECT *max, RECT *min)
{
    int b = border_w(w), ch = cap_h(w);
    int bw = ch - 2, bh = ch - 4;
    int right = w->wr.right - w->wr.left - b - 2, top = b + 2;
    rc_set(close, right - bw, top, right, top + bh);
    rc_set(max, 0, 0, 0, 0);
    rc_set(min, 0, 0, 0, 0);
    if (w->style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) {
        rc_set(max, close->left - 2 - bw, top, close->left - 2, top + bh);
        rc_set(min, max->left - bw, top, max->left, top + bh);
    }
}

/* the small icon at the left of the title bar, as in Windows 98: the
 * window's own (WM_SETICON), else its class's; a main window without one
 * gets the generic program icon. Dialogs with a modal frame and tool
 * windows have none. */
static HICON caption_icon(struct wnd *w)
{
    if (!(w->style & WS_SYSMENU) || (w->exstyle & (WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW)))
        return NULL;
    HICON h = w->icon[0] ? w->icon[0] : w->icon[1] ? w->icon[1] : w->cls->wc.hIconSm ? w->cls->wc.hIconSm : w->cls->wc.hIcon;
    if (!h && !(w->style & WS_CHILD) && (w->style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) &&
        w->cls->wc.lpfnWndProc != DefDlgProcA)
        h = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    return h;
}

static void caption_icon_rect(struct wnd *w, RECT *r)
{
    int b = border_w(w);
    rc_set(r, b + 1, b + (cap_h(w) - 1 - 16) / 2, b + 17, b + (cap_h(w) - 1 - 16) / 2 + 16);
}

static void dot(HDC dc, int x, int y, int cx, int cy, HBRUSH b)
{
    RECT r;
    rc_set(&r, x, y, x + cx, y + cy);
    FillRect(dc, &r, b);
}

/* The signs on the title buttons, of rectangles: the first window after a
 * cold start would read GDI32's line drawing from the disk for them */
void title_sign(HDC dc, const RECT *r, int kind, HBRUSH ground, HBRUSH ink)
{
    int x = r->left + (r->right - r->left - 8) / 2, y = r->top + (r->bottom - r->top - 7) / 2;
    if (kind == 0) {                    /* close: an x two pixels thick */
        for (int i = 0; i < 7; i++) {
            dot(dc, x + i, y + i, 2, 1, ink);
            if (i != 3)
                dot(dc, x + 6 - i, y + i, 2, 1, ink);
        }
    } else if (kind == 1) {             /* maximize */
        RECT b; rc_set(&b, x, y, x + 9, y + 8);
        FrameRect(dc, &b, ink);
        dot(dc, x, y + 1, 9, 1, ink);
    } else if (kind == 2) {             /* minimize */
        dot(dc, x + 1, y + 5, 6, 2, ink);
    } else {                            /* restore */
        RECT b; rc_set(&b, x + 2, y, x + 9, y + 5);
        FrameRect(dc, &b, ink);
        rc_set(&b, x, y + 3, x + 7, y + 8);
        FillRect(dc, &b, ground);
        FrameRect(dc, &b, ink);
    }
}

static void glyph(HDC dc, const RECT *r, int kind, HBRUSH ink) { title_sign(dc, r, kind, sysbrush(COLOR_BTNFACE), ink); }

void nc_paint(struct wnd *w)
{
    w->need_nc = 0;
    if (w == desktop || !visible_chain(w))
        return;
    if (w->wr.left == w->cr.left && w->wr.top == w->cr.top && w->wr.right == w->cr.right && w->wr.bottom == w->cr.bottom)
        return;
    if (SendMessageA(w->h, WM_NCPAINT, 1, 0) == 0)
        return;
}

static struct wnd *nc_as_active, *nc_as_inactive;   /* WM_NCACTIVATE draws it so */
static void nc_draw(struct wnd *w)
{
    HDC dc = dc_for(w, 0, NULL);
    gdi_cursor(mouse_x, mouse_y, 0);
    RECT c = w->cr;
    rc_off(&c, -w->wr.left, -w->wr.top);
    ExcludeClipRect(dc, c.left, c.top, c.right, c.bottom);
    RECT r;
    rc_set(&r, 0, 0, w->wr.right - w->wr.left, w->wr.bottom - w->wr.top);
    int b = border_w(w);
    if (b >= 3) {
        draw_edge(dc, &r, EDGE_RAISED, BF_RECT | BF_ADJUST);
        for (int i = 2; i < b; i++) {
            FrameRect(dc, &r, sysbrush(COLOR_BTNFACE));
            InflateRect(&r, -1, -1);
        }
    } else if (b == 1) {
        FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
        InflateRect(&r, -1, -1);
    }
    if (has_caption(w)) {
        RECT cap = r;
        cap.bottom = cap.top + cap_h(w) - 1;
        int act = nc_as_active == w ? 1 : nc_as_inactive == w ? 0 : w == active_w || (w->style & WS_CHILD);
        FillRect(dc, &cap, sysbrush(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION));
        RECT line = cap;
        line.top = cap.bottom; line.bottom = line.top + 1;
        FillRect(dc, &line, sysbrush(COLOR_BTNFACE));
        RECT cl, mx, mn;
        caption_buttons(w, &cl, &mx, &mn);
        HFONT of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, syscolor(act ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT));
        RECT tr = cap;
        tr.left += 3;
        HICON ic = caption_icon(w);
        if (ic) {
            RECT ir;
            caption_icon_rect(w, &ir);
            DrawIconEx(dc, ir.left, ir.top, ic, 16, 16, 0, NULL, DI_NORMAL);
            tr.left = ir.right + 2;
        }
        tr.right = (w->style & WS_SYSMENU) ? (rc_empty(&mn) ? cl.left : mn.left) - 2 : cap.right;
        DrawTextA(dc, w->text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        if (w->style & WS_SYSMENU) {
            draw_button_face(dc, &cl, 0, 0);
            if (sysmenu_no_close(w->h)) {
                RECT lit = cl;
                rc_off(&lit, 1, 1);
                glyph(dc, &lit, 0, sysbrush(COLOR_BTNHIGHLIGHT));
                glyph(dc, &cl, 0, sysbrush(COLOR_BTNSHADOW));
            } else
                glyph(dc, &cl, 0, GetStockObject(BLACK_BRUSH));
            if (!rc_empty(&mx)) {
                draw_button_face(dc, &mx, 0, 0);
                glyph(dc, &mx, (w->style & WS_MAXIMIZE) ? 3 : 1, GetStockObject(BLACK_BRUSH));
                draw_button_face(dc, &mn, 0, 0);
                glyph(dc, &mn, 2, GetStockObject(BLACK_BRUSH));
            }
        }
        r.top = cap.bottom + 1;
    }
    int mh = menu_bar_height(w, r.right - r.left);
    if (mh) {
        RECT mb = r;
        mb.bottom = mb.top + mh - 1;
        menu_bar_draw(w, dc, &mb);
        r.top += mh;
    }
    if (w->exstyle & WS_EX_CLIENTEDGE) {
        RECT e = c;
        InflateRect(&e, 2, 2);
        if (w->style & WS_VSCROLL) e.right += GetSystemMetrics(SM_CXVSCROLL);
        if (w->style & WS_HSCROLL) e.bottom += GetSystemMetrics(SM_CYHSCROLL);
        draw_edge(dc, &e, EDGE_SUNKEN, BF_RECT);
    } else if (w->exstyle & WS_EX_STATICEDGE) {
        RECT e = c;
        InflateRect(&e, 1, 1);
        draw_edge(dc, &e, BDR_SUNKENOUTER, BF_RECT);
    }
    if (w->style & (WS_VSCROLL | WS_HSCROLL)) {
        RECT sb;
        if ((w->style & WS_VSCROLL) && (w->style & WS_HSCROLL)) {
            rc_set(&sb, c.right, c.bottom, c.right + GetSystemMetrics(SM_CXVSCROLL), c.bottom + GetSystemMetrics(SM_CYHSCROLL));
            FillRect(dc, &sb, sysbrush(COLOR_BTNFACE));
        }
    }
    DeleteDC(dc);
    if (w->style & WS_VSCROLL)
        sb_paint(w, SB_VERT);
    if (w->style & WS_HSCROLL)
        sb_paint(w, SB_HORZ);
}

int hit_test(struct wnd *w, int x, int y)
{
    POINT p = { x, y };
    if (!PtInRect(&w->wr, p))
        return HTNOWHERE;
    if (PtInRect(&w->cr, p))
        return HTCLIENT;
    int lx = x - w->wr.left, ly = y - w->wr.top, b = border_w(w);
    int W_ = w->wr.right - w->wr.left, H_ = w->wr.bottom - w->wr.top;
    if ((w->style & WS_THICKFRAME) && !(w->style & WS_MAXIMIZE)) {
        int l = lx < b, r = lx >= W_ - b, t = ly < b, bt = ly >= H_ - b;
        int cl = lx < 16, cr = lx >= W_ - 16, ct = ly < 16, cb = ly >= H_ - 16;
        if ((t && cl) || (l && ct)) return HTTOPLEFT;
        if ((t && cr) || (r && ct)) return HTTOPRIGHT;
        if ((bt && cl) || (l && cb)) return HTBOTTOMLEFT;
        if ((bt && cr) || (r && cb)) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (bt) return HTBOTTOM;
    }
    if (has_caption(w) && ly >= b && ly < b + cap_h(w)) {
        RECT cl, mx, mn;
        caption_buttons(w, &cl, &mx, &mn);
        POINT q = { lx, ly };
        if (w->style & WS_SYSMENU) {
            RECT ir;
            caption_icon_rect(w, &ir);
            if (PtInRect(&ir, q) && caption_icon(w)) return HTSYSMENU;
            if (PtInRect(&cl, q)) return HTCLOSE;
            if (PtInRect(&mx, q)) return HTMAXBUTTON;
            if (PtInRect(&mn, q)) return HTMINBUTTON;
        }
        return HTCAPTION;
    }
    {
        int mtop = b + (has_caption(w) ? cap_h(w) : 0), mh = menu_bar_height(w, W_ - 2 * b);
        if (mh && ly >= mtop && ly < mtop + mh) return HTMENU;
    }
    if (w->style & WS_VSCROLL && lx >= w->cr.right - w->wr.left) return HTVSCROLL;
    if (w->style & WS_HSCROLL && ly >= w->cr.bottom - w->wr.top) return HTHSCROLL;
    return HTBORDER;
}
