/* APIPROBE, group owner: how the names of events, mutexes, semaphores,
 * timers and mappings are compared and how long they may be; how many icons
 * there may be and what becomes of a program's icons when it ends.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static void pair(const char *what, const char *a, const char *b)
{
    const char *e;
    CLR;
    HANDLE h = CreateEventA(0, FALSE, FALSE, a);
    e = err();
    say("API names %s, first: %d %s", what, h != 0, e);
    CLR;
    HANDLE o = OpenEventA(EVENT_ALL_ACCESS, FALSE, b);
    e = err();
    say("API names %s, opened: %d %s", what, o != 0, e);
    CLR;
    HANDLE c = CreateEventA(0, FALSE, FALSE, b);
    e = err();
    say("API names %s, second: %d %s", what, c != 0, e);
    if (o)
        CloseHandle(o);
    if (c)
        CloseHandle(c);
    if (h)
        CloseHandle(h);
}

static void kinds(const char *what, const char *name)
{
    const char *e;
    HANDLE h;
#define ONE(kind, call) \
    do { \
        CLR; \
        h = call; \
        e = err(); \
        say("API names %s, " kind ": %d %s", what, h != 0, e); \
        if (h) \
            CloseHandle(h); \
    } while (0)
    ONE("CreateEvent", CreateEventA(0, FALSE, FALSE, name));
    ONE("CreateMutex", CreateMutexA(0, FALSE, name));
    ONE("CreateSemaphore", CreateSemaphoreA(0, 0, 1, name));
    ONE("CreateWaitableTimer", CreateWaitableTimerA(0, FALSE, name));
    ONE("CreateFileMapping", CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 0x1000, name));
    ONE("OpenEvent", OpenEventA(EVENT_ALL_ACCESS, FALSE, name));
    ONE("OpenMutex", OpenMutexA(MUTEX_ALL_ACCESS, FALSE, name));
    ONE("OpenSemaphore", OpenSemaphoreA(SEMAPHORE_ALL_ACCESS, FALSE, name));
    ONE("OpenWaitableTimer", OpenWaitableTimerA(TIMER_ALL_ACCESS, FALSE, name));
    ONE("OpenFileMapping", OpenFileMappingA(FILE_MAP_READ, FALSE, name));
}

/* a name of n characters, the last one its own */
static char *longer(char *d, int n, char last)
{
    memset(d, 'n', (size_t)n);
    d[n - 1] = last;
    d[n] = 0;
    return d;
}

static HICON plain(void)
{
    static BYTE and[128], xor[128];
    return CreateIcon(GetModuleHandleA(0), 32, 32, 1, 1, and, xor);
}

/* /ICONS: the first icon's handle goes back as the exit code */
void icons_child(void)
{
    HICON first = plain();
    for (int i = 0; i < 99; i++)
        plain();
    ExitProcess((UINT)first);
}

void owner(const char *me)
{
    static const WORD len[] = { 63, 64, 65, 128, 247, 248, 249, 258, 259, 260, 261, 300 };
    static HICON many[1000];
    static char a[400], b[400], what[40], line[MAX_PATH + 16];
    ICONINFO ii;
    const char *e;

    pair("the same", "Apiprobe name", "Apiprobe name");
    pair("other case", "Apiprobe name", "APIPROBE NAME");
    for (int i = 0; i < (int)(sizeof len / sizeof *len); i++) {
        wsprintfA(what, "length %u", len[i]);
        pair(what, longer(a, len[i], '1'), longer(b, len[i], '1'));
        wsprintfA(what, "length %u, other end", len[i]);
        pair(what, longer(a, len[i], '1'), longer(b, len[i], '2'));
    }
    kinds("no name", 0);
    kinds("empty", "");
    kinds("backslash", "apiprobe\\name");
    HANDLE h = CreateEventA(0, FALSE, FALSE, "apiprobe kind");
    kinds("an event's", "apiprobe kind");
    CloseHandle(h);
    h = CreateMutexA(0, FALSE, "apiprobe kind");
    kinds("a mutex's", "apiprobe kind");
    CloseHandle(h);
    h = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 0x1000, "apiprobe kind");
    kinds("a mapping's", "apiprobe kind");
    CloseHandle(h);

    HANDLE copy = 0;
    CLR;
    BOOL ok = DuplicateHandle((HANDLE)0x7777, GetCurrentThread(), GetCurrentProcess(), &copy, 0, FALSE,
                              DUPLICATE_SAME_ACCESS);
    e = err();
    say("API DuplicateHandle, no source process: %d %s", ok != 0, e);

    int n = 0;
    while (n < 1000 && (many[n] = plain()))
        n++;
    say("API icons at once: %d", n);
    while (n)
        DestroyIcon(many[--n]);
    int bad = 0;
    for (int k = 0; k < 6; k++) {
        PROCESS_INFORMATION pi;
        STARTUPINFOA si;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        wsprintfA(line, "\"%s\" /ICONS", me);
        if (!CreateProcessA(0, line, 0, 0, FALSE, 0, 0, 0, &si, &pi))
            break;
        DWORD code = 0;
        WaitForSingleObject(pi.hProcess, 20000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (!code)
            bad++;
        if (!k) {
            Sleep(500);
            memset(&ii, 0, sizeof ii);
            CLR;
            BOOL r = GetIconInfo((HICON)code, &ii);
            e = err();
            say("API icons of an ended program: %d %s", r != 0, e);
        }
    }
    say("API icons, programs without one: %d", bad);
}
