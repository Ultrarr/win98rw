/* OLEDLG.DLL for win98rw: the OLE user-interface dialogs.
 *
 * MFC programs link it for "Insert Object", "Paste Special", "Busy" and
 * friends (Worms Armageddon's WA.EXE imports OleUIBusyA by ordinal).
 * win98rw has no OLE embedding, so every dialog answers as if the user
 * pressed Cancel and the menu helper adds no verbs. The ordinals are those
 * of Windows' own OLEDLG.DLL (oledlg.def), since programs import by them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#define OLEUI_CANCEL 2

#define DIALOG(name) UINT WINAPI name(void *p) { return OLEUI_CANCEL; }
DIALOG(OleUIInsertObjectA) DIALOG(OleUIInsertObjectW)
DIALOG(OleUIPasteSpecialA) DIALOG(OleUIPasteSpecialW)
DIALOG(OleUIEditLinksA) DIALOG(OleUIEditLinksW)
DIALOG(OleUIChangeIconA) DIALOG(OleUIChangeIconW)
DIALOG(OleUIConvertA) DIALOG(OleUIConvertW)
DIALOG(OleUIBusyA) DIALOG(OleUIBusyW)
DIALOG(OleUIObjectPropertiesA) DIALOG(OleUIObjectPropertiesW)
DIALOG(OleUIChangeSourceA) DIALOG(OleUIChangeSourceW)

/* no verbs: the menu item is left as it is, greyed */
BOOL WINAPI OleUIAddVerbMenuA(void *obj, LPCSTR name, HMENU menu, UINT pos, UINT first, UINT last,
                                     BOOL convert, UINT convert_id, HMENU *sub)
{
    if (sub)
        *sub = NULL;
    if (menu)
        EnableMenuItem(menu, pos, MF_BYPOSITION | MF_GRAYED);
    return FALSE;
}

BOOL WINAPI OleUIAddVerbMenuW(void *obj, LPCWSTR name, HMENU menu, UINT pos, UINT first, UINT last,
                                     BOOL convert, UINT convert_id, HMENU *sub)
{
    return OleUIAddVerbMenuA(obj, NULL, menu, pos, first, last, convert, convert_id, sub);
}

BOOL WINAPI OleUICanConvertOrActivateAs(REFCLSID c, BOOL link, WORD fmt) { return FALSE; }
BOOL WINAPI OleUIUpdateLinksA(void *c, HWND h, LPSTR title, int n) { return TRUE; }
BOOL WINAPI OleUIUpdateLinksW(void *c, HWND h, LPWSTR title, int n) { return TRUE; }
int __cdecl OleUIPromptUserA(int tmpl, HWND h, ...) { return IDCANCEL; }
int __cdecl OleUIPromptUserW(int tmpl, HWND h, ...) { return IDCANCEL; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
