/* REGEDIT.EXE: the window version, on our USER32 and GDI32.
 *
 * As the Registry Editor of Windows 98: the keys as a tree on the left
 * ("My Computer" and the six root keys), the values of the selected key
 * on the right (Name, Data), the key's path in the status bar. The tree is
 * an owner-drawn list box that indents and opens keys itself (USER32 has
 * no tree view control).
 *
 *   Enter / double click  open or close a key; modify a value
 *   Right / Left          open a key or go to its first subkey; close a key
 *                         or go to its parent
 *   Tab                   between the keys and the values
 *   Del, F2, F5           delete, rename, refresh
 *   letters               go to the next key or value whose name starts
 *                         with what was typed (see typeahead)
 * Menus: Registry (import, export, exit), Edit (modify, new key and
 * values, delete, rename), View (refresh), Help. A right click, Shift+F10
 * or the menu key shows the shortcut menu of a key (expand or collapse,
 * new, delete, rename, export, copy the key's name), of a value (modify,
 * delete, rename) or of the empty part of the value list (new).
 *
 * Renaming a key copies it with everything under it and deletes the old
 * one, as there is no rename call in the Win32 registry API. Everything
 * goes through ADVAPI32, so the change is in the running registry at once.
 *
 * The menu, the dialogs and the strings are resources in English and
 * Russian (regedit.rc), picked by the user's language.
 *
 * REGEDIT /T runs a self-test: it drives the window with a timer (new key,
 * values of each type, modify, rename, export, delete, import, the
 * shortcut menus, search by the first letters) and checks
 * each step through the registry API, not through the strings, so it works
 * in either language; it prints REGEDIT: PASS.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "regtext.h"
#include "regwin.h"

#define ID_TREE 1
#define ID_VALS 2
#define ROW_H 18
#define HEAD_H 20
#define STATUS_H 20
#define GAP 4

struct node {                       /* a key in the tree */
    int depth;                      /* 0 My Computer, 1 a root key */
    int kids, open;
    char path[1];                   /* "HKEY_LOCAL_MACHINE\Software"; "" for My Computer */
};

struct val {                        /* a value in the list */
    DWORD type, len;
    int unset;                      /* the default value, not set */
    char *disp;
    char name[1];                   /* "" for the default value */
};

static HINSTANCE inst;
static HWND mainwnd, tree, vals;
static int split = 200, name_w = 150, dragging, vals_focus;
static char status[600];
static int testing, test_step, in_step, test_rc;
static UINT test_pick;               /* the self-test's choice in the next shortcut menu */
static unsigned test_menu;          /* the commands that menu offered, bit id - 100 */
static const char *auto_answer;     /* the self-test's answer to the next dialog */
static BYTE buf[65536];

static const char *const roots[] = {
    "HKEY_CLASSES_ROOT", "HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE",
    "HKEY_USERS", "HKEY_CURRENT_CONFIG", "HKEY_DYN_DATA",
};

/* -------------------------------------------------------------- strings */

/* a string of regedit.rc; the last few stay valid */
static const char *T(UINT id)
{
    static char sbuf[6][300];
    static int next;
    char *b = sbuf[next++ % 6];
    if (LoadStringA(inst, id, b, sizeof sbuf[0]) <= 0)
        snprintf(b, sizeof sbuf[0], "#%u", id);
    return b;
}

/* ------------------------------------------------------------ registry */

static int predefined(HKEY k) { return (ULONG_PTR)k >= 0x80000000u && (ULONG_PTR)k <= 0x80000006u; }

static HKEY open_path(const char *path)
{
    const char *rest;
    HKEY r = rt_root(path, &rest), k;
    if (!r)
        return NULL;
    if (!*rest)
        return r;
    return RegOpenKeyA(r, rest, &k) == ERROR_SUCCESS ? k : NULL;
}

static void close_key(HKEY k)
{
    if (k && !predefined(k))
        RegCloseKey(k);
}

static int has_subkeys(const char *path)
{
    char n[260];
    HKEY k = open_path(path);
    int r = k && RegEnumKeyA(k, 0, n, sizeof n) == ERROR_SUCCESS;
    close_key(k);
    return r;
}

static const char *last_part(const char *path)
{
    const char *s = strrchr(path, '\\');
    return s ? s + 1 : path;
}

static int cmp_names(const void *a, const void *b) { return _stricmp(*(char *const *)a, *(char *const *)b); }

/* the subkeys' names, sorted; *n of them (free each and the array) */
static char **subkeys(const char *path, int *n)
{
    HKEY k = open_path(path);
    char **v = NULL, name[260];
    int cap = 0;
    *n = 0;
    for (DWORD i = 0; k && RegEnumKeyA(k, i, name, sizeof name) == ERROR_SUCCESS; i++) {
        if (*n == cap) {
            cap = cap ? cap * 2 : 16;
            char **nv = realloc(v, cap * sizeof *v);
            if (!nv)
                break;
            v = nv;
        }
        v[(*n)++] = _strdup(name);
    }
    close_key(k);
    if (*n)
        qsort(v, *n, sizeof *v, cmp_names);
    return v;
}

/* copies the values and subkeys of src into dst */
static LONG copy_tree(HKEY src, HKEY dst)
{
    char name[260];
    LONG r = ERROR_SUCCESS;
    for (DWORD i = 0; !r; i++) {
        DWORD nl = sizeof name, dl = sizeof buf, type;
        LONG e = RegEnumValueA(src, i, name, &nl, NULL, &type, buf, &dl);
        if (e)
            break;
        r = RegSetValueExA(dst, name, 0, type, buf, dl);
    }
    for (DWORD i = 0; !r && RegEnumKeyA(src, i, name, sizeof name) == ERROR_SUCCESS; i++) {
        HKEY s, d;
        if ((r = RegOpenKeyA(src, name, &s)))
            break;
        if (!(r = RegCreateKeyA(dst, name, &d))) {
            r = copy_tree(s, d);
            RegCloseKey(d);
        }
        RegCloseKey(s);
    }
    return r;
}

/* ------------------------------------------------------------- messages */

static void out_e9(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void message(const char *text, UINT icon)
{
    if (testing) {
        printf("REGEDIT: %s\n", text);
        return;
    }
    MessageBoxA(mainwnd, text, T(IDS_TITLE), MB_OK | icon);
}

static int confirm(const char *text)
{
    if (testing)
        return 1;
    return MessageBoxA(mainwnd, text, T(IDS_CONFIRM), MB_YESNO | MB_ICONQUESTION) == IDYES;
}

/* ----------------------------------------------------------------- tree */

static int count(HWND lb) { return (int)SendMessageA(lb, LB_GETCOUNT, 0, 0); }
static int cursel(HWND lb) { return (int)SendMessageA(lb, LB_GETCURSEL, 0, 0); }
static struct node *node_at(int i) { return i < 0 ? NULL : (struct node *)SendMessageA(tree, LB_GETITEMDATA, i, 0); }
static struct node *cur_node(void) { return node_at(cursel(tree)); }

static void tree_insert(int at, int depth, const char *path)
{
    struct node *n = malloc(sizeof *n + strlen(path));
    if (!n)
        return;
    n->depth = depth;
    n->open = 0;
    strcpy(n->path, path);
    n->kids = depth == 0 ? 1 : has_subkeys(path);
    const char *label = depth == 0 ? T(IDS_MYCOMPUTER) : last_part(path);
    int i = (int)SendMessageA(tree, LB_INSERTSTRING, at, (LPARAM)label);
    if (i < 0)
        free(n);
    else
        SendMessageA(tree, LB_SETITEMDATA, i, (LPARAM)n);
}

static void tree_delete(int i)
{
    free(node_at(i));
    SendMessageA(tree, LB_DELETESTRING, i, 0);
}

static void tree_clear(void)
{
    for (int i = count(tree) - 1; i >= 0; i--)
        tree_delete(i);
}

static void collapse(int i)
{
    struct node *n = node_at(i);
    if (!n)
        return;
    while (i + 1 < count(tree) && node_at(i + 1)->depth > n->depth)
        tree_delete(i + 1);
    n->open = 0;
}

static void expand(int i)
{
    struct node *n = node_at(i);
    if (!n || n->open)
        return;
    n->open = 1;
    if (n->depth == 0) {
        for (int k = 0; k < (int)(sizeof roots / sizeof roots[0]); k++)
            tree_insert(i + 1 + k, 1, roots[k]);
        return;
    }
    int nk;
    char **v = subkeys(n->path, &nk);
    char p[1024];
    for (int k = 0; k < nk; k++) {
        snprintf(p, sizeof p, "%s\\%s", n->path, v[k]);
        tree_insert(i + 1 + k, n->depth + 1, p);
        free(v[k]);
    }
    free(v);
    n->kids = nk > 0;
    if (!nk)
        n->open = 0;
}

static int parent_of(int i)
{
    struct node *n = node_at(i);
    while (n && --i >= 0)
        if (node_at(i)->depth < n->depth)
            return i;
    return -1;
}

static int find_child(int p, const char *name)
{
    struct node *pn = node_at(p);
    for (int i = p + 1; i < count(tree); i++) {
        struct node *c = node_at(i);
        if (c->depth <= pn->depth)
            break;
        if (c->depth == pn->depth + 1 && !_stricmp(c->depth == 1 ? c->path : last_part(c->path), name))
            return i;
    }
    return -1;
}

static void show_values(void);

static void select_key(int i)
{
    if (i < 0)
        return;
    SendMessageA(tree, LB_SETCURSEL, i, 0);
    show_values();
}

/* opens the tree down to path ("" My Computer); the index of the deepest
 * key found on the way */
static int select_path(const char *path)
{
    int i = 0;
    char part[260];
    for (const char *s = path; *s;) {
        const char *e = strchr(s, '\\');
        size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l >= sizeof part)
            break;
        memcpy(part, s, l);
        part[l] = 0;
        expand(i);
        int c = find_child(i, part);
        if (c < 0)
            break;
        i = c;
        s += l;
        while (*s == '\\')
            s++;
    }
    select_key(i);
    return i;
}

/* rebuilds the tree, keeping open keys and the selection where they still exist */
static void refresh(void)
{
    int n = count(tree), nopen = 0;
    char **open = n ? malloc(n * sizeof *open) : NULL, *sel = NULL;
    struct node *c = cur_node();
    if (c)
        sel = _strdup(c->path);
    for (int i = 0; open && i < n; i++)
        if (node_at(i)->open && node_at(i)->depth)
            open[nopen++] = _strdup(node_at(i)->path);
    int top = (int)SendMessageA(tree, LB_GETTOPINDEX, 0, 0);
    SendMessageA(tree, WM_SETREDRAW, FALSE, 0);
    tree_clear();
    tree_insert(0, 0, "");
    expand(0);
    for (int k = 0; k < nopen; k++) {
        int i = select_path(open[k]);
        if (!_stricmp(node_at(i)->path, open[k]))
            expand(i);
        free(open[k]);
    }
    free(open);
    select_path(sel ? sel : "");
    free(sel);
    SendMessageA(tree, LB_SETTOPINDEX, top, 0);
    SendMessageA(tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tree, NULL, TRUE);
}

/* the key's subkeys changed: reread them, keep it open */
static void reread(int i)
{
    collapse(i);
    node_at(i)->kids = has_subkeys(node_at(i)->path) || node_at(i)->depth == 0;
    expand(i);
}

/* --------------------------------------------------------------- values */

static int vcount(void) { return count(vals); }
static struct val *val_at(int i) { return i < 0 ? NULL : (struct val *)SendMessageA(vals, LB_GETITEMDATA, i, 0); }

static void format_data(DWORD type, const BYTE *d, DWORD len, char *out, size_t cap)
{
    size_t o = 0;
    if (type == REG_SZ || type == REG_EXPAND_SZ) {
        snprintf(out, cap, "\"%.*s\"", (int)(len && !d[len - 1] ? len - 1 : len), (const char *)d);
    } else if (type == REG_DWORD && len == 4) {
        DWORD v = *(const DWORD *)d;
        snprintf(out, cap, "0x%08lx (%lu)", (unsigned long)v, (unsigned long)v);
    } else if (!len) {
        snprintf(out, cap, "%s", T(IDS_ZEROBIN));
    } else {
        for (DWORD i = 0; i < len && o + 8 < cap; i++)
            o += (size_t)snprintf(out + o, cap - o, i ? " %02x" : "%02x", d[i]);
        out[o] = 0;
    }
}

static void vals_clear(void)
{
    for (int i = vcount() - 1; i >= 0; i--) {
        struct val *v = val_at(i);
        if (v)
            free(v->disp);
        free(v);
        SendMessageA(vals, LB_DELETESTRING, i, 0);
    }
}

static void vals_add(const char *name, DWORD type, const BYTE *d, DWORD len, int unset)
{
    struct val *v = malloc(sizeof *v + strlen(name));
    char disp[400];
    if (!v)
        return;
    v->type = type;
    v->len = len;
    v->unset = unset;
    strcpy(v->name, name);
    if (unset)
        snprintf(disp, sizeof disp, "%s", T(IDS_NOTSET));
    else
        format_data(type, d, len, disp, sizeof disp);
    v->disp = _strdup(disp);
    int i = (int)SendMessageA(vals, LB_ADDSTRING, 0, (LPARAM)(*name ? name : T(IDS_DEFAULT)));
    SendMessageA(vals, LB_SETITEMDATA, i, (LPARAM)v);
}

struct vrec { char *name; DWORD type, len; BYTE *data; };
static int cmp_vrec(const void *a, const void *b) { return _stricmp(((const struct vrec *)a)->name, ((const struct vrec *)b)->name); }

static void set_status(void)
{
    struct node *n = cur_node();
    snprintf(status, sizeof status, "%s%s%s", T(IDS_MYCOMPUTER), n && *n->path ? "\\" : "", n ? n->path : "");
    RECT r;
    GetClientRect(mainwnd, &r);
    r.top = r.bottom - STATUS_H;
    InvalidateRect(mainwnd, &r, TRUE);
}

/* fills the value list from the selected key; keeps the selection on name */
static void show_values_sel(const char *keep)
{
    struct node *n = cur_node();
    SendMessageA(vals, WM_SETREDRAW, FALSE, 0);
    vals_clear();
    set_status();
    if (n && n->depth) {
        HKEY k = open_path(n->path);
        struct vrec *rec = NULL;
        int nr = 0, cap = 0, have_default = 0;
        char name[260];
        for (DWORD i = 0; k; i++) {
            DWORD nl = sizeof name, dl = sizeof buf, type;
            if (RegEnumValueA(k, i, name, &nl, NULL, &type, buf, &dl) != ERROR_SUCCESS)
                break;
            if (nr == cap) {
                cap = cap ? cap * 2 : 16;
                struct vrec *nv = realloc(rec, cap * sizeof *rec);
                if (!nv)
                    break;
                rec = nv;
            }
            rec[nr].name = _strdup(name);
            rec[nr].type = type;
            rec[nr].len = dl;
            rec[nr].data = malloc(dl ? dl : 1);
            if (rec[nr].data)
                memcpy(rec[nr].data, buf, dl);
            if (!*name)
                have_default = 1;
            nr++;
        }
        close_key(k);
        if (nr)
            qsort(rec, nr, sizeof *rec, cmp_vrec);
        if (!have_default)
            vals_add("", REG_SZ, (const BYTE *)"", 0, 1);
        for (int i = 0; i < nr; i++) {
            vals_add(rec[i].name, rec[i].type, rec[i].data, rec[i].len, 0);
            free(rec[i].name);
            free(rec[i].data);
        }
        free(rec);
    }
    int sel = -1;
    for (int i = 0; keep && i < vcount(); i++)
        if (!_stricmp(val_at(i)->name, keep))
            sel = i;
    SendMessageA(vals, LB_SETCURSEL, sel, 0);
    SendMessageA(vals, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(vals, NULL, TRUE);
}

static void show_values(void) { show_values_sel(NULL); }

static struct val *cur_val(void) { return vals_focus ? val_at(cursel(vals)) : NULL; }

/* -------------------------------------------------------------- dialogs */

struct dlg {
    const char *title, *label;
    char name[260];
    char data[2048];
    int dword_hex;
};

static void dword_convert(HWND d, int to_hex)
{
    char t[32];
    GetDlgItemTextA(d, IDC_DATA, t, sizeof t);
    char *e;
    unsigned long v = strtoul(t, &e, to_hex ? 10 : 16);
    if (*t && !*e) {
        snprintf(t, sizeof t, to_hex ? "%lx" : "%lu", v);
        SetDlgItemTextA(d, IDC_DATA, t);
    }
}

static INT_PTR CALLBACK dlg_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct dlg *g = (struct dlg *)GetWindowLongA(d, DWL_USER);
    switch (m) {
    case WM_INITDIALOG:
        g = (struct dlg *)lp;
        SetWindowLongA(d, DWL_USER, (LONG)lp);
        if (g->title)
            SetWindowTextA(d, g->title);
        if (g->label)
            SetDlgItemTextA(d, IDC_DATALABEL, g->label);
        SetDlgItemTextA(d, IDC_NAME, *g->name ? g->name : T(IDS_DEFAULT));
        SetDlgItemTextA(d, IDC_DATA, g->data);
        if (GetDlgItem(d, IDC_HEX))
            CheckRadioButton(d, IDC_HEX, IDC_DEC, g->dword_hex ? IDC_HEX : IDC_DEC);
        SetFocus(GetDlgItem(d, IDC_DATA));
        SendDlgItemMessageA(d, IDC_DATA, EM_SETSEL, 0, -1);
        if (auto_answer) {
            SetDlgItemTextA(d, IDC_DATA, auto_answer);
            auto_answer = NULL;
            PostMessageA(d, WM_COMMAND, IDOK, 0);
        }
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_HEX:
        case IDC_DEC:
            if (HIWORD(wp) == BN_CLICKED && g && g->dword_hex != (LOWORD(wp) == IDC_HEX)) {
                g->dword_hex = LOWORD(wp) == IDC_HEX;
                dword_convert(d, g->dword_hex);
            }
            return TRUE;
        case IDOK:
            GetDlgItemTextA(d, IDC_DATA, g->data, sizeof g->data);
            EndDialog(d, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    (void)lp;
    return FALSE;
}

static int run_dialog(int id, struct dlg *g)
{
    return DialogBoxParamA(inst, MAKEINTRESOURCEA(id), mainwnd, dlg_proc, (LPARAM)g) == IDOK;
}

/* one line of text from the user into out; 0 when cancelled */
static int ask(const char *title, const char *label, const char *init, char *out, size_t cap)
{
    struct dlg g;
    memset(&g, 0, sizeof g);
    g.title = title;
    g.label = label;
    snprintf(g.data, sizeof g.data, "%s", init);
    if (!run_dialog(IDD_ASK, &g) || !*g.data)
        return 0;
    snprintf(out, cap, "%s", g.data);
    return 1;
}

/* "01 02 ff" or "01,02,ff" to bytes; -1 if it is not that */
static int parse_hex(const char *s, BYTE *out, int cap)
{
    int n = 0;
    while (*s) {
        while (*s == ' ' || *s == ',')
            s++;
        if (!*s)
            break;
        char *e;
        unsigned long v = strtoul(s, &e, 16);
        if (e == s || v > 0xFF || n >= cap || (*e && *e != ' ' && *e != ','))
            return -1;
        out[n++] = (BYTE)v;
        s = e;
    }
    return n;
}

/* ------------------------------------------------------------- commands */

static void modify(void)
{
    struct node *n = cur_node();
    struct val *v = val_at(cursel(vals));
    if (!n || !v || !n->depth)
        return;
    struct dlg g;
    memset(&g, 0, sizeof g);
    strcpy(g.name, v->name);
    HKEY k = open_path(n->path);
    if (!k)
        return;
    DWORD type = v->type, len = sizeof buf;
    if (v->unset || RegQueryValueExA(k, v->name, NULL, &type, buf, &len) != ERROR_SUCCESS) {
        type = REG_SZ;
        len = 0;
    }
    LONG r = ERROR_SUCCESS;
    if (type == REG_DWORD && len == 4) {
        g.dword_hex = 1;
        snprintf(g.data, sizeof g.data, "%lx", (unsigned long)*(DWORD *)buf);
        if (run_dialog(IDD_DWORD, &g)) {
            char *e;
            DWORD x = (DWORD)strtoul(g.data, &e, g.dword_hex ? 16 : 10);
            if (*e || !*g.data)
                message(T(IDS_NOT_NUMBER), MB_ICONEXCLAMATION);
            else
                r = RegSetValueExA(k, v->name, 0, REG_DWORD, (BYTE *)&x, 4);
        }
    } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
        g.title = T(IDS_EDIT_STRING);
        snprintf(g.data, sizeof g.data, "%.*s", (int)(len && !buf[len - 1] ? len - 1 : len), (char *)buf);
        if (run_dialog(IDD_EDIT, &g))
            r = RegSetValueExA(k, v->name, 0, type, (BYTE *)g.data, (DWORD)strlen(g.data) + 1);
    } else {
        g.title = T(IDS_EDIT_BINARY);
        g.label = T(IDS_BINARY_LABEL);
        format_data(REG_BINARY, buf, len < 600 ? len : 600, g.data, sizeof g.data);
        if (!len)
            g.data[0] = 0;
        if (run_dialog(IDD_EDIT, &g)) {
            int nb = parse_hex(g.data, buf, sizeof buf);
            if (nb < 0)
                message(T(IDS_NOT_HEX), MB_ICONEXCLAMATION);
            else
                r = RegSetValueExA(k, v->name, 0, type, buf, (DWORD)nb);
        }
    }
    close_key(k);
    if (r)
        message(T(IDS_CANNOT_EDIT), MB_ICONSTOP);
    show_values_sel(g.name);
}

static void rename_value(void)
{
    struct node *n = cur_node();
    struct val *v = cur_val();
    char to[260], from[260];
    if (!n || !v || !*v->name)
        return;
    strcpy(from, v->name);
    if (!ask(T(IDS_RENAME_VALUE), T(IDS_NEW_NAME), from, to, sizeof to) || !strcmp(to, from))
        return;
    HKEY k = open_path(n->path);
    DWORD type, len = sizeof buf;
    LONG r = !k ? ERROR_BADKEY : RegQueryValueExA(k, to, NULL, NULL, NULL, NULL) == ERROR_SUCCESS && _stricmp(to, from)
             ? ERROR_ALREADY_EXISTS : RegQueryValueExA(k, from, NULL, &type, buf, &len);
    if (!r && !(r = RegDeleteValueA(k, from)))
        r = RegSetValueExA(k, to, 0, type, buf, len);
    close_key(k);
    if (r == ERROR_ALREADY_EXISTS)
        message(T(IDS_VALUE_EXISTS), MB_ICONSTOP);
    else if (r)
        message(T(IDS_CANNOT_RENAME_VALUE), MB_ICONSTOP);
    show_values_sel(r ? from : to);
}

static void rename_key(void)
{
    int i = cursel(tree), p = parent_of(i);
    struct node *n = node_at(i);
    char to[260], path[1024];
    if (!n || n->depth < 2 || p < 0)
        return;
    const char *from = last_part(n->path);
    if (!ask(T(IDS_RENAME_KEY), T(IDS_NEW_NAME), from, to, sizeof to) || !strcmp(to, from))
        return;
    if (strchr(to, '\\')) {
        message(T(IDS_KEY_BACKSLASH), MB_ICONSTOP);
        return;
    }
    HKEY parent = open_path(node_at(p)->path), src = NULL, dst = NULL, t;
    LONG r = !parent ? ERROR_BADKEY : 0;
    if (!r && _stricmp(to, from) && RegOpenKeyA(parent, to, &t) == ERROR_SUCCESS) {
        RegCloseKey(t);
        r = ERROR_ALREADY_EXISTS;
    }
    if (!r && !(r = RegOpenKeyA(parent, from, &src))) {
        if (!_stricmp(to, from)) {      /* only the case changes: through a temporary name */
            char tmp[300];
            snprintf(tmp, sizeof tmp, "%s.$rename$", from);
            if (!(r = RegCreateKeyA(parent, tmp, &dst))) {
                r = copy_tree(src, dst);
                RegCloseKey(dst);
            }
            RegCloseKey(src);
            src = NULL;
            if (!r && !(r = RegDeleteKeyA(parent, from)) && !(r = RegOpenKeyA(parent, tmp, &src))) {
                if (!(r = RegCreateKeyA(parent, to, &dst))) {
                    r = copy_tree(src, dst);
                    RegCloseKey(dst);
                }
                RegCloseKey(src);
                src = NULL;
                if (!r)
                    r = RegDeleteKeyA(parent, tmp);
            }
        } else if (!(r = RegCreateKeyA(parent, to, &dst))) {
            r = copy_tree(src, dst);
            RegCloseKey(dst);
            RegCloseKey(src);
            src = NULL;
            r = r ? r : RegDeleteKeyA(parent, from);
        }
        if (src)
            RegCloseKey(src);
    }
    close_key(parent);
    if (r == ERROR_ALREADY_EXISTS)
        message(T(IDS_KEY_EXISTS), MB_ICONSTOP);
    else if (r)
        message(T(IDS_CANNOT_RENAME_KEY), MB_ICONSTOP);
    snprintf(path, sizeof path, "%s\\%s", node_at(p)->path, r ? from : to);
    reread(p);
    select_path(path);
}

static void delete_item(void)
{
    if (vals_focus) {
        struct node *n = cur_node();
        struct val *v = cur_val();
        if (!n || !v || v->unset)
            return;
        if (!confirm(T(IDS_DELETE_VALUE)))
            return;
        HKEY k = open_path(n->path);
        LONG r = k ? RegDeleteValueA(k, v->name) : ERROR_BADKEY;
        close_key(k);
        if (r)
            message(T(IDS_CANNOT_DELETE_VALUE), MB_ICONSTOP);
        show_values();
        return;
    }
    int i = cursel(tree), p = parent_of(i);
    struct node *n = node_at(i);
    if (!n || n->depth < 2 || p < 0)
        return;
    if (!confirm(T(IDS_DELETE_KEY)))
        return;
    HKEY parent = open_path(node_at(p)->path);
    LONG r = parent ? RegDeleteKeyA(parent, last_part(n->path)) : ERROR_BADKEY;
    close_key(parent);
    if (r)
        message(T(IDS_CANNOT_DELETE_KEY), MB_ICONSTOP);
    reread(p);
    select_key(r ? find_child(p, last_part(n->path)) : p);
}

static void new_key(void)
{
    int i = cursel(tree);
    struct node *n = node_at(i);
    char name[100], path[1024];
    if (!n || !n->depth)
        return;
    HKEY k = open_path(n->path), c;
    if (!k)
        return;
    const char *fmt = T(IDS_NEW_KEY);
    for (int j = 1;; j++) {
        snprintf(name, sizeof name, fmt, j);
        if (RegOpenKeyA(k, name, &c) != ERROR_SUCCESS)
            break;
        RegCloseKey(c);
    }
    LONG r = RegCreateKeyA(k, name, &c);
    if (!r)
        RegCloseKey(c);
    close_key(k);
    if (r) {
        message(T(IDS_CANNOT_CREATE_KEY), MB_ICONSTOP);
        return;
    }
    snprintf(path, sizeof path, "%s\\%s", n->path, name);
    reread(i);
    select_path(path);
    vals_focus = 0;
    rename_key();
}

static void new_value(DWORD type)
{
    struct node *n = cur_node();
    char name[100];
    if (!n || !n->depth)
        return;
    HKEY k = open_path(n->path);
    if (!k)
        return;
    const char *fmt = T(IDS_NEW_VALUE);
    for (int j = 1;; j++) {
        snprintf(name, sizeof name, fmt, j);
        if (RegQueryValueExA(k, name, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
    }
    DWORD zero = 0;
    LONG r = type == REG_DWORD ? RegSetValueExA(k, name, 0, REG_DWORD, (BYTE *)&zero, 4)
           : type == REG_SZ ? RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)"", 1)
           : RegSetValueExA(k, name, 0, REG_BINARY, (const BYTE *)"", 0);
    close_key(k);
    if (r) {
        message(T(IDS_CANNOT_CREATE_VALUE), MB_ICONSTOP);
        return;
    }
    show_values_sel(name);
    vals_focus = 1;
    rename_value();
}

static void out_file(void *ctx, const char *s, unsigned n) { fwrite(s, 1, n, (FILE *)ctx); }

static void export_file(void)
{
    struct node *n = cur_node();
    char file[MAX_PATH], msg[400];
    if (!ask(T(IDS_EXPORT), T(n && n->depth ? IDS_EXPORT_BRANCH : IDS_EXPORT_ALL), "", file, sizeof file))
        return;
    if (!strchr(file, '.'))
        strcat(file, ".REG");
    FILE *f = fopen(file, "wb");
    if (!f) {
        snprintf(msg, sizeof msg, T(IDS_CANNOT_CREATE_FILE), file);
        message(msg, MB_ICONSTOP);
        return;
    }
    struct rt_out o = { out_file, f };
    LONG r = ERROR_SUCCESS;
    if (n && n->depth)
        r = rt_export(n->path, &o, 1);
    else
        for (int k = 0; k < (int)(sizeof roots / sizeof roots[0]) && !r; k++)
            if (!strcmp(roots[k], "HKEY_LOCAL_MACHINE") || !strcmp(roots[k], "HKEY_USERS"))
                r = rt_export(roots[k], &o, !strcmp(roots[k], "HKEY_LOCAL_MACHINE"));
    if (fclose(f) || r) {
        snprintf(msg, sizeof msg, T(IDS_CANNOT_EXPORT), file, (long)r);
        message(msg, MB_ICONSTOP);
    }
}

static void import_file(void)
{
    char file[MAX_PATH], msg[400];
    if (!ask(T(IDS_IMPORT), T(IDS_IMPORT_LABEL), "", file, sizeof file))
        return;
    FILE *f = fopen(file, "rb");
    if (!f) {
        snprintf(msg, sizeof msg, T(IDS_CANNOT_OPEN), file);
        message(msg, MB_ICONSTOP);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = sz >= 0 ? malloc((size_t)sz + 1) : NULL;
    int ok = t && fread(t, 1, (size_t)sz, f) == (size_t)sz;
    fclose(f);
    unsigned line = 0;
    int e = ok ? rt_import(t, (unsigned)sz, &line) : 1;
    free(t);
    if (e)
        snprintf(msg, sizeof msg, T(IDS_IMPORT_ERRORS), file, e, line);
    else
        snprintf(msg, sizeof msg, T(IDS_IMPORTED), file);
    refresh();
    message(msg, e ? MB_ICONSTOP : MB_ICONINFORMATION);
}

/* Edit > Copy Key Name: the selected key's full name as text */
static void copy_name(void)
{
    struct node *n = cur_node();
    if (!n || !n->depth || !OpenClipboard(mainwnd))
        return;
    EmptyClipboard();
    size_t l = strlen(n->path) + 1;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, l);
    char *p = g ? GlobalLock(g) : NULL;
    if (p) {
        memcpy(p, n->path, l);
        GlobalUnlock(g);
        if (!SetClipboardData(CF_TEXT, g))
            GlobalFree(g);
    } else if (g)
        GlobalFree(g);
    CloseClipboard();
}


static void toggle(int i)
{
    struct node *n = node_at(i);
    if (!n)
        return;
    if (n->open)
        collapse(i);
    else
        expand(i);
    select_key(i);
}

static void command(int id)
{
    switch (id) {
    case IDM_IMPORT: import_file(); break;
    case IDM_EXPORT: export_file(); break;
    case IDM_EXIT: DestroyWindow(mainwnd); break;
    case IDM_MODIFY:
        if (vals_focus)
            modify();
        else
            toggle(cursel(tree));
        break;
    case IDM_NEWKEY: new_key(); break;
    case IDM_NEWSTR: new_value(REG_SZ); break;
    case IDM_NEWBIN: new_value(REG_BINARY); break;
    case IDM_NEWDWORD: new_value(REG_DWORD); break;
    case IDM_DELETE: delete_item(); break;
    case IDM_RENAME:
        if (vals_focus)
            rename_value();
        else
            rename_key();
        break;
    case IDM_EXPAND: toggle(cursel(tree)); break;
    case IDM_COPYNAME: copy_name(); break;
    case IDM_REFRESH: refresh(); break;
    case IDM_ABOUT:
        message(T(IDS_ABOUT), MB_ICONINFORMATION);
        break;
    }
}

/* ------------------------------------------------------- shortcut menus */

/* The shortcut menu of the list box lb, for a right click at the screen
 * point lp, or for the keyboard (Shift+F10, the menu key: lp is -1). A
 * click on a key or a value selects it first, as in Windows 98; a click
 * in the value list below the last value clears the selection and offers
 * only New. Commands that would do nothing there are grayed. */
static void context_menu(HWND lb, LPARAM lp)
{
    if (lb != tree && lb != vals)
        return;
    POINT pt;
    int i;
    if (lp == (LPARAM)-1) {             /* the keyboard: at the selected item */
        RECT r = { 0, 0, 0, 0 };
        i = cursel(lb);
        if (i >= 0)
            SendMessageA(lb, LB_GETITEMRECT, i, (LPARAM)&r);
        pt.x = r.left + 24;
        pt.y = i >= 0 ? r.bottom : 0;
        ClientToScreen(lb, &pt);
    } else {
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        POINT c = pt;
        ScreenToClient(lb, &c);
        LRESULT hit = SendMessageA(lb, LB_ITEMFROMPOINT, 0, MAKELPARAM(c.x, c.y));
        i = HIWORD(hit) ? -1 : (int)LOWORD(hit);
        if (lb == tree && i < 0)
            return;                     /* below the keys: no menu */
    }
    SetFocus(lb);
    vals_focus = lb == vals;
    if (lb == tree) {
        if (i != cursel(tree))
            select_key(i);
    } else if (lp != (LPARAM)-1)
        SendMessageA(vals, LB_SETCURSEL, i, 0);
    struct node *n = cur_node();
    struct val *v = lb == vals ? val_at(cursel(vals)) : NULL;
    HMENU all = LoadMenuA(inst, MAKEINTRESOURCEA(IDR_POPUP));
    if (!all || !n)
        return;
    int which = lb == tree ? 0 : v ? 1 : 2;
    HMENU m = GetSubMenu(all, which);
    UINT off = MF_BYCOMMAND | MF_GRAYED;
    if (which == 0) {
        if (n->open)
            ModifyMenuA(m, IDM_EXPAND, MF_BYCOMMAND | MF_STRING, IDM_EXPAND, T(IDS_COLLAPSE));
        if (!n->kids && !n->open)
            EnableMenuItem(m, IDM_EXPAND, off);
        SetMenuDefaultItem(m, IDM_EXPAND, FALSE);
        if (!n->depth) {                /* My Computer */
            for (UINT c = IDM_NEWKEY; c <= IDM_NEWDWORD; c++)
                EnableMenuItem(m, c, off);
            EnableMenuItem(m, IDM_COPYNAME, off);
        }
        if (n->depth < 2) {             /* My Computer and the root keys */
            EnableMenuItem(m, IDM_DELETE, off);
            EnableMenuItem(m, IDM_RENAME, off);
        }
    } else if (which == 1) {
        SetMenuDefaultItem(m, IDM_MODIFY, FALSE);
        if (v->unset)
            EnableMenuItem(m, IDM_DELETE, off);
        if (!*v->name)
            EnableMenuItem(m, IDM_RENAME, off);
    } else if (!n->depth)
        for (UINT c = IDM_NEWKEY; c <= IDM_NEWDWORD; c++)
            EnableMenuItem(m, c, off);
    UINT id;
    if (testing) {                      /* the self-test: what is offered, then its pick */
        test_menu = 0;
        for (UINT c = 101; c < 132; c++) {
            UINT st = GetMenuState(m, c, MF_BYCOMMAND);
            if (st != (UINT)-1 && !(st & MF_GRAYED))
                test_menu |= 1u << (c - 100);
        }
        id = test_pick && (test_menu & (1u << (test_pick - 100))) ? test_pick : 0;
        test_pick = 0;
    } else
        id = (UINT)TrackPopupMenu(m, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0,
                                  mainwnd, NULL);
    DestroyMenu(all);
    if (id)
        command((int)id);
}

/* ----------------------------------------------------------- type-ahead */

/* Typing in the key tree or the value list goes to the next item whose
 * name starts with the letters typed, as the tree and list views of
 * Windows 98 do:
 *   - letters typed less than a second apart make one prefix ("so" goes
 *     to Software, past System), searched from the selected item itself,
 *     so the selection stays while it still matches;
 *   - a new prefix (after a pause, or in the other half) starts from the
 *     item after the selected one, so typing one letter again and again
 *     steps through the names starting with it; so does one letter
 *     typed several times quickly ("sss");
 *   - the search wraps around at the end and only sees what the list
 *     shows (the keys of closed keys are not searched);
 *   - case does not matter, in the user's code page (CharUpperBuff);
 *   - when nothing matches, the selection stays.
 * time is the message time of the key. 1 if c was used. */
static int typeahead(HWND h, unsigned char c, DWORD time)
{
    static char typed[64];
    static int len;
    static DWORD last;
    static HWND where;
    if (c < 32 || (h != tree && h != vals))
        return 0;
    if (h != where || time - last > 1000)
        len = 0;
    where = h;
    last = time;
    if (len < (int)sizeof typed - 1)
        typed[len++] = (char)c;
    typed[len] = 0;
    int same = 1;
    for (int k = 1; k < len; k++)
        same &= typed[k] == typed[0];
    int plen = same ? 1 : len, n = count(h), cur = cursel(h);
    if (!n)
        return 1;
    char want[64], name[300];
    memcpy(want, typed, plen);
    CharUpperBuffA(want, plen);
    int start = same ? cur + 1 : cur < 0 ? 0 : cur;
    for (int k = 0; k < n; k++) {
        int i = ((start < 0 ? 0 : start) + k) % n;
        if (SendMessageA(h, LB_GETTEXTLEN, i, 0) >= (LRESULT)sizeof name)
            continue;
        SendMessageA(h, LB_GETTEXT, i, (LPARAM)name);
        if ((int)strlen(name) < plen)
            continue;
        CharUpperBuffA(name, plen);
        if (memcmp(name, want, plen))
            continue;
        if (i != cur) {
            if (h == tree)
                select_key(i);
            else
                SendMessageA(vals, LB_SETCURSEL, i, 0);
        }
        return 1;
    }
    return 1;
}

/* keys the list boxes do not handle; 1 if used */
static int key(HWND h, WPARAM vk)
{
    if (h != tree && h != vals)
        return 0;
    int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    switch (vk) {
    case VK_TAB:
        SetFocus(h == tree ? vals : tree);
        return 1;
    case VK_F5: command(IDM_REFRESH); return 1;
    case VK_F2: command(IDM_RENAME); return 1;
    case VK_DELETE: command(IDM_DELETE); return 1;
    }
    if (h != tree || ctrl)
        return 0;
    int i = cursel(tree);
    struct node *n = node_at(i);
    if (!n)
        return 0;
    if (vk == VK_RIGHT) {
        if (!n->open && n->kids)
            toggle(i);
        else if (n->open && i + 1 < count(tree))
            select_key(i + 1);
        return 1;
    }
    if (vk == VK_LEFT) {
        if (n->open)
            toggle(i);
        else
            select_key(parent_of(i));
        return 1;
    }
    return 0;
}

/* -------------------------------------------------------------- drawing */

/* a 16x16 icon of ours (regedit.rc), loaded once */
static void icon16(HDC dc, int x, int y, int id)
{
    static HICON icons[8];
    if (!icons[id])
        icons[id] = LoadImageA(inst, MAKEINTRESOURCEA(id), IMAGE_ICON, 16, 16, LR_SHARED);
    DrawIconEx(dc, x, y, icons[id], 16, 16, 0, NULL, DI_NORMAL);
}

static void draw_text(HDC dc, const char *s, RECT r, int sel, int focus)
{
    SIZE sz;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    RECT t = r;
    t.right = t.left + sz.cx + 4;
    if (t.right > r.right)
        t.right = r.right;
    if (sel) {
        FillRect(dc, &t, GetSysColorBrush(focus ? COLOR_HIGHLIGHT : COLOR_BTNFACE));
        SetTextColor(dc, GetSysColor(focus ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    } else
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    SetBkMode(dc, TRANSPARENT);
    DrawTextA(dc, s, -1, &(RECT){ t.left + 2, r.top, r.right, r.bottom }, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER);
    if (sel && focus) {
        SetBkColor(dc, GetSysColor(COLOR_HIGHLIGHT));
        DrawFocusRect(dc, &t);
    }
}

static void draw_item(const DRAWITEMSTRUCT *di)
{
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    FillRect(dc, &r, GetSysColorBrush(COLOR_WINDOW));
    if ((int)di->itemID < 0)
        return;
    int sel = (di->itemState & ODS_SELECTED) != 0, focus = GetFocus() == di->hwndItem;
    char text[300];
    if (di->CtlID == ID_TREE) {
        struct node *n = (struct node *)di->itemData;
        int x = r.left + 2 + n->depth * 16, y = r.top + (ROW_H - 9) / 2;
        if (n->kids || n->open) {       /* the + / - box */
            HPEN p = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_BTNSHADOW));
            HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(WHITE_BRUSH));
            Rectangle(dc, x, y, x + 9, y + 9);
            SelectObject(dc, op);
            DeleteObject(p);
            SelectObject(dc, ob);
            RECT h = { x + 2, y + 4, x + 7, y + 5 };
            FillRect(dc, &h, GetSysColorBrush(COLOR_WINDOWTEXT));
            if (!n->open) {
                RECT v = { x + 4, y + 2, x + 5, y + 7 };
                FillRect(dc, &v, GetSysColorBrush(COLOR_WINDOWTEXT));
            }
        }
        icon16(dc, x + 13, r.top + (ROW_H - 16) / 2,
               !n->depth ? IDI_COMPUTER : n->open ? IDI_FOLDER_OPEN : IDI_FOLDER);
        SendMessageA(tree, LB_GETTEXT, di->itemID, (LPARAM)text);
        RECT t = r;
        t.left = x + 31;
        draw_text(dc, text, t, sel, focus);
        return;
    }
    struct val *v = (struct val *)di->itemData;
    int str = v->type == REG_SZ || v->type == REG_EXPAND_SZ;
    icon16(dc, r.left + 2, r.top + (ROW_H - 16) / 2, str ? IDI_STRING : IDI_BINARY);
    RECT t = r;
    t.left += 22;
    t.right = r.left + name_w - 4;
    draw_text(dc, *v->name ? v->name : T(IDS_DEFAULT), t, sel, focus);
    t.left = r.left + name_w + 2;
    t.right = r.right;
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    DrawTextA(dc, v->disp, -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER | DT_END_ELLIPSIS);
}

static void layout(void)
{
    RECT r;
    GetClientRect(mainwnd, &r);
    int h = r.bottom - STATUS_H;
    if (split > r.right - 80)
        split = r.right - 80;
    if (split < 60)
        split = 60;
    MoveWindow(tree, 0, 0, split, h, TRUE);
    MoveWindow(vals, split + GAP, HEAD_H, r.right - split - GAP, h - HEAD_H, TRUE);
    InvalidateRect(mainwnd, NULL, TRUE);
}

static void paint(void)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(mainwnd, &ps);
    RECT r;
    GetClientRect(mainwnd, &r);
    HFONT of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    /* the value list's column headers */
    RECT h = { split + GAP, 0, split + GAP + name_w, HEAD_H };
    const char *cols[2] = { T(IDS_COL_NAME), T(IDS_COL_DATA) };
    for (int i = 0; i < 2; i++) {
        FillRect(dc, &h, GetSysColorBrush(COLOR_BTNFACE));
        DrawEdge(dc, &h, EDGE_RAISED, BF_RECT);
        RECT t = h;
        t.left += 6;
        DrawTextA(dc, cols[i], -1, &t, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        h.left = h.right;
        h.right = r.right;
    }
    /* the status bar */
    RECT s = { 0, r.bottom - STATUS_H + 2, r.right, r.bottom };
    DrawEdge(dc, &s, BDR_SUNKENOUTER, BF_RECT);
    s.left += 4;
    DrawTextA(dc, status, -1, &s, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, of);
    EndPaint(mainwnd, &ps);
}

/* ------------------------------------------------------------ self-test */

static void test_end(int n, const char *what)
{
    char b[200];
    if (n)
        snprintf(b, sizeof b, "REGEDIT: FAIL %d: %s\r\n", n, what);
    else
        snprintf(b, sizeof b, "REGEDIT: PASS\r\n");
    fputs(b, stdout);
    out_e9(b);
    test_rc = n;
    KillTimer(mainwnd, 1);
    DestroyWindow(mainwnd);
}

static int reg_str(const char *path, const char *name, char *out, DWORD cap)
{
    HKEY k = open_path(path);
    DWORD type;
    LONG r = k ? RegQueryValueExA(k, name, NULL, &type, (BYTE *)out, &cap) : ERROR_BADKEY;
    close_key(k);
    return !r && type == REG_SZ;
}

static int key_exists(const char *path)
{
    HKEY k = open_path(path);
    close_key(k);
    return k != NULL;
}

static const char *sel_path(void) { struct node *n = cur_node(); return n ? n->path : ""; }

static int select_value(const char *name)
{
    for (int i = 0; i < vcount(); i++)
        if (!_stricmp(val_at(i)->name, name)) {
            SendMessageA(vals, LB_SETCURSEL, i, 0);
            vals_focus = 1;
            return 1;
        }
    return 0;
}

#define BIT(id) (1u << ((id) - 100))

/* a right click on item i of a list box (i past the end: below the
 * last item), through WM_CONTEXTMENU as USER32 sends it */
static void rclick(HWND lb, int i, UINT pick)
{
    RECT r = { 0, 0, 0, 0 };
    int n = count(lb);
    if (i < n) {
        SendMessageA(lb, LB_SETTOPINDEX, i, 0);
        SendMessageA(lb, LB_GETITEMRECT, i, (LPARAM)&r);
    } else {
        SendMessageA(lb, LB_SETTOPINDEX, 0, 0);
        r.left = 0;
        r.top = r.bottom = n * ROW_H + 2 * ROW_H;
    }
    POINT pt = { r.left + 30, (r.top + r.bottom) / 2 };
    ClientToScreen(lb, &pt);
    test_pick = pick;
    SendMessageA(mainwnd, WM_CONTEXTMENU, (WPARAM)lb, MAKELPARAM(pt.x, pt.y));
}

static int val_index(const char *name)
{
    for (int i = 0; i < vcount(); i++)
        if (!_stricmp(val_at(i)->name, name))
            return i;
    return -1;
}

#define BASE "HKEY_LOCAL_MACHINE\\Software\\win98rw"
#define FAIL(n, what) do { test_end(n, what); return; } while (0)

static void test_tick(void)
{
    char b[300];
    DWORD dw, len;
    HKEY k;
    if (in_step)
        return;
    in_step = 1;
    switch (test_step++) {
    case 0:                             /* the tree: My Computer and the root keys */
        if (count(tree) != 7 || node_at(0)->depth || strcmp(node_at(3)->path, "HKEY_LOCAL_MACHINE"))
            FAIL(1, "My Computer and six root keys");
        select_path(BASE);
        if (strcmp(sel_path(), BASE))
            FAIL(2, "opening the tree down to Software\\win98rw");
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiTest");
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiTest2");
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiMenu");
        refresh();
        break;
    case 1:                             /* Edit > New > Key, named in the rename dialog */
        vals_focus = 0;
        auto_answer = "GuiTest";
        command(IDM_NEWKEY);
        if (!key_exists(BASE "\\GuiTest") || strcmp(sel_path(), BASE "\\GuiTest"))
            FAIL(3, "new key GuiTest");
        if (count(vals) != 1 || !val_at(0)->unset)
            FAIL(4, "an empty key shows (Default) (value not set)");
        break;
    case 2:                             /* a value of each type, then modify them */
        auto_answer = "Str";
        command(IDM_NEWSTR);
        auto_answer = "hello registry";
        command(IDM_MODIFY);
        if (!reg_str(BASE "\\GuiTest", "Str", b, sizeof b) || strcmp(b, "hello registry"))
            FAIL(5, "string value");
        auto_answer = "Num";
        command(IDM_NEWDWORD);
        auto_answer = "1a";
        command(IDM_MODIFY);
        auto_answer = "Bin";
        command(IDM_NEWBIN);
        auto_answer = "01 02 ff";
        command(IDM_MODIFY);
        k = open_path(BASE "\\GuiTest");
        len = 4;
        if (!k || RegQueryValueExA(k, "Num", NULL, NULL, (BYTE *)&dw, &len) || dw != 0x1a)
            FAIL(6, "DWORD value");
        len = sizeof b;
        if (RegQueryValueExA(k, "Bin", NULL, NULL, (BYTE *)b, &len) || len != 3 || memcmp(b, "\1\2\377", 3))
            FAIL(7, "binary value");
        close_key(k);
        if (count(vals) != 4 || !select_value("Num") || strcmp(val_at(cursel(vals))->disp, "0x0000001a (26)"))
            FAIL(8, "the value list");
        break;
    case 3:                             /* rename a value, the default value, a subkey */
        select_value("Str");
        auto_answer = "Text";
        command(IDM_RENAME);
        if (!reg_str(BASE "\\GuiTest", "Text", b, sizeof b) || reg_str(BASE "\\GuiTest", "Str", b, sizeof b))
            FAIL(9, "rename value");
        select_value("");
        auto_answer = "default text";
        command(IDM_MODIFY);
        if (!reg_str(BASE "\\GuiTest", "", b, sizeof b) || strcmp(b, "default text"))
            FAIL(10, "the default value");
        vals_focus = 0;
        auto_answer = "Sub";
        command(IDM_NEWKEY);
        auto_answer = "Deep";
        command(IDM_NEWSTR);
        if (!key_exists(BASE "\\GuiTest\\Sub") || !reg_str(BASE "\\GuiTest\\Sub", "Deep", b, sizeof b))
            FAIL(11, "subkey with a value");
        break;
    case 4:                             /* rename the key with what is under it */
        select_path(BASE "\\GuiTest");
        vals_focus = 0;
        auto_answer = "GuiTest2";
        command(IDM_RENAME);
        if (key_exists(BASE "\\GuiTest") || !reg_str(BASE "\\GuiTest2", "Text", b, sizeof b) ||
            !reg_str(BASE "\\GuiTest2\\Sub", "Deep", b, sizeof b) || strcmp(sel_path(), BASE "\\GuiTest2"))
            FAIL(12, "rename key");
        break;
    case 5:                             /* export, delete, import */
        auto_answer = "GUIEXP.REG";
        command(IDM_EXPORT);
        vals_focus = 0;
        command(IDM_DELETE);
        if (key_exists(BASE "\\GuiTest2") || strcmp(sel_path(), BASE))
            FAIL(13, "delete key");
        auto_answer = "GUIEXP.REG";
        command(IDM_IMPORT);
        if (!reg_str(BASE "\\GuiTest2\\Sub", "Deep", b, sizeof b) || !reg_str(BASE "\\GuiTest2", "", b, sizeof b) ||
            strcmp(b, "default text"))
            FAIL(14, "export and import");
        select_path(BASE "\\GuiTest2");
        select_value("Bin");
        command(IDM_DELETE);
        k = open_path(BASE "\\GuiTest2");
        len = sizeof b;
        if (!k || RegQueryValueExA(k, "Bin", NULL, NULL, (BYTE *)b, &len) != ERROR_FILE_NOT_FOUND)
            FAIL(15, "delete value");
        close_key(k);
        break;
    case 6:                             /* keys: Left goes up, Right opens */
        vals_focus = 0;
        SetFocus(tree);
        key(tree, VK_LEFT);
        if (strcmp(sel_path(), BASE))
            FAIL(16, "Left to the parent key");
        key(tree, VK_LEFT);             /* closes win98rw */
        key(tree, VK_RIGHT);            /* opens it again */
        key(tree, VK_RIGHT);            /* to its first subkey */
        if (strncmp(sel_path(), BASE "\\", sizeof BASE))
            FAIL(17, "Right into the first subkey");
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiTest2");
        remove("GUIEXP.REG");
        break;
    case 7: {                           /* the shortcut menus */
        const char *names[] = { "Apple", "Avocado", "Banana" };
        if (RegCreateKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiMenu", &k))
            FAIL(18, "creating GuiMenu");
        for (int j = 0; j < 3; j++)
            RegSetValueExA(k, names[j], 0, REG_SZ, (const BYTE *)names[j], (DWORD)strlen(names[j]) + 1);
        RegCloseKey(k);
        refresh();
        int p = select_path(BASE);
        expand(p);
        int i = find_child(p, "GuiMenu");
        if (i < 0)
            FAIL(18, "GuiMenu in the tree");
        auto_answer = "Kid";
        rclick(tree, i, IDM_NEWKEY);
        if (!key_exists(BASE "\\GuiMenu\\Kid") || strcmp(sel_path(), BASE "\\GuiMenu\\Kid"))
            FAIL(19, "a key's shortcut menu: New > Key on the key clicked");
        /* GuiMenu had no subkeys yet: Expand is grayed */
        if ((test_menu & (BIT(IDM_NEWSTR) | BIT(IDM_DELETE) | BIT(IDM_RENAME) | BIT(IDM_EXPORT) | BIT(IDM_COPYNAME))) !=
                (BIT(IDM_NEWSTR) | BIT(IDM_DELETE) | BIT(IDM_RENAME) | BIT(IDM_EXPORT) | BIT(IDM_COPYNAME)) ||
            (test_menu & (BIT(IDM_MODIFY) | BIT(IDM_EXPAND))))
            FAIL(20, "what a key's shortcut menu offers");
        select_key(find_child(0, "HKEY_LOCAL_MACHINE"));
        test_pick = IDM_DELETE;         /* Shift+F10 on a root key: no Delete, no Rename */
        SendMessageA(mainwnd, WM_CONTEXTMENU, (WPARAM)tree, (LPARAM)-1);
        if ((test_menu & (BIT(IDM_DELETE) | BIT(IDM_RENAME))) || !(test_menu & (BIT(IDM_NEWKEY) | BIT(IDM_EXPAND))) ||
            !key_exists("HKEY_LOCAL_MACHINE\\Software"))
            FAIL(21, "a root key's shortcut menu");
        select_path(BASE "\\GuiMenu");
        test_pick = IDM_COPYNAME;
        SendMessageA(mainwnd, WM_CONTEXTMENU, (WPARAM)tree, (LPARAM)-1);
        b[0] = 0;
        if (OpenClipboard(mainwnd)) {
            HANDLE g = GetClipboardData(CF_TEXT);
            const char *t = g ? GlobalLock(g) : NULL;
            if (t)
                snprintf(b, sizeof b, "%s", t);
            if (g)
                GlobalUnlock(g);
            CloseClipboard();
        }
        if (strcmp(b, BASE "\\GuiMenu"))
            FAIL(22, "Copy Key Name");
        auto_answer = "Cherry";         /* below the values: only New */
        rclick(vals, vcount(), IDM_NEWSTR);
        if (!reg_str(BASE "\\GuiMenu", "Cherry", b, sizeof b) || (test_menu & BIT(IDM_MODIFY)) ||
            !(test_menu & BIT(IDM_NEWDWORD)))
            FAIL(23, "the value list's shortcut menu: New > String Value");
        rclick(vals, val_index(""), IDM_RENAME);
        if ((test_menu & (BIT(IDM_RENAME) | BIT(IDM_DELETE))) || !(test_menu & BIT(IDM_MODIFY)) ||
            cursel(vals) != val_index(""))
            FAIL(24, "the shortcut menu of (Default), not set");
        auto_answer = "red";
        rclick(vals, val_index("Cherry"), IDM_MODIFY);
        if (!reg_str(BASE "\\GuiMenu", "Cherry", b, sizeof b) || strcmp(b, "red"))
            FAIL(25, "a value's shortcut menu: Modify");
        rclick(vals, val_index("Cherry"), IDM_DELETE);
        if (reg_str(BASE "\\GuiMenu", "Cherry", b, sizeof b) || val_index("Cherry") >= 0)
            FAIL(26, "a value's shortcut menu: Delete");
        break;
    }
    case 8: {                           /* search by the first letters */
        DWORD t = GetTickCount();
        SetFocus(vals);
        SendMessageA(vals, LB_SETCURSEL, val_index(""), 0);
        typeahead(vals, 'a', t);
        if (cursel(vals) != val_index("Apple"))
            FAIL(27, "a letter goes to the first value starting with it");
        typeahead(vals, 'a', t + 100);
        if (cursel(vals) != val_index("Avocado"))
            FAIL(28, "the same letter again goes to the next one");
        typeahead(vals, 'a', t + 200);
        if (cursel(vals) != val_index("Apple"))
            FAIL(29, "the search wraps around");
        typeahead(vals, 'b', t + 2000);
        typeahead(vals, 'A', t + 4000);
        typeahead(vals, 'v', t + 4100);
        if (cursel(vals) != val_index("Avocado"))
            FAIL(30, "letters typed quickly make one prefix, in either case");
        typeahead(vals, 'x', t + 4200);
        if (cursel(vals) != val_index("Avocado"))
            FAIL(31, "no match keeps the selection");
        select_path(BASE);              /* the tree, through the window's messages */
        SetFocus(tree);
        for (const char *c = "guim"; *c; c++)
            PostMessageA(tree, WM_CHAR, (WPARAM)(unsigned char)*c, 0);
        break;
    }
    case 9:
        if (strcmp(sel_path(), BASE "\\GuiMenu") || val_index("Banana") < 0)
            FAIL(32, "typing a key's name in the tree selects it and shows its values");
        RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\GuiMenu");
        break;
    default:
        FAIL(0, "");
    }
    in_step = 0;
}

/* --------------------------------------------------------------- window */

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT *)lp)->itemHeight = ROW_H;
        return TRUE;
    case WM_DRAWITEM:
        draw_item((const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_COMMAND:
        if ((HWND)lp == tree) {
            if (HIWORD(wp) == LBN_SELCHANGE)
                show_values();
            else if (HIWORD(wp) == LBN_DBLCLK)
                toggle(cursel(tree));
            else if (HIWORD(wp) == LBN_SETFOCUS)
                vals_focus = 0, InvalidateRect(vals, NULL, FALSE);
            return 0;
        }
        if ((HWND)lp == vals) {
            if (HIWORD(wp) == LBN_DBLCLK)
                vals_focus = 1, modify();
            else if (HIWORD(wp) == LBN_SETFOCUS)
                vals_focus = 1, InvalidateRect(tree, NULL, FALSE);
            return 0;
        }
        command(LOWORD(wp));
        return 0;
    case WM_CONTEXTMENU:
        context_menu((HWND)wp, lp);
        return 0;
    case WM_SIZE:
        layout();
        return 0;
    case WM_PAINT:
        paint();
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (x >= split && x < split + GAP) {
            dragging = 1;
            SetCapture(h);
        } else if (y < HEAD_H && x > split + GAP + name_w - 4 && x < split + GAP + name_w + 4) {
            dragging = 2;
            SetCapture(h);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dragging == 1) {
            split = (short)LOWORD(lp);
            layout();
        } else if (dragging == 2) {
            name_w = (short)LOWORD(lp) - split - GAP;
            if (name_w < 40)
                name_w = 40;
            InvalidateRect(h, NULL, TRUE);
            InvalidateRect(vals, NULL, TRUE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging)
            ReleaseCapture();
        dragging = 0;
        return 0;
    case WM_SETFOCUS:
        SetFocus(vals_focus ? vals : tree);
        return 0;
    case WM_TIMER:
        test_tick();
        return 0;
    case WM_DESTROY:
        tree_clear();
        vals_clear();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

int regwin_main(int test)
{
    inst = GetModuleHandleA(NULL);
    testing = test;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(IDI_REGEDIT));
    wc.lpszClassName = "RegEdit_RegEdit";
    if (!RegisterClassA(&wc))
        return -1;
    HMENU menu = LoadMenuA(inst, MAKEINTRESOURCEA(IDR_MENU));
    mainwnd = CreateWindowExA(0, wc.lpszClassName, T(IDS_TITLE), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                              CW_USEDEFAULT, 600, 420, NULL, menu, inst, NULL);
    if (!mainwnd)
        return -1;
    DWORD ls = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS |
               LBS_NOINTEGRALHEIGHT;
    tree = CreateWindowExA(0, "LISTBOX", "", ls, 0, 0, 10, 10, mainwnd, (HMENU)ID_TREE, inst, NULL);
    vals = CreateWindowExA(0, "LISTBOX", "", ls, 0, 0, 10, 10, mainwnd, (HMENU)ID_VALS, inst, NULL);
    if (!tree || !vals) {
        DestroyWindow(mainwnd);
        return -1;
    }
    RECT r;
    GetClientRect(mainwnd, &r);
    split = r.right * 2 / 5;
    layout();
    tree_insert(0, 0, "");
    expand(0);
    select_key(0);
    ShowWindow(mainwnd, SW_SHOW);
    UpdateWindow(mainwnd);
    SetFocus(tree);
    if (test)
        SetTimer(mainwnd, 1, 100, NULL);
    MSG msg;
    int rc = 0;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && key(msg.hwnd, msg.wParam))
            continue;
        if (msg.message == WM_CHAR && typeahead(msg.hwnd, (unsigned char)msg.wParam, msg.time))
            continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    rc = testing ? test_rc : (int)msg.wParam;
    return rc;
}
