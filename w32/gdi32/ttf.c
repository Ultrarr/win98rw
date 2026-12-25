/* GDI32.DLL for win98rw: TrueType fonts.
 *
 * .TTF and .TTC files come from the registry key Windows 98 keeps them in
 * (HKLM\Software\Microsoft\Windows\CurrentVersion\Fonts; a name without a
 * path is in the FONTS folder of the Windows directory), from that folder
 * when the key names none, and from AddFontResource. GDI32 reads their
 * names and metrics itself (the head, hhea, OS/2, post and name tables);
 * the glyphs come from W98TTF.DLL (FreeType's TrueType driver and its
 * monochrome rasterizer, w32/w98ttf), loaded only when there are
 * TrueType fonts.
 *
 * A TrueType font selected at one size is a struct face like a raster
 * font (font.c, draw.c): its glyphs are 1-bit bitmaps in the same layout,
 * made the first time a string needs them and kept per size, within a
 * memory budget (TT_BUDGET): past it the glyphs of the sizes used longest
 * ago are dropped and made again when needed. Characters too large for
 * that layout are in ttlarge.inc. Text is drawn as Windows 98
 * draws TrueType without "smooth edges": hinted, not anti-aliased.
 *
 * When W98RW_TRUETYPE is on (the default; the environment, else
 * HKLM\Software\win98rw\Settings TRUETYPE, docs/SETTINGS.md), the system's own faces
 * (System, MS Sans Serif, MS Shell Dlg, ...) are TrueType too: menus,
 * captions, dialogs and the shell. Off, they stay the raster W98RW fonts.
 * Names programs ask for that are not here (Arial, Times New Roman,
 * Courier New, Tahoma, ...) map to the Liberation fonts, which have the
 * same widths.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "../lib/w98ttf.h"
#include "../lib/ahead.h"

#define MAX_TT 64
/* bytes of glyphs (their tables and bitmaps) for all sizes: 1/128 of
 * the memory, 96 KiB to 512 KiB (160 KiB on a 20 MiB Libretto) */
static u32 tt_budget;

struct ttfont {
    char path[MAX_PATH];
    int index;                  /* in a collection */
    int removed;
    char family[LF_FACESIZE], style[LF_FACESIZE], full[LF_FULLFACESIZE];
    int upem, weight, italic, fixed, pitchfam;
    u8 head[54], hhea[36], os2[96], post[32];
    void *ft;                   /* the W98TTF face, opened on the first glyph */
    int ft_failed;
};
static struct ttfont *tts[MAX_TT];
static int ntt;

/* one font at one size */
struct ttinst {
    struct face f;              /* what draw.c and font.c see; f.tt points here */
    struct ttfont *font;
    int ppem, flags, cp;        /* flags: W98TT_BOLD/ITALIC; cp 0: symbol */
    int xppem;                  /* pixels an em across, when lfWidth asked for others; else 0 */
    int own;                    /* and the average width the font has without it (and without made up bold) */
    int like;                   /* the face of Windows it stands in for (SE_ARIAL ...) */
    int esc;                    /* the angle in tenths of a degree, 0 to 3599; f.cs and f.sn are from it */
    const u16 *uni;             /* byte -> character */
    struct gtab *gt;            /* made on first use; dropped with the glyphs */
    u8 ready[256];              /* 1: the glyph is made, 2: tt_ahead has asked for its data */
    signed char left[256];      /* of a glyph made: its first column with ink, NO_LEFT: ask the font */
    u8 ink[256];                /* and how many columns it has from there */
    struct chunk *pool;         /* their bits */
    struct shape **shapes;      /* of a large face, in place of gt (ttlarge.inc) */
    u32 bytes, stamp;
    struct ttinst *next;
};
#define NO_LEFT (-128)
static struct ttinst *insts;
static u32 tt_bytes, tt_clock;

static HMODULE dll;
static w98tt_open_t ft_open;
static w98tt_glyph_t ft_glyph;
static w98tt_outline_t ft_outline;
static w98tt_turned_t ft_turned;
static w98tt_shape_t ft_shape;
static w98tt_rows_t ft_rows;
static w98tt_hold_t ft_hold;
static w98tt_index_t ft_index;
static w98tt_ahead_t ft_ahead;
static w98tt_read_t read_ahead;

static s16 bes16(const u8 *p) { return (s16)be16(p); }

/* --------------------------------------------------------- settings */

static int is_off(const char *v)
{
    return v[0] == '0' || !stricmp_(v, "off") || !stricmp_(v, "no");
}

/* W98RW_TRUETYPE: the process's environment, else (KERNEL32 answers from
 * there) HKLM\Software\win98rw\Settings TRUETYPE; on unless it says
 * 0/off/no. The stock fonts are made once, as it is at the first start. */
int tt_system(void)
{
    char v[16];
    DWORD was = GetLastError();         /* the program's */
    DWORD n = GetEnvironmentVariableA("W98RW_TRUETYPE", v, sizeof v);
    SetLastError(was);
    return !(n && n < sizeof v && is_off(v));
}

/* ------------------------------------------------------ reading files */

static int rd(HANDLE h, u32 off, void *buf, u32 n)
{
    DWORD got = 0;
    return SetFilePointer(h, (LONG)off, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
           ReadFile(h, buf, n, &got, NULL) && got == n;
}

/* a string of the name table: Windows Unicode (English first), else Mac Roman */
static void name_get(const u8 *t, u32 len, int id, char *out, int size)
{
    out[0] = 0;
    if (len < 6)
        return;
    u32 cnt = be16(t + 2), so = be16(t + 4);
    int best = -1, bs = 99;
    for (u32 i = 0; i < cnt && 6 + i * 12 + 12 <= len; i++) {
        const u8 *r = t + 6 + i * 12;
        if (be16(r + 6) != id)
            continue;
        int pl = be16(r), en = be16(r + 2), lang = be16(r + 4), s = 99;
        if (pl == 3 && (en == 1 || en == 0))
            s = lang == 0x409 ? 0 : 1;
        else if (pl == 1 && en == 0)
            s = 2;
        if (s < bs)
            bs = s, best = (int)i;
    }
    if (best < 0)
        return;
    const u8 *r = t + 6 + best * 12;
    u32 l = be16(r + 8), o = so + be16(r + 10);
    if (o > len || l > len - o)
        return;
    if (bs < 2) {
        WCHAR w[LF_FULLFACESIZE];
        int k = 0;
        for (u32 i = 0; i + 1 < l && k < LF_FULLFACESIZE - 1; i += 2)
            w[k++] = (WCHAR)be16(t + o + i);
        int m = WideCharToMultiByte(CP_ACP, 0, w, k, out, size - 1, NULL, NULL);
        out[m > 0 ? m : 0] = 0;
    } else {
        int k = 0;
        for (u32 i = 0; i < l && k < size - 1; i++)
            out[k++] = t[o + i] < 0x80 ? (char)t[o + i] : '?';
        out[k] = 0;
    }
}

#define TTCF 0x74746366         /* 'ttcf': a collection */
/* where the face number index of the file is */
static u32 face_at(HANDLE h, int index)
{
    u8 d[12];
    return rd(h, 0, d, 12) && be32(d) == TTCF && rd(h, 12 + (u32)index * 4, d, 4) ? be32(d) : 0;
}

/* the face at off of the file: its tables; NULL if it is none */
static struct ttfont *read_face(HANDLE h, const char *path, u32 off, int index)
{
    u8 hdr[12], dir[16 * 48];
    if (!rd(h, off, hdr, 12))
        return NULL;
    u32 ver = be32(hdr), nt = be16(hdr + 4);
    if ((ver != 0x10000 && ver != 0x74727565) || !nt)   /* TrueType outlines only ('OTTO' is CFF) */
        return NULL;
    if (nt > 48)
        nt = 48;
    if (!rd(h, off + 12, dir, nt * 16))
        return NULL;
    struct ttfont *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    u32 name_off = 0, name_len = 0, have = 0;
    for (u32 i = 0; i < nt; i++) {
        const u8 *e = dir + i * 16;
        u32 tag = be32(e), o = be32(e + 8), l = be32(e + 12);
        u8 *dst = NULL;
        u32 max = 0, bit = 0;
        switch (tag) {
        case 0x68656164: dst = t->head; max = sizeof t->head; bit = 1; break;   /* head */
        case 0x68686561: dst = t->hhea; max = sizeof t->hhea; bit = 2; break;   /* hhea */
        case 0x4F532F32: dst = t->os2; max = sizeof t->os2; bit = 4; break;     /* OS/2 */
        case 0x706F7374: dst = t->post; max = sizeof t->post; bit = 8; break;   /* post */
        case 0x6E616D65: name_off = o; name_len = l; bit = 16; break;           /* name */
        case 0x676C7966: bit = 32; break;                                       /* glyf */
        }
        if (dst && !rd(h, o, dst, l < max ? l : max))
            bit = 0;
        have |= bit;
    }
    u8 *nm = name_len && name_len < 65536 ? mem_alloc_raw(name_len) : NULL;
    if ((have & 0x33) != 0x33 || !nm || !rd(h, name_off, nm, name_len)) {
        mem_free(nm);
        mem_free(t);
        return NULL;
    }
    name_get(nm, name_len, 1, t->family, sizeof t->family);
    name_get(nm, name_len, 2, t->style, sizeof t->style);
    name_get(nm, name_len, 4, t->full, sizeof t->full);
    mem_free(nm);
    t->upem = be16(t->head + 18);
    if (!t->family[0] || t->upem < 16) {
        mem_free(t);
        return NULL;
    }
    strncpy_(t->path, path, MAX_PATH);
    t->index = index;
    int mac = be16(t->head + 44);
    t->weight = (have & 4) ? be16(t->os2 + 4) : (mac & 1) ? FW_BOLD : FW_NORMAL;
    if (t->weight < 100 || t->weight > 1000)
        t->weight = (mac & 1) ? FW_BOLD : FW_NORMAL;
    t->italic = (have & 4) ? (be16(t->os2 + 62) & 1) : (mac & 2) != 0;
    if (mac & 2)
        t->italic = 1;
    t->fixed = (have & 8) && be32(t->post + 12);
    if (!(have & 4)) {          /* no OS/2: the metrics come from hhea */
        memcpy(t->os2 + 74, t->hhea + 4, 2);
        u16 d = (u16)-bes16(t->hhea + 6);
        t->os2[76] = (u8)(d >> 8);
        t->os2[77] = (u8)d;
    }
    int fam = FF_SWISS, cls = t->os2[30], pan = t->os2[32], serif = t->os2[33];
    if (t->fixed)
        fam = FF_MODERN;
    else if (cls >= 1 && cls <= 7)
        fam = FF_ROMAN;
    else if (cls == 10 || pan == 3)
        fam = FF_SCRIPT;
    else if (cls == 12 || pan == 4 || pan == 5)
        fam = FF_DECORATIVE;
    else if (pan == 2 && serif >= 2 && serif <= 10)
        fam = FF_ROMAN;
    t->pitchfam = fam | TMPF_TRUETYPE | TMPF_VECTOR | (t->fixed ? 0 : TMPF_FIXED_PITCH);
    return t;
}

static int add_face(HANDLE h, const char *path, u32 off, int index)
{
    struct ttfont *t = ntt < MAX_TT ? read_face(h, path, off, index) : NULL;
    if (t)
        tts[ntt++] = t;
    return t != NULL;
}

int tt_describe(const char *path, struct ttdesc *d)
{
    HANDLE h = file_open(path);
    struct ttfont *t = h != INVALID_HANDLE_VALUE ? read_face(h, path, 0, 0) : NULL;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    if (!t)
        return 0;
    memcpy(d->family, t->family, sizeof d->family);
    memcpy(d->style, t->style, sizeof d->style);
    memcpy(d->full, t->full, sizeof d->full);
    d->upem = t->upem;
    d->ascent = be16(t->os2 + 74);
    d->descent = be16(t->os2 + 76);
    d->gap = bes16(t->hhea + 8);
    d->weight = t->weight;
    d->italic = t->italic;
    d->pitchfam = t->pitchfam;
    d->avg = be16(t->os2 + 2);
    d->max = be16(t->hhea + 10);
    mem_free(t);
    return 1;
}

/* W98TTF.DLL is looked for when the first font is added and loaded only
 * when the first glyph is made: a process that draws no TrueType text
 * (and every process with TRUETYPE off) does not map FreeType at all */
static char dll_path[MAX_PATH];
static int dll_found = -1;          /* -1: not looked for yet */

static int find_dll(void)
{
    if (dll_found >= 0)
        return dll_found;
    char dir[MAX_PATH], *f;
    dll_found = (path_own(dir) && path_join(dll_path, sizeof dll_path, dir, "W98TTF.DLL") &&
                 GetFileAttributesA(dll_path) != INVALID_FILE_ATTRIBUTES) ||
                SearchPathA(NULL, "W98TTF.DLL", NULL, sizeof dll_path, dll_path, &f);
    return dll_found;
}

static int load_dll(void)
{
    if (dll)
        return 1;
    if (!find_dll())
        return 0;
    HMODULE h = LoadLibraryA(dll_path);
    if (!h) {
        dll_found = 0;
        return 0;
    }
    ft_open = (void *)GetProcAddress(h, "W98TT_Open");
    ft_glyph = (void *)GetProcAddress(h, "W98TT_Glyph");
    ft_outline = (void *)GetProcAddress(h, "W98TT_Outline");
    ft_turned = (void *)GetProcAddress(h, "W98TT_Turned");
    ft_shape = (void *)GetProcAddress(h, "W98TT_Shape");
    ft_rows = (void *)GetProcAddress(h, "W98TT_Rows");
    ft_hold = (void *)GetProcAddress(h, "W98TT_Hold");
    ft_index = (void *)GetProcAddress(h, "W98TT_Index");    /* GetKerningPairs only */
    ft_ahead = (void *)GetProcAddress(h, "W98TT_Ahead");
    read_ahead = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_FileAhead");
    if (!ft_open || !ft_glyph || !ft_outline || !ft_turned || !ft_hold) {
        FreeLibrary(h);
        dll_found = 0;
        return 0;
    }
    dll = h;
    return 1;
}

/* a .TTF or .TTC file: the faces added (0: none, or no W98TTF.DLL) */
int tt_add(const char *path)
{
    if (!find_dll()) {
        dbgout("gdi: no W98TTF.DLL for %s\n", path);
        return 0;
    }
    HANDLE h = file_open(path);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u8 hdr[12];
    int n = 0;
    if (rd(h, 0, hdr, 12)) {
        int cnt = be32(hdr) == TTCF ? (int)imin((int)(be32(hdr + 8) & 0x7FFFFFFF), 16) : 1;
        for (int i = 0; i < cnt; i++)
            n += add_face(h, path, face_at(h, i), i);
    }
    CloseHandle(h);
    if (n)
        dbgout("gdi: %d TrueType faces from %s\n", n, path);
    return n;
}

int tt_has(const char *path)
{
    for (int i = 0; i < ntt; i++)
        if (!tts[i]->removed && !stricmp_(tts[i]->path, path))
            return 1;
    return 0;
}

int tt_remove(const char *path)
{
    int n = 0;
    for (int i = 0; i < ntt; i++)
        if (!tts[i]->removed && !stricmp_(tts[i]->path, path))
            tts[i]->removed = 1, n++;
    return n;
}

/* the fonts of the registry, else of the FONTS folder */
void tt_init(void)
{
    struct reg r;
    HKEY k;
    int any = 0;
    if (reg_find(&r) && !r.open(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Fonts", 0, KEY_READ, &k)) {
        char name[128], data[MAX_PATH];
        for (DWORD i = 0; i < 256; i++) {
            DWORD nl = sizeof name, dl = sizeof data - 1, type = 0;
            if (r.value(k, i, name, &nl, NULL, &type, (BYTE *)data, &dl))
                break;
            if (type != REG_SZ)
                continue;
            data[dl < sizeof data ? dl : sizeof data - 1] = 0;
            if (font_is_tt(data))
                any |= font_load_named(data) > 0;
        }
        r.close(k);
    }
    char dir[MAX_PATH], fonts[MAX_PATH], path[MAX_PATH];
    if (any || !GetWindowsDirectoryA(dir, sizeof dir) || !path_join(fonts, sizeof fonts, dir, "FONTS") ||
        !path_join(path, sizeof path, fonts, "*.TTF"))
        return;
    WIN32_FIND_DATAA fd;
    HANDLE f = FindFirstFileA(path, &fd);
    if (f == INVALID_HANDLE_VALUE)
        return;
    do
        if (path_join(path, sizeof path, fonts, fd.cFileName))
            font_load_named(path);
    while (FindNextFileA(f, &fd));
    FindClose(f);
}

/* ---------------------------------------------------------- matching */

/* what a name stands for: system (only while W98RW_TRUETYPE is on) */
static const struct { const char *name, *family; int sys; } tt_alias[] = {
    { "System", "Liberation Sans", 1 }, { "MS Sans Serif", "Liberation Sans", 1 },
    { "MS Shell Dlg", "Liberation Sans", 1 }, { "MS Shell Dlg 2", "Liberation Sans", 1 },
    { "Microsoft Sans Serif", "Liberation Sans", 1 }, { "Helv", "Liberation Sans", 1 },
    { "MS Serif", "Liberation Serif", 1 }, { "Tms Rmn", "Liberation Serif", 1 },
    { "Courier", "Liberation Mono", 1 },
    { "Arial", "Liberation Sans", 0 }, { "Helvetica", "Liberation Sans", 0 }, { "Tahoma", "Liberation Sans", 0 },
    { "Verdana", "Liberation Sans", 0 }, { "Arimo", "Liberation Sans", 0 }, { "Arial Narrow", "Liberation Sans", 0 },
    { "Times New Roman", "Liberation Serif", 0 }, { "Times", "Liberation Serif", 0 }, { "Tinos", "Liberation Serif", 0 },
    { "Georgia", "Liberation Serif", 0 }, { "Book Antiqua", "Liberation Serif", 0 },
    { "Courier New", "Liberation Mono", 0 }, { "Lucida Console", "Liberation Mono", 0 }, { "Cousine", "Liberation Mono", 0 },
};

static int family_known(const char *fam)
{
    for (int i = 0; i < ntt; i++)
        if (!tts[i]->removed && !stricmp_(tts[i]->family, fam))
            return 1;
    return 0;
}

/* the family name stands for (NULL: none of ours) */
static const char *family_of(const char *name)
{
    if (!name[0])
        return NULL;
    if (family_known(name))
        return name;
    for (unsigned i = 0; i < sizeof tt_alias / sizeof tt_alias[0]; i++)
        if (!stricmp_(name, tt_alias[i].name) && (!tt_alias[i].sys || tt_system()) && family_known(tt_alias[i].family))
            return tt_alias[i].family;
    return NULL;
}

/* a name of ours for a raster font of Windows */
static int raster_name(const char *name)
{
    for (unsigned i = 0; i < sizeof tt_alias / sizeof tt_alias[0]; i++)
        if (tt_alias[i].sys && !stricmp_(name, tt_alias[i].name))
            return !family_known(name);
    return 0;
}

int tt_family(const char *name) { return family_of(name) != NULL; }

/* byte -> character for each code page we know */
static u16 uni_tab[4][256];
static int uni_cp[4];

static const u16 *uni_for(int cp)
{
    for (int i = 0; i < 4; i++)
        if (uni_cp[i] == cp)
            return uni_tab[i];
    for (int i = 0; i < 4; i++)
        if (!uni_cp[i]) {
            for (int c = 0; c < 256; c++) {
                char b = (char)c;
                WCHAR w = 0;
                uni_tab[i][c] = c < 0x20 || MultiByteToWideChar((UINT)cp, 0, &b, 1, &w, 1) != 1 ? (u16)c : w;
            }
            uni_cp[i] = cp;
            return uni_tab[i];
        }
    return uni_tab[0];
}

/* the code page of a character set (0: symbol). ANSI_CHARSET goes to the
 * system's ANSI code page, as the [FontSubstitutes] of a Russian Windows
 * 98 make it (Arial,0=Arial,204): our choice for every language. */
static int cp_of(int cs, int *charset)
{
    int acp = (int)GetACP(), cp;
    if (acp != 1250 && acp != 1251 && acp != 1252)
        acp = 1252;
    switch (cs) {
    case SYMBOL_CHARSET: *charset = SYMBOL_CHARSET; return 0;
    case RUSSIAN_CHARSET: cp = 1251; break;
    case EASTEUROPE_CHARSET: cp = 1250; break;
    case OEM_CHARSET: *charset = OEM_CHARSET; return (int)GetOEMCP();
    default: cp = acp; break;
    }
    *charset = cp == 1251 ? RUSSIAN_CHARSET : cp == 1250 ? EASTEUROPE_CHARSET : ANSI_CHARSET;
    return cp;
}

static int mul_div(int a, int b, int c) { return (int)(((s64)a * b + (a < 0 ? -c / 2 : c / 2)) / c); }

#include "ttsizes.inc"

/* A program that asks for one of these by its Windows name gets a
 * Liberation font with the sizes Windows gives that name */
enum { SE_NONE, SE_ARIAL, SE_TIMES, SE_COURIER, SE_DIALOG };

/* MS Sans Serif 8, the font of dialogs: 11 pixels an em in a cell of 13 */
#define DLG_PPEM 11
#define DLG_ASCENT 11
#define DLG_DESCENT 2

static int like_of(const char *name, const struct ttfont *t)
{
    static const struct { const char *name, *family; int like; } se[] = {
        { "Arial", "Liberation Sans", SE_ARIAL }, { "Helvetica", "Liberation Sans", SE_ARIAL },
        { "Times New Roman", "Liberation Serif", SE_TIMES }, { "Times", "Liberation Serif", SE_TIMES },
        { "Courier New", "Liberation Mono", SE_COURIER },
        { "MS Sans Serif", "Liberation Sans", SE_DIALOG }, { "MS Shell Dlg", "Liberation Sans", SE_DIALOG },
        { "MS Shell Dlg 2", "Liberation Sans", SE_DIALOG }, { "Microsoft Sans Serif", "Liberation Sans", SE_DIALOG },
        { "Helv", "Liberation Sans", SE_DIALOG },
    };
    for (unsigned i = 0; i < sizeof se / sizeof se[0]; i++)
        if (!stricmp_(name, se[i].name) && !stricmp_(t->family, se[i].family))
            return se[i].like;
    return SE_NONE;
}

/* the ascent and the descent in the font's units */
static void win_cell(const struct ttfont *t, int *asc, int *desc)
{
    *asc = be16(t->os2 + 74);
    *desc = be16(t->os2 + 76);
    if (!*asc && !*desc)
        *asc = bes16(t->hhea + 4), *desc = -bes16(t->hhea + 6);
}

/* the ascent and the descent at ppem; outside the table they grow evenly */
static void cell_of(const struct ttfont *t, int ppem, int like, int bold, int *asc, int *desc)
{
    int up = t->upem, wa, wd;
    if (like == SE_DIALOG && ppem == DLG_PPEM) {
        *asc = DLG_ASCENT;
        *desc = DLG_DESCENT;
        return;
    }
    if (like && like != SE_DIALOG && ppem >= SE_PPEM_MIN && ppem <= SE_PPEM_MAX) {
        const u8 *m = se_sizes[like - 1][bold].m[ppem - SE_PPEM_MIN];
        *asc = m[0];
        *desc = m[1];
        return;
    }
    win_cell(t, &wa, &wd);
    *asc = mul_div(wa, ppem, up);
    *desc = mul_div(wd, ppem, up);
}

/* The rows of the underline and the strikeout, from the font's own places
 * and strokes; the Liberation fonts say where the bottom of the line
 * under the text is, those of Windows where its top is */
static void inst_lines(struct face *f, const struct ttfont *t, int ppem, int like, int lean)
{
    if (like == SE_DIALOG) {            /* as the raster font's (text_lines) */
        f->uline = f->ascent + 1;
        f->uthick = f->sthick = imax(1, f->h / 12);
        f->sline = f->ilead + 2 * (f->ascent - f->ilead) / 3 - f->sthick / 2;
        return;
    }
    int up = t->upem, up_pos = bes16(t->post + 8), up_th = bes16(t->post + 10);
    int so_th = like ? 102 : bes16(t->os2 + 26), so_pos = like ? 530 : bes16(t->os2 + 28);
    if (lean) {                 /* made up italic: all of it is this much more (measured) */
        up_pos = up_pos * 69 / 64;
        up_th = up_th * 69 / 64;
        so_pos = so_pos * 69 / 64;
        so_th = so_th * 69 / 64;
    }
    f->uline = f->ascent - mul_div(like ? up_pos - up_th : up_pos, ppem, up);
    f->uthick = imax(1, mul_div(up_th, ppem, up));
    f->sline = f->ascent - mul_div(so_pos, ppem, up);
    f->sthick = imax(1, mul_div(so_th, ppem, up));
}

/* tmMaxCharWidth at ppem pixels an em: the box around all glyphs (head),
 * wider by what the cell's height leans */
static int max_width(const struct ttfont *t, int ppem, int flags)
{
    int w = bes16(t->head + 40) - bes16(t->head + 36);
    if (flags & W98TT_ITALIC)
        w += (be16(t->os2 + 74) + be16(t->os2 + 76)) * 87 / 256;
    return imax(1, mul_div(w, ppem, t->upem) + (flags & W98TT_BOLD ? 1 : 0));
}

/* the metrics of t at ppem into f. angle: Windows then does not look at
 * its tables of sizes, and the cell grows evenly. */
static void inst_metrics(struct face *f, const struct ttfont *t, int ppem, int flags, int like, int angle)
{
    int up = t->upem, wa, wd;
    win_cell(t, &wa, &wd);
    int bold = flags & W98TT_BOLD ? 1 : 0, se_bold = bold || t->weight >= FW_SEMIBOLD, desc;
    cell_of(t, ppem, angle ? SE_NONE : like, se_bold, &f->ascent, &desc);
    f->h = f->ascent + desc;
    if (f->h < 1)
        f->h = 1;
    f->ilead = imax(0, f->h - ppem);
    inst_lines(f, t, ppem, like, flags & W98TT_ITALIC);
    int gap = bes16(t->hhea + 8) - ((wa + wd) - (bes16(t->hhea + 4) - bes16(t->hhea + 6)));
    f->elead = imax(0, mul_div(gap, ppem, up));
    f->avgw = imax(1, mul_div(bes16(t->os2 + 2), ppem, up) + bold);
    f->maxw = max_width(t, ppem, flags);
    if (like && like != SE_DIALOG) {
        const struct se_size *s = &se_sizes[like - 1][se_bold];
        f->avgw = imax(1, mul_div(s->avgw, ppem, 2048));
        f->maxw = imax(f->avgw, mul_div(s->maxw, ppem, 2048));
    }
    f->pixw = t->fixed ? f->avgw : 0;
    f->hang = bold;
    f->weight = bold ? FW_BOLD : t->weight;
    f->italic = t->italic || (flags & W98TT_ITALIC);
    f->pitchfam = t->pitchfam;
    f->points = mul_div(f->h - f->ilead, 72, 96);
    f->first = 0x20;
    f->last = 0xFF;
    f->defch = 0x1F;
    f->brk = 0x20;
    strncpy_(f->name, t->family, LF_FACESIZE);
}

#define PIXELS_MAX 32767        /* of a cell and of an em */

/* the pixels per em for lfHeight h (Windows: negative the em, positive the cell) */
static int ppem_for(const struct ttfont *t, int h, int like, int bold)
{
    int cell = be16(t->os2 + 74) + be16(t->os2 + 76);
    if (cell <= 0)
        cell = t->upem;
    int p = h < 0 ? -h : h ? mul_div(h, t->upem, cell) : 16, a, d;
    if (like == SE_DIALOG && h == DLG_ASCENT + DLG_DESCENT)
        return DLG_PPEM;
    if (h > 0 && !like) {
        /* the size nearest to it with just that cell; when there is none,
         * the largest whose cell is lower */
        p = imax(p, 1);
        while (p > 1 && (cell_of(t, p, like, bold, &a, &d), a + d > h))
            p--;
        while ((cell_of(t, p, like, bold, &a, &d), a + d < h) && (cell_of(t, p + 1, like, bold, &a, &d), a + d <= h))
            p++;
    } else if (h > 0 && like != SE_DIALOG) {
        /* Windows takes a size whose cell is that high: the smallest, or
         * for a cell of more rows than the table has sizes the one nearest
         * to p. When there is none, the largest whose cell is lower. An em
         * is more than 3/4 of its cell, and where the table ends the cells
         * are up to 7 rows lower again. */
        int want = h > SE_PPEM_MAX ? p : 0, best = 0x7FFFFFFF;
        p = 1;
        for (int q = imax(1, h * 3 / 4 - 4);; q++) {
            cell_of(t, q, like, bold, &a, &d);
            if (a + d > h + 8)
                break;
            int off = a + d == h ? iabs(q - want) : 0x7FFFFFFF;
            if (off < best || (a + d < h && off == best))
                best = off, p = q;
        }
    }
    p = imax(p, 1);
    /* our choice: in Windows the sizes of a higher cell turn negative */
    while (cell_of(t, p, like, bold, &a, &d), a + d > PIXELS_MAX)
        p--;
    return p;
}

/* v pixels of an em at the average width asked for, own being the font's:
 * by the ratio in 24.8, rounded down */
static int wider(int v, int width, int own)
{
    return (int)((s64)v * (((width << 9) / own + 1) >> 1) >> 8);
}

/* The width asked for is the average one. Windows stretches by it over the
 * font's own average in whole pixels, and hints with whole pixels an em. A
 * ratio that is 0 in 8.8 bits, or does not fit them, does not count. */
static int xppem_for(int own_width, int ppem, int width)
{
    int ratio = ((width << 9) / own_width + 1) >> 1;
    if (width <= 0 || width == own_width || !ratio || ratio > 0xFFFF)
        return 0;
    return imax(1, imin(wider(ppem, width, own_width), PIXELS_MAX));
}

/* The sine of a tenths of a degree by 10000: that of whole degrees
 * rounded, a straight line between them rounded again */
static int sin_of(int a)
{
    static const u16 s[92] = {
        0, 175, 349, 523, 698, 872, 1045, 1219, 1392, 1564, 1736, 1908, 2079, 2250, 2419, 2588,
        2756, 2924, 3090, 3256, 3420, 3584, 3746, 3907, 4067, 4226, 4384, 4540, 4695, 4848, 5000, 5150,
        5299, 5446, 5592, 5736, 5878, 6018, 6157, 6293, 6428, 6561, 6691, 6820, 6947, 7071, 7193, 7314,
        7431, 7547, 7660, 7771, 7880, 7986, 8090, 8192, 8290, 8387, 8480, 8572, 8660, 8746, 8829, 8910,
        8988, 9063, 9135, 9205, 9272, 9336, 9397, 9455, 9511, 9563, 9613, 9659, 9703, 9744, 9781, 9816,
        9848, 9877, 9903, 9925, 9945, 9962, 9976, 9986, 9994, 9998, 10000, 9998,
    };
    a %= 3600;
    int neg = a >= 1800;
    if (neg)
        a -= 1800;
    if (a > 900)
        a = 1800 - a;
    int v = s[a / 10] + ((s[a / 10 + 1] - s[a / 10]) * (a % 10) * 2 + 10) / 20;
    return neg ? -v : v;
}

static const struct face *instance(struct ttfont *t, int ppem, int width, int flags, int cp, int charset, int like, int esc)
{
    struct face own;
    int xppem = 0, fat = flags & W98TT_BOLD;       /* 1: a pixel of each width is made up bold's */
    if (width) {
        inst_metrics(&own, t, ppem, flags, like, esc);
        xppem = xppem_for(imax(1, own.avgw - fat), ppem, width - fat);
    }
    for (struct ttinst *i = insts; i; i = i->next)
        if (i->font == t && i->ppem == ppem && i->xppem == xppem && (!xppem || i->f.avgw == width) && i->flags == flags && i->cp == cp && i->like == like &&
            i->esc == esc)
            return &i->f;
    struct ttinst *i = mem_alloc(sizeof *i);
    if (!i)
        return NULL;
    i->font = t;
    i->ppem = ppem;
    i->xppem = xppem;
    i->flags = flags;
    i->cp = cp;
    i->like = like;
    i->esc = esc;
    i->uni = cp ? uni_for(cp) : NULL;
    inst_metrics(&i->f, t, ppem, flags, like, esc);
    if (esc) {
        i->f.cs = sin_of(esc + 900);
        i->f.sn = sin_of(esc);
    }
    i->own = imax(1, i->f.avgw - fat);
    if (xppem) {
        i->f.maxw = like ? imax(width, mul_div(i->f.maxw, width, i->f.avgw)) : max_width(t, xppem, flags);
        i->f.avgw = width;
        i->f.pixw = t->fixed ? width : 0;
    }
    i->f.large = i->f.h > 255 || imax(ppem, xppem) > 255;
    i->f.charset = charset;
    i->f.tt = i;
    i->next = insts;
    insts = i;
    return &i->f;
}

/* The TrueType font for lf. *score: as font.c's face_cost, or TT_NAMED
 * when the name is one of ours: then it wins. */
const struct face *tt_match(const LOGFONTA *lf, int *score)
{
    *score = 0;
    if (!ntt || dll_found != 1)
        return NULL;
    LOGFONTA sys;
    if (!stricmp_(lf->lfFaceName, "System") && !family_known("System")) {
        /* Windows has one size of it, bold, 16 rows with 13 to the em, and
         * repeats its pixels: Delphi forms are laid out by its height */
        int h = lf->lfHeight, rows = h < 0 ? 13 : 16, k = h ? (4 * imin(iabs(h), 0xFFFF) + rows) / (4 * rows) : 1;
        sys = *lf;
        sys.lfHeight = 16 * imax(1, imin(k, 8));
        sys.lfWeight = FW_BOLD;
        lf = &sys;
    }
    const char *want = lf->lfFaceName, *fam = family_of(want);
    int named = fam != NULL;
    if (!fam) {
        /* no name, or one we do not know: by pitch and family */
        int pf = lf->lfPitchAndFamily;
        fam = (pf & 3) == FIXED_PITCH || (pf & 0xF0) == FF_MODERN ? "Liberation Mono"
            : (pf & 0xF0) == FF_ROMAN ? "Liberation Serif" : "Liberation Sans";
        if (!family_known(fam)) {
            fam = NULL;
            for (int i = 0; i < ntt && !fam; i++)
                if (!tts[i]->removed)
                    fam = tts[i]->family;
        }
        if (!fam)
            return NULL;
    }
    int bold = lf->lfWeight >= FW_SEMIBOLD, italic = lf->lfItalic != 0;
    struct ttfont *best = NULL;
    int bs = 0;
    for (int i = 0; i < ntt; i++) {
        struct ttfont *t = tts[i];
        if (t->removed || stricmp_(t->family, fam))
            continue;
        int s = iabs(t->weight - (lf->lfWeight ? (int)lf->lfWeight : FW_NORMAL)) / 100;
        if ((t->weight >= FW_SEMIBOLD) != bold)
            s += 20;
        if (t->italic != italic)
            s += italic ? 10 : 40;
        if (!best || s < bs)
            best = t, bs = s;
    }
    if (!best)
        return NULL;
    int flags = (bold && best->weight < FW_SEMIBOLD ? W98TT_BOLD : 0) | (italic && !best->italic ? W98TT_ITALIC : 0);
    int charset, cp = cp_of(lf->lfCharSet, &charset);
    if (lf->lfOutPrecision == OUT_TT_ONLY_PRECIS)
        named = 1;
    /* named: it wins. Otherwise font.c weighs it against the raster fonts
     * (187 lets a raster font of the size, or one row smaller, win) */
    if (named)
        *score = TT_NAMED;
    else if (lf->lfCharSet == OEM_CHARSET)
        *score = 65000;
    else if (lf->lfOutPrecision == OUT_TT_PRECIS)
        *score = -1;
    else
        *score = tt_system() ? 187 : 1875;
    /* Windows does not turn its raster fonts, so what stands in for one
     * stays upright. The angle is 16 bits; lfOrientation is not looked at. */
    int esc = raster_name(want) ? 0 : ((s16)lf->lfEscapement % 3600 + 3600) % 3600;
    if (esc && *score != TT_NAMED && lf->lfCharSet != OEM_CHARSET)
        *score = -1;
    int like = like_of(want, best);
    /* a name that stands for a raster font keeps its width: Windows only
     * repeats such a font's pixels */
    int width = raster_name(want) ? 0 : imin(iabs((s16)lf->lfWidth), PIXELS_MAX);
    return instance(best, ppem_for(best, imax((s16)lf->lfHeight, -PIXELS_MAX), esc && like != SE_DIALOG ? SE_NONE : like, bold), width, flags, cp, charset, like, esc);
}

/* ------------------------------------------------------------ glyphs */

static void drop_shapes(struct ttinst *i);

static void inst_flush(struct ttinst *i)
{
    drop_shapes(i);
    pool_drop(&i->pool);
    mem_free(i->gt);
    i->gt = NULL;
    i->f.gt = NULL;
    tt_bytes -= i->bytes;
    i->bytes = 0;
    memset(i->ready, 0, sizeof i->ready);
}

/* the glyph table of a TrueType face (font.c's face_glyphs); NULL: a large one */
const struct gtab *tt_table(const struct face *f)
{
    struct ttinst *i = f->tt;
    if (!i->gt) {
        if (f->large)
            return NULL;
        static struct gtab none;
        i->gt = mem_alloc(sizeof *i->gt);
        if (!i->gt)
            return &none;
        i->f.gt = i->gt;
        i->gt->clean = 1;
        i->bytes += sizeof *i->gt;
        tt_bytes += sizeof *i->gt;
    }
    return i->gt;
}

static u32 budget_size(void)
{
    if (!tt_budget) {
        MEMORYSTATUS ms;
        memset(&ms, 0, sizeof ms);
        ms.dwLength = sizeof ms;
        GlobalMemoryStatus(&ms);
        tt_budget = (u32)(ms.dwTotalPhys / 128);
        tt_budget = tt_budget < (96u << 10) ? 96u << 10 : tt_budget > (512u << 10) ? 512u << 10 : tt_budget;
    }
    return tt_budget;
}

/* over the budget: the glyphs of the sizes used longest ago go */
static void budget(struct ttinst *keep)
{
    budget_size();
    while (tt_bytes > tt_budget) {
        struct ttinst *old = NULL;
        for (struct ttinst *i = insts; i; i = i->next)
            if (i != keep && i->bytes && (!old || i->stamp < old->stamp))
                old = i;
        if (!old)
            break;
        inst_flush(old);
    }
}

static u8 *pool_get(struct ttinst *i, unsigned n) { return pool_take(&i->pool, n, &i->bytes, &tt_bytes); }

/* row y of a glyph, from the top */
static const u8 *glyph_row(const struct w98tt_glyph *g, int y)
{
    return g->pitch > 0 ? g->bits + y * g->pitch : g->bits + (g->h - 1 - y) * -g->pitch;
}

/* the size for W98TTF.DLL */
static int size_of(const struct ttinst *i) { return W98TT_SIZE(i->ppem, i->xppem); }

static int font_open(struct ttfont *t)
{
    if (!t->ft && !t->ft_failed) {
        t->ft = load_dll() ? ft_open(t->path, t->index) : NULL;
        t->ft_failed = !t->ft;
    }
    return t->ft != NULL;
}

/* Before a font is opened for a call that may wait (tt_ahead): W98TTF.DLL
 * and what FreeType reads to open the font come into the disk cache, others
 * may run meanwhile. The outlines (glyf) are not among it, nor tables
 * FreeType's TrueType driver leaves alone. */
#define OPEN_BLOCK 4096u
#define OPEN_BLOCKS 1024                /* our choice: of a larger font the end is read as it comes */
/* At the end of the code: every other function stays on the page it was on,
 * with those it is used with. */
#define APART __attribute__((noinline, section(".text$open")))
static APART int opening(u32 tag)
{
    static const char tags[] = "OS/2cmapcvt fpgmgasphheaheadhmtxkernlocamaxpnamepostprep";
    for (const char *t = tags; *t; t += 4)
        if (be32((const u8 *)t) == tag)
            return 1;
    return 0;
}

static APART void open_ahead(const struct ttfont *t)
{
    u8 dir[16 * 48];
    u32 want[OPEN_BLOCKS / 32] = { 0 }, off, nt = 0;
    if (t->ft || t->ft_failed)
        return;
    if (!dll && find_dll())
        load_ahead(1, dll_path);
    file_ahead(1, t->path, 0, OPEN_BLOCK);
    HANDLE h = file_open(t->path);
    if (h == INVALID_HANDLE_VALUE)
        return;
    off = face_at(h, t->index);
    if (rd(h, off, dir, 12))
        nt = be16(dir + 4) < 48 ? be16(dir + 4) : 48;
    if (!rd(h, off + 12, dir, nt * 16))
        nt = 0;
    CloseHandle(h);                     /* nothing is open while others run */
    for (u32 i = 0; i < nt; i++) {
        u32 at = be32(dir + i * 16 + 8), n = be32(dir + i * 16 + 12);
        if (!n || !opening(be32(dir + i * 16)) || at >= OPEN_BLOCKS * OPEN_BLOCK)
            continue;
        n = n < OPEN_BLOCKS * OPEN_BLOCK - at ? n : OPEN_BLOCKS * OPEN_BLOCK - at;
        for (u32 b = at / OPEN_BLOCK; b <= (at + n - 1) / OPEN_BLOCK; b++)
            want[b / 32] |= 1u << b % 32;
    }
    for (u32 b = 0, k; b < OPEN_BLOCKS; b = k + 1) {
        for (k = b; k < OPEN_BLOCKS && want[k / 32] >> k % 32 & 1; k++)
            ;
        if (k > b)
            file_ahead(1, t->path, b * OPEN_BLOCK, (k - b) * OPEN_BLOCK);
    }
}

static unsigned code_of(const struct ttinst *i, u8 c, int *flags)
{
    *flags = i->flags | (i->cp ? 0 : W98TT_SYMBOL);
    return i->cp ? i->uni[c] : c;
}

/* a / b rounded down (b > 0) */
static int div_down(int a, int b) { return (a < 0 ? a - b + 1 : a) / b; }

/* v pixels of the em's height as lfWidth stretches them */
static int stretch(const struct ttinst *i, int v)
{
    if (!i->xppem)
        return v;
    return i->xppem < PIXELS_MAX ? wider(v, i->f.avgw - (i->flags & W98TT_BOLD), i->own) : div_down(v * i->xppem, i->ppem);
}

/* The em of i as it is drawn, in whole pixels: its width and its height are
 * turned along x and y, then the width is stretched and the height leans */
static void em_of(const struct ttinst *i, struct w98tt_turn *t)
{
    int c = turned(&i->f) ? turn_mul(i->ppem, i->f.cs) : i->ppem, s = turn_mul(i->ppem, i->f.sn);
    int xx = stretch(i, c), yx = stretch(i, s), xy = -s, yy = c;
    if (i->flags & W98TT_ITALIC) {
        xy += W98TT_LEAN(c);
        yy += W98TT_LEAN(s);
    }
    *t = (struct w98tt_turn){ .xx = xx, .xy = xy, .yx = yx, .yy = yy };
}

/* The size a glyph at i's angle is hinted at, and what its points then go
 * through: it is hinted at the larger part of the em's width and height */
static void turn_of(const struct ttinst *i, struct w98tt_turn *t)
{
    em_of(i, t);
    int w = imax(1, imax(iabs(t->xx), iabs(t->yx))), h = imax(1, imax(iabs(t->xy), iabs(t->yy)));
    t->size = W98TT_SIZE(h, w == h ? 0 : w);
    t->xx = mul_div(t->xx, 0x10000, w);
    t->yx = mul_div(t->yx, 0x10000, w);
    t->xy = mul_div(t->xy, 0x10000, h);
    t->yy = mul_div(t->yy, 0x10000, h);
}

/* The glyph of code at i's angle in the glyphs' memory (keep; it goes with
 * them) or on the heap. *adv: the advance at the size of turn_of. NULL: no
 * glyph, or no memory. */
static struct tglyph *turned_glyph(struct ttinst *i, int fl, unsigned code, int keep, int *adv)
{
    struct w98tt_turn t;
    struct w98tt_glyph g;
    turn_of(i, &t);
    if (!ft_turned(i->font->ft, &t, fl & ~W98TT_ITALIC, code, &g, NULL))
        return NULL;
    if (adv)
        *adv = g.adv;
    int pitch = (g.w + 7) / 8;
    unsigned size = sizeof(struct tglyph) + (unsigned)(pitch * g.h);
    struct tglyph *o = keep ? (struct tglyph *)pool_get(i, (size + 3) & ~3u) : mem_alloc_raw(size);
    if (!o)
        return NULL;
    o->left = (s16)g.left;
    o->top = (s16)g.top;
    o->w = (s16)g.w;
    o->h = (s16)g.h;
    for (int y = 0; y < g.h; y++)
        memcpy(o->bits + y * pitch, glyph_row(&g, y), (unsigned)pitch);
    return o;
}

#include "ttlarge.inc"

/* glyph c of i into its table, in the layout of a raster font: columns of
 * eight pixels, f.h bytes each, the origin at the left of column 0 (further
 * on when the glyph has ink left of it: tt_cols) and the cell's top at row 0.
 * 0: it is too large for the table */
static int make(struct ttinst *i, u8 c)
{
    struct gtab *gt = i->gt;
    struct w98tt_glyph g;
    int fl;
    unsigned code = code_of(i, c, &fl);
    i->ready[c] = 1;
    gt->bits[c] = NULL;
    gt->top[c] = gt->bot[c] = 0;
    i->left[c] = NO_LEFT;
    if (!ft_glyph(i->font->ft, size_of(i), fl, code, &g)) {
        gt->w[c] = gt->adv[c] = (u8)imin(255, i->f.avgw);
        return 1;
    }
    int adv = imax(0, g.adv), w = imax(adv, g.left + g.w), h = i->f.h;
    if (w >= W_ASK || g.w >= W_ASK || g.left <= NO_LEFT)
        return 0;
    gt->adv[c] = (u8)adv;
    gt->w[c] = (u8)w;
    if (adv == g.adv && g.left < 128) {
        i->left[c] = (signed char)(g.w ? g.left : 0);
        i->ink[c] = (u8)g.w;
    }
    if (turned(&i->f)) {
        gt->w[c] = (u8)adv;
        gt->bits[c] = (const u8 *)turned_glyph(i, fl, code, 1, NULL);
        return 1;
    }
    if (w - adv > i->f.over)
        i->f.over = w - adv;
    if (!g.w || !g.h || !w)
        return 1;
    int lead = i->left[c] != NO_LEFT && i->left[c] < 0 ? -i->left[c] : 0;
    w += lead;
    u8 *b = pool_get(i, (unsigned)((w + 7) / 8 * h));
    if (!b)
        return 1;
    if (lead) {
        gt->w[c] = W_ASK;
        i->f.under = imax(i->f.under, lead);
    }
    memset(b, 0, (unsigned)((w + 7) / 8 * h));
    int top = h, bot = 0;
    for (int r = 0; r < g.h; r++) {
        int y = i->f.ascent - g.top + r;
        if (y < 0 || y >= h)
            continue;
        const u8 *src = glyph_row(&g, r);
        int ink = 0;
        for (int x = 0; x < g.w; x++)
            if (src[x >> 3] & (0x80 >> (x & 7))) {
                int X = g.left + lead + x;
                if (X < 0 || X >= w)
                    continue;
                b[(X >> 3) * h + y] |= (u8)(0x80 >> (X & 7));
                ink = 1;
            }
        if (ink) {
            if (y < top) top = y;
            if (y + 1 > bot) bot = y + 1;
        }
    }
    if (top < bot) {
        gt->bits[c] = b;
        gt->top[c] = (u8)top;
        gt->bot[c] = (u8)bot;
    }
    return 1;
}

/* how many of the first characters of s have their glyphs made */
static int made(const u8 *rd, const u8 *s, int n)
{
    int k = 0;
    /* ready is 0, 1 or 2 */
    while (k + 4 <= n && (rd[s[k]] & rd[s[k + 1]] & rd[s[k + 2]] & rd[s[k + 3]]) == 1)
        k += 4;
    while (k < n && rd[s[k]] == 1)
        k++;
    return k;
}

/* whether all have; they are used now */
int tt_made(const struct face *f, const u8 *s, int n)
{
    f->tt->stamp = ++tt_clock;
    return made(f->tt->ready, s, n) == n;
}

#define AHEAD_CODES 64                  /* different characters at once: a line of text */
int tt_ahead(const struct face *cf, const u8 *s, int n)
{
    struct ttinst *i = cf->tt;
    int k = made(i->ready, s, n), m = 0, fl = 0;
    i->stamp = ++tt_clock;
    if (k >= n)
        return 0;
    while (k < n && i->ready[s[k]])
        k++;
    if (k >= n)
        return 1;               /* asked for before */
    open_ahead(i->font);
    if (!font_open(i->font) || !ft_ahead || !read_ahead)
        return 1;
    u32 had[8] = { 0 };
    u16 codes[AHEAD_CODES];
    for (; k < n && m < AHEAD_CODES; k++) {
        u8 c = s[k];
        if (i->ready[c] || had[c >> 5] >> (c & 31) & 1)
            continue;
        had[c >> 5] |= 1u << (c & 31);
        codes[m++] = (u16)code_of(i, c, &fl);
    }
    if (m)
        ft_ahead(i->font->ft, fl, codes, m, read_ahead);
    /* once is enough: a text may have characters that are never drawn, as
     * DrawText's '&' and line ends */
    for (int c = 0; c < 256; c++)
        if (had[c >> 5] >> (c & 31) & 1 && !i->ready[c])
            i->ready[c] = 2;
    return 1;
}

void tt_prep(const struct face *cf, const u8 *s, int n)
{
    struct ttinst *i = cf->tt;
    i->stamp = ++tt_clock;
    int k = made(i->ready, s, n);
    if (k == n)
        return;
    if (cf->large) {
        if (font_open(i->font))
            ft_hold(i->font->ft, 1);
        for (; k < n; k++)
            tt_shape(cf, s[k]);
        if (i->font->ft)
            ft_hold(i->font->ft, 0);
        budget(i);
        return;
    }
    struct gtab *gt = (struct gtab *)tt_table(cf);
    if (!font_open(i->font)) {
        for (; k < n; k++) {
            u8 c = s[k];
            i->ready[c] = 1;
            i->left[c] = NO_LEFT;
            gt->w[c] = gt->adv[c] = (u8)imin(255, i->f.avgw);
        }
        return;
    }
    ft_hold(i->font->ft, 1);
    for (; k < n; k++)
        if (i->ready[s[k]] != 1 && !make(i, s[k]))
            break;
    ft_hold(i->font->ft, 0);
    if (k < n) {                /* what is made has to be made again */
        inst_flush(i);
        i->f.large = 1;
        tt_prep(cf, s, n);
        return;
    }
    budget(i);
}

/* --------------------------------------------------------- metrics */

FRAME_CODE void tt_metrics(const struct face *f, TEXTMETRICA *tm)
{
    tm->tmItalic = (BYTE)f->italic;
    tm->tmPitchAndFamily = (BYTE)f->pitchfam;
    tm->tmFirstChar = (char)0x1E;
    tm->tmLastChar = (char)0xFF;
    tm->tmDefaultChar = (char)0x1F;
    tm->tmBreakChar = (char)0x20;
}

static const char *style_of(const struct ttfont *t) { return t->style[0] ? t->style : "Regular"; }
static const char *full_of(const struct ttfont *t) { return t->full[0] ? t->full : t->family; }

static void ntm_fill(const struct ttfont *t, const struct face *f, NEWTEXTMETRICEXA *ntm)
{
    memset(ntm, 0, sizeof *ntm);
    face_metrics(f, NULL, (TEXTMETRICA *)&ntm->ntmTm);
    tt_metrics(f, (TEXTMETRICA *)&ntm->ntmTm);
    ntm->ntmTm.ntmFlags = (t->italic ? NTM_ITALIC : 0) | (t->weight >= FW_BOLD ? NTM_BOLD : 0) |
                          (!t->italic && t->weight < FW_BOLD ? NTM_REGULAR : 0);
    ntm->ntmTm.ntmSizeEM = (UINT)t->upem;
    ntm->ntmTm.ntmCellHeight = (UINT)(be16(t->os2 + 74) + be16(t->os2 + 76));
    ntm->ntmTm.ntmAvgWidth = (UINT)bes16(t->os2 + 2);
    ntm->ntmFontSig.fsCsb[0] = be32(t->os2 + 78);
    ntm->ntmFontSig.fsCsb[1] = be32(t->os2 + 82);
    for (int k = 0; k < 4; k++)
        ntm->ntmFontSig.fsUsb[k] = be32(t->os2 + 42 + k * 4);
}

/* EnumFontFamilies(Ex) and EnumFonts: TrueType faces after the raster
 * ones. With a name (ours or one that stands for ours), the styles of the
 * family under that name; without, each family once (Ex: once for each
 * character set it covers, of those we have code pages for). */
int tt_enum(LPCSTR face, int charset, int ex, FONTENUMPROCA fn, LPARAM lp, int *r)
{
    const char *fam = face && *face ? family_of(face) : NULL;
    if (face && *face && !fam)
        return 0;
    static const struct { int cs, bit; const char *script; } sets[] = {
        { ANSI_CHARSET, 0, "Western" }, { EASTEUROPE_CHARSET, 1, "Central European" }, { RUSSIAN_CHARSET, 2, "Cyrillic" },
    };
    for (int i = 0; i < ntt && *r; i++) {
        struct ttfont *t = tts[i];
        if (t->removed || (fam && stricmp_(t->family, fam)))
            continue;
        if (!fam) {
            int seen = 0;
            for (int k = 0; k < i && !seen; k++)
                seen = !tts[k]->removed && !stricmp_(tts[k]->family, t->family);
            if (seen)
                continue;
        }
        u32 csb = be32(t->os2 + 78);
        if (!csb)
            csb = 1;
        for (unsigned s = 0; s < 3 && *r; s++) {
            if (!(csb & (1u << sets[s].bit)))
                continue;
            if (charset != DEFAULT_CHARSET ? charset != sets[s].cs : ex ? 0 : s > 0)
                continue;
            struct face f;
            memset(&f, 0, sizeof f);
            int like = fam ? like_of(face, t) : SE_NONE;
            inst_metrics(&f, t, ppem_for(t, 16, like, t->weight >= FW_SEMIBOLD), 0, like, 0);
            f.charset = sets[s].cs;
            ENUMLOGFONTEXA elf;
            NEWTEXTMETRICEXA ntm;
            memset(&elf, 0, sizeof elf);
            ntm_fill(t, &f, &ntm);
            font_enum_lf((ENUMLOGFONTA *)&elf, &f, OUT_STROKE_PRECIS, fam ? face : t->family, full_of(t), style_of(t));
            if (ex)
                strncpy_((char *)elf.elfScript, sets[s].script, LF_FACESIZE);
            *r = fn(&elf.elfLogFont, (TEXTMETRICA *)&ntm, TRUETYPE_FONTTYPE, lp);
        }
    }
    return 1;
}

/* ------------------------------------------------- the glyph outline */

static FIXED fx(long v)        /* 26.6 -> 16.16 */
{
    FIXED f;
    long x = v * 1024;
    f.value = (short)(x >> 16);
    f.fract = (WORD)(x & 0xFFFF);
    return f;
}

/* As on Windows 98 SE (docs/cleanroom/glyph-outlines.md) a point at the
 * same place as the one before it is left out, the first of a contour when
 * it is where the last one is; the one that stays is then on the curve. */
static void outline_tidy(struct w98tt_outline *o)
{
    int at = 0, first = 0;
    for (int c = 0; c < o->n_contours; c++) {
        const int last = o->ends[c], from = at;
        int wrapped = 0;                /* points before the first that stays are where the last is */
        long px = o->xy[last * 2], py = o->xy[last * 2 + 1];
        for (int k = first; k <= last; k++) {
            const long x = o->xy[k * 2], y = o->xy[k * 2 + 1];
            if (x == px && y == py) {
                if (at > from)
                    o->tags[at - 1] |= 1;
                else
                    wrapped = 1;
                continue;
            }
            o->xy[at * 2] = px = x;
            o->xy[at * 2 + 1] = py = y;
            o->tags[at++] = o->tags[k];
        }
        if (wrapped && at > from)
            o->tags[at - 1] |= 1;
        o->ends[c] = (short)(at - 1);
        first = last + 1;
    }
    o->n_points = at;
}

/* The outline as TTPOLYGONHEADERs (GGO_NATIVE: lines and quadratic
 * B-splines; GGO_BEZIER: lines and cubic Béziers); the size it takes. A
 * contour starts at its first point, or, when that is off the curve, at
 * the last one or half way to it. The line back to the start is not told,
 * a curve that ends there is. */
static DWORD outline_out(const struct w98tt_outline *o, int bezier, u8 *buf, DWORD n)
{
    DWORD at = 0;
    #define PUT(p, sz) do { if (buf && at + (sz) <= n) memcpy(buf + at, (p), (sz)); at += (sz); } while (0)
    int first = 0;
    for (int c = 0; c < o->n_contours; c++) {
        const long *xy = o->xy + first * 2;
        const char *tag = o->tags + first;
        const int cnt = o->ends[c] + 1 - first;
        first += cnt;
        if (cnt < 2)
            continue;
        int k = tag[0] & 1;                 /* the point to tell next */
        long sx = xy[0], sy = xy[1];
        if (!k) {
            sx = xy[cnt * 2 - 2];
            sy = xy[cnt * 2 - 1];
            if (!(tag[cnt - 1] & 1))
                sx = (xy[0] + sx) / 2, sy = (xy[1] + sy) / 2;
        }
        const DWORD hdr = at;
        TTPOLYGONHEADER ph = { 0, TT_POLYGON_TYPE, { fx(sx), fx(sy) } };
        PUT(&ph, sizeof ph);
        long px = sx, py = sy;              /* the last point on the curve */
        while (k < cnt) {
            const DWORD rec = at;
            const int line = tag[k] & 1;
            TTPOLYCURVE pc = { (WORD)(line ? TT_PRIM_LINE : bezier ? TT_PRIM_CSPLINE : TT_PRIM_QSPLINE), 0, { { { 0 }, { 0 } } } };
            int m = 0;
            PUT(&pc, sizeof pc - sizeof(POINTFX));
            for (; line && k < cnt && (tag[k] & 1); k++, m++) {
                POINTFX p = { fx(px = xy[k * 2]), fx(py = xy[k * 2 + 1]) };
                PUT(&p, sizeof p);
            }
            for (int end = line; !end; ) {  /* a spline up to the next point on the curve */
                const long cx = xy[k * 2], cy = xy[k * 2 + 1];
                k++;
                long ex = k < cnt ? xy[k * 2] : sx, ey = k < cnt ? xy[k * 2 + 1] : sy;
                end = k == cnt || (tag[k] & 1);
                if (!end)
                    ex = (cx + ex) / 2, ey = (cy + ey) / 2;     /* the implied point between two off it */
                if (bezier) {
                    POINTFX p[3] = { { fx(px + (cx - px) * 2 / 3), fx(py + (cy - py) * 2 / 3) },
                                     { fx(ex + (cx - ex) * 2 / 3), fx(ey + (cy - ey) * 2 / 3) },
                                     { fx(ex), fx(ey) } };
                    PUT(p, sizeof p);
                    m += 3;
                } else {
                    POINTFX p[2] = { { fx(cx), fx(cy) }, { fx(ex), fx(ey) } };
                    PUT(p, (1 + end) * sizeof *p);
                    m += 1 + end;
                }
                px = ex, py = ey;
                k += end && k < cnt;
            }
            if (buf && rec + 4 <= n)
                ((TTPOLYCURVE *)(buf + rec))->cpfx = (WORD)m;
        }
        if (buf && hdr + 4 <= n)
            ((TTPOLYGONHEADER *)(buf + hdr))->cb = at - hdr;
    }
    #undef PUT
    return at;
}

/* adv pixels by m (16.16), as a point of the outline and then rounded */
static short turned_adv(int adv, int m) { return (short)(((((s64)adv * 64 * m + 0x8000) >> 16) + 32) >> 6); }

/* what GetGlyphOutline says of glyph g; t: it is at an angle */
static DWORD glyph_answer(struct ttinst *i, const struct w98tt_glyph *g, const struct w98tt_turn *t, int fl, unsigned code,
                          UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf)
{
    const int blank = !g->w && !g->h;       /* a space: no box, no size */
    gm->gmBlackBoxX = (UINT)(blank ? 0 : imax(g->w, 1));
    gm->gmBlackBoxY = (UINT)(blank ? 0 : imax(g->h, 1));
    gm->gmptGlyphOrigin.x = blank ? 0 : g->left;
    gm->gmptGlyphOrigin.y = g->h ? g->top : 0;
    gm->gmCellIncX = (short)g->adv;
    gm->gmCellIncY = 0;
    if (t) {                    /* it was measured at t->size */
        gm->gmCellIncX = turned_adv(g->adv, t->xx);
        gm->gmCellIncY = turned_adv(g->adv, t->yx);
    }
    switch (fmt) {
    case GGO_METRICS:
        return 0;
    case GGO_BITMAP: case GGO_GRAY2_BITMAP: case GGO_GRAY4_BITMAP: case GGO_GRAY8_BITMAP: {
        int gray = fmt != GGO_BITMAP;
        int level = fmt == GGO_GRAY2_BITMAP ? 4 : fmt == GGO_GRAY4_BITMAP ? 16 : 64;
        DWORD pitch = gray ? (gm->gmBlackBoxX + 3) & ~3u : ((gm->gmBlackBoxX + 31) / 32) * 4;
        DWORD size = pitch * gm->gmBlackBoxY;
        if (!g->w || !g->h)
            return blank || gray ? 0 : size;
        if (!n || !buf)
            return size;
        if (n < size)
            return size;                    /* as on Windows 98 SE, nothing is written */
        u8 *o = buf;
        memset(o, 0, size);
        if (!g->bits)
            return whole_bitmap(i->font->ft, g, o, (int)pitch, gray ? level : 0) ? size : GDI_ERROR;
        for (int y = 0; y < g->h; y++) {
            const u8 *src = glyph_row(g, y);
            if (gray) {
                for (int x = 0; x < g->w; x++)
                    o[y * pitch + x] = (src[x >> 3] & (0x80 >> (x & 7))) ? (u8)level : 0;
            } else
                memcpy(o + y * pitch, src, (unsigned)(g->w + 7) / 8);
        }
        return size;
    }
    case GGO_NATIVE: case GGO_BEZIER: {
        struct w98tt_outline ol;
        if (!(t ? ft_turned(i->font->ft, t, fl & ~W98TT_ITALIC, code, NULL, &ol) : ft_outline(i->font->ft, size_of(i), fl, code, &ol)))
            return GDI_ERROR;
        outline_tidy(&ol);
        DWORD size = outline_out(&ol, fmt == GGO_BEZIER, NULL, 0);
        if (!n || !buf)
            return size;
        if (n < size) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return GDI_ERROR;
        }
        outline_out(&ol, fmt == GGO_BEZIER, buf, n);
        return size;
    }
    }
    return GDI_ERROR;
}

static s64 labs64(s64 v) { return v < 0 ? -v : v; }
static s64 lmax(s64 a, s64 b) { return a > b ? a : b; }

/* v / size in 16.16; |v| <= size */
static int part(s64 v, s64 size) { return (int)((labs64(v) * 0x20000 + size) / (2 * size)) * (v < 0 ? -1 : 1); }

/* an em's width or height below a pixel; as on SE one that goes mostly
 * left or down does not count */
static int tiny(s64 x, s64 y)
{
    const s64 most = labs64(x) >= labs64(y) ? x : y;
    return most >= 0 && most < 0x10000;
}

/* The same for a program's matrix, which a character goes through before
 * it leans and turns. The size keeps its fraction. An em that is tiny or
 * without an area is replaced by an upright one of a single pixel.
 * 0: it is too large */
static int turn_by(const struct ttinst *i, const MAT2 *m, struct w98tt_turn *t)
{
    int a[4];                           /* eM11, eM12, eM21, eM22 in 16.16 */
    memcpy(a, m, sizeof a);
    em_of(i, t);
    const s64 xx = (s64)t->xx * a[0] + (s64)t->xy * a[1], yx = (s64)t->yx * a[0] + (s64)t->yy * a[1];
    const s64 xy = (s64)t->xx * a[2] + (s64)t->xy * a[3], yy = (s64)t->yx * a[2] + (s64)t->yy * a[3];
    const s64 w = lmax(0x10000, lmax(labs64(xx), labs64(yx))), h = lmax(0x10000, lmax(labs64(xy), labs64(yy)));
    const int flat = (s64)a[0] * a[3] == (s64)a[1] * a[2];
    if (!flat && lmax(w, h) >= (s64)PIXELS_MAX << 16)
        return 0;
    *t = (struct w98tt_turn){ .xx = 0x10000, .yy = 0x10000, .wide = 0x10000, .high = 0x10000 };
    if (flat || tiny(xx, yx) || tiny(xy, yy))
        return 1;
    *t = (struct w98tt_turn){ .xx = part(xx, w), .xy = part(xy, h), .yx = part(yx, w), .yy = part(yy, h), .wide = (int)w, .high = (int)h };
    return 1;
}

static int is_unit(const MAT2 *m)
{
    static const int unit[4] = { 0x10000, 0, 0, 0x10000 };
    return !memcmp(m, unit, sizeof unit);
}

/* GetGlyphOutline for a TrueType face. GGO_BITMAP is the glyph as it is
 * drawn; GGO_GRAY2/4/8_BITMAP give the same glyph with full levels (we do
 * not anti-alias: our choice); GGO_NATIVE and GGO_BEZIER the hinted
 * outline (unhinted with GGO_UNHINTED). A font at an angle gives the
 * glyph at that angle, and the matrix mat applies before that. */
DWORD tt_glyph_outline(const struct face *f, UINT ch, UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf, const MAT2 *mat)
{
    struct ttinst *i = f->tt;
    if (!font_open(i->font))
        return GDI_ERROR;
    int fl;
    unsigned code = code_of(i, (u8)ch, &fl);
    if (fmt & GGO_GLYPH_INDEX)
        code = ch, fl |= W98TT_INDEX;
    if (fmt & GGO_UNHINTED)
        fl |= W98TT_UNHINTED;
    fl &= ~W98TT_BOLD;                              /* as on Windows 98 SE */
    fmt &= ~(UINT)(GGO_GLYPH_INDEX | GGO_UNHINTED);
    struct w98tt_glyph g;
    struct tglyph *turn = NULL;
    struct w98tt_turn m;
    const int own = mat && !is_unit(mat), at_angle = own || turned(f);
    if (own && !turn_by(i, mat, &m))
        return GDI_ERROR;
    if (!own && at_angle)
        turn_of(i, &m);
    if (own || f->large ? !ft_shape(i->font->ft, size_of(i), at_angle ? &m : NULL, at_angle ? fl & ~W98TT_ITALIC : fl, code, &g)
                        : !ft_glyph(i->font->ft, size_of(i), fl, code, &g))
        return GDI_ERROR;
    if (turned(f) && !own && !f->large) {
        if (!(turn = turned_glyph(i, fl, code, 0, &g.adv)))
            return GDI_ERROR;
        g.left = turn->left;
        g.top = turn->top;
        g.w = turn->w;
        g.h = turn->h;
        g.pitch = (g.w + 7) / 8;
        g.bits = turn->bits;
    }
    DWORD r = glyph_answer(i, &g, at_angle ? &m : NULL, fl, code, fmt, gm, n, buf);
    mem_free(turn);
    return r;
}

/* how far the ink of ch, made before, reaches from its origin */
int tt_reach(const struct face *f, u8 ch)
{
    const struct ttinst *i = f->tt;
    if (f->large) {
        const struct shape *s = tt_shape(f, ch);
        return s->left + s->w;
    }
    return i->ready[ch] == 1 && i->left[ch] != NO_LEFT ? i->left[ch] + i->ink[ch] : i->gt->w[ch];
}

int tt_left(const struct face *f, u8 ch)
{
    const signed char l = f->tt->left[ch];
    return l == NO_LEFT ? 0 : l;
}

int tt_cols(const struct face *f, u8 ch, int *lead)
{
    const struct ttinst *i = f->tt;
    const struct gtab *gt = i->gt;
    *lead = 0;
    if (f->large) {
        const struct shape *s = tt_shape(f, ch);
        *lead = imax(0, -s->left);
        return *lead + imax(s->adv, s->left + s->w);
    }
    if (gt->w[ch] != W_ASK || i->left[ch] == NO_LEFT || i->left[ch] >= 0)
        return gt->w[ch];
    *lead = -i->left[ch];
    return *lead + imax(gt->adv[ch], i->left[ch] + i->ink[ch]);
}

int tt_abc(const struct face *f, UINT ch, ABC *abc)
{
    struct ttinst *i = f->tt;
    struct w98tt_glyph g;
    int fl, fat = i->flags & W98TT_BOLD;    /* the pixel of made up bold does not count */
    if (!f->large && i->ready[(u8)ch] == 1 && i->left[(u8)ch] != NO_LEFT) {
        abc->abcA = i->left[(u8)ch];
        abc->abcB = i->ink[(u8)ch] ? (UINT)(i->ink[(u8)ch] - fat) : 0;
        abc->abcC = i->gt->adv[(u8)ch] - fat - abc->abcA - (int)abc->abcB;
        return 1;
    }
    unsigned code = code_of(i, (u8)ch, &fl);
    if (!font_open(i->font) || !(f->large ? shape_of(i, (u8)ch, 1, &g) : ft_glyph(i->font->ft, size_of(i), fl, code, &g)))
        return 0;
    abc->abcA = g.w ? g.left : 0;
    abc->abcB = (UINT)(g.w ? g.w - fat : 0);
    abc->abcC = g.adv - fat - abc->abcA - (int)abc->abcB;
    return 1;
}

/* --------------------------------------------------------- the API */

static struct ttinst *cur_tt(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return NULL;
    struct gobj *o = obj_get(d->font, O_FONT);
    if (!o)
        o = obj_get(stock(SYSTEM_FONT), O_FONT);
    return o ? o->u.font.face->tt : NULL;
}

static int scale(const struct ttinst *i, int v) { return mul_div(v, i->ppem, i->font->upem); }
static int scale_x(const struct ttinst *i, int v) { return mul_div(v, i->xppem ? i->xppem : i->ppem, i->font->upem); }

EXPORT UINT WINAPI GetOutlineTextMetricsA(HDC h, UINT n, LPOUTLINETEXTMETRICA m)
{
    struct ttinst *i = cur_tt(h);
    if (!i)
        return 0;
    const struct ttfont *t = i->font;
    const char *style = style_of(t), *full = full_of(t);
    UINT lf = strlen(t->family) + 1, lfa = strlen(full) + 1, ls = strlen(style) + 1;
    UINT size = sizeof *m + lf + lfa + ls + lfa;
    if (!m)
        return size;
    if (n < sizeof *m)
        return 0;
    OUTLINETEXTMETRICA o;
    memset(&o, 0, sizeof o);
    o.otmSize = size;
    face_metrics(&i->f, NULL, &o.otmTextMetrics);
    memcpy(&o.otmPanoseNumber, t->os2 + 32, 10);
    o.otmfsSelection = be16(t->os2 + 62);
    o.otmfsType = be16(t->os2 + 8);
    int ang = (int)(s16)be16(t->post + 4);      /* the integer part of the italic angle */
    o.otmsCharSlopeRise = 1;
    o.otmsCharSlopeRun = 0;
    if (ang || i->flags & W98TT_ITALIC) {
        o.otmsCharSlopeRise = 5;
        o.otmsCharSlopeRun = 1;
    }
    o.otmItalicAngle = ang * 10;
    o.otmEMSquare = (UINT)t->upem;
    o.otmAscent = scale(i, bes16(t->os2 + 68));
    o.otmDescent = scale(i, bes16(t->os2 + 70));
    o.otmLineGap = (UINT)imax(0, scale(i, bes16(t->os2 + 72)));
    o.otmsCapEmHeight = (UINT)scale(i, bes16(t->os2 + 88));
    o.otmsXHeight = (UINT)scale(i, bes16(t->os2 + 86));
    o.otmrcFontBox.left = scale_x(i, bes16(t->head + 36));
    o.otmrcFontBox.bottom = scale(i, bes16(t->head + 38));
    o.otmrcFontBox.right = scale_x(i, bes16(t->head + 40));
    o.otmrcFontBox.top = scale(i, bes16(t->head + 42));
    o.otmMacAscent = scale(i, bes16(t->hhea + 4));
    o.otmMacDescent = scale(i, bes16(t->hhea + 6));
    o.otmMacLineGap = (UINT)imax(0, scale(i, bes16(t->hhea + 8)));
    o.otmusMinimumPPEM = be16(t->head + 46);
    o.otmptSubscriptSize.x = scale_x(i, bes16(t->os2 + 10));
    o.otmptSubscriptSize.y = scale(i, bes16(t->os2 + 12));
    o.otmptSubscriptOffset.x = scale_x(i, bes16(t->os2 + 14));
    o.otmptSubscriptOffset.y = scale(i, bes16(t->os2 + 16));
    o.otmptSuperscriptSize.x = scale_x(i, bes16(t->os2 + 18));
    o.otmptSuperscriptSize.y = scale(i, bes16(t->os2 + 20));
    o.otmptSuperscriptOffset.x = scale_x(i, bes16(t->os2 + 22));
    o.otmptSuperscriptOffset.y = scale(i, bes16(t->os2 + 24));
    o.otmsStrikeoutSize = (UINT)scale(i, bes16(t->os2 + 26));
    o.otmsStrikeoutPosition = scale(i, bes16(t->os2 + 28));
    o.otmsUnderscoreSize = scale(i, bes16(t->post + 10));
    o.otmsUnderscorePosition = scale(i, bes16(t->post + 8));
    UINT at = sizeof o;
    o.otmpFamilyName = (PSTR)(UINT_PTR)at;
    o.otmpFaceName = (PSTR)(UINT_PTR)(at + lf);
    o.otmpStyleName = (PSTR)(UINT_PTR)(at + lf + lfa);
    o.otmpFullName = (PSTR)(UINT_PTR)(at + lf + lfa + ls);
    memcpy(m, &o, n < sizeof o ? n : sizeof o);
    char *p = (char *)m;
    if (n >= size) {
        memcpy(p + at, t->family, lf);
        memcpy(p + at + lf, full, lfa);
        memcpy(p + at + lf + lfa, style, ls);
        memcpy(p + at + lf + lfa + ls, full, lfa);
    }
    return n >= size ? size : sizeof o;
}

/* GetFontData: a table of the font file (t 0: the whole file) */
EXPORT DWORD WINAPI GetFontData(HDC h, DWORD tag, DWORD off, void *buf, DWORD n)
{
    struct ttinst *i = cur_tt(h);
    if (!i)
        return GDI_ERROR;
    HANDLE f = file_open(i->font->path);
    if (f == INVALID_HANDLE_VALUE)
        return GDI_ERROR;
    u32 start = 0, len = GetFileSize(f, NULL);
    DWORD r = GDI_ERROR;
    if (tag) {
        u8 hdr[12], e[16];
        u32 base = face_at(f, i->font->index);
        len = 0;
        if (rd(f, base, hdr, 12)) {
            u32 want = (tag & 0xFF) << 24 | (tag & 0xFF00) << 8 | (tag >> 8 & 0xFF00) | tag >> 24;
            for (u32 k = 0; k < be16(hdr + 4) && rd(f, base + 12 + k * 16, e, 16); k++)
                if (be32(e) == want) {
                    start = be32(e + 8);
                    len = be32(e + 12);
                    break;
                }
        }
        if (!len)
            goto out;
    }
    if (off > len)
        goto out;
    r = len - off;
    if (buf && n) {
        if (n < r)
            r = n;
        if (!rd(f, start + off, buf, r))
            r = GDI_ERROR;
    }
out:
    CloseHandle(f);
    return r;
}

/* the pairs of the selected font's 'kern' table (format 0, horizontal
 * subtables) between the characters of its character set, scaled to the
 * font's size in logical units. Raster fonts, and TrueType fonts without
 * the table, have none. k NULL: how many there are; else at most n are
 * copied and the answer is how many were. */
EXPORT DWORD WINAPI GetKerningPairsA(HDC h, DWORD n, LPKERNINGPAIR k)
{
    struct dc *d = dc_get(h);
    struct ttinst *i = d ? cur_tt(h) : NULL;
    if (!d)
        return 0;
    if (!i || !font_open(i->font) || !ft_index)
        return 0;
    DWORD len = GetFontData(h, 0x6E72656B, 0, NULL, 0);     /* 'kern' */
    if (len == GDI_ERROR || len < 4 || len > (4u << 20))
        return 0;
    u8 *t = mem_alloc_raw(len);
    if (!t)
        return 0;
    DWORD found = 0;
    if (GetFontData(h, 0x6E72656B, 0, t, len) != len)
        goto out;
    /* the glyph of each byte of the character set */
    u16 gi[256];
    for (int c = 0; c < 256; c++) {
        int fl;
        unsigned code = code_of(i, (u8)c, &fl);
        unsigned g = code ? ft_index(i->font->ft, fl, code) : 0;
        gi[c] = (u16)(g < 0x10000 ? g : 0);
    }
    u32 at = 4, ntab = be16(t + 2);
    if (be16(t))                    /* version 0 only (Apple's 1.0 is not Windows') */
        goto out;
    for (u32 s = 0; s < ntab && at + 6 <= len; s++) {
        u32 slen = be16(t + at + 2), cov = be16(t + at + 4);
        if (slen < 6 || at + slen > len)
            slen = len - at;       /* one big subtable: its length does not fit 16 bits */
        /* format 0, horizontal, kerning values (not minimums), not cross-stream */
        if ((cov >> 8) == 0 && (cov & 0xF) == 1 && slen >= 14) {
            u32 np = be16(t + at + 6);
            const u8 *p = t + at + 14;
            for (u32 e = 0; e < np && (u32)(p + 6 - t) <= at + slen; e++, p += 6) {
                u16 l = be16(p), r = be16(p + 2);
                int v = bes16(p + 4);
                if (!l || !r || !v)
                    continue;
                for (int a = 0; a < 256; a++) {
                    if (gi[a] != l)
                        continue;
                    for (int b = 0; b < 256; b++) {
                        if (gi[b] != r)
                            continue;
                        if (k) {
                            if (found >= n)
                                goto out;
                            k[found].wFirst = (WORD)a;
                            k[found].wSecond = (WORD)b;
                            k[found].iKernAmount = dwx(d, scale_x(i, v));
                        }
                        found++;
                    }
                }
            }
        }
        at += slen;
    }
out:
    mem_free(t);
    return found;
}
#undef GetKerningPairs                  /* Windows 9x has the name without the A, too */
EXPORT DWORD WINAPI GetKerningPairs(HDC h, DWORD n, LPKERNINGPAIR k) { return GetKerningPairsA(h, n, k); }

int tt_available(void) { return ntt && dll_found == 1; }
