/* DDRAW.DLL for win98rw: Flip and FlipToGDISurface. The surfaces of a chain
 * stay what they are and their memory moves along the chain.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "surf.h"

static void swap_mem(struct surface *a, struct surface *b)
{
#define SW(f) do { __typeof__(a->f) t = a->f; a->f = b->f; b->f = t; } while (0)
    SW(bits); SW(sysmem); SW(sysmem_pages); SW(in_vram); SW(vram_off);
    SW(desc.lPitch); SW(gbl.lPitch); SW(own_pitch);
    if (a->native_mem && b->native_mem) {
        /* The local driver data belongs to the surface. The global
         * data describes the allocation currently backing it. */
        vram_swap_owners(a, b);
        SW(gbl.dwBlockSizeX); SW(gbl.dwBlockSizeY);
        SW(gbl.dwReserved1);
    }
#undef SW
    if (a->more.dwSurfaceHandle || b->more.dwSurfaceHandle)
        d3d_hooks()->flipped(&a->lcl, &b->lcl);
    a->gbl.fpVidMem = (FLATPTR)a->bits;
    b->gbl.fpVidMem = (FLATPTR)b->bits;
    caps_mem(a);
    caps_mem(b);
}

/* the memory moves one step along ring[0..n-1]: ring[0] gets ring[1]'s
 * (back: the other way) */
static void rotate(struct surface **ring, int n, int back)
{
    if (!back)
        for (int i = 0; i + 1 < n; i++)
            swap_mem(ring[i], ring[i + 1]);
    else
        for (int i = n - 2; i >= 0; i--)
            swap_mem(ring[i], ring[i + 1]);
}

/* one step of a flip: with a target its memory and the front's change places */
static void turn(struct surface **ring, int n, struct surface *target, int back)
{
    if (target)
        swap_mem(ring[0], target);
    else
        rotate(ring, n, back);
}

static int ring_of(struct surface *front, struct surface **ring)
{
    int n = 0;
    struct surface *c = front;
    do {
        ring[n++] = c;
        c = c->chain;
    } while (c && c != front && n < MAX_BACK + 1);
    return n;
}

/* The page GDI draws on goes back to the screen, and its memory to the front
 * surface: FlipToGDISurface, and the end of a flipping chain. The next
 * primary surface is that page (Tomb Raider II plays its films on one made
 * after an odd number of flips). */
HRESULT surf_gdi_page(struct surface *p)
{
    if (dd_detaching || !p->chain || p->bits == disp.fb || surf_is_lost(p))
        return DD_OK;
    for (struct surface *c = p->chain; c != p; c = c->chain)
        if (c->bits == disp.fb) {
            if (!p->hal_flip) {
                swap_mem(p, c);
                DDHAL_FLIPDATA f = { &dd_gbl, &c->lcl, &p->lcl, DDFLIP_WAIT, DD_OK, NULL, NULL, NULL };
                ddrv->surf.Flip(&f);
                return DD_OK;
            }
            HRESULT hr = native_flip(p, c, DDFLIP_WAIT);
            if (hr == DD_OK)
                swap_mem(p, c);
            return hr == S_FALSE ? DDERR_UNSUPPORTED : hr;
        }
    return DDERR_NOTFOUND;
}

HRESULT WINAPI s_Flip(void *This, void *target_iface, DWORD flags)
{
    DD_LOCK();
    struct surface *f = surf_from(This, NULL);
    ALIVE(f);
    if (!(f->desc.ddsCaps.dwCaps & DDSCAPS_FLIP) || !f->chain || f->root)
        return DDERR_NOTFLIPPABLE;
    if (surf_is_lost(f))
        return DDERR_SURFACELOST;
    if (f->is_primary && excl_owner != f->dd)
        return DDERR_NOEXCLUSIVEMODE;       /* the chain outlived exclusive mode (SE, SCRPROBE) */
    struct surface *t = NULL;
    if (target_iface) {
        t = surf_from(target_iface, NULL);
        if (!t || t->root != f)
            return DDERR_INVALIDPARAMS;
    }
    for (struct surface *c = f; ; c = c->chain) {
        if (c->locked || c->dc)
            return DDERR_SURFACEBUSY;
        if (c->chain == f)
            break;
    }
    d3d_sync(NULL);
    int waits = (flags & DDFLIP_NOVSYNC) ? 0 : (flags & 0x0F000000) >> 24;
    if (waits < 1 && !(flags & DDFLIP_NOVSYNC))
        waits = 1;
    struct surface *back = t ? t : f->chain, *ring[MAX_BACK + 1];
    int n = ring_of(f, ring);
    /* The page at the start of the frame buffer keeps in_vram 0 (it is
     * the primary's own memory), yet it moves along the ring like any
     * other page: any page in the card's memory can be shown by moving
     * the display start. */
    int back_on_card = back->in_vram ||
                       (disp.fb && back->bits >= disp.fb && back->bits < disp.fb + disp.vram_size);
    if (f->is_primary && !f->hal_flip && (!back_on_card || !(disp.flags & W98RW_DISP_PAN))) {
        /* Copy the back buffer to the screen. Without a hardware device
         * Windows 98 SE copies at once, whatever the flags, and the first
         * back buffer stays the first (NOHAL.EXE). On the VBE desktop
         * the copy does not wait either, but the back buffers turn. It
         * waits for the retrace only where the display driver has a HAL,
         * whose flips on SE do. */
        int emulated = dd_creation == DDCREATE_EMULATIONONLY;
        int sync = !emulated && native_connected();
        if (dd_fps)
            fps_before_flip(f, back);
        for (int i = 0; i < waits && sync; i++)
            hel_vblank(0);
        struct bsurf ds = bits_of(f), ss = bits_of(back);
        ds.vram = 1;
        dd_sync();
        hel_pointer(NULL);
        blt_copy(&ds, 0, 0, &ss, 0, 0, (int)f->desc.dwWidth, (int)f->desc.dwHeight);
        SHOWN(f, NULL);
        hel_pointer_back();
        if (!t && !emulated)
            rotate(ring + 1, n - 1, 0);
        TOUCH(f);
        dd_changes.surfaces++;
        if (dd_fps)
            fps_flipped(f);
        return DD_OK;
    }
    /* The previous page flip may not have reached the screen yet: as
     * with a Windows 98 display driver, a Flip without DDFLIP_WAIT then
     * fails with DDERR_WASSTILLDRAWING, and one with it waits. The first
     * Flip without it after an accepted flip is refused anyway, as by
     * Windows 98's Cirrus Logic driver (hel_flip_may). */
    if (f->is_primary && !f->hal_flip && waits && !hel_flip_may((flags & DDFLIP_WAIT) != 0))
        return DDERR_WASSTILLDRAWING;
    if (dd_fps)
        fps_before_flip(f, back);
    /* Flip sees the old addresses. Only a successful flip or an
     * unhandled request can advance to the new front. */
    HRESULT flip = S_FALSE;
    if (f->hal_flip || (f->ovl_on && f->native_mem)) {
        flip = native_flip(f, back, flags);
        if (f->is_primary && flip == S_FALSE)
            return DDERR_UNSUPPORTED;
        if (FAILED(flip))
            return flip;
    }
    turn(ring, n, t, 0);
    if (f->is_primary && !f->hal_flip) {
        DDHAL_FLIPDATA d = { &dd_gbl, &back->lcl, &f->lcl, flags | (waits ? 0 : DDFLIP_NOVSYNC), DD_OK, NULL, NULL, NULL };
        for (int i = 1; i < waits; i++)
            hel_vblank(0);
        ddrv->surf.Flip(&d);
        if (d.ddRVal == DDERR_WASSTILLDRAWING) {
            turn(ring, n, t, 1);
            return d.ddRVal;
        }
        if (FAILED(d.ddRVal)) {
            /* the card cannot pan after all: undo, then copy from now on */
            turn(ring, n, t, 1);
            return s_Flip(This, target_iface, flags);
        }
    }
    if (flip == S_FALSE && FAILED(flip = ovl_changed(f, 1))) {
        turn(ring, n, t, 1);
        return flip;
    }
    TOUCH(f);
    dd_changes.surfaces++;              /* the pages changed their memory */
    if (dd_fps)
        fps_flipped(f);
    return DD_OK;
}
