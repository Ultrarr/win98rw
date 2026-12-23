/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c: the picture under a window whose class has CS_SAVEBITS
 * (dialogs, menus, combo lists). It is taken when the window is shown and
 * put back when it is hidden or moves, without WM_PAINT for the windows
 * below. What changed under it meanwhile is noted in bad and painted by its
 * window as usual. When that is was read off Windows 98 SE
 * (docs/testing/win32.md, "The picture under a window"). */

struct save {
    HBITMAP bm;
    RECT rc;                            /* what bm shows, screen coordinates */
    struct rl bad;                      /* the part that is no longer true */
};
static volatile u32 nsaves;             /* GDI32 looks at it: 0, nothing to note */
static int saves_quiet;                 /* USER32 moves pixels itself: no drawing to note */
void saves_hush(int on) { saves_quiet += on ? 1 : -1; }

static void save_drop(struct wnd *w)
{
    if (!w->save)
        return;
    DeleteObject(w->save->bm);
    mem_free(w->save);
    w->save = NULL;
    nsaves--;
    vis_gen++;
}

void saves_drop(void)                   /* the screen has another mode */
{
    for (struct wnd *s = desktop->child; s; s = s->next)
        save_drop(s);
}

static void save_spoil(struct save *v, const RECT *r)
{
    RECT x;
    struct rl l;
    if (!rc_and(&x, r, &v->rc))
        return;
    for (int i = 0; i < v->bad.n; i++)
        if (rc_covers(&v->bad.r[i], &x))
            return;
    unsigned lost = rl_lost;
    rl_set(&l, &x);
    rl_add(&v->bad, &l);
    rl_merge(&v->bad, 0);
    if (rl_lost != lost)
        rl_set(&v->bad, &v->rc);
}

static struct wnd *top_level(struct wnd *w)
{
    while (w->parent && w->parent != desktop)
        w = w->parent;
    return w;
}

/* w, or what is in it, changes in r: that lies under the windows above it.
 * The desktop is under them all. */
static void saves_above(struct wnd *w, const RECT *r)
{
    if (!nsaves)
        return;
    struct wnd *top = top_level(w);
    for (struct wnd *s = desktop->child; s && s != top; s = s->next)
        if (s->save)
            save_spoil(s->save, r);
}

static void saves_above_list(struct wnd *w, const struct rl *l)
{
    if (nsaves)
        for (int i = 0; i < l->n; i++)
            saves_above(w, &l->r[i]);
}

/* w went from l, and what is below has to be painted there. Windows 98 SE
 * takes this for a change under these windows, too. */
static void saves_below(struct wnd *w, const struct rl *l)
{
    for (struct wnd *s = w->next; s; s = s->next)
        for (int i = 0; s->save && i < l->n; i++)
            save_spoil(s->save, &l->r[i]);
}

/* GDI32: something is drawn in r (screen coordinates) through a DC of h
 * (NULL: of the screen). r NULL: could it matter? */
static int WINAPI saves_drawn(HWND h, const RECT *r)
{
    struct wnd *w = h ? W(h) : desktop, *top;
    if (!nsaves || saves_quiet || !w)
        return 0;
    top = top_level(w);
    if (r) {
        RECT x;
        if (w != desktop) {
            x = reach_in(w->parent);
            if (!visible_chain(w) || !rc_and(&x, &x, r) ||
                (client_part(w) != PARENT_AREA && !rc_and(&x, &x, &w->wr)))
                return 0;
            r = &x;
        }
        saves_above(w, r);
        return 1;
    }
    for (struct wnd *s = desktop->child; s && s != top; s = s->next)
        if (s->save)
            return 1;
    return 0;
}

/* the parts of w that wait to be painted are not on the screen yet */
static void save_pending(struct save *v, struct wnd *w)
{
    if (!ISVIS(w) || !rc_meet(&w->wr, &v->rc))
        return;
    if (w->need_nc)
        save_spoil(v, &w->wr);
    const RECT *u = upd_rects(w);
    for (int i = 0; i < w->upd.n; i++) {
        RECT x;
        if (rc_and(&x, &u[i], &w->wr))
            save_spoil(v, &x);
    }
    if (!w->iconic)
        for (struct wnd *c = w->child; c; c = c->next)
            save_pending(v, c);
}

/* A picture must not cost the memory that programs need: what is large
 * takes at most a part of what is free. Else all is painted as usual. */
#define SAVE_SMALL 0x4000
#define SAVE_BYTES(w, h) ((unsigned)((w) * (h)) * (unsigned)((scr_bpp + 7) / 8))
static int save_fits(int w, int h)
{
    unsigned bytes = SAVE_BYTES(w, h);
    MEMORYSTATUS m;
    if (bytes <= SAVE_SMALL)
        return 1;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return bytes <= m.dwAvailPhys / 8;
}

/* What is large has pages of its own: free again as soon as it is gone. */
static HBITMAP save_bitmap(int w, int h)
{
    static HBITMAP (WINAPI *picture)(int, int);
    if (SAVE_BYTES(w, h) > SAVE_SMALL) {
        if (!picture)
            picture = (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_GdiPicture");
        return picture ? picture(w, h) : NULL;
    }
    HDC dc = gdi_screen_dc(desktop->h);
    HBITMAP bm = CreateCompatibleBitmap(dc, w, h);
    DeleteDC(dc);
    return bm;
}

/* the screen's pixels of r to or from bm; only: where, NULL for all of r */
static void save_copy(HBITMAP bm, const RECT *r, const struct rl *only)
{
    int cx = r->right - r->left, cy = r->bottom - r->top;
    saves_quiet++;
    int caret = caret_away(desktop);
    HDC dc = gdi_screen_dc(desktop->h), mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, bm);
    if (only)
        gdi_set_vis(dc, 0, 0, only->r, only->n);
    else
        gdi_set_vis(dc, 0, 0, &desktop->wr, 1);
    gdi_cursor(mouse_x, mouse_y, 0);
    if (only)
        BitBlt(dc, r->left, r->top, cx, cy, mem, 0, 0, SRCCOPY);
    else
        BitBlt(mem, 0, 0, cx, cy, dc, r->left, r->top, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    DeleteDC(dc);
    if (caret)
        caret_back();
    saves_quiet--;
}

/* w is shown; nothing of it is drawn yet */
static void save_take(struct wnd *w)
{
    struct rl v;
    RECT r;
    save_drop(w);
    if (!(w->cls->wc.style & CS_SAVEBITS) || w->parent != desktop || w->iconic || (w->exstyle & WS_EX_TRANSPARENT) ||
        dos_screen || !rc_and(&r, &w->wr, &desktop->wr) || EqualRect(&r, &desktop->wr))
        return;
    vis_region(w, WHOLE_WINDOW, NULL, &v);
    if (v.n != 1 || !EqualRect(&v.r[0], &r) || !save_fits(r.right - r.left, r.bottom - r.top))
        return;                         /* it is covered, or there is no room */
    struct save *s = mem_alloc_raw(sizeof *s);
    if (!s)
        return;
    s->rc = r;
    s->bad.n = 0;
    for (struct wnd *x = w->next; x; x = x->next)
        save_pending(s, x);
    for (int i = 0; i < desktop->upd.n; i++)
        save_spoil(s, &upd_rects(desktop)[i]);
    if (s->bad.n == 1 && EqualRect(&s->bad.r[0], &r))
        s->bm = NULL;                   /* nothing to keep */
    else
        s->bm = save_bitmap(r.right - r.left, r.bottom - r.top);
    if (!s->bm) {
        mem_free(s);
        return;
    }
    save_copy(s->bm, &r, NULL);
    w->save = s;
    nsaves++;
    vis_gen++;
}

/* w no longer covers off: what of it the picture has goes back to the
 * screen and out of off. The picture has served then. */
static void save_back(struct wnd *w, struct rl *off)
{
    struct save *s = w->save;
    struct rl give;
    unsigned lost = rl_lost;
    rl_copy(&give, off);
    rl_and(&give, &s->rc);
    for (int i = 0; i < s->bad.n; i++)
        rl_sub(&give, &s->bad.r[i]);
    if (rl_lost == lost && give.n && !dos_screen) {
        save_copy(s->bm, &s->rc, &give);
        for (int i = 0; i < give.n; i++)
            rl_sub(off, &give.r[i]);
    }
    save_drop(w);
}

/* Some windows moved in the Z order (oz, nz): one that came under a window
 * with a picture is not in it. */
static void saves_order(void)
{
    for (struct wnd *s = desktop->child; s && nsaves; s = s->next)
        for (struct wnd *x = s->next; s->save && x; x = x->next)
            if (x->oz < s->oz && ISVIS(x))
                save_spoil(s->save, &x->wr);
}
