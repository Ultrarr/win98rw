/* The rectangular video memory heaps of a display driver (S3MM.DRV):
 * surfaces lie side by side in them, where Windows 98 SE puts them.
 * The rules, seen with VMPROBE /R on SE: docs/cleanroom/ddhal.md,
 * "Rectangular heaps".
 *
 * A heap is a tree. A free rectangle that is larger than a request is
 * cut in two, across its full width or height, and once more if the part
 * with the surface is still too large. The first part of a cut has the
 * surface, the second one is free.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rectheap.h"

enum { LEAF, ACROSS, DOWN };            /* ACROSS: the parts lie side by side; DOWN: one below the other */

struct rnode {
    DWORD x, y, w, h;                   /* bytes, rows */
    int cut;
    int free;                           /* a leaf without a surface */
    DWORD seq;                          /* when it became free: the oldest goes first among equals */
    int part[2];
    int heap;
    int up;                             /* the node this is a part of, -1: none. In the unused list: the next */
};

static struct rnode node0[32], *nodes = node0;
static int nnodes, max_nodes = 32, unused = -1;
static DWORD next_seq;

void rect_reset(void)
{
    nnodes = 0;
    unused = -1;
    next_seq = 0;
}

/* n nodes more can be taken after this */
static int room(int n)
{
    for (int i = unused; i >= 0 && n; i = nodes[i].up)
        n--;
    if (nnodes + n <= max_nodes)
        return 1;
    struct rnode *p = HeapAlloc(GetProcessHeap(), 0, (DWORD)max_nodes * 2 * sizeof *p);
    if (!p)
        return 0;
    memcpy(p, nodes, (DWORD)nnodes * sizeof *p);
    if (nodes != node0)
        HeapFree(GetProcessHeap(), 0, nodes);
    nodes = p;
    max_nodes *= 2;
    return 1;
}

static int take(DWORD x, DWORD y, DWORD w, DWORD h, int heap, int up)
{
    int i = unused;
    if (i >= 0)
        unused = nodes[i].up;
    else
        i = nnodes++;
    nodes[i] = (struct rnode){ x, y, w, h, LEAF, 0, 0, { -1, -1 }, heap, up };
    return i;
}

static void give(int i)
{
    nodes[i].cut = LEAF;
    nodes[i].free = 0;
    nodes[i].w = 0;                     /* no leaf of any heap */
    nodes[i].up = unused;
    unused = i;
}

static void set_free(int i)
{
    nodes[i].free = 1;
    nodes[i].seq = next_seq++;
}

int rect_heap(int heap, DWORD width, DWORD height)
{
    if (!width || !height || !room(1))
        return 0;
    set_free(take(0, 0, width, height, heap, -1));
    return 1;
}

/* The first part, of the given width or height; the rest is free. */
static int cut(int i, int how, DWORD size)
{
    struct rnode n = nodes[i];
    int a, b;
    if (how == ACROSS) {
        a = take(n.x, n.y, size, n.h, n.heap, i);
        b = take(n.x + size, n.y, n.w - size, n.h, n.heap, i);
    } else {
        a = take(n.x, n.y, n.w, size, n.heap, i);
        b = take(n.x, n.y + size, n.w, n.h - size, n.heap, i);
    }
    nodes[i].cut = how;
    nodes[i].part[0] = a;
    nodes[i].part[1] = b;
    set_free(b);
    return a;
}

/* The narrowest free rectangle that holds the request, the lowest of
 * those, the one free for the longest time of those. */
int rect_alloc(int heap, DWORD width, DWORD height, DWORD *x, DWORD *y)
{
    if (!width || !height || width > ~0u - (RECT_GRAIN - 1) || !room(4))
        return 0;
    width = (width + RECT_GRAIN - 1) & ~(DWORD)(RECT_GRAIN - 1);
    int i = -1;
    for (int k = 0; k < nnodes; k++) {
        const struct rnode *n = &nodes[k], *m = &nodes[i < 0 ? k : i];
        if (n->free && n->heap == heap && n->w >= width && n->h >= height &&
            (i < 0 || n->w < m->w || (n->w == m->w && (n->h < m->h || (n->h == m->h && n->seq < m->seq)))))
            i = k;
    }
    if (i < 0)
        return 0;
    nodes[i].free = 0;
    DWORD right = nodes[i].w - width, below = nodes[i].h - height;
    if (below < RECT_REST)
        below = 0;
    height = nodes[i].h - below;
    if (right > below)
        i = cut(i, ACROSS, width);
    if (below)
        i = cut(i, DOWN, height);
    if (right && right <= below)
        i = cut(i, ACROSS, width);
    *x = nodes[i].x;
    *y = nodes[i].y;
    return 1;
}

/* i has just become free: it joins the other part of its cut if that is
 * free too. If not, and it is a second part, it joins what lies next to
 * it in the same direction, the second part of an older cut. The free
 * neighbour before it, or a second part that stays free when the older
 * one is released, do not join on SE either. */
static void join(int i)
{
    for (int up; (up = nodes[i].up) >= 0;) {
        int how = nodes[up].cut, first = nodes[up].part[0], second = nodes[up].part[1];
        if (nodes[i == first ? second : first].free) {
            give(first);
            give(second);
            nodes[up].cut = LEAF;
            i = up;
            continue;
        }
        int q = i;
        while (nodes[q].up >= 0 && nodes[nodes[q].up].cut == how && nodes[nodes[q].up].part[1] == q)
            q = nodes[q].up;
        up = nodes[q].up;
        if (q == i || up < 0 || nodes[up].cut != how || !nodes[nodes[up].part[1]].free)
            break;
        /* the last rectangle within q grows by next, and q takes the place of the cut between them */
        int next = nodes[up].part[1];
        for (int k = i;; k = nodes[k].up) {
            if (how == ACROSS)
                nodes[k].w += nodes[next].w;
            else
                nodes[k].h += nodes[next].h;
            if (k == q)
                break;
        }
        int over = nodes[up].up;
        nodes[q].up = over;
        if (over >= 0)
            nodes[over].part[nodes[over].part[1] == up] = q;
        give(next);
        give(up);
    }
    set_free(i);
}

void rect_free(int heap, DWORD x, DWORD y)
{
    for (int i = 0; i < nnodes; i++)
        if (nodes[i].w && nodes[i].cut == LEAF && !nodes[i].free && nodes[i].heap == heap && nodes[i].x == x &&
            nodes[i].y == y) {
            join(i);
            return;
        }
}

DWORD rect_free_bytes(void)
{
    DWORD n = 0;
    for (int i = 0; i < nnodes; i++)
        if (nodes[i].free)
            n += nodes[i].w * nodes[i].h;
    return n;
}
