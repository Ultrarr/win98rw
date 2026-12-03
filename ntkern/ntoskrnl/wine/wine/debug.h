/* SPDX-License-Identifier: GPL-2.0-or-later
 * The debug macros of the Wine sources we use, on top of our kernel log:
 * TRACE only with W98RW_NTKTRACE set, FIXME/WARN/ERR always (once is
 * enough for a FIXME, so it is rate-limited by call site). */
#ifndef W98RW_WINE_DEBUG_H
#define W98RW_WINE_DEBUG_H
#include "../../ntk.h"

#define WINE_DEFAULT_DEBUG_CHANNEL(ch) static const char __wine_dbch[] = #ch
#define WINE_DECLARE_DEBUG_CHANNEL(ch) static const char __wine_dbch_##ch[] __attribute__((unused)) = #ch

#define TRACE(...) do { if (ntk_trace > 1) { ntk_log("%s:%s: ", __wine_dbch, __func__); ntk_log(__VA_ARGS__); } } while (0)
#define TRACE_(ch) if (ntk_trace > 1) ntk_log
#define WARN(...) do { if (ntk_trace) { ntk_log("%s:%s: ", __wine_dbch, __func__); ntk_log(__VA_ARGS__); } } while (0)
#define FIXME(...) do { static int once_; if (!once_++) { ntk_log("fixme:%s:%s: ", __wine_dbch, __func__); ntk_log(__VA_ARGS__); } } while (0)
#define ERR(...) do { ntk_log("err:%s:%s: ", __wine_dbch, __func__); ntk_log(__VA_ARGS__); } while (0)
#define TRACE_ON(ch) (ntk_trace > 1)

static inline const char *debugstr_w(const WCHAR *w) { (void)w; return "(str)"; }
static inline const char *debugstr_us(const UNICODE_STRING *u) { (void)u; return "(str)"; }
static inline const char *debugstr_guid(const GUID *g) { (void)g; return "(guid)"; }
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#endif
