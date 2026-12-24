/* A small stand-in for Wine's wine/debug.h, so that the Wine sources of
 * D3DRM.DLL and D3DXOF.DLL build in win98rw with few changes. The messages
 * are half of both DLLs' code, so only `make RMTRACE=1` (W98RW_RMTRACE) keeps
 * them; there they go to the debug console when W98RW_D3DRMTRACE is set: 1
 * for FIXME/ERR/WARN, 2 for TRACE as well.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_WINE_DEBUG_H
#define W98RW_WINE_DEBUG_H
#include <windef.h>
#include <guiddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef W98RW_RMTRACE
extern int w98rw_rm_trace;              /* 0, 1 or 2; set by DllMain */
#else
#define w98rw_rm_trace 0                /* the compiler drops every message */
#endif
void w98rw_rm_log(const char *cls, const char *func, const char *fmt, ...);
const char *w98rw_rm_dbgstr_guid(const GUID *id);
const char *w98rw_rm_dbgstr_an(const char *s, int n);
const char *w98rw_rm_sprintf(const char *fmt, ...);

#define WINE_DEFAULT_DEBUG_CHANNEL(ch) static const char __wine_dbch[] __attribute__((unused)) = #ch
#define WINE_DECLARE_DEBUG_CHANNEL(ch) static const char __wine_dbch_##ch[] __attribute__((unused)) = #ch
#define TRACE_ON(ch) (w98rw_rm_trace >= 2)
#define WARN_ON(ch) (w98rw_rm_trace >= 1)
#define ERR_ON(ch) (w98rw_rm_trace >= 1)
#define WINE_LOG_(lvl, cls, ...) do { if (w98rw_rm_trace >= (lvl)) w98rw_rm_log(cls, __func__, __VA_ARGS__); } while (0)
#define TRACE(...) WINE_LOG_(2, "trace", __VA_ARGS__)
#define WARN(...) WINE_LOG_(1, "warn", __VA_ARGS__)
#define FIXME(...) WINE_LOG_(1, "fixme", __VA_ARGS__)
#define ERR(...) WINE_LOG_(1, "err", __VA_ARGS__)
#define wine_dbg_printf(...) WINE_LOG_(2, "", __VA_ARGS__)
#define wine_dbg_sprintf w98rw_rm_sprintf

static inline const char *debugstr_guid(const GUID *id) { return w98rw_rm_dbgstr_guid(id); }
static inline const char *debugstr_an(const char *s, int n) { return w98rw_rm_dbgstr_an(s, n); }
static inline const char *debugstr_a(const char *s) { return w98rw_rm_dbgstr_an(s, -1); }
static inline const char *debugstr_fourcc(unsigned int c)
{
    return w98rw_rm_sprintf("'%c%c%c%c'", (char)c, (char)(c >> 8), (char)(c >> 16), (char)(c >> 24));
}
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif
#endif
