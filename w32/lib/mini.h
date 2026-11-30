/* Small helpers shared by our USER32 and GDI32 (each links its own copy):
 * memory and string functions, and lists of rectangles for clipping.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MINI_H
#define MINI_H
#include <windows.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed short s16;
typedef unsigned long long u64;
typedef signed long long s64;

#define EXPORT __declspec(dllexport)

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
void *mem_alloc(unsigned n);                            /* zeroed, process heap */
void mem_free(void *p);
void dbgout(const char *fmt, ...);                      /* QEMU debug console */

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iabs(int a) { return a < 0 ? -a : a; }

/* rectangles: right and bottom are exclusive, as in Windows */
static inline int rc_empty(const RECT *r) { return r->left >= r->right || r->top >= r->bottom; }
int rc_and(RECT *d, const RECT *a, const RECT *b);      /* 0 if empty */
void rc_union(RECT *d, const RECT *a, const RECT *b);
static inline void rc_set(RECT *r, int l, int t, int ri, int b) { r->left = l; r->top = t; r->right = ri; r->bottom = b; }
static inline void rc_off(RECT *r, int dx, int dy) { r->left += dx; r->right += dx; r->top += dy; r->bottom += dy; }
static inline int rc_in(const RECT *r, int x, int y) { return x >= r->left && x < r->right && y >= r->top && y < r->bottom; }

/* a set of non-overlapping rectangles */
#define RL_MAX 96
struct rl {
    int n;
    RECT r[RL_MAX];
};
void rl_set(struct rl *l, const RECT *r);               /* one rectangle (or none) */
void rl_and(struct rl *l, const RECT *r);               /* clip to r */
void rl_sub(struct rl *l, const RECT *r);               /* cut r out */
void rl_and_rl(struct rl *l, const struct rl *m);
void rl_add(struct rl *l, const struct rl *m);          /* union */
void rl_off(struct rl *l, int dx, int dy);
void rl_box(const struct rl *l, RECT *box);
int rl_hit(const struct rl *l, int x, int y);
#endif
