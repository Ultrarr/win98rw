/* GDI32.DLL for win98rw: raster fonts.
 *
 * Fonts come from .FON files (resource-only NE modules holding fonts in
 * the Windows 3.0 format, versions 2.0 and 3.0), the way Windows 98 has
 * its screen fonts. At start GDI loads the files named in SYSTEM.INI
 * [boot] (fonts.fon, fixedfon.fon, oemfonts.fon), or else our own fonts
 * for the system's code pages, SYS<ANSI code page>.FON and OEM<OEM code
 * page>.FON (made by tools/mkfon.py from the Terminus Font). A bare name is
 * looked for next to GDI32.DLL, in the Windows directory, its FONTS
 * folder and the system directory. AddFontResource adds more files, .FOT
 * files (fot.c) among them.
 * Without any font file the BIOS character sets (8x16 and 8x8) stand in.
 *
 * CreateFont picks the closest font: the OEM character set or not, the
 * face name (or what it stands for: "System", "Terminal", "Fixedsys",
 * "Courier" and so on), the height, the weight and the pitch. Bold is
 * made up from a normal font when there is no bold one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define MAX_FACES 48
static struct face faces[MAX_FACES];
static int nfaces;
static int fonts_ready;

/* ------------------------------------------------------- font files */

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

/* one font resource of len bytes; 1 if it is a raster font we can use */
static int add_fnt(const u8 *f, u32 len, u32 file)
{
    if (nfaces >= MAX_FACES || len < 118)
        return 0;
    u16 ver = rd16(f);
    if ((ver != 0x200 && ver != 0x300) || (rd16(f + 66) & 1) || (ver == 0x300 && len < 148))
        return 0;
    struct face *a = &faces[nfaces];
    memset(a, 0, sizeof *a);
    a->fnt = f;
    a->len = len;
    a->ver = ver;
    a->file = file;
    a->ascent = rd16(f + 74);
    a->ilead = rd16(f + 76);
    a->elead = rd16(f + 78);
    a->italic = f[80];
    a->weight = rd16(f + 83);
    a->charset = f[85];
    a->pixw = rd16(f + 86);
    a->h = rd16(f + 88);
    a->pitchfam = f[90];
    a->avgw = rd16(f + 91);
    a->maxw = rd16(f + 93);
    a->first = f[95];
    a->last = f[96];
    a->defch = f[97] + a->first;
    a->brk = f[98] + a->first;
    a->points = rd16(f + 68);
    if (a->last < a->first || !a->h || a->h > 64)
        return 0;
    a->table = ver == 0x300 ? 148 : 118;
    a->esize = ver == 0x300 ? 6 : 4;
    if (a->table + (u32)(a->last - a->first + 2) * a->esize > len)
        return 0;
    u32 fo = rd32(f + 105);
    if (fo && fo < len) {
        unsigned i = 0;
        for (; i < LF_FACESIZE - 1 && fo + i < len && f[fo + i]; i++)
            a->name[i] = (char)f[fo + i];
        a->name[i] = 0;
    }
    if (!a->weight)
        a->weight = FW_NORMAL;
    if (!a->maxw)
        a->maxw = a->pixw ? a->pixw : 8;
    if (!a->avgw)
        a->avgw = a->maxw;
    nfaces++;
    return 1;
}

/* a .FON file (or a single .FNT) in memory: the number of fonts added */
static int add_file(const u8 *d, u32 len, u32 file)
{
    if (len >= 2 && (rd16(d) == 0x200 || rd16(d) == 0x300))
        return add_fnt(d, len, file);
    if (len < 0x40 || d[0] != 'M' || d[1] != 'Z')
        return 0;
    u32 ne = rd32(d + 0x3C);
    if (ne + 0x40 > len || d[ne] != 'N' || d[ne + 1] != 'E')
        return 0;
    u32 rt = ne + rd16(d + ne + 0x24), n = 0;
    if (rt + 2 > len)
        return 0;
    u32 shift = rd16(d + rt);
    if (shift > 16)
        return 0;
    for (u32 p = rt + 2; p + 8 <= len;) {
        u16 type = rd16(d + p), count = rd16(d + p + 2);
        if (!type)
            break;
        p += 8;
        for (u32 i = 0; i < count && p + 12 <= len; i++, p += 12) {
            u32 off = (u32)rd16(d + p) << shift, sz = (u32)rd16(d + p + 2) << shift;
            if (type == 0x8008 && off < len && sz <= len - off)
                n += (u32)add_fnt(d + off, sz, file);
        }
    }
    return (int)n;
}

static u32 file_ids;
static struct {
    char path[MAX_PATH];
    char *ttf;                  /* a .FOT file: the font's file, if the .FOT brought it */
    u32 id;                     /* 0: TrueType (ttf.c) */
} files[32];
static int nfiles;

/* a free entry of files (RemoveFontResource empties them) */
static int file_slot(void)
{
    for (int i = 0; i < nfiles; i++)
        if (!files[i].path[0])
            return i;
    return nfiles < 32 ? nfiles++ : -1;
}

static int is_tt(const char *path)
{
    unsigned l = strlen(path);
    return l > 4 && (!stricmp_(path + l - 4, ".TTF") || !stricmp_(path + l - 4, ".TTC"));
}

static int is_fot(const char *path)
{
    unsigned l = strlen(path);
    return l > 4 && !stricmp_(path + l - 4, ".FOT");
}

/* a .FOT file for the font in ttf. A font that is there already (the FONTS
 * folder's) is not added again and stays when the .FOT file is removed. */
static int load_fot(const char *path, const char *ttf)
{
    int old = 0;
    for (int i = 0; i < nfiles; i++)
        old |= !stricmp_(files[i].path, ttf) || (files[i].ttf && !stricmp_(files[i].ttf, ttf));
    if (!old)
        old = tt_has(ttf);
    if (!old && !tt_add(ttf))
        return 0;
    int k = file_slot();
    if (k >= 0) {
        strncpy_(files[k].path, path, MAX_PATH);
        files[k].id = 0;
        files[k].ttf = old ? NULL : mem_alloc(strlen(ttf) + 1);
        if (files[k].ttf)
            strncpy_(files[k].ttf, ttf, MAX_PATH);
    }
    return 1;
}

static int load_path(const char *path)
{
    for (int i = 0; i < nfiles; i++)
        if (!stricmp_(files[i].path, path))
            return is_fot(path);
    if (is_tt(path)) {
        int n = tt_add(path), k = n ? file_slot() : -1;
        if (k >= 0) {
            strncpy_(files[k].path, path, MAX_PATH);
            files[k].id = 0;
            files[k].ttf = NULL;
        }
        return n;
    }
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    DWORD size = GetFileSize(h, NULL), got = 0;
    u8 *d = size && size < 1u << 20 ? mem_alloc(size) : NULL;
    int n = 0;
    if (d && ReadFile(h, d, size, &got, NULL) && got == size)
        n = add_file(d, size, ++file_ids);
    CloseHandle(h);
    if (d && !n && got == size) {
        char ttf[MAX_PATH];
        int fot = fot_font(path, d, size, ttf);
        mem_free(d);
        return fot ? load_fot(path, ttf) : 0;
    }
    if (n) {
        int k = file_slot();
        if (k >= 0) {
            strncpy_(files[k].path, path, MAX_PATH);
            files[k].id = file_ids;
            files[k].ttf = NULL;
        }
        dbgout("gdi: %d fonts from %s\n", n, path);
    } else if (d)
        mem_free(d);
    return n;
}

static int join(char *out, const char *dir, const char *sub, const char *name)
{
    unsigned l = strlen(dir);
    if (!l || l + strlen(sub) + strlen(name) + 3 >= MAX_PATH)
        return 0;
    memcpy(out, dir, l);
    if (out[l - 1] != '\\')
        out[l++] = '\\';
    unsigned s = strlen(sub);
    if (s) {
        memcpy(out + l, sub, s);
        l += s;
        out[l++] = '\\';
    }
    strncpy_(out + l, name, MAX_PATH - l);
    return 1;
}

/* a name with a path as it is, else in the usual folders */
static int load_named(const char *name)
{
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            return load_path(name);
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetModuleFileNameA(GetModuleHandleA("GDI32.DLL"), dir, sizeof dir);
    while (n && dir[n - 1] != '\\' && dir[n - 1] != ':')
        n--;
    dir[n] = 0;
    if (n && join(path, dir, "", name) && load_path(path))
        return 1;
    if (GetWindowsDirectoryA(dir, sizeof dir)) {
        if (join(path, dir, "FONTS", name) && load_path(path))
            return 1;
        if (join(path, dir, "", name) && load_path(path))
            return 1;
    }
    if (GetSystemDirectoryA(dir, sizeof dir) && join(path, dir, "", name) && load_path(path))
        return 1;
    return 0;
}

int font_load_named(const char *name) { return load_named(name); }

/* the BIOS character sets, when there are no font files */
static void add_bios(const u8 *bits, int h, int charset)
{
    struct face *a = &faces[nfaces++];
    memset(a, 0, sizeof *a);
    a->bios = bits;
    a->h = h;
    a->ascent = h == 16 ? 12 : 7;
    a->weight = FW_NORMAL;
    a->charset = charset;
    a->pixw = a->avgw = a->maxw = 8;
    a->first = 0;
    a->last = 255;
    a->defch = '?';
    a->brk = ' ';
    a->pitchfam = FF_MODERN;
    a->points = h * 3 / 4;
    memcpy(a->name, charset == OEM_CHARSET ? "Terminal" : "System", charset == OEM_CHARSET ? 9 : 7);
}

void font_init(void)
{
    if (fonts_ready)
        return;
    fonts_ready = 1;
    disp_init();                /* the BIOS character sets */
    static const char *const keys[] = { "fonts.fon", "fixedfon.fon", "oemfonts.fon" };
    char v[MAX_PATH];
    int any_ansi = 0, any_oem = 0;
    for (int i = 0; i < 3; i++) {
        if (GetPrivateProfileStringA("boot", keys[i], "", v, sizeof v, "SYSTEM.INI") && v[0]) {
            int n = load_named(v);
            if (i < 2) any_ansi |= n; else any_oem |= n;
        }
    }
    if (!any_ansi) {
        snprintf_(v, sizeof v, "SYS%u.FON", GetACP());
        if (!load_named(v) && !load_named("SYS1252.FON"))
            load_named("SYS1251.FON");      /* a disk with the Cyrillic set only */
    }
    if (!any_oem) {
        snprintf_(v, sizeof v, "OEM%u.FON", GetOEMCP());
        if (!load_named(v) && !load_named("OEM437.FON"))
            load_named("OEM866.FON");
    }
    tt_init();
    int ansi = 0, oem = 0;
    for (int i = 0; i < nfaces; i++) {
        if (faces[i].charset == OEM_CHARSET) oem = 1; else ansi = 1;
    }
    if (!ansi) {
        add_bios(font16, 16, ANSI_CHARSET);
        add_bios(font8, 8, ANSI_CHARSET);
    }
    if (!oem) {
        add_bios(font16, 16, OEM_CHARSET);
        add_bios(font8, 8, OEM_CHARSET);
    }
}

/* ---------------------------------------------------------- glyphs */

/* the width of byte c and its bits: columns of 8 pixels, h bytes each */
int glyph(const struct face *f, u8 c, const u8 **bits)
{
    if (f->tt) {
        tt_prep(f, &c, 1);
        const struct gtab *t = tt_table(f);
        *bits = t->bits[c];
        return t->w[c];
    }
    if (c < f->first || c > f->last)
        c = (u8)(f->defch >= f->first && f->defch <= f->last ? f->defch : f->first);
    if (f->bios) {
        *bits = f->bios + c * f->h;
        return 8;
    }
    const u8 *e = f->fnt + f->table + (u32)(c - f->first) * f->esize;
    u32 w = rd16(e), off = f->esize == 6 ? rd32(e + 2) : rd16(e + 2);
    if (off >= f->len || (u32)((w + 7) / 8) * (u32)f->h > f->len - off) {
        *bits = NULL;
        return (int)w;
    }
    *bits = f->fnt + off;
    return (int)w;
}

/* The table of a face's 256 characters, made when text in it is first
 * measured or drawn: a character is then a few table looks, and the
 * rows above and below its ink are never walked. NULL when a width does
 * not fit a byte. */
const struct gtab *face_glyphs(const struct face *cf)
{
    struct face *f = (struct face *)cf;
    static struct gtab none;
    if (f->tt)          /* TrueType: filled by face_prep */
        return tt_table(f);
    if (f->gt)
        return f->gt == &none ? NULL : f->gt;
    struct gtab *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    for (int c = 0; c < 256; c++) {
        const u8 *g;
        int w = glyph(f, (u8)c, &g);
        if (w > 255) {
            mem_free(t);
            f->gt = &none;
            return NULL;
        }
        t->w[c] = t->adv[c] = (u8)w;
        t->bits[c] = g;
        int top = f->h, bot = 0;
        for (int k = 0; g && k < (w + 7) / 8; k++)
            for (int r = 0; r < f->h && r < 255; r++)
                if (g[k * f->h + r]) {
                    if (r < top) top = r;
                    if (r + 1 > bot) bot = r + 1;
                }
        if (top > bot)
            top = bot = 0;
        t->top[c] = (u8)top;
        t->bot[c] = (u8)bot;
    }
    f->gt = t;
    return t;
}

/* the advance of byte c */
int glyph_adv(const struct face *f, u8 c)
{
    if (f->tt) {
        tt_prep(f, &c, 1);
        return tt_table(f)->adv[c];
    }
    const struct gtab *gt = face_glyphs(f);
    const u8 *g;
    return gt ? gt->adv[c] : glyph(f, c, &g);
}

/* ----------------------------------------------------------- matching */

static const char *const aliases[][2] = {
    /* Windows 98's own raster fonts: enumerated under these names */
    { "System", "W98RW System" }, { "Fixedsys", "W98RW Fixed" }, { "Courier", "W98RW Fixed" },
    { "Terminal", "W98RW Terminal" }, { "Small Fonts", "W98RW Small" }, { "MS Sans Serif", "W98RW Sans" },
    { "Helv", "W98RW Sans" },
    /* TrueType there, drawn with a raster font while there is no TrueType */
    { "Courier New", "W98RW Fixed" }, { "Lucida Console", "W98RW Fixed" }, { "MS Shell Dlg", "W98RW Sans" },
    { "MS Shell Dlg 2", "W98RW Sans" }, { "Microsoft Sans Serif", "W98RW Sans" }, { "Arial", "W98RW Sans" },
    { "Tahoma", "W98RW Sans" },
};
#define RASTER_NAMES 7

static int face_score(const struct face *f, const LOGFONTA *lf)
{
    int s = 0;
    const char *want = lf->lfFaceName;
    int named = want[0] && !stricmp_(f->name, want);
    for (unsigned i = 0; !named && want[0] && i < sizeof aliases / sizeof aliases[0]; i++)
        if (!stricmp_(want, aliases[i][0]) && !stricmp_(f->name, aliases[i][1]))
            named = 1;
    if (named)
        s -= 100;
    int oem = f->charset == OEM_CHARSET;
    if (lf->lfCharSet == OEM_CHARSET && !oem)
        s += 1000;
    else if (lf->lfCharSet != OEM_CHARSET && oem && !named)
        s += 300;
    int h = lf->lfHeight;
    int have = h < 0 ? f->h - f->ilead : f->h, want_h = h < 0 ? -h : h ? h : 16;
    s += have > want_h ? (have - want_h) * 8 : (want_h - have) * 4;
    int w = lf->lfWeight ? (int)lf->lfWeight : FW_NORMAL;
    s += iabs(f->weight - w) / 100 * 3;
    int fixed = !(f->pitchfam & 1);
    if ((lf->lfPitchAndFamily & 3) == FIXED_PITCH && !fixed)
        s += 50;
    if ((lf->lfPitchAndFamily & 3) == VARIABLE_PITCH && fixed)
        s += 2;
    return s;
}

/* TrueType wins when the name is one of its fonts or stands for one
 * (ttf.c); otherwise the raster fonts are weighed against it */
const struct face *font_match(const LOGFONTA *lf)
{
    font_init();
    int ts;
    const struct face *tt = tt_match(lf, &ts);
    if (tt && ts == TT_NAMED)
        return tt;
    const struct face *best = NULL;
    int bs = 0;
    for (int i = 0; i < nfaces; i++) {
        if (faces[i].removed)
            continue;
        int s = face_score(&faces[i], lf);
        if (!best || s < bs)
            best = &faces[i], bs = s;
    }
    if (tt && (!best || ts < bs))
        return tt;
    return best ? best : &faces[0];
}

/* ------------------------------------------------------ the API */

EXPORT int WINAPI AddFontResourceA(LPCSTR name)
{
    disp_init();
    font_init();
    return name ? load_named(name) : 0;
}

EXPORT BOOL WINAPI RemoveFontResourceA(LPCSTR name)
{
    if (!name)
        return FALSE;
    const char *base = name;
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            base = p + 1;
    for (int i = 0; i < nfiles; i++) {
        const char *b = files[i].path;
        for (const char *p = b; *p; p++)
            if (*p == '\\' || *p == ':')
                b = p + 1;
        if (!stricmp_(files[i].path, name) || !stricmp_(b, base)) {
            for (int k = 0; k < nfaces; k++)
                if (faces[k].file == files[i].id)
                    faces[k].removed = 1;
            if (!files[i].id)
                tt_remove(files[i].ttf ? files[i].ttf : files[i].path);
            mem_free(files[i].ttf);
            files[i].ttf = NULL;
            files[i].path[0] = 0;
            return TRUE;
        }
    }
    return FALSE;
}

void face_metrics(const struct face *f, const struct font *ft, TEXTMETRICA *tm)
{
    memset(tm, 0, sizeof *tm);
    tm->tmHeight = f->h;
    tm->tmAscent = f->ascent;
    tm->tmDescent = f->h - f->ascent;
    tm->tmInternalLeading = f->ilead;
    tm->tmExternalLeading = f->elead;
    tm->tmAveCharWidth = f->avgw;
    tm->tmMaxCharWidth = f->maxw;
    tm->tmWeight = ft && ft->bold ? FW_BOLD : f->weight;
    tm->tmItalic = ft ? ft->lf.lfItalic : f->italic;
    tm->tmUnderlined = ft ? ft->lf.lfUnderline : 0;
    tm->tmStruckOut = ft ? ft->lf.lfStrikeOut : 0;
    tm->tmFirstChar = (char)f->first;
    tm->tmLastChar = (char)f->last;
    tm->tmDefaultChar = (char)f->defch;
    tm->tmBreakChar = (char)f->brk;
    tm->tmPitchAndFamily = f->pitchfam;      /* bit 0 set: variable pitch; raster: no other type bits */
    tm->tmCharSet = (BYTE)f->charset;
    tm->tmDigitizedAspectX = tm->tmDigitizedAspectY = 96;
    if (f->tt)
        tt_metrics(f, tm);
}

/* EnumFonts and EnumFontFamilies: with a face name its sizes, without one
 * the first font of each face */
static int enum_fonts(LPCSTR face, int charset, int ex, FONTENUMPROCA fn, LPARAM lp)
{
    disp_init();
    font_init();
    int r = 1;
    const char *own = face;             /* the raster font the name stands for */
    for (int i = 0; face && i < RASTER_NAMES; i++)
        if (!stricmp_(face, aliases[i][0]) && !tt_family(face))
            own = aliases[i][1];
    for (int i = 0; i < nfaces && r; i++) {
        const struct face *f = &faces[i];
        if (f->removed || (charset != DEFAULT_CHARSET && charset != f->charset))
            continue;
        if (face && *face) {
            if (stricmp_(own, f->name))
                continue;
        } else {
            int seen = 0;
            for (int k = 0; k < i && !seen; k++)
                seen = !faces[k].removed && !stricmp_(faces[k].name, f->name) &&
                       (charset == DEFAULT_CHARSET || faces[k].charset == f->charset);
            if (seen)
                continue;
        }
        ENUMLOGFONTA elf;
        NEWTEXTMETRICA tm;
        memset(&elf, 0, sizeof elf);
        memset(&tm, 0, sizeof tm);
        face_metrics(f, NULL, (TEXTMETRICA *)&tm);
        LOGFONTA *lf = &elf.elfLogFont;
        lf->lfHeight = f->h;
        lf->lfWidth = f->avgw;
        lf->lfWeight = f->weight;
        lf->lfItalic = f->italic;
        lf->lfCharSet = (BYTE)f->charset;
        lf->lfOutPrecision = OUT_RASTER_PRECIS;
        lf->lfQuality = PROOF_QUALITY;
        lf->lfPitchAndFamily = (BYTE)((f->pitchfam & 0xF0) | ((f->pitchfam & 1) ? VARIABLE_PITCH : FIXED_PITCH));
        strncpy_(lf->lfFaceName, own != face ? face : f->name, LF_FACESIZE);
        strncpy_((char *)elf.elfFullName, own != face ? face : f->name, LF_FULLFACESIZE);
        strncpy_((char *)elf.elfStyle, f->weight >= FW_BOLD ? "Bold" : "Regular", LF_FACESIZE);
        r = fn(lf, (TEXTMETRICA *)&tm, RASTER_FONTTYPE, lp);
    }
    if (r)
        tt_enum(face, charset, ex, fn, lp, &r);
    return r;
}
EXPORT int WINAPI EnumFontFamiliesA(HDC h, LPCSTR face, FONTENUMPROCA fn, LPARAM lp) { return enum_fonts(face, DEFAULT_CHARSET, 0, fn, lp); }
EXPORT int WINAPI EnumFontsA(HDC h, LPCSTR face, FONTENUMPROCA fn, LPARAM lp) { return enum_fonts(face, DEFAULT_CHARSET, 0, fn, lp); }
EXPORT int WINAPI EnumFontFamiliesExA(HDC h, LOGFONTA *lf, FONTENUMPROCA fn, LPARAM lp, DWORD f)
{
    return enum_fonts(lf ? lf->lfFaceName : NULL, lf ? lf->lfCharSet : DEFAULT_CHARSET, 1, fn, lp);
}
