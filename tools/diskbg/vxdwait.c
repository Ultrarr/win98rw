/* SPDX-License-Identifier: GPL-2.0-or-later */
/* G10a: trace to QEMU debugcon. Run one instance on a disposable boot. */
#include <windows.h>

static HANDLE ready, go, peer;
static void note(const char *s)
{
    for (; *s; ++s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static void require(int ok)
{
    if (!ok) {
        note(" G10a FAIL\r\n");
        ExitProcess(1);
    }
}

/* Read after joining the peer, including an entry after the fallback. */
static void report(HANDLE h, DWORD thread)
{
    struct {
        DWORD source, signals, returns, gates, peers;
    } r = { 0 };
    DWORD n = 0;
    require(DeviceIoControl(h, 4, NULL, 0, &r, sizeof r, &n, NULL) && n == sizeof r);
    require(r.signals == 1 && r.returns == 1 && r.gates == thread && r.peers == thread);
    require(r.source == 'T' || (thread && r.source == 'P'));
    note(r.source == 'P' ? " source=peer" : " source=timer");
    note(" signals=1 returns=1\r\n");
}

static DWORD WINAPI signal_thread(void *arg)
{
    DWORD n;
    if (!SetEvent(ready) || WaitForSingleObject(go, 5000) != WAIT_OBJECT_0)
        return 1;
    return !DeviceIoControl(peer, 3, NULL, 0, NULL, 0, &n, NULL);
}

void WINAPI start(void)
{
    note("G10a open\r\n");
    HANDLE h = CreateFileA("\\\\.\\C:\\WAITVXD.VXD", 0, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_DELETE_ON_CLOSE, NULL);
    require(h != INVALID_HANDLE_VALUE);
    DWORD n;
    note("G10a event ");
    require(DeviceIoControl(h, 1, NULL, 0, NULL, 0, &n, NULL));
    report(h, 0);
    peer = CreateFileA("\\\\.\\WAITVXD", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    require(peer != INVALID_HANDLE_VALUE);
    ready = CreateEventA(NULL, FALSE, FALSE, NULL);
    go = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD (WINAPI *open_vxd_handle)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    require(ready && go && open_vxd_handle);
    DWORD event = open_vxd_handle(go);
    require(event != 0);
    HANDLE t = CreateThread(NULL, 0, signal_thread, NULL, 0, NULL);
    require(t && WaitForSingleObject(ready, 5000) == WAIT_OBJECT_0);
    /* Only the driver's delayed callback can wake the peer. */
    note("G10a thread ");
    require(DeviceIoControl(h, 2, &event, sizeof event, NULL, 0, &n, NULL));
    DWORD result;
    require(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0 &&
            GetExitCodeThread(t, &result) && !result);
    report(h, 1);
    CloseHandle(t);
    CloseHandle(ready);
    CloseHandle(go);
    CloseHandle(peer);
    CloseHandle(h);
    note("\r\nG10a done\r\n");
    ExitProcess(0);
}
