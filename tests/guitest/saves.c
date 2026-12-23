/* SPDX-License-Identifier: GPL-2.0-or-later
 * The picture under a window whose class has CS_SAVEBITS: when it is put
 * back as the window goes, and what the windows below are told to paint
 * when it is not. Every case makes a record. GUITEST compares a checksum of
 * the records of a group with the one of Windows 98 SE. SAVETEST.EXE
 * (SAVES_MAIN) is only this, for Windows 98 too, where GUITEST does not
 * load, and prints the records. */
#include "guitest.h"
#ifdef SAVES_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 109
#include "records.h"

#define N(a) ((int)(sizeof a / sizeof *a))

/* P lies at the bottom, with the child C in some cases; S is the window in
 * question, T and Q are others above P */
enum { P, C, S, T, Q, WINDOWS };
static HWND win[WINDOWS];
static int painted[WINDOWS];
static int listening;

static const char *name_of(HWND h)
{
    static const char names[WINDOWS][2] = { "P", "C", "S", "T", "Q" };
    for (int i = 0; i < WINDOWS; i++)
        if (h && win[i] == h)
            return names[i];
    return "?";
}

/* a window paints itself in another colour each time */
static COLORREF colour(int n)
{
    static const COLORREF c[] = { 0x0000FF, 0x00FF00, 0xFF0000, 0x00FFFF, 0xFF00FF, 0xFFFF00, 0x000080, 0x008000, 0x800000 };
    return c[n % N(c)];
}

static void put_rect(const RECT *r) { P4("(%d,%d,%d,%d)", r->left, r->top, r->right, r->bottom); }

static void put_region(HRGN g)
{
    static struct { RGNDATAHEADER h; RECT r[64]; } d;
    if (!GetRegionData(g, sizeof d, (RGNDATA *)&d)) {
        put("(?)");
        return;
    }
    for (DWORD i = 0; i < d.h.nCount; i++)
        put_rect(&d.r[i]);
}

static void fill(HDC dc, const RECT *r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, r, b);
    DeleteObject(b);
}

static LRESULT CALLBACK save_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (listening && (m == WM_PAINT || m == WM_NCPAINT || m == WM_ERASEBKGND)) {
        put(" ");
        put(name_of(h));
        put(m == WM_PAINT ? ".paint" : m == WM_NCPAINT ? ".frame" : ".erase");
        if (m == WM_NCPAINT && w > 1) {
            HRGN g = CreateRectRgn(0, 0, 0, 0);
            CombineRgn(g, (HRGN)w, NULL, RGN_COPY);
            put_region(g);
            DeleteObject(g);
        }
    }
    if (m == WM_PAINT) {
        PAINTSTRUCT p;
        if (listening) {
            HRGN g = CreateRectRgn(0, 0, 0, 0);
            GetUpdateRgn(h, g, FALSE);
            put_region(g);
            DeleteObject(g);
        }
        BeginPaint(h, &p);
        for (int i = 0; i < WINDOWS; i++)
            if (win[i] == h)
                fill(p.hdc, &p.rcPaint, colour(painted[i]++ + i));
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HWND make(int i, const char *cls, DWORD style, DWORD ex, int x, int y, int cx, int cy, HWND parent)
{
    painted[i] = 0;
    win[i] = CreateWindowExA(ex, cls, "", style, x, y, cx, cy, parent, NULL, GetModuleHandleA(NULL), NULL);
    return win[i];
}

/* On Windows 98 the shell paints its desktop meanwhile: that is drawing
 * under S, too. */
static void settle(void)
{
#ifdef SAVES_MAIN
    for (int i = 0; i < 3; i++) {
        pump();
        Sleep(20);
    }
#endif
    pump();
}

static void show(int i) { SetWindowPos(win[i], 0, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER); }
static void hide(int i) { SetWindowPos(win[i], 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER); }
static void move(int i, int x, int y) { SetWindowPos(win[i], 0, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER); }
static void order(int i, HWND after) { SetWindowPos(win[i], after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }

static void unmake(void)
{
    listening = 0;
    for (int i = WINDOWS - 1; i >= 0; i--) {
        if (win[i] && IsWindow(win[i]))
            DestroyWindow(win[i]);
        win[i] = NULL;
    }
    settle();
}

/* points of the screen: 100..400 is P, 150..250 S */
static int npts;
static POINT pts[8];
static COLORREF before[8];
static void look(void)
{
    static const POINT at[] = { { 160, 160 }, { 240, 160 }, { 160, 240 }, { 240, 240 }, { 200, 200 } };
    HDC dc = GetDC(NULL);
    npts = N(at);
    for (int i = 0; i < npts; i++) {
        pts[i] = at[i];
        before[i] = GetPixel(dc, at[i].x, at[i].y);
    }
    ReleaseDC(NULL, dc);
}
/* = the picture from before, else the colour */
static void put_look(void)
{
    HDC dc = GetDC(NULL);
    put(" [");
    for (int i = 0; i < npts; i++) {
        COLORREF c = GetPixel(dc, pts[i].x, pts[i].y);
        if (c == before[i])
            put("=");
        else {
            int k;
            for (k = 0; k < 9; k++)
                if (c == colour(k))
                    break;
            P1("%d", k);
        }
    }
    put("]");
    ReleaseDC(NULL, dc);
}

/* S, or how it goes, comes from the class */
static const char *cls_s;

static void make_p(DWORD style)
{
    unmake();
    make(P, "SAVEPLAIN", WS_POPUP | WS_VISIBLE | style, 0, 100, 100, 300, 300, NULL);
    settle();
}

static void draw(int i, int x, int y, int cx, int cy)
{
    HDC dc = GetDC(win[i]);
    RECT r = { x, y, x + cx, y + cy };
    fill(dc, &r, 0x808000);
    ReleaseDC(win[i], dc);
}

/* what happens while S is shown */
enum {
    NOTHING, MOVED, MOVED_BACK, SIZED, INVALID, INVALID_DONE, INVALID_BESIDE, VALID_AGAIN, DRAWN, DRAWN_BESIDE, DRAWN_EDGE,
    SCREEN_DRAWN, SCREEN_BESIDE, SCROLLED, SCROLLED_BESIDE, COVERED, COVERED_NOW, COVERED_SAVE, COVERED_BESIDE, COVERED_MOVE,
    LOWERED, LOWERED_P, UNDER_SHOWN, UNDER_HIDDEN, UNDER_MOVED, P_MOVED, P_SIZED, P_HIDDEN, P_CAPTION, P_CAPTION_BESIDE,
    P_DISABLED, HELD_DC, HELD_DC_UNUSED, S_FRAME, S_STYLE, TWICE, BLT_FROM, COMPARED,
    REGION_DC = COMPARED, TEXT_IN, PIXEL_IN, WHILES     /* these differ: docs/testing/win32.md */
};
static const char *const whiles[WHILES] = {
    "nothing", "moved", "moved away and back", "sized", "P invalid there", "P painted there", "P painted beside", "P invalid and valid",
    "P drawn on there", "P drawn on beside", "P drawn on up to it", "screen drawn on there", "screen drawn on beside",
    "P scrolled", "P scrolled beside", "covered and uncovered", "covered still", "covered by one that saves", "T shown beside",
    "T moved over it", "lowered under P, raised", "P raised, S raised", "T shown under it", "T hidden under it", "T moved under it",
    "P moved", "P sized", "P hidden", "P frame there", "P frame beside", "P disabled", "P drawn on through an old DC",
    "P old DC not used", "S frame changed", "S style set", "shown twice", "P read there", "P drawn on through a clip", "P text there",
    "P pixel there",
};

static void happens(int what)
{
    HDC dc;
    RECT r;
    switch (what) {
    case MOVED: move(S, 170, 170); break;
    case MOVED_BACK: move(S, 280, 280); settle(); move(S, 150, 150); break;
    case SIZED: SetWindowPos(win[S], 0, 0, 0, 80, 80, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER); break;
    case INVALID: SetRect(&r, 60, 60, 80, 80); InvalidateRect(win[P], &r, TRUE); return;    /* not painted yet */
    case INVALID_DONE: SetRect(&r, 60, 60, 80, 80); InvalidateRect(win[P], &r, TRUE); break;
    case INVALID_BESIDE: SetRect(&r, 200, 200, 220, 220); InvalidateRect(win[P], &r, TRUE); break;
    case VALID_AGAIN: InvalidateRect(win[P], NULL, TRUE); ValidateRect(win[P], NULL); break;
    case DRAWN: draw(P, 60, 60, 20, 20); break;
    case DRAWN_BESIDE: draw(P, 200, 200, 20, 20); break;
    case DRAWN_EDGE: draw(P, 20, 60, 30, 20); break;
    case SCREEN_DRAWN: case SCREEN_BESIDE:
        dc = GetDC(NULL);
        if (what == SCREEN_DRAWN) SetRect(&r, 160, 160, 170, 170);
        else SetRect(&r, 300, 300, 310, 310);
        fill(dc, &r, 0x808000);
        ReleaseDC(NULL, dc);
        break;
    case SCROLLED: ScrollWindow(win[P], 0, 10, NULL, NULL); break;
    case SCROLLED_BESIDE: SetRect(&r, 200, 200, 280, 280); ScrollWindow(win[P], 0, 10, &r, &r); break;
    case COVERED: make(Q, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 200, 200, 100, 100, NULL); settle(); hide(Q); break;
    case COVERED_NOW: make(Q, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 200, 200, 100, 100, NULL); break;
    case COVERED_SAVE: make(Q, "SAVEBITS", WS_POPUP | WS_VISIBLE, 0, 200, 200, 100, 100, NULL); settle(); hide(Q); break;
    case COVERED_BESIDE: make(Q, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 260, 260, 100, 100, NULL); break;
    case COVERED_MOVE:
        make(Q, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 260, 260, 100, 100, NULL); settle();
        move(Q, 220, 220); settle(); move(Q, 260, 260);
        break;
    case LOWERED: order(S, win[P]); settle(); order(S, HWND_TOP); break;
    case LOWERED_P: order(P, HWND_TOP); settle(); order(S, HWND_TOP); break;
    case UNDER_SHOWN: make(T, "SAVEPLAIN", WS_POPUP, 0, 200, 200, 100, 100, NULL); order(T, win[S]); show(T); break;
    case UNDER_HIDDEN: hide(T); break;
    case UNDER_MOVED: move(T, 210, 210); break;
    case P_MOVED: move(P, 110, 110); break;
    case P_SIZED: SetWindowPos(win[P], 0, 0, 0, 320, 320, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER); break;
    case P_HIDDEN: hide(P); break;
    case P_CAPTION: case P_CAPTION_BESIDE: SendMessageA(win[P], WM_NCACTIVATE, what == P_CAPTION, 0); break;
    case P_DISABLED: EnableWindow(win[P], FALSE); break;
    case S_FRAME: SetWindowPos(win[S], 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED); break;
    case S_STYLE: SetWindowLongA(win[S], GWL_STYLE, GetWindowLongA(win[S], GWL_STYLE) | WS_BORDER); break;
    case TWICE: hide(S); settle(); show(S); break;
    case REGION_DC:
        dc = GetDC(win[P]);
        IntersectClipRect(dc, 200, 200, 220, 220);
        SetRect(&r, 0, 0, 300, 300);
        fill(dc, &r, 0x808000);
        ReleaseDC(win[P], dc);
        break;
    case TEXT_IN: dc = GetDC(win[P]); TextOutA(dc, 60, 60, "text", 4); ReleaseDC(win[P], dc); break;
    case PIXEL_IN: dc = GetDC(win[P]); SetPixel(dc, 60, 60, 0); ReleaseDC(win[P], dc); break;
    case BLT_FROM: dc = GetDC(win[P]); GetPixel(dc, 60, 60); ReleaseDC(win[P], dc); break;
    }
    settle();
}

static void one(int what)
{
    DWORD frame = what == P_CAPTION || what == P_CAPTION_BESIDE ? WS_CAPTION : 0;
    HDC dc = NULL;
    make_p(frame);
    if (what == UNDER_HIDDEN || what == UNDER_MOVED)
        make(T, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 200, 200, 100, 100, NULL);
    settle();
    look();
    make(S, cls_s, WS_POPUP, 0, 150, what == P_CAPTION ? 90 : 150, 100, 100, NULL);
    if (what == HELD_DC || what == HELD_DC_UNUSED)
        dc = GetDC(win[P]);
    show(S);
    settle();
    put(whiles[what]);
    put(":");
    listening = 1;
    happens(what);
    if (what == HELD_DC) {
        RECT r = { 60, 60, 80, 80 };
        fill(dc, &r, 0x808000);
    }
    if (dc)
        ReleaseDC(win[P], dc);
    put(" | ");
    hide(S);
    put_look();
    settle();
    put_look();
    listening = 0;
    end_rec();
}

/* the ways S comes and goes, and the windows under it */
static void ways(int plain)
{
    static const char *const names[] = {
        "ShowWindow", "destroyed", "minimized", "owned", "active", "visible from the start", "hidden and moved", "hidden without drawing",
        "shown without drawing", "child", "partly off the screen", "all of the screen", "P not painted yet", "covered when shown", "two under",
        "C under, clipped", "C under", "with a region", "made plain", "transparent", "topmost", "two, the lower first", "two, the upper first",
        "two apart",
    };
    for (int i = 0; i < N(names); i++) {
        DWORD style = WS_POPUP, ex = 0;
        HWND parent = NULL;
        int x = 150, y = 150, s = 100;
        if (plain && (i == 4 || i == 17))       /* differ, and are not of this */
            continue;
        make_p(i == 15 ? WS_CLIPCHILDREN : 0);
        if (i == 3) parent = win[P];
        if (i == 9) style = WS_CHILD, parent = win[P], x = y = 50;
        if (i == 10) {
            move(P, -100, -100);
            x = y = -50;
        }
        if (i == 11) x = y = 0, s = 2000;
        if (i == 13) make(T, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST, 200, 200, 100, 100, NULL);
        if (i == 14) make(T, "SAVEPLAIN", WS_POPUP | WS_VISIBLE, 0, 200, 200, 100, 100, NULL);
        if (i == 15 || i == 16) make(C, "SAVEPLAIN", WS_CHILD | WS_VISIBLE, 0, 80, 80, 40, 40, win[P]);
        if (i == 19) ex = WS_EX_TRANSPARENT;
        if (i == 20) ex = WS_EX_TOPMOST;
        if (i == 5) style |= WS_VISIBLE;
        settle();
        look();
        if (i == 12) InvalidateRect(win[P], NULL, TRUE);
        make(S, cls_s, style, ex, x, y, s, s, parent);
        if (i == 17) SetWindowRgn(win[S], CreateEllipticRgn(0, 0, 100, 100), TRUE);
        if (i == 4) ShowWindow(win[S], SW_SHOW);
        else if (i == 0) ShowWindow(win[S], SW_SHOWNA);
        else if (i == 8) SetWindowPos(win[S], 0, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW);
        else show(S);
        settle();
        if (i >= 21) {
            make(Q, cls_s, WS_POPUP | WS_VISIBLE, 0, i == 23 ? 270 : 200, 200, 100, 100, NULL);
            settle();
        }
        if (i == 18) SetClassLongA(win[S], GCL_STYLE, 0);
        put(names[i]);
        put(":");
        listening = 1;
        if (i == 0 || i == 4) ShowWindow(win[S], SW_HIDE);
        else if (i == 1) DestroyWindow(win[S]);
        else if (i == 2) ShowWindow(win[S], SW_MINIMIZE);
        else if (i == 6) SetWindowPos(win[S], 0, 280, 280, 0, 0, SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
        else if (i == 7) SetWindowPos(win[S], 0, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOREDRAW);
        else if (i == 22) hide(Q);
        else hide(S);
        put_look();
        settle();
        put_look();
        if (i >= 21) {
            put(" | ");
            hide(i == 22 ? S : Q);
            put_look();
            settle();
            put_look();
        }
        if (i == 18) SetClassLongA(win[S], GCL_STYLE, cls_s[4] == 'B' ? CS_SAVEBITS : 0);
        listening = 0;
        end_rec();
    }
}

/* large windows. On Windows 98 none may reach the taskbar, which covers it. */
static void sizes(void)
{
    static const SIZE of[] = { { 400, 300 }, { 500, 400 }, { 600, 440 } };
    for (int i = 0; i < N(of); i++) {
        make_p(0);
        look();
        make(S, cls_s, WS_POPUP, 0, 0, 0, of[i].cx, of[i].cy, NULL);
        show(S);
        settle();
        P2("%d x %d:", of[i].cx, of[i].cy);
        listening = 1;
        hide(S);
        put_look();
        settle();
        put_look();
        listening = 0;
        end_rec();
    }
}

/* the system's own: a dialog box, a menu, a combo box's list */
static HWND box;
static void CALLBACK time_up(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    KillTimer(h, id);
    pump();
    put(" up");
    put_look();
    if (id == 1)
        EndDialog(box, 1);
    else
        SendMessageA(h, WM_CANCELMODE, 0, 0);
}
static INT_PTR CALLBACK box_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITDIALOG) {
        box = h;
        SetTimer(win[P], 1, 50, time_up);
    }
    return m == WM_INITDIALOG;
}
static void own(int k)
{
    static const struct { DLGTEMPLATE t; WORD rest[3]; } dlg = { { WS_POPUP | WS_VISIBLE | WS_CAPTION, 0, 0, 15, 15, 80, 70 }, { 0, 0, 0 } };
    static const char *const names[] = { "dialog box", "menu", "combo list" };
    make_p(0);
    HWND c = NULL;
    if (k == 2)
        c = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 40, 20, 120, 160, win[P], NULL, GetModuleHandleA(NULL), NULL);
    settle();
    SetActiveWindow(win[P]);
    settle();
    look();
    put(names[k]);
    put(":");
    listening = 1;
    if (k == 0) {
        DialogBoxIndirectParamA(GetModuleHandleA(NULL), &dlg.t, win[P], box_proc, 0);
    } else if (k == 1) {
        HMENU m = CreatePopupMenu();
        for (int i = 1; i < 9; i++)
            AppendMenuA(m, MF_STRING, (UINT)i, "a menu's item");
        SetTimer(win[P], 2, 50, time_up);
        TrackPopupMenu(m, 0, 150, 150, 0, win[P], NULL);
        DestroyMenu(m);
    } else {
        for (int i = 0; i < 9; i++)
            SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)"entry");
        SendMessageA(c, CB_SHOWDROPDOWN, 1, 0);
        settle();
        put(" up");
        put_look();
        SendMessageA(c, CB_SHOWDROPDOWN, 0, 0);
        put(" down");
        put_look();
    }
    settle();
    put_look();
    listening = 0;
    end_rec();
}

void test_saves(void)
{
    static const char *const names[] = { "SAVEBITS", "SAVEPLAIN" };
    WNDCLASSA wc = { 0, save_proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, NULL };
    for (int i = 0; i < 2; i++) {
        wc.style = i ? 0 : CS_SAVEBITS;
        wc.lpszClassName = names[i];
        RegisterClassA(&wc);
    }
    /* what is under P: grey on every desktop. Disabled, it is not activated
     * when P or S goes, but a small window beside is: not one of the program
     * that would cover the grey. */
    HWND back = CreateWindowExA(0, "Static", "", WS_POPUP | WS_VISIBLE | WS_DISABLED | SS_GRAYRECT, 80, 80, 360, 360, NULL, NULL, wc.hInstance, NULL);
    HWND beside = CreateWindowExA(0, "Static", "", WS_POPUP | WS_VISIBLE, 620, 10, 4, 4, NULL, NULL, wc.hInstance, NULL);
    for (int i = 0; i < 2; i++) {
        cls_s = names[i];
        put(cls_s);
        end_rec();
        for (int k = 0; k < COMPARED; k++)
            if (k != P_CAPTION && !(i && k == P_CAPTION_BESIDE))
                one(k);
        group("what happens meanwhile", i ? 0x38DEC804 : 0x5E4B3508);
        ways(i);
        group("coming and going", i ? 0xACA720DF : 0x0E9B1B2F);
#ifdef SAVES_MAIN
        for (int k = COMPARED; k < WHILES; k++)
            one(k);
        one(P_CAPTION);
        group("not the same", 0);
#endif
        sizes();
        group("large windows", i ? 0xD2772D70 : 0xD0D172AE);
    }
    for (int k = 0; k < 3; k++)
        own(k);
    group("dialog, menu and list", 0x3C0398A6);
    unmake();
    DestroyWindow(beside);
    DestroyWindow(back);
    for (int i = 0; i < 2; i++)
        UnregisterClassA(names[i], wc.hInstance);
    pump();
}

#ifdef SAVES_MAIN
RECORDS_MAIN("SAVETEST", test_saves)
#endif
