/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c: machine code for the rows of one stretch.
 *
 * All rows of a stretched picture take the same columns of the source. A
 * loop finds them again for each row (scale_row: 6 to 8 instructions a
 * pixel); code that is made once for them only loads and stores: 1.5 a
 * pixel at 8 bits, 2 at 32. It is kept, so that a program that stretches the
 * same way again finds it. Pixels that a reduction joins (BLACKONWHITE,
 * WHITEONBLACK) and those looked up in a table of colours are done in the
 * same go.
 *
 * i486 instructions. The code runs with ESI = the source, EDI = the
 * destination, ECX = the table, EDX = 00FFFFFFh and EBX = 0, and changes all
 * but ECX, EDX and EBX's upper bytes. Displacements are of 8 bits, so that a
 * row's code and its pixels fit into the 8 KiB cache of a 486: ESI and EDI move on
 * when they get too large. */

enum { JOIN_NONE, JOIN_AND, JOIN_OR };

/* Which pixels a row has. Compared as memory: no padding. */
struct row_spec {
    int n;
    int from, to;               /* bytes a pixel */
    int lead, first;            /* so many times the column first, before r's */
    struct ramp r;              /* the columns of the others; in a group its last */
    int begin;                  /* the first column of the first group */
    int by;                     /* from one column to the next: from, or -from */
    int join;
    int table;                  /* the source's bytes are indexes into the table */
    int align;                  /* of the destination: 0 to 3 */
};

/* the pages of the code hold no data that changes: a processor that
 * translates code (Crusoe) would do so again and again */
#define ROW_CODE 0x4000
static u8 row_code[ROW_CODE] __attribute__((aligned(4096)));
static struct { struct row_spec spec; const u8 *code; } row_kept[8];
static int row_kept_n;
static unsigned row_code_at;

struct maker {
    u8 *at, *end;
    int src, dst;               /* what ESI and EDI are moved by so far */
    int far_apart;              /* the source's displacements are of 32 bits */
    int low, high;              /* the first and the last source pixel */
    const struct row_spec *s;
};
/* the columns of one pixel of the destination: n of them from offset at on */
struct columns { int at, n; };

static void make_imm(struct maker *m, int v)
{
    *(dword_ *)m->at = (u32)v;
    m->at += 4;
}

/* add ESI (6) or EDI (7), by */
static void make_move(struct maker *m, int reg, int by)
{
    int small = by >= -128 && by < 128;
    *m->at++ = small ? 0x83 : 0x81;
    *m->at++ = (u8)(0xC0 | reg);
    if (small)
        *m->at++ = (u8)by;
    else
        make_imm(m, by);
}

/* The next instructions read at a to b: they are within reach of ESI. */
static void make_reach(struct maker *m, int a, int b)
{
    int to = m->src;
    if (m->far_apart)
        return;
    if (b - to > 127)
        to = a + 128;
    else if (a - to < -128)
        to = b - 127;
    if (to != m->src)
        make_move(m, 6, to - m->src);
    m->src = to;
}

/* op reg, [ESI + at] */
static void make_load(struct maker *m, int op, int reg, int at)
{
    at -= m->src;
    *m->at++ = (u8)op;
    if (at >= -128 && at < 128) {
        *m->at++ = (u8)(0x46 | reg << 3);
        *m->at++ = (u8)at;
    } else {
        *m->at++ = (u8)(0x86 | reg << 3);
        make_imm(m, at);
    }
}

/* mov [EDI + at], EAX, AX or AL */
static void make_store(struct maker *m, int bytes, int at)
{
    if (at - m->dst > 127) {
        make_move(m, 7, at + 128 - m->dst);
        m->dst = at + 128;
    }
    if (bytes == 2)
        *m->at++ = 0x66;
    *m->at++ = bytes == 1 ? 0x88 : 0x89;
    *m->at++ = 0x47;
    *m->at++ = (u8)(at - m->dst);
}

static void make_two(struct maker *m, int a, int b) { *m->at++ = (u8)a; *m->at++ = (u8)b; }

enum { R_AL = 0, R_BL = 3, R_AH = 4 };

/* the group c into a register: size 1 (reg), 2 (AX) or 4 (EAX) bytes at a
 * time, from back bytes before each of its pixels on */
static void make_group(struct maker *m, struct columns c, int size, int reg, int back)
{
    int step = m->s->from, join = m->s->join == JOIN_OR ? 0x0A : 0x22;
    for (int i = 0; i < c.n && m->at < m->end; i++) {
        if (size == 2)
            *m->at++ = 0x66;
        make_load(m, (i ? join : 0x8A) + (size > 1), reg, c.at + i * step - back);
    }
}

/* a pixel of a byte, looked up if there is a table: AL or AH */
static void make_byte(struct maker *m, struct columns c, int reg)
{
    if (!m->s->table) {
        make_group(m, c, 1, reg, 0);
        return;
    }
    make_group(m, c, 1, R_BL, 0);
    make_two(m, 0x8A, 0x04 | reg << 3);         /* mov reg, [ecx + ebx * 4] */
    *m->at++ = 0x99;
}

static int same_columns(struct columns a, struct columns b) { return a.at == b.at && a.n == b.n; }
/* one pixel each, one behind the other */
static int in_line(struct columns a, struct columns b, int size) { return a.n == 1 && b.n == 1 && b.at == a.at + size; }

/* k pixels of 8 bits: 4 at a dword, or one */
static void make8(struct maker *m, const struct columns *c, int k, int at)
{
    if (k == 1) {
        make_byte(m, c[0], R_AL);
        make_store(m, 1, at);
        return;
    }
    int plain = !m->s->table;
    if (plain && in_line(c[0], c[1], 1) && in_line(c[1], c[2], 1) && in_line(c[2], c[3], 1)) {
        make_load(m, 0x8B, R_AL, c[0].at);
        make_store(m, 4, at);
        return;
    }
#ifdef __i686__
    /* there a dword made of parts of a register costs more than it saves */
    for (int i = 0; i < 4; i++) {
        if (!i || !same_columns(c[i], c[i - 1]))
            make_byte(m, c[i], R_AL);
        make_store(m, 1, at + i);
    }
#else
    if (plain && in_line(c[2], c[3], 1) && c[2].at - 2 >= m->low) {
        make_load(m, 0x8B, R_AL, c[2].at - 2);
    } else {
        make_byte(m, c[3], R_AL);
        if (same_columns(c[2], c[3]))
            make_two(m, 0x8A, 0xE0);            /* mov ah, al */
        else
            make_byte(m, c[2], R_AH);
        make_two(m, 0x0F, 0xC8);                /* bswap eax */
    }
    if (plain && in_line(c[0], c[1], 1)) {
        *m->at++ = 0x66;
        make_load(m, 0x8B, R_AL, c[0].at);
    } else {
        make_byte(m, c[0], R_AL);
        if (same_columns(c[0], c[1]))
            make_two(m, 0x8A, 0xE0);
        else
            make_byte(m, c[1], R_AH);
    }
    make_store(m, 4, at);
#endif
}

/* op eax, [ecx + ebx * 4] with the index c */
static void make_entry(struct maker *m, struct columns c, int op)
{
    make_group(m, c, 1, R_BL, 0);
    make_two(m, op, 0x04);
    *m->at++ = 0x99;
}

/* k pixels of 16 bits: 2 at a dword, or one */
static void make16(struct maker *m, const struct columns *c, int k, int at)
{
    if (m->s->table) {
        make_entry(m, c[k - 1], 0x8B);
        if (k == 2) {
            make_two(m, 0xC1, 0xE0);            /* shl eax, 16 */
            *m->at++ = 16;
            if (same_columns(c[0], c[1])) {
                make_two(m, 0x0B, 0x04);
                *m->at++ = 0x99;
            } else {
                make_entry(m, c[0], 0x0B);
            }
        }
        make_store(m, 2 * k, at);
        return;
    }
    if (k == 2 && in_line(c[0], c[1], 2)) {
        make_load(m, 0x8B, R_AL, c[0].at);
        make_store(m, 4, at);
        return;
    }
#ifndef __i686__
    if (k == 2) {
        if (c[1].at - 2 >= m->low) {
            make_group(m, c[1], 4, R_AL, 2);
        } else {
            make_group(m, c[1], 2, R_AL, 0);
            make_two(m, 0xC1, 0xE0);
            *m->at++ = 16;
        }
        make_group(m, c[0], 2, R_AL, 0);
        make_store(m, 4, at);
        return;
    }
#endif
    for (int i = 0; i < k; i++) {
        if (!i || !same_columns(c[i], c[i - 1]))
            make_group(m, c[i], 2, R_AL, 0);
        make_store(m, 2, at + 2 * i);
    }
}

/* a pixel of 24 or 32 bits into EAX. 0: it cannot be read alone */
static int make_wide(struct maker *m, struct columns c)
{
    const struct row_spec *s = m->s;
    if (s->table) {
        make_entry(m, c, 0x8B);
        return 1;
    }
    int back = s->from == 3 && c.at + (c.n - 1) * 3 >= m->high;
    if (back && c.at - 1 < m->low)
        return 0;
    make_group(m, c, 4, R_AL, back);
    if (back) {
        make_two(m, 0xC1, 0xE8);                /* shr eax, 8 */
        *m->at++ = 8;
    } else if (s->from == 3 && s->to == 4) {
        make_two(m, 0x23, 0xC2);                /* and eax, edx */
    }
    return 1;
}

/* As many as possible of the pixels from *i on that are read one by one:
 * four apart from each other at 8 bits, or those of 32 bits. The answer is
 * whether there were any; was is the last one's column then. */
static int make_quick(struct maker *m, int *i, int *pos, u32 *frac, struct columns *was)
{
    const struct row_spec *s = m->s;
    const u32 df = s->r.delta;
    const int step = s->r.step, n = s->n, from = *i;
    u8 *at = m->at, *const end = m->end;
    int x = from, p = *pos, src = m->src, dst = m->dst;
    u32 f = *frac;
#ifndef __i686__
    if (s->to == 1) {
        for (; x + 4 <= n && at < end; x += 4) {
            int next = p, a = p - src, b, c, d;
            u32 g = f;
            ramp_step(&g, &next, df, step);
            b = next - src;
            ramp_step(&g, &next, df, step);
            c = next - src;
            ramp_step(&g, &next, df, step);
            d = next - src;
            if (a == b || b == c || c == d || b == a + 1 || d == c + 1 || x - dst > 127 || (u32)a + 128 > 255 || (u32)d + 128 > 255)
                break;
            ramp_step(&g, &next, df, step);
            f = g;
            p = next;
            /* mov al, d; mov ah, c; bswap eax; mov al, a; mov ah, b; mov [edi + ..], eax */
            ((dword_ *)at)[0] = 0x8A00468A | (u32)(u8)d << 16;
            ((dword_ *)at)[1] = 0xC80F0066 | (u32)(u8)c << 8;
            ((dword_ *)at)[2] = 0x8A00468A | (u32)(u8)a << 16;
            ((dword_ *)at)[3] = 0x47890066 | (u32)(u8)b << 8;
            at[16] = (u8)(x - dst);
            at += 17;
            was->at = d + src;
        }
    }
#endif
    if (s->to == 4) {
        int last = x ? was->at >> 2 : -1;
        for (; x < n && at < end; x++) {
            int a = p * 4 - src, d = x * 4 - dst;
            if (p == last || d > 127 || (u32)a + 128 > 255)
                break;
            last = p;
            ramp_step(&f, &p, df, step);
            *(dword_ *)at = 0x8900468B | (u32)(u8)a << 16;      /* mov eax, a; mov [edi + ..], eax */
            at[4] = 0x47;
            at[5] = (u8)d;
            at += 6;
        }
        was->at = last * 4;
    }
    if (x == from)
        return 0;
    was->n = 1;
    m->at = at;
    *i = x;
    *pos = p;
    *frac = f;
    return 1;
}

/* The code for s, 0: there is no room for it */
static const u8 *row_make(const struct row_spec *s)
{
    struct maker m = { row_code + row_code_at, row_code + ROW_CODE - 160, 0, 0, 0, 0, 0, s };
    const u8 *code = m.at;
    int from = s->from, to = s->to;
    m.far_apart = iabs(s->r.step * from) >= 48;
    int pos = s->r.pos, begin = s->begin, lead = s->lead;
    u32 f = s->r.frac;
    /* where the last pixel is */
    {
        int k = s->n - lead - 1;
        unsigned long long sum = (unsigned long long)f + (unsigned long long)s->r.delta * (u32)imax(k, 0);
        int last = k >= 0 ? pos + k * s->r.step + (int)(sum >> 32) : s->first, start = lead ? s->first : s->join ? begin : pos;
        int a = imin(start, last), b = imax(start, last);
        if (lead && k >= 0) {
            a = imin(a, pos);
            b = imax(b, pos);
        }
        m.low = imin(a * s->by, b * s->by);
        m.high = imax(a * s->by, b * s->by);
    }
    struct columns c[4], was = { 0, 0 };
    int quick = !s->join && !s->table && !lead && !m.far_apart && s->from == to;
    int filled = 0;             /* EAX has so many pixels, all of the columns was */
    int head = to == 1 ? -s->align & 3 : to == 2 ? s->align >> 1 : 0;
    for (int i = 0, k; i < s->n; i += k) {
        /* the usual rows make most of the work: the same as below, quicker */
        if (quick && i >= head && make_quick(&m, &i, &pos, &f, &was)) {
            filled = to > 2;
            if (i >= s->n)
                break;
        }
        k = to > 2 || i < head ? 1 : 4 / to;
        if (s->n - i < k)
            k = 1;
        for (int j = 0; j < k; j++) {
            if (lead) {
                lead--;
                c[j] = (struct columns){ s->first * s->by, 1 };
                continue;
            }
            int g = s->join ? pos + 1 - begin : 1;
            c[j] = (struct columns){ (s->by < 0 || !s->join ? pos : begin) * s->by, g };
            begin = pos + 1;
            pos += s->r.step + __builtin_add_overflow(f, s->r.delta, &f);
        }
        int all = 1;
        for (int j = 1; j < k; j++)
            all &= same_columns(c[j], c[0]);
        if (m.at >= m.end)
            return NULL;
        if (all && filled == k && same_columns(c[0], was)) {    /* still in EAX */
            make_store(&m, to > 2 ? 4 : k * to, i * to);
            continue;
        }
        filled = all ? k : 0;
#ifdef __i686__
        if (to <= 2)
            filled = 0;                 /* only a part of it */
#endif
        int a = c[0].at, b = a;
        for (int j = 0; j < k; j++) {
            a = imin(a, c[j].at);
            b = imax(b, c[j].at + (c[j].n - 1) * from);
        }
        make_reach(&m, imax(a - 2, m.low), b);
        if (to == 1)
            make8(&m, c, k, i);
        else if (to == 2)
            make16(&m, c, k, i * 2);
        else {
            if (!make_wide(&m, c[0]))
                return NULL;
            make_store(&m, 4, i * to);
        }
        was = c[k - 1];
    }
    if (m.at >= m.end)
        return NULL;
    *m.at++ = 0xC3;
    row_code_at = ((unsigned)(m.at - row_code) + 15) & ~15u;
    return code;
}

static int same_spec(const struct row_spec *a, const struct row_spec *b)
{
    const dword_ *p = (const dword_ *)a, *q = (const dword_ *)b;
    for (unsigned i = 0; i < sizeof *a / 4; i++)
        if (p[i] != q[i])
            return 0;
    return 1;
}

/* The code for the rows of s, of which there are so many. NULL: a loop is as
 * quick, or the code would be too long. */
static const u8 *row_find(const struct row_spec *s, int rows)
{
    for (int i = row_kept_n - 1; i >= 0; i--)
        if (same_spec(&row_kept[i].spec, s))
            return row_kept[i].code;
    if (rows < 3)
        return NULL;
    const u8 *code = NULL;
    if (row_kept_n < (int)(sizeof row_kept / sizeof *row_kept))
        code = row_make(s);
    if (!code && row_kept_n) {          /* all the others go */
        row_kept_n = 0;
        row_code_at = 0;
        code = row_make(s);
    }
    row_kept[row_kept_n].spec = *s;
    row_kept[row_kept_n++].code = code;
    return code;
}

static inline void row_run(const u8 *code, u8 *q, const u8 *p, const u32 *table)
{
    u32 a, b;
    __asm__ volatile("call *%%eax"
                     : "=a"(a), "=b"(b), "+S"(p), "+D"(q)
                     : "0"(code), "1"(0), "c"(table), "d"(0xFFFFFF)
                     : "cc", "memory");
}
