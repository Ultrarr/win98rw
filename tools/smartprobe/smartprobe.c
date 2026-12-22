/* SMRTPROB.EXE - what "\\.\SMARTVSD" answers to a disk monitoring
 * program: the version block, IDENTIFY, and the SMART commands with and
 * without data, for the drives 0 to 4 and for requests that must fail.
 * The same program runs on Windows 98 SE and on win98rw, both with
 * SMARTVSD.VXD in SYSTEM\IOSUBSYS. The structures and codes are those of
 * the public "SMART IOCTL API Specification". The log goes to
 * C:\SMRTPROB.LOG and the emulator debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define GET_VERSION 0x074080
#define SEND_COMMAND 0x07C084
#define RCV_DATA 0x07C088

#pragma pack(push, 1)
struct request {
    DWORD size;
    BYTE features, count, sector, cyl_low, cyl_high, head, command, res;
    BYTE drive, res1[3];
    DWORD res2[4];
    BYTE data[512];
};
struct reply {
    DWORD size;
    BYTE driver_error, ide_error, res[2];
    DWORD res1[2];
    BYTE data[512 + 16];
};
#pragma pack(pop)

enum { IN_SIZE = 32, OUT_SIZE = 16 };

static HANDLE log_file;
static char line[400];

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(void)
{
    DWORD n;
    WriteFile(log_file, line, (DWORD)lstrlenA(line), &n, NULL);
    WriteFile(log_file, "\r\n", 2, &n, NULL);
    FlushFileBuffers(log_file);
    for (const char *s = line; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void dump(const char *what, const BYTE *b, int n)
{
    int at = wsprintfA(line, "SP   %s", what);
    for (int i = 0; i < n; i++)
        at += wsprintfA(line + at, " %02x", b[i]);
    note();
}

/* The driver refuses a reply whose reserved fields are not zero on entry. */
static void version(HANDLE dev, DWORD room, BYTE fill)
{
    BYTE v[32];
    DWORD got = 0x55555555;
    memset(v, fill, sizeof v);
    SetLastError(0);
    BOOL ok = DeviceIoControl(dev, GET_VERSION, NULL, 0, v, room, &got, NULL);
    wsprintfA(line, "SP version, room %lu, filled %02x: ok %d error %lu bytes %lu", room, fill, ok, ok ? 0 : GetLastError(), got);
    note();
    dump("block", v, 28);
}

/* A command for one drive. The reply is summed rather than printed:
 * the drive's model and serial number differ between machines. */
static void command(HANDLE dev, const char *what, DWORD code, BYTE cmd, BYTE features, BYTE drive, DWORD room)
{
    static struct request q;
    static struct reply r;
    DWORD got = 0x55555555, sum = 0, used = 0;
    memset(&q, 0, sizeof q);
    memset(&r, 0, OUT_SIZE);
    memset(r.data, 0xCC, sizeof r.data);
    q.size = code == RCV_DATA ? 512 : 0;
    q.features = features;
    q.count = q.sector = 1;
    if (cmd == 0xB0) {
        q.cyl_low = 0x4F;
        q.cyl_high = 0xC2;
    }
    q.head = (BYTE)(0xA0 | (drive & 1) << 4);
    q.command = cmd;
    q.drive = drive;
    SetLastError(0);
    DWORD t = GetTickCount();
    BOOL ok = DeviceIoControl(dev, code, &q, IN_SIZE, &r, room, &got, NULL);
    DWORD err = ok ? 0 : GetLastError();
    t = GetTickCount() - t;
    for (int i = 0; i < 512; i++)
        sum += r.data[i];
    for (int i = 0; i < 528; i++)
        if (r.data[i] != 0xCC)
            used = i + 1;
    wsprintfA(line, "SP %s, drive %u, room %lu: ok %d error %lu bytes %lu, data to %lu sum %lx%s", what, drive, room, ok,
              err, got, used, sum, t > 1000 ? " SLOW" : "");
    note();
    dump("header", (BYTE *)&r, OUT_SIZE);
    dump("data", r.data, 24);
}

void WINAPI start(void)
{
    HANDLE dev;
    log_file = CreateFileA("C:\\SMRTPROB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    dev = CreateFileA("\\\\.\\SMARTVSD", 0, 0, NULL, CREATE_NEW, 0, NULL);
    wsprintfA(line, "SP open: %s, error %lu", dev == INVALID_HANDLE_VALUE ? "failed" : "ok",
              dev == INVALID_HANDLE_VALUE ? GetLastError() : 0);
    note();
    if (dev != INVALID_HANDLE_VALUE) {
        version(dev, 24, 0);
        version(dev, 23, 0);
        version(dev, 28, 0);
        version(dev, 24, 0xCC);
        for (BYTE d = 0; d < 5; d++) {
            command(dev, "identify", RCV_DATA, 0xEC, 0, d, 528);
            command(dev, "packet identify", RCV_DATA, 0xA1, 0, d, 528);
            command(dev, "enable", SEND_COMMAND, 0xB0, 0xD8, d, 16);
            command(dev, "attributes", RCV_DATA, 0xB0, 0xD0, d, 528);
            command(dev, "thresholds", RCV_DATA, 0xB0, 0xD1, d, 528);
            command(dev, "autosave on", SEND_COMMAND, 0xB0, 0xD2, d, 16);
            command(dev, "return status", SEND_COMMAND, 0xB0, 0xDA, d, 24);
        }
        command(dev, "identify, small reply", RCV_DATA, 0xEC, 0, 0, 100);
        command(dev, "read sector", RCV_DATA, 0x20, 0, 0, 528);
        command(dev, "bad subcommand", RCV_DATA, 0xB0, 0x77, 0, 528);
        command(dev, "bad subcommand", SEND_COMMAND, 0xB0, 0x77, 0, 16);
        command(dev, "disable", SEND_COMMAND, 0xB0, 0xD9, 0, 16);
        command(dev, "attributes while off", RCV_DATA, 0xB0, 0xD0, 0, 528);
        command(dev, "enable", SEND_COMMAND, 0xB0, 0xD8, 0, 16);
        CloseHandle(dev);
    }
    wsprintfA(line, "SMRTPROB: done");
    note();
    CloseHandle(log_file);
    ExitProcess(0);
}
