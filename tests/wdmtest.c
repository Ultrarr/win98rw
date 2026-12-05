/* WDMTEST.EXE - a Win32 program talking to a WDM driver (docs/WDM.md):
 * TESTWDM.SYS on QEMU's edu device, through CreateFile("\\.\TESTWDM"),
 * DeviceIoControl with buffered, direct and neither I/O, WriteFile and
 * ReadFile, and CloseHandle; then it asks the driver for the checks it
 * made itself (the device's registers, interrupt and DMA, timers,
 * threads, work items). Last, NTKTEST.VXD reports how NTKERN's VxD
 * services answered a plain VxD. "WDMTEST /T" writes to the debug console; the
 * exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "wdm/testwdm.h"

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
    lstrcpyA(b, "WDMTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d, error %d)", check_no, __LINE__, (int)GetLastError()); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

static unsigned char big[8192];

void __stdcall start(void)
{
    HANDLE h = CreateFileA("\\\\.\\NOSUCHDEV", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "a device nobody made opened");
    h = CreateFileA("\\\\.\\TESTWDM", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "\\\\.\\TESTWDM did not open");

    struct tw_results r;
    DWORD n = 0;
    CHECK(DeviceIoControl(h, IOCTL_TW_RESULTS, NULL, 0, &r, sizeof r, &n, NULL) && n == sizeof r, "results");
    note("driver checks %x passed, %x failed, %u interrupts, edu %x", (unsigned)r.passed, (unsigned)r.failed,
         (unsigned)r.interrupts, (unsigned)r.ident);
    CHECK(r.passed == TW_ALL && !r.failed, "the driver's own checks");
    CHECK(r.creates == 1, "IRP_MJ_CREATE");
    CHECK(!DeviceIoControl(h, IOCTL_TW_RESULTS, NULL, 0, &r, 4, &n, NULL) &&
          GetLastError() == ERROR_INSUFFICIENT_BUFFER, "a short buffer");

    DWORD v = 10;
    CHECK(DeviceIoControl(h, IOCTL_TW_FACTORIAL, &v, 4, &v, 4, &n, NULL) && n == 4 && v == 3628800,
          "the device's factorial: %u", (unsigned)v);

    DWORD seed = 0x41;
    CHECK(DeviceIoControl(h, IOCTL_TW_PATTERN, &seed, 4, big + 100, 6000, &n, NULL) && n == 6000, "direct I/O");
    for (int i = 0; i < 6000; i++)
        CHECK(big[100 + i] == (unsigned char)(0x41 + i), "direct I/O byte %d", i);

    char echo[32];
    CHECK(DeviceIoControl(h, IOCTL_TW_ECHO, "neither I/O", 12, echo, sizeof echo, &n, NULL) && n == 12 &&
          !lstrcmpA(echo, "neither I/O"), "neither I/O");

    CHECK(DeviceIoControl(h, IOCTL_TW_DMA, NULL, 0, NULL, 0, &n, NULL), "DMA from a program's call");

    CHECK(WriteFile(h, "WDM!", 4, &n, NULL) && n == 4, "WriteFile");
    char back[8] = { 0 };
    CHECK(ReadFile(h, back, sizeof back, &n, NULL) && n == 4 && (unsigned char)back[0] == ('W' ^ 0xFF) &&
          (unsigned char)back[3] == ('!' ^ 0xFF), "ReadFile");

    CHECK(!DeviceIoControl(h, 0x12345678, NULL, 0, NULL, 0, &n, NULL) && GetLastError() == ERROR_INVALID_FUNCTION,
          "an unknown request");
    CHECK(CloseHandle(h), "CloseHandle");

    h = CreateFileA("\\\\.\\TESTWDM", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "reopen");
    CHECK(DeviceIoControl(h, IOCTL_TW_RESULTS, NULL, 0, &r, sizeof r, &n, NULL), "results again");
    CHECK(r.creates == 2 && r.closes == 1, "CREATE and CLOSE: %u, %u", (unsigned)r.creates, (unsigned)r.closes);
    CloseHandle(h);
    note("interrupt, DMA and requests through TESTWDM.SYS");

    /* NTKTEST.VXD, a plain VxD on NTKERN's VxD services: what it saw at
     * Device_Init, then the same services through NTOSKRNL to TESTWDM */
    h = CreateFileA("\\\\.\\NTKTEST", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "\\\\.\\NTKTEST did not open");
    DWORD bits[2] = { 0, ~0u };
    CHECK(DeviceIoControl(h, 1, NULL, 0, bits, sizeof bits, &n, NULL) && n == 8, "NTKTEST 1");
    note("NTKERN's VxD services without NTOSKRNL: %x passed, %x failed", (unsigned)bits[0], (unsigned)bits[1]);
    CHECK(bits[0] == NB_ALL && !bits[1], "NTKERN's VxD services at Device_Init");
    bits[0] = 0, bits[1] = ~0u;
    CHECK(DeviceIoControl(h, 2, NULL, 0, bits, sizeof bits, &n, NULL) && n == 8, "NTKTEST 2");
    note("NTKERN's VxD services through NTOSKRNL: %x passed, %x failed", (unsigned)bits[0], (unsigned)bits[1]);
    CHECK(bits[0] == NF_ALL && !bits[1], "NTKERN's VxD services with TESTWDM.SYS");
    CloseHandle(h);
    note("PASS");
    ExitProcess(0);
}
