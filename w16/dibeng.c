/* The built-in DIBENG module: the DIB engine that Windows 95/98 display
 * minidrivers are built on. Its entry points by ordinal with their
 * argument sizes (docs/cleanroom/win16-display.md, section 5); the
 * drawing itself comes in the next step, until then each call is logged
 * and fails.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

static u32 unimpl(struct w16frame *f)
{
    w16_log("DIBENG entry %u not implemented yet", f->id & 0xFFFF);
    return 0;
}

#define E(o, n, name) { o, n, name, unimpl, 0 }

static const struct w16entry dib_e[] = {
    E(1, 32, "DIB_BitBlt"),
    E(2, 12, "DIB_ColorInfo"),
    E(3, 14, "DIB_Control"),
    E(4, 4, "DIB_Disable"),
    E(5, 18, "DIB_Enable"),
    E(6, 16, "DIB_EnumDFonts"),
    E(7, 14, "DIB_EnumObj"),
    E(8, 28, "DIB_Output"),
    E(9, 16, "DIB_Pixel"),
    E(10, 18, "DIB_RealizeObject"),
    E(11, 30, "DIB_StrBlt"),
    E(12, 14, "DIB_ScanLR"),
    E(13, 12, "DIB_DeviceMode"),
    E(14, 40, "DIB_ExtTextOut"),
    E(15, 24, "DIB_GetCharWidth"),
    E(16, 14, "DIB_DeviceBitmap"),
    E(17, 28, "DIB_FastBorder"),
    E(18, 12, "DIB_SetAttribute"),
    E(19, 26, "DIB_DibBlt"),
    E(20, 0, "DIB_CreateDIBitmap"),
    E(21, 32, "DIB_DibToDevice"),
    E(22, 8, "DIB_SetPalette"),
    E(23, 8, "DIB_GetPalette"),
    E(24, 4, "DIB_SetPaletteTranslate"),
    E(25, 4, "DIB_GetPaletteTranslate"),
    E(26, 12, "DIB_UpdateColors"),
    E(27, 40, "DIB_StretchBlt"),
    E(28, 50, "DIB_StretchDIBits"),
    E(29, 16, "DIB_SelectBitmap"),
    E(30, 16, "DIB_BitmapBits"),
    E(101, 4, "DIB_Inquire"),
    E(102, 8, "DIB_SetCursorExt"),
    E(103, 8, "DIB_MoveCursorExt"),
    E(104, 4, "DIB_CheckCursorExt"),
    E(105, 14, "DIB_BeginAccess"),
    E(106, 6, "DIB_EndAccess"),
    E(300, 14, "CreateDIBPDevice"),
    E(400, 22, "DIB_RealizeObjectExt"),
    E(401, 30, "DIB_DibBltExt"),
    E(402, 18, "DIB_EnumObjExt"),
    E(403, 48, "DIB_ExtTextOutExt"),
    E(404, 16, "DIB_UpdateColorsExt"),
    E(405, 12, "DIB_SetPaletteExt"),
    E(406, 12, "DIB_GetPaletteExt"),
    E(407, 8, "DIB_SetPaletteTranslateExt"),
    E(408, 8, "DIB_GetPaletteTranslateExt"),
};

const struct w16builtin w16_dibeng = { "DIBENG", dib_e, sizeof dib_e / sizeof dib_e[0] };
