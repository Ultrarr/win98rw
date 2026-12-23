/* SPDX-License-Identifier: GPL-2.0-or-later
 * The EDIT control's messages: the formatting rectangle and margins, undo,
 * soft line breaks, limits, scrolling, the answers and the notifications.
 * Sizes are in cells of the fixed font. GUITEST compares a checksum of the
 * records of a group with the one of Windows 98 SE. FIELDTST.EXE
 * (FIELDS_MAIN) is only this, for Windows 98 too, where GUITEST does not
 * load, and prints the records. */
#include "guitest.h"

#define CHECK 11
#define GREEN RGB(0, 255, 0)
#define BLUE RGB(0, 0, 255)

static HWND top;
static HBRUSH blue;
static int cw, lh;                      /* the font's cell */
static int outline;                     /* is it TrueType? */
static char rec[4000], seen[64];
static int nrec, nseen;
static DWORD sum;

static void put(const char *s)
{
    while (*s && nrec < (int)sizeof rec - 1)
        rec[nrec++] = *s++;
    rec[nrec] = 0;
}
static void put_n(const char *fmt, int a, int b)
{
    char t[64];
    wsprintfA(t, fmt, a, b);
    put(t);
}
/* pixels as cells and the rest */
static void put_c(int x, int cell)
{
    int q = x >= 0 ? (x + 4) / cell : -((-x + cell - 5) / cell), r = x - q * cell;
    if (r)
        put_n(r < 0 ? "%d-%d" : "%d+%d", q, r < 0 ? -r : r);
    else
        put_n("%d", q, 0);
}
static void put_xy(int x, int y)
{
    put_c(x, cw);
    put(",");
    put_c(y, lh);
}
static void put_rect(const RECT *r)
{
    put("[");
    put_xy(r->left, r->top);
    put(" ");
    put_xy(r->right, r->bottom);
    put("]");
}
static void put_text(const char *s, int n)
{
    char t[2] = { 0, 0 };
    put("\"");
    for (int i = 0; i < n; i++)
        if (s[i] == '\r') put("\\r");
        else if (s[i] == '\n') put("\\n");
        else if (s[i] == '\t') put("\\t");
        else if ((BYTE)s[i] < 32) put_n("<%d>", s[i], 0);
        else { t[0] = s[i]; put(t); }
    put("\"");
}
static void end_rec(void)
{
    for (int i = 0; i < nrec; i++)
        sum = (sum << 5) + sum + (BYTE)rec[i];
#ifdef FIELDS_MAIN
    note(rec);
#endif
    nrec = 0;
    rec[0] = 0;
}
static void group(const char *name, DWORD want)
{
    char t[100];
    wsprintfA(t, "EDIT %s: checksum %lX", name, sum);
#ifdef FIELDS_MAIN
    (void)want;
    note(t);
#else
    if (sum != want)
        fail(CHECK, t);
#endif
    sum = 0;
}

/* ------------------------------------------------------------ the control */

static LRESULT WINAPI top_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && lp && nseen < (int)sizeof seen - 1) {
        UINT c = HIWORD(wp);
        seen[nseen++] = c == EN_UPDATE ? 'U' : c == EN_CHANGE ? 'C' : c == EN_MAXTEXT ? 'M' : c == EN_ERRSPACE ? 'E' :
                        c == EN_HSCROLL ? 'H' : c == EN_VSCROLL ? 'V' : c == EN_SETFOCUS ? 'F' : c == EN_KILLFOCUS ? 'K' : '?';
        return 0;
    }
    if ((m == WM_CLOSE || m == WM_NEXTDLGCTL || m == DM_GETDEFID) && nseen < (int)sizeof seen - 1) {
        seen[nseen++] = m == WM_CLOSE ? 'X' : m == DM_GETDEFID ? 'D' : lp ? 'B' : wp ? 'P' : 'N';
        return m == DM_GETDEFID ? MAKELONG(55, DC_HASDEFID) : 0;
    }
    if (m == WM_CTLCOLOREDIT || m == WM_CTLCOLORSTATIC) {
        SetTextColor((HDC)wp, RGB(0, 0, 0));
        SetBkColor((HDC)wp, GREEN);
        return (LRESULT)blue;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND make(DWORD ex, DWORD style, int cx, int cy, const char *text)
{
    HWND h = CreateWindowExA(ex, "EDIT", text, WS_CHILD | style, 0, 0, cx, cy, top, (HMENU)7, GetModuleHandleA(NULL), NULL);
    if (!h)
        fail(CHECK, "an EDIT control");
    return h;
}
static HWND fixed(DWORD ex, DWORD style, int cx, int cy, const char *text)
{
    HWND h = make(ex, style, cx, cy, NULL);
    SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
    if (text)
        SendMessageA(h, WM_SETTEXT, 0, (LPARAM)text);
    nseen = 0;
    return h;
}
static LRESULT ask(HWND h, UINT m, WPARAM wp, LPARAM lp) { return SendMessageA(h, m, wp, lp); }

/* a message with what it answers and what the parent is told */
static LRESULT tell(HWND h, const char *name, UINT m, WPARAM wp, LPARAM lp)
{
    nseen = 0;
    LRESULT r = SendMessageA(h, m, wp, lp);
    seen[nseen] = 0;
    put(" ");
    put(name);
    put_n("=%d", (int)r, 0);
    if (nseen) {
        put(":");
        put(seen);
    }
    return r;
}
static void put_rects(HWND h)
{
    RECT r = { -1, -1, -1, -1 };
    ask(h, EM_GETRECT, 0, (LPARAM)&r);
    put_rect(&r);
}
static void put_margins(HWND h)
{
    DWORD m = (DWORD)ask(h, EM_GETMARGINS, 0, 0);
    put_n(" m%d,%d", LOWORD(m), HIWORD(m));
}
static void put_state(HWND h)
{
    char t[600];
    DWORD lo = 0, hi = 0;
    int n = (int)ask(h, WM_GETTEXT, sizeof t, (LPARAM)t);
    ask(h, EM_GETSEL, (WPARAM)&lo, (LPARAM)&hi);
    put(" ");
    put_text(t, n);
    put_n(" %d-%d", (int)lo, (int)hi);
    put(ask(h, EM_CANUNDO, 0, 0) ? "u" : "");
    put(ask(h, EM_GETMODIFY, 0, 0) ? "m" : "");
}
static void put_lines(HWND h)
{
    int n = (int)ask(h, EM_GETLINECOUNT, 0, 0);
    put(" lines");
    for (int i = 0; i < n; i++)
        put_n(" %d/%d", (int)ask(h, EM_LINEINDEX, (WPARAM)i, 0), (int)ask(h, EM_LINELENGTH, (WPARAM)ask(h, EM_LINEINDEX, (WPARAM)i, 0), 0));
    put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
}
static void put_at(HWND h, int pos)
{
    LRESULT r = ask(h, EM_POSFROMCHAR, (WPARAM)pos, 0);
    put_n(" @%d:", pos, 0);
    if (r == -1)
        put("none");
    else
        put_xy((short)LOWORD(r), (short)HIWORD(r));
}
static void put_hit(HWND h, int x, int y)
{
    LRESULT r = ask(h, EM_CHARFROMPOS, 0, MAKELONG(x, y));
    put_n(" %d/%d", (short)LOWORD(r), (short)HIWORD(r));
}
/* where the text is on the screen: runs of rows with the same columns that
 * are not the brush of the background */
static void put_drawn(HWND h)
{
    RECT c;
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    GetClientRect(h, &c);
    HDC dc = GetDC(h);
    int a0 = -1, b0 = -1, y0 = 0;
    put(" drawn");
    for (int y = 0; y <= c.bottom; y++) {
        int a = -1, b = -1;
        for (int x = 0; y < c.bottom && x < c.right; x++)
            if (GetPixel(dc, x, y) != BLUE) {
                if (a < 0) a = x;
                b = x + 1;
            }
        if (a != a0 || b != b0 || y == c.bottom) {
            if (a0 >= 0) {
                RECT r = { a0, y0, b0, y };
                put_rect(&r);
            }
            a0 = a;
            b0 = b;
            y0 = y;
        }
    }
    ReleaseDC(h, dc);
}

/* ------------------------------------------------- rectangle and margins */

static const struct { DWORD ex, style; const char *name; } frames[] = {
    { 0, 0, "plain" }, { 0, WS_BORDER, "border" }, { WS_EX_CLIENTEDGE, 0, "edge" }, { WS_EX_CLIENTEDGE, WS_BORDER, "edge+border" },
};

static void rects(void)
{
    static const int dy[] = { -3, -1, 0, 1, 2, 3, 4, 5, 6, 10 };
    for (int m = 0; m < 2; m++)
        for (int f = 0; f < 4; f++) {
            HWND h = fixed(frames[f].ex, frames[f].style | (m ? ES_MULTILINE : 0) | ES_AUTOHSCROLL, 10 * cw, 3 * lh, "abc");
            put(m ? "multi " : "single ");
            put(frames[f].name);
            put(" ");
            put_rects(h);
            put_margins(h);
            put_at(h, 0);
            for (int k = 0; k < 10; k++) {
                RECT r = { 0, 0, 10 * cw, lh + dy[k] };
                AdjustWindowRectEx(&r, frames[f].style, FALSE, frames[f].ex);
                SetWindowPos(h, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOMOVE);
                put_n(" h%d", dy[k], 0);
                put_rects(h);
            }
            end_rec();
            DestroyWindow(h);
        }
    group("rectangles", 0xED4836DC);
}

static void margins(void)
{
    static const struct { int what, l, r; } t[] = {
        { 1, 5, 0 }, { 2, 0, 3 }, { 3, 6, 4 }, { 3, 0, 0 }, { 0, 4, 4 }, { 3, 60, 60 }, { 3, 2, 1000 }, { 1, 2, 2 }, { 2, 2, 2 },
        { 1, 0xFFFF, 0 }, { 2, 0, 0xFFFF }, { 3, 0xFFFF, 0xFFFF }, { 3, 3, 3 },
    };
    for (int m = 0; m < 2; m++)
        for (int f = 0; f < 4; f += 2) {
            HWND h = fixed(frames[f].ex, frames[f].style | (m ? ES_MULTILINE : ES_AUTOHSCROLL), 10 * cw, 3 * lh, "ab cd ef gh ij kl");
            for (int k = 0; k < (int)(sizeof t / sizeof *t); k++) {
                put(m ? "multi " : "single ");
                put(frames[f].name);
                put_n(" %d:", t[k].what, 0);
                put_n("%d,%d", t[k].l, t[k].r);
                tell(h, "set", EM_SETMARGINS, (WPARAM)t[k].what, MAKELONG(t[k].l, t[k].r));
                put_margins(h);
                put(" ");
                put_rects(h);
                put_at(h, 0);
                put_lines(h);
                end_rec();
            }
            /* do they last? */
            ask(h, EM_SETMARGINS, 3, MAKELONG(5, 9));
            SetWindowPos(h, NULL, 0, 0, 14 * cw, 2 * lh + 3, SWP_NOZORDER | SWP_NOMOVE);
            put("sized");
            put_margins(h);
            put_rects(h);
            tell(h, "font", WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
            put_margins(h);
            put_rects(h);
            tell(h, "text", WM_SETTEXT, 0, (LPARAM)"ab");
            put_margins(h);
            put_at(h, 0);
            put_at(h, 1);
            put_drawn(h);
            end_rec();
            DestroyWindow(h);
        }
    group("margins", outline ? sum : 0x533F55AA);     /* an outline font has its own */
}

static void set_rect(void)
{
    static const RECT t[] = {
        { 1, 1, 6, 2 }, { 0, 0, 5, 2 }, { 2, 1, 4, 1 }, { 2, 1, 4, 3 }, { 0, 0, 0, 0 }, { 3, 2, 1, 1 }, { -1, -1, 30, 9 }, { 1, 0, 30, 2 },
        { 20, 1, 30, 2 }, { 0, 3, 8, 9 }, { 2, 9, 8, 12 },
    };
    static const char text[] = "ab cd ef gh ij\r\nkl mn\r\nop qr st uv";
    for (int m = 0; m < 3; m++)
        for (int np = 0; np < 2; np++)
            for (int off = 0; off < 2; off++) {
                HWND h = fixed(off ? WS_EX_CLIENTEDGE : 0, (m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL) | (m == 2 ? ES_AUTOHSCROLL : 0),
                               12 * cw, 5 * lh + 5, text);
                for (int k = 0; k < (int)(sizeof t / sizeof *t); k++) {
                    RECT r = { t[k].left * cw + off, t[k].top * lh + off * 2, t[k].right * cw + off * 3, t[k].bottom * lh + off * 4 };
                    put_n("rect %d%d ", m, np);
                    put_rect(&r);
                    tell(h, "set", np ? EM_SETRECTNP : EM_SETRECT, 0, (LPARAM)&r);
                    put_rects(h);
                    put_margins(h);
                    put_at(h, 0);
                    put_lines(h);
                    end_rec();
                }
                RECT r = { 2 * cw, lh, 8 * cw, 3 * lh + 2 };
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                put("drawn");
                put_drawn(h);
                put_hit(h, 0, 0);
                put_hit(h, 3 * cw, lh + 1);
                put_hit(h, 7 * cw, 4 * lh);
                end_rec();
                /* what lasts */
                SetWindowPos(h, NULL, 0, 0, 14 * cw, 6 * lh, SWP_NOZORDER | SWP_NOMOVE);
                put("larger");
                put_rects(h);
                put_lines(h);
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                SetWindowPos(h, NULL, 0, 0, 7 * cw, 2 * lh, SWP_NOZORDER | SWP_NOMOVE);
                put(" smaller");
                put_rects(h);
                SetWindowPos(h, NULL, 0, 0, 14 * cw, 6 * lh, SWP_NOZORDER | SWP_NOMOVE);
                put(" again");
                put_rects(h);
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                ask(h, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
                put(" font");
                put_rects(h);
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                ask(h, EM_SETMARGINS, 1, 4);
                put(" margin");
                put_rects(h);
                put_margins(h);
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                put(" rect");
                put_rects(h);
                put_margins(h);
                tell(h, "NULL", EM_SETRECT, 0, 0);
                put_rects(h);
                put_margins(h);
                end_rec();
                DestroyWindow(h);
            }
    group("EM_SETRECT", 0x648AC7EE);
}

static void sides(void)
{
    static const char *const text[] = { "abc", "", "ab cd ef gh ij kl", "abcdefghijklmnop" };
    for (int m = 0; m < 3; m++)
        for (int side = 0; side < 3; side++)
            for (int k = 0; k < 4; k++) {
                HWND h = fixed(0, (m ? ES_MULTILINE | ES_AUTOVSCROLL : 0) | (m == 2 ? ES_AUTOHSCROLL : 0) | (DWORD)side, 12 * cw, 3 * lh, text[k]);
                put_n("side %d%d", m, side);
                put_lines(h);
                for (int i = 0; i < 18; i += k == 0 ? 1 : 4)
                    put_at(h, i);
                put(" hits");
                for (int x = 0; x < 13; x += 3)
                    put_hit(h, x * cw, lh / 2);
                ask(h, EM_SETSEL, 100, 100);
                put_n(" end %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
                put_at(h, 0);
                put_drawn(h);
                end_rec();
                DestroyWindow(h);
            }
    group("sides", 0x175AB5F4);
}

/* the characters around a point, single-line and multi-line */
static void hits(void)
{
    for (int m = 0; m < 2; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL : ES_AUTOHSCROLL, 8 * cw, 3 * lh, m ? "abc\r\nde\r\n\r\nfghijklmnop" : "abcdefghijklmnop");
        for (int go = 0; go < 2; go++) {
            put_n("hits %d%d", m, go);
            for (int y = -1; y < 5; y++)
                for (int x = -1; x < 10; x += 2)
                    put_hit(h, x * cw + 1, y * lh + 1);
            for (int i = 1; i < 2 * cw; i += cw / 4)
                put_hit(h, i, 1);
            for (int i = 0; i < 26; i += 3)
                put_at(h, i);
            put_at(h, -1);
            put_at(h, 4);
            put_at(h, 1000);
            ask(h, EM_SETSEL, 100, 100);
            ask(h, EM_SCROLLCARET, 0, 0);
            end_rec();
        }
        DestroyWindow(h);
    }
    group("points", 0x7C14E263);
}

/* ------------------------------------------------------------------- undo */

#define TYPE(c) tell(h, "chr", WM_CHAR, (WPARAM)(BYTE)(c), 1)
#define SEL(a, b) ask(h, EM_SETSEL, (WPARAM)(a), (LPARAM)(b))
#define SHOW() (put_state(h), end_rec())
#define UNDO() (tell(h, "undo", EM_UNDO, 0, 0), SHOW())
#define SETT(s) (tell(h, "text", WM_SETTEXT, 0, (LPARAM)(s)))
#define REPL(u, s) (tell(h, "repl", EM_REPLACESEL, (u), (LPARAM)(s)))

static void clip(const char *s)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 100);
    lstrcpyA(GlobalLock(g), s);
    GlobalUnlock(g);
    if (!OpenClipboard(top))
        fail(CHECK, "the clipboard");
    EmptyClipboard();
    SetClipboardData(CF_TEXT, g);
    CloseClipboard();
}

static void undos(void)
{
    for (int m = 0; m < 2; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, 12 * cw, 4 * lh, NULL);
        put_n("undo %d: empty", m, 0);
        UNDO();
        put("typed"); TYPE('a'); TYPE('b'); TYPE('c'); SHOW();
        UNDO(); UNDO(); UNDO();
        put("text"); SETT("one two three"); SHOW();
        UNDO();
        put("over sel"); SETT("one two three"); SEL(4, 7); TYPE('X'); TYPE('Y'); SHOW();
        UNDO(); UNDO();
        put("back"); SETT("one two three"); SEL(7, 7); TYPE(8); SHOW(); TYPE(8); SHOW();
        UNDO(); UNDO();
        put("back over sel"); SETT("one two three"); SEL(4, 7); TYPE(8); SHOW(); TYPE(8); SHOW();
        UNDO(); UNDO();
        put("type, back"); SETT("one two three"); SEL(3, 3); TYPE('1'); TYPE('2'); TYPE(8); SHOW();
        UNDO(); UNDO();
        put("type, back more"); SETT("one two three"); SEL(3, 3); TYPE('1'); TYPE(8); TYPE(8); SHOW();
        UNDO(); UNDO();
        put("back, type"); SETT("one two three"); SEL(3, 3); TYPE(8); TYPE('1'); TYPE('2'); SHOW();
        UNDO(); UNDO();
        put("back, type, back"); SETT("one two three"); SEL(3, 3); TYPE(8); TYPE('1'); TYPE(8); SHOW();
        UNDO(); UNDO();
        put("type elsewhere"); SETT("one two three"); SEL(3, 3); TYPE('1'); SEL(8, 8); TYPE('2'); SHOW();
        UNDO(); UNDO();
        put("type, move back"); SETT("one two three"); SEL(3, 3); TYPE('1'); SEL(0, 0); SEL(4, 4); TYPE('2'); SHOW();
        UNDO(); UNDO();
        put("del"); SETT("one two three"); SEL(4, 4); tell(h, "key", WM_KEYDOWN, VK_DELETE, 1); SHOW();
        tell(h, "key", WM_KEYDOWN, VK_DELETE, 1); SHOW();
        UNDO(); UNDO();
        put("del sel"); SETT("one two three"); SEL(4, 8); tell(h, "key", WM_KEYDOWN, VK_DELETE, 1); SHOW();
        UNDO(); UNDO();
        put("back, del"); SETT("one two three"); SEL(4, 4); TYPE(8); tell(h, "key", WM_KEYDOWN, VK_DELETE, 1); SHOW();
        UNDO();
        put("cut"); SETT("one two three"); SEL(4, 8); tell(h, "cut", WM_CUT, 0, 0); SHOW();
        UNDO(); UNDO();
        put("clear"); SETT("one two three"); SEL(4, 8); tell(h, "clear", WM_CLEAR, 0, 0); SHOW();
        UNDO();
        put("clear nothing"); SETT("one two three"); SEL(4, 4); tell(h, "clear", WM_CLEAR, 0, 0); SHOW();
        clip("PASTE");
        put("paste"); SETT("one two three"); SEL(4, 7); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        UNDO(); UNDO();
        put("paste twice"); SETT("one"); SEL(3, 3); tell(h, "paste", WM_PASTE, 0, 0); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        UNDO();
        put("paste, type"); SETT("one"); SEL(3, 3); tell(h, "paste", WM_PASTE, 0, 0); TYPE('x'); SHOW();
        UNDO();
        put("repl"); SETT("one two three"); SEL(4, 7); REPL(FALSE, "2"); SHOW();
        UNDO();
        put("repl undo"); SETT("one two three"); SEL(4, 7); REPL(TRUE, "2"); SHOW();
        UNDO(); UNDO();
        put("type, repl"); SETT("one two three"); SEL(3, 3); TYPE('1'); REPL(FALSE, "2"); SHOW();
        UNDO();
        put("type, repl undo"); SETT("one two three"); SEL(3, 3); TYPE('1'); REPL(TRUE, "2"); SHOW();
        UNDO();
        put("repl nothing"); SETT("one two three"); SEL(3, 3); TYPE('1'); REPL(FALSE, ""); SHOW();
        put("repl undo nothing"); SETT("one two three"); SEL(3, 3); TYPE('1'); REPL(TRUE, ""); SHOW();
        UNDO();
        put("emptied"); SETT("one"); SEL(3, 3); TYPE('1'); tell(h, "empty", EM_EMPTYUNDOBUFFER, 0, 0); SHOW();
        UNDO();
        put("type on"); TYPE('2'); SHOW();
        UNDO();
        put("others"); SETT("one"); SEL(3, 3); TYPE('1');
        tell(h, "undo", WM_UNDO, 0, 0); SHOW();
        TYPE(26); SHOW();
        tell(h, "key", WM_KEYDOWN, VK_BACK, 1); SHOW();
        put("modify"); SETT("one"); SEL(3, 3); TYPE('1'); tell(h, "mod", EM_SETMODIFY, 0, 0); SHOW();
        UNDO();
        put("limit"); SETT("one"); SEL(3, 3); TYPE('1'); ask(h, EM_LIMITTEXT, 4, 0); TYPE('2'); SHOW();
        UNDO();
        ask(h, EM_LIMITTEXT, 0, 0);
        put("read only"); SETT("one"); SEL(3, 3); TYPE('1'); tell(h, "ro", EM_SETREADONLY, 1, 0); SHOW();
        UNDO();
        TYPE('2'); TYPE(26); TYPE(24); tell(h, "cut", WM_CUT, 0, 0); tell(h, "clear", WM_CLEAR, 0, 0); tell(h, "paste", WM_PASTE, 0, 0); REPL(TRUE, "R"); SHOW();
        UNDO();
        tell(h, "ro", EM_SETREADONLY, 0, 0);
        end_rec();
        if (m) {
            put("lines"); SETT("ab\r\ncd"); SEL(2, 2); TYPE('\r'); TYPE('x'); SHOW();
            UNDO(); UNDO();
            put("join"); SETT("ab\r\ncd"); SEL(4, 4); TYPE(8); SHOW();
            UNDO(); UNDO();
            put("join del"); SETT("ab\r\ncd"); SEL(2, 2); tell(h, "key", WM_KEYDOWN, VK_DELETE, 1); SHOW();
            UNDO(); UNDO();
            put("handle"); SETT("ab"); SEL(2, 2); TYPE('c'); ask(h, EM_GETHANDLE, 0, 0); SHOW();
            put("handle set"); tell(h, "set", EM_SETHANDLE, (WPARAM)ask(h, EM_GETHANDLE, 0, 0), 0); SHOW();
        }
        DestroyWindow(h);
    }
    group("undo", 0xDF22D2E7);
}

/* ------------------------------------------------------- soft line breaks */

static void soft(void)
{
    static const char *const text[] = { "ab cd ef gh", "abcdefghij", "ab\r\ncd ef gh ij\r\n", "", "abcd   ef", "a\tb\tc" };
    for (int s = 0; s < 3; s++)
        for (int k = 0; k < 6; k++) {
            HWND h = fixed(0, s < 2 ? ES_MULTILINE | ES_AUTOVSCROLL | (s ? ES_AUTOHSCROLL : 0) : 0, 5 * cw + cw / 2, 6 * lh, text[k]);
            put_n("soft %d%d", s, k);
            tell(h, "on", EM_FMTLINES, TRUE, 0);
            put_state(h);
            put_n(" len %d", (int)ask(h, WM_GETTEXTLENGTH, 0, 0), 0);
            put_lines(h);
            tell(h, "on", EM_FMTLINES, 5, 0);
            put_state(h);
            end_rec();
            SEL(4, 4);
            TYPE('X');
            put_state(h);
            UNDO();
            SEL(1, 9);
            tell(h, "copy", WM_COPY, 0, 0);
            if (OpenClipboard(top)) {
                HGLOBAL g = GetClipboardData(CF_TEXT);
                const char *p = g ? GlobalLock(g) : NULL;
                if (p) {
                    put_text(p, lstrlenA(p));
                    GlobalUnlock(g);
                }
                CloseClipboard();
            }
            SEL(6, 6);
            tell(h, "off", EM_FMTLINES, FALSE, 0);
            put_state(h);
            put_lines(h);
            tell(h, "off", EM_FMTLINES, FALSE, 0);
            end_rec();
            /* what the program gives with such ends in it */
            SETT("a\r\r\nb cd ef gh");
            put_state(h);
            put_lines(h);
            tell(h, "on", EM_FMTLINES, TRUE, 0);
            put_state(h);
            put_lines(h);
            SETT("a\r\r\nb cd ef gh");
            put_state(h);
            put_lines(h);
            end_rec();
            DestroyWindow(h);
        }
    group("soft breaks", 0x1A9A9D59);
}

/* ------------------------------------------- answers, limits, scrolling */

static void answers(void)
{
    for (int m = 0; m < 3; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL | (m == 2 ? 0 : ES_AUTOHSCROLL) : ES_AUTOHSCROLL, 10 * cw, 3 * lh, "abc def ghi jkl mno");
        put_n("answers %d", m, 0);
        tell(h, "setsel", EM_SETSEL, 1, 3); put_state(h);
        tell(h, "setsel", EM_SETSEL, 5, 2); put_state(h);
        tell(h, "setsel", EM_SETSEL, 0, -1); put_state(h);
        tell(h, "setsel", EM_SETSEL, (WPARAM)-1, 0); put_state(h);
        tell(h, "setsel", EM_SETSEL, 100, 200); put_state(h);
        tell(h, "setsel", EM_SETSEL, 3, 3); put_state(h);
        end_rec();
        put_n("size %d", m, 0);
        tell(h, "size", WM_SIZE, 0, MAKELONG(20, 20));
        put_rects(h);
        tell(h, "min", WM_SIZE, SIZE_MINIMIZED, 0);
        put_rects(h);
        tell(h, "font", WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
        tell(h, "caret", EM_SCROLLCARET, 0, 0);
        tell(h, "ro", EM_SETREADONLY, 0, 0);
        tell(h, "limit", EM_LIMITTEXT, 0, 0);
        tell(h, "getlimit", EM_GETLIMITTEXT, 0, 0);
        tell(h, "limit", EM_LIMITTEXT, 30000, 0);
        tell(h, "getlimit", EM_GETLIMITTEXT, 0, 0);
        tell(h, "thumb", EM_GETTHUMB, 0, 0);
        tell(h, "pass", EM_SETPASSWORDCHAR, '#', 0);
        put_n(" style %d", (GetWindowLongA(h, GWL_STYLE) & ES_PASSWORD) != 0, 0);
        tell(h, "getpass", EM_GETPASSWORDCHAR, 0, 0);
        tell(h, "pass", EM_SETPASSWORDCHAR, 0, 0);
        put_n(" style %d", (GetWindowLongA(h, GWL_STYLE) & ES_PASSWORD) != 0, 0);
        tell(h, "wbreak", EM_GETWORDBREAKPROC, 0, 0);
        tell(h, "tabs", EM_SETTABSTOPS, 0, 0);
        tell(h, "code", WM_GETDLGCODE, 0, 0);
        end_rec();
        put_n("keys %d", m, 0);
        tell(h, "left", WM_KEYDOWN, VK_LEFT, 1);
        tell(h, "f1", WM_KEYDOWN, VK_F1, 1);
        tell(h, "tab", WM_CHAR, 9, 1);
        tell(h, "cr", WM_CHAR, 13, 1);
        tell(h, "lf", WM_CHAR, 10, 1);
        tell(h, "esc", WM_CHAR, 27, 1);
        tell(h, "ctl", WM_CHAR, 2, 1);
        tell(h, "copy", WM_COPY, 0, 0);
        SEL(0, 2);
        tell(h, "copy", WM_COPY, 0, 0);
        put_state(h);
        end_rec();
        put_n("line %d", m, 0);
        for (int i = -1; i < 5; i++) {
            char b[40] = "";
            *(WORD *)b = 30;
            put_n(" %d:%d", i, (int)ask(h, EM_LINEINDEX, (WPARAM)i, 0));
            if (i >= 0) {
                int n = (int)ask(h, EM_GETLINE, (WPARAM)i, (LPARAM)b);
                put_text(b, n);
            }
        }
        for (int i = -1; i < 25; i += 3)
            put_n(" %d>%d", i, (int)ask(h, EM_LINEFROMCHAR, (WPARAM)i, 0));
        SEL(1, 6);
        for (int i = -1; i < 25; i += 3)
            put_n(" %d_%d", i, (int)ask(h, EM_LINELENGTH, (WPARAM)i, 0));
        end_rec();
        DestroyWindow(h);
    }
    group("answers", 0xD2F0D396);
}

static void scrolls_of(void)
{
    static const int code[] = { SB_LINEDOWN, SB_PAGEDOWN, SB_LINEUP, SB_PAGEUP, SB_PAGEDOWN, SB_PAGEDOWN, SB_PAGEDOWN, SB_LINEDOWN, SB_TOP, SB_BOTTOM };
    for (int s = 0; s < 4; s++) {
        HWND h = fixed(0, ES_MULTILINE | (s & 1 ? ES_AUTOVSCROLL : 0) | (s & 2 ? ES_AUTOHSCROLL : 0), 5 * cw, 3 * lh + 2,
                       "a1\r\nb2\r\nc3\r\nd4\r\ne5\r\nf6\r\ng7\r\nh8");
        put_n("EM_SCROLL %d", s, 0);
        for (int k = 0; k < 10; k++) {
            tell(h, "scr", EM_SCROLL, (WPARAM)code[k], 0);
            put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
        }
        end_rec();
        put_n("WM_VSCROLL %d", s, 0);
        for (int k = 0; k < 10; k++) {
            tell(h, "scr", WM_VSCROLL, (WPARAM)code[k], 0);
            put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
        }
        end_rec();
        put_n("EM_LINESCROLL %d", s, 0);
        static const int by[][2] = { { 0, 2 }, { 0, 100 }, { 0, -1 }, { 0, -100 }, { 1, 0 }, { 3, 1 }, { 1000, 0 }, { -2, 0 }, { -1000, 0 } };
        for (int k = 0; k < 9; k++) {
            tell(h, "scr", EM_LINESCROLL, (WPARAM)by[k][0], by[k][1]);
            put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
            put_at(h, 0);
        }
        end_rec();
        DestroyWindow(h);
    }
    HWND h = fixed(0, ES_AUTOHSCROLL, 8 * cw, lh, "abcdefghijklmnopqrstuvwxyz");
    put("single");
    for (int i = 0; i < 27; i += 2) {
        SEL(i, i);
        ask(h, EM_SCROLLCARET, 0, 0);
        put_n(" %d>%d", i, (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0));
    }
    for (int i = 26; i >= 0; i -= 2) {
        SEL(i, i);
        ask(h, EM_SCROLLCARET, 0, 0);
        put_n(" %d>%d", i, (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0));
    }
    tell(h, "scr", EM_LINESCROLL, 3, 0);
    tell(h, "scr", EM_SCROLL, SB_LINEDOWN, 0);
    end_rec();
    DestroyWindow(h);
    group("scrolling", 0x3F43CB31);
}

/* text that does not fit a control that does not scroll */
static void limits(void)
{
    static const DWORD style[] = { 0, ES_AUTOHSCROLL, ES_MULTILINE, ES_MULTILINE | ES_AUTOHSCROLL, ES_MULTILINE | ES_AUTOVSCROLL };
    static const char longer[] = "ab cd ef gh ij kl mn op", lines[] = "ab\r\ncd\r\nef\r\ngh";
    for (int s = 0; s < 5; s++) {
        HWND h = fixed(0, style[s], 6 * cw + 3, 2 * lh + 4, NULL);
        put_n("fit %d", s, 0);
        REPL(0, longer); SHOW();
        SETT(""); REPL(0, lines); SHOW();
        SETT(longer); SHOW();
        SETT(""); for (int i = 0; i < 9; i++) TYPE('a' + i); SHOW();
        if (s >= 2) {
            SETT(""); for (int i = 0; i < 4; i++) { TYPE('a' + i); TYPE('\r'); } SHOW();
        }
        clip(longer);
        SETT(""); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        clip(lines);
        SETT(""); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        SETT("ab"); ask(h, EM_LIMITTEXT, 5, 0); SEL(1, 1); REPL(0, "123456"); SHOW();
        TYPE('x'); SHOW();
        SEL(0, 2); TYPE('y'); SHOW();
        SEL(0, 1); REPL(0, "123456"); SHOW();
        clip("123456");
        SETT("ab"); SEL(1, 1); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        SETT(longer); SHOW();
        TYPE('x'); SHOW();
        DestroyWindow(h);
    }
    group("limits", 0x7C4072CC);
}

/* a word break function of the program */
static int CALLBACK by_dash(LPSTR s, int at, int n, int code)
{
    if (code == WB_ISDELIMITER)
        return at < n && s[at] == '-';
    if (code == WB_LEFT) {
        while (at > 0 && s[at - 1] == '-') at--;
        while (at > 0 && s[at - 1] != '-') at--;
        return at;
    }
    while (at < n && s[at] != '-') at++;
    while (at < n && s[at] == '-') at++;
    return at;
}
static void breaks(void)
{
    HWND h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL, 6 * cw + 3, 6 * lh, "ab-cd-ef gh ij-kl");
    put("break proc");
    put_lines(h);
    tell(h, "set", EM_SETWORDBREAKPROC, 0, (LPARAM)by_dash);
    put_n(" %d", !ask(h, EM_GETWORDBREAKPROC, 0, 0), 0);     /* SE answers with an address of its own */
    put_lines(h);
    ask(h, WM_SETTEXT, 0, (LPARAM)"ab-cd-ef gh ij-kl");
    put_lines(h);
    tell(h, "set", EM_SETWORDBREAKPROC, 0, 0);
    put_lines(h);
    ask(h, WM_SETTEXT, 0, (LPARAM)"ab-cd-ef gh ij-kl");
    put_lines(h);
    end_rec();
    /* tab stops, in quarters of the dialog unit */
    ask(h, WM_SETTEXT, 0, (LPARAM)"a\tb");
    put("tabs");
    put_at(h, 2);
    int four[] = { 16, 32, 48 };
    tell(h, "one", EM_SETTABSTOPS, 1, (LPARAM)four); put_at(h, 2);
    tell(h, "three", EM_SETTABSTOPS, 3, (LPARAM)four); put_at(h, 2);
    tell(h, "none", EM_SETTABSTOPS, 0, 0); put_at(h, 2);
    end_rec();
    DestroyWindow(h);
    group("breaks", 0xEB8EC1CC);
}

/* ------------------------------------------------------------ second look */

static void put_window(HWND h)
{
    RECT c, w;
    GetClientRect(h, &c);
    GetWindowRect(h, &w);
    put_n(" b%d e%d", (GetWindowLongA(h, GWL_STYLE) & WS_BORDER) != 0, (GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_CLIENTEDGE) != 0);
    put_n(" nc%d,%d", (int)(w.right - w.left - c.right), (int)(w.bottom - w.top - c.bottom));
}
static void put_top(HWND h)
{
    LRESULT r = ask(h, EM_POSFROMCHAR, 0, 0);
    put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
    put("/");
    put_c((short)LOWORD(r), cw);
}
static void put_bar(HWND h, int bar)
{
    SCROLLINFO i = { sizeof i, SIF_ALL, 0, 0, 0, 0, 0 };
    int ok = GetScrollInfo(h, bar, &i);
    put_n(" bar%d:%d", bar, ok);
    put_n(" %d..%d", i.nMin, i.nMax);
    put_n(" p%d at %d", (int)i.nPage, i.nPos);
}
static void put_caret(HWND h)
{
    POINT p = { -9, -9 };
    (void)h;
    GetCaretPos(&p);
    put(" caret ");
    if (p.x < -10000)                       /* out of sight */
        put("away");
    else
        put_xy(p.x, p.y);
}

static void more_frames(void)
{
    for (int m = 0; m < 2; m++)
        for (int f = 0; f < 4; f++) {
            HWND h = fixed(frames[f].ex, frames[f].style | (m ? ES_MULTILINE : 0), 10 * cw, 4 * lh, "abc def ghi jk");
            put_n("frame %d%d", m, f);
            put_window(h);
            if (m)
                for (int d = -1; d < 5; d++) {
                    RECT r = { cw, 0, 3 * cw, lh + d };
                    ask(h, EM_SETRECT, 0, 0);
                    ask(h, EM_SETRECT, 0, (LPARAM)&r);
                    put_rects(h);
                    SetRect(&r, cw, 0, cw + d, 2 * lh);
                    ask(h, EM_SETRECT, 0, 0);
                    ask(h, EM_SETRECT, 0, (LPARAM)&r);
                    put_rects(h);
                }
            put_drawn(h);
            end_rec();
            if (m) {
                RECT r = { 2 * cw, lh, 7 * cw, 3 * lh + 3 };
                ask(h, EM_SETMARGINS, 3, MAKELONG(4, 3));
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                InvalidateRect(h, NULL, TRUE);
                put("margins and rect"); put_rects(h); put_drawn(h);
                ask(h, EM_SETMARGINS, 3, MAKELONG(4, 3));
                put(" same"); put_rects(h);
                ask(h, EM_SETMARGINS, 3, MAKELONG(6, 0));
                put(" other"); put_rects(h);
                ask(h, WM_SETTEXT, 0, (LPARAM)"a");
                put(" text"); put_rects(h);
                SetWindowPos(h, NULL, 0, 0, 12 * cw, lh / 2, SWP_NOZORDER | SWP_NOMOVE);
                put(" low"); put_rects(h);
                end_rec();
            }
            DestroyWindow(h);
        }
    group("frames", 0x3D208315);
}

static void texts_in(void)
{
    static const char *const t[] = { "a\nb\r\nc\rd", "a\n\nb", "a\r\r\nb", "\r\n", "a\r", "a\n", "abcd\r\r\r\nef", "\r\r\r\n", "ab\r\r\ncd\r\nef\r\r\n", "abcdefghij\nk\rlm" };
    for (int m = 0; m < 2; m++)
        for (int k = 0; k < 10; k++) {
            HWND h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL | (m ? ES_AUTOHSCROLL : 0), 6 * cw, 5 * lh, t[k]);
            put_n("ends %d%d", m, k);
            put_state(h);
            put_lines(h);
            for (int i = 0; i < 6; i++)
                put_at(h, i);
            put_drawn(h);
            tell(h, "off", EM_FMTLINES, 0, 0);
            put_state(h);
            tell(h, "on", EM_FMTLINES, 1, 0);
            put_state(h);
            for (int i = 0; i < 9; i++) {
                SEL(i, i);
                DWORD lo = 0;
                ask(h, EM_GETSEL, (WPARAM)&lo, 0);
                put_n(" %d>%d", i, (int)lo);
            }
            end_rec();
            DestroyWindow(h);
        }
    HWND h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL, 6 * cw, 5 * lh, "ab cd ef gh ij kl");
    put("resized");
    tell(h, "on", EM_FMTLINES, 1, 0); put_state(h);
    SetWindowPos(h, NULL, 0, 0, 9 * cw, 5 * lh, SWP_NOZORDER | SWP_NOMOVE); put_state(h); put_lines(h);
    SetWindowPos(h, NULL, 0, 0, 3 * cw, 5 * lh, SWP_NOZORDER | SWP_NOMOVE); put_state(h); put_lines(h);
    end_rec();
    SetWindowPos(h, NULL, 0, 0, 9 * cw, 5 * lh, SWP_NOZORDER | SWP_NOMOVE);
    tell(h, "on", EM_FMTLINES, 1, 0); put_state(h);
    SEL(8, 12);
    tell(h, "off", EM_FMTLINES, 0, 0); put_state(h);
    TYPE('x');
    tell(h, "on", EM_FMTLINES, 1, 0); put_state(h);
    UNDO();
    tell(h, "off", EM_FMTLINES, 0, 0); put_state(h);
    UNDO();
    end_rec();
    /* the keys next to such an end */
    SETT("ab\r\r\ncd"); SEL(5, 5); TYPE(8); SHOW();
    SETT("ab\r\r\ncd"); SEL(2, 2); tell(h, "del", WM_KEYDOWN, VK_DELETE, 1); SHOW();
    SETT("ab\r\r\ncd"); SEL(2, 2); tell(h, "right", WM_KEYDOWN, VK_RIGHT, 1); put_state(h);
    tell(h, "left", WM_KEYDOWN, VK_LEFT, 1); SHOW();
    SETT("ab\r\ncd"); SEL(2, 2); tell(h, "right", WM_KEYDOWN, VK_RIGHT, 1); put_state(h);
    tell(h, "left", WM_KEYDOWN, VK_LEFT, 1); SHOW();
    SETT("ab\r\ncd"); SEL(3, 3); TYPE('x'); SHOW();
    SETT("ab\r\ncd"); SEL(3, 3); TYPE(8); SHOW();
    SETT("ab\ncd"); SEL(3, 3); TYPE(8); SHOW();
    SETT(""); REPL(1, "ab\ncd"); put_lines(h); SHOW();
    clip("ab\ncd\n\ne");
    SETT(""); tell(h, "paste", WM_PASTE, 0, 0); put_lines(h); SHOW();
    DestroyWindow(h);
    group("line ends", 0xAB2CFBE0);
}

static void more_undo(void)
{
    for (int m = 0; m < 2; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, 20 * cw, 4 * lh, NULL);
        put_n("undo+ %d back, type elsewhere", m, 0);
        SETT("one two three"); SEL(3, 3); TYPE(8); SEL(8, 8); TYPE('x'); SHOW(); UNDO(); UNDO();
        put("back, back elsewhere"); SETT("one two three"); SEL(3, 3); TYPE(8); SEL(8, 8); TYPE(8); SHOW(); UNDO(); UNDO();
        put("back, over sel elsewhere"); SETT("one two three"); SEL(3, 3); TYPE(8); SEL(7, 9); TYPE('x'); SHOW(); UNDO();
        put("back, over sel here"); SETT("one two three"); SEL(3, 3); TYPE(8); SEL(2, 4); TYPE('x'); SHOW(); UNDO();
        put("type, over sel of it"); SETT("one two three"); SEL(3, 3); TYPE('1'); TYPE('2'); SEL(4, 5); TYPE('x'); SHOW(); UNDO();
        put("type, type before"); SETT("one two three"); SEL(3, 3); TYPE('1'); SEL(3, 3); TYPE('2'); SHOW(); UNDO();
        put("type, type inside"); SETT("one two three"); SEL(3, 3); TYPE('1'); TYPE('2'); SEL(4, 4); TYPE('3'); SHOW(); UNDO();
        put("cut, cut"); SETT("one two three"); SEL(4, 6); tell(h, "cut", WM_CUT, 0, 0); SEL(4, 6); tell(h, "cut", WM_CUT, 0, 0); SHOW(); UNDO();
        put("cut, paste"); SETT("one two three"); SEL(4, 6); tell(h, "cut", WM_CUT, 0, 0); tell(h, "paste", WM_PASTE, 0, 0); SHOW(); UNDO();
        put("sel around del"); SETT("one two three"); SEL(5, 5); TYPE(8); SEL(2, 6); TYPE(8); SHOW(); UNDO();
        put("undo, type"); SETT("one"); SEL(3, 3); TYPE('1'); UNDO(); SEL(3, 3); TYPE('2'); TYPE('3'); SHOW(); UNDO();
        put("undo of over, type"); SETT("one two three"); SEL(4, 7); TYPE('1'); UNDO(); SEL(7, 7); TYPE('2'); SHOW(); UNDO();
        put("nothing to back"); SETT("one"); SEL(0, 0); TYPE(8); SEL(3, 3); tell(h, "del", WM_KEYDOWN, VK_DELETE, 1); SHOW();
        put("repl undo same"); SETT("one"); SEL(0, 0); REPL(1, "a"); REPL(1, "b"); SHOW(); UNDO();
        put("repl sel by nothing"); SETT("one two"); SEL(0, 3); REPL(1, ""); SHOW(); UNDO();
        put("NULL"); SETT("one two"); SEL(0, 3); tell(h, "repl", EM_REPLACESEL, 1, 0); SHOW(); tell(h, "text", WM_SETTEXT, 0, 0); SHOW();
        put("sized"); SETT("one"); SEL(3, 3); TYPE('1'); SetWindowPos(h, NULL, 0, 0, 14 * cw, 4 * lh, SWP_NOZORDER | SWP_NOMOVE); SHOW();
        put("limit in the middle"); SETT("one"); ask(h, EM_LIMITTEXT, 5, 0); SEL(1, 2); REPL(1, "12345"); SHOW(); UNDO(); UNDO();
        put("ctl"); SETT("one"); SEL(0, 3); SHOW();
        ask(h, EM_LIMITTEXT, 100, 0);
        clip("CLIP");
        SEL(0, 3);
        TYPE(24); SHOW(); TYPE(22); SHOW(); SEL(0, 2); TYPE(3); TYPE(22); SHOW();
        ask(h, EM_SETPASSWORDCHAR, '*', 0);
        put("password"); SETT("one"); clip("CLIP"); SEL(0, 3); tell(h, "copy", WM_COPY, 0, 0); tell(h, "cut", WM_CUT, 0, 0); TYPE(24); SHOW();
        TYPE(22); SHOW();
        UNDO();
        DestroyWindow(h);
        /* refused for want of room, over a selection */
        h = fixed(0, m ? ES_MULTILINE : 0, 6 * cw + 3, 2 * lh + 4, NULL);
        put("no room"); SETT("ab cd"); SEL(1, 2); REPL(1, m ? "x\r\ny\r\nz" : "xxxxxxxx"); SHOW(); UNDO();
        put("no room typed"); SETT(m ? "ab\r\ncd" : "ab cd"); SEL(1, 1); TYPE('1'); TYPE(m ? '\r' : '2'); SHOW(); UNDO();
        if (m) { put("no room, line kept"); SETT("abcdef\r\ngh"); SEL(1, 1); TYPE('1'); SHOW(); UNDO(); }
        if (m) { put("too many already"); SETT("a\r\nb\r\nc\r\nd"); SEL(1, 1); TYPE('1'); SHOW(); TYPE(8); SHOW(); SEL(3, 6); TYPE('x'); SHOW(); }
        DestroyWindow(h);
    }
    group("more undo", 0x5AB691E9);
}

static void carets(void)
{
    static const char wide[] = "abcdefghijklmnopqrstuvwxyz\r\nab\r\n\r\ncdefghijklmnop\r\nq\r\nr\r\ns\r\nt\r\nu\r\nv\r\nw\r\nabcdefghijklmnopqrstuvwxyz";
    static const DWORD style[] = { ES_AUTOHSCROLL | ES_AUTOVSCROLL, ES_AUTOHSCROLL, ES_AUTOVSCROLL, 0 };
    for (int s = 0; s < 4; s++)
        for (int v = 0; v < 3; v++) {
            HWND h = fixed(0, ES_MULTILINE | style[s] | (v ? WS_VISIBLE : 0), 8 * cw, 3 * lh + 2, wide);
            if (v == 2)
                SetFocus(h);
            put_n("multi caret %d%d", s, v);
            static const int at[] = { 4, 8, 9, 10, 14, 20, 26, 20, 14, 8, 4, 0, 30, 32, 44, 49, 55, 70, 200, 60, 40, 34, 0 };
            for (int k = 0; k < 23; k++) {
                SEL(at[k], at[k]);
                put_n(" %d:", at[k], 0);
                put_top(h);
                ask(h, EM_SCROLLCARET, 0, 0);
                put_top(h);
                if (v == 2)
                    put_caret(h);
            }
            end_rec();
            put("arrows");
            static const BYTE keys[] = { VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_NEXT, VK_NEXT, VK_NEXT, VK_NEXT, VK_NEXT, VK_UP, VK_UP, VK_UP, VK_PRIOR, VK_PRIOR, VK_PRIOR, VK_PRIOR, VK_END, VK_RIGHT, VK_RIGHT, VK_LEFT, VK_LEFT, VK_HOME };
            for (int k = 0; k < 22; k++) {
                DWORD lo = 0;
                ask(h, WM_KEYDOWN, keys[k], 1);
                ask(h, EM_GETSEL, (WPARAM)&lo, 0);
                put_n(" %d:%d", keys[k], (int)lo);
                put_top(h);
            }
            end_rec();
            put("typed");
            ask(h, WM_SETTEXT, 0, (LPARAM)"");
            for (int k = 0; k < 14; k++) {
                ask(h, WM_CHAR, k % 10 == 9 ? '\r' : (WPARAM)('a' + k), 1);
                put_top(h);
            }
            for (int k = 0; k < 14; k++) {
                ask(h, WM_CHAR, 8, 1);
                put_top(h);
            }
            end_rec();
            put("line scroll");
            ask(h, WM_SETTEXT, 0, (LPARAM)wide);
            static const int by[][2] = { { 0, 100 }, { 0, -100 }, { 3, 0 }, { 5, 0 }, { 100, 0 }, { -2, 0 }, { -100, 0 }, { 1, 2 }, { 0, 4 } };
            for (int k = 0; k < 9; k++) {
                tell(h, "by", EM_LINESCROLL, (WPARAM)by[k][0], by[k][1]);
                put_top(h);
            }
            tell(h, "hs", WM_HSCROLL, SB_LINEDOWN, 0); put_top(h);
            tell(h, "hs", WM_HSCROLL, SB_LINEUP, 0); put_top(h);
            tell(h, "hs", WM_HSCROLL, SB_BOTTOM, 0); put_top(h);
            tell(h, "hs", WM_HSCROLL, SB_TOP, 0); put_top(h);
            tell(h, "vs", WM_VSCROLL, SB_BOTTOM, 0); put_top(h);
            tell(h, "vs", WM_VSCROLL, SB_TOP, 0); put_top(h);
            tell(h, "vs", WM_VSCROLL, MAKELONG(SB_THUMBPOSITION, 50), 0); put_top(h);
            tell(h, "vs", WM_VSCROLL, MAKELONG(SB_THUMBTRACK, 2), 0); put_top(h);
            tell(h, "vs", WM_VSCROLL, SB_ENDSCROLL, 0); put_top(h);
            tell(h, "es", EM_SCROLL, SB_LINEUP, 0); put_top(h);
            tell(h, "es", EM_SCROLL, 77, 0); put_top(h);
            end_rec();
            DestroyWindow(h);
        }
    SetFocus(top);
    group("carets", 0xEFA19D8A);
}

static void bars(void)
{
    for (int s = 0; s < 2; s++) {
        HWND h = fixed(0, ES_MULTILINE | WS_VSCROLL | (s ? WS_HSCROLL | ES_AUTOHSCROLL : 0) | ES_AUTOVSCROLL | WS_VISIBLE, 14 * cw, 6 * lh + (s ? GetSystemMetrics(SM_CYHSCROLL) : 0), NULL);
        put_n("bars %d", s, 0);
        put_n(" style %d %d", (GetWindowLongA(h, GWL_STYLE) & WS_VSCROLL) != 0, (GetWindowLongA(h, GWL_STYLE) & ES_AUTOVSCROLL) != 0);
        put_bar(h, SB_VERT);
        put_bar(h, SB_HORZ);
        ask(h, WM_SETTEXT, 0, (LPARAM)"a\r\nb\r\nc\r\nd\r\ne\r\nf\r\ng\r\nhhhhhhhhhhhhhhhhhhhhhh\r\ni\r\nj");
        put_lines(h);
        put_bar(h, SB_VERT);
        put_bar(h, SB_HORZ);
        ask(h, EM_LINESCROLL, 2, 3);
        put_bar(h, SB_VERT);
        put_bar(h, SB_HORZ);
        end_rec();
        DestroyWindow(h);
    }
    group("bars", 0xF4AEF321);
}

static void more_answers(void)
{
    static const DWORD lim[] = { 5, 30001, 32766, 32767, 40000, 65535, 0 };
    for (int m = 0; m < 2; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, 10 * cw, 3 * lh, "abc def ghi jkl mno");
        put_n("limits %d", m, 0);
        put_n(" %d", (int)ask(h, EM_GETLIMITTEXT, 0, 0), 0);
        for (int k = 0; k < (int)(sizeof lim / sizeof *lim); k++) {
            ask(h, EM_LIMITTEXT, lim[k], 0);
            put_n(" %d>%d", (int)lim[k], (int)ask(h, EM_GETLIMITTEXT, 0, 0));
        }
        end_rec();
        static const int sel[][2] = { { 1, 3 }, { 1, 9 }, { 9, 1 }, { 1, 14 }, { 12, 14 }, { 19, 0 }, { 0, 19 } };
        put("line of caret");
        for (int k = 0; k < 7; k++) {
            SEL(sel[k][0], sel[k][1]);
            put_n(" %d-%d", sel[k][0], sel[k][1]);
            put_n(" %d/%d", (int)ask(h, EM_LINEFROMCHAR, (WPARAM)-1, 0), (int)ask(h, EM_LINEINDEX, (WPARAM)-1, 0));
            put_n("/%d", (int)ask(h, EM_LINELENGTH, (WPARAM)-1, 0), 0);
            put_n("/%d", (int)ask(h, EM_GETSEL, 0, 0), 0);
        }
        /* shift by the keyboard leaves the caret at the front */
        end_rec();
        put("below");
        ask(h, WM_SETTEXT, 0, (LPARAM)"ab\r\ncd");
        put_hit(h, 0, 2 * lh); put_hit(h, cw, 2 * lh + 2); put_hit(h, 5 * cw, 3 * lh - 1); put_hit(h, 5 * cw, 3 * lh);
        put_n(" line %d %d", (int)ask(h, EM_LINEFROMCHAR, 100, 0), (int)ask(h, EM_LINELENGTH, 100, 0));
        put_n(" %d", (int)ask(h, EM_LINEINDEX, 100, 0), 0);
        char b[8] = "\3";
        put_n(" part %d", (int)ask(h, EM_GETLINE, 0, (LPARAM)b), 0); put_text(b, 3);
        b[0] = 1;
        put_n(" part %d", (int)ask(h, EM_GETLINE, 1, (LPARAM)b), 0); put_text(b, 3);
        end_rec();
        put("focus");
        ShowWindow(h, SW_SHOW);
        SEL(1, 2);
        nseen = 0;
        SetFocus(h);
        seen[nseen] = 0; put(seen);
        put_caret(h);
                nseen = 0;
        SetFocus(top);
        seen[nseen] = 0; put(seen);
        put_state(h);
        end_rec();
        DestroyWindow(h);
        for (int side = 1; side < 3; side++) {
            h = fixed(0, (m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL) | WS_VISIBLE | (DWORD)side, 10 * cw, 3 * lh, "");
            put_n("caret %d%d", m, side);
            SetFocus(h);
            put_caret(h);
            for (int i = 0; i < 16; i++) {
                TYPE('a' + i);
                put_caret(h);
                put_at(h, 0);
            }
            end_rec();
            SetFocus(top);
            DestroyWindow(h);
        }
    }
    HWND h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL, 60 * cw, 3 * lh, "a\tb\tc\td\te\tf");
    static int stops[] = { 16, 40, 44 }, odd[] = { 5, 7 };
    put("stops"); for (int i = 2; i < 12; i += 2) put_at(h, i);
    ask(h, EM_SETTABSTOPS, 3, (LPARAM)stops); put(" three"); for (int i = 2; i < 12; i += 2) put_at(h, i);
    ask(h, EM_SETTABSTOPS, 1, (LPARAM)odd); put(" five"); for (int i = 2; i < 12; i += 2) put_at(h, i);
    ask(h, EM_SETTABSTOPS, 2, (LPARAM)odd); put(" two"); for (int i = 2; i < 12; i += 2) put_at(h, i);
    end_rec();
    DestroyWindow(h);
    group("more answers", 0x131E8CC9);
}

/* the keys of a dialog, a control that is not a child, nothing to paste */
static void outside(void)
{
    static const int key[] = { VK_TAB, VK_RETURN, VK_ESCAPE, 'A' }, chr[] = { 9, 13, 10, 27, 'a' };
    for (int m = 0; m < 4; m++) {
        HWND h = fixed(0, (m & 1 ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL) | (m & 2 ? ES_WANTRETURN : 0), 12 * cw, 4 * lh, "");
        for (int dlg = 0; dlg < 2; dlg++) {
            put_n("dialog %d %d", m, dlg);
            if (dlg) {
                MSG q = { h, WM_KEYDOWN, VK_TAB, 0xF0001, 0, { 0, 0 } };
                tell(h, "code", WM_GETDLGCODE, VK_TAB, (LPARAM)&q);
            } else
                tell(h, "code", WM_GETDLGCODE, 0, 0);
            for (int b = 0; b < 2; b++) {
                HWND ok = b ? CreateWindowExA(0, "BUTTON", "", WS_CHILD, 0, 0, 5, 5, top, (HMENU)55, GetModuleHandleA(NULL), NULL) : NULL;
                for (int k = 0; k < 4; k++) {
                    MSG q;
                    put_n(" k%d", key[k], 0);
                    nseen = 0;
                    ask(h, WM_KEYDOWN, (WPARAM)key[k], 1);
                    if (nseen < (int)sizeof seen - 1) seen[nseen++] = ',';
                    while (PeekMessageA(&q, top, WM_CLOSE, WM_CLOSE, PM_REMOVE))
                        DispatchMessageA(&q);
                    if (ok && PeekMessageA(&q, ok, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE))
                        put_n("<%d>", (int)q.wParam, 0);
                    seen[nseen] = 0;
                    put(seen);
                }
                if (ok)
                    DestroyWindow(ok);
            }
            nseen = 0;
            for (int k = 0; k < 5; k++)
                TYPE(chr[k]);
            SHOW();
        }
        DestroyWindow(h);
    }
    for (int k = 0; k < 4; k++) {
        HWND h = CreateWindowExA(0, "EDIT", "", (k & 1 ? WS_POPUP : 0) | (k & 2 ? ES_MULTILINE : 0), 0, 0, 100, 50, top, NULL, GetModuleHandleA(NULL), NULL);
        nseen = 0;
        put_n("owned %d", k, 0);
        TYPE('a');
        REPL(FALSE, "b");
        SHOW();
        DestroyWindow(h);
    }
    for (int m = 0; m < 2; m++) {
        HWND h = fixed(0, m ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, 12 * cw, 4 * lh, NULL);
        put_n("no clip %d", m, 0);
        if (OpenClipboard(top)) { EmptyClipboard(); CloseClipboard(); }
        SETT("abcd"); SEL(1, 3); tell(h, "paste", WM_PASTE, 0, 0); SHOW(); UNDO();
        SETT("abcd"); SEL(1, 3); TYPE(22); SHOW();
        SETT("abcd"); SEL(2, 2); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        clip("");
        put("empty"); SETT("abcd"); SEL(1, 3); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        SETT("abcd"); SEL(2, 2); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        clip("\r\nx");
        put("line end"); SETT("abcd"); SEL(1, 3); tell(h, "paste", WM_PASTE, 0, 0); SHOW();
        DestroyWindow(h);
    }
    group("outside", 0x201ECC0A);
}

static void narrow(void)
{
    for (int m = 0; m < 2; m++)
        for (int f = 0; f < 3; f++) {
            HWND h = fixed(frames[f].ex, frames[f].style | (m ? ES_MULTILINE : 0), 10 * cw, 3 * lh, "abc");
            ShowWindow(h, SW_SHOW);
            put_n("narrow %d%d", m, f);
            ask(h, EM_SETMARGINS, 3, MAKELONG(9, 7));
            for (int n = f == 2 ? 5 : 0; n < 32; n++) {     /* below that the window has no room for its edge */
                RECT r;
                SetWindowPos(h, NULL, 0, 0, n, 3 * lh, SWP_NOZORDER | SWP_NOMOVE);
                ask(h, EM_GETRECT, 0, (LPARAM)&r);
                put_n(" %d..%d", (int)r.left, (int)r.right);
            }
            put_n("/%d", cw, 0);
            end_rec();
            put("set");
            SetWindowPos(h, NULL, 0, 0, 10 * cw, 3 * lh, SWP_NOZORDER | SWP_NOMOVE);
            for (int n = 0; m && n < 32; n++) {
                RECT r = { 10, 0, 10 + n, 2 * lh };
                ask(h, EM_SETRECT, 0, 0);
                ask(h, EM_SETRECT, 0, (LPARAM)&r);
                ask(h, EM_GETRECT, 0, (LPARAM)&r);
                put_n(" %d..%d", (int)r.left, (int)r.right);
            }
            end_rec();
            ask(h, EM_SETRECT, 0, 0);
            ShowWindow(h, SW_SHOW);
            SetFocus(h);
            put_caret(h);
            SetFocus(top);
            end_rec();
            DestroyWindow(h);
        }
    group("narrow", 0xA4093409);
}

static void steps(void)
{
    HWND h = fixed(0, ES_AUTOHSCROLL, 9 * cw + 3, lh, "abcdefghijklmnopqrstuvwxyz");
    ShowWindow(h, SW_SHOW);
    put("single");
    for (int v = 0; v < 2; v++) {
        for (int i = 0; i < 27; i += 3) { SEL(i, i); put_top(h); ask(h, EM_SCROLLCARET, 0, 0); put_top(h); }
        for (int i = 26; i >= 0; i -= 3) { SEL(i, i); put_top(h); ask(h, EM_SCROLLCARET, 0, 0); put_top(h); }
        SetFocus(h);
    }
    end_rec();
    for (int i = 0; i < 27; i++) { ask(h, WM_KEYDOWN, VK_RIGHT, 1); put_top(h); put_caret(h); }
    end_rec();
    for (int i = 0; i < 27; i++) { ask(h, WM_KEYDOWN, VK_LEFT, 1); put_top(h); }
    ask(h, WM_KEYDOWN, VK_END, 1); put_top(h);
    for (int i = 0; i < 24; i++) { ask(h, WM_CHAR, 8, 1); put_top(h); }
    end_rec();
    SetFocus(top);
    DestroyWindow(h);
    h = fixed(0, ES_AUTOHSCROLL, 20 * cw, lh, NULL);
    put("undo caret"); SETT("one"); SEL(3, 3); TYPE('1'); TYPE('2'); SEL(3, 5); UNDO();
    SETT("one"); SEL(3, 3); TYPE('1'); TYPE('2'); SEL(5, 3); UNDO();
    SETT("one"); SEL(3, 3); TYPE('1'); TYPE('2'); SEL(3, 4); UNDO();
    SETT("one two"); SEL(3, 5); TYPE(8); UNDO(); SEL(1, 1); UNDO(); end_rec();
    SETT("one two"); SEL(3, 5); TYPE(8); UNDO(); SEL(1, 2); UNDO();
    SETT("one two"); SEL(3, 5); TYPE(8); UNDO(); SEL(5, 5); UNDO();
    SETT("one"); SEL(3, 3); TYPE('1'); SEL(1, 2); UNDO(); end_rec();
    DestroyWindow(h);
    /* a character that does not fit is not drawn */
    for (int x = 0; x < 9; x++) {
        h = fixed(0, ES_AUTOHSCROLL, 9 * cw + x, lh, "HHHHHHHHHHHHHHHHHHHH");
        put_n("part %d", x, 0);
        put_drawn(h);
        SEL(20, 20);
        put_top(h);
        put_drawn(h);
        end_rec();
        DestroyWindow(h);
    }
    for (int s = 0; s < 2; s++) {
        h = fixed(0, ES_MULTILINE | ES_AUTOHSCROLL | ES_AUTOVSCROLL | (s ? WS_HSCROLL : 0), 11 * cw + 3, 6 * lh, "");
        char *big = (char *)GlobalAlloc(GPTR, 1000);
        for (int i = 0; i < 300; i++) big[i] = 'a';
        ask(h, WM_SETTEXT, 0, (LPARAM)big);
        GlobalFree(big);
        put_n("wide %d", s, 0);
        tell(h, "th", WM_HSCROLL, MAKELONG(SB_THUMBPOSITION, 100), 0); put_top(h);
        tell(h, "tt", WM_HSCROLL, MAKELONG(SB_THUMBTRACK, 50), 0); put_top(h);
        ask(h, EM_LINESCROLL, (WPARAM)-1000, 0);
        for (int i = 0; i < 60; i += 4) { SEL(i, i); ask(h, EM_SCROLLCARET, 0, 0); put_top(h); }
        for (int i = 60; i >= 0; i -= 4) { SEL(i, i); ask(h, EM_SCROLLCARET, 0, 0); put_top(h); }
        end_rec();
        DestroyWindow(h);
    }
    for (int side = 0; side < 3; side++) {
        h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL | (DWORD)side, 9 * cw, 5 * lh, "abcd ef ghi\r\njk lmnopqrstuvw\r\n");
        put_n("wrapped %d", side, 0);
        put_lines(h);
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 9; x += 2)
                put_hit(h, x * cw + 1, y * lh + 1);
        end_rec();
        DestroyWindow(h);
    }
    group("steps", 0xAA4F198B);
}

/* One letter for each thing done to the control. Capital letters of the keys
 * are without Shift. */
static void do_step(HWND h, char c)
{
    static const struct { char c; int vk; } keys[] = {
        { 'L', VK_LEFT }, { 'R', VK_RIGHT }, { 'U', VK_UP }, { 'D', VK_DOWN }, { 'H', VK_HOME }, { 'E', VK_END }, { 'P', VK_PRIOR }, { 'N', VK_NEXT },
    };
    int x = cw * 12 + cw / 3, y = lh + 3;
    BYTE ks[256];
    DWORD lo, hi;
    ask(h, EM_GETSEL, (WPARAM)&lo, (LPARAM)&hi);
    for (int i = 0; i < 8; i++) {
        int shift = c == keys[i].c + 32;
        if (!shift && c != keys[i].c)
            continue;
        GetKeyboardState(ks);
        ks[VK_SHIFT] = shift ? 0x80 : 0;
        SetKeyboardState(ks);
        ask(h, WM_KEYDOWN, (WPARAM)keys[i].vk, 1);
        ks[VK_SHIFT] = 0;
        SetKeyboardState(ks);
        return;
    }
    switch (c) {
    case 'x': ask(h, WM_CHAR, 'x', 1); break;
    case 'b': ask(h, WM_CHAR, 8, 1); break;
    case 'X': ask(h, WM_KEYDOWN, VK_DELETE, 1); break;
    case '\r': ask(h, WM_CHAR, '\r', 1); break;
    case '0': ask(h, EM_REPLACESEL, 0, (LPARAM)""); break;
    case '*': ask(h, EM_REPLACESEL, 0, (LPARAM)"yyyy yyyy yyyy yyyy "); break;
    case 'z': ask(h, WM_UNDO, 0, 0); break;
    case '=': ask(h, EM_SETSEL, hi, (LPARAM)hi); break;
    case '-': ask(h, EM_LINESCROLL, 0, -10); break;
    case '+': ask(h, EM_LINESCROLL, 0, 10); break;
    case '.': ask(h, EM_SCROLLCARET, 0, 0); break;
    case 'f': SetFocus(top); SetFocus(h); break;
    case '?': put_n(" (%d)", (int)ask(h, EM_LINEINDEX, (WPARAM)-1, 0), 0); break;
    case 'm':                                           /* past the end of the second line */
        ask(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        ask(h, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
        break;
    case 'M':                                           /* from there to the end of the next */
        ask(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        ask(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x, y + lh));
        ask(h, WM_LBUTTONUP, 0, MAKELPARAM(x, y + lh));
        break;
    }
}

/* The caret where a line is broken: at the end of the first part or at the
 * start of the second, and how far the control scrolls to show it. */
static void breaks_and_caret(void)
{
    static const char *const texts[] = { "aaaa bbbbb ", "abcdefghijkl", "aaaa bbbb\r\n", "aaaa bbbbbbb " };
    static const char *const steps[] = {
        "E", "EEE", "ELE", "ERE", "EHH", "EUUE", "EDDE", "EN", "EP", "ENP", "ENND", "E-.", "E+.", "Ef", "Exx", "Ebb", "EX", "E0", "Exz", "E=E", "E?D?", "E\rb",
        "eu", "ed", "eh", "Elrud", "m", "mL", "mH", "mU", "mD", "mx", "m=", "m?", "m+.", "ME", "HE", "xEx", "-D", "-U", "-N", "-P", "+D", "+U", "+N", "+P",
        "-DDD", "+UUU", "-L", "+R", "-H", "+E", "+x", "-b", "-X", "+*", "-*", "NN", "PP",
    };
    static char text[1000];
    MSG m;
    while (PeekMessageA(&m, NULL, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE))
        ;                               /* the state of the keys is known from here on */
    for (int t = 0; t < 4; t++)
        for (int side = 0; side < (t == 3 ? 3 : 1); side++)
            for (int k = 0; k < (int)(sizeof steps / sizeof *steps); k++) {
                text[0] = 0;
                for (int i = 0; i < 50; i++)
                    lstrcatA(text, texts[t]);
                HWND h = fixed(0, ES_MULTILINE | ES_AUTOVSCROLL | WS_VISIBLE | (DWORD)side, cw * 12 + cw * 2 / 3, lh * 4 + lh / 2, text);
                SetFocus(h);
                ask(h, EM_LINESCROLL, 0, 20);
                int at = (int)ask(h, EM_LINEINDEX, 21, 0) + 3;
                ask(h, EM_SETSEL, (WPARAM)at, at);
                put_n("text %d side %d", t, side);
                for (const char *s = steps[k]; *s; s++) {
                    DWORD lo, hi;
                    POINT p = { 0, 0 };
                    char name[4] = { ' ', *s == '\r' ? 'n' : *s, 0 };
                    do_step(h, *s);
                    GetCaretPos(&p);
                    ask(h, EM_GETSEL, (WPARAM)&lo, (LPARAM)&hi);
                    put(name);
                    put_n(" %d-%d", (int)lo, (int)hi);
                    put_n(" top %d", (int)ask(h, EM_GETFIRSTVISIBLELINE, 0, 0), 0);
                    if (p.x < 0)
                        put(" hidden");
                    else
                        put_n(" at %d,%d", (int)p.x / cw, (int)p.y / lh);
                }
                end_rec();
                SetFocus(top);
                DestroyWindow(h);
            }
    group("caret at a break", 0x47A7217);
}

/* what is selected and on which side the caret stands */
static void put_sel(HWND h)
{
    DWORD lo = 0, hi = 0;
    POINT p = { 0, 0 };
    ask(h, EM_GETSEL, (WPARAM)&lo, (LPARAM)&hi);
    GetCaretPos(&p);
    put_n(" %d-%d", (int)lo, (int)hi);
    if (p.x < 0)
        put(" hidden");
    else
        put_n("@%d,%d", (int)p.x / cw, (int)p.y / lh);
}
static void key_with(HWND h, int vk, int shift, int ctrl)
{
    BYTE ks[256];
    GetKeyboardState(ks);
    ks[VK_SHIFT] = shift ? 0x80 : 0;
    ks[VK_CONTROL] = ctrl ? 0x80 : 0;
    SetKeyboardState(ks);
    ask(h, WM_KEYDOWN, (WPARAM)vk, 1);
    ks[VK_SHIFT] = ks[VK_CONTROL] = 0;
    SetKeyboardState(ks);
}
/* the middle of a character's left half, or right of the end */
static LPARAM point_of(HWND h, int pos)
{
    LRESULT r = ask(h, EM_POSFROMCHAR, (WPARAM)pos, 0);
    if (r == -1) {
        r = ask(h, EM_POSFROMCHAR, (WPARAM)(pos - 1), 0);
        if (r == -1)
            r = 0;
        r += cw;
    }
    return r + MAKELONG(2, 3);
}

/* Words: a double click, the mouse moved on after it, and the arrows with
 * Ctrl, from every position; the arrows with a selection. */
static void words(void)
{
    static const struct { const char *text; DWORD style; int cells; } t[] = {
        { "one  two, three.four   (five) six_7 -8  ", ES_AUTOHSCROLL, 45 },
        { "  a\xE9\xFF\x9A \xCF\xF0\xE8 \xA0 b\xD7" "c", ES_AUTOHSCROLL, 45 },
        { "", ES_AUTOHSCROLL, 20 },
        { "    ", ES_AUTOHSCROLL, 20 },
        { "pass word", ES_AUTOHSCROLL | ES_PASSWORD, 20 },
        { "one two  \r\nthree\t four\r\n\r\n  five", ES_MULTILINE | ES_AUTOHSCROLL, 45 },
        { "one two   three four, five  sixseven eight", ES_MULTILINE, 11 },
        { "abcdefghijklmnop  q", ES_MULTILINE, 6 },
        { "one\rtwo\nsix \r\r\nten", ES_MULTILINE, 12 },
        { "a\r\nb c\r\n\r\nd  e\r\n", ES_MULTILINE, 12 },
        { "a\r\nb c\r\r d", 0, 40 },
    };
    static const int arrows[] = { VK_LEFT, VK_RIGHT, VK_HOME, VK_END, VK_UP, VK_DOWN };
    for (int k = 0; k < (int)(sizeof t / sizeof *t); k++) {
        HWND h = fixed(0, t[k].style | WS_VISIBLE, cw * t[k].cells, lh * 8, t[k].text);
        int n = lstrlenA(t[k].text);
        SetFocus(h);
        put_n("text %d", k, 0);
        end_rec();
        for (int p = 0; p <= n; p++) {
            LPARAM at = point_of(h, p);
            put_n("double click %d", p, 0);
            ask(h, EM_SETSEL, 0, 0);
            ask(h, WM_LBUTTONDOWN, MK_LBUTTON, at);
            ask(h, WM_LBUTTONUP, 0, at);
            ask(h, WM_LBUTTONDBLCLK, MK_LBUTTON, at);
            put_sel(h);
            ask(h, WM_MOUSEMOVE, MK_LBUTTON, at);
            put_sel(h);
            ask(h, WM_LBUTTONUP, 0, at);
            put_sel(h);
            key_with(h, VK_RIGHT, 1, 0);
            put_sel(h);
            end_rec();
        }
        for (int y = 0; y < 5; y++) {
            LPARAM at = MAKELPARAM(cw * t[k].cells - 2, y * lh + 3);
            put_n("double click right of line %d", y, 0);
            ask(h, EM_SETSEL, 0, 0);
            ask(h, WM_LBUTTONDBLCLK, MK_LBUTTON, at);
            put_sel(h);
            ask(h, WM_LBUTTONUP, 0, at);
            end_rec();
        }
        for (int p = 0; p <= n; p += 6)
            for (int q = 0; q <= n; q += 5) {
                ask(h, WM_LBUTTONDBLCLK, MK_LBUTTON, point_of(h, p));
                ask(h, WM_MOUSEMOVE, MK_LBUTTON, point_of(h, q));
                put_n("drag %d to %d", p, q);
                put_sel(h);
                ask(h, WM_LBUTTONUP, 0, point_of(h, q));
                ask(h, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, point_of(h, n / 2 - (n > 1)));
                ask(h, WM_LBUTTONUP, 0, point_of(h, n / 2 - (n > 1)));
                put_sel(h);
                end_rec();
            }
        for (int p = 0; p <= n; p++) {
            put_n("ctrl from %d", p, 0);
            for (int a = 0; a < 4; a++) {
                ask(h, EM_SETSEL, (WPARAM)p, p);
                key_with(h, arrows[a / 2], a & 1, 1);
                put_sel(h);
            }
            end_rec();
        }
        for (int back = 0; back < 2; back++)
            for (int shift = 0; shift < 4; shift++) {
                put_n("selected, back %d keys %d", back, shift);
                for (int a = 0; a < 6; a++) {
                    int p = n < (back ? 7 : 4) ? n : back ? 7 : 4;
                    ask(h, EM_SETSEL, (WPARAM)p, p);
                    for (int i = 0; i < 3; i++)
                        key_with(h, back ? VK_LEFT : VK_RIGHT, 1, 0);
                    put_sel(h);
                    put(">");
                    key_with(h, arrows[a], shift & 1, shift >> 1);
                    put_sel(h);
                }
                end_rec();
            }
        ask(h, EM_SETSEL, 0, -1);
        put("all");
        put_sel(h);
        key_with(h, VK_LEFT, 0, 0);
        put_sel(h);
        ask(h, EM_SETSEL, 0, -1);
        key_with(h, VK_RIGHT, 0, 0);
        put_sel(h);
        end_rec();
        SetFocus(top);
        DestroyWindow(h);
    }
    group("words", 0xB9D2EF93);
}

/* EM_SETWORDBREAKPROC: when a program's function is asked, and how the
 * answers are used */
static int nasked, say_no;
static int CALLBACK word_proc(LPSTR s, int at, int n, int code)
{
    if (nasked++ < 12) {
        put_n(" %c%d", code == WB_LEFT ? 'l' : code == WB_RIGHT ? 'r' : code == WB_ISDELIMITER ? 'd' : '0' + code, at);
        put_n("/%d", n, 0);
    }
    if (say_no)
        return 0;
    if (code == WB_ISDELIMITER)
        return s[at] == 'x';
    if (code == WB_LEFT) {
        while (at > 0 && s[at - 1] != 'x')
            at--;
        return at;
    }
    while (at < n && s[at] != 'x')
        at++;
    return at < n ? at + 1 : at;
}
static void own_words(void)
{
    static const char text[] = "one twoxthree xfour fivexx six";
    for (int k = 0; k < 6; k++) {
        HWND h = fixed(0, (k & 1 ? ES_MULTILINE : ES_AUTOHSCROLL) | WS_VISIBLE, cw * (k & 1 ? 12 : 40), lh * 8, text);
        SetFocus(h);
        put_n("proc %d: get %d", k, (int)ask(h, EM_GETWORDBREAKPROC, 0, 0) != 0);
        say_no = k / 2 == 1;
        nasked = 0;
        put_n(" set %d", (int)ask(h, EM_SETWORDBREAKPROC, 0, k / 2 == 2 ? 0 : (LPARAM)word_proc), 0);
        put_n(" get %d", ask(h, EM_GETWORDBREAKPROC, 0, 0) != 0, 0);   /* SE has its own address for it */
        end_rec();
        nasked = 0;
        SetWindowTextA(h, text);
        put("text");
        if (k & 1)
            put_lines(h);
        end_rec();
        for (int p = 0; p <= (int)sizeof text - 1; p += 3) {
            nasked = 0;
            put_n("double click %d", p, 0);
            ask(h, WM_LBUTTONDBLCLK, MK_LBUTTON, point_of(h, p));
            ask(h, WM_LBUTTONUP, 0, point_of(h, p));
            put_sel(h);
            end_rec();
            for (int a = 0; a < 2; a++) {
                nasked = 0;
                put_n(a ? "ctrl right %d" : "ctrl left %d", p, 0);
                ask(h, EM_SETSEL, (WPARAM)p, p);
                key_with(h, a ? VK_RIGHT : VK_LEFT, 0, 1);
                put_sel(h);
                end_rec();
            }
        }
        SetFocus(top);
        DestroyWindow(h);
    }
    group("own words", 0xBFD275A0);
}

#ifdef FIELDS_MAIN
/* margins from the font: raw numbers, the fonts differ between systems */
static void font_margins(void)
{
    static const struct { const char *face; int height; } t[] = {
        { "Arial", -11 }, { "Arial", -24 }, { "Times New Roman", -16 }, { "Times New Roman", -40 }, { "Courier New", -13 }, { "MS Sans Serif", -11 }, { "System", 16 },
        { "Tahoma", -11 }, { "Arial", -100 },
    };
    for (int k = 0; k < 9; k++)
        for (int wide = 0; wide < 3; wide++)
            for (int m = 0; m < 2; m++) {
                HFONT f = CreateFontA(t[k].height, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, t[k].face);
                HWND h = make(0, m ? ES_MULTILINE : 0, wide == 0 ? 600 : wide == 1 ? 60 : 20, 100, "abc");
                HDC dc = GetDC(h);
                HGDIOBJ of = SelectObject(dc, f);
                TEXTMETRICA tm;
                ABC abc[256];
                int a = 0, c = 0;
                char face[40];
                GetTextMetricsA(dc, &tm);
                GetTextFaceA(dc, sizeof face, face);
                if (GetCharABCWidthsA(dc, 0, 255, abc))
                    for (int i = 0; i < 256; i++) {
                        if (abc[i].abcA < a) a = abc[i].abcA;
                        if (abc[i].abcC < c) c = abc[i].abcC;
                    }
                SelectObject(dc, of);
                ReleaseDC(h, dc);
                put("font "); put(face);
                put_n(" %d multi %d", t[k].height, m);
                put_n(" wide %d ave %d", wide, (int)tm.tmAveCharWidth);
                put_n(" minA %d minC %d", a, c);
                put_n(" pitch %d max %d", tm.tmPitchAndFamily, (int)tm.tmMaxCharWidth);
                put_margins(h);
                ask(h, WM_SETFONT, (WPARAM)f, 0);
                put(" setfont"); put_margins(h);
                RECT r;
                ask(h, EM_GETRECT, 0, (LPARAM)&r);
                put_n(" rect %d..%d", (int)r.left, (int)r.right);
                ask(h, EM_SETMARGINS, 3, MAKELONG(1, 5));
                ask(h, EM_SETMARGINS, EC_LEFTMARGIN, MAKELONG(EC_USEFONTINFO, 7));
                put(" left"); put_margins(h);
                ask(h, EM_SETMARGINS, 3, MAKELONG(EC_USEFONTINFO, EC_USEFONTINFO));
                put(" both"); put_margins(h);
                ask(h, EM_SETMARGINS, 3, MAKELONG(1, 5));
                ask(h, WM_SETFONT, (WPARAM)f, 0);
                put(" again"); put_margins(h);
                if (!wide)
                    for (int way = 0; way < 4; way++)
                        for (int n = 1; n < 400; n++) {
                            SetWindowPos(h, NULL, 0, 0, n, 100, SWP_NOZORDER | SWP_NOMOVE);
                            ask(h, EM_SETMARGINS, 3, MAKELONG(way == 3 ? 40 : 9, way == 3 ? 0 : 7));
                            ask(h, EM_SETMARGINS, way == 1 ? 1 : way == 2 ? 2 : 3, MAKELONG(EC_USEFONTINFO, EC_USEFONTINFO));
                            if ((DWORD)ask(h, EM_GETMARGINS, 0, 0) != (DWORD)MAKELONG(way == 3 ? 40 : 9, way == 3 ? 0 : 7)) {
                                put_n(" from %d", n, 0);
                                put_margins(h);
                                break;
                            }
                        }
                nrec ? note(rec) : (void)0;
                nrec = 0;
                rec[0] = 0;
                DestroyWindow(h);
                DeleteObject(f);
            }
}
#endif

void test_fields(void)
{
    WNDCLASSA wc = { .lpfnWndProc = top_proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "FIELDTOP" };
    RegisterClassA(&wc);
    blue = CreateSolidBrush(BLUE);
    top = CreateWindowExA(WS_EX_TOPMOST, "FIELDTOP", "", WS_POPUP | WS_VISIBLE, 0, 0, 400, 300, NULL, NULL, wc.hInstance, NULL);
    if (!top)
        fail(CHECK, "a window for the EDIT controls");
    TEXTMETRICA tm;
    HDC dc = GetDC(top);
    HGDIOBJ of = SelectObject(dc, GetStockObject(ANSI_FIXED_FONT));
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(top, dc);
    cw = tm.tmAveCharWidth;
    lh = tm.tmHeight;
    outline = (tm.tmPitchAndFamily & TMPF_TRUETYPE) != 0;
#ifdef FIELDS_MAIN
    char t[60];
    wsprintfA(t, "cell %d x %d", cw, lh);
    note(t);
#endif
    rects();
    margins();
    set_rect();
    sides();
    hits();
    undos();
    soft();
    answers();
    scrolls_of();
    limits();
    breaks();
    more_frames();
    texts_in();
    more_undo();
    carets();
    bars();
    more_answers();
    outside();
    narrow();
    steps();
    breaks_and_caret();
    words();
    own_words();
#ifdef FIELDS_MAIN
    font_margins();
#endif
    DestroyWindow(top);
    DeleteObject(blue);
    UnregisterClassA("FIELDTOP", wc.hInstance);
}

#ifdef FIELDS_MAIN
static void say(const char *a)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
}
void note(const char *what) { say("FIELDTST: "); say(what); say("\r\n"); }
void fail(int n, const char *what)
{
    note("FAIL");
    note(what);
    ExitProcess((UINT)n);
}
void WINAPI start(void)
{
    test_fields();
    note("done");
    ExitProcess(0);
}
#endif
