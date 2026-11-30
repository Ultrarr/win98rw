/* GDI32.DLL for win98rw: the display. On first use it looks for a VESA
 * (VBE 2.0+) mode with a linear frame buffer at 8 bits per pixel, 640x480
 * unless W98RW_VIDEO=WxH says otherwise, maps the frame buffer and draws
 * there directly, as the display drivers of Windows 98 do. Without VBE it
 * uses VGA mode 13h (320x200). W98RW_VIDEO=off keeps the text screen and
 * draws into memory (for tests and for programs that only print).
 *
 * The palette starts as the Windows 256-colour palette: the 20 static
 * colours at 0-9 and 246-255, a 6x6x6 colour cube and 20 greys between.
 * The fonts are in font.c; the BIOS 8x16 and 8x8 character sets are their
 * stand-in.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

struct surf screen;
RGBQUAD screen_pal[256];
u32 screen_pal_gen = 1;
int screen_ready;
u8 font16[256 * 16], font8[256 * 8];
static int mode_set, dac_vga = 1, vbe_num = -1;

struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));

static int (WINAPI *rm_int)(int, void *);
static void *(WINAPI *xfer)(WORD *, DWORD *);
static void *(WINAPI *map_phys)(DWORD, DWORD);

static const u8 static20[20][3] = {
    {0, 0, 0}, {128, 0, 0}, {0, 128, 0}, {128, 128, 0}, {0, 0, 128},
    {128, 0, 128}, {0, 128, 128}, {192, 192, 192}, {192, 220, 192}, {166, 202, 240},
    {255, 251, 240}, {160, 160, 164}, {128, 128, 128}, {255, 0, 0}, {0, 255, 0},
    {255, 255, 0}, {0, 0, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
};

static void default_pal(void)
{
    for (int i = 0; i < 10; i++) {
        screen_pal[i].rgbRed = static20[i][0];
        screen_pal[i].rgbGreen = static20[i][1];
        screen_pal[i].rgbBlue = static20[i][2];
        screen_pal[246 + i].rgbRed = static20[10 + i][0];
        screen_pal[246 + i].rgbGreen = static20[10 + i][1];
        screen_pal[246 + i].rgbBlue = static20[10 + i][2];
    }
    int k = 10;
    for (int r = 0; r < 6; r++)
        for (int g = 0; g < 6; g++)
            for (int b = 0; b < 6; b++, k++) {
                screen_pal[k].rgbRed = (u8)(r * 51);
                screen_pal[k].rgbGreen = (u8)(g * 51);
                screen_pal[k].rgbBlue = (u8)(b * 51);
            }
    for (int i = 0; k < 246; k++, i++) {
        u8 v = (u8)(8 + i * 12);
        screen_pal[k].rgbRed = screen_pal[k].rgbGreen = screen_pal[k].rgbBlue = v;
    }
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

static void dac_write(int first, int n)
{
    if (!mode_set)
        return;
    if (!dac_vga) {
        /* VBE 4F09 for a RAMDAC that is not VGA compatible; a BIOS that
         * lacks it (QEMU's) gets the VGA ports */
        WORD seg;
        u8 *xb = xfer(&seg, NULL);
        for (int i = 0; i < n; i++) {
            xb[i * 4] = screen_pal[first + i].rgbBlue >> 2;
            xb[i * 4 + 1] = screen_pal[first + i].rgbGreen >> 2;
            xb[i * 4 + 2] = screen_pal[first + i].rgbRed >> 2;
            xb[i * 4 + 3] = 0;
        }
        struct rm r = { 0 };
        r.eax = 0x4F09; r.ebx = 0; r.ecx = (u32)n; r.edx = (u32)first; r.es = seg; r.edi = (u32)(xb - (u8 *)((u32)seg << 4));
        if (!rm_int(0x10, &r) && (r.eax & 0xFFFF) == 0x004F)
            return;
        dac_vga = 1;
        dbgout("gdi: VBE 4F09 failed (%x), using the VGA DAC ports\n", r.eax & 0xFFFF);
    }
    {
        __asm__ volatile("outb %b0, %w1" :: "a"((u8)first), "d"(0x3C8));
        for (int i = first; i < first + n; i++) {
            __asm__ volatile("outb %b0, %w1" :: "a"((u8)(screen_pal[i].rgbRed >> 2)), "d"(0x3C9));
            __asm__ volatile("outb %b0, %w1" :: "a"((u8)(screen_pal[i].rgbGreen >> 2)), "d"(0x3C9));
            __asm__ volatile("outb %b0, %w1" :: "a"((u8)(screen_pal[i].rgbBlue >> 2)), "d"(0x3C9));
        }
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

static int env_video(int *w, int *h)
{
    char v[32];
    DWORD n = GetEnvironmentVariableA("W98RW_VIDEO", v, sizeof v);
    if (!n || n >= sizeof v)
        return 1;
    if (!stricmp_(v, "off"))
        return 0;
    int a = 0, b = 0;
    char *p = v;
    while (*p >= '0' && *p <= '9') a = a * 10 + *p++ - '0';
    if (*p == 'x' || *p == 'X') {
        p++;
        while (*p >= '0' && *p <= '9') b = b * 10 + *p++ - '0';
    }
    if (a >= 320 && b >= 200) { *w = a; *h = b; }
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

static int vbe_mode(int want_w, int want_h)
{
    WORD seg;
    DWORD xsize;
    u8 *xb = xfer(&seg, &xsize);
    u16 xoff = (u16)((u32)xb - ((u32)seg << 4));
    memset(xb, 0, 512);
    memcpy(xb, "VBE2", 4);
    struct rm r = { 0 };
    r.eax = 0x4F00; r.es = seg; r.edi = xoff;
    if (rm_int(0x10, &r) || (r.eax & 0xFFFF) != 0x004F || memcmp(xb, "VESA", 4))
        return 0;
    u16 ver = *(u16 *)(xb + 4);
    u32 fp = *(u32 *)(xb + 14);
    const u16 *list = (const u16 *)(((fp >> 16) << 4) + (fp & 0xFFFF));
    u16 modes[128];
    int nm = 0;
    while (nm < 128 && list[nm] != 0xFFFF)
        modes[nm] = list[nm], nm++;
    int best = -1, bw = 0, bh = 0;
    u32 bphys = 0, bpitch = 0;
    for (int i = 0; i < nm; i++) {
        memset(xb, 0, 256);
        struct rm q = { 0 };
        q.eax = 0x4F01; q.ecx = modes[i]; q.es = seg; q.edi = xoff;
        if (rm_int(0x10, &q) || (q.eax & 0xFFFF) != 0x004F)
            continue;
        u16 attr = *(u16 *)xb;
        int w = *(u16 *)(xb + 18), h = *(u16 *)(xb + 20), bpp = xb[25], model = xb[27];
        u32 phys = *(u32 *)(xb + 40);
        u32 pitch = ver >= 0x300 && *(u16 *)(xb + 50) ? *(u16 *)(xb + 50) : *(u16 *)(xb + 16);
        if ((attr & 0x99) != 0x99 || bpp != 8 || model != 4 || !phys)
            continue;                       /* supported, colour, graphics, LFB */
        if (w == want_w && h == want_h) {
            best = modes[i]; bw = w; bh = h; bphys = phys; bpitch = pitch;
            dac_vga = !(attr & 0x20);
            break;
        }
    }
    if (best < 0)
        return 0;
    u8 *fb = map_phys(bphys, bpitch * (u32)bh);
    if (!fb)
        return 0;
    struct rm s = { 0 };
    s.eax = 0x4F02; s.ebx = (u32)best | 0x4000;
    if (rm_int(0x10, &s) || (s.eax & 0xFFFF) != 0x004F)
        return 0;
    screen.w = bw; screen.h = bh; screen.pitch = (int)bpitch; screen.bits = fb;
    vbe_num = best;
    dbgout("gdi: VBE %x.%x mode %x %dx%dx8, frame buffer %x\n", ver >> 8, ver & 0xFF, best, bw, bh, bphys);
    return 1;
}

/* tell the kernel we own the display, so DOS windows and full-screen DOS
 * VMs can share it (KERNEL32's W98RW_DisplayOwner, if it has one) */
static void display_owner(int on)
{
    BOOL (WINAPI *owner)(BOOL, void *, DWORD) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_DisplayOwner");
    if (owner && mode_set)
        owner(on, on ? screen.bits : NULL, on ? (DWORD)(screen.pitch * screen.h) : 0);
}

void disp_init(void)
{
    if (screen_ready)
        return;
    screen_ready = 1;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    rm_int = (void *)GetProcAddress(k, "W98RW_RealModeInt");
    xfer = (void *)GetProcAddress(k, "W98RW_TransferBuffer");
    map_phys = (void *)GetProcAddress(k, "W98RW_MapPhysical");
    default_pal();
    screen.bpp = 8;
    screen.is_screen = screen.pal_is_screen = 1;
    screen.npal = 256;
    int w = 640, h = 480, on = env_video(&w, &h);
    if (rm_int && xfer) {
        get_font(6, font16, sizeof font16);
        get_font(3, font8, 128 * 8);
        get_font(4, font8 + 128 * 8, 128 * 8);
    }
    if (on && rm_int && xfer && map_phys && vbe_mode(w, h)) {
        mode_set = 1;
    } else if (on && rm_int) {
        struct rm r = { 0 };
        r.eax = 0x0013;
        rm_int(0x10, &r);
        screen.w = 320; screen.h = 200; screen.pitch = 320; screen.bits = (u8 *)0xA0000;
        mode_set = 1;
        dac_vga = 1;
        dbgout("gdi: VGA mode 13h 320x200x8\n");
    } else {
        screen.w = w; screen.h = h; screen.pitch = w;
        screen.bits = mem_alloc((unsigned)(w * h));
        screen.is_screen = 0;           /* plain memory: nothing to hide */
        dbgout("gdi: no video mode, drawing into memory %dx%d\n", w, h);
    }
    memcpy(screen.pal, screen_pal, sizeof screen_pal);
    dac_write(0, 256);
    memset(screen.bits, 0, (unsigned)(screen.pitch * screen.h));
    display_owner(1);
}

void disp_exit(void)
{
    if (!mode_set)
        return;
    display_owner(0);
    mode_set = 0;
    struct rm r = { 0 };
    r.eax = 0x0003;
    rm_int(0x10, &r);
}

/* someone else (a full-screen DOS program) had the screen: set our mode
 * and palette again; the caller repaints everything */
static void cursor_forget(void);
EXPORT void WINAPI W98RW_GdiRestoreMode(void)
{
    if (!mode_set)
        return;
    struct rm r = { 0 };
    if (vbe_num >= 0) {
        r.eax = 0x4F02; r.ebx = (u32)vbe_num | 0x4000;
    } else
        r.eax = 0x0013;
    rm_int(0x10, &r);
    dac_write(0, 256);
    cursor_forget();
}

/* -------------------------------------------------------- mouse cursor */

/* the arrow: '#' black, '.' white */
static const char *const arrow[] = {
    "#", "##", "#.#", "#..#", "#...#", "#....#", "#.....#", "#......#",
    "#.......#", "#........#", "#.....#####", "#..#..#", "#.# #..#", "##  #..#",
    "#    #..#", "     #..#", "      ##",
};
#define CUR_W 11
#define CUR_H 17
static int cur_x, cur_y, cur_drawn, cur_on;

/* the screen was redrawn under the cursor: its saved pixels are stale */
static void cursor_forget(void) { cur_drawn = 0; }
static u8 cur_save[CUR_H][CUR_W];

void cursor_hide(void)
{
    if (!cur_drawn)
        return;
    cur_drawn = 0;
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++) {
            int sx = cur_x + x, sy = cur_y + y;
            if (sx < screen.w && sy < screen.h && arrow[y][0] && x < (int)strlen(arrow[y]) && arrow[y][x] != ' ')
                screen.bits[sy * screen.pitch + sx] = cur_save[y][x];
        }
}

static void cursor_draw(void)
{
    if (cur_drawn || !cur_on || !screen.is_screen)
        return;
    cur_drawn = 1;
    for (int y = 0; y < CUR_H; y++) {
        int n = (int)strlen(arrow[y]);
        for (int x = 0; x < n; x++) {
            int sx = cur_x + x, sy = cur_y + y;
            if (arrow[y][x] == ' ' || sx >= screen.w || sy >= screen.h)
                continue;
            u8 *p = &screen.bits[sy * screen.pitch + sx];
            cur_save[y][x] = *p;
            *p = arrow[y][x] == '#' ? 0 : 255;
        }
    }
}

/* USER32 moves, shows and hides the cursor through this */
EXPORT void WINAPI W98RW_GdiCursor(int x, int y, int show)
{
    if (!screen_ready)
        return;
    if (cur_drawn && (x != cur_x || y != cur_y || !show))
        cursor_hide();
    cur_x = x; cur_y = y; cur_on = show;
    cursor_draw();
}

/* the screen size, for USER32 (sets the video mode) */
EXPORT void WINAPI W98RW_GdiScreenSize(int *w, int *h)
{
    disp_init();
    *w = screen.w;
    *h = screen.h;
}
