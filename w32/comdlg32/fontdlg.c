/* COMDLG32.DLL for win98rw: ChooseFont.
 *
 * The fonts, their styles, sizes and scripts stand in combo boxes with the
 * numbers of dlgs.h: cmb1 to cmb3 and cmb5, cmb4 the colours, chx1 struck out,
 * chx2 underlined, stc5 the place of the sample, stc6 a line about the font,
 * psh3 "Apply". A program's template may move them or leave out any, and its
 * hook procedure sees every message before the dialog does. What Windows 98
 * SE does is in docs/cleanroom/color-font-dialogs.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

#define NSTYLES 4           /* regular, italic, bold, bold italic: index = 2 * bold + italic */
#define NSIZES 64
#define NCOLORS 16
#define DEFAULT_POINTS 10
#define ID_COMBOLIST 1000   /* the list inside a CBS_SIMPLE combo box */
#define NO_CHOICE (CF_NOFACESEL | CF_NOSTYLESEL | CF_NOSIZESEL)

struct style {
    LOGFONTA lf;            /* as the font was listed */
    WORD type;              /* 0: there is no such style */
    char name[LF_FACESIZE];
};

struct cf {
    CHOOSEFONTA f;          /* what the hook gets: a copy */
    LOGFONTA start;         /* the program's font */
    struct style st[NSTYLES];
    int sizes[NSIZES], nsizes;
    int want;               /* the style last chosen from the list, whether this face has it or not */
    int dpi;
    int busy;               /* the lists are being set, not used */
    HFONT sample;
};

static const char *const style_names[NSTYLES] = { "Regular", "Italic", "Bold", "Bold Italic" };

static const COLORREF colors[NCOLORS] = {
    RGB(0,0,0), RGB(128,0,0), RGB(0,128,0), RGB(128,128,0), RGB(0,0,128), RGB(128,0,128), RGB(0,128,128), RGB(128,128,128),
    RGB(192,192,192), RGB(255,0,0), RGB(0,255,0), RGB(255,255,0), RGB(0,0,255), RGB(255,0,255), RGB(0,255,255), RGB(255,255,255),
};

static LRESULT to(HWND d, int id, UINT m, WPARAM wp, LPARAM lp) { return SendDlgItemMessageA(d, id, m, wp, lp); }
static int cursel(HWND d, int id) { return GetDlgItem(d, id) ? (int)to(d, id, CB_GETCURSEL, 0, 0) : -1; }

static void add_line(HWND d, int id, const char *t, DWORD data, int sorted)
{
    int i = (int)to(d, id, sorted ? CB_ADDSTRING : CB_INSERTSTRING, sorted ? 0 : (WPARAM)-1, (LPARAM)t);
    if (i >= 0)
        to(d, id, CB_SETITEMDATA, (WPARAM)i, (LPARAM)data);
}

static int find_line(HWND d, int id, const char *t)
{
    return GetDlgItem(d, id) ? (int)to(d, id, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)t) : -1;
}

static int find_data(HWND d, int id, DWORD data)
{
    int n = GetDlgItem(d, id) ? (int)to(d, id, CB_GETCOUNT, 0, 0) : 0;
    for (int i = 0; i < n; i++)
        if ((DWORD)to(d, id, CB_GETITEMDATA, (WPARAM)i, 0) == data)
            return i;
    return -1;
}

/* ------------------------------------------------------- what is listed */

static HDC font_dc(void) { return GetDC(NULL); }

/* is this font one the flags allow? */
static int allowed(const struct cf *c, const LOGFONTA *lf, DWORD type)
{
    DWORD f = c->f.Flags;
    int tt = (type & TRUETYPE_FONTTYPE) != 0, vector = !(type & (TRUETYPE_FONTTYPE | RASTER_FONTTYPE));
    if ((f & CF_TTONLY) && !tt)
        return 0;
    if ((f & CF_SCALABLEONLY) && !tt && !vector)
        return 0;
    if ((f & CF_NOVECTORFONTS) && (vector || lf->lfCharSet == OEM_CHARSET))
        return 0;
    if ((f & CF_SCRIPTSONLY) && (lf->lfCharSet == OEM_CHARSET || lf->lfCharSet == SYMBOL_CHARSET))
        return 0;
    if ((f & CF_FIXEDPITCHONLY) && (lf->lfPitchAndFamily & 3) != FIXED_PITCH)
        return 0;
    if ((f & CF_NOVERTFONTS) && lf->lfFaceName[0] == '@')
        return 0;
    return 1;
}

struct listing {
    HWND d;
    struct cf *c;
};

static int CALLBACK add_face(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    struct listing *l = (struct listing *)lp;
    if (allowed(l->c, lf, type) && find_line(l->d, cmb1, lf->lfFaceName) < 0)
        add_line(l->d, cmb1, lf->lfFaceName, SCREEN_FONTTYPE | (type & (TRUETYPE_FONTTYPE | RASTER_FONTTYPE)), 1);
    return 1;
}

static void enumerate(const char *face, int charset, FONTENUMPROCA fn, LPARAM lp)
{
    LOGFONTA lf;
    HDC dc = font_dc();
    memset(&lf, 0, sizeof lf);
    lf.lfCharSet = (BYTE)charset;
    strncpy_(lf.lfFaceName, face, LF_FACESIZE);
    EnumFontFamiliesExA(dc, &lf, fn, lp, 0);
    ReleaseDC(NULL, dc);
}

static void add_size(struct cf *c, int pt)
{
    int i = 0;
    if ((c->f.Flags & CF_LIMITSIZE) && (pt < c->f.nSizeMin || pt > c->f.nSizeMax))
        return;
    while (i < c->nsizes && c->sizes[i] < pt)
        i++;
    if (c->nsizes == NSIZES || (i < c->nsizes && c->sizes[i] == pt))
        return;
    for (int k = c->nsizes++; k > i; k--)
        c->sizes[k] = c->sizes[k - 1];
    c->sizes[i] = pt;
}

/* the styles of one face, its scripts and the sizes of a raster font */
static int CALLBACK add_style(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM lp)
{
    struct listing *l = (struct listing *)lp;
    struct cf *c = l->c;
    const ENUMLOGFONTEXA *e = (const ENUMLOGFONTEXA *)lf;
    int tt = (type & TRUETYPE_FONTTYPE) != 0;
    const char *name = tt ? (const char *)e->elfStyle : "";
    /* "Arial Black" is a heavy font whose only style is Regular */
    int bold = lf->lfWeight > FW_MEDIUM && stricmp_(name, style_names[0]), italic = lf->lfItalic != 0;
    struct style *s = &c->st[2 * bold + italic];
    if (!allowed(c, lf, type))
        return 1;
    if (!s->type) {
        s->lf = *lf;
        s->type = (WORD)(SCREEN_FONTTYPE | (type & (TRUETYPE_FONTTYPE | RASTER_FONTTYPE)) | (bold ? BOLD_FONTTYPE : 0) |
                         (italic ? ITALIC_FONTTYPE : 0) | (bold || italic ? 0 : REGULAR_FONTTYPE));
        cd_str(IDS_STYLES + 2 * bold + italic, s->name, sizeof s->name, style_names[2 * bold + italic]);
        int known = !name[0];
        for (int i = 0; i < NSTYLES; i++)
            known |= !stricmp_(name, style_names[i]);
        if (!known)
            strncpy_(s->name, name, sizeof s->name);
    }
    if (type & RASTER_FONTTYPE)
        add_size(c, MulDiv((int)(tm->tmHeight - tm->tmInternalLeading), 72, c->dpi));
    if (!(c->f.Flags & CF_NOSCRIPTSEL) && find_data(l->d, cmb5, lf->lfCharSet) < 0 &&
        (!(c->f.Flags & CF_SELECTSCRIPT) || lf->lfCharSet == c->start.lfCharSet)) {
        const char *script = tt ? (const char *)e->elfScript : "";
        char t[LF_FACESIZE];
        if (!tt)
            snprintf_(t, sizeof t, "%s", lf->lfCharSet == OEM_CHARSET ? "OEM/DOS" : lf->lfCharSet == SYMBOL_CHARSET ? "Symbol" :
                      lf->lfCharSet == RUSSIAN_CHARSET ? "Cyrillic" : lf->lfCharSet == EASTEUROPE_CHARSET ? "Central European" : "Western");
        else
            strncpy_(t, script, sizeof t);
        add_line(l->d, cmb5, t, lf->lfCharSet, 0);
    }
    return 1;
}

/* a style the font does not have is made of a lighter one */
static void simulate(struct cf *c, int to_, int from, WORD type)
{
    struct style *s = &c->st[to_];
    if (s->type || !c->st[from].type)
        return;
    *s = c->st[from];
    s->type = (WORD)((s->type & (SCREEN_FONTTYPE | TRUETYPE_FONTTYPE | RASTER_FONTTYPE)) | SIMULATED_FONTTYPE | type);
    if (type & BOLD_FONTTYPE)
        s->lf.lfWeight = FW_BOLD;
    if (type & ITALIC_FONTTYPE)
        s->lf.lfItalic = 1;
    cd_str(IDS_STYLES + to_, s->name, sizeof s->name, style_names[to_]);
}

/* ------------------------------------------------------- what is chosen */

/* points typed in cmb3: 0 without any, *bad for what is no number */
static int typed_points(HWND d, int *bad)
{
    char t[32] = "";
    const char *p = t;
    int v = 0, n = 0, minus = 0;
    *bad = 0;
    GetDlgItemTextA(d, cmb3, t, sizeof t);
    while (*p == ' ')
        p++;
    if (*p == '-')
        minus = 1, p++;
    for (; *p >= '0' && *p <= '9'; p++, n++)
        v = min(v, 99999) * 10 + (*p - '0');
    while (*p == ' ')
        p++;
    if (*p || (minus && !n) || v > 9999)    /* our choice: up to four digits */
        *bad = 1;
    return minus ? -v : v;
}

/* the style chosen, NULL without one */
static struct style *chosen_style(HWND d, struct cf *c)
{
    int i = cursel(d, cmb2);
    if (!GetDlgItem(d, cmb2)) {             /* a template without the list */
        int bold = c->start.lfWeight > FW_MEDIUM, italic = c->start.lfItalic != 0;
        struct style *s = &c->st[2 * bold + italic];
        return s->type ? s : NULL;
    }
    if (i < 0)
        return NULL;
    return &c->st[(int)to(d, cmb2, CB_GETITEMDATA, (WPARAM)i, 0) & (NSTYLES - 1)];
}

/* The font as chosen so far: 0, or the CF_NO*SEL flags of what is missing. */
static DWORD get_font(HWND d, struct cf *c, LOGFONTA *lf)
{
    DWORD miss = 0;
    char face[LF_FACESIZE] = "";
    struct style *s = chosen_style(d, c);
    int i = cursel(d, cmb1), bad, pt = typed_points(d, &bad);
    if (i >= 0)
        to(d, cmb1, CB_GETLBTEXT, (WPARAM)i, (LPARAM)face);
    else
        miss |= CF_NOFACESEL;
    if (!s)
        miss |= CF_NOSTYLESEL;
    if (!pt || bad)
        miss |= CF_NOSIZESEL;
    memset(lf, 0, sizeof *lf);
    if (i >= 0 && s) {
        *lf = s->lf;
        i = cursel(d, cmb5);
        if (c->f.Flags & CF_NOSCRIPTSEL)
            lf->lfCharSet = DEFAULT_CHARSET;
        else if (i >= 0)
            lf->lfCharSet = (BYTE)to(d, cmb5, CB_GETITEMDATA, (WPARAM)i, 0);
        lf->lfWidth = 0;
    } else {
        lf->lfWeight = s && (s->type & BOLD_FONTTYPE) ? FW_BOLD : FW_NORMAL;
        lf->lfItalic = s && (s->type & ITALIC_FONTTYPE);
        strncpy_(lf->lfFaceName, face, LF_FACESIZE);
    }
    lf->lfHeight = -MulDiv(miss & CF_NOSIZESEL ? DEFAULT_POINTS : pt, c->dpi, 72);
    if (c->f.Flags & CF_EFFECTS) {
        lf->lfUnderline = IsDlgButtonChecked(d, chx2) == BST_CHECKED;
        lf->lfStrikeOut = IsDlgButtonChecked(d, chx1) == BST_CHECKED;
    }
    return miss;
}

/* the script chosen */
static int charset_of(HWND d)
{
    int i = cursel(d, cmb5);
    return i < 0 ? DEFAULT_CHARSET : (int)to(d, cmb5, CB_GETITEMDATA, (WPARAM)i, 0);
}

/* what the sample says in a script: letters of the code page itself */
static const char *sample_text(int charset)
{
    switch (charset) {
    case SYMBOL_CHARSET:     return "Symbol";
    case HEBREW_CHARSET:     return "AaBb\xF0\xF1\xF9\xFA";
    case ARABIC_CHARSET:     return "AaBb\xDA\xE3\xE4\xCE\xD1\xE6\xDF\xE3";
    case GREEK_CHARSET:      return "AaBb\xC1\xE1\xC2\xE2";
    case TURKISH_CHARSET:    return "AaBb\xD0\xF0\xDE\xFE";
    case EASTEUROPE_CHARSET:
    case RUSSIAN_CHARSET:    return "AaBb\xC1\xE1\xD4\xF4";
    default:                 return "AaBbYyZz";
    }
}

static int sample_rect(HWND d, RECT *r)
{
    HWND w = GetDlgItem(d, stc5);
    if (!w)
        return 0;
    GetWindowRect(w, r);
    MapWindowPoints(NULL, d, (POINT *)r, 2);
    return 1;
}

/* the sample and the line about the font follow what is chosen */
static void show_font(HWND d, struct cf *c)
{
    LOGFONTA lf;
    RECT r;
    DWORD miss = get_font(d, c, &lf);
    HFONT old = c->sample;
    c->sample = miss ? NULL : CreateFontIndirectA(&lf);
    if (old)
        DeleteObject(old);
    SetDlgItemTextA(d, stc5, sample_text(charset_of(d)));
    if (sample_rect(d, &r))
        InvalidateRect(d, &r, TRUE);
    if ((c->f.Flags & CF_PRINTERFONTS) && !(miss & CF_NOFACESEL)) {
        char t[160];
        int tt = ((DWORD)to(d, cmb1, CB_GETITEMDATA, (WPARAM)cursel(d, cmb1), 0) & TRUETYPE_FONTTYPE) != 0;
        cd_str(tt ? IDS_TRUETYPE : IDS_SCREENFONT, t, sizeof t, "");
        SetDlgItemTextA(d, stc6, t);
    }
}

/* choose the style 2 * bold + italic, or the one nearest to it */
static void choose_style(HWND d, struct cf *c, int k)
{
    if (!c->st[k].type)
        k ^= 2;
    if (!c->st[k].type)
        k &= 2;
    for (int i = 0; i < NSTYLES && !c->st[k].type; i++)
        k = i;
    int n = 0;
    for (int i = 0; i < k; i++)
        n += c->st[i].type != 0;
    to(d, cmb2, CB_SETCURSEL, (WPARAM)n, 0);
}

/* The lists of styles, sizes and scripts for the face chosen; the style
 * wanted, the size and the script stay where the new face has them. */
static void load_face(HWND d, struct cf *c, int charset)
{
    static const BYTE usual[] = { 8, 9, 10, 11, 12, 14, 16, 18, 20, 22, 24, 26, 28, 36, 48, 72 };
    struct listing l = { d, c };
    char face[LF_FACESIZE] = "", size[32] = "", t[16];
    int i = cursel(d, cmb1), k;
    GetDlgItemTextA(d, cmb3, size, sizeof size);
    c->busy++;
    memset(c->st, 0, sizeof c->st);
    c->nsizes = 0;
    if (!(c->f.Flags & CF_NOSCRIPTSEL))
        to(d, cmb5, CB_RESETCONTENT, 0, 0);
    if (i >= 0) {
        to(d, cmb1, CB_GETLBTEXT, (WPARAM)i, (LPARAM)face);
        enumerate(face, DEFAULT_CHARSET, add_style, (LPARAM)&l);
        if (!(c->f.Flags & CF_NOSIMULATIONS)) {
            simulate(c, 1, 0, ITALIC_FONTTYPE);
            simulate(c, 2, 0, BOLD_FONTTYPE);
            simulate(c, 3, 2, BOLD_FONTTYPE | ITALIC_FONTTYPE);
        }
    } else {
        for (int s = 0; s < NSTYLES; s++) {
            c->st[s].type = (WORD)((s & 2 ? BOLD_FONTTYPE : 0) | (s & 1 ? ITALIC_FONTTYPE : 0) | (s ? 0 : REGULAR_FONTTYPE));
            cd_str(IDS_STYLES + s, c->st[s].name, LF_FACESIZE, style_names[s]);
        }
    }
    if (i < 0 || !((DWORD)to(d, cmb1, CB_GETITEMDATA, (WPARAM)i, 0) & RASTER_FONTTYPE))
        for (unsigned s = 0; s < sizeof usual; s++)
            add_size(c, usual[s]);
    to(d, cmb2, CB_RESETCONTENT, 0, 0);
    to(d, cmb3, CB_RESETCONTENT, 0, 0);
    /* the type in the high word, as on Windows 98 */
    for (int s = 0; s < NSTYLES; s++)
        if (c->st[s].type)
            add_line(d, cmb2, c->st[s].name, MAKELONG(s, c->st[s].type), 0);
    for (int s = 0; s < c->nsizes; s++) {
        snprintf_(t, sizeof t, "%d", c->sizes[s]);
        add_line(d, cmb3, t, (DWORD)c->sizes[s], 0);
    }
    choose_style(d, c, c->want);
    k = find_line(d, cmb3, size);
    to(d, cmb3, CB_SETCURSEL, (WPARAM)k, 0);
    if (k < 0)
        SetDlgItemTextA(d, cmb3, size);
    if (!(c->f.Flags & CF_NOSCRIPTSEL)) {
        k = find_data(d, cmb5, (DWORD)charset);
        to(d, cmb5, CB_SETCURSEL, (WPARAM)max(k, 0), 0);
    }
    c->busy--;
    show_font(d, c);
}

/* Text typed over a list: a line of that name is chosen; else none, and
 * the first line that begins so comes to the top. */
static void match(HWND d, struct cf *c, int id)
{
    char t[LF_FACESIZE] = "";
    HWND w = GetDlgItem(d, id), list = w ? GetDlgItem(w, ID_COMBOLIST) : NULL;
    GetDlgItemTextA(d, id, t, sizeof t);
    int i = find_line(d, id, t);
    c->busy++;
    if (i >= 0) {
        to(d, id, CB_SETCURSEL, (WPARAM)i, 0);
        to(d, id, CB_SETEDITSEL, 0, MAKELONG(strlen(t), strlen(t)));
    } else if (list) {
        SendMessageA(list, LB_SETCURSEL, (WPARAM)-1, 0);
        if (t[0] && (i = (int)to(d, id, CB_FINDSTRING, (WPARAM)-1, (LPARAM)t)) >= 0)
            to(d, id, CB_SETTOPINDEX, (WPARAM)i, 0);
    }
    c->busy--;
}

/* ------------------------------------------------------------- drawing */

/* two letters T, our own mark of a TrueType font */
static void draw_tt(HDC dc, int x, int y)
{
    static const struct { signed char x, y, w, h; } part[] = {
        { 0, 0, 8, 1 }, { 0, 1, 1, 2 }, { 7, 1, 1, 2 }, { 3, 1, 2, 7 }, { 2, 8, 4, 1 },
    };
    for (int k = 0; k < 2; k++)
        for (unsigned i = 0; i < sizeof part / sizeof part[0]; i++) {
            RECT r = { x + 4 * k + part[i].x, y + 3 * k + part[i].y, 0, 0 };
            r.right = r.left + part[i].w;
            r.bottom = r.top + part[i].h;
            FillRect(dc, &r, k ? GetStockObject(BLACK_BRUSH) : GetSysColorBrush(COLOR_BTNSHADOW));
        }
}

static BOOL draw_line(DRAWITEMSTRUCT *q)
{
    char t[LF_FACESIZE + 32] = "";
    int sel = (q->itemState & ODS_SELECTED) != 0, x = 2;
    if (q->CtlID < cmb1 || q->CtlID > cmb5)
        return FALSE;
    if (q->itemID != (UINT)-1)
        SendMessageA(q->hwndItem, CB_GETLBTEXT, q->itemID, (LPARAM)t);
    COLORREF bk = SetBkColor(q->hDC, GetSysColor(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    COLORREF fg = SetTextColor(q->hDC, GetSysColor(q->itemState & ODS_DISABLED ? COLOR_GRAYTEXT :
                                                   sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    if (q->CtlID == cmb1)
        x = 20;
    else if (q->CtlID == cmb4)
        x = 25;
    TEXTMETRICA tm;
    GetTextMetricsA(q->hDC, &tm);
    int h = q->rcItem.bottom - q->rcItem.top;
    ExtTextOutA(q->hDC, q->rcItem.left + x, q->rcItem.top + (h - tm.tmHeight) / 2, ETO_OPAQUE | ETO_CLIPPED,
                &q->rcItem, t, strlen(t), NULL);
    if (q->itemID != (UINT)-1 && q->CtlID == cmb1 && (q->itemData & TRUETYPE_FONTTYPE)) {
        draw_tt(q->hDC, q->rcItem.left + 3, q->rcItem.top + max(0, (h - 12) / 2));
    } else if (q->itemID != (UINT)-1 && q->CtlID == cmb4) {
        RECT r = { q->rcItem.left + 1, q->rcItem.top + 1, q->rcItem.left + 23, q->rcItem.bottom - 1 };
        HBRUSH b = CreateSolidBrush((COLORREF)q->itemData);
        FillRect(q->hDC, &r, b);
        DeleteObject(b);
        FrameRect(q->hDC, &r, GetStockObject(BLACK_BRUSH));
    }
    SetBkColor(q->hDC, bk);
    SetTextColor(q->hDC, fg);
    if (q->itemState & ODS_FOCUS)
        DrawFocusRect(q->hDC, &q->rcItem);
    return TRUE;
}

static BOOL measure(HWND d, MEASUREITEMSTRUCT *q)
{
    TEXTMETRICA tm;
    if (q->CtlID < cmb1 || q->CtlID > cmb5)
        return FALSE;
    HDC dc = GetDC(d);
    HFONT font = (HFONT)SendMessageA(d, WM_GETFONT, 0, 0), was = font ? SelectObject(dc, font) : NULL;
    GetTextMetricsA(dc, &tm);
    if (was)
        SelectObject(dc, was);
    ReleaseDC(d, dc);
    q->itemHeight = (UINT)tm.tmHeight + (q->itemID == (UINT)-1);
    return TRUE;
}

/* the sample stands in the dialog itself, where stc5 is: in the middle, a
 * wide one from the left and a high one on the lower edge */
static void paint_sample(HWND d, struct cf *c)
{
    PAINTSTRUCT ps;
    RECT r;
    char t[64];
    HDC dc = BeginPaint(d, &ps);
    if (sample_rect(d, &r)) {
        DrawEdge(dc, &r, EDGE_SUNKEN, BF_RECT);
        InflateRect(&r, -2, -2);
        if (c->sample) {
            TEXTMETRICA tm;
            SIZE z;
            int n = GetDlgItemTextA(d, stc5, t, sizeof t), sv = SaveDC(dc);
            SelectObject(dc, c->sample);
            GetTextMetricsA(dc, &tm);
            GetTextExtentPoint32A(dc, t, n, &z);
            int w = r.right - r.left, h = r.bottom - r.top;
            int x = r.left + (z.cx < w ? (w - z.cx) / 2 : 0);
            int base = min(r.top + (h - tm.tmHeight) / 2 + tm.tmAscent, r.bottom - 3);
            IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
            SetBkMode(dc, TRANSPARENT);
            SetTextAlign(dc, TA_LEFT | TA_TOP);
            if (c->f.Flags & CF_EFFECTS)
                SetTextColor(dc, c->f.rgbColors);
            else
                SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            TextOutA(dc, x, base - tm.tmAscent, t, n);
            RestoreDC(dc, sv);
        }
    }
    EndPaint(d, &ps);
}

/* ---------------------------------------------------------- the dialog */

static int no_fonts(HWND owner)
{
    char t[32];
    cd_str(IDS_FONTS, t, sizeof t, "Fonts");
    cd_say(owner, IDS_NOFONTS, "There are no fonts installed.", "", t, MB_OK);
    cd_error(CFERR_NOFONTS);
    return 0;
}

static INT_PTR init(HWND d, struct cf *c, WPARAM wp)
{
    DWORD f = c->f.Flags;
    struct listing l = { d, c };
    char t[64];
    int from = (f & CF_INITTOLOGFONTSTRUCT) != 0, i;
    SetWindowLongA(d, DWL_USER, (LONG)c);
    c->busy++;
    enumerate("", f & CF_SELECTSCRIPT ? c->start.lfCharSet : DEFAULT_CHARSET, add_face, (LPARAM)&l);
    if (GetDlgItem(d, cmb1) && !to(d, cmb1, CB_GETCOUNT, 0, 0)) {
        no_fonts(d);
        EndDialog(d, 0);
        return FALSE;
    }
    if (from && !(f & CF_NOFACESEL))
        to(d, cmb1, CB_SETCURSEL, (WPARAM)find_line(d, cmb1, c->start.lfFaceName), 0);
    if (!from || !(f & CF_NOSIZESEL)) {
        int pt = from && c->start.lfHeight ? MulDiv(iabs(c->start.lfHeight), 72, c->dpi) : DEFAULT_POINTS;
        snprintf_(t, sizeof t, "%d", pt);
        SetDlgItemTextA(d, cmb3, t);
    }
    if (f & CF_NOSCRIPTSEL) {
        cd_str(IDS_NOSCRIPT, t, sizeof t, "(none)");
        add_line(d, cmb5, t, DEFAULT_CHARSET, 0);
        if (GetDlgItem(d, cmb5))
            EnableWindow(GetDlgItem(d, cmb5), FALSE);
    }
    if (f & CF_EFFECTS) {
        for (i = 0; i < NCOLORS; i++) {
            cd_str(IDS_COLORS + i, t, sizeof t, "");
            add_line(d, cmb4, t, colors[i], 0);
        }
        i = max(find_data(d, cmb4, c->f.rgbColors), 0);
        to(d, cmb4, CB_SETCURSEL, (WPARAM)i, 0);
        if (GetDlgItem(d, cmb4))            /* a colour that is not listed becomes black */
            c->f.rgbColors = colors[i];
        if (from) {
            CheckDlgButton(d, chx1, c->start.lfStrikeOut ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(d, chx2, c->start.lfUnderline ? BST_CHECKED : BST_UNCHECKED);
        }
    } else {
        static const short ids[] = { grp1, chx1, chx2, stc4, cmb4 };
        for (unsigned k = 0; k < sizeof ids / sizeof ids[0]; k++)
            cd_drop(d, ids[k]);
    }
    if (!(f & CF_APPLY))
        cd_drop(d, psh3);
    if (!(f & CF_SHOWHELP))
        cd_drop(d, pshHelp);
    c->want = from ? 2 * (c->start.lfWeight > FW_MEDIUM) + (c->start.lfItalic != 0) : 0;
    load_face(d, c, c->start.lfCharSet);
    if ((f & CF_USESTYLE) && c->f.lpszStyle) {
        i = find_line(d, cmb2, c->f.lpszStyle);
        for (int s = 0; s < NSTYLES && i < 0; s++)      /* the English name in another language */
            if (!stricmp_(c->f.lpszStyle, style_names[s]))
                i = find_line(d, cmb2, c->st[s].name);
        to(d, cmb2, CB_SETCURSEL, (WPARAM)i, 0);
    } else if (from && (f & CF_NOSTYLESEL)) {
        to(d, cmb2, CB_SETCURSEL, (WPARAM)-1, 0);
    }
    c->busy--;
    show_font(d, c);
    /* last, so that a hook finds the dialog filled */
    return f & CF_ENABLEHOOK ? (INT_PTR)c->f.lpfnHook(d, WM_INITDIALOG, wp, (LPARAM)&c->f) : TRUE;
}

/* a refusal: the message, then back to the field */
static void refuse(HWND d, int id, int text, const char *def, const char *arg)
{
    char title[32] = "";
    GetWindowTextA(d, title, sizeof title);
    cd_say(d, text, def, arg, title, MB_OK);
    HWND w = GetDlgItem(d, id);
    if (w)
        SendMessageA(d, WM_NEXTDLGCTL, (WPARAM)w, TRUE);
}

/* OK: everything is checked, then the program's structure filled */
static void finish(HWND d, struct cf *c)
{
    LOGFONTA lf;
    int bad, pt = typed_points(d, &bad);
    DWORD miss = get_font(d, c, &lf);
    struct style *s = chosen_style(d, c);
    char t[32];
    if (bad) {
        refuse(d, cmb3, IDS_BADSIZE, "Size must be a number.", "");
        return;
    }
    if ((c->f.Flags & CF_LIMITSIZE) && pt && (pt < c->f.nSizeMin || pt > c->f.nSizeMax)) {
        char fmt[96], msg[128];
        cd_str(IDS_SIZERANGE, fmt, sizeof fmt, "Size must be between %d and %d points.");
        snprintf_(msg, sizeof msg, fmt, c->f.nSizeMin, c->f.nSizeMax);
        refuse(d, cmb3, 0, "%s", msg);
        return;
    }
    c->f.Flags |= miss;
    if (c->f.Flags & CF_FORCEFONTEXIST) {
        if (miss & CF_NOFACESEL) {
            refuse(d, cmb1, IDS_NOFACE, "There is no font with that name.", "");
            return;
        }
        if (miss & CF_NOSTYLESEL) {
            refuse(d, cmb2, IDS_NOSTYLE, "This font is not available in that style.", "");
            return;
        }
    }
    GetDlgItemTextA(d, cmb3, t, sizeof t);
    *c->f.lpLogFont = lf;
    c->f.iPointSize = 10 * (t[0] ? pt : DEFAULT_POINTS);
    c->f.nFontType = s ? s->type : RASTER_FONTTYPE;
    if ((c->f.Flags & CF_USESTYLE) && c->f.lpszStyle && s)
        lstrcpyA(c->f.lpszStyle, s->name);
    EndDialog(d, 1);
}

static BOOL command(HWND d, struct cf *c, int id, int code)
{
    switch (id) {
    case cmb1:
        if (c->busy || (code != CBN_SELCHANGE && code != CBN_EDITCHANGE))
            return TRUE;
        if (code == CBN_EDITCHANGE)
            match(d, c, id);
        if (code == CBN_SELCHANGE || cursel(d, id) >= 0)
            load_face(d, c, charset_of(d));
        else
            show_font(d, c);
        return TRUE;
    case cmb2:
    case cmb3:
        if (c->busy || (code != CBN_SELCHANGE && code != CBN_EDITCHANGE))
            return TRUE;
        if (code == CBN_EDITCHANGE) {
            match(d, c, id);
        } else if (id == cmb2) {            /* a style typed is not kept for the next face, as on Windows 98 SE */
            struct style *s = chosen_style(d, c);
            if (s)
                c->want = (int)(s - c->st);
        } else if (id == cmb3) {            /* the field changes after the message */
            char t[32];
            int i = cursel(d, id);
            if (i >= 0) {
                to(d, id, CB_GETLBTEXT, (WPARAM)i, (LPARAM)t);
                c->busy++;
                SetDlgItemTextA(d, id, t);
                c->busy--;
            }
        }
        show_font(d, c);
        return TRUE;
    case cmb4:
        if (code == CBN_SELCHANGE) {
            int i = cursel(d, id);
            if (i >= 0)
                c->f.rgbColors = (COLORREF)to(d, id, CB_GETITEMDATA, (WPARAM)i, 0);
            show_font(d, c);
        }
        return TRUE;
    case cmb5:
        if (code == CBN_SELCHANGE && !c->busy)
            show_font(d, c);
        return TRUE;
    case chx1:
    case chx2:
        show_font(d, c);
        return TRUE;
    case pshHelp:
        if (c->f.hwndOwner)
            SendMessageA(c->f.hwndOwner, cd_help, (WPARAM)d, (LPARAM)&c->f);
        return TRUE;
    case IDOK:
        finish(d, c);
        return TRUE;
    case IDCANCEL:
        EndDialog(d, 0);
        return TRUE;
    }
    return FALSE;                           /* psh3 "Apply" is for the hook */
}

static INT_PTR CALLBACK cf_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct cf *c = (struct cf *)GetWindowLongA(d, DWL_USER);
    if (m == WM_INITDIALOG)
        return init(d, (struct cf *)lp, wp);
    if (!c)                                 /* before WM_INITDIALOG: the lists ask for their heights */
        c = TlsGetValue(cd_tls);
    if (!c)
        return FALSE;
    if (c->f.Flags & CF_ENABLEHOOK) {
        INT_PTR r = (INT_PTR)c->f.lpfnHook(d, m, wp, lp);
        if (r)
            return r;
    }
    switch (m) {
    case WM_MEASUREITEM:
        return measure(d, (MEASUREITEMSTRUCT *)lp);
    case WM_DRAWITEM:
        return draw_line((DRAWITEMSTRUCT *)lp);
    case WM_COMMAND:
        return command(d, c, LOWORD(wp), HIWORD(wp));
    case WM_PAINT:
        paint_sample(d, c);
        return TRUE;
    case WM_CHOOSEFONT_GETLOGFONT: {
        DWORD miss = lp ? get_font(d, c, (LOGFONTA *)lp) : NO_CHOICE;
        SetWindowLongA(d, DWL_MSGRESULT, miss != 0);
        return TRUE;
    }
    case WM_CHOOSEFONT_SETLOGFONT:          /* only the style, as on Windows 98 SE */
        if (lp) {
            const LOGFONTA *lf = (const LOGFONTA *)lp;
            c->want = 2 * (lf->lfWeight > FW_MEDIUM) + (lf->lfItalic != 0);
            choose_style(d, c, c->want);
            show_font(d, c);
        }
        return TRUE;
    case WM_CHOOSEFONT_SETFLAGS:
        c->f.Flags = (DWORD)lp;
        return TRUE;
    case WM_DESTROY:
        if (c->sample)
            DeleteObject(c->sample);
        c->sample = NULL;
        break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI ChooseFontA(LPCHOOSEFONTA f)
{
    cd_error(0);
    if (!f) {
        cd_error(CDERR_INITIALIZATION);
        return FALSE;
    }
    if (f->lStructSize != sizeof *f || !f->lpLogFont) {
        cd_error(CDERR_STRUCTSIZE);
        return FALSE;
    }
    const void *t;
    int how = f->Flags & CF_ENABLETEMPLATEHANDLE ? CD_BYHANDLE : f->Flags & CF_ENABLETEMPLATE ? CD_BYNAME : CD_NOTEMPLATE;
    DWORD e = cd_template(how, f->hInstance, f->lpTemplateName, &t);
    if (e == CDERR_LOADRESFAILURE && how == CD_BYHANDLE)
        e = CDERR_INITIALIZATION;
    if (e == CDERR_NOTEMPLATE)
        e = CDERR_FINDRESFAILURE;
    if (!e && (f->Flags & CF_ENABLEHOOK) && !f->lpfnHook)
        e = CDERR_NOHOOK;
    if (!e && (f->Flags & CF_LIMITSIZE) && f->nSizeMax < f->nSizeMin)
        e = CFERR_MAXLESSTHANMIN;
    if (e) {
        cd_error(e);
        return FALSE;
    }
    if (!(f->Flags & CF_SCREENFONTS))       /* there are no printers */
        return no_fonts(f->hwndOwner);
    cd_register();
    struct cf c;
    memset(&c, 0, sizeof c);
    c.f = *f;
    c.start = *f->lpLogFont;
    if (!(f->Flags & CF_INITTOLOGFONTSTRUCT)) {
        memset(&c.start, 0, sizeof c.start);
        c.start.lfCharSet = f->Flags & CF_SELECTSCRIPT ? f->lpLogFont->lfCharSet : DEFAULT_CHARSET;
    }
    HDC dc = font_dc();
    c.dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    void *outer = TlsGetValue(cd_tls);
    TlsSetValue(cd_tls, &c);
    INT_PTR r = cd_dialog(how, f->hInstance, t, IDD_FONT, f->hwndOwner, cf_proc, (LPARAM)&c);
    TlsSetValue(cd_tls, outer);
    if (r == -1)
        cd_error(CDERR_DIALOGFAILURE);
    if (r != 1)
        return FALSE;
    f->Flags = c.f.Flags;
    f->iPointSize = c.f.iPointSize;
    f->rgbColors = c.f.rgbColors;
    f->nFontType = c.f.nFontType;
    return TRUE;
}
