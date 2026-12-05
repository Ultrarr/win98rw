/* The C library FreeType uses in W98TTF.DLL (instead of
 * freetype/config/ftstdlib.h): our own functions (ttlibc.c and
 * w32/lib/mini.c), no files and no malloc (ttf.c gives FreeType its
 * memory and streams).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98FTLIB_H
#define W98FTLIB_H
#include <stddef.h>
#include <limits.h>
#include <stdarg.h>
#define ft_ptrdiff_t  ptrdiff_t
#define FT_CHAR_BIT    CHAR_BIT
#define FT_USHORT_MAX  USHRT_MAX
#define FT_INT_MAX     INT_MAX
#define FT_INT_MIN     INT_MIN
#define FT_UINT_MAX    UINT_MAX
#define FT_LONG_MIN    LONG_MIN
#define FT_LONG_MAX    LONG_MAX
#define FT_ULONG_MAX   ULONG_MAX
#define FT_LLONG_MAX   LLONG_MAX
#define FT_LLONG_MIN   LLONG_MIN
#define FT_ULLONG_MAX  ULLONG_MAX

void *memchr(const void *s, int c, size_t n);
int memcmp(const void *a, const void *b, unsigned n);
void *memcpy(void *d, const void *s, unsigned n);
void *memmove(void *d, const void *s, unsigned n);
void *memset(void *d, int c, unsigned n);
char *strcat(char *d, const char *s);
int strcmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);
unsigned strlen(const char *s);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy(char *d, const char *s, size_t n);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
void qsort(void *b, size_t n, size_t sz, int (*cmp)(const void *, const void *));
long strtol(const char *s, char **end, int base);

#define ft_memchr   memchr
#define ft_memcmp   memcmp
#define ft_memcpy   memcpy
#define ft_memmove  memmove
#define ft_memset   memset
#define ft_strcat   strcat
#define ft_strcmp   strcmp
#define ft_strcpy   strcpy
#define ft_strlen   strlen
#define ft_strncmp  strncmp
#define ft_strncpy  strncpy
#define ft_strrchr  strrchr
#define ft_strstr   strstr
#define ft_qsort    qsort
#define ft_strtol   strtol
#define ft_getenv(n)  ((char *)0)

/* GCC's own setjmp (five words): ft_longjmp is never called from the
 * function that did the ft_setjmp, as __builtin_longjmp wants */
typedef void *w98_jmp_buf[5];
#define ft_jmp_buf     w98_jmp_buf
#define ft_setjmp(b)   __builtin_setjmp((void **)&(b))
#define ft_longjmp(b, v) __builtin_longjmp((void **)&(b), 1)
#endif
