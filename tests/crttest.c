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

static int cmp(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int exited;
static void at_end(void) { exited = 1; }

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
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

    atexit(at_end);
    printf("CRTTEST: PASS\n");
    dbgcon("CRTTEST: PASS\r\n");
    return 0;
}
