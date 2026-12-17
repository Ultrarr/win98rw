/* W16FAIL.DLL - a 16-bit DLL whose LibMain fails, for W16TEST: LoadLibrary
 * must fail every time, as on Windows 98, and not hand out the module the
 * second time (w16/ne.c). A sound driver that finds no card does this
 * (ES1688.DRV without its VxD).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

int PASCAL LibMain(HINSTANCE inst, WORD ds, WORD heap, LPSTR cmd)
{
    (void)inst; (void)ds; (void)heap; (void)cmd;
    return 0;
}

int FAR PASCAL _export W16Fail(void)
{
    return 1;
}
