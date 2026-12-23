/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ----------------------------------------------------------------- text */

static struct font *cur_font(struct dc *d)
{
    struct gobj *o = obj_get(d->font, O_FONT);
    if (!o)
        o = obj_get(stock(SYSTEM_FONT), O_FONT);
    struct font *f = &o->u.font;
    if (!scaled(d) || !f->lf.lfHeight)
        return f;
    /* the height is in logical units: the face for its device height,
     * kept with the font for the next DC with the same scale */
    int h = iabs(lwy(d, f->lf.lfHeight));
    if (h < 1)
        h = 1;
    if (f->lf.lfHeight < 0)
        h = -h;
    if (!f->sface || f->sh != h) {
        LOGFONTA lf = f->lf;
        lf.lfHeight = h;
        if (lf.lfWidth)
            lf.lfWidth = iabs(lwx(d, lf.lfWidth));
        f->sface = font_match(&lf);
        f->sh = h;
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

/* how far the bits of c reach from its origin */
static int char_ink(const struct face *fc, u8 c)
{
    const struct gtab *gt = face_glyphs(fc);
    const u8 *g;
    return gt ? gt->w[c] : glyph(fc, c, &g);
}

static int text_width(struct dc *d, const struct face *fc, const char *s, int n, const INT *dx)
{
    const struct gtab *gt = dx ? NULL : face_glyphs(fc);
    int w = 0;
    if (gt) {
        for (int i = 0; i < n; i++)
            w += gt->adv[(u8)s[i]];
        return w + n * d->extra;
    }
    for (int i = 0; i < n; i++)
        w += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
    return w;
}

/* one pixel of text or of an underline, already inside the clip */
static inline void text_px(struct dc *d, int x, int y, u32 v)
{
    struct surf *s = d->s;
    px_put(s, x, y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(s, x, y)) & bpp_mask(s->bpp));
}

/* the dword p with the colour f4 where the mask m is 0 */
static inline u32 ink(u32 p, u32 m, u32 f4) { return ((p ^ f4) & m) ^ f4; }

/* n rows of eight glyph pixels (one byte of col each, cut to the columns
 * in cm) in the color f4 on an 8-bit surface: two masked dword writes
 * per row, xm turns the glyph bits into byte masks */
static __attribute__((noinline)) void glyph8(u8 *o, int pitch, const u8 *col, int n, u32 cm, u32 f4)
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
};

/* The usual text: characters of at most eight columns that lie whole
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
        if (x < t->left || x + w > t->right || x > t->wide || w > 8)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + x;
            u32 cm = (0xFF00u >> w) & 0xFF, f4 = t->f4;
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
                do {
                    u32 bits = *col++ & cm;
                    if (bits) {
                        u32 p0 = *(u32 *)o, p1 = *(u32 *)(o + 4);
                        *(u32 *)o = ink(p0, xm[bits][0], f4);
                        *(u32 *)(o + 4) = ink(p1, xm[bits][1], f4);
                    }
                    o += pitch;
                } while (--k);
        }
        x += gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}

/* text8 with put_bits (t->f4 is the colour) */
static __attribute__((noinline)) int textw(const struct t8 *t, int bpp, const u8 *s, int n, int *px)
{
    const struct gtab *gt = t->gt;
    int x = *px, i, sh = bpp >> 4;
    for (i = 0; i < n; i++) {
        u32 c = s[i];
        int w = gt->w[c];
        if (x < t->left || x + w > t->right || x > t->wide || w > 8)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + (x << sh);
            u32 cm = (0xFF00u >> w) & 0xFF;
            int k = b - a, pitch = t->pitch;
            do {
                u32 bits = *col++ & cm;
                if (bits)
                    put_bits(o, bpp, bits, t->f4);
                o += pitch;
            } while (--k);
        }
        x += gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}

/* An 8-bit surface that is the frame buffer itself, not a copy in memory */
static inline int text_vram(const struct surf *sf) { return drv_on && sf->is_screen; }

/* The rows r0..r1 of one glyph at (gx, y), cut to the columns e->left to
 * e->right: where the surface is 8 bits per pixel and the eight pixels of
 * a glyph byte lie on it, glyph8 or (bold: made up by smearing each row
 * one pixel to the right) the same here; elsewhere pixel by pixel. */
static void glyph_rows(struct dc *d, const u8 *g, int w, int h, int gx, int y, int r0, int r1,
                       const RECT *e, u32 fg, int fast, int bold)
{
    struct surf *sf = d->s;
    u32 f4 = (u8)fg * 0x01010101u;
    for (int c0 = 0; c0 < w; c0 += 8) {
        int px = gx + c0, cw = imin(8, w - c0);
        u32 cm = (0xFF00u >> cw) & 0xFF;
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
            u8 *o = row(sf, y + r0) + px;
            if (!bold) {
                glyph8(o, sf->pitch, col + r0, r1 - r0, cm, f4);
                continue;
            }
            for (int r = r0; r < r1; r++, o += sf->pitch) {
                u32 bits = col[r];
                bits |= bits >> 1;
                if (c0 && (col[r - h] & 1))
                    bits |= 0x80;
                bits &= cm;
                if (!bits)
                    continue;
                u32 m0 = xm[bits][0], m1 = xm[bits][1];
                if (~m0)
                    *(u32 *)o = ink(*(u32 *)o, m0, f4);
                if (~m1)
                    *(u32 *)(o + 4) = ink(*(u32 *)(o + 4), m1, f4);
            }
            continue;
        }
        int wide = d->rop2 == R2_COPYPEN && !fast && sf->bpp != 24 && sf->bpp >= 8;
        for (int r = r0; r < r1; r++) {
            u32 bits = col[r];
            if (bold) {
                bits |= bits >> 1;
                if (c0 && (col[r - h] & 1))
                    bits |= 0x80;
            }
            bits &= cm;
            if (wide && bits) {             /* stores, no read */
                put_bits(row(sf, y + r) + px * (sf->bpp / 8), sf->bpp, bits, fg);
                continue;
            }
            for (int c = 0; bits; bits = (bits << 1) & 0xFF, c++)
                if (bits & 0x80)
                    text_px(d, px + c, y + r, fg);
        }
    }
}

/* the part of a string inside e, one rectangle of the clip */
static void text_part(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, const RECT *e, u32 fg)
{
    const struct face *fc = f->face;
    const struct gtab *gt = face_glyphs(fc);
    struct surf *sf = d->s;
    int h = fc->h, fast = d->rop2 == R2_COPYPEN && sf->bpp == 8 && !text_vram(sf);
    int wide = d->rop2 == R2_COPYPEN && !fast && sf->bpp != 24 && sf->bpp >= 8;
    int r0 = imax(0, e->top - y), r1 = imin(h, e->bottom - y);
    int uy = f->lf.lfUnderline ? y + fc->ascent + 1 : -1, sy = f->lf.lfStrikeOut ? y + fc->ascent / 2 + 1 : -1;
    int lines = (uy >= e->top && uy < e->bottom) || (sy >= e->top && sy < e->bottom);
    int extra = d->extra;
    if (gt && (fast || wide) && !f->bold && !lines && !dx && r0 < r1) {
        /* text8 (textw) draws what it can; a character cut by e or wider
         * than eight columns goes through glyph_rows */
        struct t8 t = { sf->bits + y * sf->pitch, gt, sf->pitch, extra, e->left, e->right, sf->w - 8, r0, r1,
                        fast ? (u8)fg * 0x01010101u : fg };
        for (int i = 0; i < n && x < e->right; i++) {
            i += fast ? text8(&t, (const u8 *)s + i, n - i, &x) : textw(&t, sf->bpp, (const u8 *)s + i, n - i, &x);
            if (i >= n)
                break;
            u8 c = (u8)s[i];
            int w = gt->w[c], a = imax(r0, gt->top[c]), b = imin(r1, gt->bot[c]);
            if (a < b && x + w > e->left && x < e->right)
                glyph_rows(d, gt->bits[c], w, h, x, y, a, b, e, fg, fast, 0);
            x += gt->adv[c] + extra;
        }
        return;
    }
    for (int i = 0; i < n && x < e->right; i++) {
        u8 c = (u8)s[i];
        const u8 *g;
        int w = glyph(fc, c, &g);
        int adv = dx ? dx[i] : char_w(fc, c) + extra;
        if (g && r0 < r1 && x + w > e->left)
            glyph_rows(d, g, w, h, x, y, r0, r1, e, fg, fast, f->bold);
        for (int k = 0; k < 2; k++) {
            int ly_ = k ? sy : uy;
            if (ly_ >= e->top && ly_ < e->bottom)
                for (int cc = imax(x, e->left); cc < imin(x + adv, e->right); cc++)
                    text_px(d, cc, ly_, fg);
        }
        x += adv;
    }
}

/* The string (w: its width) is drawn once for each rectangle of the
 * visible region it touches, cut to that rectangle (and to clip): rows
 * and columns are clipped per glyph, never pixel by pixel. */
static void draw_text(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, int w, const RECT *clip)
{
    const struct face *fc = f->face;
    if (n <= 0)
        return;
    begin(d);
    if (!xm_ok)
        xm_init();
    u32 fg = dc_color(d, d->text);
    int right = x + w;
    const struct gtab *gt = fc->tt ? face_glyphs(fc) : NULL;
    if (gt && !dx && d->extra >= 0) {   /* TrueType: the bits may reach past the advance */
        if (fc->over)
            for (int i = 0, x1 = x; i < n; i++) {
                u8 c = (u8)s[i];
                if (x1 + gt->w[c] > right)
                    right = x1 + gt->w[c];
                x1 += gt->adv[c] + d->extra;
            }
    } else if (dx || d->extra < 0 || fc->tt) {   /* a glyph may reach past the next one's start */
        int x1 = x;
        right = x;
        for (int i = 0; i < n; i++) {
            int gw = char_ink(fc, (u8)s[i]);
            right = imax(right, x1 + gw);
            x1 += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
            right = imax(right, x1);
        }
    }
    RECT box, e;
    rc_set(&box, x, y, right, y + imax(fc->h, fc->ascent + 2));
    for (int k = 0; k < d->eff.n; k++)
        if (rc_and(&e, &d->eff.r[k], &box) && (!clip || rc_and(&e, &e, clip)))
            text_part(d, f, x, y, s, n, dx, &e, fg);
}

/* SetTextJustification: the advances of s with the extra space given to
 * its spaces (device units); 0 when s has none */
static int justify(struct dc *d, const struct face *fc, const char *s, int n, INT *out)
{
    int spaces = 0;
    for (int i = 0; i < n; i++)
        spaces += s[i] == ' ';
    if (!spaces)
        return 0;
    int each = d->jextra / d->jbreaks, rest = d->jextra % d->jbreaks, k = 0;
    for (int i = 0; i < n; i++) {
        out[i] = char_w(fc, (u8)s[i]) + d->extra;
        if (s[i] == ' ' && k < d->jbreaks) {
            out[i] += each + (k < rest ? 1 : 0);
            k++;
        }
    }
    return 1;
}

/* USER32, for a call the program's own code made: what text s needs of the
 * file of h's font (h NULL: the title bars'), ahead (tt_ahead) */
EXPORT void WINAPI W98RW_GdiTextAhead(HDC h, LPCSTR s, int n)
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
    t->line = !t->mapped && !d->mf && !d->path_open && d->rop2 == R2_COPYPEN && !(d->align & TA_UPDATECP);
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
    const struct gtab *gt = d->jbreaks || d->extra < 0 ? NULL : face_glyphs(fc);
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

/* Text in an open path: the outlines of a TrueType font's glyphs, X, Y the
 * top left corner of the text, behind them the rectangle of the background.
 * A raster font has none: nothing is added and the call fails. */
static BOOL text_path(struct dc *d, const struct face *fc, int X, int Y, const char *s, int n, const INT *dx,
                      const RECT *back)
{
    struct gpath *g = d->path;
    if (n && !fc->tt)
        return FALSE;
    d->path_open = 2;
    X -= d->org_x;
    Y -= d->org_y;
    if (back)
        for (int i = 0; i < 5; i++)
            if (!gpath_put(g, (((i + 1) & 2 ? back->right : back->left) - d->org_x) * 16,
                           (((i & 3) >= 2 ? back->bottom : back->top) - d->org_y) * 16, i ? PT_LINETO : PT_MOVETO))
                return FALSE;
    u8 *buf = NULL;
    DWORD room = 0;
    BOOL ok = TRUE;
    for (int i = 0; i < n && ok; i++) {
        GLYPHMETRICS gm;
        DWORD size = tt_glyph_outline(fc, (u8)s[i], GGO_BEZIER, &gm, 0, NULL);
        if (size == GDI_ERROR)
            size = 0;
        if (size > room) {
            mem_free(buf);
            buf = mem_alloc_raw(size);
            room = buf ? size : 0;
            ok = buf != NULL;
        }
        if (ok && size)
            size = tt_glyph_outline(fc, (u8)s[i], GGO_BEZIER, &gm, size, buf);
        for (DWORD at = 0; ok && at < size; ) {
            const TTPOLYGONHEADER *c = (const TTPOLYGONHEADER *)(buf + at);
            DWORD end = at + c->cb;
            int first = g->n;
#define ADD(p, t) gpath_put(g, X * 16 + (p).x.value * 16 + ((p).x.fract >> 12),                  \
                            (Y + fc->ascent) * 16 - (p).y.value * 16 - ((p).y.fract >> 12), t)
            ok = ADD(c->pfxStart, PT_MOVETO);
            BYTE t = PT_LINETO;
            for (at += sizeof *c; ok && at < end; ) {
                const TTPOLYCURVE *r = (const TTPOLYCURVE *)(buf + at);
                t = r->wType == TT_PRIM_LINE ? PT_LINETO : PT_BEZIERTO;
                for (int k = 0; ok && k < r->cpfx; k++)
                    ok = ADD(r->apfx[k], t);
                at += sizeof *r + (r->cpfx - 1) * sizeof r->apfx[0];
            }
#undef ADD
            /* closing the figure draws its last line */
            int last = g->n - 1;
            if (t == PT_LINETO && last > first && g->p[last].x == g->p[first].x && g->p[last].y == g->p[first].y)
                g->n = last--;
            g->t[last] |= PT_CLOSEFIGURE;
        }
        X += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
    }
    mem_free(buf);
    return ok;
}

static BOOL text_out(HDC h, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const INT *dx, int wait)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!s)
        n = 0;
    if (!(d = text_prep(d, h, s, (int)n, wait)))
        return FALSE;
    MF(d, mf_text(d, h, x, y, opt, rc, s, n, dx));
    struct font *f = cur_font(d);
    if (d->align & TA_UPDATECP) { x = d->cur.x; y = d->cur.y; }
    INT sdx[512];
    if (dx && scaled(d) && n <= 512) {    /* the spacing is logical too */
        for (UINT i = 0; i < n; i++)
            sdx[i] = lwx(d, dx[i]);
        dx = sdx;
    }
    if (!dx && d->jbreaks && n <= 512 && justify(d, f->face, s, (int)n, sdx))
        dx = sdx;
    int w = text_width(d, f->face, s, (int)n, dx);
    int X = lx(d, x), Y = ly(d, y);
    switch (d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) {
    case TA_RIGHT: X -= w; break;
    case TA_CENTER: X -= w / 2; break;
    }
    if ((d->align & TA_BASELINE) == TA_BASELINE) Y -= f->face->ascent;
    else if (d->align & TA_BOTTOM) Y -= f->face->h;
    RECT box, cl;
    if (rc)
        lrect(d, &cl, rc->left, rc->top, rc->right, rc->bottom);
    rc_set(&box, X, Y, X + w, Y + f->face->h);
    if (d->path_open) {
        if (!text_path(d, f->face, X, Y, s, (int)n, dx, rc && (opt & ETO_OPAQUE) ? &cl :
                       d->bkmode == OPAQUE && n && !(opt & ETO_OPAQUE) ? &box : NULL))
            return FALSE;
        goto moved;
    }
    if (rc && (opt & ETO_OPAQUE))
        fill_rect(d, &cl, dc_color(d, d->bk), R2_COPYPEN);
    if (d->bkmode == OPAQUE && !(opt & ETO_OPAQUE)) {
        if (rc && (opt & ETO_CLIPPED))
            rc_and(&box, &box, &cl);
        fill_rect(d, &box, dc_color(d, d->bk), R2_COPYPEN);
    }
    draw_text(d, f, X, Y, s, (int)n, dx, w, rc && (opt & ETO_CLIPPED) ? &cl : NULL);
moved:
    if (d->align & TA_UPDATECP) {
        if ((d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) == TA_LEFT)
            d->cur.x += dwx(d, w);
        else if ((d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) == TA_RIGHT)
            d->cur.x -= dwx(d, w);
    }
    return TRUE;
}

EXPORT_TURN BOOL WINAPI ExtTextOutA(HDC h, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const INT *dx)
{
    GDI_TURN;
    return text_out(h, x, y, opt, rc, s, n, dx, turn_);
}

EXPORT_TURN BOOL WINAPI TextOutA(HDC h, int x, int y, LPCSTR s, int n)
{
    GDI_TURN;
    return text_out(h, x, y, 0, NULL, s, (UINT)n, NULL, turn_);
}

static BOOL text_extent(HDC h, LPCSTR s, int n, SIZE *sz, int wait)
{
    struct dc *d = dc_get(h);
    if (!d || !sz || n < 0 || (n && !s) || !(d = text_prep(d, h, s, n, wait)))
        return FALSE;
    INT jdx[512];
    const INT *dx = d->jbreaks && n <= 512 && justify(d, cur_font(d)->face, s, n, jdx) ? jdx : NULL;
    sz->cx = iabs(dwx(d, text_width(d, cur_font(d)->face, s, n, dx)));
    sz->cy = iabs(dwy(d, cur_font(d)->face->h));
    return TRUE;
}
EXPORT_TURN BOOL WINAPI GetTextExtentPoint32A(HDC h, LPCSTR s, int n, SIZE *sz) { GDI_TURN; return text_extent(h, s, n, sz, turn_); }
EXPORT_TURN BOOL WINAPI GetTextExtentPointA(HDC h, LPCSTR s, int n, SIZE *sz) { GDI_TURN; return text_extent(h, s, n, sz, turn_); }
EXPORT_TURN BOOL WINAPI GetTextExtentExPointA(HDC h, LPCSTR s, int n, int max, int *fit, int *dx, SIZE *sz)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || n < 0 || (n && !s))
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    face_prep(fc, s, n);
    int x = 0, k = 0;
    for (int i = 0; i < n; i++) {
        x += char_w(fc, (u8)s[i]) + d->extra;
        int lxw = iabs(dwx(d, x));
        if (lxw <= max)
            k = i + 1;
        if (dx)
            dx[i] = lxw;
    }
    if (fit)
        *fit = k;
    return GetTextExtentPoint32A(h, s, n, sz);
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

EXPORT BOOL WINAPI GetTextMetricsA(HDC h, TEXTMETRICA *tm)
{
    struct dc *d = dc_get(h);
    if (!d || !tm)
        return FALSE;
    struct font *f = cur_font(d);
    face_metrics(f->face, f, tm);
    if (scaled(d)) {                /* in logical units */
        tm->tmHeight = iabs(dwy(d, tm->tmHeight));
        tm->tmAscent = iabs(dwy(d, tm->tmAscent));
        tm->tmDescent = iabs(dwy(d, tm->tmDescent));
        tm->tmInternalLeading = iabs(dwy(d, tm->tmInternalLeading));
        tm->tmExternalLeading = iabs(dwy(d, tm->tmExternalLeading));
        tm->tmAveCharWidth = iabs(dwx(d, tm->tmAveCharWidth));
        tm->tmMaxCharWidth = iabs(dwx(d, tm->tmMaxCharWidth));
        tm->tmOverhang = iabs(dwx(d, tm->tmOverhang));
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetCharWidthA(HDC h, UINT a, UINT b, INT *w)
{
    struct dc *d = dc_get(h);
    if (!d || !w || b < a)
        return FALSE;
    char all[256];
    for (UINT i = a; i <= b && i - a < 256; i++)
        all[i - a] = (char)i;
    face_prep(cur_font(d)->face, all, (int)imin((int)(b - a + 1), 256));
    for (UINT i = a; i <= b; i++)
        w[i - a] = iabs(dwx(d, char_w(cur_font(d)->face, (u8)i)));
    return TRUE;
}
EXPORT BOOL WINAPI GetCharWidth32A(HDC h, UINT a, UINT b, INT *w) { return GetCharWidthA(h, a, b, w); }
EXPORT BOOL WINAPI GetCharABCWidthsA(HDC h, UINT a, UINT b, ABC *w)
{
    struct dc *d = dc_get(h);
    if (!d || !w || b < a)
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    for (UINT i = a; i <= b; i++) {
        if (fc->tt && tt_abc(fc, i, &w[i - a]))
            continue;
        w[i - a].abcA = 0; w[i - a].abcB = (UINT)char_w(fc, (u8)i); w[i - a].abcC = 0;
    }
    return TRUE;
}
/* GetGlyphOutlineA. TrueType fonts: ttf.c. Raster fonts have no outlines:
 * GGO_METRICS and GGO_BITMAP (the glyph as it is drawn, rows from the
 * top, each a whole number of DWORDs) are answered from the bitmap, the
 * transformation in lpmat2 is not applied, and the other formats fail
 * with GDI_ERROR (our choice; Windows 98 answers only for TrueType
 * fonts). A synthesized bold glyph is reported as the normal one. */
EXPORT DWORD WINAPI GetGlyphOutlineA(HDC h, UINT ch, UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf,
                                     const MAT2 *mat)
{
    struct dc *d = dc_get(h);
    if (d && gm && cur_font(d)->face->tt)
        return tt_glyph_outline(cur_font(d)->face, ch, fmt, gm, n, buf);
    fmt &= ~(UINT)(GGO_GLYPH_INDEX | GGO_UNHINTED);
    if (!d || !gm || (fmt != GGO_METRICS && fmt != GGO_BITMAP))
        return GDI_ERROR;
    const struct face *fc = cur_font(d)->face;
    const u8 *bits;
    int w = glyph(fc, (u8)ch, &bits), hgt = fc->h;
    gm->gmBlackBoxX = (UINT)(w ? w : 1);
    gm->gmBlackBoxY = (UINT)(hgt ? hgt : 1);
    gm->gmptGlyphOrigin.x = 0;
    gm->gmptGlyphOrigin.y = fc->ascent;
    gm->gmCellIncX = (short)w;
    gm->gmCellIncY = 0;
    if (fmt == GGO_METRICS)
        return 0;
    DWORD pitch = ((gm->gmBlackBoxX + 31) / 32) * 4, size = pitch * gm->gmBlackBoxY;
    if (!n || !buf)
        return size;
    if (n < size)
        return GDI_ERROR;
    u8 *o = buf;
    memset(o, 0, size);
    for (int y = 0; bits && y < hgt; y++)
        for (int c = 0; c < (w + 7) / 8; c++)   /* glyph bits: columns of 8 pixels, h bytes each */
            o[y * pitch + c] = bits[c * hgt + y];
    return size;
}

EXPORT int WINAPI GetTextFaceA(HDC h, int n, LPSTR s)
{
    struct dc *d = dc_get(h);
    if (!d)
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
    return d ? cur_font(d)->face->charset : DEFAULT_CHARSET;
}
EXPORT DWORD WINAPI GetFontLanguageInfo(HDC h) { return 0; }
EXPORT DWORD WINAPI SetMapperFlags(HDC h, DWORD f) { struct dc *d = dc_get(h); if (!d) return GDI_ERROR; MF1(d, MFO_SETMAPPERFLAGS, f); return 0; }
