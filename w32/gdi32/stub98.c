/* GDI32.DLL for win98rw: the functions that Windows 98 SE's GDI32
 * exports and that do nothing there: they set ERROR_CALL_NOT_IMPLEMENTED
 * (120) and return a failure. Programs find them with GetProcAddress, call
 * them and take their other way, the ANSI function most often.
 *
 * Measured on Windows 98 SE with tools/apiprobe (group "stubs").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
void __stdcall SetLastError(unsigned long e);
#include "../lib/stub98.h"

FAILS(AddFontResourceW, 1, 0)
FAILS(CreateColorSpaceW, 1, 0)
FAILS(CreateFontIndirectW, 1, 0)
FAILS(EnableEUDC, 1, 0)
FAILS(GetLayout, 1, 0)
FAILS(RemoveFontResourceW, 1, 0)
FAILS(SetFontEnumeration, 1, 0)
FAILS(GetTextMetricsW, 2, 0)
FAILS(GetWorldTransform, 2, 0)
FAILS(ResetDCW, 2, 0)
FAILS(SetICMProfileW, 2, 0)
FAILS(SetLayout, 2, 0)
FAILS(SetWorldTransform, 2, 0)
FAILS(StartDocW, 2, 0)
FAILS(CombineTransform, 3, 0)
FAILS(EnumICMProfilesW, 3, 0)
FAILS(GetICMProfileW, 3, 0)
FAILS(GetKerningPairsW, 3, 0)
FAILS(GetLogColorSpaceW, 3, 0)
FAILS(GetOutlineTextMetricsW, 3, 0)
FAILS(GetTextFaceW, 3, 0)
FAILS(ModifyWorldTransform, 3, 0)
FAILS(PolyTextOutW, 3, 0)
FAILS(CreateDCW, 4, 0)
FAILS(CreateICW, 4, 0)
FAILS(CreateScalableFontResourceW, 4, 0)
FAILS(EnumFontFamiliesW, 4, 0)
FAILS(EnumFontsW, 4, 0)
FAILS(GetCharABCWidthsFloatW, 4, 0)
FAILS(GetCharABCWidthsW, 4, 0)
FAILS(GetCharWidth32W, 4, 0)
FAILS(GetCharWidthFloatW, 4, 0)
FAILS(GetFontResourceInfo, 4, 0)
FAILS(UpdateICMRegKeyW, 4, 0)
FAILS(EnumFontFamiliesExW, 5, 0)
FAILS(DeviceCapabilitiesEx, 6, 0)
FAILS(DeviceCapabilitiesExA, 6, 0)
FAILS(DeviceCapabilitiesExW, 6, 0)
FAILS(GetCharacterPlacementW, 6, 0)
FAILS(GetGlyphOutlineW, 7, 0)
FAILS(GetTextExtentExPointW, 7, 0)
FAILS(PlgBlt, 10, 0)
FAILS(CreateFontW, 14, 0)
