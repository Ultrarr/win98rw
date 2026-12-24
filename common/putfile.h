/* Replacing and deleting files so that a failure loses nothing: FM,
 * SHELL32's SHFileOperation (docs/testing/shell.md) and W98AGENT. An
 * includer has <windows.h> and says how its temporary files begin
 * (PUT_PREFIX).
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

/* The files an operation has replaced. Each old one stays under a temporary
 * name until the new ones are on the disk: a write that fails late, in the
 * background, is told only by a flush. One flush serves many files
 * (docs/testing/shell.md has the times). Zeroed at the start; settle() at
 * the end, and before a folder with such files is itself copied or moved. */
#define PUT_FILES 64                /* our choice, and what they may take: */
#define PUT_BYTES 16384
struct replaced {
    int n, len;
    char *names;                    /* per file: its path, the old one's, and where the new one came from
                                     * if it was moved, else "" */
    WORD at[PUT_FILES];
};

/* The end of the operation for the files in r: their disk is written out and
 * the old ones go. If that fails, each old one gets its name back, a new
 * one that was moved goes back and a copy is deleted; stranded has the
 * name of an old file that could not return, otherwise "". also: a path on
 * another disk to write out as well, or NULL. 0 with the error if a disk
 * failed; restored is then the number of files that were put back. */
static int settle(struct replaced *r, const char *also, char stranded[MAX_PATH], int *restored)
{
    int i, ok = 1;
    DWORD e = 0;

    stranded[0] = 0;
    *restored = 0;
    if (r->n) {
        ok = flush_disk_of(r->names);
        if (also && (*also | 0x20) == (*r->names | 0x20))
            also = NULL;
    }
    if (!ok)
        e = GetLastError();
    /* the last first: a file may be here twice */
    for (i = r->n; i-- > 0;) {
        const char *name = r->names + r->at[i], *old = name + lstrlenA(name) + 1, *from = old + lstrlenA(old) + 1;
        if (ok) {
            SetFileAttributesA(old, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(old);
            continue;
        }
        if (*from)
            MoveFileA(name, from);
        else {
            SetFileAttributesA(name, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(name);
        }
        if (MoveFileA(old, name))
            ++*restored;
        else
            lstrcpyA(stranded, old);
    }
    r->n = r->len = 0;
    if (ok && also && !flush_disk_of(also))
        return 0;
    if (!ok)
        SetLastError(e);
    return ok;
}

/* Is there room in r for one more file, on the drive of dst? If not, settle() first. */
static inline int put_room(const struct replaced *r, const char *dst)
{
    return !r->n || (r->n < PUT_FILES && r->len <= PUT_BYTES - 3 * MAX_PATH && (*dst | 0x20) == (*r->names | 0x20));
}

/* Renames from, a file on the same drive, to dst; moved: from is the user's
 * file, not a copy. A file dst steps aside first and is noted in r, which
 * has put_room(). If the new one cannot take its place, it comes back as it
 * was. If even that fails, stranded has the name it was left under,
 * otherwise "". */
static int put_file(struct replaced *r, const char *from, const char *dst, int moved, char stranded[MAX_PATH])
{
    char old[MAX_PATH], name[MAX_PATH], *p;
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
    if (!r->names && !(r->names = HeapAlloc(GetProcessHeap(), 0, PUT_BYTES))) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    if (!temp_beside(old, dst) || !DeleteFileA(old) || !MoveFileA(name, old))
        return 0;
    if (MoveFileA(from, name)) {
        p = r->names + r->len;
        r->at[r->n++] = (WORD)r->len;
        lstrcpyA(p, name);
        p += lstrlenA(p) + 1;
        lstrcpyA(p, old);
        p += lstrlenA(p) + 1;
        lstrcpynA(p, moved ? from : "", MAX_PATH);
        r->len = (int)(p - r->names) + lstrlenA(p) + 1;
        return 1;
    }
    e = GetLastError();
    if (!MoveFileA(old, name))
        lstrcpyA(stranded, old);
    SetLastError(e);
    return 0;
}

/* Would the old files that wait in r make room for what failed with e? */
static inline int settle_helps(const struct replaced *r, DWORD e)
{
    return r->n && (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_CANNOT_MAKE);
}

/* Deletes a file or an empty folder; one that stays keeps its attributes */
static inline int remove_entry(const char *path, DWORD attr)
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
#endif
