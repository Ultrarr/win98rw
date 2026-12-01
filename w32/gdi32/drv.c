/* GDI32.DLL for win98rw: a Windows 98 display driver as the screen.
 * W98RW_DISPLAY=CIRRUSMM.DRV (any 16-bit display minidriver, loaded with
 * W16HOST.DLL; its mini-VDD goes on the W98RW command line) makes GDI32
 * enable that driver instead of setting a VESA mode: the driver sets the
 * mode, and GDI32 hands it solid fills and screen to screen copies, which
 * a driver does with the chip's blitter. Everything else GDI32 still
 * draws into the frame buffer itself, after the driver's BeginAccess has
 * waited for the accelerator. W98RW_W16TRACE=1 logs the driver's calls.
 * The driver's memory is in the shared arena (W16HOST allocates there),
 * so every process draws through the same enabled driver.
 * Specification: docs/cleanroom/win16-display.md, sections 5 and 6.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

int drv_on;
static int busy;                    /* the accelerator may still be drawing */
static int in_call;

static u32 (WINAPI *call16)(u32, const u16 *, int, void *);
static u32 (WINAPI *map_ls)(const void *, u32);
static void *(WINAPI *map_sl)(u32);
static u32 fn_bitblt, fn_realize, fn_disable;
static u32 pdev, dmode, begin_acc;
static u8 *pdev_mem;

/* DIBENGINE (dibeng.h) */
#define DE_DELTA 14
#define DE_BITSOFF 22
#define DE_BITSSEL 26
#define DE_BEGIN 36

/* the physical brush of the DIB engine, solid, one per palette index */
#define BRUSH_BYTES 334
#define BRUSH_FG 4
#define BRUSH_BITS 78
static u32 brush16[256];

static u16 hi(u32 v) { return (u16)(v >> 16); }
static u16 lo(u32 v) { return (u16)v; }

static u32 brush_for(u32 index)
{
    index &= 0xFF;
    if (brush16[index])
        return brush16[index];
    u8 *b = mem_alloc(BRUSH_BYTES + 64);
    static u8 lb[16];               /* LOGBRUSH: BS_SOLID, black */
    u32 pb = map_ls(b, BRUSH_BYTES + 64), pl = map_ls(lb, sizeof lb);
    u16 a[9] = { hi(pdev), lo(pdev), 2, hi(pl), lo(pl), hi(pb), lo(pb), 0, 0 };
    in_call++;
    u32 n = call16(fn_realize, a, 9, NULL);
    in_call--;
    if ((u16)n != BRUSH_BYTES)
        dbgout("gdi: display driver brush of %u bytes\n", (u16)n);
    *(u32 *)(b + BRUSH_FG) = index;
    memset(b + BRUSH_BITS, (int)index, 64);
    brush16[index] = pb;
    return pb;
}

/* before the CPU touches the frame buffer */
void drv_sync(void)
{
    if (!busy || in_call)
        return;
    busy = 0;
    if (!begin_acc)
        return;
    u16 a[7] = { hi(pdev), lo(pdev), 0, 0, (u16)screen.w, (u16)screen.h, 1 };
    in_call++;
    call16(begin_acc, a, 7, NULL);
    in_call--;
}

static void bitblt(int dx, int dy, u32 src, int sx, int sy, int w, int h, u32 rop, u32 brush)
{
    u16 a[16] = { hi(pdev), lo(pdev), (u16)dx, (u16)dy, hi(src), lo(src), (u16)sx, (u16)sy,
                  (u16)w, (u16)h, hi(rop), lo(rop), hi(brush), lo(brush), hi(dmode), lo(dmode) };
    in_call++;
    call16(fn_bitblt, a, 16, NULL);
    in_call--;
    busy = 1;
}

void drv_fill(const RECT *r, u32 index)
{
    bitblt(r->left, r->top, 0, 0, 0, r->right - r->left, r->bottom - r->top, 0x00F00021, brush_for(index));
}

void drv_copy(int dx, int dy, int sx, int sy, int w, int h)
{
    bitblt(dx, dy, pdev, sx, sy, w, h, 0x00CC0020, 0);
}

int drv_init(void)
{
    char name[64], tr[8];
    DWORD n = GetEnvironmentVariableA("W98RW_DISPLAY", name, sizeof name);
    if (!n || n >= sizeof name)
        return 0;
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        return 0;
    int (WINAPI *init)(int) = (void *)GetProcAddress(h, "W16_Init");
    u16 (WINAPI *load)(const char *) = (void *)GetProcAddress(h, "W16_LoadModule");
    u32 (WINAPI *proc)(u16, const char *) = (void *)GetProcAddress(h, "W16_GetProcAddress");
    call16 = (void *)GetProcAddress(h, "W16_CallProc");
    map_ls = (void *)GetProcAddress(h, "W16_MapLS");
    map_sl = (void *)GetProcAddress(h, "W16_MapSL");
    if (!init || !load || !proc || !call16 || !map_ls || !map_sl || init(GetEnvironmentVariableA("W98RW_W16TRACE", tr, sizeof tr) != 0))
        return 0;
    u16 m = load(name);
    if (!m) {
        dbgout("gdi: display driver %s not loaded\n", name);
        return 0;
    }
    u32 fn_enable = proc(m, (const char *)5);
    fn_bitblt = proc(m, (const char *)1);
    fn_disable = proc(m, (const char *)4);
    fn_realize = proc(m, (const char *)10);
    if (!fn_enable || !fn_bitblt || !fn_realize)
        return 0;
    /* Enable(lpDevice, InquireInfo, "DISPLAY", NULL, NULL): GDIINFO, then
     * Enable(lpDevice, EnableDevice, ...) into a PDEVICE of its size */
    static u8 gdiinfo[256];
    static short dm[16] = { 13 };   /* DRAWMODE: R2_COPYPEN */
    u32 pi = map_ls(gdiinfo, sizeof gdiinfo), pt = map_ls("DISPLAY", 8);
    dmode = map_ls(dm, sizeof dm);
    u16 a[9] = { hi(pi), lo(pi), 1, hi(pt), lo(pt), 0, 0, 0, 0 };
    if (!call16(fn_enable, a, 9, NULL))
        return 0;
    u32 size = *(const u16 *)(gdiinfo + 26);
    if (size < 0x30 || size > 0x4000)
        return 0;
    pdev_mem = mem_alloc(size);
    pdev = map_ls(pdev_mem, size);
    u16 b[9] = { hi(pdev), lo(pdev), 0, hi(pt), lo(pt), 0, 0, 0, 0 };
    if (!(u16)call16(fn_enable, b, 9, NULL) || *(const u16 *)pdev_mem != 0x5250 || pdev_mem[9] != 8) {
        dbgout("gdi: display driver %s: Enable failed\n", name);
        return 0;
    }
    u16 sel = *(const u16 *)(pdev_mem + DE_BITSSEL);
    u32 off = *(const u32 *)(pdev_mem + DE_BITSOFF);
    screen.w = *(const u16 *)(pdev_mem + 2);
    screen.h = *(const u16 *)(pdev_mem + 4);
    screen.pitch = *(const int *)(pdev_mem + DE_DELTA);
    if (!screen.pitch)
        screen.pitch = *(const u16 *)(pdev_mem + 6);
    screen.bits = (u8 *)map_sl((u32)sel << 16) + off;
    begin_acc = *(const u32 *)(pdev_mem + DE_BEGIN);
    drv_on = 1;
    dbgout("gdi: display driver %s, %dx%dx8, frame buffer at %x\n", name, screen.w, screen.h, (u32)screen.bits);
    return 1;
}

void drv_exit(void)
{
    if (!drv_on)
        return;
    drv_sync();
    if (fn_disable) {
        u16 a[2] = { hi(pdev), lo(pdev) };
        call16(fn_disable, a, 2, NULL);
    }
    drv_on = 0;
}
