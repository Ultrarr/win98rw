/* FATVOL [/T] D: W|R|I -- a whole FAT volume from Win32: names and aliases,
 * directories that grow, holes, moved trees, a full root and a full disk
 * (docs/cleanroom/fatfsd.md, "FAT12 and FAT32"). W fills an empty volume
 * and leaves it full; R, after a restart, checks all of it, frees the
 * space and compares the free count. Every line is a fact about the
 * volume, so logs of two systems can be compared; "FAIL" marks what must
 * hold on any. /T: the log also goes to port E9h. The log file is
 * FATVOL.LOG in the current directory. I only tells the volume's size and
 * name. No CRT.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define MANY 300
#define ROOTMAX 600
#define BIGSIZE 1234567u

static HANDLE logf = INVALID_HANDLE_VALUE;
static int port, fails;
static char base[4] = "D:\\";
static char buf[65536];

static void out(const char *s)
{
    DWORD w;
    WriteFile(logf, s, (DWORD)lstrlenA(s), &w, NULL);
    if (port)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void __cdecl say(const char *f, ...)
{
    char b[700];
    va_list a;
    va_start(a, f);
    int n = wvsprintfA(b, f, a);
    va_end(a);
    lstrcpyA(b + n, "\r\n");
    out("FATVOL: ");
    out(b);
}

static int ok(int c, const char *what)
{
    if (!c) {
        fails++;
        say("FAIL %s (error %lu)", what, GetLastError());
    }
    return c;
}

/* a path on the volume; four at a time */
static char *P(const char *rest)
{
    static char p[4][400];
    static int k;
    char *q = p[k++ & 3];
    lstrcpyA(q, base);
    lstrcatA(q, rest);
    return q;
}

static HANDLE mk(const char *path, DWORD disp)
{
    return CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, disp, 0, NULL);
}

static DWORD free_clusters(DWORD *spc, DWORD *total)
{
    DWORD s = 0, b = 0, f = 0, t = 0;
    ok(GetDiskFreeSpaceA(base, &s, &b, &f, &t), "GetDiskFreeSpace");
    if (spc)
        *spc = s;
    if (total)
        *total = t;
    return f;
}

static DWORD free_secs(void)
{
    ULARGE_INTEGER a, t, f;
    a.QuadPart = t.QuadPart = f.QuadPart = 0;
    ok(GetDiskFreeSpaceExA(base, &a, &t, &f), "GetDiskFreeSpaceEx");
    return (DWORD)((ULONGLONG)f.QuadPart >> 9);     /* sectors */
}

static void pattern(char *b, DWORD pos, DWORD n, DWORD salt)
{
    for (DWORD i = 0; i < n; i++, pos++)
        b[i] = (char)((pos >> 2) * 2654435761u >> ((pos & 3) * 8)) ^ (char)salt;
}

static int same_pattern(const char *b, DWORD pos, DWORD n, DWORD salt)
{
    for (DWORD i = 0; i < n; i++, pos++)
        if (b[i] != (char)((char)((pos >> 2) * 2654435761u >> ((pos & 3) * 8)) ^ (char)salt))
            return 0;
    return 1;
}

static void show_name(const char *path)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path, &fd);
    if (!ok(h != INVALID_HANDLE_VALUE, path))
        return;
    say("name [%s] alias [%s] size %lu attr %lx", fd.cFileName, fd.cAlternateFileName, fd.nFileSizeLow, fd.dwFileAttributes);
    FindClose(h);
}

static DWORD count(const char *pat)
{
    WIN32_FIND_DATAA fd;
    DWORD n = 0;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do
        n++;
    while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

/* Sectors per cluster as the disk has them: what one byte takes.
 * (GetDiskFreeSpace joins the clusters of a FAT32 volume in pairs and
 * more, so that their number fits 16 bits.) */
static DWORD real_spc(void)
{
    DWORD w, a = free_secs();
    HANDLE h = mk(P("ONE.TMP"), CREATE_ALWAYS);
    ok(WriteFile(h, "1", 1, &w, NULL) && w == 1, "one byte");
    CloseHandle(h);
    DWORD b = free_secs();
    ok(DeleteFileA(P("ONE.TMP")) && free_secs() == a, "its cluster is free again");
    return a - b;
}

static void info(void)
{
    DWORD spc, total, fr = free_clusters(&spc, &total), ser = 0, mc = 0, fl = 0;
    char lab[64] = "", fs[32] = "";
    ok(GetVolumeInformationA(base, lab, sizeof lab, &ser, &mc, &fl, fs, sizeof fs), "GetVolumeInformation");
    say("volume [%s] serial %08lx name length %lu flags %lx type [%s]", lab, ser, mc, fl, fs);
    say("%lu clusters of %lu sectors, %lu free; %lu sectors free", total, spc, fr, free_secs());
}

static const char *const odd[] = {
    "Mixed.Txt", "lower.txt", "UPPER.TXT", "a.b.c.txt", "name with  spaces.txt", ".leading", "plus+,;=[].x+y",
    "longextension.html", "noextension at all", "trailing dot...", "Long name one.txt", "Long name two.txt",
    "longna~1.txt", "\xe8\xc9\xc5.txt", "\xe4\xf6.txt", "x.longext", "~tilde~name.txt", "eight888.txt", "nine99999.txt",
};
#define NODD (sizeof odd / sizeof odd[0])

static void aliases(void)
{
    ok(CreateDirectoryA(P("Alias folder"), NULL), "mkdir Alias folder");
    show_name(P("Alias folder"));
    for (DWORD i = 0; i < NODD; i++) {
        char p[300], tag[16];
        DWORD w;
        lstrcpyA(p, P("Alias folder\\"));
        lstrcatA(p, odd[i]);
        HANDLE h = mk(p, CREATE_NEW);
        if (h == INVALID_HANDLE_VALUE) {
            say("create [%s]: error %lu", odd[i], GetLastError());
            continue;
        }
        wsprintfA(tag, "file %lu", i);
        ok(WriteFile(h, tag, (DWORD)lstrlenA(tag), &w, NULL), "tag");
        CloseHandle(h);
        show_name(p);
    }
    /* a freed tail is taken again */
    ok(DeleteFileA(P("Alias folder\\Long name one.txt")), "delete one");
    HANDLE h = mk(P("Alias folder\\Long name three.txt"), CREATE_NEW);
    ok(h != INVALID_HANDLE_VALUE, "three");
    CloseHandle(h);
    show_name(P("Alias folder\\Long name three.txt"));
    /* 200 characters, 16 entries */
    char p[300];
    lstrcpyA(p, P("Alias folder\\"));
    int n = lstrlenA(p);
    for (int i = 0; i < 200; i++)
        p[n++] = (char)('a' + i % 26);
    p[n] = 0;
    h = mk(p, CREATE_NEW);
    ok(h != INVALID_HANDLE_VALUE, "200 characters");
    CloseHandle(h);
    show_name(p);
    say("%lu names in Alias folder", count(P("Alias folder\\*")));
}

static void many_name(char *p, DWORD i) { wsprintfA(p, "%sMany\\Long file number %03lu.txt", base, i); }

static void many(void)
{
    char p[300], t[32];
    DWORD w;
    ok(CreateDirectoryA(P("Many"), NULL), "mkdir Many");
    for (DWORD i = 0; i < MANY; i++) {
        many_name(p, i);
        HANDLE h = mk(p, CREATE_NEW);
        if (!ok(h != INVALID_HANDLE_VALUE, p))
            return;
        wsprintfA(t, "This is %lu", i);
        ok(WriteFile(h, t, (DWORD)lstrlenA(t), &w, NULL), "Many write");
        CloseHandle(h);
        if (i < 6 || i == 9 || i == 10 || i == 99 || i == MANY - 1)
            show_name(p);
    }
    /* every other one goes: the free space is in pieces */
    for (DWORD i = 1; i < MANY; i += 2) {
        many_name(p, i);
        ok(DeleteFileA(p), p);
    }
}

static void check_many(void)
{
    char p[300], t[32];
    DWORD r;
    ok(count(P("Many\\*.txt")) == MANY / 2, "Many: number of files");
    for (DWORD i = 0; i < MANY; i++) {
        many_name(p, i);
        HANDLE h = CreateFileA(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (i & 1) {
            ok(h == INVALID_HANDLE_VALUE, "Many: deleted file");
            continue;
        }
        if (!ok(h != INVALID_HANDLE_VALUE, p))
            return;
        wsprintfA(t, "This is %lu", i);
        ok(ReadFile(h, buf, 100, &r, NULL) && r == (DWORD)lstrlenA(t) && (buf[r] = 0, !lstrcmpA(buf, t)), p);
        CloseHandle(h);
    }
}

static void big(void)
{
    DWORD w, pos = 0, step = 1;
    HANDLE h = mk(P("Big file with a long name.bin"), CREATE_NEW);
    if (!ok(h != INVALID_HANDLE_VALUE, "big"))
        return;
    while (pos < BIGSIZE) {         /* odd pieces, 1 byte to 40 KiB */
        DWORD n = step;
        step = step * 3 % 40961 + 1;
        if (n > BIGSIZE - pos)
            n = BIGSIZE - pos;
        pattern(buf, pos, n, 0);
        if (!ok(WriteFile(h, buf, n, &w, NULL) && w == n, "big write"))
            break;
        pos += n;
    }
    /* cut in the middle and written again */
    SetFilePointer(h, 700001, NULL, FILE_BEGIN);
    ok(SetEndOfFile(h), "cut");
    ok(GetFileSize(h, NULL) == 700001, "cut size");
    for (pos = 700001; pos < BIGSIZE; pos += w) {
        DWORD n = BIGSIZE - pos < 33333 ? BIGSIZE - pos : 33333;
        pattern(buf, pos, n, 0);
        if (!ok(WriteFile(h, buf, n, &w, NULL) && w == n, "big write again"))
            break;
    }
    CloseHandle(h);
    /* a write past the end: what is between is not checked for zeros on
     * every system, so it is only told */
    h = mk(P("hole.bin"), CREATE_NEW);
    ok(h != INVALID_HANDLE_VALUE, "hole");
    ok(WriteFile(h, "start", 5, &w, NULL) && w == 5, "hole start");
    SetFilePointer(h, 100000, NULL, FILE_BEGIN);
    ok(WriteFile(h, "end", 3, &w, NULL) && w == 3, "hole end");
    ok(GetFileSize(h, NULL) == 100003, "hole size");
    CloseHandle(h);
}

static void check_big(void)
{
    DWORD r, pos = 0, bad = 0;
    HANDLE h = CreateFileA(P("BIGFIL~1.BIN"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (!ok(h != INVALID_HANDLE_VALUE, "big by its alias"))
        return;
    ok(GetFileSize(h, NULL) == BIGSIZE, "big size");
    while (ReadFile(h, buf, 50021, &r, NULL) && r) {
        if (!same_pattern(buf, pos, r, 0))
            bad++;
        pos += r;
    }
    ok(pos == BIGSIZE && !bad, "big contents");
    CloseHandle(h);
    h = CreateFileA(P("hole.bin"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(h != INVALID_HANDLE_VALUE, "hole");
    ok(ReadFile(h, buf, 5, &r, NULL) && r == 5 && !(buf[5] = 0) && !lstrcmpA(buf, "start"), "hole start");
    SetFilePointer(h, 100000, NULL, FILE_BEGIN);
    ok(ReadFile(h, buf, 50, &r, NULL) && r == 3 && !(buf[3] = 0) && !lstrcmpA(buf, "end"), "hole end");
    CloseHandle(h);
}

static void tree(void)
{
    DWORD w;
    CreateDirectoryA(P("Tree"), NULL);
    CreateDirectoryA(P("Tree\\Branch one"), NULL);
    CreateDirectoryA(P("Tree\\Branch one\\Leaf"), NULL);
    HANDLE h = mk(P("Tree\\Branch one\\Leaf\\Deep file.txt"), CREATE_NEW);
    ok(h != INVALID_HANDLE_VALUE && WriteFile(h, "deep", 4, &w, NULL) && w == 4, "deep file");
    CloseHandle(h);
    SetLastError(0);
    BOOL k = MoveFileA(P("Tree"), P("Tree\\Branch one\\Tree"));
    say("a tree moved into itself: %d error %lu", k, GetLastError());
    SetLastError(0);
    k = RemoveDirectoryA(P("Tree\\Branch one"));
    say("a full directory removed: %d error %lu", k, GetLastError());
    ok(MoveFileA(P("Tree\\Branch one"), P("Moved branch")), "move a directory to the root");
    ok(MoveFileA(P("Moved branch\\Leaf"), P("Tree\\Leaf moved")), "move a directory down");
    show_name(P("Moved branch"));
    show_name(P("Tree\\Leaf moved"));
}

static void check_tree(void)
{
    DWORD r;
    HANDLE h = CreateFileA(P("Moved branch\\..\\Tree\\Leaf moved\\Deep file.txt"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(h != INVALID_HANDLE_VALUE && ReadFile(h, buf, 9, &r, NULL) && r == 4, "deep file after the move");
    CloseHandle(h);
    ok(count(P("Tree\\*")) == 3, "Tree: . .. and one directory");
    ok(count(P("Moved branch\\*")) == 2, "Moved branch: . and ..");
}

/* 8.3 names until the root takes no more, then one long name less */
static void root_full(void)
{
    char n[32];
    DWORD i, e = 0;
    for (i = 0; i < ROOTMAX; i++) {
        wsprintfA(n, "ROOT%03lu.TMP", i);
        SetLastError(0);
        HANDLE h = mk(P(n), CREATE_NEW);
        if (h == INVALID_HANDLE_VALUE) {
            e = GetLastError();
            break;
        }
        CloseHandle(h);
    }
    say("root takes %lu files more, then error %lu", i, e);
    if (i < ROOTMAX) {
        SetLastError(0);
        BOOL k = CreateDirectoryA(P("ROOTDIR"), NULL);
        say("directory in a full root: %d error %lu", k, GetLastError());
        ok(DeleteFileA(P("ROOT000.TMP")), "make one entry free");
        SetLastError(0);
        HANDLE h = mk(P("A long name in root"), CREATE_NEW);
        say("long name with one entry free: %d error %lu", h != INVALID_HANDLE_VALUE, GetLastError());
        ok(h == INVALID_HANDLE_VALUE, "long name needs three entries");
        SetLastError(0);
        k = MoveFileA(P("ROOT001.TMP"), P("A long name in root"));
        say("rename to it: %d error %lu", k, GetLastError());
        ok(!k && GetFileAttributesA(P("ROOT001.TMP")) != 0xFFFFFFFF, "the file keeps its name");
    }
    ok(count(P("ROOT???.TMP")) == (i < ROOTMAX ? i - 1 : i), "root: number of files");
    for (DWORD j = i < ROOTMAX ? 1 : 0; j < i; j++) {
        wsprintfA(n, "ROOT%03lu.TMP", j);
        ok(DeleteFileA(P(n)), n);
    }
}

static void disk_full(void)
{
    DWORD spc = real_spc(), w, n, pos = 0, fr, csize = spc * 512, e;
    BOOL k;
    /* a file whose last cluster has room, and a directory to fill */
    HANDLE slack = mk(P("slack.txt"), CREATE_NEW);
    ok(WriteFile(slack, "12345", 5, &w, NULL) && w == 5, "slack");
    ok(CreateDirectoryA(P("Dir"), NULL), "mkdir Dir");
    fr = free_secs() / spc;
    say("%lu clusters free before the fill, %lu sectors each", fr, spc);
    HANDLE h = mk(P("Fill.bin"), CREATE_NEW);
    for (;;) {
        pattern(buf, pos, sizeof buf, 7);
        SetLastError(0);
        w = 0;
        k = WriteFile(h, buf, sizeof buf, &w, NULL);
        pos += w;
        if (!k || w < sizeof buf)
            break;
    }
    say("last write: %d error %lu", k, GetLastError());
    n = GetFileSize(h, NULL);
    ok(n == pos, "the file has what was written");
    if (n < fr * csize) {           /* whatever a short write left */
        say("%lu bytes short of the free space", fr * csize - n);
        SetFilePointer(h, (LONG)n, NULL, FILE_BEGIN);
        for (DWORD s = 32768; s >= 512; s /= 2)
            for (;;) {
                pattern(buf, pos, s, 7);
                w = 0;
                k = WriteFile(h, buf, s, &w, NULL);
                pos += w;
                if (w < s) {
                    if (w) {
                        SetFilePointer(h, (LONG)(pos -= w), NULL, FILE_BEGIN);
                        SetEndOfFile(h);
                    }
                    break;
                }
            }
    }
    ok(GetFileSize(h, NULL) == fr * csize, "the file takes all free space");
    say("full: %lu clusters free, %lu sectors", free_clusters(NULL, NULL), free_secs());
    w = 77;
    SetLastError(0);
    k = WriteFile(h, "x", 1, &w, NULL);
    say("one byte more: %d count %lu error %lu", k, w, GetLastError());
    SetFilePointer(h, (LONG)(fr * csize + 1), NULL, FILE_BEGIN);    /* the last byte in a cluster of its own */
    SetLastError(0);
    k = SetEndOfFile(h);
    say("end moved one byte on: %d error %lu size +%lu", k, GetLastError(), GetFileSize(h, NULL) - fr * csize);
    ok(!k && GetFileSize(h, NULL) == fr * csize, "no room for a longer file");
    CloseHandle(h);
    SetFilePointer(slack, 5, NULL, FILE_BEGIN);
    ok(WriteFile(slack, "6789", 4, &w, NULL) && w == 4, "room in the last cluster");
    SetFilePointer(slack, 9 + 3 * (LONG)csize, NULL, FILE_BEGIN);
    w = 77;
    SetLastError(0);
    k = WriteFile(slack, "far", 3, &w, NULL);
    e = GetLastError();
    say("a write past the end: %d count %lu error %lu size %lu", k, w, e, GetFileSize(slack, NULL) > 9);
    ok(!k || !w, "a write past the end needs room");
    CloseHandle(slack);
    SetLastError(0);
    k = CreateDirectoryA(P("Newdir"), NULL);
    say("new directory: %d error %lu", k, GetLastError());
    SetLastError(0);
    h = mk(P("Empty.txt"), CREATE_NEW);
    e = GetLastError();
    w = 77;
    k = 0;
    if (h != INVALID_HANDLE_VALUE)
        k = WriteFile(h, "x", 1, &w, NULL);
    say("new file: %d error %lu; one byte: %d count %lu error %lu", h != INVALID_HANDLE_VALUE, e, k, w, GetLastError());
    CloseHandle(h);
    DeleteFileA(P("Empty.txt"));
    SetLastError(0);
    k = CopyFileA(P("Many\\Long file number 000.txt"), P("Copy.txt"), TRUE);
    e = GetLastError();
    say("copy: %d error %lu, target left: %d", k, e, GetFileAttributesA(P("Copy.txt")) != 0xFFFFFFFF);
    ok(!k, "copy on a full disk");
    DeleteFileA(P("Copy.txt"));
    /* a directory that cannot grow */
    char p[64];
    for (n = 0; n < 2000; n++) {
        wsprintfA(p, "Dir\\F%lu", n);
        SetLastError(0);
        h = mk(P(p), CREATE_NEW);
        if (h == INVALID_HANDLE_VALUE)
            break;
        CloseHandle(h);
    }
    say("a directory's cluster takes %lu files, then error %lu", n, GetLastError());
    ok(n == spc * 16 - 2, "entries in one cluster");
    /* a long name needs a new cluster; the rename must leave the old name */
    SetLastError(0);
    k = MoveFileA(P("Dir\\F1"), P("Dir\\A long name for this file"));
    say("rename to a long name there: %d error %lu", k, GetLastError());
    ok(!k && GetFileAttributesA(P("Dir\\F1")) != 0xFFFFFFFF, "the file in Dir keeps its name");
    ok(!free_secs(), "still full");
}

static void check_fill(void)
{
    DWORD r, pos = 0, bad = 0, size, was = free_secs();
    HANDLE h = CreateFileA(P("Fill.bin"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (!ok(h != INVALID_HANDLE_VALUE, "fill"))
        return;
    size = GetFileSize(h, NULL);
    while (ReadFile(h, buf, sizeof buf, &r, NULL) && r) {
        if (!same_pattern(buf, pos, r, 7))
            bad++;
        pos += r;
    }
    ok(pos == size && !bad, "fill contents");
    CloseHandle(h);
    h = CreateFileA(P("slack.txt"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(ReadFile(h, buf, 9, &r, NULL) && r == 9 && !(buf[9] = 0) && !lstrcmpA(buf, "123456789"), "slack contents");
    CloseHandle(h);
    say("free after the restart: %lu sectors; %lu entries in Dir", was, count(P("Dir\\*")));
}

static void check_all(void)
{
    char p[300];
    DWORD r;
    for (DWORD i = 0; i < NODD; i++) {
        lstrcpyA(p, P("Alias folder\\"));
        lstrcatA(p, odd[i]);
        HANDLE h = CreateFileA(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            say("open [%s]: error %lu", odd[i], GetLastError());
            continue;
        }
        buf[0] = 0;
        ok(ReadFile(h, buf, 50, &r, NULL), "tag");
        buf[r] = 0;
        say("[%s] has [%s]", odd[i], buf);
        CloseHandle(h);
    }
    check_many();
    check_big();
    check_tree();
}

void __stdcall start(void)
{
    const char *p = GetCommandLineA();
    char mode = 0;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            ;
        if (*p)
            p++;
    } else
        while (*p && *p != ' ')
            p++;
    for (; *p; p++) {
        if (p[0] == '/' && (p[1] | 32) == 't')
            port = 1, p++;
        else if (p[1] == ':')
            base[0] = p[0], p++;
        else if ((p[0] | 32) == 'w' || (p[0] | 32) == 'r' || (p[0] | 32) == 'i')
            mode = (char)(p[0] | 32);
    }
    if (!mode || (base[0] | 32) == 'c')
        ExitProcess(2);
    logf = CreateFileA("FATVOL.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(logf, 0, NULL, FILE_END);
    info();
    if (mode == 'w') {
        aliases();
        many();
        big();
        tree();
        root_full();
        check_all();
        disk_full();
        check_many();
    } else if (mode == 'r') {
        check_all();
        check_fill();
        DWORD fr = free_secs(), size;
        HANDLE h = CreateFileA(P("Fill.bin"), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        size = GetFileSize(h, NULL);
        CloseHandle(h);
        ok(DeleteFileA(P("Fill.bin")), "delete the fill");
        ok(free_secs() == fr + size / 512, "its clusters are free again");
        say("%lu sectors free, %lu to a cluster", free_secs(), real_spc());
        ok(CreateDirectoryA(P("After the fill"), NULL), "mkdir after the fill");
    }
    say("%s %s", mode == 'w' ? "WRITE" : mode == 'r' ? "REMOUNT" : "INFO", fails ? "FAIL" : "PASS");
    CloseHandle(logf);
    ExitProcess((UINT)(fails != 0));
}
