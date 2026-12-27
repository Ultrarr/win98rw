/* SPDX-License-Identifier: GPL-2.0-or-later
 * The lines of a multi-line EDIT control after edits: the control finds
 * only the lines around an edit again, and they have to be the ones a
 * control gets that is given the whole text. EDITTEST.EXE (ALONE) is only
 * this, for Windows 98 too, where GUITEST does not load. It also prints the
 * lines after each edit, to compare the two systems. */
#include "guitest.h"

#define MAX_TEXT 1200
#define EDITS 400

static DWORD seed;
static int rnd(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16) % (DWORD)n);
}

/* words, blanks, tabs and line ends, up to n characters */
static int some_text(char *b, int n)
{
    int k = 0;
    while (k < n) {
        int r = rnd(40);
        if (r < 2 && k + 2 <= n) {
            b[k++] = '\r';
            b[k++] = '\n';
        } else
            b[k++] = r < 10 ? ' ' : r == 10 ? '\t' : (char)('a' + r % 26);
    }
    b[k] = 0;
    return k;
}

/* pos, or past the "\r\n" it is inside */
static int whole(const char *t, int len, int pos)
{
    return pos > 0 && pos < len && t[pos - 1] == '\r' && t[pos] == '\n' ? pos + 1 : pos;
}

static HWND edit_of(HWND parent, DWORD style, int cx, int cy)
{
    HWND h = CreateWindowExA(0, "Edit", "", WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | style, 0, 0, cx, cy, parent, NULL,
                             GetModuleHandleA(NULL), NULL);
    if (!h)
        fail(249, "an EDIT control");
    SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
    return h;
}

static void print_lines(int round, HWND ed)
{
#ifdef ALONE
    char b[1200];
    DWORD lo, hi;
    SendMessageA(ed, EM_GETSEL, (WPARAM)&lo, (LPARAM)&hi);
    int n = (int)SendMessageA(ed, EM_GETLINECOUNT, 0, 0);
    int k = wsprintfA(b, "%d: sel %lu %lu top %ld lines", round, lo, hi, SendMessageA(ed, EM_GETFIRSTVISIBLELINE, 0, 0));
    for (int i = 0; i < n && k < (int)sizeof b - 20; i++)
        k += wsprintfA(b + k, " %ld", SendMessageA(ed, EM_LINEINDEX, (WPARAM)i, 0));
    note(b);
#else
    (void)round;
    (void)ed;
#endif
}

static int same_lines(HWND a, HWND b)
{
    int n = (int)SendMessageA(a, EM_GETLINECOUNT, 0, 0);
    if (SendMessageA(b, EM_GETLINECOUNT, 0, 0) != n)
        return 0;
    for (int i = 0; i <= n; i++)
        if (SendMessageA(a, EM_LINEINDEX, (WPARAM)i, 0) != SendMessageA(b, EM_LINEINDEX, (WPARAM)i, 0))
            return 0;
    return 1;
}

/* what is on the screen now, in the lines the control can show */
static void grab(HWND ed, HDC mem, int cx, int cy)
{
    HDC dc = GetDC(ed);
    BitBlt(mem, 0, 0, cx, cy, dc, 0, 0, SRCCOPY);
    GdiFlush();
    ReleaseDC(ed, dc);
}

/* only the lines that changed are drawn after an edit: the pixels have to
 * be those of a control drawn whole */
static void same_pixels(HWND ed, int cx, int cy, int round)
{
    BITMAPINFO bi = { .bmiHeader = { sizeof bi.bmiHeader, cx, cy, 1, 24, BI_RGB, 0, 0, 0, 0, 0 } };
    void *bits[2];
    HDC mem = CreateCompatibleDC(NULL);
    HBITMAP bm[2];
    HGDIOBJ of = NULL;
    for (int i = 0; i < 2; i++) {
        bm[i] = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits[i], NULL, 0);
        if (!bm[i])
            fail(249, "a bitmap for the EDIT control");
        of = i ? (SelectObject(mem, bm[i]), of) : SelectObject(mem, bm[i]);
        grab(ed, mem, cx, cy);
        InvalidateRect(ed, NULL, TRUE);
        UpdateWindow(ed);
    }
    const BYTE *a = bits[0], *b = bits[1];
    int n = (cx * 3 + 3) / 4 * 4 * cy, at = 0;
    while (at < n && a[at] == b[at])
        at++;
    SelectObject(mem, of);
    DeleteObject(bm[0]);
    DeleteObject(bm[1]);
    DeleteDC(mem);
    if (at < n) {
        char why[80];
        wsprintfA(why, "EDIT drawn after edit %d, byte %d", round, at);
        fail(249, why);
    }
}

/* blanks at the edge of a control 12 characters wide */
static void blanks(HWND parent, int cx, int cy)
{
    static const struct { const char *text; int line[4]; } t[] = {
        { "aaaa bbbbbbb", { 0, -1 } }, { "aaaa bbbbbbb ", { 0, -1 } }, { "aaaa bbbbbbb  ", { 0, 13, -1 } },
        { "aaaa bbbbbb  ", { 0, 12, -1 } }, { "aaaa bbbbbb ", { 0, -1 } }, { "aaaa bbbbbbb \r\n", { 0, 15, -1 } },
        { "aaaa bbbbbbb  \r\n", { 0, 13, 16, -1 } }, { "aaaa bbbbbbb c", { 0, 13, -1 } }, { "aaaa bbbbbbb  c", { 0, 13, -1 } },
        { "aaaa bbbbbbb\tc", { 0, 13, -1 } }, { "aaaa bbbbbbb\t\r\nc", { 0, 15, -1 } }, { "aaaa bbbbbb \tc", { 0, 12, -1 } },
        { "aaaabbbbccccdd e", { 0, 12, -1 } }, { "aaaabbbbcccc", { 0, -1 } }, { "aaaa\r\n", { 0, 6, -1 } },
    };
    HWND ed = edit_of(parent, 0, cx, cy);
    for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) {
        SetWindowTextA(ed, t[i].text);
        for (int k = 0; k < 4; k++) {
            int at = (int)SendMessageA(ed, EM_LINEINDEX, (WPARAM)k, 0);
            if (at != t[i].line[k]) {
                char why[80];
                wsprintfA(why, "EDIT text %d: line %d at %d, not %d", i, k, at, t[i].line[k]);
#ifdef ALONE
                note(why);
#else
                fail(249, why);
#endif
                break;
            }
            if (at < 0)
                break;
        }
    }
    DestroyWindow(ed);
}

static void edits(HWND parent, DWORD style, int cx, int cy)
{
    static char text[MAX_TEXT + 1], ins[64], got[MAX_TEXT + 1];
    HWND ed = edit_of(parent, style | WS_VISIBLE | ES_NOHIDESEL, cx, cy), whole_text = edit_of(parent, style, cx, cy);
    int len = some_text(text, 300);
    SetWindowTextA(ed, text);
    for (int i = 0; i < EDITS; i++) {
        int kind = rnd(8), lo = whole(text, len, rnd(len + 1)), hi = lo, n = 0;
        if (kind < 3)
            n = some_text(ins, 1);                      /* one character typed */
        else if (kind < 5 && lo < len)
            hi = whole(text, len, lo + 1);              /* one deleted */
        else {
            hi = whole(text, len, lo + rnd(len - lo < 30 ? len - lo + 1 : 30));
            n = some_text(ins, rnd(len > 600 ? 10 : 50));
        }
        if (n > MAX_TEXT - len)
            n = 0;
        ins[n] = 0;
        SendMessageA(ed, EM_SETSEL, (WPARAM)lo, hi);
        UpdateWindow(ed);
        if (kind < 3)
            SendMessageA(ed, WM_CHAR, (WPARAM)(BYTE)ins[0], 1);
        else if (kind < 5 && lo < len)
            SendMessageA(ed, WM_CHAR, 8, 1);
        else
            SendMessageA(ed, EM_REPLACESEL, 0, (LPARAM)ins);
        /* the same in our copy */
        int d = n - (hi - lo);
        if (d > 0)
            for (int k = len; k >= hi; k--)
                text[k + d] = text[k];
        else if (d < 0)
            for (int k = hi; k <= len; k++)
                text[k + d] = text[k];
        for (int k = 0; k < n; k++)
            text[lo + k] = ins[k];
        len += d;
        print_lines(i, ed);
        UpdateWindow(ed);
        if (i % 4 == 3)
            same_pixels(ed, cx, cy, i);
        GetWindowTextA(ed, got, sizeof got);
        SetWindowTextA(whole_text, text);
        if (!same(got, text) || !same_lines(ed, whole_text)) {
            char why[100];
            wsprintfA(why, "EDIT %s after edit %d, style %lX", same(got, text) ? "lines" : "text", i, style);
#ifdef ALONE
            note(why);
            print_lines(i, whole_text);
#else
            fail(249, why);
#endif
        }
    }
    DestroyWindow(ed);
    DestroyWindow(whole_text);
}

/* new text, EM_SCROLLCARET and the scroll messages are drawn at once, also
 * while the program takes no messages (Unreal's log window) */
static int ink(HWND ed, int top, int cy)
{
    HDC dc = GetDC(ed);
    int n = 0;
    for (int y = top; y < top + cy; y++)
        for (int x = 0; x < 30; x++)
            n += GetPixel(dc, x, y) == 0;
    ReleaseDC(ed, dc);
    return n;
}

static void at_once(HWND parent, int cy)
{
    HWND ed = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, 0, 0, 120, 4 * cy,
                              parent, NULL, GetModuleHandleA(NULL), NULL);
    SendMessageA(ed, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
    UpdateWindow(ed);
    int ok = 1;
    for (int i = 0; i < 7; i++) {
        const int n = GetWindowTextLengthA(ed);
        SendMessageA(ed, EM_SETSEL, (WPARAM)n, n);
        SendMessageA(ed, EM_REPLACESEL, 0, (LPARAM)"MMM\r\n");
        SendMessageA(ed, EM_SCROLLCARET, 0, 0);
        ok &= !GetUpdateRect(ed, NULL, FALSE) && ink(ed, (i < 3 ? i : 2) * cy, cy);
    }
    SendMessageA(ed, EM_LINESCROLL, 0, -2);
    ok &= !GetUpdateRect(ed, NULL, FALSE) && ink(ed, 3 * cy, cy);
    SendMessageA(ed, WM_VSCROLL, SB_PAGEDOWN, 0);
    ok &= !GetUpdateRect(ed, NULL, FALSE) && !ink(ed, 3 * cy, cy);
    DestroyWindow(ed);
    if (!ok)
        fail(301, "an edit control drawn at once");
}

void test_edits(HWND parent)
{
    SIZE sz;
    HDC dc = GetDC(parent);
    HGDIOBJ of = SelectObject(dc, GetStockObject(ANSI_FIXED_FONT));
    GetTextExtentPoint32A(dc, "a", 1, &sz);
    SelectObject(dc, of);
    ReleaseDC(parent, dc);
    blanks(parent, sz.cx * 12 + sz.cx * 2 / 3, sz.cy * 4 + sz.cy / 2);
    at_once(parent, sz.cy);
    seed = 98;
    edits(parent, 0, sz.cx * 12 + sz.cx * 2 / 3, sz.cy * 4 + sz.cy / 2);
    edits(parent, 0, sz.cx * 30 + sz.cx * 2 / 3, sz.cy * 4 + sz.cy / 2);
    edits(parent, ES_AUTOHSCROLL, sz.cx * 12, sz.cy * 4 + sz.cy / 2);
}

#ifdef ALONE
#include "alone.h"

static void run(void)
{
    HWND top = CreateWindowExA(0, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 400, 200, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!top)
        fail(249, "a window");
    test_edits(top);
}
ALONE_MAIN("EDITTEST", run())
#endif
