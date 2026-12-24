/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of ttf.c: characters of more than 255 pixels, up to 32767
 * (docs/cleanroom/large-text.md).
 *
 * One such character can take more memory than all others together, so its
 * place and advance (struct shape) are kept apart from its bitmap. The
 * bitmap is kept only up to KEEP_BITS;
 * otherwise W98TTF.DLL makes the rows that are drawn from the outline. */

/* what c of i looks like upright (up) or as it is drawn, into g */
static int shape_of(struct ttinst *i, u8 c, int up, struct w98tt_glyph *g)
{
    struct w98tt_turn t;
    int fl;
    unsigned code = code_of(i, c, &fl);
    if (up || !turned(&i->f))
        return ft_shape(i->font->ft, size_of(i), NULL, fl, code, g);
    turn_of(i, &t);
    return ft_shape(i->font->ft, 0, &t, fl & ~W98TT_ITALIC, code, g);
}

static unsigned bits_size(const struct shape *s) { return (unsigned)((s->w + 7) / 8) * (unsigned)s->h; }

static void drop_bits(struct ttinst *i, struct shape *s)
{
    if (!s || !s->bits)
        return;
    mem_free((void *)s->bits);
    s->bits = NULL;
    i->bytes -= bits_size(s);
    tt_bytes -= bits_size(s);
}

static void drop_shapes(struct ttinst *i)
{
    for (int c = 0; i->shapes && c < 256; c++)
        drop_bits(i, i->shapes[c]);
    mem_free(i->shapes);
    i->shapes = NULL;
}

const struct shape *tt_shape(const struct face *f, u8 c)
{
    static struct shape blank;
    struct ttinst *i = f->tt;
    if (i->ready[c] == 1)
        return i->shapes[c];
    blank.adv = i->f.avgw;
    if (!i->shapes) {
        i->shapes = mem_alloc(256 * sizeof *i->shapes);
        if (!i->shapes)
            return &blank;
        i->bytes += 256 * sizeof *i->shapes;
        tt_bytes += 256 * sizeof *i->shapes;
    }
    struct shape *s = (struct shape *)pool_get(i, sizeof *s);
    if (!s)
        return &blank;
    *s = blank;
    struct w98tt_glyph g;
    if (font_open(i->font) && shape_of(i, c, 1, &g)) {
        s->adv = imax(0, g.adv);
        if (!turned(f)) {
            i->f.over = imax(i->f.over, g.left + g.w - s->adv);
            i->f.under = imax(i->f.under, -g.left);
        }
        if (!turned(f) || shape_of(i, c, 0, &g)) {
            s->left = g.left;
            s->top = g.top;
            s->w = g.h ? g.w : 0;
            s->h = g.w ? g.h : 0;
        }
    }
    i->shapes[c] = s;
    i->ready[c] = 1;
    return s;
}

#define KEEP_BITS (16u << 10)     /* our choice */

/* The bitmap of c, made now if it may be kept. NULL: it may not, and
 * W98TTF.DLL has its outline for tt_shape_rows, until it is called for
 * anything else. */
const u8 *tt_shape_bits(const struct face *f, u8 c)
{
    struct ttinst *i = f->tt;
    struct shape *s = (struct shape *)tt_shape(f, c);
    struct w98tt_glyph g;
    if (s->bits || !s->w || !shape_of(i, c, 0, &g))
        return s->bits;
    /* w and h are up to 65535 */
    u8 *b = (u32)s->h <= KEEP_BITS / (u32)((s->w + 7) / 8) ? mem_alloc(bits_size(s)) : NULL;
    if (!b)
        return NULL;
    if (!ft_rows(i->font->ft, s->left, s->top, s->w, s->h, (s->w + 7) / 8, b)) {
        mem_free(b);
        return NULL;
    }
    s->bits = b;
    i->bytes += bits_size(s);
    tt_bytes += bits_size(s);
    budget(i);
    for (int k = 0; k < 256 && tt_bytes > tt_budget; k++)
        if (k != c)
            drop_bits(i, i->shapes[k]);
    return b;
}

int tt_shape_rows(const struct face *f, u8 c, int x, int y, int n, int pitch, u8 *to)
{
    const struct shape *s = f->tt->shapes[c];
    return ft_rows(f->tt->font->ft, s->left + x, s->top - y, imin(s->w - x, pitch * 8), n, pitch, to);
}

/* the bitmap of the glyph W98TTF.DLL has the outline of, as
 * GetGlyphOutline gives it: rows of pitch bytes, a bit or (level) a byte
 * for each pixel. o is all 0. */
static int whole_bitmap(void *ft, const struct w98tt_glyph *g, u8 *o, int pitch, int level)
{
    enum { ROWS = 32 };
    if (!level)
        return ft_rows(ft, g->left, g->top, g->w, g->h, pitch, o);
    int bytes = (g->w + 7) / 8, ok = 1;
    u8 *b = mem_alloc_raw((unsigned)(bytes * ROWS));
    if (!b)
        return 0;
    for (int y = 0; ok && y < g->h; y += ROWS) {
        int n = imin(ROWS, g->h - y);
        memset(b, 0, (unsigned)(bytes * n));
        ok = ft_rows(ft, g->left, g->top - y, g->w, n, bytes, b);
        for (int k = 0; k < n * bytes * 8; k++)
            if (b[k >> 3] & (0x80 >> (k & 7)))
                o[(y + k / (bytes * 8)) * pitch + k % (bytes * 8)] = (u8)level;
    }
    mem_free(b);
    return ok;
}
