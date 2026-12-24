/* FMTEST D: -- FM.EXE's copy and move between C: and a second drive, and
 * inside C: (docs/testing/shell.md, "FM copy and move failures"). FM itself
 * runs, with its panels and its input box; this file stands between it and
 * a few calls: it answers the questions and makes a write, a flush, a
 * rename or a listing fail when a check asks for it. The full disk, the
 * files in use and the SUBST drive are real. Leaves C:\FMT and D:\FMT
 * empty; the log goes to port E9h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static int answer;                  /* to "already exists": IDYES, IDNO, IDCANCEL */
static int questions, errors;       /* boxes shown */
static const char *typed;           /* the destination, NULL: what FM proposes */
static int write_no, short_write, esc_no, flush_no;     /* the n-th call; 0: none */
static int no_listing;              /* 1: listings end with an error after the next write; 2: now */
static const char *no_rename;       /* the renaming of a temporary file to this name fails */

static HWND hwnd;                   /* FM's */

static int nth(int *n)
{
    return *n && !--*n;
}

static int WINAPI t_box(HWND w, LPCSTR text, LPCSTR title, UINT flags)
{
    if ((flags & 15) == MB_YESNOCANCEL) {
        questions++;
        return answer;
    }
    if ((flags & 15) == MB_YESNO)
        return IDYES;
    errors++;
    return IDOK;
}

static BOOL WINAPI t_write(HANDLE h, LPCVOID p, DWORD n, LPDWORD done, LPOVERLAPPED o)
{
    if (no_listing)
        no_listing = 2;
    if (nth(&esc_no))
        PostMessageA(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    if (nth(&write_no)) {
        if (short_write)
            return WriteFile(h, p, n / 2, done, o);
        *done = 0;
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    return WriteFile(h, p, n, done, o);
}

static BOOL WINAPI t_flush(HANDLE h)
{
    if (nth(&flush_no)) {
        SetLastError(ERROR_WRITE_FAULT);
        return FALSE;
    }
    return FlushFileBuffers(h);
}

static BOOL WINAPI t_move(LPCSTR from, LPCSTR to)
{
    if (no_rename && !lstrcmpiA(to, no_rename) && !lstrcmpiA(from + lstrlenA(from) - 4, ".TMP")) {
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

static int WINAPI t_text(HWND w, LPSTR s, int n)
{
    if (!typed)
        return GetWindowTextA(w, s, n);
    lstrcpynA(s, typed, n);
    return lstrlenA(s);
}

/* The first call is FM's main loop: the checks run there. The others are
 * the input box's: Enter. */
static void checks(void);
static BOOL WINAPI t_message(LPMSG m, HWND w, UINT a, UINT b)
{
    static int running;
    if (!running) {
        running = 1;
        checks();
    }
    m->hwnd = NULL;
    m->message = WM_KEYDOWN;
    m->wParam = VK_RETURN;
    return TRUE;
}

#define MessageBoxA t_box
#define WriteFile t_write
#define FlushFileBuffers t_flush
#define MoveFileA t_move
#define FindNextFileA t_next
#define GetWindowTextA t_text
#define GetMessageA t_message
#include "../apps/fm/fm.c"
#undef WriteFile
#undef MoveFileA
#undef FindNextFileA

#define GUARDED (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN)
#define BIG 200000u

static int failed, count;
static const char *part;
static char d_root[] = "D:\\FMT";
static char big[BIG];

static void check(int good, const char *what)
{
    char b[400];
    count++;
    if (good)
        return;
    failed++;
    wsprintfA(b, "FMTEST: FAIL %s: %s\r\n", part, what);
    debug_out(b);
}

/* "c..." is C:\FMT\..., "d..." is D:\FMT\... */
static const char *at(const char *p)
{
    static char b[4][MAX_PATH];
    static int k;
    char *o = b[k++ & 3];
    lstrcpyA(o, p[0] == 'c' ? "C:\\FMT" : d_root);
    if (p[1])
        wsprintfA(o + lstrlenA(o), "\\%s", p + 1);
    return o;
}

static void put_n(const char *p, const char *data, DWORD n, DWORD attr)
{
    DWORD w = 0;
    HANDLE h = CreateFileA(at(p), GENERIC_WRITE, 0, 0, CREATE_NEW, attr, 0);
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, data, n, &w, 0) || w != n)
        check(0, p);
    CloseHandle(h);
}

static void put(const char *p, const char *text)
{
    put_n(p, text, (DWORD)lstrlenA(text), FILE_ATTRIBUTE_NORMAL);
}

/* the file has this text and these attributes (without the archive bit) */
static void is_n(const char *p, const char *data, DWORD n, DWORD attr)
{
    static char b[BIG + 1];
    DWORD got = 0, i;
    HANDLE h = CreateFileA(at(p), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) {
        check(0, p);
        return;
    }
    ReadFile(h, b, sizeof b, &got, 0);
    CloseHandle(h);
    for (i = 0; i < n && i < got && b[i] == data[i]; i++)
        ;
    check(got == n && i == n, p);
    check((GetFileAttributesA(at(p)) & (GUARDED | FILE_ATTRIBUTE_SYSTEM)) == attr, "attributes");
}

static void is(const char *p, const char *text)
{
    is_n(p, text, (DWORD)lstrlenA(text), 0);
}

static void gone(const char *p)
{
    check(GetFileAttributesA(at(p)) == 0xFFFFFFFF, p);
}

static void folder(const char *p)
{
    CreateDirectoryA(at(p), 0);
}

/* deletes a tree and counts the temporary files left in it */
static int wipe(const char *dir)
{
    char p[MAX_PATH];
    WIN32_FIND_DATAA fd;
    int left = 0;
    HANDLE h;
    wsprintfA(p, "%s\\*.*", dir);
    h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (is_dots(fd.cFileName))
            continue;
        wsprintfA(p, "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            left += wipe(p);
        else {
            left += !lstrcmpiA(extension(p), "TMP");
            SetFileAttributesA(p, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(p);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    SetFileAttributesA(dir, FILE_ATTRIBUTE_DIRECTORY);
    RemoveDirectoryA(dir);
    return left;
}

static void begin(const char *name, int reply)
{
    static const char *const roots[] = { "c", "d" };
    int i;
    for (i = 0; i < 2; i++) {
        if (part)
            check(!wipe(at(roots[i])), "a temporary file is left");
        else
            wipe(at(roots[i]));
        folder(roots[i]);
    }
    part = name;
    answer = reply;
    questions = errors = 0;
    typed = NULL;
    write_no = short_write = esc_no = flush_no = no_listing = 0;
    no_rename = NULL;
}

/* F5 or F6 on name in the folder from, with the folder to in the other panel */
static void op(int move, const char *from, const char *name, const char *to)
{
    PANEL *p = &panel[0];
    active = 0;
    if (!set_path(p, at(from), name) || !set_path(&panel[1], to[1] == ':' ? to : at(to), 0) ||
        p->cur >= p->n || lstrcmpiA(NAME(p, p->cur), name)) {
        check(0, "the panels");
        return;
    }
    SetActiveWindow(hwnd);
    copy_move(move);
}

static HANDLE hold(const char *p, DWORD share)
{
    return CreateFileA(at(p), GENERIC_READ, share, 0, OPEN_EXISTING, 0, 0);
}

/* H30: what a move between drives may delete */
static void mixed(void)
{
    folder("cF"), folder("cF\\ONE"), folder("cF\\TWO"), folder("dF"), folder("dF\\TWO");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\ONE\\c.txt", "new c");
    put("cF\\TWO\\d.txt", "new d"), put("cF\\TWO\\e.txt", "new e");
    put("dF\\a.txt", "old a"), put("dF\\TWO\\d.txt", "old d");
}

static void moves(void)
{
    HANDLE h;

    begin("folder, No", IDNO);
    mixed();
    op(1, "c", "F", "d");
    check(questions == 1 && !errors, "one question");
    is("cF\\a.txt", "new a"), is("cF\\TWO\\d.txt", "new d");
    is("dF\\a.txt", "old a"), is("dF\\TWO\\d.txt", "old d");
    is("dF\\b.txt", "new b"), is("dF\\ONE\\c.txt", "new c"), is("dF\\TWO\\e.txt", "new e");
    gone("cF\\b.txt"), gone("cF\\ONE"), gone("cF\\TWO\\e.txt");

    begin("folder, Yes", IDYES);
    mixed();
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    SetFileAttributesA(at("dF\\TWO\\d.txt"), GUARDED);
    SetFileAttributesA(at("cF\\ONE"), GUARDED);
    op(1, "c", "F", "d");
    check(questions == 1 && !errors, "one question");
    gone("cF");
    is_n("dF\\a.txt", "new a", 5, GUARDED);
    is("dF\\b.txt", "new b"), is("dF\\ONE\\c.txt", "new c"), is("dF\\TWO\\d.txt", "new d"), is("dF\\TWO\\e.txt", "new e");
    check((GetFileAttributesA(at("dF\\ONE")) & GUARDED) == GUARDED, "the folder's attributes");

    begin("folder, Cancel", IDCANCEL);
    folder("cF"), folder("dF");
    put("cF\\a.txt", "new a"), put("dF\\a.txt", "old a");
    op(1, "c", "F", "d");
    is("cF\\a.txt", "new a"), is("dF\\a.txt", "old a");

    begin("folder, one write fails", IDYES);
    mixed();
    write_no = 1;
    op(1, "c", "F", "d");
    check(errors >= 2, "the file and the folders above it are reported");
    check((GetFileAttributesA(at("cF\\a.txt")) != 0xFFFFFFFF) + (GetFileAttributesA(at("cF\\b.txt")) != 0xFFFFFFFF) +
          (GetFileAttributesA(at("cF\\ONE\\c.txt")) != 0xFFFFFFFF) + (GetFileAttributesA(at("cF\\TWO\\d.txt")) != 0xFFFFFFFF) +
          (GetFileAttributesA(at("cF\\TWO\\e.txt")) != 0xFFFFFFFF) == 1, "one source file stays");

    begin("folder, the listing fails", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\c.txt", "new c");
    no_listing = 1;
    op(1, "c", "F", "d");
    check(!no_listing && errors == 1, "one error");
    is("dF\\a.txt", "new a"), gone("cF\\a.txt");
    is("cF\\b.txt", "new b"), is("cF\\c.txt", "new c"), gone("dF\\b.txt");

    begin("folder, the flush fails", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b");
    flush_no = 1;
    op(1, "c", "F", "d");
    check(!flush_no && errors == 1, "one error");
    is("cF\\a.txt", "new a"), is("cF\\b.txt", "new b"), is("dF\\a.txt", "new a"), is("dF\\b.txt", "new b");

    begin("folder, Esc", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b"), put("cF\\c.txt", "new c");
    esc_no = 2;
    op(1, "c", "F", "d");
    check(!esc_no && !errors, "no error");
    is("cF\\a.txt", "new a"), is("cF\\b.txt", "new b"), is("cF\\c.txt", "new c"), gone("dF\\c.txt");

    begin("folder, a source file in use", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a"), put("cF\\b.txt", "new b");
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    h = hold("cF\\a.txt", FILE_SHARE_READ);
    op(1, "c", "F", "d");
    CloseHandle(h);
    check(errors == 1, "one error");
    is_n("cF\\a.txt", "new a", 5, GUARDED), is_n("dF\\a.txt", "new a", 5, GUARDED);
    gone("cF\\b.txt"), is("dF\\b.txt", "new b");

    begin("a folder and a file of one name", IDYES);
    folder("cF"), folder("dG");
    put("cF\\a.txt", "new a"), put("dF", "old F"), put("cG", "new G"), put("dG\\x.txt", "old x");
    op(1, "c", "F", "d");
    op(1, "c", "G", "d");
    check(errors == 2, "two errors");
    is("cF\\a.txt", "new a"), is("dF", "old F"), is("cG", "new G"), is("dG\\x.txt", "old x");

    begin("read-only folder deleted", IDYES);
    folder("cF"), put("cF\\a.txt", "new a");
    SetFileAttributesA(at("cF\\a.txt"), GUARDED);
    SetFileAttributesA(at("cF"), GUARDED);
    set_path(&panel[0], at("c"), "F");
    delete_sel();
    gone("cF");
}

/* H31: a file that is replaced */
static void old_and_new(void)
{
    put_n("cLong name.txt", big, BIG, FILE_ATTRIBUTE_NORMAL);
    put_n("dLong name.txt", "old", 3, GUARDED);
}

static void both_kept(int boxes)
{
    check(errors == boxes, "error boxes");
    is_n("cLong name.txt", big, BIG, 0);
    is_n("dLong name.txt", "old", 3, GUARDED);
}

static void replacements(void)
{
    static const char *const names[2][5] = {
        { "copy, write fails", "copy, short write", "copy, rename fails", "copy, Esc", "copy, target in use" },
        { "move, write fails", "move, short write", "move, rename fails", "move, Esc", "move, target in use" },
    };
    WIN32_FIND_DATAA fd;
    ULARGE_INTEGER room, x;
    HANDLE h, f;
    DWORD w;
    char to[MAX_PATH];
    int move, i;

    for (move = 0; move < 2; move++) {
        for (i = 0; i < 5; i++) {
            begin(names[move][i], IDYES);
            old_and_new();
            h = INVALID_HANDLE_VALUE;
            switch (i) {
            case 0: write_no = 2; break;
            case 1: write_no = 1, short_write = 1; break;
            case 2: no_rename = at("dLong name.txt"); break;
            case 3: esc_no = 1; break;
            case 4: h = hold("dLong name.txt", FILE_SHARE_READ); break;
            }
            op(move, "c", "Long name.txt", "d");
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            both_kept(i != 3);
            check(!write_no && !no_rename && !esc_no, "the failure happened");
        }

        begin(move ? "move, replaced" : "copy, replaced", IDYES);
        old_and_new();
        op(move, "c", "Long name.txt", "d");
        check(questions == 1 && !errors, "one question");
        is_n("dLong name.txt", big, BIG, 0);
        if (move)
            gone("cLong name.txt");
        else
            is_n("cLong name.txt", big, BIG, 0);

        begin(move ? "move, new file, write fails" : "copy, new file, write fails", IDYES);
        put_n("cbig", big, BIG, FILE_ATTRIBUTE_NORMAL);
        write_no = 2;
        op(move, "c", "big", "d");
        check(errors == 1, "one error");
        is_n("cbig", big, BIG, 0), gone("dbig");
    }

    begin("copy to the short name", IDYES);
    put("csmall", "new"), put("dLong name.txt", "old");
    wsprintfA(to, "%s\\LONGNA~1.TXT", d_root);
    typed = to;
    op(0, "c", "small", "d");
    is("dLong name.txt", "new");
    h = FindFirstFileA(to, &fd);
    FindClose(h);
    check(h != INVALID_HANDLE_VALUE && !lstrcmpA(fd.cFileName, "Long name.txt"), "the long name stays");

    /* the last 100 KB: less than the new file */
    begin("disk full", IDYES);
    old_and_new();
    f = CreateFileA(at("dfill"), GENERIC_WRITE, 0, 0, CREATE_NEW, 0, 0);
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    SetFilePointer(f, (LONG)(room.QuadPart - 100000), NULL, FILE_BEGIN);
    SetEndOfFile(f);
    CloseHandle(f);
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    check(room.QuadPart && room.QuadPart < BIG, "little room");
    op(1, "c", "Long name.txt", "d");
    is_n("cLong name.txt", big, BIG, 0);
    is_n("dLong name.txt", "old", 3, GUARDED);
    check(errors == 1, "one error");
    w = room.LowPart;
    GetDiskFreeSpaceExA(at("d"), &room, &x, NULL);
    check(room.LowPart == w, "the room is given back");

    /* inside one drive: a rename */
    begin("same drive, source in use", IDYES);
    folder("cTO");
    put("ca.txt", "new a"), put_n("cTO\\a.txt", "old a", 5, GUARDED);
    h = hold("ca.txt", FILE_SHARE_READ);
    op(1, "c", "a.txt", "cTO");
    CloseHandle(h);
    check(errors == 1, "one error");
    is("ca.txt", "new a"), is_n("cTO\\a.txt", "old a", 5, GUARDED);

    begin("same drive, No", IDNO);
    folder("cTO");
    put("ca.txt", "new a"), put("cTO\\a.txt", "old a");
    op(1, "c", "a.txt", "cTO");
    is("ca.txt", "new a"), is("cTO\\a.txt", "old a");

    begin("same drive, replaced", IDYES);
    folder("cTO");
    put("ca.txt", "new a"), put_n("cTO\\a.txt", "old a", 5, GUARDED);
    op(1, "c", "a.txt", "cTO");
    check(!errors, "no error");
    gone("ca.txt"), is("cTO\\a.txt", "new a");

    begin("onto its own short name", IDYES);
    put("cLong name.txt", "new");
    typed = "C:\\FMT\\LONGNA~1.TXT";
    op(1, "c", "Long name.txt", "d");
    op(0, "c", "Long name.txt", "d");
    is("cLong name.txt", "new");

    begin("onto itself through a SUBST drive", IDYES);
    folder("cF");
    put("cF\\a.txt", "new a");
    if (DefineDosDeviceA(0, "Q:", at("c"))) {
        op(0, "cF", "a.txt", "Q:\\F");
        op(1, "cF", "a.txt", "Q:\\F");
        op(0, "c", "F", "Q:\\");
        op(1, "c", "F", "Q:\\");
        DefineDosDeviceA(DDD_REMOVE_DEFINITION, "Q:", NULL);
    } else
        check(0, "SUBST drive");
    is("cF\\a.txt", "new a");
}

static void checks(void)
{
    char b[80], arg[MAX_PATH];
    DWORD i;

    start_arg(arg);
    if (arg[0])
        d_root[0] = arg[0];
    for (i = 0; i < BIG; i++)
        big[i] = (char)(i * 7 + (i >> 8));
    moves();
    replacements();
    begin("end", IDCANCEL);
    wsprintfA(b, "FMTEST: %d checks, %d failed\r\nFMTEST: %s\r\n", count, failed, failed ? "FAIL" : "PASS");
    debug_out(b);
    ExitProcess((UINT)failed);
}
