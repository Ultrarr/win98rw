/* APPYTEST.EXE - what VxDs do at application time (docs/cleanroom/
 * vxd-services.md, section 21) and the installable drivers of SYSTEM.INI's
 * [boot] drivers= line (docs/cleanroom/win16-thunks.md, section 10), with
 * APPYTST.VXD next to it and APPYDRV.DRV where 16-bit Windows finds it.
 * It runs under the shell of win98rw and of Windows 98 SE.
 *   /T  results to the debug console; the exit code is the failed check
 *   /O  what loads with Windows: APPYDRV.DRV must be loaded and enabled
 *       already (it is in drivers=), APPYREF.DRV before it, which refuses
 *       DRV_LOAD, must be gone, and the VxD (a static one)
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "appytest.h"

static int check_no, failed;

static void out(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "APPYTEST: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

static void check(int ok, const char *what)
{
    check_no++;
    if (!ok) {
        note("FAIL %d: %s", check_no, what);
        if (!failed)
            failed = check_no;
    }
}

static int msgs;
static WPARAM got_wp;
static LPARAM got_lp;

static LRESULT WINAPI proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == APPY_MSG) {
        msgs++;
        got_wp = wp;
        got_lp = lp;
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void show(const char *name, const struct appy_event *e)
{
    note("%s: %s, %x, %x", name, e->seq ? "called" : "not called", e->a, e->b);
}

void __stdcall start(void)
{
    int want_drv = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 'o')
            want_drv = 1;
    WNDCLASSA wc = { .lpfnWndProc = proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "APPYTEST" };
    RegisterClassA(&wc);
    HWND w = CreateWindowA("APPYTEST", "APPYTEST", WS_POPUP, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);
    HWND gone = CreateWindowA("APPYTEST", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);
    DestroyWindow(gone);
    HANDLE h = CreateFileA(want_drv ? "\\\\.\\APPYTST" : "\\\\.\\APPYTST.VXD", 0, 0, NULL, OPEN_EXISTING,
                           want_drv ? 0 : FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        note("FAIL: APPYTST.VXD did not load, error %d", (int)GetLastError());
        ExitProcess(99);
    }
    static struct appy_results r;
    DWORD n, in[2] = { (DWORD)w, (DWORD)gone }, t0 = GetTickCount();
    int during = 0;                     /* we ran while the VxD waited for its 16-bit call */
    if (!DeviceIoControl(h, APPY_START, in, sizeof in, NULL, 0, &n, NULL))
        note("FAIL: start, error %d", (int)GetLastError());
    note("the call returned with %d event(s) done", DeviceIoControl(h, APPY_READ, NULL, 0, &r, sizeof r, &n, NULL) ? (int)r.seq : -1);
    while (GetTickCount() - t0 < 15000) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        DeviceIoControl(h, APPY_READ, NULL, 0, &r, sizeof r, &n, NULL);
        during += r.in_call != 0;
        if (r.finished && r.nested.seq && r.timeout.seq && r.null.seq && r.badpost.seq && r.badpost2.seq && r.timer.seq && msgs)
            break;
        Sleep(10);
    }
    note("time slice %d ms, set %d, back %d", r.slice, r.slice_set, r.slice_back);
    note("%d devices, the first %x, this one %d", r.ddbs > 10, r.ddb_first, r.ddb_self);
    note("nested V86: from V86 %d, in it %d, after %d; INT 12h %d KB, far call %x, registers back %d",
         !!(r.nest_before & 0x20000), !!(r.nest_in & 0x20000), !!(r.nest_after & 0x20000), r.nest_kb, r.nest_far, r.nest_same);
    note("application time available %d, in the callback %d", r.available != 0, r.available_in != 0);
    show("cancelled", &r.never);
    show("main", &r.main);
    show("ring 0", &r.ring0);
    show("timeout 10 s", &r.timeout);
    show("timeout 50 ms in a call", &r.late);
    show("nested", &r.nested);
    show("post", &r.post);
    show("post to a window that is gone", &r.badpost);
    show("post to no window", &r.badpost2);
    show("post WM_NULL", &r.null);
    show("thread time-out", &(struct appy_event){ r.timer.seq, r.timer.a, r.timer.b == r.thread });
    note("order: main %d, timeout %d, late %d, nested %d, end %d", r.main.seq, r.timeout.seq, r.late.seq, r.nested.seq, r.finished);
    note("LoadLibrary %d, missing %d; addresses %d %d, missing %x", r.h > 32, r.h_missing, r.p_name != 0,
         r.p_ord == r.p_name, r.p_missing);
    note("CallDll %x %x %x, no DLL %x, no function %x", r.r_name, r.r_ord, r.r_raw, r.r_missing_dll, r.r_missing_proc);
    note("LocalAllocEx string %d %d %x -> %x, zeroed %d %d %x", r.s_ptr >> 16 != 0, r.s_lin != 0, r.s_text, r.s_result,
         r.z_ptr >> 16 != 0, r.z_lin != 0, r.z_or);
    note("the 16-bit wait took %d ms or more: %d; others ran: %d", 300, r.sleep >= 300, during != 0);
    note("DRV_ENABLEs %d; the refused driver %s; messages %d, %x, %x", r.enabled, r.refused ? "is loaded" : "is gone", msgs, (unsigned)got_wp, (unsigned)got_lp);

    check(r.slice && r.slice_set == 7 && r.slice_back == r.slice, "time slice granularity");
    check(r.ddbs > 10 && r.ddb_first == 1 && r.ddb_self, "device list");
    check(!(r.nest_before & 0x20000) && (r.nest_in & 0x20000) && !(r.nest_after & 0x20000) && r.nest_kb >= 512 &&
          r.nest_kb <= 640 && r.nest_far == 0x5678 && r.nest_same, "nested V86 execution from protected mode");
    check(r.timer_ok && r.timer.seq && r.timer.a == 0xAA && r.timer.b == r.thread, "thread time-out");
    check(r.available && r.available_in, "application time available");
    check(!r.never.seq, "cancelled event");
    check(r.main.seq && r.main.a == 0x1234 && !r.main.b, "callback");
    check(r.ring0.seq && r.ring0.a == 0x55, "ring 0 event");
    check(r.timeout.seq && r.timeout.a == 0x66 && !(r.timeout.b & 2), "event before its time-out");
    check(r.late.seq && r.late.a == 0x88, "event with a time-out during a call");
    check(r.nested.seq && r.nested.a == 0x99 && r.nested.seq > r.main.seq, "event made in a callback");
    check(r.post.seq && r.post.a && r.post.b == 0x77 && msgs == 1 && got_wp == 0x1111 && got_lp == 0x22223333, "posted message");
    check(r.badpost.seq && r.badpost.a && r.badpost.b == 0x78 && r.badpost2.seq && r.badpost2.b == 0x7A, "message to no window");
    check(r.null.seq && r.null.a && r.null.b == 0x79, "WM_NULL");
    check(r.h > 32 && r.h_missing == 2, "LoadLibrary");
    check(r.p_name && r.p_name == r.p_ord && !r.p_missing, "GetProcAddress");
    check(r.r_name == 0x10302 && r.r_ord == 0x10302 && r.r_raw == 0x10302, "CallDll");
    check(r.r_missing_dll == 2 && !r.r_missing_proc, "CallDll without a DLL or function");
    check(r.s_ptr && r.s_text == 0x70706148 && r.s_result == 0x00050048, "string for 16-bit code");
    check(r.z_ptr && r.z_lin && !r.z_or, "zeroed block");
    check(r.sleep >= 300 && during, "others run during a 16-bit call");
    check(!want_drv || r.enabled, "driver of drivers= is loaded");
    check(!r.refused, "driver that refused DRV_LOAD is gone");
    CloseHandle(h);
    note(failed ? "FAIL" : "PASS");
    ExitProcess((UINT)failed);
}
