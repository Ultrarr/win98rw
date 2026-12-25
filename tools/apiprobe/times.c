/* APIPROBE, group times: the three times of a file as GetFileTime,
 * GetFileInformationByHandle and FindFirstFile tell them, and what changes
 * them. The times are local; "now" is within ten seconds of the clock.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"

#define F path_on("C:\\APITIMES.TMP")
#define G path_on("C:\\APITIME2.TMP")
#define BAD INVALID_HANDLE_VALUE
#define RDWR (GENERIC_READ | GENERIC_WRITE)

static ULONGLONG u64_of(const FILETIME *ft) { return (ULONGLONG)ft->dwHighDateTime << 32 | ft->dwLowDateTime; }

/* A file was written to and not closed: its entry may be brought up to
 * date at any moment, and only then its times change. Those lines take the
 * times of before (old_file) and of now for the same. */
static int pending;

/* a time as text; good until eight more calls */
static const char *text(const FILETIME *utc)
{
    static char bufs[8][40];
    static int turn;
    char *b = bufs[turn++ & 7];
    FILETIME l, n;
    SYSTEMTIME st;
    if (!utc->dwLowDateTime && !utc->dwHighDateTime)
        return "0";
    FileTimeToLocalFileTime(utc, &l);
    GetLocalTime(&st);
    SystemTimeToFileTime(&st, &n);
    LONGLONG d = (LONGLONG)(u64_of(&n) - u64_of(&l));
    if (d > -100000000 && d < 100000000)
        return pending ? "old or now" : "now";
    st.wHour = st.wMinute = st.wSecond = st.wMilliseconds = 0;
    SystemTimeToFileTime(&st, &n);
    if (u64_of(&n) == u64_of(&l))
        return pending ? "old or now" : "today";
    if (!FileTimeToSystemTime(&l, &st))
        return "bad";
    if (pending && ((st.wYear == 2002 && st.wMonth == 3) || st.wYear == 2003))
        return "old or now";
    wsprintfA(b, "%d-%02d-%02d %02d.%02d.%02d.%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
              st.wMilliseconds);
    return b;
}

static FILETIME at(int y, int mo, int d, int h, int mi, int s, int ms)
{
    SYSTEMTIME st = { (WORD)y, (WORD)mo, 0, (WORD)d, (WORD)h, (WORD)mi, (WORD)s, (WORD)ms };
    FILETIME l, u;
    SystemTimeToFileTime(&st, &l);
    LocalFileTimeToFileTime(&l, &u);
    return u;
}

static HANDLE op(const char *n, DWORD access, DWORD disp)
{
    CLR;
    return CreateFileA(n, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, disp, 0, NULL);
}

static void by_handle(const char *what, HANDLE h)
{
    FILETIME c, a, w;
    BY_HANDLE_FILE_INFORMATION i;
    CLR;
    if (GetFileTime(h, &c, &a, &w))
        say("API times %s, GetFileTime: made %s, used %s, written %s", what, text(&c), text(&a), text(&w));
    else
        say("API times %s, GetFileTime: failed %s", what, err());
    CLR;
    if (GetFileInformationByHandle(h, &i))
        say("API times %s, by handle: made %s, used %s, written %s", what, text(&i.ftCreationTime), text(&i.ftLastAccessTime),
            text(&i.ftLastWriteTime));
    else
        say("API times %s, by handle: failed %s", what, err());
}

static void by_name(const char *what, const char *n)
{
    WIN32_FIND_DATAA d;
    CLR;
    HANDLE f = FindFirstFileA(n, &d);
    if (f == BAD) {
        say("API times %s, by name: failed %s", what, err());
        return;
    }
    FindClose(f);
    say("API times %s, by name: made %s, used %s, written %s", what, text(&d.ftCreationTime), text(&d.ftLastAccessTime),
        text(&d.ftLastWriteTime));
}

/* the handle's times, then the directory's before and after it closes */
static void end(const char *what, HANDLE h)
{
    char s[80];
    by_handle(what, h);
    wsprintfA(s, "%s, open", what);
    by_name(s, F);
    CloseHandle(h);
    pending = 0;
    wsprintfA(s, "%s, closed", what);
    by_name(s, F);
}

static void set(const char *what, HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *w)
{
    CLR;
    BOOL r = SetFileTime(h, c, a, w);
    const char *e = err();
    say("API times %s, SetFileTime: %d %s", what, r != 0, e);
}

/* F with three old times */
static void old_file(void)
{
    FILETIME c = at(2001, 2, 3, 4, 5, 6, 0), a = at(2002, 3, 4, 0, 0, 0, 0), w = at(2003, 4, 5, 6, 7, 8, 0);
    DWORD k;
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(F);
    HANDLE h = op(F, RDWR, CREATE_NEW);
    WriteFile(h, "some text", 9, &k, NULL);
    CloseHandle(h);
    h = op(F, RDWR, OPEN_EXISTING);
    SetFileTime(h, &c, &a, &w);
    CloseHandle(h);
}

static void no_file(const char *what, HANDLE h)
{
    FILETIME t = at(2001, 2, 3, 4, 5, 6, 0), g;
    CLR;
    BOOL r = GetFileTime(h, &g, NULL, NULL);
    const char *e = err();
    say("API times %s, GetFileTime: %d %s", what, r != 0, e);
    set(what, h, &t, &t, &t);
}

void times(void)
{
    const FILETIME c = at(2001, 2, 3, 4, 5, 7, 129), a = at(2002, 3, 4, 5, 6, 9, 500), w = at(2003, 4, 5, 6, 7, 9, 500);
    const FILETIME zero = { 0, 0 };
    char b[16];
    DWORD k;
    HANDLE h, g;

    DeleteFileA(F);
    h = op(F, RDWR, CREATE_NEW);
    end("new", h);
    h = op(F, RDWR, OPEN_EXISTING);
    set("all three", h, &c, &a, &w);
    g = op(F, GENERIC_READ, OPEN_EXISTING);
    by_handle("all three, another handle", g);
    CloseHandle(g);
    end("all three", h);
    end("all three, again", op(F, GENERIC_READ, OPEN_EXISTING));

    static const char *const one[] = { "nothing", "made", "used", "written" };
    for (int i = 0; i < 4; i++) {
        old_file();
        h = op(F, RDWR, OPEN_EXISTING);
        set(one[i], h, i == 1 ? &c : NULL, i == 2 ? &a : NULL, i == 3 ? &w : NULL);
        end(one[i], h);
    }

    /* what a time is rounded to, and which there are */
    static const struct { short y, mo, d, h, mi, s, ms; } ts[] = {
        { 1999, 5, 6, 7, 8, 10, 0 }, { 1999, 5, 6, 7, 8, 10, 4 }, { 1999, 5, 6, 7, 8, 10, 6 }, { 1999, 5, 6, 7, 8, 10, 10 }, { 1999, 5, 6, 7, 8, 10, 999 },
        { 1999, 5, 6, 7, 8, 11, 0 }, { 1999, 5, 6, 7, 8, 11, 994 }, { 1999, 5, 6, 7, 8, 11, 999 }, { 1999, 12, 31, 23, 59, 59, 999 },
        { 1979, 12, 31, 23, 59, 59, 0 }, { 1980, 1, 1, 0, 0, 0, 0 }, { 1970, 1, 1, 0, 0, 0, 0 }, 
        { 2098, 5, 6, 7, 8, 10, 0 }, { 2099, 12, 31, 23, 59, 58, 0 }, { 2100, 1, 1, 0, 0, 0, 0 }, { 2108, 1, 1, 0, 0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof ts / sizeof ts[0]; i++) {
        FILETIME t = at(ts[i].y, ts[i].mo, ts[i].d, ts[i].h, ts[i].mi, ts[i].s, ts[i].ms);
        char s[60];
        for (int j = 1; j < 4; j++) {
            old_file();
            h = op(F, RDWR, OPEN_EXISTING);
            wsprintfA(s, "%s as %s", one[j], text(&t));
            set(s, h, j == 1 ? &t : NULL, j == 2 ? &t : NULL, j == 3 ? &t : NULL);
            by_handle(s, h);
            CloseHandle(h);
        }
        WORD dd = 0, dt = 0;
        FILETIME l;
        FileTimeToLocalFileTime(&t, &l);
        CLR;
        BOOL r = FileTimeToDosDateTime(&l, &dd, &dt);
        const char *e = err();
        say("API times %s, FileTimeToDosDateTime: %d %s %04x %04x", text(&t), r != 0, e, dd, dt);
    }
    for (int j = 1; j < 4; j++) {
        char s[40];
        old_file();
        h = op(F, RDWR, OPEN_EXISTING);
        wsprintfA(s, "%s as 0", one[j]);
        set(s, h, j == 1 ? &zero : NULL, j == 2 ? &zero : NULL, j == 3 ? &zero : NULL);
        end(s, h);
    }

    /* what reading and writing do */
    old_file();
    by_name("old", F);
    end("opened to read", op(F, GENERIC_READ, OPEN_EXISTING));
    old_file();
    end("opened to write", op(F, RDWR, OPEN_EXISTING));
    old_file();
    h = op(F, GENERIC_READ, OPEN_EXISTING);
    ReadFile(h, b, 4, &k, NULL);
    end("read", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    ReadFile(h, b, 4, &k, NULL);
    end("read, open to write", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    WriteFile(h, "new", 3, &k, NULL);
    pending = 1;
    by_handle("written, before a flush", h);
    pending = 0;
    FlushFileBuffers(h);
    end("written to", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    SetFilePointer(h, 100, NULL, FILE_BEGIN);
    SetEndOfFile(h);
    pending = 1;
    end("made longer", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    WriteFile(h, "new", 3, &k, NULL);
    set("written, then set", h, &c, &a, &w);
    end("written, then set", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    set("set, then written", h, &c, &a, &w);
    WriteFile(h, "new", 3, &k, NULL);
    pending = 1;
    end("set, then written", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    WriteFile(h, "new", 3, &k, NULL);
    set("written, then used set", h, NULL, &a, NULL);
    pending = 1;
    end("written, then used set", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    set("used set, then read", h, NULL, &a, NULL);
    ReadFile(h, b, 4, &k, NULL);
    end("used set, then read", h);
    old_file();
    pending = 1;
    end("CREATE_ALWAYS", op(F, RDWR, CREATE_ALWAYS));
    old_file();
    pending = 1;
    end("TRUNCATE_EXISTING", op(F, RDWR, TRUNCATE_EXISTING));

    /* another handle's close */
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    g = op(F, GENERIC_READ, OPEN_EXISTING);
    set("two handles", h, NULL, &a, NULL);
    CloseHandle(h);
    by_name("two handles, one closed", F);
    CloseHandle(g);
    by_name("two handles, both closed", F);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    set("used set, written, flushed", h, NULL, &a, NULL);
    WriteFile(h, "new", 3, &k, NULL);
    FlushFileBuffers(h);
    end("used set, written, flushed", h);
    old_file();
    h = op(F, RDWR, OPEN_EXISTING);
    FILETIME odd = at(1975, 1, 1, 0, 0, 0, 0);
    set("one of three is bad", h, &c, &odd, &w);
    end("one of three is bad", h);
    old_file();
    h = op(F, GENERIC_READ, OPEN_EXISTING);
    set("read handle, nothing", h, NULL, NULL, NULL);
    set("read handle, a bad time", h, NULL, &odd, NULL);
    CloseHandle(h);

    /* by name */
    old_file();
    DeleteFileA(G);
    CopyFileA(F, G, FALSE);
    by_name("a copy", G);
    by_name("copied from", F);
    old_file();
    CopyFileA(F, G, FALSE);
    by_name("a copy over a file", G);
    DeleteFileA(G);
    MoveFileA(F, G);
    by_name("a new name", G);
    DeleteFileA(G);
    old_file();
    SetFileAttributesA(F, FILE_ATTRIBUTE_HIDDEN);
    by_name("attributes set", F);

    /* who may */
    old_file();
    h = op(F, GENERIC_READ, OPEN_EXISTING);
    set("read handle", h, &c, &a, &w);
    end("read handle", h);
    old_file();
    h = op(F, GENERIC_WRITE, OPEN_EXISTING);
    set("write handle", h, &c, &a, &w);
    end("write handle", h);
    old_file();
    h = op(F, 0, OPEN_EXISTING);
    set("handle for nothing", h, &c, &a, &w);
    end("handle for nothing", h);
    old_file();
    SetFileAttributesA(F, FILE_ATTRIBUTE_READONLY);
    h = op(F, GENERIC_READ, OPEN_EXISTING);
    set("read-only file", h, &c, &a, &w);
    end("read-only file", h);
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(F);

    CLR;
    no_file("no handle", NULL);
    no_file("bad handle", BAD);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL), pr, pw;
    no_file("an event", ev);
    CloseHandle(ev);
    CreatePipe(&pr, &pw, NULL, 0);
    no_file("a pipe", pr);
    CloseHandle(pr);
    CloseHandle(pw);
    h = op("NUL", RDWR, OPEN_EXISTING);
    no_file("NUL", h);
    CloseHandle(h);
}
