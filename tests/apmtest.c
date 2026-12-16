/* APMTEST.EXE - power management through the APM BIOS (kernel/apm.c,
 * KERNEL32's power calls, USER32's WM_POWERBROADCAST, docs/cleanroom/
 * apm.md). On QEMU, SeaBIOS is an APM 1.2 BIOS on mains without a battery
 * whose standby and suspend come straight back, so the whole path runs:
 *   - the connection (1.2) and GetSystemPowerStatus from 530Ah;
 *   - SetSystemPowerState: the programs asked, told, the machine asleep
 *     and woken (PBT_APMQUERYSTANDBY, PBT_APMSTANDBY, PBT_APMRESUMESTANDBY),
 *     a program saying no (PBT_APMQUERYSUSPENDFAILED);
 *   - the BIOS's events, made by the kernel's test call (463h EBX=10000h
 *     | code): power status change, battery low, an OEM event, a suspend
 *     request granted, a standby request refused, a critical suspend;
 *   - the clock still runs after each sleep (the PIC and PIT set again).
 * "APMTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/platform.h"

typedef unsigned int u32;

static int check_no;

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "APMTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

/* the kernel's vendor entry ("W98RW", INT 2Fh AX=168Ah) */
static struct { u32 off; unsigned short sel; } __attribute__((packed)) ventry;

static int vendor_init(void)
{
    u32 eax = 0x168A, edi = 0;
    unsigned short es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return 0;
    ventry.sel = es;
    ventry.off = edi;
    return 1;
}

static u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 esi)
{
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

/* ------------------------------------------------ the window's messages */

#define LOG_MAX 32
static WPARAM got[LOG_MAX];
static LPARAM got_lp[LOG_MAX];
static int ngot, deny;

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_POWERBROADCAST) {
        if (ngot < LOG_MAX) {
            got[ngot] = wp;
            got_lp[ngot] = lp;
        }
        ngot++;
        if (deny && (wp == PBT_APMQUERYSUSPEND || wp == PBT_APMQUERYSTANDBY))
            return BROADCAST_QUERY_DENY;
        return TRUE;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* messages (sent ones too) until n arrived or ms went by */
static int wait_for(int n, DWORD ms)
{
    DWORD t0 = GetTickCount();
    while (ngot < n && GetTickCount() - t0 < ms) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 20, QS_ALLINPUT);
    }
    return ngot >= n;
}

/* the messages got are exactly these (and no more come in 300 ms) */
static int got_is(const WPARAM *want, int n)
{
    wait_for(n, 3000);
    wait_for(n + 1, 300);
    if (ngot != n)
        return 0;
    for (int i = 0; i < n; i++)
        if (got[i] != want[i])
            return 0;
    return 1;
}

static void reset(void) { ngot = 0; }

/* the clock and the timer still run: 100 ms pass as 100 ms */
static void clock_runs(const char *after)
{
    DWORD t0 = GetTickCount();
    Sleep(100);
    DWORD d = GetTickCount() - t0;
    CHECK(d >= 90 && d < 1000, "after %s: Sleep(100) took %u ms", after, d);
    SYSTEMTIME st;
    GetLocalTime(&st);
    CHECK(st.wYear >= 2000, "after %s: the date is %u", after, st.wYear);
}

static void bios_event(u32 code)
{
    u32 b = 0x10000 | code;
    CHECK(vendor(W98RW_APM_SET_STATE, &b, NULL, NULL, 0) == 0, "463h event %x", code);
}

void __stdcall start(void)
{
    CHECK(vendor_init(), "no W98RW vendor entry");
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL"), u32m = GetModuleHandleA("USER32.DLL");
    DWORD (WINAPI *apm_ver)(void) = (void *)GetProcAddress(k32, "W98RW_ApmVersion");
    CHECK(apm_ver, "KERNEL32 has no W98RW_ApmVersion");
    DWORD v = apm_ver();
    CHECK(v >= 0x0100 && v <= 0x0102, "APM version %x", v);
    u32 b = 0;
    CHECK(vendor(W98RW_APM_VERSION, &b, NULL, NULL, 0) == 0 && (b & 0xFFFF) == v && (b >> 16 & 2), "460h: %x", b);
    note("APM %u.%u, BIOS flags %x", v >> 8, v & 0xFF, b >> 16);

    SYSTEM_POWER_STATUS s;
    CHECK(GetSystemPowerStatus(&s), "GetSystemPowerStatus");
    u32 c = 0;
    b = 0;
    CHECK(vendor(W98RW_APM_STATUS, &b, &c, NULL, 0) == 0, "461h");
    note("530Ah: AC %x status %x flag %x %u%%, time %x; AC %u flag %u %u%% life %d",
         b & 0xFF, b >> 8 & 0xFF, b >> 16 & 0xFF, b >> 24, c, s.ACLineStatus, s.BatteryFlag,
         s.BatteryLifePercent, (int)s.BatteryLifeTime);
    CHECK(s.ACLineStatus == ((b & 0xFF) <= 1 ? (b & 0xFF) : 255), "ACLineStatus %u", s.ACLineStatus);
    if ((b >> 16 & 0xFF) == 0x80) {    /* SeaBIOS: no battery */
        CHECK(s.BatteryFlag == 128 && s.BatteryLifePercent == 255 && s.BatteryLifeTime == (DWORD)-1,
              "no battery: flag %u, %u%%, %d s", s.BatteryFlag, s.BatteryLifePercent, (int)s.BatteryLifeTime);
    }
    CHECK(SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED) == ES_CONTINUOUS, "SetThreadExecutionState");
    CHECK(SetThreadExecutionState(ES_CONTINUOUS) == (ES_CONTINUOUS | ES_SYSTEM_REQUIRED), "SetThreadExecutionState 2");

    WNDCLASSA wc = { 0, proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "APMTEST" };
    CHECK(RegisterClassA(&wc), "RegisterClass");
    HWND w = CreateWindowExA(0, "APMTEST", "APMTEST", WS_POPUP, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);
    CHECK(w, "CreateWindow");
    LPTHREAD_START_ROUTINE pt = (void *)GetProcAddress(u32m, "W98RW_PowerThread");
    CHECK(pt, "USER32 has no W98RW_PowerThread");
    DWORD tid;
    HANDLE th = CreateThread(NULL, 0, pt, NULL, 0, &tid);
    CHECK(th, "CreateThread");
    Sleep(200);                     /* it waits for the kernel's events now */

    /* standby: asked, told, woken */
    reset();
    CHECK(SetSystemPowerState(FALSE, FALSE), "SetSystemPowerState(standby) failed: %u", GetLastError());
    static const WPARAM standby[] = { PBT_APMQUERYSTANDBY, PBT_APMSTANDBY, PBT_APMRESUMESTANDBY };
    CHECK(got_is(standby, 3), "standby: %d messages: %d %d %d", ngot, (int)got[0], (int)got[1], (int)got[2]);
    CHECK(got_lp[0] & 1, "PBT_APMQUERYSTANDBY without the UI flag");
    clock_runs("standby");
    note("standby: asked, told, woke");

    /* suspend refused */
    reset();
    deny = 1;
    CHECK(!SetSystemPowerState(TRUE, FALSE), "SetSystemPowerState(suspend) went on although refused");
    static const WPARAM refused[] = { PBT_APMQUERYSUSPEND, PBT_APMQUERYSUSPENDFAILED };
    CHECK(got_is(refused, 2), "refused: %d messages: %d %d", ngot, (int)got[0], (int)got[1]);
    deny = 0;

    /* forced suspend: not asked */
    reset();
    CHECK(SetSystemPowerState(TRUE, TRUE), "SetSystemPowerState(suspend, force) failed");
    static const WPARAM forced[] = { PBT_APMSUSPEND, PBT_APMRESUMESUSPEND };
    CHECK(got_is(forced, 2), "forced: %d messages: %d %d", ngot, (int)got[0], (int)got[1]);
    clock_runs("suspend");
    note("suspend: refused by a program, then forced");

    /* the BIOS's events */
    reset();
    bios_event(0x0006);
    bios_event(0x0005);
    bios_event(0x0401);
    static const WPARAM notes[] = { PBT_APMPOWERSTATUSCHANGE, PBT_APMBATTERYLOW, PBT_APMOEMEVENT };
    CHECK(got_is(notes, 3), "events: %d messages: %d %d %d", ngot, (int)got[0], (int)got[1], (int)got[2]);
    CHECK(got_lp[2] == 0x0401, "PBT_APMOEMEVENT lParam %x", (u32)got_lp[2]);

    reset();
    bios_event(0x000A);             /* user suspend request */
    static const WPARAM req[] = { PBT_APMQUERYSUSPEND, PBT_APMSUSPEND, PBT_APMRESUMESUSPEND };
    CHECK(got_is(req, 3), "suspend request: %d messages: %d %d %d", ngot, (int)got[0], (int)got[1], (int)got[2]);
    clock_runs("the BIOS's suspend request");

    reset();
    deny = 1;
    bios_event(0x0001);             /* system standby request, refused */
    static const WPARAM req2[] = { PBT_APMQUERYSTANDBY, PBT_APMQUERYSTANDBYFAILED };
    CHECK(got_is(req2, 2), "refused standby request: %d messages: %d %d", ngot, (int)got[0], (int)got[1]);
    deny = 0;

    reset();
    bios_event(0x0008);             /* critical suspend: not asked */
    static const WPARAM crit[] = { PBT_APMSUSPEND, PBT_APMRESUMECRITICAL };
    CHECK(got_is(crit, 2), "critical suspend: %d messages: %d %d", ngot, (int)got[0], (int)got[1]);
    clock_runs("critical suspend");
    note("BIOS events: status, battery low, OEM, requests granted and refused, critical suspend");

    DestroyWindow(w);
    note("PASS");
    ExitProcess(0);
}
