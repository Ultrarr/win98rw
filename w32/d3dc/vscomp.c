/* D3D8/D3D9 core: a parsed vertex shader (vsparse.c) to steps, each a loop
 * over the vertices with its addresses worked out (vs.h). That is done once,
 * for the registers and constants of the device: what is left for a draw is
 * going from step to step.
 *
 * What only depends on constants goes to a list of its own, done once in a
 * draw: constants in another order or with the sign changed, and outputs that
 * are the same for all vertices.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vs.h"

struct comp {
    struct dc_vs *vs;
    struct vs_run *R;
    const struct vs_consts *c;
    const struct vs_ins *in;
    struct list { struct vs_step *s; DWORD max; int n; } each, once;
    int nk;                     /* R->k that are taken */
    int straight, failed;
};

/* a source: where its components are, and whether every vertex has its own */
struct arg {
    const float *c[4];
    int each;
};

static struct vs_step *add(struct comp *m, struct list *l, int kind)
{
    static struct vs_step nowhere;
    if (!grow((void **)&l->s, &l->max, (DWORD)l->n + 1, sizeof *l->s, (DWORD)l->n)) {
        m->failed = 1;
        return &nowhere;
    }
    struct vs_step *s = &l->s[l->n++];
    memset(s, 0, sizeof *s);
    s->kind = (BYTE)kind;
    s->in = m->in;
    return s;
}

static void loop(struct comp *m, struct list *l, int what, int each, float *o, const float *x, const float *y, const float *z)
{
    struct vs_step *s = add(m, l, S_LOOP);
    s->f = vs_loops->f[what][each];
    s->o = o;
    s->x = x;
    s->y = y;
    s->z = z;
}

static int ordered(const struct arg *a)
{
    const int d = a->each ? VS_LANES : 1;
    return a->c[1] == a->c[0] + d && a->c[2] == a->c[0] + 2 * d && a->c[3] == a->c[0] + 3 * d;
}

enum { ANY, IN_ORDER, EACH, EACH_IN_ORDER, COPY };      /* what an instruction can do with a source */

/* Source s, or the register row after it, for the components in need. What
 * the loops cannot take as it is goes to tmp first. */
static void source(struct comp *m, const struct vs_src *s, int row, int need, int form, vs_reg tmp, struct arg *a)
{
    struct vs_run *R = m->R;
    const int reg = s->reg + row, own = s->reg < R_OWN && reg < R_OWN;
    static const float zero[4];
    a->each = own || s->rel;
    if (!a->each) {
        const float *k = reg >= R_CONST && reg < R_END ? m->c->f[reg - R_CONST] : zero;
        for (int c = 0; c < 4; c++)
            a->c[c] = k + s->swz[c];
        if (s->mod || (form != ANY && !ordered(a))) {
            /* changed once in a draw, if there is a place */
            struct list *l = m->nk < VS_CHANGED ? &m->once : &m->each;
            struct vs_step *t = add(m, l, S_CONST);
            t->o = l == &m->once ? R->k[m->nk++] : tmp[0];
            t->x = k;
            t->s = s;
            for (int c = 0; c < 4; c++)
                a->c[c] = t->o + c;
        }
        if (form < EACH)
            return;
        for (int c = 0; c < 4; c++) {
            if (need & (1 << c))
                loop(m, &m->each, L_MOV, 0, tmp[c], a->c[c], NULL, NULL);
            a->c[c] = tmp[c];
        }
        a->each = 1;
        return;
    }
    if (s->rel) {                       /* made in order and with its sign */
        struct vs_step *t = add(m, &m->each, S_FETCH);
        t->o = tmp[0];
        t->s = s;
        t->reg = (short)(reg - R_CONST);
        t->need = (BYTE)need;
        for (int c = 0; c < 4; c++)
            a->c[c] = tmp[c];
        return;
    }
    for (int c = 0; c < 4; c++)
        a->c[c] = R->r[reg][s->swz[c]];
    if (!s->mod && (form == ANY || form == EACH || (form != COPY && ordered(a))))
        return;
    for (int c = 0; c < 4; c++) {
        if (need & (1 << c))
            loop(m, &m->each, s->mod == 0 ? L_MOV : s->mod == 1 ? L_NEG : s->mod == 2 ? L_ABS : L_NEGABS, 1, tmp[c], a->c[c],
                 NULL, NULL);
        a->c[c] = tmp[c];
    }
}

/* does a component of the result change one that a later component still
 * needs of the same register? */
static int in_its_way(const struct vs_ins *in, const vs_reg o, const struct arg *a)
{
    for (int c = 1; c < 4; c++) {
        if (!(in->mask & (1 << c)) || a->c[c] < o[0] || a->c[c] >= o[4])
            continue;
        const int from = (int)(a->c[c] - o[0]) / VS_LANES;
        if (from < c && (in->mask & (1 << from)))
            return 1;
    }
    return 0;
}

/* one value to the other components of the mask */
static void splat(struct comp *m, vs_reg o, const float *from)
{
    for (int c = 0; c < 4; c++)
        if ((m->in->mask & (1 << c)) && o[c] != from)
            loop(m, &m->each, L_MOV, 1, o[c], from, NULL, NULL);
}

/* the dot product of x and the source s, or the row after it */
static void dot(struct comp *m, int what, float *o, const struct arg *x, const struct vs_src *s, int row, int need)
{
    struct arg y;
    if (s->rel && !s->mod && *(const DWORD *)s->swz == 0x03020100) {    /* often the same for all vertices */
        struct vs_step *t = add(m, &m->each, S_DOT);
        t->f = NULL;
        t->o = o;
        t->x = x->c[0];
        t->y = m->R->tmp[1][0];
        t->s = s;
        t->reg = (short)(s->reg + row - R_CONST);
        t->need = (BYTE)need;
        t->what = (BYTE)what;
        return;
    }
    source(m, s, row, need, IN_ORDER, m->R->tmp[1], &y);
    loop(m, &m->each, what, y.each, o, x->c[0], y.c[0], NULL);
}

static void swap(struct arg *a, struct arg *b)
{
    struct arg t = *a;
    *a = *b;
    *b = t;
}

/* an instruction whose components are worked out one by one */
static void by_component(struct comp *m, int what)
{
    const struct vs_ins *in = m->in;
    struct vs_run *R = m->R;
    struct list *l = &m->each;
    struct arg a[3];
    float (*o)[VS_LANES] = R->r[in->dst], (*to)[VS_LANES] = o;
    const int na = in->nfetch, mask = in->mask;
    struct vs_src turned;
    const struct vs_src *s1 = &in->s[1];        /* the steps point to it */
    if ((what == L_ADD || what == L_SUB) && s1->mod == 1 && s1->reg < R_OWN) {
        what = what == L_ADD ? L_SUB : L_ADD;
        turned = *s1;
        turned.mod = 0;
        s1 = &turned;
    }
    /* a loop has a constant in second place only */
    for (int k = 0; k < na; k++)
        source(m, k == 1 ? s1 : &in->s[k], 0, mask, ANY, R->tmp[k], &a[k]);
    if (what == L_MOV) {
        if (!a[0].each && m->straight && in->dst >= R_OUT && in->dst < R_OWN && !(m->vs->out_twice & (1u << (in->dst - R_OUT)))) {
            l = &m->once;
            m->vs->out_same |= 1u << (in->dst - R_OUT);
        }
        a[1] = a[0];
    } else if (!a[0].each) {
        if (a[1].each && (what == L_SUB || (what != L_SLT && what != L_SGE))) {
            swap(&a[0], &a[1]);
            what = what == L_SUB ? L_RSUB : what;
        } else {
            source(m, &in->s[0], 0, mask, EACH, R->tmp[0], &a[0]);
        }
    }
    if (na < 3)
        a[2] = a[1];
    else if (!a[2].each)
        what = L_MADC;
    if (in_its_way(in, o, &a[0]) || in_its_way(in, o, &a[1]) || in_its_way(in, o, &a[2]))
        to = R->tmp[3];
    for (int c = 0; c < 4; c++)
        if ((mask & (1 << c)) && !(what == L_MOV && to[c] == a[0].c[c]))
            loop(m, l, what, a[1].each, to[c], a[0].c[c], a[1].c[c], a[2].c[c]);
    for (int c = 0; c < 4 && to != o; c++)
        if (mask & (1 << c))
            loop(m, l, L_MOV, 1, o[c], to[c], NULL, NULL);
}

static void instruction(struct comp *m)
{
    const struct vs_ins *in = m->in;
    struct vs_run *R = m->R;
    const int mask = in->mask, op = in->op;
    struct arg a[3];
    if (in->dst == DST_A0) {
        source(m, &in->s[0], 0, 15, EACH, R->tmp[0], &a[0]);
        for (int c = 0; c < 4; c++) {
            if (!(mask & (1 << c)))
                continue;
            struct vs_step *t = add(m, &m->each, S_ADDRESS);
            t->x = a[0].c[c];
            t->what = (BYTE)c;
        }
        return;
    }
    if (!mask)
        return;
    float (*o)[VS_LANES] = R->r[in->dst];
    float *first = o[__builtin_ctz((unsigned)mask)];
    switch (op) {
    case OP_MOV: case OP_MOVA: by_component(m, L_MOV); break;
    case OP_ADD: by_component(m, L_ADD); break;
    case OP_SUB: by_component(m, L_SUB); break;
    case OP_MUL: by_component(m, L_MUL); break;
    case OP_MAD: by_component(m, L_MAD); break;
    case OP_MIN: by_component(m, L_MIN); break;
    case OP_MAX: by_component(m, L_MAX); break;
    case OP_SLT: by_component(m, L_SLT); break;
    case OP_SGE: by_component(m, L_SGE); break;
    case OP_RCP: case OP_RSQ:
        source(m, &in->s[0], 0, 8, EACH, R->tmp[0], &a[0]);
        loop(m, &m->each, op == OP_RCP ? L_RCP : L_RSQ, 1, first, a[0].c[3], NULL, NULL);
        splat(m, o, first);
        break;
    case OP_DP3: case OP_DP4: {
        /* the source that is a constant for all goes second */
        const int turn = in->s[0].reg >= R_OWN && in->s[1].reg < R_OWN;
        source(m, &in->s[turn], 0, in->need, EACH_IN_ORDER, R->tmp[0], &a[0]);
        dot(m, op == OP_DP4 ? L_DP4 : L_DP3, first, &a[0], &in->s[!turn], 0, in->need);
        splat(m, o, first);
        break;
    }
    case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2: {
        const int rows = op == OP_M4x4 || op == OP_M3x4 ? 4 : op == OP_M3x2 ? 2 : 3;
        static const float zero;
        /* every row needs all of the vector */
        source(m, &in->s[0], 0, in->need, in->s[0].reg == in->dst ? COPY : EACH_IN_ORDER, R->tmp[0], &a[0]);
        for (int c = 0; c < 4; c++) {
            if (!(mask & (1 << c)))
                continue;
            if (c < rows)
                dot(m, op == OP_M4x4 || op == OP_M4x3 ? L_DP4 : L_DP3, o[c], &a[0], &in->s[1], c, in->need);
            else
                loop(m, &m->each, L_MOV, 0, o[c], &zero, NULL, NULL);
        }
        break;
    }
    case OP_DST: case OP_LRP: case OP_CRS: case OP_NRM: case OP_ABS: case OP_FRC: {
        /* of several steps: the result is put in place when it is complete */
        static const float one = 1.0f, zero;
        float (*t)[VS_LANES] = R->tmp[3];
        struct list *l = &m->each;
        for (int k = 0; k < in->nfetch; k++)
            source(m, &in->s[k], 0, 15, op == OP_NRM ? EACH_IN_ORDER : EACH, R->tmp[k], &a[k]);
        const float *const *x = a[0].c, *const *y = a[1].c, *const *z = a[2].c;
        float *length = R->tmp[2][0];
        if (op == OP_NRM) {
            loop(m, l, L_DP3, 1, length, x[0], x[0], NULL);
            loop(m, l, L_RSQ, 1, length, length, NULL, NULL);
        }
        for (int c = 0; c < 4; c++) {
            if (!(mask & (1 << c)))
                continue;
            if (op == OP_ABS || op == OP_FRC) {
                loop(m, l, op == OP_ABS ? L_ABS : L_FRC, 1, t[c], x[c], NULL, NULL);
            } else if (op == OP_NRM) {
                loop(m, l, L_MUL, 1, t[c], x[c], length, NULL);
            } else if (op == OP_LRP) {
                loop(m, l, L_SUB, 1, t[c], y[c], z[c], NULL);
                loop(m, l, L_MAD, 1, t[c], x[c], t[c], z[c]);
            } else if (op == OP_DST) {
                if (c == 0)
                    loop(m, l, L_MOV, 0, t[c], &one, NULL, NULL);
                else if (c == 1)
                    loop(m, l, L_MUL, 1, t[c], x[c], y[c], NULL);
                else
                    loop(m, l, L_MOV, 1, t[c], c == 2 ? x[c] : y[c], NULL, NULL);
            } else if (c == 3) {
                loop(m, l, L_MOV, 0, t[c], &zero, NULL, NULL);
            } else {
                const int p = c == 2 ? 0 : c + 1, q = c == 0 ? 2 : c - 1;
                loop(m, l, L_MUL, 1, t[c], x[q], y[p], NULL);
                loop(m, l, L_NEG, 1, t[c], t[c], NULL, NULL);
                loop(m, l, L_MAD, 1, t[c], x[p], y[q], t[c]);
            }
        }
        for (int c = 0; c < 4; c++)
            if (mask & (1 << c))
                loop(m, l, L_MOV, 1, o[c], t[c], NULL, NULL);
        break;
    }
    default: {                          /* vertex by vertex */
        for (int k = 0; k < in->nfetch; k++)
            source(m, &in->s[k], 0, 15, EACH_IN_ORDER, R->tmp[k], &a[k]);
        struct vs_step *t = add(m, &m->each, op == OP_LIT ? S_LIT : S_ONE);
        t->o = o[0];
        t->x = a[0].c[0];
        t->y = in->nfetch > 1 ? a[1].c[0] : NULL;
        t->z = in->nfetch > 2 ? a[2].c[0] : NULL;
    }
    }
    for (int c = 0; c < 4 && in->sat; c++)
        if (mask & (1 << c))
            loop(m, m->vs->out_same & (in->dst >= R_OUT ? 1u << (in->dst - R_OUT) : 0) ? &m->once : &m->each, L_SAT, 1, o[c], o[c],
                 NULL, NULL);
}

static int is_flow(int op)
{
    switch (op) {
    case OP_NOP: case OP_LABEL: case OP_ENDIF: case OP_IF: case OP_IFC: case OP_BREAKC: case OP_BREAK: case OP_ELSE:
    case OP_REP: case OP_LOOP: case OP_ENDLOOP: case OP_ENDREP: case OP_CALLNZ: case OP_CALL: case OP_RET:
        return 1;
    }
    return 0;
}

int vs_compile(struct dc_vs *vs, struct vs_run *R, const struct vs_consts *c)
{
    struct comp m;
    DWORD written = 0;
    memset(&m, 0, sizeof m);
    m.vs = vs;
    m.R = R;
    m.c = c;
    m.straight = 1;
    vs->out_same = vs->out_twice = 0;
    for (int i = 0; i < vs->nins; i++) {
        const struct vs_ins *in = &vs->ins[i];
        if (is_flow(in->op) && in->op != OP_NOP) {
            m.straight = 0;
        } else if (in->dst >= R_OUT && in->dst < R_OWN) {
            const DWORD bit = 1u << (in->dst - R_OUT);
            vs->out_twice |= written & bit;
            written |= bit;
        }
    }
    vs->straight = m.straight;
    vs->addressed = 0;
    for (int i = 0; i < vs->nins; i++) {
        struct vs_ins *in = &vs->ins[i];
        m.in = in;
        in->step = m.each.n;
        for (int k = 0; k < 3; k++)
            vs->addressed |= in->s[k].rel == 1;
        if (!is_flow(in->op))
            instruction(&m);
        in->steps = m.each.n - in->step;
    }
    /* one that ends the list */
    add(&m, &m.each, S_END);
    add(&m, &m.once, S_END);
    vs_uncompile(vs);
    if (m.failed) {
        mem_free(m.each.s);
        mem_free(m.once.s);
        return 0;
    }
    vs->each = m.each.s;
    vs->once = m.once.s;
    vs->for_run = R;
    return 1;
}

void vs_uncompile(struct dc_vs *vs)
{
    mem_free(vs->each);
    mem_free(vs->once);
    vs->each = vs->once = NULL;
    vs->for_run = NULL;
}
