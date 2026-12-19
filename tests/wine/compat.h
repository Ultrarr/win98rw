/* compat.h - included before each file of Wine's conformance tests when
 * scripts/winetest.sh builds them with MinGW's headers instead of Wine's:
 * the definitions Wine's own headers have and MinGW's lack.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define NTSYSAPI
#define DECLSPEC_EXPORT
#include <stddef.h>
#include <windows.h>
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 4
#endif
#ifndef CURSOR_SUPPRESSED
#define CURSOR_SUPPRESSED 2
#endif
/* the 64-bit TEB and PEB fields the tests read under WoW64 only */
typedef struct { ULONG64 Peb; } TEB64;
typedef struct { ULONG64 LdrData; } PEB64;
#include "wine/debug.h"
/* the short names Wine's sources have with __WINESRC__ */
static inline const char *debugstr_an(const char *s, int n) { return wine_dbgstr_an(s, n); }
static inline const char *debugstr_wn(const WCHAR *s, int n) { return wine_dbgstr_wn(s, n); }
static inline const char *debugstr_guid(const struct _GUID *id) { return wine_dbgstr_guid(id); }
static inline const char *debugstr_a(const char *s) { return wine_dbgstr_an(s, -1); }
static inline const char *debugstr_w(const WCHAR *s) { return wine_dbgstr_wn(s, -1); }
