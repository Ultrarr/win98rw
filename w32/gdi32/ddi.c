/* GDI32.DLL for win98rw: the display driver part that DirectDraw shares
 * with GDI (w32/lib/w98disp.h). In Windows 98 the display driver owns the
 * video modes and DirectDraw asks it for a mode change; here GDI32 is that
 * driver. It reads the VESA mode list once, maps the card's memory once
 * (the mapping is in the shared arena, as GDI32 is, so every process uses
 * the same one) and sets modes through the video BIOS.
 *
 * While DirectDraw has the display, GDI keeps drawing, but into a shadow
 * buffer of the desktop's size, and leaves the DAC alone; when DirectDraw
 * gives the display back, USER32 sets GDI's mode again and repaints.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define MAX_MODES 96
struct w98rw_mode vbe_modes[MAX_MODES];
int vbe_nmodes;
u16 vbe_ver;
int dd_owned;
static int scanned;
static u32 vram_bytes;                  /* VBE total memory */
static struct { u32 phys; u8 *lin; } maps[2];
static u8 *shadow, *desk_bits;
static struct w98rw_disp cur;           /* DirectDraw's mode while dd_owned */
static const struct w98rw_mode *cur_mode;
static int can_pan = -1;                /* 4F07 works (-1: not tried) */

static int mode_cmp(const struct w98rw_mode *a, const struct w98rw_mode *b)
{
    if (a->bpp != b->bpp) return a->bpp - b->bpp;
    if (a->w != b->w) return a->w - b->w;
    if (a->h != b->h) return a->h - b->h;
    return (int)(a->rmask > b->rmask) - (int)(a->rmask < b->rmask);
}

static void add_mode(const struct w98rw_mode *m)
{
    for (int i = 0; i < vbe_nmodes; i++)
        if (vbe_modes[i].w == m->w && vbe_modes[i].h == m->h && vbe_modes[i].bpp == m->bpp &&
            vbe_modes[i].rmask == m->rmask)
            return;                     /* the same mode under another number */
    if (vbe_nmodes >= MAX_MODES)
        return;
    int i = vbe_nmodes++;
    while (i > 0 && mode_cmp(&vbe_modes[i - 1], m) > 0) {
        vbe_modes[i] = vbe_modes[i - 1];
        i--;
    }
    vbe_modes[i] = *m;
}

static u32 field_mask(int size, int pos)
{
    return size <= 0 ? 0 : ((size >= 32 ? 0xFFFFFFFFu : (1u << size) - 1)) << pos;
}

/* the modes of the card, once: packed pixel 8 bpp and direct colour 15,
 * 16, 24 and 32 bpp with a linear frame buffer, and VGA mode 13h */
void vbe_scan(void)
{
    if (scanned)
        return;
    scanned = 1;
    if (!rm_int || !xfer)
        return;
    WORD seg;
    DWORD xsize;
    u8 *xb = xfer(&seg, &xsize);
    u16 xoff = (u16)((u32)xb - ((u32)seg << 4));
    memset(xb, 0, 512);
    memcpy(xb, "VBE2", 4);
    struct rm r = { 0 };
    r.eax = 0x4F00; r.es = seg; r.edi = xoff;
    int have13 = 0;
    if (!rm_int(0x10, &r) && (r.eax & 0xFFFF) == 0x004F && !memcmp(xb, "VESA", 4)) {
        vbe_ver = *(u16 *)(xb + 4);
        vram_bytes = (u32)*(u16 *)(xb + 18) << 16;
        u32 fp = *(u32 *)(xb + 14);
        const u16 *list = (const u16 *)(((fp >> 16) << 4) + (fp & 0xFFFF));
        u16 nums[128];
        int nm = 0;
        while (nm < 128 && list[nm] != 0xFFFF)
            nums[nm] = list[nm], nm++;
        for (int i = 0; i < nm; i++) {
            memset(xb, 0, 256);
            struct rm q = { 0 };
            q.eax = 0x4F01; q.ecx = nums[i]; q.es = seg; q.edi = xoff;
            if (rm_int(0x10, &q) || (q.eax & 0xFFFF) != 0x004F)
                continue;
            u16 attr = *(u16 *)xb;
            int bpp = xb[25], model = xb[27];
            struct w98rw_mode m = { 0 };
            m.w = *(u16 *)(xb + 18); m.h = *(u16 *)(xb + 20); m.num = nums[i];
            m.phys = *(u32 *)(xb + 40);
            m.pitch = vbe_ver >= 0x300 && *(u16 *)(xb + 50) ? *(u16 *)(xb + 50) : *(u16 *)(xb + 16);
            if ((attr & 0x99) != 0x99 || !m.phys || !m.pitch)
                continue;               /* supported, colour, graphics, LFB */
            if (attr & 0x20)
                m.flags |= W98RW_MODE_NOVGA;
            if (bpp == 8 && model == 4) {
                m.bpp = 8;
            } else if ((model == 6 || model == 4) && (bpp == 15 || bpp == 16 || bpp == 24 || bpp == 32)) {
                m.rmask = field_mask(xb[31], xb[32]);
                m.gmask = field_mask(xb[33], xb[34]);
                m.bmask = field_mask(xb[35], xb[36]);
                if (!m.rmask || !m.gmask || !m.bmask) {     /* VBE 1.2 without masks */
                    if (bpp == 15) { m.rmask = 0x7C00; m.gmask = 0x3E0; m.bmask = 0x1F; }
                    else if (bpp == 16) { m.rmask = 0xF800; m.gmask = 0x7E0; m.bmask = 0x1F; }
                    else { m.rmask = 0xFF0000; m.gmask = 0xFF00; m.bmask = 0xFF; }
                }
                m.bpp = bpp == 15 ? 16 : (WORD)bpp;
            } else
                continue;
            if (m.w == 320 && m.h == 200 && m.bpp == 8)
                have13 = 1;
            add_mode(&m);
        }
    }
    if (!have13) {
        struct w98rw_mode m = { 320, 200, 8, 0x13, 320, 0, 0, 0, W98RW_MODE_13H, 0xA0000 };
        add_mode(&m);
    }
    dbgout("gdi: %d video modes, %u KiB of video memory\n", vbe_nmodes, vram_bytes >> 10);
    accel_init();                   /* our chip driver, if we have one for the card */
}

/* the card's memory, mapped once for all processes */
u8 *vbe_map(const struct w98rw_mode *m)
{
    if (m->flags & W98RW_MODE_13H)
        return (u8 *)0xA0000;
    for (int i = 0; i < 2; i++)
        if (maps[i].lin && maps[i].phys == m->phys)
            return maps[i].lin;
    u32 size = vram_bytes;
    if (size < m->pitch * m->h)
        size = m->pitch * m->h;
    if (size > 64u << 20)
        size = 64u << 20;
    for (int i = 0; i < 2; i++)
        if (!maps[i].lin) {
            maps[i].lin = map_phys ? map_phys(m->phys, size) : NULL;
            maps[i].phys = m->phys;
            return maps[i].lin;
        }
    return map_phys ? map_phys(m->phys, m->pitch * m->h) : NULL;
}

u32 vbe_phys(const struct w98rw_mode *m) { return m->phys; }
u32 vbe_vram_bytes(void) { return vram_bytes; }
void vbe_set_vram_bytes(u32 n) { vram_bytes = n; }

static u32 vram_of(const struct w98rw_mode *m)
{
    if (m->flags & W98RW_MODE_13H)
        return 65536;
    u32 v = vram_bytes;
    if (v < m->pitch * m->h)
        v = m->pitch * m->h;
    return v > 64u << 20 ? 64u << 20 : v;
}

EXPORT int WINAPI W98RW_DispModes(struct w98rw_mode *out, int max)
{
    disp_init();
    vbe_scan();
    for (int i = 0; i < vbe_nmodes && i < max; i++)
        out[i] = vbe_modes[i];
    return vbe_nmodes;
}

EXPORT BOOL WINAPI W98RW_DispInfo(struct w98rw_disp *d)
{
    disp_init();
    if (dd_owned) {
        *d = cur;
        return TRUE;
    }
    memset(d, 0, sizeof *d);
    d->w = screen.w; d->h = screen.h; d->bpp = screen.bpp; d->pitch = screen.pitch;
    d->rmask = screen.rmask; d->gmask = screen.gmask; d->bmask = screen.bmask;
    d->fb = screen.bits;
    d->vram_size = (u32)(screen.pitch * screen.h);
    for (int i = 0; i < vbe_nmodes; i++)
        if (screen.is_screen && vbe_map(&vbe_modes[i]) == screen.bits &&
            vbe_modes[i].w == screen.w && vbe_modes[i].h == screen.h && vbe_modes[i].bpp == screen.bpp)
            d->vram_size = vram_of(&vbe_modes[i]);
    return TRUE;
}

/* DirectDraw takes the display and sets mode m, or gives it back (m NULL) */
EXPORT BOOL WINAPI W98RW_DispSetMode(const struct w98rw_mode *m, struct w98rw_disp *d)
{
    disp_init();
    vbe_scan();
    if (!m) {
        if (!dd_owned)
            return TRUE;
        screen.bits = desk_bits;
        mem_free(shadow);
        shadow = NULL;
        dd_owned = 0;
        cur_mode = NULL;
        return TRUE;                /* USER32's W98RW_UserScreenRestored sets GDI's mode */
    }
    const struct w98rw_mode *k = NULL;
    for (int i = 0; i < vbe_nmodes; i++)
        if (vbe_modes[i].w == m->w && vbe_modes[i].h == m->h && vbe_modes[i].bpp == m->bpp &&
            (!m->rmask || vbe_modes[i].rmask == m->rmask))
            k = &vbe_modes[i];
    if (!k || !rm_int)
        return FALSE;
    u8 *fb = vbe_map(k);
    if (!fb)
        return FALSE;
    if (!dd_owned) {
        if (screen.is_screen) {
            cursor_hide();
            drv_sync();
            shadow = mem_alloc((unsigned)(screen.pitch * screen.h));
            if (!shadow)
                return FALSE;
            desk_bits = screen.bits;
            screen.bits = shadow;
        } else
            desk_bits = screen.bits;
        dd_owned = 1;
    }
    struct rm r = { 0 };
    if (k->flags & W98RW_MODE_13H) {
        r.eax = 0x0013;
        rm_int(0x10, &r);
    } else {
        r.eax = 0x4F02; r.ebx = (u32)k->num | 0x4000;
        if (rm_int(0x10, &r) || (r.eax & 0xFFFF) != 0x004F) {
            dbgout("gdi: DirectDraw mode %x failed (%x)\n", k->num, r.eax & 0xFFFF);
            return FALSE;
        }
    }
    dac_vga = !(k->flags & W98RW_MODE_NOVGA);
    cur_mode = k;
    memset(&cur, 0, sizeof cur);
    cur.w = k->w; cur.h = k->h; cur.bpp = k->bpp; cur.pitch = (int)k->pitch;
    cur.rmask = k->rmask; cur.gmask = k->gmask; cur.bmask = k->bmask;
    cur.fb = fb;
    cur.vram_size = vram_of(k);
    cur.flags = W98RW_DISP_DD;
    if (!(k->flags & W98RW_MODE_13H) && can_pan != 0)
        cur.flags |= W98RW_DISP_PAN;
    dbgout("gdi: DirectDraw mode %x %dx%dx%d\n", k->num, k->w, k->h, k->bpp);
    if (d)
        *d = cur;
    return TRUE;
}

/* the display start, offset bytes into the frame buffer (page flipping) */
EXPORT BOOL WINAPI W98RW_DispSetStart(DWORD offset)
{
    if (!dd_owned || !cur_mode || (cur_mode->flags & W98RW_MODE_13H) || !can_pan)
        return FALSE;
    u32 bpp = (cur_mode->bpp + 7) / 8;
    struct rm r = { 0 };
    r.eax = 0x4F07; r.ebx = 0;
    r.edx = offset / cur_mode->pitch;
    r.ecx = (offset % cur_mode->pitch) / bpp;
    if (rm_int(0x10, &r) || (r.eax & 0xFFFF) != 0x004F) {
        dbgout("gdi: VBE 4F07 failed (%x), DirectDraw flips by copying\n", r.eax & 0xFFFF);
        can_pan = 0;
        cur.flags &= ~W98RW_DISP_PAN;
        return FALSE;
    }
    can_pan = 1;
    return TRUE;
}

/* the DAC for DirectDraw's palette; while GDI has the screen, GDI's
 * palette (so GDI keeps matching colours to it) */
EXPORT void WINAPI W98RW_DispSetPalette(int first, int n, const PALETTEENTRY *e)
{
    RGBQUAD q[256];
    if (first < 0 || first >= 256 || n <= 0)
        return;
    if (first + n > 256)
        n = 256 - first;
    for (int i = 0; i < n; i++) {
        q[i].rgbRed = e[i].peRed; q[i].rgbGreen = e[i].peGreen; q[i].rgbBlue = e[i].peBlue;
        q[i].rgbReserved = 0;
    }
    if (dd_owned)
        dac_load(first, n, q);
    else
        disp_set_pal(first, n, q);
}
