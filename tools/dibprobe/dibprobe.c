/* DIBPROBE.EXE - a Windows 3.1/9x program (Win16) that shows what the
 * DIB engine does with the colours a display driver hands it. It makes an
 * 8 bpp DIB device with DIBENG's CreateDIBPDevice, gives it colours with
 * DIB_SetPaletteExt, then logs the bytes of the DIB's colour table and
 * what DIB_GetPaletteExt hands back, to C:\DIBPROBE.LOG; then the flag
 * byte the table gets for colours around the brightness where it changes. For comparing
 * Windows 98 SE with win98rw (docs/cleanroom/win16-display.md, the
 * colours of SetPalette). Built with Open Watcom (mk/win16.mk).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef DWORD (FAR PASCAL *CREATEPDEV)(LPVOID, LPVOID, LPVOID, WORD);
typedef void (FAR PASCAL *PALEXT)(WORD, WORD, LPVOID, LPVOID);

static struct {
    BITMAPINFOHEADER h;
    BYTE colors[256 * 4];
} bi;
static BYTE bits[64];
static BYTE dev[128];
static BYTE in[8 * 4] = {
    0x11, 0x22, 0x33, 0x00,     /* plain */
    0x44, 0x55, 0x66, 0x01,     /* PC_RESERVED */
    0x77, 0x88, 0x99, 0x02,     /* PC_EXPLICIT */
    0xAA, 0xBB, 0xCC, 0x04,     /* PC_NOCOLLAPSE */
    0x12, 0x34, 0x56, 0x80,
    0x00, 0x00, 0xFF, 0x00,
    0xFF, 0x00, 0x00, 0x00,
    0x00, 0x80, 0x80, 0x00,
};
static BYTE out[8 * 4];
static BYTE probe[] = {
    124, 124, 124, 0,  125, 125, 125, 0,  126, 126, 126, 0,  127, 127, 127, 0,
    0, 252, 0, 0,  0, 253, 0, 0,  0, 254, 0, 0,  0, 255, 0, 0,
    255, 0, 255, 0,  255, 128, 0, 0,  0, 128, 255, 0,  255, 127, 0, 0,
    0, 127, 255, 0,  200, 150, 0, 0,  0, 150, 200, 0,  100, 200, 0, 0,
    0, 200, 100, 0,  10, 250, 10, 0,  254, 128, 0, 0,  255, 126, 0, 0,
    255, 125, 0, 0,  255, 124, 0, 0,  0, 126, 255, 0,  0, 125, 255, 0,
    0, 124, 255, 0,  128, 128, 0, 0,  0, 128, 128, 0,  128, 0, 128, 0,
    192, 192, 192, 0,  128, 128, 128, 0,  255, 255, 0, 0,  0, 255, 255, 0,
};
static HFILE log_file = HFILE_ERROR;
static char line[200];

static void note(void)
{
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, line, lstrlen(line));
        _lwrite(log_file, "\r\n", 2);
    }
}

static void dump(const char *what, const BYTE FAR *p, int n)
{
    int i, k = wsprintf(line, "%s:", (LPSTR)what);
    for (i = 0; i < n; i++)
        k += wsprintf(line + k, i % 4 ? " %02X" : "  %02X", p[i]);
    note();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HINSTANCE h;
    CREATEPDEV create;
    PALEXT set, get;
    DWORD r;
    const BYTE FAR *tab;
    int i;

    log_file = _lcreat("C:\\DIBPROBE.LOG", 0);
    h = GetModuleHandle("DIBENG");
    if (!h)
        h = LoadLibrary("DIBENG.DLL");
    wsprintf(line, "DIBPROBE: DIBENG %04X", (UINT)h); note();
    if ((UINT)h < 32)
        goto done;
    create = (CREATEPDEV)GetProcAddress(h, MAKEINTRESOURCE(300));
    set = (PALEXT)GetProcAddress(h, MAKEINTRESOURCE(405));
    get = (PALEXT)GetProcAddress(h, MAKEINTRESOURCE(406));
    if (!create || !set || !get) {
        wsprintf(line, "DIBPROBE: missing export"); note();
        goto done;
    }
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 8;
    bi.h.biHeight = 8;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 8;
    bi.h.biClrUsed = 256;
    for (i = 0; i < 256 * 4; i++)
        bi.colors[i] = (BYTE)(0xE0 + (i & 3));
    r = create(&bi, dev, bits, 0);
    wsprintf(line, "DIBPROBE: CreateDIBPDevice %08lX type %04X flags %04X", r,
             *(WORD *)dev, *(WORD *)(dev + 28)); note();
    tab = *(const BYTE FAR * FAR *)(dev + 32);
    wsprintf(line, "DIBPROBE: deBitmapInfo %s the given BITMAPINFO",
             (LPSTR)(tab == (const BYTE FAR *)&bi ? "is" : "is not")); note();
    set(0, 8, in, dev);
    dump("DIBPROBE: given", in, sizeof in);
    dump("DIBPROBE: table", bi.colors, sizeof in);
    if (tab && tab != (const BYTE FAR *)&bi)
        dump("DIBPROBE: deBitmapInfo table", tab + 40, sizeof in);
    get(0, 8, out, dev);
    dump("DIBPROBE: GetPaletteExt", out, sizeof out);
    /* the flag byte the table gets for colours around the brightness
     * where it changes */
    set(0, sizeof probe / 4, probe, dev);
    {
        int k = wsprintf(line, "DIBPROBE: flags:");
        for (i = 0; i < (int)(sizeof probe / 4); i++)
            k += wsprintf(line + k, " %02X", bi.colors[i * 4 + 3]);
        note();
    }
done:
    wsprintf(line, "DIBPROBE: end"); note();
    if (log_file != HFILE_ERROR)
        _lclose(log_file);
    return 0;
}
