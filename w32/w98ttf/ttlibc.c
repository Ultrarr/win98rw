/* The C library functions FreeType needs in W98TTF.DLL that
 * w32/lib/mini.c does not have.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>

void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = s;
    for (; n; n--, p++)
        if (*p == (unsigned char)c)
            return (void *)p;
    return NULL;
}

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

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

char *strcat(char *d, const char *s)
{
    char *r = d;
    while (*d)
        d++;
    strcpy(d, s);
    return r;
}

char *strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    for (; n && *s; n--)
        *d++ = *s++;
    for (; n; n--)
        *d++ = 0;
    return r;
}

char *strrchr(const char *s, int c)
{
    const char *r = NULL;
    do
        if (*s == (char)c)
            r = s;
    while (*s++);
    return (char *)r;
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

long strtol(const char *s, char **end, int base)
{
    long v = 0;
    int neg = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    if ((!base || base == 16) && s[0] == '0' && (s[1] | 32) == 'x')
        s += 2, base = 16;
    if (!base)
        base = *s == '0' ? 8 : 10;
    for (;; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'z' ? (*s | 32) - 'a' + 10 : 99;
        if (d >= base)
            break;
        v = v * base + d;
    }
    if (end)
        *end = (char *)s;
    return neg ? -v : v;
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
