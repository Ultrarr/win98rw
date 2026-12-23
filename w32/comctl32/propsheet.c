/* COMCTL32.DLL for win98rw: property sheets and wizards (PropertySheetA and
 * pages), as the COMCTL32 of Windows 98 SE (5.80) shows them. The rules, all
 * measured there, are in docs/cleanroom/propsheet.md; tools/sheetprb prints
 * them step by step.
 *
 * The sheet is a dialog from our resources: IDD_SHEET (a tab control, OK,
 * Cancel, Apply and Help) or IDD_WIZARD (Back, Next, Finish, Cancel, Help and
 * two lines). At WM_INITDIALOG it is sized to its largest page and shows its
 * first one. Pages are dialogs made from their templates with DS_CONTROL |
 * WS_CHILD, the first time they are shown (PSP_PREMATURE: at the start).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"
#include "res.h"

#define MAXPAGES 100            /* MAXPROPPAGES */
#ifndef PSH_WIZARD_LITE
#define PSH_WIZARD_LITE 0x00400000
#endif
/* PSH_WIZARD97 is 2000h in the headers of Internet Explorer 4 and 1000000h
 * in later ones; the old one tiles its bitmaps */
#define WIZ97_OLD 0x00002000
#define WIZ97_NEW 0x01000000
#define WIZ97 (WIZ97_OLD | WIZ97_NEW)
#define WIZANY (PSH_WIZARD | PSH_WIZARD_LITE | WIZ97)
#define LEAST_CX 212            /* the smallest page of a sheet, dialog units */
#define LEAST_CY 114
#define HEADER_CY 58            /* the header of an inner page of a wizard 97 */
#define PSN_LAST_APPLY (PSN_FIRST - 11) /* after every page took PSN_APPLY by OK, last page first */
#define PSP_MAGIC 0x50535057
struct _PSP {               /* behind HPROPSHEETPAGE: the caller's page, copied */
    u32 magic;              /* PSP_MAGIC: made by CreatePropertySheetPage */
    int wide;               /* p is a PROPSHEETPAGEW: the same but for its strings */
    char *title;            /* our copy of an ANSI page's title, in p.pszTitle too */
    char *head, *sub;       /* the header's title and subtitle (wizard 97) */
    PROPSHEETPAGEA p;       /* followed by the caller's extra bytes */
};
struct page {
    struct _PSP *hp;
    HWND w;
    WNDPROC proc;           /* the page's own, below outer_proc */
    int changed;            /* PSM_CHANGED */
};
struct sheet {
    PROPSHEETHEADERA h;
    struct page pg[MAXPAGES];
    int n, cur, start;
    int wide;               /* PropertySheetW's: a page given in place of a handle is Unicode */
    int wiz, help;          /* a wizard; there is a Help button */
    int def;                /* the wizard's default button */
    int closed, applied, restart, result;
    int refs;               /* the window, PropertySheet and messages being handled */
    HWND dlg, tab;
    RECT area, outer;       /* where pages go, client coordinates; outer: without a header */
    HBITMAP mark, head;     /* watermark and header bitmap */
    int own_mark, own_head;
    HFONT bold;
    HIMAGELIST icons;
};

/* --------------------------------------------------------------- pages */

static int is_page(const struct _PSP *h)
{
    return h && !((u32)h & 3) && !IsBadReadPtr(h, sizeof *h) && h->magic == PSP_MAGIC;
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

/* a header's text: a copy of the string or of the string resource */
static char *header_text(const struct _PSP *h, LPCSTR s)
{
    char t[512] = "";
    if (HIWORD((UINT_PTR)s))
        return cc_strdup(page_str(h, s, t, sizeof t));
    LoadStringA(h->p.hInstance, LOWORD((UINT_PTR)s), t, sizeof t);
    return cc_strdup(t);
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
    if (p->dwSize >= PROPSHEETPAGEA_V2_SIZE) {
        if (p->dwFlags & PSP_USEHEADERTITLE)
            h->head = header_text(h, h->p.pszHeaderTitle);
        if (p->dwFlags & PSP_USEHEADERSUBTITLE)
            h->sub = header_text(h, h->p.pszHeaderSubTitle);
    }
    /* pages of the oldest size are not told */
    if ((h->p.dwFlags & PSP_USECALLBACK) && h->p.pfnCallback && p->dwSize > PROPSHEETPAGEA_V1_SIZE)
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
    mem_free(h->head);
    mem_free(h->sub);
    mem_free(h);
    return TRUE;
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
    *st |= WS_CHILD | WS_TABSTOP | DS_CONTROL | DS_3DLOOK;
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

/* the pixels of dialog units, to the nearest (MapDialogRect cuts) */
static int dux(struct sheet *s, int v)
{
    RECT r = { 0, 0, 4000, 8000 };
    MapDialogRect(s->dlg, &r);
    return (v * r.right + 2000) / 4000;
}
static int duy(struct sheet *s, int v)
{
    RECT r = { 0, 0, 4000, 8000 };
    MapDialogRect(s->dlg, &r);
    return (v * r.bottom + 4000) / 8000;
}

/* a page of a wizard 97 that takes the whole height, without a header */
static int is_outer(const struct sheet *s, int i)
{
    return (s->h.dwFlags & WIZ97) && (s->pg[i].hp->p.dwFlags & PSP_HIDEHEADER);
}

static int page_index(const struct sheet *s, const struct _PSP *hp)
{
    for (int i = 0; hp && i < s->n; i++)
        if (s->pg[i].hp == hp)
            return i;
    return -1;
}

static int page_of_window(const struct sheet *s, HWND w)
{
    for (int i = 0; w && i < s->n; i++)
        if (s->pg[i].w == w)
            return i;
    return -1;
}

/* a page's id is that of its template, or with PSP_DLGINDIRECT the address
 * of the template (what MFC's pages have); a page whose template has a name
 * cannot be found. 0 is the page step pages from the current one, which may
 * be past the last: go stays then */
static int page_of_id(const struct sheet *s, LRESULT id, int step)
{
    if (!id)
        return s->cur + step;
    for (int i = 0; i < s->n; i++) {
        const PROPSHEETPAGEA *p = &s->pg[i].hp->p;
        if (p->pszTemplate == (LPCSTR)id && ((p->dwFlags & PSP_DLGINDIRECT) || !HIWORD(id)))
            return i;
    }
    return -1;
}

static void tile(HDC dc, const RECT *r, HBITMAP b)
{
    HBRUSH br = CreatePatternBrush(b);
    if (br)
        FillRect(dc, r, br);
    DeleteObject(br);
}

static void draw_bitmap(HDC dc, HBITMAP b, int x, int y)
{
    BITMAP m;
    HDC c = CreateCompatibleDC(dc);
    if (c && GetObjectA(b, sizeof m, &m)) {
        HGDIOBJ o = SelectObject(c, b);
        BitBlt(dc, x, y, m.bmWidth, m.bmHeight, c, 0, 0, SRCCOPY);
        SelectObject(c, o);
    }
    DeleteDC(c);
}

/* a page over the watermark: the sheet paints its ground, and the controls
 * the page itself gives no colour for stand on it */
static LRESULT CALLBACK outer_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    struct sheet *s = (struct sheet *)GetWindowLongA(GetParent(w), DWL_USER);
    int i = s ? page_of_window(s, w) : -1;
    if (i < 0)
        return DefWindowProcA(w, m, wp, lp);
    WNDPROC proc = s->pg[i].proc;
    int old = !!(s->h.dwFlags & WIZ97_OLD);
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(w, &r);
        if (old) {
            tile((HDC)wp, &r, s->mark);
        } else {
            FillRect((HDC)wp, &r, GetSysColorBrush(COLOR_WINDOW));
            draw_bitmap((HDC)wp, s->mark, 0, 0);
        }
        return 1;
    }
    LRESULT r = CallWindowProcA(proc, w, m, wp, lp);
    if ((m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN) && (HBRUSH)r == GetSysColorBrush(COLOR_3DFACE)) {
        if (old) {
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)GetStockObject(NULL_BRUSH);
        }
        SetTextColor((HDC)wp, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    return r;
}

/* where the pages go, above the ones shown before */
static void place_page(struct sheet *s, int i)
{
    const RECT *r = is_outer(s, i) ? &s->outer : &s->area;
    SetWindowPos(s->pg[i].w, HWND_TOP, r->left, r->top, r->right - r->left, r->bottom - r->top, 0);
}

static HWND make_page(struct sheet *s, int i)
{
    if (s->pg[i].w)
        return s->pg[i].w;
    struct _PSP *h = s->pg[i].hp;
    if ((h->p.dwFlags & PSP_USECALLBACK) && h->p.pfnCallback && !h->p.pfnCallback(NULL, PSPCB_CREATE, &h->p))
        return NULL;
    void *t = child_template(page_template(h));
    if (!t)
        return NULL;
    HWND w = CreateDialogIndirectParamA(h->p.hInstance, t, s->dlg, h->p.pfnDlgProc, (LPARAM)&h->p);
    mem_free(t);
    i = page_index(s, h);           /* its WM_INITDIALOG may have added pages */
    if (!w || i < 0)
        return NULL;
    s->pg[i].w = w;
    if (s->mark && is_outer(s, i))
        s->pg[i].proc = (WNDPROC)SetWindowLongA(w, GWL_WNDPROC, (LONG)outer_proc);
    return w;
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

static int usable(struct sheet *s, int id)
{
    HWND c = GetDlgItem(s->dlg, id);
    return c && (GetWindowLongA(c, GWL_STYLE) & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE;
}

static void show_ctl(struct sheet *s, int id, int on) { ShowWindow(GetDlgItem(s->dlg, id), on ? SW_SHOW : SW_HIDE); }
static void enable_ctl(struct sheet *s, int id, int on) { EnableWindow(GetDlgItem(s->dlg, id), !!on); }

/* the focus after a page change: the page's first tab stop or what the page
 * answers PSN_QUERYINITIALFOCUS with; without a tab stop, the tabs of a
 * sheet and the default button of a wizard. Tabs that have it keep it */
static void focus_page(struct sheet *s, int first)
{
    if (!first && !s->wiz && GetFocus() == s->tab)
        return;
    HWND p = s->cur >= 0 ? s->pg[s->cur].w : NULL, f = p ? GetNextDlgTabItem(p, NULL, FALSE) : NULL;
    /* without a tab stop GetNextDlgTabItem answers any control */
    if (f && f != p && IsChild(p, f) && (GetWindowLongA(f, GWL_STYLE) & WS_TABSTOP)) {
        HWND w = (HWND)notify_page(s, s->cur, PSN_QUERYINITIALFOCUS, (LPARAM)f);
        if (w && IsWindow(w))
            f = w;
    } else {
        f = s->wiz ? GetDlgItem(s->dlg, s->def) : s->tab;
    }
    if (IsWindowEnabled(f))
        SetFocus(f);
    if (SendMessageA(f, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
        SendMessageA(f, EM_SETSEL, 0, -1);
    SendMessageA(s->dlg, DM_SETDEFID, s->wiz ? s->def : IDOK, 0);
}

static void show_page(struct sheet *s, int i)
{
    int old = s->cur;
    HWND was = old >= 0 && old != i ? s->pg[old].w : NULL;
    s->cur = i;
    if (i >= 0) {
        if (s->wiz) {
            char t[256];
            page_title(s->pg[i].hp, t, sizeof t);
            SetWindowTextA(s->dlg, t);
        }
        if (s->help)
            enable_ctl(s, IDHELP, s->pg[i].hp->p.dwFlags & PSP_HASHELP);
        if (s->h.dwFlags & WIZ97) {
            show_ctl(s, IDC_TABCTL, !is_outer(s, i));
            show_ctl(s, IDC_HEADLINE, !is_outer(s, i));
            InvalidateRect(s->dlg, NULL, TRUE);
        }
        if (!(GetWindowLongA(s->pg[i].w, GWL_STYLE) & WS_VISIBLE))
            ShowWindow(s->pg[i].w, SW_SHOW);
    }
    if (was)
        ShowWindow(was, SW_HIDE);
}

static void take_out(struct sheet *s, int i)
{
    memmove(&s->pg[i], &s->pg[i + 1], (unsigned)(s->n - i - 1) * sizeof s->pg[0]);
    s->n--;
    if (s->cur == i)
        s->cur = -1;
    else if (s->cur > i)
        s->cur--;
    SendMessageA(s->tab, TCM_DELETEITEM, i, 0);
}

static void drop_page(struct sheet *s, int i)
{
    struct _PSP *hp = s->pg[i].hp;
    if (s->pg[i].w)
        DestroyWindow(s->pg[i].w);
    i = page_index(s, hp);
    if (i < 0)
        return;
    take_out(s, i);
    DestroyPropertySheetPage(hp);
}

/* page i becomes the current one. step: where to look when a page answers
 * PSN_SETACTIVE with -1. asked: the current page has agreed to leave.
 * 0 if it did not, or there is no page i. When no page takes over, the
 * current one is told PSN_SETACTIVE again and stays */
static int go(struct sheet *s, int i, int step, int asked)
{
    int ok = i >= 0 && i < s->n, last = 0, first = s->cur < 0;
    struct _PSP *want = ok ? s->pg[i].hp : NULL;
    if (!asked && notify_page(s, s->cur, PSN_KILLACTIVE, 0))
        return 0;
    if (want)
        i = page_index(s, want);
    for (int tries = 0; ; tries++) {
        if (i < 0 || i >= s->n || tries > 2 * MAXPAGES) {
            last = 1;
            i = s->cur;
        }
        if (i < 0 || i >= s->n)
            return ok;              /* no page at all */
        want = s->pg[i].hp;
        /* a page finds its tab selected already at its WM_INITDIALOG: MFC's
         * GetActiveIndex reads it there */
        SendMessageA(s->tab, TCM_SETCURSEL, i, 0);
        if (!make_page(s, i)) {
            i = page_index(s, want);
            if (i >= 0)
                drop_page(s, i);
            if (last)
                return ok;
            i = first ? -1 : 0;     /* the first page takes over */
            step = 1;
            continue;
        }
        i = page_index(s, want);
        place_page(s, i);
        LRESULT r = notify_page(s, i, PSN_SETACTIVE, 0);
        i = page_index(s, want);
        if (i < 0)
            return ok;              /* it is gone, with the sheet or alone */
        if (!r || last)
            break;
        if (r == -1) {
            if (step < 0 && !i)
                break;              /* going back ends at the first page anyway */
            i += step;
            continue;
        }
        int j = page_of_id(s, r, 0);
        if (j < 0)
            break;
        i = j;
    }
    show_page(s, i);
    focus_page(s, first);
    return ok;
}

/* the size of the pages, then the controls around them; the window itself
 * too. x and y are measured on Windows 98 SE, see docs/cleanroom/propsheet.md */
static void move_ctl(struct sheet *s, int id, int x, int y, int cx, int cy)
{
    HWND c = GetDlgItem(s->dlg, id);
    if (c)
        SetWindowPos(c, NULL, x, y, cx, cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void layout(struct sheet *s)
{
    DWORD fl = s->h.dwFlags;
    int pw = 0, ph = 0, full = 0, inner = 0;
    for (int i = 0; i < s->n; i++) {
        int cx, cy;
        char cap[4];
        template_info(page_template(s->pg[i].hp), &cx, &cy, cap, sizeof cap);
        pw = imax(pw, cx);
        full = imax(full, cy);
        if (is_outer(s, i))
            cy -= 58;               /* the header's room, in dialog units */
        else
            inner = 1;
        ph = imax(ph, cy);
    }
    int bw = dux(s, 50), bh = duy(s, 14), cw, ch;
    if (!s->wiz) {
        pw = dux(s, imax(pw, LEAST_CX));
        ph = duy(s, imax(ph, LEAST_CY));
        int gx = dux(s, 4), gy = duy(s, 4);
        RECT t = { 0, 0, pw, ph };
        /* as wide as it will be, then as high as its rows of tabs need */
        SendMessageA(s->tab, TCM_ADJUSTRECT, TRUE, (LPARAM)&t);
        move_ctl(s, IDC_TABCTL, gx, gy, t.right - t.left, t.bottom - t.top);
        SetRect(&t, 0, 0, pw, ph);
        SendMessageA(s->tab, TCM_ADJUSTRECT, TRUE, (LPARAM)&t);
        int tw = t.right - t.left, th = t.bottom - t.top;
        SetWindowPos(s->tab, HWND_BOTTOM, gx, gy, tw, th, SWP_NOACTIVATE);
        SetRect(&s->area, gx - t.left, gy - t.top, gx - t.left + pw, gy - t.top + ph);
        cw = tw + 2 * gx;
        int y = gy + th + gy - 1, x = cw;
        static const int ids[4] = { IDOK, IDCANCEL, IDC_APPLY, IDHELP };
#define SHOWN(id) (GetWindowLongA(GetDlgItem(s->dlg, id), GWL_STYLE) & WS_VISIBLE)
        for (int i = 0; i < 4; i++)
            x -= SHOWN(ids[i]) ? bw + gx : 0;
        for (int i = 0; i < 4; i++) {
            move_ctl(s, ids[i], x, y, bw, bh);
            x += SHOWN(ids[i]) ? bw + gx : 0;
        }
#undef SHOWN
        ch = y + bh + gy;
    } else {
        int mx = dux(s, 7), my = duy(s, 7), least = dux(s, 276), line;
        pw = imax(least, dux(s, pw));
        ph = duy(s, ph);
        cw = pw + 2 * mx - 1;
        if (fl & WIZ97) {
            full = inner ? HEADER_CY + my + ph + my + 1 : imax(86, duy(s, full));
            SetRect(&s->area, mx, HEADER_CY + my, mx + pw, full - my - 1);
            SetRect(&s->outer, 0, 0, cw, full);
            line = full;
            move_ctl(s, IDC_LINE, 0, line, cw, 2);
            move_ctl(s, IDC_HEADLINE, 0, HEADER_CY, cw, 2);
        } else if (fl & PSH_WIZARD_LITE) {
            SetRect(&s->area, 0, 0, cw, ph);
            line = ph;
            move_ctl(s, IDC_LINE, 0, line, cw + 6, 2);
        } else {
            SetRect(&s->area, mx, my, mx + pw, my + ph);
            line = my + ph + my + 1;
            move_ctl(s, IDC_LINE, mx, line, pw, 2);
        }
        move_ctl(s, IDC_TABCTL, mx, fl & WIZ97 ? HEADER_CY + my : my, least, 5);
        int hf = fl & PSH_WIZARDHASFINISH, y = line + 14;
        int d = pw - least + (s->help ? 0 : dux(s, 57));
        move_ctl(s, IDC_BACK, dux(s, hf ? 12 : 69) + d, y, bw, bh);
        move_ctl(s, IDC_NEXT, dux(s, hf ? 62 : 119) + d, y, bw, bh);
        move_ctl(s, IDC_FINISH, dux(s, 119) + d, y, bw, bh);
        move_ctl(s, IDCANCEL, dux(s, 176) + d, y, bw, bh);
        move_ctl(s, IDHELP, dux(s, 233) + d, y, bw, bh);
        ch = y + bh + 10;
    }
    RECT wr = { 0, 0, cw, ch };
    AdjustWindowRectEx(&wr, GetWindowLongA(s->dlg, GWL_STYLE), FALSE, GetWindowLongA(s->dlg, GWL_EXSTYLE));
    SetWindowPos(s->dlg, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* a little below and right of the parent, or where the system would put the
 * next window; inside the work area */
static void place_sheet(struct sheet *s)
{
    RECT r, w, wa;
    int x, y;
    if (s->h.hwndParent && GetWindowRect(s->h.hwndParent, &r)) {
        x = r.left + 16;
        y = r.top + 16;
    } else {
        HWND t = CreateWindowExA(0, "Static", NULL, WS_OVERLAPPED, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                 CW_USEDEFAULT, NULL, NULL, cc_inst, NULL);
        SetRect(&r, 0, 0, 0, 0);
        GetWindowRect(t, &r);
        DestroyWindow(t);
        x = r.left;
        y = r.top;
    }
    GetWindowRect(s->dlg, &w);
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0))
        SetRect(&wa, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    x = imax(0, imin(x, (int)(GetSystemMetrics(SM_CXSCREEN) - (w.right - w.left))));
    y = imax(0, imin(y, (int)(wa.bottom - 4 - (w.bottom - w.top))));
    SetWindowPos(s->dlg, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* ------------------------------------------------- the wizard's buttons */

static void set_default(struct sheet *s)
{
    static const int ids[] = { IDC_NEXT, IDC_FINISH, IDC_BACK, IDCANCEL };
    int i = 0;
    while (i < 3 && !usable(s, ids[i]))
        i++;
    s->def = ids[i];
    SendMessageA(s->dlg, DM_SETDEFID, s->def, 0);
}

/* f: the focus before the buttons changed; outside the current page it goes
 * to the default button */
static void focus_default(struct sheet *s, HWND f)
{
    if (f && IsChild(s->dlg, f) && !(s->cur >= 0 && IsChild(s->pg[s->cur].w, f)))
        SetFocus(GetDlgItem(s->dlg, s->def));
}

static void wizard_buttons(struct sheet *s, DWORD f)
{
    HWND was = GetFocus();
    int fin = !!(f & (PSWIZB_FINISH | PSWIZB_DISABLEDFINISH));
    enable_ctl(s, IDC_BACK, f & PSWIZB_BACK);
    enable_ctl(s, IDC_NEXT, f & PSWIZB_NEXT);
    if (!(s->h.dwFlags & PSH_WIZARDHASFINISH)) {
        show_ctl(s, IDC_FINISH, fin);
        show_ctl(s, IDC_NEXT, !fin);
    }
    if (fin)
        enable_ctl(s, IDC_FINISH, !(f & PSWIZB_DISABLEDFINISH));
    set_default(s);
    focus_default(s, was);
}

static void finish_text(struct sheet *s, LPCSTR text)
{
    HWND was = GetFocus();
    if (text)
        SetDlgItemTextA(s->dlg, IDC_FINISH, text);
    show_ctl(s, IDC_BACK, 0);
    show_ctl(s, IDC_NEXT, 0);
    show_ctl(s, IDC_FINISH, 1);
    enable_ctl(s, IDC_FINISH, 1);
    set_default(s);
    focus_default(s, was);
}

/* ----------------------------------------------- the buttons' commands */

static void close_sheet(struct sheet *s)
{
    s->result = s->applied ? (s->restart ? s->restart : 1) : 0;
    s->closed = 1;
    s->cur = -1;            /* PSM_GETCURRENTPAGEHWND: a modeless sheet's program destroys it now */
}

static int apply(struct sheet *s, int ok)
{
    if (notify_page(s, s->cur, PSN_KILLACTIVE, 0))
        return 0;
    for (int i = 0; i < s->n; i++) {
        LRESULT r = notify_page(s, i, PSN_APPLY, ok);
        if (r == PSNRET_INVALID)
            go(s, i, 1, 1);
        if (r == PSNRET_INVALID || r == PSNRET_INVALID_NOCHANGEPAGE)
            return 0;
    }
    s->applied = 1;
    if (ok) {
        for (int i = s->n - 1; i >= 0; i--)
            notify_page(s, i, PSN_LAST_APPLY, 1);
        return 1;
    }
    for (int i = 0; i < s->n; i++)
        s->pg[i].changed = 0;
    HWND a = GetDlgItem(s->dlg, IDC_APPLY);
    if (GetFocus() == a)
        SetFocus(NULL);
    EnableWindow(a, FALSE);
    notify_page(s, s->cur, PSN_SETACTIVE, 0);
    focus_page(s, 0);
    return 1;
}

static void cancel(struct sheet *s)
{
    if (notify_page(s, s->cur, PSN_QUERYCANCEL, 0))
        return;
    for (int i = 0; i < s->n; i++)
        notify_page(s, i, PSN_RESET, 0);
    close_sheet(s);
}

/* Back and Next: the page may stay (-1) or name the page to go to */
static void step_page(struct sheet *s, int step)
{
    LRESULT r = notify_page(s, s->cur, step < 0 ? PSN_WIZBACK : PSN_WIZNEXT, 0);
    if (r == -1)
        return;
    int i = page_of_id(s, r, step);
    if (i >= 0)
        go(s, i, step, 0);
}

static int command(struct sheet *s, int id)
{
    switch (id) {
    case IDOK:
        if (!s->wiz && apply(s, 1))
            close_sheet(s);
        break;
    case IDC_APPLY:
        if (!s->wiz)
            apply(s, 0);
        break;
    case IDCANCEL:
        cancel(s);
        break;
    case IDHELP:
        notify_page(s, s->cur, PSN_HELP, 0);
        break;
    case IDC_BACK: case IDC_NEXT:
        s->def = id;            /* unless the new page chooses its buttons */
        step_page(s, id == IDC_BACK ? -1 : 1);
        break;
    case IDC_FINISH:
        if (!notify_page(s, s->cur, PSN_WIZFINISH, 0)) {
            s->applied = 1;
            close_sheet(s);
        }
        break;
    default:
        return FALSE;
    }
    return TRUE;
}

/* the sheet's part of a message for its dialog: Ctrl+Tab and Ctrl+PgDn go to
 * the next page, with Shift or Ctrl+PgUp to the one before; other keys are
 * the page's first (PSN_TRANSLATEACCELERATOR) */
static int sheet_key(struct sheet *s, MSG *msg)
{
    if (msg->message < WM_KEYFIRST || msg->message > WM_KEYLAST || s->cur < 0)
        return 0;
    if (msg->hwnd != s->dlg && !IsChild(s->dlg, msg->hwnd))
        return 0;
    if (msg->message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x80)) {
        int step = msg->wParam == VK_TAB ? (GetKeyState(VK_SHIFT) & 0x80 ? -1 : 1)
                 : msg->wParam == VK_NEXT ? 1 : msg->wParam == VK_PRIOR ? -1 : 0;
        if (step && s->wiz) {
            if (usable(s, step < 0 ? IDC_BACK : IDC_NEXT))
                step_page(s, step);
            return 1;
        }
        if (step) {
            if (s->n > 1)
                go(s, (s->cur + step + s->n) % s->n, step, 0);
            return 1;
        }
    }
    HWND p = s->pg[s->cur].w, f = GetFocus();
    return f && IsChild(p, f) && notify_page(s, s->cur, PSN_TRANSLATEACCELERATOR, (LPARAM)msg) == PSNRET_MESSAGEHANDLED;
}

/* --------------------------------------------- pages added and removed */

static int page_icon(struct sheet *s, const struct _PSP *hp)
{
    HICON ic = NULL;
    if (hp->p.dwFlags & PSP_USEHICON) {
        ic = hp->p.hIcon;
    } else if (hp->p.dwFlags & PSP_USEICONID) {
        char t[128] = "";
        ic = LoadImageA(hp->p.hInstance, page_str(hp, hp->p.pszIcon, t, sizeof t), IMAGE_ICON, 16, 16, 0);
    }
    if (!ic)
        return -1;
    if (!s->icons && (s->icons = ImageList_Create(16, 16, ILC_MASK | ILC_COLORDDB, 4, 4)))
        SendMessageA(s->tab, TCM_SETIMAGELIST, 0, (LPARAM)s->icons);
    int i = s->icons ? ImageList_ReplaceIcon(s->icons, -1, ic) : -1;
    if (ic != hp->p.hIcon)
        DestroyIcon(ic);
    return i;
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
    ti.mask = TCIF_TEXT | TCIF_IMAGE;
    ti.pszText = t;
    ti.iImage = page_icon(s, hp);
    memmove(&s->pg[at + 1], &s->pg[at], (unsigned)(s->n - at) * sizeof s->pg[0]);
    memset(&s->pg[at], 0, sizeof s->pg[0]);
    s->pg[at].hp = hp;
    s->n++;
    if (s->cur >= at)
        s->cur++;
    SendMessageA(s->tab, TCM_INSERTITEMA, at, (LPARAM)&ti);
    return 1;
}

/* PSM_ADDPAGE and PSM_INSERTPAGE. A PSP_PREMATURE page is made at once; one
 * that can't be stays the caller's */
static int add_page(struct sheet *s, int at, struct _PSP *hp)
{
    if (!insert_page(s, at, hp))
        return 0;
    at = page_index(s, hp);
    if (at < 0 || !(hp->p.dwFlags & PSP_PREMATURE) || make_page(s, at))
        return 1;
    at = page_index(s, hp);
    if (at >= 0)
        take_out(s, at);
    return 0;
}

static void remove_page(struct sheet *s, int i)
{
    if (i < 0 || i >= s->n)
        return;
    struct _PSP *hp = s->pg[i].hp;
    if (i == s->cur) {
        if (i > 0)
            go(s, i - 1, 1, 0);
        else
            go(s, s->n > 1 ? 1 : 0, 1, 1);
        i = page_index(s, hp);
        if (i < 0)
            return;
        if (i == s->cur && s->pg[i].w)
            ShowWindow(s->pg[i].w, SW_HIDE);
    }
    drop_page(s, i);
}

/* the page a message names by its handle or, without a good one, its index */
static int find_page(struct sheet *s, WPARAM idx, LPARAM hp)
{
    int i = page_index(s, (struct _PSP *)hp);
    return i >= 0 ? i : (int)idx;
}

static void page_changed(struct sheet *s, HWND w, int on)
{
    int any = 0, i = page_of_window(s, w);
    if (i < 0)
        i = s->cur;
    if (s->wiz || i < 0 || s->closed)
        return;
    s->pg[i].changed = on;
    for (i = 0; i < s->n; i++)
        any |= s->pg[i].changed;
    enable_ctl(s, IDC_APPLY, any);
}

/* ---------------------------------------------- the header of a wizard 97 */

static void set_header(struct sheet *s, int i, LPCSTR text, int sub)
{
    if (i < 0 || i >= s->n)
        return;
    char **p = sub ? &s->pg[i].hp->sub : &s->pg[i].hp->head, *t = cc_strdup(text);
    mem_free(*p);
    *p = t;
    if (i == s->cur) {
        RECT r;
        GetClientRect(s->dlg, &r);
        r.bottom = HEADER_CY;
        InvalidateRect(s->dlg, &r, TRUE);
    }
}

static void paint_header(struct sheet *s, HDC dc)
{
    RECT r, t;
    GetClientRect(s->dlg, &r);
    r.bottom = HEADER_CY;
    int right = r.right - 5;
    if (s->head && (s->h.dwFlags & WIZ97_OLD)) {
        tile(dc, &r, s->head);
    } else if (s->head) {
        BITMAP m;
        FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
        if (GetObjectA(s->head, sizeof m, &m)) {
            right -= m.bmWidth;
            draw_bitmap(dc, s->head, right, 5);
        }
    }
    const struct _PSP *hp = s->pg[s->cur].hp;
    HFONT f = (HFONT)SendMessageA(s->dlg, WM_GETFONT, 0, 0);
    if (!s->bold) {
        LOGFONTA lf;
        if (GetObjectA(f, sizeof lf, &lf)) {
            lf.lfWeight = FW_BOLD;
            s->bold = CreateFontIndirectA(&lf);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    HGDIOBJ o = SelectObject(dc, s->bold ? s->bold : f);
    SetRect(&t, 22, 10, right, 25);
    if (hp->head)
        DrawTextA(dc, hp->head, -1, &t, DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, f);
    SetRect(&t, 44, 25, right, HEADER_CY);
    if (hp->sub)
        DrawTextA(dc, hp->sub, -1, &t, DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, o);
}

/* -------------------------------------------------- the sheet's dialog */

static void init_sheet(struct sheet *s, HWND d, struct _PSP **list, int n)
{
    DWORD fl = s->h.dwFlags;
    s->dlg = d;
    s->tab = GetDlgItem(d, IDC_TABCTL);
    s->def = IDC_NEXT;
    if (!s->wiz)
        set_title(s, fl, s->h.pszCaption);
    else
        SetWindowTextA(d, "");      /* until the first page gives its own */
    if (fl & (PSH_USEHICON | PSH_USEICONID)) {
        HICON ic = fl & PSH_USEHICON ? s->h.hIcon
                                     : LoadImageA(s->h.hInstance, s->h.pszIcon, IMAGE_ICON, 16, 16, LR_SHARED);
        SendMessageA(d, WM_SETICON, ICON_SMALL, (LPARAM)ic);
    }
    s->help = !!(fl & PSH_HASHELP);
    for (int i = 0; i < n; i++) {
        insert_page(s, i, list[i]);
        if (list[i]->p.dwFlags & PSP_HASHELP)
            s->help = 1;
    }
    if (!s->help)
        show_ctl(s, IDHELP, 0);
    if (fl & PSH_NOAPPLYNOW)
        show_ctl(s, IDC_APPLY, 0);
    if (fl & PSH_WIZARDHASFINISH)
        show_ctl(s, IDC_FINISH, 1);
    if ((fl & PSH_USECALLBACK) && s->h.pfnCallback)
        s->h.pfnCallback(d, PSCB_INITIALIZED, 0);
    layout(s);
    place_sheet(s);
    SetFocus(GetNextDlgTabItem(d, NULL, FALSE));
    go(s, s->start, 1, 1);
    for (int i = 0; i < s->n; i++)
        if ((s->pg[i].hp->p.dwFlags & PSP_PREMATURE) && !make_page(s, i))
            drop_page(s, i--);
}

struct init {               /* WM_INITDIALOG's lParam */
    struct sheet *s;
    struct _PSP **list;
    int n;
};

static void release_sheet(struct sheet *s)
{
    if (--s->refs)
        return;
    if (s->own_mark)
        DeleteObject(s->mark);
    if (s->own_head)
        DeleteObject(s->head);
    if (s->bold)
        DeleteObject(s->bold);
    if (s->icons)
        ImageList_Destroy(s->icons);
    mem_free(s);
}

#define RET(v) do { SetWindowLongA(d, DWL_MSGRESULT, (LONG)(v)); return TRUE; } while (0)

static BOOL sheet_message(struct sheet *s, HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    char text[256];
    switch (m) {
    case WM_COMMAND:            /* only PSM_PRESSBUTTON asks a page without PSP_HASHELP */
        if (LOWORD(wp) == IDHELP && !usable(s, IDHELP))
            return TRUE;
        return command(s, LOWORD(wp));
    case WM_SYSCOMMAND:         /* closes also after PSM_CANCELTOCLOSE, without a Cancel button */
        if ((wp & 0xFFF0) != SC_CLOSE)
            break;
        cancel(s);
        RET(0);
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (n->hwndFrom != s->tab)
            break;
        if (n->code == TCN_SELCHANGING)
            RET(notify_page(s, s->cur, PSN_KILLACTIVE, 0) != 0);
        if (n->code == TCN_SELCHANGE)
            RET(go(s, (int)SendMessageA(s->tab, TCM_GETCURSEL, 0, 0), 1, 1));
        break;
    }
    case WM_PAINT: {
        if (!(s->h.dwFlags & WIZ97) || s->cur < 0 || is_outer(s, s->cur))
            break;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(d, &ps);
        paint_header(s, dc);
        EndPaint(d, &ps);
        RET(0);
    }

    case PSM_SETCURSEL:
        RET(go(s, find_page(s, wp, lp), 1, 0));
    case PSM_SETCURSELID: {
        int i = page_of_id(s, lp, 1);
        RET(i >= 0 && go(s, i, 1, 0));
    }
    case PSM_REMOVEPAGE:
        remove_page(s, find_page(s, wp, lp));
        RET(0);
    case PSM_ADDPAGE:
        RET(add_page(s, s->n, page_of((void *)lp, s->wide)));
    case PSM_INSERTPAGE: {      /* after the page wp, a handle, or at an index */
        int at = HIWORD(wp) ? page_index(s, (struct _PSP *)wp) + 1 : (int)wp;
        if (HIWORD(wp) && !at)
            RET(FALSE);
        RET(add_page(s, at, page_of((void *)lp, s->wide)));
    }
    case PSM_INDEXTOPAGE:
        RET(wp < (WPARAM)s->n ? s->pg[wp].hp : NULL);
    case PSM_INDEXTOHWND:
        RET(wp < (WPARAM)s->n ? s->pg[wp].w : NULL);
    case PSM_INDEXTOID:
        if (wp >= (WPARAM)s->n || (s->pg[wp].hp->p.dwFlags & PSP_DLGINDIRECT) || HIWORD(s->pg[wp].hp->p.pszTemplate))
            RET(0);
        RET(s->pg[wp].hp->p.pszTemplate);
    case PSM_PAGETOINDEX:
        RET(page_index(s, (struct _PSP *)lp));
    case PSM_HWNDTOINDEX:
        RET(page_of_window(s, (HWND)wp));
    case PSM_IDTOINDEX:
        RET(page_of_id(s, lp, 0));
    case PSM_CHANGED: case PSM_UNCHANGED:
        page_changed(s, (HWND)wp, m == PSM_CHANGED);
        RET(0);
    case PSM_APPLY:
        RET(apply(s, 0));
    case PSM_SETTITLEA:
        set_title(s, (DWORD)wp, (LPCSTR)lp);
        RET(0);
    case PSM_SETTITLEW:
        set_title(s, (DWORD)wp, sheet_str((LPCWSTR)lp, text, sizeof text));
        RET(0);
    case PSM_PRESSBUTTON: {
        static const int ids[] = { IDC_BACK, IDC_NEXT, IDC_FINISH, IDOK, IDC_APPLY, IDCANCEL, IDHELP };
        if (wp < sizeof ids / sizeof ids[0])
            command(s, ids[wp]);
        RET(0);
    }
    case PSM_QUERYSIBLINGS:
        for (int i = 0; i < s->n; i++) {
            LRESULT r = s->pg[i].w ? SendMessageA(s->pg[i].w, PSM_QUERYSIBLINGS, wp, lp) : 0;
            if (r)
                RET(r);
        }
        RET(0);
    case PSM_CANCELTOCLOSE:
        if (!s->wiz) {
            LoadStringA(cc_inst, IDS_CLOSE, text, sizeof text);
            SetDlgItemTextA(d, IDOK, text);
        }
        enable_ctl(s, IDCANCEL, 0);
        RET(0);
    case PSM_RESTARTWINDOWS:
        s->restart |= ID_PSRESTARTWINDOWS;
        RET(0);
    case PSM_REBOOTSYSTEM:
        s->restart |= ID_PSREBOOTSYSTEM;
        RET(0);
    case PSM_GETRESULT:
        RET(s->result);
    case PSM_GETTABCONTROL:
        RET(s->tab);
    case PSM_GETCURRENTPAGEHWND:
        RET(s->cur < 0 ? NULL : s->pg[s->cur].w);
    case PSM_ISDIALOGMESSAGE: {
        MSG *msg = (MSG *)lp;
        if (!msg || (msg->hwnd != d && !IsChild(d, msg->hwnd)))
            RET(FALSE);
        RET(sheet_key(s, msg) || IsDialogMessageA(d, msg));
    }
    case PSM_RECALCPAGESIZES:
        layout(s);
        for (int i = 0; i < s->n; i++)
            if (s->pg[i].w) {
                const RECT *r = is_outer(s, i) ? &s->outer : &s->area;
                SetWindowPos(s->pg[i].w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
        RET(TRUE);
    case PSM_SETWIZBUTTONS:
        if (s->wiz)
            wizard_buttons(s, (DWORD)lp);
        RET(0);
    case PSM_SETFINISHTEXTA:
        if (s->wiz)
            finish_text(s, (LPCSTR)lp);
        RET(0);
    case PSM_SETFINISHTEXTW:
        if (s->wiz)
            finish_text(s, sheet_str((LPCWSTR)lp, text, sizeof text));
        RET(0);
    case PSM_SETHEADERTITLEA: case PSM_SETHEADERSUBTITLEA:
        set_header(s, (int)wp, (LPCSTR)lp, m == PSM_SETHEADERSUBTITLEA);
        RET(0);
    case PSM_SETHEADERTITLEW: case PSM_SETHEADERSUBTITLEW:
        set_header(s, (int)wp, sheet_str((LPCWSTR)lp, text, sizeof text), m == PSM_SETHEADERSUBTITLEW);
        RET(0);
    }
    return FALSE;
}

static INT_PTR WINAPI sheet_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct sheet *s = (struct sheet *)GetWindowLongA(d, DWL_USER);
    if (m == WM_INITDIALOG) {
        struct init *in = (struct init *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)in->s);
        in->s->refs++;              /* the window's */
        init_sheet(in->s, d, in->list, in->n);
        return FALSE;
    }
    if (!s)
        return FALSE;
    if (m == WM_NCDESTROY) {
        /* the pages' windows went before, as children */
        for (int i = s->n - 1; i >= 0; i--) {
            s->n = i;
            DestroyPropertySheetPage(s->pg[i].hp);
        }
        s->cur = -1;
        s->closed = 1;
        SetWindowLongA(d, DWL_USER, 0);
        release_sheet(s);
        return FALSE;
    }
    s->refs++;                      /* a page may destroy the sheet from a notification */
    BOOL r = sheet_message(s, d, m, wp, lp);
    release_sheet(s);
    return r;
}

/* the watermark and the header's bitmap: the program's or from its resources */
static void load_bitmaps(struct sheet *s)
{
    DWORD fl = s->h.dwFlags;
    if (!(fl & WIZ97) || s->h.dwSize < sizeof s->h)
        return;
    if (fl & PSH_WATERMARK) {
        s->own_mark = !(fl & PSH_USEHBMWATERMARK);
        s->mark = s->own_mark ? LoadBitmapA(s->h.hInstance, s->h.pszbmWatermark) : s->h.hbmWatermark;
    }
    if (fl & PSH_HEADER) {
        s->own_head = !(fl & PSH_USEHBMHEADER);
        s->head = s->own_head ? LoadBitmapA(s->h.hInstance, s->h.pszbmHeader) : s->h.hbmHeader;
    }
}

/* pStartPage: the page with this title, a string or a string resource */
static int start_page(const struct sheet *s, struct _PSP **list, int n)
{
    if (!(s->h.dwFlags & PSH_USEPSTARTPAGE))
        return s->h.nStartPage < (UINT)n ? (int)s->h.nStartPage : 0;
    char want[256] = "", t[256];
    if (HIWORD((UINT_PTR)s->h.pStartPage))
        strncpy_(want, s->h.pStartPage, sizeof want);
    else
        LoadStringA(s->h.hInstance, LOWORD((UINT_PTR)s->h.pStartPage), want, sizeof want);
    for (int i = 0; want[0] && i < n; i++) {
        page_title(list[i], t, sizeof t);
        if (!stricmp_(t, want))
            return i;
    }
    return 0;
}

/* the pages of a wide sheet are Unicode; its own strings come in ANSI */
static INT_PTR property_sheet(LPCPROPSHEETHEADERA h, int wide)
{
    if (!h->nPages)
        return -1;
    struct sheet *s = mem_alloc(sizeof *s);
    if (!s)
        return -1;
    memcpy(&s->h, h, imin((int)h->dwSize, (int)sizeof s->h));
    s->refs = 1;
    s->wide = wide;
    s->cur = -1;
    s->wiz = !!(h->dwFlags & WIZANY);
    load_bitmaps(s);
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
    s->start = start_page(s, list, n);

    /* the template, with room for a PSCB_PRECREATE callback to change it */
    HRSRC r = FindResourceA(cc_inst, MAKEINTRESOURCEA(s->wiz ? IDD_WIZARD : IDD_SHEET), (LPCSTR)RT_DIALOG);
    HGLOBAL g = r ? LoadResource(cc_inst, r) : NULL;
    DWORD sz = r ? SizeofResource(cc_inst, r) : 0;
    void *t = g && sz ? mem_alloc(2 * sz) : NULL;
    HWND d = NULL, owner = h->hwndParent, back = NULL;
    while (owner && (GetWindowLongA(owner, GWL_STYLE) & WS_CHILD))
        owner = GetParent(owner);
    int modal = !(h->dwFlags & PSH_MODELESS), re = 0;
    if (t) {
        memcpy(t, LockResource(g), sz);
        if ((h->dwFlags & PSH_USECALLBACK) && h->pfnCallback)
            h->pfnCallback(NULL, PSCB_PRECREATE, (LPARAM)t);
        /* the owner is disabled until the sheet closes */
        if (modal && owner && IsWindowEnabled(owner)) {
            back = GetFocus();
            re = 1;
            EnableWindow(owner, FALSE);
        }
        struct init in = { s, list, n };
        d = CreateDialogIndirectParamA(cc_inst, t, h->hwndParent, sheet_proc, (LPARAM)&in);
        mem_free(t);
    }
    INT_PTR res = -1;
    if (!d) {
        if (!s->dlg)                /* no WM_INITDIALOG: the pages are still ours */
            for (int i = n - 1; i >= 0; i--)
                DestroyPropertySheetPage(list[i]);
    } else if (!modal) {
        res = (INT_PTR)d;
    } else if (s->cur < 0 && !s->closed) {
        res = 0;                    /* no page of it could be made */
    } else {
        MSG msg;
        while (!s->closed) {
            if (!GetMessageA(&msg, NULL, 0, 0)) {
                PostQuitMessage((int)msg.wParam);
                break;
            }
            if (!sheet_key(s, &msg) && (s->closed || !IsDialogMessageA(d, &msg))) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }
        res = s->result;
    }
    if (re)
        EnableWindow(owner, TRUE);
    if (d && modal && IsWindow(d)) {
        DestroyWindow(d);
        if (owner && IsWindow(owner)) {
            SetActiveWindow(owner);
            if (back && IsWindow(back))
                SetFocus(back);
        }
    }
    release_sheet(s);
    return res;
}

EXPORT INT_PTR WINAPI PropertySheetA(LPCPROPSHEETHEADERA h)
{
    return !h || h->dwSize < PROPSHEETHEADERA_V1_SIZE ? -1 : property_sheet(h, 0);
}

EXPORT INT_PTR WINAPI PropertySheetW(LPCPROPSHEETHEADERW h)
{
    if (!h || h->dwSize < PROPSHEETHEADERW_V1_SIZE)
        return -1;
    char cap[256], start[256], icon[128], mark[128], head[128];
    PROPSHEETHEADERA a;         /* the same structure but for its strings */
    memset(&a, 0, sizeof a);
    memcpy(&a, h, imin((int)h->dwSize, (int)sizeof a));
    a.dwSize = imin((int)h->dwSize, (int)sizeof a);
    a.pszCaption = sheet_str(h->pszCaption, cap, sizeof cap);
    if (h->dwFlags & PSH_USEPSTARTPAGE)
        a.pStartPage = sheet_str(h->pStartPage, start, sizeof start);
    if ((h->dwFlags & (PSH_USEICONID | PSH_USEHICON)) == PSH_USEICONID)
        a.pszIcon = sheet_str(h->pszIcon, icon, sizeof icon);
    if (h->dwSize >= sizeof *h && (h->dwFlags & WIZ97)) {
        if ((h->dwFlags & (PSH_WATERMARK | PSH_USEHBMWATERMARK)) == PSH_WATERMARK)
            a.pszbmWatermark = sheet_str(h->pszbmWatermark, mark, sizeof mark);
        if ((h->dwFlags & (PSH_HEADER | PSH_USEHBMHEADER)) == PSH_HEADER)
            a.pszbmHeader = sheet_str(h->pszbmHeader, head, sizeof head);
    }
    return property_sheet(&a, 1);
}
