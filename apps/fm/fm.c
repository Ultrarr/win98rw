/* FM.EXE - a small two-panel file manager for win98rw (instead of Explorer).
 *
 * Plain Win32, ANSI, no C runtime: imports only KERNEL32, USER32 and GDI32
 * (ADVAPI32 is loaded on demand for file associations from the registry).
 * The panels, drive bars, command line and key bar are drawn by FM itself,
 * so the only USER32 controls it needs are EDIT and BUTTON (input box).
 * Runs on Windows 95/98 too, which is how it is compared with Explorer.
 *
 * Keys: Tab other panel, Enter open/run, Backspace up, Insert or Space
 * mark, F2 or Shift+F6 rename, F3 view, F4 edit, F5 copy, F6 move,
 * F7 new folder, F8 or Del delete, F9 settings (FM.INI), F10 or Alt+X quit,
 * Alt+F1/Alt+F2 drive of the left/right panel, Ctrl+R reread, Ctrl+Enter
 * name to the command line, Esc clear the command line or cancel a copy.
 * Typing goes to the command line: Enter runs it in the panel's folder
 * ("cd dir" changes the panel's folder).
 *
 * The texts are in fm.rc, in English and in Russian; LoadStringA picks the
 * user's language. Dates and times are formatted for the user's locale.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "fmres.h"
#define APP_STRINGS IDS_COUNT
#include "../app.h"
#define PUT_PREFIX "FM"
#include "../../common/putfile.h"

#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif

static HANDLE heap;

static void *xalloc(DWORD n)
{
    return HeapAlloc(heap, 0, n);
}

static void *xrealloc(void *p, DWORD n)
{
    return p ? HeapReAlloc(heap, 0, p, n) : HeapAlloc(heap, 0, n);
}

static void lcopy(char *d, const char *s, int n)
{
    lstrcpynA(d, s, n);
}

static int lupper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* d = dir + '\' + name, at most MAX_PATH */
static int join(char *d, const char *dir, const char *name)
{
    int l = lstrlenA(dir);
    if (l + 1 + lstrlenA(name) >= MAX_PATH)
        return 0;
    lstrcpyA(d, dir);
    if (l && d[l - 1] != '\\')
        d[l++] = '\\', d[l] = 0;
    lstrcpyA(d + l, name);
    return 1;
}

static const char *extension(const char *name)
{
    const char *e = 0;
    for (; *name; name++)
        if (*name == '.')
            e = name + 1;
    return e ? e : "";
}

/* ---- panels ---- */

typedef struct {
    DWORD name;         /* offset into the panel's name pool */
    DWORD attr;
    DWORD size;
    FILETIME time;
    BYTE mark;
} ENTRY;

typedef struct {
    char path[MAX_PATH];
    ENTRY *e;
    int n, cap;
    char *pool;
    DWORD pool_len, pool_cap;
    int cur, top;
    int nmarked;
    DWORD marked_kb;
    RECT drives, head, list, foot;
    DWORD free_kb;
} PANEL;

#define NAME(p, i) ((p)->pool + (p)->e[i].name)
#define ISDIR(p, i) ((p)->e[i].attr & FILE_ATTRIBUTE_DIRECTORY)
#define ISUP(p, i) (NAME(p, i)[0] == '.' && NAME(p, i)[1] == '.' && !NAME(p, i)[2])

static PANEL panel[2];
static int active;
static HWND hwnd;
static HFONT font;
static int lh, cw, size_w, date_w;
static RECT cmd_rc, keys_rc;
static char cmd[MAX_PATH];
static char status[MAX_PATH + 64];
static char ini[MAX_PATH];
static int busy, cancel, drive_mode = -1;
static int fresh = 1;           /* the panels were read at the start and nothing ran since */
static DWORD drives_mask;

static int add_entry(PANEL *p, const char *name, DWORD attr, DWORD size,
                     const FILETIME *t)
{
    DWORD l = lstrlenA(name) + 1;
    ENTRY *e;
    if (p->n == p->cap) {
        int cap = p->cap ? p->cap * 2 : 128;
        ENTRY *ne = xrealloc(p->e, cap * sizeof(ENTRY));
        if (!ne)
            return 0;
        p->e = ne, p->cap = cap;
    }
    if (p->pool_len + l > p->pool_cap) {
        DWORD cap = p->pool_cap ? p->pool_cap * 2 : 4096;
        char *np;
        while (cap < p->pool_len + l)
            cap *= 2;
        if (!(np = xrealloc(p->pool, cap)))
            return 0;
        p->pool = np, p->pool_cap = cap;
    }
    e = &p->e[p->n++];
    e->name = p->pool_len;
    lstrcpyA(p->pool + p->pool_len, name);
    p->pool_len += l;
    e->attr = attr;
    e->size = size;
    e->time = *t;
    e->mark = 0;
    return 1;
}

static int entry_cmp(PANEL *p, const ENTRY *a, const ENTRY *b)
{
    int da = !!(a->attr & FILE_ATTRIBUTE_DIRECTORY);
    int db = !!(b->attr & FILE_ATTRIBUTE_DIRECTORY);
    if (da != db)
        return db - da;
    return lstrcmpiA(p->pool + a->name, p->pool + b->name);
}

/* Shell sort: no recursion, no extra memory, fine on a 486 */
static void sort_entries(PANEL *p, int from)
{
    static const int gaps[] = { 1750, 701, 301, 132, 57, 23, 10, 4, 1 };
    ENTRY *e = p->e + from;
    int n = p->n - from, g, i, j;
    for (g = 0; g < 9; g++) {
        int gap = gaps[g];
        for (i = gap; i < n; i++) {
            ENTRY t = e[i];
            for (j = i; j >= gap && entry_cmp(p, &e[j - gap], &t) > 0; j -= gap)
                e[j] = e[j - gap];
            e[j] = t;
        }
    }
}

static int is_root(const char *path)
{
    return path[0] && path[1] == ':' && path[2] == '\\' && !path[3];
}

static void update_free(PANEL *p)
{
    char root[4] = { p->path[0], ':', '\\', 0 };
    DWORD spc, bps, fc, tc;
    p->free_kb = 0xFFFFFFFF;
    if (GetDiskFreeSpaceA(root, &spc, &bps, &fc, &tc))
        p->free_kb = (DWORD)(((unsigned long long)spc * bps * fc) >> 10);
}

/* "." or ".." */
static int is_dots(const char *n)
{
    return n[0] == '.' && (!n[1] || (n[1] == '.' && !n[2]));
}

/* Reads p->path; puts the cursor on 'select' if given */
static int load_dir(PANEL *p, const char *select)
{
    char mask[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    FILETIME zero = { 0, 0 };
    int i;
    UINT oldmode = SetErrorMode(SEM_FAILCRITICALERRORS);

    p->n = 0;
    p->pool_len = 0;
    p->nmarked = 0;
    p->marked_kb = 0;
    if (!is_root(p->path))
        add_entry(p, "..", FILE_ATTRIBUTE_DIRECTORY, 0, &zero);
    if (!join(mask, p->path, "*.*")) {
        SetErrorMode(oldmode);
        return 0;
    }
    h = FindFirstFileA(mask, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        SetErrorMode(oldmode);
        /* an empty root has no entries at all; a missing folder fails */
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_NO_MORE_FILES)
            return 0;
    } else {
        do {
            if (is_dots(fd.cFileName))
                continue;
            if (!add_entry(p, fd.cFileName, fd.dwFileAttributes,
                           fd.nFileSizeHigh ? 0xFFFFFFFF : fd.nFileSizeLow,
                           &fd.ftLastWriteTime))
                break;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    SetErrorMode(oldmode);
    sort_entries(p, is_root(p->path) ? 0 : 1);
    p->cur = p->top = 0;
    if (select)
        for (i = 0; i < p->n; i++)
            if (!lstrcmpiA(NAME(p, i), select)) {
                p->cur = i;
                break;
            }
    update_free(p);
    return 1;
}

static int list_rows(PANEL *p)
{
    int r = (p->list.bottom - p->list.top) / lh;
    return r > 0 ? r : 1;
}

static void fix_scroll(PANEL *p)
{
    int rows = list_rows(p);
    if (p->cur >= p->n)
        p->cur = p->n - 1;
    if (p->cur < 0)
        p->cur = 0;
    if (p->top > p->cur)
        p->top = p->cur;
    if (p->cur >= p->top + rows)
        p->top = p->cur - rows + 1;
    if (p->top > p->n - rows)
        p->top = p->n - rows;
    if (p->top < 0)
        p->top = 0;
}

/* Changes the panel's folder; keeps the old one if the new one fails */
static int set_path(PANEL *p, const char *path, const char *select)
{
    char old[MAX_PATH];
    lcopy(old, p->path, MAX_PATH);
    lcopy(p->path, path, MAX_PATH);
    if (p->path[0] && p->path[1] == ':' && !p->path[2])
        lstrcatA(p->path, "\\");
    if (!is_root(p->path)) {
        int l = lstrlenA(p->path);
        if (l > 3 && p->path[l - 1] == '\\')
            p->path[l - 1] = 0;
    }
    p->path[0] = (char)lupper(p->path[0]);
    if (load_dir(p, select))
        return 1;
    lcopy(p->path, old, MAX_PATH);
    load_dir(p, 0);
    return 0;
}

static void reload(PANEL *p)
{
    char keep[MAX_PATH];
    int cur = p->cur, top = p->top;
    keep[0] = 0;
    if (p->cur < p->n)
        lcopy(keep, NAME(p, p->cur), MAX_PATH);
    if (!load_dir(p, keep))
        set_path(p, "C:\\", 0);
    if (keep[0] && p->cur < p->n && lstrcmpiA(NAME(p, p->cur), keep)) {
        p->cur = cur;
        p->top = top;
    } else {
        p->top = top;
    }
    fix_scroll(p);
}

static void reload_both(void)
{
    reload(&panel[0]);
    reload(&panel[1]);
}

/* ---- drawing ---- */

/* b: at least 32 bytes */
static void fmt_size(char *b, DWORD s)
{
    if (s == 0xFFFFFFFF)
        lcopy(b, str(IDS_SIZE_HUGE), 32);
    else if (s < 10000000)
        wsprintfA(b, "%lu", s);
    else
        wsprintfA(b, str(IDS_SIZE_KB), (s >> 10) + !!(s & 1023));
}

/* kilobytes for the footer: "123 KB", "45 MB" */
static void fmt_kb(char *b, DWORD kb)
{
    if (kb < 10000)
        wsprintfA(b, str(IDS_KB), kb);
    else
        wsprintfA(b, str(IDS_MB), (kb + 512) >> 10);
}

/* date and time in the user's format; b: at least 32 bytes */
static void fmt_systime(char *b, const SYSTEMTIME *st)
{
    int n = GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, st, 0, b, 20);
    if (n > 0 && n < 20) {
        b[n - 1] = ' ';
        if (GetTimeFormatA(LOCALE_USER_DEFAULT, TIME_NOSECONDS, st, 0, b + n, 32 - n) > 0)
            return;
    }
    wsprintfA(b, "%02u.%02u.%02u %02u:%02u", st->wDay, st->wMonth,
              st->wYear % 100, st->wHour, st->wMinute);
}

static void fmt_time(char *b, const FILETIME *t)
{
    FILETIME lt;
    SYSTEMTIME st;
    b[0] = 0;
    if (!t->dwLowDateTime && !t->dwHighDateTime)
        return;
    if (FileTimeToLocalFileTime(t, &lt) && FileTimeToSystemTime(&lt, &st))
        fmt_systime(b, &st);
}

/* text and background for what is drawn next: COLOR_... */
static void colors(HDC dc, int fg, int bg)
{
    SetTextColor(dc, GetSysColor(fg));
    SetBkColor(dc, GetSysColor(bg));
}

/* r in the background colour */
static void clear(HDC dc, const RECT *r)
{
    ExtTextOutA(dc, 0, 0, ETO_OPAQUE, r, "", 0, 0);
}

static void text(HDC dc, const RECT *r, int x, const char *s, int len)
{
    ExtTextOutA(dc, x, r->top + 1, ETO_OPAQUE | ETO_CLIPPED, r, s, len, 0);
}

static void text_left(HDC dc, const RECT *r, const char *s)
{
    text(dc, r, r->left + cw / 2, s, lstrlenA(s));
}

static int text_width(HDC dc, const char *s)
{
    SIZE sz;
    GetTextExtentPoint32A(dc, s, lstrlenA(s), &sz);
    return sz.cx;
}

static void text_right(HDC dc, const RECT *r, const char *s)
{
    text(dc, r, r->right - text_width(dc, s) - cw / 2, s, lstrlenA(s));
}

static void draw_row(HDC dc, PANEL *p, int i, int y, int act)
{
    RECT r = { p->list.left, y, p->list.right, y + lh };
    RECT c;
    char b[32];
    int sel = act && i == p->cur;
    COLORREF bg = GetSysColor(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW);
    COLORREF fg;

    if (i >= p->n) {
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        clear(dc, &r);
        return;
    }
    if (p->e[i].mark)
        fg = sel ? RGB(255, 255, 0) : RGB(192, 0, 0);
    else if (sel)
        fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
    else if (p->e[i].attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
        fg = GetSysColor(COLOR_GRAYTEXT);
    else
        fg = GetSysColor(COLOR_WINDOWTEXT);
    SetBkColor(dc, bg);
    SetTextColor(dc, fg);

    c = r;
    c.right = r.right - size_w - date_w;
    text_left(dc, &c, NAME(p, i));
    c.left = c.right;
    c.right = c.left + size_w;
    if (ISUP(p, i))
        lcopy(b, str(IDS_UP), sizeof b);
    else if (ISDIR(p, i))
        lcopy(b, str(IDS_DIR), sizeof b);
    else
        fmt_size(b, p->e[i].size);
    text_right(dc, &c, b);
    c.left = c.right;
    c.right = r.right;
    fmt_time(b, &p->e[i].time);
    text_left(dc, &c, b);
    if (!sel && i == p->cur)        /* cursor of the inactive panel: a frame only */
        FrameRect(dc, &r, GetSysColorBrush(COLOR_HIGHLIGHT));
}

static void draw_list(HDC dc, PANEL *p, int act)
{
    int rows = list_rows(p), k, y = p->list.top;
    RECT rest;
    for (k = 0; k < rows; k++, y += lh)
        draw_row(dc, p, p->top + k, y, act);
    rest = p->list;
    rest.top = y;
    if (rest.top < rest.bottom) {
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        clear(dc, &rest);
    }
}

static void draw_panel(HDC dc, int k)
{
    PANEL *p = &panel[k];
    int act = k == active;
    char b[MAX_PATH + 160], s1[32], s2[32], s3[64];
    RECT r = p->drives;
    int d, x = r.left;

    /* drive bar */
    colors(dc, COLOR_BTNTEXT, COLOR_BTNFACE);
    clear(dc, &r);
    for (d = 0; d < 26; d++) {
        RECT c;
        char t[2] = { (char)('A' + d), 0 };
        if (!(drives_mask & (1u << d)))
            continue;
        c.left = x, c.top = r.top + 1, c.right = x + cw * 3, c.bottom = r.bottom - 1;
        if (c.right > r.right)
            break;
        if (lupper(p->path[0]) == 'A' + d)
            colors(dc, COLOR_HIGHLIGHTTEXT, COLOR_HIGHLIGHT);
        else
            colors(dc, COLOR_BTNTEXT, COLOR_BTNFACE);
        ExtTextOutA(dc, c.left + cw, c.top, ETO_OPAQUE | ETO_CLIPPED, &c, t, 1, 0);
        DrawEdge(dc, &c, drive_mode == k ? EDGE_SUNKEN : BDR_RAISEDINNER, BF_RECT);
        x += cw * 3 + 2;
    }

    /* folder */
    if (act)
        colors(dc, COLOR_CAPTIONTEXT, COLOR_ACTIVECAPTION);
    else
        colors(dc, COLOR_INACTIVECAPTIONTEXT, COLOR_INACTIVECAPTION);
    text_left(dc, &p->head, p->path);

    draw_list(dc, p, act);

    /* footer: marked files or the current one, free space */
    colors(dc, COLOR_BTNTEXT, COLOR_BTNFACE);
    if (p->nmarked) {
        fmt_kb(s1, p->marked_kb);
        wsprintfA(b, str(IDS_MARKED), p->nmarked, s1);
    } else if (p->cur < p->n && !ISUP(p, p->cur)) {
        if (ISDIR(p, p->cur))
            lcopy(s1, str(IDS_DIR), sizeof s1);
        else
            fmt_size(s1, p->e[p->cur].size);
        fmt_time(s2, &p->e[p->cur].time);
        wsprintfA(b, "%s  %s  %s", NAME(p, p->cur), s1, s2);
    } else
        b[0] = 0;
    if (p->free_kb != 0xFFFFFFFF) {
        fmt_kb(s1, p->free_kb);
        lcopy(s3, str(IDS_FREE), sizeof s3);
        if (b[0])
            lstrcatA(b, "  |  ");
        wsprintfA(b + lstrlenA(b), s3, s1);
    }
    text_left(dc, &p->foot, b);
}

static void draw_bottom(HDC dc)
{
    char b[MAX_PATH * 2 + 8];
    PANEL *p = &panel[active];
    int k, w = (keys_rc.right - keys_rc.left) / 10;

    colors(dc, COLOR_WINDOWTEXT, COLOR_WINDOW);
    if (status[0])
        lcopy(b, status, sizeof b);
    else
        wsprintfA(b, "%s>%s_", p->path, cmd);
    text_left(dc, &cmd_rc, b);

    for (k = 0; k < 10; k++) {
        RECT c = { keys_rc.left + k * w, keys_rc.top,
                   k == 9 ? keys_rc.right : keys_rc.left + (k + 1) * w,
                   keys_rc.bottom };
        wsprintfA(b, "%d %s", k + 1, str(IDS_KEY1 + k));
        /* narrow screens and wide fonts (the BIOS 8x16 one) */
        if (text_width(dc, b) + cw > c.right - c.left)
            wsprintfA(b, "%d %s", k + 1, str(IDS_KEYSHORT1 + k));
        colors(dc, COLOR_BTNTEXT, COLOR_BTNFACE);
        text_left(dc, &c, b);
        DrawEdge(dc, &c, BDR_RAISEDINNER, BF_RECT);
    }
}

static void layout(int w, int h)
{
    int k, half = w / 2;
    int bottom = h - 2 * lh - 4;
    for (k = 0; k < 2; k++) {
        PANEL *p = &panel[k];
        int l = k ? half + 1 : 0, r = k ? w : half;
        SetRect(&p->drives, l, 0, r, lh + 4);
        SetRect(&p->head, l, lh + 4, r, 2 * lh + 4);
        SetRect(&p->foot, l, bottom - lh, r, bottom);
        SetRect(&p->list, l, 2 * lh + 4, r, bottom - lh);
        fix_scroll(p);
    }
    SetRect(&cmd_rc, 0, bottom, w, bottom + lh + 2);
    SetRect(&keys_rc, 0, bottom + lh + 2, w, h);
}

static void paint(HDC dc)
{
    RECT sep, cl;
    HGDIOBJ old = SelectObject(dc, font);
    GetClientRect(hwnd, &cl);
    draw_panel(dc, 0);
    draw_panel(dc, 1);
    sep.left = panel[0].drives.right;
    sep.right = panel[1].drives.left;
    sep.top = 0;
    sep.bottom = cmd_rc.top;
    FillRect(dc, &sep, GetSysColorBrush(COLOR_BTNSHADOW));
    draw_bottom(dc);
    SelectObject(dc, old);
}

static void redraw(void)
{
    InvalidateRect(hwnd, 0, FALSE);
}

static void set_title(void)
{
    char b[MAX_PATH + 8];
    wsprintfA(b, "FM - %s", panel[active].path);
    SetWindowTextA(hwnd, b);
}

/* another folder or panel */
static void moved(void)
{
    set_title();
    redraw();
}

/* Shows a status line during long operations and lets Esc cancel them. Many
 * small files go by faster than a 486 draws their names: PROGRESS_MS. */
#define PROGRESS_MS 100
static void progress(const char *what, const char *name)
{
    static DWORD drawn;
    MSG m;
    HDC dc;
    char f[128];
    lcopy(f, str(IDS_PROGRESS), sizeof f);
    if (lstrlenA(f) + lstrlenA(what) + lstrlenA(name) >= (int)sizeof status)
        name = base_name(name);
    wsprintfA(status, f, what, name);
    if (GetTickCount() - drawn >= PROGRESS_MS) {
        dc = GetDC(hwnd);
        SelectObject(dc, font);
        draw_bottom(dc);
        ReleaseDC(hwnd, dc);
        drawn = GetTickCount();
    }
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE)
            cancel = 1;
        else if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            cancel = 1;
            break;
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* ---- input box: a static, an EDIT and two buttons, modal ---- */

static int ib_done;

static LRESULT CALLBACK ib_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)
            ib_done = LOWORD(wp);
        return 0;
    case WM_CLOSE:
        ib_done = IDCANCEL;
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

static HWND ib_control(HWND w, DWORD ex, const char *cls, const char *name, DWORD style,
                       int x, int y, int cx, int cy, int id)
{
    HWND c = CreateWindowExA(ex, cls, name, WS_CHILD | WS_VISIBLE | style, x, y, cx, cy, w, (HMENU)(INT_PTR)id, 0, 0);
    SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    return c;
}

static int input_box(const char *title, const char *prompt, char *buf, int len)
{
    RECT pr;
    HWND w, edit;
    MSG m;
    int W = cw * 60, H = lh * 7 + GetSystemMetrics(SM_CYCAPTION);
    int ok;

    GetWindowRect(hwnd, &pr);
    w = CreateWindowExA(WS_EX_DLGMODALFRAME, "FMInput", title,
                        WS_POPUP | WS_CAPTION | WS_SYSMENU,
                        pr.left + (pr.right - pr.left - W) / 2,
                        pr.top + (pr.bottom - pr.top - H) / 2, W, H,
                        hwnd, 0, GetModuleHandleA(0), 0);
    if (!w)
        return 0;
    W -= 2 * GetSystemMetrics(SM_CXDLGFRAME);
    ib_control(w, 0, "STATIC", prompt, 0, cw, lh / 2, W - 2 * cw, lh, 0);
    edit = ib_control(w, WS_EX_CLIENTEDGE, "EDIT", buf, WS_TABSTOP | ES_AUTOHSCROLL, cw, lh * 2, W - 2 * cw, lh + 6, 0);
    SendMessageA(edit, EM_LIMITTEXT, len - 1, 0);
    ib_control(w, 0, "BUTTON", str(IDS_OK), WS_TABSTOP | BS_DEFPUSHBUTTON, W - 26 * cw, lh * 4, 12 * cw, lh + 8, IDOK);
    ib_control(w, 0, "BUTTON", str(IDS_CANCEL), WS_TABSTOP, W - 13 * cw, lh * 4, 12 * cw, lh + 8, IDCANCEL);
    EnableWindow(hwnd, FALSE);
    ShowWindow(w, SW_SHOW);
    SetFocus(edit);
    SendMessageA(edit, EM_SETSEL, 0, -1);
    ib_done = 0;
    while (!ib_done && GetMessageA(&m, 0, 0, 0)) {
        if (m.message == WM_KEYDOWN && (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE)) {
            ib_done = m.wParam == VK_RETURN ? IDOK : IDCANCEL;
            break;
        }
        if (!IsDialogMessageA(w, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (m.message == WM_QUIT)
        PostQuitMessage((int)m.wParam);
    ok = ib_done == IDOK;
    if (ok)
        GetWindowTextA(edit, buf, len);
    EnableWindow(hwnd, TRUE);
    DestroyWindow(w);
    SetActiveWindow(hwnd);
    SetFocus(hwnd);
    return ok && buf[0];
}

static int ask(const char *text, UINT flags)
{
    return MessageBoxA(hwnd, text, "FM", flags);
}

static void error_box(UINT what, const char *name)
{
    char b[MAX_PATH * 2 + 160];
    DWORD err = GetLastError();     /* before str() allocates */
    wsprintfA(b, str(IDS_ERROR), str(what), name, err);
    ask(b, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- running programs and opening files ---- */

static int run(char *cmdline, const char *dir)
{
    PROCESS_INFORMATION pi;
    if (!spawn(0, cmdline, dir, &pi))
        return 0;
    CloseHandle(pi.hProcess);
    return 1;
}

static void comspec(char *b, int n)
{
    if (!GetEnvironmentVariableA("COMSPEC", b, n))
        lcopy(b, "COMMAND.COM", n);
}

/* "prog %1" or "prog" -> "prog "file"" */
static void subst(char *out, const char *tmpl, const char *file)
{
    char *o = out, *end = out + MAX_PATH * 2 - 4;
    int used = 0;
    for (; *tmpl && o < end; tmpl++) {
        if (tmpl[0] == '%' && (tmpl[1] == '1' || tmpl[1] == 'L' || tmpl[1] == 'l')) {
            const char *f = file;
            int q = o > out && o[-1] == '"';
            if (!q && o < end)
                *o++ = '"';
            while (*f && o < end)
                *o++ = *f++;
            if (!q && o < end)
                *o++ = '"';
            tmpl++;
            used = 1;
        } else
            *o++ = *tmpl;
    }
    *o = 0;
    if (!used && o + lstrlenA(file) + 3 < end)
        wsprintfA(o, " \"%s\"", file);
}

/* the default value of a key of HKEY_CLASSES_ROOT, if ADVAPI32 is there */
static int class_value(const char *key, char *out, DWORD n)
{
    static __typeof__(&RegOpenKeyExA) open;
    static __typeof__(&RegQueryValueExA) query;
    static __typeof__(&RegCloseKey) close;
    HKEY h;
    DWORD type;
    int ok;
    if (!open) {
        open = DLLFN("ADVAPI32.DLL", RegOpenKeyExA);
        query = DLLFN("ADVAPI32.DLL", RegQueryValueExA);
        close = DLLFN("ADVAPI32.DLL", RegCloseKey);
    }
    if (!open || !query || !close || open(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &h))
        return 0;
    ok = !query(h, 0, 0, &type, (BYTE *)out, &n) && (type == REG_SZ || type == REG_EXPAND_SZ) && out[0];
    close(h);
    return ok;
}

/* .ext -> class -> class\shell\open\command */
static int reg_assoc(const char *ext, char *out, DWORD n)
{
    char key[MAX_PATH], cls[MAX_PATH];
    wsprintfA(key, ".%s", ext);
    if (!class_value(key, cls, sizeof cls) || lstrlenA(cls) > MAX_PATH - 24)
        return 0;
    wsprintfA(key, "%s\\shell\\open\\command", cls);
    return class_value(key, out, n);
}

/* how = "open", "view" or "edit" */
static void open_file(const char *dir, const char *name, const char *how)
{
    char path[MAX_PATH], prog[MAX_PATH], line[MAX_PATH * 2], b[MAX_PATH * 2];
    const char *ext = extension(name);

    if (!join(path, dir, name))
        return;
    if (!lstrcmpA(how, "open")) {
        int batch = !lstrcmpiA(ext, "bat") || !lstrcmpiA(ext, "pif");
        if (batch || !lstrcmpiA(ext, "exe") || !lstrcmpiA(ext, "com")) {
            comspec(prog, MAX_PATH);
            if (batch)
                wsprintfA(line, "%s /C \"%s\"", prog, path);
            else
                wsprintfA(line, "\"%s\"", path);
            if (!run(line, dir))
                error_box(IDS_ERR_RUN, path);
            return;
        }
        /* FM.INI [Open] ext=program, then the registry */
        GetPrivateProfileStringA("Open", ext, "", prog, MAX_PATH, ini);
        if (prog[0])
            subst(line, prog, path);
        else if (reg_assoc(ext, b, sizeof b))
            subst(line, b, path);
        else {
            wsprintfA(b, str(IDS_NO_PROGRAM), ext, ext, ini);
            ask(b, MB_OK | MB_ICONINFORMATION);
            return;
        }
    } else {
        /* [View] viewer=, [Edit] editor= ; NOTEPAD by default */
        GetPrivateProfileStringA(!lstrcmpA(how, "view") ? "View" : "Edit", ext, "",
                                 prog, MAX_PATH, ini);
        if (!prog[0])
            GetPrivateProfileStringA("Programs", how, "NOTEPAD.EXE", prog, MAX_PATH, ini);
        subst(line, prog, path);
    }
    if (!run(line, dir))
        error_box(IDS_ERR_START, line);
}

/* the folder or file the user typed, seen from the panel's folder */
static int typed_path(PANEL *p, const char *s, char *out)
{
    if (s[0] && s[1] == ':')
        lcopy(out, s, MAX_PATH);
    else if (s[0] == '\\') {
        out[0] = p->path[0], out[1] = ':';
        lcopy(out + 2, s, MAX_PATH - 2);
    } else
        return join(out, p->path, s);
    return 1;
}

static void run_command(void)
{
    PANEL *p = &panel[active];
    char line[MAX_PATH * 2], prog[MAX_PATH], np[MAX_PATH];
    char *a = cmd;

    while (*a == ' ')
        a++;
    if (!*a)
        return;
    /* cd and drive changes are done by FM itself */
    if ((lupper(a[0]) == 'C' && lupper(a[1]) == 'D' && (!a[2] || a[2] == ' ' || a[2] == '\\' || a[2] == '.')) ||
        (a[1] == ':' && (!a[2] || (a[2] == '\\' && !a[3])))) {
        char *d = a[1] == ':' ? a : a + 2;
        while (*d == ' ')
            d++;
        if (!lstrcmpA(d, "..")) {
            lcopy(np, p->path, MAX_PATH);
            *(char *)base_name(np) = 0;
        } else if (!typed_path(p, d, np))
            return;
        if (set_path(p, np, 0)) {
            cmd[0] = 0;
            set_title();
        } else
            error_box(IDS_ERR_NOFOLDER, np);
        redraw();
        return;
    }
    lcopy(line, a, sizeof line);
    if (!run(line, p->path)) {
        /* DOS commands and batch files: through COMMAND.COM, window stays */
        comspec(prog, MAX_PATH);
        wsprintfA(line, "%s /K %s", prog, a);
        if (!run(line, p->path)) {
            error_box(IDS_ERR_RUN, a);
            return;
        }
    }
    cmd[0] = 0;
    redraw();
}

/* ---- file operations ---- */

static int overwrite;   /* 0 ask, 1 all, 2 skip existing */

/* What became of a file or a folder; a folder has the worst of what is in it */
enum { DONE, SKIPPED, NOT_REMOVED /* copied, but the source is still there */, FAILED };
static DWORD remove_error;      /* why, for NOT_REMOVED */

/* May the file dst be replaced? 0: it stays, or the user gave up (cancel) */
static int may_replace(const char *dst)
{
    if (!overwrite) {
        char b[MAX_PATH + 512];
        wsprintfA(b, str(IDS_EXISTS), dst);
        switch (ask(b, MB_YESNOCANCEL | MB_ICONQUESTION)) {
        case IDYES: overwrite = 1; break;
        case IDNO: overwrite = 2; break;
        default: cancel = 1; return 0;
        }
    }
    return overwrite == 1;
}

/* The sources a move between drives has copied, one path after another, a
 * folder after what was in it. They go in the end, after one flush: a flush
 * for each file would make many small ones take many times as long. */
static char *moved_list;
static DWORD moved_len, moved_size;

static struct replaced aside;   /* the files replaced whose old contents still wait for a flush */

/* settle(), which tells the user when the old files had to come back. The
 * operation ends then: the disk does not take what is written to it. */
static int settle_put(const char *also)
{
    char stranded[MAX_PATH];
    int restored;
    DWORD e;
    if (settle(&aside, also, stranded, &restored))
        return 1;
    e = GetLastError();
    if (stranded[0]) {
        error_box(IDS_ERR_RENAME, stranded);
        SetLastError(e);
    }
    if (restored || stranded[0]) {
        moved_len = 0;              /* these may be the only copies */
        error_box(IDS_ERR_FLUSH, aside.names);
        cancel = 1;
        SetLastError(e);
    }
    return 0;
}

/* put_file, which tells the user if the old file is left under another name */
static int replace(const char *from, const char *dst, int moved)
{
    char stranded[MAX_PATH];
    DWORD e;
    if (!put_room(&aside, dst) && !settle_put(0))
        return 0;
    if (put_file(&aside, from, dst, moved, stranded))
        return 1;
    e = GetLastError();
    if (stranded[0])
        error_box(IDS_ERR_RENAME, stranded);
    SetLastError(e);
    return 0;
}

static int copied(const char *path, int move)
{
    DWORD n = (DWORD)lstrlenA(path) + 1;
    if (!move)
        return DONE;
    if (moved_len + n > moved_size) {
        char *p = xrealloc(moved_list, moved_size * 2 + 4096);
        if (!p) {
            remove_error = ERROR_NOT_ENOUGH_MEMORY;
            return NOT_REMOVED;
        }
        moved_list = p;
        moved_size = moved_size * 2 + 4096;
    }
    lstrcpyA(moved_list + moved_len, path);
    moved_len += n;
    return DONE;
}

/* Deletes those from one offset of the list to another, an item of the
 * panel; result is what became of its copy */
static int remove_moved(DWORD from, DWORD to, int result)
{
    const char *p = moved_list + from;
    DWORD copy_error = GetLastError();

    for (; p < moved_list + to && !cancel; p += lstrlenA(p) + 1) {
        progress(str(IDS_DELETING), p);
        if (!cancel && !remove_entry(p, GetFileAttributesA(p)) && result < NOT_REMOVED) {
            remove_error = GetLastError();
            result = NOT_REMOVED;
        }
    }
    SetLastError(copy_error);
    return result;
}

/* The whole of in to out, 0 with the error if not or if the user stops it */
static int copy_data(HANDLE in, HANDLE out, const char *src)
{
    static char *buf;
    DWORD n, w;
    FILETIME m;

    if (!buf && !(buf = VirtualAlloc(0, 65536, MEM_COMMIT, PAGE_READWRITE)))
        return 0;
    for (;;) {
        if (!ReadFile(in, buf, 65536, &n, 0))
            return 0;
        if (!n)
            break;
        if (!WriteFile(out, buf, n, &w, 0))
            return 0;
        if (w != n) {
            SetLastError(ERROR_DISK_FULL);
            return 0;
        }
        if (n == 65536)
            progress(str(IDS_COPYING), src);
        if (cancel)
            return 0;
    }
    if (GetFileTime(in, NULL, NULL, &m))    /* a copy is made now, as CopyFile's */
        SetFileTime(out, NULL, NULL, &m);
    return 1;
}

/* A file that exists is replaced only by a complete copy, made next to it */
static int copy_once(const char *src, const char *dst, int move)
{
    char temp[MAX_PATH];
    const char *target = dst;
    HANDLE in, out;
    DWORD e, attr = GetFileAttributesA(dst);
    int ok, exists = attr != 0xFFFFFFFF;

    if (exists && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        SetLastError(ERROR_ALREADY_EXISTS);
        return FAILED;
    }
    if (exists && !may_replace(dst))
        return cancel ? FAILED : SKIPPED;
    progress(str(IDS_COPYING), src);
    in = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                     FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (in == INVALID_HANDLE_VALUE)
        return FAILED;
    if (exists) {
        /* refused if a program uses dst, or if it is src by another path */
        out = CreateFileA(dst, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
        if (out != INVALID_HANDLE_VALUE) {
            CloseHandle(out);
            out = INVALID_HANDLE_VALUE;
            if (temp_beside(temp, dst)) {
                target = temp;
                out = CreateFileA(temp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, 0);
            }
        }
    } else
        out = CreateFileA(dst, GENERIC_WRITE, 0, 0, CREATE_NEW,
                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, 0);
    ok = out != INVALID_HANDLE_VALUE && copy_data(in, out, src);
    e = GetLastError();
    if (out != INVALID_HANDLE_VALUE && !CloseHandle(out) && ok) {
        ok = 0;
        e = GetLastError();
    }
    if (ok && exists && !replace(temp, dst, 0)) {
        ok = 0;
        e = GetLastError();
    }
    CloseHandle(in);
    if (!ok) {
        /* ours: the temporary file, or dst if we made it */
        if (target == temp || out != INVALID_HANDLE_VALUE)
            DeleteFileA(target);
        SetLastError(e);
        return FAILED;
    }
    attr = GetFileAttributesA(src);
    if (attr != 0xFFFFFFFF)
        SetFileAttributesA(dst, attr);
    return copied(src, move);
}

/* Once more if the disk was full with the old files that wait for a flush */
static int copy_file(const char *src, const char *dst, int move)
{
    int r = copy_once(src, dst, move);
    if (r == FAILED && !cancel && settle_helps(&aside, GetLastError()) && settle_put(0))
        r = copy_once(src, dst, move);
    return r;
}

/* Copies a file or a folder. For a move it notes each source file that has
 * its copy and each folder with nothing else in it: not what was skipped,
 * failed or not seen, nor a folder above that. */
static int copy_tree(const char *src, const char *dst, int move)
{
    char mask[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD e, there, attr = GetFileAttributesA(src);
    int result = DONE;

    if (attr == 0xFFFFFFFF)
        return FAILED;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
        return copy_file(src, dst, move);
    progress(str(IDS_COPYING), src);
    if (!CreateDirectoryA(dst, 0)) {
        e = GetLastError();
        there = GetFileAttributesA(dst);
        if (there == 0xFFFFFFFF || !(there & FILE_ATTRIBUTE_DIRECTORY)) {
            SetLastError(e);
            return FAILED;
        }
    }
    if (!join(mask, src, "*.*"))
        return FAILED;
    h = FindFirstFileA(mask, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            int r = FAILED;
            if (is_dots(fd.cFileName))
                continue;
            if (join(s, src, fd.cFileName) && join(d, dst, fd.cFileName)) {
                r = copy_tree(s, d, move);
                if (r == FAILED && !cancel)
                    error_box(IDS_ERR_COPY, s);
            }
            if (r > result)
                result = r;
        } while (!cancel && FindNextFileA(h, &fd));
        e = GetLastError();
        FindClose(h);
    } else
        e = GetLastError() == ERROR_FILE_NOT_FOUND ? ERROR_NO_MORE_FILES : GetLastError();
    if (cancel)
        return FAILED;
    if (e != ERROR_NO_MORE_FILES) {     /* the rest of the folder was not read */
        SetLastError(e);
        return FAILED;
    }
    if (result != FAILED)
        SetFileAttributesA(dst, attr);
    return result == DONE ? copied(src, move) : result;
}

static int delete_tree(const char *path)
{
    char mask[MAX_PATH], s[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD attr = GetFileAttributesA(path);
    int ok = 1;

    if (attr == 0xFFFFFFFF)
        return 0;
    progress(str(IDS_DELETING), path);
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
        return remove_entry(path, attr);
    if (!join(mask, path, "*.*"))
        return 0;
    h = FindFirstFileA(mask, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (is_dots(fd.cFileName))
                continue;
            if (!join(s, path, fd.cFileName) || !delete_tree(s)) {
                ok = 0;
                break;
            }
        } while (!cancel && FindNextFileA(h, &fd));
        FindClose(h);
    }
    return ok && !cancel && remove_entry(path, attr);
}

/* Is b inside a (or a itself)? */
static int inside(const char *a, const char *b)
{
    int l = lstrlenA(a);
    char t[MAX_PATH];
    if (lstrlenA(b) < l)
        return 0;
    lcopy(t, b, l + 1);
    return !lstrcmpiA(t, a) && (b[l] == 0 || b[l] == '\\' || a[l - 1] == '\\');
}

/* Indexes of the marked entries, or of the current one: *n of them in a
 * list to be freed; NULL if there are none */
static int *selection(PANEL *p, int *n)
{
    int *list = xalloc((p->n + 1) * sizeof(int)), i;
    *n = 0;
    if (!list)
        return 0;
    for (i = 0; i < p->n; i++)
        if (p->e[i].mark)
            list[(*n)++] = i;
    if (!*n && p->cur < p->n && !ISUP(p, p->cur))
        list[(*n)++] = p->cur;
    if (*n)
        return list;
    HeapFree(heap, 0, list);
    return 0;
}

static void begin_op(void)
{
    busy = 1;
    cancel = 0;
    overwrite = 0;
    remove_error = 0;
}

static void end_op(void)
{
    busy = 0;
    status[0] = 0;
    reload_both();
    redraw();
}

/* What became of the item s of the panel: its mark goes, or the user is told */
static void item_result(ENTRY *e, const char *s, int r, int move)
{
    if (r == DONE)
        e->mark = 0;
    else if (r == NOT_REMOVED) {
        SetLastError(remove_error);
        error_box(IDS_ERR_DELETE, s);
        remove_error = 0;
    } else if (r == FAILED && !cancel)
        error_box(move ? IDS_ERR_MOVE : IDS_ERR_COPY, s);
}

/* F5 / F6 */
static void copy_move_list(int move, const int *list, int n)
{
    PANEL *p = &panel[active];
    char dest[MAX_PATH], b[MAX_PATH + 256], s[MAX_PATH], d[MAX_PATH];
    DWORD da, start, *ends;         /* per item: where its part of moved_list ends */
    int i, into, done;

    if (n == 1)
        wsprintfA(b, str(move ? IDS_MOVE_ONE : IDS_COPY_ONE), NAME(p, list[0]));
    else
        wsprintfA(b, str(move ? IDS_MOVE_MANY : IDS_COPY_MANY), n);
    lcopy(d, panel[!active].path, MAX_PATH);
    if (!input_box(str(move ? IDS_MOVE : IDS_COPY), b, d, MAX_PATH) || !typed_path(p, d, dest))
        return;
    da = GetFileAttributesA(dest);
    into = da != 0xFFFFFFFF && (da & FILE_ATTRIBUTE_DIRECTORY);
    if (!into && n > 1) {
        if (!CreateDirectoryA(dest, 0)) {
            error_box(IDS_ERR_MKDIR, dest);
            return;
        }
        into = 1;
    }
    if (!(ends = xalloc(n * sizeof *ends)))
        return;
    begin_op();
    moved_len = 0;
    for (i = 0; i < n && !cancel; i++) {
        ENTRY *e = &p->e[list[i]];
        int r;
        ends[i] = start = moved_len;
        if (!join(s, p->path, NAME(p, list[i])))
            continue;
        if (!into)
            lcopy(d, dest, MAX_PATH);
        else if (!join(d, dest, NAME(p, list[i])))
            continue;
        if (!lstrcmpiA(s, d))
            continue;
        if (inside(s, d)) {
            wsprintfA(b, str(IDS_INTO_ITSELF), s);
            ask(b, MB_OK | MB_ICONEXCLAMATION);
            continue;
        }
        if (move) {
            int other_drive = lupper(s[0]) != lupper(d[0]);
            DWORD ta = GetFileAttributesA(d);
            progress(str(IDS_MOVING), s);
            if (!other_drive && ta != 0xFFFFFFFF && !((ta | e->attr) & FILE_ATTRIBUTE_DIRECTORY)) {
                if (!may_replace(d))
                    continue;
                r = replace(s, d, 1) ? DONE : FAILED;
            } else if (MoveFileA(s, d))
                r = DONE;
            else if (other_drive) {
                r = copy_tree(s, d, 1);
                if (cancel && moved_len)
                    moved_len = start;      /* all of this one stay */
                ends[i] = moved_len;
                if (r == DONE)
                    continue;       /* not yet: the sources go in the end */
            } else
                r = FAILED;
        } else
            r = copy_tree(s, d, 0);
        item_result(e, s, r, move);
    }
    done = i;
    /* one flush for all of them; if it fails, every source stays */
    if (!into || !join(d, dest, "."))
        lcopy(d, dest, MAX_PATH);
    if (!settle_put(moved_len ? d : 0) && moved_len) {
        if (!cancel)
            error_box(IDS_ERR_MOVE, dest);
        moved_len = 0;
    } else if (moved_len) {
        cancel = 0;                 /* the items before Esc are whole */
        for (i = 0, start = 0; i < done && !cancel; start = ends[i++])
            if (ends[i] > start && join(s, p->path, NAME(p, list[i]))) {
                int r = remove_moved(start, ends[i], DONE);
                if (r == DONE && GetFileAttributesA(s) != 0xFFFFFFFF)
                    r = SKIPPED;            /* some of it was, or failed */
                item_result(&p->e[list[i]], s, r, 1);
            }
    }
    HeapFree(heap, 0, ends);
    end_op();
}

static void copy_move(int move)
{
    int n, *list = selection(&panel[active], &n);
    if (!list)
        return;
    copy_move_list(move, list, n);
    HeapFree(heap, 0, list);
}

/* F8 / Del */
static void delete_sel(void)
{
    PANEL *p = &panel[active];
    char b[MAX_PATH + 256], s[MAX_PATH];
    int n, i, *list = selection(p, &n);

    if (!list)
        return;
    if (n == 1)
        wsprintfA(b, str(ISDIR(p, list[0]) ? IDS_DEL_DIR : IDS_DEL_FILE), NAME(p, list[0]));
    else
        wsprintfA(b, str(IDS_DEL_MANY), n);
    if (ask(b, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
        begin_op();
        for (i = 0; i < n && !cancel; i++)
            if (join(s, p->path, NAME(p, list[i])) && !delete_tree(s) && !cancel)
                error_box(IDS_ERR_DELETE, s);
        end_op();
    }
    HeapFree(heap, 0, list);
}

/* F7 */
static void make_dir(void)
{
    PANEL *p = &panel[active];
    char name[MAX_PATH], path[MAX_PATH];
    name[0] = 0;
    if (!input_box(str(IDS_NEWDIR), str(IDS_NEWDIR_PROMPT), name, MAX_PATH))
        return;
    if (!join(path, p->path, name) || !CreateDirectoryA(path, 0)) {
        error_box(IDS_ERR_MKDIR, name);
        return;
    }
    load_dir(p, base_name(name));
    fix_scroll(p);
    redraw();
}

/* F2 / Shift+F6 */
static void rename_cur(void)
{
    PANEL *p = &panel[active];
    char name[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    if (p->cur >= p->n || ISUP(p, p->cur))
        return;
    lcopy(name, NAME(p, p->cur), MAX_PATH);
    if (!input_box(str(IDS_RENAME), str(IDS_RENAME_PROMPT), name, MAX_PATH))
        return;
    if (!join(s, p->path, NAME(p, p->cur)) || !join(d, p->path, name))
        return;
    if (!MoveFileA(s, d)) {
        error_box(IDS_ERR_RENAME, s);
        return;
    }
    load_dir(p, name);
    reload(&panel[!active]);
    fix_scroll(p);
    redraw();
}

/* ---- navigation ---- */

static void enter(void)
{
    PANEL *p = &panel[active];
    char np[MAX_PATH], child[MAX_PATH];
    if (p->cur >= p->n)
        return;
    if (ISUP(p, p->cur)) {
        lcopy(np, p->path, MAX_PATH);
        lcopy(child, base_name(np), MAX_PATH);
        *(char *)base_name(np) = 0;
        set_path(p, np, child);
    } else if (ISDIR(p, p->cur)) {
        if (join(np, p->path, NAME(p, p->cur)) && !set_path(p, np, 0))
            error_box(IDS_ERR_OPENDIR, np);
    } else
        open_file(p->path, NAME(p, p->cur), "open");
    fix_scroll(p);
    moved();
}

static void go_up(void)
{
    PANEL *p = &panel[active];
    if (is_root(p->path))
        return;
    p->cur = 0;
    if (p->n && ISUP(p, 0))
        enter();
}

static void toggle_mark(PANEL *p, int i)
{
    DWORD kb;
    if (i >= p->n || ISUP(p, i))
        return;
    kb = ISDIR(p, i) ? 0 : (p->e[i].size + 1023) >> 10;
    p->e[i].mark ^= 1;
    if (p->e[i].mark)
        p->nmarked++, p->marked_kb += kb;
    else
        p->nmarked--, p->marked_kb -= kb;
}

static void change_drive(int k, int letter)
{
    char np[4] = { (char)lupper(letter), ':', '\\', 0 };
    char cur[MAX_PATH], key[2] = { 0, 0 };
    if (np[0] < 'A' || np[0] > 'Z' || !(drives_mask & (1u << (np[0] - 'A'))))
        return;
    /* back to the folder this panel last had on that drive */
    key[0] = panel[k].path[0];
    WritePrivateProfileStringA("Drives", key, panel[k].path, ini);
    key[0] = np[0];
    GetPrivateProfileStringA("Drives", key, np, cur, MAX_PATH, ini);
    if (!set_path(&panel[k], cur, 0) && !set_path(&panel[k], np, 0))
        error_box(IDS_ERR_DRIVE, np);
    active = k;
    fix_scroll(&panel[k]);
    moved();
}

static void move_cursor(int to)
{
    PANEL *p = &panel[active];
    p->cur = to;
    fix_scroll(p);
    redraw();
}

static void show_help(void)
{
    ask(str(IDS_HELP), MB_OK | MB_ICONINFORMATION);
}

static void fkey(int k)
{
    PANEL *p = &panel[active];
    switch (k) {
    case 1: show_help(); break;
    case 2: rename_cur(); break;
    case 3:
    case 4:
        if (p->cur < p->n && !ISDIR(p, p->cur))
            open_file(p->path, NAME(p, p->cur), k == 3 ? "view" : "edit");
        break;
    case 5: copy_move(0); break;
    case 6: copy_move(1); break;
    case 7: make_dir(); break;
    case 8: delete_sel(); break;
    case 9: {
        char line[MAX_PATH * 2], prog[MAX_PATH];
        if (GetFileAttributesA(ini) == 0xFFFFFFFF)
            WritePrivateProfileStringA("Open", "txt", "NOTEPAD.EXE", ini);
        GetPrivateProfileStringA("Programs", "edit", "NOTEPAD.EXE", prog, MAX_PATH, ini);
        subst(line, prog, ini);
        if (!run(line, 0))
            error_box(IDS_ERR_START, line);
        break;
    }
    case 10: DestroyWindow(hwnd); break;
    }
}

static void click(int x, int y, int dbl, int right)
{
    POINT pt = { x, y };
    int k, row;
    for (k = 0; k < 2; k++) {
        PANEL *p = &panel[k];
        if (PtInRect(&p->drives, pt)) {
            int d, dx = p->drives.left;
            for (d = 0; d < 26; d++) {
                if (!(drives_mask & (1u << d)))
                    continue;
                if (x >= dx && x < dx + cw * 3) {
                    change_drive(k, 'A' + d);
                    return;
                }
                dx += cw * 3 + 2;
            }
            return;
        }
        if (PtInRect(&p->head, pt) || PtInRect(&p->foot, pt)) {
            active = k;
            moved();
            return;
        }
    }
    if (PtInRect(&keys_rc, pt)) {
        int w = (keys_rc.right - keys_rc.left) / 10;
        k = (x - keys_rc.left) / w;
        fkey(k > 9 ? 10 : k + 1);
        return;
    }
    for (k = 0; k < 2 && !PtInRect(&panel[k].list, pt); k++)
        ;
    if (k == 2)
        return;
    row = panel[k].top + (y - panel[k].list.top) / lh;
    active = k;
    if (row < panel[k].n) {
        panel[k].cur = row;
        if (right)
            toggle_mark(&panel[k], row);
        else if (dbl) {
            fix_scroll(&panel[k]);
            enter();
            return;
        }
    }
    fix_scroll(&panel[k]);
    moved();
}

static void key(WPARAM vk)
{
    PANEL *p = &panel[active];
    int ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    int rows = list_rows(p);

    if (drive_mode >= 0) {
        if (vk == VK_ESCAPE) {
            drive_mode = -1;
            status[0] = 0;
            redraw();
        }
        return;   /* the letter comes as WM_CHAR */
    }
    switch (vk) {
    case VK_UP: move_cursor(p->cur - 1); break;
    case VK_DOWN: move_cursor(p->cur + 1); break;
    case VK_PRIOR: move_cursor(p->cur - rows + 1); break;
    case VK_NEXT: move_cursor(p->cur + rows - 1); break;
    case VK_HOME: if (!cmd[0]) move_cursor(0); break;
    case VK_END: if (!cmd[0]) move_cursor(p->n - 1); break;
    case VK_TAB:
        active = !active;
        moved();
        break;
    case VK_RETURN:
        if (ctrl) {
            if (p->cur < p->n && !ISUP(p, p->cur) &&
                lstrlenA(cmd) + lstrlenA(NAME(p, p->cur)) + 4 < MAX_PATH) {
                int q = 0;
                const char *n = NAME(p, p->cur);
                for (; *n; n++)
                    if (*n == ' ')
                        q = 1;
                wsprintfA(cmd + lstrlenA(cmd), q ? "\"%s\" " : "%s ", NAME(p, p->cur));
                redraw();
            }
        } else if (cmd[0])
            run_command();
        else
            enter();
        break;
    case VK_BACK:
        if (cmd[0]) {
            cmd[lstrlenA(cmd) - 1] = 0;
            redraw();
        } else
            go_up();
        break;
    case VK_ESCAPE:
        if (cmd[0]) {
            cmd[0] = 0;
            redraw();
        }
        break;
    case VK_INSERT:
        toggle_mark(p, p->cur);
        move_cursor(p->cur + 1);
        break;
    case VK_DELETE:
        if (!cmd[0])
            delete_sel();
        break;
    case 'R':
        if (ctrl) {
            reload_both();
            drives_mask = GetLogicalDrives();
            redraw();
        }
        break;
    default:
        if (vk >= VK_F1 && vk <= VK_F10) {
            if (vk == VK_F6 && shift)
                rename_cur();
            else
                fkey((int)(vk - VK_F1) + 1);
        }
    }
}

static void chr(WPARAM c)
{
    PANEL *p = &panel[active];
    int l = lstrlenA(cmd);
    if (drive_mode >= 0) {
        int k = drive_mode;
        drive_mode = -1;
        status[0] = 0;
        change_drive(k, (int)c);
        redraw();
        return;
    }
    if (c < 32 || c == 127)
        return;
    if (c == ' ' && !l) {
        toggle_mark(p, p->cur);
        move_cursor(p->cur + 1);
        return;
    }
    if (l < MAX_PATH - 1) {
        cmd[l] = (char)c;
        cmd[l + 1] = 0;
        redraw();
    }
}

static void save_state(void)
{
    char b[4];
    WritePrivateProfileStringA("Panels", "left", panel[0].path, ini);
    WritePrivateProfileStringA("Panels", "right", panel[1].path, ini);
    wsprintfA(b, "%d", active);
    WritePrivateProfileStringA("Panels", "active", b, ini);
}

static LRESULT CALLBACK wnd_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (busy) {
        /* during a copy or delete: paint only, keys go to progress() */
        switch (msg) {
        case WM_KEYDOWN: case WM_CHAR: case WM_SYSKEYDOWN: case WM_SYSCHAR:
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN:
        case WM_MOUSEWHEEL:
            return 0;
        case WM_CLOSE:
            cancel = 1;
            return 0;
        }
    }
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint(dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_SIZE:
        layout(LOWORD(lp), HIWORD(lp));
        redraw();
        return 0;
    case WM_KEYDOWN:
        key(wp);
        return 0;
    case WM_CHAR:
        chr(wp);
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_F10) {
            fkey(10);
            return 0;
        }
        if ((wp == VK_F1 || wp == VK_F2) && (lp & (1 << 29))) {
            drive_mode = wp == VK_F2;
            drives_mask = GetLogicalDrives();
            lcopy(status, str(drive_mode ? IDS_DRIVE_RIGHT : IDS_DRIVE_LEFT), sizeof status);
            redraw();
            return 0;
        }
        if (wp == 'X' && (lp & (1 << 29))) {
            DestroyWindow(w);
            return 0;
        }
        break;
    case WM_SYSCHAR:
        if (lupper((int)wp) == 'X')
            return 0;
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
        click((short)LOWORD(lp), (short)HIWORD(lp), msg == WM_LBUTTONDBLCLK,
              msg == WM_RBUTTONDOWN);
        return 0;
    case WM_MOUSEWHEEL: {
        PANEL *p = &panel[active];
        int d = (short)HIWORD(wp) > 0 ? -3 : 3;
        p->top += d;
        if (p->top > p->n - list_rows(p))
            p->top = p->n - list_rows(p);
        if (p->top < 0)
            p->top = 0;
        if (p->cur < p->top)
            p->cur = p->top;
        if (p->cur >= p->top + list_rows(p))
            p->cur = p->top + list_rows(p) - 1;
        redraw();
        return 0;
    }
    case WM_DEVICECHANGE:               /* a disk came or went */
        if (!busy && IsWindowEnabled(w))
            reload_both();              /* a panel may show the files of one that is gone, or of another card */
        drives_mask = GetLogicalDrives();
        moved();
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && fresh) {
            fresh = 0;                  /* the first time: read a moment ago */
            break;
        }
        if (LOWORD(wp) != WA_INACTIVE && !busy) {
            /* files may have changed while another program ran */
            reload_both();
            drives_mask = GetLogicalDrives();
            redraw();
        }
        break;
    case WM_DESTROY:
        save_state();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

static void init_font(void)
{
    HDC dc = GetDC(0);
    static const UINT ids[] = { IDS_UP, IDS_DIR, IDS_SIZE_HUGE };
    static const SYSTEMTIME wide = { 2000, 12, 4, 28, 22, 58, 0, 0 };
    TEXTMETRICA tm;
    HGDIOBJ old;
    char b[32];
    int k;
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!font)
        font = (HFONT)GetStockObject(SYSTEM_FONT);
    old = SelectObject(dc, font);
    GetTextMetricsA(dc, &tm);
    lh = tm.tmHeight + 2;
    cw = tm.tmAveCharWidth ? tm.tmAveCharWidth : 7;
    /* the size column fits the widest of its texts in this language */
    fmt_size(b, 0xFFFFFFFE);
    size_w = text_width(dc, b);
    for (k = 0; k < 4; k++) {
        int w = text_width(dc, k < 3 ? str(ids[k]) : "99999999");
        if (w > size_w)
            size_w = w;
    }
    size_w += cw;
    fmt_systime(b, &wide);
    date_w = text_width(dc, b) + cw;
    SelectObject(dc, old);
    ReleaseDC(0, dc);
}

/* First argument: start folder of the left panel */
static void start_arg(char *out)
{
    const char *c = GetCommandLineA();
    char *o = out;
    if (*c == '"') {
        for (c++; *c && *c != '"'; c++)
            ;
        if (*c)
            c++;
    } else
        while (*c && *c != ' ')
            c++;
    while (*c == ' ')
        c++;
    if (*c == '"')
        c++;
    while (*c && *c != '"' && o < out + MAX_PATH - 1)
        *o++ = *c++;
    while (o > out && o[-1] == ' ')
        o--;
    *o = 0;
}

void __stdcall start(void)
{
    WNDCLASSA wc;
    MSG m;
    char b[MAX_PATH], arg[MAX_PATH];
    int k, x, y, w, h;

    inst = GetModuleHandleA(0);
    heap = GetProcessHeap();
    GetModuleFileNameA(0, ini, MAX_PATH);
    *(char *)base_name(ini) = 0;
    lstrcatA(ini, "FM.INI");
    drives_mask = GetLogicalDrives();
    init_font();

    memset(&wc, 0, sizeof wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(IDI_FM));
    wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "FMMain";
    RegisterClassA(&wc);
    wc.style = 0;
    wc.hIcon = NULL;
    wc.lpfnWndProc = ib_proc;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "FMInput";
    RegisterClassA(&wc);

    GetCurrentDirectoryA(MAX_PATH, b);
    for (k = 0; k < 2; k++) {
        char p[MAX_PATH];
        GetPrivateProfileStringA("Panels", k ? "right" : "left", b, p, MAX_PATH, ini);
        if (!set_path(&panel[k], p, 0) && !set_path(&panel[k], b, 0))
            set_path(&panel[k], "C:\\", 0);
    }
    start_arg(arg);
    if (arg[0])
        set_path(&panel[0], arg, 0);
    active = GetPrivateProfileIntA("Panels", "active", 0, ini) & 1;
    if (arg[0])
        active = 0;

    w = cw * 110;
    h = lh * 32;
    if (w > GetSystemMetrics(SM_CXSCREEN))
        w = GetSystemMetrics(SM_CXSCREEN);
    if (h > GetSystemMetrics(SM_CYSCREEN) - 32)
        h = GetSystemMetrics(SM_CYSCREEN) - 32;
    x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    y = (GetSystemMetrics(SM_CYSCREEN) - h) / 3;
    hwnd = CreateWindowExA(0, "FMMain", "FM", WS_OVERLAPPEDWINDOW,
                           x, y, w, h, 0, 0, inst, 0);
    if (!hwnd)
        ExitProcess(1);
    set_title();
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    while (GetMessageA(&m, 0, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess((UINT)m.wParam);
}
