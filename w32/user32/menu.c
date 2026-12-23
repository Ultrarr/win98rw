/* USER32.DLL for win98rw: menus. Menu bars drawn in a window's frame,
 * popup menus as topmost "#32768" windows, the system menu, and one
 * modal tracking loop for the mouse and the keyboard (F10, Alt+letter,
 * Alt+Space, arrows, Enter, Esc, mnemonics). LoadMenuIndirectA reads
 * menu templates; LoadMenuA waits for resources.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/vendor.h"
#include "../../common/vendor/serial.h"

struct mitem {
    UINT type, state, id;
    HMENU sub;
    char *text;
    ULONG_PTR data;
    HBITMAP bmp;
};
struct menu {
    struct mitem *it;
    int n, cap;
    int popup;          /* made by CreatePopupMenu */
    DWORD style, help;
    ULONG_PTR data;
};

#define MAX_MENU 512
static struct menu *menus[MAX_MENU];
#define M2I(h) ((((u32)(h)) - 0x7000) >> 2)
#define I2M(i) ((HMENU)(0x7000 + ((u32)(i) << 2)))

static struct menu *M(HMENU h)
{
    u32 i = M2I(h);
    if ((u32)h < 0x7000 || ((u32)h & 3) || i >= MAX_MENU)
        return NULL;
    return menus[i];
}

#define ITEM_H 17
#define SEP_H 9
#define BAR_H 18

/* ------------------------------------------------------------ the objects */

static HMENU new_menu(int popup)
{
    for (int i = 0; i < MAX_MENU; i++)
        if (!menus[i]) {
            struct menu *m = mem_alloc(sizeof *m);
            if (!m)
                return NULL;
            m->popup = popup;
            menus[i] = m;
            return I2M(i);
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

EXPORT HMENU WINAPI CreateMenu(void) { return new_menu(0); }
EXPORT HMENU WINAPI CreatePopupMenu(void) { return new_menu(1); }
EXPORT BOOL WINAPI IsMenu(HMENU h) { return M(h) != NULL; }

EXPORT BOOL WINAPI DestroyMenu(HMENU h)
{
    struct menu *m = M(h);
    if (!m)
        return FALSE;
    menus[M2I(h)] = NULL;
    for (int i = 0; i < m->n; i++) {
        if (m->it[i].sub)
            DestroyMenu(m->it[i].sub);
        mem_free(m->it[i].text);
    }
    mem_free(m->it);
    mem_free(m);
    return TRUE;
}

/* the menu holding an item, and its index; by position, or by command ID
 * searched through the submenus too, as Windows does */
static struct menu *find(HMENU h, UINT what, UINT flags, int *idx, HMENU *owner)
{
    struct menu *m = M(h);
    if (!m)
        return NULL;
    if (flags & MF_BYPOSITION) {
        if (what >= (UINT)m->n)
            return NULL;
        *idx = (int)what;
        if (owner) *owner = h;
        return m;
    }
    for (int i = 0; i < m->n; i++) {
        if (m->it[i].id == what && !(m->it[i].type & MFT_SEPARATOR) && (!m->it[i].sub || m->it[i].id)) {
            *idx = i;
            if (owner) *owner = h;
            return m;
        }
        if (m->it[i].sub) {
            struct menu *s = find(m->it[i].sub, what, flags, idx, owner);
            if (s)
                return s;
        }
    }
    for (int i = 0; i < m->n; i++)
        if ((u32)m->it[i].sub == what) {
            *idx = i;
            if (owner) *owner = h;
            return m;
        }
    return NULL;
}

static char *dup(const char *s)
{
    unsigned n = strlen(s);
    char *d = mem_alloc(n + 1);
    if (d)
        memcpy(d, s, n);
    return d;
}

static void set_from_info(struct mitem *it, LPCMENUITEMINFOA mi);

/* hbmpItem came with Windows 98: a Windows 95 program's structure ends
 * before it */
static int has_bmp_item(LPCMENUITEMINFOA mi) { return (mi->fMask & MIIM_BITMAP) && mi->cbSize >= sizeof *mi; }

/* MF_ flags (AppendMenu and friends) into an item */
static void set_from_flags(struct mitem *it, UINT f, UINT_PTR id, LPCSTR s)
{
    mem_free(it->text);
    it->text = NULL;
    it->type = f & (MFT_BITMAP | MFT_MENUBARBREAK | MFT_MENUBREAK | MFT_OWNERDRAW | MFT_RADIOCHECK |
                    MFT_SEPARATOR | MFT_RIGHTJUSTIFY);
    it->state = f & (MFS_GRAYED | MFS_CHECKED | MFS_HILITE | MFS_DEFAULT);
    it->sub = (f & MF_POPUP) ? (HMENU)id : NULL;
    it->id = (f & MF_POPUP) ? 0 : (UINT)id;
    if (f & MF_BITMAP)
        it->bmp = (HBITMAP)s;
    else if (f & MF_OWNERDRAW)
        it->data = (ULONG_PTR)s;
    else if (!(f & MF_SEPARATOR) && s)
        it->text = dup(s);
    if (!(f & (MF_BITMAP | MF_OWNERDRAW)))
        it->bmp = NULL;                 /* it had one before ModifyMenu */
    if (!(f & (MF_BITMAP | MF_OWNERDRAW | MF_SEPARATOR)) && !s)
        it->type |= MFT_SEPARATOR;
}

static struct mitem *insert_at(struct menu *m, int at)
{
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 8;
        struct mitem *n = mem_alloc((unsigned)cap * sizeof *n);
        if (!n)
            return NULL;
        if (m->it)
            memcpy(n, m->it, (unsigned)m->n * sizeof *n);
        mem_free(m->it);
        m->it = n;
        m->cap = cap;
    }
    if (at < 0 || at > m->n)
        at = m->n;
    /* the buttons a maximized MDI child has in the menu bar stay its last
     * items: what is inserted after them goes in front of them */
    while (at > 0 && (UINT_PTR)m->it[at - 1].bmp >= (UINT_PTR)HBMMENU_SYSTEM &&
           (UINT_PTR)m->it[at - 1].bmp <= (UINT_PTR)HBMMENU_MBAR_CLOSE_D)
        at--;
    memmove(&m->it[at + 1], &m->it[at], (unsigned)(m->n - at) * sizeof *m->it);
    memset(&m->it[at], 0, sizeof *m->it);
    m->n++;
    return &m->it[at];
}

EXPORT BOOL WINAPI InsertMenuA(HMENU h, UINT pos, UINT f, UINT_PTR id, LPCSTR s)
{
    struct menu *m = M(h);
    if (!m)
        return FALSE;
    int at = -1;
    if (pos != (UINT)-1) {
        HMENU owner;
        struct menu *o = find(h, pos, f, &at, &owner);
        if (o) m = o;
        else at = -1;
    }
    struct mitem *it = insert_at(m, at);
    if (!it)
        return FALSE;
    set_from_flags(it, f, id, s);
    return TRUE;
}

EXPORT BOOL WINAPI AppendMenuA(HMENU h, UINT f, UINT_PTR id, LPCSTR s)
{
    return InsertMenuA(h, (UINT)-1, f | MF_BYPOSITION, id, s);
}

EXPORT BOOL WINAPI ModifyMenuA(HMENU h, UINT pos, UINT f, UINT_PTR id, LPCSTR s)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return FALSE;
    if (m->it[i].sub && !(f & MF_POPUP) && (HMENU)id != m->it[i].sub)
        DestroyMenu(m->it[i].sub);
    set_from_flags(&m->it[i], f, id, s);
    return TRUE;
}

static BOOL remove_item(HMENU h, UINT pos, UINT f, int destroy)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return FALSE;
    if (destroy && m->it[i].sub)
        DestroyMenu(m->it[i].sub);
    mem_free(m->it[i].text);
    memmove(&m->it[i], &m->it[i + 1], (unsigned)(m->n - i - 1) * sizeof *m->it);
    m->n--;
    return TRUE;
}
EXPORT BOOL WINAPI RemoveMenu(HMENU h, UINT pos, UINT f) { return remove_item(h, pos, f, 0); }
EXPORT BOOL WINAPI DeleteMenu(HMENU h, UINT pos, UINT f) { return remove_item(h, pos, f, 1); }

EXPORT int WINAPI GetMenuItemCount(HMENU h) { struct menu *m = M(h); return m ? m->n : -1; }

EXPORT UINT WINAPI GetMenuItemID(HMENU h, int pos)
{
    struct menu *m = M(h);
    if (!m || pos < 0 || pos >= m->n)
        return (UINT)-1;
    return m->it[pos].sub ? (UINT)-1 : m->it[pos].id;
}

EXPORT HMENU WINAPI GetSubMenu(HMENU h, int pos)
{
    struct menu *m = M(h);
    return m && pos >= 0 && pos < m->n ? m->it[pos].sub : NULL;
}

EXPORT int WINAPI GetMenuStringA(HMENU h, UINT pos, LPSTR s, int n, UINT f)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return 0;
    const char *t = m->it[i].text ? m->it[i].text : "";
    if (!s || n <= 0)
        return (int)strlen(t);
    strncpy_(s, t, (unsigned)n);
    return (int)strlen(s);
}

EXPORT UINT WINAPI GetMenuState(HMENU h, UINT pos, UINT f)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return (UINT)-1;
    struct mitem *it = &m->it[i];
    UINT r = it->type | it->state;
    if (it->sub) {
        struct menu *s = M(it->sub);
        r |= MF_POPUP | ((s ? (UINT)s->n : 0) << 8);
    }
    return r;
}

EXPORT DWORD WINAPI CheckMenuItem(HMENU h, UINT pos, UINT f)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return (DWORD)-1;
    DWORD old = m->it[i].state & MF_CHECKED;
    m->it[i].state = (m->it[i].state & ~MF_CHECKED) | (f & MF_CHECKED);
    return old;
}

EXPORT BOOL WINAPI EnableMenuItem(HMENU h, UINT pos, UINT f)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return (BOOL)-1;
    UINT old = m->it[i].state & (MF_GRAYED | MF_DISABLED);
    m->it[i].state = (m->it[i].state & ~(MF_GRAYED | MF_DISABLED)) | (f & (MF_GRAYED | MF_DISABLED));
    return (BOOL)old;
}

EXPORT BOOL WINAPI CheckMenuRadioItem(HMENU h, UINT first, UINT last, UINT check, UINT f)
{
    BOOL ok = FALSE;
    for (UINT k = first; k <= last; k++) {
        int i;
        struct menu *m = find(h, k, f, &i, NULL);
        if (!m)
            continue;
        if (k == check) {
            m->it[i].state |= MFS_CHECKED;
            m->it[i].type |= MFT_RADIOCHECK;
            ok = TRUE;
        } else
            m->it[i].state &= ~MFS_CHECKED;
    }
    return ok;
}

EXPORT BOOL WINAPI HiliteMenuItem(HWND w, HMENU h, UINT pos, UINT f)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return FALSE;
    m->it[i].state = (m->it[i].state & ~MFS_HILITE) | (f & MF_HILITE);
    return TRUE;
}

EXPORT BOOL WINAPI SetMenuDefaultItem(HMENU h, UINT pos, UINT bypos)
{
    struct menu *m = M(h);
    if (!m)
        return FALSE;
    for (int i = 0; i < m->n; i++)
        m->it[i].state &= ~MFS_DEFAULT;
    if (pos == (UINT)-1)
        return TRUE;
    int i;
    m = find(h, pos, bypos ? MF_BYPOSITION : 0, &i, NULL);
    if (!m)
        return FALSE;
    m->it[i].state |= MFS_DEFAULT;
    return TRUE;
}

EXPORT UINT WINAPI GetMenuDefaultItem(HMENU h, UINT bypos, UINT f)
{
    struct menu *m = M(h);
    if (!m)
        return (UINT)-1;
    for (int i = 0; i < m->n; i++)
        if (m->it[i].state & MFS_DEFAULT)
            return bypos ? (UINT)i : m->it[i].id;
    return (UINT)-1;
}

EXPORT BOOL WINAPI GetMenuItemInfoA(HMENU h, UINT what, BOOL bypos, LPMENUITEMINFOA mi)
{
    int i;
    struct menu *m = find(h, what, bypos ? MF_BYPOSITION : 0, &i, NULL);
    if (!m || !mi)
        return FALSE;
    struct mitem *it = &m->it[i];
    if (mi->fMask & (MIIM_TYPE | MIIM_FTYPE)) mi->fType = it->type;
    if (mi->fMask & MIIM_STATE) mi->fState = it->state;
    if (mi->fMask & MIIM_ID) mi->wID = it->id;
    if (mi->fMask & MIIM_SUBMENU) mi->hSubMenu = it->sub;
    if (mi->fMask & MIIM_DATA) mi->dwItemData = it->data;
    if (mi->fMask & MIIM_CHECKMARKS) mi->hbmpChecked = mi->hbmpUnchecked = NULL;
    if (has_bmp_item(mi)) mi->hbmpItem = it->bmp;
    if ((mi->fMask & MIIM_TYPE) && (it->bmp || (it->type & MFT_BITMAP)) &&
        !(it->text && it->bmp >= HBMMENU_POPUP_CLOSE && it->bmp <= HBMMENU_POPUP_MINIMIZE)) {
        /* the bitmap in place of the text, also of an item that got it with
         * MIIM_BITMAP: dwTypeData is no buffer here, and programs leave
         * anything in it */
        mi->fType |= MFT_BITMAP;
        mi->dwTypeData = (LPSTR)it->bmp;
        mi->cch = it->text ? strlen(it->text) : 0;
    } else if (mi->fMask & (MIIM_TYPE | MIIM_STRING)) {
        const char *t = it->text ? it->text : "";
        if (mi->dwTypeData && mi->cch)
            strncpy_(mi->dwTypeData, t, mi->cch);
        mi->cch = strlen(t);
    }
    return TRUE;
}

EXPORT BOOL WINAPI SetMenuItemInfoA(HMENU h, UINT what, BOOL bypos, LPCMENUITEMINFOA mi)
{
    int i;
    struct menu *m = find(h, what, bypos ? MF_BYPOSITION : 0, &i, NULL);
    if (!m || !mi)
        return FALSE;
    set_from_info(&m->it[i], mi);
    return TRUE;
}

static void set_from_info(struct mitem *it, LPCMENUITEMINFOA mi)
{
    if (mi->fMask & (MIIM_TYPE | MIIM_FTYPE)) it->type = mi->fType;
    if (mi->fMask & MIIM_STATE) it->state = mi->fState;
    if (mi->fMask & MIIM_ID) it->id = mi->wID;
    if (mi->fMask & MIIM_SUBMENU) it->sub = mi->hSubMenu;
    if (mi->fMask & MIIM_DATA) it->data = mi->dwItemData;
    if (has_bmp_item(mi)) it->bmp = mi->hbmpItem;
    if ((mi->fMask & MIIM_TYPE) && (mi->fType & MFT_BITMAP)) {
        /* of a HBMMENU_* value only the low word counts (Word 95) */
        u32 b = (u32)mi->dwTypeData;
        it->bmp = (HBITMAP)(LOWORD(b) < 12 ? LOWORD(b) : b);
    }
    if ((mi->fMask & MIIM_STRING) || ((mi->fMask & MIIM_TYPE) && !(mi->fType & (MFT_BITMAP | MFT_SEPARATOR | MFT_OWNERDRAW)))) {
        mem_free(it->text);
        it->text = mi->dwTypeData ? dup(mi->dwTypeData) : NULL;
    }
}

EXPORT BOOL WINAPI InsertMenuItemA(HMENU h, UINT what, BOOL bypos, LPCMENUITEMINFOA mi)
{
    struct menu *m = M(h);
    if (!m || !mi)
        return FALSE;
    int at = -1;
    struct menu *o = find(h, what, bypos ? MF_BYPOSITION : 0, &at, NULL);
    if (o) m = o;
    else at = -1;
    struct mitem *it = insert_at(m, at);
    if (!it)
        return FALSE;
    set_from_info(it, mi);
    return TRUE;
}

EXPORT BOOL WINAPI GetMenuInfo(HMENU h, LPMENUINFO mi)
{
    struct menu *m = M(h);
    if (!m || !mi)
        return FALSE;
    if (mi->fMask & MIM_STYLE) mi->dwStyle = m->style;
    if (mi->fMask & MIM_HELPID) mi->dwContextHelpID = m->help;
    if (mi->fMask & MIM_MENUDATA) mi->dwMenuData = m->data;
    if (mi->fMask & MIM_MAXHEIGHT) mi->cyMax = 0;
    if (mi->fMask & MIM_BACKGROUND) mi->hbrBack = NULL;
    return TRUE;
}
EXPORT BOOL WINAPI SetMenuInfo(HMENU h, LPCMENUINFO mi)
{
    struct menu *m = M(h);
    if (!m || !mi)
        return FALSE;
    if (mi->fMask & MIM_STYLE) m->style = mi->dwStyle;
    if (mi->fMask & MIM_HELPID) m->help = mi->dwContextHelpID;
    if (mi->fMask & MIM_MENUDATA) m->data = mi->dwMenuData;
    return TRUE;
}
EXPORT DWORD WINAPI GetMenuContextHelpId(HMENU h) { struct menu *m = M(h); return m ? m->help : 0; }
EXPORT BOOL WINAPI SetMenuContextHelpId(HMENU h, DWORD id) { struct menu *m = M(h); if (m) m->help = id; return m != NULL; }
EXPORT LONG WINAPI GetMenuCheckMarkDimensions(void) { return MAKELONG(13, 13); }
EXPORT BOOL WINAPI SetMenuItemBitmaps(HMENU h, UINT p, UINT f, HBITMAP u, HBITMAP c) { return M(h) != NULL; }

/* menu templates (MENUITEMTEMPLATE, version 0; MENUEX_TEMPLATE, version 1) */
static int wcslen_(const WCHAR *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

/* the text of an item, Unicode in the template, in the ANSI code page */
static int item_text(const WCHAR *ws, char *s, int cb)
{
    int n = wcslen_(ws) ? WideCharToMultiByte(CP_ACP, 0, ws, -1, s, cb, NULL, NULL) : 0;
    if (n <= 0) {
        s[0] = 0;
        return 0;
    }
    s[cb - 1] = 0;
    return (int)strlen(s);
}

static const BYTE *parse(HMENU h, const BYTE *p, int ex)
{
    for (;;) {
        if (ex) {
            p = (const BYTE *)(((u32)p + 3) & ~3u);
            DWORD type = *(const DWORD *)p, state = *(const DWORD *)(p + 4), id = *(const DWORD *)(p + 8);
            WORD res = *(const WORD *)(p + 12);
            const WCHAR *ws = (const WCHAR *)(p + 14);
            char s[256];
            int n = item_text(ws, s, sizeof s);
            p = (const BYTE *)(ws + wcslen_(ws) + 1);
            HMENU sub = NULL;
            if (res & 1) {
                p = (const BYTE *)(((u32)p + 3) & ~3u) + 4;     /* dwHelpId */
                sub = CreatePopupMenu();
                p = parse(sub, p, 1);
            }
            MENUITEMINFOA mi = { sizeof mi, MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING,
                                 type, state, id, sub, NULL, NULL, 0, n ? s : NULL, 0, NULL };
            InsertMenuItemA(h, (UINT)-1, TRUE, &mi);
            if (res & 0x80)
                return p;
        } else {
            WORD f = *(const WORD *)p;
            p += 2;
            WORD id = 0;
            if (!(f & MF_POPUP)) {
                id = *(const WORD *)p;
                p += 2;
            }
            const WCHAR *ws = (const WCHAR *)p;
            char s[256];
            int n = item_text(ws, s, sizeof s);
            p = (const BYTE *)(ws + wcslen_(ws) + 1);
            if (f & MF_POPUP) {
                HMENU sub = CreatePopupMenu();
                p = parse(sub, p, 0);
                AppendMenuA(h, (f & ~(MF_END | MF_POPUP)) | MF_POPUP | MF_STRING, (UINT_PTR)sub, s);
            } else if (!n && !id && !(f & ~MF_END))
                AppendMenuA(h, MF_SEPARATOR, 0, NULL);
            else
                AppendMenuA(h, (f & ~MF_END) | MF_STRING, id, s);
            if (f & MF_END)
                return p;
        }
    }
}

EXPORT HMENU WINAPI LoadMenuIndirectA(const MENUTEMPLATEA *t)
{
    const WORD *w = (const WORD *)t;
    HMENU h = CreateMenu();
    if (!h)
        return NULL;
    if (w[0] == 1)
        parse(h, (const BYTE *)(w + 2) + w[1], 1);
    else
        parse(h, (const BYTE *)(w + 2) + w[1], 0);
    return h;
}
EXPORT HMENU WINAPI LoadMenuIndirectW(const MENUTEMPLATEW *t) { return LoadMenuIndirectA((const MENUTEMPLATEA *)t); }

EXPORT HMENU WINAPI LoadMenuA(HINSTANCE inst, LPCSTR name)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_MENU);
    HGLOBAL g = r ? LoadResource(inst, r) : NULL;
    return g ? LoadMenuIndirectA((const MENUTEMPLATEA *)g) : NULL;
}

/* ------------------------------------------------------- measuring, drawing */

/* menus are in the dialog face (MS Sans Serif 8 in Windows 98) */
static HGDIOBJ menu_font(void) { return GetStockObject(DEFAULT_GUI_FONT); }

static HDC measure_dc;
static HDC mdc(void)
{
    if (!measure_dc) {
        measure_dc = CreateCompatibleDC(NULL);
        SelectObject(measure_dc, menu_font());
    }
    return measure_dc;
}

static int text_w(const char *s, int n)
{
    char b[256];
    int k = 0;
    for (int i = 0; i < n && k < (int)sizeof b; i++) {
        if (s[i] == '&' && i + 1 < n)
            i++;                            /* "&x" draws x underlined, "&&" one & */
        b[k++] = s[i];
    }
    SIZE sz;
    if (!GetTextExtentPoint32A(mdc(), b, k, &sz))
        return k * 8;
    return sz.cx;
}

static int tab_at(const char *s)
{
    for (int i = 0; s[i]; i++)
        if (s[i] == '\t')
            return i;
    return -1;
}

static int item_h(struct mitem *it) { return (it->type & MFT_SEPARATOR) ? SEP_H : ITEM_H; }

/* a popup's inside size (no frame) */
static void popup_size(struct menu *m, int *cx, int *cy)
{
    int tw = 0, aw = 0, h = 0;
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        h += item_h(it);
        if (!it->text)
            continue;
        int t = tab_at(it->text);
        int n = t < 0 ? (int)strlen(it->text) : t;
        tw = imax(tw, text_w(it->text, n));
        if (t >= 0)
            aw = imax(aw, text_w(it->text + t + 1, (int)strlen(it->text + t + 1)));
    }
    *cx = 18 + tw + (aw ? 24 + aw : 0) + 18;
    *cy = imax(h, 4);
}

/* item i of a popup, in the popup's client coordinates */
static void popup_item(struct menu *m, int i, int cx, RECT *r)
{
    int y = 0;
    for (int k = 0; k < i; k++)
        y += item_h(&m->it[k]);
    rc_set(r, 0, y, cx, y + item_h(&m->it[i]));
}

/* menu bar items: rectangles relative to the bar's top left, wrapping */
static int bar_layout(struct menu *m, int width, RECT *out)
{
    int x = 0, y = 0;
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        int w = it->text ? text_w(it->text, (int)strlen(it->text)) + 16 : 16;
        if (x > 0 && (x + w > width || (it->type & (MFT_MENUBREAK | MFT_MENUBARBREAK)))) {
            x = 0;
            y += BAR_H;
        }
        if (out)
            rc_set(&out[i], x, y, x + w, y + BAR_H);
        x += w;
    }
    return y + BAR_H;
}

static int has_bar(struct wnd *w)
{
    return !(w->style & WS_CHILD) && w->menu && M(w->menu) && w != desktop;
}

int menu_bar_height(struct wnd *w, int width)
{
    if (!has_bar(w))
        return 0;
    return bar_layout(M(w->menu), imax(width, 1), NULL) + 1;
}

/* the tracking state, shared with the painting code */
struct level { HMENU m; HWND w; int sel; int cx; RECT rc; };
static struct track {
    struct wnd *owner;
    struct level l[8];
    int n, bar, sys, hot;           /* hot: bar item highlighted with no popup open */
    UINT flags;
    int done;
    UINT result;
} *tk;

/* the bar of w in screen coordinates (its bottom line included) */
static void bar_rect(struct wnd *w, RECT *r)
{
    int b, cap;
    frame_metrics(w, &b, &cap);
    int top = w->wr.top + b + cap;
    rc_set(r, w->wr.left + b, top, w->wr.right - b, top + menu_bar_height(w, w->wr.right - w->wr.left - 2 * b));
}

static void draw_item_text(HDC dc, struct mitem *it, RECT *r, int sel, int bar)
{
    int gray = (it->state & MFS_GRAYED) != 0;
    SetBkMode(dc, TRANSPARENT);
    const char *s = it->text ? it->text : "";
    int t = tab_at(s);
    int n = t < 0 ? (int)strlen(s) : t;
    UINT f = DT_SINGLELINE | DT_VCENTER | (bar ? DT_CENTER : DT_LEFT);
    RECT tr = *r, ar = *r;
    if (!bar) {
        tr.left += 18;
        ar.right -= 18;
    }
    for (int pass = gray && !sel ? 0 : 1; pass < 2; pass++) {
        /* grayed text is embossed: white one pixel down-right, then gray */
        int off = pass == 0;
        SetTextColor(dc, syscolor(gray ? (pass == 0 ? COLOR_BTNHIGHLIGHT : COLOR_GRAYTEXT) :
                                         sel && !bar ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT));
        RECT a = tr, b = ar;
        rc_off(&a, off, off);
        rc_off(&b, off, off);
        DrawTextA(dc, s, n, &a, f);
        if (t >= 0)
            DrawTextA(dc, s + t + 1, -1, &b, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
    }
}

void menu_bar_draw(struct wnd *w, HDC dc, const RECT *br)
{
    struct menu *m = M(w->menu);
    if (!m)
        return;
    RECT r = *br;
    FillRect(dc, &r, sysbrush(COLOR_MENU));
    RECT rects[64];
    int n = imin(m->n, 64);
    bar_layout(m, r.right - r.left, rects);
    HFONT of = SelectObject(dc, menu_font());
    for (int i = 0; i < n; i++) {
        RECT ir = rects[i];
        rc_off(&ir, r.left, r.top);
        int sel = tk && tk->owner == w && tk->bar && tk->l[0].sel == i;
        if (sel)
            draw_edge(dc, &ir, tk->n > 1 ? BDR_SUNKENOUTER : BDR_RAISEDINNER, BF_RECT);
        RECT tr = ir;
        if (sel && tk->n > 1)
            rc_off(&tr, 1, 1);
        draw_item_text(dc, &m->it[i], &tr, 0, 1);
    }
    SelectObject(dc, of);
}

static void bar_repaint(struct wnd *w)
{
    if (!has_bar(w) || !visible_chain(w))
        return;
    RECT br;
    bar_rect(w, &br);
    HDC dc = dc_for(w, 0, NULL);
    gdi_cursor(mouse_x, mouse_y, 0);
    rc_off(&br, -w->wr.left, -w->wr.top);
    br.bottom--;
    menu_bar_draw(w, dc, &br);
    DeleteDC(dc);
}

static void check_glyph(HDC dc, const RECT *r, int radio, COLORREF c)
{
    int cx = r->left + 6, cy = (r->top + r->bottom) / 2;
    HBRUSH b = CreateSolidBrush(c);
    if (radio) {
        RECT d;
        rc_set(&d, cx, cy - 1, cx + 4, cy + 3); FillRect(dc, &d, b);
        rc_set(&d, cx + 1, cy - 2, cx + 3, cy + 4); FillRect(dc, &d, b);
    } else {
        for (int i = 0; i < 7; i++) {
            int y = i < 3 ? cy - 1 + i : cy + 1 - (i - 2) + 1;
            RECT d;
            rc_set(&d, cx + i, y - 1, cx + i + 1, y + 2);
            FillRect(dc, &d, b);
        }
    }
    DeleteObject(b);
}

static void arrow_glyph(HDC dc, const RECT *r, COLORREF c)
{
    int x = r->right - 12, cy = (r->top + r->bottom) / 2;
    HBRUSH b = CreateSolidBrush(c);
    for (int i = 0; i < 4; i++) {
        RECT d;
        rc_set(&d, x + i, cy - 3 + i, x + i + 1, cy + 4 - i);
        FillRect(dc, &d, b);
    }
    DeleteObject(b);
}

/* MIIM_BITMAP's picture in the check mark column: a bitmap, or with
 * HBMMENU_CALLBACK drawn by the owner (WM_DRAWITEM for the column, as in
 * Windows 98; the shell's Start menu icons) */
static void item_bitmap(HDC dc, struct mitem *it, const RECT *r, int sel, struct level *l)
{
    RECT b;
    rc_set(&b, r->left + 1, r->top, r->left + 18, r->bottom);
    if (it->bmp == HBMMENU_CALLBACK) {
        DRAWITEMSTRUCT di = { ODT_MENU, 0, it->id, ODA_DRAWENTIRE, (sel ? ODS_SELECTED : 0) | (it->state & MFS_GRAYED ? ODS_GRAYED : 0),
                              (HWND)l->m, dc, b, it->data };
        if (tk && W(tk->owner->h))
            SendMessageA(tk->owner->h, WM_DRAWITEM, 0, (LPARAM)&di);
        return;
    }
    if ((u32)it->bmp < 12)
        return;                         /* the other HBMMENU_* pictures: none */
    BITMAP bm;
    if (!GetObjectA(it->bmp, sizeof bm, &bm))
        return;
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, it->bmp);
    int w = imin(bm.bmWidth, 16), h = imin(bm.bmHeight, r->bottom - r->top);
    BitBlt(dc, b.left, b.top + (b.bottom - b.top - h) / 2, w, h, m, 0, 0, SRCCOPY);
    SelectObject(m, o);
    DeleteDC(m);
}

static void popup_paint(struct level *l, HDC dc)
{
    struct menu *m = M(l->m);
    RECT cr;
    GetClientRect(l->w, &cr);
    FillRect(dc, &cr, sysbrush(COLOR_MENU));
    if (!m)
        return;
    HFONT of = SelectObject(dc, menu_font());
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        RECT r;
        popup_item(m, i, cr.right, &r);
        if (it->type & MFT_SEPARATOR) {
            RECT s = r;
            s.top = (r.top + r.bottom) / 2 - 1;
            s.bottom = s.top + 2;
            s.left += 1; s.right -= 1;
            draw_edge(dc, &s, EDGE_ETCHED, BF_TOP);
            continue;
        }
        int sel = i == l->sel;
        if (sel)
            FillRect(dc, &r, sysbrush(COLOR_HIGHLIGHT));
        if (it->type & MFT_OWNERDRAW) {
            DRAWITEMSTRUCT di = { ODT_MENU, 0, it->id, ODA_DRAWENTIRE, (sel ? ODS_SELECTED : 0) | (it->state & MFS_GRAYED ? ODS_GRAYED : 0) |
                                  (it->state & MFS_CHECKED ? ODS_CHECKED : 0), (HWND)l->m, dc, r, it->data };
            if (tk && W(tk->owner->h))
                SendMessageA(tk->owner->h, WM_DRAWITEM, 0, (LPARAM)&di);
            continue;
        }
        COLORREF fg = syscolor(it->state & MFS_GRAYED ? COLOR_GRAYTEXT : sel ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT);
        if (it->state & MFS_CHECKED)
            check_glyph(dc, &r, (it->type & MFT_RADIOCHECK) != 0, fg);
        else if (it->bmp && !(it->type & MFT_BITMAP))
            item_bitmap(dc, it, &r, sel, l);
        if (it->sub)
            arrow_glyph(dc, &r, fg);
        draw_item_text(dc, it, &r, sel, 0);
    }
    SelectObject(dc, of);
}

static LRESULT WINAPI popup_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        struct level *l = (struct level *)GetWindowLongA(h, GWL_USERDATA);
        if (l && tk)
            popup_paint(l, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case MN_GETHMENU: {
        struct level *l = (struct level *)GetWindowLongA(h, GWL_USERDATA);
        return l && tk ? (LRESULT)l->m : 0;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

void menu_register(void)
{
    register_builtin("#32768", popup_proc, CS_SAVEBITS | CS_DBLCLKS, 0, NULL);
}

/* ----------------------------------------------------------------- tracking */

static void select_in(int lv, int i);

static void close_from(int lv)
{
    while (tk->n > lv) {
        struct level *l = &tk->l[--tk->n];
        if (l->w && !(tk->bar && tk->n == 0)) {
            DestroyWindow(l->w);
            l->w = NULL;
        }
    }
}

static void item_screen(int lv, int i, RECT *r)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (tk->bar && lv == 0) {
        RECT rects[64];
        bar_layout(m, l->rc.right - l->rc.left, rects);
        *r = rects[imin(i, 63)];
        rc_off(r, l->rc.left, l->rc.top);
        return;
    }
    popup_item(m, i, l->cx, r);
    struct wnd *pw = W(l->w);
    if (pw)
        rc_off(r, pw->cr.left, pw->cr.top);
}

static void notify_select(int lv)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (!m || !W(tk->owner->h))
        return;
    if (l->sel < 0) {
        SendMessageA(tk->owner->h, WM_MENUSELECT, MAKEWPARAM(0, 0xFFFF), 0);
        return;
    }
    struct mitem *it = &m->it[l->sel];
    UINT f = it->type | it->state | (it->sub ? MF_POPUP : 0) | (tk->sys ? MF_SYSMENU : 0);
    SendMessageA(tk->owner->h, WM_MENUSELECT, MAKEWPARAM(it->sub ? (UINT)l->sel : it->id, f), (LPARAM)l->m);
}

static void open_popup(HMENU hm, int x, int y, int alt_x, int alt_y)
{
    if (tk->n >= 8)
        return;
    struct menu *m = M(hm);
    if (!m)
        return;
    struct level *l = &tk->l[tk->n];
    memset(l, 0, sizeof *l);
    l->m = hm;
    l->sel = -1;
    if (W(tk->owner->h))
        SendMessageA(tk->owner->h, WM_INITMENUPOPUP, (WPARAM)hm, MAKELPARAM(tk->n ? (UINT)tk->l[tk->n - 1].sel : 0, tk->sys));
    int cx, cy;
    popup_size(m, &cx, &cy);
    l->cx = cx;
    int ww = cx + 6, wh = cy + 6;
    if (x + ww > scr_w) x = imax(alt_x - ww, 0);
    if (y + wh > scr_h) y = imax(alt_y - wh, 0);
    tk->n++;
    l->w = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "#32768", NULL, WS_POPUP | WS_DLGFRAME | WS_CLIPSIBLINGS,
                           x, y, ww, wh, NULL, NULL, NULL, NULL);
    if (!l->w) {
        tk->n--;
        return;
    }
    SetWindowLongA(l->w, GWL_USERDATA, (LONG)l);
    struct wnd *pw = W(l->w);
    l->rc = pw->wr;
    SetWindowPos(l->w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

/* the submenu of an item, NULL if it has none or the program has destroyed
 * it: the item is then as good as one without */
static struct menu *sub_of(const struct mitem *it) { return it->sub ? M(it->sub) : NULL; }

/* open the submenu of the selected item of level lv */
static void open_sub(int lv, int select_first)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (!m || l->sel < 0 || !sub_of(&m->it[l->sel]) || (m->it[l->sel].state & MFS_GRAYED))
        return;
    close_from(lv + 1);
    RECT r;
    item_screen(lv, l->sel, &r);
    if (tk->bar && lv == 0)
        open_popup(m->it[l->sel].sub, r.left, r.bottom, r.left, r.top);
    else
        open_popup(m->it[l->sel].sub, l->rc.right - 3, r.top - 3, l->rc.left + 3, r.bottom + 3);
    if (tk->bar && lv == 0)
        bar_repaint(tk->owner);
    if (select_first && tk->n == lv + 2)
        select_in(lv + 1, 0);
}

static void redraw_level(int lv)
{
    if (tk->bar && lv == 0)
        bar_repaint(tk->owner);
    else if (tk->l[lv].w) {
        InvalidateRect(tk->l[lv].w, NULL, FALSE);
        UpdateWindow(tk->l[lv].w);
    }
}

static void select_in(int lv, int i)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (!m)
        return;
    if (i >= m->n)
        i = -1;
    if (i >= 0 && (m->it[i].type & MFT_SEPARATOR))
        i = -1;
    if (l->sel == i)
        return;
    l->sel = i;
    redraw_level(lv);
    notify_select(lv);
}

/* the next selectable item from i in direction d */
static int step(struct menu *m, int i, int d)
{
    for (int k = 0; k < m->n; k++) {
        i = i < 0 ? (d > 0 ? 0 : m->n - 1) : (i + d + m->n) % m->n;
        if (!(m->it[i].type & MFT_SEPARATOR))
            return i;
    }
    return -1;
}

static void choose(struct mitem *it)
{
    if ((it->state & MFS_GRAYED) || (it->type & MFT_SEPARATOR) || sub_of(it))
        return;
    tk->result = it->id;
    tk->done = 1;
}

/* level and item under a screen point; -1 level if none */
static int hit(int x, int y, int *item)
{
    POINT p = { x, y };
    for (int lv = tk->n - 1; lv >= 0; lv--) {
        struct level *l = &tk->l[lv];
        if (!PtInRect(&l->rc, p))
            continue;
        struct menu *m = M(l->m);
        *item = -1;
        for (int i = 0; m && i < m->n; i++) {
            RECT r;
            item_screen(lv, i, &r);
            if (PtInRect(&r, p)) {
                *item = i;
                break;
            }
        }
        return lv;
    }
    return -1;
}

static void on_mouse(UINT msg, int x, int y)
{
    int item = -1, lv = hit(x, y, &item);
    int down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
    int up = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP;
    if (lv < 0) {
        if (down) {
            tk->done = 1;
            tk->result = 0;
        } else if (tk->n > 0 && !(tk->bar && tk->n == 1)) {
            struct level *t = &tk->l[tk->n - 1];
            struct menu *m = M(t->m);
            if (t->sel >= 0 && m && !sub_of(&m->it[t->sel]))
                select_in(tk->n - 1, -1);
        }
        return;
    }
    struct menu *m = M(tk->l[lv].m);
    int barlv = tk->bar && lv == 0;
    if (barlv) {
        if (item < 0)
            return;
        if (down && tk->l[0].sel == item && tk->n > 1) {
            tk->done = 1;                   /* a click on the open item closes */
            tk->result = 0;
            return;
        }
        if (tk->l[0].sel != item || (down && tk->n == 1)) {
            close_from(1);
            select_in(0, item);
            if (!(tk->hot && !down))
                open_sub(0, 0);
            bar_repaint(tk->owner);
        }
        return;
    }
    if (item >= 0 && item != tk->l[lv].sel) {
        close_from(lv + 1);
        select_in(lv, item);
        if (sub_of(&m->it[item]))
            open_sub(lv, 0);
    } else if (item >= 0 && tk->n > lv + 1 && !sub_of(&m->it[item]))
        close_from(lv + 1);
    if (up && item >= 0)
        choose(&m->it[item]);
}

static int mnemonic(struct menu *m, int c)
{
    c = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)c);
    for (int i = 0; i < m->n; i++) {
        const char *s = m->it[i].text;
        for (int k = 0; s && s[k]; k++)
            if (s[k] == '&' && s[k + 1] != '&') {
                int d = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)s[k + 1]);
                if (d == c)
                    return i;
                break;
            }
    }
    return -1;
}

static void on_key(UINT msg, int k)
{
    int top = tk->n - 1;
    struct level *l = &tk->l[top];
    struct menu *m = M(l->m);
    int on_bar = tk->bar && top == 0;
    if (!m) {                   /* destroyed while it is shown */
        tk->done = 1;
        tk->result = 0;
        return;
    }
    if (msg == WM_CHAR || msg == WM_SYSCHAR) {
        if (k == ' ' && tk->sys)
            return;
        int i = mnemonic(m, k);
        if (i < 0)
            return;
        select_in(top, i);
        if (sub_of(&m->it[i]))
            open_sub(top, 1);
        else
            choose(&m->it[i]);
        return;
    }
    switch (k) {
    case VK_ESCAPE:
        if (on_bar || (!tk->bar && tk->n == 1)) {
            tk->done = 1;
            tk->result = 0;
        } else {
            close_from(top);
            if (tk->bar && tk->n == 1) {
                tk->hot = 1;
                bar_repaint(tk->owner);
            }
        }
        return;
    case VK_MENU: case VK_F10:
        tk->done = 1;
        tk->result = 0;
        return;
    case VK_UP: case VK_DOWN:
        if (on_bar) {
            tk->hot = 0;
            open_sub(0, 1);
            return;
        }
        select_in(top, step(m, l->sel, k == VK_UP ? -1 : 1));
        return;
    case VK_LEFT: case VK_RIGHT:
        if (k == VK_RIGHT && !on_bar && l->sel >= 0 && sub_of(&m->it[l->sel])) {
            open_sub(top, 1);
            return;
        }
        if (k == VK_LEFT && !on_bar && top >= (tk->bar ? 2 : 1)) {
            close_from(top);
            return;
        }
        if (tk->bar) {
            struct menu *bm = M(tk->l[0].m);
            int had = tk->n > 1;
            close_from(1);
            select_in(0, step(bm, tk->l[0].sel, k == VK_LEFT ? -1 : 1));
            if (had)
                open_sub(0, 1);
            bar_repaint(tk->owner);
        }
        return;
    case VK_RETURN: case VK_SPACE:
        if (l->sel < 0) {
            if (on_bar)
                return;
            return;
        }
        if (sub_of(&m->it[l->sel])) {
            tk->hot = 0;
            open_sub(top, 1);
        } else
            choose(&m->it[l->sel]);
        return;
    }
}

/* the loop: start with the bar (bar_item >= 0, popup open unless keyboard
 * mode) or with a popup at x, y */
static UINT track(struct wnd *owner, HMENU hm, int bar, int bar_item, int keyboard, int x, int y, UINT flags, int sys)
{
    if (tk)
        return 0;                   /* one menu at a time */
    struct track t;
    memset(&t, 0, sizeof t);
    tk = &t;
    t.owner = owner;
    t.bar = bar;
    t.sys = sys;
    t.flags = flags;
    HWND oh = owner->h;
    SendMessageA(oh, WM_ENTERMENULOOP, sys, 0);
    SendMessageA(oh, WM_SETCURSOR, (WPARAM)oh, MAKELPARAM(HTMENU, 0));
    if (!(flags & TPM_NONOTIFY) || bar)
        SendMessageA(oh, WM_INITMENU, (WPARAM)hm, 0);
    if (bar) {
        t.l[0].m = hm;
        t.l[0].w = oh;
        t.l[0].sel = -1;
        bar_rect(owner, &t.l[0].rc);
        t.n = 1;
        t.hot = keyboard;
        select_in(0, imax(bar_item, 0));
        if (!keyboard)
            open_sub(0, 0);
        bar_repaint(owner);
    } else {
        open_popup(hm, x, y, x, y);
        if (keyboard)
            select_in(0, step(M(hm), -1, 1));
    }
    struct wnd *old_cap = capture_w;
    capture_w = owner;
    if (old_cap && W(old_cap->h))       /* the window that had it hears of it */
        SendMessageA(old_cap->h, WM_CAPTURECHANGED, 0, (LPARAM)oh);
    MSG m;
    while (!t.done && W(oh) && t.n > 0) {
        /* nothing to do: the owner hears that the menu waits (a program
         * may end the menu there), as in Windows. The look yields: a
         * program that answers each WM_ENTERIDLE with posted messages
         * does not keep the other threads from running. */
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE)) {
            SendMessageA(oh, WM_ENTERIDLE, MSGF_MENU, (LPARAM)t.l[t.n - 1].w);
            if (t.done || !W(oh) || t.n <= 0)
                break;
        }
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        switch (m.message) {
        case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN: case WM_MBUTTONUP: {
            POINT p = { (short)LOWORD(m.lParam), (short)HIWORD(m.lParam) };
            ClientToScreen(m.hwnd, &p);
            UINT msg = m.message == WM_RBUTTONDOWN && (flags & TPM_RIGHTBUTTON) ? WM_LBUTTONDOWN :
                       m.message == WM_RBUTTONUP && (flags & TPM_RIGHTBUTTON) ? WM_LBUTTONUP : m.message;
            on_mouse(msg, p.x, p.y);
            break;
        }
        case WM_NCMOUSEMOVE: case WM_NCLBUTTONDOWN: case WM_NCLBUTTONUP: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONUP:
            on_mouse(m.message - WM_NCMOUSEMOVE + WM_MOUSEMOVE, (short)LOWORD(m.lParam), (short)HIWORD(m.lParam));
            break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            on_key(m.message, (int)m.wParam);
            TranslateMessage(&m);
            break;
        case WM_CHAR: case WM_SYSCHAR:
            on_key(m.message, (int)(u8)m.wParam);
            break;
        case WM_KEYUP: case WM_SYSKEYUP:
            break;
        default:
            DispatchMessageA(&m);
        }
    }
    capture_w = old_cap && W(old_cap->h) ? old_cap : NULL;
    if (bar) {
        t.l[0].sel = -1;
        close_from(1);
        t.n = 0;
    } else
        close_from(0);
    tk = NULL;
    if (W(oh)) {
        if (bar)
            bar_repaint(owner);
        SendMessageA(oh, WM_MENUSELECT, MAKEWPARAM(0, 0xFFFF), 0);
        SendMessageA(oh, WM_EXITMENULOOP, sys, 0);
    }
    process_paints();
    return t.result;
}

EXPORT BOOL WINAPI TrackPopupMenuEx(HMENU h, UINT f, int x, int y, HWND hw, LPTPMPARAMS p)
{
    struct wnd *w = W(hw);
    struct menu *m = M(h);
    if (!w || !m || !m->n)
        return FALSE;
    int cx, cy;
    popup_size(m, &cx, &cy);
    cx += 6; cy += 6;
    if (f & TPM_CENTERALIGN) x -= cx / 2;
    else if (f & TPM_RIGHTALIGN) x -= cx;
    if (f & TPM_VCENTERALIGN) y -= cy / 2;
    else if (f & TPM_BOTTOMALIGN) y -= cy;
    x = imax(imin(x, scr_w - cx), 0);
    y = imax(imin(y, scr_h - cy), 0);
    UINT id = track(w, h, 0, -1, 0, x, y, f, 0);
    if (f & TPM_RETURNCMD)
        return (BOOL)id;
    if (id && W(hw) && !(f & TPM_NONOTIFY))
        PostMessageA(hw, WM_COMMAND, id, 0);
    return TRUE;
}

EXPORT BOOL WINAPI TrackPopupMenu(HMENU h, UINT f, int x, int y, int r, HWND hw, const RECT *rc)
{
    return TrackPopupMenuEx(h, f, x, y, hw, NULL);
}

EXPORT BOOL WINAPI EndMenu(void)
{
    if (tk) {
        tk->done = 1;
        tk->result = 0;
    }
    return TRUE;
}

/* WM_CANCELMODE to the window that has the menu up (DefWindowProc) */
void menu_cancel(HWND h)
{
    if (tk && tk->owner && tk->owner->h == h)
        EndMenu();
}

/* --------------------------------------------------- windows and their menus */

EXPORT HMENU WINAPI GetMenu(HWND h)
{
    struct wnd *w = W(h);
    return w && !(w->style & WS_CHILD) ? w->menu : NULL;
}

EXPORT BOOL WINAPI SetMenu(HWND h, HMENU m)
{
    struct wnd *w = W(h);
    if (!w || (w->style & WS_CHILD) || (m && !M(m)))
        return FALSE;
    w->menu = m;
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return TRUE;
}

EXPORT BOOL WINAPI DrawMenuBar(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return TRUE;
}

EXPORT BOOL WINAPI GetMenuItemRect(HWND h, HMENU hm, UINT i, RECT *r)
{
    struct wnd *w = W(h);
    struct menu *m = M(hm);
    if (!m || i >= (UINT)m->n || !r)
        return FALSE;
    if (w && w->menu == hm && has_bar(w)) {
        RECT br, rects[64];
        bar_rect(w, &br);
        bar_layout(m, br.right - br.left, rects);
        *r = rects[imin((int)i, 63)];
        rc_off(r, br.left, br.top);
        return TRUE;
    }
    for (int lv = 0; tk && lv < tk->n; lv++)
        if (tk->l[lv].m == hm) {
            item_screen(lv, (int)i, r);
            return TRUE;
        }
    return FALSE;
}

EXPORT int WINAPI MenuItemFromPoint(HWND h, HMENU hm, POINT p)
{
    struct menu *m = M(hm);
    for (int i = 0; m && i < m->n; i++) {
        RECT r;
        if (GetMenuItemRect(h, hm, (UINT)i, &r) && PtInRect(&r, p))
            return i;
    }
    return -1;
}

/* the system menu: one per window, made on first use */
static struct { HWND h; HMENU m; } sysm[32];

/* the window's own system menu has no Close, or a greyed one: its close
 * box is greyed and does nothing */
int sysmenu_no_close(HWND h)
{
    for (int i = 0; i < 32; i++)
        if (sysm[i].m && sysm[i].h == h)
            return (GetMenuState(sysm[i].m, SC_CLOSE, MF_BYCOMMAND) & (MF_GRAYED | MF_DISABLED)) != 0;
    return 0;
}

EXPORT HMENU WINAPI GetSystemMenu(HWND h, BOOL revert)
{
    if (!W(h))
        return NULL;
    int free_slot = -1;
    for (int i = 0; i < 32; i++) {
        if (sysm[i].h == h) {
            if (revert) {
                DestroyMenu(sysm[i].m);
                sysm[i].h = NULL;
                return NULL;
            }
            return sysm[i].m;
        }
        if ((!sysm[i].h || !W(sysm[i].h)) && free_slot < 0)
            free_slot = i;
    }
    if (revert || free_slot < 0)
        return NULL;
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, SC_RESTORE, ui_text(UI_RESTORE, 0));
    AppendMenuA(m, MF_STRING, SC_MOVE, ui_text(UI_MOVE, 0));
    AppendMenuA(m, MF_STRING, SC_SIZE, ui_text(UI_SIZE, 0));
    AppendMenuA(m, MF_STRING, SC_MINIMIZE, ui_text(UI_MINIMIZE, 0));
    AppendMenuA(m, MF_STRING, SC_MAXIMIZE, ui_text(UI_MAXIMIZE, 0));
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, SC_CLOSE, ui_text(UI_CLOSE, 0));
    sysm[free_slot].h = h;
    sysm[free_slot].m = m;
    return m;
}

static void sys_menu(struct wnd *w)
{
    while (w->style & WS_CHILD)
        w = w->parent;
    if (!(w->style & WS_SYSMENU))
        return;
    HMENU m = GetSystemMenu(w->h, FALSE);
    if (!m)
        return;
    int maxed = (w->style & WS_MAXIMIZE) != 0, iconic = w->iconic;
    EnableMenuItem(m, SC_RESTORE, MF_BYCOMMAND | (maxed || iconic ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, SC_MOVE, MF_BYCOMMAND | (!maxed && !iconic ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, SC_SIZE, MF_BYCOMMAND | ((w->style & WS_THICKFRAME) && !maxed && !iconic ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, SC_MINIMIZE, MF_BYCOMMAND | ((w->style & WS_MINIMIZEBOX) && !iconic ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(m, SC_MAXIMIZE, MF_BYCOMMAND | ((w->style & WS_MAXIMIZEBOX) && !maxed ? MF_ENABLED : MF_GRAYED));
    SetMenuDefaultItem(m, SC_CLOSE, FALSE);
    int b, cap;
    frame_metrics(w, &b, &cap);
    HWND h = w->h;
    UINT id = track(w, m, 0, -1, 1, w->wr.left + b, w->wr.top + b + cap, TPM_RETURNCMD, 1);
    if (id && W(h))
        SendMessageA(h, WM_SYSCOMMAND, id, 0);
}

/* DefWindowProc: WM_SYSCOMMAND SC_KEYMENU (F10, Alt+letter, Alt+Space)
 * and SC_MOUSEMENU (a click on the bar) */
void menu_sys_command(struct wnd *w, WPARAM wp, LPARAM lp)
{
    while (w->style & WS_CHILD)
        w = w->parent;
    if ((wp & 0xFFF0) == SC_MOUSEMENU) {
        if (!has_bar(w))
            return;
        RECT br, rects[64];
        bar_rect(w, &br);
        struct menu *m = M(w->menu);
        int n = imin(m->n, 64);
        bar_layout(m, br.right - br.left, rects);
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        for (int i = 0; i < n; i++) {
            rc_off(&rects[i], br.left, br.top);
            if (PtInRect(&rects[i], p)) {
                UINT id = track(w, w->menu, 1, i, 0, 0, 0, 0, 0);
                if (id && W(w->h))
                    PostMessageA(w->h, WM_COMMAND, id, 0);
                return;
            }
        }
        return;
    }
    int c = (int)lp;
    if (c == ' ') {
        sys_menu(w);
        return;
    }
    if (!has_bar(w)) {
        if (c)
            MessageBeep(0);
        return;
    }
    int item = 0, keyboard = 1;
    if (c) {
        item = mnemonic(M(w->menu), c);
        if (item < 0) {
            MessageBeep(0);
            return;
        }
        keyboard = 0;
    }
    UINT id = track(w, w->menu, 1, item, keyboard, 0, 0, 0, 0);
    if (id && W(w->h))
        PostMessageA(w->h, WM_COMMAND, id, 0);
}

/* the window is going away: its bar menu and its system menu go too */
void menu_window_gone(struct wnd *w)
{
    if (has_bar(w))
        DestroyMenu(w->menu);
    for (int i = 0; i < 32; i++)
        if (sysm[i].h == w->h) {
            DestroyMenu(sysm[i].m);
            sysm[i].h = NULL;
            sysm[i].m = NULL;
        }
}

/* ------------------------------------------------------------ the session */

EXPORT BOOL WINAPI ExitWindowsEx(UINT f, DWORD reserved)
{
    wnd_init();
    int force = (f & EWX_FORCE) != 0;
    /* a program that does not respond is not asked (and does not hold
     * the shutdown up); one that answers within 5 s may say no */
    DWORD_PTR yes;
    if (!force)
        for (struct wnd *w = desktop->child; w; w = w->next)
            if (SendMessageTimeoutA(w->h, WM_QUERYENDSESSION, 0, 0, SMTO_ABORTIFHUNG, HUNG_MS, &yes) && !yes)
                return FALSE;
    for (struct wnd *w = desktop->child; w; w = w->next)
        SendMessageTimeoutA(w->h, WM_ENDSESSION, TRUE, 0, SMTO_ABORTIFHUNG, HUNG_MS, &yes);
    if (f & EWX_REBOOT) {
        vendor(W98RW_KLOG_FLUSH, NULL, NULL, NULL, 0);     /* the kernel's log file and disk cache out first */
        __asm__ volatile("outb %b0, $0x64" :: "a"((u8)0xFE));     /* keyboard controller reset */
    }
    ExitProcess(0);
    return TRUE;
}
