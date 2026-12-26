/* DDRAW.DLL for win98rw: the HEL, our software driver behind the DDHAL
 * interface (ddrawi.h). It sets modes and flips through GDI32's display
 * driver part (w32/lib/w98disp.h), keeps a heap of the card's memory after
 * the visible page for back buffers and video memory surfaces, and blits
 * with blt.c on the frame buffer and in system memory.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"
#include "rectheap.h"

struct dd_driver hel;
struct dd_driver *ddrv = &hel;
static struct dd_driver *desktop_driver;
static int emulation_asked;             /* by the program (DDCREATE_EMULATIONONLY), not by a driver without a HAL */
DDRAWI_DIRECTDRAW_GBL dd_gbl;
struct w98rw_disp disp;
DDHALMODEINFO dd_mode;
DWORD mode_gen = 1;
int disp_owned;
int driver_desktop;

static W98RW_DISPMODES disp_modes;
static W98RW_DISPINFO disp_info;
static W98RW_DISPSETMODE disp_setmode;
static W98RW_DISPSETSTART disp_setstart;
static W98RW_DISPSETPALETTE disp_setpal;
static W98RW_DISPSETDAC disp_setdac;
static W98RW_DISPUPDATE disp_update;
static W98RW_DISPGAMMA disp_gamma;
static W98RW_DISPPOINTEROFF disp_pointer_off;
static W98RW_DISPPOINTERON disp_pointer_on;

void hel_pointer(const RECT *r) { if (disp_pointer_off) disp_pointer_off(r); }
void hel_pointer_back(void) { if (disp_pointer_on) disp_pointer_on(); }

BOOL dd_screen_gamma(BOOL set, DDGAMMARAMP *ramp)
{
    return (disp.flags & W98RW_DISP_DRIVER) && disp_gamma && disp_gamma(set, ramp);
}

/* DDCAPS2_PRIMARYGAMMA follows the display driver's support in the
 * current mode, whatever HAL serves DirectDraw. Windows 98 SE reports
 * it on the disabled device of an emulation-only object as well. The
 * HEL's 8-bit palette ramp on the built-in desktop is not reported. */
BOOL dd_primary_gamma(void)
{
    return driver_desktop && dd_screen_gamma(FALSE, NULL);
}

#define MAX_MODES 96
static struct w98rw_mode modes[MAX_MODES];
static DDHALMODEINFO mode_info[MAX_MODES];
static int nmodes;
static int native_mode = -1;
static VIDMEM heap_list[MAX_HEAPS + 1];  /* dd_gbl's: the local heaps, then the nonlocal one */
static int nonlocal_index = -1;

/* ------------------------------------------------- the video memory heap */

/* A display driver can describe several heaps (S3MM.DRV: the memory after
 * its reserved area, and the few rows before it). Windows 98 SE uses them
 * all, each allocation in the first heap, in the driver's order, that
 * allows the surface and has the room (docs/cleanroom/ddhal.md, "Several
 * heaps"). Without a driver there is one, after the visible page. */
static struct vheap {
    DWORD start, end;                   /* offsets from disp.fb, modulo 2^32: a heap can lie below the visible page (3dfx) */
    DWORD pitch, width, rows;           /* of a rectangular heap (rectheap.c): the display's, and its own; 0 = linear */
    VIDMEM desc;                        /* its lpHeap, in the place of dwHeight, points here (VidMemFree) */
} vheaps[MAX_HEAPS];
static int nheaps;

/* The blocks of the linear heaps, heap by heap and in address order
 * within one, and those that a driver took from a rectangular one, as many as there are surfaces (Windows 98 fills 4 MiB
 * with 922 surfaces of 64x64 bytes). off is an offset from disp.fb. */
struct vblock {
    DWORD off, size;
    DWORD seq;                          /* when it became free as it is now */
    int used, heap;
    struct surface *owner;
};
static struct vblock block0[64], *blocks = block0;
static int nblocks, max_blocks = 64;
static DWORD free_seq;
#define VRAM_GRAIN 4                    /* sizes and starts, as SE places 33x7 then 1x1 */
#define LEAST_REST 16                   /* a block that would leave less is taken whole, as on SE (VMPROBE /L) */

/* v: n of the driver's heaps, whose addresses are in disp.fb's mapping */
static void set_heaps(const VIDMEM *v, int n)
{
    nheaps = nblocks = 0;
    rect_reset();
    for (int i = 0; i < n && i < MAX_HEAPS; i++) {
        struct vheap *h = &vheaps[nheaps];
        h->desc = v[i];
        h->start = (DWORD)v[i].fpStart - (DWORD)disp.fb;
        if (v[i].dwFlags & VIDMEM_ISRECTANGULAR) {
            h->width = v[i].dwWidth;
            h->rows = v[i].dwHeight;
            h->pitch = (DWORD)disp.pitch;
            h->end = h->start + h->pitch * (h->rows - 1) + h->width;
            h->desc.lpHeap = (LPVMEMHEAP)h;
            if (rect_heap(nheaps, v[i].dwWidth, v[i].dwHeight))
                nheaps++;
        } else {
            h->pitch = h->width = h->rows = 0;
            h->end = (DWORD)v[i].fpEnd + 1 - (DWORD)disp.fb;
            h->desc.lpHeap = (LPVMEMHEAP)h;
            blocks[nblocks++] = (struct vblock){ h->start, h->end - h->start, free_seq++, 0, nheaps++, NULL };
        }
    }
    hel_publish_heaps();
}

/* Drivers index dd_gbl's list (DDHAL32_VidMemAlloc, UpdateNonLocalHeap). */
void hel_publish_heaps(void)
{
    int n = 0;
    while (n < nheaps) {
        heap_list[n] = vheaps[n].desc;
        n++;
    }
    nonlocal_index = -1;
    if (agp_heap()) {
        nonlocal_index = n;
        heap_list[n++] = *agp_heap();
    }
    dd_gbl.vmiData.dwNumHeaps = (DWORD)n;
    dd_gbl.vmiData.pvmList = heap_list;
}

int hel_nonlocal_index(void) { return nonlocal_index; }

static void heap_reset(void)
{
    DWORD start = ((DWORD)(disp.pitch * disp.h) + 4095) & ~4095u;
    VIDMEM v;
    memset(&v, 0, sizeof v);
    v.dwFlags = VIDMEM_ISLINEAR;
    v.fpStart = (FLATPTR)(disp.fb + start);
    v.fpEnd = (FLATPTR)(disp.fb + disp.vram_size - 1);
    set_heaps(&v, disp.vram_size > start);
}

/* a driver's own description of video memory (native.c): the card's
 * memory ends where the last heap after disp.fb does; heaps before
 * disp.fb alone mean that the screen ends it */
void hel_use_heaps(const VIDMEM *v, int n)
{
    set_heaps(v, n);
    disp.vram_size = (DWORD)(disp.pitch * disp.h);
    for (int i = 0; i < nheaps; i++)
        if ((LONG)vheaps[i].start >= 0 && vheaps[i].end > disp.vram_size)
            disp.vram_size = vheaps[i].end;
}

static int more_blocks(void)
{
    if (nblocks < max_blocks)
        return 1;
    if (max_blocks > 0x100000)
        return 0;
    struct vblock *n = HeapAlloc(GetProcessHeap(), 0, (DWORD)max_blocks * 2 * sizeof *n);
    if (!n)
        return 0;
    memcpy(n, blocks, (DWORD)nblocks * sizeof *n);
    if (blocks != block0)
        HeapFree(GetProcessHeap(), 0, blocks);
    blocks = n;
    max_blocks *= 2;
    return 1;
}

/* Best fit within one heap, as Windows 98 SE places surfaces (VMPROBE):
 * the smallest free block that holds the request, the one free for the
 * longest time among equals. What is left of a block that was cut, and
 * a block that grew by a free neighbour, count as free from then on. */
static DWORD vram_alloc(int heap, DWORD size, struct surface *owner)
{
    if (!size || size > ~(DWORD)(VRAM_GRAIN - 1))
        return 0;
    size = (size + VRAM_GRAIN - 1) & ~(DWORD)(VRAM_GRAIN - 1);
    int i = -1;
    for (int k = 0; k < nblocks; k++)
        if (blocks[k].heap == heap && !blocks[k].used && blocks[k].size >= size &&
            (i < 0 || blocks[k].size < blocks[i].size ||
             (blocks[k].size == blocks[i].size && (LONG)(blocks[k].seq - blocks[i].seq) < 0)))
            i = k;
    if (i < 0)
        return 0;
    if (blocks[i].size - size >= LEAST_REST) {
        if (!more_blocks())
            return 0;
        memmove(&blocks[i + 2], &blocks[i + 1], (DWORD)(nblocks - i - 1) * sizeof *blocks);
        nblocks++;
        blocks[i + 1] = (struct vblock){ blocks[i].off + size, blocks[i].size - size, free_seq++, 0, heap, NULL };
        blocks[i].size = size;
    }
    blocks[i].used = 1;
    blocks[i].owner = owner;
    return blocks[i].off;
}

/* A heap names the surfaces that must not go there: ddsCaps on the first
 * pass over all heaps, ddsCapsAlt on the second (DDK). In a rectangular
 * heap surfaces lie side by side: *pitch, the bytes of a row, becomes
 * the heap's. */
DWORD vram_surface(LONG *pitch, DWORD height, DWORD caps, int whole_rows)
{
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < nheaps; i++) {
            const struct vheap *h = &vheaps[i];
            DWORD row = (DWORD)*pitch, x, y;
            if ((caps & (pass ? h->desc.ddsCapsAlt.dwCaps : h->desc.ddsCaps.dwCaps)) || !row)
                continue;
            if (h->pitch) {
                if (row <= h->width && rect_alloc(i, whole_rows ? h->width : row, height, &x, &y)) {
                    *pitch = (LONG)h->pitch;
                    return h->start + y * h->pitch + x;
                }
                continue;
            }
            DWORD off = height > ~0u / row ? 0 : vram_alloc(i, row * height, NULL);
            if (off)
                return off;
        }
    return 0;
}

/* block i + 1 joins block i */
static void merge_next(int i)
{
    blocks[i].size += blocks[i + 1].size;
    nblocks--;
    memmove(&blocks[i + 1], &blocks[i + 2], (DWORD)(nblocks - i - 1) * sizeof *blocks);
}

static int free_pair(int i)
{
    return i >= 0 && i + 1 < nblocks && !blocks[i].used && !blocks[i + 1].used && blocks[i].heap == blocks[i + 1].heap;
}

/* frees the block that holds off (a driver's aligned allocation may
 * start inside its block) */
static void rect_block_free(DWORD off);

static void block_free(DWORD off, struct surface *owner)
{
    for (int i = 0; i < nblocks; i++) {
        if (vheaps[blocks[i].heap].pitch) {
            if (off != blocks[i].off || blocks[i].owner != owner)
                continue;
            nblocks--;
            memmove(&blocks[i], &blocks[i + 1], (DWORD)(nblocks - i) * sizeof *blocks);
            rect_block_free(off);
            return;
        }
        if (off < blocks[i].off || off - blocks[i].off >= blocks[i].size ||
            !blocks[i].used || blocks[i].owner != owner)
            continue;
        blocks[i].used = 0;
        blocks[i].owner = NULL;
        blocks[i].seq = free_seq++;
        if (free_pair(i))
            merge_next(i);
        if (free_pair(i - 1)) {
            blocks[i - 1].seq = blocks[i].seq;
            merge_next(i - 1);
        }
        return;
    }
}

static int in_rect_heap(DWORD off)
{
    for (int i = 0; i < nheaps; i++)
        if (vheaps[i].pitch && off - vheaps[i].start < vheaps[i].end - vheaps[i].start)
            return i;
    return -1;
}

static void rect_block_free(DWORD off)
{
    int i = in_rect_heap(off);
    if (i >= 0)
        rect_free(i, (off - vheaps[i].start) % vheaps[i].pitch, (off - vheaps[i].start) / vheaps[i].pitch);
}

void vram_free(DWORD off)
{
    if (in_rect_heap(off) >= 0)
        rect_block_free(off);
    else
        block_free(off, NULL);
}

/* The owner's block with all of these bytes. The returned pointer may
 * be aligned up within it. */
static struct vblock *block_with(struct surface *owner, FLATPTR p, DWORD size)
{
    DWORD off = (DWORD)p - (DWORD)disp.fb;
    for (int i = 0; i < nblocks; i++)
        if (blocks[i].used && blocks[i].owner == owner && size <= blocks[i].size && off >= blocks[i].off &&
            off - blocks[i].off <= blocks[i].size - size && (off == blocks[i].off || !vheaps[blocks[i].heap].pitch))
            return &blocks[i];
    return NULL;
}

int vram_holds(struct surface *owner, FLATPTR p, DWORD size) { return block_with(owner, p, size) != NULL; }

/* For a chain, transfer each back buffer out of the front's allocations. */
int vram_claim(struct surface *owner, struct surface *s, FLATPTR p, DWORD size)
{
    struct vblock *b = block_with(owner, p, size);
    if (b)
        b->owner = s;
    return b != NULL;
}

/* The driver may have allocated more than just the visible rows.
 * Keep all its blocks with the buffer that DestroySurface will see. */
void vram_swap_owners(struct surface *a, struct surface *b)
{
    for (int i = 0; i < nblocks; i++) {
        if (blocks[i].owner == a)
            blocks[i].owner = b;
        else if (blocks[i].owner == b)
            blocks[i].owner = a;
    }
}

/* A failed CreateSurface or a declined DestroySurface can leave
 * allocations behind. Coalescing does not move earlier busy blocks. */
void vram_discard(struct surface *s)
{
    for (int i = nblocks - 1; i >= 0; i--)
        if (blocks[i].owner == s)
            block_free(blocks[i].off, s);
}

DWORD vram_free_bytes(void)
{
    DWORD n = rect_free_bytes();
    for (int i = 0; i < nblocks; i++)
        if (!blocks[i].used)
            n += blocks[i].size;
    return n;
}

/* The capacity of the heaps, the HEL's or those the native HAL gave
 * DirectDraw (the first byte can be past the visible screen and driver
 * reservations). Windows 98 SE counts the heaps, not the card: with
 * nothing allocated the total equals the free bytes, and both change
 * with the mode (LOSTPROBE). */
DWORD vram_total(void)
{
    DWORD n = 0;
    for (int i = 0; i < nheaps; i++)
        n += vheaps[i].pitch ? vheaps[i].width * vheaps[i].rows : vheaps[i].end - vheaps[i].start;
    return n;
}

/* ----------------------------------- the heap manager for display drivers */

/* A display driver's DirectDraw HAL DLL takes memory for itself from the
 * heaps it described (DDK dmemmgr.h; docs/cleanroom/ddhal.md, "Heap
 * manager"). The driver gets blocks of its heaps, whose VIDMEM's lpHeap
 * points at our vheap. Widths are in bytes; a linear allocation is
 * width x height bytes, one of a rectangular heap has the display's pitch
 * (Banshee's back buffers). */
typedef struct {
    DWORD dwStartAlignment, dwPitchAlignment, dwReserved1, dwReserved2;
} SURFALIGN;

/* the number of the heap that v describes, -1: none of ours */
static int our_heap(const VIDMEM *v)
{
    for (int i = 0; v && i < nheaps; i++)
        if (v->fpStart == vheaps[i].desc.fpStart && !((v->dwFlags ^ vheaps[i].desc.dwFlags) & VIDMEM_ISRECTANGULAR))
            return i;
    return -1;
}

static FLATPTR heap_take(int heap, DWORD size, DWORD align)
{
    if (!size)
        return 0;
    if (align <= VRAM_GRAIN) {          /* every block starts on the grain */
        DWORD off = vram_alloc(heap, size, native_client);
        return off ? (FLATPTR)(disp.fb + off) : 0;
    }
    if (size > ~0u - align)
        return 0;
    DWORD off = vram_alloc(heap, size + align, native_client);
    if (!off)
        return 0;
    DWORD a = (DWORD)(disp.fb + off);
    a = (a + align - 1) / align * align;
    return (FLATPTR)a;
}

static FLATPTR rect_take(int heap, DWORD w, DWORD h)
{
    const struct vheap *v = &vheaps[heap];
    DWORD x, y;
    if (!more_blocks() || !rect_alloc(heap, w, h, &x, &y))
        return 0;
    DWORD off = v->start + y * v->pitch + x;
    blocks[nblocks++] = (struct vblock){ off, h * v->pitch, 0, 1, heap, native_client };
    return (FLATPTR)(disp.fb + off);
}

static void heap_give(const struct vheap *h, FLATPTR p)
{
    DWORD off = (DWORD)((BYTE *)p - disp.fb);
    if (off - h->start < h->end - h->start)
        block_free(off, native_client);
}

EXPORT FLATPTR WINAPI HeapVidMemAllocAligned(LPVIDMEM v, DWORD w, DWORD h, void *alignment, LPLONG pitch)
{
    const SURFALIGN *a = alignment;
    int nonlocal = agp_owns(v), own = nonlocal ? -1 : our_heap(v);
    if ((!nonlocal && own < 0) || !w || !h)
        return 0;
    if (own >= 0 && vheaps[own].pitch) {
        DD_LOCK();
        FLATPTR r = rect_take(own, w, h);
        if (r && pitch)
            *pitch = (LONG)vheaps[own].pitch;
        TRACE("HeapVidMemAllocAligned %lux%lu of rectangular heap %d -> %lx\n", w, h, own, (DWORD)r);
        return r;
    }
    DWORD pa = a && a->dwPitchAlignment ? a->dwPitchAlignment : 1;
    if (w > ~0u - (pa - 1))
        return 0;
    DWORD p = (w + pa - 1) / pa * pa;
    if (h > ~0u / p)
        return 0;
    FLATPTR r;
    {
        DD_LOCK();
        r = nonlocal ? agp_alloc(p * h, a ? a->dwStartAlignment : 0)
                     : heap_take(own, p * h, a ? a->dwStartAlignment : 0);
    }
    if (r && pitch)
        *pitch = (LONG)p;
    TRACE("HeapVidMemAllocAligned %lux%lu -> %lx\n", w, h, (DWORD)r);
    return r;
}

EXPORT void WINAPI VidMemFree(LPVMEMHEAP heap, FLATPTR p)
{
    DD_LOCK();
    if (heap && heap == agp_vmemheap())
        agp_free(p);
    else
        for (int i = 0; i < nheaps; i++)
            if ((void *)heap == (void *)&vheaps[i]) {
                heap_give(&vheaps[i], p);
                break;
            }
}

EXPORT FLATPTR WINAPI DDHAL32_VidMemAlloc(LPDDRAWI_DIRECTDRAW_GBL dd, int n, DWORD w, DWORD h)
{
    if (!dd || n < 0 || (DWORD)n >= dd->vmiData.dwNumHeaps)
        return 0;
    return HeapVidMemAllocAligned(&dd->vmiData.pvmList[n], w, h, NULL, NULL);
}

EXPORT void WINAPI DDHAL32_VidMemFree(LPDDRAWI_DIRECTDRAW_GBL dd, int n, FLATPTR p)
{
    if (!dd || n < 0 || (DWORD)n >= dd->vmiData.dwNumHeaps)
        return;
    const VIDMEM *v = &dd->vmiData.pvmList[n];
    if (agp_owns(v))
        VidMemFree(agp_vmemheap(), p);
    else if (our_heap(v) >= 0)
        VidMemFree((LPVMEMHEAP)&vheaps[our_heap(v)], p);
}

/* ------------------------------------------------------ vertical blank */

static inline BYTE in3da(void)
{
    BYTE v;
    __asm__ volatile("inb %w1, %0" : "=a"(v) : "d"(0x3DA));
    return v;
}

/* A page flip moves the display start at once; the CRTC takes the new
 * start at the next vertical retrace, so until then the old front
 * buffer is still on the screen and the flip is pending (as a Windows
 * 98 display driver reports it). It is done once a change from the
 * display period into vertical blank has been seen after the flip. A
 * program that draws while the retrace passes leaves nobody to see it,
 * so the time of the retrace is worked out too (retrace_passed). Cards
 * that do not show the retrace count as done after 20 ms.
 *
 * Apart from that, a Flip without DDFLIP_WAIT right after an accepted
 * flip is refused once, however long ago that flip was and whatever
 * was called in between (Lock, GetFlipStatus, WaitForVerticalBlank),
 * as Windows 98's Cirrus Logic driver answers in QEMU. The refused call
 * looks at the retrace a few times; the next Flip(0) is refused only if
 * the flip is still pending. X-COM tries again at once. */
static struct {
    int pending, seen_display;
    int refuse;                     /* the next Flip(0) is refused once */
    DWORD when;
    const BYTE *old_front;          /* still shown while pending */
    const BYTE *shown;              /* the page of the last flip in this mode */
} flip;

/* The retrace as a clock, in counts of QueryPerformanceCounter. Only the
 * low 32 bits are used (an hour), and only their differences. */
#define COUNTS_MS       1193u
#define POLLS           16          /* reads of the status register per look at the clock: the
                                     * retrace is short, and the clock may cost a trap */
#define RETRACE_AGE     64u         /* refreshes that the last seen retrace is counted on from */

static struct {
    int measured;                   /* tried in this mode */
    DWORD period;                   /* of a refresh, in 1/256 counts; 0: not known */
    DWORD edge;                     /* when a retrace was last seen to begin */
} retrace;

static DWORD counts(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.LowPart;
}

/* A few reads of the status register. Returns 1 when one finds the
 * retrace right after one in the display period: it began just now.
 * *display carries that over to the next call of the same loop. */
static int retrace_begins(int *display)
{
    for (int n = 0; n < POLLS; n++) {
        if (!(in3da() & 8)) {
            *display = 1;
        } else if (*display) {
            *display = 0;
            return 1;
        }
    }
    return 0;
}

/* Two refreshes in a row of the same length, 3 to 25 ms, give the period.
 * QEMU's VGA turns the bit over on every read: that is no refresh. */
static void retrace_measure(void)
{
    DWORD start = counts(), now = start, last = 0, before = 0;
    int edges = 0, display = 0;
    retrace.measured = 1;
    while (now - start < 120 * COUNTS_MS) {
        int began = retrace_begins(&display);
        now = counts();
        if (!began)
            continue;
        DWORD d = now - last;
        last = now;
        if (edges++) {
            if (d < 3 * COUNTS_MS)
                return;
            DWORD off = d > before ? d - before : before - d;
            if (d < 25 * COUNTS_MS && off < d / 128) {
                retrace.period = (d + before) * 128;
                retrace.edge = now;
                return;
            }
            before = d;
        }
    }
}

/* A retrace was seen to begin: count on from it, and correct the period
 * by a quarter of what it was off by. */
static void retrace_seen(DWORD now)
{
    DWORD d = now - retrace.edge;
    if (!retrace.period)
        return;
    if (d < RETRACE_AGE * 25 * COUNTS_MS) {
        DWORD n = (d * 256 + retrace.period / 2) / retrace.period;
        int off = (int)(d * 256 - n * retrace.period);
        if (n && off < (int)(retrace.period / 32) && off > -(int)(retrace.period / 32))
            retrace.period += (DWORD)(off / (int)n / 4);
    }
    retrace.edge = now;
}

/* Has a retrace begun since the flip, whether or not it was seen? A 32nd
 * of a refresh is left for what the period is off by. */
static int retrace_passed(DWORD when, DWORD now)
{
    if (!retrace.period)
        return now - when > 20 * COUNTS_MS;
    DWORD one = retrace.period / 256, spare = one / 32;
    if (now - when > one + spare)
        return 1;
    DWORD since = when - retrace.edge;
    if (since > (RETRACE_AGE - 1) * one)
        return 0;                   /* too long ago to count on from */
    DWORD next = (since * 256 / retrace.period + 1) * retrace.period / 256;
    return now - retrace.edge > next + spare;
}

static int seen_vblank(BYTE st)
{
    if (!flip.pending)
        return 1;
    if (!(st & 8))
        flip.seen_display = 1;
    else if (flip.seen_display)
        flip.pending = 0;
    if (flip.pending && retrace_passed(flip.when, counts()))
        flip.pending = 0;
    return !flip.pending;
}

int hel_in_vblank(void)
{
    BYTE st = in3da();
    seen_vblank(st);
    return (st & 8) != 0;
}

/* Read the status register while bit 3, the vertical retrace, is what in
 * says. Bounded to 50 ms, for cards that do not show it. Returns the
 * number of reads that found it so. */
static unsigned while_retrace(BYTE in)
{
    unsigned n = 0;
    DWORD start = counts();
    while ((in3da() & 8) == in)
        if (!(++n & 1023) && counts() - start > 50 * COUNTS_MS)
            break;
    return n;
}

/* Both waits pass from display into the blank, or from the blank through
 * display back into it. */
void hel_vblank(int end)
{
    if (end) {
        if (while_retrace(0))
            flip.seen_display = 1;
        flip.pending = flip.pending && !flip.seen_display;
        while_retrace(8);
    } else {
        while_retrace(8);
        while_retrace(0);
        flip.pending = 0;
    }
}

/* the last flip has reached the screen; wait (bounded by
 * retrace_passed) when asked to */
static int hel_flip_done(int wait)
{
    if (!flip.pending)
        return 1;
    if (seen_vblank(in3da()))
        return 1;
    if (!wait)
        return 0;
    int display = 0;
    do {
        if (retrace_begins(&display)) {
            flip.pending = 0;
            retrace_seen(counts());
            return 1;
        }
    } while (!retrace_passed(flip.when, counts()));
    flip.pending = 0;
    return 1;
}

/* may a new vsync flip go ahead: the last one is done, and a flip
 * without DDFLIP_WAIT is not the first one after an accepted flip */
int hel_flip_may(int wait)
{
    if (!wait && flip.refuse) {
        flip.refuse = 0;
        /* a few reads of the status register, bounded */
        for (int n = 0; n < 16 && !hel_flip_done(0); n++) ;
        return 0;
    }
    return hel_flip_done(wait);
}

/* memory that the pending flip still shows: drawing waits for it */
void hel_flip_wait_page(const void *bits)
{
    if (flip.pending && bits == flip.old_front)
        hel_flip_done(1);
}

/* ------------------------------------------------------------- display */

/* System memory Blts share the selected formats across DirectDraw
 * objects. See the 32 bpp comparison in docs/cleanroom/ati-base.md. */
static DWORD image_depth, selected_depth;

static void remember_mode(void)
{
    dd_mode = (DDHALMODEINFO){ (DWORD)disp.w, (DWORD)disp.h, disp.pitch, (DWORD)disp.bpp, 0, 0,
                               disp.rmask, disp.gmask, disp.bmask, 0 };
    image_depth = 0;
    selected_depth = dd_mode.dwBPP;
}

/* dd_gbl's index of the mode that is on the screen */
static void match_mode(void)
{
    dd_gbl.dwModeIndex = DDUNSUPPORTEDMODE;
    for (int i = 0; i < nmodes; i++)
        if (mode_info[i].dwWidth == (DWORD)disp.w && mode_info[i].dwHeight == (DWORD)disp.h &&
            mode_info[i].dwBPP == (DWORD)disp.bpp && (disp.bpp == 8 || modes[i].rmask == disp.rmask))
            dd_gbl.dwModeIndex = (DWORD)i;
}

static void fill_vmi(int gdi_change)
{
    /* A new frame buffer invalidates the old pages and any pending
     * retrace or one-shot refusal, even if its address is reused. */
    memset(&flip, 0, sizeof flip);
    memset(&retrace, 0, sizeof retrace);
    /* A hosted emulation-only session keeps reporting its original
     * mode after a GDI switch. The real primary and heap still move. */
    if (!gdi_change || !driver_desktop || dd_creation != DDCREATE_EMULATIONONLY)
        remember_mode();
    VIDMEMINFO *v = &dd_gbl.vmiData;
    v->fpPrimary = (FLATPTR)disp.fb;
    v->dwDisplayWidth = (DWORD)disp.w;
    v->dwDisplayHeight = (DWORD)disp.h;
    v->lDisplayPitch = disp.pitch;
    dd_fill_format(&v->ddpfDisplay, disp.bpp, disp.rmask, disp.gmask, disp.bmask);
    v->dwOffscreenAlign = v->dwTextureAlign = v->dwZBufferAlign = v->dwAlphaAlign = 8;
    match_mode();
    heap_reset();
}

static void redraw_all(void)
{
    RedrawWindow(GetDesktopWindow(), NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void hel_shown(const RECT *r)
{
    if (disp_update)
        disp_update(r);
}

/* Where a primary's palette goes, as on Windows 98 SE (PALPROBE):
 * - in exclusive mode only into the DAC; GDI's system palette (what
 *   GetSystemPaletteEntries reports and GDI matches colours to) keeps
 *   the desktop's colours;
 * - otherwise its entries 0-235 go into GDI's system palette at 10-245:
 *   the 20 static colours stay.
 * A program that keeps the desktop's own 8-bit mode without exclusive
 * mode (Fallout's installer) changes GDI's palette: the desktop's colours
 * are kept here from the first change and come back when it is done
 * (hel_desktop_palette), as Windows realizes the system palette again. */
static PALETTEENTRY desk_pal[256];
static int desk_pal_kept;

void hel_set_palette(int first, int n, const PALETTEENTRY *e)
{
    if (excl_owner && disp_setdac) {
        disp_setdac(first, n, e);
        return;
    }
    if (!disp_setpal)
        return;
    /* DirectDraw entries 0-235 land at 10-245 (PALPROBE on SE: DD 0 at
     * 10, 90 at 100, 235 at 245) */
    if (first < 0 || first >= 236 || n <= 0)
        return;
    if (n > 236 - first)
        n = 236 - first;
    if (!disp_owned && !desk_pal_kept && disp.bpp == 8) {
        HDC dc = GetDC(NULL);
        desk_pal_kept = GetSystemPaletteEntries(dc, 0, 256, desk_pal) == 256;
        ReleaseDC(NULL, dc);
    }
    disp_setpal(first + 10, n, e);
}

/* GDI's palette back in the DAC on the desktop's own mode */
void hel_gdi_dac(void)
{
    if (disp_setdac && !disp_owned && disp.bpp == 8)
        disp_setdac(0, 256, NULL);
}

void hel_desktop_palette(void)
{
    hel_gdi_dac();
    if (!desk_pal_kept)
        return;
    desk_pal_kept = 0;
    if (disp_owned)
        return;                     /* GDI's mode comes back with its own palette */
    disp_setpal(0, 256, desk_pal);
    /* what was drawn meanwhile took the program's colours */
    redraw_all();
}

static DWORD desktop_mode;              /* the desktop's, when the display was taken */
static DWORD owned_mode;                /* the mode set while disp_owned */
static struct w98rw_disp desktop_disp;  /* the desktop's screen, as desktop_mode */

/* GDI32 describes the card. A driver's heaps can end before its memory
 * does (hel_use_heaps): the size to compare is what they left. */
static void size_by_heaps(struct w98rw_disp *d)
{
    if (native_active())
        d->vram_size = disp.vram_size;
}

/* A window that GDI32 draws through and the memory it shows
 * (hel_window_onto) */
static BYTE *window_fb, *window_mem;
static BYTE *behind_window(BYTE *fb) { return fb == window_fb && fb ? window_mem : fb; }

/* The desktop's own mode, taken by an exclusive program or given back:
 * the same frame buffer, picture and heap. Windows 98 sets no mode then
 * and no surface is lost (SCRPROBE). */
static int same_screen(const struct w98rw_disp *a, const struct w98rw_disp *b)
{
    return behind_window(a->fb) == behind_window(b->fb) && a->w == b->w && a->h == b->h && a->bpp == b->bpp && a->pitch == b->pitch &&
           a->vram_size == b->vram_size && a->rmask == b->rmask && a->gmask == b->gmask && a->bmask == b->bmask &&
           !((a->flags ^ b->flags) & (W98RW_DISP_DRIVER | W98RW_DISP_SHADOW | W98RW_DISP_BANKED));
}

/* An exclusive program has the display exactly as the desktop had it: the
 * same mode can come with another pixel format (RGB565 for GDI's 555). */
int hel_desktop_kept(void)
{
    return disp_owned && owned_mode == desktop_mode && (disp.flags & W98RW_DISP_GDI) &&
           same_screen(&disp, &desktop_disp);
}

static DWORD PASCAL hel_SetMode(LPDDHAL_SETMODEDATA d)
{
    ovl_hide_all();                     /* the overlay's place and the primary are gone */
    /* SetDisplayMode specifies size and depth, not the pixel masks.
     * Remember which request selects the original desktop, even when
     * the BIOS offers RGB565 and GDI uses RGB555. Returning to that
     * desktop explicitly leaves USER32's saved settings alone. */
    if (!disp_owned) {
        desktop_mode = (DWORD)hel_find_mode(disp.w, disp.h, disp.bpp);
        desktop_disp = disp;
    }
    int restore = d->dwModeIndex == HEL_MODE_DESKTOP;
    /* An exclusive program keeps the display in the desktop's mode too:
     * its flip chain stays in video memory (set_mode in ddraw.c). It
     * has returned to the desktop explicitly all the same, so giving
     * the display back then leaves USER32's saved settings alone, as
     * when the display was given back at that return. */
    if (restore && disp_owned && owned_mode == desktop_mode)
        restore = 0;
    if (d->dwModeIndex == HEL_MODE_DESKTOP ||
        (disp_owned && d->dwModeIndex == desktop_mode && !d->inexcl)) {
        if (disp_owned) {
            struct w98rw_disp now;
            if (hel_desktop_kept() && !dd_detaching) {
                if (flip.shown && flip.shown != disp.fb && (disp.flags & W98RW_DISP_PAN))
                    disp_setstart(0);
                disp_setmode(NULL, NULL);
                disp_owned = 0;
                int known = disp_info(&now);
                size_by_heaps(&now);
                if (known && same_screen(&disp, &now)) {
                    now.fb = disp.fb;
                    disp = now;
                    memset(&flip, 0, sizeof flip);
    memset(&retrace, 0, sizeof retrace);
                    redraw_all();
                    d->ddRVal = DD_OK;
                    return DDHAL_DRIVER_HANDLED;
                }
            } else
                disp_setmode(NULL, NULL);
            native_leave_mode();
            disp_owned = 0;
            /* Applying a pending desktop mode through GDI calls back
             * into W98RW_DDDesktopChanged and rebuilds the driver's heap.
             * Publish the final mode before any window can query it. */
            DWORD gen = mode_gen;
            if (restore) {
                void (WINAPI *desktop)(void) = user32_entry("W98RW_UserRestoreDesktop");
                if (desktop) desktop();
            } else
                gamma_mode_changed();
            if (mode_gen == gen) {
                disp_info(&disp);
                mode_gen++;
                CHANGED();
                fill_vmi(0);
            } else
                remember_mode();
            void (WINAPI *dc)(int, int, int) =
                user32_entry(dd_detaching ? "W98RW_UserDisplayChangePosted" : "W98RW_UserDisplayChange");
            void (WINAPI *restored)(void) = user32_entry("W98RW_UserScreenRestored");
            if (dc) dc(0, 0, 0);
            if (restored) restored();
        }
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    struct w98rw_disp next;
    if (d->dwModeIndex >= (DWORD)nmodes || !disp_setmode(&modes[d->dwModeIndex], &next)) {
        d->ddRVal = DDERR_UNSUPPORTEDMODE;
        return DDHAL_DRIVER_HANDLED;
    }
    if (!disp_owned && d->dwModeIndex == desktop_mode)
        size_by_heaps(&next);
    if (!disp_owned && d->dwModeIndex == desktop_mode && (next.flags & W98RW_DISP_GDI) && same_screen(&disp, &next)) {
        next.fb = disp.fb;
        disp = next;
        disp_owned = 1;
        owned_mode = desktop_mode;
        d->ddRVal = DD_OK;
        return DDHAL_DRIVER_HANDLED;
    }
    native_leave_mode();                /* the old heap and dd_gbl are still valid */
    disp = next;
    disp_owned = 1;
    owned_mode = d->dwModeIndex;
    gamma_mode_changed();
    mode_gen++;
    CHANGED();
    fill_vmi(0);
    void (WINAPI *dc)(int, int, int) = user32_entry("W98RW_UserDisplayChange");
    if (dc)
        dc(disp.w, disp.h, disp.bpp);
    if (disp.flags & W98RW_DISP_GDI)    /* GDI draws in the new mode: every window again */
        redraw_all();
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_WaitForVerticalBlank(LPDDHAL_WAITFORVERTICALBLANKDATA d)
{
    d->ddRVal = DD_OK;
    switch (d->dwFlags) {
    case DDWAITVB_I_TESTVB:
        d->bIsInVB = hel_in_vblank();
        break;
    case DDWAITVB_BLOCKBEGIN:
        hel_vblank(0);
        break;
    case DDWAITVB_BLOCKEND:
        hel_vblank(1);
        break;
    default:
        d->ddRVal = DDERR_UNSUPPORTED;     /* DDWAITVB_BLOCKBEGINEVENT */
    }
    return DDHAL_DRIVER_HANDLED;
}

/* VGA has no scan line counter. Windows 98 SE without a display
 * driver's HAL (an emulation-only object, FLIPPROBE) answers
 * DDERR_UNSUPPORTED every time, in the blank as well. */
static DWORD PASCAL hel_GetScanLine(LPDDHAL_GETSCANLINEDATA d)
{
    d->ddRVal = DDERR_UNSUPPORTED;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_CanCreateSurface(LPDDHAL_CANCREATESURFACEDATA d)
{
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_CreateSurface(LPDDHAL_CREATESURFACEDATA d)
{
    const DDSURFACEDESC *desc = d->lpDDSurfaceDesc;
    DWORD caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    if ((disp.flags & W98RW_DISP_DRIVER) && (desc->ddsCaps.dwCaps & caps) == caps &&
        (desc->ddpfPixelFormat.dwFlags & DDPF_RGB))
        image_depth = desc->ddpfPixelFormat.dwRGBBitCount;
    d->ddRVal = DD_OK;                      /* the front end placed the memory */
    return DDHAL_DRIVER_HANDLED;
}

/* ------------------------------------------------------------ surfaces */

static DWORD PASCAL hel_DestroySurface(LPDDHAL_DESTROYSURFACEDATA d)
{
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_Lock(LPDDHAL_LOCKDATA d)
{
    LPDDRAWI_DDRAWSURFACE_GBL g = d->lpDDSurface->lpGbl;
    BYTE *p = (BYTE *)g->fpVidMem;
    hel_flip_wait_page(p);
    if (d->bHasRect) {
        /* in planar YUV the rectangle is in the Y plane */
        const struct surface *s = of_lcl(d->lpDDSurface);
        const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
        int b = yuv_planar_shift(pf) ? 1 : pf_bytes(pf);
        if (is_dxt(s))              /* the block with its first pixel */
            p += dxt_bytes(s->fourcc_tex, s->desc.dwWidth, (DWORD)d->rArea.top & ~3u) +
                 dxt_bytes(s->fourcc_tex, (DWORD)d->rArea.left & ~3u, 4);
        else
            p += d->rArea.top * g->lPitch + d->rArea.left * b;
    }
    d->lpSurfData = p;
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_Unlock(LPDDHAL_UNLOCKDATA d)
{
    d->ddRVal = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD key_mask(struct surface *s)
{
    const DDPIXELFORMAT *f = &s->desc.ddpfPixelFormat;
    switch (f->dwRGBBitCount) {
    case 8: return 0xFF;
    case 16: return 0xFFFF;
    case 24: return 0xFFFFFF;
    default: return (f->dwFlags & DDPF_RGB) && f->dwRBitMask ? f->dwRBitMask | f->dwGBitMask | f->dwBBitMask : 0xFFFFFFFF;
    }
}

/* The effective mask on SE depends on offscreen creation, mirrors
 * and overlap, even on another pair. Only an ordinary copy of the
 * entire source reuses or replaces its remembered comparison. */
static DWORD source_mask(struct surface *s, DWORD *key, int whole)
{
    DWORD mask = 0xFFFFFF;
    if (image_depth == 32 && selected_depth != 8) {
        /* On an indexed desktop the observed bits match the first
         * six WORD indices of an identity DIB_PAL_COLORS table read
         * as three DWORD masks. */
        if (dd_mode.dwBPP == 8)
            mask = MAKELONG(0, 1) | MAKELONG(2, 3) | MAKELONG(4, 5);
        else
            mask = dd_mode.dwRBitMask | dd_mode.dwGBitMask | dd_mode.dwBBitMask;
    }
    if (!whole)
        return mask;
    *key &= mask;
    if (s->copy_mask == 0 || s->copy_key != *key) {
        s->copy_key = *key;
        s->copy_mask = mask;
    }
    return s->copy_mask;
}

/* A hosted HAL may return from Blt while the card is still writing.
 * Even an asynchronous software copy must not race those writes. As
 * for Lock, read the clock only on a busy reply and bound the wait. */
static HRESULT wait_for_blt(struct surface *s)
{
    DDHAL_GETBLTSTATUSDATA status = { &dd_gbl, &s->lcl, DDGBS_ISBLTDONE, DD_OK, NULL };
    DWORD handled = ddrv->surf.GetBltStatus((void *)&status);
    UNTIL_DRAWN(handled, status.ddRVal, ddrv->surf.GetBltStatus((void *)&status));
    return status.ddRVal == DDERR_UNSUPPORTED ? DD_OK : status.ddRVal;
}

/* The driver's Lock waits until the chip has drawn everything into the
 * surface, triangles too, which GetBltStatus does not count. A driver may
 * also keep a texture in an order of its own (BASE for the Rage Pro tiles
 * some): its Lock gives rows and its Unlock puts them back, so the CPU
 * reaches the texels only between the two. */
int pixels_open(struct surface *s, struct bsurf *b)
{
    if (!s->in_vram || !native_active())
        return 0;
    DDHAL_LOCKDATA l = { &dd_gbl, &s->lcl, FALSE, { 0, 0, 0, 0 }, NULL, DD_OK, NULL, DDLOCK_WAIT };
    ddrv->surf.Lock(&l);
    if (FAILED(l.ddRVal) || !l.lpSurfData)
        return 0;
    b->bits = l.lpSurfData;
    b->pitch = s->gbl.lPitch;
    return 1;
}

void pixels_close(struct surface *s)
{
    DDHAL_UNLOCKDATA u = { &dd_gbl, &s->lcl, DD_OK, NULL };
    ddrv->surf.Unlock(&u);
}

/* A blit with a FourCC texture in system memory. SE does not fill them.
 * YUV ones are only written whole. S_FALSE: an ordinary copy. */
static HRESULT fourcc_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
                          const DDBLTFX *fx, struct clip_iter *clips)
{
    DWORD mirror = 0;
    if (!s || (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)))
        return DDERR_UNSUPPORTED;
    if ((flags & DDBLT_ROP) && fx->dwROP != SRCCOPY)
        return fx->dwROP == BLACKNESS || fx->dwROP == WHITENESS ? DDERR_UNSUPPORTED : DDERR_NORASTEROPHW;
    if (flags & DDBLT_DDFX) {
        if (fx->dwDDFX & DDBLTFX_ARITHSTRETCHY)
            return DDERR_NOSTRETCHHW;
        mirror = fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN);
    }
    if (!is_dxt(d) && !is_dxt(s)) {
        RECT all = { 0, 0, (LONG)d->desc.dwWidth, (LONG)d->desc.dwHeight };
        if (d->fourcc_tex && (clips || mirror || memcmp(dr, &all, sizeof all) || memcmp(sr, &all, sizeof all) ||
                              s->desc.dwWidth != d->desc.dwWidth || s->desc.dwHeight != d->desc.dwHeight))
            return DDERR_UNSUPPORTED;
        return S_FALSE;
    }
    if (flags & (DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE))
        return DDERR_UNSUPPORTED;
    return dxt_blt(d, dr, s, sr, mirror, clips);
}

/* the blit itself, on the pixels ds and ss */
static HRESULT cpu_blt(struct surface *d, struct bsurf ds, const RECT *dr, struct surface *s, struct bsurf ss,
                       const RECT *sr, DWORD flags, const DDBLTFX *fx, struct blt_keys keys, struct clip_iter *clips)
{
    DWORD dw = (DWORD)dr->right - (DWORD)dr->left, dh = (DWORD)dr->bottom - (DWORD)dr->top;
    if (flags & (DDBLT_COLORFILL | DDBLT_DEPTHFILL)) {
        blt_fill(&ds, dr->left, dr->top, dw, dh, (flags & DDBLT_COLORFILL) ? fx->dwFillColor : fx->dwFillDepth);
        return DD_OK;
    }
    if ((flags & DDBLT_ROP) && fx->dwROP != SRCCOPY) {
        if (fx->dwROP != BLACKNESS && fx->dwROP != WHITENESS)
            return DDERR_NORASTEROPHW;
        blt_fill(&ds, dr->left, dr->top, dw, dh, fx->dwROP == BLACKNESS ? 0 : key_mask(d));
        return DD_OK;
    }
    if (!s)
        return DDERR_INVALIDPARAMS;
    DWORD mirror = (flags & DDBLT_DDFX) ? fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN) : 0;
    int stretch = dw != (DWORD)(sr->right - sr->left) || dh != (DWORD)(sr->bottom - sr->top);
    if (stretch && keys.dst && d->in_vram && s->in_vram && native_active() &&
        !(ddrv->caps.dwCaps & DDCAPS_BLTSTRETCH))
        return DDERR_NOSTRETCHHW;
    RECT overlap;
    int shared = ds.bits == ss.bits && (ds.pitch != ss.pitch || rc_and(&overlap, dr, sr));
    int general = clips || mirror || stretch ||
        (keys.src && keys.dst) || key_range(keys.src) || key_range(keys.dst) ||
        ((keys.src || keys.dst) && shared);
    if (!general && !keys.src && !keys.dst) {
        blt_copy(&ds, dr->left, dr->top, &ss, sr->left, sr->top, dw, dh);
        return DD_OK;
    }
    DWORD mask = key_mask(d);
    DWORD key = keys.src ? keys.src->dwColorSpaceLowValue : 0;
    DWORD caps = DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN;
    int select = mirror || (shared && (keys.src || stretch));
    if ((disp.flags & W98RW_DISP_DRIVER) && (select || (keys.src && ds.bpp == 4)) &&
        (d->desc.ddsCaps.dwCaps & s->desc.ddsCaps.dwCaps & caps) == caps) {
        const DDPIXELFORMAT *pf = &s->desc.ddpfPixelFormat;
        if (select)
            image_depth = selected_depth = pf->dwRGBBitCount;
        if (ds.bpp == 4 && keys.src && !keys.dst && !key_range(keys.src) &&
            pf->dwFlags == DDPF_RGB && d->desc.ddpfPixelFormat.dwFlags == DDPF_RGB &&
            pf->dwRBitMask == 0xFF0000 && pf->dwGBitMask == 0xFF00 && pf->dwBBitMask == 0xFF) {
            int whole = !general && dw == s->desc.dwWidth && dh == s->desc.dwHeight;
            mask = source_mask(s, &key, whole);
        }
    }
    if (general)
        return blt_general(&ds, dr, &ss, sr, flags, mirror, keys, mask, clips);
    if (keys.src)
        blt_srckey(&ds, dr->left, dr->top, &ss, sr->left, sr->top, dw, dh, key, mask);
    else
        blt_dstkey(&ds, dr->left, dr->top, &ss, sr->left, sr->top, dw, dh, keys.dst->dwColorSpaceLowValue, mask);
    return DD_OK;
}

/* Both software-only blits and the hardware fallback end up here. */
HRESULT hel_blt(struct surface *d, const RECT *dr, struct surface *s, const RECT *sr, DWORD flags,
                const DDBLTFX *fx, struct blt_keys keys, struct clip_iter *clips)
{
    hel_flip_wait_page(d->bits);        /* not into the page still on the screen */
    /* The HEL permits Lock on alpha textures, but cannot draw on them. */
    if (d->desc.ddpfPixelFormat.dwFlags == DDPF_ALPHA)
        return DDERR_UNSUPPORTED;
    if (d->fourcc_tex || (s && s->fourcc_tex)) {
        HRESULT hr = fourcc_blt(d, dr, s, sr, flags, fx, clips);
        if (hr != S_FALSE)
            return hr;
        keys.src = keys.dst = NULL;     /* SE ignores them on YUV */
    }
    /* Nor on planar YUV or a FourCC of unknown layout: only the driver
     * knows where their samples are. Packed YUV copies as 16 bits. */
    if (!yuv_copyable(&d->desc.ddpfPixelFormat) || (s && !yuv_copyable(&s->desc.ddpfPixelFormat)))
        return DDERR_UNSUPPORTED;
    DWORD dw = (DWORD)dr->right - (DWORD)dr->left, dh = (DWORD)dr->bottom - (DWORD)dr->top;
    /* SE rejects the arithmetic filter even on a 1:1 copy. A caller
     * can retry without the effect to request nearest sampling. */
    if (s && (flags & DDBLT_DDFX) && (fx->dwDDFX & DDBLTFX_ARITHSTRETCHY))
        return DDERR_NOSTRETCHHW;
    /* Reaching the software path means the driver declined this blit. */
    if (dd_creation == DDCREATE_HARDWAREONLY) {
        if ((flags & DDBLT_DDFX) && (fx->dwDDFX & (DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN)))
            return DDERR_NOMIRRORHW;
        if (s && (dw != (DWORD)(sr->right - sr->left) || dh != (DWORD)(sr->bottom - sr->top)))
            return DDERR_NOSTRETCHHW;
        if (keys.src || keys.dst)
            return DDERR_NOCOLORKEYHW;
        if (flags & DDBLT_ROP)
            return DDERR_NORASTEROPHW;
        return DDERR_UNSUPPORTED;
    }
    if ((d->in_vram || (s && s->in_vram)) && native_active()) {
        HRESULT hr = d->in_vram ? wait_for_blt(d) : DD_OK;
        if (SUCCEEDED(hr) && s && s != d && s->in_vram)
            hr = wait_for_blt(s);
        if (FAILED(hr))
            return hr;
    }
    struct bsurf ds = bits_of(d), ss = { 0 };
    if (s)
        ss = bits_of(s);
    int dopen = pixels_open(d, &ds), sopen = s && s != d && pixels_open(s, &ss);
    if (s == d)
        ss = ds;
    HRESULT hr = cpu_blt(d, ds, dr, s, ss, sr, flags, fx, keys, clips);
    if (sopen)
        pixels_close(s);
    if (dopen)
        pixels_close(d);
    return hr;
}

static DWORD PASCAL hel_Blt(LPDDHAL_BLTDATA d)
{
    struct surface *dst = of_lcl(d->lpDDDestSurface);
    struct surface *src = d->lpDDSrcSurface ? of_lcl(d->lpDDSrcSurface) : NULL;
    RECT dr = { d->rDest.left, d->rDest.top, d->rDest.right, d->rDest.bottom };
    RECT sr = { d->rSrc.left, d->rSrc.top, d->rSrc.right, d->rSrc.bottom };
    d->ddRVal = hel_blt(dst, &dr, src, &sr, d->dwFlags, &d->bltFX,
                       blt_keys(dst, src, d->dwFlags, &d->bltFX), NULL);
    return DDHAL_DRIVER_HANDLED;
}

/* lpSurfTarg's memory is shown from now on: move the display start there.
 * DDFLIP_NOVSYNC shows it at once, otherwise at the next vertical blank. */
static DWORD PASCAL hel_Flip(LPDDHAL_FLIPDATA d)
{
    BYTE *p = (BYTE *)d->lpSurfTarg->lpGbl->fpVidMem;
    d->ddRVal = DD_OK;
    if (!(disp.flags & W98RW_DISP_PAN) || p < disp.fb || p >= disp.fb + disp.vram_size) {
        d->ddRVal = DDERR_UNSUPPORTED;      /* the front end copies instead */
        return DDHAL_DRIVER_HANDLED;
    }
    int vsync = !(d->dwFlags & DDFLIP_NOVSYNC);
    if (vsync && !hel_flip_may((d->dwFlags & DDFLIP_WAIT) != 0)) {
        d->ddRVal = DDERR_WASSTILLDRAWING;
        return DDHAL_DRIVER_HANDLED;
    }
    if (vsync && !retrace.measured)
        retrace_measure();
    if (!disp_setstart((DWORD)(p - disp.fb))) {
        disp.flags &= ~W98RW_DISP_PAN;
        d->ddRVal = DDERR_UNSUPPORTED;
        return DDHAL_DRIVER_HANDLED;
    }
    flip.pending = vsync;
    flip.refuse = vsync;
    flip.seen_display = 0;
    flip.when = counts();
    flip.old_front = flip.shown ? flip.shown : disp.fb;
    flip.shown = p;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_Status(LPDDHAL_GETBLTSTATUSDATA d)
{
    d->ddRVal = DD_OK;                      /* everything is done when the call returns */
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL hel_FlipStatus(LPDDHAL_GETFLIPSTATUSDATA d)
{
    d->ddRVal = hel_flip_done(0) ? DD_OK : DDERR_WASSTILLDRAWING;
    return DDHAL_DRIVER_HANDLED;
}

/* --------------------------------------------------------------- setup */

static int init_display(void)
{
    if (disp_info)
        return 1;
    HMODULE g = GetModuleHandleA("GDI32.DLL");
    if (!g)
        g = LoadLibraryA("GDI32.DLL");
#define ENTRY(name) (void *)GetProcAddress(g, "W98RW_Disp" name)
    disp_modes = ENTRY("Modes");
    disp_setmode = ENTRY("SetMode");
    disp_setstart = ENTRY("SetStart");
    disp_setpal = ENTRY("SetPalette");
    disp_setdac = ENTRY("SetDac");
    disp_update = ENTRY("Update");
    disp_gamma = ENTRY("Gamma");
    disp_pointer_off = ENTRY("PointerOff");
    disp_pointer_on = ENTRY("PointerOn");
    W98RW_DISPINFO info = ENTRY("Info");
#undef ENTRY
    if (!disp_modes || !disp_setmode || !disp_setstart || !info) {
        dbgout("ddraw: GDI32 has no display driver interface\n");
        return 0;
    }
    nmodes = disp_modes(modes, MAX_MODES);
    if (nmodes > MAX_MODES)
        nmodes = MAX_MODES;
    for (int i = 0; i < nmodes; i++) {
        DDHALMODEINFO *m = &mode_info[i];
        m->dwWidth = modes[i].w; m->dwHeight = modes[i].h; m->lPitch = (LONG)modes[i].pitch;
        m->dwBPP = modes[i].bpp;
        m->wFlags = modes[i].bpp == 8 ? DDMODEINFO_PALETTIZED : 0;
        if (modes[i].flags & W98RW_MODE_13H)
            m->wFlags |= DDMODEINFO_STANDARDVGA;
        if (modes[i].flags & W98RW_MODE_X)
            m->wFlags |= DDMODEINFO_MODEX;
        m->dwRBitMask = modes[i].rmask; m->dwGBitMask = modes[i].gmask; m->dwBBitMask = modes[i].bmask;
    }
    dd_gbl.dwNumModes = (DWORD)nmodes;
    dd_gbl.lpModeInfo = mode_info;
    dd_tell_driver();
    info(&disp);
    driver_desktop = !!(disp.flags & W98RW_DISP_DRIVER);
    disp_info = info;
    dd_gbl.fpPrimaryOrig = (FLATPTR)disp.fb;
    fill_vmi(0);

    hel.name = "HEL";
    DDCORECAPS *c = &hel.caps;
    c->dwSize = sizeof *c;
    c->dwCaps = DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_BLTSTRETCH | DDCAPS_COLORKEY | DDCAPS_PALETTE |
                DDCAPS_CANBLTSYSMEM | DDCAPS_BLTDEPTHFILL | DDCAPS_CANCLIP | DDCAPS_CANCLIPSTRETCHED;
    /* The device side of the VBE driver and the chip drivers built on it:
     * its heap is linear, so a surface may be wider than the primary, and
     * CPU blits need no page lock. The runtime adds CANRENDERWINDOWED to
     * every device in dd_GetCaps; the HEL result reports none of these. */
    c->dwCaps2 = DDCAPS2_WIDESURFACES | DDCAPS2_NOPAGELOCKREQUIRED;
    c->dwZBufferBitDepths = DDBD_16 | DDBD_32;
    c->dwCKeyCaps = DDCKEYCAPS_SRCBLT | DDCKEYCAPS_DESTBLT |
                    DDCKEYCAPS_SRCBLTCLRSPACE | DDCKEYCAPS_DESTBLTCLRSPACE;
    c->dwFXCaps = DDFXCAPS_BLTMIRRORLEFTRIGHT | DDFXCAPS_BLTMIRRORUPDOWN |
                  DDFXCAPS_BLTSTRETCHX | DDFXCAPS_BLTSTRETCHY | DDFXCAPS_BLTSTRETCHXN | DDFXCAPS_BLTSTRETCHYN |
                  DDFXCAPS_BLTSHRINKX | DDFXCAPS_BLTSHRINKY | DDFXCAPS_BLTSHRINKXN | DDFXCAPS_BLTSHRINKYN;
    c->dwPalCaps = DDPCAPS_8BIT | DDPCAPS_PRIMARYSURFACE;
    c->dwRops[SRCCOPY >> 21] |= 1u << ((SRCCOPY >> 16) & 31);
    c->dwRops[BLACKNESS >> 21] |= 1u << ((BLACKNESS >> 16) & 31);
    c->dwRops[WHITENESS >> 21] |= 1u << ((WHITENESS >> 16) & 31);
    c->ddsCaps.dwCaps = DDSCAPS_BACKBUFFER | DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_FRONTBUFFER |
                        DDSCAPS_OFFSCREENPLAIN | DDSCAPS_PALETTE | DDSCAPS_PRIMARYSURFACE |
                        DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM | DDSCAPS_ZBUFFER |
                        DDSCAPS_VISIBLE;
    c->dwSVBCaps = c->dwCaps; c->dwSVBCKeyCaps = c->dwCKeyCaps; c->dwSVBFXCaps = c->dwFXCaps;
    memcpy(c->dwSVBRops, c->dwRops, sizeof c->dwRops);
    c->dwVSBCaps = c->dwCaps; c->dwVSBCKeyCaps = c->dwCKeyCaps; c->dwVSBFXCaps = c->dwFXCaps;
    memcpy(c->dwVSBRops, c->dwRops, sizeof c->dwRops);
    c->dwSSBCaps = c->dwCaps; c->dwSSBCKeyCaps = c->dwCKeyCaps; c->dwSSBFXCaps = c->dwFXCaps;
    memcpy(c->dwSSBRops, c->dwRops, sizeof c->dwRops);

    hel.cb.dwSize = sizeof hel.cb;
    hel.cb.SetMode = (LPDDHAL_SETMODE)hel_SetMode;
    hel.cb.WaitForVerticalBlank = hel_WaitForVerticalBlank;
    hel.cb.CanCreateSurface = hel_CanCreateSurface;
    hel.cb.CreateSurface = hel_CreateSurface;
    hel.cb.GetScanLine = hel_GetScanLine;
    hel.surf.dwSize = sizeof hel.surf;
    hel.surf.DestroySurface = hel_DestroySurface;
    hel.surf.Flip = hel_Flip;
    hel.surf.Lock = hel_Lock;
    hel.surf.Unlock = hel_Unlock;
    hel.surf.Blt = hel_Blt;
    hel.surf.GetBltStatus = hel_Status;
    hel.surf.GetFlipStatus = hel_FlipStatus;
    dbgout("ddraw: HEL on %dx%dx%d, %d modes, %u KiB video memory, %s blitters\n",
           disp.w, disp.h, disp.bpp, nmodes, disp.vram_size >> 10, cpu_name);
    return 1;
}

/* The desktop's frame buffer is a window that the CPU has onto a tiled
 * screen, primary the memory itself (native.c). disp.fb is the memory from
 * here on: heaps and surfaces are counted from it. */
void hel_window_onto(FLATPTR primary)
{
    if ((FLATPTR)disp.fb != primary)
        window_fb = disp.fb;
    window_mem = disp.fb = (BYTE *)primary;
    dd_gbl.fpPrimaryOrig = primary;
}

int hel_windowed(void) { return window_mem && disp.fb == window_mem; }

/* GDI32's frame buffer after the driver's DDCREATEDRIVEROBJECT, which may
 * have moved it (drv.c) */
void hel_follow_primary(void)
{
    struct w98rw_disp next;
    if (disp_info(&next) && next.w == disp.w && next.h == disp.h && next.bpp == disp.bpp) {
        disp.fb = next.fb;
        dd_gbl.fpPrimaryOrig = (FLATPTR)disp.fb;
    }
}

/* Select the callbacks on first open or after GDI changed its desktop.
 * An emulation-only first open must not even load the driver's HAL DLL.
 * Keep an already loaded driver for the next hardware session. */
int hel_init(int emulate)
{
    if (!init_display())
        return 0;
    remember_mode();
    emulation_asked = emulate;
    if (emulate) {
        native_leave_mode();
        ddrv = &hel;
        return 1;
    }
    if (desktop_driver) {
        if (ddrv != desktop_driver) {
            ddrv = desktop_driver;
            native_resume();
        }
        return 1;
    }
    /* a display driver's own HAL (native.c), else our chip driver (hal.c) */
    if (!native_init())
        hal_init();
    else if (disp.bpp == 16 && dd_gbl.dwModeIndex < (DWORD)nmodes) {
        const struct w98rw_mode *m = &modes[dd_gbl.dwModeIndex];
        if (m->pitch == (DWORD)disp.pitch && m->gmask == disp.gmask && m->bmask == disp.bmask)
            native_mode = (int)dd_gbl.dwModeIndex;  /* fill_vmi matched size, depth and red */
    }
    ovl_soft_init();
    desktop_driver = ddrv;
    return 1;
}

/* A successful ChangeDisplaySettings can outlive every DirectDraw
 * object but leave this DLL loaded. Retire the old heap before using
 * the new primary. The selection is shared by all live objects. */
EXPORT void WINAPI W98RW_DDDesktopChanged(void)
{
    DD_LOCK();
    struct w98rw_disp next;
    if (!disp_info || disp_owned || dd_detaching || !disp_info(&next))
        return;
    ovl_hide_all();
    native_leave_mode();
    desk_pal_kept = 0;
    disp = next;
    dd_gbl.fpPrimaryOrig = (FLATPTR)disp.fb;
    gamma_mode_changed();
    mode_gen++;
    CHANGED();
    /* A driver whose HAL could not serve the last mode may serve this one. */
    if (dd_creation == DDCREATE_EMULATIONONLY && !emulation_asked && native_connected())
        dd_creation = 0;
    fill_vmi(1);
    if (driver_desktop) {
        native_mode = -1;
        desktop_driver = NULL;
        ddrv = &hel;
        if (dd_creation == DDCREATE_EMULATIONONLY)
            return;
        for (struct ddraw *dd = all_dd; dd; dd = dd->next)
            if (dd->initialized) {
                hel_init(0);
                dd_no_hardware();
                break;
            }
    }
}

/* SetDisplayMode specifies depth alone. Prefer the native HAL's desktop
 * format when returning to its mode. Otherwise keep the last match
 * (5-6-5 where the BIOS also offers 5-5-5). */
int hel_find_mode(DWORD w, DWORD h, DWORD bpp)
{
    int found = -1;
    for (int i = 0; i < nmodes; i++) {
        if (mode_info[i].dwWidth == w && mode_info[i].dwHeight == h && (!bpp || mode_info[i].dwBPP == bpp)) {
            if (i == native_mode && bpp == 16)
                return i;
            found = i;
        }
    }
    return found;
}

/* With the display driver's HAL, Windows 98 SE lists the HAL's mode
 * table (DDHALINFO.lpModeInfo) in the driver's order, keeping the modes
 * its ValidateMode accepts. GDI32's driver sets the modes
 * (W98RW_MODE_DRIVER). Keep the indices stable while DirectDraw
 * has a mode of its own. */
void hel_driver_modes(const DDHALMODEINFO *t, DWORD n)
{
    W98RW_DISPVALIDATE val =
        (W98RW_DISPVALIDATE)(void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispValidate");
    if (!val || !t || !n || disp_owned)
        return;
    int k = 0;
    for (DWORD i = 0; i < n && k < MAX_MODES; i++) {
        const DDHALMODEINFO *h = &t[i];
        DWORD b = h->dwBPP;
        if ((b != 8 && b != 16 && b != 24 && b != 32) || !h->dwWidth || !h->dwHeight || h->dwWidth > 0xFFFF ||
            h->dwHeight > 0xFFFF || val((int)h->dwWidth, (int)h->dwHeight, (int)b) > 0)
            continue;
        struct w98rw_mode *m = &modes[k];
        DDHALMODEINFO *o = &mode_info[k];
        memset(m, 0, sizeof *m);
        *o = *h;
        o->wFlags = (WORD)(b == 8 ? DDMODEINFO_PALETTIZED : 0);
        o->wRefreshRate = 0;
        if (b == 8)
            o->dwRBitMask = o->dwGBitMask = o->dwBBitMask = 0;
        else if (b == 16 && h->dwGBitMask != 0x3E0) {
            o->dwRBitMask = 0xF800; o->dwGBitMask = 0x7E0; o->dwBBitMask = 0x1F;
        } else if (b == 16) {
            o->dwRBitMask = 0x7C00; o->dwBBitMask = 0x1F;
        } else {
            o->dwRBitMask = 0xFF0000; o->dwGBitMask = 0xFF00; o->dwBBitMask = 0xFF;
        }
        o->dwAlphaBitMask = 0;
        m->w = (WORD)h->dwWidth; m->h = (WORD)h->dwHeight; m->bpp = (WORD)b;
        m->pitch = (DWORD)h->lPitch;
        m->rmask = o->dwRBitMask; m->gmask = o->dwGBitMask; m->bmask = o->dwBBitMask;
        /* SE enumerates CIRRUSMM's three FFFFFFFFh masks verbatim.
         * Keep the usable RGB masks in modes[] for setting and matching
         * the desktop, separate from the driver's advertised format. */
        if (b == 24 && h->dwRBitMask && h->dwGBitMask && h->dwBBitMask) {
            o->dwRBitMask = h->dwRBitMask;
            o->dwGBitMask = h->dwGBitMask;
            o->dwBBitMask = h->dwBBitMask;
        }
        m->flags = W98RW_MODE_DRIVER;
        k++;
    }
    if (!k)
        return;
    nmodes = k;
    native_mode = -1;
    dd_gbl.dwNumModes = (DWORD)nmodes;
    match_mode();
}

int hel_nmodes(void) { return nmodes; }
const DDHALMODEINFO *hel_mode(int i) { return &mode_info[i]; }

DWORD hel_vga_caps(void)
{
    DWORD caps = 0;
    for (int i = 0; i < nmodes; i++) {
        const DDHALMODEINFO *m = &mode_info[i];
        if (m->wFlags & DDMODEINFO_MODEX)
            caps |= DDSCAPS_MODEX;
        if (m->dwWidth == 320 && m->dwHeight == 200 && m->dwBPP == 8)
            caps |= DDSCAPS_STANDARDVGAMODE;
    }
    return caps;
}
