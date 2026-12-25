/* MSVCRT.DLL for win98rw: shared declarations. No C library headers are
 * used here: this file declares the KERNEL32 functions the runtime needs.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CRT_H
#define CRT_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long s64;
typedef unsigned int size_t;
typedef unsigned short wc;
typedef long time_t_;
typedef __builtin_va_list va_list;
#define va_start __builtin_va_start
#define va_end __builtin_va_end
#define va_arg __builtin_va_arg
#define NULL ((void *)0)
#define EXPORT __declspec(dllexport)
#define CDECL __cdecl

/* KERNEL32 */
#define K32 __declspec(dllimport) __stdcall
typedef void *HANDLE;
K32 HANDLE GetStdHandle(u32);
K32 int WriteFile(HANDLE, const void *, u32, u32 *, void *);
K32 int ReadFile(HANDLE, void *, u32, u32 *, void *);
K32 HANDLE CreateFileA(const char *, u32, u32, void *, u32, u32, HANDLE);
K32 int CloseHandle(HANDLE);
K32 u32 SetFilePointer(HANDLE, long, long *, u32);
K32 u32 GetFileType(HANDLE);
K32 u32 GetFileSize(HANDLE, u32 *);
K32 int SetEndOfFile(HANDLE);
K32 int DeleteFileA(const char *);
K32 int MoveFileA(const char *, const char *);
K32 int CreateDirectoryA(const char *, void *);
K32 int RemoveDirectoryA(const char *);
K32 int SetCurrentDirectoryA(const char *);
K32 u32 GetCurrentDirectoryA(u32, char *);
K32 u32 GetFileAttributesA(const char *);
K32 u32 GetFullPathNameA(const char *, u32, char *, char **);
K32 u32 GetLastError(void);
K32 char *GetCommandLineA(void);
K32 char *GetEnvironmentStrings(void);
K32 void ExitProcess(u32) __attribute__((noreturn));
K32 HANDLE GetProcessHeap(void);
K32 void *HeapAlloc(HANDLE, u32, u32);
K32 void *HeapReAlloc(HANDLE, u32, void *, u32);
K32 int HeapFree(HANDLE, u32, void *);
K32 u32 HeapSize(HANDLE, u32, const void *);
K32 u32 GetTickCount(void);
K32 void GetLocalTime(void *);
K32 u32 GetModuleFileNameA(HANDLE, char *, u32);
K32 void Sleep(u32);
K32 int Beep(u32, u32);
K32 int CompareStringA(u32, u32, const char *, int, const char *, int);
K32 int CreatePipe(HANDLE *, HANDLE *, void *, u32);
K32 int CreateProcessA(const char *, char *, void *, void *, int, u32, void *, const char *, void *, void *);
K32 HANDLE CreateThread(void *, u32, void *, void *, u32, u32 *);
K32 int DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, u32, int, u32);
K32 int FindClose(HANDLE);
K32 HANDLE FindFirstFileA(const char *, void *);
K32 int FindNextFileA(HANDLE, void *);
K32 int FlushFileBuffers(HANDLE);
K32 int FreeLibrary(HANDLE);
K32 int GetConsoleMode(HANDLE, u32 *);
K32 HANDLE GetCurrentProcess(void);
K32 u32 GetCurrentProcessId(void);
K32 HANDLE GetCurrentThread(void);
K32 u32 GetCurrentThreadId(void);
K32 int GetDiskFreeSpaceA(const char *, u32 *, u32 *, u32 *, u32 *);
K32 int GetExitCodeProcess(HANDLE, u32 *);
K32 int GetFileTime(HANDLE, u32 *, u32 *, u32 *);
K32 int GetLocaleInfoA(u32, u32, char *, int);
K32 u32 GetLogicalDrives(void);
K32 HANDLE GetModuleHandleA(const char *);
K32 void *GetProcAddress(HANDLE, const char *);
K32 u32 GetTempPathA(u32, char *);
K32 int GetTimeZoneInformation(void *);
K32 int LCMapStringA(u32, u32, const char *, int, char *, int);
K32 HANDLE LoadLibraryA(const char *);
K32 int LockFile(HANDLE, u32, u32, u32, u32);
K32 int MultiByteToWideChar(u32, u32, const char *, int, u16 *, int);
K32 int PeekConsoleInputA(HANDLE, void *, u32, u32 *);
K32 void RaiseException(u32, u32, u32, const u32 *);
K32 int ReadConsoleInputA(HANDLE, void *, u32, u32 *);
K32 void RtlUnwind(void *, void *, void *, void *);
K32 u32 SearchPathA(const char *, const char *, const char *, u32, char *, char **);
K32 int SetConsoleMode(HANDLE, u32);
K32 u32 SetErrorMode(u32);
K32 int SetFileAttributesA(const char *, u32);
K32 int SetFileTime(HANDLE, const u32 *, const u32 *, const u32 *);
K32 int SetLocalTime(const void *);
K32 int SetStdHandle(u32, HANDLE);
K32 int UnlockFile(HANDLE, u32, u32, u32, u32);
K32 u32 WaitForSingleObject(HANDLE, u32);
K32 int WideCharToMultiByte(u32, u32, const u16 *, int, char *, int, const char *, int *);
K32 int WriteConsoleA(HANDLE, const void *, u32, u32 *, void *);

/* errno values */
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define EINVAL 22
#define EMFILE 24
#define ENOSPC 28
#define ERANGE 34
extern int crt_errno;
void crt_seterr_win(u32 e);
/* what a failed call returns, with errno set: to e, and to what
 * GetLastError says */
static inline int crt_err(int e) { crt_errno = e; return -1; }
int crt_win_err(void);

/* ------------------------------------------------- structures and flags */

struct systime { u16 y, mo, wd, d, h, mi, s, ms; };
struct tm_ { int sec, min, hour, mday, mon, year, wday, yday, isdst; };
struct utimbuf_ { time_t_ actime, modtime; };

/* a file KERNEL32 found */
struct w32find {
    u32 attr;
    u32 ctime[2], atime[2], mtime[2];
    u32 size_hi, size_lo, r0, r1;
    char name[260], alt[14];
};
struct finddata { u32 attrib; time_t_ create, access, write; u32 size; char name[260]; };
struct finddatai64 { u32 attrib; time_t_ create, access, write, pad; s64 size; char name[260]; };
/* FILETIME (100 ns since 1601) in seconds since 1970; none: for a time of 0 */
time_t_ crt_ft_secs(const u32 *ft, time_t_ none);

struct stat_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev;
    long size;
    time_t_ atime, mtime, ctime;
};
struct stati64_ {
    u32 dev;
    u16 ino, mode;
    short nlink, uid, gid, pad;
    u32 rdev, pad2;
    s64 size;
    time_t_ atime, mtime, ctime, pad3;
};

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

/* character classes: the bits of _pctype */
#define C_UP 0x1
#define C_LO 0x2
#define C_DG 0x4
#define C_SP 0x8
#define C_PU 0x10
#define C_CT 0x20
#define C_BL 0x40
#define C_HX 0x80
#define C_AL 0x100
extern u16 *_pctype;

/* an exception, as KERNEL32 hands it to a handler */
typedef struct {
    u32 code, flags;
    void *rec, *addr;
    u32 nparams;
    u32 info[15];
} xrecord;
#define UNWINDING 6             /* EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND */
u32 crt_call_ebp(void *fn, u32 ebp);    /* eh.c: fn called with EBP = ebp; what it returns */

/* ------------------------------------------------------- between files */

int crt_vformat(void (*put)(void *, char), void *ctx, const char *fmt, va_list ap);
int crt_wvformat(wc *, size_t, const wc *, va_list);
int crt_vscan(int (*)(void *), void (*)(void *, int), void *, int, const char *, va_list);
void crt_flush_all(void);
void crt_stdio_init(void);
void crt_more98_init(void);
void crt_cxx98_init(void);
int CDECL crt_system(const char *);
/* starts COMSPEC /c c; in, out: its standard handles (NULL: ours). Its
 * process handle, NULL: it did not start (errno is set) */
HANDLE crt_shell(const char *c, HANDLE in, HANDLE out);
u32 crt_wait(HANDLE process);           /* until it ends; its exit code, the handle closed */
void CDECL crt_terminate(void) __attribute__((noreturn));
int crt_narrow_num(const wc *s, char *b, int n);    /* the ASCII start of s (a number) */
extern const char *const crt_days[14], *const crt_months[24];   /* Sun, Sunday, ... Jan, January, ... */
extern FILE _iob[];

/* a function with a variable list: call, which uses ap, after last */
#define VA_CALL(last, call) va_list ap; va_start(ap, last); int r = call; va_end(ap); return r

/* The sixteen spawn and exec calls of a character type C, over fn(mode, name,
 * arguments, environment or NULL, look through PATH). Mode 2 is exec. The l
 * forms gather their arguments, and the environment after the NULL. */
#define ARG_LIST(C, env, call)                                              \
    const C *v[64];                                                         \
    int k = 0;                                                              \
    va_list ap;                                                             \
    va_start(ap, a0);                                                       \
    for (const C *x = a0; x && k < 63; x = va_arg(ap, const C *))           \
        v[k++] = x;                                                         \
    v[k] = NULL;                                                            \
    const C *const *e = env ? va_arg(ap, const C *const *) : NULL;          \
    va_end(ap);                                                             \
    return call;
#define SPAWN_CALLS_(C, fn, spawn, exec, p, path)                           \
EXPORT long CDECL spawn##v##p(int m, const C *n, const C *const *av) { return fn(m, n, av, NULL, path); }  \
EXPORT long CDECL exec##v##p(const C *n, const C *const *av) { return fn(2, n, av, NULL, path); }          \
EXPORT long CDECL spawn##v##p##e(int m, const C *n, const C *const *av, const C *const *e) { return fn(m, n, av, e, path); }  \
EXPORT long CDECL exec##v##p##e(const C *n, const C *const *av, const C *const *e) { return fn(2, n, av, e, path); }          \
EXPORT long CDECL spawn##l##p(int m, const C *n, const C *a0, ...) { ARG_LIST(C, 0, fn(m, n, v, e, path)) }      \
EXPORT long CDECL exec##l##p(const C *n, const C *a0, ...) { ARG_LIST(C, 0, fn(2, n, v, e, path)) }              \
EXPORT long CDECL spawn##l##p##e(int m, const C *n, const C *a0, ...) { ARG_LIST(C, 1, fn(m, n, v, e, path)) }   \
EXPORT long CDECL exec##l##p##e(const C *n, const C *a0, ...) { ARG_LIST(C, 1, fn(2, n, v, e, path)) }
#define SPAWN_CALLS(C, fn, spawn, exec)                                     \
    SPAWN_CALLS_(C, fn, spawn, exec, , 0)                                   \
    SPAWN_CALLS_(C, fn, spawn, exec, p, 1)

/* --------------------------------------- the exports used in other files */

/* memory, strings, characters, numbers */
void *CDECL malloc(size_t);
void CDECL free(void *);
void *CDECL memcpy(void *, const void *, size_t);
void *CDECL memmove(void *, const void *, size_t);
void *CDECL memset(void *, int, size_t);
size_t CDECL strlen(const char *);
char *CDECL strcpy(char *, const char *);
char *CDECL strncpy(char *, const char *, size_t);
char *CDECL strcat(char *, const char *);
int CDECL strcmp(const char *, const char *);
int CDECL strncmp(const char *, const char *, size_t);
int CDECL _stricmp(const char *, const char *);
int CDECL _strnicmp(const char *, const char *, size_t);
char *CDECL strchr(const char *, int);
char *CDECL strrchr(const char *, int);
char *CDECL _strdup(const char *);
char *CDECL strerror(int);
size_t CDECL wcslen(const wc *);
wc *CDECL wcscpy(wc *, const wc *);
int CDECL wcscmp(const wc *, const wc *);
int CDECL wcsncmp(const wc *, const wc *, size_t);
wc *CDECL wcschr(const wc *, wc);
int CDECL iswctype(wc, wc);
wc CDECL towlower(wc);
wc CDECL towupper(wc);
int CDECL isalnum(int);
int CDECL isalpha(int);
int CDECL isdigit(int);
int CDECL isgraph(int);
int CDECL islower(int);
int CDECL isprint(int);
int CDECL ispunct(int);
int CDECL isspace(int);
int CDECL isupper(int);
int CDECL tolower(int);
int CDECL toupper(int);
long CDECL strtol(const char *, char **, int);
s64 CDECL _strtoi64(const char *, char **, int);
double CDECL strtod(const char *, char **);
s64 CDECL _atoi64(const char *);
char *CDECL _itoa(int, char *, int);
char *CDECL _ltoa(long, char *, int);
char *CDECL _ultoa(unsigned long, char *, int);
char *CDECL _i64toa(s64, char *, int);
char *CDECL _ui64toa(u64, char *, int);

/* maths */
double CDECL sqrt(double);
double CDECL fabs(double);
double CDECL sin(double);
double CDECL cos(double);
double CDECL log(double);
double CDECL frexp(double, int *);
double CDECL ldexp(double, int);
double CDECL _hypot(double, double);
int CDECL _isnan(double);
int CDECL _finite(double);

/* files and streams */
int CDECL _open(const char *, int, ...);
int CDECL _sopen(const char *, int, int, ...);
int CDECL _creat(const char *, int);
int CDECL _close(int);
int CDECL _write(int, const void *, unsigned);
int CDECL _access(const char *, int);
int CDECL _chmod(const char *, int);
int CDECL _unlink(const char *);
int CDECL remove(const char *);
int CDECL rename(const char *, const char *);
int CDECL _stat(const char *, struct stat_ *);
int CDECL _stati64(const char *, struct stati64_ *);
int CDECL _utime(const char *, struct utimbuf_ *);
int CDECL _futime(int, struct utimbuf_ *);
long CDECL _findfirst(const char *, struct finddata *);
int CDECL _findnext(long, struct finddata *);
long CDECL _findfirsti64(const char *, struct finddatai64 *);
int CDECL _findnexti64(long, struct finddatai64 *);
FILE *CDECL fopen(const char *, const char *);
FILE *CDECL freopen(const char *, const char *, FILE *);
FILE *CDECL _fsopen(const char *, const char *, int);
FILE *CDECL _fdopen(int, const char *);
FILE *CDECL _popen(const char *, const char *);
int CDECL fflush(FILE *);
int CDECL _flushall(void);
int CDECL fputc(int, FILE *);
int CDECL fputs(const char *, FILE *);
wc CDECL fgetwc(FILE *);
wc CDECL ungetwc(wc, FILE *);
wc CDECL fputwc(wc, FILE *);
void CDECL perror(const char *);
int CDECL sprintf(char *, const char *, ...);
int CDECL _snprintf(char *, size_t, const char *, ...);
int CDECL _vsnprintf(char *, size_t, const char *, va_list);
int CDECL vsscanf(const char *, const char *, va_list);

/* folders and paths */
int CDECL _chdir(const char *);
int CDECL _mkdir(const char *);
int CDECL _rmdir(const char *);
char *CDECL _getcwd(char *, int);
char *CDECL _getdcwd(int, char *, int);
char *CDECL _fullpath(char *, const char *, size_t);
void CDECL _makepath(char *, const char *, const char *, const char *, const char *);
void CDECL _splitpath(const char *, char *, char *, char *, char *);
void CDECL _searchenv(const char *, const char *, char *);
char *CDECL _mktemp(char *);
char *CDECL _tempnam(const char *, const char *);
char *CDECL tmpnam(char *);

/* time, environment, processes, exceptions */
time_t_ CDECL time(time_t_ *);
time_t_ CDECL mktime(struct tm_ *);
char *CDECL asctime(const struct tm_ *);
char *CDECL ctime(const time_t_ *);
size_t CDECL strftime(char *, size_t, const char *, const struct tm_ *);
char *CDECL _strdate(char *);
char *CDECL _strtime(char *);
char *CDECL setlocale(int, const char *);
char *CDECL getenv(const char *);
void CDECL _tzset(void);
extern char *_tzname[2];
int CDECL _putenv(const char *);
extern char **_environ;
extern char *_acmdln, *_pgmptr;
extern int _fmode;
long CDECL _spawnve(int, const char *, const char *const *, const char *const *);
long CDECL _spawnvpe(int, const char *, const char *const *, const char *const *);
int CDECL __getmainargs(int *, char ***, char ***, int, void *);
void CDECL exit(int) __attribute__((noreturn));
void CDECL _exit(int) __attribute__((noreturn));
void CDECL abort(void) __attribute__((noreturn));
int CDECL _callnewh(size_t);
void CDECL _local_unwind2(void *, int);
void __stdcall _CxxThrowException(void *, void *);
#endif
