/* Files of a copy or move test between C: and a second drive (FMTEST,
 * SHFTEST): makes them, compares them and finds what is left over. The
 * includer has debug_out and is_dots and says its TESTNAME.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FILES_H
#define FILES_H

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
    wsprintfA(b, TESTNAME ": FAIL %s: %s\r\n", part, what);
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
            left += !lstrcmpiA(p + lstrlenA(p) - 4, ".TMP");
            SetFileAttributesA(p, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(p);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    SetFileAttributesA(dir, FILE_ATTRIBUTE_DIRECTORY);
    RemoveDirectoryA(dir);
    return left;
}

/* The next check: name, on empty folders C:\FMT and D:\FMT */
static void clean(const char *name)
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
}

static HANDLE hold(const char *p, DWORD share)
{
    return CreateFileA(at(p), GENERIC_READ, share, 0, OPEN_EXISTING, 0, 0);
}

/* D:'s letter from the argument, and the big file's contents; the first
 * letter of what follows, or 0 */
static int prepare(const char *arg)
{
    DWORD i;
    if (arg[0])
        d_root[0] = arg[0];
    for (i = 0; i < BIG; i++)
        big[i] = (char)(i * 7 + (i >> 8));
    return arg[0] && arg[1] && arg[2] == ' ' ? arg[3] : 0;
}

static void __attribute__((noreturn)) end(void)
{
    char b[80];
    clean("end");
    wsprintfA(b, TESTNAME ": %d checks, %d failed\r\n" TESTNAME ": %s\r\n", count, failed, failed ? "FAIL" : "PASS");
    debug_out(b);
    ExitProcess((UINT)failed);
}
#endif
