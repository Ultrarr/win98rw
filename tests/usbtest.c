/* USBTEST.EXE - the kernel's USB stack (docs/USB.md) on QEMU's UHCI or
 * OHCI controller with a hub, a USB mouse, a USB keyboard, a flash drive
 * and an FTDI serial adapter (scripts/test-qemu.sh, group "usb"):
 *   - the devices the kernel found (vendor API 450h, 451h);
 *   - the flash drive as a drive letter: a file the host put there, a
 *     file written, read back and found, free space, flushed to the stick;
 *   - the serial adapter: text out (the host reads QEMU's chardev file),
 *     text in (QEMU's chardev input file holds "PING");
 *   - "USBTEST: input usbmouse", "USBTEST: input usbkeys": scripts/qemu-
 *     input.py moves the USB mouse and types on the USB keyboard; the
 *     movements and keys must reach the kernel's input queue (410h-412h)
 *     and the HID report counters must have moved;
 *   - "USBTEST: input usbunplug": the flash drive is pulled and put back
 *     (device_del, device_add): its letter goes and comes back, and the
 *     file written before is still there.
 * "USBTEST /T /D", after DOS made D:\DOSDIR on the flash drive (D:, after
 * the IDE disk's C:), copied DONE.COM into it and HELLO.TXT to C:\HELLO2.TXT:
 * both are checked, then it waits for the kernel to write the changes out.
 * "USBTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass. Without /T it lists the devices (real hardware).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../common/vendor/drivers.h"
#include "../common/vendor/serial.h"

typedef unsigned int u32;
typedef unsigned char u8;

static int check_no, test_mode;

static void out(const char *s)
{
    if (test_mode)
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
    lstrcpyA(b, "USBTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d)", check_no, __LINE__); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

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

static u32 vendor(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, void *esi)
{
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = (u32)esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

/* the HID report counters: 450h's ESI (mice) and EDI (keyboards) */
static void hid_counts(u32 *mouse, u32 *kbd)
{
    u32 a = W98RW_USB_STATUS, b = 0, c = 0, d = 0, s = 0, di = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s), "+D"(di)
                     : [ep] "m"(ventry) : "memory", "cc");
    *mouse = s;
    *kbd = di;
}

struct ev { u32 seq, ms; u8 type, code; short dx, dy, dz; };

static int has_drivers(const u8 *e, u32 n, u8 bits)
{
    for (u32 i = 0; i < n; i++)
        if (e[i * 16 + 12] & bits)
            return 1;
    return 0;
}

static char drive[] = "?:\\HELLO.TXT";

static int find_stick(void)
{
    DWORD have = GetLogicalDrives();
    for (char c = 'C'; c <= 'Z'; c++) {
        if (!(have >> (c - 'A') & 1))
            continue;               /* no such drive: DOS would ask "Abort, Retry" */
        drive[0] = c;
        HANDLE h = CreateFileA(drive, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            char b[64];
            DWORD n = 0;
            ReadFile(h, b, sizeof b - 1, &n, NULL);
            CloseHandle(h);
            b[n] = 0;
            if (n >= 20 && b[0] == 'h' && b[6] == 'f' && b[15] == 's')
                return 1;
        }
    }
    drive[0] = '?';
    return 0;
}

static int stick_there(char letter)
{
    char p[] = "?:\\HELLO.TXT";
    p[0] = letter;
    return GetFileAttributesA(p) != 0xFFFFFFFFu;
}

static u8 pat(u32 i) { return (u8)(i * 7 + (i >> 9) * 13); }

static char path(char *b, const char *name)
{
    b[0] = drive[0];
    b[1] = ':';
    b[2] = '\\';
    lstrcpyA(b + 3, name);
    return b[0];
}

static int check_file(void)
{
    char p[32];
    path(p, "USBTEST.DAT");
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    static u8 buf[300 * 1024];
    DWORD n = 0;
    BOOL ok = ReadFile(h, buf, sizeof buf, &n, NULL);
    CloseHandle(h);
    if (!ok || n != sizeof buf)
        return 0;
    for (u32 i = 0; i < n; i++)
        if (buf[i] != pat(i))
            return 0;
    return 1;
}

static void wait_ms(u32 ms) { Sleep(ms); }

void __stdcall start(void)
{
    const char *cl = GetCommandLineA();
    for (const char *p = cl; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            test_mode = 1;
    CHECK(vendor_init(), "no W98RW vendor entry");
    int dos = 0;
    for (const char *q = cl; *q; q++)
        if (q[0] == '/' && (q[1] | 0x20) == 'd')
            dos = 1;
    if (dos) {
        HANDLE h2 = CreateFileA("C:\\HELLO2.TXT", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        char t[64];
        DWORD k = 0;
        CHECK(h2 != INVALID_HANDLE_VALUE, "no C:\\HELLO2.TXT: DOS did not copy from the flash drive");
        ReadFile(h2, t, sizeof t - 1, &k, NULL);
        CloseHandle(h2);
        t[k] = 0;
        CHECK(k == 21 && t[0] == 'h' && t[19] == 'k', "C:\\HELLO2.TXT holds %s", t);
        DWORD a = GetFileAttributesA("D:\\DOSDIR\\DONE.COM");
        CHECK(a != 0xFFFFFFFFu && GetFileAttributesA("D:\\DOSDIR") & FILE_ATTRIBUTE_DIRECTORY,
              "D:\\DOSDIR\\DONE.COM is not there");
        Sleep(2500);                /* the cache writes a second after a change */
        note("DOS on the flash drive: PASS");
        ExitProcess(0);
    }
    u32 b = 0, c = 0, d = 0;
    CHECK(vendor(W98RW_USB_STATUS, &b, &c, &d, NULL) == 0, "450h failed");
    note("%u controller(s), %u device(s), %u mouse", b, c, d);
    CHECK(b >= 1, "no USB controller");
    static u8 list[16 * 16];
    c = 16;
    CHECK(vendor(W98RW_USB_DEVICES, NULL, &c, NULL, list) == 0, "451h failed");
    for (u32 i = 0; i < c; i++) {
        const u8 *e = list + i * 16;
        note("device %u: %04x:%04x class %x, hub %u port %u%s, drivers %x", e[7], e[0] | e[1] << 8, e[2] | e[3] << 8,
             e[4], e[8], e[9], e[10] ? ", low speed" : "", e[12]);
    }
    if (!test_mode)
        ExitProcess(0);
    CHECK(c >= 5, "%u devices, want a hub, a mouse, a keyboard, a flash drive, a serial adapter", c);
    CHECK(has_drivers(list, c, 1) && has_drivers(list, c, 2) && has_drivers(list, c, 4) && has_drivers(list, c, 8),
          "drivers missing");
    CHECK(d == 1, "%u USB mice", d);

    /* ------------------------------------------------ the flash drive */
    CHECK(find_stick(), "no drive with the stick's HELLO.TXT");
    note("the flash drive is %c:", drive[0]);
    char p[32];
    path(p, "USBTEST.DAT");
    HANDLE h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "cannot create %s", p);
    static u8 buf[300 * 1024];
    for (u32 i = 0; i < sizeof buf; i++)
        buf[i] = pat(i);
    DWORD n = 0;
    CHECK(WriteFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf, "write: %u", n);
    CHECK(FlushFileBuffers(h), "flush");
    CloseHandle(h);
    DWORD t0 = GetTickCount();
    CHECK(check_file(), "USBTEST.DAT reads back wrong");
    note("300 KiB written and read back in %u ms", GetTickCount() - t0);
    WIN32_FIND_DATAA fd;
    path(p, "*.*");
    HANDLE f = FindFirstFileA(p, &fd);
    int seen = 0;
    if (f != INVALID_HANDLE_VALUE) {
        do
            seen += !lstrcmpiA(fd.cFileName, "HELLO.TXT") || !lstrcmpiA(fd.cFileName, "USBTEST.DAT");
        while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    CHECK(seen == 2, "the directory shows %d of the 2 files", seen);
    DWORD spc = 0, bps = 0, fc = 0, tc = 0;
    path(p, "");
    CHECK(GetDiskFreeSpaceA(p, &spc, &bps, &fc, &tc) && bps == 512 && tc > 10000 && fc < tc,
          "free space: %u x %u, %u of %u", spc, bps, fc, tc);
    CHECK(GetDriveTypeA(p) == DRIVE_REMOVABLE || GetDriveTypeA(p) == DRIVE_FIXED, "drive type %u", GetDriveTypeA(p));

    /* ------------------------------------------------- the serial port */
    b = c = d = 0;
    CHECK(vendor(W98RW_USBSER_STATUS, &b, &c, &d, NULL) == 0 && b == 1 && d == 1, "452h: %u adapters, log %u", b, d);
    static const char hello[] = "USBTEST: out of the USB serial port\r\n";
    c = sizeof hello - 1;
    CHECK(vendor(W98RW_USBSER_WRITE, NULL, &c, NULL, (void *)hello) == 0 && c == sizeof hello - 1, "453h wrote %u", c);
    char in[64];
    u32 got = 0;
    for (u32 t = 0; t < 30 && got < 4; t++) {
        c = sizeof in - 1 - got;
        CHECK(vendor(W98RW_USBSER_READ, NULL, &c, NULL, in + got) == 0, "454h failed");
        got += c;
        if (got < 4)
            wait_ms(100);
    }
    in[got] = 0;
    CHECK(got >= 4 && in[0] == 'P' && in[1] == 'I' && in[2] == 'N' && in[3] == 'G', "read %u bytes from the serial port: %s",
          got, in);
    note("serial port: text out, \"PING\" in");

    /* ----------------------------------------------------- mouse, keys */
    u32 m0, k0, m1, k1;
    hid_counts(&m0, &k0);
    static u8 st[52];
    CHECK(vendor(W98RW_INPUT_STATE, NULL, NULL, NULL, st) == 0, "412h failed");
    int sx0 = *(int *)(st + 36), sy0 = *(int *)(st + 40), sz0 = *(int *)(st + 44);
    note("input usbmouse");
    int ok = 0;
    for (u32 t = 0; t < 100 && !ok; t++) {
        wait_ms(100);
        vendor(W98RW_INPUT_STATE, NULL, NULL, NULL, st);
        ok = *(int *)(st + 36) - sx0 == 5 && *(int *)(st + 40) - sy0 == 20 && *(int *)(st + 44) - sz0 == 120;
    }
    hid_counts(&m1, &k1);
    CHECK(ok, "the mouse moved %d, %d, wheel %d (want 5, 20, 120)", *(int *)(st + 36) - sx0, *(int *)(st + 40) - sy0,
          *(int *)(st + 44) - sz0);
    CHECK(m1 > m0, "no USB mouse reports (%u, %u)", m0, m1);
    note("USB mouse: %u reports", m1 - m0);

    b = c = 0;
    vendor(W98RW_INPUT_VERSION, &b, &c, NULL, NULL);
    u32 seq = c;
    note("input usbkeys");
    int want = 0;                   /* bits: U, S, B down */
    for (u32 t = 0; t < 100 && want != 7; t++) {
        wait_ms(100);
        static struct ev evs[64];
        b = seq;
        c = 64;
        vendor(W98RW_INPUT_READ, &b, &c, NULL, evs);
        seq = b;
        for (u32 i = 0; i < c; i++)
            if (evs[i].type == 1)
                want |= evs[i].code == 0x16 ? 1 : evs[i].code == 0x1F ? 2 : evs[i].code == 0x30 ? 4 : 0;
    }
    hid_counts(&m1, &k1);
    CHECK(want == 7, "keys seen: %x of 7", want);
    CHECK(k1 > k0, "no USB keyboard reports (%u, %u)", k0, k1);
    note("USB keyboard: %u reports", k1 - k0);

    /* --------------------------------------------- pull it, put it back */
    char letter = drive[0];
    note("input usbunplug");
    int gone = 0;
    for (u32 t = 0; t < 100 && !gone; t++) {
        wait_ms(100);
        gone = !stick_there(letter);
    }
    CHECK(gone, "%c: is still there after the stick was pulled", letter);
    note("%c: went with the stick", letter);
    int back = 0;
    for (u32 t = 0; t < 150 && !back; t++) {
        wait_ms(100);
        back = find_stick();
    }
    CHECK(back, "the stick did not come back");
    CHECK(check_file(), "USBTEST.DAT is wrong after the stick came back");
    note("the stick came back as %c:, USBTEST.DAT intact", drive[0]);
    note("PASS");
    ExitProcess(0);
}
