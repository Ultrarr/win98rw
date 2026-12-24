/* USER32.DLL for win98rw: the case and kind of characters, ANSI and OEM.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* the case and type tables of the ANSI code page, from our KERNEL32
 * (W98RW_NlsTables, nls.c); Latin-1 rules without it */
struct nls_tables { u8 upper[256], lower[256]; u16 ctype[256]; };
static const struct nls_tables *nls;
static const struct nls_tables *tables(void)
{
    static struct nls_tables own;
    if (nls)
        return nls;
    const struct nls_tables *(WINAPI *fn)(void) = K32_PROC("NlsTables");
    if (fn && (nls = fn()))
        return nls;
    for (int c = 0; c < 256; c++) {
        int up = (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7);
        int lo = (c >= 'a' && c <= 'z') || (c >= 0xDF && c != 0xF7);
        own.upper[c] = (u8)((c >= 'a' && c <= 'z') || (c >= 0xE0 && c != 0xF7 && c != 0xFF) ? c - 32 : c);
        own.lower[c] = (u8)(up && c != 0xDF ? c + 32 : c);
        own.ctype[c] = (u16)((up ? C1_UPPER | C1_ALPHA : 0) | (lo ? C1_LOWER | C1_ALPHA : 0) |
                             (c >= '0' && c <= '9' ? C1_DIGIT : 0));
    }
    return nls = &own;
}
static int is_up(u8 c) { return (tables()->ctype[c] & C1_UPPER) != 0; }
static int is_lo(u8 c) { return (tables()->ctype[c] & C1_LOWER) != 0; }
static u8 to_up(u8 c) { return tables()->upper[c]; }
static u8 to_lo(u8 c) { return tables()->lower[c]; }

EXPORT LPSTR WINAPI CharUpperA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_up((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_up((u8)*p);
    return s;
}
EXPORT LPSTR WINAPI CharLowerA(LPSTR s)
{
    if (IS_INTRESOURCE(s)) return (LPSTR)(u32)to_lo((u8)(u32)s);
    for (char *p = s; *p; p++) *p = (char)to_lo((u8)*p);
    return s;
}
EXPORT DWORD WINAPI CharUpperBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_up((u8)s[i]); return n; }
EXPORT DWORD WINAPI CharLowerBuffA(LPSTR s, DWORD n) { for (DWORD i = 0; i < n; i++) s[i] = (char)to_lo((u8)s[i]); return n; }
EXPORT LPSTR WINAPI CharNextA(LPCSTR s) { return (LPSTR)(*s ? s + 1 : s); }
EXPORT LPSTR WINAPI CharPrevA(LPCSTR start, LPCSTR s) { return (LPSTR)(s > start ? s - 1 : start); }
/* our code pages are single-byte */
EXPORT LPSTR WINAPI CharNextExA(WORD cp, LPCSTR s, DWORD f) { return CharNextA(s); }
EXPORT LPSTR WINAPI CharPrevExA(WORD cp, LPCSTR start, LPCSTR s, DWORD f) { return CharPrevA(start, s); }
EXPORT BOOL WINAPI IsCharAlphaA(CHAR c) { return (tables()->ctype[(u8)c] & C1_ALPHA) != 0; }
EXPORT BOOL WINAPI IsCharAlphaNumericA(CHAR c) { return (tables()->ctype[(u8)c] & (C1_ALPHA | C1_DIGIT)) != 0; }
EXPORT BOOL WINAPI IsCharUpperA(CHAR c) { return is_up((u8)c); }
EXPORT BOOL WINAPI IsCharLowerA(CHAR c) { return is_lo((u8)c); }

/* ANSI <-> OEM code page, through Unicode (KERNEL32) */
static void cp_convert(UINT from, UINT to, LPCSTR s, LPSTR d, DWORD n)
{
    WCHAR w[256];
    while (n) {
        int k = n > 256 ? 256 : (int)n;
        MultiByteToWideChar(from, 0, s, k, w, k);
        WideCharToMultiByte(to, 0, w, k, d, k, NULL, NULL);
        s += k, d += k, n -= (DWORD)k;
    }
}
EXPORT BOOL WINAPI CharToOemBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_ACP, CP_OEMCP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI OemToCharBuffA(LPCSTR s, LPSTR d, DWORD n) { if (!s || !d) return FALSE; cp_convert(CP_OEMCP, CP_ACP, s, d, n); return TRUE; }
EXPORT BOOL WINAPI CharToOemA(LPCSTR s, LPSTR d) { return s && CharToOemBuffA(s, d, strlen(s) + 1); }
EXPORT BOOL WINAPI OemToCharA(LPCSTR s, LPSTR d) { return s && OemToCharBuffA(s, d, strlen(s) + 1); }
