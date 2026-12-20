/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b, plain win98rw 486. Run once per fresh FAT disk, with and
 * without the final WriteFile pass. Exit 2 means the race was missed.
 * Leave both CREATE_NEW files for inspection after the run. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define CHUNK 32768u
#define BLOCKS 64u
static const char path[] = "C:\\WPWRITE.DAT", other[] = "C:\\WPSLOT.DAT";
static const char marker[] = "replacement";
static BYTE block[CHUNK];
static HANDLE original;
static DWORD put[BLOCKS], calls, error, stopped_pc, captured;
static volatile DWORD active, stop, finished;

static void result(const char *status, const char *what, UINT code)
{
    char line[192];
    wsprintfA(line, "WRITEPASS %s %s calls=%lu captured=%lu eip=%08lx put=%lu error=%lu last=%lu\r\n",
              status, what, calls, captured, stopped_pc, calls ? put[calls - 1] : 0,
              error, GetLastError());
    for (const char *p = line; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
    ExitProcess(code);
}

static void check(BOOL ok, const char *what)
{
    if (!ok)
        result("FAIL", what, 1);
}

static HANDLE duplicate(HANDLE h)
{
    HANDLE copy, self = GetCurrentProcess();
    check(DuplicateHandle(self, h, self, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS), "duplicate");
    return copy;
}

static BYTE pattern(DWORD i, DWORD j)
{
    return (BYTE)(i * 37 + j * 131 + (j >> 8) * 17 + 5);
}

/* A fresh count for each call. No other API between WriteFile and
 * clearing active. The caller never touches original after a capture. */
static DWORD WINAPI writer(void *unused)
{
    (void)unused;
    for (DWORD i = 0; i < BLOCKS; ++i) {
        for (DWORD j = 0; j < CHUNK; ++j)
            block[j] = pattern(i, j);
        SetLastError(0);
        active = i + 1;
        BOOL ok = WriteFile(original, block, CHUNK, &put[i], NULL);
        active = 0;
        error = GetLastError();
        calls = i + 1;
        if (!ok || put[i] != CHUNK) {
            finished = 1;
            return 1;
        }
        if (stop)
            break;
    }
    finished = 1;
    return 0;
}

/* A timer can also stop the caller just after the return, before its
 * next store. Require the suspended PC to be inside KERNEL32. For a
 * thread in vendor call 312h win98rw exposes the far return address. */
static BOOL capture(HANDLE thread)
{
    const BYTE *base = (const BYTE *)GetModuleHandleA("KERNEL32.DLL");
    check(base != NULL, "KERNEL32");
    const IMAGE_NT_HEADERS32 *nt = (const void *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    check(nt->Signature == IMAGE_NT_SIGNATURE, "PE header");
    DWORD size = nt->OptionalHeader.SizeOfImage;
    const volatile DWORD *published = put;
    DWORD start = GetTickCount();
    while (!finished) {
        check(GetTickCount() - start < 60000, "writer timeout");
        Sleep(0);
        DWORD i = active;
        if (!i || published[i - 1] != CHUNK)
            continue;
        if (SuspendThread(thread) != 0) {
            check(finished, "suspend");
            break;
        }
        if (active == i && published[i - 1] == CHUNK) {
            CONTEXT ctx;
            ctx.ContextFlags = CONTEXT_CONTROL;
            check(GetThreadContext(thread, &ctx), "context");
            if (ctx.Eip - (DWORD)(UINT_PTR)base < size) {
                stopped_pc = ctx.Eip;
                captured = i;
                stop = 1;
                return TRUE;
            }
        }
        check(ResumeThread(thread) == 1, "resume missed window");
    }
    return FALSE;
}

static void position(HANDLE h, DWORD end)
{
    check(SetFilePointer(h, 0, NULL, FILE_CURRENT) == end, "offset");
    check(GetFileSize(h, NULL) == end, "length");
}

static void verify(const char *name, DWORD blocks)
{
    HANDLE h = CreateFileA(name, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "exclusive reopen");
    DWORD n, length = blocks ? CHUNK : sizeof marker - 1;
    for (DWORD i = 0; i < (blocks ? blocks : 1); ++i) {
        check(ReadFile(h, block, length, &n, NULL) && n == length, "read");
        for (DWORD j = 0; j < length; ++j)
            if (block[j] != (blocks ? pattern(i, j) : (BYTE)marker[j]))
                result("FAIL", blocks ? "original bytes" : "replacement bytes", 1);
    }
    check(ReadFile(h, block, 1, &n, NULL) && !n, "EOF");
    check(CloseHandle(h), "close verification");
}

void WINAPI start(void)
{
    original = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(original != INVALID_HANDLE_VALUE, "create original");
    HANDLE alias = duplicate(original);
    HANDLE spare = CreateFileA(other, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(spare != INVALID_HANDLE_VALUE, "create replacement");
    DWORD n;
    check(WriteFile(spare, marker, sizeof marker - 1, &n, NULL) && n == sizeof marker - 1, "seed");
    HANDLE t = CreateThread(NULL, 0, writer, NULL, 0, NULL);
    check(t != NULL, "thread");
    HANDLE replacement = NULL;
    if (capture(t)) {
        position(alias, captured * CHUNK);
        check(CloseHandle(original), "close while stopped");
        replacement = duplicate(spare);
        check(ResumeThread(t) == 1, "resume");
    }
    check(WaitForSingleObject(t, 60000) == WAIT_OBJECT_0, "join");
    DWORD code;
    check(GetExitCodeThread(t, &code) && !code && finished, "WriteFile result or count");
    check(calls == (captured ? captured : BLOCKS), "unexpected calls");
    check(CloseHandle(t), "close thread");
    if (!captured)
        check(CloseHandle(original), "close original");
    position(alias, calls * CHUNK);
    position(spare, sizeof marker - 1);
    if (replacement) {
        position(replacement, sizeof marker - 1);
        check(CloseHandle(replacement), "close replacement");
    }
    check(FlushFileBuffers(alias) && FlushFileBuffers(spare), "flush");
    check(CloseHandle(alias) && CloseHandle(spare), "close aliases");
    verify(path, calls);
    verify(other, 0);
    if (!captured)
        result("MISSED", "no final pass observed", 2);
    if (replacement != original)
        result("MISSED", "slot not reused", 2);
    result("PASS", "completed before reuse", 0);
}
