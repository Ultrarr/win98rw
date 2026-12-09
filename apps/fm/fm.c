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

#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL 0x020A
#endif

/* ---- no C runtime: the few helpers GCC may call ---- */

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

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

/* ---- strings from the STRINGTABLE, loaded once each ---- */

static char *strs[IDS_COUNT];

static const char *str(UINT id)
{
    char b[2048];
    int n;
    if (id >= IDS_COUNT)
        return "";
    if (strs[id])
        return strs[id];
    n = LoadStringA(GetModuleHandleA(0), id, b, sizeof b);
    if (n <= 0)
        n = wsprintfA(b, "#%u", id);    /* missing: show which one */
    if (!(strs[id] = xalloc(n + 1)))
        return "";
    lstrcpyA(strs[id], b);
    return strs[id];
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

static const char *basename(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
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
            if (fd.cFileName[0] == '.' &&
                (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2])))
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

static void text(HDC dc, const RECT *r, int x, const char *s, int len)
{
    ExtTextOutA(dc, x, r->top + 1, ETO_OPAQUE | ETO_CLIPPED, r, s, len, 0);
}

static void text_right(HDC dc, const RECT *r, const char *s)
{
    SIZE sz;
    int l = lstrlenA(s);
    GetTextExtentPoint32A(dc, s, l, &sz);
    text(dc, r, r->right - sz.cx - cw / 2, s, l);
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
        ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &r, "", 0, 0);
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
    text(dc, &c, c.left + cw / 2, NAME(p, i), lstrlenA(NAME(p, i)));
    if (!sel && i == p->cur) {
        /* cursor of the inactive panel: a frame only */
        HBRUSH br = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        FrameRect(dc, &r, br);
        DeleteObject(br);
    }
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
    text(dc, &c, c.left + cw / 2, b, lstrlenA(b));
    if (!sel && i == p->cur) {
        HBRUSH br = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        FrameRect(dc, &r, br);
        DeleteObject(br);
    }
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
        ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &rest, "", 0, 0);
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
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &r, "", 0, 0);
    for (d = 0; d < 26; d++) {
        RECT c;
        char t[2] = { (char)('A' + d), 0 };
        if (!(drives_mask & (1u << d)))
            continue;
        c.left = x, c.top = r.top + 1, c.right = x + cw * 3, c.bottom = r.bottom - 1;
        if (c.right > r.right)
            break;
        if (lupper(p->path[0]) == 'A' + d || drive_mode == k) {
            int on = lupper(p->path[0]) == 'A' + d;
            SetBkColor(dc, GetSysColor(on ? COLOR_HIGHLIGHT : COLOR_BTNFACE));
            SetTextColor(dc, GetSysColor(on ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT));
        } else {
            SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        }
        ExtTextOutA(dc, c.left + cw, c.top, ETO_OPAQUE | ETO_CLIPPED, &c, t, 1, 0);
        DrawEdge(dc, &c, drive_mode == k ? EDGE_SUNKEN : BDR_RAISEDINNER, BF_RECT);
        x += cw * 3 + 2;
    }

    /* folder */
    SetBkColor(dc, GetSysColor(act ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION));
    SetTextColor(dc, GetSysColor(act ? COLOR_CAPTIONTEXT : COLOR_INACTIVECAPTIONTEXT));
    text(dc, &p->head, p->head.left + cw / 2, p->path, lstrlenA(p->path));

    draw_list(dc, p, act);

    /* footer: marked files or the current one, free space */
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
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
    text(dc, &p->foot, p->foot.left + cw / 2, b, lstrlenA(b));
}

static void draw_bottom(HDC dc)
{
    char b[MAX_PATH * 2 + 8];
    PANEL *p = &panel[active];
    int k, w = (keys_rc.right - keys_rc.left) / 10;

    SetBkColor(dc, GetSysColor(COLOR_WINDOW));
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    if (status[0])
        lcopy(b, status, sizeof b);
    else
        wsprintfA(b, "%s>%s_", p->path, cmd);
    text(dc, &cmd_rc, cmd_rc.left + cw / 2, b, lstrlenA(b));

    for (k = 0; k < 10; k++) {
        RECT c = { keys_rc.left + k * w, keys_rc.top,
                   k == 9 ? keys_rc.right : keys_rc.left + (k + 1) * w,
                   keys_rc.bottom };
        SIZE sz;
        wsprintfA(b, "%d %s", k + 1, str(IDS_KEY1 + k));
        /* narrow screens and wide fonts (the BIOS 8x16 one) */
        GetTextExtentPoint32A(dc, b, lstrlenA(b), &sz);
        if (sz.cx + cw > c.right - c.left)
            wsprintfA(b, "%d %s", k + 1, str(IDS_KEYSHORT1 + k));
        SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        text(dc, &c, c.left + cw / 2, b, lstrlenA(b));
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

/* Shows a status line during long operations and lets Esc cancel them */
static void progress(const char *what, const char *name)
{
    MSG m;
    HDC dc;
    char f[128];
    lcopy(f, str(IDS_PROGRESS), sizeof f);
    if (lstrlenA(f) + lstrlenA(what) + lstrlenA(name) >= (int)sizeof status)
        name = basename(name);
    wsprintfA(status, f, what, name);
    dc = GetDC(hwnd);
    SelectObject(dc, font);
    draw_bottom(dc);
    ReleaseDC(hwnd, dc);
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
    SendMessageA(CreateWindowA("STATIC", prompt, WS_CHILD | WS_VISIBLE,
                               cw, lh / 2, W - 2 * cw, lh, w, 0, 0, 0),
                 WM_SETFONT, (WPARAM)font, 0);
    edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", buf,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                           cw, lh * 2, W - 2 * cw, lh + 6, w, 0, 0, 0);
    SendMessageA(edit, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(edit, EM_LIMITTEXT, len - 1, 0);
    SendMessageA(CreateWindowA("BUTTON", str(IDS_OK),
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               W - 26 * cw, lh * 4, 12 * cw, lh + 8, w,
                               (HMENU)IDOK, 0, 0),
                 WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(CreateWindowA("BUTTON", str(IDS_CANCEL),
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                               W - 13 * cw, lh * 4, 12 * cw, lh + 8, w,
                               (HMENU)IDCANCEL, 0, 0),
                 WM_SETFONT, (WPARAM)font, 0);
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

static int spawn(char *cmdline, const char *dir)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(0, cmdline, 0, 0, FALSE, 0, 0, dir, &si, &pi))
        return 0;
    CloseHandle(pi.hThread);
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

typedef LONG (WINAPI *regopen_t)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *regquery_t)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *regclose_t)(HKEY);

/* HKCR\.ext -> class -> class\shell\open\command, if ADVAPI32 is there */
static int reg_assoc(const char *ext, char *out, DWORD n)
{
    static HMODULE adv;
    static regopen_t ro;
    static regquery_t rq;
    static regclose_t rc;
    char key[MAX_PATH], cls[MAX_PATH];
    HKEY h;
    DWORD len, type;
    int ok = 0;

    if (!adv) {
        UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
        adv = LoadLibraryA("ADVAPI32.DLL");
        SetErrorMode(old);
        if (!adv)
            return 0;
        ro = (regopen_t)GetProcAddress(adv, "RegOpenKeyExA");
        rq = (regquery_t)GetProcAddress(adv, "RegQueryValueExA");
        rc = (regclose_t)GetProcAddress(adv, "RegCloseKey");
    }
    if (!ro || !rq || !rc)
        return 0;
    wsprintfA(key, ".%s", ext);
    if (ro(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &h))
        return 0;
    len = sizeof cls;
    if (!rq(h, 0, 0, &type, (BYTE *)cls, &len) && type == REG_SZ && cls[0])
        ok = 1;
    rc(h);
    if (!ok || lstrlenA(cls) > MAX_PATH - 24)
        return 0;
    wsprintfA(key, "%s\\shell\\open\\command", cls);
    if (ro(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &h))
        return 0;
    len = n;
    ok = !rq(h, 0, 0, &type, (BYTE *)out, &len) && (type == REG_SZ || type == REG_EXPAND_SZ) && out[0];
    rc(h);
    return ok;
}

/* how = "open", "view" or "edit" */
static void open_file(const char *dir, const char *name, const char *how)
{
    char path[MAX_PATH], prog[MAX_PATH], line[MAX_PATH * 2], b[MAX_PATH * 2];
    const char *ext = extension(name);

    if (!join(path, dir, name))
        return;
    if (!lstrcmpA(how, "open")) {
        if (!lstrcmpiA(ext, "exe") || !lstrcmpiA(ext, "com")) {
            wsprintfA(line, "\"%s\"", path);
            if (!spawn(line, dir))
                error_box(IDS_ERR_RUN, path);
            return;
        }
        if (!lstrcmpiA(ext, "bat") || !lstrcmpiA(ext, "pif")) {
            comspec(prog, MAX_PATH);
            wsprintfA(line, "%s /C \"%s\"", prog, path);
            if (!spawn(line, dir))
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
    if (!spawn(line, dir))
        error_box(IDS_ERR_START, line);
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
        if (d[0] && d[1] == ':')
            lcopy(np, d, MAX_PATH);
        else if (d[0] == '\\') {
            np[0] = p->path[0], np[1] = ':';
            lcopy(np + 2, d, MAX_PATH - 2);
        } else if (!lstrcmpA(d, "..")) {
            lcopy(np, p->path, MAX_PATH);
            *(char *)basename(np) = 0;
        } else if (!join(np, p->path, d))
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
    if (!spawn(line, p->path)) {
        /* DOS commands and batch files: through COMMAND.COM, window stays */
        comspec(prog, MAX_PATH);
        wsprintfA(line, "%s /K %s", prog, a);
        if (!spawn(line, p->path)) {
            error_box(IDS_ERR_RUN, a);
            return;
        }
    }
    cmd[0] = 0;
    redraw();
}

/* ---- file operations ---- */

static int overwrite;   /* 0 ask, 1 all, 2 skip existing */

static int copy_file(const char *src, const char *dst)
{
    static char *buf;
    HANDLE in, out;
    DWORD n, w, attr;
    FILETIME c, a, m;
    int ok = 1;

    if (!buf && !(buf = VirtualAlloc(0, 65536, MEM_COMMIT, PAGE_READWRITE)))
        return 0;
    attr = GetFileAttributesA(dst);
    if (attr != 0xFFFFFFFF) {
        if (!overwrite) {
            char b[MAX_PATH + 512];
            wsprintfA(b, str(IDS_EXISTS), dst);
            switch (ask(b, MB_YESNOCANCEL | MB_ICONQUESTION)) {
            case IDYES: overwrite = 1; break;
            case IDNO: overwrite = 2; break;
            default: cancel = 1; return 0;
            }
        }
        if (overwrite == 2)
            return 1;
        SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
    }
    progress(str(IDS_COPYING), src);
    in = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                     FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (in == INVALID_HANDLE_VALUE)
        return 0;
    out = CreateFileA(dst, GENERIC_WRITE, 0, 0, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, 0);
    if (out == INVALID_HANDLE_VALUE) {
        CloseHandle(in);
        return 0;
    }
    for (;;) {
        if (!ReadFile(in, buf, 65536, &n, 0)) {
            ok = 0;
            break;
        }
        if (!n)
            break;
        if (!WriteFile(out, buf, n, &w, 0) || w != n) {
            ok = 0;
            break;
        }
        if (n == 65536)
            progress(str(IDS_COPYING), src);
        if (cancel) {
            ok = 0;
            break;
        }
    }
    if (ok && GetFileTime(in, &c, &a, &m))
        SetFileTime(out, &c, &a, &m);
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) {
        DWORD e = GetLastError();
        DeleteFileA(dst);
        SetLastError(e);
        return 0;
    }
    attr = GetFileAttributesA(src);
    if (attr != 0xFFFFFFFF)
        SetFileAttributesA(dst, attr & ~FILE_ATTRIBUTE_DIRECTORY);
    return 1;
}

static int delete_tree(const char *path);

static int copy_tree(const char *src, const char *dst)
{
    char mask[MAX_PATH], s[MAX_PATH], d[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD attr = GetFileAttributesA(src);
    int ok = 1;

    if (attr == 0xFFFFFFFF)
        return 0;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
        return copy_file(src, dst);
    progress(str(IDS_COPYING), src);
    if (!CreateDirectoryA(dst, 0) && GetFileAttributesA(dst) == 0xFFFFFFFF)
        return 0;
    if (!join(mask, src, "*.*"))
        return 0;
    h = FindFirstFileA(mask, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 1;
    do {
        if (fd.cFileName[0] == '.' &&
            (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2])))
            continue;
        if (!join(s, src, fd.cFileName) || !join(d, dst, fd.cFileName)) {
            ok = 0;
            break;
        }
        if (!copy_tree(s, d)) {
            if (!cancel)
                error_box(IDS_ERR_COPY, s);
            ok = 0;
        }
    } while (!cancel && FindNextFileA(h, &fd));
    FindClose(h);
    if (ok)
        SetFileAttributesA(dst, attr);
    return ok && !cancel;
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
    if (attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
        SetFileAttributesA(path, attr & FILE_ATTRIBUTE_DIRECTORY ? FILE_ATTRIBUTE_DIRECTORY
                                                                   : FILE_ATTRIBUTE_NORMAL);
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY))
        return DeleteFileA(path);
    if (!join(mask, path, "*.*"))
        return 0;
    h = FindFirstFileA(mask, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.' &&
                (!fd.cFileName[1] || (fd.cFileName[1] == '.' && !fd.cFileName[2])))
                continue;
            if (!join(s, path, fd.cFileName) || !delete_tree(s)) {
                ok = 0;
                break;
            }
        } while (!cancel && FindNextFileA(h, &fd));
        FindClose(h);
    }
    return ok && !cancel && RemoveDirectoryA(path);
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

/* Indexes of the marked entries, or of the current one; returns the count */
static int selection(PANEL *p, int *list, int max)
{
    int i, n = 0;
    for (i = 0; i < p->n && n < max; i++)
        if (p->e[i].mark)
            list[n++] = i;
    if (!n && p->cur < p->n && !ISUP(p, p->cur))
        list[n++] = p->cur;
    return n;
}

static void begin_op(void)
{
    busy = 1;
    cancel = 0;
    overwrite = 0;
}

static void end_op(void)
{
    busy = 0;
    status[0] = 0;
    reload(&panel[0]);
    reload(&panel[1]);
    redraw();
}

static int *sel_buf(PANEL *p)
{
    return xalloc((p->n + 1) * sizeof(int));
}

/* F5 / F6 */
static void copy_move(int move)
{
    PANEL *p = &panel[active], *o = &panel[!active];
    char dest[MAX_PATH], b[MAX_PATH + 256], s[MAX_PATH], d[MAX_PATH];
    int *list = sel_buf(p), n, i, single;

    if (!list)
        return;
    n = selection(p, list, p->n);
    if (!n) {
        HeapFree(heap, 0, list);
        return;
    }
    single = n == 1;
    if (single)
        wsprintfA(b, str(move ? IDS_MOVE_ONE : IDS_COPY_ONE), NAME(p, list[0]));
    else
        wsprintfA(b, str(move ? IDS_MOVE_MANY : IDS_COPY_MANY), n);
    lcopy(dest, o->path, MAX_PATH);
    if (!input_box(str(move ? IDS_MOVE : IDS_COPY), b, dest, MAX_PATH)) {
        HeapFree(heap, 0, list);
        return;
    }
    /* relative to the panel's folder */
    if (!(dest[0] && dest[1] == ':') && dest[0] != '\\') {
        lcopy(d, dest, MAX_PATH);
        if (!join(dest, p->path, d)) {
            HeapFree(heap, 0, list);
            return;
        }
    } else if (dest[0] == '\\') {
        d[0] = p->path[0], d[1] = ':';
        lcopy(d + 2, dest, MAX_PATH - 2);
        lcopy(dest, d, MAX_PATH);
    }
    {
        DWORD da = GetFileAttributesA(dest);
        int into = da != 0xFFFFFFFF && (da & FILE_ATTRIBUTE_DIRECTORY);
        if (!into && !single) {
            if (!CreateDirectoryA(dest, 0)) {
                error_box(IDS_ERR_MKDIR, dest);
                HeapFree(heap, 0, list);
                return;
            }
            into = 1;
        }
        begin_op();
        for (i = 0; i < n && !cancel; i++) {
            const char *name = NAME(p, list[i]);
            int ok;
            if (!join(s, p->path, name))
                continue;
            if (into) {
                if (!join(d, dest, name))
                    continue;
            } else
                lcopy(d, dest, MAX_PATH);
            if (!lstrcmpiA(s, d))
                continue;
            if (inside(s, d)) {
                char q[MAX_PATH + 256];
                wsprintfA(q, str(IDS_INTO_ITSELF), s);
                ask(q, MB_OK | MB_ICONEXCLAMATION);
                continue;
            }
            if (move) {
                DWORD ta = GetFileAttributesA(d);
                progress(str(IDS_MOVING), s);
                if (ta != 0xFFFFFFFF && !(ta & FILE_ATTRIBUTE_DIRECTORY) &&
                    !(p->e[list[i]].attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    if (!overwrite) {
                        char q[MAX_PATH + 512];
                        wsprintfA(q, str(IDS_EXISTS), d);
                        switch (ask(q, MB_YESNOCANCEL | MB_ICONQUESTION)) {
                        case IDYES: overwrite = 1; break;
                        case IDNO: overwrite = 2; break;
                        default: cancel = 1; continue;
                        }
                    }
                    if (overwrite == 2)
                        continue;
                    SetFileAttributesA(d, FILE_ATTRIBUTE_NORMAL);
                    DeleteFileA(d);
                }
                ok = MoveFileA(s, d);
                if (!ok && lupper(s[0]) != lupper(d[0]))
                    ok = copy_tree(s, d) && delete_tree(s);
            } else
                ok = copy_tree(s, d);
            if (ok)
                p->e[list[i]].mark = 0;
            else if (!cancel)
                error_box(move ? IDS_ERR_MOVE : IDS_ERR_COPY, s);
        }
        end_op();
    }
    HeapFree(heap, 0, list);
}

/* F8 / Del */
static void delete_sel(void)
{
    PANEL *p = &panel[active];
    char b[MAX_PATH + 256], s[MAX_PATH];
    int *list = sel_buf(p), n, i;

    if (!list)
        return;
    n = selection(p, list, p->n);
    if (n) {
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
    load_dir(p, basename(name));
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
        lcopy(child, basename(np), MAX_PATH);
        *(char *)basename(np) = 0;
        set_path(p, np, child);
    } else if (ISDIR(p, p->cur)) {
        if (join(np, p->path, NAME(p, p->cur)) && !set_path(p, np, 0))
            error_box(IDS_ERR_OPENDIR, np);
    } else
        open_file(p->path, NAME(p, p->cur), "open");
    fix_scroll(p);
    set_title();
    redraw();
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
    char cur[MAX_PATH];
    if (np[0] < 'A' || np[0] > 'Z' || !(drives_mask & (1u << (np[0] - 'A'))))
        return;
    /* back to the folder this panel last had on that drive */
    {
        char key[2] = { panel[k].path[0], 0 };
        WritePrivateProfileStringA("Drives", key, panel[k].path, ini);
        key[0] = np[0];
        GetPrivateProfileStringA("Drives", key, np, cur, MAX_PATH, ini);
    }
    if (!set_path(&panel[k], cur, 0) && !set_path(&panel[k], np, 0))
        error_box(IDS_ERR_DRIVE, np);
    active = k;
    fix_scroll(&panel[k]);
    set_title();
    redraw();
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
        if (!spawn(line, 0))
            error_box(IDS_ERR_START, line);
        break;
    }
    case 10: DestroyWindow(hwnd); break;
    }
}

static int hit_panel(int x, int y, int *row)
{
    int k;
    for (k = 0; k < 2; k++) {
        PANEL *p = &panel[k];
        POINT pt = { x, y };
        if (PtInRect(&p->list, pt)) {
            *row = p->top + (y - p->list.top) / lh;
            return k;
        }
    }
    return -1;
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
            set_title();
            redraw();
            return;
        }
    }
    if (PtInRect(&keys_rc, pt)) {
        int w = (keys_rc.right - keys_rc.left) / 10;
        k = (x - keys_rc.left) / w;
        fkey(k > 9 ? 10 : k + 1);
        return;
    }
    k = hit_panel(x, y, &row);
    if (k < 0)
        return;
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
    set_title();
    redraw();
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
        set_title();
        redraw();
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
            reload(&panel[0]);
            reload(&panel[1]);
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
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && fresh) {
            fresh = 0;                  /* the first time: read a moment ago */
            break;
        }
        if (LOWORD(wp) != WA_INACTIVE && !busy) {
            /* files may have changed while another program ran */
            DWORD m = GetLogicalDrives();
            reload(&panel[0]);
            reload(&panel[1]);
            if (m != drives_mask)
                drives_mask = m;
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
    TEXTMETRICA tm;
    SIZE sz;
    HGDIOBJ old;
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!font)
        font = (HFONT)GetStockObject(SYSTEM_FONT);
    old = SelectObject(dc, font);
    GetTextMetricsA(dc, &tm);
    lh = tm.tmHeight + 2;
    cw = tm.tmAveCharWidth ? tm.tmAveCharWidth : 7;
    /* the size column fits the widest of its texts in this language */
    {
        static const UINT ids[] = { IDS_UP, IDS_DIR, IDS_SIZE_HUGE };
        static const SYSTEMTIME wide = { 2000, 12, 4, 28, 22, 58, 0, 0 };
        char b[32];
        int k;
        fmt_size(b, 0xFFFFFFFE);
        GetTextExtentPoint32A(dc, b, lstrlenA(b), &sz);
        size_w = sz.cx;
        GetTextExtentPoint32A(dc, "99999999", 8, &sz);
        if (sz.cx > size_w)
            size_w = sz.cx;
        for (k = 0; k < 3; k++) {
            GetTextExtentPoint32A(dc, str(ids[k]), lstrlenA(str(ids[k])), &sz);
            if (sz.cx > size_w)
                size_w = sz.cx;
        }
        size_w += cw;
        fmt_systime(b, &wide);
        GetTextExtentPoint32A(dc, b, lstrlenA(b), &sz);
        date_w = sz.cx + cw;
    }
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
    HINSTANCE inst = GetModuleHandleA(0);
    WNDCLASSA wc;
    MSG m;
    char b[MAX_PATH], arg[MAX_PATH];
    int k, x, y, w, h;

    heap = GetProcessHeap();
    GetModuleFileNameA(0, ini, MAX_PATH);
    *(char *)basename(ini) = 0;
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
