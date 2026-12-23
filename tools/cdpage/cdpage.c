/* CDPAGE.EXE - a big program started from a CD: what its start costs, and
 * what becomes of it when its disc goes or a sector of it cannot be read,
 * on Windows 98 and win98rw (docs/testing/win32.md, "Programs on a CD").
 *
 * Started without arguments (from C:, WIN.INI's run= or SHELL.INI) it starts
 * CDPAGE.EXE of the CD-ROM drive as a child for each test and says how long
 * that took and how much memory went. The child has 8 MiB of pages it
 * checks (mkpages.py). It asks for discs as CDSWAP does ("@CD eject" on
 * port E9h, tools/cdswap/cddrive.py --qemu); disc A must be the one with
 * CDPAGE.EXE.
 *
 * Tests, in C:\CDPAGE.ARG (none = T): T the start, a tenth of the pages,
 * all pages; E the disc is taken out while the child runs; W the same, but
 * it comes back while the child waits; B another disc is put in; S as E, but
 * a system call reads the page; R every page is read, unreadable ones are
 * counted; M a view of the program's own file on the CD holds the same as
 * its pages, and what a page of the view is once the disc is out. The log goes to port E9h and C:\CDPAGE.LOG.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

#define PAGES 2048
extern const unsigned char pages[];
__asm__(".section .pages,\"dr\"\n.balign 4096\n.globl _pages\n_pages:\n.incbin \"" PAGES_BIN "\"\n.text\n");

static char line[512];

static void note(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\CDPAGE.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        SetFilePointer(f, 0, NULL, FILE_END);
        WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(f, "\r\n", 2, &n, NULL);
        CloseHandle(f);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

#define NOTE(...) (wsprintfA(line, __VA_ARGS__), note(line))

static void disc(const char *cmd)
{
    NOTE("@CD %s", cmd);
    Sleep(6000);
}

static DWORD phys(void)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return m.dwAvailPhys / 1024;
}

/* A load that may fault: the handler goes on at "skip". */
static DWORD skip, code, faddr;

static int __cdecl on_fault(EXCEPTION_RECORD *r, void *frame, CONTEXT *c, void *disp)
{
    if (!skip || (r->ExceptionFlags & 6))
        return 1;                   /* continue search */
    code = r->ExceptionCode;
    faddr = r->NumberParameters > 1 ? (DWORD)r->ExceptionInformation[1] : 0;
    c->Eip = skip;
    return 0;                       /* continue execution */
}

static DWORD load(const void *p)
{
    DWORD v = ~0ul;
    code = 0;
    __asm__ volatile("movl $2f, %1\n\tmovl (%2), %0\n2:\tmovl $0, %1" : "+r"(v), "=m"(skip) : "r"(p) : "memory");
    return v;
}

/* page n: 0 right, 1 wrong, 2 a fault */
static int check(DWORD n)
{
    const DWORD *p = (const DWORD *)(pages + n * 4096);
    load(p + 2);
    if (code)
        return 2;
    for (DWORD o = 8; o < 4096; o += 4)
        if (p[o / 4] != (n << 12 | o))
            return 1;
    return ((DWORD (*)(void))p)() != n;
}

static void range(const char *what, DWORD first, DWORD step)
{
    DWORD c[3] = { 0, 0, 0 }, bad = ~0ul, m = phys(), t = GetTickCount();
    for (DWORD n = first; n < PAGES; n += step) {
        int k = check(n);
        c[k]++;
        if (k && bad == ~0ul)
            bad = n;
    }
    t = GetTickCount() - t;
    NOTE("  %s: %lu right, %lu wrong, %lu faults, first bad %ld, %lu ms, %ld KiB less free", what, c[0], c[1], c[2],
         (LONG)bad, t, (LONG)(m - phys()));
}

static void one(const char *what, DWORD n)
{
    DWORD t = GetTickCount();
    int k = check(n);
    t = GetTickCount() - t;
    NOTE("  %s: page %lu %s, exception %08lX at page %ld, %s", what, n, k == 2 ? "faults" : k ? "wrong" : "right", code,
         code ? (LONG)((faddr - (DWORD)pages) / 4096) : -1l, t > 1000 ? "waited" : "at once");
}

/* A view of the program's file: the pages are in it on a 512-byte boundary */
static void view(void)
{
    char exe[MAX_PATH];
    DWORD right = 0, m = phys(), t = GetTickCount();
    GetModuleFileNameA(NULL, exe, sizeof exe);
    HANDLE f = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size = GetFileSize(f, NULL);
    HANDLE h = CreateFileMappingA(f, NULL, PAGE_READONLY, 0, 0, NULL);
    const unsigned char *v = h ? MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (!v) {
        NOTE("  view: none, error %lu", GetLastError());
        return;
    }
    NOTE("  view of %lu bytes after %lu ms, %ld KiB less free", size, GetTickCount() - t, (LONG)(m - phys()));
    const unsigned char *p = v;
    while (p < v + 0x10000 && (*(const DWORD *)(p + 8) != 8 || *(const DWORD *)(p + 4096 + 8) != 4096 + 8))
        p += 512;
    for (DWORD n = 0; n < PAGES / 2; n++) {
        DWORD o = 0;
        while (o < 4096 && *(const DWORD *)(p + n * 4096 + o) == *(const DWORD *)(pages + n * 4096 + o))
            o += 4;
        right += o == 4096;
    }
    NOTE("  view: %lu pages of %d right, at %lXh", right, PAGES / 2, (DWORD)(p - v));
    disc("eject");
    t = GetTickCount();
    DWORD x = load(p + 1900 * 4096 + 8);
    NOTE("  view, disc out: %s, exception %08lX, %s", x == (1900 << 12 | 8) ? "right" : "not right", code,
         GetTickCount() - t > 1000 ? "waited" : "at once");
    disc("load A");
    x = load(p + 1900 * 4096 + 8);
    NOTE("  view, disc back: %s, exception %08lX", x == (1900 << 12 | 8) ? "right" : "not right", code);
    UnmapViewOfFile(v);
    CloseHandle(h);
    CloseHandle(f);
}

static void child(char test, DWORD t0, DWORD mem0)
{
    DWORD t = GetTickCount(), m = phys();
    EXCEPTION_REGISTRATION_RECORD *prev, reg;
    __asm__("movl %%fs:0, %0" : "=r"(prev));
    reg.Next = prev;
    reg.Handler = (void *)on_fault;
    __asm__ volatile("movl %0, %%fs:0" :: "r"(&reg) : "memory");
    NOTE("%c: started after %lu ms, %ld KiB less free", test, t - t0, (LONG)(mem0 - m));
    switch (test) {
    case 'T':
        range("a tenth", 5, 10);
        range("all", 0, 1);
        range("again", 0, 1);
        break;
    case 'R':
        range("all", 0, 1);
        range("again", 0, 1);
        break;
    case 'M':
        view();
        break;
    case 'E': case 'W': case 'B': case 'S':
        one("disc in", 100);
        one("disc in", 101);
        disc(test == 'B' ? "load B" : "eject");
        one("read before", 100);
        if (test == 'W')
            note("@CD later A");
        if (test == 'S') {
            DWORD n = 0;
            HANDLE f = CreateFileA("C:\\CDPAGE.TMP", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                   FILE_FLAG_DELETE_ON_CLOSE, NULL);
            SetLastError(0);
            BOOL ok = WriteFile(f, pages + 1000 * 4096, 4096, &n, NULL);
            NOTE("  WriteFile of page 1000: %s, %lu bytes, error %lu", ok ? "ok" : "fails", n, ok ? 0 : GetLastError());
            CloseHandle(f);
            SetLastError(0);
            int k = lstrlenA((const char *)pages + 1100 * 4096);
            NOTE("  lstrlen of page 1100: %d, error %lu", k, GetLastError());
        }
        one("not read before", 1000);
        one("once more", 1000);
        one("another", 1500);
        disc("load A");
        one("disc back", 1000);
        one("disc back", 1500);
        range("all", 0, 1);
        break;
    }
    __asm__ volatile("movl %0, %%fs:0" :: "r"(prev) : "memory");
}

static DWORD num(const char **s)
{
    DWORD v = 0;
    while (**s == ' ')
        ++*s;
    while (**s >= '0' && **s <= '9')
        v = v * 10 + (DWORD)(*(*s)++ - '0');
    return v;
}

void __stdcall start(void)
{
    const char *c = GetCommandLineA(), *a = NULL;
    for (; *c; c++)
        if (c[0] == '/' && c[1] == '!')
            a = c + 2;
    if (a) {
        char test = *a++;
        DWORD t0 = num(&a), m0 = num(&a);
        child(test, t0, m0);
        ExitProcess(7);
    }
    static char tests[32] = "T", cmd[MAX_PATH], exe[] = "D:\\CDPAGE.EXE";
    DWORD n = 0;
    HANDLE f = CreateFileA("C:\\CDPAGE.ARG", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        ReadFile(f, tests, sizeof tests - 1, &n, NULL);
        tests[n] = 0;
        CloseHandle(f);
    }
    while (exe[0] <= 'Z' && (GetDriveTypeA(exe) != DRIVE_CDROM && GetFileAttributesA(exe) == ~0ul))
        exe[0]++;
    Sleep(8000);                    /* the desktop comes to rest */
    NOTE("CDPAGE %s: %lu KiB free", exe, phys());
    for (char *t = tests; *t; t++) {
        static STARTUPINFOA si;
        static PROCESS_INFORMATION pi;
        if (*t < 'A' || *t > 'Z')
            continue;
        si.cb = sizeof si;
        wsprintfA(cmd, "%s /!%c %lu %lu", exe, *t, GetTickCount(), phys());
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            NOTE("%c: not started, error %lu", *t, GetLastError());
            continue;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD e = 0;
        GetExitCodeProcess(pi.hProcess, &e);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        NOTE("%c: ended with %lX", *t, e);
        disc("load A");
    }
    note("CDSWAP CDPAGE: done");
    ExitProcess(0);
}
