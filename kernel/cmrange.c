/* SPDX-License-Identifier: GPL-2.0-or-later
 * CONFIGMG's range lists: sets of numbers (addresses, ports) that drivers
 * and arbitrators build, combine and search (services 24h-2Eh, 56h, 62h
 * and 63h). A list is kept in order, and ranges that meet are one, as on
 * Windows 98 SE.
 * Specification: docs/cleanroom/configmg.md, section 6. */
#include "cmint.h"

static struct rlist *lists;         /* all, to tell a handle from any other number */

static struct rlist *rl_of(u32 h)
{
    for (struct rlist *l = lists; l; l = l->next)
        if ((u32)l == h)
            return l;
    return NULL;
}

struct rlist *cm_rl_new(void)
{
    struct rlist *l = heap_alloc(sizeof *l, 1);
    if (l) {
        l->next = lists;
        lists = l;
    }
    return l;
}

static void empty(struct rlist *l)
{
    for (struct range *r = l->first, *n; r; r = n) {
        n = r->next;
        heap_free(r);
    }
    l->first = NULL;
}

void cm_rl_free(struct rlist *l)
{
    struct rlist **p = &lists;
    while (*p && *p != l)
        p = &(*p)->next;
    if (*p)
        *p = l->next;
    empty(l);
    heap_free(l);
}

int cm_rl_add(struct rlist *l, u32 a, u32 b)
{
    struct range **p = &l->first, *r;
    while (*p && a && (*p)->b < a - 1)
        p = &(*p)->next;
    r = *p;
    if (!r || (b != ~0u && r->a > b + 1)) {     /* meets none */
        struct range *n = heap_alloc(sizeof *n, 0);
        if (!n)
            return 0;
        *n = (struct range){ r, a, b };
        *p = n;
        return 1;
    }
    if (a < r->a)
        r->a = a;
    if (b > r->b)
        r->b = b;
    while (r->next && (r->b == ~0u || r->next->a <= r->b + 1)) {
        struct range *n = r->next;
        if (n->b > r->b)
            r->b = n->b;
        r->next = n->next;
        heap_free(n);
    }
    return 1;
}

static int rl_delete(struct rlist *l, u32 a, u32 b)
{
    for (struct range **p = &l->first; *p;) {
        struct range *r = *p;
        if (r->b < a || r->a > b) {
            p = &r->next;
        } else if (r->a < a && r->b > b) {      /* a hole */
            struct range *n = heap_alloc(sizeof *n, 0);
            if (!n)
                return 0;
            *n = (struct range){ r->next, b + 1, r->b };
            r->b = a - 1;
            r->next = n;
            return 1;
        } else if (r->a < a) {
            r->b = a - 1;
            p = &r->next;
        } else if (r->b > b) {
            r->a = b + 1;
            p = &r->next;
        } else {
            *p = r->next;
            heap_free(r);
        }
    }
    return 1;
}

static const struct range *hit(const struct rlist *l, u32 a, u32 b)
{
    for (const struct range *r = l->first; r; r = r->next)
        if (r->a <= b && r->b >= a)
            return r;
    return NULL;
}

int cm_rl_find(const struct rlist *l, u32 from, u32 to, u32 n, u32 mask, u32 *out)
{
    u32 a = from;
    if (!n)
        return 0;
    for (;;) {
        u32 up = (a + ~mask) & mask;            /* the next aligned value */
        if (up < a || up > to || to - up < n - 1)
            return 0;
        const struct range *r = hit(l, up, up + (n - 1));
        if (!r) {
            *out = up;
            return 1;
        }
        if (r->b == ~0u)
            return 0;
        a = r->b + 1;
    }
}

/* ------------------------------------------------------------ services */

u32 cm_create_range_list(u32 *out, u32 fl)
{
    if (!out) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    struct rlist *l = cm_rl_new();
    if (!l) return CR_OUT_OF_MEMORY;
    *out = (u32)l;
    return CR_SUCCESS;
}

u32 cm_free_range_list(u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (fl) return CR_INVALID_FLAG;
    cm_rl_free(l);
    return CR_SUCCESS;
}

/* flags bit 0: only when no value of the range is there yet */
u32 cm_add_range(u32 a, u32 b, u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (fl > 1) return CR_INVALID_FLAG;
    if (a > b) return CR_INVALID_RANGE;
    if (fl && hit(l, a, b)) return CR_FAILURE;
    return cm_rl_add(l, a, b) ? CR_SUCCESS : CR_OUT_OF_MEMORY;
}

u32 cm_delete_range(u32 a, u32 b, u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (fl) return CR_INVALID_FLAG;
    if (a > b) return CR_INVALID_RANGE;
    return rl_delete(l, a, b) ? CR_SUCCESS : CR_OUT_OF_MEMORY;
}

u32 cm_test_range(u32 a, u32 b, u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (fl) return CR_INVALID_FLAG;
    if (a > b) return CR_INVALID_RANGE;
    return hit(l, a, b) ? CR_FAILURE : CR_SUCCESS;
}

/* The result replaces what `to` held; it may be one of the sources. */
static u32 put(struct rlist *to, struct rlist *t, int ok)
{
    if (ok) {
        struct range *r = to->first;
        to->first = t->first;
        t->first = r;
    }
    cm_rl_free(t);
    return ok ? CR_SUCCESS : CR_OUT_OF_MEMORY;
}

static int add_all(struct rlist *t, const struct rlist *l)
{
    int ok = 1;
    for (const struct range *r = l->first; r && ok; r = r->next)
        ok = cm_rl_add(t, r->a, r->b);
    return ok;
}

enum { DUP, INVERT, INTERSECT, MERGE, SUBTRACT };

static u32 combine(int op, u32 h1, u32 h2, u32 hto, u32 max, u32 fl)
{
    struct rlist *l = rl_of(h1), *m = rl_of(h2), *to = rl_of(hto), *t;
    if (!l || !m || !to) return CR_INVALID_RANGE_LIST;
    if (fl) return CR_INVALID_FLAG;
    if (!(t = cm_rl_new())) return CR_OUT_OF_MEMORY;
    int ok = 1;
    if (op == INVERT) {
        ok = cm_rl_add(t, 0, max);
        for (struct range *r = l->first; r && ok; r = r->next)
            ok = rl_delete(t, r->a, r->b);
        return put(to, t, ok);
    }
    if (op == INTERSECT) {
        for (struct range *r = l->first; r; r = r->next)
            for (struct range *q = m->first; q && ok; q = q->next)
                if (q->a <= r->b && q->b >= r->a)
                    ok = cm_rl_add(t, q->a > r->a ? q->a : r->a, q->b < r->b ? q->b : r->b);
        return put(to, t, ok);
    }
    ok = add_all(t, l);
    if (op == MERGE)
        ok = ok && add_all(t, m);
    if (op == SUBTRACT)
        for (struct range *q = m->first; q && ok; q = q->next)
            ok = rl_delete(t, q->a, q->b);
    return put(to, t, ok);
}

u32 cm_dup_range_list(u32 from, u32 to, u32 fl) { return combine(DUP, from, from, to, 0, fl); }
u32 cm_invert_range_list(u32 from, u32 to, u32 max, u32 fl) { return combine(INVERT, from, from, to, max, fl); }
u32 cm_intersect_range_list(u32 a, u32 b, u32 to, u32 fl) { return combine(INTERSECT, a, b, to, 0, fl); }
u32 cm_merge_range_list(u32 a, u32 b, u32 to, u32 fl) { return combine(MERGE, a, b, to, 0, fl); }
u32 cm_subtract_range_list(u32 a, u32 b, u32 to, u32 fl) { return combine(SUBTRACT, a, b, to, 0, fl); }

static u32 give(const struct range *r, u32 *a, u32 *b, u32 *el)
{
    if (!r) return CR_FAILURE;
    if (a) *a = r->a;
    if (b) *b = r->b;
    *el = (u32)r;
    return CR_SUCCESS;
}

u32 cm_first_range(u32 h, u32 *a, u32 *b, u32 *el, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (!el) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    return give(l->first, a, b, el);
}

/* *el is from First_Range or Next_Range */
u32 cm_next_range(u32 *el, u32 *a, u32 *b, u32 fl)
{
    if (!el) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    for (struct rlist *l = lists; l; l = l->next)
        for (struct range *r = l->first; r; r = r->next)
            if ((u32)r == *el)
                return give(r->next, a, b, el);
    return CR_INVALID_RANGE;
}

u32 cm_dump_range_list(u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (fl > 1) return CR_INVALID_FLAG;
    kprintf("configmg: range list %x:", h);
    for (struct range *r = l->first; r; r = r->next)
        kprintf(" %x-%x", r->a, r->b);
    kprintf("\n");
    return CR_SUCCESS;
}

/* Find_Range: the first `len` values from `from` to `end` that are not in
 * the list, on the alignment mask */
u32 cm_find_range(u32 *out, u32 from, u32 len, u32 mask, u32 end, u32 h, u32 fl)
{
    struct rlist *l = rl_of(h);
    if (!l) return CR_INVALID_RANGE_LIST;
    if (!out) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    return cm_rl_find(l, from, end, len, mask, out) ? CR_SUCCESS : CR_FAILURE;
}
