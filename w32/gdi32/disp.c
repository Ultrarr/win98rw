/* GDI32.DLL for win98rw: the display. On first use it looks for a VESA
 * (VBE 2.0+) mode with a linear frame buffer in the size and depth the
 * registry names (HKLM\Config\0001\Display\Settings, Resolution and
 * BitsPerPixel, where Windows 98 keeps them; W98RW_VIDEO=WxH or WxHxBPP
 * overrides them), 640x480x8 when there is no such mode, maps the frame
 * buffer and draws there directly, as the display drivers of Windows 98
 * do. The desktop can be 8, 16 (5-6-5, or 5-5-5 when the card has only
 * that), 24 or 32 bits per pixel; ChangeDisplaySettings sets another mode
 * at run time (W98RW_GdiSetMode). Without VBE it uses VGA mode 13h
 * (320x200). W98RW_VIDEO=off keeps the text screen and draws into memory
 * (for tests and for programs that only print).
 *
 * The desktop palette has 20 static colours at 0-9 and 246-255 and
 * 236 entries that applications can replace by realizing palettes.
 * In the deeper modes the same table stays GDI's logical palette
 * (for 8 bpp bitmaps that use the screen's colours) and the DAC is not
 * touched.
 * The fonts are in font.c; the BIOS 8x16 and 8x8 character sets are their
 * stand-in.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "../lib/portio.h"
#include "../../common/vidmode.h"

struct surf screen;
RGBQUAD screen_pal[256];
u32 screen_pal_gen = 1;
int screen_ready;
u8 font16[256 * 16], font8[256 * 8];
static int mode_set;
static BOOL (WINAPI *display_depth)(DWORD);
static BOOL (WINAPI *display_mode)(DWORD, DWORD, DWORD);
const struct w98rw_mode *desk_mode;  /* the desktop's VBE mode; NULL: 13h or none */
int dac_vga = 1;

int (WINAPI *rm_int)(int, void *);
void *(WINAPI *xfer)(WORD *, DWORD *);
void *(WINAPI *map_phys)(DWORD, DWORD);

static const u8 static20[20][3] = {
    {0, 0, 0}, {128, 0, 0}, {0, 128, 0}, {128, 128, 0}, {0, 0, 128},
    {128, 0, 128}, {0, 128, 128}, {192, 192, 192}, {192, 220, 192}, {166, 202, 240},
    {255, 251, 240}, {160, 160, 164}, {128, 128, 128}, {255, 0, 0}, {0, 255, 0},
    {255, 255, 0}, {0, 0, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
};

void disp_static_pal(RGBQUAD *pal)
{
    for (int i = 0; i < 10; i++) {
        pal[i].rgbRed = static20[i][0];
        pal[i].rgbGreen = static20[i][1];
        pal[i].rgbBlue = static20[i][2];
        pal[246 + i].rgbRed = static20[10 + i][0];
        pal[246 + i].rgbGreen = static20[10 + i][1];
        pal[246 + i].rgbBlue = static20[10 + i][2];
    }
    /* SE starts at the second colour of a seven-level cube, red
     * varying fastest. The high static entries cut the cube short. */
    for (int i = 10; i < 246; i++) {
        int n = i - 9;
        pal[i].rgbRed = (u8)(63 + 32 * (n % 7));
        pal[i].rgbGreen = (u8)(63 + 32 * (n / 7 % 7));
        pal[i].rgbBlue = (u8)(63 + 32 * (n / 49));
    }
}

/* Restore the desktop colours after a program with its own palette. */
void disp_default_pal(void)
{
    RGBQUAD q[256];
    disp_static_pal(q);
    disp_set_pal(0, 256, q);
}

/* exact colours through a small hash of the palette, the rest through the
 * nearest entry cached per 15-bit colour */
static u8 near_idx[32768];
static u8 near_ok[32768 / 8];
static u32 ex_key[512];             /* colour | 0x80000000 */
static u8 ex_idx[512];
static int ex_valid;

static u32 ex_hash(u32 c) { return (c * 2654435761u) >> 23; }

static void ex_build(void)
{
    memset(ex_key, 0, sizeof ex_key);
    /* the last write wins: the colour cube from its top down, then the 20
     * system colours, so white is 255 and black 0 as raster ops expect */
    for (int j = 0; j < 256; j++) {
        int i = j < 236 ? 245 - j : j < 246 ? 255 - (j - 236) : 9 - (j - 246);
        u32 c = RGB(screen_pal[i].rgbRed, screen_pal[i].rgbGreen, screen_pal[i].rgbBlue) | 0x80000000u;
        u32 h = ex_hash(c);
        while (ex_key[h] && ex_key[h] != c)
            h = (h + 1) & 511;
        ex_key[h] = c;
        ex_idx[h] = (u8)i;
    }
    ex_valid = 1;
}

int screen_index(COLORREF c)
{
    if (c & 0x01000000)                     /* PALETTEINDEX */
        return c & 0xFF;
    c &= 0xFFFFFF;
    if (!ex_valid)
        ex_build();
    u32 k = c | 0x80000000u, h = ex_hash(k);
    while (ex_key[h]) {
        if (ex_key[h] == k)
            return ex_idx[h];
        h = (h + 1) & 511;
    }
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    u32 key = (u32)(r >> 3) << 10 | (u32)(g >> 3) << 5 | (u32)(b >> 3);
    if (near_ok[key >> 3] & (1 << (key & 7)))
        return near_idx[key];
    r = (r & 0xF8) | 4; g = (g & 0xF8) | 4; b = (b & 0xF8) | 4;
    int best = 0;
    u32 bd = ~0u;
    for (int i = 0; i < 256; i++) {
        int dr = r - screen_pal[i].rgbRed, dg = g - screen_pal[i].rgbGreen, db = b - screen_pal[i].rgbBlue;
        u32 d = (u32)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < bd) { bd = d; best = i; }
    }
    near_idx[key] = (u8)best;
    near_ok[key >> 3] |= (u8)(1 << (key & 7));
    return best;
}

/* GDI's palette reaches the DAC while GDI draws on the screen: on its
 * own desktop, and in a DirectDraw mode it follows (dd_follow). An
 * exclusive program that draws its 8-bit screen with GDI (MechWarrior 2's
 * menus) realizes its palette there, as on Windows 98. */
static void dac_write(int first, int n)
{
    if (!mode_set || (dd_owned && !dd_follow) || screen.bpp != 8)
        return;
    dac_load(first, n, &screen_pal[first]);
}

/* colours first..first+n-1 into the DAC */
void dac_load(int first, int n, const RGBQUAD *pal)
{
    if (drv_set_palette(first, n, pal))
        return;
    if (!dac_vga) {
        /* VBE 4F09 for a RAMDAC that is not VGA compatible; a BIOS that
         * lacks it (QEMU's) gets the VGA ports */
        WORD seg;
        u8 *xb = xfer(&seg, NULL);
        for (int i = 0; i < n; i++) {
            xb[i * 4] = pal[i].rgbBlue >> 2;
            xb[i * 4 + 1] = pal[i].rgbGreen >> 2;
            xb[i * 4 + 2] = pal[i].rgbRed >> 2;
            xb[i * 4 + 3] = 0;
        }
        struct rm r = { 0 };
        r.eax = 0x4F09; r.ebx = 0; r.ecx = (u32)n; r.edx = (u32)first; r.es = seg; r.edi = (u32)(xb - (u8 *)((u32)seg << 4));
        if (vbe_call(&r))
            return;
        dac_vga = 1;
        dbgout("gdi: VBE 4F09 failed (%x), using the VGA DAC ports\n", r.eax & 0xFFFF);
    }
    outb(0x3C8, (u8)first);
    for (int i = 0; i < n; i++) {
        outb(0x3C9, pal[i].rgbRed >> 2);
        outb(0x3C9, pal[i].rgbGreen >> 2);
        outb(0x3C9, pal[i].rgbBlue >> 2);
    }
}

void disp_set_pal(int first, int n, const RGBQUAD *e)
{
    if (first < 0 || first >= 256)
        return;
    if (first + n > 256)
        n = 256 - first;
    memcpy(&screen_pal[first], e, (unsigned)n * sizeof *e);
    memset(near_ok, 0, sizeof near_ok);
    ex_valid = 0;
    screen_pal_gen++;
    dac_write(first, n);
}

#define REG_SETTINGS "Config\\0001\\Display\\Settings"
static int reg_display(const char *name, char *out, DWORD n)
{
    struct reg r;
    return reg_find(&r) && reg_text(&r, HKEY_LOCAL_MACHINE, REG_SETTINGS, name, out, n);
}

/* Some drivers take the mode from the registry alone, not from
 * VDD_GET_DISPLAY_CONFIG (V1000's VERITE.DRV). Windows 98 SE has it there
 * while the driver sets a mode, also for a change that is not saved, and
 * puts the old values back (docs/cleanroom/win16-display.md). */
static int asked_w, asked_h, asked_bpp;     /* the last vdd_mode */
static char kept_mode[2][32];
static int mode_kept;

static int reg_display_put(const char *res, const char *bits)
{
    struct reg r;
    HKEY k;
    if (!reg_find(&r) || r.open(HKEY_LOCAL_MACHINE, REG_SETTINGS, 0, KEY_ALL_ACCESS, &k))
        return 0;
    LONG err = r.set(k, "Resolution", 0, REG_SZ, (const BYTE *)res, (DWORD)strlen(res) + 1);
    err |= r.set(k, "BitsPerPixel", 0, REG_SZ, (const BYTE *)bits, (DWORD)strlen(bits) + 1);
    r.close(k);
    return !err;
}

static char *dec_text(char *p, int v)
{
    if (v > 9)
        p = dec_text(p, v / 10);
    *p++ = (char)('0' + v % 10);
    *p = 0;
    return p;
}

void disp_reg_mode(int on)
{
    char res[32], bits[32];
    if (!on) {
        if (mode_kept)
            reg_display_put(kept_mode[0], kept_mode[1]);
        mode_kept = 0;
        return;
    }
    if (!asked_w || !reg_display("Resolution", kept_mode[0], sizeof kept_mode[0]) ||
        !reg_display("BitsPerPixel", kept_mode[1], sizeof kept_mode[1]))
        return;
    char *p = dec_text(res, asked_w);
    *p++ = ',';
    dec_text(p, asked_h);
    dec_text(bits, asked_bpp);
    if (lstrcmpA(res, kept_mode[0]) || lstrcmpA(bits, kept_mode[1]))
        mode_kept = reg_display_put(res, bits);
}

/* ------------------------------------------- the display driver's modes */

/* Windows 98 lists the desktop modes of an installed display driver
 * from its software key, as the driver's INF wrote them:
 * Class\Display\NNNN\MODES\<bpp>\<width>,<height> (the default value
 * lists refresh rates; values drv and vdd name another driver for that
 * mode, such as VGA.DRV at 4 bpp). It keeps those the driver's
 * ValidateMode accepts. Ours: the instance whose DEFAULT\drv is the
 * driver's file (drv_name). See docs/cleanroom/win16-display.md,
 * "Display modes of the driver". */
static struct w98rw_mode reg_modes[96];
static int nreg_modes = -1, reg_found;

static int dec(const char **p)
{
    int v = 0, n = 0;
    while (**p >= '0' && **p <= '9' && n++ < 6)
        v = v * 10 + *(*p)++ - '0';
    return n ? v : -1;
}

static void add_reg_mode(int w, int h, int bpp, int other)
{
    struct w98rw_mode m;
    memset(&m, 0, sizeof m);
    m.w = (WORD)w; m.h = (WORD)h; m.bpp = (WORD)bpp;
    m.pitch = (DWORD)(w * ((bpp + 7) / 8));
    SET_MASKS(&m, bpp);                 /* the drivers' usual choice; the PDEVICE says on setting */
    m.flags = W98RW_MODE_DRIVER | (other ? W98RW_MODE_OTHERDRV : 0);
    mode_add(reg_modes, &nreg_modes, sizeof reg_modes / sizeof reg_modes[0], &m);
}

/* the modes of one depth, bpp\<width>,<height> below key m */
static void scan_depth(const struct reg *r, HKEY m, const char *bpp, const char *drv)
{
    char v[64], res[32];
    const char *p = bpp;
    int depth = dec(&p);
    HKEY k;
    if (depth <= 0 || *p || r->open(m, bpp, 0, KEY_READ, &k))
        return;
    for (DWORD j = 0; !r->key(k, j, res, sizeof res); j++) {
        p = res;
        int w = dec(&p), h = *p == ',' ? (p++, dec(&p)) : -1;
        if (w < 320 || h < 200 || *p)
            continue;
        /* a mode served by another driver (VGA.DRV at 4 bpp) */
        if (reg_text(r, k, res, "drv", v, sizeof v) && v[0] && stricmp_(path_base(v), drv))
            add_reg_mode(w, h, depth, 1);
        else if (screen_depth(depth) && drv_validate(w, h, depth) <= 0)     /* yes, or no ValidateMode to ask */
            add_reg_mode(w, h, depth, 0);
    }
    r->close(k);
}

static void scan_reg_modes(void)
{
    if (nreg_modes >= 0)
        return;
    nreg_modes = 0;
    char v[64], inst[16], sub[96], bpp[16];
    struct reg r;
    HKEY c, m;
    if (!drv_name[0] || !reg_find(&r) ||
        r.open(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Class\\Display", 0, KEY_READ, &c))
        return;
    const char *drv = path_base(drv_name);
    for (DWORD i = 0; !reg_found && !r.key(c, i, inst, sizeof inst); i++) {
        path_join(sub, sizeof sub, inst, "DEFAULT");
        if (!reg_text(&r, c, sub, "drv", v, sizeof v) || stricmp_(path_base(v), drv))
            continue;
        reg_found = 1;
        path_join(sub, sizeof sub, inst, "MODES");
        if (r.open(c, sub, 0, KEY_READ, &m))
            break;
        for (DWORD b = 0; !r.key(m, b, bpp, sizeof bpp); b++)
            scan_depth(&r, m, bpp, drv);
        r.close(m);
    }
    r.close(c);
    dbgout("gdi: %d desktop modes of display driver %s\n", nreg_modes, drv);
}

/* The modes a hosted display driver offers for the desktop, as
 * Windows 98's EnumDisplaySettings lists them; -1 without such a
 * driver or without a registry list for it (then the VBE list is the
 * card's list). */
int disp_driver_modes(const struct w98rw_mode **list)
{
    if (!disp_hosted() || !drv_can_resume())
        return -1;
    scan_reg_modes();
    *list = reg_modes;
    return reg_found ? nreg_modes : -1;
}

EXPORT int WINAPI W98RW_DispDriverModes(struct w98rw_mode *out, int max)
{
    disp_init();
    const struct w98rw_mode *l;
    int n = disp_driver_modes(&l);
    for (int i = 0; i < n && i < max; i++)
        out[i] = l[i];
    return n;
}

/* The hosted driver's ValidateMode for w x h x bpp: 0 yes, 1-4 the
 * VALMODE_NO reasons, -1 without a hosted driver or the export. */
EXPORT int WINAPI W98RW_DispValidate(int w, int h, int bpp)
{
    disp_init();
    return disp_hosted() && drv_can_resume() ? drv_validate(w, h, bpp) : -1;
}

/* a registry mode that belongs to another driver (Windows 98: restart) */
static int other_driver_mode(int w, int h, int bpp)
{
    scan_reg_modes();
    for (int i = 0; i < nreg_modes; i++)
        if (reg_modes[i].w == w && reg_modes[i].h == h && reg_modes[i].bpp == bpp)
            return (reg_modes[i].flags & W98RW_MODE_OTHERDRV) != 0;
    return 0;
}

/* the mode to start in: 0 for none (W98RW_VIDEO=off) */
static int start_mode(int *w, int *h, int *bpp)
{
    char v[32];
    DWORD n = GetEnvironmentVariableA("W98RW_VIDEO", v, sizeof v);
    if (n && n < sizeof v) {
        if (!stricmp_(v, "off"))
            return 0;
        parse_mode(v, w, h, bpp);
        return 1;
    }
    if (reg_display("Resolution", v, sizeof v))
        parse_mode(v, w, h, NULL);
    if (reg_display("BitsPerPixel", v, sizeof v)) {
        const char *p = v;
        int b = dec(&p);
        if (screen_depth(b))
            *bpp = b;
    }
    return 1;
}

static void get_font(int bh, u8 *dst, int bytes)
{
    struct rm r = { 0 };
    r.eax = 0x1130; r.ebx = (u32)bh << 8;
    if (rm_int(0x10, &r) || (!r.es && !(r.ebp & 0xFFFF)))
        return;
    memcpy(dst, (const void *)(((u32)r.es << 4) + (r.ebp & 0xFFFF)), (unsigned)bytes);
}

/* the VBE mode of w x h x bpp for the desktop; at 16 bpp 5-6-5 rather
 * than 5-5-5, as the display drivers of Windows 98 choose */
const struct w98rw_mode *disp_find(int w, int h, int bpp)
{
    const struct w98rw_mode *m = NULL;
    vbe_scan();
    for (int i = 0; i < vbe_nmodes; i++) {
        const struct w98rw_mode *k = &vbe_modes[i];
        if (k->bpp == bpp && k->w == w && k->h == h && !(k->flags & (W98RW_MODE_13H | W98RW_MODE_X)) &&
            (!m || k->gmask == 0x7E0))
            m = k;
    }
    return m;
}

/* screen describes mode m (frame buffer fb) */
static void screen_of(const struct w98rw_mode *m, u8 *fb)
{
    screen.w = m->w; screen.h = m->h; screen.pitch = (int)m->pitch; screen.bits = fb;
    screen.bpp = m->bpp;
    screen.rmask = m->rmask; screen.gmask = m->gmask; screen.bmask = m->bmask;
    screen.pal_is_screen = m->bpp == 8;
    screen.npal = m->bpp == 8 ? 256 : 0;
}

static int vbe_mode(const struct w98rw_mode *m)
{
    u8 *fb = m ? vbe_map(m) : NULL;
    if (!fb || !vbe_set(m))
        return 0;
    screen_of(m, fb);
    desk_mode = m;
    dac_vga = !(m->flags & W98RW_MODE_NOVGA);
    accel_vlb_mode(m, fb);
    dbgout("gdi: VBE %x.%x mode %x %dx%dx%d, %s %x\n", vbe_ver >> 8, vbe_ver & 0xFF, m->num, m->w, m->h,
           m->bpp, (m->flags & W98RW_MODE_BANK) ? "banked window" : "frame buffer", vbe_phys(m));
    return 1;
}

/* tell the kernel we own the display, so DOS windows and full-screen DOS
 * VMs can share it (KERNEL32's W98RW_DisplayOwner, if it has one) */
static void display_owner(int on)
{
    BOOL (WINAPI *owner)(BOOL, void *, DWORD) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DisplayOwner");
    if (!owner || !mode_set)
        return;
    /* A desktop behind a VBE bank window is drawn in ordinary memory, which
     * is no frame buffer to keep from the card while a DOS program has the
     * screen: bank_update stays off the card by itself then. */
    int fb = on && !bank_desktop();
    if (!owner(on, fb ? screen.bits : NULL, fb ? (DWORD)(screen.pitch * screen.h) : 0) && on)
        dbgout("gdi: the kernel does not take the screen at %x, no DOS windows\n", (unsigned)screen.bits);
}

/* the driver moved the frame buffer (drv.c) */
void disp_moved(void) { display_owner(1); }

/* VDD_GET_DISPLAY_CONFIG answers w x h x bpp from now on */
static int vdd_mode(int w, int h, int bpp)
{
    asked_w = w;
    asked_h = h;
    asked_bpp = bpp;
    drv_dev_reset();                    /* the pixels of bitmaps in video memory come back first */
    if (display_mode)
        return display_mode((DWORD)w, (DWORD)h, (DWORD)bpp) != 0;
    return display_depth && display_depth((DWORD)bpp);
}

/* The mode ValidateMode is about: the driver may ask the VDD for the
 * monitor's data at it (ATI2DRAE.DRV does). Windows 98 SE has the mode in
 * the registry then. w 0: back to the desktop's. */
void disp_ask_mode(int w, int h, int bpp)
{
    if (!display_mode)
        return;
    if (w)
        display_mode((DWORD)w, (DWORD)h, (DWORD)bpp);
    else if (asked_w)
        display_mode((DWORD)asked_w, (DWORD)asked_h, (DWORD)asked_bpp);
    else
        display_depth(0);
}

static void clear_screen(void) { memset(screen.bits, 0, (unsigned)(screen.pitch * screen.h)); }

void disp_init(void)
{
    if (screen_ready)
        return;
    screen_ready = 1;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    rm_int = (void *)GetProcAddress(k, "W98RW_RealModeInt");
    display_depth = (void *)GetProcAddress(k, "W98RW_DisplayDepth");
    display_mode = (void *)GetProcAddress(k, "W98RW_DisplayMode");
    xfer = (void *)GetProcAddress(k, "W98RW_TransferBuffer");
    map_phys = (void *)GetProcAddress(k, "W98RW_MapPhysical");
    const volatile u32 *(WINAPI *owed)(void) = (void *)GetProcAddress(k, "W98RW_TurnAddr");
    k32_turn = (void *)GetProcAddress(k, "W98RW_TakeTurn");
    if (owed && k32_turn)
        gdi_owed = owed();
    const volatile struct w98rw_bankwin *(WINAPI *windows)(void) = (void *)GetProcAddress(k, "W98RW_BankWindows");
    if (windows)
        gdi_windows = windows();
    disp_static_pal(screen_pal);
    screen.bpp = 8;
    screen.is_screen = screen.pal_is_screen = 1;
    screen.npal = 256;
    int w = 640, h = 480, bpp = 8, on = start_mode(&w, &h, &bpp);
    if (rm_int && xfer) {
        get_font(6, font16, sizeof font16);
        get_font(3, font8, 128 * 8);
        get_font(4, font8 + 128 * 8, 128 * 8);
    }
    /* The driver's Enable asks the VDD for the mode. The kernel's own
     * default is only the W98RW_VIDEO of its start. */
    if (on)
        vdd_mode(w, h, bpp);
    int by_driver = on && drv_init();
    if (on && !by_driver && display_depth)
        display_depth(0);
    if (by_driver) {
        mode_set = 1;
    } else if (on && rm_int && xfer && map_phys &&
               (vbe_mode(disp_find(w, h, bpp)) || vbe_mode(disp_find(w, h, 8)) || vbe_mode(disp_find(640, 480, bpp)) ||
                vbe_mode(disp_find(640, 480, 8)) ||
                vbe_mode(disp_find(w, h, 16)) || vbe_mode(disp_find(640, 480, 16)))) {
        /* (a card without 8-bit VBE modes, like QEMU's ATI: 16 bits) */
        mode_set = 1;
    } else if (on && rm_int) {
        bios_mode(0x13);
        screen.w = 320; screen.h = 200; screen.pitch = 320; screen.bits = (u8 *)0xA0000;
        mode_set = 1;
        dac_vga = 1;
        dbgout("gdi: VGA mode 13h 320x200x8\n");
        accel_vlb_banked();
    } else {
        screen.w = w; screen.h = h; screen.pitch = w;   /* 8 bpp */
        screen.bits = mem_alloc((unsigned)(w * h));
        screen.is_screen = 0;           /* plain memory: nothing to hide */
        dbgout("gdi: no video mode, drawing into memory %dx%d\n", w, h);
    }
    memcpy(screen.pal, screen_pal, sizeof screen_pal);
    dac_write(0, 256);
    clear_screen();
    display_owner(1);
}

void disp_exit(void)
{
    if (!mode_set)
        return;
    display_owner(0);
    mode_set = 0;
    accel_vlb_leave();
    drv_exit();
    bios_mode(3);
}

static void cursor_forget(void);

/* every DC on the screen sees only the screen (after it got smaller) */
static void clip_screen_dcs(void)
{
    RECT all;
    rc_set(&all, 0, 0, screen.w, screen.h);
    for (int i = 0; i < obj_top; i++)
        if ((objs[i].type == O_DC || objs[i].type == O_MEMDC) && objs[i].u.dc && objs[i].u.dc->s == &screen) {
            rl_and(&objs[i].u.dc->vis, &all);
            dc_update(objs[i].u.dc);
        }
}

/* DirectDraw sets mode k (ddi.c): GDI takes it as its own, as Windows 98
 * does, so what windows draw (a program's GDI menu over its full-screen
 * mode, a message box) is on the screen; the program's full-screen window
 * covers the rest. Only modes of a depth GDI draws in; the desktop's
 * mode is kept for disp_unfollow. 0: GDI cannot (a shadow then). */
static const struct w98rw_mode *follow_desk;
/* A Win16 driver can lend the display to VBE for e.g. a 16-bit movie.
 * Keep driver drawing off until the original mode has been restored. */
static struct surf native_desk;

/* The hosted desktop may be parked while DirectDraw uses VBE. */
int disp_hosted(void)
{
    return drv_on || native_desk.bits;
}

/* The driver could not set a mode, not even the old one: VBE. */
static int driver_lost(int w, int h, int bpp)
{
    drv_exit();
    if (display_depth)
        display_depth(0);
    return vbe_mode(disp_find(w, h, bpp));
}

/* someone else (a full-screen DOS program) had the screen: set our mode
 * and palette again; the caller repaints everything. A driver sets its
 * mode with ReEnable, as after DirectDraw's own modes; one that has no
 * ReEnable or refuses leaves the desktop to VBE. */
EXPORT void WINAPI W98RW_GdiRestoreMode(void)
{
    screen_away = 0;                    /* the chip draws on the screen again */
    if (!mode_set || dd_owned)
        return;
    if (drv_on) {
        drv_switch(1);
        if (!drv_can_resume() || !vdd_mode(screen.w, screen.h, screen.bpp) || !drv_reenable(screen.bpp)) {
            dbgout("gdi: the display driver did not set its mode again: VBE instead\n");
            driver_lost(screen.w, screen.h, screen.bpp);
        }
    } else if (desk_mode) {
        if (vbe_set(desk_mode))
            accel_vlb_mode(desk_mode, vbe_map(desk_mode));
    } else {
        bios_mode(0x13);
    }
    dac_write(0, 256);
    cursor_forget();
}

static int resume_driver(void)
{
    screen = native_desk;
    native_desk.bits = NULL;
    desk_mode = NULL;
    dac_vga = 1;
    drv_on = 1;
    /* Enable can select a different depth from the boot setting.
     * ReEnable reads the requested mode from VDD_GET_DISPLAY_CONFIG. */
    vdd_mode(screen.w, screen.h, screen.bpp);
    if (drv_reenable(screen.bpp))
        return 1;
    return driver_lost(screen.w, screen.h, screen.bpp);
}

/* DirectDraw has the driver in a mode of its own; drv_desk is the
 * desktop to go back to. */
static struct surf drv_desk;
static int drv_away;

/* The driver sets w x h x bpp through VDD and ReEnable. On failure the
 * mode on the screen before is set again. */
static int driver_mode(int w, int h, int bpp)
{
    int ow = screen.w, oh = screen.h, ob = screen.bpp;
    if (!drv_can_resume() || !vdd_mode(w, h, bpp))
        return 0;
    if (drv_reenable_mode(w, h, bpp, 0))
        return 1;
    dbgout("gdi: display driver refused %dx%dx%d\n", w, h, bpp);
    if (!vdd_mode(ow, oh, ob) || !drv_reenable_mode(ow, oh, ob, 0))
        driver_lost(ow, oh, ob);
    return 0;
}

/* back from DirectDraw's driver mode to the desktop's, exactly */
static int driver_back(void)
{
    struct surf d = drv_desk;
    drv_away = 0;
    if (vdd_mode(d.w, d.h, d.bpp) && drv_reenable_mode(d.w, d.h, d.bpp, 0) && screen.pitch == d.pitch &&
        screen.gmask == d.gmask)
        return 1;
    return driver_lost(d.w, d.h, d.bpp);
}

int disp_follow(const struct w98rw_mode *k)
{
    if (!mode_set || !rm_int || !map_phys || !screen.is_screen)
        return 0;
    if (disp_hosted()) {
        if ((k->flags & (W98RW_MODE_X | W98RW_MODE_13H)) || !drv_can_resume())
            return 0;
        int by_driver = (k->flags & W98RW_MODE_DRIVER) != 0;
        if (!by_driver && k->bpp != 8 && k->bpp != 16)
            return 0;
        const struct surf *desk = drv_away ? &drv_desk : drv_on ? &screen : &native_desk;
        int stays = drv_on && !drv_away;
        cursor_hide();
        drv_sync();
        drv_dev_reset();
        if (k->bpp == desk->bpp && k->w == desk->w && k->h == desk->h &&
            (by_driver || k->pitch == (u32)desk->pitch) &&
            (k->bpp == 8 || (k->rmask == desk->rmask && k->gmask == desk->gmask && k->bmask == desk->bmask))) {
            if (!drv_on && !resume_driver())
                return 0;
            if (drv_away && !driver_back())
                return 0;
            if (stays) {                /* the desktop's own mode: the picture stays */
                clip_screen_dcs();
                return 1;
            }
        } else if (by_driver) {
            /* Windows 98 sets the modes of the driver's list through
             * the driver, as ChangeDisplaySettings does. */
            if (!drv_on && !resume_driver())
                return 0;
            if (!drv_away)
                drv_desk = screen;
            if (!driver_mode(k->w, k->h, k->bpp))
                return 0;
            drv_away = 1;
        } else {
            if (drv_on)
                native_desk = drv_away ? drv_desk : screen;
            drv_on = 0;
            drv_away = 0;
            if (!vbe_mode(k)) {
                resume_driver();
                return 0;
            }
        }
        goto ready;
    }
    if (!desk_mode)
        return 0;
    if (k->flags & (W98RW_MODE_X | W98RW_MODE_13H) || !screen_depth(k->bpp))
        return 0;
    const struct w98rw_mode *old = desk_mode;
    if (k == old && !follow_desk && !screen_away) {
        /* The desktop's own mode: no mode set, the picture and the video
         * memory stay as they are (SE, SCRPROBE). */
        clip_screen_dcs();
        return 1;
    }
    cursor_hide();
    drv_sync();
    if (!vbe_mode(k)) {
        vbe_mode(old);
        return 0;
    }
    if (!follow_desk)
        follow_desk = old;
    desk_mode = follow_desk;            /* GdiRestoreMode and GdiSetMode mean the desktop's */
ready:
    cursor_forget();
    clear_screen();
    clip_screen_dcs();
    return 1;
}

/* DirectDraw gives the display back, or sets a mode GDI cannot draw in:
 * GDI describes the desktop's mode again; W98RW_GdiRestoreMode sets it
 * (or DirectDraw sets its own and GDI draws into a shadow) */
void disp_unfollow(void)
{
    if (native_desk.bits || drv_away) {
        cursor_hide();
        drv_sync();
        if (native_desk.bits)
            resume_driver();
        else
            driver_back();
        cursor_forget();
        return;
    }
    if (!follow_desk)
        return;
    cursor_hide();
    drv_sync();
    screen_of(follow_desk, vbe_map(follow_desk));
    desk_mode = follow_desk;
    dac_vga = !(follow_desk->flags & W98RW_MODE_NOVGA);
    follow_desk = NULL;
    cursor_forget();
}

/* ChangeDisplaySettings (USER32): the desktop in w x h x bpp.
 * DISP_CHANGE_SUCCESSFUL (0), DISP_CHANGE_BADMODE (-2) when the card has no
 * such mode, DISP_CHANGE_FAILED (-1) when it cannot be set now (DirectDraw
 * has the display, the driver or BIOS refused). test: check availability
 * without changing the display. The caller repaints. */
EXPORT LONG WINAPI W98RW_GdiSetMode(int w, int h, int bpp, BOOL test)
{
    disp_init();
    if (screen.w == w && screen.h == h && screen.bpp == bpp && mode_set)
        return 0;
    if (!mode_set || !rm_int || !map_phys)
        return -2;
    /* DirectDraw can have parked a Win16 desktop while it uses VBE.
     * Validate against the driver that will actually receive the mode. */
    int hosted = disp_hosted();
    if (hosted) {
        /* Windows 98 asks the driver's ValidateMode. A mode the registry
         * gives to another driver needs a restart there, and changes
         * nothing. Without ValidateMode only the depth can change. */
        if (!drv_can_resume() || (!display_mode && (w != screen.w || h != screen.h)) ||
            (!display_mode && !display_depth))
            return -2;
        if (other_driver_mode(w, h, bpp))
            return 1;                   /* DISP_CHANGE_RESTART */
        if (!screen_depth(bpp))
            return -2;
        int v = drv_validate(w, h, bpp);
        if (v > 0 || (v < 0 && ((w != screen.w || h != screen.h) || bpp == 24)))
            return -2;
    }
    /* ReEnable sets the driver's own mode. It need not be present in
     * the BIOS list used by the VBE path. */
    const struct w98rw_mode *m = hosted ? NULL : disp_find(w, h, bpp);
    if (!hosted && !m)
        return -2;
    if (test)
        return 0;
    /* A real display change can displace an exclusive device on SE.
     * Ask its owner only after validating the mode and handling CDS_TEST. */
    HMODULE dd = GetModuleHandleA("DDRAW.DLL");
    if (dd_owned && dd) {
        void (WINAPI *yield_display)(void) = (void *)GetProcAddress(dd, "W98RW_DDYieldDisplay");
        if (yield_display)
            yield_display();
    }
    if (dd_owned || screen_away || native_desk.bits || hosted != !!drv_on)
        return -1;
    const struct w98rw_mode *old = desk_mode;
    cursor_hide();
    drv_sync();
    if (hosted) {
        if (!driver_mode(w, h, bpp)) {
            /* the old mode again, or VBE when the driver lost it */
            cursor_forget();
            dac_write(0, 256);
            display_owner(1);
            return -1;
        }
    } else if (!vbe_mode(m)) {
        if (old)
            vbe_mode(old);
        return -1;
    }
    cursor_forget();
    dac_write(0, 256);
    clear_screen();
    clip_screen_dcs();
    display_owner(1);
    /* USER32 will send WM_DISPLAYCHANGE after we return. A window
     * can query DirectDraw or create a primary from that message. */
    void (WINAPI *changed)(void) = dd ? (void *)GetProcAddress(dd, "W98RW_DDDesktopChanged") : NULL;
    if (changed)
        changed();
    return 0;
}

/* -------------------------------------------------------- mouse cursor */

/* The pointer: 32x32, an AND and an XOR mask of 1 bit (rows of 4 bytes,
 * top down) and a hotspot, as in a .CUR file. AND 1 XOR 0: the screen
 * shows through; AND 0: black or white (XOR 0 or 1); AND 1 XOR 1: the
 * screen inverted. USER32 sets it (SetCursor) with W98RW_GdiCursorShape;
 * until then the arrow of icons/cursors/cur-arrow.cur below ('#' black,
 * '.' white). */
static const char *const arrow[] = {
    "#", "##", "###", "#.##", "#..##", "#...##", "#....##", "#.....##", "#......#", "#......##",
    "#.......##", "#........##", "#.........##", "#..........##", "#...........##",
    "#...#..########", "#..##...#", "#.####..##", "###  #...#", "##   ##..##", "#     #...#",
    "      ##.###", "       ###", "       #",
};
static u8 cur_and[128], cur_xor[128];       /* the shape now */
static int cur_hx, cur_hy;                  /* its hotspot */
static int cur_x, cur_y, cur_drawn, cur_on;
static u32 cur_save[32 * 32];               /* what is under it, and its picture in the screen's */
static u32 cur_image[32 * 32];              /* format; both are packed rows of 32 pixels */
static int cur_image_bpp;                   /* 0: the shape has changed since */
static int cur_sx, cur_sy;                  /* where it was drawn (its top left) */
static int cur_hw;                          /* the chip draws it */
static int cur_set;                         /* a shape is there */

static void cursor_default(void)
{
    cur_set = 1;
    memset(cur_and, 0xFF, sizeof cur_and);
    memset(cur_xor, 0, sizeof cur_xor);
    for (int y = 0; y < (int)(sizeof arrow / sizeof *arrow); y++)
        for (int x = 0; arrow[y][x]; x++) {
            u8 bit = (u8)(0x80 >> (x & 7));
            if (arrow[y][x] == '#' || arrow[y][x] == '.')
                cur_and[y * 4 + x / 8] &= (u8)~bit;
            if (arrow[y][x] == '.' || arrow[y][x] == '~')
                cur_xor[y * 4 + x / 8] |= bit;
        }
    cur_hx = cur_hy = 0;
    cur_image_bpp = 0;
}

/* row y of a mask: the leftmost pixel is the highest bit */
static u32 cur_bits(const u8 *m, int y) { return __builtin_bswap32(((const u32 *)m)[y]); }

/* takes the first run of set bits out of m: its length, 0 if there is none */
static int cur_run(u32 *m, int *x)
{
    if (!*m)
        return 0;
    int a = __builtin_clz(*m);
    u32 rest = ~(*m << a);
    int n = rest ? __builtin_clz(rest) : 32;
    *x = a;
    *m = a + n < 32 ? *m & ~0u >> (a + n) : 0;
    return n;
}

/* the chip's hardware cursor (accel.c) where there is one: nothing to
 * hide before drawing then; hidden while DirectDraw has the display */
static int cursor_chip(void)
{
    if (!cur_set)
        cursor_default();
    return cur_hw = accel_cursor(cur_and, cur_xor, cur_x - cur_hx, cur_y - cur_hy, cur_on && (!dd_owned || dd_follow));
}

/* the screen was redrawn under the cursor: its saved pixels are stale (a
 * mode was set: the chip's cursor is set up again) */
static void cursor_forget(void)
{
    cur_drawn = cur_image_bpp = 0;
    accel_cursor_lost();
    cursor_update();
}

/* DirectDraw took the display or gave it back */
void cursor_update(void)
{
    if (cur_hw)
        cursor_chip();
}
/* the pixels of the pointer that cover the screen, one run of them in a row each */
static struct { u8 x, y, n, turns; } cur_runs[32 * 32];     /* turns: the screen inverted */
static int cur_nruns;

/* The picture and its runs, for a new shape or depth. */
static void cursor_picture(void)
{
    struct surf p = { 0 };
    p.bits = (u8 *)cur_image;
    p.bpp = screen.bpp;
    p.pitch = 32 * screen.bpp / 8;
    u32 white = screen.bpp == 8 ? 255 : px_color(&screen, RGB(255, 255, 255));
    cur_nruns = 0;
    for (int y = 0; y < 32; y++) {
        u32 through = cur_bits(cur_and, y), xors = cur_bits(cur_xor, y);
        for (int x = 0; x < 32; x++)
            px_put(&p, x, y, xors << x >> 31 ? white : 0);
        for (int turns = 0; turns < 2; turns++) {
            u32 m = turns ? through & xors : ~through;
            for (int x, n; (n = cur_run(&m, &x)) != 0; cur_nruns++) {
                cur_runs[cur_nruns].x = (u8)x;
                cur_runs[cur_nruns].y = (u8)y;
                cur_runs[cur_nruns].n = (u8)n;
                cur_runs[cur_nruns].turns = (u8)turns;
            }
        }
    }
    cur_image_bpp = screen.bpp;
}

/* Draws the pointer over the pixels it saves, or puts those back. Only the
 * pixels it covers are touched, a run of them at a time: a program that
 * locks or draws on the screen pays for this twice each time. */
static void cursor_blit(int draw)
{
    int bypp = screen.bpp / 8, left = -cur_sx, right = screen.w - cur_sx, bottom = screen.h - cur_sy;
    u32 inv = screen.bpp >= 24 ? 0xFFFFFF : screen.bpp == 16 ? 0xFFFF : 0xFF;
    for (int i = 0; i < cur_nruns; i++) {
        int x = cur_runs[i].x, y = cur_runs[i].y, end = x + cur_runs[i].n;
        if (x < left)
            x = left;
        if (end > right)
            end = right;
        if (x >= end || y >= bottom || y + cur_sy < 0)
            continue;
        unsigned at = (unsigned)((y * 32 + x) * bypp), n = (unsigned)((end - x) * bypp);
        u8 *p = screen.bits + (cur_sy + y) * screen.pitch + (cur_sx + x) * bypp, *save = (u8 *)cur_save + at;
        if (!draw) {
            memcpy(p, save, n);
            continue;
        }
        memcpy(save, p, n);
        if (!cur_runs[i].turns)
            memcpy(p, (u8 *)cur_image + at, n);
        else
            for (; x < end; x++)
                px_put(&screen, cur_sx + x, cur_sy + y, px_get(&screen, cur_sx + x, cur_sy + y) ^ inv);
    }
}

void cursor_hide(void)
{
    if (desk_mode && (desk_mode->flags & W98RW_MODE_BANK))
        bank_dirty = 1;
    if (!cur_drawn)
        return;
    drv_sync();
    cur_drawn = 0;
    cursor_blit(0);
}

/* DirectDraw reads or writes the screen by itself: the pointer our
 * software draws is off that part meanwhile, as Windows 98 takes its
 * software pointer off (SCRPROBE). Otherwise a program gets the pointer in
 * what it reads, and the pointer puts old pixels back over what the
 * program drew. A Lock holds it for as long as it lasts. */
static int hold_n, hold_redraw;             /* how many hold it; it was or would be drawn */
static RECT hold_rc;                        /* all of theirs together */
static DWORD hold_pid;                      /* the last of them */

static int cursor_held(int x, int y)
{
    return hold_n && x < hold_rc.right && x + 32 > hold_rc.left && y < hold_rc.bottom && y + 32 > hold_rc.top;
}

static void cursor_draw(void)
{
    if (cur_drawn || !cur_on || !screen.is_screen)
        return;
    if (cursor_held(cur_x - cur_hx, cur_y - cur_hy)) {
        hold_redraw = 1;
        return;
    }
    drv_sync();
    cur_drawn = 1;
    if (desk_mode && (desk_mode->flags & W98RW_MODE_BANK))
        bank_dirty = 1;
    if (cur_image_bpp != screen.bpp)
        cursor_picture();
    cur_sx = cur_x - cur_hx;
    cur_sy = cur_y - cur_hy;
    cursor_blit(1);
}

/* DDRAW.DLL, before and after it touches r (NULL: all) of the screen */
EXPORT void WINAPI W98RW_DispPointerOff(const RECT *r)
{
    RECT all = { 0, 0, screen.w, screen.h };
    if (!r)
        r = &all;
    if (!hold_n++)
        hold_rc = *r;
    else
        rc_union(&hold_rc, &hold_rc, r);
    hold_pid = GetCurrentProcessId();
    if (cur_drawn && cursor_held(cur_sx, cur_sy)) {
        cursor_hide();
        hold_redraw = 1;
    }
}

EXPORT void WINAPI W98RW_DispPointerOn(void)
{
    if (!hold_n || --hold_n || !hold_redraw)
        return;
    hold_redraw = 0;
    if (!cur_hw)
        cursor_draw();
}

/* a process that ended with the screen locked holds nothing any more */
void cursor_process_end(DWORD pid)
{
    if (hold_n && hold_pid == pid)
        hold_n = hold_redraw = 0;
}

/* USER32's SetCursor: the shape (and[128], xor[128]) and its hotspot;
 * and NULL: the arrow */
EXPORT void WINAPI W98RW_GdiCursorShape(const BYTE *andm, const BYTE *xorm, int hx, int hy)
{
    if (!screen_ready)
        return;
    if (andm && xorm && !memcmp(andm, cur_and, 128) && !memcmp(xorm, cur_xor, 128) && hx == cur_hx && hy == cur_hy)
        return;
    int was = cur_drawn;
    if (was)
        cursor_hide();
    if (andm && xorm) {
        memcpy(cur_and, andm, 128);
        memcpy(cur_xor, xorm, 128);
        cur_image_bpp = 0;
        cur_hx = hx & 31;
        cur_hy = hy & 31;
        cur_set = 1;
    } else {
        cursor_default();
    }
    accel_cursor_lost();
    if (!cursor_chip() && was)
        cursor_draw();
}

/* USER32 moves, shows and hides the cursor through this */
EXPORT void WINAPI W98RW_GdiCursor(int x, int y, int show)
{
    if (!screen_ready || (cur_hw && x == cur_x && y == cur_y && show == cur_on))
        return;                     /* USER32 calls this on every SendMessage */
    if (cur_drawn && (x != cur_x || y != cur_y || !show))
        cursor_hide();
    cur_x = x; cur_y = y; cur_on = show;
    if (!cursor_chip())
        cursor_draw();
    if (bank_dirty)
        bank_flush();
}

/* the screen size, for USER32 (sets the video mode) */
EXPORT void WINAPI W98RW_GdiScreenSize(int *w, int *h)
{
    disp_init();
    *w = screen.w;
    *h = screen.h;
}
