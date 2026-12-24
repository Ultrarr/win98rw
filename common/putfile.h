/* Replacing and deleting files so that a failure loses nothing: FM and
 * SHELL32's SHFileOperation (docs/testing/shell.md). An includer has
 * <windows.h> and says how its temporary files begin (PUT_PREFIX).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PUTFILE_H
#define PUTFILE_H

/* the folder of path, with its backslash; "" for a bare name */
static int folder_of(char *out, const char *path)
{
    int i, n = 0;
    for (i = 0; path[i]; i++)
        if (path[i] == '\\' || path[i] == '/' || path[i] == ':')
            n = i + 1;
    lstrcpynA(out, path, n < MAX_PATH ? n + 1 : MAX_PATH);
    return n;
}

/* A new empty file in the folder of path, for its new or its old contents */
static int temp_beside(char *out, const char *path)
{
    char dir[MAX_PATH];
    if (!folder_of(dir, path))
        lstrcpyA(dir, ".");
    return GetTempFileNameA(dir, PUT_PREFIX, 0, out) != 0;
}

/* Renames from, a file on the same drive, to dst. A file dst steps aside
 * first and goes only when the new one is in its place, else it comes back
 * as it was. If even that fails, stranded has the name it was left under,
 * otherwise "". */
static int put_file(const char *from, const char *dst, char stranded[MAX_PATH])
{
    char old[MAX_PATH], name[MAX_PATH];
    WIN32_FIND_DATAA fd;
    DWORD e;
    HANDLE h = FindFirstFileA(dst, &fd);

    stranded[0] = 0;
    if (h == INVALID_HANDLE_VALUE)
        return MoveFileA(from, dst);
    FindClose(h);
    /* its own long name, also when dst has the short one */
    if (folder_of(name, dst) + lstrlenA(fd.cFileName) >= MAX_PATH) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return 0;
    }
    lstrcatA(name, fd.cFileName);
    if (!temp_beside(old, dst) || !DeleteFileA(old) || !MoveFileA(name, old))
        return 0;
    if (MoveFileA(from, name)) {
        SetFileAttributesA(old, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(old);
        return 1;
    }
    e = GetLastError();
    if (!MoveFileA(old, name))
        lstrcpyA(stranded, old);
    SetLastError(e);
    return 0;
}

/* Deletes a file or an empty folder; one that stays keeps its attributes */
static int remove_entry(const char *path, DWORD attr)
{
    int dir = attr & FILE_ATTRIBUTE_DIRECTORY;
    int guarded = attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    DWORD e;

    if (guarded)
        SetFileAttributesA(path, dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL);
    if (dir ? RemoveDirectoryA(path) : DeleteFileA(path))
        return 1;
    e = GetLastError();
    if (guarded)
        SetFileAttributesA(path, attr);
    SetLastError(e);
    return 0;
}

/* Writes the disk of path out, before the sources of its copies go. The
 * kernel flushes the whole disk with any file on it. */
static int flush_disk_of(const char *path)
{
    char temp[MAX_PATH];
    HANDLE h;
    DWORD e;
    int ok;

    if (!temp_beside(temp, path))
        return 0;
    h = CreateFileA(temp, GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
    ok = h != INVALID_HANDLE_VALUE && FlushFileBuffers(h);
    e = GetLastError();
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    DeleteFileA(temp);
    SetLastError(e);
    return ok;
}
#endif
