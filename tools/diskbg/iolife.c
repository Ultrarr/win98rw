/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02b on a fresh win98rw FAT test disk. Only public Win32 calls.
 * One case per boot. A missed inter-chunk window never counts as PASS. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define CHUNK 32768u
#define STOP_CODE 73
static const char path[] = "C:\\IOLIFE.INI";
static char data[2][4 * CHUNK], buf[CHUNK];
static const char *mode;
static HANDLE file;
static int profile, section;
static struct worker {
    HANDLE thread;
    volatile int ready, go, returned;
    DWORD put, error;
    BOOL ok;
} w[2];

static void result(const char *status, const char *what, UINT code)
{
    char line[180];
    wsprintfA(line, "IOLIFE %s mode=%s %s last=%lu put=%lu,%lu err=%lu,%lu\r\n",
              status, mode, what, GetLastError(), w[0].put, w[1].put, w[0].error, w[1].error);
    for (const char *s = line; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
    ExitProcess(code);
}

static void check(BOOL ok, const char *what)
{
    if (!ok)
        result("FAIL", what, 1);
}

static HANDLE open_file(DWORD access, DWORD how)
{
    HANDLE h = CreateFileA(path, access, 0, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    check(h != INVALID_HANDLE_VALUE, "exclusive open");
    return h;
}

static void put(HANDLE h, const char *p, DWORD len)
{
    DWORD n;
    check(WriteFile(h, p, len, &n, NULL) && n == len, "write");
}

static DWORD position(HANDLE h)
{
    return SetFilePointer(h, 0, NULL, FILE_CURRENT);
}

static void verify(DWORD chunks, int appended)
{
    HANDLE h = open_file(GENERIC_READ, OPEN_EXISTING);
    DWORD n;
    check(GetFileSize(h, NULL) == chunks * CHUNK + appended, "reopen length");
    for (DWORD i = 0; i < chunks; ++i) {
        check(ReadFile(h, buf, CHUNK, &n, NULL) && n == CHUNK, "read prefix");
        for (DWORD j = 0; j < CHUNK; ++j)
            if (buf[j] != data[i][j])
                result("FAIL", "prefix bytes", 1);
    }
    if (appended)
        check(ReadFile(h, buf, 1, &n, NULL) && n == 1 && buf[0] == '!', "append byte");
    check(ReadFile(h, buf, 1, &n, NULL) && n == 0 && CloseHandle(h), "EOF");
}

static DWORD WINAPI writer(void *arg)
{
    struct worker *p = arg;
    p->ready = 1;
    while (!p->go)
        Sleep(0);
    SetLastError(0);
    if (section)
        p->ok = WritePrivateProfileSectionA("probe", "key=changed\0", path);
    else if (profile)
        p->ok = WritePrivateProfileStringA("probe", "key", "changed", path);
    else
        p->ok = WriteFile(file, data[p - w], sizeof data[0], &p->put, NULL);
    p->error = GetLastError();
    p->returned = 1;
    return 0;
}

/* Freeze one writer after its own first chunk. Start the next writer
 * only after the previous one has stopped. The INI seed is larger than
 * the expected prefix, so observing the initial read cannot qualify. */
static void stop_after_chunk(unsigned i)
{
    struct worker *p = &w[i];
    DWORD start = GetTickCount(), end = (i + 1) * CHUNK;
    p->thread = CreateThread(NULL, 0, writer, p, 0, NULL);
    check(p->thread != NULL, "create thread");
    while (!p->ready) {
        check(GetTickCount() - start < 5000, "thread startup timeout");
        Sleep(0);
    }
    if (profile) {
        /* Like INIRACE, observe the lowest slot freed after startup.
         * Never close a guessed handle or use it to change the file. */
        file = open_file(GENERIC_READ, OPEN_EXISTING);
        check(CloseHandle(file), "release expected slot");
    }
    p->go = 1;
    while (!p->returned && GetTickCount() - start < 15000) {
        Sleep(0);
        if (GetFileSize(file, NULL) != end || position(file) != end)
            continue;
        if (SuspendThread(p->thread) != 0) {
            check(p->returned, "suspend writer");
            break;
        }
        if (!p->returned && GetFileSize(file, NULL) == end && position(file) == end) {
            if (!profile)
                check(p->put == CHUNK, "first published count");
            return;
        }
        check(ResumeThread(p->thread) == 1, "undo missed suspension");
    }
    if (p->returned && !p->ok)
        result("FAIL", "writer failed before intervention", 1);
    if (!p->returned && GetTickCount() - start >= 15000)
        result("FAIL", "writer timeout", 1);
    result("MISSED", i ? "second writer window" : "first writer window", 2);
}

static void join(struct worker *p, DWORD expected)
{
    DWORD exit_code;
    check(WaitForSingleObject(p->thread, 5000) == WAIT_OBJECT_0 &&
          GetExitCodeThread(p->thread, &exit_code) && exit_code == expected, "thread exit");
    Sleep(0);                       /* give KERNEL32 a chance to reap */
    check(CloseHandle(p->thread), "close thread");
}

static HANDLE duplicate(HANDLE h)
{
    HANDLE copy, self = GetCurrentProcess();
    check(DuplicateHandle(self, h, self, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS), "duplicate");
    return copy;
}

static void two_writers(void)
{
    HANDLE alias = duplicate(file);
    stop_after_chunk(0);
    stop_after_chunk(1);
    check(CloseHandle(file), "one close");
    HANDLE replacement = duplicate(alias);
    if (replacement != file)
        result("MISSED", "slot not reused", 2);
    for (unsigned i = 0; i < 2; ++i) {
        check(ResumeThread(w[i].thread) == 1, "resume");
        join(&w[i], 0);
        check(w[i].returned && !w[i].ok && w[i].error == ERROR_INVALID_HANDLE &&
              w[i].put == CHUNK, i ? "writer two" : "writer one");
    }
    check(position(replacement) == 2 * CHUNK && GetFileSize(alias, NULL) == 2 * CHUNK,
          "replacement changed");
    check(FlushFileBuffers(alias) && CloseHandle(replacement) && CloseHandle(alias), "close aliases");
    verify(2, 0);
}

static void terminate_writer(void)
{
    if (profile) {
        static const char tail[] = "[probe]\r\nkey=old\r\n";
        put(file, data[0], sizeof data[0]);
        put(file, tail, sizeof tail - 1);
        check(FlushFileBuffers(file) && CloseHandle(file), "seed INI");
    }
    stop_after_chunk(0);
    check(TerminateThread(w[0].thread, STOP_CODE), "terminate");
    join(&w[0], STOP_CODE);
    check(!w[0].returned, "unexpected completion");
    if (profile) {
        SetLastError(0);
        check(GetFileSize(file, NULL) == INVALID_FILE_SIZE &&
              GetLastError() == ERROR_INVALID_HANDLE, "private handle retained");
        verify(1, 0);             /* exclusive reopen proves the old writer is gone */
    } else {
        check(position(file) == CHUNK && GetFileSize(file, NULL) == CHUNK, "public handle lost");
        put(file, "!", 1);
        check(FlushFileBuffers(file) && CloseHandle(file), "close public file");
        verify(1, 1);
    }
}

static void reject(void)
{
    check(CloseHandle(file), "close empty file");
    HANDLE h = open_file(GENERIC_READ, OPEN_EXISTING);
    DWORD n = ~0u;
    SetLastError(0);
    BOOL ok = WriteFile(h, data[0], CHUNK, &n, NULL);
    check(!ok && GetLastError() == ERROR_ACCESS_DENIED && !n, "access denied count");
    check(!position(h) && !GetFileSize(h, NULL) && CloseHandle(h), "access denied position");
    verify(0, 0);
}

void WINAPI start(void)
{
    const char *s = GetCommandLineA();
    int quote = 0;
    while (*s && (quote || (*s != ' ' && *s != '\t'))) {
        if (*s == '"')
            quote = !quote;
        ++s;
    }
    while (*s == ' ' || *s == '\t')
        ++s;
    mode = "unknown";
    int two = !lstrcmpiA(s, "two"), denied = !lstrcmpiA(s, "reject");
    section = !lstrcmpiA(s, "section");
    profile = section || !lstrcmpiA(s, "key");
    check(two || denied || profile || !lstrcmpiA(s, "public"), "expected two/public/key/section/reject");
    mode = s;
    for (DWORD i = 0; i < sizeof data[0]; ++i) {
        data[0][i] = profile ? (i % 64 == 63 ? '\n' : ';') : 'A' + i / CHUNK;
        data[1][i] = 'K' + i / CHUNK;
    }
    file = open_file(GENERIC_WRITE, CREATE_NEW);
    if (two)
        two_writers();
    else if (denied)
        reject();
    else
        terminate_writer();
    SetLastError(0);
    result("PASS", "verified", 0);
}
