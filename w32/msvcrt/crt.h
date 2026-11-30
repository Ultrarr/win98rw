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
typedef unsigned short wchar_t_;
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

/* the C library inside (used by both files) */
size_t strlen(const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *malloc(size_t);
void free(void *);
int crt_vformat(void (*put)(void *, char), void *ctx, const char *fmt, va_list ap);
void crt_flush_all(void);
void crt_stdio_init(void);
#endif
