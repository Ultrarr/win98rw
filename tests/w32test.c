/* W32TEST.EXE - a Win32 console program for win98rw's KERNEL32.DLL:
 * console output, command line, heap, VirtualAlloc, files, modules and
 * GetProcAddress, environment, version, time, processes, threads and
 * synchronisation, structured exceptions. Built with -nostdlib so it
 * imports only KERNEL32. Prints "W32TEST: PASS"; the exit code is the
 * number of the failed check, 0 = pass. With /T the output also goes to
 * the QEMU debug console (port E9h). /CPU prints and checks CPU info only.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <tlhelp32.h>
#include <cpuid.h>
#define TEST "W32TEST"
#include "lib/say.h"

static volatile int marker;     /* each process has its own copy */

static void cpu_test(int report)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    BOOL cx8 = IsProcessorFeaturePresent(PF_COMPARE_EXCHANGE_DOUBLE);
    BOOL mmx = IsProcessorFeaturePresent(PF_MMX_INSTRUCTIONS_AVAILABLE);
    BOOL tsc = IsProcessorFeaturePresent(PF_RDTSC_INSTRUCTION_AVAILABLE);
    if (report) {
        say("W32TEST: x86 family "); say_num(si.wProcessorLevel, 1);
        if (si.wProcessorLevel >= 5) {
            say(" model "); say_num(si.wProcessorRevision >> 8, 1);
            say(" stepping "); say_num(si.wProcessorRevision & 255, 1);
        }
        say("  CX8="); say_num(cx8, 1);
        say(" MMX="); say_num(mmx, 1);
        say(" TSC="); say_num(tsc, 1);
        say("\r\n");
    }
    /* Read the CPU independently of the loader. The GCC helper checks
     * EFLAGS.ID before issuing CPUID on 32-bit x86. */
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d))
        a = d = 0;
    unsigned family = a ? (a >> 8) & 15 : 4;
    if (family == 15)
        family += (a >> 20) & 255;
    if (si.wProcessorArchitecture != PROCESSOR_ARCHITECTURE_INTEL || si.wProcessorLevel != family ||
        si.dwProcessorType != (family == 4 ? PROCESSOR_INTEL_486 : PROCESSOR_INTEL_PENTIUM))
        fail(123, "GetSystemInfo processor family");
    if (family >= 5 && ((si.wProcessorRevision & 255) != (a & 15) ||
        ((si.wProcessorRevision >> 8) & 15) != ((a >> 4) & 15)))
        fail(124, "GetSystemInfo processor revision");
    if (!!cx8 != !!(d & bit_CMPXCHG8B) || !!mmx != !!(d & bit_MMX) || !!tsc != !!(d & 16) ||
        !!IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE) != ((d & (bit_FXSAVE | bit_SSE)) == (bit_FXSAVE | bit_SSE)) ||
        IsProcessorFeaturePresent(~0u))
        fail(125, "IsProcessorFeaturePresent");
}

/* A pointer alone does not identify a live block of the supplied heap.
 * Keep both heaps alive across the checks and force a second arena. */
static void heap_test(void)
{
    HANDLE h = HeapCreate(0, 0, 0), other = GetProcessHeap();
    if (!h || !HeapValidate(h, 0, NULL))
        fail(111, "validate empty heap");
    char *a = HeapAlloc(h, 0, 48), *b = HeapAlloc(h, 0, 100000);
    char *large = HeapAlloc(h, 0, 0x100000);
    if (!a || !b || !large || !HeapValidate(h, 0, a) || !HeapValidate(h, 0, large) ||
        !HeapValidate(h, 0, NULL))
        fail(112, "validate live blocks across arenas");
    a[0] = 42;
    if (HeapValidate(other, 0, a) || HeapValidate(h, 0, a + 16) ||
        HeapSize(other, 0, a) != (SIZE_T)-1 || HeapFree(other, 0, a) ||
        HeapReAlloc(other, 0, a, 32) || HeapSize(h, 0, a) != 48 || a[0] != 42)
        fail(113, "heap ownership");
    if (!HeapFree(h, 0, b) || HeapValidate(h, 0, b) || HeapFree(h, 0, b) ||
        HeapReAlloc(h, 0, b, 16) || HeapSize(h, 0, b) != (SIZE_T)-1)
        fail(114, "freed heap block");
    if (!HeapFree(h, 0, a) || !HeapFree(h, 0, large) || !HeapValidate(h, 0, NULL) ||
        HeapValidate(h, 0, b))
        fail(115, "heap after coalescing");
    a = HeapAlloc(h, HEAP_ZERO_MEMORY, 200000);
    if (!a || a[199999] || !HeapValidate(h, 0, a) || !HeapFree(h, 0, a) ||
        !HeapValidate(h, 0, NULL) || !HeapDestroy(h))
        fail(116, "reuse and destroy validated heap");

    HANDLE (WINAPI *shared)(void) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SharedHeap");
    if (shared) {
        h = shared();
        a = HeapAlloc(h, 0, 32);
        if (!a || !HeapValidate(h, 0, a) || HeapValidate(other, 0, a) ||
            HeapFree(other, 0, a) || !HeapFree(h, 0, a) || !HeapValidate(h, 0, NULL))
            fail(117, "shared heap integrity");
    }
}

/* HEAP_ZERO_MEMORY: an arena made for the block, memory a program wrote,
 * the part a block grows by, in place and moved, and the calls that move
 * a block over itself */
static int all_are(const BYTE *p, DWORD from, DWORD to, BYTE v)
{
    while (from < to && p[from] == v)
        from++;
    return from == to;
}
static void heap_zero_test(void)
{
    enum { BIG = 0x200000, PART = 0x30000 };
    HANDLE h = HeapCreate(0, 0, 0);
    BYTE *a = HeapAlloc(h, HEAP_ZERO_MEMORY, BIG), *b;
    if (!a || !all_are(a, 0, BIG, 0))
        fail(151, "a new arena's block is zero");
    memset(a, 0xA5, BIG);
    HeapFree(h, 0, a);
    a = HeapAlloc(h, HEAP_ZERO_MEMORY, PART + 5);
    if (!a || !all_are(a, 0, PART + 5, 0))
        fail(151, "a used block is zero");
    memset(a, 0x5A, PART + 5);
    b = HeapAlloc(h, HEAP_ZERO_MEMORY, 100);        /* a cannot grow where it is */
    a = HeapReAlloc(h, HEAP_ZERO_MEMORY, a, 2 * PART);
    if (!a || !b || !all_are(b, 0, 100, 0) || !all_are(a, 0, PART + 5, 0x5A) || !all_are(a, PART + 5, 2 * PART, 0))
        fail(151, "a block that grew is zero behind the old end");
    a = HeapReAlloc(h, 0, a, 50);
    a = HeapReAlloc(h, HEAP_ZERO_MEMORY, a, 5000);
    if (!a || !all_are(a, 0, 50, 0x5A) || !all_are(a, 50, 5000, 0) || !HeapValidate(h, 0, NULL))
        fail(151, "a block that shrank and grew");
    /* up over itself by less and more than the parts it is moved in */
    void (WINAPI *move)(void *, const void *, SIZE_T) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "RtlMoveMemory");
    static const DWORD ways[] = { 1, 3, 4, 63, 64, 67, 1000, 4999, 5000 };
    for (DWORD k = 0; k < sizeof ways / sizeof *ways; k++) {
        DWORD way = ways[k];
        BYTE *m = HeapAlloc(h, 0, 10000);
        for (DWORD i = 0; i < 5000; i++)
            m[i] = (BYTE)(i * 7 + i / 256);
        move(m + way, m, 5000);
        for (DWORD i = 0; i < 5000; i++)
            if (m[way + i] != (BYTE)(i * 7 + i / 256))
                fail(151, "RtlMoveMemory up over itself");
        HeapFree(h, 0, m);
    }
    HeapDestroy(h);
}

/* Check the allocator's private padding without reading outside the
 * requested range. Grow in place before inspecting the extra word. */
static void heap_padding_test(void)
{
    HANDLE h = HeapCreate(0, 0, 0);
    DWORD n = 0x28c0;
    DWORD *p = h ? HeapAlloc(h, 0, n) : NULL;
    void *q = p ? HeapAlloc(h, 0, 0x3630) : NULL;
    if (!q || HeapSize(h, 0, p) != n)
        fail(149, "adjacent heap allocations");
    p[n / 4 - 1] = 42;
    for (int i = 0; i < 2; i++) {
        if (HeapReAlloc(h, HEAP_REALLOC_IN_PLACE_ONLY, p, n + 4) != p ||
            HeapSize(h, 0, p) != n + 4 || p[n / 4 - 1] != 42 ||
            (p[n / 4] && p[n / 4] != 0xfdfdfdfd))  /* heapcheck fills the pad */
            fail(149, "heap padding after in-place growth");
        p[n / 4] = 1;
        if (HeapReAlloc(h, HEAP_REALLOC_IN_PLACE_ONLY, p, n) != p ||
            HeapSize(h, 0, p) != n || !HeapValidate(h, 0, q))
            fail(149, "heap padding after shrink");
    }
    if (!HeapFree(h, 0, p) || !HeapFree(h, 0, q) || !HeapValidate(h, 0, NULL) || !HeapDestroy(h))
        fail(149, "heap padding after free");
}

/* Blocks of many sizes come and go in two arenas: they never overlap, the
 * layout and the starts of the searches stay right, and all of it is one
 * free block again in the end. */
#define MIX 300
static void heap_mix_test(void)
{
    static BYTE *p[MIX];
    static DWORD size[MIX];
    HANDLE h = HeapCreate(0, 0, 0);
    DWORD seed = 1;
    void *big = h ? HeapAlloc(h, 0, 0x100000) : NULL;
    if (!big)
        fail(156, "mixed heap");
    for (int i = 0; i < 12000; i++) {
        seed = seed * 1103515245u + 12345;
        DWORD k = (seed >> 16) % MIX, n = (seed >> 8) & ((16u << (seed >> 28) % 9) - 1);
        if (i == 6000 && !HeapFree(h, 0, big))
            fail(156, "the large block of a mixed heap");
        if (p[k]) {
            for (DWORD j = 0; j < size[k]; j++)
                if (p[k][j] != (BYTE)k)
                    fail(156, "a heap block was written over");
            if (!HeapFree(h, 0, p[k]))
                fail(156, "free in a mixed heap");
            p[k] = NULL;
        } else {
            if (!(p[k] = HeapAlloc(h, 0, n)))
                fail(156, "allocate in a mixed heap");
            size[k] = n;
            for (volatile BYTE *q = p[k]; q < p[k] + n; q++)
                *q = (BYTE)k;
        }
        if (i % 50 == 0 && !HeapValidate(h, 0, NULL))
            fail(156, "layout of a mixed heap");
    }
    for (int k = 0; k < MIX; k++)
        if (p[k] && !HeapFree(h, 0, p[k]))
            fail(156, "empty a mixed heap");
    if (!HeapValidate(h, 0, NULL) || !HeapDestroy(h))
        fail(156, "destroy a mixed heap");
}

/* HeapAlloc takes the first block that fits, however many are in use before
 * it (all in one arena here). Programs that use a block they have freed
 * count on its address. */
static void heap_first_fit_test(void)
{
    static BYTE *p[4000];
    HANDLE h = HeapCreate(0, 0, 0);
    for (int i = 0; i < 4000; i++)
        if (!h || !(p[i] = HeapAlloc(h, 0, 40 + i % 3 * 100)))
            fail(156, "a heap of many blocks");
    for (int i = 3900; i > 0; i -= 700) {      /* the last hole made is the first one */
        BYTE *was = p[i];
        DWORD n = 40 + i % 3 * 100;
        if (!HeapFree(h, 0, was) || !HeapFree(h, 0, p[i + 90]) || !HeapValidate(h, 0, NULL) ||
            HeapAlloc(h, 0, n) != was || HeapAlloc(h, 0, n) != p[i + 90] || !HeapValidate(h, 0, NULL))
            fail(156, "HeapAlloc passed the first block that fits");
    }
    if (!HeapDestroy(h))
        fail(156, "destroy a heap of many blocks");
}

static void delete_on_close_test(void)
{
    HANDLE me = GetCurrentProcess(), copy, last;
    const char *path = "W32DEL.TMP";
    HANDLE first = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                               FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (first == INVALID_HANDLE_VALUE ||
        !DuplicateHandle(me, first, me, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS) ||
        !CloseHandle(first) || GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
        fail(118, "delete-on-close must wait for duplicate");
    /* Reuse the first handle slot and duplicate the remaining copy. */
    HANDLE second = CreateFileA("W32DEL2.TMP", GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (second == INVALID_HANDLE_VALUE ||
        !DuplicateHandle(me, copy, me, &last, 0, FALSE, DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE) ||
        !CloseHandle(second) || GetFileAttributesA("W32DEL2.TMP") != INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
        fail(119, "independent temporary handles");
    if (!CloseHandle(last) || GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
        fail(120, "last duplicate deletes file");
}

/* ------------------------------------------------------------ threads */

static DWORD tls_slot;
static volatile LONG counter, spins, stop;
static HANDLE ev_go, ev_done, mtx;
static CRITICAL_SECTION cs;

static WORD fpu_control(void)
{
    WORD cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw;
}

static void fpu_set(WORD cw)
{
    __asm__ volatile("fldcw %0" :: "m"(cw));
}

static DWORD WINAPI th_fpu(LPVOID p)
{
    WORD initial = fpu_control();
    WORD up = (initial & ~0x0C00) | 0x0800;
    fpu_set(up);
    SetEvent(ev_done);
    if (WaitForSingleObject(ev_go, 5000) != WAIT_OBJECT_0)
        return 1;
    /* a new thread starts with 27Fh, as on Windows 98 */
    return initial != 0x27F || fpu_control() != up;
}

/* Keep distinct x87 rounding modes across a handoff in each direction. */
static void fpu_threads(void)
{
    DWORD status = 0x0E00;              /* DPMI coprocessor status */
    __asm__ volatile("int $0x31" : "+a"(status) :: "cc", "memory");
    if (!(status & 4))
        return;
    WORD old = fpu_control(), down = (old & ~0x0C00) | 0x0400;
    fpu_set(down);
    ev_go = CreateEventA(NULL, FALSE, FALSE, NULL);
    ev_done = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE h = CreateThread(NULL, 0, th_fpu, NULL, 0, NULL);
    DWORD code;
    if (!h || WaitForSingleObject(ev_done, 5000) != WAIT_OBJECT_0 || fpu_control() != down)
        fail(109, "main thread x87 control word");
    SetEvent(ev_go);
    if (WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) ||
        code || fpu_control() != down)
        fail(110, "separate x87 control words across thread switches, 27Fh in a new thread");
    fpu_set(old);
    CloseHandle(h);
    CloseHandle(ev_go);
    CloseHandle(ev_done);
    say("W32TEST: x87 thread contexts OK\r\n");
}

/* The linker publishes _tls_used as the executable's PE TLS directory.
 * The second DWORD follows the template and starts zero in each thread. */
static const DWORD tls_initial = 0x12345678;
static DWORD tls_index = TLS_OUT_OF_INDEXES;
static const DWORD tls_no_callbacks;
const IMAGE_TLS_DIRECTORY32 _tls_used = {
    (DWORD)&tls_initial, (DWORD)(&tls_initial + 1), (DWORD)&tls_index,
    (DWORD)&tls_no_callbacks, sizeof(DWORD), 0
};

static DWORD *image_tls(void)
{
    DWORD **slots;
    __asm__ volatile("movl %%fs:0x2c, %0" : "=r"(slots));
    return slots && tls_index != TLS_OUT_OF_INDEXES ? slots[tls_index] : NULL;
}

static DWORD WINAPI th_basic(LPVOID p)
{
    DWORD *data = image_tls();
    if (!data || data[0] != tls_initial || data[1])
        return 3;
    data[1] = 99;
    if (TlsGetValue(tls_slot) != NULL)
        return 1;                   /* a new thread's slots start empty */
    TlsSetValue(tls_slot, (LPVOID)0x5678);
    Sleep(1);
    if (TlsGetValue(tls_slot) != (LPVOID)0x5678)
        return 2;
    return (DWORD)p + 1;
}

static DWORD WINAPI th_event(LPVOID p)
{
    if (WaitForSingleObject(ev_go, 5000) != WAIT_OBJECT_0)
        return 1;
    SetEvent(ev_done);
    return 0;
}

static DWORD WINAPI th_locked(LPVOID p)
{
    for (int i = 0; i < 200; i++) {
        if (p) {
            WaitForSingleObject(mtx, INFINITE);
        } else
            EnterCriticalSection(&cs);
        LONG v = counter;
        if (!(i & 7))
            Sleep(0);               /* another thread runs while we hold it */
        counter = v + 1;
        if (p)
            ReleaseMutex(mtx);
        else
            LeaveCriticalSection(&cs);
    }
    return 0;
}

static DWORD WINAPI th_busy(LPVOID p)
{
    while (!stop)                   /* no calls: only the timer takes the CPU */
        spins++;
    return 5;
}

static volatile LONG prio_spins[2];

static DWORD WINAPI th_prio(LPVOID p)
{
    while (!stop)                   /* busy: only priority decides who runs */
        prio_spins[(int)p]++;
    return 0;
}

static DWORD WINAPI th_exit(LPVOID p)
{
    ExitThread(7);
    return 0;
}

/* where SetThreadContext sends a suspended thread (fail 101) */
static volatile int redirected;
static void th_redirected(void)
{
    redirected = 1;
    ExitThread(9);
}

static void clear(void *p, unsigned n)
{
    volatile char *b = p;
    while (n--)
        *b++ = 0;
}

static void context_test(void)
{
    DWORD code = 0;
    HANDLE h = CreateThread(NULL, 0, th_exit, NULL, CREATE_SUSPENDED, NULL);
    CONTEXT c;
    clear(&c, sizeof c);
    c.ContextFlags = CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS;
    if (!h || !GetThreadContext(h, &c) || !c.Esp || !c.Eip || c.Dr7)
        fail(101, "GetThreadContext of a suspended thread");
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_DEBUG_REGISTERS;
    c.Eip = (DWORD)th_redirected;
    c.Esp = (c.Esp - 64) & ~15u;
    c.Dr0 = 0x1234;
    if (!SetThreadContext(h, &c))
        fail(101, "SetThreadContext of a suspended thread");
    clear(&c, sizeof c);
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(h, &c) || c.Eip != (DWORD)th_redirected || c.Dr0 != 0x1234)
        fail(101, "GetThreadContext gives what SetThreadContext set");
    ResumeThread(h);
    if (WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) || code != 9 || !redirected)
        fail(101, "a thread goes on where SetThreadContext put it");
    CloseHandle(h);
    /* the caller's own: segment registers and its debug registers (none) */
    clear(&c, sizeof c);
    c.ContextFlags = CONTEXT_SEGMENTS | CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(GetCurrentThread(), &c) || !c.SegFs || c.Dr7)
        fail(101, "GetThreadContext of the calling thread");
}

/* KERNEL32 called with FS = the flat data selector, as the USE32 code of
 * ATI's Radeon display driver calls it (through ATI2CQAG.DLL): the
 * thread is still found, as on Windows 98 */
static void flat_fs_test(void)
{
    DWORD id = GetCurrentThreadId(), got = 0, err = 0;
    unsigned short fs = 0;
    __asm__ volatile("movw %%fs, %0" : "=r"(fs));
    SetLastError(1234);
    __asm__ volatile("movw %%ds, %%ax\n\t"
                     "movw %%ax, %%fs" ::: "eax");
    got = GetCurrentThreadId();
    err = GetLastError();
    SetLastError(5678);
    __asm__ volatile("movw %0, %%fs" :: "r"(fs));
    if (got != id || err != 1234 || GetLastError() != 5678)
        fail(143, "KERNEL32 with FS = the flat data selector");
}

static void threads_test(void)
{
    DWORD id = 0, code = 0;
    DWORD *data = image_tls();
    if (!data || data[0] != tls_initial || data[1])
        fail(147, "initial executable TLS template");
    data[1] = 42;
    tls_slot = TlsAlloc();
    TlsSetValue(tls_slot, (LPVOID)0x1111);
    HANDLE h = CreateThread(NULL, 0, th_basic, (LPVOID)40, 0, &id);
    if (!h || !id || id == GetCurrentThreadId())
        fail(29, "CreateThread");
    if (WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) || code != 41)
        fail(30, "a thread's exit code (1, 2: TlsAlloc, 3: executable TLS)");
    if (image_tls() != data || data[1] != 42)
        fail(147, "separate executable TLS in each thread");
    if (TlsGetValue(tls_slot) != (LPVOID)0x1111)
        fail(31, "TLS of another thread");
    CloseHandle(h);

    /* events: the thread waits for one and sets another */
    ev_go = CreateEventA(NULL, FALSE, FALSE, NULL);
    ev_done = CreateEventA(NULL, TRUE, FALSE, NULL);
    h = CreateThread(NULL, 0, th_event, NULL, 0, NULL);
    if (WaitForSingleObject(ev_done, 20) != WAIT_TIMEOUT)
        fail(32, "an event that is not set");
    SetEvent(ev_go);
    if (WaitForSingleObject(ev_done, 5000) != WAIT_OBJECT_0 || WaitForSingleObject(ev_done, 0) != WAIT_OBJECT_0)
        fail(33, "SetEvent");
    if (WaitForSingleObject(ev_go, 0) != WAIT_TIMEOUT)
        fail(34, "an auto-reset event stays set");
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    CloseHandle(ev_go);
    CloseHandle(ev_done);

    /* a mutex and a critical section: two threads count together */
    mtx = CreateMutexA(NULL, FALSE, NULL);
    InitializeCriticalSection(&cs);
    for (int m = 0; m < 2; m++) {
        counter = 0;
        HANDLE t[2];
        for (int i = 0; i < 2; i++)
            t[i] = CreateThread(NULL, 0, th_locked, (LPVOID)m, 0, NULL);
        if (WaitForMultipleObjects(2, t, TRUE, 10000) > WAIT_OBJECT_0 + 1 || counter != 400)
            fail(35 + m, m ? "mutex" : "critical section");
        CloseHandle(t[0]);
        CloseHandle(t[1]);
    }
    DeleteCriticalSection(&cs);
    CloseHandle(mtx);

    /* a semaphore counts */
    HANDLE sem = CreateSemaphoreA(NULL, 0, 2, NULL);
    LONG prev = -1;
    if (!ReleaseSemaphore(sem, 2, &prev) || prev != 0 || ReleaseSemaphore(sem, 1, NULL) ||
        WaitForSingleObject(sem, 0) != WAIT_OBJECT_0 || WaitForSingleObject(sem, 0) != WAIT_OBJECT_0 ||
        WaitForSingleObject(sem, 0) != WAIT_TIMEOUT)
        fail(37, "semaphore");
    CloseHandle(sem);

    /* a thread that never calls anything gives the CPU back on the timer */
    h = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    Sleep(60);
    stop = 1;
    if (!spins || WaitForSingleObject(h, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(h, &code) || code != 5)
        fail(38, "preemption of a busy thread");
    CloseHandle(h);

    /* CREATE_SUSPENDED, ResumeThread, ExitThread */
    spins = 0;
    stop = 0;
    h = CreateThread(NULL, 0, th_busy, NULL, CREATE_SUSPENDED, NULL);
    Sleep(30);
    if (spins)
        fail(39, "a suspended thread ran");
    ResumeThread(h);
    Sleep(30);
    stop = 1;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    h = CreateThread(NULL, 0, th_exit, NULL, 0, NULL);
    HANDLE two[2] = { h, CreateEventA(NULL, TRUE, FALSE, NULL) };
    if (!spins || WaitForMultipleObjects(2, two, FALSE, 5000) != WAIT_OBJECT_0 ||
        !GetExitCodeThread(h, &code) || code != 7)
        fail(40, "ResumeThread, ExitThread");
    CloseHandle(two[0]);
    CloseHandle(two[1]);

    /* priorities: of two busy threads the higher one gets the CPU; the main
       thread, time critical, still wakes from its Sleep */
    if (GetThreadPriority(GetCurrentThread()) != THREAD_PRIORITY_NORMAL ||
        GetPriorityClass(GetCurrentProcess()) != NORMAL_PRIORITY_CLASS ||
        SetThreadPriority(GetCurrentThread(), 7) || GetLastError() != ERROR_INVALID_PARAMETER ||
        SetPriorityClass(GetCurrentProcess(), 0x12345) ||
        !SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS) ||
        GetPriorityClass(GetCurrentProcess()) != HIGH_PRIORITY_CLASS ||
        !SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS))
        fail(80, "Get/SetThreadPriority, Get/SetPriorityClass");
    stop = 0;
    HANDLE pt[2];
    for (int i = 0; i < 2; i++)
        pt[i] = CreateThread(NULL, 0, th_prio, (LPVOID)i, CREATE_SUSPENDED, NULL);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    SetThreadPriority(pt[0], THREAD_PRIORITY_ABOVE_NORMAL);
    SetThreadPriority(pt[1], THREAD_PRIORITY_BELOW_NORMAL);
    ResumeThread(pt[0]);
    ResumeThread(pt[1]);
    Sleep(300);
    stop = 1;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    WaitForMultipleObjects(2, pt, TRUE, 5000);
    if (GetThreadPriority(pt[0]) != THREAD_PRIORITY_ABOVE_NORMAL || !prio_spins[0] ||
        prio_spins[1] > prio_spins[0] / 3)
        fail(81, "a higher priority thread runs first");
    CloseHandle(pt[0]);
    CloseHandle(pt[1]);

    LONG v = 5;
    if (InterlockedIncrement(&v) != 6 || InterlockedExchange(&v, 9) != 6 ||
        InterlockedCompareExchange(&v, 3, 9) != 9 || v != 3 || InterlockedExchangeAdd(&v, 4) != 3 || v != 7)
        fail(41, "Interlocked calls");
}

/* ---------------------------------------------------------------- SEH */

/* guarded(body, arg, handler): runs body(arg) under a frame on the FS:[0]
 * chain, as a compiler's __try does. 0: body returned; 1: the handler
 * took the exception (catch_it) and the frame's code went on at its
 * resume address. The frame: next, handler, ESP, EBP, resume address. */
struct frame { struct frame *next; void *handler; DWORD esp, ebp, resume; };
int guarded(void (*body)(void *), void *arg, void *handler);
__asm__(".text\n"
        ".globl _guarded\n"
        "_guarded:\n\t"
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "pushl %ebx\n\t"
        "pushl %esi\n\t"
        "pushl %edi\n\t"
        "subl $20, %esp\n\t"
        "movl %fs:0, %eax\n\t"
        "movl %eax, 0(%esp)\n\t"
        "movl 16(%ebp), %eax\n\t"
        "movl %eax, 4(%esp)\n\t"
        "movl %esp, 8(%esp)\n\t"
        "movl %ebp, 12(%esp)\n\t"
        "movl $1f, 16(%esp)\n\t"
        "movl %esp, %fs:0\n\t"
        "pushl 12(%ebp)\n\t"
        "call *8(%ebp)\n\t"
        "addl $4, %esp\n\t"
        "xorl %eax, %eax\n\t"
        "jmp 2f\n"
        "1:\n\t"
        "movl $1, %eax\n"
        "2:\n\t"
        "movl 0(%esp), %ecx\n\t"
        "movl %ecx, %fs:0\n\t"
        "addl $20, %esp\n\t"
        "popl %edi\n\t"
        "popl %esi\n\t"
        "popl %ebx\n\t"
        "popl %ebp\n\t"
        "ret");

static EXCEPTION_RECORD seen;
static int inner_calls, inner_unwound;
static volatile DWORD after;

/* takes every exception: unwinds the newer frames, goes on at its frame */
static EXCEPTION_DISPOSITION __cdecl catch_it(EXCEPTION_RECORD *r, void *frame, CONTEXT *c, void *dc)
{
    if (r->ExceptionFlags & 6)
        return ExceptionContinueSearch;     /* an unwind passing by */
    seen = *r;
    RtlUnwind(frame, NULL, r, 0);
    struct frame *f = frame;
    c->Esp = f->esp;
    c->Ebp = f->ebp;
    c->Eip = f->resume;
    return ExceptionContinueExecution;
}

/* ---------------------------------------------------------------- SSE */

/* On a CPU with SSE the kernel saves the FPU with FXSAVE and sets
 * CR4.OSFXSR (kernel/vm.c): each thread has its own XMM registers and
 * MXCSR, a new thread starts with MXCSR 1F80h, and an unmasked SSE
 * exception reaches the thread's handlers. */
static DWORD sse_mxcsr(void)
{
    DWORD m;
    __asm__ volatile("stmxcsr %0" : "=m"(m));
    return m;
}

static void sse_set(DWORD m)
{
    __asm__ volatile("ldmxcsr %0" :: "m"(m));
}

/* XMM0-XMM7 from 32 dwords, and back */
static void xmm_load(const DWORD *v)
{
    __asm__ volatile("movups 0(%0), %%xmm0\n\tmovups 16(%0), %%xmm1\n\t"
                     "movups 32(%0), %%xmm2\n\tmovups 48(%0), %%xmm3\n\t"
                     "movups 64(%0), %%xmm4\n\tmovups 80(%0), %%xmm5\n\t"
                     "movups 96(%0), %%xmm6\n\tmovups 112(%0), %%xmm7" :: "r"(v) : "memory");
}

static void xmm_store(DWORD *v)
{
    __asm__ volatile("movups %%xmm0, 0(%0)\n\tmovups %%xmm1, 16(%0)\n\t"
                     "movups %%xmm2, 32(%0)\n\tmovups %%xmm3, 48(%0)\n\t"
                     "movups %%xmm4, 64(%0)\n\tmovups %%xmm5, 80(%0)\n\t"
                     "movups %%xmm6, 96(%0)\n\tmovups %%xmm7, 112(%0)" :: "r"(v) : "memory");
}

static volatile LONG sse_bad, sse_turns;

static int same32(const DWORD *a, const DWORD *b)
{
    for (int i = 0; i < 32; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* Fills the XMM registers and MXCSR with its own values, gives the CPU
 * away many times and checks they are still there. */
static DWORD WINAPI sse_thread(void *arg)
{
    DWORD seed = (DWORD)(DWORD_PTR)arg, want[32], got[32];
    for (int i = 0; i < 32; i++)
        want[i] = seed * 0x9E3779B9u + (DWORD)i * 0x01010101u;
    DWORD m = seed & 1 ? 0x9F80 : 0x3F80;   /* round toward zero / down */
    if (sse_mxcsr() != 0x1F80)
        InterlockedIncrement((LONG *)&sse_bad);
    sse_set(m);
    xmm_load(want);
    for (int k = 0; k < 200; k++) {
        Sleep(0);
        InterlockedIncrement((LONG *)&sse_turns);
        xmm_store(got);
        if (!same32(got, want) || sse_mxcsr() != m) {
            InterlockedIncrement((LONG *)&sse_bad);
            break;
        }
    }
    return 0;
}

static void sse_invalid(void *arg)
{
    static const float minus_one = -1.0f;
    float r;
    (void)arg;
    sse_set(0x1F80 & ~0x80u);       /* invalid operation unmasked */
    __asm__ volatile("sqrtss %1, %%xmm0\n\tmovss %%xmm0, %0" : "=m"(r) : "m"(minus_one));
    after = 1;
}

/* A long call into KERNEL32 that converts or compares text does not hold the
 * others up (vendor API 325h): a thread that becomes ready finds it under way.
 * The length differs from round to round: rounds as long as the Sleep(10) of
 * convert_test would have it look at the same place each time. */
#define CONV_N 0x20000
static volatile LONG conv_inside, conv_stop, conv_bad;
static DWORD WINAPI th_convert(void *arg)
{
    WCHAR *w = arg;
    const WCHAR *low = w + CONV_N, *up = low + CONV_N;     /* the same letters in both cases */
    char *s = (char *)(up + CONV_N);
    DWORD rnd = 1, t0 = GetTickCount();     /* it ends by itself if nobody gets in to stop it */
    while (!conv_stop && GetTickCount() - t0 < 10000) {
        rnd = rnd * 1664525 + 1013904223;
        int len = CONV_N / 2 + (int)((rnd >> 8) % (CONV_N / 2));
        conv_inside = 1;
        int n = WideCharToMultiByte(1252, 0, w, len, s, len, NULL, NULL);
        conv_inside = 0;
        for (int i = 0; i < len; i += 997)
            conv_bad |= n != len || (BYTE)s[i] != (0xA0 + i % 95);
        conv_inside = 2;
        n = CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, low, len, up, len);
        conv_inside = 0;
        conv_bad |= n != CSTR_EQUAL;
        conv_inside = 3;
        n = WideCharToMultiByte(CP_UTF7, 0, w, len, NULL, 0, NULL, NULL);
        conv_inside = 0;
        conv_bad |= n < len;
    }
    return 0;
}

static void convert_test(void)
{
    WCHAR *w = VirtualAlloc(NULL, 7 * CONV_N, MEM_COMMIT, PAGE_READWRITE);
    if (!w)
        fail(150, "memory for a conversion");
    for (DWORD i = 0; i < CONV_N; i++) {
        w[i] = (WCHAR)(0xA0 + i % 95);
        w[CONV_N + i] = (WCHAR)(0xE0 + i % 23);
        w[2 * CONV_N + i] = (WCHAR)(0xC0 + i % 23);
    }
    HANDLE t = CreateThread(NULL, 0, th_convert, w, 0, NULL);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    int found[4] = { 0 };
    for (int i = 0; i < 300 && (found[1] < 5 || found[2] < 1 || found[3] < 5); i++) {
        Sleep(10);
        /* the thread itself has to be in KERNEL32: where a call holds the
         * others up they run as soon as it returns, before conv_inside is 0 */
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL;
        if (SuspendThread(t) == 0xFFFFFFFF || !GetThreadContext(t, &c) || ResumeThread(t) != 1)
            fail(150, "where a thread that converts is");
        found[c.Eip >= 0x80000000 ? conv_inside : 0]++;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    conv_stop = 1;
    if (!t || WaitForSingleObject(t, 10000) != WAIT_OBJECT_0 || conv_bad)
        fail(150, "a conversion interrupted by another thread");
    if (found[1] < 5 || found[2] < 1 || found[3] < 5) {
        char b[] = "W32TEST: found in a conversion, a comparison, UTF-7: 000 000 000\r\n";
        for (int i = 1; i < 4; i++)
            for (int k = 2, n = found[i]; k >= 0; k--, n /= 10)
                b[sizeof b - 14 + 4 * (i - 1) + k] = (char)('0' + n % 10);
        say(b);
        fail(150, "a long conversion or comparison stops the other threads");
    }
    CloseHandle(t);
    VirtualFree(w, 0, MEM_RELEASE);
}

static void sse_test(void)
{
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d) || (d & (bit_FXSAVE | bit_SSE)) != (bit_FXSAVE | bit_SSE))
        return;                     /* the 486, the Pentium MMX, the Crusoe: no SSE */
    if (!IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE))
        fail(139, "SSE: IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE)");
    if (sse_mxcsr() != 0x1F80)
        fail(139, "SSE: MXCSR of the first thread is 1F80h");
    /* this thread's registers stay its own while the others run */
    DWORD mine[32], back[32];
    for (int i = 0; i < 32; i++)
        mine[i] = 0xA5A50000u + (DWORD)i;
    sse_set(0x5F80);                /* round up */
    xmm_load(mine);
    HANDLE t[3];
    for (int i = 0; i < 3; i++)
        if (!(t[i] = CreateThread(NULL, 0, sse_thread, (void *)(DWORD_PTR)(i + 1), 0, NULL)))
            fail(140, "SSE: CreateThread");
    while (WaitForMultipleObjects(3, t, TRUE, 0) == WAIT_TIMEOUT) {
        Sleep(0);
        xmm_store(back);
        if (!same32(back, mine) || sse_mxcsr() != 0x5F80)
            fail(140, "SSE: XMM registers and MXCSR are kept per thread (the first thread)");
    }
    for (int i = 0; i < 3; i++)
        CloseHandle(t[i]);
    if (sse_bad || sse_turns != 600)
        fail(140, "SSE: XMM registers and MXCSR are kept per thread, a new thread starts with 1F80h");
    sse_set(0x1F80);
    /* an unmasked SSE exception is #XM: STATUS_FLOAT_MULTIPLE_TRAPS.
     * QEMU's emulated CPU raises none: it only sets the flag. */
    after = 0;
    int took = guarded(sse_invalid, NULL, catch_it);
    if (!took && after && (sse_mxcsr() & 1))
        say("W32TEST: SSE: this CPU raised no SSE exception (QEMU does not), not checked\r\n");
    else if (took != 1 || after || seen.ExceptionCode != STATUS_FLOAT_MULTIPLE_TRAPS)
        fail(141, "SSE: an unmasked invalid operation reaches the thread's handler");
    sse_set(0x1F80);
    say("W32TEST: SSE: XMM registers and MXCSR per thread\r\n");
}

/* fixes the faulting instruction's result and goes on after it */
static EXCEPTION_DISPOSITION __cdecl fix_it(EXCEPTION_RECORD *r, void *frame, CONTEXT *c, void *dc)
{
    if (r->ExceptionFlags & 6)
        return ExceptionContinueSearch;
    seen = *r;
    if (r->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO) {
        c->Eip += 2;                        /* DIV ECX */
        c->Eax = 77;
    }
    return ExceptionContinueExecution;
}

static EXCEPTION_DISPOSITION __cdecl pass_it(EXCEPTION_RECORD *r, void *frame, CONTEXT *c, void *dc)
{
    if (r->ExceptionFlags & 2)
        inner_unwound++;
    else
        inner_calls++;
    return ExceptionContinueSearch;
}

static void bad_read(void *p)
{
    after = *(volatile int *)p;
}

static void bad_write(void *p)
{
    *(volatile int *)p = 1;
    after = 1;                              /* never gets here */
}

/* INT 31h AX=0500h: the host writes 48 bytes of memory information to ES:EDI */
static void host_call(void *p)
{
    __asm__ volatile("int $0x31" : : "a"(0x0500), "D"(p) : "memory", "cc");
    after = 1;                              /* never gets here */
}

/* INT 31h AX=0300h: a real-mode interrupt with the registers at ES:EDI */
static void rm_call_at(void *p)
{
    __asm__ volatile("int $0x31" : : "a"(0x0300), "b"(0x12), "c"(0), "D"(p) : "memory", "cc");
    after = 1;
}

static void div_zero(void *p)
{
    DWORD q;
    __asm__ volatile("xorl %%ecx, %%ecx\n\t"
                     "movl $10, %%eax\n\t"
                     "xorl %%edx, %%edx\n\t"
                     "divl %%ecx"
                     : "=a"(q) :: "ecx", "edx", "cc");
    after = q;
}

static void raise_it(void *p)
{
    ULONG_PTR a[2] = { 11, 22 };
    RaiseException(0xE0001234, 0, 2, a);
    after = 5;
}

static void nested(void *p)
{
    guarded(bad_write, p, pass_it);
    after = 2;
}

static LONG WINAPI top_filter(EXCEPTION_POINTERS *ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO)
        return EXCEPTION_CONTINUE_SEARCH;
    ep->ContextRecord->Eip += 2;
    ep->ContextRecord->Eax = 88;
    return EXCEPTION_CONTINUE_EXECUTION;
}

#define NOWHERE ((void *)0xB0000010)        /* above every process, below the shared arena */

static void seh_test(void)
{
    DWORD chain;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(chain));
    after = 0;
    if (guarded(bad_write, NOWHERE, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || seen.NumberParameters != 2 ||
        seen.ExceptionInformation[0] != 1 || seen.ExceptionInformation[1] != (ULONG_PTR)NOWHERE)
        fail(42, "an access violation caught by a handler");
    /* a write through a null pointer (and up to the interrupt table's
     * end) is the program's access violation, as on Windows 98, not a
     * change to VM 1's interrupt table. The data selector's limit does
     * it, which QEMU does not check: a read of offset 0 that does not
     * fault says so, and the writes are not tried there. */
    after = 0;
    if (guarded(bad_read, NULL, catch_it) != 1) {
        say("W32TEST: segment limits are not checked here (QEMU): 108 skipped\r\n");
    } else {
        for (int k = 0; k < 2; k++) {
            after = 0;
            if (guarded(bad_write, (void *)(k ? 0x3FC : 0), catch_it) != 1 || after ||
                seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
                fail(108, "a write through a null pointer must be an access violation");
        }
    }
    if (guarded(div_zero, NULL, fix_it) != 0 || after != 77 || seen.ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO)
        fail(43, "a handler goes on after a division by zero");
    if (guarded(raise_it, NULL, fix_it) != 0 || after != 5 || seen.ExceptionCode != 0xE0001234 ||
        seen.NumberParameters != 2 || seen.ExceptionInformation[1] != 22)
        fail(44, "RaiseException");
    after = 0;
    if (guarded(nested, NOWHERE, catch_it) != 1 || after || inner_calls != 1 || inner_unwound != 1)
        fail(45, "RtlUnwind through a newer frame");
    DWORD now;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(now));
    if (now != chain)
        fail(46, "the FS:[0] chain after the handlers");
    SetUnhandledExceptionFilter(top_filter);
    div_zero(NULL);
    SetUnhandledExceptionFilter(NULL);
    if (after != 88)
        fail(48, "SetUnhandledExceptionFilter");
}

/* ------------------------------------------------------------- memory */

#define MAX_HOLD 600

/* Address space is not memory: a reservation larger than the machine's
 * memory works, committing it does not, and running out of memory fails
 * the requests one by one while everything else goes on. */
static void memory_test(void)
{
    static void *hold[MAX_HOLD];
    MEMORYSTATUS m0, m1, m2;
    HANDLE ph = GetProcessHeap();
    GlobalMemoryStatus(&m0);
    /* more than memory and the largest swap file (1 GiB: it grows when
     * short, kernel/swap.c) together */
    SIZE_T big = m0.dwTotalPhys * 2 + 0x60000000, mb = 0x100000;
    char *v = VirtualAlloc(NULL, big, MEM_RESERVE, PAGE_READWRITE);
    if (!v)
        fail(50, "a reservation larger than memory");
    SetLastError(0);
    if (VirtualAlloc(v, big, MEM_COMMIT, PAGE_READWRITE) || GetLastError() != ERROR_NOT_ENOUGH_MEMORY)
        fail(51, "committing more than memory must fail");
    char *c = VirtualAlloc(v + 16 * mb, mb, MEM_COMMIT, PAGE_READWRITE);
    if (c != v + 16 * mb)
        fail(52, "commit inside a large reservation");
    for (SIZE_T i = 0; i < mb; i += 0x1000) {
        if (c[i])
            fail(52, "committed pages are zero");
        c[i] = 1;
    }
    GlobalMemoryStatus(&m1);
    if (!VirtualFree(c, mb, MEM_DECOMMIT))
        fail(53, "MEM_DECOMMIT");
    GlobalMemoryStatus(&m2);
    if (m1.dwAvailPhys + mb / 2 > m0.dwAvailPhys || m2.dwAvailPhys < m1.dwAvailPhys + mb / 2)
        fail(53, "decommitted pages give their memory back");
    if (VirtualAlloc(c, mb, MEM_COMMIT, PAGE_READWRITE) != c || c[0] || c[mb - 0x1000])
        fail(54, "pages committed again are zero");
    VirtualFree(c, mb, MEM_DECOMMIT);
    if (VirtualAlloc(NULL, big, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) || HeapAlloc(ph, 0, big))
        fail(55, "allocating more than memory must fail");
    /* sizes that wrap around 4 GiB when added to an address */
    if (VirtualAlloc(NULL, 0xFFC00000u, MEM_RESERVE, PAGE_READWRITE) ||
        VirtualAlloc((void *)0x60000000, 0xB0000000u, MEM_RESERVE, PAGE_READWRITE) ||
        VirtualAlloc(NULL, 0xC0000000u, MEM_RESERVE, PAGE_READWRITE))
        fail(77, "a reservation larger than the address space must fail");
    /* a heap request that fails leaves nothing behind: 300 of them would
     * use up the address space and the host's memory blocks */
    for (int i = 0; i < 300; i++)
        if (HeapAlloc(ph, 0, big))
            fail(78, "a heap block larger than memory");
    void *after = VirtualAlloc(NULL, 64 * mb, MEM_RESERVE, PAGE_READWRITE);
    if (!after || !VirtualFree(after, 0, MEM_RELEASE))
        fail(78, "address space after failed heap requests");

    /* take all memory: megabytes, then pages */
    u_long n = 0;
    while (n < MAX_HOLD && (hold[n] = VirtualAlloc(NULL, mb, MEM_COMMIT, PAGE_READWRITE)))
        n++;
    u_long big_n = n;
    while (n < MAX_HOLD && (hold[n] = VirtualAlloc(NULL, 0x1000, MEM_COMMIT, PAGE_READWRITE)))
        n++;
    if (!big_n || n == MAX_HOLD)
        fail(56, "memory never runs out");
    *(volatile char *)hold[0] = 1;              /* promised: must still work */
    *(volatile char *)hold[n - 1] = 1;
    /* a page that was only reserved finds no memory now: a fault of ours */
    after = 0;
    if (guarded(bad_write, v + 32 * mb, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(57, "a reserved page without memory must fault");
    /* requests fail; nothing breaks */
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, th_exit, (LPVOID)5, 0, &id);
    if (t) {
        WaitForSingleObject(t, INFINITE);
        CloseHandle(t);
    }
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    char cl[24] = "W32TEST.EXE /C0";
    if (CreateProcessA(NULL, cl, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    void *h1 = HeapAlloc(ph, 0, 3 * mb);
    if (h1)
        fail(58, "a heap block larger than what is left");
    while (n)
        if (!VirtualFree(hold[--n], 0, MEM_RELEASE))
            fail(59, "VirtualFree after running out");
    VirtualFree(v, 0, MEM_RELEASE);
    /* and all of it is back */
    DWORD code = 0;
    if (!CreateProcessA(NULL, cl, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ||
        WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 41)
        fail(60, "a child process after memory came back");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    h1 = HeapAlloc(ph, HEAP_ZERO_MEMORY, 3 * mb);
    if (!h1 || !HeapFree(ph, 0, h1))
        fail(61, "the heap after memory came back");
    GlobalMemoryStatus(&m2);
    if (m2.dwAvailPhys + 4 * mb < m0.dwAvailPhys)
        fail(62, "memory lost");
}

/* ------------------------------------------------------------- loader */

/* W32TSHR and W32TMIX have the same unavailable high preferred address.
 * Only the former has every writable section marked shared. */
static void shared_dll_test(void)
{
    typedef int (*count_t)(void);
    /* Private allocations can pass 2 GiB here after the memory tests.
     * Compare against win98rw's shared arena (kernel/dpmi.h). */
    const DWORD arena = 0xB8000000;
    HMODULE mix = LoadLibraryA("W32TMIX.DLL");
    if (!mix || (DWORD)mix >= arena || !FreeLibrary(mix))
        fail(130, "DLL with a private writable section relocates outside the shared arena");
    HMODULE h = LoadLibraryA("W32TSHR.DLL");
    count_t count = h ? (count_t)GetProcAddress(h, "TdllCount") : NULL;
    if ((DWORD)h < arena || (DWORD)h >= 0xC0000000 || !count || count() != 1 ||
        LoadLibraryA("W32TSHR.DLL") != h || !FreeLibrary(h) || GetModuleHandleA("W32TSHR.DLL") != h)
        fail(131, "DLL with shared writable sections relocates high");
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    char line[] = "W32TEST.EXE /C8";
    DWORD code;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ||
        WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 2 || count() != 3)
        fail(132, "shared DLL data and separate LoadLibrary references");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (!FreeLibrary(h) || GetModuleHandleA("W32TSHR.DLL"))
        fail(133, "last FreeLibrary of a shared image");
    h = LoadLibraryA("W32TSHR.DLL");
    count = h ? (count_t)GetProcAddress(h, "TdllCount") : NULL;
    if (!count || count() != 1 || !FreeLibrary(h))
        fail(134, "reload after the last process released the shared image");
    say("W32TEST: shared DLL data, per-process loads and unloads: PASS\r\n");

    /* CREATE_SUSPENDED: the program is in memory and has run nothing;
     * hThread is its first thread */
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi))
        fail(151, "CreateProcess, suspended");
    WORD mz = 0;
    DWORD got = 0;
    if (WaitForSingleObject(pi.hProcess, 200) != WAIT_TIMEOUT ||
        !ReadProcessMemory(pi.hProcess, (void *)GetModuleHandleA(NULL), &mz, 2, &got) || mz != 0x5A4D)
        fail(151, "a suspended process waits with its program loaded");
    if (ResumeThread(pi.hThread) != 1 || WaitForSingleObject(pi.hThread, 10000) != WAIT_OBJECT_0 ||
        WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 1)
        fail(151, "ResumeThread of a suspended process");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    /* for a 16-bit DLL that has loaded it, the image stays with its data */
    void (WINAPI *keep)(HMODULE) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_KeepImage");
    if (!keep)
        return;
    if (!CopyFileA("W32TSHR.DLL", "W32TKEP.DLL", FALSE) || !(h = LoadLibraryA("W32TKEP.DLL")))
        fail(134, "a copy of W32TSHR.DLL");
    count = (count_t)GetProcAddress(h, "TdllCount");
    int n = count();
    keep(h);
    keep(h);
    if (!FreeLibrary(h) || GetModuleHandleA("W32TKEP.DLL"))
        fail(134, "FreeLibrary of a kept image");
    if (LoadLibraryA("W32TKEP.DLL") != h || count() != n + 1 || !FreeLibrary(h))
        fail(134, "a kept image lost its data");
    DeleteFileA("W32TKEP.DLL");
}

/* A load that fails leaves nothing behind (the next one fails the same
 * way instead of finding half a module), and FreeLibrary unloads. The
 * DLLs are on the test image only. */
static void loader_test(void)
{
    typedef int (*count_t)(void);
    if (GetFileAttributesA("W32TDLL.DLL") == INVALID_FILE_ATTRIBUTES) {
        say("W32TEST: no W32TDLL.DLL, loader checks skipped\r\n");
        return;
    }
    SetEnvironmentVariableA("W32TDLL", "1");    /* its DllMain returns FALSE */
    for (int i = 0; i < 2; i++) {
        SetLastError(0);
        if (LoadLibraryA("W32TDLL.DLL") || GetLastError() != ERROR_DLL_INIT_FAILED ||
            GetModuleHandleA("W32TDLL.DLL"))
            fail(66, "a DLL whose DllMain fails must not stay loaded");
    }
    SetEnvironmentVariableA("W32TDLL", NULL);
    for (int i = 0; i < 2; i++)
        if (LoadLibraryA("W32TDL2.DLL") || GetModuleHandleA("W32TDL2.DLL"))
            fail(67, "a DLL whose import is missing must not stay loaded");
    HMODULE h = LoadLibraryA("W32TDLL.DLL");
    count_t c = h ? (count_t)GetProcAddress(h, "TdllCount") : NULL;
    if (!c || c() != 1 || c() != 2)
        fail(68, "LoadLibrary after failed loads (DllMain's lpReserved is NULL)");
    if (LoadLibraryA("W32TDLL.DLL") != h || !FreeLibrary(h) || GetModuleHandleA("W32TDLL.DLL") != h || c() != 3)
        fail(69, "a DLL loaded twice stays after one FreeLibrary");
    if (!FreeLibrary(h) || GetModuleHandleA("W32TDLL.DLL"))
        fail(70, "the last FreeLibrary unloads");
    h = LoadLibraryA("W32TDLL.DLL");
    c = h ? (count_t)GetProcAddress(h, "TdllCount") : NULL;
    if (!c || c() != 1)
        fail(71, "a DLL loaded again starts fresh");
    /* a DLL that frees another one while it is detached can still call it,
     * and it goes after that (Windows 98 SE) */
    void (*free_later)(HMODULE) = h ? (void *)GetProcAddress(h, "TdllFreeLater") : NULL;
    char kept[4] = "";
    if (free_later)
        free_later(LoadLibraryA("W32TMIX.DLL"));
    if (!FreeLibrary(h) || !GetEnvironmentVariableA("W32TDLLF", kept, sizeof kept) || kept[0] != '1' ||
        GetModuleHandleA("W32TMIX.DLL"))
        fail(162, "FreeLibrary during DLL_PROCESS_DETACH");
    SetEnvironmentVariableA("W32TDLLF", NULL);
    shared_dll_test();
}

/* Check 142 runs this copy from a different directory. A module
 * snapshot must read the parent's image path, even at the same base. */
static void parent_module_test(void)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe = { sizeof pe };
    DWORD pid = 0;
    for (BOOL ok = Process32First(s, &pe); ok; ok = Process32Next(s, &pe))
        if (pe.th32ProcessID == GetCurrentProcessId())
            pid = pe.th32ParentProcessID;
    CloseHandle(s);
    if (!pid)
        fail(146, "parent process id");
    s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
    MODULEENTRY32 m = { sizeof m };
    int found = 0;
    for (BOOL ok = Module32First(s, &m); ok; ok = Module32Next(s, &m))
        if (m.th32ProcessID == pid && !lstrcmpiA(m.szModule, "W32TEST.EXE") &&
            !lstrcmpiA(m.szExePath, "C:\\W32TEST.EXE"))
            found = 1;
    if (!CloseHandle(s) || !found)
        fail(146, "module snapshot of the parent");
}

/* --- limits: files open at once, heaps made and destroyed */
static void limits_test(void)
{
    char me[MAX_PATH];
    HANDLE f[30];
    GetModuleFileNameA(NULL, me, sizeof me);
    for (int i = 0; i < 30; i++) {
        f[i] = CreateFileA(me, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (f[i] == INVALID_HANDLE_VALUE)
            fail(72, "30 files open at once (FILES=40 in CONFIG.SYS)");
    }
    for (int i = 0; i < 30; i++)
        CloseHandle(f[i]);
    /* more heaps, one after another, than the host has memory blocks */
    for (int i = 0; i < 600; i++) {
        HANDLE h = HeapCreate(0, 0, 0);
        char *p = h ? HeapAlloc(h, 0, 100000) : NULL;
        if (!p)
            fail(73, "HeapDestroy must give the heap's memory back");
        p[0] = p[99999] = 1;
        if (!HeapDestroy(h))
            fail(74, "HeapDestroy");
    }
    if (HeapDestroy(GetProcessHeap()))
        fail(74, "the process heap is not destroyed");

    /* every process has a current directory of its own */
    char was[MAX_PATH], now[MAX_PATH], c5[24] = "W32TEST.EXE /C5";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 99;
    GetModuleFileNameA(NULL, me, sizeof me);
    if (lstrcmpiA(me, "C:\\W32TEST.EXE") || GetFileAttributesA("C:\\SYSTEM") == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA("C:\\INF") == INVALID_FILE_ATTRIBUTES)
        return;                     /* not on the test disk */
    if (!GetCurrentDirectoryA(sizeof was, was) ||
        !CreateProcessA(me, c5, NULL, NULL, FALSE, 0, NULL, "C:\\SYSTEM", &si, &pi))
        fail(75, "a child process in another directory");
    if (!GetCurrentDirectoryA(sizeof now, now) || lstrcmpiA(now, was) ||
        !SetCurrentDirectoryA("C:\\INF"))
        fail(75, "the parent stays in its directory");
    if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 0)
        fail(76, "the child keeps its directory while the parent moves");
    if (!GetCurrentDirectoryA(sizeof now, now) || lstrcmpiA(now, "C:\\INF") || !SetCurrentDirectoryA(was))
        fail(76, "the parent keeps its directory after the child");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    say("W32TEST: a current directory for each process\r\n");

    /* CreateProcess with a program name that has blanks and no command
     * line: the child's command line is the name in quotes, one word
     * (MechWarrior 2's SPLASH.EXE starts its game from Program Files so) */
    static const char spaced[] = "C:\\W32 SP\\W32TEST.EXE";
    code = 99;
    if ((!CreateDirectoryA("C:\\W32 SP", NULL) && GetLastError() != ERROR_ALREADY_EXISTS) ||
        !CopyFileA(me, spaced, FALSE))
        fail(142, "copy W32TEST to a directory with a blank");
    if (!CreateProcessA(spaced, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(142, "CreateProcess of a path with a blank and no command line");
    if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 0)
        fail(142, "no command line: the child gets its quoted name as one");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    /* the same name as the first words of the command line, without quotes:
     * the child finds them there (3DMark 99's Result Browser) */
    char words[48];
    lstrcpyA(words, "  C:\\W32 SP\\W32TEST.EXE  /Q");
    if (!CreateProcessA(NULL, words, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(142, "CreateProcess of an unquoted name with a blank");
    if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code != 0)
        fail(142, "a name with a blank gets quotes in the command line");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DeleteFileA(spaced);
    RemoveDirectoryA("C:\\W32 SP");
    say("W32TEST: a program name with a blank and no command line\r\n");
}

/* what installers lean on (Windows Installer, IExpress): 64 KiB aligned
 * VirtualAlloc, "*" matching names with an extension, MoveFileEx,
 * environment strings, INI sections, pointer probes and the process's
 * own memory, DOS dates */
static int same(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void installer_test(void)
{
    for (int i = 0; i < 4; i++) {
        void *v = VirtualAlloc(NULL, 0x3000 + i * 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!v || ((DWORD)v & 0xFFFF))
            fail(82, "VirtualAlloc reservations start at 64 KiB boundaries");
    }
    CreateDirectoryA("C:\\W32TDIR", NULL);
    HANDLE h = CreateFileA("C:\\W32TDIR\\A.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CloseHandle(h);
    h = CreateFileA("C:\\W32TDIR\\B", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CloseHandle(h);
    WIN32_FIND_DATAA fd;
    int files = 0;
    h = FindFirstFileA("C:\\W32TDIR\\*", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                files++;
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (files != 2)
        fail(83, "\"*\" matches names with and without an extension");
    if (MoveFileExA("C:\\W32TDIR\\B", "C:\\W32TDIR\\A.TXT", 0) ||
        !MoveFileExA("C:\\W32TDIR\\B", "C:\\W32TDIR\\A.TXT", MOVEFILE_REPLACE_EXISTING) ||
        GetFileAttributesA("C:\\W32TDIR\\B") != INVALID_FILE_ATTRIBUTES)
        fail(84, "MoveFileEx, replacing the target only when asked");
    DeleteFileA("C:\\W32TDIR\\A.TXT");
    RemoveDirectoryA("C:\\W32TDIR");
    char e[64];
    SetEnvironmentVariableA("W32TVAR", "abc");
    DWORD n = ExpandEnvironmentStringsA("x%W32TVAR%y%W32TNONE%", e, sizeof e);
    if (n != 16 || lstrcmpA(e, "xabcy%W32TNONE%"))
        fail(84, "ExpandEnvironmentStrings");

    static const char sec[] = "a=1\0b=two\0\0";
    char buf[64];
    if (!WritePrivateProfileStringA("First", "k", "v", "C:\\W32TEST.INI") ||
        !WritePrivateProfileSectionA("Sec", sec, "C:\\W32TEST.INI") ||
        !WritePrivateProfileStringA("Last", "z", "9", "C:\\W32TEST.INI"))
        fail(85, "WritePrivateProfileSection");
    n = GetPrivateProfileSectionA("Sec", buf, sizeof buf, "C:\\W32TEST.INI");
    if (n != 10 || !same(buf, sec, 11))
        fail(85, "GetPrivateProfileSection");
    WritePrivateProfileSectionA("Sec", "c=3\0\0", "C:\\W32TEST.INI");
    n = GetPrivateProfileSectionA("Sec", buf, sizeof buf, "C:\\W32TEST.INI");
    if (n != 4 || !same(buf, "c=3\0", 5) ||
        GetPrivateProfileIntA("Last", "z", 0, "C:\\W32TEST.INI") != 9)
        fail(85, "a section replaced in place");
    if (!WritePrivateProfileStringA("Sec", NULL, NULL, "C:\\W32TEST.INI") ||
        GetPrivateProfileSectionA("Sec", buf, sizeof buf, "C:\\W32TEST.INI") != 0 ||
        GetPrivateProfileIntA("First", "k", 5, "C:\\W32TEST.INI") != 0 ||
        GetPrivateProfileIntA("Last", "z", 0, "C:\\W32TEST.INI") != 9)
        fail(85, "a section deleted");
    DeleteFileA("C:\\W32TEST.INI");

    static char mine[16] = "own memory";
    char got[16];
    SIZE_T rw = 0;
    if (!IsBadReadPtr(NULL, 4) || IsBadReadPtr(mine, sizeof mine) ||
        !IsBadWritePtr((void *)0xA0000000, 4) || IsBadWritePtr(mine, sizeof mine) ||
        !IsBadWritePtr((void *)0x10, 1) || !IsBadWritePtr((void *)0xFFF, 2))
        fail(86, "IsBadReadPtr, IsBadWritePtr");
    /* every page of the range counts, the bytes stay what they were; free
     * addresses follow the block */
    BYTE *pg = VirtualAlloc(NULL, 0x20000, MEM_RESERVE, PAGE_READWRITE);
    if (!pg || !VirtualFree(pg, 0, MEM_RELEASE) ||
        VirtualAlloc(pg, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != pg)
        fail(86, "pages for IsBad*Ptr");
    pg[0xEFFF] = 7;
    if (IsBadReadPtr(pg + 5, 0x10000 - 5) || IsBadWritePtr(pg + 0xEFFF, 0x1001) || pg[0xEFFF] != 7 ||
        !IsBadReadPtr(pg + 0xFFFF, 2) || !IsBadWritePtr(pg + 0xFFFF, 2) || !IsBadReadPtr(pg + 5, 0x10000) ||
        !IsBadWritePtr(pg + 0x10000, 1) || IsBadReadPtr(pg + 0x10000, 0) || !IsBadReadPtr(pg, 0xFFFFFFFF))
        fail(86, "IsBadReadPtr over pages");
    VirtualFree(pg, 0, MEM_RELEASE);
    if (!ReadProcessMemory(GetCurrentProcess(), mine, got, sizeof got, &rw) || rw != sizeof got ||
        !same(got, mine, sizeof got))
        fail(86, "ReadProcessMemory");
    if (ReadProcessMemory(GetCurrentProcess(), (void *)0xA0000000, got, 4, &rw))
        fail(86, "ReadProcessMemory of memory that is not there");
    FILETIME ft;
    WORD d = 0, t = 0;
    if (!DosDateTimeToFileTime(0x5B83, 0x6C21, &ft) || !FileTimeToDosDateTime(&ft, &d, &t) ||
        d != 0x5B83 || t != 0x6C21)
        fail(86, "DOS date and time");
}

/* What display drivers' helper DLLs take from KERNEL32: Toolhelp
 * snapshots, a selector's descriptor, the fixed 16:16 mappings, the Rtl
 * memory functions, LoadLibraryW */
static void driver_helpers(void)
{
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS | TH32CS_SNAPMODULE, 0);
    if (s == INVALID_HANDLE_VALUE)
        fail(88, "CreateToolhelp32Snapshot");
    PROCESSENTRY32 pe;
    pe.dwSize = sizeof pe;
    int me = 0;
    for (BOOL ok = Process32First(s, &pe); ok; ok = Process32Next(s, &pe))
        me |= pe.th32ProcessID == GetCurrentProcessId();
    MODULEENTRY32 me32;
    me32.dwSize = sizeof me32;
    int k32 = 0;
    for (BOOL ok = Module32First(s, &me32); ok; ok = Module32Next(s, &me32))
        k32 |= me32.hModule == k && me32.modBaseAddr == (BYTE *)k;
    if (!me || !k32 || !CloseHandle(s))
        fail(88, "a snapshot lists this process and KERNEL32");

    WORD cs;
    LDT_ENTRY e;
    __asm__ volatile("mov %%cs, %0" : "=r"(cs));
    if (!GetThreadSelectorEntry(GetCurrentThread(), cs, &e) || !e.HighWord.Bits.Pres ||
        (e.HighWord.Bits.Type & 0x18) != 0x18 || !e.HighWord.Bits.Default_Big)
        fail(89, "GetThreadSelectorEntry on CS");

    static char buf[16] = "16:16";
    DWORD (WINAPI *map_ls)(void *) = (void *)GetProcAddress(k, "MapLS");
    void *(WINAPI *map_slfix)(DWORD) = (void *)GetProcAddress(k, "MapSLFix");
    void (WINAPI *unmap_fix)(DWORD, DWORD *) = (void *)GetProcAddress(k, "UnMapSLFixArray");
    void (WINAPI *unmap_ls)(DWORD) = (void *)GetProcAddress(k, "UnMapLS");
    void (WINAPI *fill)(void *, SIZE_T, BYTE) = (void *)GetProcAddress(k, "RtlFillMemory");
    if (!map_ls || !map_slfix || !unmap_fix || !unmap_ls || !fill)
        fail(90, "MapLS, MapSLFix, UnMapSLFixArray, UnMapLS and RtlFillMemory are exported");
    DWORD p16 = map_ls(buf);
    if (!p16 || map_slfix(p16) != buf)
        fail(90, "MapSLFix gives the flat pointer back");
    unmap_fix(1, &p16);
    unmap_ls(p16);
    fill(buf, 4, 'x');
    if (buf[0] != 'x' || buf[3] != 'x' || buf[4] != '6')
        fail(90, "RtlFillMemory");
    if (LoadLibraryW(L"KERNEL32.DLL") != k)
        fail(91, "LoadLibraryW");
}

static void check_spelling(const char *pattern, const char *name, const char *alias)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE || lstrcmpA(fd.cFileName, name) ||
        lstrcmpA(fd.cAlternateFileName, alias))
        fail(148, "8.3 spelling or alias");
    if (h != INVALID_HANDLE_VALUE)
        FindClose(h);
}

/* FAT must retain a short name's spelling across a wildcard search,
 * a second open through the alias, and a rename to another 8.3 name. */
static void short_case_test(void)
{
    const char *dir = "C:\\W32Case";
    const char *name = "C:\\W32Case\\2abc.sav";
    const char *alias = "C:\\W32CASE\\2ABC.SAV";
    const char *dest = "C:\\W32Case\\Mixed.sav";
    if (!CreateDirectoryA(dir, NULL) || CreateDirectoryA("C:\\w32case", NULL))
        fail(148, "short directory creation and collision");
    check_spelling("C:\\W32CASE", "W32Case", "W32CASE");
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !CloseHandle(h))
        fail(148, "short file creation");
    check_spelling("C:\\W32Case\\*.sav", "2abc.sav", "2ABC.SAV");
    h = CreateFileA(alias, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || GetLastError() != ERROR_ALREADY_EXISTS || !CloseHandle(h))
        fail(148, "reopen short alias");
    if (CreateFileA("C:\\w32case\\2Abc.SAV", GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL) != INVALID_HANDLE_VALUE ||
        GetLastError() != ERROR_FILE_EXISTS)
        fail(148, "short file collision");
    check_spelling(alias, "2abc.sav", "2ABC.SAV");
    if (!MoveFileA(alias, dest))
        fail(148, "rename preserving case");
    check_spelling("C:\\W32CASE\\*.SAV", "Mixed.sav", "MIXED.SAV");
    if (MoveFileA("C:\\W32CASE\\MIXED.SAV\\", "C:\\W32CASE\\X.SAV") || GetLastError() != ERROR_INVALID_NAME)
        fail(148, "rename of a file named with a separator");
    if (MoveFileA("C:\\W32CASE\\NONE.SAV", "C:\\W32CASE\\NODIR\\X") || GetLastError() != ERROR_FILE_NOT_FOUND)
        fail(148, "rename of a missing file into a missing directory");
    /* a directory moved onto itself keeps its long name (the patch of Age
     * of Empires does this to the game's folder) */
    if (!CreateDirectoryA("C:\\W32CASE\\Long Name Dir", NULL) ||
        !MoveFileA("C:\\W32CASE\\Long Name Dir\\", "C:\\W32CASE\\Long Name Dir\\"))
        fail(148, "a directory moved onto itself");
    check_spelling("C:\\W32CASE\\LONG*", "Long Name Dir", "LONGNA~1");
    if (!RemoveDirectoryA("C:\\W32CASE\\Long Name Dir"))
        fail(148, "the directory moved onto itself is gone");
    if (!DeleteFileA("C:\\W32CASE\\MIXED.SAV") || !RemoveDirectoryA(dir))
        fail(148, "remove through short alias");
}

/* A failed lookup of a long name must not open or remove its 8.3
 * basis. An installer may delete an old destination before writing it. */
static void long_basis_test(void)
{
    static const char short_file[] = "C:\\EightChr.bin";
    static const char long_file[] = "C:\\EightChr001.bin";
    DWORD n;
    WIN32_FIND_DATAA fd;
    HANDLE h = CreateFileA(short_file, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, "a", 1, &n, NULL) || n != 1 || !CloseHandle(h))
        fail(145, "create the 8.3 basis file");
    if (DeleteFileA(long_file) || GetLastError() != ERROR_FILE_NOT_FOUND)
        fail(145, "delete of a missing long name");
    if (GetFileAttributesA(long_file) != INVALID_FILE_ATTRIBUTES ||
        FindFirstFileA(long_file, &fd) != INVALID_HANDLE_VALUE ||
        CreateFileA(long_file, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) != INVALID_HANDLE_VALUE)
        fail(145, "a missing long name matched its basis");
    h = CreateFileA(long_file, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, "bb", 2, &n, NULL) || n != 2 || !CloseHandle(h))
        fail(145, "create alongside the basis file");
    if (!DeleteFileA(long_file))
        fail(145, "delete by the real long name");
    h = CreateFileA(short_file, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    char b[2];
    if (h == INVALID_HANDLE_VALUE || !ReadFile(h, b, sizeof b, &n, NULL) || n != 1 || b[0] != 'a' ||
        !CloseHandle(h) || !DeleteFileA(short_file))
        fail(145, "the original basis file survived");
}

/* long file names on the kernel's drives: created, found, opened by
 * either name, renamed, a directory with one, the 8.3 names given out */
static void long_names(void)
{
    static const char dir[] = "C:\\W32 Long Directory";
    static const char f1[] = "C:\\W32 Long Directory\\x86_Microsoft.VC80.ATL_1fc8b3b9a1e18e3b.manifest";
    static const char f2[] = "C:\\W32 Long Directory\\x86_Microsoft.VC80.CRT_1fc8b3b9a1e18e3b.manifest";
    static const char f3[] = "C:\\W32 Long Directory\\Renamed to a long name.txt";
    WIN32_FIND_DATAA fd;
    DWORD w;
    if (!CreateDirectoryA(dir, NULL) || !(GetFileAttributesA(dir) & FILE_ATTRIBUTE_DIRECTORY) ||
        GetFileAttributesA("C:\\W32LON~1") == INVALID_FILE_ATTRIBUTES)
        fail(87, "a directory with a long name (8.3 name W32LON~1)");
    HANDLE h = CreateFileA(f1, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, "one", 3, &w, NULL))
        fail(87, "a file with a long name");
    CloseHandle(h);
    h = CreateFileA(f2, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, "two!", 4, &w, NULL))
        fail(87, "a second file with the same 8.3 basis");
    CloseHandle(h);
    if (GetFileAttributesA("C:\\W32LON~1\\X86_MI~1.MAN") == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA("C:\\W32LON~1\\X86_MI~2.MAN") == INVALID_FILE_ATTRIBUTES)
        fail(87, "8.3 names with numeric tails");
    h = CreateFileA(f2, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    char b[8] = { 0 };
    if (h == INVALID_HANDLE_VALUE || !ReadFile(h, b, sizeof b, &w, NULL) || w != 4 || !same(b, "two!", 4))
        fail(87, "a long-named file opened by its long name");
    CloseHandle(h);
    /* Windows 98's answers installers count on: a directory that is
     * there, the attributes with the size, the list of drive roots */
    if (CreateDirectoryA(dir, NULL) || GetLastError() != ERROR_ALREADY_EXISTS)
        fail(100, "CreateDirectory on a directory that is there: ERROR_ALREADY_EXISTS");
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(f2, GetFileExInfoStandard, &fa) || fa.nFileSizeLow != 4 ||
        (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        fail(100, "GetFileAttributesEx gives the size");
    char roots[128];
    DWORD rn = GetLogicalDriveStringsA(sizeof roots, roots);
    int has_c = 0;
    for (DWORD i = 0; i + 3 < rn; i += 4)
        if (same(roots + i, "C:\\", 4))
            has_c = 1;
    if (!rn || rn >= sizeof roots || !has_c || GetLogicalDriveStringsA(1, roots) != rn + 1)
        fail(100, "GetLogicalDriveStrings lists C:\\ and asks for room");
    DCB dcb = { sizeof dcb };
    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, sizeof self);
    HANDLE fh = CreateFileA(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (fh == INVALID_HANDLE_VALUE || GetCommState(fh, &dcb) || GetLastError() != ERROR_INVALID_HANDLE)
        fail(100, "GetCommState on a file fails with ERROR_INVALID_HANDLE");
    if (fh != INVALID_HANDLE_VALUE)
        CloseHandle(fh);
    if (CreateFileA(f1, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL) != INVALID_HANDLE_VALUE ||
        GetLastError() != ERROR_FILE_EXISTS)
        fail(87, "CREATE_NEW on a long name that is there");
    int seen = 0;
    h = FindFirstFileA("C:\\W32 Long Directory\\*.manifest", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do
            seen += !lstrcmpA(fd.cFileName, f1 + 22) || !lstrcmpA(fd.cFileName, f2 + 22);
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (seen != 2)
        fail(87, "FindFirstFile gives the long names");
    if (!MoveFileA(f1, f3) || GetFileAttributesA(f1) != INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA(f3) == INVALID_FILE_ATTRIBUTES)
        fail(87, "renamed to a long name");
    /* one separator behind the last name, as Windows 98 SE takes it:
     * StarCraft makes its directory of characters so */
    static const char sub[] = "C:\\W32 Long Directory\\characters\\";
    if (!CreateDirectoryA(sub, NULL) || !(GetFileAttributesA(sub) & FILE_ATTRIBUTE_DIRECTORY))
        fail(100, "CreateDirectory with a trailing backslash");
    if (CreateDirectoryA(sub, NULL) || GetLastError() != ERROR_ALREADY_EXISTS)
        fail(100, "CreateDirectory with a trailing backslash, there already");
    h = FindFirstFileA("C:\\W32 Long Directory\\char*", &fd);
    if (h == INVALID_HANDLE_VALUE || lstrcmpA(fd.cFileName, "characters"))
        fail(100, "the name of a directory made with a trailing backslash");
    FindClose(h);
    if (CreateFileA("C:\\W32 Long Directory\\a file\\", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL) !=
            INVALID_HANDLE_VALUE || GetLastError() != ERROR_PATH_NOT_FOUND)
        fail(100, "CreateFile with a trailing backslash: ERROR_PATH_NOT_FOUND");
    if (!RemoveDirectoryA(sub) || GetFileAttributesA(sub) != INVALID_FILE_ATTRIBUTES)
        fail(100, "RemoveDirectory with a trailing backslash");
    if (!DeleteFileA(f2) || !DeleteFileA(f3) || !RemoveDirectoryA(dir) ||
        GetFileAttributesA(dir) != INVALID_FILE_ATTRIBUTES)
        fail(87, "long-named files and directory deleted");
}

/* The tables of processes, threads, handles, objects and memory blocks
 * grow on demand, in KERNEL32 and in the kernel (no fixed 16 or 31
 * processes, 64 threads, 256 handles or objects, 512 memory blocks any
 * more): many of each at once, all usable, then all gone and the slots
 * used again. */
#define N_EVENTS 2000
#define N_CHILDREN 40
#define N_THREADS 100
#define N_REGIONS 1000

static volatile LONG th_started;
static HANDLE th_go;

static DWORD WINAPI th_many(LPVOID p)
{
    InterlockedIncrement((LONG *)&th_started);
    return WaitForSingleObject(th_go, 20000) == WAIT_OBJECT_0 ? (DWORD)p : 0xFFFFFFFFu;
}

static void stress_test(void)
{
    static HANDLE ev[N_EVENTS];
    for (int i = 0; i < N_EVENTS; i++) {
        ev[i] = CreateEventA(NULL, TRUE, FALSE, NULL);
        if (!ev[i] || (DWORD)ev[i] >= 0x10000)
            fail(92, "2000 events open at once (16-bit handles)");
    }
    SetEvent(ev[N_EVENTS - 1]);
    if (WaitForSingleObject(ev[N_EVENTS - 1], 0) != WAIT_OBJECT_0 || WaitForSingleObject(ev[N_EVENTS - 2], 0) != WAIT_TIMEOUT ||
        WaitForSingleObject(ev[300], 0) != WAIT_TIMEOUT)
        fail(92, "the 2000th event is an event of its own");
    DWORD top = (DWORD)ev[N_EVENTS - 1];
    for (int i = 0; i < N_EVENTS; i++)
        if (!CloseHandle(ev[i]))
            fail(93, "CloseHandle of 2000 events");
    for (int i = 0; i < N_EVENTS; i++) {
        ev[i] = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (!ev[i] || (DWORD)ev[i] > top)
            fail(93, "closed handles are used again");
    }
    for (int i = 0; i < N_EVENTS; i++)
        CloseHandle(ev[i]);

    /* more processes at once than the old table of 16 had room for */
    char me[MAX_PATH], line[32] = "W32TEST.EXE /C6";
    GetModuleFileNameA(NULL, me, sizeof me);
    HANDLE go = CreateEventA(NULL, TRUE, FALSE, "W32STRESS");
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi[N_CHILDREN];
    for (int i = 0; i < N_CHILDREN; i++)
        if (!CreateProcessA(me, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi[i]))
            fail(94, "40 child processes at once");
    for (int i = 0; i < N_CHILDREN; i++)
        for (int j = 0; j < i; j++)
            if (pi[i].dwProcessId == pi[j].dwProcessId || pi[i].dwThreadId == pi[j].dwThreadId)
                fail(94, "40 children: ids of their own");
    SetEvent(go);
    for (int i = 0; i < N_CHILDREN; i++) {
        DWORD code = 99;
        if (WaitForSingleObject(pi[i].hProcess, 20000) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(pi[i].hProcess, &code) || code != 0)
            fail(95, "40 children wait for one event and end");
        CloseHandle(pi[i].hThread);
        CloseHandle(pi[i].hProcess);
    }
    CloseHandle(go);

    /* more threads at once than the kernel's old 64 */
    static HANDLE th[N_THREADS];
    th_go = CreateEventA(NULL, TRUE, FALSE, NULL);
    th_started = 0;
    for (int i = 0; i < N_THREADS; i++)
        if (!(th[i] = CreateThread(NULL, 0x10000, th_many, (LPVOID)(i + 1), 0, NULL)))
            fail(96, "100 threads at once");
    for (int i = 0; i < 500 && th_started < N_THREADS; i++)
        Sleep(10);
    if (th_started != N_THREADS)
        fail(96, "100 threads all run");
    SetEvent(th_go);
    for (int i = 0; i < N_THREADS; i++) {
        DWORD code = 0;
        if (WaitForSingleObject(th[i], 20000) != WAIT_OBJECT_0 || !GetExitCodeThread(th[i], &code) ||
            code != (DWORD)i + 1)
            fail(97, "100 threads wait for one event and end");
        CloseHandle(th[i]);
    }
    CloseHandle(th_go);

    /* more VirtualAlloc reservations than the kernel's old 512 memory
     * blocks (for all processes together), each with a page committed */
    static char *rg[N_REGIONS];
    for (int i = 0; i < N_REGIONS; i++) {
        rg[i] = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_READWRITE);
        if (!rg[i] || VirtualAlloc(rg[i] + 0x1000, 0x1000, MEM_COMMIT, PAGE_READWRITE) != rg[i] + 0x1000)
            fail(98, "1000 VirtualAlloc reservations at once");
        rg[i][0x1000] = (char)i;
    }
    for (int i = 0; i < N_REGIONS; i++)
        if (rg[i][0x1000] != (char)i || !VirtualFree(rg[i], 0, MEM_RELEASE))
            fail(99, "1000 reservations keep their memory and are freed");
    say("W32TEST: 2000 events, 40 processes, 100 threads and 1000 reservations at once\r\n");
}

/* ------------------------------------------------- Windows 98 extras */

static volatile LONG apc_ran;
static void WINAPI apc_fn(ULONG_PTR arg) { apc_ran += (LONG)arg; }

/* what Windows 98's KERNEL32 has and win98rw lacked until the stub sweep:
 * local atoms, APCs, change notifications, comm strings, currency, and
 * the soft stub of an import we do not export (CreateFileMappingW is a
 * stub on Windows 98 too) */
/* waitable timers: one-shot, periodic, manual and synchronization, a
 * completion routine in an alertable wait, cancel, names, absolute time */
static volatile LONG tapc_ran;
static volatile DWORD tapc_hi;
static void CALLBACK timer_apc(LPVOID arg, DWORD lo, DWORD hi)
{
    (void)lo;
    tapc_ran += (LONG)(ULONG_PTR)arg;
    tapc_hi = hi;
}

static DWORD timed_wait(HANDLE h, DWORD ms, DWORD *took)
{
    DWORD t0 = GetTickCount(), r = WaitForSingleObject(h, ms);
    *took = GetTickCount() - t0;
    return r;
}

/* The clocks never go back, also at the moment when the timer's counter has
 * started over and its interrupt has not come yet (pit_clock). */
static void clock_test(void)
{
    LARGE_INTEGER a, b;
    DWORD t = GetTickCount(), u, from = t;
    QueryPerformanceCounter(&a);
    do {
        QueryPerformanceCounter(&b);
        u = GetTickCount();
        if (b.QuadPart < a.QuadPart || (int)(u - t) < 0)
            fail(162, "a clock goes back");
        a = b;
        t = u;
    } while (t - from < 1500);
}

static void timer_test(void)
{
    LARGE_INTEGER due;
    DWORD took;
    HANDLE t = CreateWaitableTimerA(NULL, TRUE, NULL);
    if (!t || WaitForSingleObject(t, 0) != WAIT_TIMEOUT)
        fail(135, "CreateWaitableTimer: a new timer is not signalled");
    due.QuadPart = -500000;                     /* 50 ms from now */
    if (!SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE) || WaitForSingleObject(t, 0) != WAIT_TIMEOUT)
        fail(135, "SetWaitableTimer: not signalled before its time");
    if (timed_wait(t, 3000, &took) != WAIT_OBJECT_0 || took < 30 || took > 1500)
        fail(135, "a one-shot timer is signalled at its due time");
    if (WaitForSingleObject(t, 0) != WAIT_OBJECT_0)
        fail(135, "a manual-reset timer stays signalled");
    if (!SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE) || WaitForSingleObject(t, 0) != WAIT_TIMEOUT)
        fail(135, "setting a timer again resets it");
    if (SetWaitableTimer(t, &due, -1, NULL, NULL, FALSE) || GetLastError() != ERROR_INVALID_PARAMETER)
        fail(135, "a negative period is refused");
    if (SetWaitableTimer((HANDLE)0x1234, &due, 0, NULL, NULL, FALSE))
        fail(135, "SetWaitableTimer on a bad handle");
    CloseHandle(t);

    /* synchronization timer, periodic: one waiter per firing */
    t = CreateWaitableTimerA(NULL, FALSE, NULL);
    due.QuadPart = -100000;
    if (!t || !SetWaitableTimer(t, &due, 40, NULL, NULL, FALSE))
        fail(136, "periodic synchronization timer");
    DWORD t0 = GetTickCount();
    for (int i = 0; i < 3; i++)
        if (WaitForSingleObject(t, 3000) != WAIT_OBJECT_0)
            fail(136, "a periodic timer fires every period");
    took = GetTickCount() - t0;
    if (took < 70 || took > 3000)
        fail(136, "three firings of a 10 ms + 40 ms periodic timer take about 90 ms");
    if (WaitForSingleObject(t, 0) != WAIT_TIMEOUT)
        fail(136, "a synchronization timer resets when a wait takes it");
    if (!CancelWaitableTimer(t) || WaitForSingleObject(t, 200) != WAIT_TIMEOUT)
        fail(136, "CancelWaitableTimer stops a periodic timer");
    CloseHandle(t);

    /* the completion routine runs in this thread's alertable wait only */
    t = CreateWaitableTimerA(NULL, TRUE, NULL);
    tapc_ran = 0;
    tapc_hi = 0;
    due.QuadPart = -200000;
    if (!SetWaitableTimer(t, &due, 0, timer_apc, (LPVOID)5, FALSE))
        fail(137, "SetWaitableTimer with a completion routine");
    Sleep(100);
    if (tapc_ran || WaitForSingleObject(t, 0) != WAIT_OBJECT_0 || tapc_ran)
        fail(137, "the completion routine waits for an alertable wait");
    if (SleepEx(0, TRUE) != WAIT_IO_COMPLETION || tapc_ran != 5 || !tapc_hi)
        fail(137, "an alertable wait runs the completion routine with the time it fired");
    if (SleepEx(50, TRUE) != 0 || tapc_ran != 5)
        fail(137, "a one-shot timer's routine runs once");
    due.QuadPart = -300000;
    DWORD r;
    t0 = GetTickCount();
    if (!SetWaitableTimer(t, &due, 0, timer_apc, (LPVOID)2, FALSE) ||
        (r = SleepEx(INFINITE, TRUE)) != WAIT_IO_COMPLETION || tapc_ran != 7)
        fail(137, "SleepEx(INFINITE, TRUE) wakes for the completion routine");
    took = GetTickCount() - t0;
    if (took < 20 || took > 1500)
        fail(137, "the completion routine runs at the timer's due time");
    /* periodic with a routine, in WaitForSingleObjectEx on another object */
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    due.QuadPart = -100000;
    tapc_ran = 0;
    SetWaitableTimer(t, &due, 20, timer_apc, (LPVOID)1, FALSE);
    for (int i = 0; i < 3; i++)
        if (WaitForSingleObjectEx(ev, 3000, TRUE) != WAIT_IO_COMPLETION)
            fail(137, "WaitForSingleObjectEx runs a periodic timer's routine");
    if (tapc_ran != 3)
        fail(137, "one call per firing");
    /* cancel drops a call that has not run yet */
    Sleep(60);
    if (!CancelWaitableTimer(t) || SleepEx(100, TRUE) != 0 || tapc_ran != 3)
        fail(137, "CancelWaitableTimer drops the routine's call");
    CloseHandle(ev);
    CloseHandle(t);

    /* names: one namespace with the other objects */
    t = CreateWaitableTimerA(NULL, TRUE, "W32Test Timer");
    HANDLE t2 = OpenWaitableTimerA(TIMER_ALL_ACCESS, FALSE, "W32Test Timer");
    SetLastError(0);
    HANDLE t3 = CreateWaitableTimerA(NULL, TRUE, "W32Test Timer");
    if (!t || !t2 || !t3 || GetLastError() != ERROR_ALREADY_EXISTS)
        fail(138, "named timers: OpenWaitableTimer and CreateWaitableTimer of an existing name");
    if (OpenWaitableTimerA(TIMER_ALL_ACCESS, FALSE, "W32Test No Timer") || CreateEventA(NULL, TRUE, FALSE, "W32Test Timer"))
        fail(138, "OpenWaitableTimer of an unknown name, an event with a timer's name");
    due.QuadPart = -1;
    if (!SetWaitableTimer(t2, &due, 0, NULL, NULL, FALSE) || WaitForSingleObject(t, 1000) != WAIT_OBJECT_0)
        fail(138, "a timer set through one handle signals the other");
    CloseHandle(t3);
    CloseHandle(t2);
    /* an absolute UTC due time; one already past fires at once */
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    due.QuadPart = ((LONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime) + 5000000;   /* 0.5 s: the DOS clock counts 55 ms ticks */
    if (!SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE) || WaitForSingleObject(t, 0) != WAIT_TIMEOUT ||
        timed_wait(t, 3000, &took) != WAIT_OBJECT_0 || took < 300)
        fail(138, "an absolute due time");
    due.QuadPart = 1;
    if (!SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE) || WaitForSingleObject(t, 0) != WAIT_OBJECT_0)
        fail(138, "an absolute due time in the past");
    CloseHandle(t);
    if (OpenWaitableTimerA(TIMER_ALL_ACCESS, FALSE, "W32Test Timer"))
        fail(138, "the last CloseHandle frees a named timer");
}

static void win98_extras(void)
{
    char b[64];
    /* the command line in 16 bits: one copy, the same address every time */
    WCHAR *cw = GetCommandLineW();
    LPSTR ca = GetCommandLineA();
    int ci = 0;
    while (cw && ca[ci] && cw[ci] == (BYTE)ca[ci])
        ci++;
    if (!cw || cw[ci] || ca[ci] || GetCommandLineW() != cw)
        fail(152, "GetCommandLineW");
    if (GetProcessVersion(0) != 0x40000 || GetProcessVersion(GetCurrentProcessId()) != 0x40000 || GetProcessVersion(1))
        fail(152, "GetProcessVersion");
    /* local atoms: the process's own table */
    ATOM a = AddAtomA("W32Test Atom"), a2 = AddAtomA("w32test atom");
    if (!a || a != a2 || FindAtomA("W32TEST ATOM") != a || GetAtomNameA(a, b, sizeof b) != 12 ||
        !same(b, "W32Test Atom", 12))
        fail(102, "AddAtom/FindAtom/GetAtomName");
    if (AddAtomA("#1234") != 1234 || DeleteAtom(a) || DeleteAtom(a) || FindAtomA("W32Test Atom"))
        fail(102, "integer atoms and DeleteAtom's reference count");
    /* APCs run in an alertable wait */
    apc_ran = 0;
    if (!QueueUserAPC(apc_fn, GetCurrentThread(), 5) || !QueueUserAPC(apc_fn, GetCurrentThread(), 2) || apc_ran)
        fail(103, "QueueUserAPC queues");
    if (SleepEx(0, FALSE) != 0 || apc_ran)
        fail(103, "a wait that is not alertable leaves APCs queued");
    if (SleepEx(1000, TRUE) != WAIT_IO_COMPLETION || apc_ran != 7)
        fail(103, "an alertable SleepEx runs the APCs and returns WAIT_IO_COMPLETION");
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    QueueUserAPC(apc_fn, GetCurrentThread(), 1);
    if (WaitForSingleObjectEx(ev, 1000, TRUE) != WAIT_IO_COMPLETION || apc_ran != 8)
        fail(103, "WaitForSingleObjectEx alertable");
    CloseHandle(ev);
    if (!QueueUserAPC(apc_fn, GetCurrentThread(), 1) || SleepEx(0, TRUE) != WAIT_IO_COMPLETION || apc_ran != 9)
        fail(103, "zero-time alertable sleep runs queued APCs");
    /* A ready peer must get a turn even if no APC is queued. Do not
     * block the caller on its handle or rely on a timer tick to do it. */
    HANDLE peer = CreateThread(NULL, 0, th_exit, NULL, 0, NULL);
    DWORD code = STILL_ACTIVE;
    for (int i = 0; i < 8 && code == STILL_ACTIVE; i++)
        if (!peer || SleepEx(0, TRUE) != 0 || !GetExitCodeThread(peer, &code))
            fail(103, "zero-time alertable sleep without an APC");
    if (code != 7)
        fail(103, "SleepEx(0, TRUE) did not yield to a ready thread");
    CloseHandle(peer);
    /* change notifications: signalled when a file is made */
    CreateDirectoryA("C:\\W32CHG", NULL);
    HANDLE cn = FindFirstChangeNotificationA("C:\\W32CHG", FALSE, FILE_NOTIFY_CHANGE_FILE_NAME);
    if (cn == INVALID_HANDLE_VALUE || WaitForSingleObject(cn, 0) != WAIT_TIMEOUT)
        fail(104, "FindFirstChangeNotification");
    HANDLE f = CreateFileA("C:\\W32CHG\\NEW.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CloseHandle(f);
    if (WaitForSingleObject(cn, 1000) != WAIT_OBJECT_0 || !FindNextChangeNotification(cn) ||
        WaitForSingleObject(cn, 0) != WAIT_TIMEOUT)
        fail(104, "a change notification is signalled by a new file and rearmed");
    /* a file elsewhere, or in a directory below, is no change; with the
     * subtree it is */
    HANDLE ct = FindFirstChangeNotificationA("C:\\W32CHG", TRUE, FILE_NOTIFY_CHANGE_FILE_NAME);
    CreateDirectoryA("C:\\W32CHG\\Long name below", NULL);
    if (WaitForSingleObject(cn, 0) != WAIT_OBJECT_0 || WaitForSingleObject(ct, 0) != WAIT_OBJECT_0)
        fail(104, "a change notification is signalled by a new directory");
    FindNextChangeNotification(cn);
    FindNextChangeNotification(ct);
    CloseHandle(CreateFileA("C:\\W32CHG.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    DeleteFileA("C:\\W32CHG.TXT");
    if (WaitForSingleObject(cn, 0) != WAIT_TIMEOUT || WaitForSingleObject(ct, 0) != WAIT_TIMEOUT)
        fail(104, "a file outside the directory signals its change notification");
    CloseHandle(CreateFileA("C:\\W32CHG\\Long name below\\A new file.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    if (WaitForSingleObject(cn, 0) != WAIT_TIMEOUT || WaitForSingleObject(ct, 0) != WAIT_OBJECT_0)
        fail(104, "a change notification with and without the subtree");
    DeleteFileA("C:\\W32CHG\\Long name below\\A new file.txt");
    FindCloseChangeNotification(ct);
    ct = FindFirstChangeNotificationA("C:\\W32CHG\\Long name below", FALSE, FILE_NOTIFY_CHANGE_FILE_NAME);
    CloseHandle(CreateFileA("C:\\W32CHG\\LONGNA~1\\B.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    if (WaitForSingleObject(ct, 0) != WAIT_OBJECT_0 || !MoveFileA("C:\\W32CHG\\LONGNA~1\\B.TXT", "C:\\W32CHG\\B.TXT") ||
        WaitForSingleObject(cn, 0) != WAIT_OBJECT_0)
        fail(104, "a change notification of a directory with a long name, and by a move");
    FindCloseChangeNotification(ct);
    DeleteFileA("C:\\W32CHG\\B.TXT");
    RemoveDirectoryA("C:\\W32CHG\\Long name below");
    FindNextChangeNotification(cn);
    DeleteFileA("C:\\W32CHG\\NEW.TXT");
    if (WaitForSingleObject(cn, 1000) != WAIT_OBJECT_0 || !FindCloseChangeNotification(cn))
        fail(104, "a change notification is signalled by a deleted file");
    RemoveDirectoryA("C:\\W32CHG");
    /* the comm strings of MODE and of the SDK */
    DCB dcb;
    COMMTIMEOUTS to;
    dcb.DCBlength = sizeof dcb;
    if (!BuildCommDCBA("COM1: baud=9600 parity=N data=8 stop=1", &dcb) || dcb.BaudRate != 9600 ||
        dcb.ByteSize != 8 || dcb.Parity != NOPARITY || dcb.StopBits != ONESTOPBIT)
        fail(105, "BuildCommDCB with key=value");
    if (!BuildCommDCBA("2400,e,7,2", &dcb) || dcb.BaudRate != 2400 || dcb.ByteSize != 7 ||
        dcb.Parity != EVENPARITY || dcb.StopBits != TWOSTOPBITS)
        fail(105, "BuildCommDCB in MODE's short form");
    if (!BuildCommDCBAndTimeoutsA("baud=19200 to=on", &dcb, &to) || dcb.BaudRate != 19200 || !to.WriteTotalTimeoutConstant)
        fail(105, "BuildCommDCBAndTimeouts");
    if (BuildCommDCBA("baud=x", &dcb))
        fail(105, "BuildCommDCB of nonsense fails");
    /* money in the US locale */
    if (GetCurrencyFormatA(0x0409, 0, "-1234.5", NULL, b, sizeof b) <= 0 || lstrcmpA(b, "($1,234.50)"))
        fail(106, "GetCurrencyFormat");
    /* an import our KERNEL32 does not export: the soft stub */
    SetLastError(0);
    if (CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, NULL) ||
        GetLastError() != ERROR_CALL_NOT_IMPLEMENTED)
        fail(107, "a function Windows 98 only has as a stub fails softly");
}

/* A launcher and its child can have views at exactly the same address.
 * The child's exit must drop its last view, leaving the parent's alive. */
static const char mapping_name[] = "W32TEST-SharedView";

/* mailslots, as measured on Windows 98 SE (docs/testing/win32.md#mailslots) */
static DWORD WINAPI slot_writer(LPVOID to)
{
    DWORD n;
    Sleep(100);
    return WriteFile((HANDLE)to, "late", 4, &n, NULL);
}

static HANDLE turn_event;
static volatile LONG turn_taken;

static DWORD WINAPI turn_thread(void *arg)
{
    (void)arg;
    WaitForSingleObject(turn_event, INFINITE);
    turn_taken = 1;
    return 0;
}

/* CPUID's DE bit: 86Box leaves it out when breakpoints do nothing there
 * (86box/README.md), and check 157 needs them */
static int debug_regs(void)
{
    DWORD a, b, c, d;
    __asm__ volatile("pushfl; popl %0; movl %0, %1; xorl $0x200000, %0; pushl %0; popfl; pushfl; popl %0; pushl %1; popfl"
                     : "=&r"(a), "=&r"(b));
    if (!((a ^ b) & 0x200000))
        return 0;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "0"(1));
    return d >> 2 & 1;
}

static DWORD WINAPI call_thread(void *arg)
{
    SYSTEMTIME now;
    (void)arg;
    while (!stop)
        GetSystemTime(&now);
    return 0;
}

/* sets an event every 12 ms and computes in between; `soon` counts how often
 * the thread that waits for it had run within 5 ms */
static HANDLE busy_event;
static volatile LONG answered, soon;
static DWORD WINAPI signal_thread(void *arg)
{
    LARGE_INTEGER f, t, now;
    (void)arg;
    QueryPerformanceFrequency(&f);
    DWORD ms = f.LowPart / 1000;
    for (int i = 0; i < 10; i++) {
        LONG had = answered;
        int seen = 0;
        QueryPerformanceCounter(&t);
        SetEvent(busy_event);
        do {
            QueryPerformanceCounter(&now);
            if (!seen && answered != had) {
                seen = 1;
                if (now.QuadPart - t.QuadPart < ms * 5)
                    soon++;
            }
        } while (now.QuadPart - t.QuadPart < ms * 12);
    }
    stop = 1;
    SetEvent(busy_event);
    return 0;
}

/* Age of Empires: its setup sets an event in a loop until the thread that
 * waits for it has gone on, and the game decommits parts of a mapped file
 * and reads them again. */
static void turn_and_view_test(void)
{
    turn_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE t = CreateThread(NULL, 0, turn_thread, NULL, 0, NULL);
    DWORD t0 = GetTickCount();
    Sleep(50);
    while (!turn_taken && GetTickCount() - t0 < 5000)
        SetEvent(turn_event);
    if (!turn_taken)
        fail(153, "SetEvent in a loop never lets the waiting thread run");
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    CloseHandle(turn_event);

    HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 0x4000, NULL);
    BYTE *v = m ? MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (!v)
        fail(154, "a view");
    v[0x1000] = 0x5A;
    if (VirtualFree(v + 0x1000, 0x1000, MEM_DECOMMIT) || VirtualFree(v, 0, MEM_RELEASE) || v[0x1000] != 0x5A)
        fail(154, "VirtualFree on a view must fail and keep it");
    if (VirtualAlloc(v + 0x1000, 0x1000, MEM_COMMIT, PAGE_READWRITE) || GetLastError() != ERROR_NOT_ENOUGH_MEMORY)
        fail(154, "VirtualAlloc on a view");
    UnmapViewOfFile(v);
    CloseHandle(m);

    /* a program that makes one system call after another next to one that
     * computes: the timer mostly finds it in a system DLL or in DOS, and it
     * kept all of the CPU (CPUSHARE). Half each, a quarter is enough here. */
    stop = 0;
    spins = 0;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE busy = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    Sleep(200);
    LONG alone = spins;
    HANDLE calls = CreateThread(NULL, 0, call_thread, NULL, 0, NULL);
    Sleep(400);
    LONG both = spins - alone;
    stop = 1;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    WaitForSingleObject(busy, INFINITE);
    WaitForSingleObject(calls, INFINITE);
    CloseHandle(busy);
    CloseHandle(calls);
    if (debug_regs() && both / 2 < alone / 4)
        fail(157, "a thread that calls the system in a loop takes the others' time");

    /* a thread that sleeps next to two busy ones of its priority: it ran two
     * quanta (40 ms) after its time, and one at most is right. The best of
     * three rounds: the emulator's host may be busy as well. The quanta are
     * 20 ms long only while somebody asks for a finer timer than 55 ms. */
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    UINT (WINAPI *period)(UINT) = mm ? (void *)GetProcAddress(mm, "timeBeginPeriod") : NULL;
    if (!period || period(1))
        fail(158, "timeBeginPeriod");
    stop = 0;
    HANDLE two[2] = { CreateThread(NULL, 0, th_busy, NULL, 0, NULL), CreateThread(NULL, 0, th_busy, NULL, 0, NULL) };
    DWORD best = ~0u;
    for (int round = 0; round < 3; round++) {
        Sleep(100);
        DWORD from = GetTickCount();
        for (int i = 0; i < 10; i++)
            Sleep(10);
        from = GetTickCount() - from;
        if (from < best)
            best = from;
    }
    stop = 1;
    WaitForMultipleObjects(2, two, TRUE, INFINITE);
    CloseHandle(two[0]);
    CloseHandle(two[1]);

    /* a thread that waits for a signal of a busy one of its priority runs
     * at once, not when that one's quantum ends; the best of three rounds */
    LONG most = 0;
    busy_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    for (int round = 0; round < 3; round++) {
        soon = stop = 0;
        HANDLE from = CreateThread(NULL, 0, signal_thread, NULL, 0, NULL);
        while (!stop) {
            WaitForSingleObject(busy_event, INFINITE);
            answered++;
        }
        WaitForSingleObject(from, INFINITE);
        CloseHandle(from);
        if (soon > most)
            most = soon;
    }
    CloseHandle(busy_event);

    /* a thread of a lower priority that sleeps next to a busy one: it
     * waited for 2 s each time. The best of three rounds again. */
    stop = 0;
    HANDLE higher = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    DWORD below = ~0u;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (int round = 0; round < 3; round++) {
        DWORD from = GetTickCount();
        for (int i = 0; i < 10; i++)
            Sleep(10);
        from = GetTickCount() - from;
        if (from < below)
            below = from;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    stop = 1;
    WaitForSingleObject(higher, INFINITE);
    CloseHandle(higher);

    /* one that computes there, while a third thread wakes all the time: it
     * lost the rest of its turn to that one. Percent, the best of three. */
    LONG part = 0;
    HANDLE pair[2];
    stop = 0;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (int i = 0; i < 2; i++)
        pair[i] = CreateThread(NULL, 0, th_prio, (LPVOID)i, 0, NULL);
    SetThreadPriority(pair[0], THREAD_PRIORITY_BELOW_NORMAL);
    for (int round = 0; round < 3; round++) {
        LONG low = prio_spins[0], all = low + prio_spins[1];
        for (DWORD from = GetTickCount(); GetTickCount() - from < 400; )
            Sleep(4);
        low = prio_spins[0] - low;
        all = prio_spins[0] + prio_spins[1] - all;
        low = MulDiv(low, 100, all);
        if (low > part)
            part = low;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    stop = 1;
    WaitForMultipleObjects(2, pair, TRUE, INFINITE);
    CloseHandle(pair[0]);
    CloseHandle(pair[1]);
    ((UINT (WINAPI *)(UINT))(void *)GetProcAddress(mm, "timeEndPeriod"))(1);
    FreeLibrary(mm);
    say("W32TEST: ten signals of a busy thread, answered within 5 ms: ");
    say_num(most, 1);
    say("\r\n");
    if (most < 7)
        fail(159, "a thread that waits for a busy one's signal runs late");
    say("W32TEST: ten sleeps of 10 ms below a busy thread: ");
    say_num(below, 1);
    say(" ms\r\n");
    if (below > 400)
        fail(160, "a thread below the priority of a busy one hardly runs");
    say("W32TEST: percent of the CPU one level below a busy thread: ");
    say_num(part, 1);
    say("\r\n");
    if (part < 24)
        fail(161, "a thread below a busy one loses its turns to one that wakes");
    say("W32TEST: ten sleeps of 10 ms next to two busy threads: ");
    say_num(best, 1);
    say(" ms\r\n");
    if (best > 350)
        fail(158, "a thread that sleeps next to two busy ones runs late");

    char s[4] = "abc";
    if (!IsBadCodePtr(NULL) || IsBadCodePtr((FARPROC)turn_thread) || !IsBadCodePtr((FARPROC)0xA0000000))
        fail(155, "IsBadCodePtr");
    if (!IsBadStringPtrA(NULL, 4) || IsBadStringPtrA(s, 4) || !IsBadStringPtrA((LPCSTR)0xA0000000, 4))
        fail(155, "IsBadStringPtrA");
}

/* The timer next to a program that computes when nobody asked for a fine one:
 * it came every 55 ms, and each of ten sleeps took that long. Then the share
 * of the program with the active window (vendor call 32Eh, made here without
 * a window) against a copy of W32TEST that computes too: 65 to 80% of the CPU
 * on Windows 98 SE, about 80 here. The best of three rounds for both. */
static void front_test(void)
{
    HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "W32SPIN");
    volatile LONG *n = m ? MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    char line[] = "W32TEST.EXE /CSPIN";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!n || !CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(163, "a program that computes");
    while (!*n)
        Sleep(1);
    DWORD best = ~0u;
    for (int round = 0; round < 3; round++) {
        DWORD from = GetTickCount();
        for (int i = 0; i < 10; i++)
            Sleep(10);
        from = GetTickCount() - from;
        if (from < best)
            best = from;
    }

    void (WINAPI *front)(DWORD) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SetFront");
    LONG part = 0;
    stop = 0;
    if (front)
        front(GetCurrentThreadId());
    HANDLE own = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    for (int round = 0; front && round < 3; round++) {
        LONG a = spins, b = *n;
        Sleep(400);
        a = spins - a;
        a = MulDiv(a, 100, a + *n - b);
        if (a > part)
            part = a;
    }
    if (front)
        front(0);
    stop = 1;
    WaitForSingleObject(own, INFINITE);
    CloseHandle(own);
    n[1] = 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    UnmapViewOfFile((void *)n);
    CloseHandle(m);
    say("W32TEST: ten sleeps of 10 ms next to a busy program: ");
    say_num(best, 1);
    say(" ms\r\n");
    if (best > 350)
        fail(163, "a sleep next to a busy program waits for a slow timer");
    if (front) {
        say("W32TEST: percent of the CPU for the program in front: ");
        say_num(part, 1);
        say("\r\n");
        if (part < 60)
            fail(164, "the program in front gets no more than one behind it");
    }
}

/* PulseEvent next to a thread that computes: it gave every other thread a turn
 * before it returned, up to 20 ms for each busy one, and Need for Speed III's
 * reader could not keep up with the intro film. It lets go the threads that
 * wait at that moment, all for a manual event and one for an automatic one. */
static HANDLE pulse_man, pulse_auto, pulse_other;
static volatile LONG pulse_ready, pulse_got[4];

static DWORD WINAPI th_pulsed(LPVOID p)
{
    HANDLE any[2] = { pulse_other, pulse_man }, one = (int)p < 2 ? pulse_man : pulse_auto;
    InterlockedIncrement(&pulse_ready);
    pulse_got[(int)p] = 1 + (int)((int)p == 1 ? WaitForMultipleObjects(2, any, FALSE, 1000) :
                                                WaitForSingleObject(one, 1000));
    return 0;
}

static void pulse_test(void)
{
    HANDLE t[4];
    pulse_man = CreateEventA(NULL, TRUE, FALSE, NULL);
    pulse_auto = CreateEventA(NULL, FALSE, FALSE, NULL);
    pulse_other = CreateEventA(NULL, FALSE, FALSE, NULL);
    stop = 0;
    HANDLE busy = CreateThread(NULL, 0, th_busy, NULL, 0, NULL);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    DWORD took = GetTickCount();
    for (int i = 0; i < 20; i++)
        PulseEvent(pulse_man);
    took = GetTickCount() - took;
    for (int i = 0; i < 4; i++) {
        t[i] = CreateThread(NULL, 0, th_pulsed, (LPVOID)i, 0, NULL);
        SetThreadPriority(t[i], THREAD_PRIORITY_HIGHEST);
    }
    while (pulse_ready < 4)
        Sleep(1);
    Sleep(20);
    PulseEvent(pulse_man);
    PulseEvent(pulse_auto);
    DWORD late = WaitForSingleObject(pulse_man, 0) + WaitForSingleObject(pulse_auto, 0);
    WaitForMultipleObjects(4, t, TRUE, INFINITE);
    stop = 1;
    WaitForSingleObject(busy, INFINITE);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    for (int i = 0; i < 4; i++)
        CloseHandle(t[i]);
    CloseHandle(busy);
    CloseHandle(pulse_man);
    CloseHandle(pulse_auto);
    CloseHandle(pulse_other);
    say("W32TEST: twenty PulseEvent calls next to a busy thread: ");
    say_num(took, 1);
    say(" ms\r\n");
    if (took > 100)
        fail(165, "PulseEvent waits for a busy thread");
    if (pulse_got[0] != 1 + WAIT_OBJECT_0 || pulse_got[1] != 2 + WAIT_OBJECT_0 ||
        pulse_got[2] + pulse_got[3] != 2 + WAIT_OBJECT_0 + WAIT_TIMEOUT || late != 2 * WAIT_TIMEOUT)
        fail(165, "PulseEvent lets go other threads than those that wait");
}

static void mailslot_test(void)
{
    static const char name[] = "\\\\.\\mailslot\\w32test\\box";
    char b[16];
    DWORD n, next, count, max, wait;
    HANDLE to = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (to == INVALID_HANDLE_VALUE || WriteFile(to, "x", 1, &n, NULL) || GetLastError() != ERROR_FILE_NOT_FOUND)
        fail(110, "a mailslot is looked for when something is written");
    HANDLE box = CreateMailslotA(name, 8, 0, NULL);
    if (box == INVALID_HANDLE_VALUE)
        fail(110, "CreateMailslotA");
    if (CreateMailslotA("\\\\.\\MAILSLOT\\W32test\\Box", 8, 0, NULL) != INVALID_HANDLE_VALUE ||
        GetLastError() != ERROR_ALREADY_EXISTS)
        fail(110, "a second mailslot of the same name");
    n = 9;
    if (!ReadFile(box, b, sizeof b, &n, NULL) || n)
        fail(110, "an empty mailslot that does not wait reads as 0 bytes");
    if (!WriteFile(to, "one", 3, &n, NULL) || n != 3 || !WriteFile(to, "second", 6, &n, NULL) || n != 6)
        fail(110, "writing two messages");
    if (!WriteFile(to, "nine char", 9, &n, NULL))
        fail(110, "a message that is too long is lost without an error");
    if (!GetMailslotInfo(box, &max, &next, &count, &wait) || max != 8 || next != 3 || count != 2 || wait)
        fail(110, "GetMailslotInfo");
    if (ReadFile(box, b, 2, &n, NULL) || GetLastError() != ERROR_ACCESS_DENIED)
        fail(110, "a buffer smaller than the message");
    if (!ReadFile(box, b, sizeof b, &n, NULL) || n != 3 || !same(b, "one", 3) ||
        !ReadFile(box, b, sizeof b, &n, NULL) || n != 6 || !same(b, "second", 6))
        fail(110, "the messages one by one, in their order");
    if (WriteFile(box, b, 1, &n, NULL) || ReadFile(to, b, 1, &n, NULL))
        fail(110, "one end reads and the other writes");
    /* waiting: until the time is over, and until a message comes */
    SetMailslotInfo(box, 60);
    DWORD t = GetTickCount();
    if (ReadFile(box, b, sizeof b, &n, NULL) || GetLastError() != ERROR_ACCESS_DENIED || GetTickCount() - t < 50)
        fail(110, "a read that waits its time in vain");
    SetMailslotInfo(box, MAILSLOT_WAIT_FOREVER);
    HANDLE th = CreateThread(NULL, 0, slot_writer, to, 0, &n);
    if (!ReadFile(box, b, sizeof b, &n, NULL) || n != 4 || !same(b, "late", 4))
        fail(110, "a read that waits for a message");
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    CloseHandle(box);
    if (GetMailslotInfo(box, NULL, NULL, NULL, NULL) || WriteFile(to, "x", 1, &n, NULL))
        fail(110, "a closed mailslot is gone");
    CloseHandle(to);
    say("W32TEST: mailslots ok\r\n");
}

static void mapping_exit_test(void)
{
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, mapping_name);
    BYTE *p = h ? MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (!p || !CloseHandle(h))
        fail(144, "keep a view without an open mapping handle");
    *p = 17;
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    char line[] = "W32TEST.EXE /C9";
    DWORD code;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ||
        WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code)
        fail(144, "child views of a named mapping");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    h = OpenFileMappingA(FILE_MAP_READ, FALSE, mapping_name);
    if (!h || *p != 42 || !CloseHandle(h) || !UnmapViewOfFile(p))
        fail(144, "parent's view after child exit");
    h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, mapping_name);
    if (!h || GetLastError() == ERROR_ALREADY_EXISTS)
        fail(144, "recreate a named mapping after the last view");
    CloseHandle(h);
}

/* Windows 9x display HALs use this flag with VirtualAlloc. The child
 * returns the address of a shared allocation as its exit code. */
#define MEM_SHARED_ 0x08000000u

static void shared_virtual_test(void)
{
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    char line[] = "W32TEST.EXE /C7";
    DWORD code = 0;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ||
        WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(pi.hProcess, &code) || code < 0x80000000 || code >= 0xC0000000 || (code & 0xFFF))
        fail(126, "VirtualAlloc in the shared arena");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    BYTE *p = (BYTE *)code;
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(p, &mi, sizeof mi) || mi.AllocationBase != p || mi.RegionSize != 0x14000 ||
        mi.Type != MEM_PRIVATE || mi.State != MEM_COMMIT || mi.Protect != PAGE_READWRITE ||
        p[0] != 57 || p[0x138A7] != 79)
        fail(127, "shared allocation after its creator exits");
    if (!VirtualFree(p, 0, MEM_RELEASE) || !VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_FREE ||
        VirtualAlloc(p, 0x2000, MEM_SHARED_ | MEM_RESERVE, PAGE_READWRITE) != p ||
        !VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_RESERVE || mi.RegionSize != 0x2000 ||
        mi.Protect != PAGE_NOACCESS ||
        VirtualAlloc(p, 0x2000, MEM_COMMIT, PAGE_READWRITE) != p || p[0])
        fail(128, "reuse a shared reservation");
    p[0] = 66;
    if (!VirtualFree(p, 0x1000, MEM_DECOMMIT) ||
        !VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_RESERVE || mi.RegionSize != 0x1000 ||
        !VirtualQuery(p + 0x1000, &mi, sizeof mi) || mi.State != MEM_COMMIT || mi.AllocationBase != p ||
        VirtualAlloc(p, 0x1000, MEM_COMMIT, PAGE_READWRITE) != p || p[0] ||
        !VirtualFree(p, 0, MEM_RELEASE))
        fail(129, "decommit and release shared memory");
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    testmode = has(cmd, 't');
    int child = 0;
    {
        /* started by check 142 (limits_test) with no command line, and with one */
        char m[MAX_PATH], path[MAX_PATH];
        static const char spaced[] = "C:\\W32 SP\\W32TEST.EXE";
        if (GetModuleFileNameA(NULL, m, sizeof m) &&
            (!lstrcmpiA(m, spaced) || (GetLongPathNameA(m, path, sizeof path) && !lstrcmpiA(path, spaced)))) {
            parent_module_test();
            ExitProcess(lstrcmpA(cmd, "\"C:\\W32 SP\\W32TEST.EXE\"") && lstrcmpA(cmd, "\"C:\\W32 SP\\W32TEST.EXE\"  /Q") ? 1 : 0);
        }
    }
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 32) == 'c' && (p[2] | 32) == 'p' && (p[3] | 32) == 'u' &&
            (!p[4] || p[4] == ' ' || p[4] == '\t')) {
            cpu_test(1);
            ExitProcess(0);
        }
    if (lstrlenA(cmd) > 6 && !lstrcmpA(cmd + lstrlenA(cmd) - 6, "/CSPIN")) {  /* front_test: counts until told to stop */
        volatile LONG *n = MapViewOfFile(OpenFileMappingA(FILE_MAP_WRITE, FALSE, "W32SPIN"), FILE_MAP_WRITE, 0, 0, 0);
        while (n && !n[1])
            n[0]++;
        ExitProcess(0);
    }
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 'c' && p[2] >= '0' && p[2] <= '9')
            child = p[2] - '0' + 1;
    if (child == 4) {               /* /C3: an exception nobody takes */
        *(volatile int *)0xB0000010 = 1;
        ExitProcess(98);
    }
    if (child == 5) {               /* /C4: a thread whose stack is gone */
        __asm__ volatile("movl $0xA0000100, %esp\n\tpushl %eax");   /* nothing is mapped there */
        ExitProcess(98);
    }
    if (child == 10) {              /* /C9: mapping_exit_test */
        HANDLE h = OpenFileMappingA(FILE_MAP_WRITE, FALSE, mapping_name);
        BYTE *p = h ? MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, 0) : NULL;
        if (!p || *p != 17 || !UnmapViewOfFile(p))
            ExitProcess(1);
        p = MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, 0);
        if (!p || !CloseHandle(h))
            ExitProcess(2);
        *p = 42;
        ExitProcess(0);             /* leave the view mapped */
    }
    if (child == 9) {               /* /C8: shared_dll_test */
        if (GetModuleHandleA("W32TSHR.DLL"))
            ExitProcess(90);
        SetEnvironmentVariableA("W32TDLL", "1");
        if (LoadLibraryA("W32TSHR.DLL") || GetLastError() != ERROR_DLL_INIT_FAILED)
            ExitProcess(91);
        SetEnvironmentVariableA("W32TDLL", NULL);
        HMODULE h = LoadLibraryA("W32TSHR.DLL");
        int (*count)(void) = h ? (int (*)(void))GetProcAddress(h, "TdllCount") : NULL;
        int result = count ? count() : 0;
        if (!h || !FreeLibrary(h) || GetModuleHandleA("W32TSHR.DLL"))
            ExitProcess(92);
        /* This time let process exit release the child's reference. */
        if (LoadLibraryA("W32TSHR.DLL") != h)
            ExitProcess(93);
        ExitProcess(result);
    }
    if (child == 8) {               /* /C7: shared_virtual_test */
        BYTE *p = VirtualAlloc(NULL, 0x138A8, MEM_SHARED_ | MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (p) {
            p[0] = 57;
            p[0x138A7] = 79;
        }
        ExitProcess((DWORD)p);
    }
    if (child == 7) {               /* /C6: one of many (stress_test) */
        HANDLE go = OpenEventA(SYNCHRONIZE, FALSE, "W32STRESS");
        ExitProcess(go && WaitForSingleObject(go, 20000) == WAIT_OBJECT_0 ? 0 : 1);
    }
    if (child == 6) {               /* /C5: started in a directory of its own */
        char d[MAX_PATH];
        int bad = !GetCurrentDirectoryA(sizeof d, d) || lstrcmpiA(d, "C:\\SYSTEM");
        Sleep(300);                 /* the parent moves meanwhile */
        bad |= !GetCurrentDirectoryA(sizeof d, d) || lstrcmpiA(d, "C:\\SYSTEM");
        bad |= GetFileAttributesA("..\\W32TEST.EXE") == INVALID_FILE_ATTRIBUTES;
        ExitProcess(bad ? 1 : 0);
    }
    if (child) {
        /* a child process: its own image at the same base, its own data */
        char m[] = "W32TEST: child 0 running\r\n";
        m[15] = (char)('0' + child - 1);
        say(m);
        int bad = marker != 0 || GetModuleHandleA(NULL) != (HMODULE)0x400000;
        marker = child;
        char *h = HeapAlloc(GetProcessHeap(), 0, 5000);
        if (!h)
            bad = 1;
        Sleep(30);                  /* the parent and the other child run */
        if (marker != child)
            bad = 1;
        ExitProcess(bad ? 99 : 40 + (UINT)child);
    }
    say("W32TEST: Win32 console program running\r\n");
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE)
        fail(1, "GetStdHandle");

    /* heap */
    HANDLE ph = GetProcessHeap();
    char *a = HeapAlloc(ph, HEAP_ZERO_MEMORY, 100000);
    char *b = HeapAlloc(ph, 0, 33);
    if (!a || !b || a[99999] != 0)
        fail(2, "HeapAlloc");
    for (int i = 0; i < 100000; i++)
        a[i] = (char)i;
    a = HeapReAlloc(ph, 0, a, 200000);
    if (!a || a[99999] != (char)99999 || HeapSize(ph, 0, a) != 200000)
        fail(3, "HeapReAlloc");
    HeapFree(ph, 0, a);
    HeapFree(ph, 0, b);
    heap_test();
    heap_padding_test();
    heap_zero_test();
    heap_mix_test();
    heap_first_fit_test();

    /* VirtualAlloc: reserve, then commit inside */
    char *v = VirtualAlloc(NULL, 0x100000, MEM_RESERVE, PAGE_READWRITE);
    if (!v || ((DWORD)v & 0xFFF))
        fail(4, "VirtualAlloc reserve");
    char *c = VirtualAlloc(v + 0x2000, 0x1000, MEM_COMMIT, PAGE_READWRITE);
    if (c != v + 0x2000)
        fail(5, "VirtualAlloc commit");
    c[0] = 1;
    c[0xFFF] = 2;
    if (!VirtualFree(v, 0, MEM_RELEASE))
        fail(6, "VirtualFree");

    /* files */
    HANDLE f = CreateFileA("W32TEST.TMP", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        fail(7, "CreateFile");
    DWORD n;
    if (!WriteFile(f, "hello, win98rw", 14, &n, NULL) || n != 14)
        fail(8, "WriteFile");
    if (GetFileSize(f, NULL) != 14 || SetFilePointer(f, 7, NULL, FILE_BEGIN) != 7)
        fail(9, "GetFileSize/SetFilePointer");
    char rb[16] = { 0 };
    if (!ReadFile(f, rb, 16, &n, NULL) || n != 7 || rb[0] != 'w' || rb[6] != 'w')
        fail(10, "ReadFile");
    CloseHandle(f);
    WIN32_FIND_DATAA fd;
    HANDLE fh = FindFirstFileA("W32TEST.TMP", &fd);
    if (fh == INVALID_HANDLE_VALUE || fd.nFileSizeLow != 14)
        fail(11, "FindFirstFile");
    FindClose(fh);
    if (!CopyFileA("W32TEST.TMP", "W32COPY.TMP", TRUE) ||
        CopyFileA("W32TEST.TMP", "W32COPY.TMP", TRUE) || GetLastError() != ERROR_FILE_EXISTS)
        fail(121, "copy and refuse to replace");
    HFILE copy = _lopen("W32COPY.TMP", OF_READ);
    if (copy == HFILE_ERROR || _lread(copy, rb, 7) != 7 || _hread(copy, rb + 7, 9) != 7 ||
        _lread(copy, rb, 1) != 0 || rb[0] != 'h' || rb[7] != 'w' || rb[13] != 'w' ||
        _lclose(copy) || !DeleteFileA("W32COPY.TMP"))
        fail(122, "legacy reads of copied file");
    if (!DeleteFileA("W32TEST.TMP") || GetFileAttributesA("W32TEST.TMP") != INVALID_FILE_ATTRIBUTES)
        fail(12, "DeleteFile");
    delete_on_close_test();

    /* modules */
    HMODULE k = GetModuleHandleA("kernel32.dll");
    if ((DWORD)k != 0xBFF70000)
        fail(13, "GetModuleHandle(KERNEL32) is not at BFF70000");
    typedef DWORD (WINAPI *tick_t)(void);
    tick_t t = (tick_t)GetProcAddress(k, "GetTickCount");
    if (!t || (void *)t != (void *)GetTickCount || GetProcAddress(k, "NoSuchFunction"))
        fail(14, "GetProcAddress");
    char path[MAX_PATH];
    if (!GetModuleFileNameA(NULL, path, sizeof path) || !len(path))
        fail(15, "GetModuleFileName");
    if (GetModuleHandleA(NULL) != (HMODULE)0x400000)
        fail(16, "GetModuleHandle(NULL)");

    /* environment, version, time */
    char ev[64];
    if (!GetEnvironmentVariableA("BLASTER", ev, sizeof ev) || ev[0] != 'A')
        fail(17, "GetEnvironmentVariable");
    if ((GetVersion() & 0x8000FFFF) != 0x80000A04)
        fail(18, "GetVersion is not Windows 98");
    cpu_test(0);
    DWORD t0 = GetTickCount();
    Sleep(120);
    if (GetTickCount() - t0 < 100)
        fail(19, "Sleep/GetTickCount");
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (st.wYear < 1980 || st.wMonth < 1 || st.wMonth > 12)
        fail(20, "GetLocalTime");

    /* TLS and the TIB */
    DWORD ti = TlsAlloc();
    TlsSetValue(ti, (LPVOID)0x1234);
    if (ti == TLS_OUT_OF_INDEXES || TlsGetValue(ti) != (LPVOID)0x1234)
        fail(21, "TLS");
    DWORD self, seh;
    __asm__ volatile("movl %%fs:0x18, %0\n movl %%fs:0, %1" : "=r"(self), "=r"(seh));
    if (!self || seh != 0xFFFFFFFF)
        fail(22, "TIB at FS");
    /* the slots lie in the TIB from 88h, 80 of them: 3dfx's Glide 3 reads its own there */
    if (*(LPVOID *)(self + 0x88 + ti * 4) != (LPVOID)0x1234)
        fail(21, "a TLS slot in the TIB");
    SetLastError(0);
    if (TlsSetValue(80, NULL) || GetLastError() != ERROR_INVALID_PARAMETER || !TlsSetValue(79, NULL))
        fail(21, "80 TLS slots");

    /* processes: two children of this program run beside each other */
    marker = 77;
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi[2];
    char line[2][32] = { "W32TEST.EXE /C1", "W32TEST.EXE /C2" };
    if (testmode)
        line[0][15] = line[1][15] = ' ', line[0][16] = line[1][16] = '/', line[0][17] = line[1][17] = 'T';
    for (int i = 0; i < 2; i++)
        if (!CreateProcessA(NULL, line[i], NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi[i]))
            fail(23, "CreateProcessA of a Win32 program");
    DWORD code = 0;
    if (!GetExitCodeProcess(pi[0].hProcess, &code) || code != STILL_ACTIVE ||
        WaitForSingleObject(pi[0].hProcess, 0) != WAIT_TIMEOUT)
        fail(24, "a new process is not running");
    if (pi[0].dwProcessId == pi[1].dwProcessId || pi[0].dwProcessId == GetCurrentProcessId())
        fail(25, "process ids");
    for (int i = 0; i < 2; i++) {
        if (WaitForSingleObject(pi[i].hProcess, INFINITE) != WAIT_OBJECT_0)
            fail(26, "WaitForSingleObject on a process");
        if (!GetExitCodeProcess(pi[i].hProcess, &code) || code != 42 + (DWORD)i)
            fail(27, "a child's exit code (99: it saw our memory)");
        CloseHandle(pi[i].hThread);
        CloseHandle(pi[i].hProcess);
    }
    if (marker != 77)
        fail(28, "a child changed our memory");
    shared_virtual_test();
    mapping_exit_test();

    threads_test();
    flat_fs_test();
    fpu_threads();
    context_test();
    seh_test();
    memory_test();
    loader_test();
    limits_test();
    stress_test();

    /* a fault nobody takes ends only that process */
    char c3[24] = "W32TEST.EXE /C3";
    PROCESS_INFORMATION p3;
    if (!CreateProcessA(NULL, c3, NULL, NULL, FALSE, 0, NULL, NULL, &si, &p3) ||
        WaitForSingleObject(p3.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(p3.hProcess, &code) || code != EXCEPTION_ACCESS_VIOLATION)
        fail(47, "an unhandled exception ends its process");
    CloseHandle(p3.hThread);
    CloseHandle(p3.hProcess);

    /* the host's calls with pointers that are not the program's memory
     * (unmapped, or the kernel's): a fault of the caller, which it can
     * handle like any other */
    after = 0;
    if (guarded(host_call, (void *)0xA0000000, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(63, "a host call with an unmapped pointer must fault the caller");
    if (guarded(host_call, NOWHERE, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(63, "a host call with a pointer to the host's own mappings must fault the caller");
    if (guarded(host_call, (void *)0xC0101000, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(64, "a host call with a kernel pointer must fault the caller");
    /* the structure of a real-mode call: read before the call, written
     * after it */
    after = 0;
    if (guarded(rm_call_at, (void *)0xA0000000, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(79, "a real-mode call with an unmapped structure must fault the caller");
    if (guarded(rm_call_at, (void *)0xC0101000, catch_it) != 1 || after ||
        seen.ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
        fail(79, "a real-mode call with its structure in the kernel must fault the caller");
    /* a thread with no usable stack ends its process, nobody else */
    char c4[24] = "W32TEST.EXE /C4";
    if (!CreateProcessA(NULL, c4, NULL, NULL, FALSE, 0, NULL, NULL, &si, &p3) ||
        WaitForSingleObject(p3.hProcess, 10000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(p3.hProcess, &code) || code != 0xC00000FD)
        fail(65, "a thread without a stack ends its process");
    CloseHandle(p3.hThread);
    CloseHandle(p3.hProcess);

    installer_test();
    long_names();
    long_basis_test();
    short_case_test();
    driver_helpers();
    win98_extras();
    timer_test();
    clock_test();
    sse_test();
    convert_test();
    mailslot_test();
    turn_and_view_test();
    front_test();
    pulse_test();

    say("W32TEST: PASS\r\n");
    ExitProcess(0);
}
