/* INT 21h AX=71xxh, the long file name functions, for 16-bit Windows code
 * (dos16.c). The files are the process's Win32 ones, so names, open files
 * and the current directory are the same for its 16-bit and 32-bit parts.
 * What Win32 has no call for goes to the kernel's own 71xxh functions
 * (kernel/lfn.c) with the name in DOS memory. The errors are Windows 98
 * SE's (LFNPROBE).
 * Specification: docs/cleanroom/win16-thunks.md, "Long file names".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"
#include "dos16.h"

#define E_FUNC 1
#define E_FILE 2
#define E_PATH 3
#define E_ACCESS 5
#define E_NOHANDLE 6
#define E_MODE 12
#define E_DRIVE 15
#define E_NOMORE 18
#define E_EXISTS 80

#define A_HID_SYS_DIR (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_DIRECTORY)
#define A_SETTABLE (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE)

static int not_served(struct w16frame *f)
{
    SET(f->eax, 0x7100);
    return 1;
}

/* ------------------------------------------------------------- names */

static int is_sep(char c) { return c == '\\' || c == '/'; }

static int has_wild(const char *s)
{
    for (; *s; s++)
        if (*s == '*' || *s == '?' || *s == '<' || *s == '>' || *s == '|' || *s == '"')
            return 1;
    return 0;
}

/* a separator behind a name: "C:\DIR\", not "C:\" */
static int ends_open(const char *s)
{
    u32 n = strlen(s);
    return n > 1 && is_sep(s[n - 1]) && s[n - 2] != ':';
}

static int no_drive(const char *s)
{
    u32 d = (u32)(s[0] | 0x20) - 'a';
    return s[0] && s[1] == ':' && (d >= 26 || !(GetLogicalDrives() & 1u << d));
}

/* the last part of a path is a character device */
static int is_device(const char *s)
{
    static const char *const names[] = { "NUL", "CON", "AUX", "PRN", "CLOCK$" };
    char b[9];
    u32 n = 0;
    while (s[n] && s[n] != '.' && n < 8)
        b[n] = s[n], n++;
    b[n] = 0;
    for (u32 i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!stricmp_(b, names[i]))
            return 1;
    if (n != 4 || b[3] < '1' || b[3] > '9')
        return 0;
    b[3] = 0;
    return !stricmp_(b, "COM") || !stricmp_(b, "LPT");
}

/* The name at p for a Win32 call; 0 or the error. wild and drive: what a
 * name with wildcards and one on a missing drive give, which depends on
 * the function; 0: such a name is taken. */
static int name_in(segptr p, char *n, int wild, int drive)
{
    if (!dos16_name(p, n) || !n[0] || ends_open(n))
        return E_PATH;
    if (drive && no_drive(n))
        return drive;
    return wild && has_wild(n) ? wild : 0;
}

/* a name for the program, at p (room for n) */
static int name_out(segptr p, const char *s, u32 n)
{
    char b[MAX_PATH];
    char *o = w16_lin(p);
    if (!o)
        return 0;
    strncpy_(b, s, sizeof b);
    dos16_code(CP_OEMCP, b, b);
    strncpy_(o, b, n);
    return 1;
}

/* ------------------------------------------------- the kernel's functions */

/* a 71xxh call of the kernel with DS:DX -> text (OEM) in DOS memory, as it
 * comes back there; CF */
static int by_kernel(struct w16frame *f, char *text, u32 size)
{
    struct dos16_rm r;
    u32 cf, ax = 0x0100, bx = (size + 15) >> 4, dx;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=c"(cf), "+a"(ax), "+b"(bx), "=d"(dx) :: "memory", "cc");
    if (cf)
        return dos16_fail(f, 8);
    char *low = w16_lin(SEGPTR(dx, 0));
    memcpy(low, text, size);
    dos16_regs(&r, f);
    r.ds = (u16)ax;
    r.edx = 0;
    int bad = dos16_real(&r);
    memcpy(text, low, size);
    ax = 0x0101;
    __asm__ volatile("int $0x31" : "+a"(ax), "+d"(dx) :: "memory", "cc");
    if (bad)
        return (u16)r.eax == 0x7100 ? not_served(f) : dos16_fail(f, (u16)r.eax);
    return 0;
}

/* ------------------------------------------------------------- times */

static u64 u64_of(const FILETIME *ft) { return (u64)ft->dwHighDateTime << 32 | ft->dwLowDateTime; }

/* a file's time as DOS date and time; the 10 ms units within its two seconds */
static u32 dos_time(const FILETIME *ft, WORD *date, WORD *time)
{
    FILETIME lt;
    *date = *time = 0;
    if (!u64_of(ft) || !FileTimeToLocalFileTime(ft, &lt))
        return 0;
    /* below the two seconds nothing may round up */
    u32 rest = (u32)(u64_of(&lt) % 20000000u);
    u64 t = u64_of(&lt) - rest;
    lt.dwLowDateTime = (u32)t;
    lt.dwHighDateTime = (u32)(t >> 32);
    FileTimeToDosDateTime(&lt, date, time);
    return rest / 100000;
}

static int file_time(u16 date, u16 time, u32 ms10, FILETIME *ft)
{
    FILETIME lt;
    if (ms10 > 199 || !DosDateTimeToFileTime(date, time, &lt))
        return 0;
    u64 t = u64_of(&lt) + (u64)ms10 * 100000;
    lt.dwLowDateTime = (u32)t;
    lt.dwHighDateTime = (u32)(t >> 32);
    return LocalFileTimeToFileTime(&lt, ft);
}

/* 71A7h */
static int convert(struct w16frame *f)
{
    WORD d, t;
    if (BL(f) == 0) {
        const FILETIME *ft = w16_lin(SEGPTR(f->ds, f->esi));
        if (!ft)
            return dos16_fail(f, E_FUNC);
        u32 ms = dos_time(ft, &d, &t);
        SET(f->ecx, t);
        SET(f->edx, d);
        SET(f->ebx, ms << 8);
        return 0;
    }
    FILETIME *ft = w16_lin(SEGPTR(f->es, f->edi));
    if (BL(f) != 1 || !ft)
        return dos16_fail(f, E_FUNC);
    return file_time(DX(f), CX(f), BX(f) >> 8, ft) ? 0 : dos16_fail(f, E_ACCESS);
}

/* ---------------------------------------------------------- searches */

/* the find data record */
struct find_data {
    u32 attr;
    FILETIME made, used, written;
    u32 size_hi, size, res[2];
    char name[260], alias[14];
};

/* the searches of 714Eh; numbers no DOS file handle has */
#define FIND0 0x4C40
#define NFIND 32
static struct search {
    HANDLE h;
    u8 may, must;       /* CL, CH */
} finds[NFIND];

static struct search *find_of(u16 h)
{
    u32 i = (u32)h - FIND0;
    return i < NFIND && finds[i].h ? &finds[i] : NULL;
}

static int fits(const WIN32_FIND_DATAA *fd, u8 may, u8 must)
{
    u32 a = fd->dwFileAttributes;
    return !(a & A_HID_SYS_DIR & ~(u32)may) && !(must & 0x3F & ~a);
}

/* DOS's date and time in place of a FILETIME */
static void pack(FILETIME *ft)
{
    WORD d, t;
    dos_time(ft, &d, &t);
    ft->dwLowDateTime = (u32)d << 16 | t;
    ft->dwHighDateTime = 0;
}

/* a name in the DOS code page; 1 if characters were lost */
static int oem_name(char *out, const char *in, u32 n)
{
    char back[MAX_PATH], b[MAX_PATH];
    dos16_code(CP_OEMCP, in, b);
    dos16_code(CP_ACP, b, back);
    strncpy_(out, b, n);
    return strcmp_(back, in) != 0;
}

/* the entry fd, or the next one that fits, into ES:DI; 0, or no more */
static int give(struct w16frame *f, struct search *s, WIN32_FIND_DATAA *fd)
{
    struct find_data *o = w16_lin(SEGPTR(f->es, f->edi));
    while (!fits(fd, s->may, s->must))
        if (!FindNextFileA(s->h, fd))
            return 0;
    memset(o, 0, sizeof *o);
    o->attr = fd->dwFileAttributes & 0x3F;
    o->made = fd->ftCreationTime;
    o->used = fd->ftLastAccessTime;
    o->written = fd->ftLastWriteTime;
    if ((u16)f->esi == 1) {
        pack(&o->made);
        pack(&o->used);
        pack(&o->written);
    }
    o->size_hi = fd->nFileSizeHigh;
    o->size = fd->nFileSizeLow;
    u32 lost = (u32)oem_name(o->name, fd->cFileName, sizeof o->name);
    lost |= (u32)oem_name(o->alias, fd->cAlternateFileName, sizeof o->alias) << 1;
    SET(f->ecx, lost);
    return 1;
}

static int find_first(struct w16frame *f)
{
    char n[MAX_PATH];
    WIN32_FIND_DATAA fd;
    int e = name_in(SEGPTR(f->ds, f->edx), n, 0, E_PATH);
    if (e)
        return dos16_fail(f, e);
    if ((u16)f->esi > 1 || !w16_lin(SEGPTR(f->es, f->edi)))
        return dos16_fail(f, E_NOMORE);
    u32 i = 0;
    while (i < NFIND && finds[i].h)
        i++;
    if (i == NFIND)
        return dos16_fail(f, 4);
    struct search s = { FindFirstFileA(n, &fd), (u8)f->ecx, CX(f) >> 8 };
    if (s.h == INVALID_HANDLE_VALUE)
        return dos16_fail(f, 0);
    if (!give(f, &s, &fd)) {
        FindClose(s.h);
        return dos16_fail(f, E_FILE);
    }
    finds[i] = s;
    SET(f->eax, FIND0 + i);
    return 0;
}

static int find_next(struct w16frame *f)
{
    WIN32_FIND_DATAA fd;
    struct search *s = find_of(BX(f));
    if (!s || (u16)f->esi > 1 || !w16_lin(SEGPTR(f->es, f->edi)) || !FindNextFileA(s->h, &fd) || !give(f, s, &fd))
        return dos16_fail(f, E_NOMORE);
    return 0;
}

static int find_close(struct w16frame *f)
{
    struct search *s = find_of(BX(f));
    if (!s)
        return dos16_fail(f, E_NOHANDLE);
    FindClose(s->h);
    s->h = 0;
    return 0;
}

/* one entry of a name without wildcards: a directory's times too */
static int look(const char *n, WIN32_FIND_DATAA *fd)
{
    HANDLE h = FindFirstFileA(n, fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    FindClose(h);
    return 1;
}

/* ------------------------------------------------------------- files */

/* 7141h, SI = 1: every file the pattern and the attributes fit */
static int delete_all(struct w16frame *f, const char *pat)
{
    char n[MAX_PATH];
    WIN32_FIND_DATAA fd;
    u32 dir = (u32)(path_base(pat) - pat), done = 0;
    int e = E_FILE;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return dos16_fail(f, 0);
    memcpy(n, pat, dir);
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !fits(&fd, (u8)f->ecx, CX(f) >> 8) ||
            dir + strlen(fd.cFileName) >= sizeof n)
            continue;
        strncpy_(n + dir, fd.cFileName, sizeof n - dir);
        if (DeleteFileA(n))
            done++;
        else
            e = E_ACCESS;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return done ? 0 : dos16_fail(f, e);
}

/* 7143h */
static int attributes(struct w16frame *f, char *n)
{
    WIN32_FIND_DATAA fd;
    FILETIME ft;
    WORD d, t;
    char full[MAX_PATH];
    u32 fn = BL(f), a = GetFileAttributesA(n);
    if (fn > 8)
        return dos16_fail(f, E_FUNC);
    if (a == INVALID_FILE_ATTRIBUTES)
        return dos16_fail(f, 0);
    u32 l = GetFullPathNameA(n, sizeof full, full, NULL);
    if (!l || l >= sizeof full)
        return dos16_fail(f, E_PATH);
    int root = !full[3];
    switch (fn) {
    case 0:
        SET(f->ecx, a & 0x3F);
        return 0;
    case 1:
        if (root || (CX(f) & ~A_SETTABLE))
            return dos16_fail(f, E_ACCESS);
        return SetFileAttributesA(n, CX(f) ? CX(f) : FILE_ATTRIBUTE_NORMAL) ? 0 : dos16_fail(f, 0);
    case 2: {                       /* what it takes on the disk: whole clusters */
        DWORD spc, bps, fr, tot, size = 0;
        char dr[4] = { full[0], ':', '\\', 0 };
        if (!root) {
            if (!look(full, &fd) || !GetDiskFreeSpaceA(dr, &spc, &bps, &fr, &tot))
                return dos16_fail(f, 0);
            u32 cl = spc * bps;
            size = a & FILE_ATTRIBUTE_DIRECTORY ? cl : (fd.nFileSizeLow + cl - 1) / cl * cl;
        }
        SET(f->eax, size);
        SET(f->edx, size >> 16);
        return 0;
    }
    case 3: case 5: case 7: {
        u16 time = fn == 5 ? 0 : CX(f);
        if (root || !file_time((u16)f->edi, time, fn == 7 ? (u16)f->esi : 0, &ft))
            return dos16_fail(f, E_ACCESS);
        /* the kernel sets them on read-only files and directories too */
        char low[MAX_PATH + 4];
        struct w16frame k = *f;
        dos16_code(CP_OEMCP, full, low);
        if (!by_kernel(&k, low, sizeof low))
            return 0;
        /* a drive that is not the kernel's: as Win32 can */
        HANDLE h = CreateFileA(n, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return dos16_fail(f, E_ACCESS);
        int ok = SetFileTime(h, fn == 7 ? &ft : NULL, fn == 5 ? &ft : NULL, fn == 3 ? &ft : NULL);
        CloseHandle(h);
        return ok ? 0 : dos16_fail(f, E_ACCESS);
    }
    }
    if (root || !look(full, &fd))
        return dos16_fail(f, E_ACCESS);
    if (fn == 4) {
        dos_time(&fd.ftLastWriteTime, &d, &t);
        SET(f->ecx, t);
    } else if (fn == 6)
        dos_time(&fd.ftLastAccessTime, &d, &t);
    else {
        SET(f->esi, dos_time(&fd.ftCreationTime, &d, &t));
        SET(f->ecx, t);
    }
    SET(f->edi, d);
    return 0;
}

/* 716Ch: BX mode, CX attributes, DX action, DS:SI name */
static int open_create(struct w16frame *f)
{
    char n[MAX_PATH];
    u32 act = f->edx & 0xF, make = f->edx >> 4 & 0xF, how, did, attr = CX(f);
    if (act > 2 || make > 1 || !(act | make))
        return dos16_fail(f, E_FUNC);
    if (dos16_name(SEGPTR(f->ds, f->esi), n) && !n[0])
        return dos16_fail(f, E_FILE);
    int e = name_in(SEGPTR(f->ds, f->esi), n, E_FILE, E_FILE);
    if (e)
        return dos16_fail(f, e);
    DWORD a = GetFileAttributesA(n);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (a & FILE_ATTRIBUTE_DIRECTORY)
            return dos16_fail(f, E_ACCESS);
        if (!act)
            return dos16_fail(f, E_EXISTS);
        how = act == 2 ? TRUNCATE_EXISTING : OPEN_EXISTING;
        did = act == 2 ? 3 : 1;
    } else {
        if (!make)                  /* a device has no attributes, but opens */
            how = OPEN_EXISTING, did = 1;
        else {
            if (attr & ~A_SETTABLE)
                return dos16_fail(f, attr & 8 ? E_PATH : E_ACCESS);
            how = CREATE_NEW, did = 2;
        }
    }
    e = dos16_open(f, n, BX(f), how, attr & A_SETTABLE);
    if (e)
        return dos16_fail(f, e == ERROR_SHARING_VIOLATION ? E_ACCESS : e);
    SET(f->ecx, did);
    return 0;
}

/* 71A6h: the record is Win32's */
static int by_handle(struct w16frame *f)
{
    BY_HANDLE_FILE_INFORMATION *o = w16_lin(SEGPTR(f->ds, f->edx));
    HANDLE h = w16_file(BX(f));
    if (h == INVALID_HANDLE_VALUE || !o)
        return not_served(f);
    return GetFileInformationByHandle(h, o) ? 0 : dos16_fail(f, 0);
}

/* --------------------------------------------- directories and drives */

/* 7147h */
static int current(struct w16frame *f)
{
    char p[MAX_PATH], l[MAX_PATH];
    if (!dos16_curdir((u8)f->edx, p))
        return dos16_fail(f, E_DRIVE);
    DWORD n = GetLongPathNameA(p, l, sizeof l);
    return name_out(SEGPTR(f->ds, f->esi), (n && n < sizeof l ? l : p) + 3, MAX_PATH) ? 0 : dos16_fail(f, E_PATH);
}

/* the directory a SUBST drive (its letter first in p) stands for; 0: it is a drive */
static int subst_to(const char *p, char *to)
{
    char dr[3] = { p[0], ':', 0 };
    return QueryDosDeviceA(dr, to, MAX_PATH) && to[0] && to[1] == ':' && to[2];
}

/* 7160h: CL 0 the full path, 1 in 8.3 names, 2 in long ones; CH = 80h: a
 * SUBST drive stays one */
static int full_path(struct w16frame *f)
{
    char n[MAX_PATH], full[MAX_PATH * 2], out[MAX_PATH];
    u32 how = (u8)f->ecx;
    if (!dos16_name(SEGPTR(f->ds, f->esi), n) || !n[0])
        return dos16_fail(f, E_PATH);
    if (how > 2)
        return dos16_fail(f, E_FUNC);
    if (no_drive(n) || (how && has_wild(n)))
        return dos16_fail(f, E_FILE);
    u32 l = GetFullPathNameA(n, MAX_PATH, full, NULL);
    if (!l || l >= MAX_PATH)
        return dos16_fail(f, E_PATH);
    if (is_device(path_base(full))) {   /* DOS's name for it */
        snprintf_(out, sizeof out, "%c:/%s", full[0], path_base(full));
        dos16_upper(out, strlen(out));
        return name_out(SEGPTR(f->es, f->edi), out, MAX_PATH) ? 0 : dos16_fail(f, E_PATH);
    }
    dos16_upper(full, 1);
    if (!(CX(f) & 0x8000)) {
        char to[MAX_PATH];
        if (subst_to(full, to)) {
            u32 k = strlen(to);
            if (k + l - 2 >= MAX_PATH)
                return dos16_fail(f, E_PATH);
            memmove(full + k, full + 2, l - 1);
            memcpy(full, to, k);
            if (l == 3)
                full[k] = 0;        /* its root is the directory */
        }
    }
    if (how) {
        DWORD k = how == 1 ? GetShortPathNameA(full, out, sizeof out) : GetLongPathNameA(full, out, sizeof out);
        if (!k || k >= sizeof out)
            return dos16_fail(f, E_PATH);
    } else {
        /* the directories in capitals, the last name as it was given */
        strncpy_(out, full, sizeof out);
        dos16_upper(out, (u32)(path_base(out) - out));
    }
    return name_out(SEGPTR(f->es, f->edi), out, MAX_PATH) ? 0 : dos16_fail(f, E_PATH);
}

/* 71A0h: DS:DX a drive's root, ES:DI and CX the buffer for the name of its
 * file system */
static int volume(struct w16frame *f)
{
    char n[MAX_PATH], full[MAX_PATH], fs[32];
    DWORD len, flags;
    int e = name_in(SEGPTR(f->ds, f->edx), n, E_PATH, E_DRIVE);
    if (e)
        return dos16_fail(f, e);
    if (!GetFullPathNameA(n, sizeof full, full, NULL) || full[1] != ':')
        return dos16_fail(f, E_PATH);
    if (subst_to(full, n))
        full[0] = n[0];
    full[2] = '\\';
    full[3] = 0;
    if (!GetVolumeInformationA(full, NULL, 0, NULL, &len, &flags, fs, sizeof fs))
        return dos16_fail(f, 0);
    char *o = w16_lin(SEGPTR(f->es, f->edi));
    if (o && CX(f)) {
        o[0] = 0;
        if (strlen(fs) < CX(f))
            strncpy_(o, fs, CX(f));
    }
    SET(f->ebx, 0x4000 | (flags & 0xFF));
    SET(f->ecx, len);
    SET(f->edx, MAX_PATH);
    return 0;
}

/* 71A8h: the 8.3 name of a long one, without a number. DL: its low digit
 * the code page of the name, the high one of the result (0 ANSI, 1 DOS).
 * DH: 0 the 11 bytes of a directory entry, 1 "NAME.EXT" */
static int alias(struct w16frame *f)
{
    const char *in = w16_lin(SEGPTR(f->ds, f->esi));
    char *o = w16_lin(SEGPTR(f->es, f->edi));
    char s[MAX_PATH], b[12], t[14];
    if (!in || !o || (f->edx & 0xF) > 1 || (f->edx >> 4 & 0xF) > 1)
        return dos16_fail(f, E_FUNC);
    strncpy_(s, in, sizeof s);
    if (f->edx & 0xF)
        dos16_code(CP_ACP, s, s);
    dos16_upper(s, strlen(s));
    u32 n = strlen(s), at = 0, dot, k = 0;
    while (n && (s[n - 1] == ' ' || s[n - 1] == '.'))
        n--;
    while (at < n && (s[at] == ' ' || s[at] == '.'))
        at++;                       /* ".name" is a name, not an extension */
    dot = n;
    for (u32 i = at; i < n; i++)
        if (s[i] == '.')
            dot = i;
    memset(b, ' ', 11);
    b[11] = 0;
    for (u32 i = at; i < n; i++) {
        char c = s[i];
        if (i == dot)
            k = 8;
        if (c == ' ' || c == '.' || k == (i < dot ? 8 : 11))
            continue;
        for (const char *p = "+,;=[]"; *p; p++)
            if (c == *p)
                c = '_';
        b[k++] = c;
    }
    if (f->edx >> 4 & 0xF)
        dos16_code(CP_OEMCP, b, b);
    if (!(f->edx >> 8 & 0xFF)) {
        memcpy(o, b, 12);
        return 0;
    }
    k = 0;
    for (u32 i = 0; i < 11; i++) {
        if (i == 8 && b[8] != ' ')
            t[k++] = '.';
        if (b[i] != ' ')
            t[k++] = b[i];
    }
    t[k] = 0;
    memcpy(o, t, k + 1);
    return 0;
}

/* 71AAh: SUBST drives; BH 2 gives the directory at DS:DX back */
static int subst(struct w16frame *f)
{
    char b[MAX_PATH + 4] = "";
    char *p = w16_lin(SEGPTR(f->ds, f->edx));
    u32 fn = BX(f) >> 8;
    if (fn > 2 || (!p && fn != 1))
        return dos16_fail(f, E_FUNC);
    if (fn == 0)
        strncpy_(b, p, MAX_PATH);
    if (!BL(f))                     /* the current drive: this process's */
        SET(f->ebx, fn << 8 | (dos16_drive() + 1u));
    if (by_kernel(f, b, sizeof b))
        return 1;
    if (fn == 2)
        strncpy_(p, b, MAX_PATH);
    return 0;
}

/* AH = 71h, the caller's registers in f; CF out */
int w16_lfn21(struct w16frame *f)
{
    char a[MAX_PATH], b[MAX_PATH];
    u8 fn = (u8)f->eax;
    int e;
    switch (fn) {
    case 0x0D: {                    /* write a drive's files out */
        struct dos16_rm r;
        dos16_regs(&r, f);
        dos16_real(&r);
        return 0;
    }
    case 0x39: case 0x3A:
        e = name_in(SEGPTR(f->ds, f->edx), a, E_PATH, E_PATH);
        if (e)
            return dos16_fail(f, e);
        if (fn == 0x39 ? CreateDirectoryA(a, NULL) : RemoveDirectoryA(a))
            return 0;
        e = (int)GetLastError();
        /* a file is no directory to remove, a missing one no path */
        if (fn == 0x3A && w16_exists(a))
            e = E_ACCESS;
        return dos16_fail(f, e == E_FILE ? E_PATH : e);
    case 0x3B:
        return dos16_chdir(SEGPTR(f->ds, f->edx)) ? 0 : dos16_fail(f, E_PATH);
    case 0x41:
        e = name_in(SEGPTR(f->ds, f->edx), a, (u16)f->esi ? 0 : E_FILE, E_PATH);
        if (e)
            return dos16_fail(f, e);
        if ((u16)f->esi)
            return delete_all(f, a);
        return DeleteFileA(a) ? 0 : dos16_fail(f, 0);
    case 0x43:
        e = name_in(SEGPTR(f->ds, f->edx), a, E_FILE, E_PATH);
        return e ? dos16_fail(f, e) : attributes(f, a);
    case 0x47:
        return current(f);
    case 0x4E:
        return find_first(f);
    case 0x4F:
        return find_next(f);
    case 0x56:
        e = name_in(SEGPTR(f->ds, f->edx), a, E_FILE, E_FILE);
        if (!e)
            e = name_in(SEGPTR(f->es, f->edi), b, E_FILE, E_FILE);
        if (e)
            return dos16_fail(f, e);
        return MoveFileA(a, b) ? 0 : dos16_fail(f, 0);
    case 0x60:
        return full_path(f);
    case 0x6C:
        return open_create(f);
    case 0xA0:
        return volume(f);
    case 0xA1:
        return find_close(f);
    case 0xA6:
        return by_handle(f);
    case 0xA7:
        return convert(f);
    case 0xA8:
        return alias(f);
    case 0xA9:                      /* for file servers: refused to Win16 code, as on Windows 98 */
        return dos16_fail(f, E_FUNC);
    case 0xAA:
        return subst(f);
    }
    return not_served(f);
}
