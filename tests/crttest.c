/* CRTTEST.EXE - an ordinary C program (MinGW, MSVCRT.DLL) for win98rw:
 * argv, printf formatting, malloc, files through stdio, sscanf, qsort,
 * strings, math, time, atexit. Prints "CRTTEST: PASS"; the exit code is
 * the number of the failed check. With /T the result line also goes to
 * the QEMU debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <stdarg.h>
#include <errno.h>
#include <windows.h>
#include <io.h>

static int testmode;

static void dbgcon(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what, const char *got)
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
        fail(n, want, b);
}

/* the Windows 98 MSVCRT names, looked up by name: MinGW's headers turn
 * some of them into newer names (_findfirst32...) that Win98 lacks */
static HMODULE crt;
static void *fn(int n, const char *name)
{
    void *p = (void *)GetProcAddress(crt, name);
    if (!p)
        fail(n, "export", name);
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
        fail(24, "MSVCRT.DLL handle", NULL);

    /* finding files */
    struct fdata fd;
    long h = F(24, long (*)(const char *, struct fdata *), "_findfirst")("C:\\*.*", &fd);
    if (h == -1)
        fail(24, "_findfirst C:\\*.*", NULL);
    int found = 0, n = 0;
    do {
        n++;
        if (!_stricmp(fd.name, "CRTTEST.EXE") && fd.size > 1000 && fd.write > 0)
            found = 1;
    } while (!F(24, int (*)(long, struct fdata *), "_findnext")(h, &fd));
    F(24, int (*)(long), "_findclose")(h);
    if (!found)
        fail(24, "_findfirst/_findnext CRTTEST.EXE", NULL);

    /* _dup gives a handle of its own: closing the first leaves the copy */
    FILE *f = fopen("CRTTEST.TM2", "w");
    int fd1 = _fileno(f), fd2 = _dup(fd1);
    fclose(f);
    if (fd2 < 0 || _write(fd2, "dup!", 4) != 4 || _close(fd2))
        fail(25, "_dup", NULL);
    int fd3 = _open("CRTTEST.TM2", 0x8000 /* _O_BINARY */);
    int fd4 = _open("CRTTEST.TMP", 0x8000 | 0x0301 /* creat, trunc, wronly */, 0x180);
    if (fd3 < 0 || fd4 < 0 || _dup2(fd3, fd4) || _read(fd4, b, 10) != 4 || memcmp(b, "dup!", 4))
        fail(26, "_dup2", NULL);
    long long (*lseeki64)(int, long long, int) = F(26, long long (*)(int, long long, int), "_lseeki64");
    struct stati64_ st;
    if (lseeki64(fd3, 0, 2) != 4 || F(26, int (*)(int, struct stati64_ *), "_fstati64")(fd3, &st) ||
        st.size != 4 || !(st.mode & 0x8000))
        fail(26, "_lseeki64/_fstati64", NULL);
    _close(fd3);
    _close(fd4);
    if (F(26, int (*)(const char *, struct stati64_ *), "_stati64")(self, &st) || st.size < 1000)
        fail(26, "_stati64", self);
    remove("CRTTEST.TM2");
    remove("CRTTEST.TMP");

    /* drives and paths */
    int drv = F(27, int (*)(void), "_getdrive")();
    char *(*getdcwd)(int, char *, int) = F(27, char *(*)(int, char *, int), "_getdcwd");
    if (drv != 3 || !getdcwd(0, b, sizeof b) || _strnicmp(b, "C:\\", 3) ||
        !(F(27, unsigned long (*)(void), "_getdrives")() & 4))
        fail(27, "_getdrive/_getdcwd/_getdrives", b);
    F(27, void (*)(char *, const char *, const char *, const char *, const char *), "_makepath")(
        b, "C", "\\dir", "name", "ext");
    if (strcmp(b, "C:\\dir\\name.ext"))
        fail(27, "_makepath", b);
    strcpy(b2, "CRXXXXXX");
    if (!F(27, char *(*)(char *), "_mktemp")(b2) || strchr(b2, 'X'))
        fail(27, "_mktemp", b2);

    /* number conversions */
    int dec, sign;
    char *e = F(28, char *(*)(double, int, int *, int *), "_ecvt")(3.14159, 3, &dec, &sign);
    if (strcmp(e, "314") || dec != 1 || sign)
        fail(28, "_ecvt", e);
    e = F(28, char *(*)(double, int, int *, int *), "_fcvt")(-1.5, 2, &dec, &sign);
    if (strcmp(e, "150") || dec != 1 || !sign)
        fail(28, "_fcvt", e);
    e = F(28, char *(*)(double, int, char *), "_gcvt")(0.25, 5, b);
    if (strcmp(b, "0.25"))
        fail(28, "_gcvt", b);

    /* math */
    struct { double x, y; } z = { 3, 4 };
    double (*cabs_)(typeof(z)) = F(29, double (*)(typeof(z)), "_cabs");
    if (fabs(cabs_(z) - 5) > 1e-12 || F(29, double (*)(double), "_chgsign")(2) != -2 ||
        F(29, double (*)(double), "_logb")(8) != 3 || F(29, double (*)(double, long), "_scalb")(1, 3) != 8 ||
        F(29, int (*)(double), "_fpclass")(1.0) != 0x100 || F(29, int (*)(double), "_fpclass")(-0.0) != 0x20 ||
        fabs(F(29, double (*)(double), "_j0")(0) - 1) > 1e-12 ||
        fabs(F(29, double (*)(double), "_j1")(1) - 0.44005058574) > 1e-9)
        fail(29, "_cabs/_chgsign/_logb/_scalb/_fpclass/_j0/_j1", NULL);

    /* strings */
    strcpy(b, "abcdef");
    if (F(30, void *(*)(void *, const void *, int, size_t), "_memccpy")(b2, b, 'c', 6) != b2 + 3 ||
        strcmp(F(30, char *(*)(char *, int, size_t), "_strnset")(b, 'x', 2), "xxcdef") ||
        F(30, size_t (*)(char *, const char *, size_t), "strxfrm")(b2, "abc", 10) != 3 || strcmp(b2, "abc") ||
        !F(30, int (*)(int), "_ismbblead") || F(30, int (*)(int), "_ismbblead")('A') ||
        strcmp(F(30, char **, "_sys_errlist")[2], strerror(2)) || *F(30, int *, "_sys_nerr") < 40)
        fail(30, "_memccpy/_strnset/strxfrm/_ismbblead/_sys_errlist", b);

    /* time */
    F(31, void (*)(char *), "_strdate")(b);
    F(31, void (*)(char *), "_strtime")(b2);
    if (strlen(b) != 8 || b[2] != '/' || strlen(b2) != 8 || b2[2] != ':')
        fail(31, "_strdate/_strtime", b);

    /* processes: CRTTEST runs itself and gets the child's exit code */
    long rc = F(32, long (*)(int, const char *, const char *, ...), "_spawnl")(0, self, "CRTTEST", "/CHILD", NULL);
    if (rc != 7)
        fail(32, "_spawnl _P_WAIT", NULL);
    if (F(32, int (*)(void), "_getpid")() != (int)GetCurrentProcessId())
        fail(32, "_getpid", NULL);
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
        fail(1, "argv[0]", argv[0]);

    check_fmt(2, "42 -7 ff 0X1F 017", "%d %i %x %#X %#o", 42, -7, 255, 31, 15);
    check_fmt(3, "[   12] [12   ] [00012] [+5]", "[%5d] [%-5d] [%05d] [%+d]", 12, 12, 12, 5);
    check_fmt(4, "3.14 2.718282 1.500000e+03 0.0001", "%.2f %f %e %g", 3.14159, 2.7182818, 1500.0, 0.0001);
    check_fmt(5, "hello|  abc|ab", "%s|%5s|%.2s", "hello", "abc", "abc");
    check_fmt(6, "12345678901 -1", "%I64d %lld", 12345678901LL, -1LL);
    check_fmt(7, "1e+10 123.456 100", "%g %g %g", 1e10, 123.456, 100.0);

    char *p = malloc(1 << 20);
    if (!p)
        fail(8, "malloc 1 MiB", NULL);
    memset(p, 0x5A, 1 << 20);
    p = realloc(p, 2 << 20);
    if (!p || p[(1 << 20) - 1] != 0x5A)
        fail(9, "realloc", NULL);
    free(p);
    int *z = calloc(1000, sizeof(int));
    if (!z || z[999])
        fail(10, "calloc", NULL);
    free(z);

    FILE *f = fopen("CRTTEST.TMP", "w");
    if (!f)
        fail(11, "fopen w", strerror(errno));
    for (int i = 0; i < 100; i++)
        fprintf(f, "line %d %.1f\n", i, i / 2.0);
    fclose(f);
    f = fopen("CRTTEST.TMP", "r");
    if (!f)
        fail(12, "fopen r", NULL);
    char line[64];
    int count = 0, n;
    double d;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "line %d %lf", &n, &d) != 2 || n != count || d != count / 2.0)
            fail(13, "fgets/sscanf", line);
        count++;
    }
    fclose(f);
    if (count != 100)
        fail(14, "line count", NULL);
    f = fopen("CRTTEST.TMP", "rb");
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (size < 1000)
        fail(15, "binary size (CR LF)", NULL);
    if (remove("CRTTEST.TMP") || fopen("CRTTEST.TMP", "r"))
        fail(16, "remove", NULL);

    int arr[] = { 5, 3, 9, 1, 7, 2, 8 };
    qsort(arr, 7, sizeof(int), cmp);
    for (int i = 1; i < 7; i++)
        if (arr[i - 1] > arr[i])
            fail(17, "qsort", NULL);

    char s[64] = "Hello, World";
    if (strlen(s) != 12 || strcmp(strchr(s, 'W'), "World") || toupper('q') != 'Q' || atoi("-123") != -123 ||
        strtol("0x1F", NULL, 16) != 31 || strtoul("777", NULL, 8) != 511)
        fail(18, "strings", s);
    char *tok = strtok(s, ", ");
    if (!tok || strcmp(tok, "Hello") || strcmp(strtok(NULL, ", "), "World"))
        fail(19, "strtok", NULL);

    if (fabs(sqrt(2.0) - 1.41421356) > 1e-6 || fabs(sin(0.5) - 0.47942554) > 1e-6 ||
        fabs(pow(2.0, 10.0) - 1024) > 1e-9 || fabs(exp(1.0) - 2.71828183) > 1e-6 ||
        floor(-2.5) != -3 || ceil(2.1) != 3 || fabs(atan2(1, 1) - 0.78539816) > 1e-6 ||
        fabs(log10(1000.0) - 3) > 1e-9 || fabs(fmod(7.5, 2) - 1.5) > 1e-9)
        fail(20, "math", NULL);
    if (fabs(strtod("1.25e2", NULL) - 125) > 1e-9 || fabs(atof("-0.5") + 0.5) > 1e-12)
        fail(21, "strtod", NULL);

    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (!tm || tm->tm_year < 80)
        fail(22, "time", NULL);
    if (!getenv("PATH") && !getenv("BLASTER"))
        fail(23, "getenv", NULL);

    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, sizeof self);
    more_checks(self);

    atexit(at_end);
    printf("CRTTEST: PASS\n");
    dbgcon("CRTTEST: PASS\r\n");
    return 0;
}
