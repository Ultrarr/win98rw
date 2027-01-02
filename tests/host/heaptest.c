/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Exercise the kernel heap with physical addresses relative to a small
 * array. Frame zero is the allocator's failure result. */
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define KERNEL_H
#define INIT
typedef uint8_t u8;
typedef uint32_t u32;
typedef uintptr_t uptr;
#define PAGES(bytes) (((bytes) + 4095) / 4096)
#define KBASE ((uptr)memory)
#define P2V(p) ((void *)(memory + (p)))
#define V2P(p) ((u32)((uptr)(p) - KBASE))

enum { FRAMES = 16 };
static _Alignas(4096) u8 memory[FRAMES * 4096];
static u32 next_frame, live, request, fail_at;

static u32 take(u32 n)
{
    assert(n && next_frame + n <= FRAMES);
    if (++request == fail_at)
        return 0;
    u32 phys = next_frame * 4096;
    next_frame += n;
    return phys;
}

static u32 frame_alloc(void) { return take(1); }

static u32 frame_alloc_contig(u32 n)
{
    u32 phys = take(n);
    if (phys)
        live |= ((1u << n) - 1) << (phys / 4096);
    return phys;
}

static void frame_free_contig(u32 phys, u32 n)
{
    assert(!(phys % 4096) && n && phys / 4096 + n <= next_frame);
    u32 mask = ((1u << n) - 1) << (phys / 4096);
    assert((live & mask) == mask);
    live &= ~mask;
}

#include "../../kernel/heap.c"

static void check_bytes(const u8 *p, u32 n, u8 value)
{
    for (u32 i = 0; i < n; i++)
        assert(p[i] == value);
}

/* Start with empty size classes on each run. Small freed blocks stay
 * in the heap. Runs of whole frames must all go back to the system. */
static void grow(u32 fail)
{
    static const u32 sizes[] = { 1, 16, 17, 49, 113, 241, 497, 1009, 2032, 2033, 4080, 4081, 9000 };
    assert(!heap_used() && !live);
    memset(freelist, 0, sizeof freelist);
    memset(memory, 0xCC, sizeof memory);
    next_frame = 1;
    request = 0;
    fail_at = fail;
    u8 *p = NULL;
    u32 old = 0;
    for (u32 i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        u32 n = sizes[i], before = live;
        u8 *q = p ? heap_realloc(p, n, 1) : heap_alloc(n, 1);
        if (!q) {
            assert(fail && request == fail && live == before);
            assert(heap_used() == old && heap_size(p) == old);
            check_bytes(p, old, 0x55);
            if (p)
                assert(heap_free(p));
            assert(!heap_used() && !live);
            return;
        }
        assert(!((uptr)q & 15) && heap_size(q) == n && heap_used() == n);
        check_bytes(q, old, 0x55);
        check_bytes(q + old, n - old, 0);
        memset(q, 0x55, n);
        p = q;
        old = n;
    }
    assert(!fail && heap_realloc(p, 7, 0) == p && heap_used() == 7);
    check_bytes(p, 7, 0x55);
    assert(heap_free(p) && !live && !heap_used());
}

int main(void)
{
    grow(0);
    u32 requests = request;
    for (u32 i = 1; i <= requests; i++)
        grow(i);

    /* Fill one page exactly, refuse a second and reuse a freed block. */
    fail_at = 0;
    u8 *a = heap_alloc(2032, 0), *b = heap_alloc(2032, 0);
    assert(a && b && a != b && heap_used() == 4064);
    memset(a, 1, 2032);
    memset(b, 2, 2032);
    fail_at = request + 1;
    assert(!heap_alloc(2032, 0) && request == fail_at && heap_used() == 4064);
    check_bytes(a, 2032, 1);
    check_bytes(b, 2032, 2);
    assert(heap_free(a) && !heap_free(a));
    assert(heap_alloc(2032, 1) == a);
    check_bytes(a, 2032, 0);
    check_bytes(b, 2032, 2);
    assert(heap_free(b) && heap_free(a) && !heap_used());
    printf("heaptest: size classes, reuse and %u frame allocation failures: PASS\n", requests + 1);
    return 0;
}
