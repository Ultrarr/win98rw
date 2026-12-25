/* KERNEL32.DLL for win98rw: code pages and locales (national language
 * support).
 *
 * Code pages: the single-byte ANSI ones 1250, 1251 and 1252, the OEM ones
 * 437, 850 and 866 (tables made by tools/mkcp.py from the Unicode
 * mappings) and UTF-8. The ANSI and OEM code pages of the system come
 * from the registry, where Windows 98 keeps them:
 *   HKLM\System\CurrentControlSet\Control\Nls\CodePage  "ACP", "OEMCP"
 * and the user's locale (LCID, in hex) from
 *   HKCU\Control Panel\International  "Locale"
 * without them the system is US English (1252 and 437).
 *
 * Locales: English (United States, 0409h) and Russian (0419h). Their
 * resources are picked by FindResource (res.c) in the user's language.
 *
 * USER32 gets the case and character type tables of the ANSI code page
 * from W98RW_NlsTables (CharUpper, IsCharAlpha and the like).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "cptab.h"
#include "../../common/vendor/process.h"
#include "../../common/vendor/registry.h"

struct cp { u16 id; u8 oem; const u16 *hi; const u8 *to; };
static const struct cp cps[] = {
#define X(n, o) { n, o, cp_hi_##n, cp_to_##n },
    CP_TABLES(X)
#undef X
};
#define NCP (sizeof cps / sizeof cps[0])

static int loaded;
static u32 acp = 1252, oemcp = 437;
static LCID user_lcid = 0x0409, thread_lcid;
static const struct cp *acp_t, *oem_t;
struct nls_tables { u8 upper[256], lower[256]; u16 ctype[256]; };
static struct nls_tables ansi;

/* ---------------------------------------------------------- registry */

/* a value of a key: its bytes in out (*cb is the room for them), how
 * many in *cb and its type in *type; 0: there is none */
static int reg_value(HKEY root, const char *key, const char *name, char *out, u32 *cb, u32 *type)
{
    u32 k = 0;
    u32 a[6] = { (u32)root, (u32)key, (u32)&k };
    if (k32_kcall(VMM_REG_OPEN_KEY, a))
        return 0;
    u32 q[6] = { k, (u32)name, 0, (u32)type, (u32)out, (u32)cb };
    u32 r = k32_kcall(VMM_REG_QUERY_VALUE_EX, q);
    u32 c[1] = { k };
    k32_kcall(VMM_REG_CLOSE_KEY, c);
    return !r;
}

int k32_reg_str(HKEY root, const char *key, const char *name, char *out, u32 n)
{
    u32 type = 0, cb = n - 1;
    if (!reg_value(root, key, name, out, &cb, &type) || type != REG_SZ)
        return 0;
    out[cb < n ? cb : n - 1] = 0;
    return 1;
}

int k32_setting(const char *name, char *out, u32 n)
{
    u32 type = 0, cb = n - 1;
    if (n < 12 || !reg_value(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Settings", name, out, &cb, &type))
        return 0;
    if (type == REG_DWORD && cb == 4) {
        u32 x;
        memcpy(&x, out, 4);
        dec_text(out, x);
        return 1;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ)
        return 0;
    out[cb < n ? cb : n - 1] = 0;
    return 1;
}

static u32 parse(const char *s, int base)
{
    u32 v = 0;
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : 99;
        if (d >= base)
            break;
        v = v * (u32)base + (u32)d;
    }
    return v;
}

static const struct cp *cp_find(u32 id)
{
    for (u32 i = 0; i < NCP; i++)
        if (cps[i].id == id)
            return &cps[i];
    return NULL;
}

LOCALCALL const u16 *cp_high(u32 id) { return cp_find(id)->hi; }

/* ------------------------------------------------------ Unicode case */

/* case and character type (tools/mkcp.py) */
static ALWAYS_INLINE const struct cp_class *w_class(WCHAR c)
{
    return &cp_classes[c < CP_CLASS_END ? cp_class[c] :
                       c == 0x2002 || c == 0x2003 || c == 0x2009 ? CP_CLASS_SPACE : CP_CLASS_OTHER];
}
static ALWAYS_INLINE WCHAR w_upper(WCHAR c) { return (WCHAR)(c + w_class(c)->upper); }
static ALWAYS_INLINE WCHAR w_lower(WCHAR c) { return (WCHAR)(c + w_class(c)->lower); }
static ALWAYS_INLINE WORD w_ctype(WCHAR c) { return w_class(c)->type; }

/* ------------------------------------------------------ conversions */

/* Code the kernel's timer may interrupt for another thread, though it is
 * in the shared arena (vendor API 325h, ct_open in kernel/dpmi/threads.inc):
 * a long conversion does not stop the other programs. Only for functions
 * that read constant tables (or ones that no longer change: nls_load and
 * weights fill theirs before) and touch nothing but the caller's memory, and
 * only called for the program's own code (K32_WAITS): system DLLs that
 * call the same API hold objects of theirs half changed. So such a loop is
 * there twice, made from one ALWAYS_INLINE body. A function called from
 * OPEN_CODE is part of it or is not interrupted. */
extern const u8 nls_open_start[], nls_open_end[];
__asm__(".section .text$open_a,\"x\"\n_nls_open_start:\n"
        ".section .text$open_z,\"x\"\n_nls_open_end:\n.text\n");

static ALWAYS_INLINE WCHAR sb_to_w(const struct cp *t, u8 b, int glyphs)
{
    if (b >= 0x80)
        return t->hi[b - 0x80];
    if (glyphs && t->oem) {
        if (b && b < 0x20) return cp_glyphs[b];
        if (b == 0x7F) return CP_GLYPH_7F;
    }
    return b;
}

/* the byte for a character from 80h up, 0: none (tools/mkcp.py). A best fit
 * is a byte 20h-7Eh, and those are nothing else */
static ALWAYS_INLINE u8 high_to_sb(const u8 *to, WCHAR c, int best)
{
    if (c >= CP_TO_END)
        return 0;
    u8 b = cp_to[to[c >> 5]][c & 31];
    return !best && b >= 0x20 && b < 0x7F ? 0 : b;
}

/* -1: the code page lacks it */
static int w_to_sb(const struct cp *t, WCHAR c, int best)
{
    if (c < 0x80)
        return c;
    u8 b = high_to_sb(t->to, c, best);
    return b ? b : -1;
}

static void tables_build(void)
{
    for (int b = 0; b < 256; b++) {
        WCHAR w = sb_to_w(acp_t, (u8)b, 0);
        int u = w_to_sb(acp_t, w_upper(w), 0), l = w_to_sb(acp_t, w_lower(w), 0);
        ansi.upper[b] = (u8)(u >= 0 ? u : b);
        ansi.lower[b] = (u8)(l >= 0 ? l : b);
        ansi.ctype[b] = w_ctype(w);
    }
}

static void nls_load(void)
{
    if (loaded)
        return;
    loaded = 1;
    char v[32];
    const struct cp *t;
    const char *nls = "System\\CurrentControlSet\\Control\\Nls\\CodePage";
    if (k32_reg_str(HKEY_LOCAL_MACHINE, nls, "ACP", v, sizeof v) && (t = cp_find(parse(v, 10))) && !t->oem)
        acp = t->id;
    if (k32_reg_str(HKEY_LOCAL_MACHINE, nls, "OEMCP", v, sizeof v) && (t = cp_find(parse(v, 10))) && t->oem)
        oemcp = t->id;
    if (k32_reg_str(HKEY_CURRENT_USER, "Control Panel\\International", "Locale", v, sizeof v) && parse(v, 16))
        user_lcid = parse(v, 16);
    acp_t = cp_find(acp);
    oem_t = cp_find(oemcp);
    tables_build();
    dbg("k32: code pages %u/%u, locale %x\n", acp, oemcp, user_lcid);
}

/* CP_ACP and the like -> the code page; 0 if we do not have it */
static u32 cp_resolve(u32 cp)
{
    nls_load();
    switch (cp) {
    case CP_ACP: case CP_THREAD_ACP: case CP_MACCP: return acp;
    case CP_OEMCP: return oemcp;
    case CP_UTF8: return CP_UTF8;
    case CP_UTF7: return CP_UTF7;
    }
    return cp_find(cp) ? cp : 0;
}

EXPORT UINT WINAPI GetACP(void) { nls_load(); return acp; }
EXPORT UINT WINAPI GetOEMCP(void) { nls_load(); return oemcp; }
EXPORT BOOL WINAPI IsValidCodePage(UINT cp) { return cp != CP_ACP && cp != CP_OEMCP && cp_resolve(cp); }

EXPORT BOOL WINAPI GetCPInfo(UINT cp, LPCPINFO ci)
{
    u32 c = cp_resolve(cp);
    if (!c || !ci)
        return fail(ERROR_INVALID_PARAMETER);
    memset(ci, 0, sizeof *ci);
    ci->MaxCharSize = c == CP_UTF8 ? 4 : c == CP_UTF7 ? 5 : 1;
    ci->DefaultChar[0] = '?';
    return TRUE;
}

EXPORT BOOL WINAPI IsDBCSLeadByte(BYTE c) { (void)c; return FALSE; }
EXPORT BOOL WINAPI IsDBCSLeadByteEx(UINT cp, BYTE c) { (void)cp; (void)c; return FALSE; }

static ALWAYS_INLINE int utf8_decode(const u8 *s, int n, int *i)
{
    u8 c = s[(*i)++];
    if (c < 0x80)
        return c;
    int len = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
    if (len < 0 || *i + len > n)
        return 0xFFFD;
    u32 v = c & (0x3F >> len);
    for (int k = 0; k < len; k++) {
        u8 d = s[*i];
        if ((d & 0xC0) != 0x80)
            return 0xFFFD;
        v = v << 6 | (d & 0x3F);
        (*i)++;
    }
    return (int)v;
}

/* UTF-7 (RFC 2152) as Windows writes and reads it. Written directly: the
 * characters below with a 1, "+-" for '+'; a run of others is base64 after
 * '+', ended by '-' (with the bits left over, zero filled) before the next
 * direct character and at the end. */
static const u8 utf7_direct[128] = {
    1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1,
    0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
};
static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* the value of each, + 1 */
static const u8 b64_value[128] = {
    ['+'] = 63, ['/'] = 64,
    ['0'] = 53, 54, 55, 56, 57, 58, 59, 60, 61, 62,
    ['A'] = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26,
    ['a'] = 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52,
};

/* The loops of the conversions. n < 0: up to the 0 and with it. The units
 * written or, without room given (dn 0), needed; CONV_FULL: d is too small. */
#define CONV_FULL (-1)

static ALWAYS_INLINE int utf7_encode(LPCWCH s, int n, char *d, int dn)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    int out = 0, nb = 0, in64 = 0;
    u32 bits = 0;
#define ROOM(k) do { if (dn && out + (k) > dn) return CONV_FULL; } while (0)
#define PUT(c) do { if (dn) d[out] = (char)(c); out++; } while (0)
    for (int i = 0; i <= n; i++) {
        u32 c = i < n ? s[i] : 0;
        int direct = i == n || (c < 0x80 && (utf7_direct[c] || c == '+'));
        if (in64 && direct) {           /* the last bits and '-' go together */
            ROOM(nb ? 2 : 1);
            if (nb)
                PUT(b64[(bits << (6 - nb)) & 0x3F]);
            PUT('-');
            in64 = 0;
            nb = 0;
        }
        if (i == n)
            break;
        if (direct) {
            ROOM(1);
            PUT(c);
            if (c == '+') {
                ROOM(1);
                PUT('-');
            }
            continue;
        }
        if (!in64) {
            ROOM(1);
            PUT('+');
            in64 = 1;
            bits = 0;
        }
        bits = bits << 16 | c;
        nb += 16;
        while (nb >= 6) {
            nb -= 6;
            ROOM(1);
            PUT(b64[(bits >> nb) & 0x3F]);
        }
    }
#undef PUT
#undef ROOM
    return out;
}

/* Reading: a character that is not base64 ends a run ('-' is taken with
 * it); an ASCII one drops the bits left over, a byte from 80h up keeps
 * them for the next run. Bytes outside runs are their own values. */
static ALWAYS_INLINE int utf7_decode(const u8 *s, int n, LPWSTR d, int dn)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    int out = 0, nb = 0;
    u32 bits = 0;
#define PUT(c) do { if (dn) { if (out >= dn) return CONV_FULL; d[out] = (WCHAR)(c); } out++; } while (0)
    for (int i = 0; i < n;) {
        u8 c = s[i++];
        if (c == '+') {
            if (i < n && s[i] == '-') {
                i++;
            } else {
                for (; i < n; i++) {
                    u32 v = s[i] < 0x80 ? b64_value[s[i]] : 0;
                    if (!v) {
                        if (s[i] == '-') {
                            i++;
                            nb = 0;
                        } else if (s[i] < 0x80)
                            nb = 0;
                        break;
                    }
                    bits = bits << 6 | (v - 1);
                    nb += 6;
                    if (nb >= 16) {
                        nb -= 16;
                        PUT(bits >> nb);
                    }
                }
                continue;
            }
        }
        PUT(c);
    }
#undef PUT
    return out;
}

/* for UTF-8 (t NULL) or a single-byte code page */
static ALWAYS_INLINE int from_bytes(const struct cp *t, int glyphs, const u8 *p, int n, LPWSTR d, int dn)
{
    if (n < 0) {
        n = 0;
        while (p[n++])
            ;
    }
    if (!t) {
        int out = 0;
        for (int i = 0; i < n;) {
            int v = utf8_decode(p, n, &i);
            int need = v > 0xFFFF ? 2 : 1;
            if (dn) {
                if (out + need > dn)
                    return CONV_FULL;
                if (need == 2) {
                    d[out] = (WCHAR)(0xD800 + ((v - 0x10000) >> 10));
                    d[out + 1] = (WCHAR)(0xDC00 + ((v - 0x10000) & 0x3FF));
                } else
                    d[out] = (WCHAR)v;
            }
            out += need;
        }
        return out;
    }
    if (!dn)
        return n;
    if (dn < n)
        return CONV_FULL;
    if (glyphs && t->oem) {
        for (int i = 0; i < n; i++)
            d[i] = sb_to_w(t, p[i], 1);
        return n;
    }
    const u16 *hi = t->hi;
    int left = n;                       /* not 0 */
    do {
        u32 c = *p++;
        if (c >= 0x80)
            c = hi[c - 0x80];
        *d++ = (WCHAR)c;
    } while (--left);
    return n;
}

/* dc: what a character the code page lacks becomes; used (or NULL) is set
 * to TRUE when there was one */
static ALWAYS_INLINE int to_bytes(const struct cp *t, int best, LPCWCH s, int n, LPSTR d, int dn, char dc, LPBOOL used)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    if (!t) {
        int out = 0;
        for (int i = 0; i < n; i++) {
            u32 v = s[i];
            if (v < 0x80) {             /* most of most texts */
                if (dn) {
                    if (out >= dn)
                        return CONV_FULL;
                    d[out] = (char)v;
                }
                out++;
                continue;
            }
            if (v < 0x800) {
                if (dn) {
                    if (out + 2 > dn)
                        return CONV_FULL;
                    d[out] = (char)(0xC0 | v >> 6);
                    d[out + 1] = (char)(0x80 | (v & 0x3F));
                }
                out += 2;
                continue;
            }
            if (v >= 0xD800 && v < 0xDC00 && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) {
                v = 0x10000 + ((v - 0xD800) << 10) + (s[i + 1] - 0xDC00u);
                i++;
            }
            u8 b[4];
            int k = 0;
            if (v < 0x10000) { b[k++] = (u8)(0xE0 | v >> 12); b[k++] = (u8)(0x80 | ((v >> 6) & 0x3F)); b[k++] = (u8)(0x80 | (v & 0x3F)); }
            else { b[k++] = (u8)(0xF0 | v >> 18); b[k++] = (u8)(0x80 | ((v >> 12) & 0x3F)); b[k++] = (u8)(0x80 | ((v >> 6) & 0x3F)); b[k++] = (u8)(0x80 | (v & 0x3F)); }
            if (dn) {
                if (out + k > dn)
                    return CONV_FULL;
                for (int j = 0; j < k; j++)
                    d[out + j] = (char)b[j];
            }
            out += k;
        }
        return out;
    }
    if (dn && dn < n)
        return CONV_FULL;
    const u8 *to = t->to;
    for (int i = 0; i < n; i++) {
        WCHAR c = s[i];
        u8 b = (u8)c;
        if (c >= 0x80 && !(b = high_to_sb(to, c, best))) {
            b = (u8)dc;
            if (used)
                *used = TRUE;
        }
        if (dn)
            d[i] = (char)b;
    }
    return n;
}

#define FROM_ARGS const struct cp *t, int glyphs, const u8 *p, int n, LPWSTR d, int dn
#define TO_ARGS const struct cp *t, int best, LPCWCH s, int n, LPSTR d, int dn, char dc, LPBOOL used
static int from_bytes_shut(FROM_ARGS) { return from_bytes(t, glyphs, p, n, d, dn); }
static int to_bytes_shut(TO_ARGS) { return to_bytes(t, best, s, n, d, dn, dc, used); }
static int utf7_encode_shut(LPCWCH s, int n, char *d, int dn) { return utf7_encode(s, n, d, dn); }
static int utf7_decode_shut(const u8 *s, int n, LPWSTR d, int dn) { return utf7_decode(s, n, d, dn); }
OPEN_CODE static int utf7_encode_open(LPCWCH s, int n, char *d, int dn) { return utf7_encode(s, n, d, dn); }
OPEN_CODE static int utf7_decode_open(const u8 *s, int n, LPWSTR d, int dn) { return utf7_decode(s, n, d, dn); }
OPEN_CODE static int from_bytes_open(FROM_ARGS) { return from_bytes(t, glyphs, p, n, d, dn); }
OPEN_CODE static int to_bytes_open(TO_ARGS) { return to_bytes(t, best, s, n, d, dn, dc, used); }

static int conv_result(int n)
{
    return n != CONV_FULL ? n : fail(ERROR_INSUFFICIENT_BUFFER);
}

EXPORT int WINAPI MultiByteToWideChar(UINT cp, DWORD f, LPCCH s, int n, LPWSTR d, int dn)
{
    int open = K32_WAITS() != 0;
    u32 c = cp_resolve(cp);
    if (!c || !s || n == 0 || dn < 0 || (dn && !d))
        return fail(ERROR_INVALID_PARAMETER);
    if (c == CP_UTF7)
        return conv_result((open ? utf7_decode_open : utf7_decode_shut)((const u8 *)s, n, d, dn));
    return conv_result((open ? from_bytes_open : from_bytes_shut)(
        cp_find(c), (f & MB_USEGLYPHCHARS) != 0, (const u8 *)s, n, d, dn));
}

EXPORT int WINAPI WideCharToMultiByte(UINT cp, DWORD f, LPCWCH s, int n, LPSTR d, int dn, LPCCH def, LPBOOL used)
{
    int open = K32_WAITS() != 0;
    u32 c = cp_resolve(cp);
    if (!c || !s || n == 0 || dn < 0 || (dn && !d))
        return fail(ERROR_INVALID_PARAMETER);
    if (used)
        *used = FALSE;
    if (c == CP_UTF7)
        return conv_result((open ? utf7_encode_open : utf7_encode_shut)(s, n, d, dn));
    return conv_result((open ? to_bytes_open : to_bytes_shut)(
        cp_find(c), !(f & WC_NO_BEST_FIT_CHARS), s, n, d, dn, def ? *def : '?', used));
}

/* File names: DOS keeps them in the OEM code page, Win32 programs see
 * them in the ANSI one unless they call SetFileApisToOEM, as in Windows 9x.
 * A character the other code page lacks becomes '_'. */
static int file_apis_oem;

static void name_convert(char *s, const struct cp *from, const struct cp *to)
{
    for (; *s; s++) {
        u8 b = (u8)*s;
        if (b < 0x80)
            continue;
        int c = w_to_sb(to, sb_to_w(from, b, 0), 1);
        *s = (char)(c > 0 ? c : '_');
    }
}
void nls_name_to_dos(char *s) { nls_load(); if (!file_apis_oem && acp_t != oem_t) name_convert(s, acp_t, oem_t); }
void nls_name_from_dos(char *s) { nls_load(); if (!file_apis_oem && acp_t != oem_t) name_convert(s, oem_t, acp_t); }
EXPORT VOID WINAPI SetFileApisToOEM(void) { file_apis_oem = 1; }
EXPORT VOID WINAPI SetFileApisToANSI(void) { file_apis_oem = 0; }
EXPORT BOOL WINAPI AreFileApisANSI(void) { return !file_apis_oem; }

/* the ANSI code page's tables, for USER32 */
EXPORT const struct nls_tables *WINAPI W98RW_NlsTables(void) { nls_load(); return &ansi; }

/* ---------------------------------------------------------- locales */

/* the strings are UTF-8 here, in the ANSI code page for the program */
enum { L_LANG, L_ENGLANG, L_ABBRLANG, L_NATLANG, L_COUNTRY, L_ENGCOUNTRY, L_ABBRCTRY, L_NATCTRY,
       L_ICOUNTRY, L_LIST, L_IMEASURE, L_DECIMAL, L_THOUSAND, L_GROUPING, L_CURRENCY, L_INTLSYM,
       L_ICURRENCY, L_INEGCURR, L_DATE, L_TIME, L_SHORTDATE, L_LONGDATE, L_TIMEFMT, L_IDATE,
       L_ITIME, L_S1159, L_S2359, L_FIRSTDAY, L_YEARMONTH, L_ENGCURR, L_NATCURR, L_N };
struct locale {
    LCID id;
    u16 oemcp, acp;
    const char *s[L_N];
    const char *day[7], *sday[7];        /* Monday first, as LOCALE_SDAYNAME1 */
    const char *mon[12], *smon[12], *gmon[12];  /* gmon: after a day number ("30 ноября") */
};
static const struct locale locales[] = {
    { 0x0409, 437, 1252,
      { "English (United States)", "English", "ENU", "English", "United States", "United States", "USA",
        "United States", "1", ",", "1", ".", ",", "3;0", "$", "USD", "0", "0", "/", ":", "M/d/yyyy",
        "dddd, MMMM dd, yyyy", "h:mm:ss tt", "0", "0", "AM", "PM", "6", "MMMM, yyyy", "US Dollar",
        "US Dollar" },
      { "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" },
      { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" },
      { "January", "February", "March", "April", "May", "June", "July", "August", "September",
        "October", "November", "December" },
      { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" },
      { 0 } },
    { 0x0419, 866, 1251,
      { "Русский", "Russian", "RUS", "русский", "Россия", "Russia", "RUS", "Россия", "7", ";", "0",
        ",", "\xC2\xA0", "3;0", "р.", "RUR", "1", "5", ".", ":", "dd.MM.yyyy", "d MMMM yyyy 'г.'",
        "H:mm:ss", "1", "1", "", "", "0", "MMMM yyyy", "Russian Ruble", "рубль" },
      { "понедельник", "вторник", "среда", "четверг", "пятница", "суббота", "воскресенье" },
      { "Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс" },
      { "Январь", "Февраль", "Март", "Апрель", "Май", "Июнь", "Июль", "Август", "Сентябрь",
        "Октябрь", "Ноябрь", "Декабрь" },
      { "янв", "фев", "мар", "апр", "май", "июн", "июл", "авг", "сен", "окт", "ноя", "дек" },
      { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября",
        "октября", "ноября", "декабря" } },
};

static LCID lcid_resolve(LCID l)
{
    nls_load();
    if (l == LOCALE_USER_DEFAULT || l == 0 || l == LANG_USER_DEFAULT)
        return user_lcid;
    if (l == LOCALE_SYSTEM_DEFAULT || l == LANG_SYSTEM_DEFAULT)
        return user_lcid;
    if (SUBLANGID(LANGIDFROMLCID(l)) == SUBLANG_NEUTRAL)
        l = MAKELCID(MAKELANGID(PRIMARYLANGID(LANGIDFROMLCID(l)), SUBLANG_DEFAULT), SORT_DEFAULT);
    return l;
}

static const struct locale *loc_find(LCID l)
{
    l = lcid_resolve(l);
    for (u32 i = 0; i < sizeof locales / sizeof locales[0]; i++)
        if (locales[i].id == LANGIDFROMLCID(l))
            return &locales[i];
    return NULL;
}

/* UTF-8 -> the ANSI code page; returns the length with the 0, like the API */
static int put_str(const char *u8, LPSTR out, int n)
{
    WCHAR w[128];
    int k = MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, 128);
    if (k <= 0)
        return 0;
    return WideCharToMultiByte(CP_ACP, 0, w, k, out, n, NULL, NULL);
}

static int put_num(u32 v, LPSTR out, int n)
{
    char b[12];
    dec_text(b, v);
    return put_str(b, out, n);
}

static const char *loc_string(const struct locale *L, LCTYPE t)
{
    static const u16 map[][2] = {
        { LOCALE_SLANGUAGE, L_LANG }, { LOCALE_SENGLANGUAGE, L_ENGLANG }, { LOCALE_SABBREVLANGNAME, L_ABBRLANG },
        { LOCALE_SNATIVELANGNAME, L_NATLANG }, { LOCALE_SCOUNTRY, L_COUNTRY }, { LOCALE_SENGCOUNTRY, L_ENGCOUNTRY },
        { LOCALE_SABBREVCTRYNAME, L_ABBRCTRY }, { LOCALE_SNATIVECTRYNAME, L_NATCTRY }, { LOCALE_ICOUNTRY, L_ICOUNTRY },
        { LOCALE_IDEFAULTCOUNTRY, L_ICOUNTRY }, { LOCALE_SLIST, L_LIST }, { LOCALE_IMEASURE, L_IMEASURE },
        { LOCALE_SDECIMAL, L_DECIMAL }, { LOCALE_STHOUSAND, L_THOUSAND }, { LOCALE_SGROUPING, L_GROUPING },
        { LOCALE_SMONDECIMALSEP, L_DECIMAL }, { LOCALE_SMONTHOUSANDSEP, L_THOUSAND },
        { LOCALE_SMONGROUPING, L_GROUPING }, { LOCALE_SCURRENCY, L_CURRENCY }, { LOCALE_SINTLSYMBOL, L_INTLSYM },
        { LOCALE_ICURRENCY, L_ICURRENCY }, { LOCALE_INEGCURR, L_INEGCURR }, { LOCALE_SDATE, L_DATE },
        { LOCALE_STIME, L_TIME }, { LOCALE_SSHORTDATE, L_SHORTDATE }, { LOCALE_SLONGDATE, L_LONGDATE },
        { LOCALE_STIMEFORMAT, L_TIMEFMT }, { LOCALE_IDATE, L_IDATE }, { LOCALE_ILDATE, L_IDATE },
        { LOCALE_ITIME, L_ITIME }, { LOCALE_S1159, L_S1159 }, { LOCALE_S2359, L_S2359 },
        { LOCALE_IFIRSTDAYOFWEEK, L_FIRSTDAY }, { LOCALE_SYEARMONTH, L_YEARMONTH },
        { LOCALE_SENGCURRNAME, L_ENGCURR }, { LOCALE_SNATIVECURRNAME, L_NATCURR },
    };
    for (u32 i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i][0] == t)
            return L->s[map[i][1]];
    if (t >= LOCALE_SDAYNAME1 && t <= LOCALE_SDAYNAME7) return L->day[t - LOCALE_SDAYNAME1];
    if (t >= LOCALE_SABBREVDAYNAME1 && t <= LOCALE_SABBREVDAYNAME7) return L->sday[t - LOCALE_SABBREVDAYNAME1];
    if (t >= LOCALE_SMONTHNAME1 && t <= LOCALE_SMONTHNAME12) return L->mon[t - LOCALE_SMONTHNAME1];
    if (t >= LOCALE_SABBREVMONTHNAME1 && t <= LOCALE_SABBREVMONTHNAME12) return L->smon[t - LOCALE_SABBREVMONTHNAME1];
    switch (t) {
    case LOCALE_SPOSITIVESIGN: return "";
    case LOCALE_SNEGATIVESIGN: return "-";
    case LOCALE_IDIGITS: case LOCALE_ICURRDIGITS: case LOCALE_IINTLCURRDIGITS: return "2";
    case LOCALE_ILZERO: return "1";
    case LOCALE_SNATIVEDIGITS: return "0123456789";
    case LOCALE_ICENTURY: return "1";
    case LOCALE_ITLZERO: return "0";
    case LOCALE_IDAYLZERO: case LOCALE_IMONLZERO: return L->id == 0x0419 ? "1" : "0";
    case LOCALE_ICALENDARTYPE: return "1";
    case LOCALE_IOPTIONALCALENDAR: return "0";
    case LOCALE_IFIRSTWEEKOFYEAR: return "0";
    case LOCALE_INEGNUMBER: return "1";
    case LOCALE_ITIMEMARKPOSN: return "0";
    case LOCALE_IPOSSIGNPOSN: case LOCALE_INEGSIGNPOSN: return "1";
    case LOCALE_IPOSSYMPRECEDES: case LOCALE_INEGSYMPRECEDES: return L->id == 0x0419 ? "0" : "1";
    case LOCALE_IPOSSEPBYSPACE: case LOCALE_INEGSEPBYSPACE: return "0";
    }
    return NULL;
}

EXPORT int WINAPI GetLocaleInfoA(LCID lcid, LCTYPE t, LPSTR out, int n)
{
    const struct locale *L = loc_find(lcid);
    if (!L || n < 0 || (n && !out))
        return fail(ERROR_INVALID_PARAMETER);
    t &= ~(LOCALE_NOUSEROVERRIDE | LOCALE_USE_CP_ACP);
    int r;
    switch (t) {
    case LOCALE_ILANGUAGE: case LOCALE_IDEFAULTLANGUAGE: {
        char b[5];
        for (int i = 0; i < 4; i++)
            b[i] = "0123456789abcdef"[(L->id >> (12 - 4 * i)) & 15];
        b[4] = 0;
        r = put_str(b, out, n);
        break;
    }
    case LOCALE_IDEFAULTCODEPAGE: r = put_num(L->oemcp, out, n); break;
    case LOCALE_IDEFAULTANSICODEPAGE: r = put_num(L->acp, out, n); break;
    case LOCALE_IDEFAULTMACCODEPAGE: r = put_num(L->id == 0x0419 ? 10007 : 10000, out, n); break;
    default: {
        const char *s = loc_string(L, t);
        if (!s)
            return fail(ERROR_INVALID_FLAGS);
        r = put_str(s, out, n);
    }
    }
    if (!r)
        SETERR(ERROR_INSUFFICIENT_BUFFER);
    return r;
}

EXPORT BOOL WINAPI SetLocaleInfoA(LCID l, LCTYPE t, LPCSTR s) { return fail(ERROR_CALL_NOT_IMPLEMENTED); }
EXPORT LCID WINAPI GetUserDefaultLCID(void) { nls_load(); return user_lcid; }
EXPORT LCID WINAPI GetSystemDefaultLCID(void) { nls_load(); return user_lcid; }
EXPORT LANGID WINAPI GetUserDefaultLangID(void) { nls_load(); return LANGIDFROMLCID(user_lcid); }
EXPORT LANGID WINAPI GetSystemDefaultLangID(void) { nls_load(); return LANGIDFROMLCID(user_lcid); }
EXPORT LCID WINAPI GetThreadLocale(void) { nls_load(); return thread_lcid ? thread_lcid : user_lcid; }
EXPORT BOOL WINAPI SetThreadLocale(LCID l)
{
    if (!loc_find(l))
        return fail(ERROR_INVALID_PARAMETER);
    thread_lcid = lcid_resolve(l);
    return TRUE;
}
EXPORT LCID WINAPI ConvertDefaultLocale(LCID l) { return lcid_resolve(l); }
EXPORT BOOL WINAPI IsValidLocale(LCID l, DWORD f) { (void)f; return loc_find(l) != NULL; }

EXPORT BOOL WINAPI EnumSystemLocalesA(LOCALE_ENUMPROCA fn, DWORD f)
{
    for (u32 i = 0; i < sizeof locales / sizeof locales[0]; i++) {
        char b[9];
        for (int k = 0; k < 8; k++)
            b[k] = "0123456789ABCDEF"[(locales[i].id >> (28 - 4 * k)) & 15];
        b[8] = 0;
        if (!fn(b))
            break;
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnumSystemCodePagesA(CODEPAGE_ENUMPROCA fn, DWORD f)
{
    for (u32 i = 0; i <= NCP; i++) {
        char b[8];
        put_num(i < NCP ? cps[i].id : CP_UTF8, b, sizeof b);
        if (!fn(b))
            break;
    }
    return TRUE;
}

/* ------------------------------------------------ dates and times */

static int fmt_put(char *out, int n, int *k, const char *s)
{
    char b[64];
    int len = 0;
    while (s[len] && (u8)s[len] < 0x80)     /* ASCII is the same in every code page */
        len++;
    if (s[len]) {
        len = put_str(s, b, sizeof b) - 1;
        s = b;
    }
    for (int i = 0; i < len; i++, ++*k) {
        if (n && *k >= n - 1)
            return 0;
        if (n)
            out[*k] = s[i];
    }
    return 1;
}

/* v with at least that many digits (4 at most) */
static int fmt_num(char *out, int n, int *k, u32 v, int digits)
{
    char b[16] = "000";
    int l = (int)dec_text(b + 3, v);
    return fmt_put(out, n, k, b + 3 - (l < digits ? digits - l : 0));
}

/* a date or time picture: d dd ddd dddd M MM MMM MMMM y yy yyyy gg,
 * h hh H HH m mm s ss t tt, 'text' */
static int fmt_picture(const struct locale *L, const SYSTEMTIME *st, const char *pic, char *out, int n, int date)
{
    int k = 0, ok = 1;
    SYSTEMTIME now;
    if (!st) {
        GetLocalTime(&now);
        st = &now;
    }
    for (const char *p = pic; *p && ok;) {
        char c = *p;
        int run = 1;
        if (c == '\'' && p[1] == '\'') {
            p += 2;
            ok = fmt_put(out, n, &k, "'");
            continue;
        }
        if (c == '\'') {
            p++;
            char lit[64];
            int m = 0;
            while (*p) {
                if (*p == '\'') {
                    if (p[1] != '\'') { p++; break; }
                    p++;
                }
                if (m < (int)sizeof lit - 1)
                    lit[m++] = *p;
                p++;
            }
            lit[m] = 0;
            ok = fmt_put(out, n, &k, lit);
            continue;
        }
        if ((u8)c >= 0x80) {                   /* a UTF-8 character as it is */
            char lit[5];
            int m = 0;
            do lit[m++] = *p++; while (m < 4 && ((u8)*p & 0xC0) == 0x80);
            lit[m] = 0;
            ok = fmt_put(out, n, &k, lit);
            continue;
        }
        while (p[run] == c) run++;
        p += run;
        int dow = (st->wDayOfWeek + 6) % 7;       /* Monday = 0 */
        if (date && c == 'd') {
            if (run <= 2) ok = fmt_num(out, n, &k, st->wDay, run);
            else if (run == 3) ok = fmt_put(out, n, &k, L->sday[dow]);
            else ok = fmt_put(out, n, &k, L->day[dow]);
        } else if (date && c == 'M' && st->wMonth >= 1 && st->wMonth <= 12) {
            if (run <= 2) ok = fmt_num(out, n, &k, st->wMonth, run);
            else if (run == 3) ok = fmt_put(out, n, &k, L->smon[st->wMonth - 1]);
            else {
                /* "d MMMM": the genitive, where the language has one */
                int after_day = 0;
                for (const char *q = p - run - 1; q >= pic && (*q == ' ' || *q == 'd'); q--)
                    if (*q == 'd') { after_day = 1; break; }
                ok = fmt_put(out, n, &k, after_day && L->gmon[0] ? L->gmon[st->wMonth - 1] : L->mon[st->wMonth - 1]);
            }
        } else if (date && c == 'y') {
            if (run <= 2) ok = fmt_num(out, n, &k, st->wYear % 100, run);
            else ok = fmt_num(out, n, &k, st->wYear, 4);
        } else if (date && c == 'g') {
            ok = fmt_put(out, n, &k, L->id == 0x0419 ? "н.э." : "A.D.");
        } else if (!date && (c == 'h' || c == 'H')) {
            u32 h = st->wHour;
            if (c == 'h') { h %= 12; if (!h) h = 12; }
            ok = fmt_num(out, n, &k, h, run > 1 ? 2 : 1);
        } else if (!date && c == 'm') {
            ok = fmt_num(out, n, &k, st->wMinute, run > 1 ? 2 : 1);
        } else if (!date && c == 's') {
            ok = fmt_num(out, n, &k, st->wSecond, run > 1 ? 2 : 1);
        } else if (!date && c == 't') {
            const char *m = L->s[st->wHour < 12 ? L_S1159 : L_S2359];
            char one[2] = { m[0], 0 };
            ok = fmt_put(out, n, &k, run == 1 ? one : m);
        } else {
            for (int i = 0; i < run && ok; i++) {
                char one[2] = { c, 0 };
                ok = fmt_put(out, n, &k, one);
            }
        }
    }
    if (!ok || (n && k >= n))
        return fail(ERROR_INSUFFICIENT_BUFFER);
    if (n)
        out[k] = 0;
    return k + 1;
}

/* the picture as UTF-8: the program's is in the ANSI code page */
static const char *pic_utf8(LPCSTR fmt, char *buf, int n)
{
    WCHAR w[128];
    int k = MultiByteToWideChar(CP_ACP, 0, fmt, -1, w, 128);
    if (k <= 0 || !WideCharToMultiByte(CP_UTF8, 0, w, k, buf, n, NULL, NULL))
        return "";
    return buf;
}

EXPORT int WINAPI GetDateFormatA(LCID lcid, DWORD f, const SYSTEMTIME *st, LPCSTR fmt, LPSTR out, int n)
{
    const struct locale *L = loc_find(lcid);
    if (!L)
        return fail(ERROR_INVALID_PARAMETER);
    char pb[256];
    const char *pic = fmt ? pic_utf8(fmt, pb, sizeof pb) :
                      (f & DATE_LONGDATE) ? L->s[L_LONGDATE] : (f & DATE_YEARMONTH) ? L->s[L_YEARMONTH] : L->s[L_SHORTDATE];
    return fmt_picture(L, st, pic, out, n, 1);
}

EXPORT int WINAPI GetTimeFormatA(LCID lcid, DWORD f, const SYSTEMTIME *st, LPCSTR fmt, LPSTR out, int n)
{
    const struct locale *L = loc_find(lcid);
    if (!L)
        return fail(ERROR_INVALID_PARAMETER);
    char pb[256], cut[64];
    const char *pic = fmt ? pic_utf8(fmt, pb, sizeof pb) : L->s[L_TIMEFMT];
    if (f & (TIME_NOSECONDS | TIME_NOMINUTESORSECONDS | TIME_NOTIMEMARKER | TIME_FORCE24HOURFORMAT)) {
        /* drop the parts not wanted, with the separator before them */
        int k = 0;
        for (const char *p = pic; *p && k < (int)sizeof cut - 2; p++) {
            char c = *p;
            int drop = (c == 's' && (f & (TIME_NOSECONDS | TIME_NOMINUTESORSECONDS))) ||
                       (c == 'm' && (f & TIME_NOMINUTESORSECONDS)) || (c == 't' && (f & TIME_NOTIMEMARKER));
            if (drop) {
                while (k && cut[k - 1] != 'h' && cut[k - 1] != 'H' && cut[k - 1] != 'm' && cut[k - 1] != 's')
                    k--;
                continue;
            }
            cut[k++] = (c == 'h' && (f & TIME_FORCE24HOURFORMAT)) ? 'H' : c;
        }
        while (k && cut[k - 1] == ' ')
            k--;
        cut[k] = 0;
        pic = cut;
    }
    return fmt_picture(L, st, pic, out, n, 0);
}

/* ------------------------------------------ comparing and mapping */

/* sort key weight of a character: alphabetical for the Cyrillic and
 * Latin letters, a lower case letter before its upper case one, Ё after Е
 * and accented Latin letters after their base letter */
static ALWAYS_INLINE u32 weight(WCHAR c, int nocase)
{
    /* Latin-1 letters without their accents */
    static const char latin1_base[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    u32 accent = 0;
    if (c == 0x401 || c == 0x451) {
        c = c == 0x401 ? 0x415 : 0x435;
        accent = 2;
    } else if (c >= 0xC0 && c <= 0xFF && latin1_base[c - 0xC0] != 'x' && latin1_base[c - 0xC0] != '/') {
        c = (u8)latin1_base[c - 0xC0];
        accent = 2;
    }
    if (nocase || w_upper(c) != c)
        return (u32)w_upper(c) << 2 | accent;
    if (w_lower(c) != c)
        return (u32)c << 2 | 1 | accent;
    return (u32)c << 2;
}

/* What a character counts for when strings are compared, as the sort keys
 * of Windows 98 SE show it (LCMapString, LCMAP_SORTKEY): its place among
 * all characters << 16 | its accent << 8 | its case. The whole strings are
 * compared by place first, then by accent, then by case. Below 10000h: a
 * hyphen, an apostrophe or a control character, which only counts when all
 * else is equal. FFFFh in the high word: two letters, in the low one. */
#define TWO_LETTERS 0xFFFF0000u
#define ACCENT_CASE 0xFFFFu
#define UPPER 0x10u                     /* of the case; 0Eh: raised, which is not one */
static const u32 latin1_key[256] = {
    0x1, 0x3, 0x4, 0x5, 0x6, 0x7, 0x8, 0x9,
    0xA, 0x7050000, 0x7060000, 0x7070000, 0x7080000, 0x7090000, 0xB, 0xC,
    0xD, 0xE, 0xF, 0x10, 0x11, 0x12, 0x13, 0x14,
    0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C,
    0x7020000, 0x71C0000, 0x71D0000, 0x71F0000, 0x7210000, 0x7230000, 0x7250000, 0x80,
    0x7270000, 0x72A0000, 0x72D0000, 0x8030000, 0x72F0000, 0x82, 0x7330000, 0x7350000,
    0xC030000, 0xC210000, 0xC330000, 0xC460000, 0xC580000, 0xC6A0000, 0xC7D0000, 0xC900000,
    0xCA20000, 0xCB40000, 0x7370000, 0x73A0000, 0x80E0000, 0x8120000, 0x8140000, 0x73C0000,
    0x73E0000, 0xE020010, 0xE090010, 0xE0A0010, 0xE1A0010, 0xE210010, 0xE230010, 0xE250010,
    0xE2C0010, 0xE320010, 0xE350010, 0xE360010, 0xE480010, 0xE510010, 0xE700010, 0xE7C0010,
    0xE7E0010, 0xE890010, 0xE8A0010, 0xE910010, 0xE990010, 0xE9F0010, 0xEA20010, 0xEA40010,
    0xEA60010, 0xEA70010, 0xEA90010, 0x73F0000, 0x7410000, 0x7420000, 0x7430000, 0x7440000,
    0x7480000, 0xE020000, 0xE090000, 0xE0A0000, 0xE1A0000, 0xE210000, 0xE230000, 0xE250000,
    0xE2C0000, 0xE320000, 0xE350000, 0xE360000, 0xE480000, 0xE510000, 0xE700000, 0xE7C0000,
    0xE7E0000, 0xE890000, 0xE8A0000, 0xE910000, 0xE990000, 0xE9F0000, 0xEA20000, 0xEA40000,
    0xEA60000, 0xEA70000, 0xEA90000, 0x74A0000, 0x74C0000, 0x74E0000, 0x7500000, 0x1D,
    0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25,
    0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D,
    0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35,
    0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D,
    0x7040000, 0x7510000, 0xA020000, 0xA030000, 0xA040000, 0xA050000, 0x7520000, 0xA060000,
    0x7530000, 0xA070000, 0xE02030E, 0x8180000, 0xA080000, 0x83, 0xA090000, 0x7540000,
    0xA0A0000, 0x8170000, 0xC33000E, 0xC46000E, 0x7550000, 0xA0B0000, 0xA0C0000, 0xA0D0000,
    0x7560000, 0xC21000E, 0xE7C030E, 0x81A0000, 0xC150000, 0xC190000, 0xC1D0000, 0x7570000,
    0xE020F10, 0xE020E10, 0xE021210, 0xE021910, 0xE021310, 0xE021A10, 0xFFFF4145, 0xE0A1C10,
    0xE210F10, 0xE210E10, 0xE211210, 0xE211310, 0xE320F10, 0xE320E10, 0xE321210, 0xE321310,
    0xE1A6810, 0xE701910, 0xE7C0F10, 0xE7C0E10, 0xE7C1210, 0xE7C1910, 0xE7C1310, 0x81C0000,
    0xE7C2110, 0xE9F0F10, 0xE9F0E10, 0xE9F1210, 0xE9F1310, 0xEA70E10, 0xFFFF5448, 0xFFFF7373,
    0xE020F00, 0xE020E00, 0xE021200, 0xE021900, 0xE021300, 0xE021A00, 0xFFFF6165, 0xE0A1C00,
    0xE210F00, 0xE210E00, 0xE211200, 0xE211300, 0xE320F00, 0xE320E00, 0xE321200, 0xE321300,
    0xE1A6800, 0xE701900, 0xE7C0F00, 0xE7C0E00, 0xE7C1200, 0xE7C1900, 0xE7C1300, 0x81D0000,
    0xE7C2100, 0xE9F0F00, 0xE9F0E00, 0xE9F1200, 0xE9F1300, 0xEA70E00, 0xFFFF7468, 0xEA71300,
};
static const struct { WCHAR c; u32 key; } more_keys[] = {
    { 0x152, 0xFFFF4F45 }, { 0x153, 0xFFFF6F65 }, { 0x160, 0xE911410 }, { 0x161, 0xE911400 }, { 0x178, 0xEA71310 },
    { 0x17D, 0xEA91410 }, { 0x17E, 0xEA91400 }, { 0x192, 0xE237B00 }, { 0x2C6, 0x7430300 }, { 0x2DC, 0x75D0000 },
    { 0x2013, 0x89 }, { 0x2014, 0x8B }, { 0x2018, 0x7790000 }, { 0x2019, 0x77A0000 }, { 0x201A, 0x77B0000 },
    { 0x201C, 0x77D0000 }, { 0x201D, 0x77E0000 }, { 0x201E, 0x77F0000 }, { 0x2020, 0xA0F0000 }, { 0x2021, 0xA100000 },
    { 0x2022, 0xA110000 }, { 0x2026, 0xA150000 }, { 0x2030, 0xA160000 }, { 0x2039, 0x7880000 }, { 0x203A, 0x7890000 },
    { 0x20AC, 0xAFB0000 }, { 0x2122, 0xE9C0010 },
};

static ALWAYS_INLINE u32 key_find(WCHAR c)
{
    if (c < 256)
        return latin1_key[c];
    if (c <= 0x2DC || (c >= 0x2013 && c <= 0x2122))     /* where more_keys has any */
        for (unsigned i = 0; i < sizeof more_keys / sizeof *more_keys; i++)
            if (more_keys[i].c == c)
                return more_keys[i].key;
    u32 accent = 0, cas = w_lower(c) != c ? UPPER : 0;
    c = w_upper(c);
    if (c == 0x401) {                   /* Yo is Ye with an accent */
        c = 0x415;
        accent = 0x13;
    }
    return (c < 0xF000 ? c + 0x1000u : c - 1u) << 16 | accent << 8 | cas;
}

static __attribute__((noinline)) u32 key_shut(WCHAR c) { return key_find(c); }
OPEN_CODE static u32 key_open(WCHAR c) { return key_find(c); }

/* the key without its case */
static ALWAYS_INLINE u32 key_no_case(u32 k)
{
    return k < 0x10000 ? k : k >= TWO_LETTERS ? k | 0x2020 : k & ~UPPER;
}

/* the keys of the ANSI code page's 256 bytes, worked out once; the second
 * half is without the case */
static const u32 *byte_keys(int nocase)
{
    static u32 k[2][256];
    static u8 ok;
    nls_load();
    if (!ok) {
        for (u32 c = 0; c < 256; c++) {
            u32 v = key_shut(sb_to_w(acp_t, (u8)c, 0));
            k[0][c] = v;
            k[1][c] = key_no_case(v);
        }
        ok = 1;
    }
    return k[nocase];
}

typedef u32 __attribute__((may_alias, aligned(1))) u32_any;

/* a string on its way through a comparison */
struct cmp {
    const void *s;
    const u32 *keys;                /* of the bytes, NULL: UTF-16 */
    int n, i, at;                   /* length, place, characters that counted so far */
    u32 second;                     /* of two letters, 0: none waits */
    int sp;                         /* where the walk over the hyphens and the like is */
};
static ALWAYS_INLINE u32 cmp_char(int open, const struct cmp *c, int i)
{
    if (c->keys)
        return c->keys[((const u8 *)c->s)[i]];
    WCHAR w = ((const WCHAR *)c->s)[i];
    return open ? key_open(w) : key_shut(w);
}
/* the next key that counts at once, 0 at the end */
static ALWAYS_INLINE u32 cmp_next(int open, struct cmp *c, DWORD f)
{
    u32 k = c->second;
    c->second = 0;
    while (!k) {
        if (c->i >= c->n)
            return 0;
        k = cmp_char(open, c, c->i++);
        if (k >= TWO_LETTERS) {
            c->second = latin1_key[k & 0xFF];
            k = latin1_key[k >> 8 & 0xFF];
        } else if (k < 0x10000)
            k = f & SORT_STRINGSORT && !(f & NORM_IGNORESYMBOLS) ? 0x6000000 | k << 16 : 0;
        else if (f & NORM_IGNORESYMBOLS && k < 0xC000000)
            k = 0;
    }
    if (f & NORM_IGNORENONSPACE) k &= ~0xFF00u;
    if (f & NORM_IGNORECASE) k &= ~UPPER;
    return k;
}
/* the next hyphen or the like, where it stands << 8, 0 at the end */
static ALWAYS_INLINE u32 cmp_special(int open, struct cmp *c)
{
    while (c->sp < c->n) {
        u32 k = cmp_char(open, c, c->sp++);
        if (k < 0x10000)
            return (u32)(c->at + 1) << 8 | k;
        c->at += k >= TWO_LETTERS ? 2 : 1;
    }
    return 0;
}

static ALWAYS_INLINE int length(const void *s, int wide)
{
    int n = 0;
    while (wide ? ((const WCHAR *)s)[n] : ((const u8 *)s)[n])
        n++;
    return n;
}

/* any strings, with any flags; keys: byte_keys(0), NULL for UTF-16 */
static ALWAYS_INLINE int compare_all(int open, const u32 *keys, DWORD f, const void *a, int na, const void *b, int nb)
{
    struct cmp c[2] = { { .s = a, .n = na }, { .s = b, .n = nb } };
    int accent = 0, cas = 0, unit = keys ? 1 : 2;
    u32 k[2];
    for (int i = 0; i < 2; i++) {       /* loops, so that the walk is here once */
        c[i].keys = keys;
        if (c[i].n < 0)
            c[i].n = length(c[i].s, !keys);
    }
    /* what is the same at the start decides nothing */
    int same = c[0].n < c[1].n ? c[0].n : c[1].n;
    for (same = same * unit / 4; same > 0 && *(const u32_any *)c[0].s == *(const u32_any *)c[1].s; same--)
        for (int i = 0; i < 2; i++) {
            c[i].s = (const u32_any *)c[i].s + 1;
            c[i].n -= 4 / unit;
        }
    do {
        for (int i = 0; i < 2; i++)
            k[i] = cmp_next(open, &c[i], f);
        if (k[0] >> 16 != k[1] >> 16)
            return k[0] < k[1] ? CSTR_LESS_THAN : CSTR_GREATER_THAN;
        if (!accent) accent = (int)(k[0] >> 8 & 0xFF) - (int)(k[1] >> 8 & 0xFF);
        if (!cas) cas = (int)(k[0] & 0xFF) - (int)(k[1] & 0xFF);
    } while (k[0]);
    if (!accent) accent = cas;
    if (!accent && !(f & (NORM_IGNORESYMBOLS | SORT_STRINGSORT)))
        do {
            for (int i = 0; i < 2; i++)
                k[i] = cmp_special(open, &c[i]);
            accent = k[0] < k[1] ? -1 : k[0] > k[1];
        } while (k[0] && !accent);
    return accent < 0 ? CSTR_LESS_THAN : accent ? CSTR_GREATER_THAN : CSTR_EQUAL;
}

/* the weights of the ANSI code page's 256 bytes, worked out once each way */
static const u32 *weights(int nocase)
{
    static u32 wt[2][256];
    static u8 wt_ok[2];
    nls_load();
    if (!wt_ok[nocase]) {
        for (u32 c = 0; c < 256; c++)
            wt[nocase][c] = weight(sb_to_w(acp_t, (u8)c, 0), nocase);
        wt_ok[nocase] = 1;
    }
    return wt[nocase];
}

/* Plain letters, which is most text: 0 if it takes compare_all. A negative
 * length: up to the NUL, found on the way. wt: the bytes' keys; wide: UTF-16
 * instead (in OPEN_CODE only), without its case if nocase. */
static ALWAYS_INLINE int compare_plain(int wide, const u32 *wt, int nocase, const void *a, int na, const void *b, int nb)
{
    int accent = 0, cas = 0, za = na < 0, zb = nb < 0;
#define AT(s, i) (wide ? ((const WCHAR *)(s))[i] : ((const u8 *)(s))[i])
#define ON(s, n) ((s) = (const u8 *)(s) + (wide ? 2 * (n) : (n)))
#define KEY(c) (!wide ? wt[c] : nocase ? key_no_case(key_open((WCHAR)(c))) : key_open((WCHAR)(c)))
#define PART(x, y) do { \
        u32 k = KEY(x), m = KEY(y); \
        if ((k ^ m) > ACCENT_CASE) { \
            if (k - 0x10000 >= TWO_LETTERS - 0x10000 || m - 0x10000 >= TWO_LETTERS - 0x10000) \
                return 0; \
            return k < m ? CSTR_LESS_THAN : CSTR_GREATER_THAN; \
        } \
        if (k != m) { \
            if (k < 0x10000 || k >= TWO_LETTERS) return 0; \
            if (!accent) accent = (int)(k >> 8 & 0xFF) - (int)(m >> 8 & 0xFF); \
            if (!cas) cas = (int)(k & 0xFF) - (int)(m & 0xFF); \
        } } while (0)
    /* the one string ends, the other goes on with x */
#define LONGER(x, r) return KEY(x) < 0x10000 ? 0 : (r)
    if (za && zb) {
        for (;;) {
            u32 x = AT(a, 0), y = AT(b, 0);
            ON(a, 1), ON(b, 1);
            if (x == y) {
                if (!x)
                    break;
                continue;
            }
            if (!x) LONGER(y, CSTR_LESS_THAN);
            if (!y) LONGER(x, CSTR_GREATER_THAN);
            PART(x, y);
        }
    } else if (!za && !zb) {
        const int four = wide ? 2 : 4;  /* bytes at a time */
        int n = na < nb ? na : nb;
        for (; n > 0; n--) {
            u32 x = AT(a, 0), y = AT(b, 0);
            ON(a, 1), ON(b, 1);
            if (x != y)
                PART(x, y);
            else
                for (; n > four && *(const u32_any *)a == *(const u32_any *)b; n -= four)
                    ON(a, four), ON(b, four);
        }
        if (na < nb) LONGER(AT(b, 0), CSTR_LESS_THAN);
        if (na > nb) LONGER(AT(a, 0), CSTR_GREATER_THAN);
    } else {
        for (int i = 0;; i++) {
            int ea = za ? !AT(a, i) : i >= na, eb = zb ? !AT(b, i) : i >= nb;
            if (ea && eb)
                break;
            if (ea) LONGER(AT(b, i), CSTR_LESS_THAN);
            if (eb) LONGER(AT(a, i), CSTR_GREATER_THAN);
            if (AT(a, i) != AT(b, i))
                PART(AT(a, i), AT(b, i));
        }
    }
#undef LONGER
#undef PART
#undef KEY
#undef ON
#undef AT
    if (!accent) accent = cas;
    return accent < 0 ? CSTR_LESS_THAN : accent ? CSTR_GREATER_THAN : CSTR_EQUAL;
}
#define COMPARE_ARGS const u32 *wt, const void *a, int na, const void *b, int nb
#define COMPARE_W_ARGS int nocase, const void *a, int na, const void *b, int nb
#define COMPARE_ALL_ARGS const u32 *keys, DWORD f, const void *a, int na, const void *b, int nb
static int compare_shut(COMPARE_ARGS) { return compare_plain(0, wt, 0, a, na, b, nb); }
static int compare_all_shut(COMPARE_ALL_ARGS) { return compare_all(0, keys, f, a, na, b, nb); }
OPEN_CODE static int compare_open(COMPARE_ARGS) { return compare_plain(0, wt, 0, a, na, b, nb); }
OPEN_CODE static int compare_w_open(COMPARE_W_ARGS) { return compare_plain(1, NULL, nocase, a, na, b, nb); }
OPEN_CODE static int compare_all_open(COMPARE_ALL_ARGS) { return compare_all(1, keys, f, a, na, b, nb); }

static int compare(int open, int wide, DWORD f, const void *a, int na, const void *b, int nb)
{
    int nocase = (f & NORM_IGNORECASE) != 0, r = 0;
    if (f & (NORM_IGNORESYMBOLS | NORM_IGNORENONSPACE | SORT_STRINGSORT))
        ;
    else if (wide)                      /* our DLLs compare names: compare_all is fast enough */
        r = open ? compare_w_open(nocase, a, na, b, nb) : 0;
    else
        r = (open ? compare_open : compare_shut)(byte_keys(nocase), a, na, b, nb);
    return r ? r : (open ? compare_all_open : compare_all_shut)(wide ? NULL : byte_keys(0), f, a, na, b, nb);
}

EXPORT int WINAPI CompareStringW(LCID l, DWORD f, LPCWSTR a, int na, LPCWSTR b, int nb)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return fail(ERROR_INVALID_PARAMETER);
    return compare(open, 1, f, a, na, b, nb);
}

EXPORT int WINAPI CompareStringA(LCID l, DWORD f, LPCSTR a, int na, LPCSTR b, int nb)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return fail(ERROR_INVALID_PARAMETER);
    return compare(open, 0, f, a, na, b, nb);
}

/* The word sort too, so "abc" < "ABC" < "abd", unlike strcmp. The
 * Setup API's string tables (its own SETUPAPI.DLL in installers) look up
 * lower case names in lists kept in this order. */
EXPORT int WINAPI lstrcmpA(LPCSTR a, LPCSTR b)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return !a ? (b ? -1 : 0) : 1;
    return compare(open, 0, 0, a, -1, b, -1) - 2;
}

EXPORT int WINAPI lstrcmpW(LPCWSTR a, LPCWSTR b)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return !a ? (b ? -1 : 0) : 1;
    return compare(open, 1, 0, a, -1, b, -1) - 2;
}

EXPORT int WINAPI lstrcmpiA(LPCSTR a, LPCSTR b)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return !a ? (b ? -1 : 0) : 1;
    return compare(open, 0, NORM_IGNORECASE, a, -1, b, -1) - 2;
}

EXPORT int WINAPI lstrcmpiW(LPCWSTR a, LPCWSTR b)
{
    int open = K32_WAITS() != 0;
    if (!a || !b)
        return !a ? (b ? -1 : 0) : 1;
    return compare(open, 1, NORM_IGNORECASE, a, -1, b, -1) - 2;
}

/* Windows 98 has these as working calls, unlike most W calls */
EXPORT LPWSTR WINAPI lstrcpyW(LPWSTR d, LPCWSTR s)
{
    int n = d && s ? k32_probe_strlen(s, 1) : -1;
    return n < 0 || k32_probe_copy(d, s, ((u32)n + 1) * 2) ? NULL : d;
}

EXPORT LPWSTR WINAPI lstrcatW(LPWSTR d, LPCWSTR s)
{
    int dn = d && s ? k32_probe_strlen(d, 1) : -1, n = dn < 0 ? -1 : k32_probe_strlen(s, 1);
    return n < 0 || k32_probe_copy(d + dn, s, ((u32)n + 1) * 2) ? NULL : d;
}

/* two bytes of weight a character, then the 0 */
static ALWAYS_INLINE int map_w(DWORD f, LPCWSTR s, int n, LPWSTR d, int dn)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    int need = f & LCMAP_SORTKEY ? 2 * n + 1 : n;
    if (!dn)
        return need;
    if (dn < need)
        return CONV_FULL;
    if (f & LCMAP_SORTKEY) {
        u8 *o = (u8 *)d;
        for (int i = 0; i < n; i++) {
            u32 w = weight(s[i], (f & NORM_IGNORECASE) != 0) >> 1;
            o[2 * i] = (u8)(w >> 8);
            o[2 * i + 1] = (u8)w;
        }
        o[2 * n] = 0;
    } else if (f & LCMAP_UPPERCASE) {
        for (int i = 0; i < n; i++)
            d[i] = w_upper(s[i]);
    } else if (f & LCMAP_LOWERCASE) {
        for (int i = 0; i < n; i++)
            d[i] = w_lower(s[i]);
    } else {
        for (int i = 0; i < n; i++)
            d[i] = s[i];
    }
    return need;
}
static int map_w_shut(DWORD f, LPCWSTR s, int n, LPWSTR d, int dn) { return map_w(f, s, n, d, dn); }
OPEN_CODE static int map_w_open(DWORD f, LPCWSTR s, int n, LPWSTR d, int dn) { return map_w(f, s, n, d, dn); }

EXPORT int WINAPI LCMapStringW(LCID l, DWORD f, LPCWSTR s, int n, LPWSTR d, int dn)
{
    int open = K32_WAITS() != 0;
    if (!s || dn < 0 || (dn && !d))
        return fail(ERROR_INVALID_PARAMETER);
    return conv_result((open ? map_w_open : map_w_shut)(f, s, n, d, dn));
}

/* map: the new byte of each, NULL: as it is; wt: a sort key instead, two
 * bytes of weight a character, then the 0 */
static ALWAYS_INLINE int map_a(const u8 *map, const u32 *wt, const u8 *s, int n, u8 *d, int dn)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    int need = wt ? 2 * n + 1 : n;
    if (!dn)
        return need;
    if (dn < need)
        return CONV_FULL;
    if (wt) {
        for (int i = 0; i < n; i++) {
            u32 w = wt[s[i]] >> 1;
            d[2 * i] = (u8)(w >> 8);
            d[2 * i + 1] = (u8)w;
        }
        d[2 * n] = 0;
    } else if (map) {
        for (int left = n; left; left--)
            *d++ = map[*s++];
    } else {
        for (int i = 0; i < n; i++)
            d[i] = s[i];
    }
    return need;
}
#define MAP_ARGS const u8 *map, const u32 *wt, const u8 *s, int n, u8 *d, int dn
static int map_shut(MAP_ARGS) { return map_a(map, wt, s, n, d, dn); }
OPEN_CODE static int map_open(MAP_ARGS) { return map_a(map, wt, s, n, d, dn); }

EXPORT int WINAPI LCMapStringA(LCID l, DWORD f, LPCSTR s, int n, LPSTR d, int dn)
{
    int open = K32_WAITS() != 0;
    nls_load();
    if (!s || dn < 0 || (dn && !d))
        return fail(ERROR_INVALID_PARAMETER);
    return conv_result((open ? map_open : map_shut)(
        (f & LCMAP_UPPERCASE) ? ansi.upper : (f & LCMAP_LOWERCASE) ? ansi.lower : NULL,
        (f & LCMAP_SORTKEY) ? weights((f & NORM_IGNORECASE) != 0) : NULL, (const u8 *)s, n, (u8 *)d, dn));
}

/* CT_CTYPE2 of a character from its CT_CTYPE1 */
static ALWAYS_INLINE WORD ctype2(WORD t)
{
    return (t & C1_DIGIT) ? C2_EUROPENUMBER : (t & C1_SPACE) ? C2_WHITESPACE :
           (t & C1_ALPHA) ? C2_LEFTTORIGHT : C2_OTHERNEUTRAL;
}

static ALWAYS_INLINE void types_w(DWORD t, LPCWSTR s, int n, LPWORD out)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    if (t == CT_CTYPE1) {
        for (int i = 0; i < n; i++)
            out[i] = w_ctype(s[i]);
    } else {
        for (int i = 0; i < n; i++)
            out[i] = t == CT_CTYPE2 ? ctype2(w_ctype(s[i])) : 0;
    }
}
static void types_w_shut(DWORD t, LPCWSTR s, int n, LPWORD out) { types_w(t, s, n, out); }
OPEN_CODE static void types_w_open(DWORD t, LPCWSTR s, int n, LPWORD out) { types_w(t, s, n, out); }

EXPORT BOOL WINAPI GetStringTypeW(DWORD t, LPCWSTR s, int n, LPWORD out)
{
    int open = K32_WAITS() != 0;
    if (!s || !out)
        return fail(ERROR_INVALID_PARAMETER);
    (open ? types_w_open : types_w_shut)(t, s, n, out);
    return TRUE;
}

static ALWAYS_INLINE void types_a(DWORD t, const u8 *s, int n, LPWORD out)
{
    if (n < 0) {
        n = 0;
        while (s[n++])
            ;
    }
    if (!n)
        return;
    if (t == CT_CTYPE1) {
        do
            *out++ = ansi.ctype[*s++];
        while (--n);
    } else {
        for (int i = 0; i < n; i++)
            out[i] = t == CT_CTYPE2 ? ctype2(ansi.ctype[s[i]]) : 0;
    }
}
static void types_shut(DWORD t, const u8 *s, int n, LPWORD out) { types_a(t, s, n, out); }
OPEN_CODE static void types_open(DWORD t, const u8 *s, int n, LPWORD out) { types_a(t, s, n, out); }

static BOOL string_type(int open, DWORD t, LPCSTR s, int n, LPWORD out)
{
    nls_load();
    if (!s || !out)
        return fail(ERROR_INVALID_PARAMETER);
    (open ? types_open : types_shut)(t, (const u8 *)s, n, out);
    return TRUE;
}

EXPORT BOOL WINAPI GetStringTypeExA(LCID l, DWORD t, LPCSTR s, int n, LPWORD out)
{
    return string_type(K32_WAITS() != 0, t, s, n, out);
}

EXPORT BOOL WINAPI GetStringTypeA(LCID l, DWORD t, LPCSTR s, int n, LPWORD out)
{
    return string_type(K32_WAITS() != 0, t, s, n, out);
}

/* once, at the start: tells the kernel where OPEN_CODE is */
void nls_open_code(void)
{
    static const void *const fns[] = {
        from_bytes_open, to_bytes_open, utf7_encode_open, utf7_decode_open, compare_open, compare_w_open,
        compare_all_open, key_open, map_open, map_w_open, types_open, types_w_open, mem_fill_open, mem_move_open,
    };
    u32 lin = (u32)nls_open_start, n = (u32)nls_open_end - lin;
    for (u32 i = 0; i < sizeof fns / sizeof *fns; i++)
        if ((u32)fns[i] - lin >= n)
            return;
    k32_vcall(W98RW_SET_OPEN_CODE, &lin, &n, NULL, NULL, NULL);
}

EXPORT int WINAPI GetLocaleInfoW(LCID lcid, LCTYPE t, LPWSTR out, int n)
{
    char b[256];
    int r = GetLocaleInfoA(lcid, t, b, sizeof b);
    if (!r)
        return 0;
    int need = MultiByteToWideChar(CP_ACP, 0, b, -1, NULL, 0);
    if (!n)
        return need;
    if (n < need)
        return fail(ERROR_INSUFFICIENT_BUFFER);
    return MultiByteToWideChar(CP_ACP, 0, b, -1, out, n);
}

/* ------------------------------------------------------- code pages */

EXPORT BOOL WINAPI GetCPInfoExA(UINT cp, DWORD flags, LPCPINFOEXA ci)
{
    CPINFO c;
    (void)flags;
    if (!ci)
        return fail(ERROR_INVALID_PARAMETER);
    if (cp == CP_ACP)
        cp = GetACP();
    else if (cp == CP_OEMCP)
        cp = GetOEMCP();
    if (!GetCPInfo(cp, &c))
        return FALSE;
    memset(ci, 0, sizeof *ci);
    ci->MaxCharSize = c.MaxCharSize;
    memcpy(ci->DefaultChar, c.DefaultChar, sizeof ci->DefaultChar);
    memcpy(ci->LeadByte, c.LeadByte, sizeof ci->LeadByte);
    ci->UnicodeDefaultChar = '?';
    ci->CodePage = cp;
    char *o = ci->CodePageName + dec_text(ci->CodePageName, cp);
    const char *name = cp == 1251 ? "  (ANSI - Cyrillic)" : cp == 1252 ? "  (ANSI - Latin I)"
                     : cp == 866 ? "  (OEM - Russian)" : cp == 437 ? "  (OEM - United States)"
                     : cp == 850 ? "  (OEM - Multilingual Latin I)" : "";
    lstrcpynA(o, name, (int)(sizeof ci->CodePageName - (u32)(o - ci->CodePageName)));
    return TRUE;
}

/* The single-byte code pages we have hold no compatibility zone,
 * ligatures or native digits to fold: the string comes back as it is. */
EXPORT int WINAPI FoldStringA(DWORD flags, LPCSTR src, int ns, LPSTR dst, int nd)
{
    if (!src || !flags || nd < 0 || (nd && !dst) || (flags & MAP_PRECOMPOSED && flags & MAP_COMPOSITE))
        return fail(ERROR_INVALID_PARAMETER);
    int len = ns < 0 ? lstrlenA(src) + 1 : ns;
    if (!nd)
        return len;
    if (len > nd)
        return fail(ERROR_INSUFFICIENT_BUFFER);
    memmove(dst, src, (u32)len);
    return len;
}

/* VerLanguageNameA: KERNEL32 has it on Windows 9x (VERSION.DLL calls it).
 * The name of the language in the user's language, as the locale has it;
 * a language we have no locale for is "Language Neutral" (an
 * unknown language, the SDK says). */
EXPORT DWORD WINAPI VerLanguageNameA(DWORD lang, LPSTR out, DWORD n)
{
    char b[80];
    if (!GetLocaleInfoA(MAKELCID(lang, SORT_DEFAULT), LOCALE_SLANGUAGE, b, sizeof b))
        lstrcpynA(b, "Language Neutral", sizeof b);
    if (out && n)
        lstrcpynA(out, b, (int)n);
    return (DWORD)lstrlenA(b);
}
