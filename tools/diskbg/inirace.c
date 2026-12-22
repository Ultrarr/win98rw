/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H02a/b, disposable win98rw guest only. The lowest free handle is reused
 * first here. Observe a real yield while reading or writing, then
 * replace the handle. No assumption about Windows' internal handles. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define CHUNK 32768u
#define BLOCKS 16u
#define SENTINEL 0x12345u
static const char file[] = "C:\\H02A.INI", other[] = "C:\\H02ALT.INI";
static const char value[] = "[probe]\r\nvalue=ok\r\n";
static const char wrong[] = "[probe]\r\nvalue=wrong\r\n";
static char pad[CHUNK];
static HANDLE slot, alias, replacement;
static volatile DWORD ready, start_io, stopped;
static DWORD seen;
static int same_file, recycle, fault, output;
static char payload[4 * CHUNK];

static void emit(const char *p)
{
    while (*p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p++));
}

static void check(BOOL ok, const char *what)
{
    if (!ok) {
        char line[100];
        wsprintfA(line, "INIRACE FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

static HANDLE open_read(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "open");
    return h;
}

static void create(const char *path, unsigned blocks, const char *tail)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(h != INVALID_HANDLE_VALUE, "create");
    DWORD n;
    while (blocks--)
        check(WriteFile(h, pad, CHUNK, &n, NULL) && n == CHUNK, "pad");
    DWORD len = lstrlenA(tail);
    check(WriteFile(h, tail, len, &n, NULL) && n == len, "tail");
    check(FlushFileBuffers(h) && CloseHandle(h), "flush");
}

static DWORD WINAPI peer(void *arg)
{
    (void)arg;
    ready = 1;
    while (!start_io)
        Sleep(0);
    while (!stopped) {
        DWORD size = GetFileSize(slot, NULL);
        /* Output opens the file with CREATE_ALWAYS after reading the
         * old INI. Wait until the first complete write is visible. */
        int partial = size && size < 4 * CHUNK && size % CHUNK == 0;
        if (output ? !partial : size != BLOCKS * CHUNK + sizeof value - 1) {
            Sleep(0);
            continue;
        }
        HANDLE self = GetCurrentProcess();
        if (!recycle)
            check(DuplicateHandle(self, slot, self, &alias, 0, FALSE, DUPLICATE_SAME_ACCESS), "alias");
        seen = SetFilePointer(slot, 0, NULL, FILE_CURRENT);
        check(seen < BLOCKS * CHUNK && seen % CHUNK == 0, "initial position");
        if (output)
            check(seen == size, "output offset");
        if (fault)
            return 0;               /* observe the injected error through the alias */
        check(CloseHandle(slot), "close original");
        if (same_file)
            check(DuplicateHandle(self, alias, self, &replacement, 0, FALSE, DUPLICATE_SAME_ACCESS),
                  "duplicate back into slot");
        else if (output) {
            replacement = CreateFileA(other, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            check(replacement != INVALID_HANDLE_VALUE, "open replacement");
        } else
            replacement = open_read(other);
        check(replacement == slot, "reuse");
        return 0;
    }
    return 1;
}

void WINAPI start(void)
{
    const char *p = GetCommandLineA();
    while (*p && *p != ' ' && *p != '\t')
        p++;
    while (*p == ' ' || *p == '\t')
        p++;
    int direct = !lstrcmpiA(p, "direct"), back = !lstrcmpiA(p, "back");
    int outkey = !lstrcmpiA(p, "outkey"), outsec = !lstrcmpiA(p, "outsec");
    same_file = back || !lstrcmpiA(p, "same");
    output = direct || back || outkey || outsec;
    int key = outkey || !lstrcmpiA(p, "write"), section = outsec || !lstrcmpiA(p, "section");
    fault = !lstrcmpiA(p, "fault");
    recycle = (!output && (key || section)) || !lstrcmpiA(p, "recycle");
    check(!*p || same_file || recycle || fault || output, "unknown mode");
    for (unsigned i = 0; i < CHUNK; i++)
        pad[i] = '\n';
    if (direct || back)
        for (unsigned i = 0; i < sizeof payload; i++)
            payload[i] = 'A' + i / CHUNK;
    else
        create(file, BLOCKS, value);
    create(other, 0, wrong);
    create("C:\\H02PAD.TMP", 64, "\n");
    HANDLE t = CreateThread(NULL, 0, peer, NULL, 0, NULL);
    check(t != NULL, "thread");
    while (!ready)
        Sleep(1);
    slot = open_read(other);
    check(CloseHandle(slot), "release slot");
    char buf[24] = "", line[160];
    if (direct || back) {
        HANDLE h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        check(h == slot, "open direct");
    }
    SetLastError(SENTINEL);
    start_io = 1;
    DWORD n, put = 0;
    if (direct || back)
        n = WriteFile(slot, payload, sizeof payload, &put, NULL);
    else if (key)
        n = WritePrivateProfileStringA("probe", "value", "changed", file);
    else if (section)
        n = WritePrivateProfileSectionA("probe", "value=changed\0", file);
    else
        n = GetPrivateProfileStringA("probe", "value", "missing", buf, sizeof buf, file);
    DWORD err = GetLastError();
    stopped = 1;
    check(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0 &&
          (fault ? alias != NULL : replacement == slot), "no overlap");
    DWORD pos = recycle ? INVALID_SET_FILE_POINTER : SetFilePointer(alias, 0, NULL, FILE_CURRENT);
    DWORD alt = fault ? INVALID_SET_FILE_POINTER : SetFilePointer(replacement, 0, NULL, FILE_CURRENT);
    wsprintfA(line, "INIRACE seen=%lu pos=%lu alt=%lu result=%s count=%lu error=%lu\r\n",
              seen, pos, alt, buf, n, err);
    emit(line);
    if (output) {
        wsprintfA(line, "INIRACE output put=%lu size=%lu\r\n", put, GetFileSize(alias, NULL));
        emit(line);
        check(!n && err == ERROR_INVALID_HANDLE, "write after close");
        check(pos == seen && GetFileSize(alias, NULL) == seen, "original changed");
        check(alt == (back ? seen : 0), "replacement offset");
        if (direct || back)
            check(put == seen, "prefix count");
        check(CloseHandle(replacement) && CloseHandle(alias) && CloseHandle(t), "cleanup");
        HANDLE h = open_read(other);
        DWORD got;
        check(ReadFile(h, buf, sizeof buf, &got, NULL) && got == sizeof wrong - 1 &&
              !lstrcmpA(buf, wrong) && CloseHandle(h), "replacement bytes");
        emit("INIRACE done\r\n");
        ExitProcess(0);
    }
    if (key || section)
        check(!n && err == ERROR_INVALID_HANDLE, "rewrite after read failure");
    else
        check(n == 7 && !lstrcmpA(buf, "missing") && err == SENTINEL, "default");
    if (fault) {
        check(pos == CHUNK + 511, "committed prefix");
        check(CloseHandle(alias) && CloseHandle(t), "fault cleanup");
        emit("INIRACE done\r\n");
        ExitProcess(0);
    }
    check(alt != INVALID_SET_FILE_POINTER && alt == (same_file ? pos : 0), "replacement touched");
    if (!recycle)
        check(pos == seen, "original offset");
    check(CloseHandle(replacement) && (!alias || CloseHandle(alias)) && CloseHandle(t), "cleanup");
    HANDLE h = open_read(file);
    check(GetFileSize(h, NULL) == BLOCKS * CHUNK + sizeof value - 1 && CloseHandle(h), "file size");
    n = GetPrivateProfileStringA("probe", "value", "missing", buf, sizeof buf, file);
    check(n == 2 && !lstrcmpA(buf, "ok"), "reread");
    emit("INIRACE done\r\n");
    ExitProcess(0);
}
