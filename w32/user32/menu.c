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
    HBITMAP bmp, checked, unchecked;
    int cx, cy;         /* the owner's answer to WM_MEASUREITEM */
    int measured;
    RECT r;             /* in the popup's client area, or in the bar */
    int tab;            /* where the text after a tab starts, from r.left */
};
struct menu {
    struct mitem *it;
    int n, cap;
    int popup;          /* made by CreatePopupMenu */
    DWORD style, help;
    ULONG_PTR data;
    UINT max_h;
    HBRUSH back;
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
#define BAR_H GetSystemMetrics(SM_CYMENUSIZE)

/* ------------------------------------------------------------ the objects */

static void sys_states(struct wnd *w, HMENU m);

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
        if (m->it[i].sub && m->it[i].bmp != HBMMENU_SYSTEM)     /* that one is the MDI child's */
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
    int popup = -1;
    for (int i = 0; i < m->n; i++) {
        if (m->it[i].sub) {
            struct menu *s = find(m->it[i].sub, what, flags, idx, owner);
            if (s)
                return s;
        }
        if (m->it[i].id != what)
            continue;
        if (!m->it[i].sub) {
            *idx = i;
            if (owner) *owner = h;
            return m;
        }
        popup = i;              /* only if no item has the ID */
    }
    if (popup < 0)
        return NULL;
    *idx = popup;
    if (owner) *owner = h;
    return m;
}

static char *dup(const char *s)
{
    unsigned n = strlen(s);
    char *d = mem_alloc(n + 1);
    if (d)
        memcpy(d, s, n);
    return d;
}

#define OFF (MFS_GRAYED | MFS_DISABLED)

static BOOL set_from_info(struct mitem *it, LPCMENUITEMINFOA mi);

/* hbmpItem came with Windows 98: a Windows 95 program's structure ends
 * before it */
static int has_bmp_item(LPCMENUITEMINFOA mi) { return (mi->fMask & MIIM_BITMAP) && mi->cbSize >= sizeof *mi; }

/* MF_ flags (AppendMenu and friends) into an item. MF_DEFAULT is not for
 * them (SetMenuDefaultItem, MIIM_STATE). An owner-drawn item keeps the text
 * it had. An item without a text is a separator, and a separator is
 * grayed. */
static void set_from_flags(struct mitem *it, UINT f, UINT_PTR id, LPCSTR s)
{
    it->type = f & (MFT_BITMAP | MFT_MENUBARBREAK | MFT_MENUBREAK | MFT_OWNERDRAW | MFT_RADIOCHECK |
                    MFT_SEPARATOR | MFT_RIGHTJUSTIFY);
    it->state = (it->state & MFS_HILITE) | (f & (OFF | MFS_CHECKED | MFS_HILITE));
    it->sub = (f & MF_POPUP) ? (HMENU)id : NULL;
    it->id = (UINT)id;                  /* a popup's own ID is its menu */
    it->measured = 0;
    if (f & MF_OWNERDRAW) {
        it->data = (ULONG_PTR)s;
        return;
    }
    mem_free(it->text);
    it->text = NULL;
    it->bmp = NULL;                     /* it had one before ModifyMenu */
    if (f & MF_BITMAP) {
        it->bmp = (HBITMAP)s;
        if ((UINT_PTR)s < 12)
            it->type &= ~MFT_BITMAP;    /* one of the system's own */
    } else if (!(f & MF_SEPARATOR) && s)
        it->text = dup(s);
    else {
        it->type |= MFT_SEPARATOR;
        it->state |= OFF;
    }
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
    while (!m->popup && at > 0 && (UINT_PTR)m->it[at - 1].bmp >= (UINT_PTR)HBMMENU_SYSTEM &&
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
    if (!m || ((f & MF_POPUP) && !M((HMENU)id)))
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

/* Windows says that it changed the "Switch To" item of any menu: programs
 * of Windows 3.x did that, and Windows 95 no longer has the item */
static BOOL no_item(HMENU h, UINT what, int bypos) { return M(h) && !bypos && what == SC_TASKLIST; }

EXPORT BOOL WINAPI ModifyMenuA(HMENU h, UINT pos, UINT f, UINT_PTR id, LPCSTR s)
{
    int i;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (!m)
        return no_item(h, pos, (f & MF_BYPOSITION) != 0);
    if ((f & MF_POPUP) && !M((HMENU)id))
        return FALSE;
    if (m->it[i].sub && (HMENU)id != m->it[i].sub)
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
    UINT r = it->type | it->state | (it->bmp && !it->text ? MF_BITMAP : 0);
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
    UINT old = m->it[i].state & OFF;
    /* gray and disabled add up; MF_ENABLED takes both away */
    if (f & OFF)
        m->it[i].state |= f & OFF;
    else
        m->it[i].state &= ~OFF;
    return (BOOL)old;
}

/* the items first..last of one menu, the one that has the first found of
 * them; separators do not count */
EXPORT BOOL WINAPI CheckMenuRadioItem(HMENU h, UINT first, UINT last, UINT check, UINT f)
{
    BOOL ok = FALSE;
    struct menu *of = NULL;
    for (UINT k = first; k <= last; k++) {
        int i;
        struct menu *m = find(h, k, f, &i, NULL);
        if (m && !of)
            of = m;
        if (m && m == of && !(m->it[i].type & MFT_SEPARATOR)) {
            if (k == check) {
                m->it[i].state |= MFS_CHECKED;
                m->it[i].type |= MFT_RADIOCHECK;
                ok = TRUE;
            } else
                m->it[i].state &= ~MFS_CHECKED;
        }
        if (k == (UINT)-1)
            break;
    }
    return ok;
}

EXPORT BOOL WINAPI HiliteMenuItem(HWND w, HMENU h, UINT pos, UINT f)
{
    int i;
    if (!W(w) || !M(h))
        return FALSE;
    struct menu *m = find(h, pos, f, &i, NULL);
    if (m)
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
    for (int i = 0; i < m->n; i++)      /* not in the submenus */
        if (pos == (bypos ? (UINT)i : m->it[i].id)) {
            if (m->it[i].type & MFT_SEPARATOR)
                return FALSE;
            m->it[i].state |= MFS_DEFAULT;
            return TRUE;
        }
    return FALSE;
}

EXPORT UINT WINAPI GetMenuDefaultItem(HMENU h, UINT bypos, UINT f)
{
    struct menu *m = M(h);
    int i = 0;
    while (m && i < m->n && !(m->it[i].state & MFS_DEFAULT))
        i++;
    if (!m || i == m->n || (!(f & GMDI_USEDISABLED) && (m->it[i].state & OFF)))
        return (UINT)-1;
    if ((f & GMDI_GOINTOPOPUPS) && m->it[i].sub) {
        UINT in = GetMenuDefaultItem(m->it[i].sub, bypos, f);
        if (in != (UINT)-1)
            return in;
    }
    return bypos ? (UINT)i : m->it[i].id;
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
    if (mi->fMask & MIIM_CHECKMARKS) mi->hbmpChecked = it->checked, mi->hbmpUnchecked = it->unchecked;
    if (has_bmp_item(mi)) mi->hbmpItem = it->bmp;
    if ((mi->fMask & MIIM_TYPE) && (it->bmp || (it->type & MFT_BITMAP))) {
        /* the bitmap in place of the text, also of an item that got it with
         * MIIM_BITMAP: dwTypeData is no buffer here, and programs leave
         * anything in it */
        mi->fType |= MFT_BITMAP;
        mi->dwTypeData = (LPSTR)it->bmp;
        mi->cch = it->text ? strlen(it->text) : 0;
    } else if (mi->fMask & (MIIM_TYPE | MIIM_STRING)) {
        const char *t = it->text ? it->text : "";
        UINT n = strlen(t);
        if (mi->dwTypeData && mi->cch) {
            strncpy_(mi->dwTypeData, t, mi->cch);
            n = strlen(mi->dwTypeData);
        }
        mi->cch = n;
    }
    return TRUE;
}

EXPORT BOOL WINAPI SetMenuItemInfoA(HMENU h, UINT what, BOOL bypos, LPCMENUITEMINFOA mi)
{
    int i;
    struct menu *m = find(h, what, bypos ? MF_BYPOSITION : 0, &i, NULL);
    if (!mi)
        return FALSE;
    return m ? set_from_info(&m->it[i], mi) : no_item(h, what, bypos);
}

static BOOL set_from_info(struct mitem *it, LPCMENUITEMINFOA mi)
{
    if ((mi->fMask & MIIM_SUBMENU) && mi->hSubMenu != it->sub) {
        if (mi->hSubMenu && !M(mi->hSubMenu))
            return FALSE;
        if (it->sub)
            DestroyMenu(it->sub);
    }
    it->measured = 0;
    if (mi->fMask & (MIIM_TYPE | MIIM_FTYPE)) it->type = mi->fType;
    if (mi->fMask & MIIM_STATE) it->state = mi->fState;
    if (mi->fMask & MIIM_ID) it->id = mi->wID;
    if (mi->fMask & MIIM_SUBMENU) it->sub = mi->hSubMenu;
    if (mi->fMask & MIIM_DATA) it->data = mi->dwItemData;
    if (mi->fMask & MIIM_CHECKMARKS) it->checked = mi->hbmpChecked, it->unchecked = mi->hbmpUnchecked;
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
    if ((mi->fMask & (MIIM_TYPE | MIIM_FTYPE | MIIM_STRING | MIIM_BITMAP)) && !it->text && !it->bmp && !(it->type & MFT_OWNERDRAW))
        it->type |= MFT_SEPARATOR;
    if ((mi->fMask & MIIM_STATE) && (it->type & MFT_SEPARATOR))
        it->state |= OFF;
    return TRUE;
}

EXPORT BOOL WINAPI InsertMenuItemA(HMENU h, UINT what, BOOL bypos, LPCMENUITEMINFOA mi)
{
    struct menu *m = M(h);
    if (!m || !mi || ((mi->fMask & MIIM_SUBMENU) && mi->hSubMenu && !M(mi->hSubMenu)))
        return FALSE;
    int at = -1;
    struct menu *o = find(h, what, bypos ? MF_BYPOSITION : 0, &at, NULL);
    if (o) m = o;
    else at = -1;
    struct mitem *it = insert_at(m, at);
    return it && set_from_info(it, mi);
}

EXPORT BOOL WINAPI GetMenuInfo(HMENU h, LPMENUINFO mi)
{
    struct menu *m = M(h);
    if (!m || !mi || mi->cbSize < sizeof *mi)
        return FALSE;
    if (mi->fMask & MIM_STYLE) mi->dwStyle = m->style;
    if (mi->fMask & MIM_HELPID) mi->dwContextHelpID = m->help;
    if (mi->fMask & MIM_MENUDATA) mi->dwMenuData = m->data;
    if (mi->fMask & MIM_MAXHEIGHT) mi->cyMax = m->max_h;
    if (mi->fMask & MIM_BACKGROUND) mi->hbrBack = m->back;
    return TRUE;
}
EXPORT BOOL WINAPI SetMenuInfo(HMENU h, LPCMENUINFO mi)
{
    struct menu *m = M(h);
    if (!m || !mi || mi->cbSize < sizeof *mi)
        return FALSE;
    if (mi->fMask & MIM_STYLE) m->style = mi->dwStyle;
    if (mi->fMask & MIM_HELPID) m->help = mi->dwContextHelpID;
    if (mi->fMask & MIM_MENUDATA) m->data = mi->dwMenuData;
    if (mi->fMask & MIM_MAXHEIGHT) m->max_h = mi->cyMax;
    if (mi->fMask & MIM_BACKGROUND) m->back = mi->hbrBack;
    for (int i = 0; (mi->fMask & MIM_APPLYTOSUBMENUS) && i < m->n; i++)
        if (m->it[i].sub)
            SetMenuInfo(m->it[i].sub, mi);
    return TRUE;
}
EXPORT DWORD WINAPI GetMenuContextHelpId(HMENU h) { struct menu *m = M(h); return m ? m->help : 0; }
EXPORT BOOL WINAPI SetMenuContextHelpId(HMENU h, DWORD id) { struct menu *m = M(h); if (m) m->help = id; return m != NULL; }
EXPORT LONG WINAPI GetMenuCheckMarkDimensions(void) { return MAKELONG(13, 13); }
EXPORT BOOL WINAPI SetMenuItemBitmaps(HMENU h, UINT p, UINT f, HBITMAP u, HBITMAP c)
{
    int i;
    struct menu *m = find(h, p, f, &i, NULL);
    if (!m)
        return FALSE;
    m->it[i].unchecked = u;
    m->it[i].checked = c;
    return TRUE;
}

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
            } else
                AppendMenuA(h, (f & ~MF_END) | MF_STRING, id, n ? s : NULL);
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

/* the default item of a popup is in bold */
static HFONT bold;
static HGDIOBJ item_font(const struct mitem *it)
{
    LOGFONTA lf;
    if (!(it->state & MFS_DEFAULT))
        return menu_font();
    if (!bold && GetObjectA(menu_font(), sizeof lf, &lf)) {
        lf.lfWeight = FW_BOLD;
        bold = CreateFontIndirectA(&lf);
    }
    return bold ? bold : menu_font();
}

static HDC measure_dc;
/* params.c: the menu font is another one */
void menu_font_changed(void)
{
    HFONT f = bold;
    bold = NULL;
    if (f)
        DeleteObject(f);
    if (measure_dc)
        SelectObject(measure_dc, menu_font());
}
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

/* twice the average width of a letter: what is around an owner's item */
static int two_avec(void)
{
    static int w;
    SIZE sz;
    if (!w)
        w = GetTextExtentPoint32A(mdc(), "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz", 52, &sz) ?
            (sz.cx / 26 + 1) / 2 * 2 : 12;
    return w;
}

/* WM_MEASUREITEM for the owner-drawn items, each once until it is changed */
static void measure(struct menu *m, HWND owner)
{
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        if (!(it->type & MFT_OWNERDRAW) || it->measured)
            continue;
        TEXTMETRICA tm;
        MEASUREITEMSTRUCT mi = { ODT_MENU, 0, it->id, 0, GetTextMetricsA(mdc(), &tm) ? (UINT)tm.tmHeight : 13, it->data };
        it->measured = 1;
        SendMessageA(owner, WM_MEASUREITEM, 0, (LPARAM)&mi);
        if (i < m->n) {                 /* the owner may have changed the menu */
            m->it[i].cx = (int)mi.itemWidth + two_avec();
            m->it[i].cy = (int)mi.itemHeight;
        }
    }
}

static int item_h(struct mitem *it)
{
    return (it->type & MFT_OWNERDRAW) ? it->cy : (it->type & MFT_SEPARATOR) ? SEP_H : ITEM_H;
}

/* the rectangles of a popup's items, and its inside size (no frame).
 * MF_MENUBREAK and MF_MENUBARBREAK start a column, 4 pixels further on */
static void popup_layout(struct menu *m, int *cx, int *cy)
{
    int x = 0, bottom = 0;
    for (int i = 0, end; i < m->n; i = end) {
        int tw = 0, aw = 0, w = 0, y = 0, text = 0;
        if (m->it[i].type & (MFT_MENUBREAK | MFT_MENUBARBREAK))
            x += 4;
        for (end = i; end < m->n; end++) {
            struct mitem *it = &m->it[end];
            if (end > i && (it->type & (MFT_MENUBREAK | MFT_MENUBARBREAK)))
                break;
            it->r.top = y;
            y += item_h(it);
            it->r.bottom = y;
            if (it->type & MFT_OWNERDRAW) {
                w = imax(w, it->cx);
                continue;
            }
            text = 1;
            if (!it->text)
                continue;
            int t = tab_at(it->text);
            int n = t < 0 ? (int)strlen(it->text) : t;
            HGDIOBJ of = SelectObject(mdc(), item_font(it));
            tw = imax(tw, text_w(it->text, n));
            if (t >= 0)
                aw = imax(aw, text_w(it->text + t + 1, (int)strlen(it->text + t + 1)));
            SelectObject(mdc(), of);
        }
        if (text)
            w = imax(w, 18 + tw + (aw ? 24 + aw : 0) + 18);
        for (int k = i; k < end; k++) {
            m->it[k].r.left = x;
            m->it[k].r.right = x + w;
            m->it[k].tab = 18 + tw + 24;
        }
        x += w;
        bottom = imax(bottom, y);
    }
    *cx = x;
    *cy = imax(bottom, 4);
}

/* menu bar items: rectangles relative to the bar's top left, wrapping */
/* what a maximized MDI child has in the frame's bar: its icon, the buttons */
static int mdi_item(const struct mitem *it)
{
    return (it->type & MFT_BITMAP) && it->bmp >= HBMMENU_SYSTEM && it->bmp <= HBMMENU_MBAR_MINIMIZE_D;
}

static int mdi_item_w(const struct mitem *it)
{
    return it->bmp == HBMMENU_SYSTEM ? GetSystemMetrics(SM_CXSMICON) + 4 : GetSystemMetrics(SM_CXMENUSIZE);
}

static void draw_mdi_item(HDC dc, const struct mitem *it, const RECT *r, int pressed)
{
    RECT b = *r;
    if (it->bmp == HBMMENU_SYSTEM) {
        struct wnd *w = W((HWND)it->data);
        HICON ic = w ? mdi_icon(w) : NULL;
        int cx = GetSystemMetrics(SM_CXSMICON), cy = GetSystemMetrics(SM_CYSMICON);
        if (ic)
            DrawIconEx(dc, b.left + 2, (b.top + b.bottom - cy) / 2, ic, cx, cy, 0, NULL, DI_NORMAL);
        return;
    }
    int off = it->bmp == HBMMENU_MBAR_MINIMIZE_D || it->bmp == HBMMENU_MBAR_CLOSE_D;
    int kind = it->bmp == HBMMENU_MBAR_RESTORE ? DFCS_CAPTIONRESTORE : it->bmp == HBMMENU_MBAR_MINIMIZE || it->bmp == HBMMENU_MBAR_MINIMIZE_D ? DFCS_CAPTIONMIN : DFCS_CAPTIONCLOSE;
    b.top += 2;
    b.bottom -= 2;
    *(kind == DFCS_CAPTIONMIN ? &b.left : &b.right) += kind == DFCS_CAPTIONMIN ? 2 : -2;    /* minimize and restore touch */
    title_button(dc, &b, kind, !off, pressed && !off);
}

static int temp_h;                      /* DrawMenuBarTemp: how high a row is */
static HFONT temp_font;
static int bar_layout(struct menu *m, int width)
{
    int row = temp_h ? temp_h : BAR_H, x = 0, y = 0, h = row;
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        int w = (it->type & MFT_OWNERDRAW) ? it->cx : mdi_item(it) ? mdi_item_w(it) : it->text ? text_w(it->text, (int)strlen(it->text)) + 16 : 16;
        if (x > 0 && (x + w > width || (it->type & (MFT_MENUBREAK | MFT_MENUBARBREAK)))) {
            x = 0;
            y += h;
            h = row;
        }
        if (it->type & MFT_OWNERDRAW)
            h = imax(h, it->cy);
        rc_set(&it->r, x, y, x + w, y + h);
        x += w;
    }
    /* from the first MF_HELP item on they are at the right end */
    for (int i = 0, by = width - x; i < m->n && by > 0; i++)
        if (m->it[i].type & MFT_RIGHTJUSTIFY) {
            for (; i < m->n; i++)
                if (m->it[i].r.top == y)
                    rc_off(&m->it[i].r, by, 0);
        }
    return y + h;
}

static int has_bar(struct wnd *w)
{
    return !ISCHILD(w) && w->menu && M(w->menu) && w != desktop;
}

int menu_bar_height(struct wnd *w, int width)
{
    if (!has_bar(w))
        return 0;
    if (w->tid == GetCurrentThreadId())
        measure(M(w->menu), w->h);
    return M(w->menu) ? bar_layout(M(w->menu), imax(width, 1)) + 1 : 0;
}

/* the tracking state, shared with the painting code */
struct level { HMENU m; HWND w; int sel; RECT rc; int shown; };
static struct track {
    struct wnd *owner;
    struct level l[8];
    int n, bar, hot;                /* hot: bar item highlighted with no popup open */
    int sys;                        /* the system menu: the item left of the bar's first */
    HMENU sysm;
    UINT flags;
    int mouse;                      /* the mouse selects, not a key */
    POINT at;                       /* where the pointer was last: a menu that opens under it selects nothing */
    int wait_lv, wait_sel;          /* the submenu that opens when the pointer has stayed (wait_sel -1: none) */
    DWORD wait_at;
    int done;
    UINT result;
    int pos;                        /* its item, for WM_MENUCOMMAND */
    HMENU from;
    HWND first;                     /* TrackPopupMenu's window, made before anybody hears of the menu */
    int picked, shown;              /* something was selected; there was a menu to see */
    int idle, over;                 /* the loop runs somebody else's code; finish() is through */
} *tk;
static HWND in_loop;                    /* its bar has the keys: until WM_EXITMENULOOP is through */
static DWORD loop_pid, loop_tid;        /* who runs the loop: *tk is on that thread's stack */
static HWND held;                       /* the owner, for GetGUIThreadInfo */
static int loop_popup, holds;           /* no bar; the capture is the menu's */
int f10_down;                           /* DefWindowProc saw F10 go down: the menu opens as it goes up */

/* A menu's loop has the mouse: SetCapture and ReleaseCapture of its thread
 * do nothing (Windows 98 SE) */
int menu_has_capture(void) { return holds && held && held == GetCapture() && loop_tid == GetCurrentThreadId(); }

/* for GetGUIThreadInfo: the window whose menu thread tid has open */
HWND menu_owner(DWORD tid, DWORD *flags)
{
    if (!held || loop_tid != tid)
        return NULL;
    *flags |= loop_popup ? GUI_INMENUMODE | GUI_POPUPMENUMODE : GUI_INMENUMODE;
    return held;
}

/* a process (tid 0) or a thread ended, perhaps in the middle of a menu:
 * its popups go with its windows, and the others can open menus again */
PROCESS_END void menu_end(DWORD pid, DWORD tid)
{
    if (tid ? loop_tid != tid : loop_pid != pid)
        return;
    tk = NULL;
    in_loop = NULL;
    held = NULL;
    loop_pid = loop_tid = 0;
}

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
        ar.left += it->tab;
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
            DrawTextA(dc, s + t + 1, -1, &b, DT_SINGLELINE | DT_VCENTER);
    }
}

static void draw_owner_item(HWND owner, HMENU h, struct mitem *it, HDC dc, const RECT *r, int sel)
{
    DRAWITEMSTRUCT di = { ODT_MENU, 0, it->id, ODA_DRAWENTIRE,
                          (sel ? ODS_SELECTED : 0) | (it->state & MFS_GRAYED ? ODS_GRAYED : 0) |
                          (it->state & MFS_DISABLED ? ODS_DISABLED : 0) | (it->state & MFS_CHECKED ? ODS_CHECKED : 0) |
                          (it->state & MFS_DEFAULT ? ODS_DEFAULT : 0), (HWND)h, dc, *r, it->data };
    if (W(owner))
        SendMessageA(owner, WM_DRAWITEM, 0, (LPARAM)&di);
}

void menu_bar_draw(struct wnd *w, HDC dc, const RECT *br)
{
    struct menu *m = M(w->menu);
    if (!m)
        return;
    RECT r = *br;
    int all = bar_layout(m, r.right - r.left);
    if (temp_h)
        r.bottom = r.top + all;
    FillRect(dc, &r, sysbrush(COLOR_MENU));
    HFONT of = SelectObject(dc, temp_font ? temp_font : menu_font());
    for (int i = 0; i < m->n; i++) {
        RECT ir = m->it[i].r;
        rc_off(&ir, r.left, r.top);
        int sel = tk && tk->owner == w && tk->bar && tk->l[0].sel == i;
        if (m->it[i].type & MFT_OWNERDRAW) {
            draw_owner_item(w->h, w->menu, &m->it[i], dc, &ir, sel);
            continue;
        }
        if (mdi_item(&m->it[i])) {
            draw_mdi_item(dc, &m->it[i], &ir, sel && !tk->hot);
            continue;
        }
        if (sel)
            draw_edge(dc, &ir, tk->n > 1 ? BDR_SUNKENOUTER : BDR_RAISEDINNER, BF_RECT);
        RECT tr = ir;
        if (sel && tk->n > 1)
            rc_off(&tr, 1, 1);
        draw_item_text(dc, &m->it[i], &tr, 0, 1);
    }
    SelectObject(dc, of);
}

/* A bar of any menu, with any font, in any DC. Each of its rows is as high
 * as the rectangle; that is also what Windows 98 SE returns. */
EXPORT int WINAPI DrawMenuBarTemp(HWND h, HDC dc, LPRECT r, HMENU hm, HFONT font)
{
    struct wnd *w = W(h);
    if (!w || !M(hm) || !dc || !r || r->bottom <= r->top)
        return 0;
    HMENU was = w->menu;
    HGDIOBJ of = font ? SelectObject(mdc(), font) : NULL;
    int bk = GetBkMode(dc);
    COLORREF fg = GetTextColor(dc);
    temp_h = r->bottom - r->top;
    temp_font = font;
    measure(M(hm), h);
    w->menu = hm;
    menu_bar_draw(w, dc, r);
    if ((w = W(h)) != NULL)
        w->menu = was;
    temp_h = 0;
    temp_font = NULL;
    if (of)
        SelectObject(mdc(), of);
    SetBkMode(dc, bk);
    SetTextColor(dc, fg);
    return r->bottom - r->top;
}

static void bar_repaint(struct wnd *w)
{
    if (!has_bar(w) || !visible_chain(w))
        return;
    RECT br;
    bar_rect(w, &br);
    HDC dc = dc_cache_for(w, 0);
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
static void item_bitmap(HDC dc, struct mitem *it, HBITMAP pic, const RECT *r, int sel, struct level *l)
{
    RECT b;
    rc_set(&b, r->left + 1, r->top, r->left + 18, r->bottom);
    if (pic == HBMMENU_CALLBACK) {
        DRAWITEMSTRUCT di = { ODT_MENU, 0, it->id, ODA_DRAWENTIRE, (sel ? ODS_SELECTED : 0) | (it->state & MFS_GRAYED ? ODS_GRAYED : 0),
                              (HWND)l->m, dc, b, it->data };
        if (tk && W(tk->owner->h))
            SendMessageA(tk->owner->h, WM_DRAWITEM, 0, (LPARAM)&di);
        return;
    }
    if (pic >= HBMMENU_POPUP_CLOSE && pic <= HBMMENU_POPUP_MINIMIZE) {
        static const char kind[] = { DFCS_CAPTIONCLOSE, DFCS_CAPTIONRESTORE, DFCS_CAPTIONMAX, DFCS_CAPTIONMIN };
        title_sign(dc, &b, kind[(u32)pic - (u32)HBMMENU_POPUP_CLOSE],
                   sysbrush(it->state & MFS_GRAYED ? COLOR_GRAYTEXT : sel ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT));
        return;
    }
    if ((u32)pic < 12)
        return;                         /* the other HBMMENU_* pictures: none */
    BITMAP bm;
    if (!GetObjectA(pic, sizeof bm, &bm))
        return;
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, pic);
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
    FillRect(dc, &cr, m && m->back ? m->back : sysbrush(COLOR_MENU));
    if (!m)
        return;
    HFONT of = SelectObject(dc, menu_font());
    for (int i = 0; i < m->n; i++) {
        struct mitem *it = &m->it[i];
        RECT r = it->r;
        int sel = i == l->sel;
        if (i && (it->type & MFT_MENUBARBREAK)) {
            RECT s;
            rc_set(&s, r.left - 3, 1, r.left - 1, cr.bottom - 1);
            draw_edge(dc, &s, EDGE_ETCHED, BF_LEFT);
        }
        if (it->type & MFT_OWNERDRAW) {
            if (tk)
                draw_owner_item(tk->owner->h, l->m, it, dc, &r, sel);
            continue;
        }
        if (it->type & MFT_SEPARATOR) {
            RECT s = r;
            s.top = (r.top + r.bottom) / 2 - 1;
            s.bottom = s.top + 2;
            s.left += 1; s.right -= 1;
            draw_edge(dc, &s, EDGE_ETCHED, BF_TOP);
            continue;
        }
        if (sel)
            FillRect(dc, &r, sysbrush(COLOR_HIGHLIGHT));
        COLORREF fg = syscolor(it->state & MFS_GRAYED ? COLOR_GRAYTEXT : sel ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT);
        HBITMAP mark = it->state & MFS_CHECKED ? it->checked : it->unchecked;
        if (mark)
            item_bitmap(dc, it, mark, &r, sel, l);
        else if (it->state & MFS_CHECKED)
            check_glyph(dc, &r, (it->type & MFT_RADIOCHECK) != 0, fg);
        else if (it->bmp && !(it->type & MFT_BITMAP))
            item_bitmap(dc, it, it->bmp, &r, sel, l);
        if (it->sub)
            arrow_glyph(dc, &r, fg);
        SelectObject(dc, item_font(it));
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

/* WinEvents of the menu: the bar and the system menu's button are objects
 * of the owner, an open popup is a window of its own. Windows 98 SE keeps
 * one window for the popups of a bar, which it shows and hides; ours are
 * made new each time and only look like that (kept). While they come the
 * window functions tell nothing: the menu does, in SE's order. */
static LONG bar_object(void) { return !tk->bar ? OBJID_WINDOW : tk->sys ? OBJID_SYSMENU : OBJID_MENU; }
static int silent(void) { return (tk->flags & TPM_NONOTIFY) && !tk->bar; }

static void mark(struct level *l, int on)
{
    struct menu *m = M(l->m);
    if (m && l->sel >= 0 && l->sel < m->n)
        m->it[l->sel].state = (m->it[l->sel].state & ~MFS_HILITE) | (on ? MFS_HILITE : 0);
}

/* close the popups from level lv on, the last one first */
static void close_from(int lv)
{
    while (tk->n > lv) {
        struct level *l = &tk->l[tk->n - 1];
        if (tk->bar && tk->n == 1) {
            mark(l, 0);
            tk->n = 0;
            break;
        }
        if (l->w && W(l->w)) {
            HWND h = l->w;
            int kept = tk->bar && tk->n == 2;
            if (M(l->m) && M(l->m)->n)
                ev(EVENT_SYSTEM_MENUPOPUPEND, h, OBJID_CLIENT, 0);
            if (kept) {                 /* on Windows 98 the first one of a bar is never destroyed */
                if (l->shown)
                    ev(EVENT_OBJECT_HIDE, h, OBJID_WINDOW, 0);
                ev(EVENT_OBJECT_PARENTCHANGE, h, OBJID_WINDOW, 0);
            }
            ev_quiet += kept;
            cbt_quiet += kept;
            DestroyWindow(h);
            cbt_quiet -= kept;
            ev_quiet -= kept;
        }
        /* GetMenuBarInfo still tells of the window here, as in Windows */
        if (!silent() && W(tk->owner->h))
            SendMessageA(tk->owner->h, WM_UNINITMENUPOPUP, (WPARAM)l->m, MAKELPARAM(0, tk->sys ? MF_SYSMENU : 0));
        mark(l, 0);
        l->w = NULL;
        tk->n--;
    }
}

static void item_screen(int lv, int i, RECT *r)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (!m || i < 0 || i >= m->n) {
        rc_set(r, 0, 0, 0, 0);
        return;
    }
    if (tk->bar && lv == 0) {
        bar_layout(m, l->rc.right - l->rc.left);
        *r = m->it[i].r;
        rc_off(r, l->rc.left, l->rc.top);
        return;
    }
    *r = m->it[i].r;
    struct wnd *pw = W(l->w);
    if (pw)
        rc_off(r, pw->cr.left, pw->cr.top);
}

static void tell_owner(int lv)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (!W(tk->owner->h))
        return;
    if (lv == 0 && tk->bar && tk->sys) {
        SendMessageA(tk->owner->h, WM_MENUSELECT, MAKEWPARAM(0, MF_SYSMENU | MF_POPUP | MF_HILITE), (LPARAM)tk->sysm);
        return;
    }
    if (!m)
        return;
    if (l->sel < 0) {
        SendMessageA(tk->owner->h, WM_MENUSELECT, MAKEWPARAM(0, 0xFFFF), 0);
        return;
    }
    struct mitem *it = &m->it[l->sel];
    UINT f = it->type | it->state | (it->sub ? MF_POPUP : 0) | (it->bmp ? MF_BITMAP : 0) | (tk->sys ? MF_SYSMENU : 0) |
             (tk->mouse ? MF_MOUSESELECT : 0);
    SendMessageA(tk->owner->h, WM_MENUSELECT, MAKEWPARAM(it->sub ? (UINT)l->sel : it->id, f), (LPARAM)l->m);
}

static void notify_select(int lv)
{
    tk->picked = 1;
    tell_owner(lv);
    if (ev_hooks && tk) {
        struct level *l = &tk->l[lv];
        int in_bar = tk->bar && lv == 0;
        ev(EVENT_OBJECT_FOCUS, in_bar ? tk->owner->h : l->w, in_bar ? bar_object() : OBJID_CLIENT,
           in_bar && tk->sys ? 1 : l->sel + 1);
    }
}

/* a popup's window, without a place yet */
static HWND popup_window(int kept)
{
    ev_quiet++;
    cbt_quiet += kept;
    HWND h = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "#32768", NULL, WS_POPUP | WS_DLGFRAME | WS_CLIPSIBLINGS,
                             0, 0, 0, 0, NULL, NULL, NULL, NULL);
    cbt_quiet -= kept;
    ev_quiet--;
    if (h && !kept)
        ev(EVENT_OBJECT_CREATE, h, OBJID_WINDOW, 0);
    return h;
}

/* a popup is shown once its first item is selected; with keys waiting it is
 * not shown until its submenu opens or they are all read */
static void popup_show(int lv)
{
    struct level *l = &tk->l[lv];
    if (lv >= tk->n || !l->w || l->shown)
        return;
    HWND h = l->w;
    int alone = !tk->bar && lv == 0;
    l->shown = 1;
    ev_quiet++;
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ev_quiet--;
    ev(EVENT_OBJECT_SHOW, h, OBJID_WINDOW, 0);
    if (alone) {
        ev(EVENT_OBJECT_REORDER, desktop->h, OBJID_CLIENT, 0);
        ev(EVENT_SYSTEM_MENUPOPUPSTART, h, OBJID_CLIENT, 0);
    }
}

/* a popup at x, y, or at the other side of alt_x, alt_y where the screen
 * ends; f places it (TPM_*ALIGN) */
static void open_popup(HMENU hm, int x, int y, int alt_x, int alt_y, UINT f)
{
    if (tk->n >= 8 || !M(hm))
        return;
    struct level *l = &tk->l[tk->n];
    memset(l, 0, sizeof *l);
    l->m = hm;
    l->sel = -1;
    HWND oh = tk->owner->h;
    if (!silent() && W(oh))
        SendMessageA(oh, WM_INITMENUPOPUP, (WPARAM)hm, MAKELPARAM(tk->n && !tk->sys ? (UINT)tk->l[tk->n - 1].sel : 0, tk->sys));
    tk->n++;
    struct menu *m = M(hm);
    if (m && W(oh))
        measure(m, oh);
    m = M(hm);
    int alone = tk->n == 1, kept = tk->bar && tk->n == 2;
    if (!m || (!m->n && !alone)) {      /* nothing to show */
        close_from(tk->n - 1);
        return;
    }
    int cx, cy;
    popup_layout(m, &cx, &cy);
    int ww = cx + 6, wh = cy + 6;
    if (f & TPM_CENTERALIGN) x -= ww / 2;
    else if (f & TPM_RIGHTALIGN) x -= ww;
    if (f & TPM_VCENTERALIGN) y -= wh / 2;
    else if (f & TPM_BOTTOMALIGN) y -= wh;
    if (tk->n == 1) {
        x = imin(x, scr_w - ww);
        y = imin(y, scr_h - wh);
    }
    if (x + ww > scr_w) x = alt_x - ww;
    if (y + wh > scr_h) y = alt_y - wh;
    x = imax(x, 0);
    y = imax(y, 0);
    l->w = alone ? tk->first : popup_window(kept);
    tk->first = NULL;
    if (!W(l->w)) {
        l->w = NULL;
        close_from(tk->n - 1);
        return;
    }
    SetWindowLongA(l->w, GWL_USERDATA, (LONG)l);
    HWND h = l->w;
    ev_quiet++;
    SetWindowPos(h, HWND_TOPMOST, x, y, ww, wh, SWP_NOACTIVATE);
    ev_quiet--;
    static RECT last;                   /* where the kept one was */
    RECT now;
    GetWindowRect(h, &now);
    l->rc = now;
    int moved = now.left != last.left || now.top != last.top,
        sized = now.right - now.left != last.right - last.left || now.bottom - now.top != last.bottom - last.top;
    if (kept) {
        last = now;
        ev(EVENT_OBJECT_PARENTCHANGE, h, OBJID_WINDOW, 0);
        if (!tk->sys)
            ev(EVENT_OBJECT_REORDER, desktop->h, OBJID_CLIENT, 0);
    }
    if (!kept || sized)
        ev(EVENT_OBJECT_LOCATIONCHANGE, h, OBJID_WINDOW, 0);
    if (!alone) {
        if (!kept || moved)
            ev(EVENT_OBJECT_LOCATIONCHANGE, h, OBJID_WINDOW, 0);
        ev(EVENT_SYSTEM_MENUPOPUPSTART, h, OBJID_CLIENT, 0);
    }
    if (!m->n)
        tk->done = 1;                   /* nothing to show: it is not */
}

/* a submenu has its place and maybe an item: now the one before it is seen */
static void sub_shown(int lv)
{
    for (int i = 1; i < lv; i++)
        popup_show(i);
    if (!key_waiting())
        popup_show(lv);
}

/* the submenu of an item, NULL if it has none or the program has destroyed
 * it: the item is then as good as one without */
static struct menu *sub_of(const struct mitem *it) { return it->sub ? M(it->sub) : NULL; }

/* open the submenu of the selected item of level lv */
static void open_sub(int lv, int select_first)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    if (tk->bar && lv == 0 && tk->sys) {
        struct wnd *w = tk->owner;
        int b, cap;
        frame_metrics(w, &b, &cap);
        close_from(1);
        sys_states(w, tk->sysm);
        open_popup(tk->sysm, w->wr.left + b, w->wr.top + b + cap, w->wr.left + b, w->wr.top + b, 0);
        if (select_first && tk->n == 2)
            select_in(1, 0);
        sub_shown(1);
        return;
    }
    if (!m || l->sel < 0 || !sub_of(&m->it[l->sel]) || (m->it[l->sel].state & MFS_GRAYED))
        return;
    close_from(lv + 1);
    RECT r;
    item_screen(lv, l->sel, &r);
    struct wnd *kid = m->it[l->sel].bmp == HBMMENU_SYSTEM ? W((HWND)m->it[l->sel].data) : NULL;
    if (kid)                            /* the system menu of a maximized MDI child */
        sys_states(kid, m->it[l->sel].sub);
    if (tk->bar && lv == 0)
        open_popup(m->it[l->sel].sub, GetSystemMetrics(SM_MENUDROPALIGNMENT) ? r.right : r.left, r.bottom, scr_w, r.top,
                   GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : 0);
    else
        open_popup(m->it[l->sel].sub, l->rc.right - 3, r.top - 3, l->rc.left + 3, r.bottom + 3, 0);
    if (tk->bar && lv == 0)
        bar_repaint(tk->owner);
    if (select_first && tk->n == lv + 2)
        select_in(lv + 1, 0);
    sub_shown(lv + 1);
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
    if (l->sel == i && !(lv == 0 && tk->bar && tk->sys))
        return;
    if (lv == 0) {
        if (tk->bar && tk->sys) {
            ev(EVENT_SYSTEM_MENUEND, tk->owner->h, OBJID_SYSMENU, 0);
            ev(EVENT_SYSTEM_MENUSTART, tk->owner->h, OBJID_MENU, 0);
        }
        tk->sys = 0;
    }
    mark(l, 0);
    l->sel = i;
    mark(l, 1);
    redraw_level(lv);
    notify_select(lv);
}

/* the title bar's icon: the item before the first and after the last */
static void select_sys(void)
{
    mark(&tk->l[0], 0);
    tk->l[0].sel = -1;
    if (tk->l[0].m && !tk->sys) {
        ev(EVENT_SYSTEM_MENUEND, tk->owner->h, OBJID_MENU, 0);
        ev(EVENT_SYSTEM_MENUSTART, tk->owner->h, OBJID_SYSMENU, 0);
    }
    tk->sys = 1;
    redraw_level(0);
    notify_select(0);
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

/* Enter on a gray item ends the menu, a click on one does not */
static void choose(int lv, int i, int key)
{
    struct mitem *it = &M(tk->l[lv].m)->it[i];
    int off = (it->state & OFF) != 0;
    if ((it->type & MFT_SEPARATOR) || sub_of(it) || (off && !key))
        return;
    tk->result = off || it->sub ? 0 : it->id;   /* or its submenu is gone */
    tk->pos = i;
    tk->from = tk->l[lv].m;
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
    if (msg == WM_MOUSEMOVE && x == tk->at.x && y == tk->at.y)
        return;                             /* only the windows moved (pointer_recheck) */
    tk->at.x = x;
    tk->at.y = y;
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
        if (tk->l[0].sel != item || tk->sys || (down && tk->n == 1)) {
            close_from(1);
            select_in(0, item);
            if (!(tk->hot && !down))
                open_sub(0, 0);
            bar_repaint(tk->owner);
        }
        m = M(tk->l[0].m);
        if (up && m && item < m->n)
            choose(lv, item, 0);
        return;
    }
    if (item >= 0 && item != tk->l[lv].sel) {
        close_from(lv + 1);
        select_in(lv, item);
        if (sub_of(&m->it[item])) {
            int ms = down || up ? 0 : menu_delay();
            tk->wait_lv = lv;
            tk->wait_sel = ms ? item : -1;
            tk->wait_at = GetTickCount() + (DWORD)ms;
            if (!ms)
                open_sub(lv, 0);
        }
    } else if (item >= 0 && down && tk->wait_sel == item && tk->wait_lv == lv && tk->n == lv + 1) {
        tk->wait_sel = -1;                  /* a click does not wait */
        open_sub(lv, 0);
    } else if (item >= 0 && tk->n > lv + 1 && !sub_of(&m->it[item]))
        close_from(lv + 1);
    m = M(tk->l[lv].m);
    if (up && item >= 0 && m && item < m->n)
        choose(lv, item, 0);
}

static int mnemonic(struct menu *m, int c)
{
    c = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)c);
    for (int i = 0; m && i < m->n; i++) {
        const char *s = m->it[i].type & MFT_OWNERDRAW ? NULL : m->it[i].text;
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

static void open_sub(int lv, int select_first);

/* a letter in the menu of level lv: an item has it, or the owner says what
 * it is for (WM_MENUCHAR). 0: neither */
static int letter(int lv, int c)
{
    struct level *l = &tk->l[lv];
    struct menu *m = M(l->m);
    int i = mnemonic(m, c), go = 1;
    if (tk->bar && lv == 0 && c == '-' && m && m->n && m->it[0].bmp == HBMMENU_SYSTEM)
        i = 0;                          /* Alt+-: the maximized MDI child's */
    if (i < 0) {
        DWORD a = W(tk->owner->h) ? (DWORD)SendMessageA(tk->owner->h, WM_MENUCHAR,
            MAKEWPARAM(c, (tk->bar && lv == 0 ? 0 : MF_POPUP) | (tk->sys ? MF_SYSMENU : 0)), (LPARAM)(l->m ? l->m : tk->sysm)) : 0;
        if (HIWORD(a) == MNC_CLOSE) {
            tk->done = 1;
            tk->result = 0;
            return 1;
        }
        m = M(l->m);
        if ((HIWORD(a) != MNC_EXECUTE && HIWORD(a) != MNC_SELECT) || !m || LOWORD(a) >= m->n) {
            MessageBeep(0);
            return 0;
        }
        i = LOWORD(a);
        go = HIWORD(a) == MNC_EXECUTE;
    }
    select_in(lv, i);
    m = M(l->m);
    if (!m || i >= m->n || !go)
        return 1;
    if (sub_of(&m->it[i])) {
        tk->hot = 0;
        open_sub(lv, 1);
    } else
        choose(lv, i, 1);
    return 1;
}

static void on_key(UINT msg, int k)
{
    int top = tk->n - 1;
    struct level *l = &tk->l[top];
    struct menu *m = M(l->m);
    int on_bar = tk->bar && top == 0;
    if (!m && !(on_bar && tk->sys)) {   /* destroyed while it is shown */
        tk->done = 1;
        tk->result = 0;
        return;
    }
    if (msg == WM_CHAR || msg == WM_SYSCHAR) {
        if (k < ' ' || (k == ' ' && tk->sys))
            return;                     /* WM_KEYDOWN did it */
        if (k == ' ' && on_bar && tk->sysm)
            select_sys(), open_sub(0, 1);
        else
            letter(top, k);
        return;
    }
    switch (k) {
    case VK_F1:                         /* help on the selected item */
        if (m && l->sel >= 0 && l->sel < m->n)
            help_send(tk->owner->h, HELPINFO_MENUITEM, (int)GetMenuItemID(l->m, l->sel), l->m);
        return;
    case VK_ESCAPE:
        if (on_bar || (!tk->bar && tk->n == 1)) {
            tk->done = 1;
            tk->result = 0;
        } else {
            close_from(top);
            notify_select(top - 1);
            if (tk->bar && tk->n == 1) {
                tk->hot = 1;
                bar_repaint(tk->owner);
            }
        }
        return;
    case VK_MENU: case VK_F10:
        alt_alone = alt_released = f10_down = 0;    /* and letting it go opens nothing */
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
            notify_select(top - 1);
            return;
        }
        if (tk->bar) {
            struct menu *bm = M(tk->l[0].m);
            int at = tk->l[0].sel, d = k == VK_LEFT ? -1 : 1, next = bm ? step(bm, tk->sys ? -1 : at, d) : -1;
            if (tk->n > 1) {
                close_from(1);
                notify_select(0);
                tk->hot = 0;            /* the next item opens too */
            }
            if (next < 0 && !tk->sysm)
                return;
            if (tk->sysm && !tk->sys && (next < 0 || (next - at) * d <= 0))
                select_sys();
            else if (next >= 0)
                select_in(0, next);
            if (!tk->hot)
                open_sub(0, 1);
            bar_repaint(tk->owner);
        }
        return;
    case VK_RETURN: case VK_SPACE:
        if (on_bar && tk->sys) {
            tk->hot = 0;
            open_sub(0, 1);
            return;
        }
        if (l->sel < 0)
            return;
        if (sub_of(&m->it[l->sel])) {
            tk->hot = 0;
            open_sub(top, 1);
        } else
            choose(top, l->sel, 1);
        return;
    }
}

/* the menu goes and the owner hears that the loop is over */
static void finish(void)
{
    struct track *t = tk;
    HWND oh = t->owner->h;
    int bar = t->bar, empty = !bar && t->n == 1 && M(t->l[0].m) && !M(t->l[0].m)->n;
    UINT flags = t->flags;
    t->over = t->done = 1;
    if (t->n > 0 && (t->l[0].sel >= 0 || (bar && t->sys && t->picked)))
        ev(EVENT_OBJECT_FOCUS, bar ? oh : t->l[0].w, bar ? bar_object() : OBJID_CLIENT, 0);
    LONG what = bar_object();
    if (empty)                          /* a popup without items was never there */
        ev(EVENT_SYSTEM_MENUEND, oh, what, 0);
    if (holds)
        ev_capture(oh, NULL);
    /* the window that had it heard that it is gone, so it does not come back */
    holds = 0;
    if (held && capture_w && capture_w->h == oh) {
        capture_w = NULL;
        SendMessageA(oh, WM_CAPTURECHANGED, 0, 0);
    }
    t->shown = !empty;
    close_from(0);
    if (t->first && W(t->first)) {      /* ended before it had a place */
        ev(EVENT_SYSTEM_MENUPOPUPEND, t->first, OBJID_CLIENT, 0);
        DestroyWindow(t->first);
    }
    t->l[0].sel = -1;
    tk = NULL;
    if (W(oh)) {
        if (bar)
            bar_repaint(W(oh));
        if (t->shown && W(oh))
            SendMessageA(oh, WM_MENUSELECT, MAKEWPARAM(0, 0xFFFF), 0);
        if (!empty)
            ev(EVENT_SYSTEM_MENUEND, oh, what, 0);
        if (W(oh) && (bar || !(flags & TPM_NONOTIFY)))
            SendMessageA(oh, WM_EXITMENULOOP, !bar, 0);
    }
    in_loop = NULL;
    held = NULL;
    loop_pid = loop_tid = 0;
}

/* the loop, with a popup at x, y, or with the bar: start is the item, SYS
 * the system menu (hm is NULL for a window without a bar); c is the letter
 * pressed with Alt */
#define SYS (-2)
static UINT track(struct wnd *owner, HMENU hm, int bar, int start, int c, int keyboard, int x, int y, UINT flags)
{
    if (tk)
        return 0;                   /* one menu at a time */
    struct track t;
    memset(&t, 0, sizeof t);
    tk = &t;
    loop_pid = GetCurrentProcessId();
    loop_tid = GetCurrentThreadId();
    t.owner = owner;
    t.bar = bar;
    t.sys = start == SYS && !hm;    /* with a bar: select_sys goes there from it */
    t.wait_sel = -1;
    GetCursorPos(&t.at);
    t.sysm = bar && (owner->style & WS_SYSMENU) ? GetSystemMenu(owner->h, FALSE) : NULL;
    t.flags = flags;
    HWND oh = owner->h;
    for (int i = 0; i < 8; i++)
        t.l[i].sel = -1;
    if (bar)
        in_loop = oh;
    else
        t.first = popup_window(0);
    if (!silent()) {
        t.idle = 1;
        SendMessageA(oh, WM_ENTERMENULOOP, !bar, 0);
        t.idle = 0;
        if (t.over)                     /* EndMenu already */
            return !bar && !(flags & TPM_RETURNCMD) ? (UINT)-1 : 0;
    }
    struct wnd *old_cap = capture_w;    /* the window that has it hears of it */
    ev_capture(old_cap ? old_cap->h : NULL, oh);
    if (W(oh)) {
        held = oh;
        capture_w = owner;
        loop_popup = !bar;
        holds = 1;
    }
    if (old_cap && W(old_cap->h))
        SendMessageA(old_cap->h, WM_CAPTURECHANGED, 0, (LPARAM)oh);
    SendMessageA(oh, WM_SETCURSOR, (WPARAM)oh, MAKELPARAM(HTMENU, 0));
    if (!silent())
        SendMessageA(oh, WM_INITMENU, (WPARAM)(hm ? hm : t.sysm), 0);
    ev(EVENT_SYSTEM_MENUSTART, oh, bar_object(), 0);
    if (!W(oh)) {                       /* a popup opened now could get its handle */
        capture_w = NULL;
        holds = 0;
        held = NULL;
        if (W(t.first))
            DestroyWindow(t.first);
        tk = NULL;
        in_loop = NULL;
        loop_pid = loop_tid = 0;
        return 0;
    }
    if (t.done) {
        finish();
        return !bar && !(flags & TPM_RETURNCMD) ? (UINT)-1 : 0;
    }
    if (bar) {
        t.l[0].m = hm;
        t.l[0].w = oh;
        t.l[0].sel = -1;
        bar_rect(owner, &t.l[0].rc);
        t.n = 1;
        t.hot = keyboard && c != ' ';
        if (start == SYS && c && c != ' ') {     /* no bar: only the program knows this letter */
            if (!letter(0, c))
                t.done = 1;
        } else if (start == SYS) {
            select_sys();
            if (!t.hot)
                open_sub(0, keyboard);
        } else if (c) {
            if (!letter(0, c))
                t.done = 1;
        } else {
            select_in(0, start);
            if (!keyboard)
                open_sub(0, 0);
            t.done |= !M(hm);           /* destroyed: nothing to show */
        }
        bar_repaint(owner);
    } else
        open_popup(hm, x, y, x, y, flags);
    if (!bar && t.n == 1 && !t.done)
        popup_show(0);
    MSG m;
    while (!t.done && W(oh) && t.n > 0) {
        /* nothing to do: the owner hears that the menu waits (a program
         * may end the menu there), as in Windows. The look yields: a
         * program that answers each WM_ENTERIDLE with posted messages
         * does not keep the other threads from running. */
        if (t.wait_sel >= 0) {          /* SPI_SETMENUSHOWDELAY */
            int left = (int)(t.wait_at - GetTickCount());
            if (t.wait_lv != t.n - 1 || t.l[t.wait_lv].sel != t.wait_sel)
                t.wait_sel = -1;
            else if (left <= 0) {
                t.wait_sel = -1;
                open_sub(t.wait_lv, 0);
                continue;
            } else if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE)) {
                MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)left, QS_ALLINPUT);
                if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE))
                    continue;
            }
        }
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE)) {
            for (int i = bar; i < t.n; i++)
                popup_show(i);
            t.idle = 1;                 /* here EndMenu ends it at once */
            SendMessageA(oh, WM_ENTERIDLE, MSGF_MENU, (LPARAM)t.l[t.n - 1].w);
            t.idle = 0;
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
            t.mouse = 1;
            on_mouse(msg, p.x, p.y);
            t.mouse = 0;
            break;
        }
        case WM_NCMOUSEMOVE: case WM_NCLBUTTONDOWN: case WM_NCLBUTTONUP: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONUP:
            t.mouse = 1;
            on_mouse(m.message - WM_NCMOUSEMOVE + WM_MOUSEMOVE, (short)LOWORD(m.lParam), (short)HIWORD(m.lParam));
            t.mouse = 0;
            break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            on_key(m.message, (int)m.wParam);
            if (!t.done)                /* the Enter that ends it is no character for the owner */
                TranslateMessage(&m);
            break;
        case WM_CHAR: case WM_SYSCHAR:
            on_key(m.message, (int)(u8)m.wParam);
            break;
        case WM_KEYUP: case WM_SYSKEYUP: case WM_KEYF1:
            break;
        default:
            t.idle = 1;
            DispatchMessageA(&m);
            t.idle = 0;
        }
    }
    if (!t.over)
        finish();
    process_paints();
    if (t.result && W(oh)) {
        if (t.sys)
            SendMessageA(oh, WM_SYSCOMMAND, t.result, 0);
        else if (M(hm) && (M(hm)->style & MNS_NOTIFYBYPOS) && !(flags & TPM_RETURNCMD))
            post_first(oh, WM_MENUCOMMAND, (WPARAM)t.pos, (LPARAM)t.from);
        else if (!(flags & (TPM_RETURNCMD | TPM_NONOTIFY)))
            post_first(oh, WM_COMMAND, t.result, 0);
    }
    int shown = t.shown;
    /* an empty popup is no answer */
    return shown && !(flags & TPM_RETURNCMD) ? (t.result ? t.result : (UINT)-1) : t.result;
}

EXPORT BOOL WINAPI TrackPopupMenuEx(HMENU h, UINT f, int x, int y, HWND hw, LPTPMPARAMS p)
{
    struct wnd *w = W(hw);
    if (!w || !M(h)) {
        SetLastError(w ? ERROR_INVALID_MENU_HANDLE : ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (tk)
        return FALSE;
    UINT id = track(w, h, 0, -1, 0, 0, x, y, f);
    SetLastError(ERROR_SUCCESS);
    if (f & TPM_RETURNCMD)
        return (BOOL)id;
    return id != 0;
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
        if (tk->idle && loop_tid == GetCurrentThreadId())
            finish();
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
    return w ? w->menu : NULL;          /* a child's: its ID */
}

EXPORT BOOL WINAPI SetMenu(HWND h, HMENU m)
{
    struct wnd *w = W(h);
    if (!w || ISCHILD(w) || (m && !M(m)))
        return FALSE;
    w->menu = m;
    w->parts = 2;
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return TRUE;
}

/* A maximized MDI child in the menu bar (mdi.c): its icon with its system
 * menu in front, its buttons at the right end. They are ordinary items,
 * whose commands the frame gets as WM_COMMAND. */
void menu_mdi_add(HMENU bar, struct wnd *kid)
{
    static const struct { UINT id; HBITMAP pic; } b[] = {       /* each goes in front of those that are there */
        { SC_CLOSE, HBMMENU_MBAR_CLOSE }, { SC_RESTORE, HBMMENU_MBAR_RESTORE }, { SC_MINIMIZE, HBMMENU_MBAR_MINIMIZE },
    };
    struct mitem *it;
    HMENU sys = GetSystemMenu(kid->h, FALSE);
    struct menu *m = M(bar);
    if (!m)
        return;
    for (int i = 0; i < 3; i++) {
        if (!(it = insert_at(m, -1)))
            return;
        it->type = MFT_BITMAP | (i == 2 ? MFT_RIGHTJUSTIFY : 0);
        it->id = b[i].id;
        it->bmp = i == 2 && !(kid->style & WS_MINIMIZEBOX) ? HBMMENU_MBAR_MINIMIZE_D : b[i].pic;
    }
    if (!(it = insert_at(m, 0)))
        return;
    it->type = MFT_BITMAP;
    it->bmp = HBMMENU_SYSTEM;
    it->sub = sys;
    it->id = (UINT)(UINT_PTR)sys;
    it->data = (ULONG_PTR)kid->h;
}

void menu_mdi_remove(HMENU bar)
{
    struct menu *m = M(bar);
    for (int i = m ? m->n - 1 : -1; i >= 0; i--)
        if (i < m->n && mdi_item(&m->it[i]))
            RemoveMenu(bar, (UINT)i, MF_BYPOSITION);
}

/* the popup of bar that is old shows now instead */
void menu_swap_popup(HMENU bar, HMENU old, HMENU now)
{
    struct menu *m = M(bar);
    for (int i = 0; m && old && i < m->n; i++)
        if (m->it[i].sub == old) {
            m->it[i].sub = now;
            m->it[i].id = (UINT)(UINT_PTR)now;
        }
}

EXPORT BOOL WINAPI DrawMenuBar(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return FALSE;
    if (ISCHILD(w))                 /* no menu bar there */
        return TRUE;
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
        RECT br;
        bar_rect(w, &br);
        bar_layout(m, br.right - br.left);
        *r = m->it[i].r;
        rc_off(r, br.left, br.top);
        return TRUE;
    }
    for (int lv = 0; tk && lv < tk->n; lv++)
        if (tk->l[lv].m == hm) {
            item_screen(lv, (int)i, r);
            return TRUE;
        }
    *r = m->it[i].r;            /* not on the screen: where it was in its popup */
    return TRUE;
}

/* idObject: the window's bar (OBJID_MENU), its system menu (OBJID_SYSMENU),
 * or the menu of a popup's window (OBJID_CLIENT); idItem 0 is all of it */
EXPORT BOOL WINAPI GetMenuBarInfo(HWND h, LONG obj, LONG item, PMENUBARINFO bi)
{
    struct wnd *w = W(h);
    if (!w) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (!bi || bi->cbSize != sizeof *bi) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    HMENU hm = NULL;
    int lv = -1, focus = 0;             /* the level that shows it, if one does */
    if (obj == OBJID_MENU) {
        hm = ISCHILD(w) ? NULL : w->menu;
        focus = in_loop == h && !(tk && tk->sys);
        lv = tk && tk->bar && tk->owner == w ? 0 : -1;
    } else if (obj == OBJID_SYSMENU) {
        hm = w->style & WS_SYSMENU ? GetSystemMenu(h, FALSE) : NULL;
        focus = tk && tk->bar && tk->owner == w && tk->sys;
        lv = focus && tk->n > 1 ? 1 : -1;
    } else if (obj == OBJID_CLIENT) {
        for (int i = tk && tk->bar ? 1 : 0; tk && i < tk->n; i++)
            if (tk->l[i].w == h) {
                hm = tk->l[i].m;
                focus = 1;
                lv = i;
            }
    }
    struct menu *m = M(hm);
    if (!hm || item < 0 || item > (m ? m->n : 0))
        return FALSE;
    rc_set(&bi->rcBar, 0, 0, 0, 0);
    if (item)
        GetMenuItemRect(h, hm, (UINT)item - 1, &bi->rcBar);
    else if (m && m->n && obj == OBJID_MENU) {
        bar_rect(w, &bi->rcBar);
        bi->rcBar.bottom--;
    } else if (lv >= 0 && W(tk->l[lv].w))
        bi->rcBar = W(tk->l[lv].w)->cr;
    int hot = item && lv >= 0 && tk->l[lv].sel == item - 1;
    bi->hMenu = hm;
    bi->hwndMenu = hot && tk->n > lv + 1 ? tk->l[lv + 1].w : NULL;
    bi->fBarFocused = focus != 0;
    bi->fFocused = focus && (!item || hot);
    return TRUE;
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
/* the window's own system menu has no Close, or a greyed one: its close
 * box is greyed and does nothing */
int sysmenu_no_close(HWND h)
{
    struct wnd *w = W(h);
    return w && w->sysmenu && (GetMenuState(w->sysmenu, SC_CLOSE, MF_BYCOMMAND) & (MF_GRAYED | MF_DISABLED)) != 0;
}

EXPORT HMENU WINAPI GetSystemMenu(HWND h, BOOL revert)
{
    struct wnd *w = W(h);
    if (!w)
        return NULL;
    if (revert) {
        HMENU old = w->sysmenu;
        w->sysmenu = NULL;
        if (old)
            DestroyMenu(old);
        return NULL;
    }
    if (w->sysmenu)
        return w->sysmenu;
    static const struct { WORD id, text; HBITMAP pic; } sys[] = {
        { SC_RESTORE, UI_RESTORE, HBMMENU_POPUP_RESTORE }, { SC_MOVE, UI_MOVE, NULL }, { SC_SIZE, UI_SIZE, NULL },
        { SC_MINIMIZE, UI_MINIMIZE, HBMMENU_POPUP_MINIMIZE }, { SC_MAXIMIZE, UI_MAXIMIZE, HBMMENU_POPUP_MAXIMIZE },
        { 0, 0, NULL }, { SC_CLOSE, UI_CLOSE, HBMMENU_POPUP_CLOSE },
    };
    HMENU m = CreatePopupMenu();
    if (!m)
        return NULL;
    for (unsigned i = 0; i < sizeof sys / sizeof *sys; i++) {
        AppendMenuA(m, MF_STRING, sys[i].id, sys[i].id ? ui_text(sys[i].text, 0) : NULL);
        M(m)->it[i].bmp = sys[i].pic;
    }
    M(m)->style = MNS_CHECKORBMP;
    if (w->sysmenu)                     /* another thread's look at the same time */
        DestroyMenu(m);
    else
        w->sysmenu = m;
    return w->sysmenu;
}

/* what the window can do now */
static void sys_states(struct wnd *w, HMENU m)
{
    int maxed = (w->style & WS_MAXIMIZE) != 0, iconic = w->iconic;
    EnableMenuItem(m, SC_RESTORE, MF_BYCOMMAND | (maxed || iconic ? MF_ENABLED : OFF));
    EnableMenuItem(m, SC_MOVE, MF_BYCOMMAND | (!maxed && !iconic ? MF_ENABLED : OFF));
    EnableMenuItem(m, SC_SIZE, MF_BYCOMMAND | ((w->style & WS_THICKFRAME) && !maxed && !iconic ? MF_ENABLED : OFF));
    EnableMenuItem(m, SC_MINIMIZE, MF_BYCOMMAND | ((w->style & WS_MINIMIZEBOX) && !iconic ? MF_ENABLED : OFF));
    EnableMenuItem(m, SC_MAXIMIZE, MF_BYCOMMAND | ((w->style & WS_MAXIMIZEBOX) && !maxed ? MF_ENABLED : OFF));
    SetMenuDefaultItem(m, SC_CLOSE, FALSE);
}

/* DefWindowProc: WM_SYSCOMMAND SC_KEYMENU (F10, Alt+letter, Alt+Space)
 * and SC_MOUSEMENU (a click on the bar) */
void menu_sys_command(struct wnd *w, WPARAM wp, LPARAM lp)
{
    if (ISCHILD(w) && (w->style & WS_SYSMENU) && (wp & 0xFFF0) == SC_KEYMENU && ((int)lp == ' ' || (int)lp == '-')) {
        /* a child's own: under its title bar; an MDI child's opens with Alt+-, too */
        HWND h = w->h;
        HMENU m = GetSystemMenu(h, FALSE);
        int b, cap;
        frame_metrics(w, &b, &cap);
        sys_states(w, m);
        TPMPARAMS not = { sizeof not, { w->wr.left, w->wr.top + b, w->wr.right, w->wr.top + b + cap } };
        UINT id = TrackPopupMenuEx(m, TPM_RETURNCMD, w->wr.left + b, w->wr.top + b + cap, h, &not);
        if (id && W(h))
            PostMessageA(h, WM_SYSCOMMAND, id, 0);
        return;
    }
    while (ISCHILD(w))
        w = w->parent;
    if ((wp & 0xFFF0) == SC_MOUSEMENU) {
        if (!has_bar(w))
            return;
        RECT r;
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        for (int i = 0; i < M(w->menu)->n; i++)
            if (GetMenuItemRect(w->h, w->menu, (UINT)i, &r) && PtInRect(&r, p)) {
                track(w, w->menu, 1, i, 0, 0, 0, 0, 0);
                return;
            }
        return;
    }
    int c = (int)lp, own = has_bar(w) && M(w->menu)->n > 0;
    if (!(w->style & WS_SYSMENU) && (c == ' ' || !w->menu))
        return;
    track(w, own || !(w->style & WS_SYSMENU) ? w->menu : NULL, 1, (own && c != ' ') || !(w->style & WS_SYSMENU) ? 0 : SYS, c, 1, 0, 0, 0);
}

/* the window is going away: its bar menu and its system menu go too */
void menu_window_gone(struct wnd *w)
{
    if (has_bar(w))
        DestroyMenu(w->menu);
    if (w->sysmenu)
        DestroyMenu(w->sysmenu);
    w->sysmenu = NULL;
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
