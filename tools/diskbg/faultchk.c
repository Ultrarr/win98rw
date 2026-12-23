/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b. What a program hears when the disk fails, on a disk served by
 * scripts/faultdisk.py (scripts/diskfault.sh runs it). FAULTCHK D: makes
 * the disk fail and reports each result; FAULTCHK D: verify reads the
 * files after a restart. FAULTCHK D: busy fails flushes that other threads
 * run beside: a large file, two flushes at once, a handle closed during
 * its flush. FAULTCHK D: silent has a read and a write that the drive
 * answers later than the kernel waits. Only disposable disks. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static char drive[] = "D:";
static BYTE data[65536], back[65536];
static int bad;

void *memset(void *p, int c, size_t n)
{
    void *d = p;
    __asm__ volatile ("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return p;
}

static void say(const char *format, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, format);
    wvsprintfA(line, format, ap);
    va_end(ap);
    for (const char *s = line; *s; s++)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static const char *name(const char *s)
{
    static char full[2][64];
    static int k;
    k ^= 1;
    wsprintfA(full[k], "%s\\%s", drive, s);
    return full[k];
}

static HANDLE file(const char *s, DWORD how)
{
    HANDLE h = CreateFileA(name(s), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        say("FAULTCHK FAIL open %s error %lu\r\n", s, GetLastError());
        ExitProcess(2);
    }
    return h;
}

/* 0, or the error of the call */
static DWORD put(HANDLE h, DWORD at, DWORD n)
{
    DWORD done = 0;
    for (DWORD i = 0; i < n; i++)
        data[i] = (BYTE)((at + i) * 7 + ((at + i) >> 8));
    SetFilePointer(h, at, NULL, FILE_BEGIN);
    SetLastError(0);
    if (WriteFile(h, data, n, &done, NULL) && done == n)
        return 0;
    return GetLastError() ? GetLastError() : ~0u;
}

static DWORD commit(HANDLE h)
{
    SetLastError(0);
    return FlushFileBuffers(h) ? 0 : GetLastError() ? GetLastError() : ~0u;
}

static void fault(const char *what)
{
    static DWORD seq;
    char sector[512];
    DWORD n;
    HANDLE h = file("FAULT.CMD", OPEN_ALWAYS);
    ZeroMemory(sector, sizeof sector);
    wsprintfA(sector, "W98FAULT %lu %s", ++seq, what);
    WriteFile(h, sector, sizeof sector, &n, NULL);
    commit(h);
    CloseHandle(h);
    Sleep(500);
}

static void result(const char *what, DWORD got, int want_error)
{
    if ((got != 0) != want_error)
        bad = 1;
    say("FAULTCHK %s error=%lu %s\r\n", what, got, (got != 0) == want_error ? "ok" : "WRONG");
}

static void length(const char *s, DWORD want)
{
    HANDLE h = file(s, OPEN_EXISTING);
    DWORD n = 0, size = GetFileSize(h, NULL), wrong = 0;
    ReadFile(h, back, sizeof back, &n, NULL);
    for (DWORD i = 0; i < n; i++)
        wrong += back[i] != (BYTE)(i * 7 + (i >> 8));
    CloseHandle(h);
    if (size != want || n != want || wrong)
        bad = 1;
    say("FAULTCHK %s size=%lu want=%lu wrong=%lu %s\r\n", s, size, want, wrong,
        size == want && n == want && !wrong ? "ok" : "WRONG");
}

/* push every clean sector out of the cache with small reads */
static void evict(void)
{
    DWORD n;
    HANDLE h = file("BIG.DAT", OPEN_EXISTING);
    while (ReadFile(h, back, 4096, &n, NULL) && n)
        ;
    CloseHandle(h);
}

/* ------------------------------------------- flushes others run beside */

static volatile DWORD quit, turns;

static DWORD WINAPI spin(void *arg)
{
    (void)arg;
    while (!quit)
        turns++;
    return 0;
}

struct job { HANDLE h; volatile DWORD in, err; };

static DWORD WINAPI flusher(void *p)
{
    struct job *j = p;
    j->in = 1;
    j->err = commit(j->h);
    return 0;
}

static HANDLE flushing(struct job *j, HANDLE h)
{
    j->h = h;
    j->in = j->err = 0;
    HANDLE t = CreateThread(NULL, 0, flusher, j, 0, NULL);
    while (!j->in)
        Sleep(0);
    return t;
}

static void joined(HANDLE t)
{
    WaitForSingleObject(t, 30000);
    CloseHandle(t);
}

/* 256 KiB in the cache from at on */
static void large(HANDLE h, DWORD at)
{
    for (DWORD i = 0; i < 4; i++)
        result("write", put(h, at + i * 65536, 65536), 0);
}

static void busy(void)
{
    struct job a, b;
    DWORD id, before;
    HANDLE s = CreateThread(NULL, 0, spin, NULL, 0, &id);

    HANDLE h = file("BUSY1.DAT", CREATE_ALWAYS);
    large(h, 0);
    fault("write 1");               /* its own commit writes the file above */
    large(h, 262144);
    before = turns;
    result("busy, failed transfer", commit(h), 1);
    result("others waited", turns == before, 0);
    result("busy, commit again", commit(h), 0);
    fault("flush 1");
    large(h, 524288);
    result("busy, failed drive flush", commit(h), 1);
    result("busy, commit again", commit(h), 0);

    /* both flushes began before the failure: both hear of it */
    HANDLE g = file("BUSY2.DAT", CREATE_ALWAYS);
    fault("flush 1");
    large(h, 0);
    large(g, 0);
    HANDLE t = flushing(&a, h), u = flushing(&b, g);
    joined(t);
    joined(u);
    say("FAULTCHK two flushes error=%lu %lu\r\n", a.err, b.err);
    result("first of two flushes", a.err, 1);
    result("second of two flushes", b.err, 1);
    result("busy, commit again", commit(h), 0);
    result("busy, commit again", commit(g), 0);

    /* closed meanwhile: the result is still the disk's */
    fault("write 1");
    large(g, 262144);
    t = flushing(&b, g);
    CloseHandle(g);
    joined(t);
    result("closed during a flush that fails", b.err, 1);
    g = file("BUSY2.DAT", OPEN_EXISTING);
    result("busy, commit again", commit(g), 0);
    CloseHandle(g);
    CloseHandle(h);
    fault("off");
    quit = 1;
    joined(s);
}

static void lengths(const char *s, DWORD want)
{
    HANDLE h = file(s, OPEN_EXISTING);
    DWORD size = GetFileSize(h, NULL), wrong = 0, n;
    for (DWORD at = 0; at < size; at += 65536) {
        ReadFile(h, back, sizeof back, &n, NULL);
        for (DWORD i = 0; i < n; i++)
            wrong += back[i] != (BYTE)((at + i) * 7 + ((at + i) >> 8));
    }
    CloseHandle(h);
    if (size != want || wrong)
        bad = 1;
    say("FAULTCHK %s size=%lu want=%lu wrong=%lu %s\r\n", s, size, want, wrong,
        size == want && !wrong ? "ok" : "WRONG");
}

#define LARGE 160                   /* times 64 KiB: more than the cache can borrow */

/* The kernel gives the drive up, resets it and asks again. A drive left
 * with the old command would hand its data to the reads that follow. */
static void silent(void)
{
    HANDLE h = file("BIG.DAT", CREATE_ALWAYS);
    for (DWORD i = 0; i < LARGE; i++)
        put(h, i * 65536, 65536);
    result("commit", commit(h), 0);
    fault("silent read");
    lengths("BIG.DAT", LARGE * 65536);
    lengths("BIG.DAT", LARGE * 65536);
    fault("silent write");
    result("write", put(h, LARGE * 65536, 65536), 0);
    result("commit, silent transfer", commit(h), 0);
    CloseHandle(h);
    fault("off");
    lengths("BIG.DAT", (LARGE + 1) * 65536);
}

static void run(void)
{
    HANDLE h = file("BIG.DAT", CREATE_ALWAYS);
    for (DWORD i = 0; i < 48; i++)
        put(h, i * 65536, 65536);
    commit(h);
    CloseHandle(h);

    /* the drive takes the data and fails FLUSH CACHE */
    h = file("FLUSH.DAT", CREATE_ALWAYS);
    result("write", put(h, 0, 3000), 0);
    result("commit", commit(h), 0);
    fault("flush 1");
    result("write", put(h, 3000, 3000), 0);
    result("commit, failed drive flush", commit(h), 1);
    result("commit again", commit(h), 0);
    CloseHandle(h);
    fault("off");

    /* a data transfer */
    h = file("WRITE.DAT", CREATE_ALWAYS);
    result("write", put(h, 0, 20000), 0);
    commit(h);
    fault("write 1");
    result("write", put(h, 20000, 20000), 0);
    result("commit, failed transfer", commit(h), 1);
    result("commit again", commit(h), 0);
    CloseHandle(h);
    fault("off");

    /* The directory sector cannot be read once the file is open: first
     * with a write already accepted, then before a write. */
    CreateDirectoryA(name("SUB"), NULL);
    h = file("SUB\\LATE.DAT", CREATE_ALWAYS);
    put(h, 0, 1000);
    commit(h);
    fault("read LATE    DAT");
    result("write", put(h, 1000, 500), 0);
    evict();
    SetLastError(0);
    result("close", CloseHandle(h) ? 0 : GetLastError(), 0);
    fault("off");
    length("SUB\\LATE.DAT", 1500);

    CreateDirectoryA(name("SUB2"), NULL);
    h = file("SUB2\\EARLY.DAT", CREATE_ALWAYS);
    put(h, 0, 1000);
    commit(h);
    fault("read EARLY   DAT");
    evict();
    result("write, directory unreadable", put(h, 1000, 500), 1);
    CloseHandle(h);
    fault("off");
    length("SUB2\\EARLY.DAT", 1000);
}

void start(void)
{
    const char *c = GetCommandLineA();
    int verify = 0, others = 0, late = 0;
    for (; *c; c++) {
        if (c[0] == ' ' && c[1] && c[2] == ':')
            drive[0] = c[1];
        if (c[0] == ' ' && c[1] == 'v')
            verify = 1;
        if (c[0] == ' ' && c[1] == 'b')
            others = 1;
        if (c[0] == ' ' && c[1] == 's')
            late = 1;
    }
    if (late && !verify)
        silent();
    else if (late)
        lengths("BIG.DAT", (LARGE + 1) * 65536);
    else if (others && !verify)
        busy();
    else if (others) {
        lengths("BUSY1.DAT", 786432);
        lengths("BUSY2.DAT", 524288);
    } else if (!verify)
        run();
    else {
        length("FLUSH.DAT", 6000);
        length("WRITE.DAT", 40000);
        length("SUB\\LATE.DAT", 1500);
        length("SUB2\\EARLY.DAT", 1000);
    }
    say("FAULTCHK %s %s\r\n", verify ? "verify" : "run", bad ? "FAIL" : "PASS");
    ExitProcess(bad);
}
