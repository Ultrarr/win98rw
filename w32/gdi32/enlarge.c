/* GDI32.DLL for win98rw: raster fonts at sizes and in styles their files
 * do not have (docs/cleanroom/raster-fonts.md).
 *
 * Windows 98 draws a raster font larger by repeating each pixel of its
 * characters, up to 5 times across and 8 times down, and makes bold and
 * italic up from the result. Such a font is a face of its own here, with
 * characters in the layout of the font it is from: text in it is measured
 * and drawn as any other. The characters are made when they are first
 * drawn; those of the faces used longest ago go when they take too much
 * memory. The advances are there from the start: measuring makes nothing.
 * Characters of more than 255 pixels are not kept: big_rows repeats the
 * pixels of the part that is drawn.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

struct big {
    struct face f;              /* first: f.big points here */
    struct big *next;
    const struct face *base;
    int sx, sy, bold, italic;   /* bold, italic: made up */
    struct gtab *gt;
    struct chunk *pool;
    u32 bytes, stamp;
    u8 ready[256];
};

#define CHUNK 2048              /* our choice */

u8 *pool_take(struct chunk **pool, unsigned n, u32 *bytes, u32 *total)
{
    struct chunk *c = *pool;
    if (!c || c->size - c->used < n) {
        const unsigned size = n > CHUNK ? n : CHUNK;
        c = mem_alloc(sizeof *c + size);
        if (!c)
            return NULL;
        c->size = size;
        c->next = *pool;
        *pool = c;
        *bytes += sizeof *c + size;
        *total += sizeof *c + size;
    }
    c->used += n;
    return c->d + c->used - n;
}

void pool_drop(struct chunk **pool)
{
    for (struct chunk *c = *pool, *next; c; c = next) {
        next = c->next;
        mem_free(c);
    }
    *pool = NULL;
}

static struct big *bigs;
static u32 clock_, total;

#define KEEP (128u << 10)       /* for all of them (our choice) */

static void flush(struct big *b)
{
    pool_drop(&b->pool);
    mem_free(b->gt);
    b->gt = b->f.gt = NULL;
    total -= b->bytes;
    b->bytes = 0;
    memset(b->ready, 0, sizeof b->ready);
}

/* The face with each pixel of base sx by sy pixels large, bold and italic
 * made up if asked; base itself when nothing is to be done or there is no
 * memory. */
const struct face *big_face(const struct face *base, int sx, int sy, int bold, int italic)
{
    if (sx == 1 && sy == 1 && !bold && !italic)
        return base;
    for (struct big *b = bigs; b; b = b->next)
        if (b->base == base && b->sx == sx && b->sy == sy && b->bold == bold && b->italic == italic)
            return &b->f;
    struct big *b = mem_alloc(sizeof *b);
    if (!b)
        return base;
    b->base = base;
    b->sx = sx;
    b->sy = sy;
    b->bold = bold;
    b->italic = italic;
    struct face *f = &b->f;
    *f = *base;
    f->fnt = f->bios = f->file_data = NULL;
    f->gt = NULL;
    f->big = b;
    f->h *= sy;
    f->ascent *= sy;
    f->ilead *= sy;
    f->elead *= sy;
    f->avgw = f->avgw * sx + bold;
    f->maxw = f->maxw * sx + bold;
    f->aspx = 96 * sy;          /* the wrong way round, as Windows 98 says it */
    f->aspy = 96 * sx;
    if (bold)
        f->weight += 300;
    if (italic) {
        f->italic = 1;
        f->over = (f->h - 1) / 2;
    }
    f->hang = f->over + bold;
    f->large = f->h > 255 || !face_glyphs(base);
    for (int c = 0; c < 256 && !f->large; c++)
        f->large = big_adv(f, (u8)c) + f->over > 255;
    b->next = bigs;
    bigs = b;
    return f;
}

/* the advance of c in such a face */
int big_adv(const struct face *f, u8 c)
{
    const u8 *g;
    return glyph(f->big->base, c, &g) * f->big->sx + f->big->bold;
}

/* face_glyphs of such a face: all but the bits of the characters */
const struct gtab *big_table(const struct face *f)
{
    struct big *b = f->big;
    const struct gtab *from = face_glyphs(b->base);
    struct gtab *t = from ? mem_alloc(sizeof *t) : NULL;
    if (!t)
        return NULL;
    for (int c = 0; c < 256; c++) {
        int adv = from->adv[c] * b->sx + b->bold;
        t->adv[c] = (u8)adv;
        t->w[c] = (u8)(adv + f->over);
    }
    b->gt = b->f.gt = t;
    b->bytes += sizeof *t;
    total += sizeof *t;
    return t;
}

static void make(struct big *b, struct gtab *t, u8 c)
{
    const struct gtab *from = face_glyphs(b->base);
    int top = from->top[c], bot = from->bot[c], h = b->f.h, h0 = b->base->h, w0 = from->w[c];
    int cols = (t->w[c] + 7) / 8;
    b->ready[c] = 1;
    u8 *o = top < bot ? pool_take(&b->pool, (u32)(cols * h), &b->bytes, &total) : NULL;
    if (!o)
        return;                 /* no ink: top and bot are 0 */
    memset(o, 0, (u32)(cols * h));
    for (int r = top; r < bot; r++) {
        u8 line[33] = { 0 };    /* the row enlarged across, then bold */
        for (int x = 0; x < w0; x++)
            if (from->bits[c][(x >> 3) * h0 + r] & (0x80 >> (x & 7)))
                for (int X = x * b->sx; X < imin((x + 1) * b->sx, t->adv[c]); X++)
                    line[X >> 3] |= (u8)(0x80 >> (X & 7));
        if (b->bold)
            for (int k = cols - 1; k >= 0; k--)
                line[k] |= (u8)(line[k] >> 1 | (k ? line[k - 1] << 7 : 0));
        for (int y = r * b->sy; y < (r + 1) * b->sy; y++) {
            int slant = b->italic ? b->f.over - y / 2 : 0, by = slant >> 3, bit = slant & 7;
            for (int k = by; k < cols; k++) {
                int v = line[k - by] >> bit | (k > by ? line[k - by - 1] << (8 - bit) : 0);
                o[k * h + y] = (u8)v;
            }
        }
    }
    t->bits[c] = o;
    t->top[c] = (u8)(top * b->sy);
    t->bot[c] = (u8)(bot * b->sy);
}

/* makes the characters of s that are not there yet */
void big_prep(const struct face *f, const u8 *s, int n)
{
    struct big *b = f->big;
    struct gtab *t = (struct gtab *)face_glyphs(f);
    if (!t)
        return;
    b->stamp = ++clock_;
    for (int i = 0; i < n; i++)
        if (!b->ready[s[i]])
            make(b, t, s[i]);
    while (total > KEEP) {
        struct big *old = NULL;
        for (struct big *k = bigs; k; k = k->next)
            if (k != b && k->bytes && (!old || k->stamp < old->stamp))
                old = k;
        if (!old)
            break;
        flush(old);
    }
}

/* Of the bitmap of c, in rows of bytes, the n rows from y on: pitch bytes
 * of each from column x on, or'ed into to */
void big_rows(const struct face *f, u8 c, int x, int y, int n, int pitch, u8 *to)
{
    const struct big *b = f->big;
    const u8 *g;
    int w0 = glyph(b->base, c, &g), h0 = b->base->h;
    for (int end = y + n; g && y < end; y++, to += pitch) {
        int left = (b->italic ? f->over - y / 2 : 0) - x;
        for (int k = 0; k < w0; k++) {
            if (!(g[(k >> 3) * h0 + y / b->sy] & (0x80 >> (k & 7))))
                continue;
            int to_x = imin(left + (k + 1) * b->sx + b->bold, pitch * 8);
            for (int X = imax(left + k * b->sx, 0); X < to_x; X++)
                to[X >> 3] |= (u8)(0x80 >> (X & 7));
        }
    }
}

const struct face *big_base(const struct face *f) { return f->big ? f->big->base : f; }

/* base goes: the faces made from it too */
void big_drop(const struct face *base)
{
    for (struct big **p = &bigs; *p;) {
        struct big *b = *p;
        if (b->base != base) {
            p = &b->next;
            continue;
        }
        *p = b->next;
        flush(b);
        mem_free(b);
    }
}
