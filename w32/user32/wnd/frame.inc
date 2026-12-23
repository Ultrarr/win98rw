/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------- non-client area */

/* the buttons at the right of the title bar. "?" (WS_EX_CONTEXTHELP) is only
 * there when the window has neither of the other two and is no tool window. */
struct caps { RECT close, max, min, help; };
static int has_help(struct wnd *w)
{
    return (w->exstyle & (WS_EX_CONTEXTHELP | WS_EX_TOOLWINDOW)) == WS_EX_CONTEXTHELP && (w->style & WS_SYSMENU) &&
           !(w->style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX));
}

static void caption_buttons(struct wnd *w, struct caps *c)
{
    int b = border_w(w), small = (w->exstyle & WS_EX_TOOLWINDOW) != 0;
    int bw = GetSystemMetrics(small ? SM_CXSMSIZE : SM_CXSIZE) - 2, bh = GetSystemMetrics(small ? SM_CYSMSIZE : SM_CYSIZE) - 4;
    int right = w->wr.right - w->wr.left - b - 2, top = b + 2;
    rc_set(&c->close, right - bw, top, right, top + bh);
    rc_set(&c->max, 0, 0, 0, 0);
    c->min = c->help = c->max;
    if (w->style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) {
        rc_set(&c->max, c->close.left - 2 - bw, top, c->close.left - 2, top + bh);
        rc_set(&c->min, c->max.left - bw, top, c->max.left, top + bh);
    } else if (has_help(w))
        rc_set(&c->help, c->close.left - 2 - bw, top, c->close.left - 2, top + bh);
}

/* where the leftmost of them begins */
static int buttons_left(const struct caps *c)
{
    return !rc_empty(&c->min) ? c->min.left : !rc_empty(&c->help) ? c->help.left : c->close.left;
}

/* the small icon at the left of the title bar, as in Windows 98 SE: the
 * window's own (WM_SETICON), else its class's, else the generic one. A
 * window with a modal frame shows only its own; a tool window has none. */
static HICON caption_icon(struct wnd *w)
{
    if (!(w->style & WS_SYSMENU) || (w->exstyle & WS_EX_TOOLWINDOW))
        return NULL;
    HICON h = w->icon[0] ? w->icon[0] : w->icon[1];
    if (h || (w->exstyle & WS_EX_DLGMODALFRAME))
        return h;
    h = w->cls->wc.hIconSm ? w->cls->wc.hIconSm : w->cls->wc.hIcon;
    if (!h && !ISCHILD(w))
        h = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    return h;
}

/* the icon of a maximized MDI child in the frame's menu bar: always one */
HICON mdi_icon(struct wnd *w)
{
    HICON h = w->icon[0] ? w->icon[0] : w->icon[1] ? w->icon[1] : w->cls->wc.hIconSm ? w->cls->wc.hIconSm : w->cls->wc.hIcon;
    return h ? h : LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
}

static void caption_icon_rect(struct wnd *w, RECT *r)
{
    int b = border_w(w), n = GetSystemMetrics(SM_CXSMICON), y = b + (cap_h(w) - 1 - n) / 2;
    rc_set(r, b + 1, y, b + 1 + n, y + n);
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
    int size = imin(r->right - r->left, r->bottom - r->top + 2);
    int n = size < 14 ? 5 : size < 20 ? (kind == TITLE_CLOSE ? 7 : 9) : (size * 9 / 16) | 1;  /* rows; 5: a tool window's */
    int x = r->left + (r->right - r->left - (kind == TITLE_CLOSE ? n + 1 : n)) / 2, y = r->top + (r->bottom - r->top - n) / 2;
    if (kind == TITLE_CLOSE) {                    /* close: an x two pixels thick */
        for (int i = 0; i < n; i++) {
            dot(dc, x + i, y + i, 2, 1, ink);
            if (i != n / 2)
                dot(dc, x + n - 1 - i, y + i, 2, 1, ink);
        }
    } else if (kind == TITLE_MAX) {             /* maximize */
        RECT b; rc_set(&b, x, y, x + n, y + n);
        FrameRect(dc, &b, ink);
        dot(dc, x, y + 1, n, 1, ink);
    } else if (kind == TITLE_MIN) {             /* minimize */
        dot(dc, x + 1, y + n - 2, n - 3, 2, ink);
    } else if (kind == TITLE_HELP) {    /* a question mark, in ninths of the sign */
        static const u8 bars[][4] = {   /* column, row, width, height */
            { 3, 0, 4, 1 }, { 2, 1, 2, 2 }, { 6, 1, 2, 2 }, { 5, 3, 2, 1 }, { 4, 4, 2, 2 }, { 4, 7, 2, 2 },
        };
        for (unsigned i = 0; i < sizeof bars / sizeof *bars; i++) {
            const u8 *b = bars[i];
            int l = b[0] * n / 9, t = b[1] * n / 9;
            dot(dc, x + l, y + t, imax((b[0] + b[2]) * n / 9 - l, 1), imax((b[1] + b[3]) * n / 9 - t, 1), ink);
        }
    } else {                            /* restore: a window behind another */
        int s = n * 2 / 3;
        RECT b; rc_set(&b, x + 2, y, x + 2 + s, y + s);
        FrameRect(dc, &b, ink);
        dot(dc, x + 2, y + 1, s, 1, ink);
        rc_set(&b, x, y + n / 3, x + s, y + n / 3 + s);
        FillRect(dc, &b, ground);
        FrameRect(dc, &b, ink);
        dot(dc, x, y + n / 3 + 1, s, 1, ink);
    }
}

/* a title button with its sign, greyed when it does nothing; its light edge
 * is the outer one. Held down it is sunken and the sign moves by a pixel. */
void title_button(HDC dc, const RECT *r, int kind, int works, int down)
{
    RECT f = *r;
    if (down) {
        FillRect(dc, &f, sysbrush(COLOR_BTNFACE));
        int W_ = f.right - f.left, H_ = f.bottom - f.top;
        dot(dc, f.left, f.bottom - 1, W_, 1, sysbrush(COLOR_BTNHIGHLIGHT));
        dot(dc, f.right - 1, f.top, 1, H_, sysbrush(COLOR_BTNHIGHLIGHT));
        dot(dc, f.left, f.top, W_ - 1, 1, sysbrush(COLOR_3DDKSHADOW));
        dot(dc, f.left, f.top, 1, H_ - 1, sysbrush(COLOR_3DDKSHADOW));
        dot(dc, f.left + 1, f.bottom - 2, W_ - 2, 1, sysbrush(COLOR_3DLIGHT));
        dot(dc, f.right - 2, f.top + 1, 1, H_ - 2, sysbrush(COLOR_3DLIGHT));
        dot(dc, f.left + 1, f.top + 1, W_ - 3, 1, sysbrush(COLOR_BTNSHADOW));
        dot(dc, f.left + 1, f.top + 1, 1, H_ - 3, sysbrush(COLOR_BTNSHADOW));
        OffsetRect(&f, 1, 1);
        title_sign(dc, &f, kind, sysbrush(COLOR_BTNFACE), GetStockObject(BLACK_BRUSH));
        return;
    }
    /* one on the other: five calls of GDI32, not the nine of a face and its
     * edges; a window has up to four of these buttons */
    int cx = f.right - f.left, cy = f.bottom - f.top;
    dot(dc, f.left, f.top, cx, cy, sysbrush(COLOR_3DDKSHADOW));
    dot(dc, f.left, f.top, cx - 1, cy - 1, sysbrush(COLOR_BTNHIGHLIGHT));
    dot(dc, f.left + 1, f.top + 1, cx - 2, cy - 2, sysbrush(COLOR_BTNSHADOW));
    dot(dc, f.left + 1, f.top + 1, cx - 3, cy - 3, sysbrush(COLOR_3DLIGHT));
    dot(dc, f.left + 2, f.top + 2, cx - 4, cy - 4, sysbrush(COLOR_BTNFACE));
    if (!works) {
        rc_off(&f, 1, 1);
        title_sign(dc, &f, kind, sysbrush(COLOR_BTNFACE), sysbrush(COLOR_BTNHIGHLIGHT));
    }
    title_sign(dc, r, kind, sysbrush(COLOR_BTNFACE), works ? GetStockObject(BLACK_BRUSH) : sysbrush(COLOR_BTNSHADOW));
}

/* WM_NCPAINT, with the part of the frame to draw (screen coordinates) or
 * NULL for all of it. USER32's own procedures have nothing to do for a
 * window without a frame. */
static int nc_hears(struct wnd *w)
{
    return w != desktop && !PARKED(w) && visible_chain(w) && (IS_PRIVATE(w->proc) || !EqualRect(&w->wr, &w->cr));
}

static void nc_send(struct wnd *w, HRGN part)
{
    w->need_nc = 0;
    if (nc_hears(w))
        SendMessageA(w->h, WM_NCPAINT, part ? (WPARAM)part : 1, 0);
}

void nc_paint(struct wnd *w) { nc_send(w, NULL); }

/* the caption: as the window is, or as WM_NCACTIVATE says (that draws only
 * the caption) */
enum caption { CAP_AS_IS, CAP_ACTIVE, CAP_INACTIVE };
static void nc_draw_all(struct wnd *w, enum caption as, const char *title)
{
    HDC dc = dc_cache_for(w, WHOLE_WINDOW);
    gdi_cursor(mouse_x, mouse_y, 0);
    RECT c = w->cr;
    rc_off(&c, -w->wr.left, -w->wr.top);
    ExcludeClipRect(dc, c.left, c.top, c.right, c.bottom);
    RECT r;
    rc_set(&r, 0, 0, w->wr.right - w->wr.left, w->wr.bottom - w->wr.top);
    int b = border_w(w);
    int raised = w->iconic || (w->exstyle & WS_EX_WINDOWEDGE);
    int whole = as == CAP_AS_IS;
    if (!whole) {
        InflateRect(&r, -b, -b);
        b = 0;
    } else if (raised) {
        draw_edge(dc, &r, EDGE_RAISED, BF_RECT | BF_ADJUST);
        b -= 2;
    } else if (w->exstyle & WS_EX_STATICEDGE) {
        draw_edge(dc, &r, BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
        b--;
    }
    for (; b > 0; b--) {                /* the sizing border, the border line */
        int line = b == 1 && !raised && ((w->style & (WS_BORDER | WS_DLGFRAME)) || (w->exstyle & WS_EX_DLGMODALFRAME));
        FrameRect(dc, &r, line ? GetStockObject(BLACK_BRUSH) : sysbrush(COLOR_BTNFACE));
        InflateRect(&r, -1, -1);
    }
    if (w->iconic || has_caption(w)) {
        RECT cap = r;
        cap.bottom = cap.top + cap_h(w) - 1;
        int act = !whole ? as == CAP_ACTIVE : (w == active_w || (ISCHILD(w) && !w->iconic)) != w->flashed;
        if (!whole || !w->nc_only)      /* a part of the title bar may still show the other state */
            w->cap_on = act;
        HBRUSH ground = sysbrush(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
        struct caps bt;
        caption_buttons(w, &bt);
        RECT cl = bt.close;
        int buttons = whole && (w->style & WS_SYSMENU);
        if (whole || !(w->style & WS_SYSMENU)) {
            FillRect(dc, &cap, ground);
        } else {                        /* around the buttons: they stay as they are */
            int left = buttons_left(&bt);
            dot(dc, cap.left, cap.top, left - cap.left, cap.bottom - cap.top, ground);
            dot(dc, left, cap.top, cap.right - left, cl.top - cap.top, ground);
            dot(dc, left, cl.bottom, cap.right - left, cap.bottom - cl.bottom, ground);
            dot(dc, cl.right, cl.top, cap.right - cl.right, cl.bottom - cl.top, ground);
            if (left < cl.left)
                dot(dc, cl.left - 2, cl.top, 2, cl.bottom - cl.top, ground);
        }
        if (whole) {
            RECT line = cap;
            line.top = cap.bottom; line.bottom = line.top + 1;
            FillRect(dc, &line, sysbrush(COLOR_BTNFACE));
        }
        HFONT of = SelectObject(dc, caption_font((w->exstyle & WS_EX_TOOLWINDOW) != 0));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, syscolor(act ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT));
        RECT tr = cap;
        tr.left += 3;
        HICON ic = caption_icon(w);
        if (ic) {
            RECT ir;
            caption_icon_rect(w, &ir);
            DrawIconEx(dc, ir.left, ir.top, ic, ir.right - ir.left, ir.bottom - ir.top, 0, NULL, DI_NORMAL);
            tr.left = ir.right + 2;
        }
        tr.right = (w->style & WS_SYSMENU) ? buttons_left(&bt) - 2 : cap.right;
        DrawTextA(dc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        if (buttons) {
            title_button(dc, &cl, TITLE_CLOSE, !sysmenu_no_close(w->h), 0);
            if (!rc_empty(&bt.help))
                title_button(dc, &bt.help, TITLE_HELP, 1, 0);
            if (!rc_empty(&bt.max)) {       /* both are there when the window has one of them */
                title_button(dc, &bt.max, (w->style & WS_MAXIMIZE) ? TITLE_RESTORE : TITLE_MAX, (w->style & WS_MAXIMIZEBOX) != 0, 0);
                title_button(dc, &bt.min, w->iconic ? TITLE_RESTORE : TITLE_MIN, (w->style & WS_MINIMIZEBOX) != 0, 0);
            }
        }
        r.top = cap.bottom + 1;
    }
    if (w->iconic || !whole) {
        DeleteDC(dc);
        return;
    }
    int mh = menu_bar_height(w, r.right - r.left);
    if (mh) {
        RECT mb = r;
        mb.bottom = mb.top + mh - 1;
        menu_bar_draw(w, dc, &mb);
        dot(dc, mb.left, mb.bottom, mb.right - mb.left, 1, sysbrush(COLOR_BTNFACE));    /* the line below it */
        r.top += mh;
    }
    if (w->exstyle & WS_EX_CLIENTEDGE) {
        RECT e = c;
        InflateRect(&e, 2, 2);
        if (w->style & WS_VSCROLL) e.right += GetSystemMetrics(SM_CXVSCROLL);
        if (w->style & WS_HSCROLL) e.bottom += GetSystemMetrics(SM_CYHSCROLL);
        draw_edge(dc, &e, EDGE_SUNKEN, BF_RECT);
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

/* the frame with its menu and scroll bars; part (screen coordinates): only
 * that of it, NULL: all */
static void nc_draw(struct wnd *w, HRGN part, enum caption as)
{
    HWND h = w->h;
    char title[256];
    const char *text = w->text;
    /* the window says what its title is, each time it is drawn */
    if ((w->iconic || has_caption(w)) && IS_PRIVATE(w->proc) && w->tid == MET()) {
        title[0] = 0;
        SendMessageA(h, WM_GETTEXT, sizeof title - 1, (LPARAM)title);
        if (!(w = W(h)))
            return;
        text = title;
    }
    struct rl in, *was = w->nc_only;
    if (part && (in.n = gdi_rgn_rects(part, in.r, RL_MAX)) >= 0 && in.n <= RL_MAX)
        w->nc_only = &in;
    else
        w->nc_only = NULL;
    nc_draw_all(w, as, text);
    if ((w = W(h)) != NULL)
        w->nc_only = was;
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
    if ((w->style & WS_THICKFRAME) && !(w->style & WS_MAXIMIZE) && !w->iconic) {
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
    if ((w->iconic || has_caption(w)) && ly >= b && ly < b + cap_h(w)) {
        /* cells as high as the bar, side by side from the border on: more
         * than the buttons drawn in them */
        int cell = GetSystemMetrics(w->exstyle & WS_EX_TOOLWINDOW ? SM_CXSMSIZE : SM_CXSIZE), from_right = W_ - b - 1 - lx;
        if (lx < b || from_right < 0)
            return HTBORDER;
        if (w->style & WS_SYSMENU) {
            if (lx < b + cell && !(w->exstyle & (WS_EX_DLGMODALFRAME | WS_EX_TOOLWINDOW))) return HTSYSMENU;
            if (from_right < cell) return HTCLOSE;
            int more = (w->style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) != 0;
            if (from_right < 2 * cell && (more || has_help(w))) return more ? HTMAXBUTTON : HTHELP;
            if (from_right < 3 * cell && more) return HTMINBUTTON;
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
