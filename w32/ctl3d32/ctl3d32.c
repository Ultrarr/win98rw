/* CTL3D32.DLL for win98rw: the "3D controls" library that Windows 3.1
 * and NT 3.5 programs carried to give their dialogs a chiselled look.
 * On Windows 95 and 98 the system's own controls and dialogs already
 * look that way, and CTL3D32's documentation says it then leaves them
 * to the system: registration succeeds, subclassing does nothing, and
 * the colour messages fall back to the default handling. That is what
 * this does (System Shock's VEBE.EXE imports it).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

#define EXPORT __declspec(dllexport)

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

EXPORT BOOL WINAPI Ctl3dRegister(HINSTANCE h) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dUnregister(HINSTANCE h) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dAutoSubclass(HINSTANCE h) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dAutoSubclassEx(HINSTANCE h, DWORD f) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dUnAutoSubclass(void) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dSubclassDlg(HWND h, WORD f) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dSubclassDlgEx(HWND h, DWORD f) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dSubclassCtl(HWND h) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dSubclassCtlEx(HWND h, int t) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dUnsubclassCtl(HWND h) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dColorChange(void) { return TRUE; }
EXPORT BOOL WINAPI Ctl3dEnabled(void) { return FALSE; }     /* the system draws the 3D look */
EXPORT WORD WINAPI Ctl3dGetVer(void) { return 0x0231; }    /* the last CTL3D32, 2.31 */
EXPORT BOOL WINAPI Ctl3dIsAutoSubclass(void) { return FALSE; }
EXPORT void WINAPI Ctl3dWinIniChange(void) {}
EXPORT BOOL WINAPI Ctl3dSetStyle(HANDLE h, LPSTR s, WORD w) { return FALSE; }   /* a stub in CTL3D32 itself */
EXPORT HBRUSH WINAPI Ctl3dCtlColor(HDC dc, LONG l) { return NULL; }
EXPORT HBRUSH WINAPI Ctl3dCtlColorEx(UINT m, WPARAM wp, LPARAM lp) { return NULL; }
EXPORT LONG WINAPI Ctl3dDlgFramePaint(HWND h, UINT m, WPARAM wp, LPARAM lp) { return (LONG)DefWindowProcA(h, m, wp, lp); }
/* the dialog procedure CTL3D gives subclassed dialogs: the plain one */
EXPORT LONG WINAPI Ctl3dDlgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return (LONG)DefDlgProcA(h, m, wp, lp); }
/* the 3D window procedures of a control class: the system's own control
 * draws the 3D look, so they hand the message to the class's procedure */
static LONG base(const char *cls, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    WNDCLASSA wc;
    if (!GetClassInfoA(NULL, cls, &wc) || !wc.lpfnWndProc)
        return (LONG)DefWindowProcA(h, m, wp, lp);
    return (LONG)CallWindowProcA(wc.lpfnWndProc, h, m, wp, lp);
}

EXPORT LONG WINAPI BtnWndProc3d(HWND h, UINT m, WPARAM wp, LPARAM lp) { return base("Button", h, m, wp, lp); }
EXPORT LONG WINAPI EditWndProc3d(HWND h, UINT m, WPARAM wp, LPARAM lp) { return base("Edit", h, m, wp, lp); }
EXPORT LONG WINAPI ListWndProc3d(HWND h, UINT m, WPARAM wp, LPARAM lp) { return base("ListBox", h, m, wp, lp); }
EXPORT LONG WINAPI ComboWndProc3d(HWND h, UINT m, WPARAM wp, LPARAM lp) { return base("ComboBox", h, m, wp, lp); }
EXPORT LONG WINAPI StaticWndProc3d(HWND h, UINT m, WPARAM wp, LPARAM lp) { return base("Static", h, m, wp, lp); }
