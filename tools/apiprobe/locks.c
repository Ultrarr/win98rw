/* APIPROBE, group locks: byte ranges of a file locked with LockFile, and
 * what reads, writes and locks through other handles, in other processes
 * and by DOS programs (INT 21h AH=5Ch, APIPROBD.COM) get there.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"

#define F path_on("C:\\APILOCK.TMP")
#define GO "C:\\APILOCK.GO"
#define BAD INVALID_HANDLE_VALUE
#define RW (GENERIC_READ | GENERIC_WRITE)
#define SIZE 8192

static BYTE b[SIZE];

static HANDLE file(DWORD access, DWORD share)
{
    return CreateFileA(F, access, share, 0, OPEN_EXISTING, 0, 0);
}

static void make(void)
{
    DWORD k;
    HANDLE h = CreateFileA(F, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    for (DWORD i = 0; i < SIZE; i++)
        b[i] = (BYTE)(i / 100 + 1);
    if (h == BAD || !WriteFile(h, b, SIZE, &k, 0))
        say("API locks no file");
    CloseHandle(h);
}

static BOOL lock5(int un, HANDLE h, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi, const char *what)
{
    CLR;
    BOOL r = un ? UnlockFile(h, lo, hi, nlo, nhi) : LockFile(h, lo, hi, nlo, nhi);
    say("API locks %s %s: %d %s", un ? "unlock" : "lock", what, r, err());
    return r;
}
static BOOL lock(HANDLE h, DWORD at, DWORD n, const char *what) { return lock5(0, h, at, 0, n, 0, what); }
static BOOL unlock(HANDLE h, DWORD at, DWORD n, const char *what) { return lock5(1, h, at, 0, n, 0, what); }

/* n bytes at at: the result, the count, the position after it, and how
 * many bytes of the buffer changed */
static void rd(HANDLE h, DWORD at, DWORD n, const char *what)
{
    DWORD k = 0x77, c = 0;
    memset(b, 0xEE, sizeof b);
    SetFilePointer(h, (LONG)at, 0, FILE_BEGIN);
    CLR;
    BOOL r = ReadFile(h, b, n, &k, 0);
    const char *e = err();
    while (c < sizeof b && b[c] != 0xEE)
        c++;
    say("API locks read %s, %lu at %lu: %d %s count %lu position %lu bytes %lu", what, n, at, r, e, k,
        SetFilePointer(h, 0, 0, FILE_CURRENT), c);
}
static void wr(HANDLE h, DWORD at, DWORD n, const char *what)
{
    DWORD k = 0x77;
    memset(b, 0xCC, sizeof b);
    SetFilePointer(h, (LONG)at, 0, FILE_BEGIN);
    CLR;
    BOOL r = WriteFile(h, b, n, &k, 0);
    const char *e = err();
    say("API locks write %s, %lu at %lu: %d %s count %lu position %lu size %lu", what, n, at, r, e, k,
        SetFilePointer(h, 0, 0, FILE_CURRENT), GetFileSize(h, 0));
}
static void end(HANDLE h, DWORD at, const char *what)
{
    SetFilePointer(h, (LONG)at, 0, FILE_BEGIN);
    CLR;
    BOOL r = SetEndOfFile(h);
    const char *e = err();
    say("API locks end %s at %lu: %d %s size %lu", what, at, r, e, GetFileSize(h, 0));
}

/* ------------------------------------------------- another process */
static HANDLE start_kid(const char *me, const char *how, BOOL inherit)
{
    char line[MAX_PATH + 40];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    wsprintfA(line, "%s /D:%c /LOCKKID=%s", me, drive, how);
    if (!CreateProcessA(0, line, 0, 0, inherit, 0, 0, 0, &si, &pi))
        return 0;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static void end_kid(HANDLE p, const char *what)
{
    DWORD code = 0x9999, w = WaitForSingleObject(p, 15000);
    GetExitCodeProcess(p, &code);
    CloseHandle(p);
    say("API locks process %s: wait %lu result %lx", what, w, code);
}
static void kid(const char *me, const char *how, BOOL inherit, const char *what)
{
    end_kid(start_kid(me, how, inherit), what);
}

/* the other process: its exit code is a digit per call, 0 refused with
 * ERROR_LOCK_VIOLATION, 1 done, 2 another error */
static DWORD digits;
static void did(BOOL r) { digits = digits << 4 | (r ? 1 : GetLastError() == ERROR_LOCK_VIOLATION ? 0 : 2); }

/* A process that inherited a handle, step by step. The letters after the
 * comma, for that handle and, in capitals, for the duplicate it makes with
 * d: l lock ten bytes at 700, r read them, c close; m take the handle the
 * other process has put into APILOCKM instead; s let that process look.
 * Each call of l, r and c is a digit. */
static void heir_kid(HANDLE h, const char *p)
{
    HANDLE dup = 0, m, go = OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK1"), on = OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK2");
    DWORD k;
    for (; *p > ' '; p++) {
        HANDLE f = *p < 'a' ? dup : h;
        switch (*p) {
        case 'd': DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS); break;
        case 'm':
            m = OpenFileMappingA(FILE_MAP_READ, FALSE, "APILOCKM");
            h = *(HANDLE *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
            break;
        case 'l': case 'L': did(LockFile(f, 700, 0, 10, 0)); break;
        case 'r': case 'R':
            SetFilePointer(f, 700, 0, FILE_BEGIN);
            did(ReadFile(f, b, 10, &k, 0));
            break;
        case 'c': case 'C': did(CloseHandle(f)); break;
        case 's':
            SetEvent(go);
            WaitForSingleObject(on, 10000);
        }
    }
}

void lock_kid(const char *cmd)
{
    DWORD k, h = 0;
    const char *p = cmd;
    while (*p != '=')
        p++;
    char op = *++p;
    SetErrorMode(SEM_FAILCRITICALERRORS);
    if (op == 'h' || op == 'g' || op == 'i' || op == 'p') {      /* the handle inherited */
        while (*++p >= '0')
            h = h << 4 | (DWORD)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
    } else
        h = (DWORD)(ULONG_PTR)file(RW, 3);
    HANDLE f = (HANDLE)(ULONG_PTR)h;
    digits = 0xA;
    if (op == 'p')
        heir_kid(f, p + 1);
    if (op == 'h' || op == 'o') {
        SetFilePointer(f, 100, 0, FILE_BEGIN);
        did(ReadFile(f, b, 10, &k, 0));
        SetFilePointer(f, 100, 0, FILE_BEGIN);
        did(WriteFile(f, b, 10, &k, 0));
        did(LockFile(f, 120, 0, 5, 0));
        did(LockFile(f, 500, 0, 5, 0));
        did(UnlockFile(f, 500, 0, 5, 0));
        did(UnlockFile(f, 100, 0, 50, 0));
    } else if (op == 'e' || op == 'c')   /* ends with a lock, closed or not */
        did(LockFile(f, 300, 0, 10, 0));
    else if (op == 'w' || op == 't') {
        did(LockFile(f, 300, 0, 10, 0));
        SetEvent(OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK1"));
        WaitForSingleObject(OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK2"), 10000);
    }
    if (op == 'g' || op == 'i') {       /* locks through it, closes its own or not, waits */
        did(LockFile(f, 700, 0, 10, 0));
        if (op == 'i')
            CloseHandle(f);
        SetEvent(OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK1"));
        WaitForSingleObject(OpenEventA(EVENT_ALL_ACCESS, FALSE, "APILOCK2"), 10000);
    }
    if (op == 'c')
        CloseHandle(f);
    ExitProcess(digits);
}

/* ------------------------------------------------------ DOS programs */
static void dos(const char *how)
{
    char line[80];
    PROCESS_INFORMATION pi;
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;
    DeleteFileA("C:\\APIPROBD.OUT");
    HANDLE g = CreateFileA(GO, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    CloseHandle(g);
    wsprintfA(line, "APIPROBD.COM %s%c", how, drive);
    HANDLE f = file(RW, 3);
    lock(f, 100, 50, how);
    if (!CreateProcessA(0, line, 0, 0, FALSE, 0, 0, 0, &si, &pi)) {
        say("API locks dos %s: not started", how);
        CloseHandle(f);
        return;
    }
    /* it takes GO away when it holds its locks, and waits for it */
    for (int i = 0; i < 200 && GetFileAttributesA(GO) != ~0u; i++)
        Sleep(100);
    rd(f, 400, 10, "with a DOS program's lock");
    wr(f, 400, 10, "with a DOS program's lock");
    lock(f, 405, 1, "over a DOS program's");
    rd(f, 100, 10, "own lock, DOS program there");
    unlock(f, 100, 50, "for the DOS program");
    CloseHandle(CreateFileA(GO, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0));
    DWORD w = WaitForSingleObject(pi.hProcess, 30000), n = 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    rd(f, 400, 10, "DOS program ended");
    lock(f, 400, 10, "DOS program ended");
    CloseHandle(f);
    if (w)
        say("API locks dos %s: no end", how);
    HANDLE h = CreateFileA("C:\\APIPROBD.OUT", GENERIC_READ, 3, 0, OPEN_EXISTING, 0, 0);
    if (h == BAD) {
        say("API locks dos %s: no answer", how);
        return;
    }
    ReadFile(h, b, sizeof b - 1, &n, 0);
    CloseHandle(h);
    b[n] = 0;
    for (char *p = (char *)b; *p;) {
        char *q = p;
        while (*q && *q != '\r')
            q++;
        int more = *q;
        *q = 0;
        say("API locks dos %s", p);
        p = more ? q + 2 : q;
    }
    DeleteFileA("C:\\APIPROBD.OUT");
}

/* ---------------------------------------- inherited handles that close */
/* a process inherits a and does steps (heir_kid); what it keeps locked is
 * looked at through c, another open, and through a at each stop and when
 * it has ended. first: what this process does at the first stop, 'c' close
 * a, 'p' put a duplicate of it into the other process, which inherits
 * nothing. */
static void heir(const char *me, const char *steps, int first, const char *what)
{
    char how[40], t[100];
    SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };
    HANDLE a = CreateFileA(F, RW, 3, first == 'p' ? 0 : &sa, OPEN_EXISTING, 0, 0), c = file(RW, 3), n;
    HANDLE e1 = CreateEventA(0, FALSE, FALSE, "APILOCK1"), e2 = CreateEventA(0, FALSE, FALSE, "APILOCK2");
    HANDLE m = CreateFileMappingA(BAD, 0, PAGE_READWRITE, 0, 4096, "APILOCKM");
    HANDLE *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    int stop = 0;
    wsprintfA(how, "p%lx,%s", (DWORD)(ULONG_PTR)a, steps);
    HANDLE p = start_kid(me, how, first != 'p');
    for (const char *q = steps; *q; q++)
        if (*q == 's') {
            HANDLE w[2] = { e1, p };
            if (WaitForMultipleObjects(2, w, FALSE, 15000) != WAIT_OBJECT_0)
                say("API locks heir, %s: no stop", what);
            if (!stop && first == 'p') {
                DuplicateHandle(GetCurrentProcess(), a, p, &n, 0, FALSE, DUPLICATE_SAME_ACCESS);
                *v = n;
            } else if (!stop && first == 'c') {
                say("API locks heir, %s, close here: %d", what, CloseHandle(a));
                a = 0;
            }
            wsprintfA(t, "heir, %s, stop %d", what, ++stop);
            rd(c, 700, 10, t);
            SetEvent(e2);
        }
    wsprintfA(t, "heir, %s", what);
    end_kid(p, t);
    rd(c, 700, 10, t);
    if (a) {
        wsprintfA(t, "heir, %s, own", what);
        rd(a, 700, 10, t);
        lock(a, 700, 10, t);
        CloseHandle(a);
    }
    wsprintfA(t, "heir, %s, all closed", what);
    lock(c, 700, 10, t);
    UnmapViewOfFile(v);
    CloseHandle(m);
    CloseHandle(e1);
    CloseHandle(e2);
    CloseHandle(c);
}

static void heirs(const char *me)
{
    make();
    heir(me, "dlscsCs", 0, "inherited one first");
    heir(me, "dLsCscs", 0, "duplicate first");
    heir(me, "dlcs", 0, "ends with the duplicate");
    heir(me, "dlCs", 0, "ends with the inherited one");
    heir(me, "lccrs", 0, "closed twice");
    heir(me, "lsrscsr", 'c', "closed by the one before");
    heir(me, "dlscsRsCs", 'c', "closed by the one before, duplicate");
    heir(me, "smlscs", 'p', "a duplicate put into it");
    heir(me, "smdlscsC", 'p', "a duplicate put into it, again");
}

/* ---------------------------------------------------------- the group */
static void ranges(void)
{
    HANDLE a = file(RW, 3), c = file(RW, 3);
    lock(a, 100, 50, "first");
    lock(a, 100, 50, "again, same handle");
    lock(a, 120, 5, "inside, same handle");
    lock(c, 100, 50, "again, other handle");
    lock(c, 149, 1, "last byte, other handle");
    lock(c, 90, 11, "over the start, other handle");
    lock(c, 0, 1000, "around it, other handle");
    lock(c, 90, 10, "up to it, other handle");
    lock(c, 150, 10, "after it, other handle");
    lock(a, 200, 0, "nothing");
    lock(a, 200, 0, "nothing again");
    lock(c, 100, 0, "nothing inside, other handle");
    lock(a, 120, 0, "nothing inside, same handle");
    unlock(a, 200, 0, "nothing");
    unlock(a, 100, 10, "the first part");
    unlock(a, 100, 60, "too much");
    unlock(c, 100, 50, "other handle");
    unlock(a, 100, 50, "exact");
    unlock(a, 100, 50, "exact again");
    unlock(c, 90, 20, "two at once");
    unlock(c, 90, 10, "of the other handle");
    unlock(c, 150, 10, "of the other handle, second");
    lock(a, 100000, 10, "past the end");
    lock(c, 100005, 10, "past the end, other handle");
    unlock(a, 100000, 10, "past the end");
    /* the high halves and the top */
    static const struct { DWORD lo, hi, nlo, nhi; const char *n; } t[] = {
        { 0, 1, 10, 0, "offset 4 GiB" }, { 0, 0, 0, 1, "length 4 GiB" }, { 0, 0, ~0u, ~0u, "everything" },
        { 0, 0, ~0u, 0, "length FFFFFFFF" }, { 0xFFFFFFF0, 0, 0x10, 0, "up to 4 GiB" },
        { 0xFFFFFFF0, 0, 0x11, 0, "one past 4 GiB" }, { 0xFFFFFFF0, 0, 0x20, 0, "past 4 GiB" },
        { 0xFFFFFFFF, 0, 1, 0, "the last byte" }, { 0xFFFFFFFF, 0, 0, 0, "nothing at the top" },
        { 0x80000000, 0, 10, 0, "at 2 GiB" }, { 0, 0x80000000, 1, 0, "offset negative" }, { 1, 0, ~0u, 0, "from 1, FFFFFFFF" },
        { 0, ~0u, 10, 0, "offset high all ones" }, { 0, 0, 10, ~0u, "length high all ones" },
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        BOOL r = lock5(0, a, t[i].lo, t[i].hi, t[i].nlo, t[i].nhi, t[i].n);
        CLR;
        BOOL s = LockFile(c, 0, 0, 1, 0);
        const char *e = err();
        say("API locks then the first byte, other handle: %d %s", s, e);
        if (s)
            UnlockFile(c, 0, 0, 1, 0);
        if (r)
            lock5(1, a, t[i].lo, t[i].hi, t[i].nlo, t[i].nhi, t[i].n);
    }
    /* many */
    int k = 0;
    while (k < 3000 && LockFile(a, (DWORD)k * 2, 0, 1, 0))
        k++;
    say("API locks 3000 of them: %d", k);
    CloseHandle(a);
    CloseHandle(c);
    CLR;
    BOOL r = LockFile(a, 0, 0, 1, 0);
    say("API locks closed handle: %d %s", r, err());
    CLR;
    r = UnlockFile(BAD, 0, 0, 1, 0);
    say("API locks invalid handle: %d %s", r, err());
    CLR;
    HANDLE ev = CreateEventA(0, 0, 0, 0);
    CLR;
    r = LockFile(ev, 0, 0, 1, 0);
    say("API locks event: %d %s", r, err());
    CloseHandle(ev);
}

/* how the file is opened: which handles may lock, and whom it stops */
static void modes(void)
{
    static const struct { DWORD a, s; const char *n; } m[] = {
        { GENERIC_READ, 0, "r/-" }, { GENERIC_READ, 1, "r/R" }, { GENERIC_READ, 3, "r/RW" }, { GENERIC_WRITE, 3, "w/RW" },
        { GENERIC_WRITE, 0, "w/-" }, { RW, 0, "rw/-" }, { RW, 1, "rw/R" }, { 0, 3, "0/RW" },
    };
    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++) {
        HANDLE a = file(m[i].a, m[i].s), c = file(GENERIC_READ, 3);
        lock(a, 100, 50, m[i].n);
        if (c != BAD) {
            rd(c, 100, 10, m[i].n);
            lock(c, 100, 10, "by a reader");
            CloseHandle(c);
        }
        unlock(a, 100, 50, m[i].n);
        CloseHandle(a);
    }
    HFILE f = _lopen(F, OF_READWRITE);
    HANDLE a = (HANDLE)(ULONG_PTR)f, c = file(RW, 3);
    lock(a, 100, 50, "_lopen compatibility");
    rd(c, 100, 10, "_lopen compatibility");
    HFILE g = _lopen(F, OF_READWRITE);
    rd((HANDLE)(ULONG_PTR)g, 100, 10, "both _lopen compatibility");
    _lclose(g);
    CloseHandle(c);
    _lclose(f);
}

static void transfers(void)
{
    HANDLE a = file(RW, 3), c = file(RW, 3);
    lock(a, 100, 50, "for transfers");
    lock(a, 9000, 50, "for transfers past the end");
    static const struct { DWORD at, n; } t[] = {
        { 100, 10 }, { 90, 10 }, { 90, 11 }, { 149, 1 }, { 150, 10 }, { 0, 1000 }, { 120, 0 }, { 8190, 10 }, { 8192, 1000 },
        { 9000, 10 }, { 8000, 2000 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        rd(a, t[i].at, t[i].n, "own");
        rd(c, t[i].at, t[i].n, "other");
    }
    static const struct { DWORD at, n; } w[] = { { 100, 10 }, { 90, 10 }, { 90, 11 }, { 149, 1 }, { 150, 10 }, { 0, 1000 }, { 9000, 10 }, { 8192, 900 } };
    for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) {
        wr(c, w[i].at, w[i].n, "other");
        if (w[i].at < 8192)
            wr(a, w[i].at, w[i].n, "own");
    }
    /* a big transfer whose far end is locked */
    CloseHandle(a);
    CloseHandle(c);
    make();
    a = file(RW, 3), c = file(RW, 3);
    {
        DWORD k = 0x77;
        BYTE *big = VirtualAlloc(0, 200000, MEM_COMMIT, PAGE_READWRITE);
        WriteFile(a, big, 200000, &k, 0);
        lock(a, 150000, 10, "far in a big file");
        SetFilePointer(c, 0, 0, FILE_BEGIN);
        CLR;
        k = 0x77;
        BOOL r = ReadFile(c, big, 200000, &k, 0);
        const char *e = err();
        say("API locks big read: %d %s count %lu position %lu", r, e, k, SetFilePointer(c, 0, 0, FILE_CURRENT));
        SetFilePointer(c, 0, 0, FILE_BEGIN);
        CLR;
        k = 0x77;
        r = WriteFile(c, big, 200000, &k, 0);
        e = err();
        say("API locks big write: %d %s count %lu position %lu", r, e, k, SetFilePointer(c, 0, 0, FILE_CURRENT));
        CLR;
        r = CopyFileA(F, path_on("C:\\APILOCK2.TMP"), FALSE);
        e = err();
        say("API locks CopyFile: %d %s there %d", r, e, GetFileAttributesA(path_on("C:\\APILOCK2.TMP")) != ~0u);
        DeleteFileA(path_on("C:\\APILOCK2.TMP"));
        OVERLAPPED o;
        memset(&o, 0, sizeof o);
        o.Offset = 150000;
        CLR;
        k = 0x77;
        r = ReadFile(c, big, 10, &k, &o);
        e = err();
        say("API locks read with an offset: %d %s count %lu internal %lx %lu", r, e, k, (DWORD)o.Internal, (DWORD)o.InternalHigh);
        CLR;
        LONG l = _hread((HFILE)(ULONG_PTR)c, big, 200000);
        say("API locks _hread: %ld %s", l, err());
        CLR;
        UINT u = _lread((HFILE)(ULONG_PTR)c, big, 10);
        say("API locks _lread: %u %s", u, err());
        /* mappings */
        HANDLE m;
        CLR;
        m = CreateFileMappingA(c, 0, PAGE_READWRITE, 0, 0, 0);
        say("API locks mapping: %d %s", m != 0, err());
        CLR;
        BYTE *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
        say("API locks view: %d %s", v != 0, err());
        if (v) {
            /* the two ask with a handler of their own: a page that cannot
             * be read is an exception */
            BOOL first = IsBadReadPtr(v, 1), locked = IsBadReadPtr((v + 150000), 1),
                 page = IsBadReadPtr((v + 150000 - 150000 % 4096), 1), next = IsBadReadPtr((v + 160000), 1);
            say("API locks view cannot be read: start %d, locked %d, its page %d, after it %d", first, locked, page, next);
            BYTE y = 9;
            if (!first) {
                v[1] = 5;
                CLR;
                r = FlushViewOfFile(v, 0);
                e = err();
                SetFilePointer(a, 1, 0, FILE_BEGIN);
                ReadFile(a, &y, 1, &k, 0);
                say("API locks view: flush %d %s, in the file %d", r, e, y);
            }
            unlock(a, 150000, 10, "under the view");
            locked = IsBadReadPtr((v + 150000), 1);
            say("API locks view unlocked: %d", locked);
            lock(a, 150000, 10, "under the view read");
            if (!locked) {
                v[150001] = 6;
                CLR;
                r = FlushViewOfFile(v, 0);
                e = err();
                SetFilePointer(a, 150001, 0, FILE_BEGIN);
                ReadFile(a, &y, 1, &k, 0);
                say("API locks view locked again: byte %d, flush %d %s, in the file %d", v[150001], r, e, y);
            }
            UnmapViewOfFile(v);
        }
        CloseHandle(m);
        m = CreateFileMappingA(a, 0, PAGE_READWRITE, 0, 0, 0);
        v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
        say("API locks view of the owner cannot be read: %d", IsBadReadPtr(v + 150000, 1));
        UnmapViewOfFile(v);
        CloseHandle(m);
        VirtualFree(big, 0, MEM_RELEASE);
    }
    CloseHandle(a);
    CloseHandle(c);
    make();
    a = file(RW, 3), c = file(RW, 3);
    lock(a, 9000, 100, "past the end");
    end(c, 8100, "lock past the end, other");
    end(c, 9000, "up to it, other");
    end(c, 8192, "back, other");
    wr(c, 9200, 10, "other, the lock in the gap");
    end(c, 8192, "over it, other");
    end(a, 8192, "over it, own");
    unlock(a, 9000, 100, "past the end");
    lock(a, 5000, 100, "for the end");
    end(c, 8000, "after it, other");
    end(c, 5100, "just after it, other");
    end(c, 5099, "inside, other");
    end(c, 4000, "before it, other");
    end(c, 9000, "growing, other");
    end(a, 5050, "inside, own");
    end(a, 4000, "before it, own");
    end(c, 6000, "growing over it, other");
    CLR;
    BOOL r = DeleteFileA(F);
    say("API locks delete: %d %s", r, err());
    CLR;
    HANDLE t2 = CreateFileA(F, RW, 3, 0, TRUNCATE_EXISTING, 0, 0);
    const char *e = err();
    say("API locks truncate by name: %d %s size %lu", t2 != BAD, e, GetFileSize(a, 0));
    if (t2 != BAD)
        CloseHandle(t2);
    CLR;
    FILETIME ft = { 0, 0x01BF0000 };
    r = SetFileTime(c, 0, 0, &ft);
    say("API locks time: %d %s", r, err());
    CLR;
    r = FlushFileBuffers(c);
    say("API locks flush: %d %s", r, err());
    CloseHandle(a);
    CloseHandle(c);
}

static void ends(const char *me)
{
    make();
    HANDLE a = file(RW, 3), c = file(RW, 3), d = 0;
    char how[16];
    lock(a, 100, 50, "to be closed");
    lock(c, 200, 50, "the other's");
    CloseHandle(a);
    rd(c, 100, 10, "closed");
    lock(c, 100, 10, "closed");
    a = file(RW, 3);
    rd(a, 200, 10, "opened again");
    CloseHandle(a);
    a = file(RW, 3);
    rd(a, 200, 10, "another closed");
    /* duplicates */
    lock(a, 400, 50, "to be duplicated");
    DuplicateHandle(GetCurrentProcess(), a, GetCurrentProcess(), &d, 0, TRUE, DUPLICATE_SAME_ACCESS);
    rd(d, 400, 10, "duplicate");
    wr(d, 400, 10, "duplicate");
    lock(d, 420, 10, "duplicate, inside");
    CloseHandle(a);
    rd(c, 400, 10, "original closed");
    unlock(d, 400, 50, "through the duplicate");
    rd(c, 400, 10, "unlocked through the duplicate");
    lock(d, 400, 50, "through the duplicate");
    CloseHandle(d);
    rd(c, 400, 10, "both closed");
    CloseHandle(c);
    /* a handle in another process */
    SECURITY_ATTRIBUTES sa = { sizeof sa, 0, TRUE };
    a = CreateFileA(F, RW, 3, &sa, OPEN_EXISTING, 0, 0);
    lock(a, 100, 50, "for a process");
    kid(me, "o", FALSE, "that opens it");
    wsprintfA(how, "h%lx", (DWORD)(ULONG_PTR)a);
    kid(me, how, TRUE, "that inherits it");
    c = file(RW, 3);
    rd(c, 100, 10, "after the heir ended");
    rd(a, 100, 10, "own, after the heir ended");
    unlock(a, 100, 50, "after the heir ended");
    for (int i = 0; i < 2; i++) {
        HANDLE e1 = CreateEventA(0, FALSE, FALSE, "APILOCK1"), e2 = CreateEventA(0, FALSE, FALSE, "APILOCK2");
        wsprintfA(how, "%c%lx", i ? 'i' : 'g', (DWORD)(ULONG_PTR)a);
        HANDLE p = start_kid(me, how, TRUE);
        WaitForSingleObject(e1, 15000);
        rd(a, 700, 10, i ? "own, the heir locked and closed" : "own, the heir locked");
        rd(c, 700, 10, i ? "other, the heir locked and closed" : "other, the heir locked");
        unlock(a, 700, 10, "what the heir locked");
        SetEvent(e2);
        end_kid(p, "that locks what it inherits");
        rd(a, 700, 10, "own, the heir ended with its lock");
        rd(c, 700, 10, "other, the heir ended with its lock");
        unlock(a, 700, 10, "what the heir left");
        CloseHandle(e1);
        CloseHandle(e2);
    }
    /* locks a process leaves */
    kid(me, "e", FALSE, "that ends with a lock");
    rd(c, 300, 10, "process ended with a lock");
    kid(me, "c", FALSE, "that closes with a lock");
    rd(c, 300, 10, "process closed with a lock");
    for (int i = 0; i < 2; i++) {
        HANDLE e1 = CreateEventA(0, FALSE, FALSE, "APILOCK1"), e2 = CreateEventA(0, FALSE, FALSE, "APILOCK2");
        HANDLE p = start_kid(me, i ? "t" : "w", FALSE);
        DWORD w = WaitForSingleObject(e1, 15000);
        say("API locks process has it: %lu", w);
        rd(c, 300, 10, "a process has it");
        wr(c, 300, 10, "a process has it");
        lock(c, 309, 5, "a process has it");
        if (i)
            TerminateProcess(p, 0xB);
        else
            SetEvent(e2);
        end_kid(p, i ? "terminated with a lock" : "that waited with a lock");
        rd(c, 300, 10, i ? "process terminated" : "process ended");
        CloseHandle(e1);
        CloseHandle(e2);
    }
    CloseHandle(a);
    CloseHandle(c);
}

/* What a program sees that leaves the error mode alone: Windows may put up
 * a box. Only when asked for (/G:lockbox). */
void lockbox(void)
{
    make();
    HANDLE a = file(RW, 3), c = file(RW, 3);
    lock(a, 100, 50, "for the box");
    say("INFO locks lock now");
    lock(c, 100, 50, "box");
    say("INFO locks read now");
    rd(c, 100, 10, "box");
    say("INFO locks write now");
    wr(c, 100, 10, "box");
    CloseHandle(a);
    CloseHandle(c);
    DeleteFileA(F);
}

/* a file on a CD (D:, or the drive after the one /D: names), when there is one */
static void cd(void)
{
    static char n[2][16] = { "D:\\AUTORUN.INF", "D:\\README.TXT" };
    n[0][0] = n[1][0] = (char)(drive + 1);
    for (int i = 0; i < 2; i++) {
        HANDLE a = CreateFileA(n[i], GENERIC_READ, 3, 0, OPEN_EXISTING, 0, 0), c = CreateFileA(n[i], GENERIC_READ, 3, 0, OPEN_EXISTING, 0, 0);
        if (a == BAD)
            continue;
        lock(a, 0, 5, "on a CD");
        lock(c, 0, 5, "on a CD, other handle");
        rd(c, 0, 5, "on a CD, other");
        unlock(c, 0, 5, "on a CD, other handle");
        unlock(a, 0, 5, "on a CD");
        unlock(a, 0, 5, "on a CD again");
        lock(a, 0, 0, "on a CD, nothing");
        lock5(0, a, 0, 1, 1, 0, "on a CD, high");
        CloseHandle(a);
        CloseHandle(c);
        break;
    }
}

void locks(const char *me)
{
    UINT was = SetErrorMode(SEM_FAILCRITICALERRORS);
    make();
    cd();
    ranges();
    modes();
    transfers();
    ends(me);
    heirs(me);
    make();
    dos("L");
    dos("N");
    DeleteFileA(F);
    DeleteFileA(GO);
    SetErrorMode(was);
}
