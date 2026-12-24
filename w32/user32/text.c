/* USER32.DLL for win98rw: DrawText. Lines, blanks at their ends, tabs,
 * margins, "..." and results are those of Windows 98 SE, as seen in its
 * answers and pixels (docs/testing/win32.md, "DrawText"), except that
 * coordinates have 32 bits here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct dt {
    HDC dc;
    UINT f;
    int tab;                    /* pixels between tab stops, 0: a tab has no width; with DT_EXPANDTABS */
    int width;                  /* the box without the margins */
    struct w98rw_text gdi;      /* the font. With gdi.table a string is measured here, not by GDI32 */
};

/* a line as it is shown: n characters, and after a cut "..." and the end
 * of a path. Joined in one piece when there is a cut (cut_text). */
struct piece {
    const char *s;
    int n;
};

static int blank(char c) { return c == ' ' || c == '\t'; }
static int line_end(char c) { return c == '\r' || c == '\n'; }
/* "\r\n" and "\n\r" are one */
static int line_end_len(const char *s, int n) { return n > 1 && line_end(s[1]) && s[1] != s[0] ? 2 : 1; }

/* a character's width, with gdi.table */
static __attribute__((noinline)) int ask_w(struct dt *t, u8 c)
{
    INT w = 0;
    GetCharWidth32A(t->dc, c, c, &w);
    t->gdi.adv[c] = (u8)(w < 256 ? w : 0);
    return w;
}
static inline __attribute__((always_inline)) int char_w(struct dt *t, char ch)
{
    u8 c = (u8)ch;
    int w = t->gdi.adv[c];
    return (w ? w : ask_w(t, c)) + t->gdi.extra;
}

/* the width of characters that are all shown */
static int plain_w(struct dt *t, const char *s, int n)
{
    if (n <= 0)
        return 0;
    if (!t->gdi.table) {
        SIZE z;
        return GetTextExtentPoint32A(t->dc, s, n, &z) ? z.cx : 0;
    }
    int x = 0;
    for (int i = 0; i < n; i++)
        x += char_w(t, s[i]);
    return x;
}

/* the '&' at s[i]: 1 if it only marks the next character, 2 if it is the
 * first of "&&" (one is shown) */
static int prefix(const char *s, int i, int n) { return i + 1 < n && s[i + 1] == '&' ? 2 : 1; }

/* With gdi.table: s from i on, no further than n or the first character that
 * ends beyond max, or (word) the first blank or line end. *x is where it
 * starts and then where it ends, without the '&' prefixes; tabs are
 * characters. Returns where it stopped. */
static int scan(struct dt *t, const char *s, int i, int n, int max, int word, int *x)
{
    int at = *x, prefixes = !(t->f & DT_NOPREFIX), amp = 0;
    for (; i < n; i++) {
        char c = s[i];
        if (word && (u8)c <= ' ' && (blank(c) || line_end(c)))
            break;
        if (c == '&' && prefixes && !amp) {
            amp = 1;            /* the second of "&&" is shown */
            continue;
        }
        amp = 0;
        at += char_w(t, c);
        if (at > max)
            break;
    }
    *x = at;
    return i;
}
#define NO_END 0x7FFFFFFF

/* the width of s[0..n) without its '&' prefixes; tabs are characters */
static int width(struct dt *t, const char *s, int n)
{
    int x = 0, a = 0;
    if (t->f & DT_NOPREFIX)
        return plain_w(t, s, n);
    if (t->gdi.table) {
        scan(t, s, 0, n, NO_END, 0, &x);
        return x;
    }
    for (int i = 0; i < n; i++)
        if (s[i] == '&') {
            x += plain_w(t, s + a, i - a);
            a = i + 1;
            if (prefix(s, i, n) == 2)
                i++;            /* the second one is shown */
        }
    return x + plain_w(t, s + a, n - a);
}

/* whether s[0..n) is wider than w */
static int wider(struct dt *t, const char *s, int n, int w)
{
    int x = 0;
    if (!t->gdi.table || w < 0)
        return width(t, s, n) > w;
    scan(t, s, 0, n, w, 0, &x);
    return x > w;
}

/* the next tab stop after x, counted from the left edge of the text; left
 * of it (centred and right-aligned lines) the division goes towards 0, as on SE */
static int stop(struct dt *t, int x) { return t->tab ? (x / t->tab + 1) * t->tab : x; }

/* where s[0..n) ends when it starts at x */
static int ends_at(struct dt *t, const char *s, int n, int x)
{
    int a = 0;
    if (t->f & DT_EXPANDTABS)
        for (int i = 0; i < n; i++)
            if (s[i] == '\t') {
                x = stop(t, x + width(t, s + a, i - a));
                a = i + 1;
            }
    return x + width(t, s + a, n - a);
}

/* -------------------------------------------------------------- drawing */

struct out {
    int left, y, ascent;        /* tab stops count from left */
    UINT opt;
    const RECT *clip;
    const char *end;            /* of the whole text: a line broken inside "&&" */
};

static void underline(struct dt *t, const struct out *o, int x, char c)
{
    int w = plain_w(t, &c, 1);
    if (t->gdi.line) {
        gdi_text_line(t->dc, o->left + x, o->y + o->ascent + 1, w);
        return;
    }
    HPEN p = CreatePen(PS_SOLID, 1, GetTextColor(t->dc)), old = SelectObject(t->dc, p);
    MoveToEx(t->dc, o->left + x, o->y + o->ascent + 1, NULL);
    LineTo(t->dc, o->left + x + w, o->y + o->ascent + 1);
    SelectObject(t->dc, old);
    DeleteObject(p);
}

static void put(struct dt *t, const struct out *o, int x, const char *s, int n)
{
    if (n > 0)
        ExtTextOutA(t->dc, o->left + x, o->y, o->opt, o->clip, s, (UINT)n, NULL);
}

/* s[0..n) between two tabs, from x on; returns where it ends if more follows */
static int draw_run(struct dt *t, const struct out *o, const char *s, int n, int x, int more)
{
    char b[256];
    int k = 0, mark = 0;                /* the last prefix of a run is the one underlined */
    char under = 0;
    if (t->f & DT_NOPREFIX) {
        put(t, o, x, s, n);
        return more ? x + plain_w(t, s, n) : 0;
    }
    for (int i = 0; i < n; i++) {
        if (s[i] == '&') {
            if (prefix(s, i, n) == 2)
                i++;
            else if (i + 1 == n && s + n < o->end && s[n] == '&')
                break;
            else {
                mark = x + plain_w(t, b, k);
                under = i + 1 < n && s[i + 1] ? s[i + 1] : ' ';
                continue;
            }
        }
        if (k == (int)sizeof b) {
            put(t, o, x, b, k);
            x += plain_w(t, b, k);
            k = 0;
        }
        b[k++] = s[i];
    }
    put(t, o, x, b, k);
    if (under)
        underline(t, o, mark, under);
    return more ? x + plain_w(t, b, k) : 0;
}

static void draw_line(struct dt *t, const struct out *o, const char *s, int n, int x)
{
    int a = 0;
    if (t->f & DT_EXPANDTABS)
        for (int i = 0; i < n; i++)
            if (s[i] == '\t') {
                x = stop(t, draw_run(t, o, s + a, i - a, x, 1));
                a = i + 1;
            }
    draw_run(t, o, s + a, n - a, x, 0);
}

/* ---------------------------------------------------------------- "..." */

/* With gdi.table: the length of the shortest part of s[0..n) that is wider
 * than w, n + 1 if none is. *x is its width (that of s then). */
static int over_at(struct dt *t, const char *s, int n, int w, int *x)
{
    *x = 0;
    return scan(t, s, 0, n, w, 0, x) + 1;
}

/* how many characters of s[0..n) fit into w, at least min. A search by
 * halves that stops at an exact fit: whether a prefix after the last
 * character that fits is taken along depends on it, as on SE. With
 * gdi.table over and x come from over_at, and the search needs no more
 * looks at the text but for an exact fit. */
static int fits(struct dt *t, const char *s, int n, int w, int min, int over, int x)
{
    int lo = 0, hi = n, from = over;
    if (w <= 0)
        return imin(min, n);
    if (t->gdi.table && (over <= n ? x - char_w(t, s[over - 1]) : x) == w) {
        x = 0;                          /* the shortest that is as wide as w */
        from = scan(t, s, 0, over - 1, w - 1, 0, &x) + 1;
    }
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2, d;
        if (t->gdi.table)
            d = mid < from ? -1 : mid >= over;
        else
            d = width(t, s, mid) - w;
        if (!d)
            return mid;
        if (d < 0)
            lo = mid;
        else
            hi = mid - 1;
    }
    return imax(lo, imin(min, n));
}

/* 0 if s[0..n) is no wider than w; else *k is how many of its characters
 * fit into w with room for the dots, at least one. One look at the text
 * with gdi.table. */
static int cut_end(struct dt *t, const char *s, int n, int w, int dots, int *k)
{
    int over = 0, x = 0;
    if (t->gdi.table && w > dots) {
        over = over_at(t, s, n, w - dots, &x);
        int all = x;
        if (over <= n && all <= w)      /* go on: a '&' never stands right before the place */
            scan(t, s, over, n, w, 0, &all);
        if (all <= w)
            return 0;
    } else if (!wider(t, s, n, w))
        return 0;
    *k = fits(t, s, n, w - dots, 1, over, x);
    return 1;
}

/* cuts *p to the box: "text..." or "path...\name". The new text is in few,
 * or in *mem (to be freed) if it is longer; 0 if *p fits or there is no
 * memory. With DT_MODIFYSTRING it is no longer than the old one: fewer
 * dots then. */
#define FEW 260
static int cut_text(struct dt *t, struct piece *p, UINT how, char *few, char **mem)
{
    const char *s = p->s;
    int n = p->n, dots, k, name = n, path = how & DT_PATH_ELLIPSIS;
    dots = plain_w(t, "...", 3);
    /* tabs count as characters here */
    if (!path) {
        if (!cut_end(t, s, n, t->width, dots, &k))
            return 0;
    } else {
        int x = 0, w, over = 0;
        if (!wider(t, s, n, t->width))
            return 0;
        /* the last part of the path, with its '\\', stays */
        for (name = n - 2; name > 0 && s[name] != '\\'; name--)
            ;
        if (name < 0 || s[name] != '\\')
            name = 0;
        w = t->width - dots - width(t, s + name, n - name);
        if (t->gdi.table && w > 0)
            over = over_at(t, s, name, w, &x);
        k = fits(t, s, name, w, 0, over, x);
    }
    int size = k + 3 + n - name + 4;        /* room for "..." after all of it */
    char *b = size <= FEW ? few : (*mem = mem_alloc_raw((unsigned)size));
    if (!b)
        return 0;
    memcpy(b, s, (unsigned)k);
    if (path) {
        int nd = t->f & DT_MODIFYSTRING ? imin(3, name - k) : 3;
        memcpy(b + k, "...", (unsigned)nd);
        memcpy(b + k + nd, s + name, (unsigned)(n - name));
        n = k + nd + n - name;
        if (how & DT_END_ELLIPSIS && cut_end(t, b, n, t->width, dots, &k)) {
            memcpy(b + k, "...", 3);
            n = k + 3;
        }
    } else {
        memcpy(b + k, "...", 3);
        n = t->f & DT_MODIFYSTRING ? imin(k + 3, n) : k + 3;
    }
    b[n] = 0;
    p->s = b;
    p->n = n;
    return 1;
}

/* ---------------------------------------------------------------- lines */

/* the line at s[0..n): *shown gets how many characters it shows, *hard
 * whether a line end follows, *cut whether it is one word that is to be
 * cut (DT_WORD_ELLIPSIS). Returns where the next line starts. */
static int next_line(struct dt *t, const char *s, int n, int *shown, int *hard, int *cut)
{
    int breaks = t->f & DT_WORDBREAK, i = 0, x = 0, next;
    *hard = *cut = 0;
    if (!breaks) {
        while (i < n && !((u8)s[i] <= '\r' && line_end(s[i])))
            i++;
        *cut = i && t->f & DT_WORD_ELLIPSIS;
    }
    while (i < n) {
        if (line_end(s[i])) {
            *shown = i;
            *hard = 1;
            return i + line_end_len(s + i, n - i);
        }
        /* a blank, or a word up to the next one */
        int j = i + 1, end;
        if (blank(s[i]) || !t->gdi.table) {
            if (!blank(s[i]))
                while (j < n && !blank(s[j]) && !line_end(s[j]))
                    j++;
            end = ends_at(t, s + i, j - i, x);
        } else {
            end = x;
            j = scan(t, s, i, n, NO_END, 1, &end);
        }
        if (end <= t->width) {
            x = end;
            i = j;
            continue;
        }
        /* over the edge. One blank after a word is left out there, except
         * from a right-aligned line: it starts the next one */
        int skip = (t->f & 3) < DT_RIGHT;
        if (i && blank(s[i]))
            next = i + skip;
        else if (i)
            next = i;
        else {
            /* the first word is wider than the box */
            i = j;
            if ((t->f & DT_EDITCONTROL) && !blank(s[0])) {
                int cx = 0, amp = 0;
                for (i = 0; i < j; i++) {
                    amp = s[i] == '&' && !amp && !(t->f & DT_NOPREFIX);
                    if (!amp)           /* a prefix, or the first of "&&", has no width */
                        cx += plain_w(t, s + i, 1);
                    if (cx > t->width && i)
                        break;
                }
            } else if (t->f & DT_WORD_ELLIPSIS) {
                *cut = 1;
                if (i < n && line_end(s[i])) {
                    *shown = i;
                    *hard = 1;
                    return i + line_end_len(s + i, n - i);
                }
            }
            next = i + (skip && !(t->f & DT_EDITCONTROL) && i < n && blank(s[i]));
        }
        /* a centred or right-aligned line does not count its last blank */
        *shown = i - ((t->f & 3) && next < n && i && blank(s[i - 1]));
        return next;
    }
    *shown = n;
    return n;
}

/* program: the program's own code called, so others may run while the font's file is read */
static int draw_text(HDC dc, char *text, int len, RECT *r, UINT f, int tabs, DRAWTEXTPARAMS *p, int program)
{
    char none[1] = { 0 };           /* not a compound literal: that one would end with the if */
    if (!text && len <= 0)
        text = none;
    if (!text || !r || (p && p->cbSize != sizeof *p))
        return 0;
    if (!len)
        return 1;
    int n = len < 0 ? (int)strlen(text) : len;
    if (p)
        p->uiLengthDrawn = 0;
    if (!n && !(f & DT_SINGLELINE)) {   /* a single line has its height without text too */
        if (f & DT_CALCRECT) {
            r->right = r->left + (p ? p->iLeftMargin + p->iRightMargin : 0);
            r->bottom = r->top;
        }
        return 1;
    }
    struct dt t;
    struct out o;
    /* what a font's file is asked for ahead: a longer text has few characters that this part lacks */
    if (!gdi_text_info(dc, program ? text : NULL, imin(n, 1024), &t.gdi))
        return 0;
    int lm = p ? p->iLeftMargin : 0, margins = lm + (p ? p->iRightMargin : 0);
    int lh = t.gdi.height + (f & DT_EXTERNALLEADING ? t.gdi.lead : 0), calc = f & DT_CALCRECT;
    t.dc = dc;
    t.f = f;
    t.width = r->right - r->left - margins;
    t.tab = (tabs < 0 ? 8 : tabs) * imax(t.gdi.ave, 1);
    if ((f & DT_WORDBREAK) && !(f & DT_SINGLELINE) && t.width <= 0)
        return 1;
    if (t.gdi.mapped) {
        POINT a[2] = { { 0, 0 }, { 0, 1000 } };
        LPtoDP(dc, a, 2);
        if (a[1].y < a[0].y)
            lh = -lh;                   /* y grows upwards */
    }
    o.left = r->left + lm;
    o.ascent = lh < 0 ? -t.gdi.ascent - 2 : t.gdi.ascent;
    o.opt = f & DT_NOCLIP ? 0 : ETO_CLIPPED;
    o.clip = r;
    o.end = text + n;
    int top = r->top, y, right = 0, at, drawn;
    if (f & DT_SINGLELINE) {
        UINT v = f & (DT_VCENTER | DT_BOTTOM);
        if (v == DT_VCENTER)
            top += (r->bottom - r->top - lh) / 2;
        else if (v == DT_BOTTOM)
            top = r->bottom - lh;
    }
    for (;;) {
        int again = 0;
        y = top;
        at = 0;
        for (;;) {
            struct piece line = { text + at, n - at };
            int next = n - at, hard = 0, cut = 0, last;
            /* the last line there is room for takes the rest of the text, to end in "..." */
            int need = f & DT_EDITCONTROL ? 2 * lh : lh;
            int full = (f & DT_SINGLELINE) || ((f & DT_END_ELLIPSIS) && !calc && !(f & DT_NOCLIP) &&
                                               (lh > 0 ? y + need > r->bottom : y + need < r->bottom));
            if (!full)
                next = next_line(&t, text + at, n - at, &line.n, &hard, &cut);
            last = at + next >= n && (!hard || (f & DT_EDITCONTROL));
            drawn = at + next;
            char few[FEW], *mem = NULL;
            UINT how = f & (DT_END_ELLIPSIS | DT_PATH_ELLIPSIS);
            if (f & DT_WORD_ELLIPSIS)
                how |= DT_END_ELLIPSIS;
            if (cut)
                how = DT_END_ELLIPSIS;
            if (how && (cut || at + next >= n) && cut_text(&t, &line, how, few, &mem)) {
                if (!cut && (f & DT_MODIFYSTRING))
                    memcpy(text + at, line.s, (unsigned)line.n + 1);
                if (full)
                    drawn = at + line.n;
            }
            int x = 0;
            if (f & 3) {
                int free = t.width - ends_at(&t, line.s, line.n, 0);
                x = f & DT_CENTER ? free >> 1 : free;
            }
            if (calc)
                right = imax(right, ends_at(&t, line.s, line.n, x) - x);
            else {
                o.y = y;
                draw_line(&t, &o, line.s, line.n, x);
            }
            if (mem)
                mem_free(mem);
            at += next;
            y += lh;
            if (last)
                break;
            if (!calc && !(f & DT_NOCLIP)) {
                /* a line that starts below the box is not drawn, as an EDIT
                 * control one that would end below it */
                int over = lh > 0 ? y - r->bottom : r->bottom - y;
                if (over > 0 || ((f & DT_EDITCONTROL) && over + iabs(lh) > 0))
                    break;
            }
        }
        /* a box to be measured grows to its widest word, and the lines are
         * those of the wider box */
        if (calc && !(f & DT_SINGLELINE) && right > t.width) {
            again = (f & (DT_WORDBREAK | DT_END_ELLIPSIS | DT_WORD_ELLIPSIS | DT_PATH_ELLIPSIS)) != 0;
            t.width = right;
        }
        if (!again)
            break;
    }
    if (calc) {
        r->right = r->left + right + margins;
        r->bottom = y;
    }
    if (p)
        p->uiLengthDrawn = (UINT)drawn;
    return y != r->top ? y - r->top : 1;
}

EXPORT_TURN int WINAPI DrawTextExA(HDC dc, LPSTR s, int n, RECT *r, UINT f, DRAWTEXTPARAMS *p)
{
    USER_TURN;
    return draw_text(dc, s, n, r, f, p && (f & DT_TABSTOP) ? p->iTabLength : -1, p, USER_WAITS());
}

/* with DT_TABSTOP bits 8 to 15 are the distance of the tab stops, not flags */
static int with_tabs(HDC dc, char *s, int n, RECT *r, UINT f, int program)
{
    int tabs = -1;
    if (f & DT_TABSTOP) {
        tabs = (int)(f >> 8 & 0xFF);
        f &= ~0xFF00u;
    }
    return draw_text(dc, s, n, r, f, tabs, NULL, program);
}

EXPORT_TURN int WINAPI DrawTextA(HDC dc, LPCSTR s, int n, RECT *r, UINT f)
{
    USER_TURN;
    return with_tabs(dc, (char *)s, n, r, f, USER_WAITS());
}

/* Windows 98 has only the name of this one; through the ANSI code page */
EXPORT_TURN int WINAPI DrawTextW(HDC dc, LPCWSTR s, int n, LPRECT r, UINT f)
{
    USER_TURN;
    if (!s)
        return 0;
    if (n < 0)
        n = lstrlenW(s);
    char few[256], *b = few;
    unsigned size = (unsigned)n * 2 + 8;
    if (size > sizeof few && !(b = mem_alloc(size)))
        return 0;
    int k = n ? WideCharToMultiByte(CP_ACP, 0, s, n, b, (int)size - 5, NULL, NULL) : 0;
    b[k] = 0;
    int h = with_tabs(dc, b, k ? k : -1, r, f, USER_WAITS());
    if (k && (f & DT_MODIFYSTRING) && (int)strlen(b) != k)
        MultiByteToWideChar(CP_ACP, 0, b, -1, (LPWSTR)s, n + 1);
    if (b != few)
        mem_free(b);
    return h;
}
