/* COMDLG32.DLL for win98rw: the error code and the dialogs that need a
 * printer or are modeless text search. There are no printers (see
 * WINSPOOL.DRV): PrintDlg and PageSetupDlg answer PDERR_NODEFAULTPRN, as
 * Windows 98 does on a machine without one.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

HINSTANCE cd_inst;
DWORD cd_tls;
static DWORD last_error;

void cd_error(DWORD e) { last_error = e; }
EXPORT DWORD WINAPI CommDlgExtendedError(void) { return last_error; }

EXPORT BOOL WINAPI PrintDlgA(LPPRINTDLGA p)
{
    if (p && p->lStructSize >= sizeof *p) {
        p->hDevMode = NULL;
        p->hDevNames = NULL;
        p->hDC = NULL;
    }
    if (!(p && p->lStructSize >= sizeof *p && (p->Flags & PD_RETURNDEFAULT)))
        MessageBoxA(p ? p->hwndOwner : NULL, "No printers are installed.", NULL, MB_OK | MB_ICONEXCLAMATION);
    cd_error(PDERR_NODEFAULTPRN);
    return FALSE;
}

EXPORT BOOL WINAPI PageSetupDlgA(LPPAGESETUPDLGA p)
{
    cd_error(PDERR_NODEFAULTPRN);
    return FALSE;
}

EXPORT HWND WINAPI FindTextA(LPFINDREPLACEA f) { cd_error(CDERR_INITIALIZATION); return NULL; }
EXPORT HWND WINAPI ReplaceTextA(LPFINDREPLACEA f) { cd_error(CDERR_INITIALIZATION); return NULL; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        cd_inst = h;
        cd_tls = TlsAlloc();
    } else if (why == DLL_PROCESS_DETACH) {
        TlsFree(cd_tls);
    }
    return TRUE;
}
