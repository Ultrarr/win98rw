/* MSVCRT.DLL for win98rw: low-level I/O (file descriptors), FILE streams
 * with the msvcrt layout of _iob, and the printf and scanf families.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

/* ------------------------------------------------------ descriptors */

#define MAX_FD 64
#define FD_TEXT 1
#define FD_APPEND 2
#define FD_DEV 4
static struct { HANDLE h; u8 used, flags; } fds[MAX_FD];

/* The descriptor table as Visual C++'s own libraries read it (MSVCIRT's
 * filebuf looks at the flags directly): __pioinfo[fd / 32][fd % 32] is
 * { OS handle, flags, pipe character, lock }, 24h bytes each. We keep
 * it as a copy of fds[]. Flags: 01h open, 40h device, 80h text, 20h
 * append. */
struct ioinfo { HANDLE h; u8 flags, pipech, pad[2]; u32 lock[7]; };
static struct ioinfo io_blocks[MAX_FD / 32][32];
EXPORT struct ioinfo *__pioinfo[64] = { io_blocks[0], io_blocks[1] };
EXPORT struct ioinfo __badioinfo = { (HANDLE)-1, 0, 10, { 0 }, { 0 } };

static void io_sync(int fd)
{
    struct ioinfo *e = &io_blocks[fd / 32][fd % 32];
    e->h = fds[fd].used ? fds[fd].h : (HANDLE)-1;
    e->pipech = 10;
    e->flags = !fds[fd].used ? 0 :
               (u8)(0x01 | (fds[fd].flags & FD_TEXT ? 0x80 : 0) | (fds[fd].flags & FD_DEV ? 0x40 : 0) |
                    (fds[fd].flags & FD_APPEND ? 0x20 : 0));
}

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_APPEND 0x8
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_EXCL 0x400
#define O_TEXT 0x4000
#define O_BINARY 0x8000

extern int _fmode;

static int fd_new(HANDLE h, int flags)
{
    for (int i = 0; i < MAX_FD; i++)
        if (!fds[i].used) {
            fds[i].used = 1;
            fds[i].h = h;
            fds[i].flags = (u8)flags;
            if (GetFileType(h) == 2)        /* FILE_TYPE_CHAR */
                fds[i].flags |= FD_DEV;
            io_sync(i);
            return i;
        }
    crt_errno = EMFILE;
    return -1;
}

static int fd_ok(int fd)
{
    if (fd < 0 || fd >= MAX_FD || !fds[fd].used) {
        crt_errno = EBADF;
        return 0;
    }
    return 1;
}

EXPORT int CDECL _open(const char *name, int of, ...)
{
    u32 access = (of & 3) == O_RDONLY ? 0x80000000u : (of & 3) == O_WRONLY ? 0x40000000u : 0xC0000000u;
    u32 disp;
    if ((of & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) disp = 1;          /* CREATE_NEW */
    else if ((of & (O_CREAT | O_TRUNC)) == (O_CREAT | O_TRUNC)) disp = 2;   /* CREATE_ALWAYS */
    else if (of & O_CREAT) disp = 4;                                        /* OPEN_ALWAYS */
    else if (of & O_TRUNC) disp = 5;                                        /* TRUNCATE_EXISTING */
    else disp = 3;                                                          /* OPEN_EXISTING */
    HANDLE h = CreateFileA(name, access, 3, NULL, disp, 0x80, NULL);
    if (h == (HANDLE)-1) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    int text = (of & O_TEXT) || (!(of & O_BINARY) && !(_fmode & O_BINARY));
    int fd = fd_new(h, (text ? FD_TEXT : 0) | ((of & O_APPEND) ? FD_APPEND : 0));
    if (fd < 0)
        CloseHandle(h);
    return fd;
}

EXPORT int CDECL _sopen(const char *name, int of, int sh, ...) { (void)sh; return _open(name, of); }
EXPORT int CDECL _creat(const char *name, int mode) { (void)mode; return _open(name, O_WRONLY | O_CREAT | O_TRUNC); }

EXPORT int CDECL _close(int fd)
{
    if (!fd_ok(fd))
        return -1;
    if (fd > 2)
        CloseHandle(fds[fd].h);
    fds[fd].used = 0;
    io_sync(fd);
    return 0;
}

static int raw_read(int fd, void *buf, u32 n)
{
    u32 got;
    if (!ReadFile(fds[fd].h, buf, n, &got, NULL)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return (int)got;
}

/* text mode: CR LF -> LF, ^Z ends the file */
EXPORT int CDECL _read(int fd, void *buf, unsigned n)
{
    if (!fd_ok(fd))
        return -1;
    int got = raw_read(fd, buf, n);
    if (got <= 0 || !(fds[fd].flags & FD_TEXT))
        return got;
    char *b = buf;
    int o = 0;
    for (int i = 0; i < got; i++) {
        if (b[i] == 0x1A && !(fds[fd].flags & FD_DEV)) {
            SetFilePointer(fds[fd].h, i - got, NULL, 1);
            break;
        }
        if (b[i] == '\r') {
            if (i + 1 < got) {
                if (b[i + 1] == '\n')
                    continue;
            } else {
                char c;
                if (raw_read(fd, &c, 1) == 1) {
                    if (c == '\n') {
                        b[o++] = '\n';
                        break;
                    }
                    SetFilePointer(fds[fd].h, -1, NULL, 1);
                }
            }
        }
        b[o++] = b[i];
    }
    return o;
}

static int raw_write(int fd, const void *buf, u32 n)
{
    u32 put;
    if (fds[fd].flags & FD_APPEND)
        SetFilePointer(fds[fd].h, 0, NULL, 2);
    if (!WriteFile(fds[fd].h, buf, n, &put, NULL)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    if (put < n) {
        crt_errno = ENOSPC;
        return -1;
    }
    return (int)put;
}

EXPORT int CDECL _write(int fd, const void *buf, unsigned n)
{
    if (!fd_ok(fd))
        return -1;
    if (!(fds[fd].flags & FD_TEXT))
        return raw_write(fd, buf, n);
    const char *b = buf;
    char tmp[512];
    u32 t = 0;
    for (u32 i = 0; i < n; i++) {
        if (b[i] == '\n')
            tmp[t++] = '\r';
        tmp[t++] = b[i];
        if (t >= sizeof tmp - 2) {
            if (raw_write(fd, tmp, t) < 0)
                return -1;
            t = 0;
        }
    }
    if (t && raw_write(fd, tmp, t) < 0)
        return -1;
    return (int)n;
}

EXPORT long CDECL _lseek(int fd, long off, int how)
{
    if (!fd_ok(fd))
        return -1;
    u32 r = SetFilePointer(fds[fd].h, off, NULL, (u32)how);
    if (r == 0xFFFFFFFFu) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return (long)r;
}

EXPORT long CDECL _tell(int fd) { return _lseek(fd, 0, 1); }
EXPORT int CDECL _isatty(int fd) { return fd_ok(fd) && (fds[fd].flags & FD_DEV) ? 1 : 0; }
EXPORT int CDECL _setmode(int fd, int mode)
{
    if (!fd_ok(fd))
        return -1;
    int old = (fds[fd].flags & FD_TEXT) ? O_TEXT : O_BINARY;
    if (mode & O_BINARY) fds[fd].flags &= ~FD_TEXT;
    else fds[fd].flags |= FD_TEXT;
    io_sync(fd);
    return old;
}
EXPORT long CDECL _filelength(int fd) { return fd_ok(fd) ? (long)GetFileSize(fds[fd].h, NULL) : -1; }
EXPORT int CDECL _eof(int fd) { long c = _tell(fd); return c >= 0 && c >= _filelength(fd); }
K32 int FlushFileBuffers(HANDLE);
K32 int DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, u32, int, u32);
K32 HANDLE GetCurrentProcess(void);
K32 int LockFile(HANDLE, u32, u32, u32, u32);
K32 int UnlockFile(HANDLE, u32, u32, u32, u32);
K32 int CreatePipe(HANDLE *, HANDLE *, void *, u32);
K32 int SetFileTime(HANDLE, const u32 *, const u32 *, const u32 *);
K32 int GetFileTime(HANDLE, u32 *, u32 *, u32 *);
K32 int SetStdHandle(u32, HANDLE);
EXPORT int CDECL _commit(int fd)
{
    if (!fd_ok(fd))
        return -1;
    if (!(fds[fd].flags & FD_DEV) && !FlushFileBuffers(fds[fd].h)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return 0;
}
/* the file pointer stays where it was */
EXPORT int CDECL _chsize(int fd, long n)
{
    long at = _tell(fd);
    if (at < 0 || _lseek(fd, n, 0) < 0)
        return -1;
    int r = SetEndOfFile(fds[fd].h) ? 0 : -1;
    if (r)
        crt_seterr_win(GetLastError());
    _lseek(fd, at, 0);
    return r;
}

/* a new handle of the same file, so closing one leaves the other open */
static HANDLE dup_handle(HANDLE h)
{
    HANDLE n = (HANDLE)-1;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &n, 0, 1, 2 /* DUPLICATE_SAME_ACCESS */)) {
        crt_seterr_win(GetLastError());
        return (HANDLE)-1;
    }
    return n;
}

EXPORT int CDECL _dup(int fd)
{
    if (!fd_ok(fd))
        return -1;
    HANDLE h = dup_handle(fds[fd].h);
    if (h == (HANDLE)-1)
        return -1;
    int n = fd_new(h, fds[fd].flags);
    if (n < 0)
        CloseHandle(h);
    return n;
}

/* _dup2(fd, to): to becomes a copy of fd (closed first if open); 0, 1
 * and 2 also become the process's standard handles */
EXPORT int CDECL _dup2(int fd, int to)
{
    if (!fd_ok(fd))
        return -1;
    if (to < 0 || to >= MAX_FD) {
        crt_errno = EBADF;
        return -1;
    }
    if (fd == to)
        return 0;
    HANDLE h = dup_handle(fds[fd].h);
    if (h == (HANDLE)-1)
        return -1;
    if (fds[to].used)
        _close(to);
    fds[to].used = 1;
    fds[to].h = h;
    fds[to].flags = fds[fd].flags;
    io_sync(to);
    if (to <= 2)
        SetStdHandle((u32)(-10 - to), h);
    return 0;
}

/* _locking(fd, mode, bytes) from the current position: 0 unlock, 1 lock
 * (retries ten times a second for 10 s), 2 lock now, 3 and 4 the same
 * for reading (Windows locks are exclusive) */
EXPORT int CDECL _locking(int fd, int mode, long n)
{
    if (!fd_ok(fd))
        return -1;
    long at = _tell(fd);
    if (at < 0 || n < 0) {
        crt_errno = EINVAL;
        return -1;
    }
    if (mode == 0) {
        if (UnlockFile(fds[fd].h, (u32)at, 0, (u32)n, 0))
            return 0;
        crt_errno = EACCES;
        return -1;
    }
    for (int tries = (mode == 1 || mode == 3) ? 10 : 1; tries > 0; tries--) {
        if (LockFile(fds[fd].h, (u32)at, 0, (u32)n, 0))
            return 0;
        if (tries > 1)
            Sleep(1000);
    }
    crt_errno = mode == 1 || mode == 3 ? 36 /* EDEADLOCK */ : EACCES;
    return -1;
}

EXPORT s64 CDECL _lseeki64(int fd, s64 off, int how)
{
    if (!fd_ok(fd))
        return -1;
    long hi = (long)(off >> 32);
    u32 lo = SetFilePointer(fds[fd].h, (long)(u32)off, &hi, (u32)how);
    if (lo == 0xFFFFFFFFu && GetLastError()) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return (s64)((u64)(u32)hi << 32 | lo);
}
EXPORT s64 CDECL _telli64(int fd) { return _lseeki64(fd, 0, 1); }
EXPORT s64 CDECL _filelengthi64(int fd)
{
    u32 hi = 0;
    if (!fd_ok(fd))
        return -1;
    u32 lo = GetFileSize(fds[fd].h, &hi);
    return (s64)((u64)hi << 32 | lo);
}

/* _pipe(fds[2], size, mode): read end, write end */
EXPORT int CDECL _pipe(int *pfd, unsigned size, int mode)
{
    HANDLE r, w;
    u32 sa[3] = { 12, 0, (mode & 0x80) ? 0 : 1 };   /* _O_NOINHERIT */
    if (!CreatePipe(&r, &w, sa, size)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    int fl = (mode & O_BINARY) ? 0 : (mode & O_TEXT) ? FD_TEXT : (_fmode & O_BINARY) ? 0 : FD_TEXT;
    pfd[0] = fd_new(r, fl);
    pfd[1] = pfd[0] < 0 ? -1 : fd_new(w, fl);
    if (pfd[1] < 0) {
        if (pfd[0] >= 0)
            _close(pfd[0]);
        CloseHandle(r);
        CloseHandle(w);
        return -1;
    }
    return 0;
}

/* FILETIME (100 ns since 1601) and seconds since 1970 (local time, as
 * the system clock keeps it) */
static void time_ft(long t, u32 *ft)
{
    u64 v = ((u64)(u32)t + 11644473600ull) * 10000000u;
    ft[0] = (u32)v;
    ft[1] = (u32)(v >> 32);
}
static long ft_secs(const u32 *ft)
{
    u64 v = ((u64)ft[1] << 32) | ft[0];
    return v ? (long)(v / 10000000u - 11644473600ull) : 0;
}

struct utimbuf_ { long actime, modtime; };
long CDECL time(long *);
EXPORT int CDECL _futime(int fd, struct utimbuf_ *t)
{
    u32 a[2], m[2];
    if (!fd_ok(fd))
        return -1;
    long now = time(NULL);
    time_ft(t ? t->actime : now, a);
    time_ft(t ? t->modtime : now, m);
    if (!SetFileTime(fds[fd].h, NULL, a, m)) {
        crt_seterr_win(GetLastError());
        return -1;
    }
    return 0;
}

struct stat_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev;
    long size;
    long atime, mtime, ctime;
};
struct stati64_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev, pad2;
    s64 size;
    long atime, mtime, ctime, pad3;
};

static int fstat_common(int fd, struct stati64_ *st)
{
    if (!fd_ok(fd))
        return -1;
    memset(st, 0, sizeof *st);
    st->nlink = 1;
    u32 type = GetFileType(fds[fd].h);
    if (type == 2) {                            /* a device */
        st->mode = 0020000 | 0666;
        st->dev = st->rdev = (u32)fd;
        return 0;
    }
    if (type == 3) {                            /* a pipe */
        st->mode = 0010000 | 0666;
        st->dev = st->rdev = (u32)fd;
        return 0;
    }
    u32 c[2], a[2], m[2], hi = 0;
    st->mode = 0100000 | 0666;
    u32 lo = GetFileSize(fds[fd].h, &hi);
    st->size = (s64)((u64)hi << 32 | lo);
    if (GetFileTime(fds[fd].h, c, a, m)) {
        st->mtime = ft_secs(m);
        st->atime = a[0] | a[1] ? ft_secs(a) : st->mtime;
        st->ctime = c[0] | c[1] ? ft_secs(c) : st->mtime;
    }
    return 0;
}

EXPORT int CDECL _fstati64(int fd, struct stati64_ *st) { return fstat_common(fd, st); }
EXPORT int CDECL _fstat(int fd, struct stat_ *st)
{
    struct stati64_ t;
    if (fstat_common(fd, &t))
        return -1;
    memset(st, 0, sizeof *st);
    st->dev = t.dev; st->rdev = t.rdev; st->mode = t.mode; st->nlink = t.nlink;
    st->size = (long)t.size;
    st->atime = t.atime; st->mtime = t.mtime; st->ctime = t.ctime;
    return 0;
}
EXPORT HANDLE CDECL _get_osfhandle(int fd) { return fd_ok(fd) ? fds[fd].h : (HANDLE)-1; }
EXPORT int CDECL _open_osfhandle(HANDLE h, int fl) { return fd_new(h, (fl & O_TEXT) ? FD_TEXT : 0); }

static int win_ok(int ok) { if (!ok) { crt_seterr_win(GetLastError()); return -1; } return 0; }
EXPORT int CDECL _unlink(const char *n) { return win_ok(DeleteFileA(n)); }
EXPORT int CDECL remove(const char *n) { return win_ok(DeleteFileA(n)); }
EXPORT int CDECL rename(const char *a, const char *b) { return win_ok(MoveFileA(a, b)); }
EXPORT int CDECL _mkdir(const char *n) { return win_ok(CreateDirectoryA(n, NULL)); }
EXPORT int CDECL _rmdir(const char *n) { return win_ok(RemoveDirectoryA(n)); }
EXPORT int CDECL _chdir(const char *n) { return win_ok(SetCurrentDirectoryA(n)); }
EXPORT char *CDECL _getcwd(char *b, int n)
{
    if (!b) { n = 260; b = malloc(260); }
    return GetCurrentDirectoryA((u32)n, b) ? b : NULL;
}
EXPORT int CDECL _access(const char *n, int mode)
{
    u32 a = GetFileAttributesA(n);
    if (a == 0xFFFFFFFFu) { crt_errno = ENOENT; return -1; }
    if ((mode & 2) && (a & 1)) { crt_errno = EACCES; return -1; }
    return 0;
}
EXPORT char *CDECL _fullpath(char *b, const char *n, size_t l)
{
    if (!b) { l = 260; b = malloc(260); }
    return GetFullPathNameA(n, l, b, NULL) ? b : NULL;
}

/* ------------------------------------------------------------ FILE */

typedef struct {
    char *ptr;
    int cnt;
    char *base;
    int flag;
    int file;
    int charbuf;
    int bufsiz;
    char *tmpfname;
} FILE;

#define F_READ 0x1
#define F_WRITE 0x2
#define F_NBF 0x4
#define F_MYBUF 0x8
#define F_EOF 0x10
#define F_ERR 0x20
#define F_STRG 0x40
#define F_RW 0x80
#define F_LBF 0x100     /* ours: line buffered (a console) */
#define F_WRITING 0x200 /* ours: buffer holds output */
#define BUFSZ 4096
#define NSTREAMS 40

EXPORT FILE _iob[NSTREAMS];
EXPORT FILE *CDECL __iob_func(void) { return _iob; }
EXPORT FILE *CDECL __p__iob(void) { return _iob; }

void crt_stdio_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    for (int i = 0; i < 3; i++) {
        HANDLE h = GetStdHandle((u32)(-10 - i));
        fds[i].used = 1;
        fds[i].h = h;
        fds[i].flags = FD_TEXT | (GetFileType(h) == 2 ? FD_DEV : 0);
        io_sync(i);
        _iob[i].file = i;
        _iob[i].flag = i ? F_WRITE : F_READ;
        if (fds[i].flags & FD_DEV)
            _iob[i].flag |= i == 2 ? F_NBF : F_LBF;
    }
}

static int flushbuf(FILE *f)
{
    if ((f->flag & F_WRITING) && f->base) {
        int n = (int)(f->ptr - f->base);
        f->ptr = f->base;
        f->cnt = 0;
        f->flag &= ~F_WRITING;
        if (n > 0 && _write(f->file, f->base, (unsigned)n) != n) {
            f->flag |= F_ERR;
            return -1;
        }
    } else if ((f->flag & F_READ) && f->base && f->cnt > 0) {
        _lseek(f->file, -f->cnt, 1);    /* give back what was read ahead */
        f->cnt = 0;
        f->ptr = f->base;
    }
    return 0;
}

EXPORT int CDECL fflush(FILE *f)
{
    if (!f) {
        crt_flush_all();
        return 0;
    }
    return flushbuf(f);
}

void crt_flush_all(void)
{
    for (int i = 0; i < NSTREAMS; i++)
        if (_iob[i].flag & (F_READ | F_WRITE | F_RW))
            flushbuf(&_iob[i]);
}

static int getbuf(FILE *f)
{
    if (f->base || (f->flag & F_NBF))
        return 0;
    f->base = malloc(BUFSZ);
    if (!f->base) {
        f->flag |= F_NBF;
        return 0;
    }
    f->flag |= F_MYBUF;
    f->bufsiz = BUFSZ;
    f->ptr = f->base;
    f->cnt = 0;
    return 0;
}

EXPORT FILE *CDECL _fdopen(int fd, const char *mode);

static int parse_mode(const char *m, int *of)
{
    int fl;
    switch (*m) {
    case 'r': fl = F_READ; *of = O_RDONLY; break;
    case 'w': fl = F_WRITE; *of = O_WRONLY | O_CREAT | O_TRUNC; break;
    case 'a': fl = F_WRITE; *of = O_WRONLY | O_CREAT | O_APPEND; break;
    default: crt_errno = EINVAL; return -1;
    }
    for (m++; *m; m++) {
        if (*m == '+') { fl = F_RW; *of = (*of & ~3) | O_RDWR; }
        else if (*m == 'b') *of |= O_BINARY;
        else if (*m == 't') *of |= O_TEXT;
    }
    return fl;
}

static FILE *stream_new(void)
{
    for (int i = 3; i < NSTREAMS; i++)
        if (!(_iob[i].flag & (F_READ | F_WRITE | F_RW))) {
            memset(&_iob[i], 0, sizeof _iob[i]);
            return &_iob[i];
        }
    crt_errno = EMFILE;
    return NULL;
}

EXPORT FILE *CDECL fopen(const char *name, const char *mode)
{
    int of;
    int fl = parse_mode(mode, &of);
    if (fl < 0)
        return NULL;
    FILE *f = stream_new();
    if (!f)
        return NULL;
    int fd = _open(name, of);
    if (fd < 0)
        return NULL;
    f->file = fd;
    f->flag = fl;
    return f;
}

EXPORT FILE *CDECL _fsopen(const char *name, const char *mode, int sh) { (void)sh; return fopen(name, mode); }

EXPORT FILE *CDECL _fdopen(int fd, const char *mode)
{
    int of;
    int fl = parse_mode(mode, &of);
    if (fl < 0 || !fd_ok(fd))
        return NULL;
    FILE *f = stream_new();
    if (!f)
        return NULL;
    f->file = fd;
    f->flag = fl;
    return f;
}

EXPORT int CDECL fclose(FILE *f)
{
    int r = flushbuf(f);
    if (_close(f->file) < 0)
        r = -1;
    if (f->flag & F_MYBUF)
        free(f->base);
    char *tmp = f->tmpfname;                    /* tmpfile's: deleted when closed */
    memset(f, 0, sizeof *f);
    if (tmp) {
        DeleteFileA(tmp);
        free(tmp);
    }
    return r;
}

EXPORT FILE *CDECL freopen(const char *name, const char *mode, FILE *f)
{
    flushbuf(f);
    _close(f->file);
    if (f->flag & F_MYBUF)
        free(f->base);
    int of;
    int fl = parse_mode(mode, &of);
    memset(f, 0, sizeof *f);
    if (fl < 0)
        return NULL;
    int fd = _open(name, of);
    if (fd < 0)
        return NULL;
    if (f >= _iob && f < _iob + 3 && fd != f - _iob) {     /* keep the std descriptor */
        fds[f - _iob] = fds[fd];
        fds[fd].used = 0;
        fd = (int)(f - _iob);
    }
    f->file = fd;
    f->flag = fl;
    return f;
}

EXPORT int CDECL _fileno(FILE *f) { return f->file; }
EXPORT int CDECL feof(FILE *f) { return f->flag & F_EOF; }
EXPORT int CDECL ferror(FILE *f) { return f->flag & F_ERR; }
EXPORT void CDECL clearerr(FILE *f) { f->flag &= ~(F_EOF | F_ERR); }

EXPORT int CDECL setvbuf(FILE *f, char *buf, int mode, size_t size)
{
    flushbuf(f);
    if (f->flag & F_MYBUF)
        free(f->base);
    f->flag &= ~(F_MYBUF | F_NBF | F_LBF);
    f->base = NULL;
    if (mode == 4) {                    /* _IONBF */
        f->flag |= F_NBF;
        return 0;
    }
    if (mode == 0x40)                   /* _IOLBF */
        f->flag |= F_LBF;
    if (buf && size) {
        f->base = buf;
        f->bufsiz = (int)size;
    } else {
        f->base = malloc(size ? size : BUFSZ);
        f->bufsiz = size ? (int)size : BUFSZ;
        f->flag |= F_MYBUF;
    }
    f->ptr = f->base;
    f->cnt = 0;
    return 0;
}

EXPORT void CDECL setbuf(FILE *f, char *buf) { setvbuf(f, buf, buf ? 0 : 4, 512); }

EXPORT int CDECL _flsbuf(int c, FILE *f);
EXPORT int CDECL _filbuf(FILE *f);

EXPORT int CDECL fputc(int c, FILE *f)
{
    if (f->flag & F_STRG) {             /* sprintf into a string stream */
        if (f->cnt-- > 0)
            *f->ptr++ = (char)c;
        return (u8)c;
    }
    if (!(f->flag & (F_WRITE | F_RW))) {
        f->flag |= F_ERR;
        return -1;
    }
    if ((f->flag & F_READ) || (!(f->flag & F_WRITING) && f->cnt))
        flushbuf(f);
    getbuf(f);
    if (f->flag & F_NBF) {
        char ch = (char)c;
        if (_write(f->file, &ch, 1) != 1) {
            f->flag |= F_ERR;
            return -1;
        }
        return (u8)c;
    }
    f->flag |= F_WRITING;
    *f->ptr++ = (char)c;
    if (f->ptr - f->base >= f->bufsiz || ((f->flag & F_LBF) && c == '\n'))
        if (flushbuf(f))
            return -1;
    return (u8)c;
}

EXPORT int CDECL _flsbuf(int c, FILE *f) { return fputc(c, f); }
EXPORT int CDECL putc(int c, FILE *f) { return fputc(c, f); }
EXPORT int CDECL putchar(int c) { return fputc(c, &_iob[1]); }
EXPORT int CDECL _fputchar(int c) { return putchar(c); }

EXPORT int CDECL fgetc(FILE *f)
{
    if (f->flag & F_STRG) {
        if (f->cnt-- > 0)
            return (u8)*f->ptr++;
        f->flag |= F_EOF;
        return -1;
    }
    if (!(f->flag & (F_READ | F_RW))) {
        f->flag |= F_ERR;
        return -1;
    }
    if (f->flag & F_WRITING)
        flushbuf(f);
    if (f == &_iob[0])
        fflush(&_iob[1]);               /* show the prompt before reading */
    getbuf(f);
    if (f->cnt <= 0) {
        int n;
        if (f->flag & F_NBF) {
            char ch;
            n = _read(f->file, &ch, 1);
            if (n == 1)
                return (u8)ch;
        } else {
            n = _read(f->file, f->base, (unsigned)f->bufsiz);
            f->ptr = f->base;
            f->cnt = n > 0 ? n : 0;
        }
        if (n <= 0) {
            f->flag |= n < 0 ? F_ERR : F_EOF;
            return -1;
        }
    }
    f->cnt--;
    return (u8)*f->ptr++;
}

EXPORT int CDECL _filbuf(FILE *f) { return fgetc(f); }
EXPORT int CDECL getc(FILE *f) { return fgetc(f); }
EXPORT int CDECL getchar(void) { return fgetc(&_iob[0]); }
EXPORT int CDECL _fgetchar(void) { return getchar(); }

EXPORT int CDECL ungetc(int c, FILE *f)
{
    if (c == -1)
        return -1;
    if ((f->flag & F_STRG) || (f->base && f->ptr > f->base)) {
        f->ptr--;
        *f->ptr = (char)c;
        f->cnt++;
    } else {
        getbuf(f);
        if (!f->base)
            return -1;
        f->ptr = f->base + 1;
        *f->ptr = (char)c;
        f->cnt = 1;
    }
    f->flag &= ~F_EOF;
    return (u8)c;
}

K32 int MultiByteToWideChar(u32, u32, const char *, int, u16 *, int);
K32 int WideCharToMultiByte(u32, u32, const u16 *, int, char *, int, const char *, int *);

/* Wide characters on a byte stream: one byte of the ANSI code page each
 * (single-byte code pages only, as in _ismbblead). */
EXPORT u16 CDECL fgetwc(FILE *f)
{
    int c = fgetc(f);
    if (c == -1)
        return 0xFFFF;
    char b = (char)c;
    u16 w = (u16)c;
    MultiByteToWideChar(0 /* CP_ACP */, 0, &b, 1, &w, 1);
    return w;
}
EXPORT u16 CDECL getwc(FILE *f) { return fgetwc(f); }

EXPORT u16 CDECL ungetwc(u16 w, FILE *f)
{
    char b;
    if (w == 0xFFFF || WideCharToMultiByte(0, 0, &w, 1, &b, 1, NULL, NULL) != 1)
        return 0xFFFF;
    return ungetc((u8)b, f) == -1 ? 0xFFFF : w;
}

/* An unbuffered stream that can be written to as it stands: fwrite, fputs
 * and the printf functions then give _write all they have at once. A call
 * for each character costs a whole WriteFile. */
static int unbuffered(const FILE *f)
{
    return (f->flag & (F_NBF | F_STRG | F_READ)) == F_NBF && (f->flag & (F_WRITE | F_RW));
}

static int write_out(FILE *f, const char *b, size_t n)
{
    if (n && _write(f->file, b, (unsigned)n) != (int)n) {
        f->flag |= F_ERR;
        return -1;
    }
    return 0;
}

EXPORT size_t CDECL fwrite(const void *p, size_t sz, size_t n, FILE *f)
{
    const char *b = p;
    size_t total = sz * n;
    if (unbuffered(f))
        return write_out(f, b, total) ? 0 : n;
    for (size_t i = 0; i < total; i++)
        if (fputc((u8)b[i], f) == -1)
            return sz ? i / sz : 0;
    return n;
}

EXPORT size_t CDECL fread(void *p, size_t sz, size_t n, FILE *f)
{
    char *b = p;
    size_t total = sz * n, i = 0;
    for (; i < total; i++) {
        int c = fgetc(f);
        if (c == -1)
            break;
        b[i] = (char)c;
    }
    return sz ? i / sz : 0;
}

EXPORT int CDECL fputs(const char *s, FILE *f)
{
    if (unbuffered(f))
        return write_out(f, s, strlen(s));
    for (; *s; s++)
        if (fputc((u8)*s, f) == -1)
            return -1;
    return 0;
}

EXPORT int CDECL puts(const char *s)
{
    if (fputs(s, &_iob[1]) || fputc('\n', &_iob[1]) == -1)
        return -1;
    return 0;
}

EXPORT char *CDECL fgets(char *s, int n, FILE *f)
{
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c == -1) {
            if (!i)
                return NULL;
            break;
        }
        s[i++] = (char)c;
        if (c == '\n')
            break;
    }
    if (n > 0)
        s[i] = 0;
    return s;
}

EXPORT char *CDECL gets(char *s)
{
    int i = 0, c;
    while ((c = getchar()) != -1 && c != '\n')
        s[i++] = (char)c;
    if (c == -1 && !i)
        return NULL;
    s[i] = 0;
    return s;
}

EXPORT long CDECL ftell(FILE *f)
{
    long p = _tell(f->file);
    if (p < 0)
        return -1;
    if (f->flag & F_WRITING)
        return p + (long)(f->ptr - f->base);
    return p - (f->cnt > 0 ? f->cnt : 0);
}

EXPORT int CDECL fseek(FILE *f, long off, int how)
{
    if (how == 1)
        off = ftell(f) + off, how = 0;
    flushbuf(f);
    f->cnt = 0;
    if (f->base)
        f->ptr = f->base;
    f->flag &= ~F_EOF;
    return _lseek(f->file, off, how) < 0 ? -1 : 0;
}

EXPORT void CDECL rewind(FILE *f) { fseek(f, 0, 0); f->flag &= ~F_ERR; }
EXPORT int CDECL fgetpos(FILE *f, s64 *p) { *p = ftell(f); return *p < 0 ? -1 : 0; }
EXPORT int CDECL fsetpos(FILE *f, const s64 *p) { return fseek(f, (long)*p, 0); }

EXPORT FILE *CDECL tmpfile(void)
{
    static int n;
    char name[16] = "TMP00000.TMP";
    for (int tries = 0; tries < 100; tries++) {
        int v = ++n + (int)(GetTickCount() & 0xFFF);
        for (int i = 7; i >= 3; i--, v /= 10)
            name[i] = (char)('0' + v % 10);
        int fd = _open(name, O_RDWR | O_CREAT | O_EXCL | O_BINARY);
        if (fd >= 0) {
            FILE *f = _fdopen(fd, "w+b");
            char *keep = f ? malloc(sizeof name) : NULL;
            if (keep) {
                memcpy(keep, name, sizeof name);
                f->tmpfname = keep;
            }
            return f;
        }
    }
    return NULL;
}

/* ------------------------------------------------- more on streams */

EXPORT int CDECL _flushall(void)
{
    int n = 0;
    for (int i = 0; i < NSTREAMS; i++)
        if (_iob[i].flag & (F_READ | F_WRITE | F_RW)) {
            fflush(&_iob[i]);
            n++;
        }
    return n;
}

/* every stream but stdin, stdout and stderr */
EXPORT int CDECL _fcloseall(void)
{
    int n = 0;
    for (int i = 3; i < NSTREAMS; i++)
        if (_iob[i].flag & (F_READ | F_WRITE | F_RW)) {
            fclose(&_iob[i]);
            n++;
        }
    return n;
}

/* tmpfile's streams still open: closed (and so deleted) */
EXPORT int CDECL _rmtmp(void)
{
    int n = 0;
    for (int i = 3; i < NSTREAMS; i++)
        if ((_iob[i].flag & (F_READ | F_WRITE | F_RW)) && _iob[i].tmpfname) {
            fclose(&_iob[i]);
            n++;
        }
    return n;
}

static int max_stdio = 512;
EXPORT int CDECL _getmaxstdio(void) { return max_stdio; }
EXPORT int CDECL _setmaxstdio(int n)
{
    if (n < 20 || n > 2048)
        return -1;
    return max_stdio = n;
}

/* a binary int */
EXPORT int CDECL _getw(FILE *f)
{
    int v = 0;
    return fread(&v, sizeof v, 1, f) == 1 ? v : -1;
}
EXPORT int CDECL _putw(int v, FILE *f) { return fwrite(&v, sizeof v, 1, f) == 1 ? v : -1; }

/* _popen(command, mode): COMSPEC /c command with its standard output
 * ("r") or input ("w") a pipe of ours; _pclose waits for it */
K32 int CreateProcessA(const char *, char *, void *, void *, int, u32, void *, const char *, void *, void *);
K32 u32 WaitForSingleObject(HANDLE, u32);
K32 int GetExitCodeProcess(HANDLE, u32 *);
char *CDECL getenv(const char *);
char *CDECL strcpy(char *, const char *);
char *CDECL strcat(char *, const char *);
static struct { FILE *f; HANDLE proc; } popens[8];

EXPORT FILE *CDECL _popen(const char *cmd, const char *mode)
{
    int rd = mode[0] == 'r', i, pfd[2];
    for (i = 0; i < 8 && popens[i].f; i++)
        ;
    if (i == 8 || (mode[0] != 'r' && mode[0] != 'w')) {
        crt_errno = i == 8 ? EMFILE : EINVAL;
        return NULL;
    }
    if (_pipe(pfd, 4096, (mode[1] == 'b' ? O_BINARY : O_TEXT) | 0x80) < 0)
        return NULL;
    int mine = rd ? pfd[0] : pfd[1], theirs = rd ? pfd[1] : pfd[0];
    HANDLE child = dup_handle(fds[theirs].h);   /* inheritable */
    _close(theirs);
    const char *sh = getenv("COMSPEC");
    if (!sh)
        sh = "COMMAND.COM";
    char *line = malloc(strlen(sh) + strlen(cmd) + 8);
    if (!line || child == (HANDLE)-1) {
        free(line);
        _close(mine);
        return NULL;
    }
    strcpy(line, sh);
    strcat(line, " /c ");
    strcat(line, cmd);
    u32 si[17];
    u32 pi[4];
    memset(si, 0, sizeof si);
    si[0] = sizeof si;
    si[11] = 0x100;                             /* STARTF_USESTDHANDLES */
    si[14] = (u32)(rd ? GetStdHandle((u32)-10) : child);
    si[15] = (u32)(rd ? child : GetStdHandle((u32)-11));
    si[16] = (u32)GetStdHandle((u32)-12);
    int ok = CreateProcessA(NULL, line, NULL, NULL, 1, 0, NULL, NULL, si, pi);
    free(line);
    CloseHandle(child);
    if (!ok) {
        crt_seterr_win(GetLastError());
        _close(mine);
        return NULL;
    }
    CloseHandle((HANDLE)pi[1]);
    FILE *f = _fdopen(mine, rd ? "r" : "w");
    if (!f) {
        CloseHandle((HANDLE)pi[0]);
        _close(mine);
        return NULL;
    }
    popens[i].f = f;
    popens[i].proc = (HANDLE)pi[0];
    return f;
}

EXPORT int CDECL _pclose(FILE *f)
{
    for (int i = 0; i < 8; i++)
        if (popens[i].f == f) {
            u32 code = (u32)-1;
            HANDLE p = popens[i].proc;
            popens[i].f = NULL;
            fclose(f);
            WaitForSingleObject(p, 0xFFFFFFFFu);
            GetExitCodeProcess(p, &code);
            CloseHandle(p);
            return (int)code;
        }
    crt_errno = EINVAL;
    return -1;
}

/* ---------------------------------------------------------- printf */

struct fmt_out { void (*put)(void *, char); void *ctx; int n; };

static void out_c(struct fmt_out *o, char c) { o->put(o->ctx, c); o->n++; }
static void out_rep(struct fmt_out *o, char c, int n) { while (n-- > 0) out_c(o, c); }

/* digits of a non-negative long double: %f (exp = 0) or %e style */
static int fmt_float(char *buf, long double v, int prec, char conv, int alt)
{
    int n = 0;
    char lc = (char)(conv | 0x20);
    if (v != v) { buf[0] = 'n'; buf[1] = 'a'; buf[2] = 'n'; return 3; }
    if (v > 1.7e308L) { buf[0] = 'i'; buf[1] = 'n'; buf[2] = 'f'; return 3; }
    int e10 = 0;
    if (lc == 'g') {
        if (prec == 0)
            prec = 1;
        long double t = v;
        int ex = 0;
        if (t != 0) {
            while (t >= 10) { t /= 10; ex++; }
            while (t < 1) { t *= 10; ex--; }
            /* rounding may carry into the next power of ten */
            long double r = 0.5L;
            for (int i = 0; i < prec - 1; i++) r /= 10;
            if (t + r >= 10) ex++;
        }
        if (ex < -4 || ex >= prec) {
            lc = 'e';
            prec -= 1;
        } else {
            lc = 'f';
            prec = prec - 1 - ex;
        }
        n = fmt_float(buf, v, prec, (char)(lc == 'e' ? (conv == 'G' ? 'E' : 'e') : 'f'), alt);
        if (!alt) {                     /* drop trailing zeros */
            int dot = -1, epos = n;
            for (int i = 0; i < n; i++) {
                if (buf[i] == '.') dot = i;
                if (buf[i] == 'e' || buf[i] == 'E') { epos = i; break; }
            }
            if (dot >= 0) {
                int z = epos;
                while (z > dot + 1 && buf[z - 1] == '0') z--;
                if (z == dot + 1) z = dot;
                memcpy(buf + z, buf + epos, (size_t)(n - epos));
                n = z + (n - epos);
            }
        }
        return n;
    }
    if (lc == 'e' && v != 0) {
        while (v >= 10) { v /= 10; e10++; }
        while (v < 1) { v *= 10; e10--; }
    }
    long double r = 0.5L;
    for (int i = 0; i < prec; i++)
        r /= 10;
    v += r;
    if (lc == 'e' && v >= 10) { v /= 10; e10++; }
    /* integer part */
    int ip = 0;
    long double t = v;
    char tmp[400];
    if (t < 1) tmp[ip++] = '0';
    else {
        int ex = 0;
        long double p = 1;
        while (p * 10 <= t && ex < 340) { p *= 10; ex++; }
        for (; ex >= 0; ex--) {
            int d = (int)(t / p);
            if (d > 9) d = 9;
            if (d < 0) d = 0;
            tmp[ip++] = (char)('0' + d);
            t -= d * p;
            p /= 10;
        }
    }
    memcpy(buf, tmp, (size_t)ip);
    n = ip;
    if (prec > 0 || alt)
        buf[n++] = '.';
    for (int i = 0; i < prec && n < 380; i++) {
        t *= 10;
        int d = (int)t;
        if (d > 9) d = 9;
        if (d < 0) d = 0;
        buf[n++] = (char)('0' + d);
        t -= d;
    }
    if (lc == 'e') {
        buf[n++] = conv == 'E' ? 'E' : 'e';
        buf[n++] = e10 < 0 ? '-' : '+';
        int a = e10 < 0 ? -e10 : e10;
        if (a >= 100) buf[n++] = (char)('0' + a / 100);
        buf[n++] = (char)('0' + a / 10 % 10);
        buf[n++] = (char)('0' + a % 10);
    }
    return n;
}

int crt_vformat(void (*put)(void *, char), void *ctx, const char *f, va_list ap)
{
    struct fmt_out o = { put, ctx, 0 };
    for (; *f; f++) {
        if (*f != '%') { out_c(&o, *f); continue; }
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0, width = 0, prec = -1, size = 0;
        for (;; f++) {
            if (f[1] == '-') left = 1;
            else if (f[1] == '+') plus = 1;
            else if (f[1] == ' ') space = 1;
            else if (f[1] == '#') alt = 1;
            else if (f[1] == '0') zero = 1;
            else break;
        }
        f++;
        if (*f == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } f++; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++;
            prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        for (;;) {
            if (*f == 'h') { size = -1; f++; }
            else if (*f == 'l') { size = size == 1 ? 2 : 1; f++; }
            else if (*f == 'w') { size = 1; f++; }
            else if (*f == 'L' || *f == 'q' || *f == 'j') { size = 2; f++; }
            else if (*f == 'z' || *f == 't') { size = 0; f++; }
            else if (f[0] == 'I' && f[1] == '6' && f[2] == '4') { size = 2; f += 3; }
            else if (f[0] == 'I' && f[1] == '3' && f[2] == '2') { size = 0; f += 3; }
            else if (*f == 'I') { size = 0; f++; }
            else break;
        }
        char c = *f, num[420];
        const char *s = num;
        int len = 0;
        char sign = 0;
        const char *pfx = "";
        switch (c) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            u64 v;
            int is_signed = c == 'd' || c == 'i';
            if (c == 'p') { v = (u32)va_arg(ap, void *); prec = 8; c = 'X'; }
            else if (size == 2) v = va_arg(ap, u64);
            else v = is_signed ? (u64)(s64)va_arg(ap, int) : (u64)va_arg(ap, unsigned);
            if (size == -1) v = is_signed ? (u64)(s64)(short)v : (u16)v;
            if (is_signed && (s64)v < 0) { sign = '-'; v = -(u64)v; }
            else if (is_signed && plus) sign = '+';
            else if (is_signed && space) sign = ' ';
            u32 base = c == 'o' ? 8 : (c == 'x' || c == 'X') ? 16 : 10;
            char t[24];
            int k = 0;
            while (v) { int d = (int)(v % base); t[k++] = (char)(d < 10 ? '0' + d : (c == 'x' ? 'a' : 'A') + d - 10); v /= base; }
            if (prec < 0) prec = 1;
            else zero = 0;
            while (k < prec) t[k++] = '0';
            if (alt && c == 'o' && (k == 0 || t[k - 1] != '0')) t[k++] = '0';
            if (alt && (c == 'x' || c == 'X') && k && !(k == 1 && t[0] == '0')) pfx = c == 'x' ? "0x" : "0X";
            for (int i = 0; i < k; i++) num[i] = t[k - 1 - i];
            len = k;
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            long double v = size == 2 ? (long double)va_arg(ap, long double) : (long double)va_arg(ap, double);
            if (v < 0 || (v == 0 && 1 / v < 0)) { sign = '-'; v = -v; }
            else if (plus) sign = '+';
            else if (space) sign = ' ';
            len = fmt_float(num, v, prec < 0 ? 6 : prec, c, alt);
            if (num[0] == 'n' || num[0] == 'i') zero = 0;
            break;
        }
        case 'c':
            num[0] = (char)va_arg(ap, int);
            len = 1;
            zero = 0;
            break;
        case 's': {
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            if (size == 1 || c == 'S') {        /* wide string */
                const u16 *w = (const u16 *)s;
                int k = 0;
                while (w[k] && (prec < 0 || k < prec) && k < 400) { num[k] = (char)w[k]; k++; }
                s = num;
                len = k;
            } else {
                while (s[len] && (prec < 0 || len < prec)) len++;
            }
            zero = 0;
            break;
        }
        case 'n':
            *va_arg(ap, int *) = o.n;
            continue;
        case '%':
            out_c(&o, '%');
            continue;
        case 0:
            f--;
            continue;
        default:
            out_c(&o, '%');
            out_c(&o, c);
            continue;
        }
        int plen = 0;
        while (pfx[plen]) plen++;
        int total = len + (sign ? 1 : 0) + plen;
        if (!left && !zero) out_rep(&o, ' ', width - total);
        if (sign) out_c(&o, sign);
        for (int i = 0; i < plen; i++) out_c(&o, pfx[i]);
        if (!left && zero) out_rep(&o, '0', width - total);
        for (int i = 0; i < len; i++) out_c(&o, s[i]);
        if (left) out_rep(&o, ' ', width - total);
    }
    return o.n;
}

static void put_file(void *ctx, char c) { fputc((u8)c, ctx); }

/* what one printf call gives an unbuffered stream */
struct gather { FILE *f; unsigned n; char b[256]; };
static void put_gather(void *ctx, char c)
{
    struct gather *g = ctx;
    g->b[g->n++] = c;
    if (g->n == sizeof g->b) {
        write_out(g->f, g->b, g->n);
        g->n = 0;
    }
}

struct sbuf { char *p; size_t left; };
static void put_str(void *ctx, char c)
{
    struct sbuf *b = ctx;
    if (b->left > 1) { *b->p++ = c; b->left--; }
}

EXPORT int CDECL vfprintf(FILE *f, const char *fmt, va_list ap)
{
    if (!unbuffered(f))
        return crt_vformat(put_file, f, fmt, ap);
    struct gather g;
    g.f = f;
    g.n = 0;
    int r = crt_vformat(put_gather, &g, fmt, ap);
    write_out(f, g.b, g.n);
    return r;
}
EXPORT int CDECL fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(f, fmt, ap); va_end(ap); return r; }
EXPORT int CDECL vprintf(const char *fmt, va_list ap) { return vfprintf(&_iob[1], fmt, ap); }
EXPORT int CDECL printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(&_iob[1], fmt, ap); va_end(ap); return r; }

EXPORT int CDECL vsprintf(char *s, const char *fmt, va_list ap)
{
    struct sbuf b = { s, 0x7FFFFFFF };
    int r = crt_vformat(put_str, &b, fmt, ap);
    *b.p = 0;
    return r;
}

EXPORT int CDECL sprintf(char *s, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsprintf(s, fmt, ap); va_end(ap); return r; }

/* _vsnprintf: -1 when the output does not fit (no terminator then) */
EXPORT int CDECL _vsnprintf(char *s, size_t n, const char *fmt, va_list ap)
{
    struct sbuf b = { s, n + 1 };
    int r = crt_vformat(put_str, &b, fmt, ap);
    if ((size_t)r < n) {
        s[r] = 0;
        return r;
    }
    return (size_t)r == n ? r : -1;
}

EXPORT int CDECL _snprintf(char *s, size_t n, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = _vsnprintf(s, n, fmt, ap); va_end(ap); return r; }

/* C99 behaviour: always terminated, returns the full length */
EXPORT int CDECL vsnprintf(char *s, size_t n, const char *fmt, va_list ap)
{
    struct sbuf b = { s, n };
    int r = crt_vformat(put_str, &b, fmt, ap);
    if (n)
        *b.p = 0;
    return r;
}

EXPORT int CDECL snprintf(char *s, size_t n, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsnprintf(s, n, fmt, ap); va_end(ap); return r; }
EXPORT int CDECL _vscprintf(const char *fmt, va_list ap) { struct sbuf b = { NULL, 0 }; return crt_vformat(put_str, &b, fmt, ap); }

EXPORT void CDECL perror(const char *s)
{
    extern char *CDECL strerror(int);
    if (s && *s)
        fprintf(&_iob[2], "%s: ", s);
    fprintf(&_iob[2], "%s\n", strerror(crt_errno));
}

/* ----------------------------------------------------------- scanf */

/* wide: the input is UTF-16 code units (wscanf and friends); %s, %c and
 * %[ then store wide strings unless 'h' says narrow (narrow input: wide
 * only with 'l' or 'w') */
struct in { int (*get)(void *); void (*unget)(void *, int); void *ctx; int n; int wide; };
static int in_get(struct in *i) { int c = i->get(i->ctx); if (c != -1) i->n++; return c; }
static void in_unget(struct in *i, int c) { if (c != -1) { i->unget(i->ctx, c); i->n--; } }
static int sp_(int c) { return c == ' ' || (c >= 9 && c <= 13); }
/* a character of the input as the other width: ANSI <-> Unicode */
static u16 in_wch(struct in *i, int c)
{
    if (i->wide || c < 0x80)
        return (u16)c;
    char b = (char)c;
    u16 w = '?';
    MultiByteToWideChar(0, 0, &b, 1, &w, 1);
    return w;
}
static char in_ch(struct in *i, int c)
{
    if (!i->wide || c < 0x80)
        return (char)c;
    u16 w = (u16)c;
    char b = '?';
    WideCharToMultiByte(0, 0, &w, 1, &b, 1, NULL, NULL);
    return b;
}

double CDECL strtod(const char *, char **);

static int vscan(struct in *in, const char *f, va_list ap)
{
    int assigned = 0, c;
    for (; *f; f++) {
        if (sp_((u8)*f)) {
            while (sp_(c = in_get(in)))
                ;
            in_unget(in, c);
            continue;
        }
        if (*f != '%' || f[1] == '%') {
            if (*f == '%')
                f++;
            c = in_get(in);
            if (c != (u8)*f) {
                in_unget(in, c);
                return assigned ? assigned : (c == -1 ? -1 : 0);
            }
            continue;
        }
        f++;
        int skip = 0, width = 0, size = 0;
        if (*f == '*') { skip = 1; f++; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        for (;;) {
            if (*f == 'h') { size = -1; f++; }
            else if (*f == 'l') { size = size == 1 ? 2 : 1; f++; }
            else if (*f == 'w') { size = 1; f++; }
            else if (*f == 'L') { size = 2; f++; }
            else if (f[0] == 'I' && f[1] == '6' && f[2] == '4') { size = 2; f += 3; }
            else break;
        }
        char conv = *f;
        if (!width)
            width = 0x7FFFFFFF;
        if (conv != 'c' && conv != '[' && conv != 'n') {
            while (sp_(c = in_get(in)))
                ;
            in_unget(in, c);
        }
        char buf[512];
        int k = 0;
        int wout = in->wide ? size != -1 : size == 1;
#define STORE(d, k, c) do { if (wout) ((u16 *)(d))[k] = in_wch(in, c); else ((char *)(d))[k] = in_ch(in, c); } while (0)
        switch (conv) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            int base = conv == 'x' || conv == 'X' || conv == 'p' ? 16 : conv == 'o' ? 8 : conv == 'i' ? 0 : 10;
            c = in_get(in);
            if ((c == '-' || c == '+') && k < width) { buf[k++] = (char)c; c = in_get(in); }
            while (c != -1 && k < width && k < 500 &&
                   ((c >= '0' && c <= '9') || ((base == 16 || base == 0) && ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')) ||
                    ((c | 0x20) == 'x' && (base == 16 || base == 0)))) {
                buf[k++] = (char)c;
                c = in_get(in);
            }
            in_unget(in, c);
            buf[k] = 0;
            if (!k || (k == 1 && (buf[0] == '-' || buf[0] == '+')))
                return assigned ? assigned : (c == -1 ? -1 : 0);
            extern s64 CDECL _strtoi64(const char *, char **, int);
            s64 v = _strtoi64(buf, NULL, base);
            if (!skip) {
                void *p = va_arg(ap, void *);
                if (size == 2) *(s64 *)p = v;
                else if (size == -1) *(short *)p = (short)v;
                else *(int *)p = (int)v;
                assigned++;
            }
            break;
        }
        case 'e': case 'f': case 'g': case 'E': case 'G': {
            c = in_get(in);
            while (c != -1 && k < width && k < 500 &&
                   ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || (c | 0x20) == 'e')) {
                buf[k++] = (char)c;
                c = in_get(in);
            }
            in_unget(in, c);
            buf[k] = 0;
            if (!k)
                return assigned ? assigned : (c == -1 ? -1 : 0);
            double v = strtod(buf, NULL);
            if (!skip) {
                void *p = va_arg(ap, void *);
                if (size >= 1) *(double *)p = v;
                else *(float *)p = (float)v;
                assigned++;
            }
            break;
        }
        case 's': {
            char *d = skip ? NULL : va_arg(ap, char *);
            c = in_get(in);
            if (c == -1)
                return assigned ? assigned : -1;
            while (c != -1 && !sp_(c) && k < width) {
                if (d) STORE(d, k, c);
                k++;
                c = in_get(in);
            }
            in_unget(in, c);
            if (d) { STORE(d, k, 0); assigned++; }
            break;
        }
        case 'c': {
            char *d = skip ? NULL : va_arg(ap, char *);
            if (width == 0x7FFFFFFF) width = 1;
            for (; k < width; k++) {
                c = in_get(in);
                if (c == -1)
                    return assigned ? assigned : -1;
                if (d) STORE(d, k, c);
            }
            if (d) assigned++;
            break;
        }
        case '[': {
            u8 set[256];
            int neg = 0;
            f++;
            if (*f == '^') { neg = 1; f++; }
            memset(set, 0, sizeof set);
            if (*f == ']') { set[']'] = 1; f++; }
            for (; *f && *f != ']'; f++) {
                if (f[1] == '-' && f[2] && f[2] != ']') {
                    for (int x = (u8)f[0]; x <= (u8)f[2]; x++) set[x] = 1;
                    f += 2;
                } else set[(u8)*f] = 1;
            }
            char *d = skip ? NULL : va_arg(ap, char *);
            c = in_get(in);
            while (c != -1 && k < width && ((c < 256 && set[c]) ^ neg)) {
                if (d) STORE(d, k, c);
                k++;
                c = in_get(in);
            }
            in_unget(in, c);
            if (!k)
                return assigned ? assigned : (c == -1 ? -1 : 0);
            if (d) { STORE(d, k, 0); assigned++; }
            break;
        }
        case 'n':
            if (!skip) *va_arg(ap, int *) = in->n;
            break;
        default:
            return assigned;
        }
#undef STORE
    }
    return assigned;
}

/* the scanner for the wide calls (wide98.c): the format converted to
 * narrow, the input read as wide characters */
int crt_vscan(int (*get)(void *), void (*unget)(void *, int), void *ctx, int wide, const char *fmt, va_list ap)
{
    struct in in = { get, unget, ctx, 0, wide };
    return vscan(&in, fmt, ap);
}

static int sget(void *ctx) { const char **p = ctx; return **p ? (u8)*(*p)++ : -1; }
static void sunget(void *ctx, int c) { const char **p = ctx; (void)c; (*p)--; }
static int fget(void *ctx) { return fgetc(ctx); }
static void funget(void *ctx, int c) { ungetc(c, ctx); }

EXPORT int CDECL vsscanf(const char *s, const char *fmt, va_list ap)
{
    struct in in = { sget, sunget, &s, 0, 0 };
    return vscan(&in, fmt, ap);
}
EXPORT int CDECL sscanf(const char *s, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsscanf(s, fmt, ap); va_end(ap); return r; }
EXPORT int CDECL vfscanf(FILE *f, const char *fmt, va_list ap)
{
    struct in in = { fget, funget, f, 0, 0 };
    return vscan(&in, fmt, ap);
}
EXPORT int CDECL fscanf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfscanf(f, fmt, ap); va_end(ap); return r; }
EXPORT int CDECL scanf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfscanf(&_iob[0], fmt, ap); va_end(ap); return r; }

/* stdin, stdout, stderr for the other files */
void *crt_iob(int i) { return &_iob[i]; }
