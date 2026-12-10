/* MSVCRT.DLL for win98rw: the rest of Windows 98's MSVCRT.DLL (Visual C++
 * 6.0) that programs import: finding files, drives, paths and temporary
 * names, the console (conio), processes (spawn, exec, system, threads,
 * DLLs), time and time zones, number conversions, the extra math
 * functions, the Pentium FDIV helpers, single-byte versions of the
 * multibyte (_mbs) functions, and data such as _sys_errlist.
 * Written from the Visual C++ run-time library reference (function
 * behaviour, structure layouts).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

typedef long time_t_;
struct tm_ { int sec, min, hour, mday, mon, year, wday, yday, isdst; };

K32 HANDLE FindFirstFileA(const char *, void *);
K32 int FindNextFileA(HANDLE, void *);
K32 int FindClose(HANDLE);
K32 u32 GetLogicalDrives(void);
K32 int GetDiskFreeSpaceA(const char *, u32 *, u32 *, u32 *, u32 *);
K32 u32 SearchPathA(const char *, const char *, const char *, u32, char *, char **);
K32 u32 GetTempPathA(u32, char *);
K32 int SetFileAttributesA(const char *, u32);
K32 int SetFileTime(HANDLE, const u32 *, const u32 *, const u32 *);
K32 int CreateProcessA(const char *, char *, void *, void *, int, u32, void *, const char *, void *, void *);
K32 u32 WaitForSingleObject(HANDLE, u32);
K32 int GetExitCodeProcess(HANDLE, u32 *);
K32 u32 GetCurrentProcessId(void);
K32 u32 GetCurrentThreadId(void);
K32 HANDLE GetCurrentThread(void);
K32 HANDLE CreateThread(void *, u32, void *, void *, u32, u32 *);
K32 void ExitThread(u32) __attribute__((noreturn));
K32 HANDLE LoadLibraryA(const char *);
K32 int FreeLibrary(HANDLE);
K32 void *GetProcAddress(HANDLE, const char *);
K32 int SetLocalTime(const void *);
K32 u32 SetErrorMode(u32);
K32 int Beep(u32, u32);
K32 HANDLE GetStdHandle(u32);
K32 int GetConsoleMode(HANDLE, u32 *);
K32 int SetConsoleMode(HANDLE, u32);
K32 int ReadConsoleInputA(HANDLE, void *, u32, u32 *);
K32 int PeekConsoleInputA(HANDLE, void *, u32, u32 *);
K32 int WriteConsoleA(HANDLE, const void *, u32, u32 *, void *);
K32 int GetTimeZoneInformation(void *);

char *CDECL strcpy(char *, const char *);
char *CDECL strcat(char *, const char *);
char *CDECL strchr(const char *, int);
char *CDECL strrchr(const char *, int);
int CDECL strcmp(const char *, const char *);
int CDECL _stricmp(const char *, const char *);
int CDECL _strnicmp(const char *, const char *, size_t);
int CDECL strncmp(const char *, const char *, size_t);
char *CDECL strncpy(char *, const char *, size_t);
char *CDECL getenv(const char *);
char *CDECL _strdup(const char *);
void *CDECL memmove(void *, const void *, size_t);
int CDECL memcmp(const void *, const void *, size_t);
int CDECL sprintf(char *, const char *, ...);
int CDECL vsprintf(char *, const char *, va_list);
int CDECL _vsnprintf(char *, size_t, const char *, va_list);
int CDECL vsscanf(const char *, const char *, va_list);
int CDECL toupper(int);
int CDECL tolower(int);
int CDECL isalnum(int);
int CDECL isalpha(int);
int CDECL isdigit(int);
int CDECL isupper(int);
int CDECL islower(int);
int CDECL isspace(int);
int CDECL ispunct(int);
int CDECL isprint(int);
int CDECL isgraph(int);
int CDECL _getdrive(void);
time_t_ CDECL time(time_t_ *);
struct tm_ *CDECL localtime(const time_t_ *);
time_t_ CDECL mktime(struct tm_ *);
char *CDECL strerror(int);
void CDECL exit(int) __attribute__((noreturn));
void CDECL _exit(int) __attribute__((noreturn));
int CDECL fflush(void *);
int CDECL _flushall(void);
double CDECL strtod(const char *, char **);
double CDECL sqrt(double);
double CDECL log(double);
double CDECL exp(double);
double CDECL sin(double);
double CDECL cos(double);
double CDECL atan(double);
double CDECL asin(double);
double CDECL fabs(double);
double CDECL frexp(double, int *);
double CDECL ldexp(double, int);
int CDECL _isnan(double);
int CDECL _finite(double);
long CDECL strtol(const char *, char **, int);
int CDECL _open(const char *, int, ...);
int CDECL _close(int);
HANDLE CDECL _get_osfhandle(int);

/* --------------------------------------------------------- finding */

struct w32find {
    u32 attr;
    u32 ctime[2], atime[2], mtime[2];
    u32 size_hi, size_lo, r0, r1;
    char name[260], alt[14];
};
struct finddata { u32 attrib; time_t_ create, access, write; u32 size; char name[260]; };
struct finddatai64 { u32 attrib; time_t_ create, access, write, pad; s64 size; char name[260]; };

static time_t_ ft_secs(const u32 *ft)
{
    u64 v = ((u64)ft[1] << 32) | ft[0];
    return v ? (time_t_)(v / 10000000u - 11644473600ull) : -1;
}

static void find_fill(const struct w32find *w, u32 *attr, time_t_ *t3, char *name)
{
    *attr = w->attr & 0x3F;                     /* _A_RDONLY .. _A_ARCH */
    t3[0] = ft_secs(w->ctime);
    t3[1] = ft_secs(w->atime);
    t3[2] = ft_secs(w->mtime);
    strcpy(name, w->name);
}

static int find_first(const char *spec, struct w32find *w, HANDLE *h)
{
    *h = FindFirstFileA(spec, w);
    if (*h == (HANDLE)-1) {
        u32 e = GetLastError();
        crt_errno = e == 2 || e == 3 || e == 18 ? ENOENT : EINVAL;
        return -1;
    }
    return 0;
}

EXPORT long CDECL _findfirst(const char *spec, struct finddata *d)
{
    struct w32find w;
    HANDLE h;
    if (find_first(spec, &w, &h))
        return -1;
    find_fill(&w, &d->attrib, &d->create, d->name);
    d->size = w.size_lo;
    return (long)h;
}

EXPORT int CDECL _findnext(long h, struct finddata *d)
{
    struct w32find w;
    if (!FindNextFileA((HANDLE)h, &w)) {
        crt_errno = ENOENT;
        return -1;
    }
    find_fill(&w, &d->attrib, &d->create, d->name);
    d->size = w.size_lo;
    return 0;
}

EXPORT long CDECL _findfirsti64(const char *spec, struct finddatai64 *d)
{
    struct w32find w;
    HANDLE h;
    if (find_first(spec, &w, &h))
        return -1;
    find_fill(&w, &d->attrib, &d->create, d->name);
    d->size = (s64)((u64)w.size_hi << 32 | w.size_lo);
    return (long)h;
}

EXPORT int CDECL _findnexti64(long h, struct finddatai64 *d)
{
    struct w32find w;
    if (!FindNextFileA((HANDLE)h, &w)) {
        crt_errno = ENOENT;
        return -1;
    }
    find_fill(&w, &d->attrib, &d->create, d->name);
    d->size = (s64)((u64)w.size_hi << 32 | w.size_lo);
    return 0;
}

EXPORT int CDECL _findclose(long h)
{
    if (!FindClose((HANDLE)h)) {
        crt_errno = ENOENT;
        return -1;
    }
    return 0;
}

/* ------------------------------------------------ drives and paths */

EXPORT int CDECL _getdrive(void)
{
    char b[260];
    u32 n = GetCurrentDirectoryA(sizeof b, b);
    return n >= 2 && b[1] == ':' ? (b[0] | 0x20) - 'a' + 1 : 0;
}

EXPORT int CDECL _chdrive(int d)
{
    char p[3] = { (char)('A' + d - 1), ':', 0 };
    if (d < 1 || d > 26 || !SetCurrentDirectoryA(p)) {
        crt_errno = EACCES;
        return -1;
    }
    return 0;
}

EXPORT unsigned long CDECL _getdrives(void) { return GetLogicalDrives(); }

/* _getdcwd(drive, buffer, size): drive 0 is the current one */
EXPORT char *CDECL _getdcwd(int d, char *b, int n)
{
    char tmp[260];
    if (!d || d == _getdrive()) {
        if (!GetCurrentDirectoryA(sizeof tmp, tmp))
            return NULL;
    } else {
        char r[3] = { (char)('A' + d - 1), ':', 0 };
        if (!(GetLogicalDrives() >> (d - 1) & 1) || !GetFullPathNameA(r, sizeof tmp, tmp, NULL)) {
            crt_errno = EACCES;
            return NULL;
        }
    }
    size_t l = strlen(tmp) + 1;
    if (!b) {
        b = malloc(n > (int)l ? (size_t)n : l);
        if (!b)
            return NULL;
    } else if ((size_t)n < l) {
        crt_errno = ERANGE;
        return NULL;
    }
    memcpy(b, tmp, l);
    return b;
}

struct diskfree { u32 total, avail, sectors, bytes; };
EXPORT unsigned CDECL _getdiskfree(unsigned d, struct diskfree *f)
{
    char r[4] = { (char)('A' + d - 1), ':', '\\', 0 };
    u32 spc, bps, fr, tot;
    if (!GetDiskFreeSpaceA(d ? r : NULL, &spc, &bps, &fr, &tot)) {
        u32 e = GetLastError();
        crt_seterr_win(e);
        return e;
    }
    f->total = tot;
    f->avail = fr;
    f->sectors = spc;
    f->bytes = bps;
    return 0;
}

/* _searchenv(file, variable, result): the current folder, then each
 * folder of the variable (as PATH) */
EXPORT void CDECL _searchenv(const char *file, const char *var, char *out)
{
    char *fp;
    out[0] = 0;
    if (GetFileAttributesA(file) != 0xFFFFFFFFu) {
        GetFullPathNameA(file, 260, out, &fp);
        return;
    }
    const char *v = getenv(var);
    if (!v || !SearchPathA(v, file, NULL, 260, out, &fp)) {
        out[0] = 0;
        crt_errno = ENOENT;
    }
}

EXPORT void CDECL _makepath(char *p, const char *drive, const char *dir, const char *fname, const char *ext)
{
    char *o = p;
    if (drive && *drive) {
        *o++ = drive[0];
        *o++ = ':';
    }
    if (dir && *dir) {
        size_t n = strlen(dir);
        memcpy(o, dir, n);
        o += n;
        if (dir[n - 1] != '\\' && dir[n - 1] != '/')
            *o++ = '\\';
    }
    if (fname && *fname) {
        size_t n = strlen(fname);
        memcpy(o, fname, n);
        o += n;
    }
    if (ext && *ext) {
        if (*ext != '.')
            *o++ = '.';
        size_t n = strlen(ext);
        memcpy(o, ext, n);
        o += n;
    }
    *o = 0;
}

/* _mktemp("nameXXXXXX"): the X's become the process id and a letter
 * a..z that makes a name that does not exist yet */
EXPORT char *CDECL _mktemp(char *t)
{
    size_t n = strlen(t);
    if (n < 6 || strcmp(t + n - 6, "XXXXXX")) {
        crt_errno = EINVAL;
        return NULL;
    }
    char *x = t + n - 6;
    u32 id = GetCurrentProcessId();
    for (int i = 5; i >= 1; i--, id /= 10)
        x[i] = (char)('0' + id % 10);
    for (char c = 'a'; c <= 'z'; c++) {
        x[0] = c;
        if (GetFileAttributesA(t) == 0xFFFFFFFFu)
            return t;
    }
    crt_errno = EEXIST;
    return NULL;
}

static u32 tmp_count;
static int tmp_name(char *b, const char *dir, const char *prefix)
{
    size_t dn = strlen(dir), pn = prefix ? strlen(prefix) : 0;
    if (dn + pn + 12 > 260)
        return 0;
    for (int tries = 0; tries < 1000; tries++) {
        memcpy(b, dir, dn);
        if (dn && b[dn - 1] != '\\' && b[dn - 1] != '/')
            b[dn++] = '\\';
        if (pn)
            memcpy(b + dn, prefix, pn);
        sprintf(b + dn + pn, "%x", (unsigned)(++tmp_count + (GetTickCount() & 0xFFF) * 0x10));
        if (GetFileAttributesA(b) == 0xFFFFFFFFu)
            return 1;
    }
    return 0;
}

/* _tempnam(dir, prefix): in TMP, else dir, else the temporary folder;
 * a malloc'ed name */
EXPORT char *CDECL _tempnam(const char *dir, const char *prefix)
{
    char b[260], tp[260];
    const char *d = getenv("TMP");
    if (!d || GetFileAttributesA(d) == 0xFFFFFFFFu)
        d = dir && GetFileAttributesA(dir) != 0xFFFFFFFFu ? dir : NULL;
    if (!d)
        d = GetTempPathA(sizeof tp, tp) ? tp : "\\";
    if (!tmp_name(b, d, prefix)) {
        crt_errno = EEXIST;
        return NULL;
    }
    return _strdup(b);
}

/* tmpnam(buffer): a name in the root of the current drive, as the
 * Visual C++ library makes it (P_tmpdir "\") */
EXPORT char *CDECL tmpnam(char *b)
{
    static char own[260];
    if (!b)
        b = own;
    return tmp_name(b, "\\", "s") ? b : NULL;
}

static int file_mask = 0;
EXPORT int CDECL _umask(int m)
{
    int o = file_mask;
    file_mask = m & 0600;
    return o;
}

/* _chmod(path, mode): only _S_IWRITE (200h) means something: without
 * it the file is read-only */
EXPORT int CDECL _chmod(const char *p, int mode)
{
    u32 a = GetFileAttributesA(p);
    if (a == 0xFFFFFFFFu) {
        crt_errno = ENOENT;
        return -1;
    }
    a = (mode & 0200) ? a & ~1u : a | 1u;
    if (!SetFileAttributesA(p, a)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return 0;
}

struct utimbuf_ { time_t_ actime, modtime; };
int CDECL _futime(int, struct utimbuf_ *);
EXPORT int CDECL _utime(const char *p, struct utimbuf_ *t)
{
    int fd = _open(p, 0x8002);                  /* _O_RDWR | _O_BINARY */
    if (fd < 0)
        return -1;
    int r = _futime(fd, t);
    _close(fd);
    return r;
}

struct stat_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev;
    long size;
    time_t_ atime, mtime, ctime;
};
struct stati64_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev, pad2;
    s64 size;
    time_t_ atime, mtime, ctime, pad3;
};
int CDECL _stat(const char *, struct stat_ *);
EXPORT int CDECL _stati64(const char *p, struct stati64_ *st)
{
    struct stat_ s;
    if (_stat(p, &s))
        return -1;
    memset(st, 0, sizeof *st);
    st->dev = s.dev; st->rdev = s.rdev; st->mode = s.mode; st->nlink = s.nlink;
    st->atime = s.atime; st->mtime = s.mtime; st->ctime = s.ctime;
    st->size = (u32)s.size;
    if (!(s.mode & 0040000)) {                  /* the whole size of a big file */
        struct w32find w;
        HANDLE h = FindFirstFileA(p, &w);
        if (h != (HANDLE)-1) {
            st->size = (s64)((u64)w.size_hi << 32 | w.size_lo);
            FindClose(h);
        }
    }
    return 0;
}

/* -------------------------------------------------------- console */

struct key_ev {
    u16 type, pad;
    int down;
    u16 repeat, vk, scan;
    char ch, pad2;
    u32 state;
};

static int unget_ch = -1, ext_next = -1;

/* a key from the console: its character, or 0 / E0h then (next call)
 * the scan code for keys without one, as DOS's conio did */
static int key_of(const struct key_ev *k)
{
    if (k->type != 1 || !k->down)
        return -1;
    if (k->ch)
        return (u8)k->ch;
    if (k->vk == 0x10 || k->vk == 0x11 || k->vk == 0x12 || k->vk == 0x14 || k->vk == 0x90 || k->vk == 0x91)
        return -1;                              /* Shift, Ctrl, Alt, the locks */
    if (!k->scan)
        return -1;
    ext_next = k->scan;
    return (k->state & 0x100) ? 0xE0 : 0;       /* ENHANCED_KEY */
}

EXPORT int CDECL _getch(void)
{
    if (unget_ch >= 0) {
        int c = unget_ch;
        unget_ch = -1;
        return c;
    }
    if (ext_next >= 0) {
        int c = ext_next;
        ext_next = -1;
        return c;
    }
    HANDLE in = GetStdHandle((u32)-10);
    u32 mode = 0, n;
    int had = GetConsoleMode(in, &mode);
    if (had)
        SetConsoleMode(in, 0);
    struct key_ev ev[1];
    int c = -1;
    for (;;) {
        if (had) {
            if (!ReadConsoleInputA(in, ev, 1, &n) || !n)
                break;
            if ((c = key_of(&ev[0])) >= 0)
                break;
        } else {
            char b;
            if (ReadFile(in, &b, 1, &n, NULL) && n == 1)
                c = (u8)b;
            break;
        }
    }
    if (had)
        SetConsoleMode(in, mode);
    return c < 0 ? -1 : c;
}

EXPORT int CDECL _putch(int c)
{
    char b = (char)c;
    u32 n;
    HANDLE out = GetStdHandle((u32)-11);
    if (!WriteConsoleA(out, &b, 1, &n, NULL) && !WriteFile(out, &b, 1, &n, NULL))
        return -1;
    return (u8)c;
}

EXPORT int CDECL _getche(void)
{
    int c = _getch();
    if (c > 0 && c != 0xE0)
        _putch(c);
    return c;
}

EXPORT int CDECL _ungetch(int c)
{
    if (unget_ch >= 0)
        return -1;
    unget_ch = c & 0xFF;
    return unget_ch;
}

EXPORT int CDECL _kbhit(void)
{
    if (unget_ch >= 0 || ext_next >= 0)
        return 1;
    HANDLE in = GetStdHandle((u32)-10);
    struct key_ev ev[16];
    u32 n = 0;
    for (;;) {
        if (!PeekConsoleInputA(in, ev, 16, &n) || !n)
            return 0;
        for (u32 i = 0; i < n; i++)
            if (ev[i].type == 1 && ev[i].down && key_of(&ev[i]) >= 0) {
                ext_next = -1;                  /* only looked */
                return 1;
            }
        /* nothing a key: drop those events so they are not looked at again */
        if (!ReadConsoleInputA(in, ev, n, &n))
            return 0;
    }
}

EXPORT int CDECL _cputs(const char *s)
{
    u32 n, l = strlen(s);
    HANDLE out = GetStdHandle((u32)-11);
    return WriteConsoleA(out, s, l, &n, NULL) || WriteFile(out, s, l, &n, NULL) ? 0 : -1;
}

EXPORT int CDECL _cprintf(const char *f, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, f);
    int n = _vsnprintf(b, sizeof b - 1, f, ap);
    va_end(ap);
    if (n < 0)
        n = sizeof b - 1;
    b[n] = 0;
    _cputs(b);
    return n;
}

/* _cgets(buffer): buffer[0] = the most to read, buffer[1] = how many were
 * read, the text from buffer + 2 */
EXPORT char *CDECL _cgets(char *b)
{
    int max = (u8)b[0], n = 0;
    for (;;) {
        int c = _getch();
        if (c < 0 || c == '\r')
            break;
        if (c == 0 || c == 0xE0) {
            _getch();
            continue;
        }
        if (c == 8) {
            if (n) {
                n--;
                _cputs("\b \b");
            }
            continue;
        }
        if (n < max - 1) {
            b[2 + n++] = (char)c;
            _putch(c);
        }
    }
    b[2 + n] = 0;
    b[1] = (char)n;
    _cputs("\r\n");
    return b + 2;
}

EXPORT int CDECL _cscanf(const char *f, ...)
{
    char b[260];
    b[0] = (char)(sizeof b - 3);
    _cgets(b);
    va_list ap;
    va_start(ap, f);
    int r = vsscanf(b + 2, f, ap);
    va_end(ap);
    return r;
}

EXPORT void CDECL _beep(unsigned f, unsigned d) { Beep(f, d); }
EXPORT void CDECL _sleep(unsigned long ms) { Sleep(ms); }

/* port I/O from user mode: Windows 98 lets programs do it */
EXPORT int CDECL _inp(u16 p) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
EXPORT u16 CDECL _inpw(u16 p) { u16 v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
EXPORT u32 CDECL _inpd(u16 p) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
EXPORT int CDECL _outp(u16 p, int v) { __asm__ volatile("outb %0, %1" : : "a"((u8)v), "Nd"(p)); return v & 0xFF; }
EXPORT u16 CDECL _outpw(u16 p, u16 v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(p)); return v; }
EXPORT u32 CDECL _outpd(u16 p, u32 v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); return v; }

/* ------------------------------------------------------ processes */

EXPORT int CDECL _getpid(void) { return (int)GetCurrentProcessId(); }

/* the command line for argv: arguments with spaces or quotes quoted,
 * backslashes before a quote doubled (what the child's argv parsing
 * undoes) */
static char *join_args(const char *const *av)
{
    size_t n = 1;
    for (int i = 0; av[i]; i++)
        n += strlen(av[i]) * 2 + 3;
    char *b = malloc(n), *o = b;
    if (!b)
        return NULL;
    for (int i = 0; av[i]; i++) {
        const char *a = av[i];
        int q = !*a || strchr(a, ' ') || strchr(a, '\t') || strchr(a, '"');
        if (i)
            *o++ = ' ';
        if (q)
            *o++ = '"';
        int bs = 0;
        for (; *a; a++) {
            if (*a == '\\') {
                bs++;
            } else if (*a == '"' && q) {
                for (; bs; bs--)
                    *o++ = '\\';
                *o++ = '\\';
            } else {
                bs = 0;
            }
            *o++ = *a;
        }
        if (q) {
            for (; bs; bs--)
                *o++ = '\\';
            *o++ = '"';
        }
    }
    *o = 0;
    return b;
}

/* an environment block from envp (NULL: the process's own) */
static char *env_block(const char *const *envp)
{
    if (!envp)
        return NULL;
    size_t n = 2;
    for (int i = 0; envp[i]; i++)
        n += strlen(envp[i]) + 1;
    char *b = malloc(n), *o = b;
    if (!b)
        return NULL;
    for (int i = 0; envp[i]; i++) {
        size_t l = strlen(envp[i]) + 1;
        memcpy(o, envp[i], l);
        o += l;
    }
    *o++ = 0;
    *o = 0;
    return b;
}

/* the program file: as given, with .EXE/.COM/.BAT added; with p also
 * through PATH */
static int find_prog(const char *name, int path, char *out)
{
    static const char *const ext[] = { "", ".com", ".exe", ".bat" };
    char *fp;
    const char *dot = strrchr(name, '.');
    int has_ext = dot && !strchr(dot, '\\') && !strchr(dot, '/');
    for (int i = has_ext ? 0 : 1; i < 4; i++) {
        if (has_ext && i)
            break;
        char t[260];
        if (strlen(name) + 5 > sizeof t)
            return 0;
        strcpy(t, name);
        strcat(t, ext[i]);
        if (GetFileAttributesA(t) != 0xFFFFFFFFu) {
            GetFullPathNameA(t, 260, out, &fp);
            return 1;
        }
        if (path && !strchr(name, '\\') && !strchr(name, '/') && !strchr(name, ':')) {
            const char *p = getenv("PATH");
            if (p && SearchPathA(p, t, NULL, 260, out, &fp))
                return 1;
        }
    }
    return 0;
}

/* modes: _P_WAIT 0 (the exit code), _P_NOWAIT 1 and _P_NOWAITO 3 (the
 * process handle), _P_OVERLAY 2 (this process ends), _P_DETACH 4 */
static long spawn(int mode, const char *name, const char *const *av, const char *const *envp, int path)
{
    char prog[260];
    if (!find_prog(name, path, prog)) {
        crt_errno = ENOENT;
        return -1;
    }
    char *line = join_args(av && av[0] ? av : (const char *const[]) { name, NULL });
    char *env = env_block(envp);
    u32 si[17], pi[4];
    memset(si, 0, sizeof si);
    si[0] = sizeof si;
    _flushall();
    int ok = line && CreateProcessA(prog, line, NULL, NULL, 1, mode == 4 ? 8 /* DETACHED_PROCESS */ : 0, env, NULL,
                                    si, pi);
    u32 err = GetLastError();
    free(line);
    free(env);
    if (!ok) {
        crt_seterr_win(err);
        return -1;
    }
    CloseHandle((HANDLE)pi[1]);
    if (mode == 2)
        _exit(0);
    if (mode == 0) {
        u32 code = 0;
        WaitForSingleObject((HANDLE)pi[0], 0xFFFFFFFFu);
        GetExitCodeProcess((HANDLE)pi[0], &code);
        CloseHandle((HANDLE)pi[0]);
        return (long)code;
    }
    if (mode == 4) {
        CloseHandle((HANDLE)pi[0]);
        return 0;
    }
    return (long)pi[0];
}

/* the argument lists of the l functions, up to their NULL (and then the
 * environment for the le ones) */
#define LIST_ARGS(first, envp_out)                                          \
    const char *av_[64];                                                    \
    int n_ = 0;                                                             \
    va_list ap_;                                                            \
    va_start(ap_, first);                                                   \
    av_[n_++] = first;                                                      \
    while (n_ < 63 && (av_[n_] = va_arg(ap_, const char *)))                \
        n_++;                                                               \
    av_[n_] = NULL;                                                         \
    envp_out;                                                               \
    va_end(ap_)

EXPORT long CDECL _spawnv(int m, const char *n, const char *const *av) { return spawn(m, n, av, NULL, 0); }
EXPORT long CDECL _spawnve(int m, const char *n, const char *const *av, const char *const *e) { return spawn(m, n, av, e, 0); }
EXPORT long CDECL _spawnvp(int m, const char *n, const char *const *av) { return spawn(m, n, av, NULL, 1); }
EXPORT long CDECL _spawnvpe(int m, const char *n, const char *const *av, const char *const *e) { return spawn(m, n, av, e, 1); }
EXPORT long CDECL _spawnl(int m, const char *n, const char *a0, ...)
{
    LIST_ARGS(a0, (void)0);
    return spawn(m, n, av_, NULL, 0);
}
EXPORT long CDECL _spawnlp(int m, const char *n, const char *a0, ...)
{
    LIST_ARGS(a0, (void)0);
    return spawn(m, n, av_, NULL, 1);
}
EXPORT long CDECL _spawnle(int m, const char *n, const char *a0, ...)
{
    const char *const *e = NULL;
    LIST_ARGS(a0, e = va_arg(ap_, const char *const *));
    return spawn(m, n, av_, e, 0);
}
EXPORT long CDECL _spawnlpe(int m, const char *n, const char *a0, ...)
{
    const char *const *e = NULL;
    LIST_ARGS(a0, e = va_arg(ap_, const char *const *));
    return spawn(m, n, av_, e, 1);
}
EXPORT long CDECL _execv(const char *n, const char *const *av) { return spawn(2, n, av, NULL, 0); }
EXPORT long CDECL _execve(const char *n, const char *const *av, const char *const *e) { return spawn(2, n, av, e, 0); }
EXPORT long CDECL _execvp(const char *n, const char *const *av) { return spawn(2, n, av, NULL, 1); }
EXPORT long CDECL _execvpe(const char *n, const char *const *av, const char *const *e) { return spawn(2, n, av, e, 1); }
EXPORT long CDECL _execl(const char *n, const char *a0, ...)
{
    LIST_ARGS(a0, (void)0);
    return spawn(2, n, av_, NULL, 0);
}
EXPORT long CDECL _execlp(const char *n, const char *a0, ...)
{
    LIST_ARGS(a0, (void)0);
    return spawn(2, n, av_, NULL, 1);
}
EXPORT long CDECL _execle(const char *n, const char *a0, ...)
{
    const char *const *e = NULL;
    LIST_ARGS(a0, e = va_arg(ap_, const char *const *));
    return spawn(2, n, av_, e, 0);
}
EXPORT long CDECL _execlpe(const char *n, const char *a0, ...)
{
    const char *const *e = NULL;
    LIST_ARGS(a0, e = va_arg(ap_, const char *const *));
    return spawn(2, n, av_, e, 1);
}

/* _cwait(status, process handle, action): waits for it */
EXPORT long CDECL _cwait(int *status, long h, int action)
{
    u32 code = 0;
    if (WaitForSingleObject((HANDLE)h, 0xFFFFFFFFu) || !GetExitCodeProcess((HANDLE)h, &code)) {
        crt_errno = 10;                         /* ECHILD */
        return -1;
    }
    if (status)
        *status = (int)code;
    CloseHandle((HANDLE)h);
    return h;
}

/* system(command): COMSPEC /c command, waited for; system(NULL) asks
 * whether there is a command interpreter */
int CDECL crt_system(const char *c)
{
    const char *sh = getenv("COMSPEC");
    if (!c)
        return sh && GetFileAttributesA(sh) != 0xFFFFFFFFu;
    if (!sh)
        sh = "COMMAND.COM";
    const char *av[] = { sh, "/c", c, NULL };
    char *line = malloc(strlen(sh) + strlen(c) + 8);
    if (!line) {
        crt_errno = ENOMEM;
        return -1;
    }
    strcpy(line, sh);
    strcat(line, " /c ");
    strcat(line, c);                            /* the command as it is, not quoted */
    (void)av;
    u32 si[17], pi[4], code = 0;
    memset(si, 0, sizeof si);
    si[0] = sizeof si;
    _flushall();
    int ok = CreateProcessA(NULL, line, NULL, NULL, 1, 0, NULL, NULL, si, pi);
    free(line);
    if (!ok) {
        crt_errno = ENOENT;
        return -1;
    }
    CloseHandle((HANDLE)pi[1]);
    WaitForSingleObject((HANDLE)pi[0], 0xFFFFFFFFu);
    GetExitCodeProcess((HANDLE)pi[0], &code);
    CloseHandle((HANDLE)pi[0]);
    return (int)code;
}

/* _beginthread(start, stack, arg): start is cdecl and returns nothing;
 * the thread's handle is closed when it ends (so the caller gets one
 * that may go away, as with Visual C++) */
struct bt { void (CDECL *fn)(void *); void *arg; };
static u32 __stdcall bt_start(void *p)
{
    struct bt b = *(struct bt *)p;
    free(p);
    b.fn(b.arg);
    return 0;
}
EXPORT unsigned long CDECL _beginthread(void (CDECL *fn)(void *), unsigned stack, void *arg)
{
    struct bt *b = malloc(sizeof *b);
    u32 tid;
    if (!b) {
        crt_errno = ENOMEM;
        return (unsigned long)-1;
    }
    b->fn = fn;
    b->arg = arg;
    HANDLE h = CreateThread(NULL, stack, (void *)bt_start, b, 0, &tid);
    if (!h) {
        free(b);
        crt_seterr_win(GetLastError());
        return (unsigned long)-1;
    }
    return (unsigned long)h;
}
EXPORT void CDECL _endthread(void) { ExitThread(0); }
EXPORT unsigned long CDECL __threadid(void) { return GetCurrentThreadId(); }
EXPORT unsigned long CDECL __threadhandle(void) { return (unsigned long)GetCurrentThread(); }

EXPORT int CDECL _loaddll(const char *n) { return (int)LoadLibraryA(n); }
EXPORT int CDECL _unloaddll(int h)
{
    if (FreeLibrary((HANDLE)h))
        return 0;
    return (int)GetLastError();
}
/* _getdllprocaddr(module, name, ordinal): by name, or by ordinal when
 * name is NULL */
EXPORT void *CDECL _getdllprocaddr(int h, const char *name, int ord)
{
    if (name)
        return ord == -1 ? GetProcAddress((HANDLE)h, name) : NULL;
    return ord >= 0 && ord < 0x10000 ? GetProcAddress((HANDLE)h, (const char *)ord) : NULL;
}

static int err_mode;
EXPORT int CDECL _set_error_mode(int m)
{
    int o = err_mode;
    if (m >= 0 && m <= 2)
        err_mode = m;
    return m == 3 ? err_mode : o;
}
EXPORT void CDECL _seterrormode(int m) { SetErrorMode((u32)m); }

/* ------------------------------------------------- time and zones */

struct systime { u16 y, mo, wd, d, h, mi, s, ms; };

/* _getsystime(tm): the local time, its milliseconds returned */
EXPORT unsigned CDECL _getsystime(struct tm_ *t)
{
    struct systime st;
    GetLocalTime(&st);
    memset(t, 0, sizeof *t);
    t->year = st.y - 1900;
    t->mon = st.mo - 1;
    t->mday = st.d;
    t->hour = st.h;
    t->min = st.mi;
    t->sec = st.s;
    t->wday = st.wd;
    t->isdst = -1;
    mktime(t);
    return st.ms;
}

EXPORT unsigned CDECL _setsystime(struct tm_ *t, unsigned ms)
{
    struct systime st;
    st.y = (u16)(t->year + 1900);
    st.mo = (u16)(t->mon + 1);
    st.d = (u16)t->mday;
    st.h = (u16)t->hour;
    st.mi = (u16)t->min;
    st.s = (u16)t->sec;
    st.ms = (u16)ms;
    st.wd = 0;
    if (!SetLocalTime(&st))
        return GetLastError();
    return 0;
}

EXPORT char *CDECL _strdate(char *b)
{
    struct systime st;
    GetLocalTime(&st);
    sprintf(b, "%02d/%02d/%02d", st.mo, st.d, st.y % 100);
    return b;
}

EXPORT char *CDECL _strtime(char *b)
{
    struct systime st;
    GetLocalTime(&st);
    sprintf(b, "%02d:%02d:%02d", st.h, st.mi, st.s);
    return b;
}

/* The clock keeps local time (as DOS) and time() counts it so: the
 * zone is that of TZ ("PST8PDT") when set, else none (our choice) */
EXPORT long _timezone;
EXPORT int _daylight;
EXPORT long _dstbias = -3600;
static char tzn0[64] = "PST", tzn1[64] = "PDT";
EXPORT char *_tzname[2] = { tzn0, tzn1 };
EXPORT void CDECL _tzset(void)
{
    const char *tz = getenv("TZ");
    if (!tz || !*tz) {
        _timezone = 0;
        _daylight = 0;
        strcpy(tzn0, "GMT");
        tzn1[0] = 0;
        return;
    }
    int i = 0;
    while (i < 3 && *tz && !isdigit((u8)*tz) && *tz != '-' && *tz != '+')
        tzn0[i++] = *tz++;
    tzn0[i] = 0;
    char *e;
    long h = strtol(tz, &e, 10), sec = h * 3600;
    if (*e == ':') {
        long m = strtol(e + 1, &e, 10);
        sec += h < 0 ? -m * 60 : m * 60;
        if (*e == ':') {
            long s = strtol(e + 1, &e, 10);
            sec += h < 0 ? -s : s;
        }
    }
    _timezone = sec;
    for (i = 0; i < 3 && isalpha((u8)e[i]); i++)
        tzn1[i] = e[i];
    tzn1[i] = 0;
    _daylight = i > 0;
}
EXPORT long *CDECL __p__timezone(void) { return &_timezone; }
EXPORT int *CDECL __p__daylight(void) { return &_daylight; }
EXPORT long *CDECL __p__dstbias(void) { return &_dstbias; }
EXPORT char **CDECL __p__tzname(void) { return _tzname; }

/* ------------------------------------------------------- numbers */

/* digits of v: ndig significant (ecvt) or after the point (fcvt);
 * *dec the position of the point, *sign 1 if negative */
static char cvt_buf[350];
static char *cvt(double v, int ndig, int *dec, int *sign, int frac)
{
    char tmp[340];
    *sign = v < 0;
    if (v < 0)
        v = -v;
    if (ndig < 0)
        ndig = 0;
    if (ndig > 300)
        ndig = 300;
    if (!_finite(v)) {
        strcpy(cvt_buf, _isnan(v) ? "1#QNAN" : "1#INF");
        *dec = 1;
        return cvt_buf;
    }
    /* "%.*e" gives d.ddddde±xx: its digits and the exponent */
    int prec = frac ? 0 : (ndig ? ndig - 1 : 0);
    int e10 = 0;
    if (v != 0) {
        sprintf(tmp, "%.0e", v);
        e10 = (int)strtol(strchr(tmp, 'e') + 1, NULL, 10);
    }
    if (frac)
        prec = ndig + e10 < 0 ? 0 : ndig + e10;
    if (prec > 330)
        prec = 330;
    sprintf(tmp, "%.*e", prec, v);
    int o = 0;
    for (char *p = tmp; *p && *p != 'e'; p++)
        if (isdigit((u8)*p))
            cvt_buf[o++] = *p;
    e10 = (int)strtol(strchr(tmp, 'e') + 1, NULL, 10);
    cvt_buf[o] = 0;
    *dec = v == 0 ? (frac ? 0 : 1) : e10 + 1;
    if (frac && ndig + e10 < 0) {
        cvt_buf[0] = 0;                         /* nothing to show */
        *dec = -ndig;
    } else if (!frac && !ndig) {
        cvt_buf[0] = 0;
    } else if (v == 0) {
        int want = frac ? ndig : ndig;
        for (o = 0; o < want; o++)
            cvt_buf[o] = '0';
        cvt_buf[o] = 0;
    }
    return cvt_buf;
}
EXPORT char *CDECL _ecvt(double v, int n, int *dec, int *sign) { return cvt(v, n, dec, sign, 0); }
EXPORT char *CDECL _fcvt(double v, int n, int *dec, int *sign) { return cvt(v, n, dec, sign, 1); }
EXPORT char *CDECL _gcvt(double v, int n, char *b)
{
    sprintf(b, "%.*g", n, v);
    return b;
}

/* _atodbl / _atoldbl: the number at the start of the string into a
 * double (or the 10-byte long double); _UNDERFLOW 4, _OVERFLOW 3 */
EXPORT int CDECL _atodbl(double *out, const char *s)
{
    *out = strtod(s, NULL);
    return !_finite(*out) ? 3 : 0;
}
EXPORT int CDECL _atoldbl(void *out, const char *s)
{
    long double v = strtod(s, NULL);
    memcpy(out, &v, 10);
    return !_finite((double)v) ? 3 : 0;
}
EXPORT int CDECL _atoflt(float *out, const char *s)
{
    double d = strtod(s, NULL);
    *out = (float)d;
    return !_finite(d) || d > 3.4e38 || d < -3.4e38 ? 3 : 0;
}

/* __STRINGTOLD(long double *, char **end, string, flags) */
EXPORT int CDECL __STRINGTOLD(void *out, const char **end, const char *s, int flags)
{
    char *e;
    long double v = strtod(s, &e);
    memcpy(out, &v, 10);
    if (end)
        *end = e;
    return 0;
}

/* $I10_OUTPUT(long double, digits, flags, struct): the digits of a
 * long double for printf: { short exponent, char sign, char ndigits,
 * char digits[...] }; 1 if a normal number */
struct i10 { short exp; char sign, n; char dig[24]; };
int CDECL crt_i10_output(long double v, int ndig, unsigned flags, struct i10 *o)
{
    int dec, sign;
    if (ndig > 21)
        ndig = 21;
    char *d = cvt((double)v, (flags & 1) ? ndig : ndig, &dec, &sign, (flags & 1) != 0);
    o->sign = sign ? '-' : ' ';
    o->exp = (short)dec;
    int n = (int)strlen(d);
    if (n > 21)
        n = 21;
    memcpy(o->dig, d, (size_t)n);
    o->dig[n] = 0;
    o->n = (char)n;
    return _finite((double)v);
}

EXPORT u32 CDECL _rotl(u32 v, int n) { n &= 31; return n ? v << n | v >> (32 - n) : v; }
EXPORT u32 CDECL _rotr(u32 v, int n) { n &= 31; return n ? v >> n | v << (32 - n) : v; }
EXPORT unsigned long CDECL _lrotl(unsigned long v, int n) { return _rotl(v, n); }
EXPORT unsigned long CDECL _lrotr(unsigned long v, int n) { return _rotr(v, n); }

/* ---------------------------------------------------------- math */

EXPORT double _HUGE = __builtin_inf();
struct complex_ { double x, y; };
double CDECL _hypot(double, double);
EXPORT double CDECL _cabs(struct complex_ c) { return _hypot(c.x, c.y); }
EXPORT double CDECL _chgsign(double v) { return -v; }
EXPORT double CDECL _logb(double v)
{
    int e;
    if (v == 0)
        return -__builtin_inf();
    if (!_finite(v))
        return v < 0 ? -v : v;
    frexp(v, &e);
    return e - 1;
}
EXPORT double CDECL _scalb(double v, long e) { return ldexp(v, (int)e); }
EXPORT double CDECL _nextafter(double x, double y)
{
    union { double d; s64 i; } u = { x };
    if (_isnan(x) || _isnan(y))
        return x + y;
    if (x == y)
        return y;
    if (x == 0) {
        u.i = 1;
        return y > 0 ? u.d : -u.d;
    }
    if ((x < y) == (x > 0))
        u.i++;
    else
        u.i--;
    return u.d;
}

/* _fpclass: _FPCLASS_ SNAN 1, QNAN 2, NINF 4, NN 8, ND 10h, NZ 20h, PZ 40h,
 * PD 80h, PN 100h, PINF 200h */
EXPORT int CDECL _fpclass(double v)
{
    union { double d; u64 i; } u = { v };
    u32 e = (u32)(u.i >> 52) & 0x7FF;
    int neg = (int)(u.i >> 63);
    u64 m = u.i & 0xFFFFFFFFFFFFFull;
    if (e == 0x7FF)
        return m ? ((m >> 51) & 1 ? 2 : 1) : neg ? 4 : 0x200;
    if (!e)
        return m ? (neg ? 0x10 : 0x80) : (neg ? 0x20 : 0x40);
    return neg ? 8 : 0x100;
}

/* Bessel functions of the first and second kind: the series for small
 * x, the asymptotic form for large (accuracy about 1e-8, our choice) */
static double bessel_j(int n, double x)
{
    double ax = fabs(x);
    if (ax < 12 + n) {
        double term = 1, sum = 0, h = x / 2;
        for (int i = 1; i <= n; i++)
            term *= h / i;
        for (int k = 0; k < 80; k++) {
            sum += term;
            term *= -h * h / ((k + 1) * (double)(k + 1 + n));
            if (fabs(term) < 1e-17 * fabs(sum))
                break;
        }
        return sum;
    }
    double mu = 4.0 * n * n, z = 8 * ax;
    double p = 1 - (mu - 1) * (mu - 9) / (2 * z * z) + (mu - 1) * (mu - 9) * (mu - 25) * (mu - 49) / (24 * z * z * z * z);
    double q = (mu - 1) / z - (mu - 1) * (mu - 9) * (mu - 25) / (6 * z * z * z);
    double w = ax - (2 * n + 1) * 0.78539816339744830962;
    double r = sqrt(0.63661977236758134308 / ax) * (p * cos(w) - q * sin(w));
    return x < 0 && (n & 1) ? -r : r;
}

static double bessel_y01(int n, double x)
{
    if (x <= 0)
        return x < 0 ? __builtin_nan("") : -__builtin_inf();
    if (x < 12) {
        /* Y0 = (2/pi)(ln(x/2) + gamma) J0 - (2/pi) sum (-1)^k H_k (x/2)^2k / (k!)^2;
         * Y1 = (2/pi)(ln(x/2) J1 - 1/x) - (1/pi) sum ... */
        double h = x / 2, lg = log(h) + 0.57721566490153286061;
        if (n == 0) {
            double term = 1, hk = 0, sum = 0;
            for (int k = 1; k < 80; k++) {
                term *= -h * h / ((double)k * k);
                hk += 1.0 / k;
                sum += term * hk;
                if (fabs(term * hk) < 1e-17)
                    break;
            }
            return 0.63661977236758134308 * (lg * bessel_j(0, x) - sum);
        }
        double term = h, sum = 0, hk = 0, hk1 = 1;
        for (int k = 0; k < 80; k++) {
            sum += term * (hk + hk1);
            term *= -h * h / ((k + 1.0) * (k + 2.0));
            hk += 1.0 / (k + 1);
            hk1 += 1.0 / (k + 2);
            if (fabs(term) < 1e-17)
                break;
        }
        return 0.63661977236758134308 * (lg * bessel_j(1, x) - 1 / x) - 0.31830988618379067154 * sum +
               0.31830988618379067154 * h;
    }
    double mu = 4.0 * n * n, z = 8 * x;
    double p = 1 - (mu - 1) * (mu - 9) / (2 * z * z) + (mu - 1) * (mu - 9) * (mu - 25) * (mu - 49) / (24 * z * z * z * z);
    double q = (mu - 1) / z - (mu - 1) * (mu - 9) * (mu - 25) / (6 * z * z * z);
    double w = x - (2 * n + 1) * 0.78539816339744830962;
    return sqrt(0.63661977236758134308 / x) * (p * sin(w) + q * cos(w));
}

EXPORT double CDECL _j0(double x) { return bessel_j(0, x); }
EXPORT double CDECL _j1(double x) { return bessel_j(1, x); }
EXPORT double CDECL _jn(int n, double x)
{
    if (n < 0)
        return (n & 1) ? -bessel_j(-n, x) : bessel_j(-n, x);
    return bessel_j(n, x);
}
EXPORT double CDECL _y0(double x) { return bessel_y01(0, x); }
EXPORT double CDECL _y1(double x) { return bessel_y01(1, x); }
EXPORT double CDECL _yn(int n, double x)
{
    if (n < 0)
        return (n & 1) ? -_yn(-n, x) : _yn(-n, x);
    double a = bessel_y01(0, x), b = bessel_y01(1, x);
    if (n == 0)
        return a;
    for (int k = 1; k < n; k++) {               /* Y(k+1) = 2k/x Y(k) - Y(k-1) */
        double c = 2 * k / x * b - a;
        a = b;
        b = c;
    }
    return b;
}

/* _CIxxx: the argument on the FPU stack, the result there too */
static double sinh_(double x) { double e = exp(x); return (e - 1 / e) / 2; }
static double cosh_(double x) { double e = exp(x); return (e + 1 / e) / 2; }
static double tanh_(double x)
{
    if (x > 20)
        return 1;
    if (x < -20)
        return -1;
    double e = exp(2 * x);
    return (e - 1) / (e + 1);
}
double crt_ci_asin(double x) { return asin(x); }
double crt_ci_sinh(double x) { return sinh_(x); }
double crt_ci_cosh(double x) { return cosh_(x); }
double crt_ci_tanh(double x) { return tanh_(x); }
#define CI(name, fn)                                                        \
    __asm__(".globl _" #name "\n_" #name ":\n\t"                            \
            "subl $8, %esp\n\tfstpl (%esp)\n\tcall _" #fn "\n\taddl $8, %esp\n\tret\n")
CI(_CIasin, crt_ci_asin);
CI(_CIsinh, crt_ci_sinh);
CI(_CIcosh, crt_ci_cosh);
CI(_CItanh, crt_ci_tanh);

/* The Pentium FDIV helpers: code compiled with /QIfdiv calls these for
 * divisions; the CPUs we run on divide correctly, so each is the plain
 * instruction (operand on the stack, ST(0) as the instruction has it) */
#define ADJ(name, insn, ret)                                                \
    __asm__(".globl _" #name "\n_" #name ":\n\t" insn "\n\tret $" #ret "\n")
ADJ(_adj_fdiv_m32, "fdivs 4(%esp)", 4);
ADJ(_adj_fdiv_m64, "fdivl 4(%esp)", 8);
ADJ(_adj_fdiv_m16i, "fidivs 4(%esp)", 4);
ADJ(_adj_fdiv_m32i, "fidivl 4(%esp)", 4);
ADJ(_adj_fdivr_m32, "fdivrs 4(%esp)", 4);
ADJ(_adj_fdivr_m64, "fdivrl 4(%esp)", 8);
ADJ(_adj_fdivr_m16i, "fidivrs 4(%esp)", 4);
ADJ(_adj_fdivr_m32i, "fidivrl 4(%esp)", 4);
/* ST(0) = ST(1) / ST(0) and pop, as FDIVP; FDIVRP the other way */
ADJ(_adj_fdiv_r, "fdivrp %st, %st(1)", 0);
ADJ(_adj_fpatan, "fpatan", 0);
ADJ(_adj_fprem, "fprem", 0);
ADJ(_adj_fprem1, "fprem1", 0);
ADJ(_adj_fptan, "fptan", 0);
ADJ(_safe_fdiv, "fdivrp %st, %st(1)", 0);
ADJ(_safe_fdivr, "fdivp %st, %st(1)", 0);
ADJ(_safe_fprem, "fprem", 0);
ADJ(_safe_fprem1, "fprem1", 0);

/* _fpieee_flt(code, exception pointers, handler): IEEE traps are not
 * enabled by us, so nothing is ours to handle */
EXPORT int CDECL _fpieee_flt(unsigned long code, void *ep, void *h) { return 0; /* EXCEPTION_CONTINUE_SEARCH */ }
static int fpecode;
EXPORT int *CDECL __fpecode(void) { return &fpecode; }

/* _chkesp: code built with /GZ calls it after calls; ESP was fine if ZF
 * is set, else Visual C++ reports a bad calling convention */
EXPORT void CDECL _chkesp(void) {}

/* ---------------------------------------------------- strings, misc */

EXPORT void *CDECL _memccpy(void *d, const void *s, int c, size_t n)
{
    u8 *o = d;
    const u8 *i = s;
    while (n--) {
        if ((*o++ = *i++) == (u8)c)
            return o;
    }
    return NULL;
}

EXPORT char *CDECL _strnset(char *s, int c, size_t n)
{
    for (size_t i = 0; i < n && s[i]; i++)
        s[i] = (char)c;
    return s;
}

/* the C locale only: collating is comparing */
EXPORT int CDECL _strncoll(const char *a, const char *b, size_t n) { return strncmp(a, b, n); }
EXPORT int CDECL _strnicoll(const char *a, const char *b, size_t n) { return _strnicmp(a, b, n); }
EXPORT size_t CDECL strxfrm(char *d, const char *s, size_t n)
{
    size_t l = strlen(s);
    if (n) {
        size_t k = l < n - 1 ? l : n - 1;
        memcpy(d, s, k);
        d[k] = 0;
    }
    return l;
}

/* _strerror(prefix): "prefix: " and the text of errno, then a newline
 * (as perror writes it) */
EXPORT char *CDECL _strerror(const char *p)
{
    static char b[256];
    b[0] = 0;
    if (p && *p) {
        strncpy(b, p, 94);
        b[94] = 0;
        strcat(b, ": ");
    }
    strncpy(b + strlen(b), strerror(crt_errno), 150);
    b[250] = 0;
    strcat(b, "\n");
    return b;
}

EXPORT int _sys_nerr = 43;
/* the data export is the array itself, as in Windows 98 */
EXPORT char *_sys_errlist[44];
static void errlist_init(void)
{
    for (int i = 0; i < 44; i++)
        _sys_errlist[i] = strerror(i);
}

EXPORT void *CDECL _lfind(const void *key, const void *base, unsigned *n, unsigned w,
                          int (CDECL *cmp)(const void *, const void *))
{
    for (unsigned i = 0; i < *n; i++)
        if (!cmp(key, (const char *)base + i * w))
            return (char *)base + i * w;
    return NULL;
}

EXPORT void *CDECL _lsearch(const void *key, void *base, unsigned *n, unsigned w,
                            int (CDECL *cmp)(const void *, const void *))
{
    void *p = _lfind(key, base, n, w, cmp);
    if (p)
        return p;
    p = (char *)base + *n * w;
    memcpy(p, key, w);
    (*n)++;
    return p;
}

/* the C locale is single-byte */
EXPORT int CDECL mblen(const char *s, size_t n) { return !s ? 0 : !n ? -1 : *s ? 1 : 0; }
EXPORT int CDECL isleadbyte(int c) { return 0; }
EXPORT int CDECL __iscsym(int c) { return isalnum(c) || c == '_'; }
EXPORT int CDECL __iscsymf(int c) { return isalpha(c) || c == '_'; }
EXPORT int CDECL __toascii(int c) { return c & 0x7F; }

/* _ctype: 257 entries (EOF first) of the C locale's classes: upper 1,
 * lower 2, digit 4, space 8, punct 10h, control 20h, blank 40h, hex 80h */
EXPORT u16 _ctype[257];
static void ctype_init(void)
{
    for (int c = 0; c < 256; c++) {
        u16 f = 0;
        if (c < 128) {
            if (c >= 'A' && c <= 'Z') f |= 1;
            if (c >= 'a' && c <= 'z') f |= 2;
            if (c >= '0' && c <= '9') f |= 4;
            if (c == ' ' || (c >= 9 && c <= 13)) f |= 8;
            if (c > 32 && c < 127 && !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
                f |= 0x10;
            if (c < 32 || c == 127) f |= 0x20;
            if (c == ' ') f |= 0x40;
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) f |= 0x80;
        }
        _ctype[c + 1] = f;
    }
}

/* _ismbb (bytes) and _ismbc (characters) in the single-byte code page:
 * no lead or trail bytes, no kana, the ASCII classes otherwise */
EXPORT int CDECL _ismbbalnum(unsigned c) { return c < 256 && isalnum((int)c); }
EXPORT int CDECL _ismbbalpha(unsigned c) { return c < 256 && isalpha((int)c); }
EXPORT int CDECL _ismbbgraph(unsigned c) { return c < 256 && isgraph((int)c); }
EXPORT int CDECL _ismbbprint(unsigned c) { return c < 256 && isprint((int)c); }
EXPORT int CDECL _ismbbpunct(unsigned c) { return c < 256 && ispunct((int)c); }
EXPORT int CDECL _ismbbkalnum(unsigned c) { return 0; }
EXPORT int CDECL _ismbbkana(unsigned c) { return 0; }
EXPORT int CDECL _ismbbkprint(unsigned c) { return 0; }
EXPORT int CDECL _ismbbkpunct(unsigned c) { return 0; }
EXPORT int CDECL _ismbbtrail(unsigned c) { return 0; }
EXPORT int CDECL _ismbcalnum(unsigned c) { return c < 256 && isalnum((int)c); }
EXPORT int CDECL _ismbcalpha(unsigned c) { return c < 256 && isalpha((int)c); }
EXPORT int CDECL _ismbcgraph(unsigned c) { return c < 256 && isgraph((int)c); }
EXPORT int CDECL _ismbcprint(unsigned c) { return c < 256 && isprint((int)c); }
EXPORT int CDECL _ismbcpunct(unsigned c) { return c < 256 && ispunct((int)c); }
EXPORT int CDECL _ismbclower(unsigned c) { return c < 256 && islower((int)c); }
EXPORT int CDECL _ismbcupper(unsigned c) { return c < 256 && isupper((int)c); }
EXPORT int CDECL _ismbcsymbol(unsigned c) { return 0; }
EXPORT int CDECL _ismbchira(unsigned c) { return 0; }
EXPORT int CDECL _ismbckata(unsigned c) { return 0; }
EXPORT int CDECL _ismbcl0(unsigned c) { return 0; }
EXPORT int CDECL _ismbcl1(unsigned c) { return 0; }
EXPORT int CDECL _ismbcl2(unsigned c) { return 0; }
EXPORT int CDECL _ismbclegal(unsigned c) { return 0; }
EXPORT int CDECL _ismbslead(const u8 *s, const u8 *p) { return 0; }
EXPORT int CDECL _ismbstrail(const u8 *s, const u8 *p) { return 0; }
EXPORT int CDECL _mbbtype(u8 c, int t) { return t == 1 ? -1 : 0; }     /* _MBC_ILLEGAL / _MBC_SINGLE */
EXPORT int CDECL _mbsbtype(const u8 *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!s[i])
            return -1;
    return 0;
}
EXPORT unsigned CDECL _mbbtombc(unsigned c) { return c; }
EXPORT unsigned CDECL _mbctombb(unsigned c) { return c; }
EXPORT unsigned CDECL _mbcjistojms(unsigned c) { return 0; }
EXPORT unsigned CDECL _mbcjmstojis(unsigned c) { return 0; }
EXPORT unsigned CDECL _mbctohira(unsigned c) { return c; }
EXPORT unsigned CDECL _mbctokata(unsigned c) { return c; }
EXPORT unsigned CDECL _mbctolower(unsigned c) { return c < 256 ? (unsigned)tolower((int)c) : c; }
EXPORT unsigned CDECL _mbctoupper(unsigned c) { return c < 256 ? (unsigned)toupper((int)c) : c; }
EXPORT u8 _mbcasemap[257];
EXPORT u8 *CDECL __p__mbcasemap(void) { return _mbcasemap; }
extern u8 _mbctype[257];
EXPORT u8 *CDECL __p__mbctype(void) { return _mbctype; }
EXPORT void CDECL _mbccpy(u8 *d, const u8 *s) { *d = *s; }
EXPORT u8 *CDECL _mbscpy(u8 *d, const u8 *s) { return (u8 *)strcpy((char *)d, (const char *)s); }
EXPORT u8 *CDECL _mbscat(u8 *d, const u8 *s) { return (u8 *)strcat((char *)d, (const char *)s); }
EXPORT u8 *CDECL _mbsdup(const u8 *s) { return (u8 *)_strdup((const char *)s); }
EXPORT int CDECL _mbscoll(const u8 *a, const u8 *b) { return strcmp((const char *)a, (const char *)b); }
EXPORT int CDECL _mbsicoll(const u8 *a, const u8 *b) { return _stricmp((const char *)a, (const char *)b); }
EXPORT int CDECL _mbsncmp(const u8 *a, const u8 *b, size_t n) { return strncmp((const char *)a, (const char *)b, n); }
EXPORT int CDECL _mbsnicmp(const u8 *a, const u8 *b, size_t n) { return _strnicmp((const char *)a, (const char *)b, n); }
EXPORT int CDECL _mbsncoll(const u8 *a, const u8 *b, size_t n) { return strncmp((const char *)a, (const char *)b, n); }
EXPORT int CDECL _mbsnicoll(const u8 *a, const u8 *b, size_t n) { return _strnicmp((const char *)a, (const char *)b, n); }
EXPORT int CDECL _mbsnbcoll(const u8 *a, const u8 *b, size_t n) { return strncmp((const char *)a, (const char *)b, n); }
EXPORT int CDECL _mbsnbicoll(const u8 *a, const u8 *b, size_t n) { return _strnicmp((const char *)a, (const char *)b, n); }
EXPORT u8 *CDECL _mbsncpy(u8 *d, const u8 *s, size_t n) { return (u8 *)strncpy((char *)d, (const char *)s, n); }
EXPORT u8 *CDECL _mbsnbcpy(u8 *d, const u8 *s, size_t n) { return (u8 *)strncpy((char *)d, (const char *)s, n); }
EXPORT u8 *CDECL _mbsncat(u8 *d, const u8 *s, size_t n)
{
    size_t l = strlen((char *)d), i;
    for (i = 0; i < n && s[i]; i++)
        d[l + i] = s[i];
    d[l + i] = 0;
    return d;
}
EXPORT u8 *CDECL _mbsnbcat(u8 *d, const u8 *s, size_t n) { return _mbsncat(d, s, n); }
EXPORT size_t CDECL _mbsnbcnt(const u8 *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i])
        i++;
    return i;
}
EXPORT size_t CDECL _mbsnccnt(const u8 *s, size_t n) { return _mbsnbcnt(s, n); }
EXPORT size_t CDECL _mbstrlen(const char *s) { return strlen(s); }
EXPORT unsigned CDECL _mbsnextc(const u8 *s) { return *s; }
EXPORT u8 *CDECL _mbsninc(const u8 *s, size_t n)
{
    if (!s)
        return NULL;
    return (u8 *)s + _mbsnbcnt(s, n);
}
EXPORT u8 *CDECL _mbsset(u8 *s, unsigned c)
{
    for (u8 *p = s; *p; p++)
        *p = (u8)c;
    return s;
}
EXPORT u8 *CDECL _mbsnset(u8 *s, unsigned c, size_t n) { return (u8 *)_strnset((char *)s, (int)c, n); }
EXPORT u8 *CDECL _mbsnbset(u8 *s, unsigned c, size_t n) { return (u8 *)_strnset((char *)s, (int)c, n); }
size_t CDECL strspn(const char *, const char *);
char *CDECL strtok(char *, const char *);
EXPORT u8 *CDECL _mbsspnp(const u8 *s, const u8 *set)
{
    s += strspn((const char *)s, (const char *)set);
    return *s ? (u8 *)s : NULL;
}
EXPORT u8 *CDECL _mbstok(u8 *s, const u8 *d) { return (u8 *)strtok((char *)s, (const char *)d); }

/* ------------------------------------------- data and accessors */

EXPORT u32 _amblksiz = 16;
EXPORT u32 *CDECL __p__amblksiz(void) { return &_amblksiz; }
EXPORT int _fileinfo;
EXPORT int *CDECL __p__fileinfo(void) { return &_fileinfo; }
extern unsigned _osver, _winver, _winmajor, _winminor;
EXPORT unsigned *CDECL __p__osver(void) { return &_osver; }
EXPORT unsigned *CDECL __p__winver(void) { return &_winver; }
EXPORT unsigned *CDECL __p__winmajor(void) { return &_winmajor; }
EXPORT unsigned *CDECL __p__winminor(void) { return &_winminor; }
EXPORT void *_aexit_rtn = (void *)_exit;
static void *xcptinfo[2];
EXPORT void **CDECL __pxcptinfoptrs(void) { return xcptinfo; }

/* the new handler (operator new calls it when malloc fails) and mode */
static void *new_handler;
static int new_mode;
void *crt_query_new_handler(void) { return new_handler; }
int crt_query_new_mode(void) { return new_mode; }
void *crt_set_new_handler(void *h)
{
    void *o = new_handler;
    new_handler = h;
    return o;
}
int crt_set_new_mode(int m)
{
    int o = new_mode;
    new_mode = m;
    return o;
}
/* _callnewh(size): 1 if the handler freed something (try again) */
extern void (CDECL *crt_std_new_handler)(void);
EXPORT int CDECL _callnewh(size_t n)
{
    int (CDECL *h)(size_t) = new_handler;
    if (h)
        return h(n);
    if (crt_std_new_handler) {          /* std::set_new_handler's: it frees or throws */
        crt_std_new_handler();
        return 1;
    }
    return 0;
}

void crt_more98_init(void)
{
    ctype_init();
    errlist_init();
    _tzset();
}

__asm__(".section .drectve\n\t"
        ".ascii \" -export:_CIasin -export:_CIsinh -export:_CIcosh -export:_CItanh\"\n\t"
        ".ascii \" -export:_adj_fdiv_m32 -export:_adj_fdiv_m64 -export:_adj_fdiv_m16i -export:_adj_fdiv_m32i\"\n\t"
        ".ascii \" -export:_adj_fdivr_m32 -export:_adj_fdivr_m64 -export:_adj_fdivr_m16i -export:_adj_fdivr_m32i\"\n\t"
        ".ascii \" -export:_adj_fdiv_r -export:_adj_fpatan -export:_adj_fprem -export:_adj_fprem1 -export:_adj_fptan\"\n\t"
        ".ascii \" -export:_safe_fdiv -export:_safe_fdivr -export:_safe_fprem -export:_safe_fprem1\"\n\t"
        ".ascii \" -export:system=crt_system\"\n\t"
        ".ascii \" -export:$I10_OUTPUT=crt_i10_output\"\n\t"
        ".ascii \" -export:\\\"?_query_new_handler@@YAP6AHI@ZXZ\\\"=crt_query_new_handler\"\n\t"
        ".ascii \" -export:\\\"?_query_new_mode@@YAHXZ\\\"=crt_query_new_mode\"\n\t"
        ".ascii \" -export:\\\"?_set_new_handler@@YAP6AHI@ZP6AHI@Z@Z\\\"=crt_set_new_handler\"\n\t"
        ".ascii \" -export:\\\"?_set_new_mode@@YAHH@Z\\\"=crt_set_new_mode\"\n\t"
        ".text");
