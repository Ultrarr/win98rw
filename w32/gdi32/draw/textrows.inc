/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c: a string put together in memory, a bit for a pixel, and
 * then drawn as a whole. The screen's chip gives the bits their colours
 * (accel_expand); without one the CPU does, where the background is drawn
 * too: then whole dwords are stored and nothing is read, which counts in
 * video memory. text_out leaves to draw_text what is not for this. */

#define ROWS_PITCH 128
#define ROWS_MOST 32
#define ROWS_COLS (ROWS_PITCH * 8 - 32)     /* at the end of each row: what a character cut off needs */
/* Bit 7 of a byte is its leftmost pixel. The byte before a row takes the
 * bits left of it: it is the last one of the row above, which nobody reads. */
struct text_rows { u32 before; u8 row[ROWS_MOST][ROWS_PITCH]; };

/* Characters of a clean face with all their rows, one byte wide, none of
 * them out of the rows: from s on up to end or to a wider one, which is
 * returned; *px goes along. This is where most of the time of a text goes,
 * and GCC has too few registers for it. row0 + top * ROWS_PITCH + x / 8
 * gets the first row with ink; the word rotated by x % 8 has in its second
 * byte what does not fit in the first. A row is 14 bytes of code, the last
 * one comes first (movzbl k_(%edx),%eax; rorw %cl,%ax; the orw), and the
 * jump goes to the one of row bot - top - 1. */
#define GLYPHS_NARROW(name, shift, jump_, or_) \
static __attribute__((noinline)) const u8 *name(u8 *row0, const struct gtab *gt, const u8 *s, const u8 *end, int *px) \
{ \
    struct { u32 at, jump; u8 *row0; const u8 *end; } m = { 0, 0, row0, end }; \
    int x = *px;                        /* EBP is left for it */ \
    u32 t; \
    __asm__ volatile( \
        "1:\tmovzbl (%%ebx),%%eax\n\t" \
        "cmpb $8,%c[w](%%esi,%%eax)\n\t" \
        "ja 3f\n\t" \
        "movzbl %c[adv](%%esi,%%eax),%%ecx\n\t" \
        "movl %[x],%[at]\n\t" \
        "addl %%ecx,%[x]\n\t" \
        "movzbl %c[bot](%%esi,%%eax),%%ecx\n\t" \
        "movzbl %c[top](%%esi,%%eax),%%edi\n\t" \
        "subl %%edi,%%ecx\n\t" \
        "movl %c[bits](%%esi,%%eax,4),%%edx\n\t" \
        "addl %%edi,%%edx\n\t" \
        "shll $" shift ",%%edi\n\t" \
        jump_ \
        "movl %%eax,%[jump]\n\t" \
        "movl %[at],%%ecx\n\t" \
        "movl %%ecx,%%eax\n\t" \
        "sarl $3,%%eax\n\t" \
        "addl %[row0],%%edi\n\t" \
        "addl %%eax,%%edi\n\t" \
        "andl $7,%%ecx\n\t" \
        "jmp *%[jump]\n\t" \
        ".set k_, 31\n\t" \
        ".rept 32\n\t" \
        ".byte 0x0F, 0xB6, 0x42, k_\n\t" \
        "rorw %%cl,%%ax\n\t" \
        or_ \
        ".set k_, k_ - 1\n\t" \
        ".endr\n" \
        "2:\tincl %%ebx\n\t" \
        "cmpl %%ebx,%[end]\n\t" \
        "jne 1b\n" \
        "3:" \
        : "=&a"(t), [x]"+r"(x), "+b"(s), [at]"+m"(m.at), [jump]"+m"(m.jump) \
        : "S"(gt), [row0]"m"(m.row0), [end]"m"(m.end), [w]"i"(__builtin_offsetof(struct gtab, w)), \
          [adv]"i"(__builtin_offsetof(struct gtab, adv)), [top]"i"(__builtin_offsetof(struct gtab, top)), \
          [bot]"i"(__builtin_offsetof(struct gtab, bot)), [bits]"i"(__builtin_offsetof(struct gtab, bits)) \
        : "ecx", "edx", "edi", "cc", "memory"); \
    *px = x; \
    return s; \
}
GLYPHS_NARROW(glyphs_narrow, "7",
    "leal 0(,%%ecx,8),%%eax\n\t" "subl %%eax,%%ecx\n\t" "leal 2f(%%ecx,%%ecx),%%eax\n\t",
    ".byte 0x66, 0x09, 0x87\n\t" ".long k_ * 128\n\t")        /* orw %ax,k_ * ROWS_PITCH(%edi) */
/* the same for rows of four bytes and of two, 11 bytes of code each: what is
 * next to a row's last byte is the next row's first */
#define SHORT_JUMP "leal (%%ecx,%%ecx,4),%%eax\n\t" "leal (%%ecx,%%eax,2),%%eax\n\t" "negl %%eax\n\t" "addl $2f,%%eax\n\t"
GLYPHS_NARROW(glyphs_by4, "2", SHORT_JUMP, ".byte 0x66, 0x09, 0x47, k_ * 4\n\t")
GLYPHS_NARROW(glyphs_by2, "1", SHORT_JUMP, ".byte 0x66, 0x09, 0x47, k_ * 2\n\t")
_Static_assert(ROWS_PITCH == 128 && ROWS_MOST == 32, "glyphs_narrow");

struct row_text {
    const struct face *fc;
    const struct gtab *gt;
    const u8 *s;
    const INT *dx;
    int n, extra, x, y, left, right;    /* the bits are between the columns left and right */
};

/* h rows without ink, w pixels and what a character writes past them */
static inline __attribute__((always_inline)) void rows_clear(u8 (*row)[ROWS_PITCH], int w, int h)
{
    const unsigned dwords = (unsigned)(w + 7 + 8 + 31) / 32;
    for (int r = 0; r < h; r++) {
        u32 *p = (u32 *)row[r];
        p[0] = 0;
        p[ROWS_PITCH / 4 - 1] = 0;
        if (dwords > 1) {
            unsigned a, c;
            p++;
            __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"(p), "1"(dwords - 1), "a"(0) : "memory");
        }
    }
}

/* the pixels w wide and h high of the text from (left, top) on */
static __attribute__((noinline)) void rows_make(struct text_rows *t, const struct row_text *q, int left, int top, int w, int h)
{
    const struct gtab *gt = q->gt;
    const int r0 = top - q->y, r1 = r0 + h, stop = w + q->fc->under;
    int x = q->x - left;
    t->before = 0;
    rows_clear(t->row, w, h);
    const int whole = gt->clean && q->left >= left && q->right <= left + w && !q->dx && !q->extra && !r0 && r1 >= q->fc->h && q->fc->h <= ROWS_MOST;
    for (int i = 0; i < q->n && x < stop; i++) {
        if (whole) {
            i = (int)(glyphs_narrow(t->row[0], gt, q->s + i, q->s + q->n, &x) - q->s);
            if (i >= q->n)
                break;
        }
        const u32 c = q->s[i];
        int cols = gt->w[c], a = gt->top[c], b = gt->bot[c], at = x;
        x += q->dx ? q->dx[i] : gt->adv[c] + q->extra;
        if (a < r0) a = r0;
        if (b > r1) b = r1;
        if (a >= b)
            continue;
        if (cols == W_ASK && q->fc->tt) {
            int lead = 0;
            cols = tt_cols(q->fc, (u8)c, &lead);
            at -= lead;
        }
        const u8 *col = gt->bits[c] + a;
        for (; cols > 0 && at < w; cols -= 8, at += 8, col += q->fc->h)
            if (at > -8) {
                const u32 cm = byte_cols(cols);
                u8 *o = t->row[a - r0] + (at >> 3);
                for (int r = 0; r < b - a; r++, o += ROWS_PITCH) {
                    const u32 v = (u32)(col[r] & cm) << 8 >> (at & 7);
                    o[0] |= (u8)(v >> 8);
                    o[1] |= (u8)v;
                }
            }
    }
}

/* four pixels of each of the 16 patterns in the colours, for rows_put */
static u32 nib_px[16][4], nib_px8[16];       /* the latter: 8 bits a pixel */
static u32 nib_fg, nib_bg;
static int nib_bpp;
static void nib_make(int bpp, u32 fg, u32 bg)
{
    const int bypp = bpp / 8;
    if (nib_bpp == bpp && nib_fg == fg && nib_bg == bg)
        return;
    nib_bpp = bpp; nib_fg = fg; nib_bg = bg;
    for (int v = 0; v < 16; v++) {
        u8 *o = (u8 *)nib_px[v];
        for (int k = 8; k; k >>= 1) {
            u32 p = v & k ? fg : bg;
            for (int b = 0; b < bypp; b++, p >>= 8)
                *o++ = (u8)p;
        }
        nib_px8[v] = nib_px[v][0];
    }
}

/* n bytes of a row on 8-bit pixels, n > 0 */
static inline __attribute__((always_inline)) void nibs_put8(u8 *q, const u8 *b, int n)
{
    int k = -n;
    u32 a, c;
    __asm__ volatile(
        "1:\tmovzbl (%[b],%[k]),%[a]\n\t"
        "movl %[a],%[c]\n\t"
        "shrl $4,%[a]\n\t"
        "andl $15,%[c]\n\t"
        "movl %c[px](,%[a],4),%[a]\n\t"
        "movl %[a],(%[q],%[k],8)\n\t"
        "movl %c[px](,%[c],4),%[c]\n\t"
        "movl %[c],4(%[q],%[k],8)\n\t"
        "incl %[k]\n\t"
        "jne 1b" : [k]"+r"(k), [a]"=&q"(a), [c]"=&q"(c) : [q]"r"(q + n * 8), [b]"r"(b + n), [px]"i"(nib_px8) : "cc", "memory");
}

/* w pixels of the rows from the column lead (0 to 3) on, at o, the place of the
 * column 0, which is on a dword boundary */
static __attribute__((noinline)) void rows_put(const u8 (*rows)[ROWS_PITCH], u8 *o, int pitch, const int bypp, int lead, int w, int h)
{
    const int end = lead + w;
    for (int r = 0; r < h; r++, o += pitch) {
        const u8 *b = rows[r];
        u8 *q = o;
        int c = 0;
        if (lead || end < 4) {          /* some of the first four */
            const u8 *from = (const u8 *)nib_px[*b >> 4];
            for (int k = lead * bypp; k < imin(end, 4) * bypp; k++)
                q[k] = from[k];
            if (end <= 4)
                continue;
            q += 4 * bypp;
            c = 4;
        }
        if (bypp == 1) {
            if (c && end >= 8) {
                *(u32 *)q = nib_px[*b++ & 15][0];
                q += 4;
                c = 8;
            }
            const int n = (end - c) >> 3;
            if (n > 0) {
                nibs_put8(q, b, n);
                c += n * 8;
                q += n * 8;
            }
            b = rows[r];
        }
        for (; c < end; c += 4) {
            const u32 *from = nib_px[c & 4 ? b[c >> 3] & 15 : b[c >> 3] >> 4];
            if (end - c < 4) {
                for (int k = 0; k < (end - c) * bypp; k++)
                    q[k] = ((const u8 *)from)[k];
                break;
            }
            *(u32 *)q = from[0];
            q += 4;
            for (int k = 1; k < bypp; k++, q += 4)
                *(u32 *)q = from[k];
        }
    }
}

static int row_inked(const u8 *b, int w)
{
    const u32 *p = (const u32 *)b;
    for (; w > 0; w -= 32)
        if (*p++)
            return 1;
    return 0;
}

static void rows_plain(struct surf *sf, int x, int y, int w, int h, u32 v)
{
    if (sf->bpp == 8)
        fill8(row(sf, y) + x, sf->pitch, w, h, v);
    else
        fill_wide(sf, x, y, w, h, v);
}

/* a character of any width, all of it, from the column at on */
static __attribute__((noinline)) void glyph_wide(u8 *row0, int pitch, const struct gtab *gt, u8 c, int at, int fh)
{
    const int a = gt->top[c], n = gt->bot[c] - a;
    const u8 *col = gt->bits[c] + a;
    if (n > 0)
        for (int cols = gt->w[c]; cols > 0; cols -= 8, at += 8, col += fh) {
            u8 *o = row0 + a * pitch + (at >> 3);
            for (int r = 0; r < n; r++, o += pitch) {
                const u32 v = (u32)col[r] << 8 >> (at & 7);
                o[0] |= (u8)(v >> 8);
                o[1] |= (u8)v;
            }
        }
}

#define PLAIN_ROWS 30                   /* plain_long's stack is then less than a page */

/* dc_color of a text's two colours: mostly the last text's. On the 8-bit
 * screen a plain RGB colour depends on nothing but the palette (static_index). */
static inline __attribute__((always_inline)) u32 plain_color(struct dc *d, COLORREF c, int back)
{
    static struct { u32 gen; COLORREF c; u32 v; } last[2];
    if (c & 0x03000000 || !static_screen(d->s))
        return dc_color(d, c);
    if (last[back].c != c || last[back].gen != screen_pal_gen + 1) {
        last[back].v = dc_color(d, c);
        last[back].c = c;
        last[back].gen = screen_pal_gen + 1;
    }
    return last[back].v;
}

static inline __attribute__((always_inline)) int plain_draw(struct dc *d, const RECT *box, const u8 *rows, int pitch, u32 fg, u32 bg)
{
    gdi_over(d, box);
    gdi_chip(d->s);
    return accel_expand(box->left, box->top, box->right - box->left, box->bottom - box->top, rows, pitch, fg, bg, d->bkmode != OPAQUE);
}

/* the text from s to end in box, for text_plain: up to 32 pixels wide. Up
 * to 16 or more than 24 the rows are as the chip wants them. */
static __attribute__((noinline)) int plain_short(struct dc *d, const RECT *box, const struct gtab *gt, const u8 *s, const u8 *end, u32 fg, u32 bg)
{
    u32 row[PLAIN_ROWS + 1];            /* one more: a character writes a byte past its last one */
    const int h = box->bottom - box->top, pitch = box->right - box->left <= 16 ? 2 : 4;
    u32 *p = (u32 *)((u8 *)row + h * pitch);
    int at = 0;
    *p = 0;
    do
        *--p = 0;
    while (p > row);
    while ((s = (pitch == 2 ? glyphs_by2 : glyphs_by4)((u8 *)row, gt, s, end, &at)) != end) {
        if (gt->w[*s] == W_ASK)         /* it starts left of its place */
            return 0;
        glyph_wide((u8 *)row, pitch, gt, *s, at, h);
        at += gt->adv[*s];
        if (++s == end)
            break;
    }
    return plain_draw(d, box, (const u8 *)row, pitch, fg, bg);
}

static __attribute__((noinline)) int plain_long(struct dc *d, const RECT *box, const struct gtab *gt, const u8 *s, const u8 *end, u32 fg, u32 bg)
{
    u8 row[PLAIN_ROWS][ROWS_PITCH] __attribute__((aligned(4)));
    int at = 0;
    rows_clear(row, box->right - box->left, box->bottom - box->top);
    while ((s = glyphs_narrow(row[0], gt, s, end, &at)) != end) {
        if (gt->w[*s] == W_ASK)
            return 0;
        glyph_wide(row[0], ROWS_PITCH, gt, *s, at, box->bottom - box->top);
        at += gt->adv[*s];
        if (++s == end)
            break;
    }
    return plain_draw(d, box, row[0], ROWS_PITCH, fg, bg);
}

/* Most of what programs write: text whose glyphs are all there and end where
 * they should, at the place given, all of it visible on the screen, with the chip.
 * text_out and text_rows would ask for everything else that text can have,
 * which takes longer than the chip and the glyphs of a short one. 0: nothing
 * is drawn, they do it. */
static __attribute__((noinline)) int text_plain(struct dc *d, int x, int y, const u8 *s, int n)
{
    struct surf *sf = d->s;
    if (!sf->is_screen || !accel_on || drv_on || n <= 0 || !s || d->eff.n != 1 ||
        (d->mf != NULL) | d->path_open | (int)d->align | d->extra | d->jbreaks | d->jextra || sf->bpp > 16 || sf->bpp < 8 || scaled(d))
        return 0;
    const struct gobj *o = obj_get(d->font, O_FONT);
    if (!o)
        return 0;
    const struct face *fc = o->u.font.face;
    const struct gtab *gt = fc->gt;
    if (!gt || !gt->clean || lined(&o->u.font) || turned(fc) || fc->large || fc->big || fc->hang || fc->h > PLAIN_ROWS ||
        (fc->tt ? !tt_made(fc, s, n) : fc->over))
        return 0;
    const u8 *const end = s + n, *c = s;
    int at = 0;                         /* from the text's left edge on */
    for (; end - c >= 4; c += 4)
        at += gt->adv[c[0]] + gt->adv[c[1]] + gt->adv[c[2]] + gt->adv[c[3]];
    for (; c < end; c++)
        at += gt->adv[*c];
    int right = at;                     /* only the last ones' bits can reach further */
    while (c > s && at + fc->over > right) {
        at -= gt->adv[*--c];
        right = imax(right, at + gt->w[*c]);
    }
    if (right > ROWS_COLS)
        return 0;
    RECT box;
    x += d->vp_x - d->win_x + d->org_x, y += d->vp_y - d->win_y + d->org_y;     /* lx, ly where nothing is scaled */
    rc_set(&box, x, y, x + right, y + fc->h);
    const RECT *e = &d->eff.r[0];
    if (right <= 0 || box.left < e->left || box.top < e->top || box.right > e->right || box.bottom > e->bottom)
        return 0;
    const u32 fg = plain_color(d, d->text, 0), bg = d->bkmode != OPAQUE ? 0 : plain_color(d, d->bk, 1);
    return (right <= 32 ? plain_short : plain_long)(d, &box, gt, s, end, fg, bg);
}

/* The text of text_out, all or (0) nothing: upright characters of a face
 * with a table. box: its background, solid when back; plain: the
 * rectangle that has been filled in the background's colour (NULL: none);
 * right: text_right's answer or 0; clip: what is drawn at most, or NULL. */
static int text_rows(struct dc *d, const struct font *f, POINT at, const char *s, int n, const INT *dx, int w, int right,
                     const RECT *box, int back, const RECT *plain, const RECT *clip)
{
    const struct face *fc = f->face;
    struct surf *sf = d->s;
    const int bypp = sf->bpp / 8;
    const int chip = !drv_on && accel_on && sf->is_screen && accel_expands(bypp);
    if (n <= 0 || sf->bpp < 8 || (!chip && !back && !plain) || text_vram(sf) || lined(f) || fc->large ||
        (fc->tt && d->extra < 0) || (back && fc->big && fc->over))
        return 0;
    struct row_text q = { fc, face_glyphs(fc), (const u8 *)s, dx, n, d->extra, at.x, at.y, 0, 0 };
    if (!q.gt)
        return 0;
    if (fc->big)
        big_prep(fc, (const u8 *)s, n);
    if (!right)
        right = text_right(d, fc, at.x, s, n, dx, w);
    RECT ink, e;
    rc_set(&ink, fc->under ? text_left(d, fc, at.x, s, n, dx) : at.x, at.y, right, at.y + fc->h);
    q.left = ink.left;
    q.right = ink.right;
    int solid = 0;
    if (back) {
        solid = ink.left >= box->left && ink.right <= box->right;
        if (!solid) {                   /* bits outside of the background */
            if (!chip)
                return 0;
            if (!clip)
                e = *box;
            else if (!rc_and(&e, box, clip))
                rc_set(&e, 0, 0, 0, 0);
            fill_rect(d, &e, dc_color(d, d->bk), R2_COPYPEN);
        } else
            ink = *box;
    } else if (plain) {
        solid = !clip ? rc_and(&e, &ink, &ink) : rc_and(&e, &ink, clip);
        if (!solid)
            return 1;
        solid = e.left >= plain->left && e.right <= plain->right && e.top >= plain->top && e.bottom <= plain->bottom;
    }
    if (!solid && !chip)
        return 0;
    if (clip && !rc_and(&ink, &ink, clip))
        return 1;
    const u32 fg = dc_color(d, d->text), bg = solid ? dc_color(d, d->bk) : 0;
    drv_weigh(sf, -TEXT_WEIGHT * imin(w, sf->w) * fc->h * bypp, 0);
    gdi_over(d, &ink);
    if (chip)
        gdi_chip(sf);
    else {
        begin(d);
        nib_make(sf->bpp, fg, bg);
    }
    struct text_rows t;
    for (int k = 0; k < d->eff.n; k++) {
        if (!rc_and(&e, &d->eff.r[k], &ink))
            continue;
        for (int y = e.top; y < e.bottom; y += ROWS_MOST) {
            const int h = imin(ROWS_MOST, e.bottom - y);
            for (int x = e.left, cols; x < e.right; x += cols) {
                const int lead = chip ? 0 : x & 3;
                cols = imin(ROWS_COLS - lead, e.right - x);
                rows_make(&t, &q, x - lead, y, cols + lead, h);
                if (chip && accel_expand(x, y, cols, h, t.row[0], ROWS_PITCH, fg, bg, !solid))
                    continue;
                if (chip) {             /* it may do it no more: with the CPU then */
                    drv_sync();
                    for (int r = 0; r < h; r++)
                        for (int c = 0; c < cols; c++)
                            if (t.row[r][c >> 3] & 0x80 >> (c & 7) || solid)
                                px_put(sf, x + c, y + r, t.row[r][c >> 3] & 0x80 >> (c & 7) ? fg : bg);
                    continue;
                }
                int a = 0, b = h;       /* most rows without ink are above and below all others */
                while (a < h && !row_inked(t.row[a], lead + cols))
                    a++;
                while (b > a && !row_inked(t.row[b - 1], lead + cols))
                    b--;
                rows_plain(sf, x, y, cols, a, bg);
                if (a < b)
                    rows_put((const u8 (*)[ROWS_PITCH])&t.row[a], row(sf, y + a) + (x - lead) * bypp, sf->pitch, bypp, lead, cols, b - a);
                rows_plain(sf, x, y + b, cols, h - b, bg);
            }
        }
    }
    return 1;
}
