/* Many files replaced at once (FMTEST, SHFTEST): the old ones wait for a
 * flush, 64 at most, and come back if it fails. The includer has files.h,
 * begin, flush_no, flushes and errors, and says how it copies or moves
 * whole(move, a name in C:\FMT, a folder) and
 * each(move, a folder, a folder), every file by its own name.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef REPLACE_H
#define REPLACE_H

static const char *nth_file(const char *dir, int i)
{
    static char b[4][MAX_PATH];
    static int k;
    char *o = b[k++ & 3];
    wsprintfA(o, "%s\\f%03d.txt", dir, i);
    return o;
}

/* n files in C:\FMT\F, and as many old ones of the same names in D:\FMT\F */
static void many(int n)
{
    char t[16];
    int i;
    folder("cF"), folder("dF");
    for (i = 0; i < n; i++) {
        wsprintfA(t, "new %d", i);
        put(nth_file("cF", i), t);
        wsprintfA(t, "old %d", i);
        put_n(nth_file("dF", i), t, (DWORD)lstrlenA(t), GUARDED);
    }
}

/* sources: are they all there? The first news files of D:\FMT\F are new,
 * the others old, with their attributes */
static void now(int n, int sources, int news)
{
    char t[16];
    int i;
    for (i = 0; i < n; i++) {
        wsprintfA(t, "new %d", i);
        if (sources)
            is(nth_file("cF", i), t);
        else
            gone(nth_file("cF", i));
        if (i < news)
            is(nth_file("dF", i), t);
        else {
            wsprintfA(t, "old %d", i);
            is_n(nth_file("dF", i), t, (DWORD)lstrlenA(t), GUARDED);
        }
    }
}

static void late_failures(void)
{
    static const char *const names[2][4] = {
        { "copy of 5, the flush fails", "copy of 70, the first flush fails", "copy of 70, the second flush fails", "copy of 70" },
        { "move of 5, the flush fails", "move of 70, the first flush fails", "move of 70, the second flush fails", "move of 70" },
    };
    ULARGE_INTEGER room, x;
    HANDLE h;
    int move, i;

    for (move = 0; move < 2; move++)
        for (i = 0; i < 4; i++) {
            int n = i ? 70 : 5;
            begin(names[move][i], IDYES);
            many(n);
            flush_no = i < 2 ? 1 : i == 2 ? 2 : 0;
            whole(move, "F", "d");
            check(!flush_no && errors == (i < 3), "one error");
            check(flushes == (i < 2 ? 1 : 2), "a flush for 64 files");
            now(n, !move || i < 3, i < 2 ? 0 : i == 2 ? 64 : n);
        }

    begin("same drive, the flush fails", IDYES);
    folder("cTO");
    put_n("ca.txt", "new a", 5, GUARDED), put_n("cTO\\a.txt", "old a", 5, FILE_ATTRIBUTE_SYSTEM);
    flush_no = 1;
    whole(1, "a.txt", "cTO");
    check(!flush_no && errors == 1, "one error");
    is_n("ca.txt", "new a", 5, GUARDED), is_n("cTO\\a.txt", "old a", 5, FILE_ATTRIBUTE_SYSTEM);

    /* each file by its own name: one flush serves them too */
    begin("70 files by name", IDYES);
    many(70);
    each(0, "cF", "dF");
    check(!errors && flushes == 2, "two flushes");
    now(70, 1, 70);

    /* a move by name: the sources go after one flush too, and all stay if it fails */
    for (i = 0; i < 3; i++) {
        static const char *const by_name[] = { "move of 70 by name", "move of 70 by name, the second flush fails", "move by name, a source in use" };
        begin(by_name[i], IDYES);
        many(70);
        flush_no = i == 1 ? 2 : 0;
        h = i == 2 ? hold("cF\\f003.txt", FILE_SHARE_READ | FILE_SHARE_WRITE) : INVALID_HANDLE_VALUE;
        each(1, "cF", "dF");
        if (i == 2) {
            CloseHandle(h);
            is("cF\\f003.txt", "new 3");
            DeleteFileA(at("cF\\f003.txt"));
        }
        check(!flush_no && errors == (i > 0) && flushes == 2, "two flushes, one error");
        now(70, i == 1, i == 1 ? 64 : 70);
    }

    begin("move by name, Cancel at the second", IDCANCEL);
    folder("cF"), folder("dF");
    for (i = 0; i < 3; i++)
        put(nth_file("cF", i), "new");
    put(nth_file("dF", 1), "old");
    each(1, "cF", "dF");
    gone(nth_file("cF", 0)), is(nth_file("dF", 0), "new");
    is(nth_file("cF", 1), "new"), is(nth_file("dF", 1), "old");
    is(nth_file("cF", 2), "new"), gone(nth_file("dF", 2));

    /* room for one new file only: the old ones that wait must go first */
    begin("room for one", IDYES);
    folder("cF"), folder("dF");
    for (i = 0; i < 3; i++) {
        put_n(nth_file("cF", i), big, BIG, FILE_ATTRIBUTE_NORMAL);
        put_n(nth_file("dF", i), big + 1, BIG - 1, FILE_ATTRIBUTE_NORMAL);
    }
    h = CreateFileA(at("dfill"), GENERIC_WRITE, 0, 0, CREATE_NEW, 0, 0);
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    SetFilePointer(h, (LONG)(room.QuadPart - BIG - 50000), NULL, FILE_BEGIN);
    SetEndOfFile(h);
    CloseHandle(h);
    whole(0, "F", "d");
    check(!errors && flushes == 3, "three flushes");
    for (i = 0; i < 3; i++)
        is_n(nth_file("dF", i), big, BIG, 0);
}

/* a command for scripts/faultdisk.py, which serves D: */
static void fault(const char *what)
{
    static char sector[512];
    char name[] = "D:\\FAULT.CMD";
    HANDLE h;
    DWORD n;
    name[0] = d_root[0];
    memset(sector, 0, sizeof sector);
    wsprintfA(sector, "W98FAULT %lu %s", GetTickCount(), what);     /* a growing number, over programs too */
    h = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    WriteFile(h, sector, sizeof sector, &n, 0);
    FlushFileBuffers(h);
    CloseHandle(h);
    Sleep(500);
}

/* FAULT: every write to D: fails while files are replaced; then the disk works again. */
static void faults(void)
{
    static const char *const names[] = { "copy, the disk fails", "move, the disk fails" };
    int move;
    for (move = 0; move < 2; move++) {
        begin(names[move], IDYES);
        many(5);
        check(flush_disk_of(at("dF")), "the disk works");
        fault("write 100000");
        whole(move, "F", "d");
        check(errors == 1, "one error");
        fault("off");
        check(flush_disk_of(at("dF")), "the disk works again");
        now(5, 1, 0);
    }
}

static void times(void);

/* the test asked for, a failed disk, the times or the others */
static void run_checks(int mode, void (*others)(void))
{
    if (mode == 'T')
        times();
    else if (mode == 'F')
        faults();
    else {
        others();
        late_failures();
    }
}

/* TIME: 200 files of 4 KiB, in ms, and how long the disk takes after it */
static void times(void)
{
    static const struct { const char *what; char move, old, by_name; } runs[] = {
        { "copy, new files", 0, 0, 0 }, { "copy, replaced", 0, 1, 0 }, { "copy by name, replaced", 0, 1, 1 },
        { "move, new files", 1, 0, 0 }, { "move, replaced", 1, 1, 0 }, { "move by name, replaced", 1, 1, 1 },
    };
    unsigned k;
    int i;
    for (k = 0; k < sizeof runs / sizeof *runs; k++) {
        char b[120];
        DWORD t0, t1, t2;
        begin(runs[k].what, IDYES);
        folder("cF"), folder("dF");
        for (i = 0; i < 200; i++) {
            put_n(nth_file("cF", i), big + i, 4096, FILE_ATTRIBUTE_NORMAL);
            if (runs[k].old)
                put_n(nth_file("dF", i), big, 4096, FILE_ATTRIBUTE_NORMAL);
        }
        flush_disk_of(at("cF")), flush_disk_of(at("dF"));
        flushes = 0;
        t0 = GetTickCount();
        if (runs[k].by_name)
            each(runs[k].move, "cF", "dF");
        else
            whole(runs[k].move, "F", "d");
        t1 = GetTickCount();
        i = flushes;
        flush_disk_of(at("dF"));
        t2 = GetTickCount();
        check(!errors, "no error");
        wsprintfA(b, TESTNAME ": TIME %s: %lu ms, then %lu, %d flushes\r\n", part, t1 - t0, t2 - t1, i);
        debug_out(b);
    }
}
#endif
