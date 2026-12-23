/* SPDX-License-Identifier: GPL-2.0-or-later
 * The WinEvents of COMCTL32's controls: which events a message, a key or a
 * click causes, for which item, and where they come among the
 * notifications. Every case makes a record. GUITEST compares a checksum
 * of the records of a group with the one of Windows 98 SE. CCEVENT.EXE
 * (CCEVENTS_MAIN) is only this, for Windows 98 too, where GUITEST does not
 * load, and prints the records:
 *   <notification>, {scroll message}, (command), [event window child /items then] */
#include "guitest.h"
#include <commctrl.h>
#ifdef CCEVENTS_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 280
#include "records.h"

static HWND par, ctl;
static int logging;
static HWND also;                       /* a part of the control with a window of its own */
static UINT counts;                     /* the message that tells the number of items */
static int no_notes;                    /* the notifications are not recorded */
static UINT refuse;                     /* this notification is answered TRUE */

/* A tree view's items are said by their handles: which is which, in the
 * order they came. */
static LONG tv_seen[40];
static int tv_n;
static int tv_child(LONG child, int fresh)
{
    int i = tv_n;
    while (i && tv_seen[i - 1] != child)
        i--;
    if ((fresh || !i) && child && tv_n < 40 && (fresh || !tv_n))
        tv_seen[tv_n++] = child, i = tv_n;
    return child ? i ? i : -1 : 0;
}

static VOID CALLBACK on_event(HWINEVENTHOOK k, DWORD e, HWND h, LONG obj, LONG child, DWORD tid, DWORD ms)
{
    (void)k, (void)tid, (void)ms;
    if (!logging || obj == OBJID_CURSOR || obj == OBJID_CARET || !h)
        return;
    int who = h == ctl ? 'c' : h == also ? 'h' : 0;
    /* what USER32 tells of the windows is not the matter here */
    if (!who || obj != OBJID_CLIENT)
        return;
    if (counts == TVM_GETCOUNT)
        child = tv_child(child, e == EVENT_OBJECT_CREATE);
    P4(" [%x %c %d", e, who, child, 0);
    if (counts && who == 'c' && e != EVENT_OBJECT_FOCUS)
        P1(" /%d", SendMessageA(h, counts, 0, 0));
    put("]");
}

static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)lp;
        if (n->code == LVN_GETDISPINFOA) {
            NMLVDISPINFOA *d = (NMLVDISPINFOA *)lp;
            if ((d->item.mask & LVIF_TEXT) && d->item.pszText && d->item.cchTextMax > 1)
                lstrcpynA(d->item.pszText, "own", d->item.cchTextMax);
            return 0;
        }
        if (logging && !no_notes && (int)n->code < 0 && n->hwndFrom == ctl && n->code != NM_CUSTOMDRAW && n->code != LVN_ODCACHEHINT &&
            n->code != NM_RELEASEDCAPTURE && n->code != LVN_HOTTRACK && n->code != NM_SETCURSOR && n->code != NM_NCHITTEST)
            P1(" <%d>", -(int)n->code);
        if (n->code == TVN_ENDLABELEDITA || n->code == LVN_ENDLABELEDITA)
            return TRUE;
        return refuse && n->code == refuse;
    }
    if (logging && m == WM_COMMAND && (HWND)lp == ctl)
        P1(" (%d)", LOWORD(wp));
    if (logging && (m == WM_HSCROLL || m == WM_VSCROLL))
        P2(" {%d %d}", LOWORD(wp), HIWORD(wp));
    return DefWindowProcA(h, m, wp, lp);
}

#define S(m, w, l) SendMessageA(ctl, m, (WPARAM)(w), (LPARAM)(l))
#define T(name, ...) do { begin(name); __VA_ARGS__; finish(); } while (0)
/* A case whose notifications are not those of Windows 98 (docs/testing/win32.md): only the events */
#define E(name, ...) do { no_notes = 1; T(name, __VA_ARGS__); no_notes = 0; } while (0)
static void begin(const char *name) { put(name); put(":"); logging = 1; }
static void finish(void)
{
    pump();
    UpdateWindow(ctl);
    logging = 0;
    end_rec();
}
static void make(const char *cls, DWORD style, int w, int h)
{
    also = NULL;
    counts = 0;
    ctl = CreateWindowExA(0, cls, "", WS_CHILD | WS_VISIBLE | style, 10, 10, w, h, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
    pump();
}
static void end(void)
{
    begin("destroy");
    DestroyWindow(ctl);
    logging = 0;
    end_rec();
    ctl = also = NULL;
    SetFocus(par);
    pump();
}
static void key(int vk) { S(WM_KEYDOWN, vk, 1); S(WM_KEYUP, vk, 0xC0000001); }
static void click(int x, int y)
{
    PostMessageA(ctl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    PostMessageA(ctl, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    pump();
}
static void drag(int x, int y, int to)
{
    PostMessageA(ctl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    for (int i = 1; i <= 4; i++)
        PostMessageA(ctl, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + (to - x) * i / 4, y));
    PostMessageA(ctl, WM_LBUTTONUP, 0, MAKELPARAM(to, y));
    pump();
}

/* ------------------------------------------------------------- header */

static int hd_ins(int i, const char *t, int w)
{
    HDITEMA h = { .mask = HDI_TEXT | HDI_WIDTH | HDI_FORMAT, .cxy = w, .pszText = (LPSTR)t, .fmt = HDF_LEFT };
    return (int)S(HDM_INSERTITEMA, i, &h);
}
static void hd_order(int n)
{
    int o[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    P1(" =%d", S(HDM_GETORDERARRAY, n, o));
    for (int i = 0; i < n; i++)
        P1(" %d", o[i]);
}
static void headers(void)
{
    HDITEMA h;
    make(WC_HEADERA, HDS_BUTTONS | HDS_DRAGDROP | HDS_HORZ, 300, 20);
    counts = HDM_GETITEMCOUNT;
    T("insert", hd_ins(0, "a", 60));
    T("insert at end", hd_ins(9, "b", 60));
    T("insert first", hd_ins(0, "c", 60));
    T("insert nothing", zero(&h, sizeof h); S(HDM_INSERTITEMA, 0, &h));
    T("insert null", S(HDM_INSERTITEMA, 0, 0));
    T("insert with order", zero(&h, sizeof h); h.mask = HDI_WIDTH | HDI_ORDER; h.cxy = 40; h.iOrder = 1; S(HDM_INSERTITEMA, 3, &h));
    T("text", zero(&h, sizeof h); h.mask = HDI_TEXT; h.pszText = (LPSTR)"new"; S(HDM_SETITEMA, 1, &h));
    T("width", zero(&h, sizeof h); h.mask = HDI_WIDTH; h.cxy = 50; S(HDM_SETITEMA, 1, &h));
    T("order", zero(&h, sizeof h); h.mask = HDI_ORDER; h.iOrder = 0; S(HDM_SETITEMA, 2, &h); hd_order(4));
    T("same order", S(HDM_SETITEMA, 2, &h); hd_order(4));
    T("bad item", S(HDM_SETITEMA, 20, &h));
    int ord[4] = { 0, 1, 2, 3 };
    T("order array", P1(" r%d", S(HDM_SETORDERARRAY, 4, ord)); hd_order(4));
    T("same order array", S(HDM_SETORDERARRAY, 4, ord));
    T("order array too long", P1(" r%d", S(HDM_SETORDERARRAY, 5, ord)); hd_order(4));
    T("order array of two", ord[0] = 1; ord[1] = 0; P1(" r%d", S(HDM_SETORDERARRAY, 2, ord)); hd_order(4));
    T("order array null", P1(" r%d", S(HDM_SETORDERARRAY, 4, 0)));
    ord[0] = 0, ord[1] = 1;
    S(HDM_SETORDERARRAY, 4, ord);
    T("click", click(20, 8));
    E("divider", drag(60, 8, 80));
    T("drag item", drag(20, 8, 110); hd_order(4));
    T("hot divider", S(HDM_SETHOTDIVIDER, 0, 2); S(HDM_SETHOTDIVIDER, 0, -1));
    T("font", S(WM_SETFONT, GetStockObject(DEFAULT_GUI_FONT), 1));
    T("focus", SetFocus(ctl));
    T("delete last", S(HDM_DELETEITEM, 3, 0));
    T("delete", S(HDM_DELETEITEM, 0, 0));
    T("delete none", S(HDM_DELETEITEM, 7, 0));
    end();
    make(WC_HEADERA, HDS_HORZ | HDS_HIDDEN, 300, 20);
    T("insert hidden", hd_ins(0, "a", 60));
    end();
}

/* ---------------------------------------------------------- list view */

static int lv_ins(int i, const char *t, UINT st)
{
    LVITEMA l = { .mask = LVIF_TEXT | LVIF_STATE | LVIF_PARAM, .iItem = i, .pszText = (LPSTR)t, .state = st, .stateMask = ~0u, .lParam = 10 - i };
    return (int)S(LVM_INSERTITEMA, 0, &l);
}
static void lv_state(int i, UINT st, UINT mask)
{
    LVITEMA l = { .stateMask = mask, .state = st };
    S(LVM_SETITEMSTATE, i, &l);
}
static int lv_col(int i, const char *t, int w)
{
    LVCOLUMNA c = { .mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM, .cx = w, .pszText = (LPSTR)t, .iSubItem = i };
    return (int)S(LVM_INSERTCOLUMNA, i, &c);
}
static int CALLBACK lv_cmp(LPARAM a, LPARAM b, LPARAM c) { (void)c; return a < b ? -1 : a > b; }
static void lv_click(int i)
{
    RECT r = { LVIR_LABEL, 0, 0, 0 };
    S(LVM_GETITEMRECT, i, &r);
    click(r.left + 4, (r.top + r.bottom) / 2);
}
/* the items with the selection and the focus */
static void lv_where(void)
{
    put(" =");
    for (int i = -1; (i = (int)S(LVM_GETNEXTITEM, i, LVNI_SELECTED)) >= 0;)
        P1(" s%d", i);
    P1(" f%d", S(LVM_GETNEXTITEM, -1, LVNI_FOCUSED));
}
static void lv_view(const char *what, DWORD style)
{
    LVITEMA l;
    make(WC_LISTVIEWA, style | LVS_SHOWSELALWAYS | LVS_EDITLABELS | WS_TABSTOP, 300, 200);
    counts = LVM_GETITEMCOUNT;
    put(what);
    end_rec();
    if ((style & LVS_TYPEMASK) == LVS_REPORT) {
        also = (HWND)S(LVM_GETHEADER, 0, 0);
        T("column", lv_col(0, "a", 100));
        also = (HWND)S(LVM_GETHEADER, 0, 0);
        T("column 1", lv_col(1, "b", 100));
        T("column 2", lv_col(2, "c", 60));
        T("column width", S(LVM_SETCOLUMNWIDTH, 1, 80));
        T("column delete", S(LVM_DELETECOLUMN, 2, 0));
        int ord[2] = { 1, 0 };
        T("column order", S(LVM_SETCOLUMNORDERARRAY, 2, ord));
    }
    T("insert", lv_ins(0, "one", 0));
    T("insert at end", lv_ins(50, "two", 0));
    T("insert first", lv_ins(0, "three", 0));
    T("insert selected", lv_ins(1, "four", LVIS_SELECTED | LVIS_FOCUSED));
    T("insert null", S(LVM_INSERTITEMA, 0, 0));
    T("text", zero(&l, sizeof l); l.pszText = (LPSTR)"text"; S(LVM_SETITEMTEXTA, 0, &l));
    T("same text", S(LVM_SETITEMTEXTA, 0, &l));
    T("text of column 1", l.iSubItem = 1; S(LVM_SETITEMTEXTA, 0, &l));
    T("lparam", zero(&l, sizeof l); l.mask = LVIF_PARAM; l.lParam = 3; S(LVM_SETITEMA, 0, &l));
    T("image", l.mask = LVIF_IMAGE; l.iImage = 1; S(LVM_SETITEMA, 0, &l));
    T("text and image", l.mask = LVIF_IMAGE | LVIF_TEXT; l.iImage = 2; l.pszText = (LPSTR)"both"; S(LVM_SETITEMA, 0, &l));
    T("indent", l.mask = LVIF_INDENT; l.iIndent = 1; S(LVM_SETITEMA, 0, &l));
    T("select", lv_state(2, LVIS_SELECTED, LVIS_SELECTED));
    T("same state", lv_state(2, LVIS_SELECTED, LVIS_SELECTED));
    T("focus item", lv_state(2, LVIS_FOCUSED, LVIS_FOCUSED));
    T("both", lv_state(0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED));
    T("cut", lv_state(0, LVIS_CUT, LVIS_CUT));
    T("drop target", lv_state(0, LVIS_DROPHILITED, LVIS_DROPHILITED));
    T("state image", lv_state(0, INDEXTOSTATEIMAGEMASK(1), LVIS_STATEIMAGEMASK));
    T("unselect", lv_state(0, 0, LVIS_SELECTED));
    T("unfocus", lv_state(0, 0, LVIS_FOCUSED));
    T("select all", lv_state(-1, LVIS_SELECTED, LVIS_SELECTED));
    T("unselect all", lv_state(-1, 0, LVIS_SELECTED | LVIS_CUT | LVIS_DROPHILITED | LVIS_FOCUSED));
    T("window focus", SetFocus(ctl));
    lv_state(1, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
    T("focus away", SetFocus(par));
    T("focus with an item", SetFocus(ctl));
    T("item focus in focus", lv_state(2, LVIS_FOCUSED, LVIS_FOCUSED));
    T("item select in focus", lv_state(2, LVIS_SELECTED, LVIS_SELECTED));
    T("item both in focus", lv_state(0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED));
    T("focus none in focus", lv_state(0, 0, LVIS_FOCUSED));
    T("key down", key(VK_DOWN));
    T("key down again", key(VK_DOWN));
    T("key up", key(VK_UP));
    T("key right", key(VK_RIGHT));
    T("key end", key(VK_END));
    T("key home", key(VK_HOME));
    T("key space", key(VK_SPACE));
    E("letter", S(WM_CHAR, 'o', 1));
    T("click", lv_click(1));
    T("click same", lv_click(1));
    T("click nothing", click(280, 170));
    T("click with nothing chosen", lv_click(2));
    T("check boxes", S(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES));
    T("check", lv_state(1, INDEXTOSTATEIMAGEMASK(2), LVIS_STATEIMAGEMASK));
    T("no check boxes", S(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, 0));
    T("edit", S(LVM_EDITLABELA, 1, 0));
    T("edit end", SetWindowTextA((HWND)S(LVM_GETEDITCONTROL, 0, 0), "typed"); SendMessageA((HWND)S(LVM_GETEDITCONTROL, 0, 0), WM_KEYDOWN, VK_RETURN, 1));
    T("edit cancel", S(LVM_EDITLABELA, 1, 0); SendMessageA((HWND)S(LVM_GETEDITCONTROL, 0, 0), WM_KEYDOWN, VK_ESCAPE, 1));
    T("sort", S(LVM_SORTITEMS, 0, lv_cmp); lv_where());
    T("sort again", S(LVM_SORTITEMS, 0, lv_cmp); lv_where());
    T("move", S(LVM_SETITEMPOSITION, 1, MAKELPARAM(150, 100)));
    T("arrange", S(LVM_ARRANGE, LVA_DEFAULT, 0));
    T("redraw items", S(LVM_REDRAWITEMS, 0, 2));
    T("update", S(LVM_UPDATE, 1, 0));
    T("count 100", S(LVM_SETITEMCOUNT, 100, 0));
    T("hot item", S(LVM_SETHOTITEM, 1, 0); S(LVM_SETHOTITEM, -1, 0));
    T("mark", S(LVM_SETSELECTIONMARK, 0, 1));
    T("no redraw", S(WM_SETREDRAW, 0, 0); lv_ins(1, "x", 0); S(LVM_DELETEITEM, 1, 0); S(WM_SETREDRAW, 1, 0); lv_where());
    lv_state(0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
    T("delete other", S(LVM_DELETEITEM, 3, 0));
    T("delete focused", S(LVM_DELETEITEM, 0, 0); lv_where());
    T("delete none", S(LVM_DELETEITEM, 9, 0));
    zero(&l, sizeof l);
    l.pszText = (LPSTR)"both";
    T("text and state", l.mask = LVIF_TEXT | LVIF_STATE; l.state = l.stateMask = LVIS_SELECTED | LVIS_FOCUSED; S(LVM_SETITEMA, 0, &l));
    T("text and state away", l.state = 0; S(LVM_SETITEMA, 0, &l));
    logging = 0;
    for (int i = 0; i < 40; i++)
        lv_ins(i, "many", 0);
    pump();
    T("scroll", S(LVM_SCROLL, 0, 64); lv_where());
    T("ensure visible", S(LVM_ENSUREVISIBLE, 39, 0));
    lv_state(41, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
    T("page up", key(VK_PRIOR));
    T("size", MoveWindow(ctl, 10, 10, 280, 180, TRUE));
    T("other view", SetWindowLongA(ctl, GWL_STYLE, GetWindowLongA(ctl, GWL_STYLE) ^ LVS_LIST));
    T("delete all", S(LVM_DELETEALLITEMS, 0, 0));
    T("delete all of nothing", S(LVM_DELETEALLITEMS, 0, 0));
    lv_ins(0, "last", 0);
    lv_ins(1, "last", LVIS_FOCUSED);
    end();
}
static void lv_owned(void)
{
    make(WC_LISTVIEWA, LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS, 300, 200);
    counts = LVM_GETITEMCOUNT;
    lv_col(0, "a", 100);
    T("count", S(LVM_SETITEMCOUNT, 5, 0));
    T("same count", S(LVM_SETITEMCOUNT, 5, 0));
    T("more", S(LVM_SETITEMCOUNT, 7, 0));
    T("fewer", S(LVM_SETITEMCOUNT, 4, 0));
    T("no scroll", S(LVM_SETITEMCOUNT, 6, LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL));
    T("select", lv_state(2, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED));
    T("focus", SetFocus(ctl));
    T("select in focus", lv_state(3, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED));
    T("key", key(VK_DOWN));
    T("all", lv_state(-1, LVIS_SELECTED, LVIS_SELECTED));
    T("none", lv_state(-1, 0, LVIS_SELECTED));
    T("click", lv_click(1));
    T("insert", lv_ins(0, "x", 0));
    T("delete", S(LVM_DELETEITEM, 1, 0));
    T("delete all", S(LVM_DELETEALLITEMS, 0, 0));
    S(LVM_SETITEMCOUNT, 3, 0);
    T("count 0", S(LVM_SETITEMCOUNT, 0, 0));
    end();
}

static void lv_small(void)
{
    make(WC_LISTVIEWA, LVS_SMALLICON, 300, 200);
    lv_ins(0, "a", 0);
    lv_ins(1, "b", 0);
    T("arrange", S(LVM_ARRANGE, LVA_DEFAULT, 0));
    T("arrange left", S(LVM_ARRANGE, LVA_ALIGNLEFT, 0));
    T("snap", S(LVM_ARRANGE, LVA_SNAPTOGRID, 0));
    T("move", S(LVM_SETITEMPOSITION, 1, MAKELPARAM(150, 100)));
    refuse = LVN_ITEMCHANGING;
    T("select refused", lv_state(0, LVIS_SELECTED, LVIS_SELECTED));
    refuse = 0;
    end();
}

/* ---------------------------------------------------------- tree view */

static HTREEITEM tv_ins(HTREEITEM p, HTREEITEM after, const char *t)
{
    TVINSERTSTRUCTA i = { .hParent = p, .hInsertAfter = after, .item = { .mask = TVIF_TEXT | TVIF_PARAM, .pszText = (LPSTR)t, .lParam = t[0] } };
    return (HTREEITEM)S(TVM_INSERTITEMA, 0, &i);
}
static void tv_set(HTREEITEM h, UINT mask, UINT st, UINT stm, const char *t)
{
    TVITEMA i = { .mask = mask, .hItem = h, .state = st, .stateMask = stm, .pszText = (LPSTR)t };
    S(TVM_SETITEMA, 0, &i);
}
static void trees(void)
{
    HTREEITEM t[5];
    make(WC_TREEVIEWA, TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_EDITLABELS | TVS_SHOWSELALWAYS, 200, 100);
    counts = TVM_GETCOUNT;
    tv_n = 0;
    T("insert", t[0] = tv_ins(TVI_ROOT, TVI_LAST, "a"));
    T("insert second", t[1] = tv_ins(TVI_ROOT, TVI_LAST, "b"));
    T("insert child", t[2] = tv_ins(t[0], TVI_LAST, "c"));
    T("insert sorted", t[3] = tv_ins(t[0], TVI_SORT, "d"));
    T("focus with nothing selected", SetFocus(ctl); SetFocus(par));
    T("expand", S(TVM_EXPAND, TVE_EXPAND, t[0]));
    T("expand again", S(TVM_EXPAND, TVE_EXPAND, t[0]));
    T("insert shown child", t[4] = tv_ins(t[0], TVI_FIRST, "e"));
    T("select", S(TVM_SELECTITEM, TVGN_CARET, t[2]));
    T("select same", S(TVM_SELECTITEM, TVGN_CARET, t[2]));
    T("select none", S(TVM_SELECTITEM, TVGN_CARET, 0));
    S(TVM_SELECTITEM, TVGN_CARET, t[2]);
    T("expand a leaf", S(TVM_EXPAND, TVE_EXPAND, t[1]));
    T("collapse a leaf", S(TVM_EXPAND, TVE_COLLAPSE, t[1]));
    T("drop target", S(TVM_SELECTITEM, TVGN_DROPHILITE, t[1]); S(TVM_SELECTITEM, TVGN_DROPHILITE, 0));
    T("first visible", S(TVM_SELECTITEM, TVGN_FIRSTVISIBLE, t[1]));
    T("text", tv_set(t[1], TVIF_TEXT, 0, 0, "new"));
    T("state", tv_set(t[1], TVIF_STATE, TVIS_BOLD, TVIS_BOLD, 0));
    T("state selected", tv_set(t[1], TVIF_STATE, TVIS_SELECTED, TVIS_SELECTED, 0));
    T("state unselected", tv_set(t[1], TVIF_STATE, 0, TVIS_SELECTED, 0));
    T("state of the caret", tv_set(t[2], TVIF_STATE, 0, TVIS_SELECTED, 0); tv_set(t[2], TVIF_STATE, TVIS_SELECTED, TVIS_SELECTED, 0));
    T("same state of the caret", tv_set(t[2], TVIF_STATE, TVIS_SELECTED, TVIS_SELECTED, 0));
    T("text and state", tv_set(t[1], TVIF_TEXT | TVIF_STATE, TVIS_SELECTED | TVIS_BOLD, TVIS_SELECTED | TVIS_BOLD, "x"));
    T("text and state away", tv_set(t[1], TVIF_TEXT | TVIF_STATE, 0, TVIS_SELECTED | TVIS_BOLD, "x"));
    T("children", tv_set(t[1], TVIF_CHILDREN | TVIF_IMAGE, 0, 0, 0));
    T("expanded by state", tv_set(t[1], TVIF_STATE, TVIS_EXPANDED, TVIS_EXPANDED, 0); tv_set(t[1], TVIF_STATE, 0, TVIS_EXPANDED, 0));
    T("cut", tv_set(t[1], TVIF_STATE, TVIS_CUT, TVIS_CUT, 0));
    T("same state image", tv_set(t[1], TVIF_STATE, 0, TVIS_STATEIMAGEMASK, 0));
    T("state image", tv_set(t[1], TVIF_STATE, INDEXTOSTATEIMAGEMASK(1), TVIS_STATEIMAGEMASK, 0));
    T("window focus", SetFocus(ctl));
    T("select in focus", S(TVM_SELECTITEM, TVGN_CARET, t[0]));
    T("key down", key(VK_DOWN));
    T("key left", key(VK_LEFT));
    T("key left again", key(VK_LEFT));
    T("key right", key(VK_RIGHT));
    T("key end", key(VK_END));
    T("collapse", S(TVM_EXPAND, TVE_COLLAPSE, t[0]));
    T("collapse again", S(TVM_EXPAND, TVE_COLLAPSE, t[0]));
    T("toggle", S(TVM_EXPAND, TVE_TOGGLE, t[0]));
    S(TVM_SELECTITEM, TVGN_CARET, t[2]);
    T("collapse over the selected", S(TVM_EXPAND, TVE_COLLAPSE, t[0]));
    T("ensure visible", S(TVM_ENSUREVISIBLE, 0, t[3]));
    union { HTREEITEM item; RECT r; } u;
    S(TVM_SELECTITEM, TVGN_FIRSTVISIBLE, t[0]);
    pump();
    u.item = t[4];
    S(TVM_GETITEMRECT, TRUE, &u);
    T("click", click(u.r.left + 3, u.r.top + 4));
    T("edit", S(TVM_EDITLABELA, 0, t[4]));
    T("edit end", S(TVM_ENDEDITLABELNOW, FALSE, 0));
    T("sort", S(TVM_SORTCHILDREN, 0, t[0]));
    T("indent", S(TVM_SETINDENT, 30, 0));
    T("focus away", SetFocus(par));
    T("focus back", SetFocus(ctl));
    T("delete child", S(TVM_DELETEITEM, 0, t[2]));
    S(TVM_SELECTITEM, TVGN_CARET, t[3]);
    T("delete selected", S(TVM_DELETEITEM, 0, t[3]));
    T("collapse and reset", S(TVM_EXPAND, TVE_COLLAPSE | TVE_COLLAPSERESET, t[0]));
    T("delete parent", tv_ins(t[0], TVI_LAST, "z"); S(TVM_DELETEITEM, 0, t[0]));
    S(TVM_SELECTITEM, TVGN_CARET, 0);       /* or Windows 98 selects the next one as each goes */
    T("delete all", tv_ins(TVI_ROOT, TVI_LAST, "y"); S(TVM_DELETEITEM, 0, TVI_ROOT));
    tv_ins(TVI_ROOT, TVI_LAST, "x");
    end();
    make(WC_TREEVIEWA, 0, 200, 100);
    SetWindowLongA(ctl, GWL_STYLE, GetWindowLongA(ctl, GWL_STYLE) | TVS_CHECKBOXES);
    counts = TVM_GETCOUNT;
    tv_n = 0;
    T("insert", t[0] = tv_ins(TVI_ROOT, TVI_LAST, "a"));
    S(TVM_SELECTITEM, TVGN_CARET, t[0]);
    T("check by key", key(VK_SPACE));
    T("check by click", u.item = t[0]; S(TVM_GETITEMRECT, TRUE, &u); click(u.r.left - 8, u.r.top + 6));
    end();
}

/* ---------------------------------------------------------------- tab */

static void tab_ins(int i, const char *t)
{
    TCITEMA c = { .mask = TCIF_TEXT, .pszText = (LPSTR)t };
    S(TCM_INSERTITEMA, i, &c);
}
static void tab_click(int i)
{
    RECT r = { 0, 0, 0, 0 };
    S(TCM_GETITEMRECT, i, &r);
    click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
}
/* and then the selected tab and the one with the focus */
#define TT(name, ...) T(name, __VA_ARGS__; pump(); P2(" =%d,%d", S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0)))
static void tabs(const char *what, DWORD style)
{
    TCITEMA c;
    make(WC_TABCONTROLA, style, 300, 100);
    counts = TCM_GETITEMCOUNT;
    put(what);
    end_rec();
    TT("insert", tab_ins(0, "one"));
    TT("insert at end", tab_ins(9, "two"));
    TT("insert first", tab_ins(0, "three"));
    TT("insert middle", tab_ins(1, "four"));
    TT("select", S(TCM_SETCURSEL, 0, 0));
    TT("select same", S(TCM_SETCURSEL, 0, 0));
    TT("select other", S(TCM_SETCURSEL, 2, 0));
    TT("select too far", S(TCM_SETCURSEL, 20, 0));
    TT("select none", S(TCM_SETCURSEL, -1, 0));
    TT("select none again", S(TCM_SETCURSEL, -1, 0));
    TT("select from none", S(TCM_SETCURSEL, 1, 0));
    TT("focus 2", S(TCM_SETCURFOCUS, 2, 0));
    TT("focus same", S(TCM_SETCURFOCUS, 2, 0));
    TT("focus too far", S(TCM_SETCURFOCUS, 20, 0));
    TT("focus none", S(TCM_SETCURFOCUS, -1, 0));
    TT("focus none again", S(TCM_SETCURFOCUS, -1, 0));
    TT("focus from none", S(TCM_SETCURFOCUS, 1, 0));
    TT("text", zero(&c, sizeof c); c.mask = TCIF_TEXT; c.pszText = (LPSTR)"new"; S(TCM_SETITEMA, 0, &c));
    TT("lparam", c.mask = TCIF_PARAM; S(TCM_SETITEMA, 0, &c));
    TT("window focus", SetFocus(ctl));
    TT("select in focus", S(TCM_SETCURSEL, 0, 0));
    TT("cur focus in focus", S(TCM_SETCURFOCUS, 1, 0));
    TT("cur focus none in focus", S(TCM_SETCURFOCUS, -1, 0));
    TT("select none in focus", S(TCM_SETCURSEL, -1, 0));
    TT("focus with none", SetFocus(par); SetFocus(ctl));
    S(TCM_SETCURSEL, 1, 0);
    S(TCM_SETCURFOCUS, 1, 0);
    refuse = TCN_SELCHANGING;
    TT("refused", S(TCM_SETCURFOCUS, 2, 0));
    refuse = 0;
    S(TCM_SETCURFOCUS, 1, 0);
    TT("key right", key(VK_RIGHT));
    TT("key left", key(VK_LEFT));
    TT("key end", key(VK_END));
    TT("key end again", key(VK_END));
    TT("key right at the end", key(VK_RIGHT));
    TT("key space", key(VK_SPACE));
    TT("key return", key(VK_RETURN));
    TT("click", tab_click(0));
    TT("click same", tab_click(0));
    TT("click other", tab_click(2));
    TT("click nothing", click(290, 8));
    TT("pressed and left", drag(20, 10, 290));
    TT("left button down", S(WM_LBUTTONDOWN, 0, MAKELPARAM(20, 10)));
    TT("left button up", S(WM_LBUTTONUP, 0, MAKELPARAM(20, 10)));
    TT("highlight", S(TCM_HIGHLIGHTITEM, 1, 1); S(TCM_HIGHLIGHTITEM, 1, 0));
    TT("deselect all", S(TCM_DESELECTALL, 0, 0));
    S(TCM_SETCURSEL, 1, 0);
    TT("deselect others", S(TCM_DESELECTALL, 1, 0));
    S(TCM_SETCURFOCUS, 2, 0);
    TT("focus away", SetFocus(par));
    TT("focus back", SetFocus(ctl));
    S(TCM_SETCURSEL, 1, 0);
    TT("delete after", S(TCM_DELETEITEM, 3, 0));
    TT("delete before", S(TCM_DELETEITEM, 0, 0));
    TT("delete selected", S(TCM_DELETEITEM, 0, 0));
    TT("delete none", S(TCM_DELETEITEM, 9, 0));
    tab_ins(1, "x");
    S(TCM_SETCURSEL, 1, 0);
    TT("delete selected last", S(TCM_DELETEITEM, 1, 0));
    TT("delete the last", S(TCM_DELETEITEM, 0, 0));
    tab_ins(0, "x");
    tab_ins(1, "x");
    TT("delete all", S(TCM_DELETEALLITEMS, 0, 0));
    TT("delete all again", S(TCM_DELETEALLITEMS, 0, 0));
    tab_ins(0, "x");
    end();
}

/* --------------------------------------- track bar, up-down, progress */

static void trackbars(void)
{
    make(TRACKBAR_CLASSA, TBS_AUTOTICKS | TBS_ENABLESELRANGE, 220, 40);
    T("range", S(TBM_SETRANGE, 1, MAKELPARAM(0, 20)));
    T("pos", S(TBM_SETPOS, 1, 5));
    T("same pos", S(TBM_SETPOS, 1, 5));
    T("pos no redraw", S(TBM_SETPOS, 0, 6));
    T("pos too far", S(TBM_SETPOS, 1, 50));
    T("pos too far again", S(TBM_SETPOS, 1, 60));
    T("pos below", S(TBM_SETPOS, 1, -5));
    S(TBM_SETPOS, 1, 15);
    T("range around", S(TBM_SETRANGE, 1, MAKELPARAM(0, 30)));
    T("range below", S(TBM_SETRANGE, 1, MAKELPARAM(0, 10)));
    T("range min above", S(TBM_SETRANGEMIN, 1, 12));
    S(TBM_SETRANGE, 1, MAKELPARAM(0, 40));
    S(TBM_SETPOS, 1, 35);
    T("range max below", S(TBM_SETRANGEMAX, 1, 30));
    T("range max no redraw", S(TBM_SETRANGEMAX, 0, 20));
    S(TBM_SETPOS, 1, 10);
    T("selection", S(TBM_SETSEL, 1, MAKELPARAM(2, 8)));
    T("selection start", S(TBM_SETSELSTART, 1, 3));
    T("clear selection", S(TBM_CLEARSEL, 1, 0));
    T("tick", S(TBM_SETTIC, 0, 5); S(TBM_SETTICFREQ, 2, 0); S(TBM_CLEARTICS, 1, 0));
    T("page", S(TBM_SETPAGESIZE, 0, 3); S(TBM_SETLINESIZE, 0, 1));
    T("thumb", S(TBM_SETTHUMBLENGTH, 15, 0));
    T("window focus", SetFocus(ctl));
    T("key right", key(VK_RIGHT));
    T("key left", key(VK_LEFT));
    T("key page", key(VK_NEXT));
    T("key end", key(VK_END));
    T("key end again", key(VK_END));
    T("key home", key(VK_HOME));
    T("key other", key('A'));
    T("click", click(200, 18));
    RECT r;
    S(TBM_SETPOS, 1, 10);
    S(TBM_GETTHUMBRECT, 0, &r);
    T("click thumb", click((r.left + r.right) / 2, (r.top + r.bottom) / 2));
    T("drag thumb", drag((r.left + r.right) / 2, (r.top + r.bottom) / 2, (r.left + r.right) / 2 + 40));
    T("disable", EnableWindow(ctl, FALSE); EnableWindow(ctl, TRUE));
    T("focus away", SetFocus(par));
    end();
}
static void updowns(void)
{
    HWND ed = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 10, 60, 60, 20, par, (HMENU)5, GetModuleHandleA(NULL), NULL);
    for (int buddy = 0; buddy < 2; buddy++) {
        make(UPDOWN_CLASSA, buddy ? UDS_SETBUDDYINT | UDS_ARROWKEYS : UDS_WRAP, 16, 40);
        put(buddy ? "up-down with a buddy" : "up-down");
        end_rec();
        T("buddy", if (buddy) S(UDM_SETBUDDY, ed, 0));
        T("range", S(UDM_SETRANGE, 0, MAKELPARAM(20, 0)));
        T("pos", S(UDM_SETPOS, 0, 5));
        T("same pos", S(UDM_SETPOS, 0, 5));
        T("pos too far", S(UDM_SETPOS, 0, 50));
        T("pos too far again", S(UDM_SETPOS, 0, 50));
        T("pos below", S(UDM_SETPOS, 0, -5));
        T("pos32", S(UDM_SETPOS32, 0, 7));
        T("pos32 same", S(UDM_SETPOS32, 0, 7));
        T("get pos", S(UDM_GETPOS, 0, 0));
        T("range below", S(UDM_SETRANGE32, 0, 3));
        T("pos after it", S(UDM_SETPOS, 0, 3));
        S(UDM_SETRANGE32, 0, 20);
        T("base", S(UDM_SETBASE, 16, 0); S(UDM_SETBASE, 10, 0));
        T("click up", click(8, 8));
        T("click down", click(8, 32));
        S(UDM_SETPOS, 0, 20);
        T("click up at the end", click(8, 8));
        S(UDM_SETPOS, 0, 0);
        T("click down at the end", click(8, 32));
        refuse = UDN_DELTAPOS;
        T("click refused", click(8, 8));
        refuse = 0;
        T("text", if (buddy) SetWindowTextA(ed, "9"));
        T("pos of the text", S(UDM_SETPOS, 0, 9));
        T("key up", key(VK_UP));
        T("buddy key", if (buddy) SendMessageA(ed, WM_KEYDOWN, VK_UP, 1));
        T("buddy key up", if (buddy) SendMessageA(ed, WM_KEYUP, VK_UP, 0xC0000001));
        T("held", S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8, 8)));
        T("off", S(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 100)));
        T("let go", S(WM_LBUTTONUP, 0, MAKELPARAM(100, 100)));
        end();
    }
    DestroyWindow(ed);
}
static void progresses(void)
{
    make(PROGRESS_CLASSA, 0, 200, 20);
    T("pos", S(PBM_SETPOS, 20, 0));
    T("same pos", S(PBM_SETPOS, 20, 0));
    T("pos too far", S(PBM_SETPOS, 200, 0));
    T("pos too far again", S(PBM_SETPOS, 200, 0));
    T("delta", S(PBM_DELTAPOS, -30, 0));
    T("delta 0", S(PBM_DELTAPOS, 0, 0));
    T("step", S(PBM_STEPIT, 0, 0));
    T("step size", S(PBM_SETSTEP, 5, 0));
    T("range", S(PBM_SETRANGE, 0, MAKELPARAM(0, 90)));
    T("range below", S(PBM_SETRANGE, 0, MAKELPARAM(0, 50)));
    T("range32 above", S(PBM_SETRANGE32, 60, 100));
    T("same range", S(PBM_SETRANGE32, 60, 100));
    T("colour", S(PBM_SETBARCOLOR, 0, 255));
    end();
}

/* ------------------------------------------ tool bar, status, the rest */

static void toolbars(void)
{
    static TBBUTTON b[5];
    for (int i = 0; i < 5; i++)
        b[i] = (TBBUTTON){ .iBitmap = i, .idCommand = 100 + i, .fsState = TBSTATE_ENABLED,
                           .fsStyle = i == 1 ? TBSTYLE_CHECK : i == 2 ? TBSTYLE_SEP : i >= 3 ? TBSTYLE_CHECKGROUP : TBSTYLE_BUTTON, .iString = -1 };
    make(TOOLBARCLASSNAMEA, CCS_NOPARENTALIGN | CCS_NORESIZE, 300, 30);
    counts = TB_BUTTONCOUNT;
    T("struct size", S(TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0));
    T("add", S(TB_ADDBUTTONSA, 5, b));
    T("insert", b[0].idCommand = 110; S(TB_INSERTBUTTONA, 1, &b[0]));
    T("insert at end", b[0].idCommand = 111; S(TB_INSERTBUTTONA, 50, &b[0]));
    T("insert first", b[0].idCommand = 112; S(TB_INSERTBUTTONA, 0, &b[0]));
    T("insert at 3", b[0].idCommand = 113; S(TB_INSERTBUTTONA, 3, &b[0]));
    T("add one", b[0].idCommand = 114; S(TB_ADDBUTTONSA, 1, &b[0]));
    T("delete three", S(TB_DELETEBUTTON, 9, 0); S(TB_DELETEBUTTON, 3, 0); S(TB_DELETEBUTTON, 0, 0));
    T("check", S(TB_CHECKBUTTON, 101, 1));
    T("same check", S(TB_CHECKBUTTON, 101, 1));
    T("uncheck", S(TB_CHECKBUTTON, 101, 0));
    T("check in group", S(TB_CHECKBUTTON, 103, 1));
    T("check other in group", S(TB_CHECKBUTTON, 104, 1));
    T("press", S(TB_PRESSBUTTON, 100, 1); S(TB_PRESSBUTTON, 100, 0));
    T("disable", S(TB_ENABLEBUTTON, 100, 0));
    T("same disable", S(TB_ENABLEBUTTON, 100, 0));
    T("enable", S(TB_ENABLEBUTTON, 100, 1));
    T("hide", S(TB_HIDEBUTTON, 100, 1));
    T("show", S(TB_HIDEBUTTON, 100, 0));
    T("grey", S(TB_INDETERMINATE, 100, 1); S(TB_INDETERMINATE, 100, 0));
    T("mark", S(TB_MARKBUTTON, 100, 1); S(TB_MARKBUTTON, 100, 0));
    T("state", S(TB_SETSTATE, 100, TBSTATE_ENABLED | TBSTATE_PRESSED));
    T("same state", S(TB_SETSTATE, 100, TBSTATE_ENABLED | TBSTATE_PRESSED));
    T("state back", S(TB_SETSTATE, 100, TBSTATE_ENABLED));
    T("no such button", S(TB_SETSTATE, 999, TBSTATE_ENABLED));
    T("id", S(TB_SETCMDID, 0, 120); S(TB_SETCMDID, 0, 100));
    T("picture", S(TB_CHANGEBITMAP, 100, 2));
    TBBUTTONINFOA bi = { .cbSize = sizeof bi, .dwMask = TBIF_TEXT, .pszText = (LPSTR)"t" };
    T("info text", S(TB_SETBUTTONINFOA, 100, &bi));
    T("info state", bi.dwMask = TBIF_STATE; bi.fsState = TBSTATE_ENABLED | TBSTATE_CHECKED; S(TB_SETBUTTONINFOA, 101, &bi));
    T("info same state", S(TB_SETBUTTONINFOA, 101, &bi));
    T("move", S(TB_MOVEBUTTON, 0, 2));
    RECT r;
    S(TB_GETITEMRECT, 1, &r);
    T("click", click(10, 10));
    T("click a check button", click(r.left + 8, 10));
    T("press and leave", drag(r.left + 8, 10, 280));
    T("click nothing", click(290, 10));
    T("disabled", S(TB_ENABLEBUTTON, 110, 0); click(10, 10); S(TB_ENABLEBUTTON, 110, 1));
    T("hot", S(TB_SETHOTITEM, 0, 0); S(TB_SETHOTITEM, -1, 0));
    SetWindowLongA(ctl, GWL_STYLE, GetWindowLongA(ctl, GWL_STYLE) | TBSTYLE_FLAT);
    T("hot when flat", S(TB_SETHOTITEM, 0, 0));
    T("hot other", S(TB_SETHOTITEM, 1, 0));
    T("hot none", S(TB_SETHOTITEM, -1, 0));
    T("delete last", S(TB_DELETEBUTTON, 6, 0));
    T("delete", S(TB_DELETEBUTTON, 0, 0));
    T("delete none", S(TB_DELETEBUTTON, 9, 0));
    T("autosize", S(TB_AUTOSIZE, 0, 0));
    end();
}
static void others(void)
{
    int parts[3] = { 50, 100, -1 };
    SYSTEMTIME t = { .wYear = 1999, .wMonth = 6, .wDay = 15, .wDayOfWeek = 2 };
    make(STATUSCLASSNAMEA, CCS_NOPARENTALIGN | CCS_NORESIZE, 300, 20);
    T("parts", S(SB_SETPARTS, 3, parts));
    T("text", S(SB_SETTEXTA, 0, "a"));
    T("same text", S(SB_SETTEXTA, 0, "a"));
    T("text 2", S(SB_SETTEXTA, 2, "b"));
    T("no such part", S(SB_SETTEXTA, 7, "b"));
    T("window text", SetWindowTextA(ctl, "w"));
    T("tip", S(SB_SETTIPTEXTA, 0, "tip"));
    T("icon", S(SB_SETICON, 0, LoadIconA(NULL, (LPCSTR)IDI_APPLICATION)); S(SB_SETICON, 0, 0));
    T("simple", S(SB_SIMPLE, 1, 0));
    T("simple text", S(SB_SETTEXTA, SB_SIMPLEID, "s"));
    T("text behind it", S(SB_SETTEXTA, 1, "c"));
    T("not simple", S(SB_SIMPLE, 0, 0));
    T("one part", S(SB_SETPARTS, 1, parts));
    end();
    make(HOTKEY_CLASSA, 0, 100, 20);
    T("hot key", S(HKM_SETHOTKEY, MAKEWORD('K', HOTKEYF_CONTROL), 0));
    T("same hot key", S(HKM_SETHOTKEY, MAKEWORD('K', HOTKEYF_CONTROL), 0));
    T("window focus", SetFocus(ctl));
    T("key", key('Q'));
    T("rules", S(HKM_SETRULES, HKCOMB_NONE, 0));
    end();
    make(MONTHCAL_CLASSA, 0, 200, 170);
    T("day", S(MCM_SETCURSEL, 0, &t));
    T("same day", S(MCM_SETCURSEL, 0, &t));
    T("other month", t.wMonth = 8; S(MCM_SETCURSEL, 0, &t));
    T("today", S(MCM_SETTODAY, 0, &t));
    T("first day", S(MCM_SETFIRSTDAYOFWEEK, 0, 1));
    T("window focus", SetFocus(ctl));
    T("key right", key(VK_RIGHT));
    T("key page", key(VK_NEXT));
    T("click", click(100, 90));
    end();
    make(DATETIMEPICK_CLASSA, DTS_SHORTDATEFORMAT, 150, 22);
    t.wMonth = 6;
    T("time", S(DTM_SETSYSTEMTIME, GDT_VALID, &t));
    T("same time", S(DTM_SETSYSTEMTIME, GDT_VALID, &t));
    T("format", S(DTM_SETFORMATA, 0, "yyyy MM dd"));
    T("window focus", SetFocus(ctl));
    T("key up", key(VK_UP));
    T("key right", key(VK_RIGHT));
    E("digit", S(WM_CHAR, '3', 1));
    E("focus away", SetFocus(par));
    end();
    make(DATETIMEPICK_CLASSA, DTS_SHOWNONE | DTS_UPDOWN, 150, 22);
    T("none", S(DTM_SETSYSTEMTIME, GDT_NONE, 0));
    T("a time", S(DTM_SETSYSTEMTIME, GDT_VALID, &t));
    end();
}
static void tips(void)
{
    counts = 0;
    ctl = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, "", WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, par, NULL, GetModuleHandleA(NULL), NULL);
    TOOLINFOA i = { .cbSize = TTTOOLINFOA_V1_SIZE, .uFlags = TTF_TRACK | TTF_ABSOLUTE, .hwnd = par, .uId = 1, .lpszText = (LPSTR)"tip" };
    SetRect(&i.rect, 0, 0, 50, 50);
    T("add", S(TTM_ADDTOOLA, 0, &i));
    T("track", S(TTM_TRACKPOSITION, 0, MAKELPARAM(300, 300)); S(TTM_TRACKACTIVATE, 1, &i));
    E("text", i.lpszText = (LPSTR)"other"; S(TTM_UPDATETIPTEXTA, 0, &i));
    E("move", S(TTM_TRACKPOSITION, 0, MAKELPARAM(320, 300)));
    T("hide", S(TTM_TRACKACTIVATE, 0, &i));
    T("delete", S(TTM_DELTOOLA, 0, &i));
    end();
}

void test_ccevents(void)
{
    INITCOMMONCONTROLSEX ic = { sizeof ic, 0xFFF };
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *);
    *(FARPROC *)&init = GetProcAddress(LoadLibraryA("COMCTL32.DLL"), "InitCommonControlsEx");
    init(&ic);
    WNDCLASSA wc = { 0, par_proc, 0, 0, GetModuleHandleA(NULL), NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW), GetSysColorBrush(COLOR_WINDOW), NULL, "CCEVPARENT" };
    RegisterClassA(&wc);
    par = CreateWindowExA(WS_EX_TOPMOST, "CCEVPARENT", "events", WS_POPUP | WS_VISIBLE, 40, 40, 420, 380, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(par);
    SetCursorPos(630, 470);
    pump();
    HWINEVENTHOOK k = SetWinEventHook(EVENT_MIN, EVENT_MAX, GetModuleHandleA(NULL), on_event, GetCurrentProcessId(), 0, WINEVENT_INCONTEXT);
    headers();
    group("header", 0xA828FA4C);
    lv_view("report", LVS_REPORT);
    group("list view, report", in_font(0x7D0D5A81));
    lv_view("icons", LVS_ICON);
    group("list view, icons", in_font(0x8379E772));
    lv_view("list, one selection", LVS_LIST | LVS_SINGLESEL);
    group("list view, list", in_font(0x65447D06));
    lv_owned();
    lv_small();
    group("list view, owner's data", in_font(0x5AA8AE8E));
    trees();
    group("tree view", in_font(0x9262FB0F));
    tabs("tabs", 0);
    group("tab", in_font(0x9454ACA8));
    tabs("buttons", TCS_BUTTONS);
    group("tab, buttons", in_font(0xB9BA7C13));
    trackbars();
    group("track bar", 0x2B119323);
    updowns();
    group("up-down", 0xF53AD9F4);
    progresses();
    group("progress bar", 0x64DFAD3E);
    toolbars();
    group("tool bar", in_font(0x5437CCD7));
    others();
    group("others", in_font(0x548E1632));
    tips();
    group("tool tip", 0xD9F9BD30);
    UnhookWinEvent(k);
    DestroyWindow(par);
}

#ifdef CCEVENTS_MAIN
RECORDS_MAIN("CCEVENT", test_ccevents)
#endif
