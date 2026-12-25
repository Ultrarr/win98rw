/* Small helpers shared by our USER32 and GDI32 (each links its own copy):
 * memory and string functions, and lists of rectangles for clipping.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MINI_H
#define MINI_H
#include <windows.h>
#include "dyntab.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed short s16;
typedef unsigned long long u64;
typedef signed long long s64;

#define EXPORT __declspec(dllexport)

/* What runs at the end of every process, whether it used the DLL or not,
 * is kept together, after the rest of the code: after a cold start that is
 * one read of the disk, not one for each function. The export KERNEL32
 * calls comes first (PROCESS_END_ENTRY), since KERNEL32 brings in the
 * PROCESS_END_PAGES pages from there on ahead (proc.c, end_ahead): 4 KiB
 * in all fit there wherever it begins. The same for what every destroyed
 * window goes through in the other files. */
#define PROCESS_END_ENTRY __attribute__((noinline, section(".text$end_a")))
#define PROCESS_END __attribute__((noinline, section(".text$end_m")))

/* What paints a frame with a title, and only that: USER32 brings it in
 * before the program's first such window (frame_ahead). In between nobody
 * else can run, and the desktop, which has no title, has not used it. A
 * function that the frame's painting calls outside of wnd.c belongs here,
 * too. FRAME_ENTRY comes first, frame_end of wnd.c is behind the last.
 * GDI32 has the same for what USER32 alone asks it for then, and the text
 * metrics: at most 4 KiB, as FRAME_GDI_PAGES of wnd.c are read. */
#define FRAME_ENTRY __attribute__((noinline, section(".text$fr_a")))
#define FRAME_CODE __attribute__((noinline, section(".text$fr_m")))
#define FRAME_LAST __attribute__((noinline, section(".text$fr_z")))

void *memcpy(void *d, const void *s, unsigned n);
void *memset(void *d, int c, unsigned n);
void *memmove(void *d, const void *s, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);
unsigned strlen(const char *s);
char *strncpy_(char *d, const char *s, unsigned n);     /* always ends with 0 */
int stricmp_(const char *a, const char *b);
int strcmp_(const char *a, const char *b);
int snprintf_(char *b, unsigned n, const char *fmt, ...);
int vsnprintf_(char *b, unsigned n, const char *fmt, __builtin_va_list ap);
void *mem_heap(void);
void *mem_alloc(unsigned n);                            /* zeroed; from the shared heap in a shared DLL */
void *mem_alloc_raw(unsigned n);                        /* the same, not zeroed */
void mem_free(void *p);
int dyntab_grow(struct dyntab *t, unsigned n);          /* room for n entries; 0: not possible */
void dbgout(const char *fmt, ...);                      /* QEMU debug console */

/* the name after the last \, / or : of a path */
static inline const char *path_base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}
/* the value of a hexadecimal digit, -1 for anything else */
static inline int hexval(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
/* a string of plain characters as a wide one, cut to n with its 0 */
static inline void wide_ascii(WCHAR *d, const char *s, unsigned n)
{
    unsigned i = 0;
    for (; s[i] && i + 1 < n; i++)
        d[i] = (WCHAR)(u8)s[i];
    d[i] = 0;
}
/* characters of a wide string (NULL: 0) */
static inline unsigned wlen(const WCHAR *s)
{
    unsigned n = 0;
    while (s && s[n])
        n++;
    return n;
}

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iabs(int a) { return a < 0 ? -a : a; }

/* rectangles: right and bottom are exclusive, as in Windows */
static inline __attribute__((always_inline)) int rc_empty(const RECT *r) { return r->left >= r->right || r->top >= r->bottom; }
/* d = a & b; 0 (and d all zero) if that is empty. Inline: every fill and
 * every clip test goes through it. */
static inline int rc_and(RECT *d, const RECT *a, const RECT *b)
{
    int l = a->left > b->left ? a->left : b->left, t = a->top > b->top ? a->top : b->top;
    int r = a->right < b->right ? a->right : b->right, bt = a->bottom < b->bottom ? a->bottom : b->bottom;
    if (l >= r || t >= bt) {
        d->left = d->top = d->right = d->bottom = 0;
        return 0;
    }
    d->left = l; d->top = t; d->right = r; d->bottom = bt;
    return 1;
}
void rc_union(RECT *d, const RECT *a, const RECT *b);
static inline void rc_set(RECT *r, int l, int t, int ri, int b) { r->left = l; r->top = t; r->right = ri; r->bottom = b; }
static inline void rc_off(RECT *r, int dx, int dy) { r->left += dx; r->right += dx; r->top += dy; r->bottom += dy; }
/* two rectangles that are not empty overlap */
static inline __attribute__((always_inline)) int rc_meet(const RECT *a, const RECT *b) { return a->left < b->right && b->left < a->right && a->top < b->bottom && b->top < a->bottom; }
static inline int rc_in(const RECT *r, int x, int y) { return x >= r->left && x < r->right && y >= r->top && y < r->bottom; }

/* a set of non-overlapping rectangles */
#define RL_MAX 96
extern unsigned rl_lost;                 /* counts the times that was not enough: a list then has more than it should */
struct rl {
    int n;
    RECT r[RL_MAX];
};
/* d = s: only the rectangles in use, not all RL_MAX of them */
static inline void rl_copy(struct rl *d, const struct rl *s)
{
    d->n = s->n;
    memcpy(d->r, s->r, (unsigned)s->n * sizeof(RECT));
}
void rl_set(struct rl *l, const RECT *r);               /* one rectangle (or none) */
void rl_and(struct rl *l, const RECT *r);               /* clip to r */
void rl_sub(struct rl *l, const RECT *r);               /* cut r out */
void rl_merge(struct rl *l, int first);
void rl_and_rl(struct rl *l, const struct rl *m);
void rl_add(struct rl *l, const struct rl *m);          /* union */
void rl_off(struct rl *l, int dx, int dy);
void rl_box(const struct rl *l, RECT *box);
int rl_hit(const struct rl *l, int x, int y);
#endif
