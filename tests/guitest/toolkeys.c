/* SPDX-License-Identifier: GPL-2.0-or-later
 * The keyboard in COMCTL32's tool bar: which button a key makes hot, what
 * it presses, and what the parent is told, in every style. Every key makes
 * a record. GUITEST compares a checksum of the records of a group with the
 * one of Windows 98 SE. TOOLKEYS.EXE (TOOLKEYS_MAIN) is only this, for
 * Windows 98 too, where GUITEST does not load, and prints the records:
 *   <notification>, (command), [event child], =answer, hot item, pressed button */
#include "guitest.h"
#include <commctrl.h>
#ifdef TOOLKEYS_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 281
#include "records.h"

/* the notifications about keys (not in every compiler's commctrl.h) */
#ifndef TBN_WRAPHOTITEM
#define TBN_WRAPHOTITEM (TBN_FIRST - 24)
#endif
#ifndef TBN_DUPACCELERATOR
#define TBN_DUPACCELERATOR (TBN_FIRST - 25)
#endif
#ifndef TBN_WRAPACCELERATOR
#define TBN_WRAPACCELERATOR (TBN_FIRST - 26)
#endif
#ifndef TBN_MAPACCELERATOR
#define TBN_MAPACCELERATOR (TBN_FIRST - 28)
#endif

static HWND par, ctl;
static int logging;
static UINT refuse;                     /* this notification is answered TRUE */
static int drop_answer;
/* what the parent answers to the notifications about a letter, and the
 * number it leaves in them */
static UINT set_code;
static int set_at, set_to, set_answer;

static VOID CALLBACK on_event(HWINEVENTHOOK k, DWORD e, HWND h, LONG obj, LONG child, DWORD tid, DWORD ms)
{
    (void)k, (void)tid, (void)ms;
    if (logging && h == ctl && obj == OBJID_CLIENT)
        P2(" [%x %d]", e, child);
}

static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFY) {
        NMHDR *n = (NMHDR *)lp;
        int c = (int)n->code;
        if (logging && c < 0 && n->hwndFrom == ctl && c != NM_CUSTOMDRAW && c != NM_RELEASEDCAPTURE && c != NM_SETCURSOR && c != NM_NCHITTEST) {
            P1(" <%d", -c);
            if (n->code == TBN_HOTITEMCHANGE) {
                NMTBHOTITEM *t = (NMTBHOTITEM *)lp;
                P4(" %d>%d f%x", t->idOld, t->idNew, t->dwFlags, 0);
            } else if (c == NM_KEYDOWN) {
                P2(" k%x f%x", ((NMKEY *)lp)->nVKey, ((NMKEY *)lp)->uFlags);
            } else if (c == NM_CHAR) {
                NMCHAR *t = (NMCHAR *)lp;
                P4(" c%x %d>%d", t->ch, t->dwItemPrev, t->dwItemNext, 0);
            } else if (n->code == TBN_DROPDOWN) {
                P2(" i%d s%x", ((NMTOOLBARA *)lp)->iItem, SendMessageA(ctl, TB_GETSTATE, (WPARAM)((NMTOOLBARA *)lp)->iItem, 0));
            } else if (n->code == TBN_WRAPHOTITEM) {
                const int *v = (const int *)(n + 1);
                P4(" %d %d %d", v[0], v[1], v[2], 0);
            } else if (n->code == TBN_DUPACCELERATOR || n->code == TBN_WRAPACCELERATOR) {
                P1(" c%x", *(const int *)(n + 1));  /* Windows 98 leaves the other number unset */
            } else if (n->code == TBN_MAPACCELERATOR) {
                const int *v = (const int *)(n + 1);
                P4(" c%x %d>%d", v[0], v[1], v[2], 0);
            }
            put(">");
        }
        if (n->code == TBN_DROPDOWN)
            return drop_answer;
        if (set_code && n->code == set_code) {
            ((int *)(n + 1))[set_at] = set_to;
            return set_answer;
        }
        return refuse && n->code == refuse;
    }
    if (logging && m == WM_COMMAND)
        P4(" (%d %d %d)", LOWORD(wp), HIWORD(wp), (HWND)lp == ctl, 0);
    if (logging && (m == WM_KEYDOWN || m == WM_CHAR || m == WM_SYSCHAR || m == WM_CLOSE || m == WM_NEXTDLGCTL))
        P2(" {%x %x}", m, wp);
    return DefWindowProcA(h, m, wp, lp);
}

#define S(m, w, l) SendMessageA(ctl, m, (WPARAM)(w), (LPARAM)(l))
static void after(void)
{
    logging = 0;
    P1(" hot %d", S(TB_GETHOTITEM, 0, 0));
    int n = (int)S(TB_BUTTONCOUNT, 0, 0);
    for (int i = 0; i < n; i++) {
        TBBUTTON b;
        zero(&b, sizeof b);
        S(TB_GETBUTTON, i, &b);
        if (b.fsState & (TBSTATE_PRESSED | TBSTATE_CHECKED))
            P2(" %d:%x", i, b.fsState);
    }
    if (GetFocus() != ctl)
        put(GetFocus() == par ? " focus parent" : " focus none");
}
#define T(name, ...) do { begin(name); __VA_ARGS__; after(); end_rec(); } while (0)
static void begin(const char *name) { put(name); put(":"); logging = 1; }

enum { PLAIN, SEPS, OFF, HIDDEN, CHECKS, DROPS, KINDS };
static const char *const kinds[] = { "buttons", "separators", "disabled", "hidden", "checks", "drop downs" };

static void make(DWORD style, int kind, int n, int width)
{
    static TBBUTTON b[12];
    static const char *const names[] = { "&one", "&two", "th&ree", "&four", "fi&ve", "&six", "se&ven", "eight" };
    ctl = CreateWindowExA(0, TOOLBARCLASSNAMEA, "", WS_CHILD | WS_VISIBLE | CCS_NOPARENTALIGN | CCS_NORESIZE | CCS_NODIVIDER | style, 10, 10, width, 120, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
    S(TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    for (int i = 0; i < n; i++) {
        BYTE st = TBSTATE_ENABLED, sy = TBSTYLE_BUTTON;
        if (kind == SEPS && (i == 0 || i == 2 || i == 3 || i == n - 1)) sy = TBSTYLE_SEP;
        if (kind == OFF && (i == 0 || i == 2 || i == 3 || i == n - 1)) st = 0;
        if (kind == HIDDEN && (i == 0 || i == 2 || i == 3 || i == n - 1)) st |= TBSTATE_HIDDEN;
        if (kind == CHECKS) sy = i < 2 ? TBSTYLE_CHECK : i < 4 ? TBSTYLE_CHECKGROUP : TBSTYLE_BUTTON;
        if (kind == DROPS) sy = i < 3 ? TBSTYLE_DROPDOWN : TBSTYLE_BUTTON;
        b[i] = (TBBUTTON){ .iBitmap = sy == TBSTYLE_SEP ? 8 : -2, .idCommand = 100 + i, .fsState = st, .fsStyle = sy, .iString = (INT_PTR)names[i & 7] };
    }
    S(TB_ADDBUTTONSA, n, b);
    S(TB_SETBUTTONSIZE, 0, MAKELONG(50, 24));
    pump();
}
static void end(void)
{
    DestroyWindow(ctl);
    ctl = NULL;
    SetFocus(par);
    pump();
}
static void key(int vk) { P1("=%d", S(WM_KEYDOWN, vk, 1)); }
static void chr(int c) { P1("=%d", S(WM_CHAR, c, 1)); }

static const struct { const char *name; int vk; } keys[] = {
    { "left", VK_LEFT }, { "right", VK_RIGHT }, { "up", VK_UP }, { "down", VK_DOWN }, { "home", VK_HOME }, { "end", VK_END }, { "page up", VK_PRIOR },
    { "page down", VK_NEXT }, { "tab", VK_TAB }, { "esc", VK_ESCAPE }, { "enter", VK_RETURN }, { "space", VK_SPACE }, { "delete", VK_DELETE }, { "a", 'A' }, { "f4", VK_F4 },
};
#define NKEYS ((int)(sizeof keys / sizeof *keys))

/* every key from each hot button */
static void walk(const char *what, DWORD style, int kind, int width)
{
    make(style, kind, 7, width);
    put(what); put(", "); put(kinds[kind]);
    end_rec();
    T("focus", SetFocus(ctl));
    for (int k = 0; k < NKEYS; k++)
        for (int from = -1; from < 7; from++) {
            if (k > 5 && from != -1 && from != 1 && from != 2)
                continue;
            S(TB_SETHOTITEM, from, 0);
            P2("%d/%d ", from, S(TB_GETHOTITEM, 0, 0));
            T(keys[k].name, key(keys[k].vk));
        }
    S(TB_SETHOTITEM, 1, 0);
    T("focus away", SetFocus(par));
    T("focus back", SetFocus(ctl));
    T("right", key(VK_RIGHT));
    T("right again", key(VK_RIGHT));
    T("left", key(VK_LEFT));
    end();
}
static void codes(void)
{
    static const DWORD st[] = { 0, TBSTYLE_FLAT, TBSTYLE_LIST, WS_TABSTOP, CCS_VERT, TBSTYLE_WRAPABLE };
    for (int i = 0; i < 6; i++) {
        make(st[i], PLAIN, 3, 300);
        MSG m = { ctl, WM_KEYDOWN, VK_TAB, 1, 0, { 0, 0 } };
        P1("style %x:", st[i]);
        P1(" %x", S(WM_GETDLGCODE, 0, 0));
        for (int k = 0; k < NKEYS; k++) {
            m.wParam = (WPARAM)keys[k].vk;
            P1(" %x", S(WM_GETDLGCODE, m.wParam, &m));
        }
        m.message = WM_CHAR;
        P1(" char %x", S(WM_GETDLGCODE, m.wParam, &m));
        end_rec();
        end();
    }
}
static void chars(DWORD style, int kind)
{
    make(style, kind, 7, 400);
    P1("chars, style %x, ", style);
    put(kinds[kind]);
    end_rec();
    SetFocus(ctl);
    for (const char *s = "ortTvxe \r\t\033" "1"; *s; s++)
        for (int from = -1; from < 6; from += 5) {
            S(TB_SETHOTITEM, from, 0);
            P2("char %x from %d", *s, from);
            T("", chr(*s));
        }
    T("again v", chr('v'));
    T("again v", chr('v'));
    T("syschar", P1("=%d", S(WM_SYSCHAR, 'o', 0x20000001)));
    T("syskey", P1("=%d", S(WM_SYSKEYDOWN, 'O', 0x20000001)));
    T("key up", S(TB_SETHOTITEM, 1, 0); P1("=%d", S(WM_KEYUP, VK_SPACE, 0xC0000001)));
    end();
}
static void answers(DWORD style)
{
    static const struct { const char *name; UINT code; } r[] = { { "key", (UINT)NM_KEYDOWN }, { "char", (UINT)NM_CHAR }, { "hot item", (UINT)TBN_HOTITEMCHANGE }, { "wrap", (UINT)TBN_WRAPHOTITEM } };
    for (int i = 0; i < 4; i++) {
        make(style, PLAIN, 7, 400);
        P1("style %x, refused: ", style);
        put(r[i].name);
        end_rec();
        SetFocus(ctl);
        S(TB_SETHOTITEM, 1, 0);
        refuse = r[i].code;
        T("right", key(VK_RIGHT));
        T("left", key(VK_LEFT));
        T("enter", key(VK_RETURN));
        T("space", key(VK_SPACE));
        T("space char", chr(' '));
        T("tab", key(VK_TAB));
        T("char f", chr('f'));
        T("char v", chr('v'));
        refuse = 0;
        S(TB_SETHOTITEM, 6, 0);
        refuse = r[i].code;
        T("right at the end", key(VK_RIGHT));
        refuse = 0;
        end();
    }
}
static void click(int x, int y)
{
    PostMessageA(ctl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    PostMessageA(ctl, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    pump();
}
static void mixed(DWORD style)
{
    make(style, CHECKS, 7, 400);
    P1("mixed, style %x", style);
    end_rec();
    T("no focus right", key(VK_RIGHT));
    T("no focus enter", key(VK_RETURN));
    T("focus", SetFocus(ctl));
    T("click", click(60, 10));
    T("right", key(VK_RIGHT));
    T("enter", key(VK_RETURN));
    T("space", key(VK_SPACE));
    T("right", key(VK_RIGHT));
    T("enter", key(VK_RETURN));
    T("anchor", P1("=%d", S(TB_GETANCHORHIGHLIGHT, 0, 0)));
    T("anchor on", P1("=%d", S(TB_SETANCHORHIGHLIGHT, 1, 0)); P1(" %d", S(TB_GETANCHORHIGHLIGHT, 0, 0)));
    T("move over", S(WM_MOUSEMOVE, 0, MAKELPARAM(10, 10)));
    T("move off", S(WM_MOUSEMOVE, 0, MAKELPARAM(390, 100)));
    T("leave", S(WM_MOUSELEAVE, 0, 0));
    T("anchor off", P1("=%d", S(TB_SETANCHORHIGHLIGHT, 0, 0)));
    T("move over", S(WM_MOUSEMOVE, 0, MAKELPARAM(10, 10)));
    T("right after the mouse", key(VK_RIGHT));
    T("leave after a key", S(WM_MOUSELEAVE, 0, 0));
    T("disable the hot one", S(TB_SETHOTITEM, 5, 0); S(TB_ENABLEBUTTON, 105, 0));
    T("right", key(VK_RIGHT));
    T("hide the hot one", S(TB_HIDEBUTTON, 106, 1));
    T("left", key(VK_LEFT));
    T("delete the hot one", S(TB_SETHOTITEM, 0, 0); S(TB_DELETEBUTTON, 0, 0));
    T("right", key(VK_RIGHT));
    T("window disabled", EnableWindow(ctl, FALSE); key(VK_RIGHT); EnableWindow(ctl, TRUE));
    T("kill focus", SetFocus(par));
    end();
    make(style, PLAIN, 0, 400);
    SetFocus(ctl);
    T("empty right", key(VK_RIGHT));
    T("empty left", key(VK_LEFT));
    T("empty enter", key(VK_RETURN));
    T("empty char", chr('o'));
    end();
}

/* a drop-down button's letter when the button must not become hot */
static void refused_drop(void)
{
    make(TBSTYLE_FLAT, DROPS, 7, 400);
    SetFocus(ctl);
    refuse = (UINT)TBN_HOTITEMCHANGE;
    T("refused drop-down t", chr('t'));
    T("refused drop-down o", chr('o'));
    refuse = 0;
    S(TB_SETHOTITEM, 1, 0);
    S(TB_ENABLEBUTTON, 101, 0);
    T("disabled drop-down, down", key(VK_DOWN));
    end();
}

/* the parent chooses the button for a letter */
static void chosen(void)
{
    static const struct { const char *name; UINT code; } c[] = { { "map", (UINT)TBN_MAPACCELERATOR }, { "duplicate", (UINT)TBN_DUPACCELERATOR }, { "wrap letter", (UINT)TBN_WRAPACCELERATOR }, { "wrap hot", (UINT)TBN_WRAPHOTITEM } };
    static const int to[] = { -1, 0, 1, 3, 103 };
    for (int i = 0; i < 4; i++)
        for (int at = 1; at < 3; at++)
            for (int k = 0; k < 10; k++) {
                if (at == 2 && i != 0 && i != 3)
                    continue;
                make(TBSTYLE_FLAT, PLAIN, 7, 400);
                SetFocus(ctl);
                put(c[i].name);
                P4(", field %d set to %d, answer %d", at, to[k / 2], k & 1, 0);
                end_rec();
                static const char keys_[] = "ovx";
                for (int n = 0; n < 6; n++) {
                    S(TB_SETHOTITEM, n < 3 ? -1 : 5, 0);
                    set_code = c[i].code;
                    set_at = at;
                    set_to = to[k / 2];
                    set_answer = k & 1;
                    P2(" char %c from %d", keys_[n % 3], n < 3 ? -1 : 5);
                    T("", chr(keys_[n % 3]));
                    set_code = 0;
                }
                S(TB_SETHOTITEM, 6, 0);
                set_code = c[i].code;
                T("right at the end", key(VK_RIGHT));
                set_code = 0;
                S(TB_SETHOTITEM, 0, 0);
                set_code = c[i].code;
                T("left at the start", key(VK_LEFT));
                set_code = 0;
                end();
            }
}
static void few(DWORD style)
{
    UINT id = 0;
    make(style, PLAIN, 3, 400);
    P1("few, style %x", style);
    end_rec();
    for (int i = 0; i < 3; i++)
        S(TB_ENABLEBUTTON, 100 + i, 0);
    T("focus, all off", SetFocus(ctl));
    T("right, all off", key(VK_RIGHT));
    T("left, all off", key(VK_LEFT));
    T("t, all off", chr('t'));
    T("hot item off", P1("=%d", S(TB_SETHOTITEM, 1, 0)));
    S(TB_ENABLEBUTTON, 101, 1);
    T("right, one on", key(VK_RIGHT));
    T("right again", key(VK_RIGHT));
    T("left again", key(VK_LEFT));
    T("t again", chr('t'));
    T("turned off", S(TB_ENABLEBUTTON, 101, 0));
    T("enter when off", key(VK_RETURN));
    T("hot item off from it", P1("=%d", S(TB_SETHOTITEM, 0, 0)));
    S(TB_ENABLEBUTTON, 101, 1);
    S(TB_SETHOTITEM, 1, 0);
    T("hidden", S(TB_HIDEBUTTON, 101, 1));
    T("enter when hidden", key(VK_RETURN));
    T("hot item past the end", P1("=%d", S(TB_SETHOTITEM, 7, 0)));
    T("map o", P1("=%d", S(TB_MAPACCELERATORA, 'o', &id)); P1(" %d", id));
    T("map x", P1("=%d", S(TB_MAPACCELERATORA, 'x', &id)); P1(" %d", id));
    end();
}
/* the mouse on a drop-down button, with what the parent answers */
static void drops(DWORD style)
{
    static const int answers_[] = { TBDDRET_DEFAULT, TBDDRET_TREATPRESSED, TBDDRET_NODEFAULT };
    for (int i = 0; i < 6; i++) {
        make(style, DROPS, 5, 400);
        if (i >= 3)
            S(TB_SETEXTENDEDSTYLE, 0, TBSTYLE_EX_DRAWDDARROWS);
        P4("drop down, style %x, arrows %d, answer %d", style, i / 3, answers_[i % 3], 0);
        end_rec();
        drop_answer = answers_[i % 3];
        SetFocus(ctl);
        RECT r;
        S(TB_GETITEMRECT, 1, &r);
        T("down", S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(r.left + 5, 10)));
        T("up", S(WM_LBUTTONUP, 0, MAKELPARAM(r.left + 5, 10)));
        T("down at the arrow", S(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(r.right - 4, 10)));
        T("up", S(WM_LBUTTONUP, 0, MAKELPARAM(r.right - 4, 10)));
        S(TB_SETHOTITEM, 1, 0);
        T("key", key(VK_DOWN));
        if (drop_answer != TBDDRET_NODEFAULT)       /* there the next key drops it once more on Windows 98 */
            T("right", key(VK_RIGHT));
        drop_answer = 0;
        end();
    }
}
/* does "&" in a text underline the letter or take room? */
static void texts(DWORD style)
{
    static const char *const t[] = { "one", "&one", "o&ne", "one&" };
    int bits[4] = { 0, 0, 0, 0 }, width = 0;
    for (int f = 0; f < 2; f++)
        for (int i = 0; i < 4; i++) {
            make(style, PLAIN, 0, 400);
            TBBUTTON b = { .iBitmap = -2, .idCommand = 100, .fsState = TBSTATE_ENABLED, .fsStyle = (BYTE)(BTNS_AUTOSIZE | (f ? 0x20 : 0)), .iString = (INT_PTR)t[i] };
            S(TB_ADDBUTTONSA, 1, &b);
            pump();
            RECT r;
            S(TB_GETITEMRECT, 0, &r);
            HDC dc = GetDC(ctl);
            bits[i] = 0;
            for (int y = 0; y < 30; y++)
                for (int x = 3; x < 100; x++)
                    bits[i] += GetPixel(dc, x, y) == GetSysColor(COLOR_BTNTEXT);
            ReleaseDC(ctl, dc);
            if (!i)
                width = r.right;
            P4("text %x %d %d: wider %d", style, f, i, r.right > width);
            if (i < 3)
                P1(" underlined %d", bits[i] > bits[0]);
            UINT id = 0;
            P1(" map %d", S(TB_MAPACCELERATORA, 'o', &id));
            end_rec();
            end();
        }
}

void test_toolkeys(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { .lpfnWndProc = par_proc, .hInstance = inst, .lpszClassName = "TOOLKEYS", .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1) };
    RegisterClassA(&wc);
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *) = (void *)GetProcAddress(cc, "InitCommonControlsEx");
    INITCOMMONCONTROLSEX ic = { sizeof ic, 0xFF };
    if (!init || !init(&ic))
        fail(RECORDS_CHECK, "COMCTL32");
    SetCursorPos(600, 440);
    par = CreateWindowExA(WS_EX_TOPMOST, "TOOLKEYS", "", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 440, 200, NULL, NULL, inst, NULL);
    SetForegroundWindow(par);
    SetFocus(par);
    pump();
    HWINEVENTHOOK k = SetWinEventHook(EVENT_MIN, EVENT_MAX, inst, on_event, GetCurrentProcessId(), 0, WINEVENT_INCONTEXT);
    codes();
    group("dialog codes", 0x78DA2931);
    for (int i = 0; i < KINDS; i++)
        walk("plain", 0, i, 400);
    group("plain", 0x2E31ACA6);
    for (int i = 0; i < KINDS; i++)
        walk("flat", TBSTYLE_FLAT, i, 400);
    group("flat", 0xF204EB90);
    for (int i = 0; i < 3; i++)
        walk("flat rows", TBSTYLE_FLAT | TBSTYLE_WRAPABLE, i, 170);
    walk("flat list", TBSTYLE_FLAT | TBSTYLE_LIST, PLAIN, 400);
    walk("flat vertical", TBSTYLE_FLAT | CCS_VERT, SEPS, 170);
    walk("flat column", TBSTYLE_FLAT | CCS_VERT | TBSTYLE_WRAPABLE, SEPS, 60);
    drop_answer = TBDDRET_TREATPRESSED;
    walk("treat as pressed", TBSTYLE_FLAT, DROPS, 400);
    drop_answer = 0;
    group("rows", 0x4BAF6599);
    chars(0, PLAIN);
    chars(TBSTYLE_FLAT, PLAIN);
    chars(TBSTYLE_FLAT, OFF);
    chars(TBSTYLE_FLAT, HIDDEN);
    chars(TBSTYLE_FLAT, DROPS);
    chars(0, DROPS);
    group("letters", 0x66217152);
    answers(0);
    answers(TBSTYLE_FLAT);
    refused_drop();
    group("refused", 0x45E861A8);
    mixed(0);
    mixed(TBSTYLE_FLAT);
    group("mixed", 0x0CAD7C2A);
    chosen();
    group("chosen", 0x6D2C580F);
    few(0);
    few(TBSTYLE_FLAT);
    group("few", 0xBE96B0D8);
    drops(0);
    drops(TBSTYLE_FLAT);
    group("drop downs", 0x9040C893);
    texts(0);
    texts(TBSTYLE_FLAT);
    texts(TBSTYLE_LIST);
    group("texts", 0xC4A50170);
    UnhookWinEvent(k);
    DestroyWindow(par);
}

#ifdef TOOLKEYS_MAIN
RECORDS_MAIN("TOOLKEYS", test_toolkeys)
#endif
