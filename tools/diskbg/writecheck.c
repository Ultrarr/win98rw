/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b. On a disposable FAT image, run WRITEC.EXE write and then
 * WRITEC.EXE verify after reboot. On a separate disposable copy, leave
 * 64 KiB to 8 MiB free on C: and explicitly run WRITEC.EXE full. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define CHUNK 32768u
#define LENGTH (64u * CHUNK)
static const char path[] = "C:\\H02B.DAT", temp[] = "C:\\H02FULL.TMP";
static unsigned char src[2 * CHUNK], dst[CHUNK];
static HANDLE ready, scratch = INVALID_HANDLE_VALUE;
static volatile DWORD published, concurrent;

static void emit(const char *p)
{
    while (*p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p++));
}

static void fail(const char *what, DWORD at, DWORD got, DWORD expected, DWORD error)
{
    char line[160];
    /* Only full owns a scratch file, held exclusively from CREATE_NEW. */
    if (scratch != INVALID_HANDLE_VALUE && (!CloseHandle(scratch) || !DeleteFileA(temp)))
        emit("WRITEC cleanup failed\r\n");
    wsprintfA(line, "WRITEC FAIL %s at=%lu got=%lu expected=%lu error=%lu\r\n",
              what, at, got, expected, error);
    emit(line);
    ExitProcess(1);
}

static void check(BOOL ok, const char *what, DWORD at)
{
    if (!ok)
        fail(what, at, 0, 1, GetLastError());
}

static void equal(DWORD got, DWORD expected, const char *what, DWORD at)
{
    if (got != expected)
        fail(what, at, got, expected, GetLastError());
}

static unsigned char pattern(DWORD at)
{
    return (unsigned char)(at * 131 + (at >> 8) * 17 + (at >> 15) * 23 + 5);
}

static void position(HANDLE h, DWORD at)
{
    equal(SetFilePointer(h, 0, NULL, FILE_CURRENT), at, "position", at);
    equal(GetFileSize(h, NULL), at, "size", at);
}

static void put(HANDLE h, DWORD at, DWORD size, DWORD want)
{
    for (DWORD i = 0; i < size; i++)
        src[i] = pattern(at + i);
    DWORD n = ~0u;
    SetLastError(0);
    BOOL ok = WriteFile(h, src, size, &n, NULL);
    DWORD error = GetLastError();
    if (!!ok != (want == size))
        fail("WriteFile", at, n, want, error);
    if (!ok && error != ERROR_DISK_FULL)
        fail("disk full", at, error, ERROR_DISK_FULL, error);
    if (n != want)
        fail("written", at, n, want, error);
    position(h, at + want);
}

static void read_part(HANDLE h, DWORD at, DWORD size)
{
    DWORD n;
    check(ReadFile(h, dst, size, &n, NULL), "read", at);
    equal(n, size, "read count", at);
    for (DWORD i = 0; i < n; i++)
        if (dst[i] != pattern(at + i))
            fail("data", at + i, dst[i], pattern(at + i), 0);
}

static void eof(HANDLE h, DWORD at)
{
    DWORD n = ~0u;
    check(ReadFile(h, dst, 1, &n, NULL), "read EOF", at);
    equal(n, 0, "EOF", at);
    position(h, at);
}

static void verify(void)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "reopen", 0);
    for (DWORD at = 0; at < LENGTH; at += CHUNK)
        read_part(h, at, CHUNK);
    eof(h, LENGTH);
    check(CloseHandle(h), "close verify", LENGTH);
}

/* A separate open has its own position. Only read the prefix confirmed
 * by completed WriteFile calls. The writer never sleeps between chunks. */
static DWORD WINAPI reader(void *arg)
{
    HANDLE h = arg;
    check(SetEvent(ready), "reader ready", 0);
    for (DWORD at = 0; at < LENGTH; at += CHUNK) {
        while (published <= at)
            Sleep(0);
        read_part(h, at, CHUNK);
        if (published < LENGTH)
            ++concurrent;
    }
    eof(h, LENGTH);
    return 0;
}

static void write_file(void)
{
    HANDLE w = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, 0, NULL);
    check(w != INVALID_HANDLE_VALUE, "create", 0);
    HANDLE r = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    check(r != INVALID_HANDLE_VALUE, "open reader", 0);
    ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    check(ready != NULL, "event", 0);
    HANDLE t = CreateThread(NULL, 0, reader, r, 0, NULL);
    check(t != NULL, "thread", 0);
    equal(WaitForSingleObject(ready, 5000), WAIT_OBJECT_0, "ready", 0);
    for (DWORD at = 0; at < LENGTH; at += CHUNK) {
        put(w, at, CHUNK, CHUNK);
        published = at + CHUNK;
    }
    equal(WaitForSingleObject(t, 60000), WAIT_OBJECT_0, "join", LENGTH);
    check(CloseHandle(t) && CloseHandle(ready) && CloseHandle(r), "close reader", LENGTH);
    check(FlushFileBuffers(w) && CloseHandle(w), "flush and close", LENGTH);
    verify();
    char line[96];
    wsprintfA(line, "WRITEC write bytes=%lu concurrent_reads=%lu\r\n", published, concurrent);
    emit(line);
    /* Still report starvation, but leave the flushed file for a separate
     * reboot check even when this control fails on the reference. */
    check(concurrent > 0, "reader progress", LENGTH);
}

static DWORD free_bytes(void)
{
    DWORD spc, bps, freec, total;
    check(GetDiskFreeSpaceA("C:\\", &spc, &bps, &freec, &total), "free space", 0);
    check(bps == 512 && spc && spc <= 64 && freec <= total, "FAT geometry", 0);
    return freec * spc * bps;
}

static void full(void)
{
    DWORD bytes = free_bytes();
    check(bytes >= 2 * CHUNK && bytes <= 8 * 1024 * 1024, "free space limit", bytes);
    scratch = CreateFileA(temp, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(scratch != INVALID_HANDLE_VALUE, "create scratch", 0);
    /* Stop one byte into a sector. The next WriteFile completes its first
     * kernel call, then commits exactly 511 more bytes in the second. */
    DWORD room = CHUNK + 511, at = 0;
    while (at < bytes - room) {
        DWORD n = bytes - room - at;
        if (n > CHUNK)
            n = CHUNK;
        put(scratch, at, n, n);
        at += n;
    }
    put(scratch, at, 2 * CHUNK, room);
    equal(free_bytes(), 0, "full", bytes);
    put(scratch, bytes, 1, 0);
    check(FlushFileBuffers(scratch), "flush full", bytes);
    equal(SetFilePointer(scratch, 0, NULL, FILE_BEGIN), 0, "rewind", bytes);
    for (at = 0; at < bytes; at += CHUNK)
        read_part(scratch, at, bytes - at < CHUNK ? bytes - at : CHUNK);
    eof(scratch, bytes);
    check(CloseHandle(scratch), "close scratch", bytes);
    scratch = INVALID_HANDLE_VALUE;
    check(DeleteFileA(temp), "delete scratch", bytes);
    equal(free_bytes(), bytes, "free space restored", bytes);
    emit("WRITEC full short=33279 append=0 error=112\r\n");
}

/* Diagnostic kernel only. The second piece commits 511 bytes before
 * returning E_FULL. Continue from the reported offset without seeking. */
static void partial(void)
{
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "create", 0);
    for (DWORD i = 0; i < 2 * CHUNK; i++)
        src[i] = pattern(i);
    DWORD count = ~0u;
    SetLastError(0);
    BOOL ok = WriteFile(h, src, 2 * CHUNK, &count, NULL);
    DWORD error = GetLastError();
    DWORD pos = SetFilePointer(h, 0, NULL, FILE_CURRENT), size = GetFileSize(h, NULL);
    char line[128];
    wsprintfA(line, "WRITEC fault ok=%u error=%lu count=%lu pos=%lu size=%lu\r\n",
              !!ok, error, count, pos, size);
    emit(line);
    check(!ok && error == ERROR_DISK_FULL, "error", 0);
    position(h, CHUNK + 511);
    equal(count, CHUNK + 511, "prefix", 0);
    put(h, count, 2 * CHUNK - count, 2 * CHUNK - count);
    check(FlushFileBuffers(h) && CloseHandle(h), "flush", 2 * CHUNK);
    h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "open", 0);
    read_part(h, 0, CHUNK);
    read_part(h, CHUNK, CHUNK);
    eof(h, 2 * CHUNK);
    check(CloseHandle(h), "close", 0);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    int quoted = 0;
    while (*cmd && (quoted || (*cmd != ' ' && *cmd != '\t'))) {
        if (*cmd == '"')
            quoted = !quoted;
        cmd++;
    }
    while (*cmd == ' ' || *cmd == '\t')
        cmd++;
    if (!lstrcmpiA(cmd, "fault"))
        partial();
    else if (!lstrcmpiA(cmd, "write"))
        write_file();
    else if (!lstrcmpiA(cmd, "verify")) {
        verify();
        emit("WRITEC verify bytes=2097152\r\n");
    } else if (!lstrcmpiA(cmd, "full"))
        full();
    else {
        emit("WRITEC FAIL expected write, verify, full or fault\r\n");
        ExitProcess(2);
    }
    emit("WRITEC done\r\n");
    ExitProcess(0);
}
