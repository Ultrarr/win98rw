/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08b: how long one call into a shared system DLL holds the others up when
 * it only computes on the caller's memory. A peer process counts and a
 * high-priority thread sleeps 10 ms at a time, as in LOADGAP. Every result is
 * checked against one worked out here. Then other threads are let in at every
 * instruction of short calls (the trap flag) and at the timer's ticks
 * of long ones, threads and a program end inside them, and a source faults
 * or comes from the disk. Run through PROBE=CALLGAP scripts/wndgap.sh. */
#include <windows.h>

/* KERNEL32's own, not the compiler's */
#undef RtlMoveMemory
#undef RtlZeroMemory
__declspec(dllimport) void WINAPI RtlMoveMemory(void *, const void *, SIZE_T);
__declspec(dllimport) void WINAPI RtlZeroMemory(void *, SIZE_T);

#define N (1024 * 1024)

struct shared { volatile DWORD ready, stop, active, seen, rounds, gap, last; };
static struct shared *s;
static volatile DWORD quit, ticks, late;

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[240];
        wsprintfA(line, "CALLGAP FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static DWORD since(DWORD now, DWORD last) { return (LONG)(now - last) > 0 ? now - last : 0; }

static void peer(void)
{
    s->ready = 1;
    while (!s->stop) {
        if (!s->active) {
            Sleep(1);
            continue;
        }
        DWORD now = GetTickCount();
        if (!s->active)
            continue;
        DWORD gap = since(now, s->last);
        if (gap > s->gap)
            s->gap = gap;
        s->last = now;
        ++s->rounds;
        s->seen = 1;
    }
}

static DWORD WINAPI ticker(void *arg)
{
    (void)arg;
    while (!quit) {
        DWORD t = GetTickCount();
        Sleep(10);
        DWORD dt = since(GetTickCount(), t);
        if (dt > 10 && dt - 10 > late)
            late = dt - 10;
        ++ticks;
    }
    return 0;
}

static DWORD begin(void)
{
    s->seen = 0;
    s->last = GetTickCount();
    s->active = 1;
    while (!s->seen)
        Sleep(1);
    s->rounds = s->gap = 0;
    ticks = late = 0;
    return s->last = GetTickCount();
}

static void end(const char *label, DWORD start)
{
    DWORD now = GetTickCount();
    s->active = 0;
    DWORD tail = since(now, s->last), gap = s->gap, count = s->rounds;
    Sleep(20);                  /* the ticker reports its last wake */
    char line[160];
    wsprintfA(line, "CALLGAP %s ms=%lu gap_ms=%lu late_ms=%lu ticks=%lu peer=%lu\r\n", label,
              since(now, start), tail > gap ? tail : gap, late, ticks, count);
    emit(line);
}

/* text of bytes that code page 1252 and UTF-16 hold alike, and its UTF-8 */
static BYTE *a, *b;
static WCHAR *w;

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
enum { TO_WIDE, TO_BYTES, COMPARE, MAP, TYPES };
struct conv {
    BYTE call;
    WORD cp;                    /* TYPES: which types */
    DWORD flags;
    const void *src;
    short n, room;
    char def;                   /* 0: none given */
    const char *other;          /* COMPARE: the second string, room its length */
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
};
#define NCONV (sizeof convs / sizeof convs[0])
struct done { DWORD n, error; BOOL used; BYTE out[128]; };

static DWORD __cdecl convert(void *p)
{
    struct { const struct conv *c; struct done *d; int step; } *q = p;
    const struct conv *c = q->c;
    struct done *d = q->d;
    for (int i = 0; i < (int)sizeof d->out; i++)
        d->out[i] = 0x55;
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
    else if (c->call == TO_BYTES)
        n = WideCharToMultiByte(c->cp, c->flags, c->src, c->n, room ? (LPSTR)d->out : NULL, room,
                                c->def ? &c->def : NULL, c->cp == CP_UTF8 ? NULL : &d->used);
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
    emit(line);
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

    /* every instruction; Windows 98 SE's call, stepped, answers with an
     * error (87), so only ours */
    int ours = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_NlsTables") != NULL;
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
    emit(line);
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
}

#define TIMED(label, call) do { DWORD t_ = begin(); r = (int)(call); end(label, t_); } while (0)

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
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "CallGap");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    if (lstrcmpiA(GetCommandLineA(), "CALLGAP.EXE peer") == 0) {
        peer();
        ExitProcess(0);
    }
    if (lstrcmpiA(GetCommandLineA(), "CALLGAP.EXE busy") == 0)
        busy();
    emit("CALLGAP start\r\n");
    a = VirtualAlloc(NULL, N, MEM_COMMIT, PAGE_READWRITE);
    b = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    w = VirtualAlloc(NULL, 2 * N, MEM_COMMIT, PAGE_READWRITE);
    check(a && b && w, "memory");
    fill();
    RtlZeroMemory(b, 2 * N);
    RtlZeroMemory(w, 2 * N);
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    check(period != NULL, "WINMM");
    ((UINT (WINAPI *)(UINT))period)(1);
    Sleep(2000);                /* the desktop has settled */
    cost();
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "CALLGAP.EXE peer";
    check(CreateProcessA("C:\\CALLGAP.EXE", cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "peer");
    while (!s->ready)
        Sleep(1);
    HANDLE tick = CreateThread(NULL, 0, ticker, NULL, 0, NULL);
    check(tick && SetThreadPriority(tick, THREAD_PRIORITY_TIME_CRITICAL), "ticker");
    measure();
    from_file();
    interleave();
    s->stop = quit = 1;
    WaitForSingleObject(pi.hProcess, 5000);
    emit("CALLGAP done\r\n");
    ExitProcess(0);
}
