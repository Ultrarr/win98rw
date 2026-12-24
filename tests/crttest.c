/* CRTTEST.EXE - an ordinary C program (MinGW, MSVCRT.DLL) for win98rw:
 * argv, printf formatting, malloc, files through stdio, sscanf, qsort,
 * strings, math, time, atexit. Prints "CRTTEST: PASS"; the exit code is
 * the number of the failed check. With /T the result line also goes to
 * the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <stdarg.h>
#include <errno.h>
#include <io.h>
#define TEST "CRTTEST"
#include "lib/crt.h"

static long filesize(const char *name)
{
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    long n = (long)GetFileSize(h, NULL);
    CloseHandle(h);
    return n;
}

static void fail_str(int n, const char *what, const char *got)
{
    char b[200];
    snprintf(b, sizeof b, "CRTTEST: FAIL %d: %s (got \"%s\")\r\n", n, what, got ? got : "");
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}

static void check_fmt(int n, const char *want, const char *fmt, ...)
{
    char b[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (strcmp(b, want))
        fail_str(n, want, b);
}

/* the Windows 98 MSVCRT names, looked up by name: MinGW's headers turn
 * some of them into newer names (_findfirst32...) that Win98 lacks */
static HMODULE crt;
static void *fn(int n, const char *name)
{
    void *p = (void *)GetProcAddress(crt, name);
    if (!p)
        fail_str(n, "export", name);
    return p;
}
#define F(n, type, name) ((type)fn(n, name))
struct fdata { unsigned attrib; long create, access, write; unsigned long size; char name[260]; };
struct stati64_ { unsigned dev; unsigned short ino, mode; short nlink, uid, gid; unsigned rdev;
                  long long size; long atime, mtime, ctime; };

/* the checks of the functions Windows 98's MSVCRT has beyond the basics */
static void more_checks(const char *self)
{
    char b[300], b2[300];
    crt = GetModuleHandleA("MSVCRT.DLL");
    if (!crt)
        fail_str(24, "MSVCRT.DLL handle", NULL);

    /* finding files */
    struct fdata fd;
    long h = F(24, long (*)(const char *, struct fdata *), "_findfirst")("C:\\*.*", &fd);
    if (h == -1)
        fail_str(24, "_findfirst C:\\*.*", NULL);
    int found = 0;
    do {
        if (!_stricmp(fd.name, "CRTTEST.EXE") && fd.size > 1000 && fd.write > 0)
            found = 1;
    } while (!F(24, int (*)(long, struct fdata *), "_findnext")(h, &fd));
    F(24, int (*)(long), "_findclose")(h);
    if (!found)
        fail_str(24, "_findfirst/_findnext CRTTEST.EXE", NULL);

    /* _dup gives a handle of its own: closing the first leaves the copy */
    FILE *f = fopen("CRTTEST.TM2", "w");
    int fd1 = _fileno(f), fd2 = _dup(fd1);
    fclose(f);
    if (fd2 < 0 || _write(fd2, "dup!", 4) != 4 || _close(fd2))
        fail_str(25, "_dup", NULL);
    int fd3 = _open("CRTTEST.TM2", 0x8000 /* _O_BINARY */);
    int fd4 = _open("CRTTEST.TMP", 0x8000 | 0x0301 /* creat, trunc, wronly */, 0x180);
    if (fd3 < 0 || fd4 < 0 || _dup2(fd3, fd4) || _read(fd4, b, 10) != 4 || memcmp(b, "dup!", 4))
        fail_str(26, "_dup2", NULL);
    long long (*lseeki64)(int, long long, int) = F(26, long long (*)(int, long long, int), "_lseeki64");
    struct stati64_ st;
    if (lseeki64(fd3, 0, 2) != 4 || F(26, int (*)(int, struct stati64_ *), "_fstati64")(fd3, &st) ||
        st.size != 4 || !(st.mode & 0x8000))
        fail_str(26, "_lseeki64/_fstati64", NULL);
    _close(fd3);
    _close(fd4);
    if (F(26, int (*)(const char *, struct stati64_ *), "_stati64")(self, &st) || st.size < 1000)
        fail_str(26, "_stati64", self);
    remove("CRTTEST.TM2");
    remove("CRTTEST.TMP");

    /* drives and paths */
    int drv = F(27, int (*)(void), "_getdrive")();
    char *(*getdcwd)(int, char *, int) = F(27, char *(*)(int, char *, int), "_getdcwd");
    if (drv != 3 || !getdcwd(0, b, sizeof b) || _strnicmp(b, "C:\\", 3) ||
        !(F(27, unsigned long (*)(void), "_getdrives")() & 4))
        fail_str(27, "_getdrive/_getdcwd/_getdrives", b);
    F(27, void (*)(char *, const char *, const char *, const char *, const char *), "_makepath")(
        b, "C", "\\dir", "name", "ext");
    if (strcmp(b, "C:\\dir\\name.ext"))
        fail_str(27, "_makepath", b);
    strcpy(b2, "CRXXXXXX");
    if (!F(27, char *(*)(char *), "_mktemp")(b2) || strchr(b2, 'X'))
        fail_str(27, "_mktemp", b2);

    /* number conversions */
    int dec, sign;
    char *e = F(28, char *(*)(double, int, int *, int *), "_ecvt")(3.14159, 3, &dec, &sign);
    if (strcmp(e, "314") || dec != 1 || sign)
        fail_str(28, "_ecvt", e);
    e = F(28, char *(*)(double, int, int *, int *), "_fcvt")(-1.5, 2, &dec, &sign);
    if (strcmp(e, "150") || dec != 1 || !sign)
        fail_str(28, "_fcvt", e);
    e = F(28, char *(*)(double, int, char *), "_gcvt")(0.25, 5, b);
    if (strcmp(b, "0.25"))
        fail_str(28, "_gcvt", b);

    /* math */
    struct { double x, y; } z = { 3, 4 };
    double (*cabs_)(typeof(z)) = F(29, double (*)(typeof(z)), "_cabs");
    if (fabs(cabs_(z) - 5) > 1e-12 || F(29, double (*)(double), "_chgsign")(2) != -2 ||
        F(29, double (*)(double), "_logb")(8) != 3 || F(29, double (*)(double, long), "_scalb")(1, 3) != 8 ||
        F(29, int (*)(double), "_fpclass")(1.0) != 0x100 || F(29, int (*)(double), "_fpclass")(-0.0) != 0x20 ||
        fabs(F(29, double (*)(double), "_j0")(0) - 1) > 1e-12 ||
        fabs(F(29, double (*)(double), "_j1")(1) - 0.44005058574) > 1e-9)
        fail_str(29, "_cabs/_chgsign/_logb/_scalb/_fpclass/_j0/_j1", NULL);

    /* strings */
    strcpy(b, "abcdef");
    if (F(30, void *(*)(void *, const void *, int, size_t), "_memccpy")(b2, b, 'c', 6) != b2 + 3 ||
        strcmp(F(30, char *(*)(char *, int, size_t), "_strnset")(b, 'x', 2), "xxcdef") ||
        F(30, size_t (*)(char *, const char *, size_t), "strxfrm")(b2, "abc", 10) != 3 || strcmp(b2, "abc") ||
        !F(30, int (*)(int), "_ismbblead") || F(30, int (*)(int), "_ismbblead")('A') ||
        strcmp(F(30, char **, "_sys_errlist")[2], strerror(2)) || *F(30, int *, "_sys_nerr") < 40)
        fail_str(30, "_memccpy/_strnset/strxfrm/_ismbblead/_sys_errlist", b);

    /* time */
    F(31, void (*)(char *), "_strdate")(b);
    F(31, void (*)(char *), "_strtime")(b2);
    if (strlen(b) != 8 || b[2] != '/' || strlen(b2) != 8 || b2[2] != ':')
        fail_str(31, "_strdate/_strtime", b);

    /* processes: CRTTEST runs itself and gets the child's exit code */
    long rc = F(32, long (*)(int, const char *, const char *, ...), "_spawnl")(0, self, "CRTTEST", "/CHILD", NULL);
    if (rc != 7)
        fail_str(32, "_spawnl _P_WAIT", NULL);
    if (F(32, int (*)(void), "_getpid")() != (int)GetCurrentProcessId())
        fail_str(32, "_getpid", NULL);
}

/* the wide calls and the C++ classes */
typedef unsigned short wch;
struct wfdata { unsigned attrib; long create, access, write; unsigned long size; wch name[260]; };
static void wide_cxx_checks(void)
{
    wch w[128];
    char b[128];
    typedef int (*wcmp_t)(const wch *, const wch *);
    if (F(33, wcmp_t, "_wcsicmp")(L"Hello", L"hELLO") || !F(33, wcmp_t, "_wcsicmp")(L"a", L"b") ||
        F(33, wch *(*)(const wch *, const wch *), "wcsstr")(L"abcdef", L"cd") == NULL ||
        F(33, size_t (*)(const wch *, const wch *), "wcscspn")(L"abc;d", L";") != 3)
        fail_str(33, "_wcsicmp/wcsstr/wcscspn", NULL);
    wch *(*itow)(int, wch *, int) = F(33, wch *(*)(int, wch *, int), "_itow");
    /* CRTDLL forwards the wide functions as well (RICHED20 uses them) */
    HMODULE old = LoadLibraryA("CRTDLL.DLL");
    if (!old || GetProcAddress(old, "_wcsicmp") != GetProcAddress(GetModuleHandleA("MSVCRT.DLL"), "_wcsicmp"))
        fail_str(33, "CRTDLL _wcsicmp", NULL);
    if (wcscmp(itow(-255, w, 10), L"-255") || wcscmp(itow(255, w, 16), L"ff"))
        fail_str(33, "_itow", NULL);
    wch *end;
    double d = F(33, double (*)(const wch *, wch **), "wcstod")(L"2.5e1xyz", &end);
    if (d != 25 || *end != 'x')
        fail_str(33, "wcstod", NULL);
    int i = 0;
    if (F(33, int (*)(const wch *, const wch *, ...), "swscanf")(L"42 w\x0436rd", L"%d %s", &i, w) != 2 ||
        i != 42 || wcscmp(w, L"w\x0436rd"))
        fail_str(33, "swscanf", NULL);
    wcscpy(w, L"a,b,,c");
    wch *(*tok)(wch *, const wch *) = F(33, wch *(*)(wch *, const wch *), "wcstok");
    if (wcscmp(tok(w, L","), L"a") || wcscmp(tok(NULL, L","), L"b") || wcscmp(tok(NULL, L","), L"c") || tok(NULL, L","))
        fail_str(33, "wcstok", NULL);

    /* a file through the wide calls */
    FILE *f = F(34, FILE *(*)(const wch *, const wch *), "_wfopen")(L"CRTTEST.TMW", L"w");
    if (!f)
        fail_str(34, "_wfopen", NULL);
    F(34, int (*)(FILE *, const wch *, ...), "fwprintf")(f, L"%d-%s-%hs\n", 7, L"wide", "narrow");
    F(34, int (*)(const wch *, FILE *), "fputws")(L"line2\n", f);
    fclose(f);
    f = fopen("CRTTEST.TMW", "r");
    if (!f || !fgets(b, sizeof b, f) || strcmp(b, "7-wide-narrow\n"))
        fail_str(34, "fwprintf", b);
    if (!F(34, wch *(*)(wch *, int, FILE *), "fgetws")(w, 64, f) || wcscmp(w, L"line2\n"))
        fail_str(34, "fgetws", NULL);
    fclose(f);
    struct wfdata fd;
    long h = F(34, long (*)(const wch *, struct wfdata *), "_wfindfirst")(L"CRTTEST.TM?", &fd);
    if (h == -1 || _wcsicmp(fd.name, L"CRTTEST.TMW") || fd.size < 15)
        fail_str(34, "_wfindfirst", NULL);
    F(34, int (*)(long), "_findclose")(h);
    if (F(34, int (*)(const wch *), "_wremove")(L"CRTTEST.TMW"))
        fail_str(34, "_wremove", NULL);

    /* environment and arguments */
    int ac;
    wch **av, **ev;
    F(35, int (*)(int *, wch ***, wch ***, int, void *), "__wgetmainargs")(&ac, &av, &ev, 0, &i);
    wch *path = F(35, wch *(*)(const wch *), "_wgetenv")(L"PATH");
    if (ac < 1 || !av[0] || !ev || !path || !F(35, wch **, "_wpgmptr")[0])
        fail_str(35, "__wgetmainargs/_wgetenv", NULL);
    F(35, int (*)(const wch *), "_wputenv")(L"CRTW=1\x0436");
    path = F(35, wch *(*)(const wch *), "_wgetenv")(L"CRTW");
    if (!path || wcscmp(path, L"1\x0436") || !getenv("CRTW"))
        fail_str(35, "_wputenv", NULL);

    /* C++: the classes' vftables carry RTTI, type_info names them */
    typedef struct { void *vft; void *undecorated; char name[1]; } tdesc;
    typedef struct { unsigned sig, off, cdoff; tdesc *type; } locator;
    const void **vft = F(36, const void **, "??_7bad_cast@@6B@");
    const locator *col = vft[-1];
    if (!col || strcmp(col->type->name, ".?AVbad_cast@@"))
        fail_str(36, "bad_cast vftable RTTI", NULL);
    const char *(__thiscall *tname)(void *) = F(36, const char *(__thiscall *)(void *), "?name@type_info@@QBEPBDXZ");
    const char *n = tname(col->type);
    if (strcmp(n, "class bad_cast"))
        fail_str(36, "type_info::name", n);
    struct { void **vft; const char *what; int own; } e;
    const char *msg = "cast!";
    F(36, void *(__thiscall *)(void *, const char *const *), "??0bad_cast@@QAE@ABQBD@Z")(&e, &msg);
    const char *(__thiscall *what)(void *) = (const char *(__thiscall *)(void *))e.vft[1];
    if ((const void **)e.vft != vft || strcmp(what(&e), "cast!"))
        fail_str(36, "bad_cast", NULL);
    ((void *(__thiscall *)(void *, unsigned))e.vft[0])(&e, 0);
    char *u = F(36, char *(*)(char *, const char *, int, void *, void *, unsigned short), "__unDName")(
        b, "?Run@Engine@game@@QAEXH@Z", sizeof b, NULL, NULL, 0);
    if (!u || strcmp(b, "game::Engine::Run"))
        fail_str(36, "__unDName", b);
}

static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int exited;
static void at_end(void) { exited = 1; }

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
        if (!strcmp(argv[i], "/CHILD"))
            return 7;
    }
    printf("CRTTEST: C runtime program running, argc %d\n", argc);
    if (argc < 1 || !strstr(argv[0], "CRTTEST"))
        fail_str(1, "argv[0]", argv[0]);

    check_fmt(2, "42 -7 ff 0X1F 017", "%d %i %x %#X %#o", 42, -7, 255, 31, 15);
    check_fmt(3, "[   12] [12   ] [00012] [+5]", "[%5d] [%-5d] [%05d] [%+d]", 12, 12, 12, 5);
    check_fmt(4, "3.14 2.718282 1.500000e+03 0.0001", "%.2f %f %e %g", 3.14159, 2.7182818, 1500.0, 0.0001);
    check_fmt(5, "hello|  abc|ab", "%s|%5s|%.2s", "hello", "abc", "abc");
    check_fmt(6, "12345678901 -1", "%I64d %lld", 12345678901LL, -1LL);
    check_fmt(7, "1e+10 123.456 100", "%g %g %g", 1e10, 123.456, 100.0);

    char *p = malloc(1 << 20);
    if (!p)
        fail_str(8, "malloc 1 MiB", NULL);
    memset(p, 0x5A, 1 << 20);
    p = realloc(p, 2 << 20);
    if (!p || p[(1 << 20) - 1] != 0x5A)
        fail_str(9, "realloc", NULL);
    free(p);
    int *z = calloc(1000, sizeof(int));
    if (!z || z[999])
        fail_str(10, "calloc", NULL);
    free(z);

    FILE *f = fopen("CRTTEST.TMP", "w");
    if (!f)
        fail_str(11, "fopen w", strerror(errno));
    for (int i = 0; i < 100; i++)
        fprintf(f, "line %d %.1f\n", i, i / 2.0);
    fclose(f);
    f = fopen("CRTTEST.TMP", "r");
    if (!f)
        fail_str(12, "fopen r", NULL);
    char line[64];
    int count = 0, n;
    double d;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "line %d %lf", &n, &d) != 2 || n != count || d != count / 2.0)
            fail_str(13, "fgets/sscanf", line);
        count++;
    }
    fclose(f);
    if (count != 100)
        fail_str(14, "line count", NULL);
    f = fopen("CRTTEST.TMP", "rb");
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (size < 1000)
        fail_str(15, "binary size (CR LF)", NULL);
    if (remove("CRTTEST.TMP") || fopen("CRTTEST.TMP", "r"))
        fail_str(16, "remove", NULL);

    /* unbuffered: every call's text is in the file when it returns, longer
     * than any buffer of ours too, with the line ends translated */
    f = fopen("CRTTEST.TMP", "w");
    if (!f || setvbuf(f, NULL, _IONBF, 0))
        fail_str(37, "setvbuf", NULL);
    if (fprintf(f, "%d\n%0600d\n", 12, 7) != 604 || filesize("CRTTEST.TMP") != 606 ||
        fputs("ab\n", f) < 0 || filesize("CRTTEST.TMP") != 610 ||
        fwrite("cd\nef", 1, 5, f) != 5 || filesize("CRTTEST.TMP") != 616 ||
        fputc('g', f) != 'g' || filesize("CRTTEST.TMP") != 617 || ferror(f))
        fail_str(37, "unbuffered stream", NULL);
    fclose(f);
    f = fopen("CRTTEST.TMP", "r");
    if (fputs("x", f) >= 0 || !ferror(f))
        fail_str(37, "fputs to a stream open for reading", NULL);
    fclose(f);
    remove("CRTTEST.TMP");

    int arr[] = { 5, 3, 9, 1, 7, 2, 8 };
    qsort(arr, 7, sizeof(int), cmp);
    for (int i = 1; i < 7; i++)
        if (arr[i - 1] > arr[i])
            fail_str(17, "qsort", NULL);

    char s[64] = "Hello, World";
    if (strlen(s) != 12 || strcmp(strchr(s, 'W'), "World") || toupper('q') != 'Q' || atoi("-123") != -123 ||
        strtol("0x1F", NULL, 16) != 31 || strtoul("777", NULL, 8) != 511)
        fail_str(18, "strings", s);
    char *tok = strtok(s, ", ");
    if (!tok || strcmp(tok, "Hello") || strcmp(strtok(NULL, ", "), "World"))
        fail_str(19, "strtok", NULL);

    if (fabs(sqrt(2.0) - 1.41421356) > 1e-6 || fabs(sin(0.5) - 0.47942554) > 1e-6 ||
        fabs(pow(2.0, 10.0) - 1024) > 1e-9 || fabs(exp(1.0) - 2.71828183) > 1e-6 ||
        floor(-2.5) != -3 || ceil(2.1) != 3 || fabs(atan2(1, 1) - 0.78539816) > 1e-6 ||
        fabs(log10(1000.0) - 3) > 1e-9 || fabs(fmod(7.5, 2) - 1.5) > 1e-9)
        fail_str(20, "math", NULL);
    if (fabs(strtod("1.25e2", NULL) - 125) > 1e-9 || fabs(atof("-0.5") + 0.5) > 1e-12)
        fail_str(21, "strtod", NULL);

    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (!tm || tm->tm_year < 80)
        fail_str(22, "time", NULL);
    /* strftime as Windows 98 SE's (the zone aside, which has no name here) */
    static const struct { struct tm t; const char *fmt, *want; } tf[] = {
        { { 7, 5, 3, 24, 11, 126, 4, 357, 0 }, "%a %A %b %B %I %p %j %U %W %w %y %Y %%",
          "Thu Thursday Dec December 03 AM 358 51 51 4 26 2026 %" },
        { { 7, 5, 3, 24, 11, 126, 4, 357, 0 }, "%c|%x|%X", "12/24/26 03:05:07|12/24/26|03:05:07" },
        { { 59, 59, 12, 1, 0, 99, 5, 0, 0 }, "%#c|%#x|%#d %#m %#j %#I %p %U", "Friday, January 01, 1999 12:59:59|Friday, January 01, 1999|1 1 1 12 PM 00" },
        { { 0, 0, 0, 3, 0, 100, 1, 2, 0 }, "%I %p %U %#W %#y %Qa%", "12 AM 01 1 0 a" },
    };
    char tb[80];
    for (unsigned i = 0; i < sizeof tf / sizeof *tf; i++) {
        size_t n = strftime(tb, sizeof tb, tf[i].fmt, &tf[i].t);
        if (strcmp(tb, tf[i].want) || n != strlen(tb))
            fail_str(22, "strftime", tb);
    }
    if (strftime(tb, 10, "ab%Y%mcd", &tf[0].t) != 0 || strftime(tb, 11, "ab%Y%mcd", &tf[0].t) != 10)
        fail_str(22, "strftime at the end of the buffer", tb);
    if (!getenv("PATH") && !getenv("BLASTER"))
        fail_str(23, "getenv", NULL);

    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, sizeof self);
    more_checks(self);
    wide_cxx_checks();

    atexit(at_end);
    printf("CRTTEST: PASS\n");
    dbgcon("CRTTEST: PASS\r\n");
    return 0;
}
