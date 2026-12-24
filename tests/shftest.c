/* SHFTEST D: [TIME | FAULT] -- SHFileOperation's copy and move between C: and a second
 * drive, and inside C: (docs/testing/shell.md, "SHFileOperation copy and
 * move failures"). SHELL32's own source runs here; this file answers its
 * questions and makes a copy, a flush, a rename or a listing fail when a
 * check asks for it. The full disk, the files in use and the SUBST drive
 * are real. TIME: only how long many files take.
 * FAULT: D: is served by scripts/faultdisk.py and fails. Leaves C:\FMT and D:\FMT empty; the log goes to port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _SHELL32_                   /* its functions are ours, not imports */
#include <windows.h>

static int answer;                  /* to a question: IDYES, IDNO, IDCANCEL */
static int questions, errors;       /* boxes shown */
static int flushes;
static int copy_no, flush_no;       /* the n-th call fails; 0: none */
static int no_listing;              /* 1: listings end with an error after the next copy; 2: now */
static const char *no_rename;       /* the next renaming to this name fails */

static int nth(int *n)
{
    return *n && !--*n;
}

static int WINAPI t_box(HWND w, LPCSTR text, LPCSTR title, UINT flags)
{
    if (flags & MB_ICONQUESTION) {
        questions++;
        return answer;
    }
    errors++;
    return IDOK;
}

/* a failed copy leaves what KERNEL32's leaves: no target */
static BOOL WINAPI t_copy(LPCSTR from, LPCSTR to, BOOL keep)
{
    if (no_listing)
        no_listing = 2;
    if (nth(&copy_no)) {
        if (CopyFileA(from, to, keep)) {
            SetFileAttributesA(to, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(to);
        }
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    return CopyFileA(from, to, keep);
}

static BOOL WINAPI t_flush(HANDLE h)
{
    flushes++;
    if (nth(&flush_no)) {
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    return FlushFileBuffers(h);
}

static BOOL WINAPI t_move(LPCSTR from, LPCSTR to)
{
    if (no_rename && !lstrcmpiA(to, no_rename)) {
        no_rename = NULL;
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return MoveFileA(from, to);
}

static BOOL WINAPI t_next(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    if (no_listing == 2) {
        no_listing = 0;
        SetLastError(ERROR_CRC);
        return FALSE;
    }
    return FindNextFileA(h, fd);
}

#define MessageBoxA t_box
#define CopyFileA t_copy
#define FlushFileBuffers t_flush
#define MoveFileA t_move
#define FindNextFileA t_next
#ifndef FILEOP
#define FILEOP "../w32/shell32/fileop.c"    /* another one to compare with */
#endif
#include FILEOP
#undef CopyFileA
#undef MoveFileA
#undef FindNextFileA

/* the folder browser's, which does not run here */
HINSTANCE shell_inst;
LPITEMIDLIST pidl_of_path(const char *path) { return NULL; }
BOOL WINAPI SHGetPathFromIDListA(LPCITEMIDLIST l, LPSTR out) { return FALSE; }

static void debug_out(const char *s) { dbgout("%s", s); }
#define TESTNAME "SHFTEST"
#include "lib/files.h"

static void begin(const char *name, int reply)
{
    clean(name);
    answer = reply;
    questions = errors = flushes = 0;
    copy_no = flush_no = no_listing = 0;
    no_rename = NULL;
}

/* from: names as for at(), with a | between two; to: such a name or a path */
static int op_flags(UINT func, const char *from, const char *to, FILEOP_FLAGS flags)
{
    static char f[8192];
    char t[MAX_PATH + 1], name[MAX_PATH];
    SHFILEOPSTRUCTA o;
    unsigned n = 0, k;
    while (*from) {
        for (k = 0; *from && *from != '|'; from++)
            name[k++] = *from;
        name[k] = 0;
        from += *from == '|';
        lstrcpyA(f + n, at(name));
        n += strlen(f + n) + 1;
    }
    f[n] = 0;
    memset(t, 0, sizeof t);
    lstrcpyA(t, to[1] == ':' ? to : at(to));
    memset(&o, 0, sizeof o);
    o.wFunc = func;
    o.pFrom = f;
    o.pTo = t;
    o.fFlags = flags;
    return SHFileOperationA(&o);
}

static int op(int move, const char *from, const char *to)
{
    return op_flags(move ? FO_MOVE : FO_COPY, from, to, 0);
}

static void whole(int move, const char *name, const char *to)
{
    char from[MAX_PATH];
    wsprintfA(from, "c%s", name);
    op(move, from, to);
}

/* every file of from in pFrom */
static void each(int move, const char *from, const char *to)
{
    static char list[8192];
    char p[MAX_PATH];
    WIN32_FIND_DATAA fd;
    unsigned n = 0;
    HANDLE h;
    wsprintfA(p, "%s\\*.txt", at(from));
    h = FindFirstFileA(p, &fd);
    do
        n += (unsigned)wsprintfA(list + n, "%s%s\\%s", n ? "|" : "", from, fd.cFileName);
    while (FindNextFileA(h, &fd));
    FindClose(h);
    op(move, list, to);
}
#include "lib/replace.h"

static int there(const char *p)
{
    return GetFileAttributesA(at(p)) != INVALID_FILE_ATTRIBUTES;
}

static void mixed(void)
{
    folder("cF"), folder("cF\\ONE"), folder("cF\\TWO"), folder("dF"), folder("dF\\TWO");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\ONE\\c.txt", "new c");
    put("cF\\TWO\\d.txt", "new d"), put("cF\\TWO\\e.txt", "new e");
    put("dF\\a.txt", "old a"), put("dF\\TWO\\d.txt", "old d");
}

/* what a move between drives may delete */
static void moves(void)
{
    HANDLE h;

    begin("folder, No", IDNO);
    mixed();
    check(!op(1, "cF", "d"), "no error");
    check(questions == 2 && !errors, "two questions");
    is("cF\\a.txt", "new a"), is("cF\\TWO\\d.txt", "new d");
    is("dF\\a.txt", "old a"), is("dF\\TWO\\d.txt", "old d");
    is("dF\\b.txt", "new b"), is("dF\\ONE\\c.txt", "new c"), is("dF\\TWO\\e.txt", "new e");
    gone("cF\\b.txt"), gone("cF\\ONE"), gone("cF\\TWO\\e.txt");

    begin("folder, Yes", IDYES);
    mixed();
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    SetFileAttributesA(at("dF\\TWO\\d.txt"), GUARDED);
    check(!op(1, "cF", "d"), "no error");
    gone("cF");
    is_n("dF\\a.txt", "new a", 5, GUARDED);
    is("dF\\b.txt", "new b"), is("dF\\ONE\\c.txt", "new c"), is("dF\\TWO\\d.txt", "new d"), is("dF\\TWO\\e.txt", "new e");

    begin("folder, Cancel", IDCANCEL);
    folder("cF"), folder("dF");
    put("cF\\a.txt", "new a"), put("dF\\a.txt", "old a");
    op(1, "cF", "d");
    is("cF\\a.txt", "new a"), is("dF\\a.txt", "old a");

    begin("folder, a copy fails", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\c.txt", "new c");
    copy_no = 2;
    check(op(1, "cF", "d") == ERROR_WRITE_FAULT && errors == 1, "one error");
    is("dF\\a.txt", "new a"), gone("cF\\a.txt");
    is("cF\\b.txt", "new b"), is("cF\\c.txt", "new c"), gone("dF\\b.txt");

    begin("folder, the listing fails", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b");
    no_listing = 1;
    check(op(1, "cF", "d") == ERROR_CRC && errors == 1, "one error");
    is("dF\\a.txt", "new a"), gone("cF\\a.txt"), is("cF\\b.txt", "new b"), gone("dF\\b.txt");

    begin("folder, the flush fails", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b");
    flush_no = 1;
    check(op(1, "cF", "d") == ERROR_WRITE_FAULT && errors == 1, "one error");
    is("cF\\a.txt", "new a"), is("cF\\b.txt", "new b"), is("dF\\a.txt", "new a"), is("dF\\b.txt", "new b");

    begin("a source file in use", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b");
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    h = hold("cF\\a.txt", FILE_SHARE_READ | FILE_SHARE_WRITE);
    check(op(1, "cF", "d") && errors == 1, "one error");
    CloseHandle(h);
    is_n("cF\\a.txt", "new a", 5, GUARDED), is_n("dF\\a.txt", "new a", 5, GUARDED);
    gone("cF\\b.txt"), is("dF\\b.txt", "new b");

    begin("a folder and a file of one name", IDYES);
    folder("cF"), folder("dG");
    put("dF", "old F"), put("cG", "new G"), put("dG\\x.txt", "old x");
    check(op_flags(FO_MOVE, "cF", "dF", FOF_MULTIDESTFILES) && op_flags(FO_MOVE, "cG", "dG", FOF_MULTIDESTFILES), "errors");
    check(there("cF"), "the folder stays");
    is("dF", "old F"), is("cG", "new G"), is("dG\\x.txt", "old x");

    begin("wildcard", IDYES);
    folder("cF"), folder("dF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\c.doc", "new c"), put("dF\\b.txt", "old b");
    check(!op(1, "cF\\*.txt", "dF"), "no error");
    is("dF\\a.txt", "new a"), is("dF\\b.txt", "new b"), is("cF\\c.doc", "new c");
    gone("cF\\a.txt"), gone("cF\\b.txt"), gone("dF\\c.doc");

    begin("several files onto one file", IDYES);
    put("ca.txt", "new a"), put("cb.txt", "new b"), put("dt", "old");
    check(op(1, "ca.txt|cb.txt", "dt") && errors == 1, "one error");
    is("ca.txt", "new a"), is("cb.txt", "new b"), is("dt", "old");

    begin("several files into a new folder", IDYES);
    put("ca.txt", "new a"), put("cb.txt", "new b");
    check(!op(1, "ca.txt|cb.txt", "dN"), "no error");
    is("dN\\a.txt", "new a"), is("dN\\b.txt", "new b"), gone("ca.txt"), gone("cb.txt");

    begin("a folder into itself", IDYES);
    folder("cF"), folder("cF\\ONE");
    put("cF\\a.txt", "new a");
    check(op(1, "cF", "cF\\ONE") && op(0, "cF", "cF\\ONE") && op(1, "cF", "c"), "errors");
    is("cF\\a.txt", "new a"), gone("cF\\ONE\\F");

    begin("read-only folder deleted", IDYES);
    folder("cF"), put("cF\\a.txt", "new a");
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    SetFileAttributesA(at("cF"), GUARDED);
    check(!op_flags(FO_DELETE, "cF", "c", 0), "no error");
    gone("cF");
}

static void old_and_new(void)
{
    put_n("cLong name.txt", big, BIG, FILE_ATTRIBUTE_NORMAL);
    put_n("dLong name.txt", "old", 3, GUARDED);
}

static void both_kept(void)
{
    is_n("cLong name.txt", big, BIG, 0);
    is_n("dLong name.txt", "old", 3, GUARDED);
}

/* a file that is replaced */
static void replacements(void)
{
    static const char *const names[2][3] = {
        { "copy, the copy fails", "copy, rename fails", "copy, target in use" },
        { "move, the copy fails", "move, rename fails", "move, target in use" },
    };
    ULARGE_INTEGER room, x;
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD w;
    char target[MAX_PATH];
    int move, i;

    lstrcpyA(target, at("dLong name.txt"));
    for (move = 0; move < 2; move++) {
        for (i = 0; i < 3; i++) {
            begin(names[move][i], IDYES);
            old_and_new();
            h = INVALID_HANDLE_VALUE;
            switch (i) {
            case 0: copy_no = 1; break;
            case 1: no_rename = target; break;
            case 2: h = hold("dLong name.txt", FILE_SHARE_READ | FILE_SHARE_WRITE); break;
            }
            check(op(move, "cLong name.txt", "d") && errors == 1, "one error");
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            both_kept();
            check(!copy_no && !no_rename, "the failure happened");
        }

        begin(move ? "move, replaced" : "copy, replaced", IDYES);
        old_and_new();
        check(!op(move, "cLong name.txt", "d") && questions == 1 && !errors, "one question");
        is_n("dLong name.txt", big, BIG, 0);
        if (move)
            gone("cLong name.txt");
        else
            is_n("cLong name.txt", big, BIG, 0);
    }

    begin("copy to the short name", IDYES);
    put("csmall", "new"), put("dLong name.txt", "old");
    check(!op(0, "csmall", "dLONGNA~1.TXT"), "no error");
    is("dLong name.txt", "new");
    h = FindFirstFileA(at("dLONGNA~1.TXT"), &fd);
    FindClose(h);
    check(h != INVALID_HANDLE_VALUE && !lstrcmpA(fd.cFileName, "Long name.txt"), "the long name stays");

    /* the last 100 KB: less than the new file */
    begin("disk full", IDYES);
    old_and_new();
    h = CreateFileA(at("dfill"), GENERIC_WRITE, 0, 0, CREATE_NEW, 0, 0);
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    SetFilePointer(h, (LONG)(room.QuadPart - 100000), NULL, FILE_BEGIN);
    SetEndOfFile(h);
    CloseHandle(h);
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    check(room.QuadPart && room.QuadPart < BIG, "little room");
    check(op(1, "cLong name.txt", "d") && errors == 1, "one error");
    both_kept();
    w = room.LowPart;
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    check(room.LowPart == w, "the room is given back");

    /* inside one drive: a rename */
    begin("same drive, source in use", IDYES);
    folder("cTO");
    put("ca.txt", "new a"), put_n("cTO\\a.txt", "old a", 5, GUARDED);
    h = hold("ca.txt", FILE_SHARE_READ);
    check(op(1, "ca.txt", "cTO") && errors == 1, "one error");
    CloseHandle(h);
    is("ca.txt", "new a"), is_n("cTO\\a.txt", "old a", 5, GUARDED);

    begin("same drive, replaced", IDYES);
    folder("cTO");
    put("ca.txt", "new a"), put_n("cTO\\a.txt", "old a", 5, GUARDED);
    check(!op(1, "ca.txt", "cTO") && !errors, "no error");
    gone("ca.txt"), is("cTO\\a.txt", "new a");

    begin("same drive, into a folder that exists", IDNO);
    folder("cF"), folder("cTO"), folder("cTO\\F"), folder("cF\\ONE");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\ONE\\c.txt", "new c"), put("cTO\\F\\a.txt", "old a");
    check(!op(1, "cF", "cTO") && questions == 1, "one question");
    is("cF\\a.txt", "new a"), is("cTO\\F\\a.txt", "old a");
    is("cTO\\F\\b.txt", "new b"), is("cTO\\F\\ONE\\c.txt", "new c"), gone("cF\\b.txt"), gone("cF\\ONE");
    answer = IDYES;
    check(!op(1, "cF", "cTO"), "no error");
    is("cTO\\F\\a.txt", "new a"), gone("cF");

    begin("onto itself", IDYES);
    put("ca.txt", "new"), put("cLong name.txt", "new");
    op(1, "ca.txt", "c"), op(0, "ca.txt", "c"), op(1, "ca.txt", "cA.TXT");
    op(1, "cLong name.txt", "c"), op(1, "cLONGNA~1.TXT", "c"), op(0, "cLONGNA~1.TXT", "c");
    is("ca.txt", "new"), is("cLong name.txt", "new");

    begin("onto itself through a SUBST drive", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a");
    if (DefineDosDeviceA(0, "Q:", at("c"))) {
        op(0, "cF\\a.txt", "Q:\\F");
        op(1, "cF\\a.txt", "Q:\\F");
        op(0, "cF", "Q:\\");
        op(1, "cF", "Q:\\");
        DefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", NULL);
    } else
        check(0, "SUBST drive");
    is("cF\\a.txt", "new a");
}

static void all(void)
{
    moves();
    replacements();
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    const char *c = GetCommandLineA();
    while (*c && *c != ' ')
        c++;
    while (*c == ' ')
        c++;
    run_checks(prepare(c), all);
    end();
}
