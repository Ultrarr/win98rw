/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08c: how long USER32 operations hold the others up. Each one runs first
 * alone, then next to a peer process that counts and a high-priority thread
 * that sleeps 10 ms at a time, as in CALLGAP. Run through scripts/wndgap.sh. */
#include <windows.h>

struct shared { volatile DWORD ready, stop, active, seen, rounds, gap, last; };
static struct shared *s;
static volatile DWORD quit, ticks, late;

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[200];
        wsprintfA(line, "WNDGAP FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static DWORD since(DWORD now, DWORD last) { return (LONG)(now - last) > 0 ? now - last : 0; }

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = GetTickCount();
        if (!s->active)
            continue;
        DWORD gap = since(now, s->last);
        if (gap > s->gap)
            s->gap = gap;
        s->last = now;
        ++s->rounds;
        s->seen = 1;
    }
}

static DWORD WINAPI ticker(void *arg)
{
    (void)arg;
    while (!quit) {
        DWORD t = GetTickCount();
        Sleep(10);
        DWORD dt = since(GetTickCount(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

/* ---------------------------------------------------------- operations */

#define TEXT_N 30000                /* what fits an EDIT control on both systems */
#define BUF_N (256 * 1024)
#define KIDS 100
#define ITEMS 1000

static HINSTANCE inst;
static HWND top, edit, list, many, kid[KIDS];
static char *text, *buf;
static HMENU menu;
static HDC dc;

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER)
        return (LRESULT)(wp + 1);
    return DefWindowProcA(h, m, wp, lp);
}

static BOOL CALLBACK each(HWND h, LPARAM lp)
{
    (void)h;
    ++*(int *)lp;
    return TRUE;
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static HWND make(const char *cls, DWORD style, int x, int y, int cx, int cy, HWND p)
{
    HWND h = CreateWindowExA(0, cls, "Text", style, x, y, cx, cy, p, NULL, inst, NULL);
    check(h != NULL, cls);
    return h;
}

/* every operation leaves things as the next one of its kind needs them */
static int edit_set(void) { return SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)text) == TRUE; }
static int edit_show(void) { return InvalidateRect(edit, NULL, TRUE) && UpdateWindow(edit); }
static int edit_wrap(void)
{
    MoveWindow(edit, 0, 0, 250, 200, TRUE);
    int n = (int)SendMessageA(edit, EM_GETLINECOUNT, 0, 0);
    MoveWindow(edit, 0, 0, 300, 200, TRUE);
    return n > 100;
}
static int edit_type(void)
{
    SendMessageA(edit, EM_SETSEL, 15000, 15000);
    for (int i = 0; i < 20; i++) {
        SendMessageA(edit, WM_CHAR, 'x', 1);
        UpdateWindow(edit);
    }
    return SendMessageA(edit, WM_GETTEXTLENGTH, 0, 0) == TEXT_N + 20;
}
static int edit_get(void) { return SendMessageA(edit, WM_GETTEXT, 40000, (LPARAM)buf) == TEXT_N + 20; }

static int list_add(void)
{
    char t[32];
    for (int i = 0; i < ITEMS; i++) {
        wsprintfA(t, "File number %04d.txt", (i * 377) % ITEMS);
        SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)t);
    }
    return SendMessageA(list, LB_GETCOUNT, 0, 0) == ITEMS;
}
static int list_find(void) { return SendMessageA(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM)"File number z") == LB_ERR; }
static int list_find_many(void)
{
    char t[32];
    int ok = 1;
    for (int i = 0; i < 50; i++) {
        wsprintfA(t, "File number %04d.txt", i * 19);
        ok &= SendMessageA(list, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)t) == i * 19;
    }
    return ok;
}
static int list_scroll(void)
{
    for (int i = 0; i < 20; i++) {
        SendMessageA(list, LB_SETTOPINDEX, (WPARAM)(i * 40), 0);
        UpdateWindow(list);
    }
    return 1;
}
static int list_reset(void)
{
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    return SendMessageA(list, LB_GETCOUNT, 0, 0) == 0;
}

static int text_calc(void)
{
    RECT r = { 0, 0, 300, 0 };
    return DrawTextA(dc, text, TEXT_N, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX) > 0;
}
static int text_draw(void)
{
    RECT r = { 0, 0, 300, 200 };
    return DrawTextA(dc, text, 2000, &r, DT_WORDBREAK | DT_NOPREFIX) > 0;
}

static int kids_make(void)
{
    many = make("WndGap", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 600, 420, top);
    for (int i = 0; i < KIDS; i++)
        kid[i] = make(i & 1 ? "BUTTON" : "EDIT", WS_CHILD | WS_VISIBLE | WS_BORDER, i % 10 * 60, i / 10 * 40, 56, 24, many);
    return 1;
}
static int kids_show(void)
{
    ShowWindow(many, SW_SHOWNA);
    return RedrawWindow(many, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}
static int kids_move(void) { return SetWindowPos(many, NULL, 20, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
static int kids_place(void)
{
    HDWP d = BeginDeferWindowPos(KIDS);
    for (int i = 0; d && i < KIDS; i++)
        d = DeferWindowPos(d, kid[i], NULL, i % 10 * 60 + 4, i / 10 * 40 + 4, 50, 28, SWP_NOZORDER | SWP_NOACTIVATE);
    return d && EndDeferWindowPos(d) && UpdateWindow(many);
}
static int kids_each(void)                  /* the same without a batch */
{
    int ok = 1;
    for (int i = 0; i < KIDS; i++)
        ok &= MoveWindow(kid[i], i % 10 * 60, i / 10 * 40, 56, 24, TRUE);
    return ok && UpdateWindow(many);
}
/* they only move, by a few pixels or each to the place of the one two further on, and
 * back; f: SWP_NOCOPYBITS has them painted instead */
static int kids_slide(int by, int dx, int dy, UINT f)
{
    int ok = 1;
    for (int back = 0; back < 2; back++) {
        HDWP d = BeginDeferWindowPos(KIDS);
        for (int i = 0; d && i < KIDS; i++) {
            int at = back ? i : (i + by) % KIDS;
            d = DeferWindowPos(d, kid[i], NULL, at % 10 * 60 + (back ? 0 : dx), at / 10 * 40 + (back ? 0 : dy), 0, 0,
                               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | f);
        }
        ok &= d && EndDeferWindowPos(d) && UpdateWindow(many);
    }
    return ok;
}
static int kids_shift(void) { return kids_slide(0, 4, 4, 0); }
static int kids_repaint(void) { return kids_slide(0, 4, 4, SWP_NOCOPYBITS); }
static int kids_next(void) { return kids_slide(2, 0, 0, 0); }
static int kids_shift_each(void)
{
    int ok = 1;
    for (int back = 0; back < 2; back++) {
        for (int i = 0; i < KIDS; i++)
            ok &= MoveWindow(kid[i], i % 10 * 60 + (back ? 0 : 4), i / 10 * 40 + (back ? 0 : 4), 56, 24, TRUE);
        ok &= UpdateWindow(many);
    }
    return ok;
}
static int kids_text(void)
{
    for (int i = 0; i < KIDS; i++)
        SetWindowTextA(kid[i], "Another");
    return 1;
}
static int kids_end(void) { return DestroyWindow(many); }

static int win_cover(void)
{
    /* a window over the whole screen comes and goes; the ones below paint */
    HWND h = make("WndGap", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), top);
    UpdateWindow(h);
    return DestroyWindow(h);
}
static int win_make(void)
{
    for (int i = 0; i < 20; i++) {
        HWND h = make("WndGap", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 300, 200, top);
        UpdateWindow(h);
        DestroyWindow(h);
    }
    return 1;
}
static int win_scroll(void)
{
    for (int i = 0; i < 40; i++)
        ScrollWindowEx(top, 0, -8, NULL, NULL, NULL, NULL, SW_INVALIDATE | SW_ERASE);
    return UpdateWindow(top);
}
static int win_enum(void)
{
    int n = 0;
    for (int i = 0; i < 100; i++)
        EnumWindows(each, (LPARAM)&n);
    return n > 0;
}
static int win_find(void)
{
    for (int i = 0; i < 500; i++)
        if (FindWindowA("No such class", NULL) || FindWindowA(NULL, "No such title"))
            return 0;
    return 1;
}

static int msg_send(void)
{
    LRESULT r = 0;
    for (int i = 0; i < 5000; i++)
        r += SendMessageA(top, WM_USER, 1, 0);
    return r == 10000;
}
static int msg_post(void)
{
    MSG m;
    for (int i = 0; i < 2000; i++) {
        PostMessageA(top, WM_USER, 1, 0);
        GetMessageA(&m, top, WM_USER, WM_USER);
        DispatchMessageA(&m);
    }
    return 1;
}
static int menu_make(void)
{
    char t[32];
    menu = CreatePopupMenu();
    for (int i = 0; i < 300; i++) {
        wsprintfA(t, "Command %d", i);
        AppendMenuA(menu, MF_STRING, (UINT)(100 + i), t);
    }
    return GetMenuItemCount(menu) == 300 && DestroyMenu(menu);
}

static int chars_upper(void) { return CharUpperBuffA(buf, BUF_N) == BUF_N; }
static int chars_oem(void) { return CharToOemBuffA(buf, buf, BUF_N) && OemToCharBuffA(buf, buf, BUF_N); }
static int chars_printf(void)
{
    char t[64];
    int n = 0;
    for (int i = 0; i < 3000; i++)
        n += wsprintfA(t, "%s %05d %lX", "number", i, i * 7919);
    return n > 0;
}

/* drawing calls of USER32, each kind in a loop */
static int draw_fills(void)
{
    RECT r = { 10, 10, 40, 30 };
    int ok = 1;
    for (int i = 0; i < 2000; i++)
        ok &= FillRect(dc, &r, (HBRUSH)(COLOR_BTNFACE + 1)) != 0;
    return ok;
}
static int draw_frames(void)
{
    RECT r = { 10, 10, 90, 40 };
    HBRUSH b = GetSysColorBrush(COLOR_WINDOWFRAME);
    int ok = 1;
    for (int i = 0; i < 500; i++)
        ok &= FrameRect(dc, &r, b) && InvertRect(dc, &r) && DrawFocusRect(dc, &r);
    return ok;
}
static int draw_edges(void)
{
    int ok = 1;
    for (int i = 0; i < 500; i++) {
        RECT r = { 10, 10, 90, 40 };
        ok &= DrawEdge(dc, &r, EDGE_RAISED, BF_RECT) && DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONPUSH);
    }
    return ok;
}
static int draw_labels(void)
{
    RECT r = { 10, 10, 200, 30 };
    int ok = 1;
    for (int i = 0; i < 500; i++)
        ok &= DrawTextA(dc, "A label of a control", -1, &r, DT_SINGLELINE | DT_VCENTER) > 0;
    return ok;
}
static int draw_tabs(void)
{
    int ok = 1;
    for (int i = 0; i < 300; i++)
        ok &= TabbedTextOutA(dc, 10, 10, "Name\tSize\tDate", 14, 0, NULL, 10) != 0;
    return ok;
}
static int draw_icons(void)
{
    HICON h = LoadIconA(NULL, (LPCSTR)IDI_EXCLAMATION);
    int ok = 1;
    for (int i = 0; i < 300; i++)
        ok &= DrawIcon(dc, 10, 10, h);
    return ok;
}
static int draw_states(void)
{
    int ok = 1;
    for (int i = 0; i < 200; i++)
        ok &= DrawStateA(dc, NULL, NULL, (LPARAM)"Disabled", 0, 10, 10, 0, 0, DST_TEXT | DSS_DISABLED);
    return ok;
}
static int kids_loop(void)                  /* made and destroyed, never painted */
{
    for (int i = 0; i < 200; i++)
        DestroyWindow(make("BUTTON", WS_CHILD, 0, 0, 56, 24, top));
    return 1;
}
static int win_show(void)
{
    HWND h = make("WndGap", WS_POPUP, 100, 100, 300, 200, top);
    for (int i = 0; i < 40; i++) {
        ShowWindow(h, SW_SHOWNA);
        ShowWindow(h, SW_HIDE);
    }
    return DestroyWindow(h);
}

static const struct op { const char *name; int (*fn)(void); } ops[] = {
    { "edit-set", edit_set }, { "edit-paint", edit_show }, { "edit-wrap", edit_wrap }, { "edit-type-20", edit_type },
    { "edit-get", edit_get },
    { "list-add-1000", list_add }, { "list-find", list_find }, { "list-find-50", list_find_many },
    { "list-scroll-20", list_scroll }, { "list-reset", list_reset },
    { "text-calc", text_calc }, { "text-draw", text_draw },
    { "kids-create-100", kids_make }, { "kids-show", kids_show }, { "kids-text", kids_text }, { "kids-move", kids_move },
    { "kids-defer", kids_place }, { "kids-each", kids_each }, { "kids-shift", kids_shift }, { "kids-repaint", kids_repaint }, { "kids-next", kids_next },
    { "kids-shift-each", kids_shift_each }, { "kids-destroy", kids_end },
    { "win-cover", win_cover }, { "win-create-20", win_make }, { "win-scroll-40", win_scroll }, { "win-enum-100", win_enum },
    { "win-find-1000", win_find },
    { "msg-send-5000", msg_send }, { "msg-post-2000", msg_post }, { "menu-300", menu_make },
    { "chars-upper-256k", chars_upper }, { "chars-oem-256k", chars_oem }, { "wsprintf-3000", chars_printf },
    { "draw-fill-2000", draw_fills }, { "draw-frame-500", draw_frames }, { "draw-edge-500", draw_edges },
    { "draw-label-500", draw_labels }, { "draw-tabs-300", draw_tabs }, { "draw-icon-300", draw_icons },
    { "draw-state-200", draw_states }, { "kids-loop-200", kids_loop }, { "win-show-40", win_show },
};
#define NOPS (sizeof ops / sizeof ops[0])
static DWORD alone[NOPS];

static void run(int with_peer)
{
    for (DWORD i = 0; i < NOPS; i++) {
        pump();
        Sleep(30);
        if (with_peer) {
            s->seen = 0;
            s->last = GetTickCount();
            s->active = 1;
            while (!s->seen)
                Sleep(1);
            s->rounds = s->gap = 0;
            ticks = late = 0;
        }
        DWORD t = s->last = GetTickCount();
        int ok = ops[i].fn();
        DWORD now = GetTickCount();
        s->active = 0;
        check(ok, ops[i].name);
        if (!with_peer) {
            alone[i] = since(now, t);
            continue;
        }
        DWORD tail = since(now, s->last), gap = s->gap, count = s->rounds;
        Sleep(20);
        char line[200];
        wsprintfA(line, "WNDGAP %s alone_ms=%lu ms=%lu gap_ms=%lu late_ms=%lu peer=%lu\r\n", ops[i].name, alone[i],
                  since(now, t), tail > gap ? tail : gap, late, count);
        emit(line);
    }
}

void WINAPI start(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "WndGap");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    if (lstrcmpiA(GetCommandLineA(), "WNDGAP.EXE peer") == 0) {
        peer();
        ExitProcess(0);
    }
    emit("WNDGAP start\r\n");
    inst = GetModuleHandleA(NULL);
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    check(period != NULL, "WINMM");
    ((UINT (WINAPI *)(UINT))period)(1);
    text = VirtualAlloc(NULL, TEXT_N + 1, MEM_COMMIT, PAGE_READWRITE);
    buf = VirtualAlloc(NULL, BUF_N, MEM_COMMIT, PAGE_READWRITE);
    check(text && buf, "memory");
    for (int i = 0; i < TEXT_N; i++)        /* words, and a paragraph every 300 characters */
        text[i] = i % 300 == 298 ? '\r' : i % 300 == 299 ? '\n' : i % 7 == 6 ? ' ' : (char)('a' + i % 26);
    for (int i = 0; i < BUF_N; i++)
        buf[i] = (char)(' ' + i % 90);
    WNDCLASSA wc = { .lpfnWndProc = proc, .hInstance = inst, .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1),
                     .hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW), .lpszClassName = "WndGap" };
    check(RegisterClassA(&wc) != 0, "class");
    top = make("WndGap", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 610, 440, NULL);
    edit = make("EDIT", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, 0, 0, 300, 200, top);
    SendMessageA(edit, EM_LIMITTEXT, 0, 0);
    list = make("LISTBOX", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_SORT | LBS_HASSTRINGS, 300, 0, 300, 200, top);
    dc = GetDC(top);
    for (DWORD t = GetTickCount(); GetTickCount() - t < 2000; Sleep(10))
        pump();                     /* the desktop has settled */
    run(0);
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "WNDGAP.EXE peer";
    check(CreateProcessA("C:\\WNDGAP.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "peer");
    while (!s->ready)
        Sleep(1);
    HANDLE tick = CreateThread(NULL, 0, ticker, NULL, 0, NULL);
    check(tick && SetThreadPriority(tick, THREAD_PRIORITY_TIME_CRITICAL), "ticker");
    run(1);
    s->stop = quit = 1;
    WaitForSingleObject(pi.hProcess, 5000);
    emit("WNDGAP done\r\n");
    ExitProcess(0);
}
