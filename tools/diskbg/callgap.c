/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08b: how long one call into a shared system DLL holds the others up when
 * it only computes on the caller's memory. A peer process counts and a
 * high-priority thread sleeps 10 ms at a time, as in LOADGAP. Every result is
 * checked against one worked out here. Then other threads are let in at every
 * instruction of short calls (the trap flag) and at the timer's ticks
 * of long ones, threads and a program end inside them, and a source faults
 * or comes from the disk. Run through PROBE=CALLGAP scripts/wndgap.sh. */
#include <windows.h>
#define GAP "CALLGAP"
#include "gap.h"

/* KERNEL32's own, not the compiler's */
#undef RtlMoveMemory
#undef RtlZeroMemory
__declspec(dllimport) void WINAPI RtlMoveMemory(void *, const void *, SIZE_T);
__declspec(dllimport) void WINAPI RtlZeroMemory(void *, SIZE_T);
#undef RtlFillMemory
__declspec(dllimport) void WINAPI RtlFillMemory(void *, SIZE_T, BYTE);

#define N (1024 * 1024)

/* text of bytes that code page 1252 and UTF-16 hold alike, and its UTF-8 */
static BYTE *a, *b;
static WCHAR *w, *v;
static int ours;                /* win98rw, not Windows 98 */

static BYTE text(DWORD i)
{
    DWORD c = (i * 7 + (i >> 9)) % 191;
    return (BYTE)(c < 95 ? ' ' + c : 0xA0 + (c - 95));
}

static void fill(void)
{
    for (DWORD i = 0; i < N; i++)
        a[i] = text(i);
}

static int same_w(DWORD n)
{
    for (DWORD i = 0; i < n; i++)
        if (w[i] != a[i])
            return 0;
    return 1;
}

static int same_b(DWORD n)
{
    for (DWORD i = 0; i < n; i++)
        if (b[i] != a[i])
            return 0;
    return 1;
}

static DWORD utf8_len(DWORD n)
{
    DWORD k = 0;
    for (DWORD i = 0; i < n; i++)
        k += a[i] < 0x80 ? 1 : 2;
    return k;
}

static int same_utf8(DWORD n)
{
    for (DWORD i = 0, k = 0; i < n; i++) {
        if (a[i] < 0x80) {
            if (b[k++] != a[i])
                return 0;
        } else {
            if (b[k] != (0xC0 | a[i] >> 6) || b[k + 1] != (0x80 | (a[i] & 0x3F)))
                return 0;
            k += 2;
        }
    }
    return 1;
}

/* ------------------------------------------------------- interleavings */

/* fn(arg) with a handler around it: an access violation ends the call with
 * GONE; a single step goes on, others having had the CPU */
#define GONE 0xDEADu
DWORD __cdecl guarded(DWORD (__cdecl *fn)(void *), void *arg);
void guarded_out(void);
static volatile LONG stepping, steps, nested_ok;

EXCEPTION_DISPOSITION __cdecl on_exc(EXCEPTION_RECORD *rec, void *frame, CONTEXT *ctx, void *dc)
{
    (void)dc;
    if (rec->ExceptionCode == EXCEPTION_SINGLE_STEP) {
        if (stepping) {
            DWORD error = GetLastError();
            ++steps;
            Sleep(0);
            SetLastError(error);
            ctx->EFlags |= 0x100;
        } else
            ctx->EFlags &= ~0x100u;
        return ExceptionContinueExecution;
    }
    if (rec->ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        return ExceptionContinueSearch;
    /* a conversion inside the one that faulted */
    WCHAR x[4];
    if (MultiByteToWideChar(1252, 0, "ab\xE9", 4, x, 4) == 4 && x[1] == 'b' && x[2] == 0xE9)
        InterlockedIncrement((LONG *)&nested_ok);
    ctx->Esp = (DWORD)frame;
    ctx->Eip = (DWORD)guarded_out;
    ctx->Eax = GONE;
    return ExceptionContinueExecution;
}
__asm__(".text\n"
        "_guarded:\n\t"
        "pushl %ebp\n\tmovl %esp, %ebp\n\tpushl %ebx\n\tpushl %esi\n\tpushl %edi\n\t"
        "pushl $_on_exc\n\tpushl %fs:0\n\tmovl %esp, %fs:0\n\t"
        "pushl 12(%ebp)\n\tcall *8(%ebp)\n\taddl $4, %esp\n"
        "_guarded_out:\n\t"
        "popl %fs:0\n\taddl $4, %esp\n\t"
        "popl %edi\n\tpopl %esi\n\tpopl %ebx\n\tpopl %ebp\n\tret\n");

/* one short call: every branch of the calls is in the list */
enum { TO_WIDE, TO_BYTES, COMPARE, MAP, TYPES, COMPARE_W, MAP_W, TYPES_W, MOVE, FILL };
struct conv {
    BYTE call;
    WORD cp;                    /* TYPES: which types */
    DWORD flags;
    const void *src;
    short n, room;              /* MOVE: how many bytes, from where in out */
    char def;                   /* 0: none given; FILL: with what */
    const void *other;          /* COMPARE: the second string, room its length */
};
static const WCHAR w_mix[] = { 'a', 0xE9, 0x416, 0x20AC, 0xD83D, 0xDE00, 0xD800, 'z', 0x201C, 0x2665, 0xA0, 0xC0,
                               0x152, 0x2302, 0x263A, 0x2026, 0x2013, 0x2018, 0x2022, 0x2116, 0xA9, 0xAE, 0xA6, 0xD7, 0x2002, 0x2009, 0 };
static const struct conv convs[] = {
    { 0, 1252, 0, "Text \x80\x9F\xE9\xFF", -1, 32, 0 },
    { 0, 1251, 0, "\xCF\xF0\xE8\xE2 et", 7, 7, 0 },
    { 0, 437, MB_USEGLYPHCHARS, "\x01\x1F\x7F\x80z", 5, 8, 0 },
    { 0, 866, 0, "\x8F\xE0", 2, 0, 0 },
    { 0, 1252, 0, "too long", 8, 4, 0 },
    { 0, CP_UTF8, 0, "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\xFF\x80\xC3z", -1, 32, 0 },
    { 0, CP_UTF8, 0, "a\xC3\xA9\xE2\x82\xAC", -1, 0, 0 },
    { 0, CP_UTF8, 0, "a\xE2\x82", 3, 8, 0 },
    { 0, CP_UTF8, 0, "abcdefgh", 8, 3, 0 },
    { 0, CP_UTF8, 0, "ab\xF0\x9F\x98\x80", 6, 3, 0 },
    { 1, 1252, 0, w_mix, -1, 64, 0 },
    { 1, 1252, WC_NO_BEST_FIT_CHARS, w_mix, 26, 64, '#' },
    { 1, 437, 0, w_mix, 26, 26, 0 },
    { 1, 866, 0, w_mix, 26, 0, 0 },
    { 1, 1251, 0, w_mix, 26, 5, 0 },
    { 1, CP_UTF8, 0, w_mix, -1, 96, 0 },
    { 1, CP_UTF8, 0, w_mix, 26, 0, 0 },
    { 1, CP_UTF8, 0, w_mix, 26, 9, 0 },
    { COMPARE, 0, 0, "the same text", -1, -1, 0, "the same text" },
    { COMPARE, 0, NORM_IGNORECASE, "Text \xC0\xE0z", 8, 8, 0, "tEXT \xE0\xC0y" },
    { COMPARE, 0, 0, "abcdefgh", 8, 6, 0, "abcdef" },
    { COMPARE, 0, 0, "abcdefg", -1, 8, 0, "abcdefgh" },
    { COMPARE, 0, NORM_IGNORESYMBOLS, "a-b, c", -1, 4, 0, "ab c" },
    { COMPARE, 0, NORM_IGNORESYMBOLS | NORM_IGNORECASE, "a (b)", 5, -1, 0, "A.B.d" },
    { MAP, 0, LCMAP_UPPERCASE, "Text \xE0\xFF", -1, 16, 0 },
    { MAP, 0, LCMAP_LOWERCASE, "Text \xC0\xD8", 7, 7, 0 },
    { MAP, 0, LCMAP_UPPERCASE, "needs", -1, 0, 0 },
    { MAP, 0, LCMAP_LOWERCASE, "too long", 8, 4, 0 },
    { MAP, 0, LCMAP_SORTKEY, "Key \xE0", -1, 64, 0 },
    { TYPES, CT_CTYPE1, 0, "aZ 5.\t\xE0", -1, 0, 0 },
    { TYPES, CT_CTYPE2, 0, "aZ 5.\t\xE0", 7, 0, 0 },
    { TYPES, CT_CTYPE3, 0, "a5", 2, 0, 0 },
    { COMPARE, 0, NORM_IGNORECASE, "Same \xC0", -1, -1, 0, "sAME \xE1" },
    { COMPARE, 0, 0, "abc", -1, -1, 0, "abcd" },
    { COMPARE, 0, 0, "abcd", -1, -1, 0, "abc" },
    { COMPARE, 0, NORM_IGNORESYMBOLS, "ab", -1, 4, 0, "ab c" },
    { MAP, 0, 0, "as it is", 8, 8, 0 },
    { TO_WIDE, CP_UTF7, 0, "a+AOk-b+-c+IKw/BBYEFg-~\xE9 +2D3eAA", -1, 32, 0 },
    { TO_WIDE, CP_UTF7, 0, "a+AOk-b", 7, 0, 0 },
    { TO_WIDE, CP_UTF7, 0, "a+AOkA6Q-", 9, 2, 0 },
    { TO_WIDE, CP_UTF7, 0, "+AOk\xFF" "A+AOk.", 11, 8, 0 },
    { TO_BYTES, CP_UTF7, 0, w_mix, -1, 120, 0 },
    { TO_BYTES, CP_UTF7, 0, L"a+b \xE9\x416-~x", 10, 0, 0 },
    { TO_BYTES, CP_UTF7, 0, L"a+b", 3, 2, 0 },
    { TO_BYTES, CP_UTF7, 0, L"\xE9\xE9 long", 7, 9, 0 },
    { COMPARE_W, 0, 0, L"the same text", -1, -1, 0, L"the same text" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"Text \x416\x416z", 8, 8, 0, L"tEXT \x436\x436y" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"Same \x401\x152", -1, 7, 0, L"sAME \x451\x153" },
    { COMPARE_W, 0, 0, L"abcdefgh", 8, 6, 0, L"abcdef" },
    { COMPARE_W, 0, 0, L"abc", -1, 4, 0, L"abcd" },
    { COMPARE_W, 0, 0, L"co-op \x2013", -1, -1, 0, L"coop \x20AC" },
    { COMPARE_W, 0, NORM_IGNORESYMBOLS | NORM_IGNORECASE, L"a (b)", 5, -1, 0, L"A.B.d" },
    { COMPARE_W, 0, SORT_STRINGSORT, L"a-\xC6", 3, 3, 0, L"a-\xE6" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"\x451 \xE9t\xE9", 5, 5, 0, L"\x415 \xC9T\xCA" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"\xC6-\x2009z", -1, -1, 0, L"\xE6-\x2003z" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"\xC6 \x4E00", -1, 3, 0, L"\xE6 \x4E01" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"longer-", 7, 6, 0, L"longer" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"longer", 6, 8, 0, L"longer\xC6-" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"longer", -1, -1, 0, L"Longer." },
    { COMPARE_W, 0, NORM_IGNORECASE, L"longer\xDF", -1, -1, 0, L"Longer" },
    { COMPARE_W, 0, NORM_IGNORECASE, L"longer.", -1, 6, 0, L"LONGER" },
    { COMPARE_W, 0, 0, L"r\xE9sum\xE9", -1, -1, 0, L"R\xE8SUME" },
    { COMPARE_W, 0, 0, L"r\xE9sum\xE9", 6, -1, 0, L"R\xE8SUME" },
    { COMPARE_W, 0, 0, L"r\xE9sum\xE9", 6, 6, 0, L"R\xE8SUME" },
    { COMPARE_W, 0, NORM_IGNORENONSPACE, L"r\xE9-sum\xE9", 7, -1, 0, L"R\xE8SUM-E" },
    { COMPARE_W, 0, SORT_STRINGSORT, L"xco-op", -1, -1, 0, L"xcoop" },
    { COMPARE_W, 0, 0, L"A-\xE6-b", -1, -1, 0, L"A\xE6--b" },
    { COMPARE, 0, 0, "A-\xC0-b", -1, 5, 0, "A\xC0--b" },
    { COMPARE, 0, 0, "text one", -1, 8, 0, "tExt onE" },
    { COMPARE, 0, 0, "text one", 8, 8, 0, "tExt onE" },
    { COMPARE, 0, 0, "text one", -1, -1, 0, "tExt onE" },
    { COMPARE, 0, 0, "text one", -1, 10, 0, "tExt onEly" },
    { COMPARE, 0, 0, "text one-", -1, 8, 0, "text one" },
    { MAP_W, 0, LCMAP_UPPERCASE, L"Text \x451\xFF\x3B1\x2002\x4E00\x2009", -1, 16, 0 },
    { MAP_W, 0, LCMAP_LOWERCASE, L"Text \x401\x178\x4E00\x2003\x2009", 10, 10, 0 },
    { MAP_W, 0, LCMAP_UPPERCASE, L"needs", -1, 0, 0 },
    { MAP_W, 0, LCMAP_LOWERCASE, L"too long", 8, 4, 0 },
    { MAP_W, 0, LCMAP_SORTKEY, L"Key \x451\xE9\x401\xD7\x2003\x4E00", -1, 32, 0 },
    { MAP_W, 0, LCMAP_SORTKEY | NORM_IGNORECASE, L"Key \xC9\x2009", 6, 32, 0 },
    { MAP_W, 0, 0, L"as it is", 8, 8, 0 },
    { TYPES_W, CT_CTYPE1, 0, L"aZ 5.\t\x451\x2003\x4E00", -1, 0, 0 },
    { TYPES_W, CT_CTYPE2, 0, L"aZ 5.\t\x451", 7, 0, 0 },
    { TYPES_W, CT_CTYPE3, 0, L"a5", 2, 0, 0 },
    { MOVE, 0, 0, "from elsewhere", 14, 0, 0 },
    { MOVE, 0, 0, NULL, 43, 21, 0 },            /* up over itself */
    { MOVE, 0, 0, NULL, 90, 67, 0 },
    { MOVE, 1, 0, NULL, 43, 21, 0 },            /* and down */
    { FILL, 0, 0, NULL, 23, 1, 'x' },
    { FILL, 0, 0, NULL, 23, 1, 0 },
};
#define NCONV (sizeof convs / sizeof convs[0])
struct done { DWORD n, error; BOOL used; BYTE out[160]; };

static DWORD __cdecl convert(void *p)
{
    struct { const struct conv *c; struct done *d; int step; } *q = p;
    const struct conv *c = q->c;
    struct done *d = q->d;
    for (int i = 0; i < (int)sizeof d->out; i++)
        d->out[i] = (BYTE)(c->call == MOVE ? i : 0x55);
    d->used = 7;
    SetLastError(77);
    int n, room = c->room;
    if (q->step) {
        stepping = 1;
        __asm__ volatile("pushfl\n\torl $0x100, (%%esp)\n\tpopfl" ::: "memory", "cc");
    }
    if (c->call == COMPARE)
        n = CompareStringA(LOCALE_USER_DEFAULT, c->flags, c->src, c->n, c->other, room);
    else if (c->call == MAP)
        n = LCMapStringA(LOCALE_USER_DEFAULT, c->flags, c->src, c->n, room ? (LPSTR)d->out : NULL, room);
    else if (c->call == TYPES)
        n = GetStringTypeA(LOCALE_USER_DEFAULT, c->cp, c->src, c->n, (LPWORD)d->out);
    else if (c->call == COMPARE_W)
        n = CompareStringW(LOCALE_USER_DEFAULT, c->flags, c->src, c->n, c->other, room);
    else if (c->call == MAP_W)
        n = LCMapStringW(LOCALE_USER_DEFAULT, c->flags, c->src, c->n, room ? (LPWSTR)d->out : NULL, room);
    else if (c->call == TYPES_W)
        n = GetStringTypeW(c->cp, c->src, c->n, (LPWORD)d->out);
    else if (c->call == MOVE) {
        RtlMoveMemory(d->out + (c->cp ? 0 : room), c->src ? c->src : d->out + (c->cp ? room : 0), c->n);
        n = 1;
    } else if (c->call == FILL) {
        if (c->def)
            RtlFillMemory(d->out + room, c->n, (BYTE)c->def);
        else
            RtlZeroMemory(d->out + room, c->n);
        n = 1;
    } else if (c->call == TO_BYTES)
        n = WideCharToMultiByte(c->cp, c->flags, c->src, c->n, room ? (LPSTR)d->out : NULL, room,
                                c->def ? &c->def : NULL, c->cp == CP_UTF8 || c->cp == CP_UTF7 ? NULL : &d->used);
    else
        n = MultiByteToWideChar(c->cp, c->flags, c->src, c->n, room ? (LPWSTR)d->out : NULL, room);
    if (q->step) {
        stepping = 0;
        __asm__ volatile("pushfl\n\tandl $0xFFFFFEFF, (%%esp)\n\tpopfl" ::: "memory", "cc");
    }
    d->n = (DWORD)n;
    d->error = GetLastError();
    return 0;
}

static struct done plain[NCONV];
static volatile DWORD stop_all, rounds_all, wrong;

static int same_done(const struct done *x, const struct done *y)
{
    for (DWORD i = 0; i < sizeof *x; i++)
        if (((const BYTE *)x)[i] != ((const BYTE *)y)[i])
            return 0;
    return 1;
}

/* the same list over and over, against what it gave with nobody else there */
static DWORD WINAPI repeater(void *arg)
{
    DWORD i = (DWORD)arg;
    static struct done d[8];
    while (!stop_all) {
        const struct conv *c = &convs[i++ % NCONV];
        struct { const struct conv *c; struct done *d; int step; } q = { c, &d[(DWORD)arg], 0 };
        convert(&q);
        if (!same_done(&d[(DWORD)arg], &plain[c - convs]))
            ++wrong;
        InterlockedIncrement((LONG *)&rounds_all);
        Sleep(0);               /* one at every step, not a quantum of them */
    }
    return 0;
}

#define BIG 65536
static WORD type_of[256];       /* CT_CTYPE1 of each byte, asked with nobody else there */
static WORD type_of_w[256];     /* and of each UTF-16 unit below 100h */

/* the micro sign's upper case is another letter, a Greek one */
static void no_micro(WCHAR *t, DWORD n)
{
    for (DWORD i = 0; i < n; i++)
        if (t[i] == 0xB5 || t[i] == 0x39C)
            t[i] = 'u';
}

/* the same for UTF-16, UTF-7, memory from the heap: u and o hold BIG units */
/* NULL or what is wrong */
static const char *round_w(const BYTE *p, WCHAR *u, BYTE *o)
{
    WCHAR *x = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 2 * BIG);
    WCHAR *y = (WCHAR *)o, *z;
    if (!x)
        return "no memory\r\n";
    for (DWORD i = 0; i < BIG; i++)
        if (x[i])
            return "HeapAlloc not zero\r\n";
    for (DWORD i = 0; i < BIG; i++)
        x[i] = 0xFFFF;
    MultiByteToWideChar(1252, 0, (LPCSTR)p, BIG, u, BIG);
    LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_LOWERCASE, u, BIG, x, BIG);
    LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, u, BIG, y, BIG);
    no_micro(x, BIG);
    no_micro(y, BIG);
    if (CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, x, BIG, y, BIG) != CSTR_EQUAL)
        return "CompareStringW\r\n";
    GetStringTypeW(CT_CTYPE1, u, BIG, x);
    for (DWORD i = 0; i < BIG; i++)
        if (x[i] != type_of_w[p[i]])
            return "GetStringTypeW\r\n";
    int n = WideCharToMultiByte(CP_UTF7, 0, u, BIG / 4, (LPSTR)o, 2 * BIG, NULL, NULL);
    if (MultiByteToWideChar(CP_UTF7, 0, (LPCSTR)o, n, x, BIG) != BIG / 4)
        return "UTF-7 length\r\n";
    for (DWORD i = 0; i < BIG / 4; i++)
        if (x[i] != p[i])
            return "UTF-7\r\n";
    /* up and down over itself, then into a larger block */
    RtlMoveMemory(u + 5, u, 2 * (BIG - 5));
    RtlMoveMemory(u + 1, u + 5, 2 * (BIG - 5));
    RtlMoveMemory(x, u + 1, 2 * (BIG - 5));
    z = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, x, 4 * BIG);
    if (!z)
        return "HeapReAlloc\r\n";
    for (DWORD i = 0; i < BIG - 5; i++)
        if (z[i] != p[i])
            return "moved text\r\n";
    for (DWORD i = BIG; i < 2 * BIG; i++)
        if (z[i])
            return "HeapReAlloc not zero\r\n";
    return HeapFree(GetProcessHeap(), 0, z) ? NULL : "HeapFree\r\n";
}

/* long calls, there and back, in memory of its own */
static DWORD WINAPI roundtrip(void *arg)
{
    DWORD k = (DWORD)arg, cp = k & 1 ? CP_UTF8 : 1252, rounds = 0;
    WCHAR *u = VirtualAlloc(NULL, 2 * BIG, MEM_COMMIT, PAGE_READWRITE);
    BYTE *o = VirtualAlloc(NULL, 2 * BIG, MEM_COMMIT, PAGE_READWRITE);
    if (!u || !o)
        return 0;
    while (!stop_all) {
        int n = MultiByteToWideChar(1252, 0, (LPCSTR)a + k * 777, BIG, u, BIG);
        n = WideCharToMultiByte(cp, 0, u, n, (LPSTR)o, 2 * BIG, NULL, NULL);
        for (DWORD i = 0; i < BIG; i++)
            u[i] = 0;
        n = MultiByteToWideChar(cp, 0, (LPCSTR)o, n, u, BIG);
        for (DWORD i = 0; i < BIG; i++)
            if (n != BIG || u[i] != a[k * 777 + i]) {
                ++wrong;
                break;
            }
        /* upper case of lower case differs in most bytes, not in a letter */
        const BYTE *p = a + k * 777;
        LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_LOWERCASE, (LPCSTR)p, BIG, (LPSTR)u, BIG);
        LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, (LPCSTR)p, BIG, (LPSTR)o, BIG);
        if (CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, (LPCSTR)u, BIG, (LPCSTR)o, BIG) != CSTR_EQUAL)
            ++wrong;
        GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, (LPCSTR)p, BIG, u);
        for (DWORD i = 0; i < BIG; i++)
            if (u[i] != type_of[p[i]]) {
                ++wrong;
                break;
            }
        const char *bad = ours ? round_w(p, u, o) : NULL;
        if (bad) {
            debug_out(bad);
            ++wrong;
        }
        ++rounds;
        InterlockedIncrement((LONG *)&rounds_all);
    }
    VirtualFree(u, 0, MEM_RELEASE);
    VirtualFree(o, 0, MEM_RELEASE);
    return rounds;
}

static DWORD WINAPI every_ms(void *arg)
{
    (void)arg;
    while (!stop_all)
        Sleep(1);
    return 0;
}

static DWORD WINAPI for_ever(void *arg)
{
    for (;;) {
        WideCharToMultiByte(1252, 0, w, N, arg, N, NULL, NULL);
        CompareStringA(LOCALE_USER_DEFAULT, 0, (LPCSTR)a, N, (LPCSTR)a, N);
        LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, (LPCSTR)a, N, arg, N);
        GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, (LPCSTR)a, N / 2, arg);
        CompareStringW(LOCALE_USER_DEFAULT, 0, w, N, w, N);
        LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, w, N / 2, arg, N / 2);
        GetStringTypeW(CT_CTYPE1, w, N / 2, arg);
        RtlMoveMemory(arg, a, N);
        WideCharToMultiByte(CP_UTF7, 0, w, N / 4, arg, N, NULL, NULL);
    }
    return 0;
}

static DWORD __cdecl runs_out(void *p)
{
    /* the source ends at a page that is not there */
    volatile int n = MultiByteToWideChar(1252, 0, p, BIG, w, BIG);
    return (DWORD)n;
}

static HANDLE begin_thread(LPTHREAD_START_ROUTINE fn, void *arg)
{
    DWORD id;
    HANDLE h = CreateThread(NULL, 0, fn, arg, 0, &id);
    check(h != NULL, "thread");
    return h;
}

static void join(HANDLE *h, int n)
{
    stop_all = 1;
    for (int i = 0; i < n; i++) {
        check(WaitForSingleObject(h[i], 20000) == WAIT_OBJECT_0, "thread end");
        CloseHandle(h[i]);
    }
    stop_all = 0;
}

static void result(const char *what, DWORD x, DWORD y)
{
    char line[160];
    check(!wrong, what);
    wsprintfA(line, "CALLGAP %s ok %lu %lu\r\n", what, x, y);
    debug_out(line);
}

static void interleave(void)
{
    HANDLE h[6];
    for (DWORD i = 0; i < NCONV; i++) {
        struct { const struct conv *c; struct done *d; int step; } q = { &convs[i], &plain[i], 0 };
        convert(&q);
    }
    check(plain[0].n == 10 && plain[3].n == 2 && plain[4].n == 0 && plain[4].error == ERROR_INSUFFICIENT_BUFFER &&
          plain[8].n == 0 && plain[10].used == TRUE && plain[14].n == 0, "short conversions");
    check(plain[18].n == CSTR_EQUAL && plain[19].n == CSTR_GREATER_THAN && plain[20].n == CSTR_GREATER_THAN &&
          plain[21].n == CSTR_LESS_THAN && plain[24].n == 8 && plain[26].n == 6 && plain[27].n == 0 &&
          plain[27].error == ERROR_INSUFFICIENT_BUFFER && plain[29].n, "short calls");
    BYTE bytes[256];
    for (DWORD i = 0; i < 256; i++)
        bytes[i] = (BYTE)i;
    check(GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, (LPCSTR)bytes, 256, type_of), "types");
    WCHAR units[256];
    for (int i = 0; i < 256; i++)
        units[i] = (WCHAR)i;
    check(GetStringTypeW(CT_CTYPE1, units, 256, type_of_w) || !ours, "types of UTF-16");

    /* every instruction; Windows 98 SE's call, stepped, answers with an
     * error (87), so only ours */
    for (DWORD i = 0; i < 3; i++)
        h[i] = begin_thread(repeater, (void *)i);
    DWORD before = rounds_all;
    for (DWORD i = 0; ours && i < NCONV; i++) {
        static struct done d;
        struct { const struct conv *c; struct done *d; int step; } q = { &convs[i], &d, 1 };
        check(guarded(convert, &q) == 0, "stepped");
        char line[120];
        wsprintfA(line, "stepped %lu: %lu, error %lu, used %d; alone %lu, error %lu, used %d", i, d.n, d.error,
                  d.used, plain[i].n, plain[i].error, plain[i].used);
        check(same_done(&d, &plain[i]), line);
    }
    result("step", (DWORD)steps, rounds_all - before);
    join(h, 3);

    /* the timer, with a thread that takes the CPU every millisecond */
    before = rounds_all;
    for (DWORD i = 0; i < 4; i++)
        h[i] = begin_thread(roundtrip, (void *)i);
    h[4] = begin_thread(every_ms, NULL);
    check(SetThreadPriority(h[4], THREAD_PRIORITY_TIME_CRITICAL), "priority");
    Sleep(4000);
    check(rounds_all != before, "no round");
    result("tick", rounds_all - before, 0);

    /* faults, and conversions in their handler */
    BYTE *edge = NULL;
    MEMORY_BASIC_INFORMATION next = { 0 };
    for (int i = 0; i < 16 && next.State != MEM_FREE; i++) {
        edge = VirtualAlloc(NULL, BIG, MEM_COMMIT, PAGE_READWRITE);
        check(edge && VirtualQuery(edge + BIG, &next, sizeof next), "edge");
    }
    check(next.State == MEM_FREE, "nothing free behind");
    RtlMoveMemory(edge, a, BIG);
    for (DWORD i = 0; i < 40; i++)
        check(guarded(runs_out, edge + 1 + i * 1000) == GONE, "no fault");
    check(nested_ok == 40, "nested");
    result("fault", (DWORD)nested_ok, 0);

    /* threads stopped, looked at and ended inside a call */
    BYTE *into = VirtualAlloc(NULL, N, MEM_COMMIT, PAGE_READWRITE);
    check(into != NULL, "memory");
    DWORD inside = 0;
    for (DWORD i = 0; i < 30; i++) {
        HANDLE x = begin_thread(for_ever, into);
        Sleep(5 + i % 7);
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        check(SuspendThread(x) == 0 && GetThreadContext(x, &c) && SetThreadContext(x, &c), "context");
        inside += c.Eip >= 0xB8000000u;
        check(ResumeThread(x) == 1, "resume");
        Sleep(3);
        DWORD code = 0;
        check(TerminateThread(x, 55) && WaitForSingleObject(x, 5000) == WAIT_OBJECT_0 &&
              GetExitCodeThread(x, &code) && code == 55, "end thread");
        CloseHandle(x);
    }
    result("ended", 30, inside);
    for (DWORD i = 0; i < 5; i++) {
        STARTUPINFOA st = { .cb = sizeof st };
        PROCESS_INFORMATION pi;
        char cmd[] = "CALLGAP.EXE busy";
        check(CreateProcessA("C:\\CALLGAP.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &st, &pi), "busy");
        Sleep(200);
        DWORD code = 0;
        if (i & 1)
            check(TerminateProcess(pi.hProcess, 56), "end program");
        check(WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) &&
              code == (i & 1 ? 56 : 57), "program end");
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    join(h, 5);
    result("programs", 5, rounds_all - before);
    fill();
}

/* the source is a file's view, not in memory yet */
static void from_file(void)
{
    HANDLE f = CreateFileA("C:\\CALLGAP.DAT", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD n = GetFileSize(f, NULL), got = 0;
    HANDLE m = CreateFileMappingA(f, NULL, PAGE_READONLY, 0, 0, NULL);
    const char *v = m ? MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : NULL;
    check(v && n && n <= N, "file view");
    DWORD t = begin();
    int r = MultiByteToWideChar(1252, 0, v, (int)n, w, N);
    end("a-to-w-file", t);
    check(ReadFile(f, b, n, &got, NULL) && got == n && r == (int)n, "file read");
    for (DWORD i = 0; i < n; i++)
        check(b[i] == (BYTE)v[i] && (b[i] >= 0x80 || w[i] == b[i]), "file text");
    UnmapViewOfFile(v);
    CloseHandle(m);
    CloseHandle(f);
}

/* A program that ends itself while its other thread is in a call */
static void busy(void)
{
    w = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    void *o = VirtualAlloc(NULL, N, MEM_COMMIT, PAGE_READWRITE);
    a = VirtualAlloc(NULL, N, MEM_COMMIT, PAGE_READWRITE);
    check(w && o && a, "busy memory");
    begin_thread(for_ever, o);
    Sleep(300);
    ExitProcess(57);
}

#define ALONE(label, call) do { DWORD t_ = GetTickCount(); r = (int)(call); alone(label, t_); } while (0)
static void alone(const char *label, DWORD t)
{
    char line[80];
    wsprintfA(line, "CALLGAP alone %s ms=%lu\r\n", label, since(GetTickCount(), t));
    debug_out(line);
}

/* the calls' own time, nobody else running */
static void cost(void)
{
    int r = 0;
    ALONE("a-to-w", MultiByteToWideChar(1252, 0, (LPCSTR)a, N, w, N));
    ALONE("w-to-a", WideCharToMultiByte(1252, 0, w, N, (LPSTR)b, 2 * N, NULL, NULL));
    ALONE("w-to-utf8", WideCharToMultiByte(CP_UTF8, 0, w, N, (LPSTR)b, 2 * N, NULL, NULL));
    ALONE("utf8-to-w", MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)b, r, w, N));
    DWORD t = GetTickCount();
    for (int i = 0; i < 100000; i++)
        r = MultiByteToWideChar(1252, 0, "a name.txt", 11, w, 32);
    alone("a-to-w-short", t);
    t = GetTickCount();
    for (int i = 0; i < 100000; i++)
        r = WideCharToMultiByte(1252, 0, w, 11, (LPSTR)b, 32, NULL, NULL);
    alone("w-to-a-short", t);
    check(r == 11, "short");
    t = GetTickCount();
    for (int i = 0; i < 100000; i++)
        r = lstrcmpiA("A Name.txt", "a name.TXT");
    alone("compare-short", t);
    check(r == 0, "compare-short");
    /* Cyrillic, where Windows has the code page: bytes C0h up are letters */
    static const struct { UINT cp; const char *to_w, *to_a; } other[] = {
        { 1251, "a-to-w-1251", "w-to-a-1251" }, { 866, "a-to-w-866", "w-to-a-866" } };
    for (int i = 0; i < 2; i++) {
        if (!IsValidCodePage(other[i].cp))
            continue;
        ALONE(other[i].to_w, MultiByteToWideChar(other[i].cp, 0, (LPCSTR)a, N, w, N));
        ALONE(other[i].to_a, WideCharToMultiByte(other[i].cp, 0, w, N, (LPSTR)b, 2 * N, NULL, NULL));
        check(r == N && same_b(N), other[i].to_a);
    }
    ALONE("map-upper", LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, (LPCSTR)a, N, (LPSTR)b, N));
    /* every letter in the other case */
    LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_LOWERCASE, (LPCSTR)a, N, (LPSTR)w, N);
    ALONE("compare-case", CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, (LPCSTR)w, N, (LPCSTR)b, N));
    check(r == CSTR_EQUAL, "compare-case");
    ALONE("compare", CompareStringA(LOCALE_USER_DEFAULT, 0, (LPCSTR)a, N, (LPCSTR)a, N));
    check(r == CSTR_EQUAL, "compare alone");
    ALONE("char-type-half", GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, (LPCSTR)a, N / 2, w));
    t = GetTickCount();
    for (int i = 0; i < 20000; i++)
        HeapFree(GetProcessHeap(), 0, HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 40));
    alone("heap-zero-short", t);
    BYTE few[40];
    t = GetTickCount();
    for (int i = 0; i < 100000; i++)
        RtlMoveMemory(few, "a name.txt", 11);
    alone("move-short", t);
}

#define TIMED(label, call) do { DWORD t_ = begin(); r = (int)(call); end(label, t_); } while (0)

/* UTF-16, UTF-7 and memory: alone, then next to the peer. Windows 98 has
 * only some of these calls: those that fail there are left out. */
static void wide(int peer)
{
    int r;
    DWORD t;
#define WIDE(label, call) do { \
        t = peer ? begin() : GetTickCount(); \
        r = (int)(call); \
        if (peer) end(label, t); \
        else if (r || ours) alone(label, t); } while (0)
    MultiByteToWideChar(1252, 0, (LPCSTR)a, N, w, N);
    WIDE("char-type-w", GetStringTypeW(CT_CTYPE1, w, N, (LPWORD)v));
    check(r || !ours, "char-type-w");
    WIDE("map-upper-w", LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, w, N, v, N));
    check(r == N || !ours, "map-upper-w");
    RtlMoveMemory(v, w, 2 * N);
    WIDE("compare-w", CompareStringW(LOCALE_USER_DEFAULT, 0, w, N, v, N));
    check(r == CSTR_EQUAL || !ours, "compare-w");
    LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, w, N, v, N);
    LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_LOWERCASE, w, N, (WCHAR *)b, N);
    no_micro((WCHAR *)b, N);
    no_micro(v, N);
    WIDE("compare-case-w", CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, (WCHAR *)b, N, v, N));
    check(r == CSTR_EQUAL || !ours, "compare-case-w");
    WIDE("compare-symbols-w", CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORESYMBOLS, w, N / 2, w, N / 2));
    check(r == CSTR_EQUAL || !ours, "compare-symbols-w");
    WIDE("compare-symbols", CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORESYMBOLS, (LPCSTR)a, N / 2, (LPCSTR)a, N / 2));
    check(r == CSTR_EQUAL, "compare-symbols");
    WIDE("w-to-utf7", WideCharToMultiByte(CP_UTF7, 0, w, N / 2, (LPSTR)b, 2 * N, NULL, NULL));
    check(r || !ours, "w-to-utf7");
    if (r) {
        WIDE("utf7-to-w", MultiByteToWideChar(CP_UTF7, 0, (LPCSTR)b, r, v, N));
        check(r == N / 2, "utf7-to-w");
        for (DWORD i = 0; i < N / 2; i++)
            check(v[i] == a[i], "utf7 text");
    }
    /* a quantum moves 2 MiB on the 486 */
    BYTE *z = VirtualAlloc(NULL, 6 * N, MEM_COMMIT, PAGE_READWRITE);
    check(z != NULL, "large");
    RtlFillMemory(z, 6 * N, 7);
    WIDE("move-5m", (RtlMoveMemory(z, z + N, 5 * N), 1));
    WIDE("move-up-5m", (RtlMoveMemory(z + N, z, 5 * N), 1));
    WIDE("zero-6m", (RtlZeroMemory(z, 6 * N), 1));
    VirtualFree(z, 0, MEM_RELEASE);
    WIDE("heap-zero-4m", z = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 4 * N));
    check(z != NULL, "heap-zero-4m");
    for (DWORD i = 0; i < 4 * N; i += 4) {
        check(!*(DWORD *)(z + i), "heap-zero-4m text");
        *(DWORD *)(z + i) = i + 1;
    }
    HeapFree(GetProcessHeap(), 0, z);
    WIDE("heap-zero-used", z = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 4 * N));
    check(z != NULL, "heap-zero-used");
    for (DWORD i = 0; i < 4 * N; i += 4)
        check(!*(DWORD *)(z + i), "heap-zero-used text");
    HeapFree(GetProcessHeap(), 0, z);
}

static void measure(void)
{
    volatile DWORD sink = 0;
    int r;
    DWORD t = begin();
    for (DWORD i = 0; i < 3 * N; i++)
        sink += a[i & (N - 1)];
    end("own-loop", t);
    TIMED("a-to-w", MultiByteToWideChar(1252, 0, (LPCSTR)a, N, w, N));
    check(r == N && same_w(N), "a-to-w");
    TIMED("w-to-a", WideCharToMultiByte(1252, 0, w, N, (LPSTR)b, 2 * N, NULL, NULL));
    check(r == N && same_b(N), "w-to-a");
    TIMED("w-to-utf8", WideCharToMultiByte(CP_UTF8, 0, w, N, (LPSTR)b, 2 * N, NULL, NULL));
    check(r == (int)utf8_len(N) && same_utf8(N), "w-to-utf8");
    RtlZeroMemory(w, 2 * N);
    TIMED("utf8-to-w", MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)b, r, w, N));
    check(r == N && same_w(N), "utf8-to-w");
    TIMED("map-upper", LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, (LPCSTR)a, N, (LPSTR)b, N));
    check(r == N, "map-upper");
    /* half: the whole takes the watchdog's five seconds on a 486 */
    TIMED("char-type-half", GetStringTypeA(LOCALE_USER_DEFAULT, CT_CTYPE1, (LPCSTR)a, N / 2, w));
    check(r, "char-type");
    TIMED("move", (RtlMoveMemory(b, a, N), 1));
    check(same_b(N), "move");
    TIMED("compare", CompareStringA(LOCALE_USER_DEFAULT, 0, (LPCSTR)a, N, (LPCSTR)b, N));
    check(r == CSTR_EQUAL, "compare");
    LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_LOWERCASE, (LPCSTR)a, N, (LPSTR)w, N);
    LCMapStringA(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, (LPCSTR)a, N, (LPSTR)b, N);
    TIMED("compare-case", CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, (LPCSTR)w, N, (LPCSTR)b, N));
    check(r == CSTR_EQUAL, "compare-case");
    TIMED("bad-read", IsBadReadPtr(b, N));
    check(!r, "bad-read");
    void *z = NULL;
    TIMED("heap-zero", z = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, N));
    check(z && HeapFree(GetProcessHeap(), 0, z), "heap-zero");
    /* a page of text at a time, as most programs convert */
    t = begin();
    for (DWORD i = 0; i < N; i += 4096)
        r = MultiByteToWideChar(1252, 0, (LPCSTR)a + i, 4096, w + i, 4096);
    end("a-to-w-4k", t);
    check(r == 4096 && same_w(N), "a-to-w-4k");
}

void WINAPI start(void)
{
    gap_init();
    if (lstrcmpiA(GetCommandLineA(), "CALLGAP.EXE busy") == 0)
        busy();
    ours = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_NlsTables") != NULL;
    debug_out("CALLGAP start\r\n");
    a = VirtualAlloc(NULL, N, MEM_COMMIT, PAGE_READWRITE);
    b = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    w = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    v = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    check(a && b && w && v, "memory");
    fill();
    RtlZeroMemory(b, 2 * N);
    RtlZeroMemory(w, 2 * N);
    RtlZeroMemory(v, 2 * N);
    Sleep(2000);                /* the desktop has settled */
    cost();
    wide(0);
    gap_start();
    measure();
    wide(1);
    from_file();
    interleave();
    gap_stop();
    debug_out("CALLGAP done\r\n");
    ExitProcess(0);
}
