/* KERNEL32.DLL for win98rw: what is done to a name and not to an open
 * file: deleting, moving, attributes, directories, drives and their free
 * space, searches (FindFirstFileA), temporary names and SearchPathA.
 * Open files are in file.c, which also has the kernel's own disks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/files.h"

/* A name on B: where there is one floppy drive only: DOS takes B: for the
 * same drive as A:, asks on the screen for the other diskette and waits for
 * a key, which stops everything. On Windows 98 the drive is not there
 * (docs/testing/win32.md, "Less common exports"): such names never go to
 * DOS, and each call gives the error it gives there. */
int no_floppy_b(const char *name)
{
    return name && (name[0] | 0x20) == 'b' && name[1] == ':' && !(GetLogicalDrives() & 2) && !(kio_drives(0) & 2);
}

/* a name with the letter of a drive that is not there */
static int no_drive(const char *name)
{
    u32 d = name && name[0] && name[1] == ':' ? (u32)(name[0] | 0x20) - 'a' : 26;
    return d < 26 && !((GetLogicalDrives() | kio_drives(0)) >> d & 1);
}

static BOOL path_call(u32 ax, LPCSTR name)
{
    if (no_floppy_b(name)) {
        SETERR(ax == 0x3A00 || ax == 0x3B00 ? ERROR_INVALID_DRIVE : ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (!name || !xb_put_name(name, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct rm r = { 0 };
    r.eax = ax; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    return TRUE;
}

/* an empty name, or more separators at its end than Windows 98 takes
 * there: the error it gives */
static BOOL tail_ok(LPCSTR n, u32 most)
{
    if (!n || (*n && name_tail(n) <= most))
        return TRUE;
    SETERR(*n ? ERROR_PATH_NOT_FOUND : ERROR_BAD_PATHNAME);
    return FALSE;
}

/* a path call to the kernel (428h op) or else to DOS (ax) */
static BOOL path_op(u32 op, u32 ax, LPCSTR n, u32 wait)
{
    int e = kio_pathop(n, op, NULL, NULL, NULL, wait);
    if (e < 0)
        return path_call(ax, n);
    if (e)
        SETERR(dos_err((u32)e));
    return !e;
}

__attribute__((noinline)) EXPORT BOOL WINAPI DeleteFileA(LPCSTR n) { return path_op(2, 0x4100, n, K32_WAITS()); }
EXPORT BOOL WINAPI CreateDirectoryA(LPCSTR n, LPSECURITY_ATTRIBUTES sa)
{
    (void)sa;
    if (!tail_ok(n, 1))
        return FALSE;
    if (path_op(3, 0x3900, n, 0))
        return TRUE;
    /* DOS says "access denied" for a name that exists; Win32 says so
     * (installers create every level of a path and skip that error) */
    DWORD e = GetLastError();
    SETERR(e == ERROR_ACCESS_DENIED && GetFileAttributesA(n) != INVALID_FILE_ATTRIBUTES ? ERROR_ALREADY_EXISTS : e);
    return FALSE;
}

/* a new directory with the attributes of another file or directory */
EXPORT BOOL WINAPI CreateDirectoryExA(LPCSTR like, LPCSTR n, LPSECURITY_ATTRIBUTES sa)
{
    if (!like || !n) {
        SETERR(ERROR_BAD_PATHNAME);
        return FALSE;
    }
    DWORD at = GetFileAttributesA(like), keep = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
    if (at == INVALID_FILE_ATTRIBUTES || !CreateDirectoryA(n, sa))
        return FALSE;
    if (at & keep)
        SetFileAttributesA(n, at & keep);
    return TRUE;
}

/* DOS keeps a drive's current directory: it is not removed (error 10h,
 * ERROR_CURRENT_DIRECTORY), RemoveDirectory(".") included */
EXPORT BOOL WINAPI RemoveDirectoryA(LPCSTR n)
{
    if (!tail_ok(n, 1))
        return FALSE;
    char full[MAX_PATH], here[MAX_PATH];
    DWORD fl = n ? GetFullPathNameA(n, sizeof full, full, NULL) : 0;
    DWORD hl = GetCurrentDirectoryA(sizeof here, here);
    if (fl && fl < sizeof full && hl && hl < sizeof here) {
        while (fl > 3 && full[fl - 1] == '\\')
            full[--fl] = 0;
        while (hl > 3 && here[hl - 1] == '\\')
            here[--hl] = 0;
        char sf[MAX_PATH], sh[MAX_PATH];
        /* the same directory however it is named (long or short) */
        if (!stricmp_(full, here) ||
            (GetShortPathNameA(full, sf, sizeof sf) && GetShortPathNameA(here, sh, sizeof sh) &&
             !stricmp_(sf, sh))) {
            SETERR(ERROR_CURRENT_DIRECTORY);
            return FALSE;
        }
    }
    if (path_op(4, 0x3A00, n, 0))
        return TRUE;
    if (n && name_tail(n) && GetLastError() == ERROR_FILE_NOT_FOUND)
        SETERR(ERROR_PATH_NOT_FOUND);
    return FALSE;
}
EXPORT BOOL WINAPI SetCurrentDirectoryA(LPCSTR n)
{
    char full[MAX_PATH];
    DWORD fl = n ? GetFullPathNameA(n, sizeof full, full, NULL) : 0;
    int up = 0;                     /* "..": DOS refuses it in the root, Win32 stays there */
    for (const char *p = n; p && *p; p++)
        up |= p[0] == '.' && p[1] == '.';
    if (!path_call(0x3B00, up && fl && fl < sizeof full ? full : n))
        return FALSE;
    if (n[0] && n[1] == ':') {      /* the drive too, as in Win32 */
        struct rm r = { 0 };
        r.eax = 0x0E00;
        r.edx = (u32)((n[0] | 0x20) - 'a');
        dos(&r);
    }
    cwd_read(cur);                  /* this process's directory from now on */
    cur->lcwd[0] = 0;
    if (fl && fl < sizeof full) {   /* GetCurrentDirectory gives it back as it was named */
        if (fl > 3 && full[fl - 1] == '\\')
            full[fl - 1] = 0;
        strcpy_(cur->lcwd, full);
        strcpy_(cur->lcwd_of, cur->cwd);
    }
    return TRUE;
}

__attribute__((noinline)) EXPORT DWORD WINAPI GetFileAttributesA(LPCSTR name)
{
    if (!tail_ok(name, 1))
        return INVALID_FILE_ATTRIBUTES;
    u32 c = 0;
    int e = kio_pathop(name, 0, &c, NULL, NULL, K32_WAITS());
    if (e >= 0) {
        if (e) {                    /* Windows 98: no disc in the drive is "access denied" here */
            SETERR(e == ERROR_NOT_READY ? ERROR_ACCESS_DENIED : dos_err((u32)e));
            return INVALID_FILE_ATTRIBUTES;
        }
        c &= 0x37;
        return c ? c : FILE_ATTRIBUTE_NORMAL;
    }
    if (no_floppy_b(name)) {
        SETERR(ERROR_ACCESS_DENIED);
        return INVALID_FILE_ATTRIBUTES;
    }
    if (!name || !xb_put_name(name, 0))
        return INVALID_FILE_ATTRIBUTES;
    struct rm r = { 0 };
    r.eax = 0x4300; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return INVALID_FILE_ATTRIBUTES;
    }
    u32 a = r.ecx & 0x37;
    return a ? a : FILE_ATTRIBUTE_NORMAL;
}

/* DOS says "access denied" when the new name is taken; Win32 says so.
 * A file that is not there counts before a new folder that is not. */
static DWORD move_err(u32 e, LPCSTR from, LPCSTR to)
{
    if ((e & 0xFFFF) == 3 && GetFileAttributesA(from) == INVALID_FILE_ATTRIBUTES)
        return GetLastError();
    if ((e & 0xFFFF) == 5 && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES)
        return ERROR_ALREADY_EXISTS;
    if ((e & 0xFFFF) == 3 && no_drive(to))
        return ERROR_ACCESS_DENIED;
    return dos_err(e);
}

EXPORT BOOL WINAPI MoveFileA(LPCSTR from, LPCSTR to)
{
    char a[KIO_PATH], b[KIO_PATH];
    static struct k32_lname ln;
    static char nw[MAX_PATH];
    u32 lp = 0;
    if (!tail_ok(from, 1) || !tail_ok(to, 1))
        return FALSE;
    if (from && name_tail(from)) {
        DWORD at = GetFileAttributesA(from);
        if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) {
            SETERR(ERROR_INVALID_NAME);     /* only a directory takes the separator */
            return FALSE;
        }
    }
    if (to && lfn_new(to, nw, sizeof nw, &ln) && kio_path(nw, b))
        lp = (u32)&ln;              /* to a long name */
    if (kio_path(from, a) && (lp || kio_path(to, b))) {
        if (!lp && !stricmp_(a, b) && lfn_last(to, &ln))
            lp = (u32)&ln;          /* the same file, its name in another case */
        u32 si = (u32)a, di = (u32)b;
        u32 e = k32_vcall(W98RW_FS_RENAME, NULL, NULL, &lp, &si, &di);
        lfn_changed_at(a, b);
        if (e == 0x0F)
            kio_drives(1);
        else {
            if (e)
                SETERR(move_err(e, from, to));
            else
                ini_changed();
            return !e;
        }
    }
    if (no_floppy_b(from) || no_floppy_b(to)) {
        SETERR(no_floppy_b(from) ? ERROR_ACCESS_DENIED : ERROR_INVALID_DRIVE);
        return FALSE;
    }
    if (!from || !to || !xb_put_name(from, 0) || !xb_put_name(to, 512))
        return FALSE;
    struct rm r = { 0 };
    r.eax = 0x5600; r.edx = xb_off(xb); r.edi = xb_off(xb + 512);
    if (dos(&r)) {
        SETERR(move_err(r.eax, from, to));
        return FALSE;
    }
    return TRUE;
}

/* Windows 98 has no MOVEFILE_DELAY_UNTIL_REBOOT (setup programs use
 * WININIT.INI's [rename] instead): such a call fails, as there */
EXPORT BOOL WINAPI MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
    if (flags & MOVEFILE_DELAY_UNTIL_REBOOT || !to) {
        SETERR(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    if (MoveFileA(from, to))
        return TRUE;
    DWORD e = GetLastError();
    if (flags & MOVEFILE_REPLACE_EXISTING && (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS)
        && GetFileAttributesA(from) != INVALID_FILE_ATTRIBUTES) {
        if (flags & MOVEFILE_COPY_ALLOWED) {
            if (CopyFileA(from, to, FALSE) && DeleteFileA(from))
                return TRUE;
            return FALSE;
        }
        if (DeleteFileA(to) && MoveFileA(from, to))
            return TRUE;
        return FALSE;
    }
    if (flags & MOVEFILE_COPY_ALLOWED && e == ERROR_NOT_SAME_DEVICE && CopyFileA(from, to, TRUE))
        return DeleteFileA(from);
    SETERR(e);
    return FALSE;
}

/* the current directory of drive d (1 = A:, 0 = the current drive) into
 * out, MAX_PATH bytes, as "X:\\dir"; 0 if DOS has none */
static u32 cwd_of(u32 d, char *out)
{
    struct rm r = { 0 };
    if (!d) {
        r.eax = 0x1900;
        dos(&r);
        d = (r.eax & 0xFF) + 1;
    }
    char two[3] = { (char)('A' + d - 1), ':', 0 };
    if (no_floppy_b(two)) {
        strcpy_(out, "B:\\");
        return 3;
    }
    r.eax = 0x4700; r.edx = d; r.esi = xb_off(xb + 3);
    if (dos(&r)) {                  /* a SUBST drive taken away: still where it was */
        if ((u32)((u8)cur->lcwd[0] | 0x20) - 'a' != d - 1)
            return 0;
        strcpy_(out, cur->lcwd);
        return strlen(out);
    }
    xb[0] = (u8)('A' + d - 1); xb[1] = ':'; xb[2] = '\\';
    if (cur->lcwd[0] && !stricmp_((char *)xb, cur->lcwd_of)) {
        strcpy_(out, cur->lcwd);    /* where SetCurrentDirectory was told */
        return strlen(out);
    }
    nls_name_from_dos((char *)xb);
    u32 l = strlen((char *)xb);
    if (l >= MAX_PATH)
        return 0;
    memcpy(out, xb, l + 1);
    return l;
}

EXPORT DWORD WINAPI GetCurrentDirectoryA(DWORD n, LPSTR buf)
{
    char d[MAX_PATH];
    u32 l = cwd_of(0, d);
    if (!l)
        return 0;
    if (l + 1 > n)
        return l + 1;
    memcpy(buf, d, l + 1);
    return l;
}

/* As in Windows, from the name alone: the current directory of the drive
 * in front of a relative name, then "." and ".." taken out. The file
 * system is not asked, so long names stay long and case stays as given. */
EXPORT DWORD WINAPI GetFullPathNameA(LPCSTR name, DWORD n, LPSTR buf, LPSTR *file)
{
    char t[MAX_PATH * 2 + 4];
    u32 root, l;                    /* t[0, root): what ".." does not go above */
    if (!name || !name[0]) {
        SETERR(ERROR_INVALID_NAME);
        return 0;
    }
    int sl0 = name[0] == '\\' || name[0] == '/';
    const char *rest;
    if (sl0 && (name[1] == '\\' || name[1] == '/')) {
        /* \\server\share or \\.\device: up to the share is the root */
        const char *q = name + 2;
        int parts = 0;
        l = 0;
        t[l++] = '\\'; t[l++] = '\\';
        while (*q && parts < 2 && l < MAX_PATH) {
            if (*q == '\\' || *q == '/') {
                if (++parts == 2)
                    break;
                t[l++] = '\\';
            } else
                t[l++] = *q;
            q++;
        }
        root = l;
        rest = q;
    } else if (name[0] && name[1] == ':') {
        char c = (char)(name[0] & ~0x20);
        if (name[2] == '\\' || name[2] == '/') {
            t[0] = c; t[1] = ':';
            l = 2;
            rest = name + 2;
        } else {                    /* X:name: from X:'s own directory */
            l = (c >= 'A' && c <= 'Z') ? cwd_of((u32)(c - 'A' + 1), t) : 0;
            if (!l) {
                t[0] = c; t[1] = ':';
                l = 2;
            }
            rest = name + 2;
        }
        root = 2;
    } else {
        l = cwd_of(0, t);
        if (!l) {
            SETERR(ERROR_INVALID_NAME);
            return 0;
        }
        root = 2;
        if (sl0)
            l = 2;                  /* \name: the current drive's root */
        rest = name;
    }
    /* t[root, l) is "\\a\\b" or empty; add rest's parts */
    if (l > root && t[l - 1] == '\\')
        l--;
    const char *q = rest;
    while (*q) {
        while (*q == '\\' || *q == '/')
            q++;
        const char *e = q;
        while (*e && *e != '\\' && *e != '/')
            e++;
        u32 k = (u32)(e - q);
        if (!k)
            break;
        if (k == 1 && q[0] == '.') {
            /* nothing */
        } else if (k == 2 && q[0] == '.' && q[1] == '.') {
            while (l > root && t[l - 1] != '\\')
                l--;
            if (l > root)
                l--;
        } else {
            if (l + 1 + k >= sizeof t - 2) {
                SETERR(ERROR_FILENAME_EXCED_RANGE);
                return 0;
            }
            t[l++] = '\\';
            memcpy(t + l, q, k);
            l += k;
        }
        q = e;
    }
    int dir = l == root || (q > name && (q[-1] == '\\' || q[-1] == '/'));
    if (dir)
        t[l++] = '\\';
    t[l] = 0;
    if (l + 1 > n)
        return l + 1;
    memcpy(buf, t, l + 1);
    if (file) {
        *file = NULL;
        if (!dir)
            for (char *c = buf; *c; c++)
                if (*c == '\\')
                    *file = c + 1;
    }
    return l;
}

/* FindFirstFile/FindNextFile through a DTA per search in our heap, or
 * the kernel's search record on its drives */
struct kfind {
    u32 magic, drive, dir, idx;
    u8 pat[11], attr;
    u8 fattr, pad[3];
    u32 size, datetime, cdatetime, adate;
    u8 name[11], lossy;             /* lossy: lname has "_" for what the code page lacks */
    char lname[260];                /* the long name (DOS code page), "" if none */
};
#define KFIND_IFS 0x444E4649        /* the kernel's search on a file system driver's drive */
struct find { u8 kio; u8 dta[43]; struct kfind k; char dir[260]; };  /* dir: for the long names (lfn.c) */

EXPORT BOOL WINAPI SetFileAttributesA(LPCSTR name, DWORD attr)
{
    u32 c = attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                    FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    int e = kio_pathop(name, 1, &c, NULL, NULL, 0);
    if (e >= 0) {
        if (e)
            SETERR(dos_err((u32)e));
        return !e;
    }
    if (no_floppy_b(name)) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (!name || !xb_put_name(name, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct rm r = { 0 };
    r.eax = 0x4301; r.edx = xb_off(xb);
    r.ecx = attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                    FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    return TRUE;
}

/* a byte of the DOS VM's memory, which is ours too, by segment and offset */
static const u8 *rm_ptr(u32 seg, u32 off)
{
    u32 a = ((seg & 0xFFFF) << 4) + (off & 0xFFFF);
    __asm__ volatile("" : "+r"(a));     /* not a null pointer, whatever the compiler thinks */
    return (const u8 *)a;
}

/* C: to Z: as DOS answers for each (INT 21h/4408h: 0Fh is "invalid
 * drive"; other errors, 1 from a network or CD-ROM redirector, still mean
 * the drive is there): 24 calls */
static DWORD drives_ioctl(void)
{
    DWORD mask = 0;
    for (u32 d = 3; d <= 26; d++) {
        struct rm r = { 0 };
        r.eax = 0x4408; r.ebx = d;
        if (!dos(&r) || (r.eax & 0xFFFF) != 0x0F)
            mask |= 1u << (d - 1);
    }
    return mask;
}

/* The same from DOS's own table of drives, without a call: the current
 * directory structures (the array at offset 16h of the list of lists,
 * INT 21h AH=52h; LASTDRIVE entries of 58h bytes) have a flags word at
 * 43h whose top two bits say that the drive is a disk or a redirector's.
 * ~0 when the table is not where DOS 4 and later keep it. */
static const u8 *drive_entry(u32 d)
{
    static const u8 *lol;
    static int asked;
    if (!asked) {
        asked = 1;
        struct rm r = { 0 };
        r.eax = 0x5200;
        if (!rm_int(0x21, &r) && ((r.es << 4) + (r.ebx & 0xFFFF)))
            lol = rm_ptr(r.es, r.ebx);
    }
    if (!lol)
        return NULL;
    u32 off = *(const u16 *)(lol + 0x16), seg = *(const u16 *)(lol + 0x18), last = lol[0x21];
    if ((!seg && !off) || last < 3 || last > 26 || d >= last)
        return NULL;
    return (const u8 *)rm_ptr(seg, off) + d * 0x58;
}

static DWORD drives_cds(void)
{
    const u8 *e;
    DWORD mask = 0;
    for (u32 d = 2; (e = drive_entry(d)) != NULL; d++)
        if (*(const u16 *)(e + 0x43) & 0xC000)
            mask |= 1u << d;
    return mask ? mask : ~0u;
}

/* A: and B: only when the BIOS reports floppies (the equipment word at
 * 0040:0010, what INT 11h returns); C: to Z: when DOS knows the drive.
 * The first time both ways of asking DOS are compared: where they agree
 * the table is read from then on, which needs no call at all. */
EXPORT DWORD WINAPI GetLogicalDrives(void)
{
    static int cds_ok;                  /* 1: the table agrees with the calls, -1: it does not */
    DWORD mask = 0;
    u32 equip = *(const u16 *)rm_ptr(0x40, 0x10);
    if (equip & 1)
        mask |= (equip >> 6 & 3) ? 3 : 1;
    DWORD c = cds_ok >= 0 ? drives_cds() : ~0u;
    if (cds_ok > 0 && c != ~0u)
        return mask | c;
    DWORD m = drives_ioctl();
    if (!cds_ok)
        cds_ok = c == m ? 1 : -1;
    return mask | m;
}

/* what drive d (0: A:) stands for when it is a SUBST drive (kernel/subst.c):
 * to gets the directory, real (if given) the same in 8.3 names, both ANSI and
 * MAX_PATH bytes; 0 if it is none. to NULL: only whether it is one */
int drive_subst(u32 d, char *to, char *real)
{
    static char b[SUBST_MAX + SUBST_REAL];
    u32 bx = d, cx = 2, si = (u32)b;
    if (!k32_have_vendor() || k32_vcall(W98RW_SUBST, &bx, &cx, NULL, &si, NULL))
        return 0;
    if (!to)
        return 1;
    nls_name_from_dos(b);
    nls_name_from_dos(b + SUBST_MAX);
    strcpy_(to, b);
    if (strlen(to) == 2)
        lstrcatA(to, "\\");
    if (real)
        strcpy_(real, b + SUBST_MAX);
    return 1;
}

/* The drives changed: ours are asked for again, and the programs are told
 * (WM_DEVICECHANGE) when there are windows at all */
static void drives_changed(void)
{
    kio_drives(1);
    lfn_changed();
    DWORD e = GetLastError();
    HMODULE u = GetModuleHandleA("USER32.DLL");
    BOOL own = !u;
    if (own)
        u = LoadLibraryA("USER32.DLL");
    void (WINAPI *tell)(void) = u ? (void *)GetProcAddress(u, "W98RW_DriveChange") : NULL;
    if (tell)
        tell();
    if (own && u)
        FreeLibrary(u);
    SETERR(e);
}

/* Makes and removes SUBST drives, and nothing else, as on Windows 98:
 * no other device names, the flags beyond DDD_REMOVE_DEFINITION change
 * nothing, and a drive has one definition: a second one takes the first
 * one's place, and to remove it no directory need be given. -1 when
 * something was done, 1 when there was nothing to remove. */
EXPORT BOOL WINAPI DefineDosDeviceA(DWORD flags, LPCSTR name, LPCSTR target)
{
    int gone = (flags & DDD_REMOVE_DEFINITION) != 0;
    char t[MAX_PATH], b[MAX_PATH];
    if (!name || (!target && !gone)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    u32 d = (u32)(name[0] | 0x20) - 'a';
    if (strlen(name) != 2 || name[1] != ':' || d >= 26) {
        SETERR(ERROR_BAD_PATHNAME);
        return FALSE;
    }
    int was = drive_subst(d, b, NULL);
    if (!was && (GetLogicalDrives() & 1u << d)) {
        SETERR(ERROR_ACCESS_DENIED);    /* a real drive stays what it is */
        return FALSE;
    }
    u32 bx = d, cx = 1;
    if (gone) {
        if (!was)
            return TRUE;
        k32_vcall(W98RW_SUBST, &bx, &cx, NULL, NULL, NULL);
        drives_changed();
        return -1;
    }
    /* the directory: looked up before the old definition goes. The kernel
     * finds it by any of its names; on DOS's drives it cannot look */
    u32 n = strlen(target), on = (u32)(target[0] | 0x20) - 'a';
    if (!n || n >= sizeof t || (n > 1 && target[1] == ':' && (on == d || on >= 26)) ||
        !(GetFileAttributesA(target) != INVALID_FILE_ATTRIBUTES && (GetFileAttributesA(target) & FILE_ATTRIBUTE_DIRECTORY))) {
        SETERR(ERROR_BAD_PATHNAME);
        return FALSE;
    }
    strcpy_(t, target);
    nls_name_to_dos(t);
    u32 e;
    if (was) {
        k32_vcall(W98RW_SUBST, &bx, &cx, NULL, NULL, NULL);
        bx = d;
    }
    cx = 0;
    u32 si = (u32)t;
    e = k32_vcall(W98RW_SUBST, &bx, &cx, NULL, &si, NULL);
    if (e && was) {                     /* not a name for a drive after all: as it was */
        nls_name_to_dos(b);
        bx = d, cx = 0, si = (u32)b;
        k32_vcall(W98RW_SUBST, &bx, &cx, NULL, &si, NULL);
    }
    if (!e || was)
        drives_changed();
    if (e) {
        SETERR(ERROR_BAD_PATHNAME);
        return FALSE;
    }
    return -1;
}

/* The name of a DOS device or drive: itself, or the directory a SUBST
 * drive stands for. Unlike Windows NT's the count leaves out the closing
 * zero, and there is no list of all names. */
EXPORT DWORD WINAPI QueryDosDeviceA(LPCSTR name, LPSTR out, DWORD n)
{
    char to[MAX_PATH] = "";
    if (!name) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    u32 len = strlen(name), c = (u32)(name[0] | 0x20) - 'a';
    if (len == 2 && name[1] == ':' && c < 26 && (GetLogicalDrives() & 1u << c)) {
        if (!drive_subst(c, to, NULL))
            strcpy_(to, name);
    } else if (len == 4 && name[3] >= '1' && name[3] <= '4') {
        /* the ports the BIOS found: 0040:0000 COM1-COM4, 0008 LPT1-LPT3 */
        const u16 *port = (const u16 *)rm_ptr(0x40, 0);
        char dev[4] = { (char)(name[0] & ~0x20), (char)(name[1] & ~0x20), (char)(name[2] & ~0x20), 0 };
        u32 i = (u32)name[3] - '1';
        if ((!stricmp_(dev, "COM") && port[i]) || (!stricmp_(dev, "LPT") && i < 3 && port[4 + i]))
            strcpy_(to, name);
    }
    len = strlen(to);
    if (!len || len >= n) {
        SETERR(len ? ERROR_INSUFFICIENT_BUFFER : ERROR_FILE_NOT_FOUND);
        return 0;
    }
    strcpy_(out, to);
    return len;
}

static BOOL free_space(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totc, u32 wait)
{
    u32 drv;
    if (root && root[0] && root[1] == ':')
        drv = (u32)((root[0] | 0x20) - 'a');
    else {
        if (!cur->cwd[0]) {
            cwd_sync();
            if (!cur->cwd[0])
                cwd_read(cur);
        }
        drv = (u32)((cur->cwd[0] | 0x20) - 'a');
    }
    if (drv < 26 && (kio_drives(0) & (1u << drv))) {
        u32 b = drv, c = 0, d = 0, si = 0;
        u32 e = k32_vcall(W98RW_FS_SPACE | wait, &b, &c, &d, &si, NULL);
        if (!e) {
            if (spc) *spc = b;
            if (bps) *bps = c;
            if (freec) *freec = d;
            if (totc) *totc = si;
            return TRUE;
        }
        if (e == ERROR_NOT_READY || e == ERROR_GEN_FAILURE) {
            SETERR(e == ERROR_NOT_READY ? ERROR_INVALID_DRIVE : e);     /* an empty drive: 15, as Windows 98 */
            return FALSE;
        }
        kio_drives(1);
    }
    if (no_floppy_b(root)) {
        SETERR(ERROR_INVALID_DRIVE);
        return FALSE;
    }
    struct rm r = { 0 };
    r.eax = 0x3600;
    r.edx = root && root[0] && root[1] == ':' ? (u32)((root[0] | 0x20) - 'a' + 1) : 0;
    if (dos(&r) || (r.eax & 0xFFFF) == 0xFFFF) {
        SETERR(ERROR_INVALID_DRIVE);
        return FALSE;
    }
    if (spc) *spc = r.eax & 0xFFFF;
    if (bps) *bps = r.ecx & 0xFFFF;
    if (freec) *freec = r.ebx & 0xFFFF;
    if (totc) *totc = r.edx & 0xFFFF;
    return TRUE;
}

/* a CD as Windows 98's CDFS gives it: 2048-byte sectors, one to a
 * cluster, none free (Diablo's STORM.DLL checks this before it opens an
 * archive on a CD) */
static BOOL disk_space(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totc, u32 wait)
{
    DWORD b = 0, c = 0, d = 0, t = 0;
    if (!free_space(root, &b, &c, &d, &t, wait))
        return FALSE;
    if (GetDriveTypeA(root) == DRIVE_CDROM)
        d = 0;
    if (spc) *spc = b;
    if (bps) *bps = c;
    if (freec) *freec = d;
    if (totc) *totc = t;
    return TRUE;
}

/* As Windows 98 answers it: a FAT32 volume's clusters are joined until
 * their number fits 16 bits, and there are no more than 2 GB of either.
 * GetDiskFreeSpaceEx has the real numbers. */
EXPORT BOOL WINAPI GetDiskFreeSpaceA(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totc)
{
    DWORD b, c, d, t;
    if (!disk_space(root, &b, &c, &d, &t, K32_WAITS()))
        return FALSE;
    if (c == 512)
        while (t > 0xFFF6 && b < 64)
            b *= 2, t /= 2, d /= 2;
    u32 per = b * c, most = per ? 0x7FFFFFFFu / per : 0;
    if (spc) *spc = b;
    if (bps) *bps = c;
    if (freec) *freec = d > most ? most : d;
    if (totc) *totc = t > most ? most : t;
    return TRUE;
}

static void dta_to_find(const u8 *dta, LPWIN32_FIND_DATAA fd)
{
    memset(fd, 0, sizeof *fd);
    fd->dwFileAttributes = dta[21] ? dta[21] : FILE_ATTRIBUTE_NORMAL;
    fd->nFileSizeLow = *(const u32 *)(dta + 26);
    dos_to_ft(*(const u16 *)(dta + 24), *(const u16 *)(dta + 22), &fd->ftLastWriteTime);
    fd->ftCreationTime = fd->ftLastAccessTime = fd->ftLastWriteTime;
    u32 i = 0;
    for (; i < 12 && dta[30 + i]; i++)
        fd->cFileName[i] = (char)dta[30 + i];
    fd->cFileName[i] = 0;
    nls_name_from_dos(fd->cFileName);
    memcpy(fd->cAlternateFileName, fd->cFileName, i + 1);
}

/* the kernel's search gives the long name in the DOS code page: one that
 * does not fit there is read from the directory (lfn.c), which knows only
 * the first long names of a big one */
static void find_long(struct find *f, WIN32_FIND_DATAA *fd)
{
    if (!f->kio)
        lfn_find_fill(f->dir, fd);
    else if (f->k.lossy) {
        WIN32_FIND_DATAA t = *fd;
        lstrcpynA(t.cFileName, fd->cAlternateFileName, sizeof t.cAlternateFileName);
        lfn_find_fill(f->dir, &t);
        if (t.cAlternateFileName[0])
            *fd = t;
    }
    u32 i = 0;                      /* byte by byte: lstrcmpA's word sort is dear, once per file */
    while (fd->cFileName[i] && fd->cFileName[i] == fd->cAlternateFileName[i])
        i++;
    if (fd->cFileName[i] == fd->cAlternateFileName[i])
        fd->cAlternateFileName[0] = 0;  /* no alias but the name itself */
}

/* a search is its handle's code; the DTA is at xb + 400h during a call */
#define find_of(h) ((struct find *)handles[(u32)(h) / 4].code)

/* DOS finds files into its disk transfer area, which has to be ours at
 * every call (a DOS program run from here leaves its own). DOS keeps the
 * DTA's address in its swappable data area (INT 21h AX=5D06h, offset
 * 0Ch): where a look there shows what was set, the DTA is only set again
 * when it has changed, and listing a folder is one DOS call per file
 * instead of two. */
static void find_dta(void)
{
    static const u8 *sda;
    static int sda_ok;                  /* 1: the address is seen there, -1: it is not */
    u32 want = (u32)boot.rmseg << 16 | xb_off(xb + 0x400);
    if (sda_ok > 0 && *(const u32 *)(sda + 0x0C) == want)
        return;
    struct rm r = { 0 };
    r.eax = 0x1A00; r.edx = xb_off(xb + 0x400);
    dos(&r);
    if (!sda_ok) {
        memset(&r, 0, sizeof r);
        r.eax = 0x5D06;
        sda_ok = -1;
        if (!rm_int(0x21, &r) && !(r.flags & 1) && ((r.ds << 4) + (r.esi & 0xFFFF))) {
            sda = rm_ptr(r.ds, r.esi);
            if (*(const u32 *)(sda + 0x0C) == want)
                sda_ok = 1;
        }
    }
}

static void kfind_to_find(const struct kfind *k, LPWIN32_FIND_DATAA fd)
{
    memset(fd, 0, sizeof *fd);
    fd->dwFileAttributes = k->fattr ? k->fattr : FILE_ATTRIBUTE_NORMAL;
    fd->nFileSizeLow = k->size;
    dos_to_ft((u16)(k->datetime >> 16), (u16)k->datetime, &fd->ftLastWriteTime);
    dos_to_ft((u16)(k->cdatetime >> 16), (u16)k->cdatetime, &fd->ftCreationTime);
    dos_to_ft((u16)k->adate, 0, &fd->ftLastAccessTime);
    if (!fd->ftCreationTime.dwLowDateTime && !fd->ftCreationTime.dwHighDateTime)
        fd->ftCreationTime = fd->ftLastWriteTime;
    if (!fd->ftLastAccessTime.dwLowDateTime && !fd->ftLastAccessTime.dwHighDateTime)
        fd->ftLastAccessTime = fd->ftLastWriteTime;
    u32 i = 0, e = 8;
    while (e > 0 && k->name[e - 1] == ' ')
        e--;
    for (u32 j = 0; j < e; j++)
        fd->cFileName[i++] = (char)(j == 0 && k->name[0] == 0x05 ? 0xE5 : k->name[j]);
    e = 11;
    while (e > 8 && k->name[e - 1] == ' ')
        e--;
    if (e > 8)
        fd->cFileName[i++] = '.';
    for (u32 j = 8; j < e; j++)
        fd->cFileName[i++] = (char)k->name[j];
    fd->cFileName[i] = 0;
    nls_name_from_dos(fd->cFileName);
    if (k->lname[0]) {
        memcpy(fd->cAlternateFileName, fd->cFileName, i + 1);
        u32 n = strlen(k->lname);
        if (n >= sizeof fd->cFileName)
            n = sizeof fd->cFileName - 1;
        memcpy(fd->cFileName, k->lname, n);
        fd->cFileName[n] = 0;
        nls_name_from_dos(fd->cFileName);
    }
}

/* In Win32 a "*" in the last name matches across the dot: "*" and "MSI*"
 * find "INSTMSI.MSI" too. To DOS (and the kernel's 8.3 matching) "*" is
 * "*." and finds only names without an extension; a last name with a
 * star and no dot gets ".*", as Windows 98 does. */
static LPCSTR win32_star(LPCSTR pat, char *buf)
{
    if (!pat)
        return pat;
    const char *last = pat;
    for (const char *p = pat; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            last = p + 1;
    int star = 0;
    for (const char *p = last; *p; p++) {
        if (*p == '.')
            return pat;
        star |= *p == '*';
    }
    u32 n = strlen(pat);
    if (!star || n + 3 > MAX_PATH)
        return pat;
    memcpy(buf, pat, n);
    memcpy(buf + n, ".*", 3);
    return buf;
}

__attribute__((noinline)) EXPORT HANDLE WINAPI FindFirstFileA(LPCSTR pat, LPWIN32_FIND_DATAA fd)
{
    u32 wait = K32_WAITS();
    char full[KIO_PATH];
    char star[MAX_PATH];
    if (!tail_ok(pat, 0))
        return INVALID_HANDLE_VALUE;
    pat = win32_star(pat, star);
    if (pat && kio_path(pat, full)) {
        struct find *f = HeapAlloc(GetProcessHeap(), 0, sizeof *f);
        if (!f) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return INVALID_HANDLE_VALUE;
        }
        u32 c = 0x37;
        u32 e = kio_call(W98RW_FS_FIND_FIRST | wait, NULL, &c, NULL, full, &f->k);
        if (e != 0x0F) {
            if (e) {
                HeapFree(GetProcessHeap(), 0, f);
                SETERR(e == 0x12 ? ERROR_FILE_NOT_FOUND : dos_err(e));
                return INVALID_HANDLE_VALUE;
            }
            f->kio = 1;
            kfind_to_find(&f->k, fd);
            lfn_find_dir(pat, f->dir, sizeof f->dir);
            find_long(f, fd);
            HANDLE h = h_new(H_FIND, 0);
            if (h == INVALID_HANDLE_VALUE) {
                HeapFree(GetProcessHeap(), 0, f);
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return h;
            }
            handles[(u32)h / 4].code = (u32)f;
            return h;
        }
        HeapFree(GetProcessHeap(), 0, f);
    }
    if (no_floppy_b(pat)) {
        SETERR(ERROR_INVALID_DRIVE);
        return INVALID_HANDLE_VALUE;
    }
    if (!pat || !xb_put_name(pat, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    find_dta();
    struct rm r = { 0 };
    r.eax = 0x4E00; r.ecx = 0x37; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax) == ERROR_NO_MORE_FILES ? ERROR_FILE_NOT_FOUND : dos_err(r.eax));
        return INVALID_HANDLE_VALUE;
    }
    struct find *f = HeapAlloc(GetProcessHeap(), 0, sizeof *f);
    if (!f) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    f->kio = 0;
    memcpy(f->dta, xb + 0x400, 43);
    dta_to_find(f->dta, fd);
    lfn_find_dir(pat, f->dir, sizeof f->dir);
    find_long(f, fd);
    HANDLE h = h_new(H_FIND, 0);
    if (h == INVALID_HANDLE_VALUE)
        return h;
    handles[(u32)h / 4].code = (u32)f;
    return h;
}

__attribute__((noinline)) EXPORT BOOL WINAPI FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    if (!h_get(h, H_FIND))
        return FALSE;
    struct find *f = find_of(h);
    if (f->kio) {
        if (kio_call(W98RW_FS_FIND_NEXT | K32_WAITS(), NULL, NULL, NULL, NULL, &f->k)) {
            SETERR(ERROR_NO_MORE_FILES);
            return FALSE;
        }
        kfind_to_find(&f->k, fd);
        find_long(f, fd);
        return TRUE;
    }
    memcpy(xb + 0x400, f->dta, 43);
    find_dta();
    struct rm r = { 0 };
    r.eax = 0x4F00;
    if (dos(&r)) {
        SETERR(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    memcpy(f->dta, xb + 0x400, 43);
    dta_to_find(f->dta, fd);
    find_long(f, fd);
    return TRUE;
}

EXPORT BOOL WINAPI FindClose(HANDLE h)
{
    struct hobj *o = h_get(h, H_FIND);
    if (!o)
        return FALSE;
    struct find *f = find_of(h);
    if (f->kio && f->k.magic == KFIND_IFS && f->k.dir) {
        u32 b = f->k.dir;
        k32_vcall(W98RW_FS_CLOSE, &b, NULL, NULL, NULL, NULL);   /* the driver's search ends */
    }
    HeapFree(GetProcessHeap(), 0, f);
    h_free(o);
    return TRUE;
}

/* TMP, then TEMP, then the current directory; always ends with '\' */
EXPORT DWORD WINAPI GetTempPathA(DWORD n, LPSTR buf)
{
    char p[MAX_PATH];
    DWORD len = GetEnvironmentVariableA("TMP", p, sizeof p);
    if (!len || len >= sizeof p || GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
        len = GetEnvironmentVariableA("TEMP", p, sizeof p);
    if (!len || len >= sizeof p || GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
        len = GetCurrentDirectoryA(sizeof p, p);
    if (!len || len >= sizeof p - 1)
        return 0;
    char full[MAX_PATH];
    len = GetFullPathNameA(p, sizeof full, full, NULL);
    if (!len || len >= sizeof full - 1)
        return 0;
    if (full[len - 1] != '\\') {
        full[len++] = '\\';
        full[len] = 0;
    }
    if (n <= len)
        return len + 1;
    memcpy(buf, full, len + 1);
    return len;
}

static void hex4(char *d, u32 v)
{
    for (int i = 3; i >= 0; i--, v >>= 4)
        d[i] = "0123456789ABCDEF"[v & 15];
}

/* path\preXXXX.TMP; with unique 0 the first number that makes a new file */
EXPORT UINT WINAPI GetTempFileNameA(LPCSTR path, LPCSTR prefix, UINT unique, LPSTR out)
{
    char b[MAX_PATH];
    u32 n = strlen(path);
    if (n > MAX_PATH - 14) {
        SETERR(ERROR_BUFFER_OVERFLOW);
        return 0;
    }
    DWORD at = GetFileAttributesA(path);
    if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) {
        SETERR(ERROR_PATH_NOT_FOUND);   /* as Windows 98, also with a number given */
        return 0;
    }
    memcpy(b, path, n);
    if (n && b[n - 1] != '\\' && b[n - 1] != ':')
        b[n++] = '\\';
    for (int i = 0; i < 3 && prefix && prefix[i]; i++)
        b[n++] = prefix[i];
    u32 num = unique & 0xFFFF;
    u32 start = num ? num : (GetTickCount() & 0xFFFF);
    if (!start)
        start = 1;
    for (u32 k = 0; k < 0x10000; k++) {
        u32 v = num ? num : ((start + k - 1) & 0xFFFF) + 1;
        if (v > 0xFFFF)
            v = 1;
        hex4(b + n, v);
        memcpy(b + n + 4, ".TMP", 5);
        if (num) {
            strcpy_(out, b);
            return num;
        }
        HANDLE h = CreateFileA(b, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            strcpy_(out, b);
            return v;
        }
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS &&
            GetLastError() != ERROR_ACCESS_DENIED)
            return 0;
    }
    return 0;
}

/* win98rw: a device request (MSCDEX, INT 2Fh AX=1510h) to CD-ROM drive d
 * (0 = A:): the header of len bytes at req, and for the IOCTLs the control
 * block of clen bytes, whose address goes into the header. Whoever answers
 * MSCDEX's calls does it, the kernel or a file system driver such as
 * CDFS.VXD. The status word; 8000h: no answer. WINMM's cdaudio uses it. */
EXPORT DWORD WINAPI W98RW_CdRequest(DWORD d, BYTE *req, DWORD len, BYTE *ctl, DWORD clen)
{
    if (len < 13 || len > 64 || clen > 256)
        return 0x8000;
    struct rm r = { 0 };
    u8 *h = xb, *c = xb + 64;
    memcpy(h, req, len);
    h[0] = (u8)len;
    h[3] = h[4] = 0;
    if (clen) {
        memcpy(c, ctl, clen);
        *(u16 *)(h + 14) = xb_off(c);
        *(u16 *)(h + 16) = boot.rmseg;
        *(u16 *)(h + 18) = (u16)clen;
    }
    r.eax = 0x1510;
    r.ecx = d;
    r.ebx = xb_off(h);
    r.ds = r.es = boot.rmseg;
    if (rm_int(0x2F, &r) || !(*(u16 *)(h + 3) & 0x8100))
        return 0x8000;
    if (clen)
        memcpy(ctl, c, clen);
    return *(u16 *)(h + 3);
}

/* removable (A:, B: and DOS says so), CD-ROM (MSCDEX knows it), remote
 * (DOS says so), fixed; no drive: DRIVE_NO_ROOT_DIR */
EXPORT UINT WINAPI GetDriveTypeA(LPCSTR root)
{
    char here[MAX_PATH];
    if (!root || !root[0]) {
        if (!GetCurrentDirectoryA(sizeof here, here))
            return DRIVE_UNKNOWN;
        root = here;
    }
    if (root[1] != ':' || (root[2] && (root[2] != '\\' || root[3]) && root != here))
        return DRIVE_NO_ROOT_DIR;       /* a directory is no root, as Windows 98 has it */
    u32 d = (u32)((root[0] | 0x20) - 'a');
    if (d >= 26 || !(GetLogicalDrives() & (1u << d)))
        return DRIVE_NO_ROOT_DIR;
    struct rm r = { 0 };
    r.eax = 0x150B;                 /* MSCDEX (or the kernel for its own drives): a CD-ROM drive? */
    r.ecx = d;
    if (!rm_int(0x2F, &r) && (r.ebx & 0xFFFF) == 0xADAD && (r.eax & 0xFFFF))
        return DRIVE_CDROM;
    if (kio_drives(0) & (1u << d))
        return kio_removable() & (1u << d) ? DRIVE_REMOVABLE : DRIVE_FIXED;     /* a disk of the kernel's own */
    memset(&r, 0, sizeof r);
    r.eax = 0x4409;                 /* remote? (bit 12 of DX) */
    r.ebx = d + 1;
    if (!dos(&r) && (r.edx & 0x1000))
        return DRIVE_REMOTE;
    if (d < 2)
        return DRIVE_REMOVABLE;
    memset(&r, 0, sizeof r);
    r.eax = 0x4408;                 /* removable media? (AX 0) */
    r.ebx = d + 1;
    if (!dos(&r) && !(r.eax & 0xFFFF))
        return DRIVE_REMOVABLE;
    return DRIVE_FIXED;
}

EXPORT UINT WINAPI GetDriveTypeW(LPCWSTR root)
{
    char b[4] = "";
    if (root && root[0] && root[0] < 128) {
        b[0] = (char)root[0];
        b[1] = root[1] == ':' ? ':' : 0;
        b[2] = 0;
    }
    return GetDriveTypeA(root ? b : NULL);
}

/* GetShortPathName and GetLongPathName: each part of the name looked up
 * as it is (FindFirstFile has both names), what comes before the first
 * part ("C:\\", "..\\", "\\\\server\\share\\") kept as written; "/" becomes "\\" */
static DWORD path_names(LPCSTR in, LPSTR out, DWORD n, int lng)
{
    if (!in) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!in[0]) {
        SETERR(ERROR_PATH_NOT_FOUND);
        return 0;
    }
    char t[MAX_PATH * 2];
    u32 l = 0;
    const char *q = in;
    if ((q[0] == '\\' || q[0] == '/') && (q[1] == '\\' || q[1] == '/')) {
        int parts = 0;
        t[l++] = '\\'; t[l++] = '\\';
        q += 2;
        while (*q && parts < 2) {
            if (*q == '\\' || *q == '/') {
                parts++;
                t[l++] = '\\';
            } else
                t[l++] = *q;
            q++;
        }
    } else if (q[0] && q[1] == ':') {
        t[l++] = q[0];
        t[l++] = ':';
        q += 2;
    }
    while (*q) {
        if (*q == '\\' || *q == '/') {
            t[l++] = '\\';
            q++;
            continue;
        }
        const char *e = q;
        while (*e && *e != '\\' && *e != '/')
            e++;
        u32 k = (u32)(e - q);
        if (l + k + 2 >= MAX_PATH) {
            SETERR(ERROR_FILENAME_EXCED_RANGE);
            return 0;
        }
        memcpy(t + l, q, k);
        t[l + k] = 0;
        int dots = (k == 1 && q[0] == '.') || (k == 2 && q[0] == '.' && q[1] == '.');
        if (!dots) {
            for (u32 i = 0; i < k; i++)
                if (q[i] == '*' || q[i] == '?') {
                    SETERR(ERROR_INVALID_NAME);
                    return 0;
                }
            WIN32_FIND_DATAA fd;
            HANDLE h = FindFirstFileA(t, &fd);
            if (h == INVALID_HANDLE_VALUE) {
                if (no_drive(t))
                    return 0;           /* the error is FindFirstFile's */
                const char *m = e;      /* a part follows: its directory is missing */
                while (*m == '\\' || *m == '/')
                    m++;
                SETERR(*m ? ERROR_PATH_NOT_FOUND : ERROR_FILE_NOT_FOUND);
                return 0;
            }
            FindClose(h);
            const char *nm = lng || !fd.cAlternateFileName[0] ? fd.cFileName : fd.cAlternateFileName;
            k = strlen(nm);
            if (l + k + 2 >= sizeof t) {
                SETERR(ERROR_FILENAME_EXCED_RANGE);
                return 0;
            }
            memcpy(t + l, nm, k);
        }
        l += k;
        q = e;
    }
    t[l] = 0;
    /* the name must be there, even when it is only a root or "." */
    if (GetFileAttributesA(t) == INVALID_FILE_ATTRIBUTES)
        return 0;
    if (!out || n <= l)
        return l + 1;
    memcpy(out, t, l + 1);
    return l;
}

EXPORT DWORD WINAPI GetShortPathNameA(LPCSTR in, LPSTR out, DWORD n) { return path_names(in, out, n, 0); }
EXPORT DWORD WINAPI GetLongPathNameA(LPCSTR in, LPSTR out, DWORD n) { return path_names(in, out, n, 1); }

/* there are no wide-character names to find */
EXPORT BOOL WINAPI FindNextFileW(HANDLE h, LPWIN32_FIND_DATAW fd)
{
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

static int try_path(const char *dir, const char *file, const char *ext, char *out)
{
    char b[MAX_PATH];
    u32 n = dir ? strlen(dir) : 0, f = strlen(file), e = ext ? strlen(ext) : 0;
    if (n + f + e + 2 > sizeof b)
        return 0;
    memcpy(b, dir, n);
    if (n && b[n - 1] != '\\' && b[n - 1] != ':')
        b[n++] = '\\';
    memcpy(b + n, file, f + 1);
    if (e) {
        int has = 0;
        for (const char *p = file; *p; p++)
            has = *p == '.' ? 1 : (*p == '\\' ? 0 : has);
        if (!has)
            memcpy(b + n + f, ext, e + 1);
    }
    DWORD a = GetFileAttributesA(b);
    if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    return GetFullPathNameA(b, MAX_PATH, out, NULL) != 0;
}

/* the program's directory, the current one, the Windows directories, PATH */
EXPORT DWORD WINAPI SearchPathA(LPCSTR path, LPCSTR file, LPCSTR ext, DWORD n, LPSTR buf, LPSTR *part)
{
    char found[MAX_PATH], dir[MAX_PATH];
    int ok = 0;
    if (!file || !*file) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int qualified = 0;
    for (const char *p = file; *p; p++)
        if (*p == '\\' || *p == ':')
            qualified = 1;
    if (qualified)
        ok = try_path(NULL, file, ext, found);
    else if (path) {
        for (const char *p = path; *p && !ok;) {
            u32 k = 0;
            while (p[k] && p[k] != ';')
                k++;
            if (k && k < sizeof dir) {
                memcpy(dir, p, k);
                dir[k] = 0;
                ok = try_path(dir, file, ext, found);
            }
            p += k + (p[k] == ';');
        }
    } else {
        if (GetModuleFileNameA(NULL, dir, sizeof dir)) {
            char *s = dir + strlen(dir);
            while (s > dir && s[-1] != '\\')
                s--;
            *s = 0;
            ok = try_path(dir, file, ext, found);
        }
        if (!ok && GetCurrentDirectoryA(sizeof dir, dir))
            ok = try_path(dir, file, ext, found);
        if (!ok && GetSystemDirectoryA(dir, sizeof dir))
            ok = try_path(dir, file, ext, found);
        if (!ok && GetWindowsDirectoryA(dir, sizeof dir))
            ok = try_path(dir, file, ext, found);
        char env[1024];
        DWORD el = ok ? 0 : GetEnvironmentVariableA("PATH", env, sizeof env);
        if (el && el < sizeof env)
            return SearchPathA(env, file, ext, n, buf, part);
    }
    if (!ok) {
        if (!qualified || !no_drive(file))
            SETERR(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    u32 len = strlen(found);
    if (n <= len)
        return len + 1;
    memcpy(buf, found, len + 1);
    if (part) {
        char *s = buf + len;
        while (s > buf && s[-1] != '\\')
            s--;
        *part = s;
    }
    return len;
}

/* FAT on every drive: no label, a serial made from the drive letter
 * (our choice), long names kept as typed */
EXPORT BOOL WINAPI GetVolumeInformationA(LPCSTR root, LPSTR name, DWORD nname, LPDWORD serial,
                                         LPDWORD maxlen, LPDWORD flags, LPSTR fs, DWORD nfs)
{
    UINT t = GetDriveTypeA(root);
    u32 fat32 = 0;
    if (t == DRIVE_NO_ROOT_DIR || t == DRIVE_UNKNOWN) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    char here[MAX_PATH];
    if (!root || !root[0]) {
        GetCurrentDirectoryA(sizeof here, here);
        root = here;
    }
    if (name && nname)
        name[0] = 0;
    if (serial)
        *serial = 0x1998u << 16 | (u32)((root[0] | 0x20) - 'a');
    /* the label and serial number of a drive the kernel serves (games
     * find their CD by its label) */
    u32 drv = (u32)((root[0] | 0x20) - 'a');
    u32 fl = FS_CASE_IS_PRESERVED, longest = 255, e;
    if (drv < 26 && (kio_drives(0) & (1u << drv))) {
        char lab[12];
        u32 b = drv, c = 0, d = 0, si = (u32)lab;
        if ((e = k32_vcall(W98RW_FS_VOLUME, &b, &c, &d, &si, NULL)) != 0) {
            if (t == DRIVE_CDROM || t == DRIVE_REMOVABLE) { /* no disc */
                if (serial)
                    *serial = 0;
                SETERR(dos_err(e));
                return FALSE;
            }
        } else {
            fl = d >> 16;
            longest = si & 0xFFFF;
            int k = 11;
            while (k && (lab[k - 1] == ' ' || !lab[k - 1]))
                k--;
            lab[k] = 0;
            if (name && nname)
                lstrcpynA(name, lab, (int)nname);
            if (serial && c)
                *serial = c;
            fat32 = (d & 0xFFFF) == 32;
        }
    } else if (t == DRIVE_REMOVABLE && GetFileAttributesA(root) == INVALID_FILE_ATTRIBUTES) {
        if (serial)             /* a floppy drive without a disk */
            *serial = 0;
        return FALSE;
    }
    if (maxlen)
        *maxlen = longest;
    if (flags)
        *flags = fl;
    if (fs && nfs)
        lstrcpynA(fs, t == DRIVE_CDROM ? "CDFS" : fat32 ? "FAT32" : "FAT", (int)nfs);
    return TRUE;
}

/* Labels are not written: CDs are read-only and FAT labels stay as
 * formatted. Installers that call it (Diablo's) go on when it fails. */
EXPORT BOOL WINAPI SetVolumeLabelA(LPCSTR root, LPCSTR label)
{
    (void)root; (void)label;
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}

EXPORT BOOL WINAPI GetDiskFreeSpaceExA(LPCSTR root, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER freeb)
{
    DWORD spc, bps, fc, tc;
    if (!disk_space(root, &spc, &bps, &fc, &tc, K32_WAITS()))
        return FALSE;
    u64 c = (u64)spc * bps;
    if (avail) avail->QuadPart = c * fc;
    if (total) total->QuadPart = c * tc;
    if (freeb) freeb->QuadPart = c * fc;
    return TRUE;
}

/* Windows 98's attribute call with times and size: what FindFirstFile
 * says of the one name (a root or a name with wildcards is not one) */
EXPORT BOOL WINAPI GetFileAttributesExA(LPCSTR n, GET_FILEEX_INFO_LEVELS level, LPVOID out)
{
    if (level != GetFileExInfoStandard || !n || !out) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    WIN32_FILE_ATTRIBUTE_DATA *d = out;
    memset(d, 0, sizeof *d);
    DWORD a = GetFileAttributesA(n);
    if (a == INVALID_FILE_ATTRIBUTES)
        return FALSE;
    d->dwFileAttributes = a;
    for (const char *p = n; *p; p++)
        if (*p == '*' || *p == '?')
            return TRUE;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(n, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        FindClose(h);
        d->ftCreationTime = fd.ftCreationTime;
        d->ftLastAccessTime = fd.ftLastAccessTime;
        d->ftLastWriteTime = fd.ftLastWriteTime;
        d->nFileSizeHigh = fd.nFileSizeHigh;
        d->nFileSizeLow = fd.nFileSizeLow;
    }
    return TRUE;
}

/* the roots of the drives there are ("A:\", "C:\", ...), each ended by
 * a zero and the list by one more; the length it needs if n is short */
EXPORT DWORD WINAPI GetLogicalDriveStringsA(DWORD n, LPSTR buf)
{
    DWORD m = GetLogicalDrives(), need = 0;
    for (int d = 0; d < 26; d++)
        if (m >> d & 1)
            need += 4;
    if (!buf || n < need + 1)
        return need + 1;
    for (int d = 0; d < 26; d++)
        if (m >> d & 1) {
            *buf++ = (char)('A' + d);
            *buf++ = ':';
            *buf++ = '\\';
            *buf++ = 0;
        }
    *buf = 0;
    return need;
}
