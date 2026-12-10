/* MSVCRT.DLL for win98rw: what Visual C++ 6 libraries (MFC42, MSVCP60,
 * MSVCIRT) and their programs import besides the C library proper: the
 * multibyte (_mbs*) calls for single-byte code pages, _stat, _ftime,
 * _splitpath, threads, swprintf, the locale helpers of MSVCP60 and a few
 * variables they read.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

K32 HANDLE CreateThread(void *, u32, void *, void *, u32, u32 *);
K32 void ExitThread(u32) __attribute__((noreturn));
K32 int CompareStringA(u32, u32, const char *, int, const char *, int);
K32 int LCMapStringA(u32, u32, const char *, int, char *, int);
K32 HANDLE FindFirstFileA(const char *, void *);
K32 int FindClose(HANDLE);
K32 int MultiByteToWideChar(u32, u32, const char *, int, u16 *, int);
K32 int WideCharToMultiByte(u32, u32, const u16 *, int, char *, int, const char *, int *);

int CDECL isdigit(int);
int CDECL isspace(int);
char *CDECL strcpy(char *, const char *);
char *CDECL strrchr(const char *, int);
int CDECL _snprintf(char *, size_t, const char *, ...);
int CDECL fputc(int, void *);
int CDECL _stricmp(const char *, const char *);
typedef long time_t_;
time_t_ CDECL time(time_t_ *);
size_t CDECL strftime(char *, size_t, const char *, const void *);
double CDECL acos(double);

/* --------------------------------------------------------- variables */

static int doserrno;
EXPORT int *CDECL __doserrno(void) { return &doserrno; }
EXPORT int __setlc_active;
EXPORT int __unguarded_readlc_active;
/* single-byte code page: no lead bytes (index 0 is for EOF) */
EXPORT unsigned char _mbctype[257];
EXPORT int CDECL _setmbcp(int cp) { (void)cp; return 0; }
EXPORT int CDECL _getmbcp(void) { return 0; }

/* -------------------------------------------- multibyte = byte calls */

EXPORT int CDECL _ismbcdigit(unsigned c) { return c < 256 && isdigit((int)c); }
EXPORT int CDECL _ismbcspace(unsigned c) { return c < 256 && isspace((int)c); }
EXPORT size_t CDECL _mbclen(const unsigned char *p) { (void)p; return 1; }
EXPORT unsigned char *CDECL _mbsinc(const unsigned char *p) { return (unsigned char *)p + 1; }
EXPORT unsigned char *CDECL _mbsdec(const unsigned char *start, const unsigned char *p)
{
    return p > start ? (unsigned char *)p - 1 : NULL;
}

__asm__(".section .drectve\n\t"
        ".ascii \" -export:_mbschr=strchr\"\n\t"
        ".ascii \" -export:_mbsrchr=strrchr\"\n\t"
        ".ascii \" -export:_mbscmp=strcmp\"\n\t"
        ".ascii \" -export:_mbscspn=strcspn\"\n\t"
        ".ascii \" -export:_mbsspn=strspn\"\n\t"
        ".ascii \" -export:_mbspbrk=strpbrk\"\n\t"
        ".ascii \" -export:_mbslwr=_strlwr\"\n\t"
        ".ascii \" -export:_mbsupr=_strupr\"\n\t"
        ".ascii \" -export:_mbsrev=_strrev\"\n\t"
        ".ascii \" -export:_mbsnbcmp=strncmp\"\n\t"
        ".ascii \" -export:_mbsnbicmp=_strnicmp\"\n\t"
        ".ascii \" -export:_mbsicmp=_stricmp\"\n\t"
        ".ascii \" -export:_mbslen=strlen\"\n\t"
        ".text");

/* ----------------------------------------------------------- locale */

EXPORT int CDECL __crtCompareStringA(u32 lcid, u32 flags, const char *a, int na, const char *b, int nb, int cp)
{
    (void)cp;
    return CompareStringA(lcid, flags, a, na, b, nb);
}

EXPORT int CDECL __crtLCMapStringA(u32 lcid, u32 flags, const char *s, int n, char *d, int dn, int cp, int err)
{
    (void)cp;
    (void)err;
    return LCMapStringA(lcid, flags, s, n, d, dn);
}

/* MSVCP60's time facet: the C locale's names. _Getdays and _Getmonths
 * give ":Sun:Sunday:Mon:Monday..." in a malloc'd string; _Gettnames a
 * malloc'd table of pointers (abbreviated and full days and months, AM
 * and PM, short and long date and time formats) */
static const char *const days[14] = { "Sun", "Sunday", "Mon", "Monday", "Tue", "Tuesday", "Wed", "Wednesday",
                                      "Thu", "Thursday", "Fri", "Friday", "Sat", "Saturday" };
static const char *const months[24] = { "Jan", "January", "Feb", "February", "Mar", "March", "Apr", "April",
                                        "May", "May", "Jun", "June", "Jul", "July", "Aug", "August",
                                        "Sep", "September", "Oct", "October", "Nov", "November", "Dec", "December" };

static char *join(const char *const *v, int n)
{
    size_t len = 1;
    for (int i = 0; i < n; i++)
        len += strlen(v[i]) + 1;
    char *s = malloc(len), *p = s;
    if (!s)
        return NULL;
    for (int i = 0; i < n; i++) {
        *p++ = ':';
        strcpy(p, v[i]);
        p += strlen(v[i]);
    }
    *p = 0;
    return s;
}

EXPORT char *CDECL _Getdays(void) { return join(days, 14); }
EXPORT char *CDECL _Getmonths(void) { return join(months, 24); }

EXPORT void *CDECL _Gettnames(void)
{
    const char **t = malloc(43 * sizeof *t);
    if (!t)
        return NULL;
    for (int i = 0; i < 7; i++) {
        t[i] = days[2 * i];
        t[7 + i] = days[2 * i + 1];
    }
    for (int i = 0; i < 12; i++) {
        t[14 + i] = months[2 * i];
        t[26 + i] = months[2 * i + 1];
    }
    t[38] = "AM";
    t[39] = "PM";
    t[40] = "MM/dd/yy";
    t[41] = "dddd, MMMM dd, yyyy";
    t[42] = "HH:mm:ss";
    return t;
}

EXPORT size_t CDECL _Strftime(char *s, size_t max, const char *f, const void *tm, void *names)
{
    (void)names;
    return strftime(s, max, f, tm);
}

/* ------------------------------------------------------------- maths */

/* _CI functions take and return the value on the FPU stack */
__asm__(".text\n\t"
        ".globl __CIacos\n"
        "__CIacos:\n\t"
        "subl $8, %esp\n\t"
        "fstpl (%esp)\n\t"
        "call _acos\n\t"
        "addl $8, %esp\n\t"
        "ret\n\t"
        ".section .drectve\n\t"
        ".ascii \" -export:_CIacos\"\n\t"
        ".text");

/* ----------------------------------------------------------- threads */

EXPORT u32 CDECL _beginthreadex(void *sec, u32 stack, void *start, void *arg, u32 flags, u32 *tid)
{
    u32 id;
    HANDLE h = CreateThread(sec, stack, start, arg, flags, tid ? tid : &id);
    return (u32)h;
}

EXPORT void CDECL _endthreadex(u32 code) { ExitThread(code); }

/* -------------------------------------------------------------- files */

struct find_data {
    u32 attr;
    u32 ctime[2], atime[2], mtime[2];
    u32 size_hi, size_lo, r0, r1;
    char name[260], alt[14];
};

/* FILETIME (100 ns since 1601) to seconds since 1970 */
static time_t_ ft_time(const u32 *ft)
{
    u64 v = ((u64)ft[1] << 32) | ft[0];
    if (!v)
        return 0;
    return (time_t_)(v / 10000000u - 11644473600ull);
}

struct stat_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev;
    long size;
    time_t_ atime, mtime, ctime;
};

EXPORT int CDECL _stat(const char *path, struct stat_ *st)
{
    char p[260];
    size_t n = strlen(path);
    if (!n || n >= sizeof p) {
        crt_errno = ENOENT;
        return -1;
    }
    strcpy(p, path);
    while (n > 1 && (p[n - 1] == '\\' || p[n - 1] == '/') && p[n - 2] != ':')
        p[--n] = 0;
    memset(st, 0, sizeof *st);
    int drive = (p[1] == ':') ? ((p[0] | 0x20) - 'a') : -1;
    if (drive >= 0 && (!p[2] || (p[3] == 0 && (p[2] == '\\' || p[2] == '/')))) {
        st->mode = 0040000 | 0555 | 0200;   /* a root directory */
        st->dev = st->rdev = (u32)drive;
        st->nlink = 1;
        return 0;
    }
    struct find_data fd;
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == (HANDLE)-1) {
        crt_errno = ENOENT;
        return -1;
    }
    FindClose(h);
    st->mode = (fd.attr & 0x10) ? 0040000 | 0111 : 0100000;
    st->mode |= (fd.attr & 1) ? 0444 : 0666;
    const char *e = strrchr(p, '.');
    if (!(fd.attr & 0x10) && e && (!_stricmp(e, ".exe") || !_stricmp(e, ".com") || !_stricmp(e, ".bat")))
        st->mode |= 0111;
    st->nlink = 1;
    st->dev = st->rdev = drive >= 0 ? (u32)drive : 2;
    st->size = (long)fd.size_lo;
    st->mtime = ft_time(fd.mtime);
    st->atime = fd.atime[0] | fd.atime[1] ? ft_time(fd.atime) : st->mtime;
    st->ctime = fd.ctime[0] | fd.ctime[1] ? ft_time(fd.ctime) : st->mtime;
    return 0;
}

struct timeb_ { time_t_ time; u16 millitm; short timezone, dstflag; };
struct systime { u16 y, mo, wd, d, h, mi, s, ms; };

EXPORT void CDECL _ftime(struct timeb_ *t)
{
    struct systime st;
    GetLocalTime(&st);
    t->time = time(NULL);
    t->millitm = st.ms;
    t->timezone = 0;                /* DOS keeps local time */
    t->dstflag = 0;
}

static void part(char *dst, const char *from, const char *to, size_t max)
{
    if (!dst)
        return;
    size_t n = (size_t)(to - from);
    if (n >= max)
        n = max - 1;
    memcpy(dst, from, n);
    dst[n] = 0;
}

EXPORT void CDECL _splitpath(const char *p, char *drive, char *dir, char *fname, char *ext)
{
    const char *s = p;
    if (s[0] && s[1] == ':') {
        part(drive, s, s + 2, 3);
        s += 2;
    } else
        part(drive, s, s, 3);
    const char *slash = NULL, *dot = NULL;
    for (const char *q = s; *q; q++) {
        if (*q == '\\' || *q == '/')
            slash = q + 1, dot = NULL;
        else if (*q == '.')
            dot = q;
    }
    const char *name = slash ? slash : s;
    part(dir, s, name, 256);
    const char *end = name + strlen(name);
    if (!dot)
        dot = end;
    part(fname, name, dot, 256);
    part(ext, dot, end, 256);
}

/* ------------------------------------------------------- wide output */

EXPORT u16 CDECL fputwc(u16 c, void *f)
{
    char b[2];
    int n = WideCharToMultiByte(0, 0, &c, 1, b, 2, NULL, NULL);
    for (int i = 0; i < n; i++)
        if (fputc((u8)b[i], f) < 0)
            return 0xFFFF;
    return c;
}

/* swprintf: each conversion goes through the narrow formatter; %s and %c
 * take wide arguments (and %hs, %hc narrow ones), as in the wide calls */
int crt_wvformat(u16 *out, size_t max, const u16 *f, va_list ap)
{
    size_t o = 0;
    char spec[32], tmp[512];
#define PUTW(c) do { if (o + 1 < max) out[o] = (c); o++; } while (0)
    while (*f) {
        if (*f != '%') {
            PUTW(*f++);
            continue;
        }
        size_t k = 0;
        spec[k++] = '%';
        f++;
        int wide = 1, l64 = 0, isdbl = 0;
        while (*f && k < sizeof spec - 4) {
            u16 c = *f;
            if (c == '*') {
                k += (size_t)_snprintf(spec + k, sizeof spec - k, "%d", va_arg(ap, int));
                f++;
                continue;
            }
            if (c == 'h') { wide = 0; f++; continue; }
            if (c == 'l' || c == 'w') { f++; continue; }
            if (c == 'I' && f[1] == '6' && f[2] == '4') { l64 = 1; f += 3; continue; }
            if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == ' ' || c == '#') {
                spec[k++] = (char)c;
                f++;
                continue;
            }
            break;
        }
        u16 conv = *f;
        if (!conv)
            break;
        f++;
        tmp[0] = 0;
        if (conv == '%') {
            PUTW('%');
            continue;
        }
        if (conv == 's' || conv == 'S') {
            if (conv == 'S')
                wide = !wide;
            const void *a = va_arg(ap, const void *);
            char sb[512];
            if (!a)
                strcpy(sb, "(null)");
            else if (wide)
                WideCharToMultiByte(0, 0, a, -1, sb, sizeof sb, NULL, NULL);
            else
                _snprintf(sb, sizeof sb, "%s", (const char *)a);
            sb[sizeof sb - 1] = 0;
            spec[k++] = 's';
            spec[k] = 0;
            _snprintf(tmp, sizeof tmp, spec, sb);
        } else if (conv == 'c' || conv == 'C') {
            u16 c = (u16)va_arg(ap, int);
            if (conv == 'C')
                wide = !wide;
            char cb[3] = { 0 };
            if (wide)
                WideCharToMultiByte(0, 0, &c, 1, cb, 2, NULL, NULL);
            else
                cb[0] = (char)c;
            spec[k++] = 's';
            spec[k] = 0;
            _snprintf(tmp, sizeof tmp, spec, cb);
        } else {
            if (l64) { spec[k++] = 'I'; spec[k++] = '6'; spec[k++] = '4'; }
            spec[k++] = (char)conv;
            spec[k] = 0;
            isdbl = conv == 'e' || conv == 'E' || conv == 'f' || conv == 'g' || conv == 'G';
            if (isdbl)
                _snprintf(tmp, sizeof tmp, spec, va_arg(ap, double));
            else if (l64)
                _snprintf(tmp, sizeof tmp, spec, va_arg(ap, s64));
            else if (conv == 'n') {
                *va_arg(ap, int *) = (int)o;
                continue;
            } else
                _snprintf(tmp, sizeof tmp, spec, va_arg(ap, u32));
        }
        tmp[sizeof tmp - 1] = 0;
        u16 wb[512];
        int n = MultiByteToWideChar(0, 0, tmp, -1, wb, 512);
        for (int i = 0; i + 1 < n; i++)
            PUTW(wb[i]);
    }
    if (max)
        out[o < max ? o : max - 1] = 0;
#undef PUTW
    return (int)o;
}

EXPORT int CDECL swprintf(u16 *out, const u16 *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int r = crt_wvformat(out, 0x7FFFFFFF, f, ap);
    va_end(ap);
    return r;
}

EXPORT int CDECL vswprintf(u16 *out, const u16 *f, va_list ap) { return crt_wvformat(out, 0x7FFFFFFF, f, ap); }

EXPORT int CDECL _snwprintf(u16 *out, size_t n, const u16 *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int r = crt_wvformat(out, n, f, ap);
    va_end(ap);
    return (size_t)r >= n ? -1 : r;
}
