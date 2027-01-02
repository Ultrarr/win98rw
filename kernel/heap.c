/* SPDX-License-Identifier: GPL-2.0-or-later
 * Kernel heap (_HeapAllocate for VxDs, and the kernel's own tables).
 *
 * Small blocks come from power-of-two size classes (16 to 2048 bytes)
 * carved out of single frames; larger blocks get their own run of frames.
 * Every block has a 16-byte header in front of it. */
#include "kernel.h"

#define HDR 16u
#define NCLASS 8                    /* 16 << 7 = 2048 */
#define MAGIC 0x48656170u           /* 'Heap' */

struct hdr {
    u32 magic;
    u32 size;                       /* bytes the caller asked for */
    u32 cls;                        /* size class, or NCLASS for a frame run */
    u32 pages;                      /* frames of a run */
};

_Static_assert(sizeof(struct hdr) == HDR, "heap block header");

static void *freelist[NCLASS];
static u32 used_bytes;

static u32 class_of(u32 n)
{
    u32 c = 0;
    while ((16u << c) < n + HDR)
        c++;
    return c;
}

void *heap_alloc(u32 n, int zero)
{
    struct hdr *h;
    if (!n)
        n = 1;
    u32 c = class_of(n);
    if (c >= NCLASS) {
        u32 pages = PAGES(n + HDR);
        u32 phys = frame_alloc_contig(pages);
        if (!phys)
            return 0;
        h = P2V(phys);
        h->pages = pages;
    } else {
        if (!freelist[c]) {
            u32 phys = frame_alloc();
            if (!phys)
                return 0;
            u8 *page = P2V(phys);
            u32 sz = 16u << c;
            for (u32 o = 0; o + sz <= 4096; o += sz) {
                *(void **)(page + o) = freelist[c];
                freelist[c] = page + o;
            }
        }
        h = freelist[c];
        freelist[c] = *(void **)h;
        h->pages = 0;
    }
    h->magic = MAGIC;
    h->size = n;
    h->cls = c < NCLASS ? c : NCLASS;
    used_bytes += n;
    if (zero)
        memset(h + 1, 0, n);
    return h + 1;
}

static struct hdr *hdr_of(void *p)
{
    if (!p || ((uptr)p & 15) || (uptr)p < KBASE)
        return 0;
    struct hdr *h = (struct hdr *)p - 1;
    return h->magic == MAGIC ? h : 0;
}

int heap_free(void *p)
{
    struct hdr *h = hdr_of(p);
    if (!h)
        return 0;
    h->magic = 0;
    used_bytes -= h->size;
    if (h->cls == NCLASS) {
        frame_free_contig(V2P(h), h->pages);
    } else {
        *(void **)h = freelist[h->cls];
        freelist[h->cls] = h;
    }
    return 1;
}

u32 heap_size(void *p)
{
    struct hdr *h = hdr_of(p);
    return h ? h->size : 0;
}

void *heap_realloc(void *p, u32 n, int zero)
{
    struct hdr *h = hdr_of(p);
    if (!h)
        return 0;
    u32 old = h->size;
    u32 room = h->cls == NCLASS ? h->pages * 4096 - HDR : (16u << h->cls) - HDR;
    if (n && n <= room) {
        if (zero && n > old)
            memset((u8 *)p + old, 0, n - old);
        used_bytes += n - old;
        h->size = n;
        return p;
    }
    void *q = heap_alloc(n, zero);
    if (!q)
        return 0;
    memcpy(q, p, old < n ? old : n);
    heap_free(p);
    return q;
}

INIT u32 heap_used(void) { return used_bytes; }
