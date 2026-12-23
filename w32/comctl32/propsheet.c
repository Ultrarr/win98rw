/* COMCTL32.DLL for win98rw: property sheets (PropertySheetA and pages).
 *
 * The sheet is a dialog from our resources (IDD_SHEET: a tab control and
 * OK, Cancel, Apply and Help buttons) sized at WM_INITDIALOG to the
 * largest page. Pages are dialogs made from their templates with
 * DS_CONTROL | WS_CHILD, created the first time they are shown, and get
 * the documented PSN_* notifications: SETACTIVE, KILLACTIVE (non-zero
 * keeps the page), APPLY (PSNRET_INVALID* keeps the sheet open), RESET,
 * QUERYCANCEL, HELP. PSM_* messages from the pages are handled as
 * documented for version 4.72. Wizards (PSH_WIZARD) get Back, Next and
 * Finish in place of OK, Cancel and Apply... not here: they show as an
 * ordinary sheet, which is enough for setup screens we do not ship.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"
#include "res.h"

#define MAXPAGES 32
#define PSP_MAGIC 0x50535057
struct _PSP {               /* behind HPROPSHEETPAGE: the caller's page, copied */
    u32 magic;              /* PSP_MAGIC: made by CreatePropertySheetPage */
    int wide;               /* p is a PROPSHEETPAGEW: the same but for its strings */
    char *title;            /* our copy of an ANSI page's title, in p.pszTitle too */
    PROPSHEETPAGEA p;       /* followed by the caller's extra bytes */
};
struct page {
    struct _PSP *hp;
    HWND w;
};
struct sheet {
    PROPSHEETHEADERA h;
    struct page pg[MAXPAGES];
    int n, cur, applied, closed, restart;
    int wide;               /* PropertySheetW's: a page given in place of a handle is Unicode */
    HWND dlg, tab;
    RECT area;              /* where pages go, sheet client coordinates */
    int start;
};

/* --------------------------------------------------------------- pages */

static int is_page(const struct _PSP *h)
{
    return h && !((u32)h & 3) && !IsBadReadPtr(h, sizeof *h) && h->magic == PSP_MAGIC;
}

static struct _PSP *new_page(LPCPROPSHEETPAGEA p, int wide)
{
    if (!p || p->dwSize < PROPSHEETPAGEA_V1_SIZE)
        return NULL;
    unsigned n = p->dwSize > sizeof(PROPSHEETPAGEA) ? p->dwSize : sizeof(PROPSHEETPAGEA);
    struct _PSP *h = mem_alloc(FIELD_OFFSET(struct _PSP, p) + n);
    if (!h)
        return NULL;
    memcpy(&h->p, p, p->dwSize);
    h->magic = PSP_MAGIC;
    h->wide = wide;
    /* the program may drop its title once the page is made */
    if (!wide && (p->dwFlags & PSP_USETITLE) && HIWORD((UINT_PTR)p->pszTitle)) {
        unsigned len = strlen(p->pszTitle) + 1;
        h->title = mem_alloc(len);
        if (!h->title) {
            mem_free(h);
            return NULL;
        }
        memcpy(h->title, p->pszTitle, len);
        h->p.pszTitle = h->title;
    }
    if ((h->p.dwFlags & PSP_USECALLBACK) && h->p.pfnCallback)
        h->p.pfnCallback(NULL, PSPCB_ADDREF, &h->p);
    return h;
}

EXPORT HPROPSHEETPAGE WINAPI CreatePropertySheetPageA(LPCPROPSHEETPAGEA p) { return new_page(p, 0); }

/* the page keeps its Unicode strings, which its callback and its
 * WM_INITDIALOG get back; the sheet's own work with them is in ANSI */
EXPORT HPROPSHEETPAGE WINAPI CreatePropertySheetPageW(LPCPROPSHEETPAGEW p)
{
    return new_page((LPCPROPSHEETPAGEA)p, 1);
}

EXPORT BOOL WINAPI DestroyPropertySheetPage(HPROPSHEETPAGE hp)
{
    struct _PSP *h = hp;
    if (!is_page(h))
        return FALSE;
    if ((h->p.dwFlags & PSP_USECALLBACK) && h->p.pfnCallback)
        h->p.pfnCallback(NULL, PSPCB_RELEASE, &h->p);
    h->magic = 0;
    mem_free(h->title);
    mem_free(h);
    return TRUE;
}

/* a string of the page or an integer resource: buf holds a wide page's
 * string in ANSI */
static LPCSTR page_str(const struct _PSP *h, LPCSTR s, char *buf, int n)
{
    if (!h->wide || !HIWORD((UINT_PTR)s))
        return s;
    if (!WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)s, -1, buf, n, NULL, NULL))
        buf[n - 1] = 0;             /* cut short, or not a string at all */
    return buf;
}

static const WORD *page_template(struct _PSP *h)
{
    char name[128] = "";
    if (h->p.dwFlags & PSP_DLGINDIRECT)
        return (const WORD *)h->p.pResource;
    HRSRC r = FindResourceA(h->p.hInstance, page_str(h, h->p.pszTemplate, name, sizeof name), (LPCSTR)RT_DIALOG);
    HGLOBAL g = r ? LoadResource(h->p.hInstance, r) : NULL;
    return g ? LockResource(g) : NULL;
}

/* what a program gives as an HPROPSHEETPAGE: some give the PROPSHEETPAGE
 * itself, which is made a page here (A or W as the sheet) if its template
 * is found; NULL if it is neither */
static struct _PSP *page_of(void *p, int wide)
{
    if (is_page(p))
        return p;
    if (!p || IsBadReadPtr(p, PROPSHEETPAGEA_V1_SIZE) || *(DWORD *)p > 0x10000 || IsBadReadPtr(p, *(DWORD *)p))
        return NULL;
    struct _PSP *h = new_page(p, wide);
    if (h && !page_template(h)) {
        DestroyPropertySheetPage(h);
        return NULL;
    }
    return h;
}

static const WORD *skip_sz(const WORD *p)   /* a string or ordinal */
{
    if (*p == 0xFFFF)
        return p + 2;
    while (*p)
        p++;
    return p + 1;
}

/* size (dialog units) and caption of a DLGTEMPLATE(EX) */
static void template_info(const WORD *t, int *cx, int *cy, char *cap, int ncap)
{
    *cx = *cy = 0;
    cap[0] = 0;
    if (!t)
        return;
    int ex = t[0] == 1 && t[1] == 0xFFFF;
    const WORD *p = t + (ex ? 13 : 9);
    *cx = (short)p[-2];
    *cy = (short)p[-1];
    p = skip_sz(skip_sz(p));        /* menu, class */
    int len = 0;
    while (p[len])
        len++;
    int got = len ? WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)p, len, cap, ncap - 1, NULL, NULL) : 0;
    cap[got > 0 ? got : 0] = 0;
}

/* the length in bytes of a DLGTEMPLATE(EX) with its controls */
static unsigned template_size(const WORD *t)
{
    int ex = t[0] == 1 && t[1] == 0xFFFF;
    DWORD style = *(const DWORD *)(t + (ex ? 6 : 0));
    int n = t[ex ? 8 : 4];
    const WORD *p = skip_sz(skip_sz(skip_sz(t + (ex ? 13 : 9))));
    if (style & DS_SETFONT)
        p = skip_sz(p + (ex ? 3 : 1));
    for (int i = 0; i < n; i++) {
        p = (const WORD *)(((UINT_PTR)p + 3) & ~(UINT_PTR)3);
        p = skip_sz(skip_sz(p + (ex ? 12 : 9)));
        p = (const WORD *)((const BYTE *)(p + 1) + *p);
    }
    return (unsigned)((const BYTE *)p - (const BYTE *)t);
}

/* a copy of the template as a child dialog: DS_CONTROL | WS_CHILD, no frame */
static void *child_template(const WORD *t)
{
    if (!t)
        return NULL;
    unsigned n = template_size(t);
    void *c = mem_alloc(n + 4);
    if (!c)
        return NULL;
    memcpy(c, t, n);
    int ex = t[0] == 1 && t[1] == 0xFFFF;
    DWORD *st = (DWORD *)((WORD *)c + (ex ? 6 : 0));
    /* page templates are often WS_DISABLED: a disabled page would take no input */
    *st &= ~(WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | DS_MODALFRAME | WS_VISIBLE | WS_DISABLED | DS_CENTER |
             DS_SYSMODAL);
    *st |= WS_CHILD | DS_CONTROL;
    return c;
}

static LRESULT notify_page(struct sheet *s, int i, UINT code, LPARAM lp)
{
    if (i < 0 || i >= s->n || !s->pg[i].w)
        return 0;
    PSHNOTIFY n;
    n.hdr.hwndFrom = s->dlg;
    n.hdr.idFrom = 0;
    n.hdr.code = code;
    n.lParam = lp;
    SetWindowLongA(s->pg[i].w, DWL_MSGRESULT, 0);
    return SendMessageA(s->pg[i].w, WM_NOTIFY, 0, (LPARAM)&n);
}

static HWND make_page(struct sheet *s, int i)
{
    struct page *g = &s->pg[i];
    if (g->w)
        return g->w;
    struct _PSP *h = g->hp;
    if ((h->p.dwFlags & PSP_USECALLBACK) && h->p.pfnCallback && !h->p.pfnCallback(NULL, PSPCB_CREATE, &h->p))
        return NULL;
    void *t = child_template(page_template(h));
    if (!t)
        return NULL;
    g->w = CreateDialogIndirectParamA(h->p.hInstance, t, s->dlg, h->p.pfnDlgProc, (LPARAM)&h->p);
    mem_free(t);
    if (!g->w)
        return NULL;
    SetWindowPos(g->w, HWND_TOP, s->area.left, s->area.top, s->area.right - s->area.left,
                 s->area.bottom - s->area.top, SWP_NOACTIVATE);
    return g->w;
}

static int set_page(struct sheet *s, int i)
{
    if (i < 0 || i >= s->n)
        return 0;
    if (s->cur >= 0 && s->cur != i && s->pg[s->cur].w && notify_page(s, s->cur, PSN_KILLACTIVE, 0))
        return 0;
    HWND w = make_page(s, i);
    if (!w)
        return 0;
    notify_page(s, i, PSN_SETACTIVE, 0);
    if (s->cur >= 0 && s->cur != i && s->pg[s->cur].w)
        ShowWindow(s->pg[s->cur].w, SW_HIDE);
    s->cur = i;
    SendMessageA(s->tab, TCM_SETCURSEL, i, 0);
    ShowWindow(w, SW_SHOW);
    return 1;
}

/* ------------------------------------------------------------ the sheet */

static void page_title(struct _PSP *h, char *out, int n)
{
    int cx, cy;
    out[0] = 0;
    if (h->p.dwFlags & PSP_USETITLE) {
        if (HIWORD((UINT_PTR)h->p.pszTitle)) {
            char t[256] = "";
            strncpy_(out, page_str(h, h->p.pszTitle, t, sizeof t), (unsigned)n);
        } else
            LoadStringA(h->p.hInstance, LOWORD((UINT_PTR)h->p.pszTitle), out, n);
        return;
    }
    template_info(page_template(h), &cx, &cy, out, n);
}

static void set_title(struct sheet *s, DWORD style, LPCSTR text)
{
    char t[256] = "", f[64], out[320];
    if (text && !HIWORD((UINT_PTR)text))
        LoadStringA(s->h.hInstance, LOWORD((UINT_PTR)text), t, sizeof t);
    else if (text)
        strncpy_(t, text, sizeof t);
    if (style & PSH_PROPTITLE) {
        LoadStringA(cc_inst, IDS_PROPTITLE, f, sizeof f);
        snprintf_(out, sizeof out, f, t);
        SetWindowTextA(s->dlg, out);
    } else {
        SetWindowTextA(s->dlg, t);
    }
}

static void move_ctl(HWND dlg, int id, int x, int y, int cx, int cy)
{
    HWND c = GetDlgItem(dlg, id);
    if (c)
        SetWindowPos(c, NULL, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void layout(struct sheet *s)
{
    /* the largest page, in dialog units then pixels */
    int mx = 212, my = 188;         /* PROP_MED_CXDLG, PROP_MED_CYDLG */
    for (int i = 0; i < s->n; i++) {
        int cx, cy;
        char cap[4];
        if (s->pg[i].hp->p.dwFlags & PSP_DLGINDIRECT || s->pg[i].hp->p.pszTemplate)
            template_info(page_template(s->pg[i].hp), &cx, &cy, cap, sizeof cap);
        else
            cx = cy = 0;
        mx = imax(mx, cx);
        my = imax(my, cy);
    }
    RECT pr = { 0, 0, mx, my }, m = { 0, 0, 7, 7 }, b = { 0, 0, 50, 14 };
    MapDialogRect(s->dlg, &pr);
    MapDialogRect(s->dlg, &m);
    MapDialogRect(s->dlg, &b);
    int mg = m.right, bw = b.right, bh = b.bottom, gap = mg / 2 + 1;
    /* the tab control around the pages */
    RECT tr = pr;
    SendMessageA(s->tab, TCM_ADJUSTRECT, TRUE, (LPARAM)&tr);
    OffsetRect(&tr, mg - tr.left, mg - tr.top);
    SetWindowPos(s->tab, HWND_BOTTOM, tr.left, tr.top, tr.right - tr.left, tr.bottom - tr.top, SWP_NOACTIVATE);
    s->area = tr;
    OffsetRect(&s->area, -tr.left, -tr.top);
    SendMessageA(s->tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&s->area);
    OffsetRect(&s->area, tr.left, tr.top);
    /* buttons right-aligned under it: OK, Cancel, Apply, Help */
    int cw = tr.right + mg, y = tr.bottom + mg;
    int ids[4] = { IDOK, IDCANCEL, IDC_APPLY, IDHELP }, shown[4], k = 0;
    for (int i = 0; i < 4; i++) {
        HWND c = GetDlgItem(s->dlg, ids[i]);
        if (c && (GetWindowLongA(c, GWL_STYLE) & WS_VISIBLE))
            shown[k++] = ids[i];
    }
    int x = cw - mg - k * bw - (k - 1) * gap;
    for (int i = 0; i < k; i++, x += bw + gap)
        move_ctl(s->dlg, shown[i], x, y, bw, bh);
    RECT wr = { 0, 0, cw, y + bh + mg };
    AdjustWindowRectEx(&wr, GetWindowLongA(s->dlg, GWL_STYLE), FALSE, GetWindowLongA(s->dlg, GWL_EXSTYLE));
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    /* centred over the parent, or the screen */
    RECT pa;
    if (!s->h.hwndParent || !GetWindowRect(s->h.hwndParent, &pa))
        SetRect(&pa, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    int px = imax(0, (pa.left + pa.right - ww) / 2), py = imax(0, (pa.top + pa.bottom - wh) / 2);
    px = imin(px, imax(0, GetSystemMetrics(SM_CXSCREEN) - ww));
    py = imin(py, imax(0, GetSystemMetrics(SM_CYSCREEN) - wh));
    SetWindowPos(s->dlg, NULL, px, py, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void close_sheet(struct sheet *s, int r)
{
    s->closed = 1;
    if (s->h.dwFlags & PSH_MODELESS)
        return;             /* the caller sees PSM_GETCURRENTPAGEHWND return NULL */
    if (s->restart)
        r = s->restart;
    EndDialog(s->dlg, r);
}

static int apply(struct sheet *s, int ok)
{
    if (s->cur >= 0 && notify_page(s, s->cur, PSN_KILLACTIVE, 0))
        return 0;
    for (int i = 0; i < s->n; i++) {
        if (!s->pg[i].w)
            continue;
        LRESULT r = notify_page(s, i, PSN_APPLY, ok);
        if (r == PSNRET_INVALID || r == PSNRET_INVALID_NOCHANGEPAGE) {
            if (r == PSNRET_INVALID)
                set_page(s, i);
            return 0;
        }
    }
    s->applied = 1;
    EnableWindow(GetDlgItem(s->dlg, IDC_APPLY), FALSE);
    return 1;
}

static void cancel(struct sheet *s)
{
    if (s->cur >= 0 && notify_page(s, s->cur, PSN_QUERYCANCEL, 0))
        return;
    for (int i = 0; i < s->n; i++)
        if (s->pg[i].w)
            notify_page(s, i, PSN_RESET, 0);
    close_sheet(s, s->applied ? 1 : 0);
}

static int insert_page(struct sheet *s, int at, struct _PSP *hp)
{
    if (!hp || s->n >= MAXPAGES)
        return 0;
    at = imax(0, imin(at, s->n));
    char t[128];
    page_title(hp, t, sizeof t);
    TCITEMA ti;
    memset(&ti, 0, sizeof ti);
    ti.mask = TCIF_TEXT;
    ti.pszText = t;
    memmove(&s->pg[at + 1], &s->pg[at], (unsigned)(s->n - at) * sizeof s->pg[0]);
    s->pg[at].hp = hp;
    s->pg[at].w = NULL;
    s->n++;
    if (s->cur >= at)
        s->cur++;
    SendMessageA(s->tab, TCM_INSERTITEMA, at, (LPARAM)&ti);
    return 1;
}

static int add_page(struct sheet *s, struct _PSP *hp) { return insert_page(s, s->n, hp); }

static void remove_page(struct sheet *s, int i)
{
    if (i < 0 || i >= s->n)
        return;
    if (s->pg[i].w)
        DestroyWindow(s->pg[i].w);
    DestroyPropertySheetPage(s->pg[i].hp);
    memmove(&s->pg[i], &s->pg[i + 1], (s->n - i - 1) * sizeof s->pg[0]);
    s->n--;
    SendMessageA(s->tab, TCM_DELETEITEM, i, 0);
    if (s->cur == i) {
        s->cur = -1;
        set_page(s, i < s->n ? i : s->n - 1);
    } else if (s->cur > i) {
        s->cur--;
    }
}

static int find_page(struct sheet *s, WPARAM idx, LPARAM hp)
{
    if (hp)
        for (int i = 0; i < s->n; i++)
            if ((LPARAM)s->pg[i].hp == hp)
                return i;
    return (int)idx;
}

#define RET(v) do { SetWindowLongA(d, DWL_MSGRESULT, (LONG)(v)); return TRUE; } while (0)

/* Ctrl+Tab and Ctrl+PgDn go to the next page, with Shift or Ctrl+PgUp
 * to the one before; the focus goes to the new page's first control */
static int sheet_key(struct sheet *s, const MSG *msg)
{
    if (!s || msg->message != WM_KEYDOWN || s->n < 2 || s->cur < 0 || !(GetKeyState(VK_CONTROL) & 0x80))
        return 0;
    if (msg->hwnd != s->dlg && !IsChild(s->dlg, msg->hwnd))
        return 0;
    int step;
    if (msg->wParam == VK_TAB)
        step = (GetKeyState(VK_SHIFT) & 0x80) ? -1 : 1;
    else if (msg->wParam == VK_NEXT)
        step = 1;
    else if (msg->wParam == VK_PRIOR)
        step = -1;
    else
        return 0;
    if (set_page(s, (s->cur + step + s->n) % s->n)) {
        HWND f = GetNextDlgTabItem(s->pg[s->cur].w, NULL, FALSE);
        SetFocus(f ? f : s->tab);
    }
    return 1;
}

static INT_PTR WINAPI sheet_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct sheet *s = (struct sheet *)GetWindowLongA(d, DWL_USER);
    if (m == WM_INITDIALOG) {
        if (!lp)
            return FALSE;   /* from CreateDialog: PropertySheetA sends its own */
        s = (struct sheet *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)s);
        s->dlg = d;
        s->tab = GetDlgItem(d, IDC_TABCTL);
        s->cur = -1;
        SendMessageA(s->tab, WM_SETFONT, (WPARAM)SendMessageA(d, WM_GETFONT, 0, 0), 0);
        set_title(s, s->h.dwFlags, s->h.pszCaption);
        if (s->h.dwFlags & PSH_NOAPPLYNOW)
            ShowWindow(GetDlgItem(d, IDC_APPLY), SW_HIDE);
        if (!(s->h.dwFlags & PSH_HASHELP))
            ShowWindow(GetDlgItem(d, IDHELP), SW_HIDE);
        EnableWindow(GetDlgItem(d, IDC_APPLY), FALSE);
        layout(s);
        if (!set_page(s, s->start) && s->start)
            set_page(s, 0);
        if ((s->h.dwFlags & PSH_USECALLBACK) && s->h.pfnCallback)
            s->h.pfnCallback(d, PSCB_INITIALIZED, 0);
        HWND f = s->cur >= 0 ? GetNextDlgTabItem(s->pg[s->cur].w, NULL, FALSE) : NULL;
        SetFocus(f ? f : s->tab);
        return FALSE;
    }
    if (!s)
        return FALSE;
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK:
            if (apply(s, 1))
                close_sheet(s, 1);
            return TRUE;
        case IDCANCEL:
            cancel(s);
            return TRUE;
        case IDC_APPLY:
            apply(s, 0);
            return TRUE;
        case IDHELP:
            notify_page(s, s->cur, PSN_HELP, 0);
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (n->hwndFrom != s->tab)
            break;
        if (n->code == TCN_SELCHANGING)
            RET(s->cur >= 0 && notify_page(s, s->cur, PSN_KILLACTIVE, 0));
        if (n->code == TCN_SELCHANGE) {
            int i = (int)SendMessageA(s->tab, TCM_GETCURSEL, 0, 0), old = s->cur;
            s->cur = -1;            /* KILLACTIVE was asked at SELCHANGING */
            if (old >= 0 && old != i && s->pg[old].w)
                ShowWindow(s->pg[old].w, SW_HIDE);
            if (!set_page(s, i))
                set_page(s, old);
            return TRUE;
        }
        break;
    }
    case WM_DESTROY:
        for (int i = 0; i < s->n; i++) {
            if (s->pg[i].w)
                DestroyWindow(s->pg[i].w);
            DestroyPropertySheetPage(s->pg[i].hp);
        }
        s->n = 0;
        if (s->h.dwFlags & PSH_MODELESS) {
            SetWindowLongA(d, DWL_USER, 0);
            mem_free(s);
        }
        break;

    case PSM_SETCURSEL: {
        int i = find_page(s, wp, lp);
        RET(set_page(s, i));
    }
    case PSM_SETCURSELID:
        for (int i = 0; i < s->n; i++)
            if (!(s->pg[i].hp->p.dwFlags & PSP_DLGINDIRECT) && s->pg[i].hp->p.pszTemplate == (LPCSTR)lp)
                RET(set_page(s, i));
        RET(FALSE);
    case PSM_REMOVEPAGE:
        remove_page(s, find_page(s, wp, lp));
        RET(0);
    case PSM_ADDPAGE:
        RET(add_page(s, page_of((void *)lp, s->wide)));
    case PSM_INSERTPAGE: {      /* after the page wp, a handle or an index */
        int at = HIWORD(wp) ? find_page(s, (WPARAM)-2, (LPARAM)wp) + 1 : (int)wp;
        if (at < 0)
            RET(FALSE);
        RET(insert_page(s, at, page_of((void *)lp, s->wide)));
    }
    case PSM_INDEXTOPAGE:
        RET(wp < (WPARAM)s->n ? s->pg[wp].hp : NULL);
    case PSM_INDEXTOHWND:
        RET(wp < (WPARAM)s->n ? s->pg[wp].w : NULL);
    case PSM_PAGETOINDEX:
        RET(find_page(s, (WPARAM)-1, lp ? lp : 1));
    case PSM_HWNDTOINDEX:
        for (int i = 0; wp && i < s->n; i++)
            if (s->pg[i].w == (HWND)wp)
                RET(i);
        RET(-1);
    case PSM_CHANGED:
        EnableWindow(GetDlgItem(d, IDC_APPLY), TRUE);
        RET(0);
    case PSM_UNCHANGED:
        EnableWindow(GetDlgItem(d, IDC_APPLY), FALSE);
        RET(0);
    case PSM_APPLY:
        RET(apply(s, 0));
    case PSM_SETTITLEA:
        set_title(s, (DWORD)wp, (LPCSTR)lp);
        RET(0);
    case PSM_PRESSBUTTON: {
        static const int ids[] = { 0, 0, 0, IDOK, IDOK, IDC_APPLY, IDCANCEL, IDOK, 0 };
        if (wp < sizeof ids / sizeof ids[0] && ids[wp])
            PostMessageA(d, WM_COMMAND, MAKEWPARAM(ids[wp], BN_CLICKED), (LPARAM)GetDlgItem(d, ids[wp]));
        RET(0);
    }
    case PSM_QUERYSIBLINGS:
        for (int i = 0; i < s->n; i++)
            if (s->pg[i].w) {
                LRESULT r = SendMessageA(s->pg[i].w, PSM_QUERYSIBLINGS, wp, lp);
                if (r)
                    RET(r);
            }
        RET(0);
    case PSM_CANCELTOCLOSE: {
        char t[32];
        LoadStringA(cc_inst, IDS_CLOSE, t, sizeof t);
        SetDlgItemTextA(d, IDOK, t);
        EnableWindow(GetDlgItem(d, IDCANCEL), FALSE);
        RET(0);
    }
    case PSM_RESTARTWINDOWS:
        s->restart |= ID_PSRESTARTWINDOWS;
        RET(0);
    case PSM_REBOOTSYSTEM:
        s->restart |= ID_PSREBOOTSYSTEM;
        RET(0);
    case PSM_GETTABCONTROL:
        RET(s->tab);
    case PSM_GETCURRENTPAGEHWND:
        RET(s->closed || s->cur < 0 ? NULL : s->pg[s->cur].w);
    case PSM_ISDIALOGMESSAGE: {
        MSG *msg = (MSG *)lp;
        if (!msg || (msg->hwnd != d && !IsChild(d, msg->hwnd)))
            RET(FALSE);
        RET(sheet_key(s, msg) || IsDialogMessageA(d, msg));
    }
    case PSM_SETWIZBUTTONS:
    case PSM_SETFINISHTEXTA:
        RET(0);
    }
    return FALSE;
}

/* the pages of a wide sheet are Unicode; its own strings come in ANSI */
static INT_PTR property_sheet(LPCPROPSHEETHEADERA h, int wide)
{
    struct sheet *s = mem_alloc(sizeof *s);
    if (!s)
        return -1;
    memcpy(&s->h, h, imin((int)h->dwSize, (int)sizeof s->h));
    s->wide = wide;
    s->start = (h->dwFlags & PSH_USEPSTARTPAGE) ? 0 : (int)h->nStartPage;
    /* the template, so a PSCB_PRECREATE callback can change it */
    HRSRC r = FindResourceA(cc_inst, MAKEINTRESOURCEA(IDD_SHEET), (LPCSTR)RT_DIALOG);
    HGLOBAL g = r ? LoadResource(cc_inst, r) : NULL;
    DWORD sz = r ? SizeofResource(cc_inst, r) : 0;
    void *t = g && sz ? mem_alloc(sz) : NULL;
    if (!t) {
        mem_free(s);
        return -1;
    }
    memcpy(t, LockResource(g), sz);
    if ((h->dwFlags & PSH_USECALLBACK) && h->pfnCallback)
        h->pfnCallback(NULL, PSCB_PRECREATE, (LPARAM)t);

    /* the pages, made into HPROPSHEETPAGEs now and added at WM_INITDIALOG */
    struct _PSP *list[MAXPAGES];
    int n = 0;
    if (h->dwFlags & PSH_PROPSHEETPAGE) {
        const BYTE *p = (const BYTE *)h->ppsp;
        for (UINT i = 0; p && i < h->nPages && n < MAXPAGES; i++) {
            const PROPSHEETPAGEA *pp = (const PROPSHEETPAGEA *)p;
            struct _PSP *hp = new_page(pp, wide);
            if (hp)
                list[n++] = hp;
            p += pp->dwSize;
        }
    } else {
        for (UINT i = 0; h->phpage && i < h->nPages && n < MAXPAGES; i++)
            if ((list[n] = page_of(h->phpage[i], wide)) != NULL)
                n++;
    }
    if ((h->dwFlags & PSH_USEPSTARTPAGE) && h->pStartPage)
        for (int i = 0; i < n; i++) {
            char tt[128];
            page_title(list[i], tt, sizeof tt);
            if (HIWORD((UINT_PTR)h->pStartPage) && !stricmp_(tt, h->pStartPage))
                s->start = i;
        }
    if (s->start < 0 || s->start >= n)
        s->start = 0;

    /* the dialog is made hidden, then the pages and layout, then shown */
    HWND d = CreateDialogIndirectParamA(cc_inst, t, h->hwndParent, sheet_proc, 0);
    mem_free(t);
    if (!d) {
        mem_free(s);
        return -1;
    }
    ShowWindow(d, SW_HIDE);
    s->dlg = d;
    s->tab = GetDlgItem(d, IDC_TABCTL);
    for (int i = 0; i < n; i++)
        add_page(s, list[i]);
    sheet_proc(d, WM_INITDIALOG, 0, (LPARAM)s);
    if (h->dwFlags & PSH_MODELESS) {
        ShowWindow(d, SW_SHOW);
        return (INT_PTR)d;
    }
    /* modal: no sheet if no page of it could be made */
    if (n && s->cur < 0) {
        DestroyWindow(d);
        mem_free(s);
        return 0;
    }
    /* the owner is disabled until the sheet closes */
    HWND owner = h->hwndParent;
    int re = owner && IsWindowEnabled(owner);
    if (re)
        EnableWindow(owner, FALSE);
    ShowWindow(d, SW_SHOW);
    MSG msg;
    while (!s->closed && IsWindow(d)) {
        if (!GetMessageA(&msg, NULL, 0, 0)) {
            PostQuitMessage((int)msg.wParam);
            break;
        }
        if (!(sheet_key(s, &msg) || IsDialogMessageA(d, &msg))) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    INT_PTR res = s->restart ? s->restart : s->closed ? (s->applied ? 1 : 0) : -1;
    if (re)
        EnableWindow(owner, TRUE);
    if (IsWindow(d))
        DestroyWindow(d);
    if (owner && IsWindow(owner))
        SetActiveWindow(owner);
    mem_free(s);
    return res;
}

EXPORT INT_PTR WINAPI PropertySheetA(LPCPROPSHEETHEADERA h)
{
    return !h || h->dwSize < PROPSHEETHEADERA_V1_SIZE ? -1 : property_sheet(h, 0);
}

/* the ANSI of a string, NULL and an integer resource as they are */
static LPCSTR sheet_str(LPCWSTR s, char *buf, int n)
{
    if (!HIWORD((UINT_PTR)s))
        return (LPCSTR)s;
    buf[0] = 0;
    if (!WideCharToMultiByte(CP_ACP, 0, s, -1, buf, n, NULL, NULL))
        buf[n - 1] = 0;
    return buf;
}

EXPORT INT_PTR WINAPI PropertySheetW(LPCPROPSHEETHEADERW h)
{
    if (!h || h->dwSize < PROPSHEETHEADERW_V1_SIZE)
        return -1;
    char cap[256], start[256];
    PROPSHEETHEADERA a;         /* the same structure but for its strings */
    memset(&a, 0, sizeof a);
    memcpy(&a, h, imin((int)h->dwSize, (int)sizeof a));
    a.dwSize = imin((int)h->dwSize, (int)sizeof a);
    a.pszCaption = sheet_str(h->pszCaption, cap, sizeof cap);
    if (h->dwFlags & PSH_USEPSTARTPAGE)
        a.pStartPage = sheet_str(h->pStartPage, start, sizeof start);
    return property_sheet(&a, 1);
}
