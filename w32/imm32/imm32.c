/* IMM32.DLL for win98rw: the Input Method Manager. Windows 98 outside the
 * Far East editions has the DLL but no input method editors, and win98rw
 * has none either: there is no input context, no IME window, and every
 * call answers as it does on such a system (no context, nothing open,
 * nothing composed). Programs import it for the East Asian editions
 * (Windows Installer's MSIHND.DLL, RichEdit 2.0). Written from the
 * Platform SDK documentation of these functions.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"
#include <imm.h>

#pragma GCC diagnostic ignored "-Wunused-parameter"

EXPORT HIMC WINAPI ImmGetContext(HWND w) { return NULL; }
EXPORT BOOL WINAPI ImmReleaseContext(HWND w, HIMC c) { return FALSE; }
EXPORT HIMC WINAPI ImmAssociateContext(HWND w, HIMC c) { return NULL; }
EXPORT BOOL WINAPI ImmAssociateContextEx(HWND w, HIMC c, DWORD f) { return TRUE; }
EXPORT HIMC WINAPI ImmCreateContext(void) { return NULL; }
EXPORT BOOL WINAPI ImmDestroyContext(HIMC c) { return FALSE; }
EXPORT BOOL WINAPI ImmGetOpenStatus(HIMC c) { return FALSE; }
EXPORT BOOL WINAPI ImmSetOpenStatus(HIMC c, BOOL o) { return FALSE; }
EXPORT BOOL WINAPI ImmIsIME(HKL k) { return FALSE; }
EXPORT HWND WINAPI ImmGetDefaultIMEWnd(HWND w) { return NULL; }
EXPORT BOOL WINAPI ImmGetConversionStatus(HIMC c, LPDWORD conv, LPDWORD sent)
{
    if (conv) *conv = 0;
    if (sent) *sent = 0;
    return FALSE;
}
EXPORT BOOL WINAPI ImmSetConversionStatus(HIMC c, DWORD conv, DWORD sent) { return FALSE; }
EXPORT LONG WINAPI ImmGetCompositionStringA(HIMC c, DWORD i, LPVOID b, DWORD n) { return IMM_ERROR_GENERAL; }
EXPORT LONG WINAPI ImmGetCompositionStringW(HIMC c, DWORD i, LPVOID b, DWORD n) { return IMM_ERROR_GENERAL; }
EXPORT BOOL WINAPI ImmSetCompositionStringA(HIMC c, DWORD i, LPVOID a, DWORD an, LPVOID b, DWORD bn) { return FALSE; }
EXPORT BOOL WINAPI ImmGetCompositionWindow(HIMC c, LPCOMPOSITIONFORM f) { return FALSE; }
EXPORT BOOL WINAPI ImmSetCompositionWindow(HIMC c, LPCOMPOSITIONFORM f) { return FALSE; }
EXPORT BOOL WINAPI ImmGetCompositionFontA(HIMC c, LPLOGFONTA f) { return FALSE; }
EXPORT BOOL WINAPI ImmSetCompositionFontA(HIMC c, LPLOGFONTA f) { return FALSE; }
EXPORT BOOL WINAPI ImmGetCandidateWindow(HIMC c, DWORD i, LPCANDIDATEFORM f) { return FALSE; }
EXPORT BOOL WINAPI ImmSetCandidateWindow(HIMC c, LPCANDIDATEFORM f) { return FALSE; }
EXPORT DWORD WINAPI ImmGetCandidateListA(HIMC c, DWORD i, LPCANDIDATELIST l, DWORD n) { return 0; }
EXPORT BOOL WINAPI ImmNotifyIME(HIMC c, DWORD a, DWORD i, DWORD v) { return FALSE; }
EXPORT UINT WINAPI ImmGetVirtualKey(HWND w) { return VK_PROCESSKEY; }
EXPORT DWORD WINAPI ImmGetProperty(HKL k, DWORD i) { return 0; }
EXPORT UINT WINAPI ImmGetDescriptionA(HKL k, LPSTR b, UINT n) { if (b && n) *b = 0; return 0; }
EXPORT UINT WINAPI ImmGetIMEFileNameA(HKL k, LPSTR b, UINT n) { if (b && n) *b = 0; return 0; }
EXPORT BOOL WINAPI ImmSetStatusWindowPos(HIMC c, LPPOINT p) { return FALSE; }
EXPORT BOOL WINAPI ImmGetStatusWindowPos(HIMC c, LPPOINT p) { return FALSE; }
EXPORT BOOL WINAPI ImmSimulateHotKey(HWND w, DWORD id) { return FALSE; }
EXPORT LRESULT WINAPI ImmEscapeA(HKL k, HIMC c, UINT e, LPVOID d) { return 0; }
EXPORT BOOL WINAPI ImmConfigureIMEA(HKL k, HWND w, DWORD m, LPVOID d) { return FALSE; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
