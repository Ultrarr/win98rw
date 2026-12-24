/* APIPROBE's groups "share", "attr", "view" and "mfile": which opens of one
 * file go together, the attributes a file is created with, what
 * VirtualQuery says of a file mapping's views, and how a metafile's file is
 * held.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"

#define F path_on("C:\\APISHARE.TMP")
#define G path_on("C:\\APISHAR2.TMP")
#define BAD INVALID_HANDLE_VALUE

static HANDLE at(const char *n, DWORD access, DWORD share, DWORD disp, DWORD flags)
{
    CLR;
    return CreateFileA(n, access, share, NULL, disp, flags, NULL);
}

static char mark_of(HANDLE h)
{
    DWORD e = GetLastError();
    if (h != BAD) {
        CloseHandle(h);
        return '.';
    }
    return e == ERROR_SHARING_VIOLATION ? 's' : e == ERROR_ACCESS_DENIED ? 'a' : '?';
}

static const DWORD acc[] = { GENERIC_READ, GENERIC_WRITE, GENERIC_READ | GENERIC_WRITE };
static const DWORD shr[] = { 0, FILE_SHARE_READ, FILE_SHARE_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE };
static const char *const an[] = { "r", "w", "rw" }, *const sn[] = { "-", "R", "W", "RW" };

static void make(const char *n)
{
    HANDLE h;
    DWORD k;
    SetFileAttributesA(n, FILE_ATTRIBUTE_NORMAL);
    h = at(n, GENERIC_WRITE, 0, CREATE_ALWAYS, 0);
    WriteFile(h, "some text", 9, &k, NULL);
    CloseHandle(h);
}

static void opens(DWORD attr, const char *what)
{
    char row[16];
    for (int a = 0; a < 3; a++)
        for (int s = 0; s < 4; s++) {
            SetFileAttributesA(F, attr);
            HANDLE h = at(F, acc[a], shr[s], OPEN_EXISTING, 0);
            int k = 0;
            for (int b = 0; b < 3; b++) {
                for (int t = 0; t < 4; t++)
                    row[k++] = mark_of(at(F, acc[b], shr[t], OPEN_EXISTING, 0));
                row[k++] = ' ';
            }
            row[k - 1] = 0;
            say("API share %s %s/%s then r, w, rw with - R W RW: %s", what, an[a], sn[s], h == BAD ? "not opened" : row);
            if (h != BAD)
                CloseHandle(h);
        }
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
}

static void name_calls(const char *what)
{
    BOOL r;
    HANDLE h;
    char b[16];
    DWORD k;
    CLR; r = SetFileAttributesA(F, FILE_ATTRIBUTE_HIDDEN);
    say("API share %s: SetFileAttributes %d %s, now %lx", what, r != 0, err(), GetFileAttributesA(F));
    SetFileAttributesA(F, FILE_ATTRIBUTE_ARCHIVE);
    CLR; r = CopyFileA(F, G, FALSE);
    say("API share %s: CopyFile from it %d %s", what, r != 0, err());
    make(G);
    CLR; r = CopyFileA(G, F, FALSE);
    say("API share %s: CopyFile to it %d %s", what, r != 0, err());
    DeleteFileA(G);
    CLR; r = MoveFileA(F, G);
    say("API share %s: MoveFile %d %s", what, r != 0, err());
    if (r)
        MoveFileA(G, F);
    h = at(F, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, TRUNCATE_EXISTING, 0);
    say("API share %s: TRUNCATE_EXISTING %d %s", what, h != BAD, err());
    if (h != BAD) {
        WriteFile(h, "new", 3, &k, NULL);
        CloseHandle(h);
    }
    h = at(F, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, CREATE_ALWAYS, 0);
    say("API share %s: CREATE_ALWAYS %d %s", what, h != BAD, err());
    if (h != BAD)
        CloseHandle(h);
    CLR; HFILE f = _lopen(F, OF_READ);
    say("API share %s: _lopen compat %d %s", what, f != HFILE_ERROR, err());
    if (f != HFILE_ERROR)
        _lclose(f);
    CLR; f = _lopen(F, OF_READWRITE | OF_SHARE_DENY_NONE);
    say("API share %s: _lopen rw deny none %d %s", what, f != HFILE_ERROR, err());
    if (f != HFILE_ERROR)
        _lclose(f);
    CLR; f = _lcreat(F, 0);
    say("API share %s: _lcreat %d %s", what, f != HFILE_ERROR, err());
    if (f != HFILE_ERROR)
        _lclose(f);
    h = at(F, 0, 0, OPEN_EXISTING, 0);
    say("API share %s: open for nothing %d %s", what, h != BAD, err());
    if (h != BAD)
        CloseHandle(h);
    OFSTRUCT of;
    CLR; f = OpenFile(F, &of, OF_EXIST);
    say("API share %s: OpenFile OF_EXIST %d %s", what, f != HFILE_ERROR, err());
    (void)b;
    CLR; r = DeleteFileA(F);
    say("API share %s: DeleteFile %d %s", what, r != 0, err());
}

void shares(const char *me)
{
    make(F);
    opens(FILE_ATTRIBUTE_ARCHIVE, "file");
    opens(FILE_ATTRIBUTE_READONLY, "read-only file");
    static const struct { DWORD a, s; const char *n; } how[] = {
        { GENERIC_READ, 0, "r/-" }, { GENERIC_READ, FILE_SHARE_READ, "r/R" },
        { GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, "r/RW" },
        { GENERIC_READ | GENERIC_WRITE, 0, "rw/-" },
        { GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, "rw/RW" },
        { 0, 0, "0/-" },
    };
    for (unsigned i = 0; i < sizeof how / sizeof how[0]; i++) {
        make(F);
        HANDLE h = at(F, how[i].a, how[i].s, OPEN_EXISTING, 0);
        name_calls(how[i].n);
        if (h != BAD)
            CloseHandle(h);
    }
    /* _lopen's compatibility mode against itself and CreateFile */
    make(F);
    static const UINT lm[] = { OF_READ, OF_WRITE, OF_READWRITE, OF_READ | OF_SHARE_EXCLUSIVE, OF_READ | OF_SHARE_DENY_WRITE,
                               OF_READWRITE | OF_SHARE_DENY_WRITE, OF_READ | OF_SHARE_DENY_NONE };
    for (unsigned i = 0; i < sizeof lm / sizeof lm[0]; i++) {
        char row[40];
        int k = 0;
        HFILE a = _lopen(F, (int)lm[i]);
        for (unsigned j = 0; j < sizeof lm / sizeof lm[0]; j++) {
            CLR;
            HFILE b = _lopen(F, (int)lm[j]);
            row[k++] = mark_of((HANDLE)(ULONG_PTR)b);
        }
        row[k++] = ' ';
        for (int t = 0; t < 4; t++)
            row[k++] = mark_of(at(F, GENERIC_READ, shr[t], OPEN_EXISTING, 0));
        row[k] = 0;
        say("API share _lopen %x then _lopen 0 1 2 10 20 22 40, r with - R W RW: %s", lm[i], row);
        if (a != HFILE_ERROR)
            _lclose(a);
    }
    /* a handle that is duplicated, a mapping that keeps the file */
    HANDLE h = at(F, GENERIC_READ | GENERIC_WRITE, 0, OPEN_EXISTING, 0), d = 0;
    DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(h);
    say("API share duplicate open: %c", mark_of(at(F, GENERIC_READ, 3, OPEN_EXISTING, 0)));
    CloseHandle(d);
    say("API share both closed: %c", mark_of(at(F, GENERIC_READ, 3, OPEN_EXISTING, 0)));
    h = at(F, GENERIC_READ | GENERIC_WRITE, 0, OPEN_EXISTING, 0);
    HANDLE m = CreateFileMappingA(h, NULL, PAGE_READWRITE, 0, 0, NULL);
    void *v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    CloseHandle(h);
    say("API share file closed, mapping open: %c", mark_of(at(F, GENERIC_READ, 3, OPEN_EXISTING, 0)));
    CloseHandle(m);
    say("API share file and mapping closed, view there: %c", mark_of(at(F, GENERIC_READ, 3, OPEN_EXISTING, 0)));
    UnmapViewOfFile(v);
    say("API share view gone: %c", mark_of(at(F, GENERIC_READ, 3, OPEN_EXISTING, 0)));
    /* the running program */
    char row[16];
    int k = 0;
    for (int b = 0; b < 3; b++) {
        for (int t = 0; t < 4; t++)
            row[k++] = mark_of(at(me, acc[b], shr[t], OPEN_EXISTING, 0));
        row[k++] = ' ';
    }
    row[k - 1] = 0;
    say("API share running program r, w, rw with - R W RW: %s", row);
    /* a program or DLL that is open for something, and a loaded one */
    CopyFileA(me, G, FALSE);
    static const struct { DWORD a, s; const char *n; } hold[] = {
        { GENERIC_READ, 0, "r/-" }, { GENERIC_READ, 1, "r/R" }, { GENERIC_READ | GENERIC_WRITE, 3, "rw/RW" },
        { GENERIC_READ | GENERIC_WRITE, 1, "rw/R" },
    };
    for (unsigned i = 0; i < sizeof hold / sizeof hold[0]; i++) {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        h = at(G, hold[i].a, hold[i].s, OPEN_EXISTING, 0);
        CLR; HMODULE l = LoadLibraryA(G);
        say("API share %s: LoadLibrary %d %s", hold[i].n, l != 0, err());
        if (l)
            FreeLibrary(l);
        CLR; BOOL p = CreateProcessA(G, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi);
        say("API share %s: CreateProcess %d %s", hold[i].n, p != 0, err());
        if (p) {
            TerminateProcess(pi.hProcess, 0);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        CloseHandle(h);
    }
    HMODULE lib = LoadLibraryA(G);
    k = 0;
    for (int b = 0; b < 3; b++) {
        for (int t = 0; t < 4; t++)
            row[k++] = mark_of(at(G, acc[b], shr[t], OPEN_EXISTING, 0));
        row[k++] = ' ';
    }
    row[k - 1] = 0;
    CLR; BOOL gone = DeleteFileA(G);
    say("API share loaded DLL %d r, w, rw with - R W RW: %s, DeleteFile %d %s", lib != 0, row, gone != 0, err());
    FreeLibrary(lib);
    say("API share DLL freed: %c", mark_of(at(G, GENERIC_WRITE, 0, OPEN_EXISTING, 0)));
    /* files of different names do not meet */
    h = at(F, GENERIC_READ, 0, OPEN_EXISTING, 0);
    say("API share case: %c", mark_of(at(path_on("c:\\apishare.tmp"), GENERIC_READ, 3, OPEN_EXISTING, 0)));
    say("API share new file: %c", mark_of(at(G, GENERIC_WRITE, 0, CREATE_ALWAYS, 0)));
    CloseHandle(h);
    DeleteFileA(G);
    /* a directory's files while one is open */
    CreateDirectoryA(path_on("C:\\APIDIR.TMP"), NULL);
    h = at(path_on("C:\\APIDIR.TMP\\A.TMP"), GENERIC_WRITE, 3, CREATE_ALWAYS, 0);
    BOOL r;
    CLR; r = MoveFileA(path_on("C:\\APIDIR.TMP"), path_on("C:\\APIDIR2.TMP"));
    say("API share folder of an open file: MoveFile %d %s", r != 0, err());
    if (r)
        MoveFileA(path_on("C:\\APIDIR2.TMP"), path_on("C:\\APIDIR.TMP"));
    CloseHandle(h);
    DeleteFileA(path_on("C:\\APIDIR.TMP\\A.TMP"));
    RemoveDirectoryA(path_on("C:\\APIDIR.TMP"));
    DeleteFileA(F);
}

void attrs(void)
{
    static const DWORD set[] = { 0, FILE_ATTRIBUTE_NORMAL, 0x20, 0x01, 0x02, 0x04, 0x27, FILE_ATTRIBUTE_TEMPORARY };
    static const DWORD was[] = { FILE_ATTRIBUTE_NORMAL, 0x20, 0x01, 0x02, 0x04, 0x22 };
    DWORD k;
    for (unsigned i = 0; i < sizeof set / sizeof set[0]; i++) {
        SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(F);
        HANDLE h = at(F, GENERIC_WRITE, 0, CREATE_NEW, set[i]);
        const char *e = err();
        DWORD open = GetFileAttributesA(F);
        if (h != BAD)
            CloseHandle(h);
        say("API attr new with %lx: %d %s, open %lx, closed %lx", set[i], h != BAD, e, open, GetFileAttributesA(F));
    }
    for (unsigned j = 0; j < sizeof was / sizeof was[0]; j++)
        for (unsigned i = 0; i < sizeof set / sizeof set[0]; i++) {
            make(F);
            SetFileAttributesA(F, was[j]);
            HANDLE h = at(F, GENERIC_WRITE, 0, CREATE_ALWAYS, set[i]);
            const char *e = err();
            DWORD open = GetFileAttributesA(F);
            if (h != BAD)
                CloseHandle(h);
            DWORD shut = GetFileAttributesA(F);
            h = at(F, GENERIC_WRITE, 0, OPEN_EXISTING, 0);
            if (h != BAD) {
                WriteFile(h, "x", 1, &k, NULL);
                CloseHandle(h);
            }
            say("API attr %lx created again with %lx: %s, open %lx, closed %lx, written %lx", was[j], set[i], e, open, shut,
                GetFileAttributesA(F));
        }
    for (unsigned j = 0; j < sizeof was / sizeof was[0]; j++)
        for (unsigned i = 1; i < sizeof set / sizeof set[0]; i += 2) {
            if (was[j] & 1)
                continue;
            make(F);
            SetFileAttributesA(F, was[j]);
            HANDLE h = at(F, GENERIC_WRITE, 0, CREATE_ALWAYS, set[i]);
            WriteFile(h, "x", 1, &k, NULL);
            DWORD open = GetFileAttributesA(F);
            CloseHandle(h);
            say("API attr %lx created again with %lx and written: open %lx, closed %lx", was[j], set[i], open,
                GetFileAttributesA(F));
            SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
        }
    make(F);
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    HANDLE h = at(F, GENERIC_WRITE, 0, TRUNCATE_EXISTING, 0x20);
    CloseHandle(h);
    say("API attr truncated: %lx", GetFileAttributesA(F));
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    h = at(F, GENERIC_WRITE, 0, OPEN_EXISTING, 0);
    CloseHandle(h);
    say("API attr opened for writing: %lx", GetFileAttributesA(F));
    h = at(F, GENERIC_WRITE, 0, OPEN_EXISTING, 0);
    SetEndOfFile(h);
    CloseHandle(h);
    say("API attr SetEndOfFile: %lx", GetFileAttributesA(F));
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    CopyFileA(F, G, FALSE);
    say("API attr copied: %lx", GetFileAttributesA(G));
    SetFileAttributesA(F, FILE_ATTRIBUTE_HIDDEN);
    CopyFileA(F, G, FALSE);
    say("API attr hidden copied: %lx", GetFileAttributesA(G));
    SetFileAttributesA(G, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(G);
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    MoveFileA(F, G);
    say("API attr moved: %lx", GetFileAttributesA(G));
    DeleteFileA(G);
    HFILE f = _lcreat(F, 0);
    _lclose(f);
    say("API attr _lcreat 0: %lx", GetFileAttributesA(F));
    f = _lcreat(F, 2);
    _lclose(f);
    say("API attr _lcreat 2: %lx", GetFileAttributesA(F));
    SetFileAttributesA(F, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(F);
}

static void look(const char *what, const char *where, void *view, DWORD off)
{
    MEMORY_BASIC_INFORMATION mi;
    memset(&mi, 0, sizeof mi);
    DWORD n = VirtualQuery((char *)view + off, &mi, sizeof mi);
    say("API view %s, %s: %lu base %lx of %lx, allocated %lx, size %lx, state %lx, protection %lx, type %lx", what, where, n,
        (DWORD)mi.BaseAddress - (DWORD)view, (DWORD)mi.AllocationBase - (DWORD)view, mi.AllocationProtect,
        (DWORD)mi.RegionSize, mi.State, mi.Protect, mi.Type);
}

static void view(HANDLE f, const char *fn, DWORD prot, const char *pn, DWORD access, const char *vn, DWORD from, DWORD len)
{
    char what[80];
    HANDLE m;
    CLR; m = CreateFileMappingA(f, NULL, prot, 0, f == BAD ? 0x5000 : 0, NULL);
    if (!m) {
        say("API view %s %s: no mapping %s", fn, pn, err());
        return;
    }
    CLR;
    char *v = MapViewOfFile(m, access, 0, from, len);
    wsprintfA(what, "%s %s %s %lx+%lx", fn, pn, vn, from, len);
    if (!v)
        say("API view %s: none %s", what, err());
    else {
        look(what, "untouched", v, 0);
        if (prot & SEC_RESERVE) {
            CLR; char *c = VirtualAlloc(v, 0x4000, MEM_COMMIT, PAGE_READWRITE);
            say("API view %s: committed %d %s", what, c == v, err());
            look(what, "committed", v, 0);
        }
        if (v[0x1000] == 'q')
            say("%s", "x");
        look(what, "second page read", v, 0x1000);
        if (access == FILE_MAP_WRITE) {
            v[0x2000] = 1;
            look(what, "third page written", v, 0x2000);
        }
        look(what, "inside a page", v, 0x1234);
        DWORD old = 0;
        BOOL r;
        CLR; r = VirtualProtect(v, 0x1000, PAGE_READONLY, &old);
        say("API view %s: VirtualProtect %d %s was %lx", what, r != 0, err(), old);
        look(what, "protected", v, 0);
        CLR; r = VirtualLock(v, 0x1000);
        CLR; r = VirtualFree(v, 0, MEM_RELEASE);
        say("API view %s: VirtualFree %d %s", what, r != 0, err());
        CLR; r = UnmapViewOfFile(v + 0x1000);
        say("API view %s: UnmapViewOfFile inside %d %s", what, r != 0, err());
        if (r)
            v = 0;
    }
    if (v) {
        UnmapViewOfFile(v);
        look(what, "unmapped", v, 0);
    }
    CloseHandle(m);
}

void views(void)
{
    static char buf[0x4800];
    DWORD k;
    make(F);
    HANDLE f = at(F, GENERIC_READ | GENERIC_WRITE, 0, CREATE_ALWAYS, 0);
    WriteFile(f, buf, sizeof buf, &k, NULL);
    CloseHandle(f);
    f = at(F, GENERIC_READ | GENERIC_WRITE, 3, OPEN_EXISTING, 0);
    HANDLE r = at(F, GENERIC_READ, 3, OPEN_EXISTING, 0);
    view(f, "file", PAGE_READONLY, "readonly", FILE_MAP_READ, "read", 0, 0);
    view(r, "read file", PAGE_READONLY, "readonly", FILE_MAP_READ, "read", 0, 0);
    view(r, "read file", PAGE_READWRITE, "readwrite", FILE_MAP_WRITE, "write", 0, 0);
    view(f, "file", PAGE_READONLY, "readonly", FILE_MAP_WRITE, "write", 0, 0);
    view(f, "file", PAGE_READONLY, "readonly", FILE_MAP_COPY, "copy", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", FILE_MAP_WRITE, "write", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", FILE_MAP_READ, "read", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", FILE_MAP_READ, "read", 0, 0x2800);
    view(f, "file", PAGE_WRITECOPY, "writecopy", FILE_MAP_COPY, "copy", 0, 0);
    view(f, "file", PAGE_WRITECOPY, "writecopy", FILE_MAP_READ, "read", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", FILE_MAP_ALL_ACCESS, "all", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", FILE_MAP_COPY, "copy", 0, 0);
    view(f, "file", PAGE_READWRITE, "readwrite", 0, "nothing", 0, 0);
    view(BAD, "memory", PAGE_READWRITE, "readwrite", FILE_MAP_WRITE, "write", 0, 0);
    view(BAD, "memory", PAGE_READWRITE, "readwrite", FILE_MAP_READ, "read", 0, 0);
    view(BAD, "memory", PAGE_READONLY, "readonly", FILE_MAP_READ, "read", 0, 0);
    view(BAD, "memory", PAGE_READWRITE | SEC_RESERVE, "reserved", FILE_MAP_WRITE, "write", 0, 0);
    view(f, "file", PAGE_WRITECOPY, "writecopy", FILE_MAP_WRITE, "write", 0, 0);
    /* two views of one mapping */
    HANDLE m = CreateFileMappingA(f, NULL, PAGE_READWRITE, 0, 0, NULL);
    char *a = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0), *b;
    look("two views", "read first", a, 0);
    b = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    say("API view two views: same address %d", a == b);
    look("two views", "then write", a, 0);
    UnmapViewOfFile(b);
    look("two views", "write unmapped", a, 0);
    UnmapViewOfFile(a);
    a = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
    look("two views", "write first", a, 0);
    b = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0x1000);
    look("two views", "then read one page", a, 0);
    UnmapViewOfFile(b);
    UnmapViewOfFile(a);
    a = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0x1000);
    look("part", "one page", a, 0);
    look("part", "the page after it", a, 0x1000);
    UnmapViewOfFile(a);
    CloseHandle(m);
    CloseHandle(r);
    CloseHandle(f);
    DeleteFileA(F);
}

/* the file of a metafile: r/RW, r/R, 0/RW, w/RW and rw/- opens of it */
static void opens_now(const char *what, const char *n)
{
    static const struct { DWORD a, s; } o[] = {
        { GENERIC_READ, 3 }, { GENERIC_READ, 1 }, { 0, 3 }, { GENERIC_WRITE, 3 }, { GENERIC_READ | GENERIC_WRITE, 0 },
    };
    char row[6] = { 0 };
    for (int i = 0; i < 5; i++)
        row[i] = mark_of(at(n, o[i].a, o[i].s, OPEN_EXISTING, 0));
    HANDLE h = at(n, GENERIC_READ, 3, OPEN_EXISTING, 0);
    say("API mfile %s: %s size %d", what, row, h == BAD ? -1 : (int)GetFileSize(h, NULL));
    if (h != BAD)
        CloseHandle(h);
}

void metafiles(void)
{
    DeleteFileA(F);
    CLR;
    HDC dc = CreateEnhMetaFileA(NULL, F, NULL, NULL);
    DWORD e = GetLastError();
    say("API mfile emf create: %d %d", dc != NULL, e);
    opens_now("emf recording", F);
    Rectangle(dc, 1, 1, 9, 9);
    CLR;
    HENHMETAFILE m = CloseEnhMetaFile(dc);
    e = GetLastError();
    say("API mfile emf close: %d %d", m != NULL, e);
    opens_now("emf closed", F);
    HENHMETAFILE c = CopyEnhMetaFileA(m, G);
    opens_now("emf copied", G);
    DeleteEnhMetaFile(c);
    DeleteEnhMetaFile(m);
    opens_now("emf deleted", F);
    m = GetEnhMetaFileA(F);
    opens_now("emf loaded", F);
    DeleteEnhMetaFile(m);
    DeleteFileA(F);
    CLR;
    dc = CreateMetaFileA(F);
    e = GetLastError();
    say("API mfile wmf create: %d %d", dc != NULL, e);
    opens_now("wmf recording", F);
    CLR;
    HMETAFILE w = CloseMetaFile(dc);
    e = GetLastError();
    say("API mfile wmf close: %d %d", w != NULL, e);
    opens_now("wmf closed", F);
    DeleteMetaFile(w);
    HANDLE h = at(F, GENERIC_READ, 3, OPEN_EXISTING, 0);    /* somebody reads it */
    CLR;
    dc = CreateEnhMetaFileA(NULL, F, NULL, NULL);
    e = GetLastError();
    say("API mfile emf over an open file: %d %d", dc != NULL, e);
    CLR;
    dc = CreateMetaFileA(F);
    e = GetLastError();
    say("API mfile wmf over an open file: %d %d", dc != NULL, e);
    CloseHandle(h);
    CLR;
    dc = CreateEnhMetaFileA(NULL, "C:\\NODIR\\A.EMF", NULL, NULL);
    e = GetLastError();
    say("API mfile emf in no folder: %d %d", dc != NULL, e);
    DeleteFileA(F);
    DeleteFileA(G);
}
