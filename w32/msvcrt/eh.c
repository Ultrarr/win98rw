/* MSVCRT.DLL for win98rw: exception support for programs built with
 * Visual C++: the frame handler of __try blocks (_except_handler3), the
 * filter of the startup code (_XcptFilter), throwing C++ exceptions
 * (_CxxThrowException), operator new and delete, pure virtual calls,
 * _controlfp and a few string calls.
 *
 * _except_handler3 frames, as the compiler lays them out below EBP:
 *   EBP-18h  ESP at the __try          EBP-08h  the scope table
 *   EBP-14h  EXCEPTION_POINTERS *      EBP-04h  the try level (-1: none)
 *   EBP-10h  the FS:[0] record (next, handler)
 * Each scope entry is (enclosing level, filter, handler); a filter of 0
 * marks a __finally, whose handler is the termination code. Filters and
 * __finally code run with the frame's EBP; an __except body is entered
 * with it and never returns here (its first act is to reload ESP).
 *
 * C++ exceptions are thrown as the documented exception code E06D7363h
 * and caught by __CxxFrameHandler in cxx.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

typedef struct {
    u32 code, flags;
    void *rec, *addr;
    u32 nparams;
    u32 info[15];
} xrecord;
typedef struct {
    xrecord *rec;
    void *ctx;
} xpointers;
struct scope {
    u32 enclosing;
    void *filter, *handler;
};
struct eh3 {
    struct eh3 *next;
    void *handler;
    struct scope *table;
    u32 level;
};
#define LEVEL_NONE 0xFFFFFFFFu
#define UNWINDING 6             /* EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND */

K32 void RaiseException(u32, u32, u32, const u32 *);
K32 void RtlUnwind(void *, void *, void *, void *);
K32 int MultiByteToWideChar(u32, u32, const char *, int, u16 *, int);
K32 int WideCharToMultiByte(u32, u32, const u16 *, int, char *, int, const char *, int *);

/* call fn with EBP = ebp; fn returns in EAX (a filter or a __finally) */
static int __attribute__((noinline)) call_ebp(void *fn, u32 ebp)
{
    int r;
    __asm__ volatile("pushl %%ebp\n\t"
                     "movl %2, %%ebp\n\t"
                     "call *%1\n\t"
                     "popl %%ebp"
                     : "=a"(r)
                     : "r"(fn), "r"(ebp)
                     : "ebx", "ecx", "edx", "esi", "edi", "memory", "cc");
    return r;
}

/* jump to an __except body with EBP = ebp; it does not come back */
static void __attribute__((noreturn)) jump_ebp(void *fn, u32 ebp)
{
    __asm__ volatile("movl %1, %%ebp\n\t"
                     "jmp *%0"
                     :
                     : "r"(fn), "r"(ebp)
                     : "memory");
    __builtin_unreachable();
}

static u32 frame_ebp(struct eh3 *f) { return (u32)f + 16; }

/* run the __finally blocks from the current level out to 'stop' */
static void local_unwind(struct eh3 *f, u32 stop)
{
    while (f->level != LEVEL_NONE && f->level != stop) {
        struct scope *s = &f->table[f->level];
        f->level = s->enclosing;
        if (!s->filter && s->handler)
            call_ebp(s->handler, frame_ebp(f));
    }
}

EXPORT int CDECL _except_handler3(xrecord *rec, struct eh3 *f, void *ctx, void *dc)
{
    if (rec->flags & UNWINDING) {
        local_unwind(f, LEVEL_NONE);
        return 1;               /* ExceptionContinueSearch */
    }
    /* GetExceptionInformation in the filters reads EBP-14h; it is only
     * valid while they run, as documented */
    static xpointers xp;
    xp.rec = rec;
    xp.ctx = ctx;
    ((xpointers **)f)[-1] = &xp;
    for (u32 lv = f->level; lv != LEVEL_NONE; lv = f->table[lv].enclosing) {
        struct scope *s = &f->table[lv];
        if (!s->filter)
            continue;
        int r = call_ebp(s->filter, frame_ebp(f));
        if (r < 0)
            return 0;           /* EXCEPTION_CONTINUE_EXECUTION */
        if (r > 0) {            /* EXCEPTION_EXECUTE_HANDLER */
            RtlUnwind(f, NULL, rec, NULL);
            local_unwind(f, lv);
            f->level = s->enclosing;
            jump_ebp(s->handler, frame_ebp(f));
        }
    }
    return 1;
}

/* the handler of older compilers' __try frames, laid out as above */
EXPORT int CDECL _except_handler2(xrecord *rec, struct eh3 *f, void *ctx, void *dc)
{
    return _except_handler3(rec, f, ctx, dc);
}

/* for the compiler's code that leaves a __try by return or goto */
EXPORT void CDECL _local_unwind2(struct eh3 *f, int stop) { local_unwind(f, (u32)stop); }
EXPORT void CDECL _global_unwind2(struct eh3 *f) { RtlUnwind(f, NULL, NULL, NULL); }
EXPORT int CDECL _abnormal_termination(void) { return 0; }

/* the startup code's filter around main: no handling of its own */
EXPORT int CDECL _XcptFilter(u32 code, xpointers *p) { return 0; }

/* -------------------------------------------------------------- C++ */

void *CDECL malloc(size_t n);
void CDECL free(void *p);
int CDECL _write(int fd, const void *b, unsigned n);
void CDECL _exit(int code) __attribute__((noreturn));
void CDECL abort(void) __attribute__((noreturn));

int CDECL _callnewh(size_t n);
/* operator new: the new handler gets its chance to free memory */
void *CDECL crt_new(size_t n)
{
    for (;;) {
        void *p = malloc(n ? n : 1);
        if (p || !_callnewh(n))
            return p;
    }
}
void CDECL crt_delete(void *p) { free(p); }

/* a type_info's name is kept in the object by the compiler: nothing to free */
void __attribute__((thiscall)) crt_type_info_dtor(void *self) { }
/* types from different modules are different objects with the same
 * decorated name (after the vftable and the cached name) */
int CDECL strcmp(const char *, const char *);
static int ti_same(const void *a, const void *b)
{
    return a == b || !strcmp((const char *)a + 8, (const char *)b + 8);
}
int __attribute__((thiscall)) crt_type_info_eq(void *self, const void *o) { return ti_same(self, o); }
int __attribute__((thiscall)) crt_type_info_ne(void *self, const void *o) { return !ti_same(self, o); }

/* terminate() calls the handler set_terminate() gave (cxx98.c), which
 * must not return; abort() if there is none or it does */
void (CDECL *crt_term_handler)(void);
void CDECL crt_terminate(void)
{
    if (crt_term_handler)
        crt_term_handler();
    abort();
}

EXPORT int CDECL _purecall(void)
{
    static const char m[] = "\r\nruntime error R6025\r\n- pure virtual function call\r\n";
    _write(2, m, sizeof m - 1);
    _exit(255);
}

__asm__(".section .drectve\n\t"
        ".ascii \" -export:\\\"??2@YAPAXI@Z\\\"=crt_new\"\n\t"
        ".ascii \" -export:\\\"??3@YAXPAX@Z\\\"=crt_delete\"\n\t"
        ".ascii \" -export:\\\"??1type_info@@UAE@XZ\\\"=crt_type_info_dtor\"\n\t"
        ".ascii \" -export:\\\"??8type_info@@QBEHABV0@@Z\\\"=crt_type_info_eq\"\n\t"
        ".ascii \" -export:\\\"??9type_info@@QBEHABV0@@Z\\\"=crt_type_info_ne\"\n\t"
        ".ascii \" -export:\\\"?terminate@@YAXXZ\\\"=crt_terminate\"\n\t"
        ".text");

/* --------------------------------------------------- floating point */

/* there is no Pentium FDIV fix-up to make */
EXPORT int _adjust_fdiv = 0;

/* the x87 control word in the CRT's _MCW_* bits (float.h) */
static u32 cw_to_crt(u32 cw)
{
    u32 r = 0;
    if (cw & 0x01) r |= 0x10;       /* invalid */
    if (cw & 0x02) r |= 0x80000;    /* denormal */
    if (cw & 0x04) r |= 0x08;       /* zero divide */
    if (cw & 0x08) r |= 0x04;       /* overflow */
    if (cw & 0x10) r |= 0x02;       /* underflow */
    if (cw & 0x20) r |= 0x01;       /* inexact */
    r |= ((cw >> 10) & 3) << 8;     /* rounding: same order */
    switch ((cw >> 8) & 3) {        /* precision */
    case 0: r |= 0x20000; break;    /* _PC_24 */
    case 2: r |= 0x10000; break;    /* _PC_53 */
    }
    if (cw & 0x1000) r |= 0x40000;  /* _IC_AFFINE */
    return r;
}

static u32 crt_to_cw(u32 v, u32 cw)
{
    cw &= ~0x1F3Fu;
    if (v & 0x10) cw |= 0x01;
    if (v & 0x80000) cw |= 0x02;
    if (v & 0x08) cw |= 0x04;
    if (v & 0x04) cw |= 0x08;
    if (v & 0x02) cw |= 0x10;
    if (v & 0x01) cw |= 0x20;
    cw |= ((v >> 8) & 3) << 10;
    cw |= (v & 0x20000) ? 0 : (v & 0x10000) ? 0x200 : 0x300;
    if (v & 0x40000) cw |= 0x1000;
    return cw;
}

EXPORT u32 CDECL _control87(u32 val, u32 mask)
{
    u16 cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    u32 cur = cw_to_crt(cw);
    if (mask) {
        cur = (cur & ~mask) | (val & mask);
        cw = (u16)crt_to_cw(cur, cw);
        __asm__ volatile("fldcw %0" : : "m"(cw));
    }
    return cur;
}

/* as _control87, but the denormal mask is left alone (documented) */
EXPORT u32 CDECL _controlfp(u32 val, u32 mask) { return _control87(val, mask & ~0x80000u); }

EXPORT void CDECL _fpreset(void) { __asm__ volatile("fninit"); }
EXPORT u32 CDECL _clearfp(void)
{
    u16 sw;
    __asm__ volatile("fnstsw %0\n\tfnclex" : "=m"(sw));
    return sw & 0x3F;
}
EXPORT u32 CDECL _statusfp(void)
{
    u16 sw;
    __asm__ volatile("fnstsw %0" : "=m"(sw));
    return sw & 0x3F;
}

/* ---------------------------------------------------------- strings */

EXPORT size_t CDECL mbstowcs(u16 *d, const char *s, size_t n)
{
    int k = MultiByteToWideChar(0 /* CP_ACP */, 0, s, -1, NULL, 0);
    if (k <= 0)
        return (size_t)-1;
    if (!d)
        return (size_t)(k - 1);
    if ((size_t)k <= n)
        return (size_t)MultiByteToWideChar(0, 0, s, -1, d, k) - 1;
    /* only n characters, without the terminator */
    size_t i = 0;
    for (; i < n && s[i]; i++)
        MultiByteToWideChar(0, 0, s + i, 1, d + i, 1);
    return i;
}

EXPORT size_t CDECL wcstombs(char *d, const u16 *s, size_t n)
{
    int k = WideCharToMultiByte(0, 0, s, -1, NULL, 0, NULL, NULL);
    if (k <= 0)
        return (size_t)-1;
    if (!d)
        return (size_t)(k - 1);
    if ((size_t)k <= n)
        return (size_t)WideCharToMultiByte(0, 0, s, -1, d, k, NULL, NULL) - 1;
    size_t i = 0;
    for (; i < n && s[i]; i++)
        WideCharToMultiByte(0, 0, s + i, 1, d + i, 1, NULL, NULL);
    return i;
}

EXPORT int CDECL mbtowc(u16 *d, const char *s, size_t n)
{
    if (!s || !n)
        return 0;
    if (!*s) {
        if (d)
            *d = 0;
        return 0;
    }
    if (d)
        MultiByteToWideChar(0, 0, s, 1, d, 1);
    return 1;
}

EXPORT int CDECL wctomb(char *d, u16 c)
{
    if (!d)
        return 0;
    return WideCharToMultiByte(0, 0, &c, 1, d, 1, NULL, NULL) == 1 ? 1 : -1;
}

EXPORT u16 *CDECL wcsncpy(u16 *d, const u16 *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

EXPORT u16 *CDECL wcscat(u16 *d, const u16 *s)
{
    u16 *p = d;
    while (*p)
        p++;
    while ((*p++ = *s++))
        ;
    return d;
}

EXPORT u16 *CDECL wcschr(const u16 *s, u16 c)
{
    for (;; s++) {
        if (*s == c)
            return (u16 *)s;
        if (!*s)
            return NULL;
    }
}

EXPORT int CDECL wcsncmp(const u16 *a, const u16 *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
        if (!a[i])
            break;
    }
    return 0;
}

/* single-byte code pages only: the multibyte calls are the byte calls */
char *CDECL strstr(const char *h, const char *n);
EXPORT unsigned char *CDECL _mbsstr(const unsigned char *h, const unsigned char *n)
{
    return (unsigned char *)strstr((const char *)h, (const char *)n);
}
