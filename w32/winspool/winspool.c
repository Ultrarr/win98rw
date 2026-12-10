/* WINSPOOL.DRV for win98rw: the print spooler with no printers.
 *
 * Printing is not part of the system. Programs that link the spooler (an
 * image viewer's Print command) load and are told there is no printer:
 * EnumPrinters lists none, OpenPrinter fails with ERROR_INVALID_PRINTER_NAME.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include "../lib/mini.h"

EXPORT BOOL WINAPI EnumPrintersA(DWORD f, LPSTR name, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    if (need) *need = 0;
    if (ret) *ret = 0;
    return TRUE;
}
EXPORT BOOL WINAPI OpenPrinterA(LPSTR name, LPHANDLE h, LPVOID d)
{
    if (h) *h = NULL;
    SetLastError(ERROR_INVALID_PRINTER_NAME);
    return FALSE;
}
EXPORT BOOL WINAPI ClosePrinter(HANDLE h) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
EXPORT BOOL WINAPI GetPrinterA(HANDLE h, DWORD l, LPBYTE b, DWORD n, LPDWORD need)
{
    if (need) *need = 0;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT BOOL WINAPI GetPrinterDriverA(HANDLE h, LPSTR env, DWORD l, LPBYTE b, DWORD n, LPDWORD need)
{
    if (need) *need = 0;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT LONG WINAPI DocumentPropertiesA(HWND w, HANDLE h, LPSTR name, PDEVMODEA out, PDEVMODEA in, DWORD mode) { return -1; }
EXPORT LONG WINAPI AdvancedDocumentPropertiesA(HWND w, HANDLE h, LPSTR name, PDEVMODEA out, PDEVMODEA in) { return 0; }
/* exported as DeviceCapabilitiesA: GDI headers declare that name too */
__asm__(".section .drectve\n.ascii \" -export:DeviceCapabilitiesA=dev_caps@20\"\n.text");
int WINAPI dev_caps(LPCSTR dev, LPCSTR port, WORD cap, LPSTR out, const DEVMODEA *dm) { return -1; }
EXPORT BOOL WINAPI EnumJobsA(HANDLE h, DWORD first, DWORD n, DWORD l, LPBYTE b, DWORD cb, LPDWORD need, LPDWORD ret)
{
    if (need) *need = 0;
    if (ret) *ret = 0;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT DWORD WINAPI StartDocPrinterA(HANDLE h, DWORD l, LPBYTE d) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
EXPORT BOOL WINAPI EndDocPrinter(HANDLE h) { return FALSE; }
EXPORT BOOL WINAPI StartPagePrinter(HANDLE h) { return FALSE; }
EXPORT BOOL WINAPI EndPagePrinter(HANDLE h) { return FALSE; }
EXPORT BOOL WINAPI WritePrinter(HANDLE h, LPVOID b, DWORD n, LPDWORD w) { if (w) *w = 0; return FALSE; }
EXPORT BOOL WINAPI AbortPrinter(HANDLE h) { return FALSE; }
EXPORT BOOL WINAPI PrinterProperties(HWND w, HANDLE h) { return FALSE; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

/* the ports printers could use: none (InstallShield 5 asks while it sets up) */
EXPORT BOOL WINAPI EnumPortsA(LPSTR name, DWORD level, LPBYTE buf, DWORD n, LPDWORD need, LPDWORD ret)
{
    (void)name; (void)level; (void)buf; (void)n;
    if (need) *need = 0;
    if (ret) *ret = 0;
    return TRUE;
}
