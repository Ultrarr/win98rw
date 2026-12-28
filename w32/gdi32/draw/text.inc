/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ----------------------------------------------------------------- text */

/* one axis of a scaled DC is turned over */
static inline int flipped(struct dc *d) { return scaled(d) && ((d->wex ^ d->vex) ^ (d->wey ^ d->vey)) < 0; }

/* While a metafile plays into another shape, a font without a width of its
 * own is squeezed with the picture: *w gets the average width of its size h
 * (device units) then. 0: it stays as it is. */
static __attribute__((noinline)) int squeezed(struct dc *d, const struct font *f, int h, int *w)
{
    LOGFONTA lf = f->lf;
    lf.lfHeight = h;
    const struct face *o = font_match(&lf);
    if (!o || !o->tt)
        return 0;
    *w = imax(1 + o->hang, (int)((o->avgw - o->hang) * d->squeeze + 0.5));
    return *w != o->avgw;
}

static struct font *cur_font(struct dc *d)
{
    struct gobj *o = obj_get(d->font, O_FONT);
    if (!o)
        o = obj_get(stock(SYSTEM_FONT), O_FONT);
    struct font *f = &o->u.font;
    if (!scaled(d))
        return f;
    /* an angle is counterclockwise in logical units: with one axis turned
     * over (y up) it is clockwise on the surface */
    int flip = f->lf.lfEscapement && flipped(d);
    if (!f->lf.lfHeight && !flip)
        return f;
    /* the height is in logical units: the face for its device height,
     * kept with the font for the next DC with the same scale */
    int h = iabs(lwy(d, f->lf.lfHeight));
    if (h < 1)
        h = f->lf.lfHeight ? 1 : 0;
    if (f->lf.lfHeight < 0)
        h = -h;
    int w = f->lf.lfWidth ? imax(1, iabs(lwx(d, f->lf.lfWidth))) : 0;
    if (d->squeeze && !w && f->face->tt && !squeezed(d, f, h, &w))
        w = 0;
    if (!f->sface || f->sh != h || f->sw != w || f->sflip != flip) {
        LOGFONTA lf = f->lf;
        lf.lfHeight = h;
        lf.lfWidth = w;
        if (flip)
            lf.lfEscapement = -lf.lfEscapement;
        f->sface = font_match(&lf);
        f->sh = h;
        f->sw = w;
        f->sflip = flip;
    }
    d->sfont = *f;
    d->sfont.face = f->sface ? f->sface : f->face;
    return &d->sfont;
}

/* glyph row bits (MSB = leftmost pixel) -> byte masks of 8 pixels: FF where
 * the surface stays, 0 under the ink */
static u32 xm[256][2];
static int xm_ok;
static void xm_init(void)
{
    for (u32 v = 0; v < 256; v++)
        for (u32 b = 0; b < 8; b++)
            if (!(v & (0x80u >> b)))
                xm[v][b / 4] |= 0xFFu << (b % 4 * 8);
    xm_ok = 1;
}

/* The advance of c (its bits may reach further for a TrueType glyph).
 * A TrueType face's glyphs are made before (face_prep): its table is
 * then read as it is. */
static inline int char_w(const struct face *fc, u8 c)
{
    return fc->tt && fc->gt ? fc->gt->adv[c] : glyph_adv(fc, c);
}

/* the width GetCharWidth gives */
static inline int char_wide(const struct face *fc, u8 c) { return char_w(fc, c) + fc->hang; }

/* how far the bits of c reach from its origin */
static int char_ink(const struct face *fc, u8 c)
{
    const struct gtab *gt = face_glyphs(fc);
    const u8 *g;
    return gt ? gt->w[c] : fc->tt ? tt_reach(fc, c) : glyph(fc, c, &g);
}

/* from character i, c, to the next. A TrueType one never goes back for
 * SetTextCharacterExtra, though the text's width counts as if it did. */
static inline int step(struct dc *d, const struct face *fc, u8 c, const INT *dx, int i)
{
    int w = dx ? dx[i] : char_w(fc, c) + d->extra;
    return w < 0 && fc->tt && !dx ? 0 : w;
}

static __attribute__((noinline)) int all_steps(struct dc *d, const struct face *fc, const char *s, int n, const INT *dx)
{
    int w = 0;
    for (int i = 0; i < n; i++)
        w += step(d, fc, (u8)s[i], dx, i);
    return w;
}

/* where the last step ends: that one may go back */
static int last_end(struct dc *d, const struct face *fc, const char *s, int n, const INT *dx)
{
    return all_steps(d, fc, s, n - 1, dx) + (dx ? dx[n - 1] : char_w(fc, (u8)s[n - 1]) + d->extra);
}

/* the width of raster text whose characters are pushed together: how far
 * the one ends that ends last, as on Windows 98 */
static int farthest(struct dc *d, const struct face *fc, const char *s, int n)
{
    int w = 0;
    for (int i = 0, x = 0; i < n; i++) {
        const int c = char_w(fc, (u8)s[i]);
        w = imax(w, x + c);
        x += c + d->extra;
    }
    return w;
}

static int text_width(struct dc *d, const struct face *fc, const char *s, int n, const INT *dx)
{
    const struct gtab *gt = dx ? NULL : face_glyphs(fc);
    int w = 0;
    if (gt) {
        const u8 *c = (const u8 *)s;
        int i = n;
        for (; i >= 4; i -= 4, c += 4)
            w += gt->adv[c[0]] + gt->adv[c[1]] + gt->adv[c[2]] + gt->adv[c[3]];
        for (; i > 0; i--)
            w += gt->adv[*c++];
        w += n * d->extra;
        if (d->extra < 0 && !fc->tt && n)
            w = farthest(d, fc, s, n);
    } else {
        for (int i = 0; i < n; i++)
            w += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
        if (!dx && d->extra < 0 && !fc->tt && n)
            w = farthest(d, fc, s, n);
    }
    return n ? w + fc->hang : 0;
}

/* the dword p with the colour f4 where the mask m is 0 */
static inline u32 ink(u32 p, u32 m, u32 f4) { return ((p ^ f4) & m) ^ f4; }

/* n rows of eight glyph pixels (one byte of col each, cut to the columns
 * in cm) in the color f4 on an 8-bit surface: two masked dword writes
 * per row, xm turns the glyph bits into byte masks */
static inline __attribute__((always_inline)) void glyph8_rows(u8 *o, int pitch, const u8 *col, int n, u32 cm, u32 f4)
{
    do {
        u32 bits = *col++ & cm;
        if (bits) {
            u32 a = *(u32 *)o, b = *(u32 *)(o + 4);
            *(u32 *)o = ink(a, xm[bits][0], f4);
            *(u32 *)(o + 4) = ink(b, xm[bits][1], f4);
        }
        o += pitch;
    } while (--n);
}

static __attribute__((noinline)) void glyph8(u8 *o, int pitch, const u8 *col, int n, u32 cm, u32 f4)
{
    glyph8_rows(o, pitch, col, n, cm, f4);
}

/* the columns of a glyph byte that are the glyph's, w wide from there on */
static inline u32 byte_cols(int w) { return w >= 8 ? 0xFF : (0xFF00u >> w) & 0xFF; }

/* The pixels of a glyph byte (bit 7 leftmost) at q in the colour f on a 16
 * or 32-bit surface, or on the display driver's 8-bit screen: a store for each pixel with ink, no read (reading the
 * frame buffer is slow), four pixels per switch. */
#define NIB(T, q, n, f) do { switch (n) { \
    case 1: q[3] = f; break; case 2: q[2] = f; break; case 3: q[2] = f; q[3] = f; break; \
    case 4: q[1] = f; break; case 5: q[1] = f; q[3] = f; break; case 6: q[1] = f; q[2] = f; break; \
    case 7: q[1] = f; q[2] = f; q[3] = f; break; case 8: q[0] = f; break; case 9: q[0] = f; q[3] = f; break; \
    case 10: q[0] = f; q[2] = f; break; case 11: q[0] = f; q[2] = f; q[3] = f; break; \
    case 12: q[0] = f; q[1] = f; break; case 13: q[0] = f; q[1] = f; q[3] = f; break; \
    case 14: q[0] = f; q[1] = f; q[2] = f; break; case 15: q[0] = f; q[1] = f; q[2] = f; q[3] = f; break; \
    } } while (0)
static inline __attribute__((always_inline)) void put_bits(u8 *o, int bpp, u32 bits, u32 f)
{
    if (bpp == 16) {
        u16 *q = (u16 *)o, v = (u16)f;
        NIB(u16, q, bits >> 4, v);
        q += 4;
        NIB(u16, q, bits & 15, v);
    } else if (bpp == 8) {
        u8 v = (u8)f;
        NIB(u8, o, bits >> 4, v);
        o += 4;
        NIB(u8, o, bits & 15, v);
    } else {
        u32 *q = (u32 *)o;
        NIB(u32, q, bits >> 4, f);
        q += 4;
        NIB(u32, q, bits & 15, f);
    }
}

/* What text8 needs of a string and of where it goes */
struct t8 {
    u8 *org;                    /* the pixel (0, y) of the surface */
    const struct gtab *gt;
    int pitch, extra, left, right, wide, r0, r1;
    u32 f4;
    int h;                      /* the rows of a character */
    const INT *dx;              /* textw: the way to the next character, NULL: the face's */
    struct four24 f24;          /* textw at 24 bits: f4 four times */
};

/* The usual text: characters that lie whole
 * between the columns left and right of an 8-bit surface, with the face's
 * own spacing. Draws those of s it can, only the rows that have ink (the
 * loop of glyph8), and returns their number; *px goes along. */
static __attribute__((noinline)) int text8(const struct t8 *t, const u8 *s, int n, int *px)
{
    const struct gtab *gt = t->gt;
    int x = *px, i;
    for (i = 0; i < n; i++) {
        u32 c = s[i];
        int w = gt->w[c];
        if (x < t->left || x + w > t->right || x + ((w - 1) & ~7) > t->wide || w == W_ASK)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + x;
            u32 cm = byte_cols(w), f4 = t->f4;
            int k = b - a, pitch = t->pitch;
            if (!f4)                    /* black, as most text is: one AND does it */
                do {
                    u32 bits = *col++ & cm;
                    if (bits) {
                        *(u32 *)o &= xm[bits][0];
                        *(u32 *)(o + 4) &= xm[bits][1];
                    }
                    o += pitch;
                } while (--k);
            else
                glyph8_rows(o, pitch, col, k, cm, f4);
            for (int c0 = 8; c0 < w; c0 += 8)
                glyph8(t->org + a * pitch + x + c0, pitch, gt->bits[c] + c0 / 8 * t->h + a, b - a, byte_cols(w - c0), f4);
        }
        x += gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}

/* n rows of eight pixels from o on, a byte of col each, cut to cm: put_bits */
static inline __attribute__((always_inline)) void ink_rows(u8 *o, int pitch, const int bpp, const u8 *col, int n, u32 cm, u32 f)
{
    do {
        u32 bits = *col++ & cm;
        if (bits)
            put_bits(o, bpp, bits, f);
        o += pitch;
    } while (--n);
}

/* text8 with put_bits (t->f4 is the colour), or ink24 at 24 bits: for
 * characters of any width, and also with the program's own spacing */
static inline __attribute__((always_inline)) int textw_at(const struct t8 *t, const int bypp, const u8 *s, int n, int *px)
{
    const struct gtab *gt = t->gt;
    int x = *px, i;
    for (i = 0; i < n; i++) {
        u32 c = s[i];
        int w = gt->w[c];
        if (x < t->left || x + w > t->right || w == W_ASK)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + x * bypp;
            for (; w > 0; w -= 8, col += t->h, o += 8 * bypp) {
                u32 cm = byte_cols(w);
                if (bypp == 3)
                    ink24(o, t->pitch, col, b - a, cm, &t->f24);
                else
                    ink_rows(o, t->pitch, bypp * 8, col, b - a, cm, t->f4);
            }
        }
        x += t->dx ? t->dx[i] : gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}
#define TEXTW(BYPP) \
    static __attribute__((noinline)) int textw##BYPP(const struct t8 *t, const u8 *s, int n, int *px) { return textw_at(t, BYPP, s, n, px); }
TEXTW(1)
TEXTW(2)
TEXTW(3)
TEXTW(4)
#undef TEXTW
static int textw(const struct t8 *t, int bpp, const u8 *s, int n, int *px)
{
    return (bpp == 8 ? textw1 : bpp == 16 ? textw2 : bpp == 24 ? textw3 : textw4)(t, s, n, px);
}

/* Pixels in video memory */
static inline int text_vram(const struct surf *sf) { return drv_on && on_chip(sf); }

/* The rows r0..r1 of one glyph at (gx, y), cut to the columns e->left to
 * e->right: where the surface is 8 bits per pixel and the eight pixels of
 * a glyph byte lie on it, glyph8; elsewhere pixel by pixel. */
PIXEL_TEXT static void glyph_rows(struct dc *d, const u8 *g, int w, int h, int gx, int y, int r0, int r1,
                       const RECT *e, u32 fg, int fast)
{
    struct surf *sf = d->s;
    u32 f4 = (u8)fg * 0x01010101u;
    for (int c0 = 0; c0 < w; c0 += 8) {
        int px = gx + c0;
        u32 cm = byte_cols(w - c0);
        if (px < e->left) {
            if (e->left - px >= 8)
                continue;
            cm &= 0xFFu >> (e->left - px);
        }
        if (px + 8 > e->right) {
            if (px >= e->right)
                break;
            cm &= 0xFFu << (px + 8 - e->right);
        }
        const u8 *col = g + (c0 / 8) * h;
        if (fast && px >= 0 && px + 8 <= sf->w) {
            glyph8(row(sf, y + r0) + px, sf->pitch, col + r0, r1 - r0, cm, f4);
            continue;
        }
        if (!fast && sf->bpp >= 8) {    /* stores, no read */
            u8 *o = row(sf, y + r0) + px * (sf->bpp / 8);
            if (sf->bpp == 24) {
                const struct four24 f = four24(fg);
                ink24(o, sf->pitch, col + r0, r1 - r0, cm, &f);
            } else if (sf->bpp == 8)
                ink_rows(o, sf->pitch, 8, col + r0, r1 - r0, cm, fg);
            else if (sf->bpp == 16)
                ink_rows(o, sf->pitch, 16, col + r0, r1 - r0, cm, fg);
            else
                ink_rows(o, sf->pitch, 32, col + r0, r1 - r0, cm, fg);
            continue;
        }
        for (int r = r0; r < r1; r++) {
            u32 bits = col[r] & cm;
            for (int c = 0; bits; bits = (bits << 1) & 0xFF, c++)
                if (bits & 0x80)
                    px_put(sf, px + c, y + r, fg);
        }
    }
}

/* a bitmap of h rows of pitch bytes, its top left pixel at (x, y), what is inside e */
static void bitmap_rows(struct surf *sf, const u8 *from, int pitch, int h, int x, int y, const RECT *e, u32 fg)
{
    const struct four24 f24 = four24(fg);
    for (int r = imax(0, e->top - y); r < imin(h, e->bottom - y); r++) {
        const u8 *b = from + r * pitch;
        for (int c = imax(0, (e->left - x) >> 3); c < pitch; c++) {
            u32 bits = b[c];
            int px = x + c * 8;
            if (px >= e->right)
                break;
            if (!bits || px + 8 <= e->left)
                continue;
            if (px < e->left)
                bits &= 0xFFu >> (e->left - px);
            if (px + 8 > e->right)
                bits &= 0xFFu << (px + 8 - e->right);
            if (sf->bpp == 24)
                ink24(row(sf, y + r) + px * 3, 0, (const u8 *)&bits, 1, 0xFF, &f24);
            else if (sf->bpp >= 8)
                put_bits(row(sf, y + r) + px * (sf->bpp / 8), sf->bpp, bits, fg);
            else
                for (int k = 0; bits & 0xFF; bits <<= 1, k++)
                    if (bits & 0x80)
                        px_put(sf, px + k, y + r, fg);
        }
    }
}

/* The character c of a large face, q the box of its bitmap, what is inside
 * clip (NULL: all) and the visible region. A bitmap that is not kept is
 * made in parts of BAND bytes, only what is seen of it. */
#define BAND 16384
static __attribute__((noinline)) void large_char(struct dc *d, const struct face *fc, u8 c, const RECT *q, const RECT *clip, u32 fg)
{
    struct surf *sf = d->s;
    const u8 *bits = NULL;
    u8 *buf = NULL;
    RECT e;
    for (int k = 0; k < d->eff.n; k++) {
        if (!rc_and(&e, &d->eff.r[k], q) || (clip && !rc_and(&e, &e, clip)))
            continue;
        if (!buf && !bits) {            /* the first part */
            bits = fc->tt ? tt_shape_bits(fc, c) : NULL;
            if (!bits && !(buf = mem_alloc_raw(BAND)))
                return;
        }
        if (bits) {
            bitmap_rows(sf, bits, (q->right - q->left + 7) / 8, q->bottom - q->top, q->left, q->top, &e, fg);
            continue;
        }
        int x = (e.left - q->left) & ~7, pitch = imin((e.right - q->left - x + 7) / 8, BAND), rows = BAND / pitch;
        for (int y = e.top; y < e.bottom; y += rows) {
            int n = imin(rows, e.bottom - y);
            memset(buf, 0, (unsigned)(n * pitch));
            if (fc->tt)
                tt_shape_rows(fc, c, x, y - q->top, n, pitch, buf);
            else
                big_rows(fc, c, x, y - q->top, n, pitch, buf);
            bitmap_rows(sf, buf, pitch, n, q->left + x, y, &e, fg);
        }
    }
    mem_free(buf);
}

static inline int lined(const struct font *f) { return f->lf.lfUnderline | f->lf.lfStrikeOut; }

/* The underline (k 0) or the strikeout (k 1): *th rows from the one
 * returned on, from the top of the text (none: *th 0), as Windows 98 has
 * them. */
static __attribute__((noinline)) int text_lines(const struct font *f, int k, int *th)
{
    const struct face *fc = f->face;
    *th = 0;
    if (!(k ? f->lf.lfStrikeOut : f->lf.lfUnderline))
        return 0;
    if (fc->tt) {
        *th = k ? fc->sthick : fc->uthick;
        return k ? fc->sline : fc->uline;
    }
    *th = imax(1, fc->h / 12);
    return k ? fc->ilead + 2 * (fc->ascent - fc->ilead) / 3 - *th / 2 : fc->ascent + 1;
}

/* those of the characters from x0 to x that are inside e */
static __attribute__((noinline)) void line_part(struct dc *d, const struct font *f, int x0, int x, int y, const RECT *e, u32 fg)
{
    const struct face *fc = f->face;
    x += 2 * (fc->tt ? fc->hang : fc->hang - fc->over);     /* bold: two pixels further than the text */
    for (int k = 0; k < 2; k++) {
        int th, top = text_lines(f, k, &th);
        /* under a made up italic a line is moved, it does not lean */
        int right = fc->big && fc->over ? (fc->h - top) / 2 : 0;
        if (fc->h > 255) {      /* many pixels */
            RECT q;
            rc_set(&q, x0 + right, y + top, x + right, y + top + th);
            if (rc_and(&q, &q, e))
                fill_rect(d, &q, fg, R2_COPYPEN);
            continue;
        }
        for (int r = imax(y + top, e->top); r < imin(y + top + th, e->bottom); r++)
            for (int c = imax(x0 + right, e->left); c < imin(x + right, e->right); c++)
                px_put(d->s, c, r, fg);
    }
}

/* the part of a string inside e, one rectangle of the clip */
static void text_part(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, const RECT *e, u32 fg)
{
    const struct face *fc = f->face;
    const struct gtab *gt = face_glyphs(fc);
    struct surf *sf = d->s;
    int h = fc->h, fast = sf->bpp == 8 && !text_vram(sf);
    int wide = !fast && sf->bpp >= 8;
    int r0 = imax(0, e->top - y), r1 = imin(h, e->bottom - y);
    int extra = d->extra, x0 = x, back = 0;
    if (gt && (wide || (fast && !dx)) && r0 < r1 && !(fc->tt && extra < 0)) {
        /* text8 (textw) draws what it can; a character cut by e goes
         * through glyph_rows */
        struct t8 t = { sf->bits + y * sf->pitch, gt, sf->pitch, extra, e->left, e->right, sf->w - 8, r0, r1,
                        fast ? (u8)fg * 0x01010101u : fg, h, NULL, four24(fg) };
        for (int i = 0; i < n && x - fc->under < e->right; i++) {
            t.dx = dx ? dx + i : NULL;
            i += fast ? text8(&t, (const u8 *)s + i, n - i, &x) : textw(&t, sf->bpp, (const u8 *)s + i, n - i, &x);
            if (i >= n)
                break;
            u8 c = (u8)s[i];
            int w = gt->w[c], a = imax(r0, gt->top[c]), b = imin(r1, gt->bot[c]), lead = 0;
            if (w == W_ASK && fc->tt)
                w = tt_cols(fc, c, &lead);
            if (a < b && x - lead + w > e->left && x - lead < e->right)
                glyph_rows(d, gt->bits[c], w, h, x - lead, y, a, b, e, fg, fast);
            x += dx ? dx[i] : gt->adv[c] + extra;
        }
    } else
        for (int i = 0; i < n && x - fc->under < e->right; i++) {
            u8 c = (u8)s[i];
            const u8 *g;
            int w = glyph(fc, c, &g), lead = 0;
            if (w == W_ASK && fc->tt)
                w = tt_cols(fc, c, &lead);
            if (g && r0 < r1 && x - lead + w > e->left)
                glyph_rows(d, g, w, h, x - lead, y, r0, r1, e, fg, fast);
            int go = step(d, fc, c, dx, i);
            x += go;
            back += go - (dx ? dx[i] : char_w(fc, c) + extra);
        }
    if (lined(f))
        line_part(d, f, x0, x - back, y, e, fg);
}

/* draw_text for a large face: each character inside clip and the visible
 * region, then the lines, inside box too */
static __attribute__((noinline)) void draw_large(struct dc *d, const struct font *f, int x, int y, const char *s, int n, const INT *dx,
                                                 const RECT *box, const RECT *clip, u32 fg)
{
    const struct face *fc = f->face;
    const int x0 = x;
    int end = x;
    RECT e;
    for (int i = 0; i < n; i++) {
        u8 c = (u8)s[i];
        RECT q;
        if (fc->tt) {
            const struct shape *o = tt_shape(fc, c);
            int top = y + fc->ascent - o->top;
            rc_set(&q, x + o->left, top, x + o->left + o->w, top + o->h);
        } else
            rc_set(&q, x, y, x + big_adv(fc, c) + fc->over, y + fc->h);
        if (q.left < q.right && q.top < q.bottom)
            large_char(d, fc, c, &q, clip, fg);
        end += dx ? dx[i] : char_w(fc, c) + d->extra;
        x += step(d, fc, c, dx, i);
    }
    for (int k = 0; lined(f) && k < d->eff.n; k++)
        if (rc_and(&e, &d->eff.r[k], box) && (!clip || rc_and(&e, &e, clip)))
            line_part(d, f, x0, end, y, &e, fg);
}

/* Text on a surface in video memory: waiting for the chip and short stores
 * all over it, in bytes written (drv_weigh) for each of the string's box */
#define TEXT_WEIGHT 3

/* where the string at x, w wide, ends with the bits of its characters */
static int text_right(struct dc *d, const struct face *fc, int x, const char *s, int n, const INT *dx, int w)
{
    int right = x + w;
    const struct gtab *gt = fc->tt || fc->over ? face_glyphs(fc) : NULL;
    if ((gt || fc->large) && !dx && d->extra >= 0) {   /* TrueType, italic: the bits may reach past the advance */
        if (fc->over)
            for (int i = 0, x1 = x; i < n; i++) {
                u8 c = (u8)s[i];
                int reach = x1 + fc->hang + (!gt ? char_ink(fc, c) : gt->w[c] == W_ASK && fc->tt ? tt_reach(fc, c) : gt->w[c]);
                if (reach > right)
                    right = reach;
                x1 += (gt ? gt->adv[c] : char_w(fc, c)) + d->extra;
            }
    } else if (dx || d->extra < 0 || fc->tt || fc->over) {   /* a glyph may reach past the next one's start */
        int x1 = x;
        if (!fc->tt)
            right = x;
        for (int i = 0; i < n; i++) {
            int gw = fc->tt ? tt_reach(fc, (u8)s[i]) : char_ink(fc, (u8)s[i]);
            if (!gw)            /* a space reaches as far as its own width */
                gw = char_w(fc, (u8)s[i]);
            right = imax(right, x1 + gw);
            x1 += step(d, fc, (u8)s[i], dx, i);
            if (!fc->tt)
                right = imax(right, x1);
        }
    }
    return right;
}

/* and where its bits start, at x or left of it */
static int text_left(struct dc *d, const struct face *fc, int x, const char *s, int n, const INT *dx)
{
    int left = x;
    if (fc->under)
        for (int i = 0; i < n; i++) {
            u8 c = (u8)s[i];
            if (fc->large || fc->gt->w[c] == W_ASK) {
                int lead;
                tt_cols(fc, c, &lead);
                left = imin(left, x - lead);
            }
            x += step(d, fc, c, dx, i);
        }
    return left;
}

/* The string (w: its width; right: text_right's answer, 0 for not asked) is drawn once for each rectangle of the
 * visible region it touches, cut to that rectangle (and to clip): rows
 * and columns are clipped per glyph, never pixel by pixel. The raster
 * operation of SetROP2 is not for text, as on Windows 98. */
static void draw_text(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, int w, int right, const RECT *clip)
{
    const struct face *fc = f->face;
    if (n <= 0)
        return;
    drv_weigh(d->s, -TEXT_WEIGHT * imin(w, d->s->w) * fc->h * (d->s->bpp / 8), 0);
    begin(d);
    if (!xm_ok)
        xm_init();
    u32 fg = dc_color(d, d->text);
    if (fc->big && !fc->large)
        big_prep(fc, (const u8 *)s, n);
    if (!right)
        right = text_right(d, fc, x, s, n, dx, w);
    RECT box, e;
    int h = fc->h;
    if (lined(f)) {
        for (int k = 0; k < 2; k++) {
            int th, top = text_lines(f, k, &th);
            h = imax(h, top + th);
        }
        right = imax(right, x + w + (fc->tt ? fc->hang : fc->hang - fc->over));
    }
    rc_set(&box, text_left(d, fc, x, s, n, dx), y, right, y + h);
    if (!clip)
        gdi_over(d, &box);
    else if (rc_and(&e, &box, clip))
        gdi_over(d, &e);
    if (fc->large) {
        draw_large(d, f, x, y, s, n, dx, &box, clip, fg);
        return;
    }
    for (int k = 0; k < d->eff.n; k++)
        if (rc_and(&e, &d->eff.r[k], &box) && (!clip || rc_and(&e, &e, clip)))
            text_part(d, f, x, y, s, n, dx, &e, fg);
}

/* What SetTextJustification adds to the first k spaces, as on Windows 98
 * (docs/cleanroom/justification.md): their share rounded, a half towards
 * 0; a negative one of a raster font from its whole part down */
static int share(const struct dc *d, const struct face *fc, int k)
{
    const int e = d->jextra, b = d->jbreaks;
    if (e < 0 && !fc->tt) {
        const int whole = -((-e + b - 1) / b);
        const s64 rest = 2ll * k * (e - (s64)whole * b) - 3ll * b;
        return k * whole + (rest > 0 ? (int)((rest + 2 * b - 1) / (2 * b)) : 0);
    }
    const int all = (int)((2ll * k * iabs(e) + b - 1) / (2ll * b));
    return e < 0 ? -all : all;
}

/* SetTextJustification: the advances of s with the extra space given to
 * its spaces (device units) and in *w how far the character ends that ends
 * last; 0 when there is none (or s is longer than JUSTIFIED). What rounding
 * left over goes on in the next text of a TrueType font (jat). */
#define JUSTIFIED 512
static int justify(struct dc *d, const struct face *fc, const char *s, int n, INT *out, int *w)
{
    if (!d->jbreaks || n <= 0 || n > JUSTIFIED)
        return 0;
    int k = fc->tt ? d->jat : 0, given = share(d, fc, k);
    *w = 0;
    for (int i = 0, x = 0; i < n; i++) {
        const int c = char_w(fc, (u8)s[i]);
        out[i] = c + d->extra;
        if (s[i] == ' ') {
            const int all = share(d, fc, ++k);
            out[i] += all - given;
            given = all;
        }
        if (fc->tt && i < n - 1)        /* only the last one may go back; made up bold keeps its pixel */
            out[i] = imax(out[i], fc->hang);
        *w = imax(*w, x + imax(c, out[i]));
        x += out[i];
    }
    *w += fc->hang;
    if (fc->tt)
        d->jat = k % d->jbreaks;
    return 1;
}

/* USER32, for a call the program's own code made: what text s needs of the
 * file of h's font (h NULL: the title bars'), ahead (tt_ahead) */
FRAME_ENTRY EXPORT void WINAPI W98RW_GdiTextAhead(HDC h, LPCSTR s, int n)
{
    struct dc *d = h ? dc_get(h) : NULL;
    struct gobj *o = h ? NULL : obj_get(stock(SYSTEM_FONT), O_FONT);
    const struct face *fc = d ? cur_font(d)->face : o ? o->u.font.face : NULL;
    if (fc && fc->tt)
        tt_ahead(fc, (const u8 *)s, n);
}

/* USER32's DrawText: all it wants to know of h (w98text.h). s: the program's
 * own code called, this is its text (tt_ahead); NULL otherwise. The widths
 * are copied, since a TrueType face's table goes when memory is short. */
EXPORT BOOL WINAPI W98RW_GdiTextInfo(HDC h, LPCSTR s, int n, struct w98rw_text *t)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    if (s && fc->tt && tt_ahead(fc, (const u8 *)s, n)) {
        if (!(d = dc_get(h)))           /* others may have run */
            return FALSE;
        fc = cur_font(d)->face;
    }
    t->mapped = d->mapmode != MM_TEXT;
    t->extra = d->extra;
    t->line = !t->mapped && !d->mf && !d->path_open && d->rop2 == R2_COPYPEN && !(d->align & TA_UPDATECP) && !turned(fc);
    if (t->mapped) {
        TEXTMETRICA tm;
        GetTextMetricsA(h, &tm);
        t->height = tm.tmHeight;
        t->ascent = tm.tmAscent;
        t->lead = tm.tmExternalLeading;
        t->ave = tm.tmAveCharWidth;
        t->table = 0;
        return TRUE;
    }
    t->height = fc->h;
    t->ascent = fc->ascent;
    t->lead = fc->elead;
    t->ave = fc->avgw;
    const struct gtab *gt = d->jbreaks || d->extra < 0 || fc->hang ? NULL : face_glyphs(fc);
    t->table = gt != NULL;
    if (gt)
        memcpy(t->adv, gt->adv, sizeof t->adv);
    return TRUE;
}

/* The line under a prefix character: w pixels from (x, y) in the text's
 * colour. Only where W98RW_GdiTextInfo said so (line). */
EXPORT void WINAPI W98RW_GdiTextLine(HDC h, int x, int y, int w)
{
    struct dc *d = dc_get(h);
    RECT r;
    if (!d)
        return;
    lrect(d, &r, x, y, x + w, y + 1);
    fill_rect(d, &r, dc_color(d, d->text), R2_COPYPEN);
}

/* The glyphs of s for d's font. wait: the program's own code called, so
 * others may run while the font's file is read; d is looked up again
 * then. NULL if it has gone. */
static struct dc *text_prep(struct dc *d, HDC h, LPCSTR s, int n, int wait)
{
    const struct face *fc = cur_font(d)->face;
    if (!fc->tt)
        return d;
    if (wait && tt_ahead(fc, (const u8 *)s, n)) {
        if (!(d = dc_get(h)))
            return NULL;
        fc = cur_font(d)->face;
        wait = 0;
    }
    if (!wait)                          /* else all are there */
        face_prep(fc, s, n);
    return d;
}

/* Where a place of the text is on the surface: along pixels from its left
 * edge, down from its top; at is the top left corner */
static POINT text_at(const struct face *fc, POINT at, int along, int down)
{
    if (!turned(fc)) {
        at.x += along;
        at.y += down;
    } else {                    /* each product is rounded on its own */
        at.x += turn_mul(along, fc->cs) + turn_mul(down, fc->sn);
        at.y += turn_mul(down, fc->cs) - turn_mul(along, fc->sn);
    }
    return at;
}

/* the corners of the text's cell, w wide */
static void text_corners(const struct face *fc, POINT at, int w, POINT *p)
{
    p[0] = at;
    p[1] = text_at(fc, at, w, 0);
    p[2] = text_at(fc, at, w, fc->h);
    p[3] = text_at(fc, at, 0, fc->h);
}

/* The rows of a line of the text at an angle: a four-cornered figure with
 * the pixels of its edges, which are lines from corner to corner; a tie
 * goes to the row above, or to the end that is higher */
static int slab(struct area *a, const POINT *p)
{
    int top = p[0].y, bot = p[0].y;
    for (int i = 1; i < 4; i++) {
        top = imin(top, p[i].y);
        bot = imax(bot, p[i].y);
    }
    int rows = bot - top + 1;
    int (*x)[2] = mem_alloc_raw((unsigned)rows * sizeof *x);
    if (!x)
        return 0;
    for (int r = 0; r < rows; r++) {
        x[r][0] = 0x7FFFFFFF;
        x[r][1] = -0x7FFFFFFF;
    }
    for (int i = 0; i < 4; i++) {
        POINT u = p[i], v = p[(i + 1) & 3];
        if (u.y > v.y) {        /* from the top down */
            POINT z = u;
            u = v;
            v = z;
        }
        int dx = iabs(v.x - u.x), dy = v.y - u.y, sx = v.x < u.x ? -1 : 1, n = imax(1, imax(dx, dy));
        for (int k = 0; k <= imax(dx, dy); k++) {
            int px = u.x + sx * (dx >= dy ? k : (2 * k * dx + n - 1) / (2 * n));
            int *e = x[u.y - top + (dx >= dy ? (2 * k * dy + n - 1) / (2 * n) : k)];
            e[0] = imin(e[0], px);
            e[1] = imax(e[1], px);
        }
    }
    int ok = 1;
    for (int r = 0; r < rows && ok; r++)
        ok = area_put(a, x[r][0], top + r, x[r][1] + 1, top + r + 1);
    mem_free(x);
    return ok;
}

/* the part of a inside clip (NULL: all) in the colour v */
static void fill_part(struct dc *d, struct area *a, const RECT *clip, u32 v, int rop)
{
    int n = 0;
    for (int i = 0; i < a->n; i++)
        if (clip ? rc_and(&a->r[n], &a->r[i], clip) : (a->r[n] = a->r[i], 1))
            n++;
    fill_rects(d, a->r, n, v, rop);
}

/* the background of a text at an angle, w wide: Windows draws it as a
 * polygon, so SetROP2 is for it, unlike for the rest of a text */
static void turned_back(struct dc *d, const struct face *fc, POINT at, int w, const RECT *clip)
{
    POINT p[4];
    INT four = 4;
    struct area a;
    text_corners(fc, at, w, p);
    for (int i = 0; i < 4; i++)         /* the pixel made up bold adds */
        p[i].x += fc->hang;
    area_init(&a);
    if (polygon_area(&a, p, &four, 1, ALTERNATE))
        fill_part(d, &a, clip, dc_color(d, d->bk), d->rop2);
    area_free(&a);
}

/* Text at an angle (docs/cleanroom/rotated-text.md), its top left corner at
 * at, w wide. The glyphs stand where whole pixels of advance along the
 * text put them. */
static void draw_turned(struct dc *d, const struct font *f, POINT at, const char *s, int n, const INT *dx, int w, const RECT *clip)
{
    const struct face *fc = f->face;
    if (n <= 0)
        return;
    const struct gtab *gt = face_glyphs(fc);
    u32 fg = dc_color(d, d->text);
    /* pass 0 finds the box around the glyphs, 1 draws */
    RECT box = { 0x7FFFFFFF, 0x7FFFFFFF, -0x7FFFFFFF, -0x7FFFFFFF }, e;
    const POINT base = text_at(fc, at, 0, fc->ascent);
    for (int pass = 0; pass < 2; pass++) {
        int along = 0;
        for (int i = 0; i < n; i++) {
            u8 c = (u8)s[i];
            POINT o = text_at(fc, base, along, 0);
            along += step(d, fc, c, dx, i);
            RECT q = { 0, 0, 0, 0 };
            const struct tglyph *g = gt ? (const struct tglyph *)gt->bits[c] : NULL;
            if (g)
                rc_set(&q, o.x + g->left, o.y - g->top, o.x + g->left + g->w, o.y - g->top + g->h);
            else if (!gt) {
                const struct shape *l = tt_shape(fc, c);
                rc_set(&q, o.x + l->left, o.y - l->top, o.x + l->left + l->w, o.y - l->top + l->h);
            }
            if (q.left >= q.right)
                continue;
            if (!pass) {
                rc_set(&box, imin(box.left, q.left), imin(box.top, q.top), imax(box.right, q.right), imax(box.bottom, q.bottom));
                continue;
            }
            if (!g) {
                large_char(d, fc, c, &q, clip, fg);
                continue;
            }
            for (int k = 0; k < d->eff.n; k++)
                if (rc_and(&e, &d->eff.r[k], &q) && (!clip || rc_and(&e, &e, clip)))
                    bitmap_rows(d->s, g->bits, (g->w + 7) / 8, g->h, q.left, q.top, &e, fg);
        }
        if (pass || box.left >= box.right || (clip && !rc_and(&box, &box, clip)))
            break;
        drv_weigh(d->s, -TEXT_WEIGHT * imin(w, d->s->w) * fc->h * (d->s->bpp / 8), 0);
        begin(d);
        gdi_over(d, &box);
    }
    for (int k = 0; k < 2; k++) {
        int th, top = text_lines(f, k, &th);
        if (!th || w <= 0)
            continue;
        POINT p[4], zero = { 0, 0 };
        struct area a;
        p[0] = text_at(fc, at, 0, top);
        p[1] = text_at(fc, p[0], w + fc->hang, 0);
        zero = text_at(fc, zero, 0, th - 1);
        for (int j = 0; j < 2; j++) {
            p[3 - j].x = p[j].x + zero.x;
            p[3 - j].y = p[j].y + zero.y;
        }
        area_init(&a);
        if (slab(&a, p))
            fill_part(d, &a, clip, fg, R2_COPYPEN);
        area_free(&a);
    }
}

/* Text in an open path: the outlines of a TrueType font's glyphs, at the
 * top left corner of the text, behind them the four corners of the
 * background. A raster font has none: nothing is added and the call fails. */
static BOOL text_path(struct dc *d, const struct face *fc, POINT at, const char *s, int n, const INT *dx,
                      const POINT *back)
{
    struct gpath *g = d->path;
    if (n && !fc->tt)
        return FALSE;
    d->path_open = 2;
    at.x -= d->org_x;
    at.y -= d->org_y;
    if (back)
        for (int i = 0; i < 5; i++)
            if (!gpath_put(g, (back[i & 3].x - d->org_x) * 16, (back[i & 3].y - d->org_y) * 16, i ? PT_LINETO : PT_MOVETO))
                return FALSE;
    const POINT base = text_at(fc, at, 0, fc->ascent);
    int along = 0;
    u8 *buf = NULL;
    DWORD room = 0;
    BOOL ok = TRUE;
    for (int i = 0; i < n && ok; i++) {
        GLYPHMETRICS gm;
        POINT o = text_at(fc, base, along, 0);
        DWORD size = tt_glyph_outline(fc, (u8)s[i], GGO_BEZIER, &gm, 0, NULL, NULL);
        if (size == GDI_ERROR)
            size = 0;
        if (size > room) {
            mem_free(buf);
            buf = mem_alloc_raw(size);
            room = buf ? size : 0;
            ok = buf != NULL;
        }
        if (ok && size)
            size = tt_glyph_outline(fc, (u8)s[i], GGO_BEZIER, &gm, size, buf, NULL);
        for (DWORD pos = 0; ok && pos < size; ) {
            const TTPOLYGONHEADER *c = (const TTPOLYGONHEADER *)(buf + pos);
            DWORD end = pos + c->cb;
#define ADD(p, t) gpath_put(g, o.x * 16 + (p).x.value * 16 + (((p).x.fract + 0x800) >> 12),                \
                            o.y * 16 - (p).y.value * 16 - (((p).y.fract + 0x800) >> 12), t)
            ok = ADD(c->pfxStart, PT_MOVETO);
            for (pos += sizeof *c; ok && pos < end; ) {
                const TTPOLYCURVE *r = (const TTPOLYCURVE *)(buf + pos);
                const BYTE t = r->wType == TT_PRIM_LINE ? PT_LINETO : PT_BEZIERTO;
                for (int k = 0; ok && k < r->cpfx; k++)
                    ok = ADD(r->apfx[k], t);
                pos += sizeof *r + (r->cpfx - 1) * sizeof r->apfx[0];
            }
#undef ADD
            g->t[g->n - 1] |= PT_CLOSEFIGURE;       /* which draws the last line */
        }
        along += step(d, fc, (u8)s[i], dx, i);
    }
    mem_free(buf);
    return ok;
}

/* The background of a made up italic leans too: text w wide at X, Y, what
 * is inside e */
static void lean_back(struct dc *d, const struct face *fc, int X, int Y, int w, const RECT *e)
{
    for (int r = 0; r < fc->h; r += 2) {
        RECT q;
        rc_set(&q, X + fc->over - r / 2, Y + r, X + w - r / 2, Y + imin(r + 2, fc->h));
        if (rc_and(&q, &q, e))
            fill_rect(d, &q, dc_color(d, d->bk), R2_COPYPEN);
    }
}

/* What is seen of upright text at x whose characters are pushed together,
 * as on Windows 98 (docs/cleanroom/rotated-text.md): FALSE all of it.
 * whole: there is no rectangle, and dx is not the program's. */
static BOOL crowded(struct dc *d, const struct face *fc, int x, const char *s, int n, const INT *dx, int whole, RECT *part)
{
    int left = -0x7FFFFFFF, right = 0x7FFFFFFF;
    if (fc->tt && last_end(d, fc, s, n, dx) <= 0)       /* from the first character's pixels on */
        left = x + tt_left(fc, (u8)s[0]);
    else if (!fc->tt && whole && d->jextra < 0)
        left = x;
    if (whole && !fc->hang && fc->maxw + d->extra > 0)
        right = x + (n + 1) * (fc->maxw + d->extra) + d->jextra;
    rc_set(part, left, -0x7FFFFFFF, right, 0x7FFFFFFF);
    return left != -0x7FFFFFFF || right != 0x7FFFFFFF;
}

/* In a call the program's own code made, before anything is looked at */
static void text_code_ahead(void)
{
    static int done;
    if (done)
        return;
    code_ahead((const void *)px_put, PIXEL_TEXT_PAGES);
    done = 1;                           /* not before: another thread may have come here meanwhile */
}

#include "textrows.inc"

static BOOL text_out(HDC h, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const INT *dx, int wait)
{
    if (wait)
        text_code_ahead();
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!s)
        n = 0;
    if (!(d = text_prep(d, h, s, (int)n, wait)))
        return FALSE;
    MF(d, mf_text(d, x, y, opt, rc, s, n, dx));
    struct font *f = cur_font(d);
    if (d->align & TA_UPDATECP) { x = d->cur.x; y = d->cur.y; }
    INT sdx[JUSTIFIED], *more = NULL;
    if (dx && scaled(d)) {              /* the spacing is logical too: it is its sum that is scaled */
        INT *to = n <= JUSTIFIED ? sdx : (more = mem_alloc_raw(n * sizeof *more));
        int sum = 0, at = 0, from;
        for (UINT i = 0; to && i < n; i++) {
            from = at;
            to[i] = (at = lwx(d, sum += dx[i])) - from;
        }
        if (to)
            dx = to;
    }
    int w;
    if (!dx && d->jbreaks && f->face->tt && f->face->hang)      /* made up bold counts its spaces twice */
        justify(d, f->face, s, (int)n, sdx, &w);
    const int own = !dx, just = own && justify(d, f->face, s, (int)n, sdx, &w);
    if (just)
        dx = sdx;
    else
        w = text_width(d, f->face, s, (int)n, dx);
    POINT at = { lx(d, x), ly(d, y) };
    const struct face *fc = f->face;
    int side = d->align & (TA_LEFT | TA_RIGHT | TA_CENTER);
    if (d->align & (TA_RIGHT | TA_CENTER | TA_BOTTOM | TA_BASELINE))
        at = text_at(fc, at, side == TA_RIGHT ? -iabs(w) : side == TA_CENTER ? -(iabs(w) / 2) : 0,
                     (d->align & TA_BASELINE) == TA_BASELINE ? -fc->ascent : d->align & TA_BOTTOM ? -fc->h : 0);
    RECT box, cl;
    if (rc)
        lrect(d, &cl, rc->left, rc->top, rc->right, rc->bottom);
    rc_set(&box, at.x, at.y, at.x + w, at.y + fc->h);
    const RECT *clip = rc && (opt & ETO_CLIPPED) ? &cl : NULL;
    if (d->path_open) {
        POINT back[4];
        int rect = rc && (opt & ETO_OPAQUE);
        if (rect) {
            back[0].x = back[3].x = cl.left;
            back[1].x = back[2].x = cl.right;
            back[0].y = back[1].y = cl.top;
            back[2].y = back[3].y = cl.bottom;
        } else
            text_corners(fc, at, w, back);
        if (!text_path(d, fc, at, s, (int)n, dx, rect || (d->bkmode == OPAQUE && n && !(opt & ETO_OPAQUE)) ? back : NULL)) {
            mem_free(more);
            return FALSE;
        }
        goto moved;
    }
    if (d->bounds & BOUNDS_ON) {        /* as if every character could be the widest, on both sides */
        RECT all = { at.x - fc->maxw, at.y, at.x + ((int)n + 1) * fc->maxw, at.y + fc->h };
        if (n)
            bounds_add(d, clip ? clip : &all);
    }
    if (rc && (opt & ETO_OPAQUE))
        fill_rect(d, &cl, dc_color(d, d->bk), R2_COPYPEN);
    if (turned(fc)) {
        if (d->bkmode == OPAQUE)
            turned_back(d, fc, at, n && (dx || d->extra < 0) ? last_end(d, fc, s, (int)n, dx) : w - fc->hang, clip);
        draw_turned(d, f, at, s, (int)n, dx, w, clip);
        goto moved;
    }
    /* TrueType: the background as far as the characters' bits, on both
     * sides; of a font larger than 255 pixels only as far as the steps */
    int right = 0;
    if (fc->tt && n) {
        right = text_right(d, fc, at.x, s, (int)n, dx, just ? last_end(d, fc, s, (int)n, dx) : w) + (just ? fc->hang : 0);
        if (!fc->large || (fc->h - fc->ilead < 256 && fc->avgw < 256)) {
            box.right = right;
            /* the pixel of made up bold is not in it on the left */
            box.left = imin(at.x, text_left(d, fc, at.x, s, (int)n, dx) + fc->hang);
        } else                  /* here the last step may go back */
            box.right = at.x + imax(w, last_end(d, fc, s, (int)n, dx) + fc->hang);
    }
    /* characters pushed together are not all seen */
    const RECT *seen = clip;
    RECT part;
    if ((dx || d->extra < 0 || d->jextra < 0) && n && !fc->large && crowded(d, fc, at.x, s, (int)n, dx, own && !rc, &part)) {
        if (clip)
            rc_and(&part, &part, clip);
        seen = &part;
        part.left -= fc->hang;          /* made up bold: one pixel more of the background */
        rc_and(&box, &box, &part);
        part.left += fc->hang;
    }
    /* also with ETO_OPAQUE, where the text reaches out of the rectangle */
    const int back = d->bkmode == OPAQUE && !(rc && (opt & ETO_OPAQUE) &&
                                 (clip || (box.left >= cl.left && box.top >= cl.top && box.right <= cl.right && box.bottom <= cl.bottom)));
    if (seen == clip && text_rows(d, f, at, s, (int)n, dx, w, right, &box, back, rc && (opt & ETO_OPAQUE) ? &cl : NULL, clip))
        goto moved;
    if (back) {
        if (clip)
            rc_and(&box, &box, &cl);
        if (fc->big && fc->over)
            lean_back(d, fc, at.x, at.y, w, &box);
        else
            fill_rect(d, &box, dc_color(d, d->bk), R2_COPYPEN);
    }
    draw_text(d, f, at.x, at.y, s, (int)n, dx, w, right, seen);
moved:
    mem_free(more);
    if (d->align & TA_UPDATECP && side != TA_CENTER) {
        /* the width in logical units, at the angle asked for, whatever
         * the axes do to it */
        w = iabs(twx(d, w)) * (side == TA_RIGHT ? -1 : 1);
        if (turned(fc)) {
            d->cur.x += turn_mul(w, fc->cs);
            d->cur.y += turn_mul(w, flipped(d) ? fc->sn : -fc->sn);
        } else
            d->cur.x += w;
    }
    return TRUE;
}

EXPORT_TURN BOOL WINAPI ExtTextOutA(HDC h, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const INT *dx)
{
    GDI_TURN;
    /* The drawing paths take a signed count. Reject a negative length
     * before preparing the font or writing any part of a record. */
    if ((int)n < 0)
        return FALSE;
    struct dc *d = opt || dx ? NULL : dc_get(h);
    return (d && text_plain(d, x, y, (const u8 *)s, (int)n)) || text_out(h, x, y, opt, rc, s, n, dx, turn_);
}

EXPORT_TURN BOOL WINAPI TextOutA(HDC h, int x, int y, LPCSTR s, int n)
{
    GDI_TURN;
    if (n < 0)
        return FALSE;
    struct dc *d = dc_get(h);
    return (d && text_plain(d, x, y, (const u8 *)s, n)) || text_out(h, x, y, MF_TEXTOUT, NULL, s, (UINT)n, NULL, turn_);
}

/* For the enhanced metafile recorder (mf_text): the steps from character to
 * character in to, in logical units, and the size of the text's cell in
 * device units. What is rounded is the length of the rest of the text, as
 * on Windows 98. */
void text_steps(struct dc *d, const char *s, UINT n, const INT *dx, INT *to, SIZE *cell)
{
    const struct face *fc = cur_font(d)->face;
    int w = 0, sum = 0;
    INT jdx[JUSTIFIED];
    face_prep(fc, s, (int)n);
    const int just = !dx && justify(d, fc, s, (int)n, jdx, &w);
    w = 0;
    for (UINT i = 0; i < n; i++) {
        if (dx) {
            sum += to[i] = dx[i];
            w = lwx(d, sum);
        } else {
            w += to[i] = just ? jdx[i] : char_w(fc, (u8)s[i]) + d->extra;
        }
    }
    if (!dx)
        for (int i = (int)n, rest = 0, now; i-- > 0; rest = now) {     /* from the end on */
            now = dwx(d, sum += to[i]);
            to[i] = now - rest;
        }
    cell->cx = w;
    cell->cy = fc->h;
}

static BOOL text_extent(HDC h, LPCSTR s, int n, SIZE *sz, int wait)
{
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d) || !sz || n < 0 || (n && !s) || !(d = text_prep(d, h, s, n, wait)))
        return FALSE;
    INT jdx[JUSTIFIED];
    int w;
    if (!justify(d, cur_font(d)->face, s, n, jdx, &w))
        w = text_width(d, cur_font(d)->face, s, n, NULL);
    sz->cx = w < 0 ? -iabs(dwx(d, w)) : iabs(dwx(d, w));    /* less than 0: a negative SetTextCharacterExtra */
    sz->cy = n ? iabs(dwy(d, cur_font(d)->face->h)) : 0;
    return TRUE;
}
EXPORT_TURN BOOL WINAPI GetTextExtentPoint32A(HDC h, LPCSTR s, int n, SIZE *sz) { GDI_TURN; return text_extent(h, s, n, sz, turn_); }
EXPORT_TURN BOOL WINAPI GetTextExtentPointA(HDC h, LPCSTR s, int n, SIZE *sz) { GDI_TURN; return text_extent(h, s, n, sz, turn_); }
EXPORT_TURN BOOL WINAPI GetTextExtentExPointA(HDC h, LPCSTR s, int n, int max, int *fit, int *dx, SIZE *sz)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d) || n < 0 || (n && !s))
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    face_prep(fc, s, n);
    INT jdx[JUSTIFIED];
    int x = 0, k = 0, just = 0, end = 0;
    for (int i = 0; i < n; i++) {
        x += char_w(fc, (u8)s[i]) + d->extra;
        just = justify(d, fc, s, i + 1, jdx, &end);     /* each beginning is measured as a text */
        if (!just)
            end = x + fc->hang;
        int lxw = iabs(dwx(d, end));
        if (fit && (lxw > max || end < 0))
            break;
        k = i + 1;
        if (dx)
            dx[i] = lxw;
    }
    if (fit)
        *fit = k;
    if (!just || k < n || !sz)
        return GetTextExtentPoint32A(h, s, n, sz);
    sz->cx = iabs(dwx(d, end));         /* the last one was the whole text */
    sz->cy = iabs(dwy(d, fc->h));
    return TRUE;
}

/* the Unicode ones of Windows 98: through the ANSI code page */
static char *w_to_a(LPCWSTR s, int n, char *buf, int size)
{
    if (n <= 0 || !s)
        return buf;
    if (n > size)
        n = size;
    WideCharToMultiByte(CP_ACP, 0, s, n, buf, n, NULL, NULL);
    return buf;
}
EXPORT_TURN BOOL WINAPI ExtTextOutW(HDC h, int x, int y, UINT opt, const RECT *rc, LPCWSTR s, UINT n, const INT *dx)
{
    GDI_TURN;
    if ((int)n < 0)
        return FALSE;
    char b[512];
    if (n > sizeof b) n = sizeof b;
    return ExtTextOutA(h, x, y, opt, rc, w_to_a(s, (int)n, b, sizeof b), n, dx);
}
EXPORT_TURN BOOL WINAPI TextOutW(HDC h, int x, int y, LPCWSTR s, int n) { GDI_TURN; return ExtTextOutW(h, x, y, 0, NULL, s, (UINT)n, NULL); }
EXPORT_TURN BOOL WINAPI GetTextExtentPoint32W(HDC h, LPCWSTR s, int n, SIZE *sz)
{
    GDI_TURN;
    char b[512];
    if (n > (int)sizeof b) n = sizeof b;
    return GetTextExtentPoint32A(h, w_to_a(s, n, b, sizeof b), n, sz);
}
EXPORT BOOL WINAPI GetTextExtentPointW(HDC h, LPCWSTR s, int n, SIZE *sz) { return GetTextExtentPoint32W(h, s, n, sz); }

FRAME_CODE EXPORT BOOL WINAPI GetTextMetricsA(HDC h, TEXTMETRICA *tm)
{
    struct dc *d = dc_get(h);
    if (!d || !tm)
        return FALSE;
    if (MF_IS_WMF(d)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct font *f = cur_font(d);
    face_metrics(f->face, f, tm);
    if (scaled(d)) {                /* in logical units */
        LONG *const down[] = { &tm->tmHeight, &tm->tmAscent, &tm->tmDescent, &tm->tmInternalLeading, &tm->tmExternalLeading };
        LONG *const across[] = { &tm->tmAveCharWidth, &tm->tmMaxCharWidth, &tm->tmOverhang };
        for (int i = 0; i < 5; i++)
            *down[i] = iabs(twy(d, (int)*down[i]));
        for (int i = 0; i < 3; i++)
            *across[i] = iabs(twx(d, (int)*across[i]));
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetCharWidthA(HDC h, UINT a, UINT b, INT *w)
{
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d) || !w || b < a)
        return FALSE;
    char all[256];
    for (UINT i = a; i <= b && i - a < 256; i++)
        all[i - a] = (char)i;
    face_prep(cur_font(d)->face, all, (int)imin((int)(b - a + 1), 256));
    for (UINT i = a; i <= b; i++)
        w[i - a] = iabs(twx(d, char_wide(cur_font(d)->face, (u8)i)));
    return TRUE;
}
EXPORT BOOL WINAPI GetCharWidth32A(HDC h, UINT a, UINT b, INT *w) { return GetCharWidthA(h, a, b, w); }
EXPORT BOOL WINAPI GetCharABCWidthsA(HDC h, UINT a, UINT b, ABC *w)
{
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d) || !w || b < a)
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    if (!fc->tt)                /* a raster font has none, as on Windows 98 */
        return FALSE;
    for (UINT i = a; i <= b; i++) {
        ABC *o = &w[i - a];
        if (!tt_abc(fc, i, o)) {
            o->abcA = o->abcC = 0;
            o->abcB = (UINT)char_w(fc, (u8)i);
        }
        o->abcA = twx(d, o->abcA);
        o->abcB = (UINT)iabs(twx(d, (int)o->abcB));
        o->abcC = twx(d, o->abcC);
    }
    return TRUE;
}
/* GetGlyphOutlineA: ttf.c. A raster font has no outlines, and Windows 98
 * gives no metrics or bitmaps of its characters here either. */
EXPORT DWORD WINAPI GetGlyphOutlineA(HDC h, UINT ch, UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf,
                                     const MAT2 *mat)
{
    struct dc *d = dc_get(h);
    if (!d || !gm || !cur_font(d)->face->tt)
        return GDI_ERROR;
    return tt_glyph_outline(cur_font(d)->face, ch, fmt, gm, n, buf, mat);
}

EXPORT int WINAPI GetTextFaceA(HDC h, int n, LPSTR s)
{
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d))
        return 0;
    const char *f = cur_font(d)->face->name;
    if (!s)
        return (int)strlen(f) + 1;
    strncpy_(s, f, (unsigned)n);
    return (int)strlen(s);
}
EXPORT int WINAPI GetTextCharset(HDC h)
{
    struct dc *d = dc_get(h);
    return d && !MF_IS_WMF(d) ? cur_font(d)->face->charset : DEFAULT_CHARSET;
}
EXPORT DWORD WINAPI GetFontLanguageInfo(HDC h) { return 0; }
EXPORT DWORD WINAPI SetMapperFlags(HDC h, DWORD f) { struct dc *d = dc_get(h); if (!d) return GDI_ERROR; MF1(d, MFO_SETMAPPERFLAGS, f); return 0; }
