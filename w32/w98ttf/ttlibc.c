/* The C library functions FreeType needs in W98TTF.DLL that
 * w32/lib/mini.c does not have.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++)
        if (*a != *b || !*a)
            return (unsigned char)*a - (unsigned char)*b;
    return 0;
}

char *strstr(const char *h, const char *n)
{
    if (!*n)
        return (char *)h;
    for (; *h; h++) {
        const char *a = h, *b = n;
        while (*a && *a == *b)
            a++, b++;
        if (!*b)
            return (char *)h;
    }
    return NULL;
}

/* a shell sort: FreeType sorts a few short tables */
void qsort(void *b, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    unsigned char *a = b, t;
    for (size_t gap = n / 2; gap; gap /= 2)
        for (size_t i = gap; i < n; i++)
            for (size_t j = i; j >= gap && cmp(a + (j - gap) * sz, a + j * sz) > 0; j -= gap)
                for (size_t k = 0; k < sz; k++) {
                    t = a[(j - gap) * sz + k];
                    a[(j - gap) * sz + k] = a[j * sz + k];
                    a[j * sz + k] = t;
                }
}
