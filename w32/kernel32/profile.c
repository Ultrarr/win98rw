/* KERNEL32.DLL for win98rw: INI files (GetPrivateProfileString and the
 * rest), on the parser and editor in common/ini.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "ini.h"

/* what common/ini.c needs from its user */
void *cfg_alloc(uint32_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void cfg_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
uint32_t cfg_strlen(const char *s) { return strlen(s); }
void cfg_memcpy(void *d, const void *s, uint32_t n) { memcpy(d, s, n); }
int cfg_strnicmp(const char *a, const char *b, uint32_t n)
{
    for (; n; n--, a++, b++) {
        int x = upper(*a);
        int y = upper(*b);
        if (x != y)
            return x - y;
        if (!x)
            break;
    }
    return 0;
}

/* %WINDIR% when set (W98RW sets nothing yet), else C:\WINDOWS */
EXPORT UINT WINAPI GetWindowsDirectoryA(LPSTR out, UINT size)
{
    char d[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("WINDIR", d, sizeof d);
    if (!n || n >= sizeof d)
        strcpy_(d, "C:\\WINDOWS");
    return text_give(d, out, size);
}

EXPORT UINT WINAPI GetSystemDirectoryA(LPSTR out, UINT size)
{
    char d[MAX_PATH];
    UINT n = GetWindowsDirectoryA(d, MAX_PATH - 8);
    if (!n || n >= MAX_PATH - 8)
        return 0;
    strcpy_(d + n, "\\SYSTEM");
    return text_give(d, out, size);
}

/* A name without a path is in the Windows directory, as in Windows */
static void ini_path(const char *file, char *out)
{
    out[0] = 0;
    if (path_base(file) == file && GetWindowsDirectoryA(out, MAX_PATH) && strlen(out) + strlen(file) + 2 < MAX_PATH) {
        u32 l = strlen(out);
        if (l && out[l - 1] != '\\')
            out[l++] = '\\';
        strcpy_(out + l, file);
    } else if (strlen(file) < MAX_PATH)
        strcpy_(out, file);
}

/* The file used last stays in memory, as it does in Windows 9x: a program
 * that reads its settings key by key reads the file once. The copy goes
 * when KERNEL32 writes, creates, deletes or renames any file or starts a
 * DOS program (ini_changed, from dos()), on the flush request, and after
 * INI_CACHE_MS, which bounds how long a change made by a DOS program in
 * another virtual machine can stay unseen. Only files named with a full
 * path are kept (a relative name depends on the current directory). */
#define INI_CACHE_MAX 8192
#define INI_CACHE_MS 2000
HANDLE WINAPI W98RW_SharedHeap(void);
static struct {
    char path[MAX_PATH];
    char *raw, *prep;           /* as in the file; prepared for lookups */
    u32 len;
    DWORD tick;
} ic;

void ini_changed(void)
{
    if (!ic.raw)
        return;
    HeapFree(W98RW_SharedHeap(), 0, ic.raw);
    ic.raw = ic.prep = 0;
}

static void ic_set(const char *path, const char *text, u32 n)
{
    ini_changed();
    if (n > INI_CACHE_MAX || !(path[0] && path[1] == ':' && is_sep(path[2])))
        return;
    char *b = HeapAlloc(W98RW_SharedHeap(), 0, 2 * (n + 1));
    if (!b)
        return;
    memcpy(b, text, n);
    b[n] = 0;
    memcpy(b + n + 1, b, n + 1);
    ini_prepare(b + n + 1, n);
    strcpy_(ic.path, path);
    ic.len = n;
    ic.tick = GetTickCount();
    ic.prep = b + n + 1;
    ic.raw = b;
}

/* The whole file, prepared for lookups (or not); 0 if it is not there.
 * *own is 1 for caller-owned data, 0 for the cached copy or a missing
 * file, -1 after an open succeeded but reading the profile failed.
 * wait (K32_WAITS): others may run while the disk brings the file. */
static char *load(const char *file, u32 *len, int prepare, int *own, u32 wait)
{
    char path[MAX_PATH];
    ini_path(file, path);
    *own = 0;
    if (ic.raw && GetTickCount() - ic.tick >= INI_CACHE_MS)
        ini_changed();
    if (!ic.raw || stricmp_(ic.path, path)) {
        if (wait)
            W98RW_FileAhead(path, 0, 0x10000);  /* Windows 98 reads no more of an INI file */
        HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        /* An unreadable existing file must not be rewritten as an empty
         * profile. Only a failed open can mean a new file for a writer. */
        DWORD n = GetFileSize(h, NULL);
        char *b = n == INVALID_FILE_SIZE ? NULL : cfg_alloc(n + 1);
        if (!b) {
            DWORD err = n == INVALID_FILE_SIZE ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY;
            CloseHandle(h);
            SETERR(err);
            *own = -1;
            return 0;
        }
        if (!profile_io(h, b, n, 0)) {
            DWORD err = GetLastError();
            cfg_free(b);
            SETERR(err);
            *own = -1;
            return 0;
        }
        b[n] = 0;
        /* A peer may have populated the shared cache during the read. */
        if (n <= INI_CACHE_MAX)
            ic_set(path, b, n);
        if (n > INI_CACHE_MAX || !ic.raw) {
            if (prepare)
                ini_prepare(b, n);
            *len = n;
            *own = 1;
            return b;
        }
        cfg_free(b);
    }
    *len = ic.len;
    return prepare ? ic.prep : ic.raw;
}

static DWORD copy_out(LPSTR out, DWORD size, const char *s, u32 n)
{
    if (!size)
        return 0;
    if (n > size - 1)
        n = size - 1;
    memcpy(out, s, n);
    out[n] = 0;
    return n;
}

static u32 blanks(const char *l, u32 n)
{
    u32 s = 0;
    while (s < n && (l[s] == ' ' || l[s] == '\t'))
        s++;
    return s;
}

/* The name in a section's header: line l of n characters (no 0 at its
 * end), its length in *len; NULL when the line is no header */
static const char *sec_name(const char *l, u32 n, u32 *len)
{
    u32 s = blanks(l, n), e;
    if (s >= n || l[s] != '[')
        return NULL;
    for (e = ++s; e < n && l[e] != ']'; e++)
        ;
    *len = e - s;
    return l + s;
}

/* Is this line the header of [sec]? -1: of none */
static int sec_line(const char *l, u32 n, const char *sec)
{
    u32 k;
    const char *name = sec_name(l, n, &k);
    return !name ? -1 : k == strlen(sec) && !cfg_strnicmp(name, sec, k);
}

/* one more string for a list "a\0b\0\0" of *o bytes so far, of size at
 * most; 0: it was cut and the list is full, *o what the call returns */
static int list_put(LPSTR out, DWORD size, DWORD *o, const char *s, u32 n)
{
    if (*o + n + 2 > size) {
        if (*o < size - 2)          /* else only the last 0 was missing */
            memcpy(out + *o, s, size - 2 - *o);
        out[size - 2] = out[size - 1] = 0;
        *o = size - 2;
        return 0;
    }
    memcpy(out + *o, s, n);
    *o += n;
    out[(*o)++] = 0;
    return 1;
}

/* Section or key names as "a\0b\0\0" */
static DWORD list_names(const char *b, u32 len, const char *sec, LPSTR out, DWORD size)
{
    DWORD o = 0;
    int in = 0;
    if (size < 2)
        return 0;
    for (u32 i = 0, n; i < len; i += n + 1) {
        const char *l = b + i;
        n = strlen(l);
        u32 nl, e, s;
        const char *name = sec_name(l, n, &nl);
        if (name) {
            if (sec) {
                in = sec_line(l, n, sec);
                continue;
            }
        } else {
            s = blanks(l, n);
            if (!sec || !in || !l[s] || l[s] == ';')
                continue;
            for (e = s; e < n && l[e] != '='; e++)
                ;
            if (e == n)             /* a line without '=' is no key */
                continue;
            while (e > s && (l[e - 1] == ' ' || l[e - 1] == '\t'))
                e--;
            name = l + s, nl = e - s;
        }
        if (nl && !list_put(out, size, &o, name, nl))
            return o;
    }
    out[o] = 0;
    return o;
}

static DWORD profile_string(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD size, LPCSTR file, u32 wait)
{
    u32 len = 0;
    int own = 0;
    DWORD err = GetLastError();     /* reading a profile leaves it as it was */
    char *b = file ? load(file, &len, 1, &own, wait) : 0;
    SETERR(err);
    DWORD r;
    if (!def)
        def = "";
    if (!sec || !key) {
        if (b)
            r = list_names(b, len, sec, out, size);
        else {
            r = 0;
            if (size > 1 && sec)
                out[0] = out[1] = 0;
            else if (size)
                out[0] = 0;         /* section names of no file: one NUL */
        }
    } else {
        const char *v = b ? ini_get(b, len, sec, key, 0) : 0;
        if (v) {
            u32 n = strlen(v);
            /* "value" in quotes loses them, as in Windows */
            if (n >= 2 && (v[0] == '"' || v[0] == '\'') && v[n - 1] == v[0])
                v++, n -= 2;
            r = copy_out(out, size, v, n);
        } else {
            u32 n = strlen(def);
            while (n && def[n - 1] == ' ')
                n--;
            r = copy_out(out, size, def, n);
        }
    }
    if (own)
        cfg_free(b);
    return r;
}

EXPORT DWORD WINAPI GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def,
                                             LPSTR out, DWORD size, LPCSTR file)
{
    return profile_string(sec, key, def, out, size, file, K32_WAITS());
}

static UINT profile_int(LPCSTR sec, LPCSTR key, INT def, LPCSTR file, u32 wait);

/* W98RW_ESCTRACE=1 also logs these reads: display drivers' DLLs take
 * options from INI files (docs/cleanroom/ati-base.md) */
EXPORT UINT WINAPI GetPrivateProfileIntA(LPCSTR sec, LPCSTR key, INT def, LPCSTR file)
{
    UINT r = profile_int(sec, key, def, file, K32_WAITS());
    static int on = -1;
    if (on < 0) {
        char t[4];
        on = GetEnvironmentVariableA("W98RW_ESCTRACE", t, sizeof t) == 1 && t[0] == '1';
    }
    if (on)
        dbg("profile: [%s] %s in %s (default %d) -> %d\n", sec ? sec : "(null)", key ? key : "(null)",
            file ? file : "(null)", def, (int)r);
    return r;
}

static UINT profile_int(LPCSTR sec, LPCSTR key, INT def, LPCSTR file, u32 wait)
{
    char v[32];
    if (!profile_string(sec, key, "", v, sizeof v, file, wait))
        return (UINT)def;
    const char *p = v;
    int neg = *p == '-';
    if (neg || *p == '+')
        p++;
    u32 n;
    dec_read(p, &n);
    return neg ? (UINT)-(INT)n : n;
}

/* All lines of [sec] but comments, as "key=value\0...\0\0" */
EXPORT DWORD WINAPI GetPrivateProfileSectionA(LPCSTR sec, LPSTR out, DWORD size, LPCSTR file)
{
    u32 wait = K32_WAITS();
    u32 len = 0;
    int own = 0, in = 0;
    DWORD o = 0;
    if (!sec || !out || size < 2)
        return fail(ERROR_INVALID_PARAMETER);
    char *b = file ? load(file, &len, 1, &own, wait) : 0;
    for (u32 i = 0; b && i < len;) {
        const char *l = b + i;
        u32 n = strlen(l), s = blanks(l, n);
        int h = sec_line(l, n, sec);
        if (h >= 0)
            in = h;
        else if (in && l[s] && l[s] != ';' && !list_put(out, size, &o, l + s, n - s))
            goto done;              /* cut, as in Windows */
        i += n + 1;
    }
    out[o] = 0;
    if (!o)
        out[1] = 0;
done:
    if (own)
        cfg_free(b);
    return o;
}

EXPORT DWORD WINAPI GetProfileSectionA(LPCSTR sec, LPSTR out, DWORD size)
{
    return GetPrivateProfileSectionA(sec, out, size, "WIN.INI");
}

/* writes the whole file and frees its new text t of n bytes */
static BOOL save(const char *file, char *t, u32 n)
{
    char path[MAX_PATH];
    ini_path(file, path);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    BOOL ok = h != INVALID_HANDLE_VALUE && profile_io(h, t, n, 1);
    if (ok)
        ic_set(path, t, n);         /* writing dropped the old copy */
    cfg_free(t);
    return ok;
}

/* the strings of a list as lines at t + o; where the text ends then */
static u32 put_lines(char *t, u32 o, const char *lines)
{
    for (u32 n; (n = strlen(lines)) != 0; lines += n + 1) {
        memcpy(t + o, lines, n);
        memcpy(t + o + n, "\r\n", 2);
        o += n + 2;
    }
    return o;
}

/* Replaces the lines of [sec] with the "key=value\0...\0\0" list; a
 * NULL list removes the section. A missing section is appended. Of two
 * sections with that name only the first counts, as on Windows 98. */
EXPORT BOOL WINAPI WritePrivateProfileSectionA(LPCSTR sec, LPCSTR lines, LPCSTR file)
{
    u32 wait = K32_WAITS();
    u32 len = 0, add = 0;
    int own = 0, in = 0, put = 0, seen = 0;
    if (!sec || !file) {
        ini_changed();
        return TRUE;
    }
    if (lines)
        for (const char *p = lines; *p; p += strlen(p) + 1)
            add += strlen(p) + 2;
    char *b = load(file, &len, 0, &own, wait);
    if (own < 0)
        return FALSE;
    char *t = cfg_alloc(len + add + strlen(sec) + 8);
    u32 o = 0;
    if (!t) {
        if (own)
            cfg_free(b);
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    for (u32 i = 0; b && i < len;) {
        u32 n = 0;
        while (i + n < len && b[i + n] != '\n')
            n++;
        u32 full = i + n < len ? n + 1 : n;
        int h = sec_line(b + i, n, sec);
        if (h == 1 && seen)
            h = 0;
        if (h >= 0)
            in = h;
        if (h == 1) {
            seen = 1;
            if (lines) {
                memcpy(t + o, b + i, n);
                o += n;
                if (!n || b[i + n - 1] != '\r')
                    t[o++] = '\r';
                t[o++] = '\n';
                o = put_lines(t, o, lines);
                put = 1;
            }
        } else if (!in) {
            memcpy(t + o, b + i, full);
            o += full;
        }
        i += full;
    }
    if (own)
        cfg_free(b);
    if (lines && !put) {
        if (o && t[o - 1] != '\n') {
            t[o++] = '\r';
            t[o++] = '\n';
        }
        t[o++] = '[';
        memcpy(t + o, sec, strlen(sec));
        o += strlen(sec);
        t[o++] = ']';
        t[o++] = '\r';
        t[o++] = '\n';
        o = put_lines(t, o, lines);
    }
    return save(file, t, o);
}

EXPORT BOOL WINAPI WriteProfileSectionA(LPCSTR sec, LPCSTR lines)
{
    return WritePrivateProfileSectionA(sec, lines, "WIN.INI");
}

EXPORT BOOL WINAPI WritePrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val, LPCSTR file)
{
    u32 wait = K32_WAITS();
    u32 len = 0, outlen = 0;
    if (!sec && !key && !val) {
        ini_changed();          /* the flush request */
        return TRUE;
    }
    if (!sec || !file)
        return fail(ERROR_FILE_NOT_FOUND);
    if (!file[0])
        return fail(ERROR_ACCESS_DENIED);
    if (!key)
        return WritePrivateProfileSectionA(sec, NULL, file);   /* deletes it */
    if (strlen(key) > 256 || (val && strlen(key) + strlen(val) > 590))
        return fail(ERROR_INVALID_PARAMETER);
    int own = 0;
    char *b = load(file, &len, 0, &own, wait);
    if (own < 0)
        return FALSE;
    char *t = ini_set(b ? b : "", len, sec, key, val, &outlen);
    if (own)
        cfg_free(b);
    if (!t)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    return save(file, t, outlen);
}

EXPORT DWORD WINAPI GetProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD size)
{
    return profile_string(sec, key, def, out, size, "WIN.INI", K32_WAITS());
}

EXPORT UINT WINAPI GetProfileIntA(LPCSTR sec, LPCSTR key, INT def)
{
    return GetPrivateProfileIntA(sec, key, def, "WIN.INI");
}

EXPORT BOOL WINAPI WriteProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val)
{
    return WritePrivateProfileStringA(sec, key, val, "WIN.INI");
}

/* ------------------------------------------- structures in profiles */

/* the bytes in hexadecimal, then their sum modulo 256 as a check */
EXPORT BOOL WINAPI WritePrivateProfileStructA(LPCSTR sec, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
    if (!data)
        return WritePrivateProfileStringA(sec, key, NULL, file);
    char *s = alloc(size * 2 + 3);
    if (!s)
        return FALSE;
    u8 sum = 0;
    const u8 *p = data;
    for (UINT i = 0; i <= size; i++) {
        u8 b = i < size ? p[i] : sum;
        s[2 * i] = "0123456789ABCDEF"[b >> 4];
        s[2 * i + 1] = "0123456789ABCDEF"[b & 15];
        sum = (u8)(sum + b);
    }
    BOOL r = file ? WritePrivateProfileStringA(sec, key, s, file) : WriteProfileStringA(sec, key, s);
    release(s);
    return r;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

EXPORT BOOL WINAPI GetPrivateProfileStructA(LPCSTR sec, LPCSTR key, LPVOID data, UINT size, LPCSTR file)
{
    u32 need = size * 2 + 2;
    char *s = alloc(need + 2);
    if (!s)
        return FALSE;
    DWORD n = file ? GetPrivateProfileStringA(sec, key, "", s, need + 2, file)
                   : GetProfileStringA(sec, key, "", s, need + 2);
    BOOL ok = n == need;
    u8 sum = 0, *p = data;
    for (UINT i = 0; ok && i <= size; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            ok = FALSE;
            break;
        }
        u8 b = (u8)(hi << 4 | lo);
        if (i < size) {
            sum = (u8)(sum + b);
        } else if (b != sum) {
            ok = FALSE;
        }
    }
    if (ok)
        for (UINT i = 0; i < size; i++)
            p[i] = (u8)(hexval(s[2 * i]) << 4 | hexval(s[2 * i + 1]));
    release(s);
    return ok || fail(ERROR_INVALID_DATA);
}

EXPORT DWORD WINAPI GetPrivateProfileSectionNamesA(LPSTR out, DWORD n, LPCSTR file)
{
    return profile_string(NULL, NULL, "", out, n, file, K32_WAITS());
}
