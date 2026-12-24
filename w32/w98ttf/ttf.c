/* W98TTF.DLL for win98rw: TrueType glyphs for GDI32 (w32/lib/w98ttf.h).
 *
 * FreeType (build/freetype-src, fetched by scripts/freetype.sh; GPL-2.0
 * option of its licence) with only its TrueType driver, the SFNT tables and
 * the monochrome rasterizer. GDI32 reads the fonts' names and metrics
 * itself (w32/gdi32/ttf.c) and comes here only to make glyphs, so this DLL
 * is loaded only when there are TrueType fonts.
 *
 * Its memory is KERNEL32's shared heap, as GDI32's: the faces are used by
 * every process. A file handle belongs to one process, so a face's file is
 * opened when FreeType first reads it in a call and closed when the call
 * ends (or when W98TT_Hold lets go).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <ft2build.h>
#include <freetype/freetype.h>
#include <freetype/ftoutln.h>
#include <freetype/ftmodapi.h>
#include <freetype/internal/ftobjs.h>
#include <freetype/internal/ftstream.h>
#include <freetype/internal/tttypes.h>
#include "../lib/w98ttf.h"

#define EXPORT __declspec(dllexport)

extern int w98ttf_slopes;               /* raster.c */

void *mem_alloc(unsigned n);
void *mem_alloc_raw(unsigned n);
void mem_free(void *p);
void *memcpy(void *d, const void *s, unsigned n);
unsigned strlen(const char *s);
char *strncpy_(char *d, const char *s, unsigned n);
void dbgout(const char *fmt, ...);

/* A glyph is a few hundred bytes, and those of one text lie all over the
 * font: read as they come, the first window of a program cost about twenty
 * short disk requests. So the first read in a block brings the whole block
 * into the disk cache (our choice of size: as much again as a seek costs
 * on an old drive). After a while without a read the cache may have dropped
 * them, so they count as new again. */
#define AHEAD_BLOCK 8192
#define AHEAD_FORGET_MS 1000
#define AHEAD_BLOCKS 128                /* a larger font's end is read as it comes */

struct ttface {
    FT_Face face;
    FT_StreamRec st;
    HANDLE h;                   /* the file while a call reads it */
    int hold;
    int ppem;                   /* the size set on face */
    int bold, slopes;           /* of the glyph of W98TT_Shape */
    DWORD seen[AHEAD_BLOCKS / 32];  /* the blocks read whole lately */
    DWORD read_at;              /* when the font was read last */
    char path[MAX_PATH];
};

/* ---------------------------------------------- memory and the file */

static void *ft_alloc(FT_Memory m, long n) { return mem_alloc_raw((unsigned)n); }
static void ft_free(FT_Memory m, void *p) { mem_free(p); }
static void *ft_realloc(FT_Memory m, long cur, long n, void *p)
{
    void *q = mem_alloc_raw((unsigned)n);
    if (q && p)
        memcpy(q, p, (unsigned)(cur < n ? cur : n));
    mem_free(p);
    return q;
}
static struct FT_MemoryRec_ memory = { NULL, ft_alloc, ft_free, ft_realloc };

/* FreeType's own ftsystem.c is not built: these are its functions */
FT_BASE_DEF(FT_Memory) FT_New_Memory(void) { return &memory; }
FT_BASE_DEF(void) FT_Done_Memory(FT_Memory m) { }
FT_BASE_DEF(FT_Error) FT_Stream_Open(FT_Stream s, const char *path) { return FT_Err_Cannot_Open_Resource; }

static int file_open(struct ttface *t)
{
    if (t->h == INVALID_HANDLE_VALUE)
        t->h = CreateFileA(t->path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    return t->h != INVALID_HANDLE_VALUE;
}

static void file_done(struct ttface *t)
{
    if (!t->hold && t->h != INVALID_HANDLE_VALUE) {
        CloseHandle(t->h);
        t->h = INVALID_HANDLE_VALUE;
    }
}

/* The marks of blocks read long ago go (st_read, W98TT_Ahead) */
static void seen_age(struct ttface *t)
{
    DWORD now = GetTickCount();
    if (now - t->read_at > AHEAD_FORGET_MS)
        for (int i = 0; i < AHEAD_BLOCKS / 32; i++)
            t->seen[i] = 0;
    t->read_at = now;
}

/* the block that holds byte off of the file, unless it was read lately */
static void block_ahead(struct ttface *t, unsigned long off)
{
    unsigned long b = off / AHEAD_BLOCK;
    if (b >= AHEAD_BLOCKS || t->seen[b / 32] >> b % 32 & 1)
        return;
    t->seen[b / 32] |= 1u << b % 32;
    void *p = mem_alloc_raw(AHEAD_BLOCK);
    DWORD got;
    if (p && SetFilePointer(t->h, (LONG)(b * AHEAD_BLOCK), NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER)
        ReadFile(t->h, p, AHEAD_BLOCK, &got, NULL);
    mem_free(p);
}

/* FreeType's read (n 0: a seek, 0 is success) */
static unsigned long st_read(FT_Stream s, unsigned long off, unsigned char *buf, unsigned long n)
{
    struct ttface *t = s->descriptor.pointer;
    if (!n)
        return off > s->size;
    DWORD got = 0;
    if (!file_open(t))
        return 0;
    if (n < AHEAD_BLOCK) {
        seen_age(t);
        block_ahead(t, off);
        block_ahead(t, off + n - 1);
    }
    if (SetFilePointer(t->h, (LONG)off, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
        !ReadFile(t->h, buf, n, &got, NULL))
        return 0;
    return got;
}

static FT_Library lib;

static int lib_init(void)
{
    if (lib)
        return 1;
    if (FT_New_Library(&memory, &lib))
        return 0;
    FT_Add_Default_Modules(lib);
    return 1;
}

/* ------------------------------------------------------- the calls */

EXPORT void *WINAPI W98TT_Open(const char *path, int index)
{
    if (!lib_init() || !path || strlen(path) >= MAX_PATH)
        return NULL;
    struct ttface *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    strncpy_(t->path, path, MAX_PATH);
    t->h = INVALID_HANDLE_VALUE;
    if (!file_open(t)) {
        mem_free(t);
        return NULL;
    }
    t->st.size = GetFileSize(t->h, NULL);
    t->st.descriptor.pointer = t;
    t->st.read = st_read;
    FT_Open_Args a = { 0 };
    a.flags = FT_OPEN_STREAM;
    a.stream = &t->st;
    FT_Error e = FT_Open_Face(lib, &a, index, &t->face);
    file_done(t);
    if (e) {
        dbgout("w98ttf: %s: error %d\n", path, e);
        mem_free(t);
        return NULL;
    }
    if (!t->face->charmap && t->face->num_charmaps)
        FT_Set_Charmap(t->face, t->face->charmaps[0]);     /* a symbol font: (3, 0) */
    return t;
}

EXPORT void WINAPI W98TT_Hold(void *face, int on)
{
    struct ttface *t = face;
    if (!t)
        return;
    t->hold = on;
    file_done(t);
}

static unsigned index_of(struct ttface *t, int flags, unsigned code)
{
    if (flags & W98TT_INDEX)
        return code;
    unsigned i = 0;
    if (flags & W98TT_SYMBOL)
        i = FT_Get_Char_Index(t->face, 0xF000 + code);
    return i ? i : FT_Get_Char_Index(t->face, code);
}

/* where glyph idx starts among the glyphs' data, *end where the next does */
static unsigned long glyph_at(TT_Face f, unsigned idx, unsigned long *end)
{
    const FT_Byte *p = f->glyph_locations;
    if (!p || idx + 1 >= f->num_locations)
        return *end = 0;
    if (f->header.Index_To_Loc_Format) {
        p += idx * 4;
        *end = FT_PEEK_ULONG(p + 4);
        return FT_PEEK_ULONG(p);
    }
    p += idx * 2;
    *end = FT_PEEK_USHORT(p + 2) * 2ul;
    return FT_PEEK_USHORT(p) * 2ul;
}

static void want(DWORD *w, unsigned long from, unsigned long end)
{
    for (unsigned long b = from / AHEAD_BLOCK; b < AHEAD_BLOCKS && b * AHEAD_BLOCK < end; b++)
        w[b / 32] |= 1u << b % 32;
}

/* the blocks that hold the widths and outlines of n glyphs, neighbours in
 * one read */
static void glyphs_ahead(struct ttface *t, const unsigned short *g, int n, w98tt_read_t read)
{
    TT_Face f = (TT_Face)t->face;
    DWORD w[AHEAD_BLOCKS / 32] = { 0 };
    for (int i = 0; i < n; i++) {
        unsigned m = g[i];
        unsigned long end, at = glyph_at(f, m, &end);
        if (at < end)
            want(w, f->glyf_offset + at, f->glyf_offset + end);
        if (m >= f->horizontal.number_Of_HMetrics)
            m = f->horizontal.number_Of_HMetrics ? f->horizontal.number_Of_HMetrics - 1u : 0;
        want(w, f->horz_metrics_offset + m * 4, f->horz_metrics_offset + m * 4 + 4);
    }
    seen_age(t);
    for (int i = 0; i < AHEAD_BLOCKS / 32; i++)
        w[i] &= ~t->seen[i];
    for (unsigned b = 0, k; b < AHEAD_BLOCKS; b = k + 1) {
        for (k = b; k < AHEAD_BLOCKS && w[k / 32] >> k % 32 & 1; k++)
            ;
        if (k == b)
            continue;
        read(t->path, b * AHEAD_BLOCK, (k - b) * AHEAD_BLOCK);
        for (; b < k; b++)
            t->seen[b / 32] |= 1u << b % 32;
    }
}

static int add_glyph(unsigned short *g, int n, int max, unsigned idx)
{
    for (int i = 0; i < n; i++)
        if (g[i] == idx)
            return n;
    if (n < max)
        g[n++] = (unsigned short)idx;
    return n;
}

/* a composite glyph's parts (the glyf table's format) join the n of g */
static int add_parts(struct ttface *t, unsigned idx, unsigned short *g, int n, int max)
{
    TT_Face f = (TT_Face)t->face;
    FT_Byte b[128];
    unsigned long end, at = glyph_at(f, idx, &end);
    DWORD len = at < end ? end - at : 0, got;
    if (len > sizeof b)
        len = sizeof b;
    if (len < 16 || SetFilePointer(t->h, (LONG)(f->glyf_offset + at), NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
        !ReadFile(t->h, b, len, &got, NULL) || got != len || FT_PEEK_SHORT(b) >= 0)
        return n;               /* no outline, or one of its own */
    unsigned fl = 0x20;         /* MORE_COMPONENTS */
    for (unsigned p = 10; fl & 0x20 && p + 4 <= len;) {
        fl = FT_PEEK_USHORT(b + p);
        n = add_glyph(g, n, max, FT_PEEK_USHORT(b + p + 2));
        p += fl & 1 ? 8 : 6;    /* its place in words or bytes, then its scale */
        p += fl & 8 ? 2 : fl & 0x40 ? 4 : fl & 0x80 ? 8 : 0;
    }
    return n;
}

/* Before a text is measured or drawn (GDI32's tt_ahead): what its glyphs
 * are read from, then the same for the parts of the composite ones: in
 * the Liberation fonts most Cyrillic letters that look like Latin ones
 * are made of them. read may let other threads in, so the file is not
 * open then; a face stays for good, and what is written here afterwards
 * only says what need not be read again. */
#define AHEAD_GLYPHS 128
#define AHEAD_DEPTH 3                   /* parts of parts */
EXPORT void WINAPI W98TT_Ahead(void *face, int flags, const unsigned short *codes, int n, w98tt_read_t read)
{
    struct ttface *t = face;
    unsigned short g[AHEAD_GLYPHS];
    int have = 0;
    for (int i = 0; i < n; i++)
        have = add_glyph(g, have, AHEAD_GLYPHS, index_of(t, flags, codes[i]));
    for (int from = 0, depth = 0; from < have; depth++) {
        int to = have;
        glyphs_ahead(t, g + from, to - from, read);
        if (depth == AHEAD_DEPTH || !file_open(t))
            break;
        for (; from < to; from++)
            have = add_parts(t, g[from], g, have, AHEAD_GLYPHS);
        file_done(t);
    }
}

/* the glyph's outline in the slot, scaled to ppem and changed as flags say */
static FT_GlyphSlot load(struct ttface *t, int ppem, const struct w98tt_turn *m, int flags, unsigned code, unsigned *idx)
{
    if (m && m->wide) {
        FT_Long em = t->face->units_per_EM;
        FT_Size_RequestRec r = { FT_SIZE_REQUEST_TYPE_SCALES, FT_MulDiv(m->wide, 64, em), FT_MulDiv(m->high, 64, em), 0, 0 };
        t->ppem = 0;                    /* no whole size */
        if (FT_Request_Size(t->face, &r))
            return NULL;
    } else if (t->ppem != (m ? m->size : ppem)) {
        ppem = m ? m->size : ppem;
        t->ppem = 0;
        if (FT_Set_Pixel_Sizes(t->face, (FT_UInt)ppem >> 16, (FT_UInt)ppem & 0xFFFF))
            return NULL;
        t->ppem = ppem;
    }
    *idx = index_of(t, flags, code);
    FT_Int32 lf = FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_MONO;
    if (flags & W98TT_UNHINTED)
        lf |= FT_LOAD_NO_HINTING;
    if (FT_Load_Glyph(t->face, *idx, lf))
        return NULL;
    FT_GlyphSlot s = t->face->glyph;
    if (s->format != FT_GLYPH_FORMAT_OUTLINE)
        return NULL;
    if (flags & W98TT_ITALIC) {
        FT_Long em = ppem & 0xFFFF;
        FT_Matrix m = { 0x10000, em ? W98TT_LEAN(em) * 0x10000 / em : 0, 0, 0x10000 };
        FT_Outline_Transform(&s->outline, &m);
    }
    if (flags & W98TT_BOLD) {
        /* an outline as thicken's bitmap: it grows by half a pixel on
         * each side and moves half a pixel right */
        FT_Outline_EmboldenXY(&s->outline, 64, 0);
        FT_Outline_Translate(&s->outline, 32, 0);
        s->advance.x += 64;
        s->linearHoriAdvance += 0x10000;
    }
    return s;
}

/* Made up bold, as Windows 98 has it at every angle: the bitmap once more
 * one pixel to the right */
static int thicken(struct w98tt_glyph *g)
{
    static unsigned char *buf;
    static unsigned size;
    int pitch = g->w / 8 + 1;
    unsigned n = (unsigned)(pitch * g->h);
    if (!g->w)
        return 1;
    if (n > size) {
        mem_free(buf);
        buf = mem_alloc_raw(n);
        size = buf ? n : 0;
        if (!buf)
            return 0;
    }
    for (int y = 0; y < g->h; y++)
        for (int x = 0, was = 0; x < pitch; x++) {
            int v = x < (g->w + 7) / 8 ? g->bits[y * g->pitch + x] : 0;
            buf[y * pitch + x] = (unsigned char)(v | (was << 8 | v) >> 1);
            was = v;
        }
    g->bits = buf;
    g->pitch = pitch;
    g->w++;
    return 1;
}

/* the glyph's sizes, with the bitmap in the slot or only laid out */
static void sizes_of(FT_GlyphSlot s, unsigned idx, int bold, struct w98tt_glyph *g)
{
    g->adv = (int)((s->advance.x + 32) >> 6) + bold;
    g->left = s->bitmap_left;
    g->top = s->bitmap_top;
    g->w = (int)s->bitmap.width;
    g->h = (int)s->bitmap.rows;
    g->pitch = 0;
    g->bits = NULL;
    g->index = (int)idx;
    g->lin_adv = s->linearHoriAdvance + bold * 0x10000;
}

static int bitmap_of(FT_GlyphSlot s, unsigned idx, int bold, struct w98tt_glyph *g)
{
    if (FT_Render_Glyph(s, FT_RENDER_MODE_MONO))
        return 0;
    sizes_of(s, idx, bold, g);
    g->pitch = s->bitmap.pitch;
    g->bits = s->bitmap.buffer;
    if (!s->outline.n_points) {         /* a space: FreeType gives it one pixel, not set */
        g->left = g->top = g->w = g->h = 0;
        return 1;
    }
    return !bold || thicken(g);
}

static void outline_of(FT_GlyphSlot s, struct w98tt_outline *o)
{
    o->n_contours = s->outline.n_contours;
    o->n_points = s->outline.n_points;
    o->ends = (short *)s->outline.contours;
    o->xy = (long *)s->outline.points;
    o->tags = (char *)s->outline.tags;
    o->adv = (int)((s->advance.x + 32) >> 6);
}

EXPORT int WINAPI W98TT_Glyph(void *face, int ppem, int flags, unsigned code, struct w98tt_glyph *g)
{
    struct ttface *t = face;
    unsigned idx;
    FT_GlyphSlot s = t ? load(t, ppem, NULL, flags & ~W98TT_BOLD, code, &idx) : NULL;
    int ok = s && bitmap_of(s, idx, flags & W98TT_BOLD, g);
    file_done(t);
    return ok;
}

EXPORT int WINAPI W98TT_Outline(void *face, int ppem, int flags, unsigned code, struct w98tt_outline *o)
{
    struct ttface *t = face;
    unsigned idx;
    FT_GlyphSlot s = t ? load(t, ppem, NULL, flags, code, &idx) : NULL;
    file_done(t);
    if (!s)
        return 0;
    outline_of(s, o);
    return 1;
}

static FT_Pos by(FT_Pos v, int m) { return (FT_Pos)(((long long)v * m + 0x8000) >> 16); }

/* As on Windows 98 SE (docs/cleanroom/glyph-outlines.md) a half goes up,
 * and a glyph whose baseline or stems lie at exactly 45 degrees is 1/64 of
 * a pixel further right */
static void turn(FT_Outline *o, const struct w98tt_turn *m)
{
    const int nudge = m->xx == m->yx || m->xx == -m->yx || m->xy == m->yy || m->xy == -m->yy;
    for (int k = 0; k < o->n_points; k++) {
        FT_Vector *p = &o->points[k];
        FT_Pos x = by(p->x, m->xx) + by(p->y, m->xy) + nudge;
        p->y = by(p->x, m->yx) + by(p->y, m->yy);
        p->x = x;
    }
}

/* The points are scan converted with 1/64 of a pixel in more detail than
 * an upright glyph's: its edges slope, and a slope is exact only there */
EXPORT int WINAPI W98TT_Turned(void *face, const struct w98tt_turn *m, int flags, unsigned code,
                               struct w98tt_glyph *g, struct w98tt_outline *o)
{
    struct ttface *t = face;
    unsigned idx;
    FT_GlyphSlot s = t ? load(t, 0, m, g ? flags & ~W98TT_BOLD : flags, code, &idx) : NULL;
    int ok = s != NULL;
    if (ok) {
        turn(&s->outline, m);
        if (g) {
            s->outline.flags |= FT_OUTLINE_HIGH_PRECISION;
            w98ttf_slopes = m->xx && m->yx;
            ok = bitmap_of(s, idx, flags & W98TT_BOLD, g);
            w98ttf_slopes = 0;
        } else
            outline_of(s, o);
    }
    file_done(t);
    return ok;
}

/* A large glyph takes much memory as a bitmap, so GDI32 asks for its size
 * and then for the parts it draws. The outline stays in the face. */
EXPORT int WINAPI W98TT_Shape(void *face, int size, const struct w98tt_turn *m, int flags, unsigned code, struct w98tt_glyph *g)
{
    struct ttface *t = face;
    unsigned idx;
    FT_GlyphSlot s = t ? load(t, size, m, flags & ~W98TT_BOLD, code, &idx) : NULL;
    file_done(t);
    if (!s)
        return 0;
    if (m) {
        turn(&s->outline, m);
        s->outline.flags |= FT_OUTLINE_HIGH_PRECISION;
    }
    t->bold = flags & W98TT_BOLD;
    t->slopes = m && m->xx && m->yx;
    ft_glyphslot_preset_bitmap(s, FT_RENDER_MODE_MONO, NULL);  /* it fails past 32767 pixels, with the size set */
    sizes_of(s, idx, t->bold, g);
    if (!s->outline.n_points)           /* a space, as in bitmap_of */
        g->left = g->top = g->w = g->h = 0;
    if (g->w && g->h)
        g->w += t->bold;
    return 1;
}

EXPORT int WINAPI W98TT_Rows(void *face, int left, int top, int w, int h, int pitch, unsigned char *bits)
{
    struct ttface *t = face;
    FT_Outline *o = &t->face->glyph->outline;
    FT_Bitmap b = { 0 };
    int ok = 1;
    b.rows = (unsigned)h;
    b.width = (unsigned)w;
    b.pitch = pitch;
    b.buffer = bits;
    b.pixel_mode = FT_PIXEL_MODE_MONO;
    w98ttf_slopes = t->slopes;
    for (int k = 0; ok && k <= t->bold; k++) {     /* made up bold: once more one pixel to the right (thicken) */
        FT_Pos x = (k - left) * 64, y = (h - top) * 64;
        FT_Outline_Translate(o, x, y);
        ok = !FT_Outline_Get_Bitmap(lib, o, &b);
        FT_Outline_Translate(o, -x, -y);
    }
    w98ttf_slopes = 0;
    return ok;
}

/* the glyph index of character code (flags: W98TT_SYMBOL), 0 if the font has none */
EXPORT unsigned WINAPI W98TT_Index(void *face, int flags, unsigned code)
{
    struct ttface *t = face;
    if (!t)
        return 0;
    unsigned i = index_of(t, flags & ~W98TT_INDEX, code);
    file_done(t);
    return i;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    return TRUE;                /* the faces stay: GDI32 holds them for every process */
}
