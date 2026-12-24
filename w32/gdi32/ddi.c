/* GDI32.DLL for win98rw: the display driver part that DirectDraw shares
 * with GDI (w32/lib/w98disp.h). In Windows 98 the display driver owns the
 * video modes and DirectDraw asks it for a mode change; here GDI32 is that
 * driver. It reads the VESA mode list once, maps the card's memory once
 * (the mapping is in the shared arena, as GDI32 is, so every process uses
 * the same one) and sets modes through the video BIOS.
 *
 * While DirectDraw has the display in a linear mode of 8, 16, 24 or 32
 * bits, GDI draws on the screen in that mode, as in Windows 98 (a game's
 * GDI menu or message box shows over its full-screen mode). In Mode X,
 * mode 13h and other depths GDI keeps drawing, but into a shadow buffer of
 * the desktop's size, and leaves the DAC alone. When DirectDraw gives the
 * display back, USER32 sets GDI's mode again and repaints.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "bank.h"
#include "../lib/portio.h"
#pragma GCC optimize("Os")        /* rarely called: small rather than fast */

#define MAX_MODES 96
struct w98rw_mode vbe_modes[MAX_MODES];
int vbe_nmodes;
u16 vbe_ver;
int dd_owned;
int dd_follow;
static int scanned;
static u32 vram_bytes;                  /* VBE total memory */
static struct { u32 phys, size; u8 *lin; } maps[2];
static u8 *shadow, *desk_bits;
static u8 *bank_fb;                     /* shared by GDI and the DD primary */
static u32 bank_step, bank_size;        /* units per 64 KiB, largest visible page */
static const struct w98rw_mode *bank_mode;
static int bank_lock;
int bank_dirty;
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
 * 16, 24 and 32 bpp, including windowed VBE 1.2 modes, and VGA mode 13h */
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
        /* W98RW_VBEBANK=1: the bank window of VBE 1.2 on any card (tests) */
        char bk[4];
        DWORD len = GetEnvironmentVariableA("W98RW_VBEBANK", bk, sizeof bk);
        if (len && len < sizeof bk && bk[0] == '1')
            vbe_ver = 0x102;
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
            if ((attr & 0x19) != 0x19 || !m.w || !m.h || !m.pitch)
                continue;               /* supported, colour, graphics */
            if (vbe_ver >= 0x200 && (!(attr & 0x80) || !m.phys))
                continue;               /* keep VBE 2+ on the linear path */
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
            if (vbe_ver < 0x200) {
                /* VBE 1.2 has no PhysBasePtr. Accept a writable 64 KiB
                 * window A with an integral number of steps per window. */
                u32 gran = *(u16 *)(xb + 4);
                u32 bytes = m.pitch * m.h;
                if (vbe_ver < 0x102 || !(attr & 2) || (xb[2] & 5) != 5 || *(u16 *)(xb + 8) != 0xA000 ||
                    *(u16 *)(xb + 6) != 64 || !gran || 64 % gran ||
                    (bank_step && bank_step != 64 / gran) ||
                    m.pitch < (u32)m.w * (m.bpp / 8) || bytes > vram_bytes || bytes > VBE_MAP_MAX)
                    continue;
                bank_step = 64 / gran;
                if (bytes > bank_size)
                    bank_size = bytes;
                m.flags |= W98RW_MODE_BANK;
                m.phys = 0xA0000;
            }
            if (m.w == 320 && m.h == 200 && m.bpp == 8)
                have13 = 1;
            add_mode(&m);
        }
    }
    if (!have13) {
        struct w98rw_mode m = { 320, 200, 8, 0x13, 320, 0, 0, 0, W98RW_MODE_13H, 0xA0000 };
        add_mode(&m);
    }
    /* Mode X: the unchained VGA modes, where the card has no VESA mode of
     * that size (W98RW_MODEX=1: always, in place of the VESA one) */
    char mx[4];
    DWORD n = GetEnvironmentVariableA("W98RW_MODEX", mx, sizeof mx);
    int force = n && n < sizeof mx && mx[0] == '1';
    static const WORD xm[4][2] = { { 320, 240 }, { 320, 400 }, { 360, 240 }, { 360, 480 } };
    for (int k = 0; k < 4; k++) {
        int have = 0;
        for (int i = 0; i < vbe_nmodes; i++)
            if (vbe_modes[i].w == xm[k][0] && vbe_modes[i].h == xm[k][1] && vbe_modes[i].bpp == 8) {
                if (force) {
                    for (int j = i; j + 1 < vbe_nmodes; j++)
                        vbe_modes[j] = vbe_modes[j + 1];
                    vbe_nmodes--;
                } else
                    have = 1;
                break;
            }
        if (!have) {
            struct w98rw_mode m = { xm[k][0], xm[k][1], 8, 0x13, xm[k][0], 0, 0, 0, W98RW_MODE_X, 0xA0000 };
            add_mode(&m);
        }
    }
    dbgout("gdi: %d video modes, %u KiB of video memory\n", vbe_nmodes, vram_bytes >> 10);
    accel_init();                   /* our chip driver, if we have one for the card */
}

/* the card's memory, mapped once for all processes */
u8 *vbe_map(const struct w98rw_mode *m)
{
    if (m->flags & W98RW_MODE_BANK) {
        if (!bank_fb)
            bank_fb = mem_alloc(bank_size);
        return bank_fb;
    }
    if (m->flags & (W98RW_MODE_13H | W98RW_MODE_X))
        return (u8 *)0xA0000;
    for (int i = 0; i < 2; i++)
        if (maps[i].lin && maps[i].phys == m->phys)
            return maps[i].lin;
    u32 size = vram_bytes;
    if (size < m->pitch * m->h)
        size = m->pitch * m->h;
    if (size > VBE_MAP_MAX)
        size = VBE_MAP_MAX;
    for (int i = 0; i < 2; i++)
        if (!maps[i].lin) {
            maps[i].lin = map_phys ? map_phys(m->phys, size) : NULL;
            maps[i].phys = m->phys;
            maps[i].size = size;
            return maps[i].lin;
        }
    return map_phys ? map_phys(m->phys, m->pitch * m->h) : NULL;
}

int vbe_mapped_span(u32 phys, u8 *fb, u32 size)
{
    for (int i = 0; i < 2; i++)
        if (maps[i].lin == fb && maps[i].phys == phys && maps[i].size >= size)
            return 1;
    return 0;
}

u32 vbe_phys(const struct w98rw_mode *m) { return m->phys; }
u32 vbe_vram_bytes(void) { return vram_bytes; }
void vbe_set_vram_bytes(u32 n) { vram_bytes = n; }

static u32 vram_of(const struct w98rw_mode *m)
{
    if (m->flags & W98RW_MODE_BANK)
        return m->pitch * m->h;
    if (m->flags & W98RW_MODE_X)
        return (u32)m->w * m->h;                /* the shadow: no room for more */
    if (m->flags & W98RW_MODE_13H)
        return 65536;
    u32 v = vram_bytes;
    if (v < m->pitch * m->h)
        v = m->pitch * m->h;
    return v > 64u << 20 ? 64u << 20 : v;
}

/* ---------------------------------------------------------------- Mode X
 * Mode 13h with chain-4 off: every pixel x of a row lies in plane x & 3 at
 * byte x / 4, the sequencer's map mask picks the planes a write goes to.
 * The CRTC values for 240 and 480 lines and 360 columns are the ones the
 * VGA register documentation gives for these modes. DirectDraw sees a
 * linear system memory copy (W98RW_DISP_SHADOW); W98RW_DispUpdate copies
 * a rectangle of it to the planes, four passes of one plane each. */
static u8 *mx_shadow;
static int mx_w, mx_h;

static void crtc(u8 i, u8 v) { outb(0x3D4, i); outb(0x3D5, v); }

static void modex_set(const struct w98rw_mode *m)
{
    struct rm r = { 0 };
    r.eax = 0x0013;
    rm_int(0x10, &r);
    outb(0x3C4, 4); outb(0x3C5, 0x06);        /* chain-4 and odd/even off */
    outb(0x3D4, 0x11); outb(0x3D5, inb(0x3D5) & 0x7F);  /* unlock CRTC 0-7 */
    crtc(0x14, 0x00);                           /* no doubleword addressing */
    crtc(0x17, 0xE3);                           /* byte mode */
    int lines480 = m->h == 240 || m->h == 480;
    if (m->w == 360 || lines480) {
        outb(0x3C4, 0); outb(0x3C5, 0x01);    /* synchronous reset for the clock change */
        outb(0x3C2, (u8)((lines480 ? 0xE3 : 0x63) | (m->w == 360 ? 0x04 : 0x00)));
        outb(0x3C4, 0); outb(0x3C5, 0x03);
    }
    if (m->w == 360) {
        static const u8 hv[6] = { 0x6B, 0x59, 0x5A, 0x8E, 0x5E, 0x8A };
        for (int i = 0; i < 6; i++)
            crtc((u8)i, hv[i]);
    }
    if (lines480) {
        crtc(0x06, 0x0D); crtc(0x07, 0x3E); crtc(0x10, 0xEA); crtc(0x11, 0xAC);
        crtc(0x12, 0xDF); crtc(0x15, 0xE7); crtc(0x16, 0x06);
    }
    crtc(0x09, (u8)(m->h == 240 ? 0x41 : 0x40));   /* 240: each line twice; 400/480: once */
    crtc(0x13, (u8)(m->w / 8));                 /* offset: words of a row */
    outb(0x3C4, 2); outb(0x3C5, 0x0F);        /* all planes: clear the memory */
    memset((void *)0xA0000, 0, 65536);
    mx_w = m->w; mx_h = m->h;
}

static void modex_update(const RECT *rc)
{
    if (!mx_shadow)
        return;
    int x0 = 0, y0 = 0, x1 = mx_w, y1 = mx_h;
    if (rc) {
        x0 = imax(rc->left, 0) & ~3; y0 = imax(rc->top, 0);
        x1 = imin(rc->right, mx_w); y1 = imin(rc->bottom, mx_h);
    }
    if (x0 >= x1 || y0 >= y1)
        return;
    int bpl = mx_w / 4;                         /* bytes of a row in each plane */
    for (int p = 0; p < 4; p++) {
        outb(0x3C4, 2); outb(0x3C5, (u8)(1 << p));
        for (int y = y0; y < y1; y++) {
            const u8 *s = mx_shadow + y * mx_w + x0 + p;
            u8 *d = (u8 *)0xA0000 + y * bpl + x0 / 4;
            int n = (x1 - x0 - p + 3) / 4;
            for (int i = 0; i < n; i++, s += 4)
                d[i] = *s;
        }
    }
}

/* For VBE 1.2 pages the BIOS selects which part of VRAM is visible
 * at A0000h. The primary surface itself stays in shared memory. */
static u8 *bank_select(unsigned pos)
{
    struct rm r = { 0 };
    r.eax = 0x4F05; r.edx = pos;
    if (rm_int(0x10, &r) || (r.eax & 0xFFFF) != 0x004F)
        return NULL;
    return (u8 *)0xA0000;
}

int vbe_set(const struct w98rw_mode *m)
{
    accel_vlb_leave();
    struct rm s = { 0 };
    int banked = m->flags & W98RW_MODE_BANK;
    /* VBE 2.0 bit 15 keeps the card's memory: only the visible page is
     * cleared, as on Windows 98 SE, where an offscreen surface keeps its
     * bytes across a mode change (LOSTPROBE). Clearing all of a 16 MiB
     * card through the BIOS also cost time on every mode change. */
    s.eax = 0x4F02; s.ebx = (u32)m->num | (banked ? 0 : 0xC000);
    if (rm_int(0x10, &s) || (s.eax & 0xFFFF) != 0x004F)
        return 0;
    if (!banked) {
        u8 *fb = vbe_map(m);
        if (fb)
            memset(fb, 0, m->pitch * m->h);
    }
    if (banked) {
        u32 last = (m->pitch * m->h - 1) >> 16;
        if ((last && !bank_select(last * bank_step)) || !bank_select(0))
            return 0;
    }
    bank_mode = banked ? m : NULL;
    bank_dirty = banked;
    return 1;
}

static void bank_update(const RECT *rc)
{
    const struct w98rw_mode *m = bank_mode;
    if (!m || !bank_fb || screen_away)
        return;
    u32 start = 0, width = m->pitch, rows = m->h;
    if (rc) {
        int x = imax(0, rc->left), y = imax(0, rc->top);
        int right = imin(m->w, rc->right), bottom = imin(m->h, rc->bottom);
        if (x >= right || y >= bottom)
            return;
        start = y * m->pitch + x * (m->bpp / 8);
        width = (right - x) * (m->bpp / 8);
        rows = bottom - y;
    }
    while (__sync_lock_test_and_set(&bank_lock, 1))
        Sleep(0);
    if (!rc)
        bank_dirty = 0;
    if (!bank_copy(bank_fb, bank_step, m->pitch, start, width, rows, bank_select))
        bank_dirty = 1;
    __sync_lock_release(&bank_lock);
}

/* the desktop is drawn in bank_fb, not on the card */
int bank_desktop(void) { return bank_fb && screen.bits == bank_fb; }

/* USER32 updates the cursor after GDI drawing. GdiFlush can also
 * present a batch explicitly. Never write over Mode X or a DOS VM. */
void bank_flush(void)
{
    if (bank_dirty && screen.bits == bank_fb && (!dd_owned || dd_follow))
        bank_update(NULL);
}

EXPORT void WINAPI W98RW_DispUpdate(const RECT *r)
{
    if (dd_owned && cur_mode && (cur_mode->flags & W98RW_MODE_X))
        modex_update(r);
    else if (dd_owned && cur_mode && (cur_mode->flags & W98RW_MODE_BANK))
        bank_update(r);
    else if (!dd_owned && bank_desktop())
        bank_update(r);
}

/* With a hosted display driver that has a registry list, its modes
 * (those it validates) and the VGA modes; else the card's VBE list. */
EXPORT int WINAPI W98RW_DispModes(struct w98rw_mode *out, int max)
{
    disp_init();
    vbe_scan();
    const struct w98rw_mode *l;
    int nd = disp_driver_modes(&l), n = 0;
    if (nd < 0) {
        for (int i = 0; i < vbe_nmodes && i < max; i++)
            out[i] = vbe_modes[i];
        return vbe_nmodes;
    }
    for (int i = 0; i < nd; i++)
        if (!(l[i].flags & W98RW_MODE_OTHERDRV)) {
            if (n < max)
                out[n] = l[i];
            n++;
        }
    /* the VGA modes the runtime adds: 320x200x8 and Mode X */
    for (int i = 0; i < vbe_nmodes; i++)
        if ((vbe_modes[i].flags & (W98RW_MODE_13H | W98RW_MODE_X)) ||
            (vbe_modes[i].w == 320 && vbe_modes[i].h == 200 && vbe_modes[i].bpp == 8)) {
            if (n < max)
                out[n] = vbe_modes[i];
            n++;
        }
    return n;
}

/* a mode the hosted driver sets for DirectDraw (it validates it) */
static const struct w98rw_mode *driver_mode_for(const struct w98rw_mode *m)
{
    static struct w98rw_mode k;
    const struct w98rw_mode *l;
    int nd = disp_driver_modes(&l);
    if (nd < 0 || (m->flags & (W98RW_MODE_13H | W98RW_MODE_X)) ||
        (m->bpp != 8 && m->bpp != 16 && m->bpp != 24 && m->bpp != 32))
        return NULL;
    int v = drv_validate(m->w, m->h, m->bpp), listed = 0;
    for (int i = 0; i < nd; i++)
        if (l[i].w == m->w && l[i].h == m->h && l[i].bpp == m->bpp && !(l[i].flags & W98RW_MODE_OTHERDRV))
            listed = 1;
    if (v > 0 || (v < 0 && !listed))
        return NULL;
    memset(&k, 0, sizeof k);
    k.w = m->w; k.h = m->h; k.bpp = m->bpp;
    k.pitch = (DWORD)m->w * ((m->bpp + 7) / 8);
    k.rmask = m->rmask; k.gmask = m->gmask; k.bmask = m->bmask;
    k.flags = W98RW_MODE_DRIVER;
    return &k;
}

EXPORT BOOL WINAPI W98RW_DispInfo(struct w98rw_disp *d)
{
    disp_init();
    drv_dev_ddraw();
    if (dd_owned) {
        *d = cur;
        return TRUE;
    }
    memset(d, 0, sizeof *d);
    d->w = screen.w; d->h = screen.h; d->bpp = screen.bpp; d->pitch = screen.pitch;
    d->rmask = screen.rmask; d->gmask = screen.gmask; d->bmask = screen.bmask;
    d->fb = screen.bits;
    if (drv_on)
        d->flags |= W98RW_DISP_DRIVER | (drv_banked ? W98RW_DISP_BANKED : 0);
    if (bank_fb && screen.bits == bank_fb)
        d->flags |= W98RW_DISP_SHADOW;
    d->vram_size = (u32)(screen.pitch * screen.h);
    for (int i = 0; i < vbe_nmodes; i++)
        if (screen.is_screen && vbe_map(&vbe_modes[i]) == screen.bits &&
            vbe_modes[i].w == screen.w && vbe_modes[i].h == screen.h && vbe_modes[i].bpp == screen.bpp)
            d->vram_size = vram_of(&vbe_modes[i]);
    d->vram_size = accel_vlb_vram(d->fb, d->vram_size);
    return TRUE;
}

/* GDI follows DirectDraw's mode: setting it reset the DAC, and GDI's
 * system palette (the desktop's colours, or what a program realizes or
 * puts in DirectDraw's palette meanwhile) is the screen's palette there.
 * The desktop's colours are kept here and come back with the desktop. */
static RGBQUAD follow_pal[256];
static int follow_pal_kept;

static void follow_palette(void)
{
    if (!follow_pal_kept) {
        memcpy(follow_pal, screen_pal, sizeof follow_pal);
        follow_pal_kept = 1;
    }
    if (screen.bpp == 8)
        dac_load(0, 256, screen_pal);
}

static void unfollow_palette(void)
{
    if (!follow_pal_kept)
        return;
    follow_pal_kept = 0;
    pal_claim(0);
    disp_set_pal(0, 256, follow_pal);
}

/* DirectDraw takes the display and sets mode m, or gives it back (m NULL) */
EXPORT BOOL WINAPI W98RW_DispSetMode(const struct w98rw_mode *m, struct w98rw_disp *d)
{
    disp_init();
    vbe_scan();
    if (!m) {
        if (!dd_owned)
            return TRUE;
        accel_vlb_leave();
        if (dd_follow) {
            disp_unfollow();
            dd_follow = 0;
            dd_owned = 0;
            unfollow_palette();
            cur_mode = NULL;
            /* the desktop's own mode may stay without a mode set */
            if (desk_mode && !drv_on)
                accel_vlb_mode(desk_mode, screen.bits);
            cursor_update();
            return TRUE;            /* USER32's W98RW_UserScreenRestored sets GDI's mode */
        }
        screen.bits = desk_bits;
        mem_free(shadow);
        shadow = NULL;
        mem_free(mx_shadow);
        mx_shadow = NULL;
        dd_owned = 0;
        cur_mode = NULL;
        return TRUE;                /* USER32's W98RW_UserScreenRestored sets GDI's mode */
    }
    const struct w98rw_mode *k = NULL;
    for (int i = 0; i < vbe_nmodes; i++)
        if (vbe_modes[i].w == m->w && vbe_modes[i].h == m->h && vbe_modes[i].bpp == m->bpp &&
            (!m->rmask || vbe_modes[i].rmask == m->rmask))
            k = &vbe_modes[i];
    /* the driver's own mode first, VBE when the driver refuses it */
    const struct w98rw_mode *kd = (!dd_owned || dd_follow) ? driver_mode_for(m) : NULL;
    u8 *fb;
    if (kd && disp_follow(kd)) {
        dd_owned = dd_follow = 1;
        follow_palette();
        cursor_update();
        mem_free(mx_shadow);
        mx_shadow = NULL;
        fb = screen.bits;
        k = kd;
        goto mode_is_set;
    }
    if (!k || !rm_int)
        return FALSE;
    fb = vbe_map(k);
    if (!fb)
        return FALSE;
    if ((!dd_owned || dd_follow) && disp_follow(k)) {
        dd_owned = dd_follow = 1;
        follow_palette();
        cursor_update();
        mem_free(mx_shadow);
        mx_shadow = NULL;
        fb = screen.bits;
        goto mode_is_set;
    }
    if (dd_follow) {                    /* one GDI cannot draw in: a shadow from here */
        disp_unfollow();
        dd_follow = 0;
        dd_owned = 0;
        unfollow_palette();
    }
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
        cursor_update();            /* the chip's cursor goes */
    }
    accel_vlb_leave();
    struct rm r = { 0 };
    if (k->flags & W98RW_MODE_X) {
        if (!mx_shadow || mx_w * mx_h != k->w * k->h) {
            mem_free(mx_shadow);
            mx_shadow = mem_alloc((unsigned)(k->w * k->h));
            if (!mx_shadow)
                return FALSE;
        }
        memset(mx_shadow, 0, (unsigned)(k->w * k->h));
        modex_set(k);
        fb = mx_shadow;
    } else if (k->flags & W98RW_MODE_13H) {
        mem_free(mx_shadow);
        mx_shadow = NULL;
        r.eax = 0x0013;
        rm_int(0x10, &r);
    } else {
        mem_free(mx_shadow);
        mx_shadow = NULL;
        if (!vbe_set(k)) {
            dbgout("gdi: DirectDraw mode %x failed\n", k->num);
            return FALSE;
        }
    }
    dac_vga = !(k->flags & W98RW_MODE_NOVGA);
    accel_vlb_mode(k, fb);
mode_is_set:
    cur_mode = k;
    memset(&cur, 0, sizeof cur);
    cur.w = k->w; cur.h = k->h; cur.bpp = k->bpp; cur.pitch = (int)k->pitch;
    cur.rmask = k->rmask; cur.gmask = k->gmask; cur.bmask = k->bmask;
    cur.fb = fb;
    if (k->flags & W98RW_MODE_DRIVER) {     /* what the driver set: its PDEVICE */
        cur.pitch = screen.pitch;
        cur.rmask = screen.rmask; cur.gmask = screen.gmask; cur.bmask = screen.bmask;
        /* the card's memory, not just the screen: DirectDraw's heap
         * lies behind it when the driver gives no table of its own */
        cur.vram_size = (DWORD)(screen.pitch * screen.h);
        if (vram_bytes > cur.vram_size)
            cur.vram_size = vram_bytes > 64u << 20 ? 64u << 20 : vram_bytes;
        cur.vram_size = accel_vlb_vram(fb, cur.vram_size);
    } else
        cur.vram_size = accel_vlb_vram(fb, vram_of(k));
    cur.flags = W98RW_DISP_DD;
    if (dd_follow)
        cur.flags |= W98RW_DISP_GDI;
    if (dd_follow && drv_on) {
        cur.flags |= W98RW_DISP_DRIVER | (drv_banked ? W98RW_DISP_BANKED : 0);
        bank_mode = NULL;
        bank_dirty = 0;
    } else if (k->flags & (W98RW_MODE_X | W98RW_MODE_BANK))
        cur.flags |= W98RW_DISP_SHADOW;
    else if (!(k->flags & W98RW_MODE_13H) && can_pan != 0)
        cur.flags |= W98RW_DISP_PAN;
    dbgout("gdi: DirectDraw mode %x %dx%dx%d\n", k->num, k->w, k->h, k->bpp);
    if (d)
        *d = cur;
    return TRUE;
}

/* GDI's Death and Resurrection (Win16 GDI, for SciTech WinDirect through
 * W16HOST): the program takes the display and sets modes itself; GDI
 * draws into memory meanwhile. Alive again, USER32 sets the desktop's
 * mode and palette and repaints everything (W98RW_UserScreenRestored). */
EXPORT BOOL WINAPI W98RW_GdiDeath(BOOL dead)
{
    disp_init();
    if (dead) {
        if (dd_owned)
            return TRUE;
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
        accel_vlb_leave();
        dd_owned = 1;
        cur_mode = NULL;
        cursor_update();
        dbgout("gdi: Death\n");
        return TRUE;
    }
    if (!dd_owned)
        return TRUE;
    W98RW_DispSetMode(NULL, NULL);
    dbgout("gdi: Resurrection\n");
    void (WINAPI *restored)(void) = (void *)GetProcAddress(GetModuleHandleA("USER32.DLL"), "W98RW_UserScreenRestored");
    if (restored)
        restored();
    return TRUE;
}

/* the display start, offset bytes into the frame buffer (page flipping) */
EXPORT BOOL WINAPI W98RW_DispSetStart(DWORD offset)
{
    if (!dd_owned || !cur_mode || !(cur.flags & W98RW_DISP_PAN) || !can_pan)
        return FALSE;
    if (offset > cur.vram_size || (DWORD)(cur.pitch * cur.h) > cur.vram_size - offset)
        return FALSE;
    if (accel_set_start(offset))
        goto shown;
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
shown:
    /* cur.fb stays at page zero for DirectDraw, and so does GDI: as on
     * Windows 98 SE, a screen DC draws on and reads the GDI surface (the
     * original page) whichever page a flip shows. A window painted
     * behind a flipping program does not reach the screen until the
     * program flips back to it (FlipToGDISurface). FSPROBE: a fill and
     * an erase of the full-screen window after a Flip stay invisible. */
    return TRUE;
}

/* Both palette exports accept a slice starting at e[0]. Only the
 * system palette changes the colours GDI uses for matching. */
static void set_dd_palette(int first, int n, const PALETTEENTRY *e, int dac_only)
{
    RGBQUAD q[256];
    if (first < 0 || first >= 256 || n <= 0)
        return;
    if (n > 256 - first)
        n = 256 - first;
    if (dac_only && (dd_owned ? cur.bpp : screen.bpp) != 8)
        return;
    if (!e) {
        /* Behind a shadow the desktop palette is unrelated to the screen. */
        if (dac_only && (!dd_owned || dd_follow))
            dac_load(first, n, &screen_pal[first]);
        return;
    }
    for (int i = 0; i < n; i++) {
        q[i].rgbRed = e[i].peRed; q[i].rgbGreen = e[i].peGreen; q[i].rgbBlue = e[i].peBlue;
        q[i].rgbReserved = 0;
    }
    pal_claim(1);
    if (dac_only || (dd_owned && !dd_follow))
        dac_load(first, n, q);
    else
        disp_set_pal(first, n, q);
}

EXPORT void WINAPI W98RW_DispSetDac(int first, int n, const PALETTEENTRY *e)
{
    set_dd_palette(first, n, e, 1);
}

EXPORT void WINAPI W98RW_DispSetPalette(int first, int n, const PALETTEENTRY *e)
{
    set_dd_palette(first, n, e, 0);
}
