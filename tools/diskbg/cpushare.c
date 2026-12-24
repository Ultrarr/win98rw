/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08e: how the processor is divided between programs of one priority, for
 * Windows 98 too. Each case runs this program's work against one or two
 * copies of the program that only compute, next to a thread that sleeps
 * and wakes (or none). A share is the work done against what the same work
 * does alone in the same time. The sleeping thread's own share, and how
 * late it was, are printed too. Run through PROBE=CPUSHARE scripts/wndgap.sh. */
#include <windows.h>

#define ALONE_MS 600
#define TEST_MS 1000
#define PEERS 2

struct meter { volatile DWORD work, runs, gap; };
static struct shared {
    volatile DWORD active, stop;                /* bit n: peer n works */
    volatile DWORD kind;                        /* on what (calls[]) */
    volatile DWORD ready[PEERS];
    struct meter m[PEERS];
} *s;
static volatile DWORD quit, ticks, late, late_sum, nap, spin, set_at;
static HANDLE signal;                    /* wakes the thread instead of its time (SIGNAL) */
#define SIGNAL 0x80000000u              /* in nap: the working program sets signal every so many ms */
static DWORD (WINAPI *ms)(void);

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}

static void check(int ok, const char *what)
{
    if (!ok) {
        char line[200];
        wsprintfA(line, "CPUSHARE FAIL %s error=%lu\r\n", what, GetLastError());
        emit(line);
        ExitProcess(1);
    }
}

/* about 0.1 ms on a 486 at 33 MHz, in the program's own code */
static void chunk(void)
{
    for (volatile int i = 0; i < 600; i++)
        ;
}

/* one unit of work was done: count it, and the times others ran in between */
static void did(struct meter *m, DWORD *last)
{
    DWORD now = ms(), gap = now - *last;
    *last = now;
    ++m->work;
    if (gap >= 5) {
        ++m->runs;
        if (gap > m->gap)
            m->gap = gap;
    }
}

/* what a program does that waits for something in a loop: units of about
 * 100 short calls, so the clock in did() weighs little */
static CRITICAL_SECTION cs;
static DWORD tls;
#define UNIT(name, call) static void name(void) { for (int i = 0; i < 100; i++) { call; } }
UNIT(call_tick, GetTickCount())
UNIT(call_time, ms())
UNIT(call_qpc, LARGE_INTEGER c; QueryPerformanceCounter(&c))
UNIT(call_key, GetAsyncKeyState(VK_SPACE))
UNIT(call_cursor, POINT p; GetCursorPos(&p))
UNIT(call_crit, EnterCriticalSection(&cs); LeaveCriticalSection(&cs))
UNIT(call_self, GetCurrentThreadId())
UNIT(call_tls, TlsGetValue(tls))
UNIT(call_error, SetLastError(GetLastError()))
UNIT(call_lock, static LONG n; InterlockedIncrement(&n))
UNIT(call_heap, HeapFree(GetProcessHeap(), 0, HeapAlloc(GetProcessHeap(), 0, 32)))
UNIT(call_systime, SYSTEMTIME c; GetSystemTime(&c))
UNIT(call_metric, GetSystemMetrics(SM_CXSCREEN))
UNIT(call_event, WaitForSingleObject(GetCurrentProcess(), 0))
static const struct { const char *name; void (*fn)(void); } calls[] = {
    { "compute", chunk }, { "GetTickCount", call_tick }, { "timeGetTime", call_time },
    { "QueryPerformanceCounter", call_qpc }, { "GetAsyncKeyState", call_key }, { "GetCursorPos", call_cursor },
    { "CriticalSection", call_crit }, { "GetCurrentThreadId", call_self }, { "TlsGetValue", call_tls },
    { "LastError", call_error }, { "Interlocked", call_lock }, { "HeapAlloc", call_heap },
    { "GetSystemTime", call_systime }, { "GetSystemMetrics", call_metric }, { "Wait0", call_event },
};
#define NCALLS (sizeof calls / sizeof calls[0])

static void peer(int n)
{
    s->ready[n] = 1;
    while (!s->stop) {
        if (!(s->active >> n & 1)) {
            Sleep(5);
            continue;
        }
        DWORD last = ms();
        while (s->active >> n & 1) {
            calls[s->kind].fn();
            did(&s->m[n], &last);
        }
    }
}

static DWORD WINAPI sleeper(void *arg)
{
    (void)arg;
    while (!quit) {
        if (!nap) {
            Sleep(20);
            continue;
        }
        DWORD t = ms(), n = nap, dt;
        if (n & SIGNAL) {
            if (WaitForSingleObject(signal, 100) != WAIT_OBJECT_0)
                continue;
            t = set_at;
            n = 0;
        } else {
            Sleep(n);
        }
        dt = ms() - t;
        if (dt > n) {
            late_sum += dt - n;
            if (dt - n > late)
                late = dt - n;
        }
        ++ticks;
        for (DWORD i = spin; i; i--)
            chunk();
    }
    return 0;
}

#define W 600
#define H 400
static HDC dc, mem;
static HWND top;

static void work_compute(void) { chunk(); }
static void work_small(void)            /* short calls, one after another */
{
    static int i;
    ++i;
    BitBlt(dc, i * 7 % (W - 32), i * 5 % (H - 32), 32, 32, mem, 0, 0, SRCCOPY);
}
static void work_long(void) { BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY); }
static void work_rop(void) { BitBlt(mem, 0, 0, W, H, mem, 3, 2, 0x00B8074A); }  /* PSDPxax: a long call */
static void work_send(void) { SendMessageA(top, WM_USER, 0, 0); }

static const struct { const char *name; void (*fn)(void); } works[] = {
    { "compute", work_compute }, { "blt-small", work_small }, { "blt-screen", work_long },
    { "blt-rop", work_rop }, { "send", work_send },
};
#define NWORKS (sizeof works / sizeof works[0])

/* the sleeping thread: how long it sleeps, its priority, what it computes then */
static const struct { const char *name; DWORD nap; int prio; DWORD spin; } naps[] = {
    { "none", 0, 0, 0 },
    { "critical-10", 10, THREAD_PRIORITY_TIME_CRITICAL, 0 },
    { "critical-7", 7, THREAD_PRIORITY_TIME_CRITICAL, 0 },
    { "critical-30", 30, THREAD_PRIORITY_TIME_CRITICAL, 0 },
    { "critical-10-busy", 10, THREAD_PRIORITY_TIME_CRITICAL, 20 },
    { "normal-10", 10, THREAD_PRIORITY_NORMAL, 0 },
    { "normal-10-busy", 10, THREAD_PRIORITY_NORMAL, 50 },
    { "normal-1-busy", 1, THREAD_PRIORITY_NORMAL, 150 },
    { "signal-30", SIGNAL | 30, THREAD_PRIORITY_NORMAL, 0 },
};
#define NNAPS (sizeof naps / sizeof naps[0])

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

/* fn for time ms: the work of a second, times 10 */
static DWORD measure(void (*fn)(void), DWORD time, struct meter *m)
{
    m->work = m->runs = m->gap = 0;
    DWORD t = ms(), last = t, now;
    do {
        fn();
        did(m, &last);
        now = last;
        if ((nap & SIGNAL) && now - set_at >= (nap & ~SIGNAL)) {
            set_at = now;
            SetEvent(signal);
        }
    } while (now - t < time);
    return m->work * 10000 / (now - t);
}

/* what peer 0 does alone, now that s->kind is set */
static DWORD peer_alone(void)
{
    s->m[0].work = 0;
    s->active = 1;
    DWORD t = ms();
    Sleep(ALONE_MS / 2);
    s->active = 0;
    DWORD r = s->m[0].work * 10000 / (ms() - t);
    check(r != 0, "peer alone");
    return r;
}

static void case_(HANDLE tick, unsigned w, unsigned n, int peers, const DWORD *alone, DWORD palone)
{
    struct meter me;
    char line[400];
    pump();
    SetThreadPriority(tick, naps[n].prio);
    spin = naps[n].spin;
    nap = naps[n].nap;
    Sleep(50);
    for (int i = 0; i < PEERS; i++)
        s->m[i].work = s->m[i].runs = s->m[i].gap = 0;
    ticks = late = late_sum = 0;
    s->active = (1u << peers) - 1;
    DWORD t = ms(), r = measure(works[w].fn, TEST_MS, &me), dt = ms() - t;
    s->active = 0;
    DWORD p0 = s->m[0].work * 10000 / dt, p1 = s->m[1].work * 10000 / dt;
    DWORD woke = ticks, own = woke * spin * 10000 / dt;
    nap = 0;
    wsprintfA(line, "CPUSHARE %s sleeper=%s peers=%d x %s share=%lu peer=%lu peer2=%lu runs=%lu gap_ms=%lu peer_gap_ms=%lu ticks=%lu late_ms=%lu late_avg=%lu own=%lu\r\n",
              works[w].name, naps[n].name, peers, calls[s->kind].name, (r * 100 + alone[w] / 2) / alone[w], (p0 * 100 + palone / 2) / palone,
              (p1 * 100 + palone / 2) / palone, me.runs, me.gap, s->m[0].gap, woke, late,
              woke ? late_sum / woke : 0, (own * 100 + alone[0] / 2) / alone[0]);
    emit(line);
    Sleep(50);
}

void WINAPI start(void)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "CpuShare");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    check(s != NULL, "view");
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL, get = mm ? GetProcAddress(mm, "timeGetTime") : NULL;
    check(period && get, "WINMM");
    ms = (DWORD (WINAPI *)(void))get;
    ((UINT (WINAPI *)(UINT))period)(1);
    const char *cl = GetCommandLineA();
    int len = lstrlenA(cl);
    InitializeCriticalSection(&cs);
    tls = TlsAlloc();
    if (len > 5 && cl[len - 5] == 'p' && cl[len - 4] == 'e') {
        peer(cl[len - 1] - '0');
        ExitProcess(0);
    }
    emit("CPUSHARE start\r\n");
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL),
                     .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1), .hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                     .lpszClassName = "CpuShare" };
    check(RegisterClassA(&wc) != 0, "class");
    top = CreateWindowExA(WS_EX_TOPMOST, "CpuShare", "Share", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    check(top != NULL, "window");
    dc = GetDC(top);
    mem = CreateCompatibleDC(dc);
    check(dc && mem && SelectObject(mem, CreateCompatibleBitmap(dc, W, H)), "bitmap");
    PatBlt(mem, 0, 0, W, H, WHITENESS);
    char self[MAX_PATH], cmd[] = "CPUSHARE peer0";
    GetModuleFileNameA(NULL, self, sizeof self);
    for (int i = 0; i < PEERS; i++) {
        STARTUPINFOA si = { .cb = sizeof si };
        PROCESS_INFORMATION pi;
        cmd[sizeof cmd - 2] = (char)('0' + i);
        check(CreateProcessA(self, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "peer");
        while (!s->ready[i])
            Sleep(5);
    }
    DWORD id;                           /* Windows 98 wants a place for it */
    signal = CreateEventA(NULL, FALSE, FALSE, NULL);
    check(signal != NULL, "event");
    HANDLE tick = CreateThread(NULL, 0, sleeper, NULL, 0, &id);
    check(tick != NULL, "sleeper");
    for (DWORD t = GetTickCount(); GetTickCount() - t < 2000; Sleep(10))
        pump();                         /* the desktop has settled */

    struct meter me;
    DWORD alone[NWORKS], palone;
    for (unsigned i = 0; i < NWORKS; i++) {
        alone[i] = measure(works[i].fn, ALONE_MS, &me);
        check(alone[i] != 0, works[i].name);
    }
    palone = peer_alone();
    char line[200];
    wsprintfA(line, "CPUSHARE alone units in 10 s: %lu %lu %lu %lu %lu, peer %lu\r\n", alone[0], alone[1], alone[2], alone[3], alone[4], palone);
    emit(line);

    for (unsigned w = 0; w < NWORKS; w++)
        for (unsigned n = 0; n < NNAPS; n++)
            if (w < 3 || n < 2)
                case_(tick, w, n, 1, alone, palone);
    for (unsigned n = 0; n < NNAPS; n++)
        if (n < 2 || naps[n].prio == THREAD_PRIORITY_NORMAL)
            case_(tick, 0, n, 2, alone, palone);
    case_(tick, 1, 0, 2, alone, palone);
    case_(tick, 1, 1, 2, alone, palone);
    for (unsigned k = 1; k < NCALLS; k++) {
        s->kind = k;
        palone = peer_alone();
        case_(tick, 0, 0, 1, alone, palone);
        case_(tick, 1, 1, 1, alone, palone);
    }
    s->stop = quit = 1;
    Sleep(100);
    emit("CPUSHARE done\r\n");
    ExitProcess(0);
}
