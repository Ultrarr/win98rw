/* COMDLG32.DLL for win98rw: the error code and the dialogs that need a
 * printer or are modeless text search, and what all dialogs share. There
 * are no printers (see WINSPOOL.DRV): PrintDlg and PageSetupDlg answer
 * PDERR_NODEFAULTPRN, as Windows 98 does on a machine without one.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

HINSTANCE cd_inst;
DWORD cd_tls;
UINT cd_lbsel, cd_fileok, cd_help, cd_colorok, cd_setrgb;
static DWORD last_error;

void cd_error(DWORD e) { last_error = e; }
EXPORT DWORD WINAPI CommDlgExtendedError(void) { return last_error; }

void cd_register(void)
{
    if (cd_setrgb)
        return;
    cd_lbsel = RegisterWindowMessageA(LBSELCHSTRINGA);
    cd_fileok = RegisterWindowMessageA(FILEOKSTRINGA);
    cd_help = RegisterWindowMessageA(HELPMSGSTRINGA);
    cd_colorok = RegisterWindowMessageA(COLOROKSTRINGA);
    cd_setrgb = RegisterWindowMessageA(SETRGBSTRINGA);
}

void cd_str(int id, char *b, int n, const char *def)
{
    if (!LoadStringA(cd_inst, (UINT)id, b, n))
        strncpy_(b, def, (unsigned)n);
}

int cd_say(HWND d, int id, const char *def, const char *arg, const char *title, UINT flags)
{
    char msg[MAX_PATH + 128], fmt[128];
    cd_str(id, fmt, sizeof fmt, def);
    snprintf_(msg, sizeof msg, fmt, arg);
    return MessageBoxA(d, msg, title, flags);
}

DWORD cd_template(int how, HINSTANCE m, LPCSTR name, const void **t)
{
    *t = NULL;
    if (how == CD_NOTEMPLATE)
        return 0;
    HGLOBAL g = (HGLOBAL)m;
    if (how == CD_BYNAME) {
        if (!name)
            return CDERR_NOTEMPLATE;
        HRSRC r = FindResourceA(m, name, (LPCSTR)RT_DIALOG);
        if (!r)
            return CDERR_FINDRESFAILURE;
        g = LoadResource(m, r);
    }
    *t = g ? LockResource(g) : NULL;
    return *t ? 0 : CDERR_LOADRESFAILURE;
}

INT_PTR cd_dialog(int how, HINSTANCE m, const void *t, int id, HWND owner, DLGPROC proc, LPARAM lp)
{
    if (!t)
        return DialogBoxParamA(cd_inst, MAKEINTRESOURCEA(id), owner, proc, lp);
    return DialogBoxIndirectParamA(how == CD_BYNAME && m ? m : cd_inst, t, owner, proc, lp);
}

void cd_drop(HWND d, int id)
{
    HWND c = GetDlgItem(d, id);
    if (c) {
        ShowWindow(c, SW_HIDE);
        EnableWindow(c, FALSE);
    }
}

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
