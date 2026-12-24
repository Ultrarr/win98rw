#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }
int fdatasync(int fd)
{
    static int (*real)(int);
    if (!real) real = (int (*)(int))dlsym(RTLD_NEXT, "fdatasync");
    double a = now();
    int k = real(fd);
    double b = now();
    FILE *f = fopen(getenv("SHIM_LOG"), "a");
    if (f) { fprintf(f, "%.3f %.1f\n", a, (b - a) * 1000); fclose(f); }
    return k;
}
