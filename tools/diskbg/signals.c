/* SPDX-License-Identifier: GPL-2.0-or-later */
/* H08e: how soon a thread runs that waits for a signal of a busy one, for
 * Windows 98 too. The busy thread computes and never waits. Now and then it
 * signals (an event, a semaphore, a mutex, a message...) and computes on.
 * For each kind of signal, priority and place of the waiting thread (same
 * or other process) a line says how long the waiting thread took to run,
 * and how often it ran before the signalling call had returned. More cases:
 * a thread that computes after each signal, several waiting threads (who is
 * first), waits with a time. Run through PROBE=SIGNALS scripts/wndgap.sh. */
#include <windows.h>

#define ROUNDS 12
#define NQ 4                            /* threads of the order cases */
enum { EVENT, MANUAL, SEM, MUTEX, PULSE, ALL, POST, TPOST, NOTIFY, MSGWAIT, RESUME, CRIT, APC, ENDED, NKINDS };
static const char *const kinds[] = { "SetEvent", "SetEvent-manual", "ReleaseSemaphore", "ReleaseMutex", "PulseEvent",
    "WaitForMultiple-all", "PostMessage", "PostThreadMessage", "SendNotifyMessage", "MsgWait-event", "ResumeThread",
    "LeaveCriticalSection", "QueueUserAPC", "Sleep-10" };
#define TIMED ENDED                     /* no signal: a wait with a time next to a busy thread */

/* shared with the copy of this program that waits in the other-process cases */
static struct shared {
    volatile LONG kind, burn, quit;     /* what to wait for, ms to compute after it */
    volatile DWORD tid;
    volatile HWND wnd;
    volatile LONG waits, woke;          /* waits begun, waits over */
    volatile LONG inside;               /* 1: the signalling call has not returned */
    volatile LONG before;               /* ran while inside */
    volatile LONGLONG at, sent;
} *s;
static HANDLE ev, man, sem, mut, never, both[2];
static CRITICAL_SECTION cs;
static volatile LONG owns;              /* the busy thread's turn to hold the mutex or section */
static DWORD unit;                      /* loops of a ms */

static void emit(const char *p)
{
    for (; *p; ++p)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*p));
}
static void fail(const char *what)
{
    char line[120];
    wsprintfA(line, "SIGNALS FAIL %s error=%lu\r\n", what, GetLastError());
    emit(line);
    ExitProcess(1);
}
static LONGLONG now(void) { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; }
/* tenths of a ms; the counter runs at the timer chip's 1193182 Hz */
static LONG tenths(LONGLONG d) { return (LONG)d * 10 / 1193; }
static void loops(DWORD n) { for (volatile DWORD i = n; i; i--) ; }
static void burn_ms(DWORD n) { while (n--) loops(unit); }

static void note(void)
{
    s->at = now();
    if (s->inside)
        s->before++;
    if (s->burn)
        burn_ms((DWORD)s->burn);
    s->woke++;
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_USER)
        note();
    return DefWindowProcA(h, m, w, l);
}
static void CALLBACK apc(ULONG_PTR a) { (void)a; note(); }

/* the waiting thread */
static DWORD WINAPI waiter(void *arg)
{
    MSG m;
    (void)arg;
    s->wnd = CreateWindowExA(0, "Signals", "", WS_POPUP, 0, 0, 1, 1, NULL, NULL, GetModuleHandleA(NULL), NULL);
    PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);
    s->tid = GetCurrentThreadId();
    while (!s->quit) {
        LONG k = s->kind;
        s->waits++;
        switch (k) {
        case EVENT: case PULSE: WaitForSingleObject(ev, INFINITE); note(); break;
        case MANUAL: WaitForSingleObject(man, INFINITE); note(); ResetEvent(man); break;
        case SEM: WaitForSingleObject(sem, INFINITE); note(); break;
        case ALL: WaitForMultipleObjects(2, both, TRUE, INFINITE); note(); break;
        case MUTEX:
            WaitForSingleObject(mut, INFINITE);
            note();
            ReleaseMutex(mut);
            while (!owns && s->kind == k) Sleep(1);
            break;
        case CRIT:
            EnterCriticalSection(&cs);
            note();
            LeaveCriticalSection(&cs);
            while (!owns && s->kind == k) Sleep(1);
            break;
        case MSGWAIT:
            if (MsgWaitForMultipleObjects(1, &ev, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0)
                note();
            else
                while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) ;
            break;
        case RESUME: SuspendThread(GetCurrentThread()); note(); break;
        case APC: SleepEx(INFINITE, TRUE); break;
        case TIMED: { LONGLONG t = now(); Sleep(10); s->sent = t + 11932; note(); break; }
        default:
            if (GetMessageA(&m, NULL, 0, 0) > 0) {
                if (m.message == WM_APP)
                    note();
                DispatchMessageA(&m);
            }
        }
    }
    return 0;
}

static HANDLE wthread;
static void signal_(LONG k)
{
    s->sent = now();
    s->inside = 1;
    switch (k) {
    case EVENT: case MSGWAIT: SetEvent(ev); break;
    case MANUAL: SetEvent(man); break;
    case SEM: ReleaseSemaphore(sem, 1, NULL); break;
    case MUTEX: ReleaseMutex(mut); break;
    case PULSE: PulseEvent(ev); break;
    case ALL: SetEvent(both[0]); SetEvent(both[1]); break;
    case POST: PostMessageA(s->wnd, WM_USER, 0, 0); break;
    case TPOST: PostThreadMessageA(s->tid, WM_APP, 0, 0); break;
    case NOTIFY: SendNotifyMessageA(s->wnd, WM_USER, 0, 0); break;
    case RESUME: ResumeThread(wthread); break;
    case CRIT: LeaveCriticalSection(&cs); break;
    case APC: QueueUserAPC((PAPCFUNC)apc, wthread, 0); break;
    }
    s->inside = 0;
}

/* the waiting thread leaves the wait it is in and begins the next kind */
static void next_kind(LONG k)
{
    LONG old = s->kind, was = s->waits;
    if (old == k)
        return;
    s->kind = k;
    s->burn = 0;
    if (old != TIMED && old != MUTEX && old != CRIT)
        signal_(old == NOTIFY ? TPOST : old);   /* GetMessage does not return for a sent message */
    for (int i = 0; i < 200 && s->waits == was; i++)
        Sleep(10);
    if (s->waits == was)
        fail(kinds[old]);
    Sleep(30);
}

static void one(LONG k, int prio, const char *where, DWORD burn)
{
    char line[300];
    LONG sum = 0, most = 0, least = 0x7FFFFFFF, lost = 0, gap = 0;
    if (k == MUTEX || k == CRIT) {      /* the busy thread has to own it before the other one waits */
        owns = 1;
        if (k == MUTEX) WaitForSingleObject(mut, INFINITE); else EnterCriticalSection(&cs);
    }
    next_kind(k);
    if (wthread)
        SetThreadPriority(wthread, prio);
    s->burn = (LONG)burn;
    burn_ms(40);
    s->before = 0;
    for (int i = 0; i < ROUNDS; i++) {
        if (i && (k == MUTEX || k == CRIT)) {
            if (k == MUTEX) WaitForSingleObject(mut, INFINITE); else EnterCriticalSection(&cs);
            owns = 1;
            Sleep(10);
        }
        burn_ms(9 + (DWORD)i * 5 % 23); /* at any place in the quantum */
        LONG was = s->woke;
        if (k == MUTEX || k == CRIT)
            owns = 0;
        if (k != TIMED)
            signal_(k);
        LONGLONG t = now(), last = t, n;
        do {
            loops(unit / 10);
            n = now();
            if (tenths(n - last) > gap) gap = tenths(n - last);
            last = n;
        } while (s->woke == was && n - t < 1193182 / 2);
        if (s->woke == was) {
            lost++;
            continue;
        }
        LONG d = tenths(s->at - s->sent);
        sum += d;
        if (d > most) most = d;
        if (d < least) least = d;
    }
    s->burn = 0;
    if (lost == ROUNDS) least = 0;
    wsprintfA(line, "SIGNALS %s prio=%d %s burn=%lu avg=%ld min=%ld max=%ld before=%ld lost=%ld busy_gap=%ld\r\n", kinds[k], prio, where, burn,
              lost < ROUNDS ? sum / (ROUNDS - lost) : -1, least, most, s->before, lost, gap);
    emit(line);
}

/* who is first of several that wait for one object */
static HANDLE qobj;
static volatile LONG qn, qgo;
static volatile char order[NQ + 1];
static DWORD WINAPI queued(void *arg)
{
    WaitForSingleObject(qobj, INFINITE);
    order[qn++] = (char)('A' + (int)arg);
    if (qgo == 2)
        ReleaseMutex(qobj);
    return 0;
}
static void orders(const char *name, int kind, const int *prio)
{
    char line[200];
    HANDLE t[NQ];
    DWORD id;
    qobj = kind == 0 ? CreateEventA(NULL, FALSE, FALSE, NULL) : kind == 1 ? CreateEventA(NULL, TRUE, FALSE, NULL) :
           kind == 2 ? CreateMutexA(NULL, TRUE, NULL) : CreateSemaphoreA(NULL, 0, NQ, NULL);
    qgo = kind;
    qn = 0;
    for (int i = 0; i < NQ; i++) {
        t[i] = CreateThread(NULL, 0, queued, (void *)i, CREATE_SUSPENDED, &id);
        SetThreadPriority(t[i], prio[i]);
        ResumeThread(t[i]);
        Sleep(120);                     /* they wait one after another, longer than anybody looks again */
    }
    burn_ms(5);
    if (kind == 0)
        for (int i = 0; i < NQ; i++) {
            SetEvent(qobj);
            burn_ms(70);
        }
    else if (kind == 1) SetEvent(qobj);
    else if (kind == 2) ReleaseMutex(qobj);
    else if (kind == 3) ReleaseSemaphore(qobj, NQ, NULL);
    else for (int i = 0; i < NQ; i++) ReleaseSemaphore(qobj, 1, NULL);
    LONG at_once = qn;
    burn_ms(100);
    LONG n = qn;
    Sleep(300);
    order[qn] = 0;
    wsprintfA(line, "SIGNALS order %s prio=%d,%d,%d,%d order=%s by_return=%ld next_to_busy=%ld\r\n", name, prio[0], prio[1], prio[2], prio[3],
              (char *)order, at_once, n);
    emit(line);
    for (int i = 0; i < NQ; i++) CloseHandle(t[i]);
    CloseHandle(qobj);
}

/* the CPU's shares: this thread computes and signals every few ms, the
 * other one computes a while after each signal */
static void share(DWORD every, DWORD burn)
{
    char line[200];
    next_kind(EVENT);
    SetThreadPriority(wthread, 0);
    s->burn = (LONG)burn;
    LONG was = s->woke, sent = 0;
    DWORD mine = 0;
    LONGLONG t = now(), sig = t, n;
    do {
        loops(unit / 10);
        mine++;
        n = now();
        if (n - sig >= (LONGLONG)every * 1193) {
            sig = n;
            sent++;
            SetEvent(ev);
        }
    } while (n - t < 1193182);
    s->burn = 0;
    LONG d = tenths(n - t);
    wsprintfA(line, "SIGNALS share every=%lu burn=%lu busy=%lu waiter=%ld signals=%ld runs=%ld\r\n", every, burn,
              mine * 100 / (DWORD)d, (s->woke - was) * (LONG)burn * 1000 / d, sent, s->woke - was);
    emit(line);
    Sleep(50);
}

/* two threads that take turns with a lock: how often it changes hands */
static int lock_kind;                   /* 0: a mutex, 1: a critical section */
static volatile LONG laps[2], hands, last_owner, over;
static void lap(int me)
{
    if (lock_kind) EnterCriticalSection(&cs); else WaitForSingleObject(mut, INFINITE);
    if (last_owner != me) {
        last_owner = me;
        hands++;
    }
    burn_ms(1);
    if (lock_kind) LeaveCriticalSection(&cs); else ReleaseMutex(mut);
    burn_ms(1);
    laps[me]++;
}
static DWORD WINAPI lapper(void *arg)
{
    (void)arg;
    while (!over) lap(1);
    return 0;
}
static void contend(int kind, int prio)
{
    char line[200];
    DWORD id;
    lock_kind = kind;
    laps[0] = laps[1] = hands = last_owner = over = 0;
    HANDLE t = CreateThread(NULL, 0, lapper, NULL, CREATE_SUSPENDED, &id);
    SetThreadPriority(t, prio);
    ResumeThread(t);
    LONGLONG a = now();
    while (now() - a < 1193182) lap(0);
    LONG x = laps[0], y = laps[1], h = hands;
    over = 1;
    WaitForSingleObject(t, 3000);
    CloseHandle(t);
    wsprintfA(line, "SIGNALS lock %s prio=%d laps=%ld,%ld hands=%ld\r\n", kind ? "CriticalSection" : "Mutex", prio, x, y, h);
    emit(line);
}

/* how soon a new thread begins */
static volatile LONG began, in_call;
static volatile LONGLONG began_at;
static DWORD WINAPI beginner(void *arg) { (void)arg; began_at = now(); began = 1 + in_call; return 0; }
static void create(void)
{
    char line[200];
    LONG sum = 0, most = 0, before = 0;
    for (int i = 0; i < ROUNDS; i++) {
        DWORD id;
        burn_ms(9 + (DWORD)i * 5 % 23);
        began = 0;
        in_call = 1;
        LONGLONG t = now();
        HANDLE h = CreateThread(NULL, 0, beginner, NULL, 0, &id);
        in_call = 0;
        while (!began) loops(unit / 10);
        LONG d = tenths(began_at - t);
        before += began == 2;
        sum += d;
        if (d > most) most = d;
        WaitForSingleObject(h, 1000);
        CloseHandle(h);
    }
    wsprintfA(line, "SIGNALS CreateThread avg=%ld max=%ld before=%ld\r\n", sum / ROUNDS, most, before);
    emit(line);
}

/* many messages in a row to a thread that waits for them */
static void flood(DWORD tid)
{
    char line[200];
    next_kind(TPOST);
    SetThreadPriority(wthread, 0);
    s->before = 0;
    burn_ms(30);
    LONG was = s->woke;
    LONGLONG t = now();
    for (int i = 0; i < 300; i++) {
        s->inside = 1;
        PostThreadMessageA(tid, WM_APP, 0, 0);
        s->inside = 0;
    }
    LONG d = tenths(now() - t), n = s->woke - was;
    while (s->woke - was < 300 && now() - t < 1193182 * 2) loops(unit / 10);
    wsprintfA(line, "SIGNALS flood posts=300 time=%ld handled_by_then=%ld all_after=%ld lost=%ld\r\n", d, n, tenths(now() - t), 300 - (s->woke - was));
    emit(line);
}

static BOOL objects(void)
{
    ev = CreateEventA(NULL, FALSE, FALSE, "SigEv");
    man = CreateEventA(NULL, TRUE, FALSE, "SigMan");
    sem = CreateSemaphoreA(NULL, 0, 100, "SigSem");
    mut = CreateMutexA(NULL, FALSE, "SigMut");
    both[0] = CreateEventA(NULL, FALSE, FALSE, "SigB0");
    both[1] = CreateEventA(NULL, FALSE, FALSE, "SigB1");
    never = CreateEventA(NULL, TRUE, FALSE, NULL);
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 4096, "SigShare");
    s = map ? MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 4096) : NULL;
    return ev && man && sem && mut && both[0] && both[1] && never && s;
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    int len = lstrlenA(cl);
    HMODULE mm = LoadLibraryA("WINMM.DLL");
    FARPROC period = mm ? GetProcAddress(mm, "timeBeginPeriod") : NULL;
    if (!objects() || !period)
        fail("objects");
    InitializeCriticalSection(&cs);
    WNDCLASSA wc = { .lpfnWndProc = proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "Signals" };
    if (!RegisterClassA(&wc))
        fail("class");
    if (len > 5 && cl[len - 1] == 'r' && cl[len - 2] == 'e') {      /* ...waiter */
        waiter(NULL);
        ExitProcess(0);
    }
    emit("SIGNALS start\r\n");
    ((UINT (WINAPI *)(UINT))period)(1);
    MSG m;
    for (DWORD t = GetTickCount(); GetTickCount() - t < 2000; Sleep(10))
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) ;
    LONG d = 0;
    for (int i = 0; i < 3; i++) {       /* the fastest of three */
        LONGLONG t = now();
        loops(100000);
        LONG x = tenths(now() - t);
        if (!i || x < d) d = x;
    }
    unit = 1000000 / (DWORD)d;

    DWORD id;
    wthread = CreateThread(NULL, 0, waiter, NULL, 0, &id);
    if (!wthread)
        fail("thread");
    while (!s->tid || !s->waits) Sleep(10);
    static const int prios[] = { 0, 1, 2, -1 };
    for (int p = 0; p < 4; p++)
        for (LONG k = 0; k < NKINDS; k++)
            if (p == 0 || k == EVENT || k == SEM || k == MUTEX || k == POST || k == TIMED)
                one(k, prios[p], "same", 0);
    for (DWORD b = 5; b <= 45; b += 20)
        one(EVENT, 0, "same", b);
    one(POST, 0, "same", 5);
    static const DWORD sh[][2] = { { 5, 0 }, { 5, 2 }, { 10, 4 }, { 10, 8 }, { 10, 15 }, { 30, 10 }, { 30, 25 }, { 30, 40 }, { 2, 1 } };
    for (unsigned i = 0; i < sizeof sh / sizeof *sh; i++)
        share(sh[i][0], sh[i][1]);
    flood(s->tid);
    next_kind(EVENT);
    s->quit = 1;
    SetEvent(ev);
    WaitForSingleObject(wthread, 1000);
    wthread = NULL;

    create();
    for (int k = 0; k < 4; k++)
        contend(k & 1, k >> 1);

    static const char *const names[] = { "SetEvent-x4", "SetEvent-manual", "ReleaseMutex", "ReleaseSemaphore-4", "ReleaseSemaphore-x4" };
    static const int equal[NQ] = { 0, 0, 0, 0 }, mixed[NQ] = { 0, -1, 1, 0 };
    for (int k = 0; k < 5; k++) {
        orders(names[k], k, equal);
        orders(names[k], k, mixed);
    }

    s->quit = 0;
    s->tid = 0;
    s->waits = 0;
    char self[MAX_PATH], cmd[] = "SIGNALS waiter";
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    GetModuleFileNameA(NULL, self, sizeof self);
    if (!CreateProcessA(self, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail("other process");
    while (!s->tid || !s->waits) Sleep(10);
    for (LONG k = 0; k < NKINDS; k++)
        if (k != RESUME && k != CRIT && k != APC && k != MUTEX)
            one(k, 0, "other", 0);
    next_kind(EVENT);
    s->quit = 1;
    SetEvent(ev);
    emit("SIGNALS done\r\n");
    ExitProcess(0);
}
