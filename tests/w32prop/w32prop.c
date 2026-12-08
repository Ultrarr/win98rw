/* W32PROP.DLL - a 32-bit device property page provider for CONTROL /T:
 * TESTDRV.INF names it as the EnumPropPages32 of its second device. Its
 * EnumPropPages checks the DEVICE_INFO it gets (size, description, the
 * device's key) and adds one page; the page sets DI_NEEDRESTART in the
 * DEVICE_INFO's Flags when it is shown (PSN_SETACTIVE), which the control
 * panel's test reads back. docs/cleanroom/win16-thunks.md, section 9.1.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <prsht.h>

#define DI_SIZE 698             /* DEVICE_INFO (packed) */
#define DI_DESC 6               /* szDescription */
#define DI_SUBKEY 270           /* szRegSubkey */
#define DI_FLAGS 558
#define DI_NEEDRESTART 0x80

static HINSTANCE inst;
static WORD tmpl[32];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)why; (void)r;
    inst = h;
    return TRUE;
}

static INT_PTR CALLBACK page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (m == WM_INITDIALOG) {
        SetWindowLongA(h, DWL_USER, (LONG)((PROPSHEETPAGEA *)lp)->lParam);
        return TRUE;
    }
    if (m == WM_NOTIFY && ((NMHDR *)lp)->code == (UINT)PSN_SETACTIVE) {
        BYTE *di = (BYTE *)GetWindowLongA(h, DWL_USER);
        if (di)
            *(DWORD *)(di + DI_FLAGS) |= DI_NEEDRESTART;
        SetWindowLongA(h, DWL_MSGRESULT, 0);
        return TRUE;
    }
    return FALSE;
}

static int prefix(const char *s, const char *p)
{
    while (*p)
        if ((*s++ | 0x20) != (*p++ | 0x20))
            return 0;
    return 1;
}

__declspec(dllexport) BOOL WINAPI DevPropPages(void *info, LPFNADDPROPSHEETPAGE add, LPARAM lp)
{
    BYTE *di = info;
    if (!di || *(WORD *)di != DI_SIZE || !di[DI_DESC] || !prefix((char *)di + DI_SUBKEY, "Enum\\ROOT\\W98RW0001\\"))
        return FALSE;
    DLGTEMPLATE *t = (DLGTEMPLATE *)tmpl;
    t->style = WS_CHILD | DS_CONTROL;
    t->cx = 200;
    t->cy = 120;                /* no controls, menu, class or title: the rest stays 0 */
    PROPSHEETPAGEA p;
    for (unsigned i = 0; i < sizeof p; i++)
        ((volatile char *)&p)[i] = 0;
    p.dwSize = sizeof p;
    p.dwFlags = PSP_DLGINDIRECT | PSP_USETITLE;
    p.hInstance = inst;
    p.pResource = t;
    p.pszTitle = "W32PROP";
    p.pfnDlgProc = page_proc;
    p.lParam = (LPARAM)di;
    HPROPSHEETPAGE hp = CreatePropertySheetPageA(&p);
    if (hp && !add(hp, lp))
        DestroyPropertySheetPage(hp);
    return TRUE;
}
