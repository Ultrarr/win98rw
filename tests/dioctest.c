/* DIOCTEST.EXE - DeviceIoControl from a Win32 program to a VxD
 * (docs/cleanroom/dioc.md), with DIOCTEST.VXD (tests/dioctest.asm) next
 * to it: CreateFile("\\.\DIOCTEST.VXD") loads it, "\\.\DIOCTEST" opens
 * it by its device name while it is loaded, DeviceIoControl reaches it
 * with and without an OVERLAPPED, CloseHandle closes, and the last close
 * of a handle opened with FILE_FLAG_DELETE_ON_CLOSE unloads it.
 * A ring-0 event handle from OpenVxDHandle is set and reset by the VxD
 * through VWIN32, which also checks SHELL and VTD (docs/cleanroom/vxd-services.md 15),
 * and the DirectDraw device's services for display VxDs (section 17).
 * "DIOCTEST /T" writes to the debug console; the exit code is the failed
 * check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#define TEST "DIOCTEST"
#include "lib/test.h"

static int same(const char *a, const char *b, int n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

struct counts { DWORD inits, opens, closes, exits, vm, hdevice, overlapped; };

static int counts(HANDLE h, struct counts *c)
{
    DWORD n = 0;
    return DeviceIoControl(h, 2, NULL, 0, c, sizeof *c, &n, NULL) && n == sizeof *c;
}

static HANDLE open_vxd(const char *name, DWORD flags)
{
    return CreateFileA(name, 0, 0, NULL, OPEN_EXISTING, flags, NULL);
}

static DWORD pci_read(DWORD devfn, DWORD reg)
{
    DWORD v;
    __asm__ volatile("outl %0, %w1" :: "a"(0x80000000u | devfn << 8 | reg), "d"(0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(v) : "d"(0xCFC));
    return v;
}

/* the physical address of the VGA adapter's first memory range on PCI
 * buses 0 and 1, 0 without one */
static DWORD frame_buffer(void)
{
    for (DWORD d = 0; d < 0x200; d += 8) {
        if (pci_read(d, 0) == 0xFFFFFFFFu || pci_read(d, 8) >> 16 != 0x0300)
            continue;
        for (DWORD r = 0x10; r < 0x28; r += 4) {
            DWORD bar = pci_read(d, r);
            if (bar && !(bar & 1))
                return bar & ~0xFu;
        }
    }
    return 0;
}

/* Service 1 once (type -1: not called; type 100h + t: NTKERN's service
 * 10 with type t) and the MTRRs then, those in use as base/mask */
static void wc_step(HANDLE h, const char *what, DWORD at, DWORD len, DWORD type)
{
    DWORD in[4] = { at, len, type & 0xFF, type >> 8 }, o[20], n = 0;
    char m[200] = "";
    if (!DeviceIoControl(h, 13, in, type == ~0u ? 0 : sizeof in, o, sizeof o, &n, NULL)) {
        note("DeviceIoControl 13 failed, error %lu", GetLastError());
        return;
    }
    for (int i = 0; i < 8; i++)
        if (o[5 + 2 * i] & 0x800)
            wsprintfA(m + lstrlenA(m), " %lx/%lx", o[4 + 2 * i], o[5 + 2 * i] & ~0x800u);
    if (type == ~0u)
        note("%s: MTRRCAP %lx, default type %lx; MTRRs%s", what, o[2], o[3], m);
    else if (o[1] == ~0u)
        note("%s: the device has no such service", what);
    else
        note("%s: %lx + %lx type %lx -> %lx, %lu bytes left; MTRRs%s", what, at, len, type, o[0], o[1], m);
}

/* Which requests service 1 takes: the frame buffer (what the display
 * driver asked for shows in the MTRRs before), then ranges at 3 GiB,
 * where these boards have nothing. A start of the system has room for a
 * few ranges only, so /O asks for the overlapping ones, /N NTKERN's. */
static void probe_wc(HANDLE h, char part)
{
    DWORD fb = frame_buffer(), at = 0xC0000000u, mb = 0x100000, nt = 0x100;
    wc_step(h, "at the start", 0, 0, ~0u);
    if (part == 'n') {
        wc_step(h, "frame buffer", fb, 2 * mb, nt + 2);
        for (DWORD t = 0; t < 8; t++)
            wc_step(h, "a type", at, 2 * mb, nt + t);
        wc_step(h, "no length", at, 0, nt + 2);
        wc_step(h, "100 bytes", at, 100, nt + 2);
        return;
    }
    if (part == 'o') {
        wc_step(h, "2 MiB", at, 2 * mb, 2);
        wc_step(h, "4 MiB there", at, 4 * mb, 2);
        wc_step(h, "2 MiB next to it", at + 4 * mb, 2 * mb, 2);
        wc_step(h, "its middle uncached", at + mb, mb, 0);
        wc_step(h, "all write combining", at, 4 * mb, 2);
        wc_step(h, "1 MiB cached", at, mb, 1);
        wc_step(h, "all uncached", at, 6 * mb, 0);
        wc_step(h, "half of 64 MiB of memory", 32 * mb, 32 * mb, 2);
        return;
    }
    if (fb) {
        wc_step(h, "frame buffer", fb, 2 * mb, 2);
        wc_step(h, "half of it", fb, mb, 2);
        wc_step(h, "uncached", fb, 2 * mb, 0);
    }
    for (DWORD t = 1; t < 8; t++)
        if (t != 2)
            wc_step(h, "a type", at, 2 * mb, t);
    wc_step(h, "no length", at, 0, 2);
    wc_step(h, "100 bytes", at, 100, 2);
    wc_step(h, "off a page", at + 100, 0x1000, 2);
    wc_step(h, "2 MiB at an odd MiB", at + 3 * mb, 2 * mb, 2);
    wc_step(h, "15 pages", at + 16 * mb, 0xF000, 2);
}

/* Service 1's answer and how many MTRRs of `type` lie in the 4 MiB at `at` */
static DWORD wc_ask(HANDLE h, DWORD at, DWORD len, DWORD type, DWORD where, DWORD look, int *count)
{
    DWORD in[4] = { at, len, type, 0 }, o[20], n = 0;
    *count = -1;
    if (!DeviceIoControl(h, 13, in, sizeof in, o, sizeof o, &n, NULL))
        return ~0u;
    *count = 0;
    for (int i = 0; i < 8; i++)
        if ((o[5 + 2 * i] & 0x800) && o[4 + 2 * i] - where < 0x400000 && (o[4 + 2 * i] & 0xFF) == look)
            ++*count;
    return o[0];
}

/* A range changes its type as a whole and in part, as on SE */
static void check_wc(HANDLE h)
{
    /* below 80000000h: QEMU's BIOS has one uncached MTRR for the 2 GiB above
     * it, and the rest of that cut by 4 MiB alone would take nine */
    DWORD at = 0x70000000u, mb = 0x100000, st;
    int k;
    st = wc_ask(h, at, 4 * mb, 2, at, 1, &k);
    CHECK(st == 0 && k == 1, "4 MiB write combining: %lx, %d MTRR(s)", st, k);
    st = wc_ask(h, at + mb, mb, 0, at, 1, &k);
    CHECK(st == 0 && k == 2, "its second MiB uncached: %lx, %d for the rest", st, k);
    st = wc_ask(h, at, 3 * mb, 2, at, 1, &k);
    CHECK(st == 0 && k == 1, "3 MiB write combining join the last: %lx, %d", st, k);
    st = wc_ask(h, at, 4 * mb, 0, at, 0, &k);
    CHECK(st == 0 && k == 1, "all uncached: %lx, %d", st, k);
    st = wc_ask(h, at, 4 * mb, 5, at, 0, &k);
    CHECK(st == 0xC000000Du && k == 1, "type 5: %lx, %d", st, k);
    st = wc_ask(h, at + 100, 0x1000, 2, at, 0, &k);
    CHECK(st == 0xC00000BBu && k == 1, "not at a page: %lx, %d", st, k);
}

/* DIOCTEST /P: only the DirectDraw device's results, for a comparison
 * on Windows 98 (the other checks are win98rw's), also written to
 * C:\DIOCTEST.LOG; ends with "DIOCTEST: done". DIOCTEST.VXD next to the
 * program or in C:\. /P /D: with a DirectDraw object; /P /O and /P /N:
 * see probe_wc. */
static void probe_ddraw(const char *part)
{
    test_log = CreateFileA("C:\\DIOCTEST.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    HANDLE h = open_vxd("\\\\.\\DIOCTEST.VXD", FILE_FLAG_DELETE_ON_CLOSE);
    if (h == INVALID_HANDLE_VALUE)
        h = open_vxd("\\\\.\\C:\\DIOCTEST.VXD", FILE_FLAG_DELETE_ON_CLOSE);
    DWORD dd[6] = { 0 }, n = 0;
    void *obj = NULL;
    if ((*part | 32) == 'd') {
        long (__stdcall *create)(void *, void **, void *) =
            (void *)GetProcAddress(LoadLibraryA("DDRAW.DLL"), "DirectDrawCreate");
        note("DirectDrawCreate -> %lx", create ? create(NULL, &obj, NULL) : -1);
    }
    if (h == INVALID_HANDLE_VALUE)
        note("cannot load DIOCTEST.VXD, error %lu", GetLastError());
    else if ((*part | 32) == 'o' || (*part | 32) == 'n')
        ;                               /* its uncached range would take an MTRR */
    else if (!DeviceIoControl(h, 5, NULL, 0, dd, sizeof dd, &n, NULL))
        note("DeviceIoControl 5 failed, error %lu", GetLastError());
    else
        note("DDRAW Get_Version %lx carry %lu; service 1 uncached %lx, above 4 GB %lx; MTRR WC %lu; "
             "argument bytes left after service 1: %lu (%lu bytes returned)",
             dd[0], dd[1], dd[2], dd[3], dd[4], dd[5], n);
    if (h != INVALID_HANDLE_VALUE)
        probe_wc(h, *part | 32);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    note("done");
    ExitProcess(0);
}

/* A Win16 driver's 16-bit handler for it (INT 31h 0205h), requested
 * by the VxD while this 32-bit thread runs: it must get a 16-bit frame
 * and stack (its 16-bit IRET) and its end is the VxD's EOI */
static void irq3_handler(HANDLE b, DWORD eois)
{
    static volatile WORD isr_count;
    DWORD n, pin, po[4] = { 0 };
    isr_count = 0;
    static BYTE isr[16] = { 0x1E, 0x50, 0xB8, 0, 0, 0x8E, 0xD8, 0xFF, 0x06, 0, 0, 0x58, 0x1F, 0xCF };
    WORD sels = 0, cf16 = 1;
    __asm__ volatile("int $0x31\n setc %b1" : "=a"(sels), "=d"(cf16) : "a"(0), "c"(2) : "memory", "cc");
    CHECK(!(cf16 & 1) && sels, "two selectors for a 16-bit handler");
    WORD isel_c = sels, isel_d = (WORD)(sels + 8);
    isr[3] = (BYTE)isel_d;
    isr[4] = (BYTE)(isel_d >> 8);
    DWORD cb = (DWORD)isr, db = (DWORD)&isr_count;
    __asm__ volatile("int $0x31" :: "a"(7), "b"(isel_c), "c"(cb >> 16), "d"(cb & 0xFFFF) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(8), "b"(isel_c), "c"(0), "d"(0xFF) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(9), "b"(isel_c), "c"(0xFA) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(7), "b"(isel_d), "c"(db >> 16), "d"(db & 0xFFFF) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(8), "b"(isel_d), "c"(0), "d"(1) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(9), "b"(isel_d), "c"(0xF2) : "memory", "cc");
    DWORD pics = 0;
    __asm__ volatile("int $0x31" : "=d"(pics) : "a"(0x400) : "ebx", "ecx", "memory", "cc");
    BYTE vec = (BYTE)((pics >> 8) + 3);
    DWORD osel = 0, ooff = 0;
    __asm__ volatile("int $0x31" : "=c"(osel), "=d"(ooff) : "a"(0x204), "b"(vec) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(0x205), "b"(vec), "c"(isel_c), "d"(0) : "memory", "cc");
    pin = 3;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL), "VPICD_Set_Int_Request");
    for (int i = 0; i < 100 && !isr_count; i++)
        Sleep(10);
    pin = 4;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL), "EOI_Proc calls");
    __asm__ volatile("int $0x31" :: "a"(0x205), "b"(vec), "c"(osel), "d"(ooff) : "memory", "cc");
    CHECK(isr_count == 1 && po[1] == eois, "a 16-bit handler of the system VM: ran %u time(s), EOI_Proc %lu", isr_count, po[1]);
    __asm__ volatile("int $0x31" :: "a"(1), "b"(isel_c) : "memory", "cc");
    __asm__ volatile("int $0x31" :: "a"(1), "b"(isel_d) : "memory", "cc");
}

/* a VxD's IRQ and the PIC mask written by Windows code itself, which
 * runs with IOPL 3 here (ES1688.DRV unmasks its IRQ so): VPICD takes
 * it as the system VM's mask write and tells the VxD */
static void irq3(HANDLE b)
{
    DWORD n;
    DWORD pin = 0, po[4] = { 0 };
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && n == sizeof po && !po[0], "VPICD_Virtualize_IRQ 3");
    BYTE m;
    __asm__ volatile("inb $0x21, %0" : "=a"(m));
    CHECK(m & 8, "IRQ 3 physically masked: PIC %x", m);
    __asm__ volatile("outb %0, $0x21" :: "a"((BYTE)(m & ~8)));      /* unmask it at the PIC */
    pin = 1;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && !po[0], "VPICD_Get_Complete_Status");
    CHECK(!(po[1] & 0x10) && po[2] == 1 && po[3] == 0,
          "the system VM unmasked IRQ 3 at the PIC: status %lx, mask-change calls %lu (ECX %lu)", po[1], po[2], po[3]);
    __asm__ volatile("inb $0x21, %0" : "=a"(m));
    CHECK(!(m & 8), "auto masking unmasks IRQ 3 at the PIC: %x", m);
    irq3_handler(b, 1);
    __asm__ volatile("outb %0, $0x21" :: "a"((BYTE)(m | 8)));       /* and masks it again */
    pin = 2;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && !po[0], "VPICD_Get_Complete_Status again");
    CHECK((po[1] & 0x14) == 0x14 && po[2] == 2 && po[3] != 0,
          "the system VM masked IRQ 3 at the PIC: status %lx, mask-change calls %lu (ECX %lu)", po[1], po[2], po[3]);
}

/* The VxD opens the line at the PIC itself (VPICD_Physically_Unmask), so
 * a 16-bit driver that reads the mask port finds it open and never writes
 * it: its handler gets the interrupts all the same (ESSOLO.DRV) */
static void irq3_open(HANDLE b)
{
    DWORD n, pin = 0, po[4] = { 0 };
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && !po[0], "VPICD_Virtualize_IRQ 3 again");
    pin = 5;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && !po[0], "VPICD_Physically_Unmask");
    BYTE m;
    __asm__ volatile("inb $0x21, %0" : "=a"(m));
    CHECK(!(m & 8), "IRQ 3 open at the PIC: %x", m);
    irq3_handler(b, 2);
    __asm__ volatile("inb $0x21, %0" : "=a"(m));
    __asm__ volatile("outb %0, $0x21" :: "a"((BYTE)(m | 8)));       /* the driver closes: masked again */
    pin = 2;
    CHECK(DeviceIoControl(b, 9, &pin, 4, po, sizeof po, &n, NULL) && !po[0], "VPICD_Force_Default_Behavior");
}

void __stdcall start(void)
{
    struct counts c;
    DWORD n;
    char buf[16];

    for (const char *cl = GetCommandLineA(); *cl; cl++)
        if (cl[0] == '/' && (cl[1] | 32) == 'p')
            probe_ddraw(cl[2] == ' ' && cl[3] == '/' ? cl + 4 : "");
        else if (cl[0] == '/' && (cl[1] | 32) == 'i') {
            /* the IRQ part alone, as a later program than the one that
             * did it first: the kernel's stack for 16-bit handlers must
             * be there for every program */
            HANDLE v = open_vxd("\\\\.\\DIOCTEST.VXD", 0);
            CHECK(v != INVALID_HANDLE_VALUE, "DIOCTEST.VXD (error %lu)", GetLastError());
            irq3(v);
            irq3_open(v);
            CloseHandle(v);
            note("a 16-bit handler in a second program: PASS");
            ExitProcess(0);
        }

    HANDLE h = open_vxd("\\\\.\\NOSUCH.VXD", 0);
    CHECK(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "a missing VxD file");
    h = open_vxd("\\\\.\\DIOCTEST", 0);
    CHECK(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND, "by name before it is loaded");

    /* a VxD SYSTEM.INI or W98RW loaded at boot, opened by its file name:
     * that device, not a second copy (ATI's Radeon driver opens its
     * mini-VDD so) */
    h = open_vxd("\\\\.\\TESTVXD", 0);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        h = open_vxd("\\\\.\\TESTVXD.VXD", 0);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_NOT_FOUND) {
            CHECK(h != INVALID_HANDLE_VALUE, "the boot-time TESTVXD by its file name (error %lu)", GetLastError());
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        }
    }

    HANDLE a = open_vxd("\\\\.\\DIOCTEST.VXD", FILE_FLAG_DELETE_ON_CLOSE);
    CHECK(a != INVALID_HANDLE_VALUE, "load DIOCTEST.VXD");
    CHECK(counts(a, &c), "counters");
    CHECK(c.inits == 1 && c.opens == 1 && c.closes == 0, "init %lu, opens %lu, closes %lu", c.inits, c.opens, c.closes);
    CHECK(c.vm != 0 && c.hdevice == (DWORD)a && c.overlapped == 0, "VM %lx, hDevice %lx", c.vm, c.hdevice);

    n = 0;
    CHECK(DeviceIoControl(a, 1, "abcdef", 6, buf, sizeof buf, &n, NULL) && n == 6 && same(buf, "fedcba", 6),
          "input to output (%lu bytes)", n);
    CHECK(!DeviceIoControl(a, 1, "abcdef", 6, buf, 4, &n, NULL) && GetLastError() == ERROR_INSUFFICIENT_BUFFER,
          "the VxD's error code");
    CHECK(!DeviceIoControl(a, 77, NULL, 0, NULL, 0, &n, NULL) && GetLastError() == ERROR_INVALID_FUNCTION,
          "an unknown code");
    CHECK(!ReadFile(a, buf, 4, &n, NULL), "no ReadFile on a VxD");

    /* buffers in the VxD's own memory once it gave ring 3 a flat
     * selector, as ATI2CQAG.DLL hands its Radeon mini-VDD */
    DWORD fl[2] = { 0, 0 };
    n = 0;
    CHECK(DeviceIoControl(a, 10, NULL, 0, fl, sizeof fl, &n, NULL) && n == 8 && fl[0] >= 0x80000000u && fl[1],
          "a VxD page and a flat selector (%lx, %lx)", fl[0], fl[1]);
    if (fl[0] >= 0x80000000u) {
        char *vp = (char *)fl[0];
        for (int i = 0; i < 6; i++)
            vp[i] = (char)('g' + i);
        n = 0;
        CHECK(DeviceIoControl(a, 1, vp, 6, vp + 16, 16, &n, NULL) && n == 6 && same(vp + 16, "lkjihg", 6),
              "buffers in the VxD's page (error %lu)", GetLastError());
    }

    HANDLE b = open_vxd("\\\\.\\dioctest", 0);
    CHECK(b != INVALID_HANDLE_VALUE, "open by device name while loaded");
    CHECK(counts(b, &c) && c.inits == 1 && c.opens == 2, "second open: init %lu, opens %lu", c.inits, c.opens);

    /* EBX, ECX and EDX of the message, and a count the VxD leaves alone */
    DWORD at[3] = { 1, 1, 1 };
    CHECK(DeviceIoControl(b, 12, NULL, 0, at, sizeof at, &n, NULL) && n == 12 && at[0] == 0 && at[1] == 12 &&
              at[2] == (DWORD)b,
          "registers: EBX - DDB %lx, ECX %lx, EDX %lx", at[0], at[1], at[2]);
    n = 0x55555555;
    CHECK(!DeviceIoControl(b, 12, NULL, 0, at, 4, &n, NULL) && GetLastError() == 122 && n == 0x55555555,
          "a refused call leaves the count: %lx", n);

    OVERLAPPED o = { 0 };
    o.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    n = 0;
    BOOL r = DeviceIoControl(b, 1, "xyz", 3, buf, sizeof buf, &n, &o);
    if (!r && GetLastError() == ERROR_IO_PENDING)
        r = GetOverlappedResult(b, &o, &n, TRUE);
    CHECK(r && n == 3 && same(buf, "zyx", 3), "with an OVERLAPPED");
    CHECK(WaitForSingleObject(o.hEvent, 0) == WAIT_OBJECT_0, "its event is set");
    CloseHandle(o.hEvent);

    /* a ring-0 handle of an event: the VxD sets and resets it */
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD (WINAPI *open_vxd_handle)(HANDLE) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "OpenVxDHandle");
    CHECK(open_vxd_handle, "OpenVxDHandle is exported");
    DWORD r0 = open_vxd_handle(ev);
    CHECK(r0 && !open_vxd_handle(b), "a ring-0 handle for an event, none for a VxD's handle");
    DWORD res[4] = { 0 };
    CHECK(DeviceIoControl(b, 3, &r0, 4, res, sizeof res, &n, NULL) && n == 16, "set through VWIN32");
    CHECK(res[0] == 1 && res[1] == 0x400 && res[2] == 0x400 && res[3] == 1,
          "SetWin32Event %lu, SHELL %lx, VTD %lx, real time %lu", res[0], res[1], res[2], res[3]);
    CHECK(WaitForSingleObject(ev, 0) == WAIT_OBJECT_0, "the event is set from ring 0");
    CHECK(DeviceIoControl(b, 4, &r0, 4, res, 4, &n, NULL) && res[0] == 1 && WaitForSingleObject(ev, 0) == WAIT_TIMEOUT,
          "and reset");
    CloseHandle(ev);

    /* the DirectDraw device that display VxDs ask for write combining */
    DWORD dd[6] = { 0 };
    CHECK(DeviceIoControl(b, 5, NULL, 0, dd, sizeof dd, &n, NULL) && n == sizeof dd, "DDRAW device services");
    char wc[2];
    BOOL disabled = GetEnvironmentVariableA("W98RW_DDRAW_WC", wc, sizeof wc) == 1 && wc[0] == '0';
    BOOL advertised = dd[4] && !disabled;
    CHECK(dd[0] == (advertised ? 0x101u : 0u) && dd[1] == (DWORD)!advertised,
          "DDRAW version %lx, carry %lu, physical WC %lu, disabled %d", dd[0], dd[1], dd[4], disabled);
    CHECK(dd[2] == (advertised ? 0 : 0xC00000BBu) && dd[3] == 0xC00000BBu, "uncached range %lx, above 4 GB %lx", dd[2], dd[3]);
    CHECK(dd[5] == 0, "DDRAW service 1 pops its arguments: %lu bytes left", dd[5]);
    if (advertised)
        check_wc(b);

    /* VMM, VMD, V86MMGR and VTD services display VxDs link to */
    DWORD v[12] = { 0 };
    CHECK(DeviceIoControl(b, 6, NULL, 0, v, sizeof v, &n, NULL) && n == 48, "VMM services for display VxDs");
    CHECK(v[0] == 0x400 && v[1] == 1, "VMD version %lx, mouse owner is the system VM %lu", v[0], v[1]);
    note("VMD_Get_Mouse_Data AX %04lx", v[2]);
    CHECK(v[2] == 0 || v[2] == 0x040C, "mouse data: none, or PS/2 on IRQ 12");
    CHECK(v[3] && v[4] && v[5], "memory context %lu, _GetVxDName %lu, location list %lu", v[3], v[4], v[5]);
    CHECK(v[6] && v[7], "Get_VM_Flat_Sel %lu, system VM not suspended or closed %lu", v[6], v[7]);
    CHECK(v[8] && v[9] && v[10], "Simulate_IO %lu, Unhook_V86_Int_Chain %lu, VTD_Delay %lu", v[8], v[9], v[10]);
    CHECK(v[11], "Call_When_VM_Returns");

    /* services sound VxDs link to: boot log, SHELL_Message, VKD hot keys */
    DWORD sv[7] = { 0 };
    CHECK(DeviceIoControl(b, 7, NULL, 0, sv, sizeof sv, &n, NULL) && n == sizeof sv, "services for sound VxDs");
    CHECK(sv[0] == 0 && sv[1] == 1, "Open_Boot_Log %lu, Write/Close_Boot_Log %lu", sv[0], sv[1]);
    CHECK(sv[2] == 1 && sv[3] == 1, "SHELL_Message carry clear %lu, handle %lu", sv[2], sv[3]);
    CHECK(sv[4] == 0, "the callback has not run inside the call (%lu)", sv[4]);
    CHECK(sv[6] == 1, "VKD_Define_Hot_Key, Local_Disable/Enable_Hot_Key");
    Sleep(200);                         /* a timer tick runs the global event */
    CHECK(DeviceIoControl(b, 7, NULL, 0, sv, sizeof sv, &n, NULL) && n == sizeof sv, "services for sound VxDs again");
    CHECK(sv[4] == 1 && sv[5] == 6, "SHELL_Message's callback ran %lu time(s) with IDYES and our data (%ld)",
          sv[4], (long)sv[5]);

    /* the DirectSound device a sound VxD with a DirectSound HAL registers with */
    DWORD ds[8] = { 0 };
    CHECK(DeviceIoControl(b, 8, NULL, 0, ds, sizeof ds, &n, NULL) && n == sizeof ds, "DirectSound VxD services");
    CHECK(ds[0] == 0x400, "DSOUND version %lx", ds[0]);
    CHECK(ds[1] == 0 && ds[2] == 1, "DSOUND_RegisterDeviceDriver %lx, C call leaves ESP %lu", ds[1], ds[2]);
    CHECK(ds[3] == 0x80070057u, "a null driver object %lx", ds[3]);
    CHECK(ds[4] == 0 && ds[5] == 0x80070057u, "DSOUND_DeregisterDeviceDriver %lx, again %lx", ds[4], ds[5]);
    CHECK(ds[6] && !ds[7], "VXDLDR_LoadDevice of the built-in DSOUND.VXD: DDB %lx, CF %lu", ds[6], ds[7]);

    irq3(b);
    irq3_open(b);

    /* INT 2Fh AX=1600h from Windows code: enhanced mode, 4.10 (sound
     * drivers' LibMain checks it, ES1688.DRV) */
    DWORD ax = 0x1600, bx = 0, cx = 0;
    __asm__ volatile("int $0x2f" : "+a"(ax), "+b"(bx), "+c"(cx) : : "edx", "memory");
    CHECK((ax & 0xFFFF) == 0x0A04, "INT 2Fh 1600h: %04lx", ax & 0xFFFF);
    ax = 0x160A;
    __asm__ volatile("int $0x2f" : "+a"(ax), "+b"(bx), "+c"(cx) : : "edx", "memory");
    CHECK((ax & 0xFFFF) == 0 && (bx & 0xFFFF) == 0x040A && (cx & 0xFFFF) == 3, "INT 2Fh 160Ah: %04lx %04lx %04lx",
          ax & 0xFFFF, bx & 0xFFFF, cx & 0xFFFF);

    /* Virtual DMA Services (INT 4Bh) to Windows code, as VDMAD gives them
     * (ES1688.DRV's LibMain asks for the version) */
    static BYTE region[8192];
    struct { DWORD size, off; WORD sel, id; DWORD phys; } dds;
    WORD dsel;
    DWORD si = 0, di = 0;
    BYTE cf;
    __asm__ volatile("mov %%ds, %0" : "=r"(dsel));
    ax = 0x8102;
    bx = 0;
    __asm__ volatile("int $0x4b; setc %4" : "+a"(ax), "+b"(bx), "+S"(si), "+D"(di), "=m"(cf) : : "ecx", "edx", "memory");
    CHECK(!cf && (ax & 0xFFFF) == 0x0100 && (si & 0xFFFF) == 1 && (di & 0xFFFF) == 0xFE00 && (bx & 0xFFFF) == 3,
          "VDS Get Version: %04lx, buffer %04lx:%04lx, CF %u", ax & 0xFFFF, si & 0xFFFF, di & 0xFFFF, cf);
    dds.size = 4096; dds.off = (DWORD)region; dds.sel = dsel; dds.id = 0xFFFF; dds.phys = 0;
    ax = 0x8103;
    __asm__ volatile("push %%es; push %%ds; pop %%es; int $0x4b; pop %%es; setc %1"
                     : "+a"(ax), "=m"(cf) : "D"(&dds), "d"(0) : "ebx", "ecx", "esi", "memory");
    CHECK(!cf && dds.phys && dds.phys != 0xFFFFFFFFu && (dds.id == 0 || dds.id == 1),
          "VDS Lock: CF %u, id %u, physical %lx", cf, dds.id, dds.phys);
    ax = 0x8104;
    __asm__ volatile("push %%es; push %%ds; pop %%es; int $0x4b; pop %%es; setc %1"
                     : "+a"(ax), "=m"(cf) : "D"(&dds), "d"(0) : "ebx", "ecx", "esi", "memory");
    CHECK(!cf, "VDS Unlock: CF %u", cf);
    dds.size = 4096; dds.id = 0; dds.phys = 0;
    ax = 0x8107;
    __asm__ volatile("push %%es; push %%ds; pop %%es; int $0x4b; pop %%es; setc %1"
                     : "+a"(ax), "=m"(cf) : "D"(&dds), "d"(0) : "ebx", "ecx", "esi", "memory");
    CHECK(!cf && dds.id == 1 && dds.phys && dds.phys + 4096 <= 0x1000000,
          "VDS Request DMA Buffer: CF %u, id %u, physical %lx", cf, dds.id, dds.phys);
    for (int i = 0; i < 2; i++) {
        ax = 0x8108;
        __asm__ volatile("push %%es; push %%ds; pop %%es; int $0x4b; pop %%es; setc %1"
                         : "+a"(ax), "=m"(cf) : "D"(&dds), "d"(0) : "ebx", "ecx", "esi", "memory");
        CHECK(i ? cf && (ax & 0xFF) == 0x0A : !cf, "VDS Release DMA Buffer %d: CF %u, %02lx", i, cf, ax & 0xFF);
    }

    CHECK(CloseHandle(b), "close the second handle");
    CHECK(counts(a, &c) && c.closes == 1, "closes %lu", c.closes);
    CHECK(CloseHandle(a), "close the first handle");
    h = open_vxd("\\\\.\\DIOCTEST", 0);
    CHECK(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND,
          "unloaded with the last FILE_FLAG_DELETE_ON_CLOSE handle");

    /* loaded again without the flag: a fresh copy, and it stays */
    a = open_vxd("\\\\.\\DIOCTEST.VXD", 0);
    CHECK(a != INVALID_HANDLE_VALUE && counts(a, &c) && c.inits == 1 && c.opens == 1 && c.closes == 0,
          "loaded again: init %lu, opens %lu", c.inits, c.opens);
    CHECK(CloseHandle(a), "close");
    b = open_vxd("\\\\.\\DIOCTEST", 0);
    CHECK(b != INVALID_HANDLE_VALUE && counts(b, &c) && c.opens == 2 && c.closes == 1 && c.exits == 0,
          "still loaded after the close: opens %lu, closes %lu", c.opens, c.closes);
    CHECK(CloseHandle(b), "close");

    /* The device opens but cannot be read. A failed copy must report
     * the read error and remove the incomplete destination. */
    CHECK(!CopyFileA("\\\\.\\DIOCTEST", "DIOCCPY.TMP", TRUE) && GetLastError() == ERROR_INVALID_FUNCTION,
          "CopyFile reports the read error");
    CHECK(GetFileAttributesA("DIOCCPY.TMP") == INVALID_FILE_ATTRIBUTES, "no partial copy");

    /* G10a: a driver callback supplies one token per wait. A second
     * call must wait for its own callback even on the same handle. */
    h = open_vxd("\\\\.\\DIOCTEST", 0);
    CHECK(h != INVALID_HANDLE_VALUE, "open for semaphore waits");
    for (DWORD i = 1; i <= 2; ++i) {
        DWORD signals = 0;
        n = 0;
        CHECK(DeviceIoControl(h, 11, NULL, 0, &signals, sizeof signals, &n, NULL) &&
              n == sizeof signals && signals == i,
              "wait %lu: %lu signals, %lu bytes", i, signals, n);
    }
    CHECK(CloseHandle(h), "close after semaphore waits");
    note("two VMM time-outs signalled two waits: PASS");

    note("PASS");
    ExitProcess(0);
}
