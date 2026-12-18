/* DMKSTEST.EXE - DirectMusic events through a WDM driver's DirectMusic
 * pins, as DirectMusic's kernel port uses them (docs/WDM.md, F04):
 * AC97WDM.SYS's "DMusLoop" subdevice (tests/wdm/dmloop.cpp), an
 * IMiniportDMus miniport under PortCls's DirectMusic port, gives back on
 * its capture pin every event the port hands it, stamped with the master
 * clock. KS's DirectMusic format both ways: a stream header whose
 * presentation time is the base, then DMUS_EVENTHEADERs (cbEvent,
 * dwChannelGroup, rtDelta, dwFlags) with their bytes, each padded to 8.
 *
 * Checks: the filter and its pins; an event for time 0 comes back at once
 * (which also gives the master clock against QueryPerformanceCounter);
 * timed events come back at their times, in time order across writes,
 * with their channel groups, bytes and flags; system exclusive messages
 * whole, one longer than a page too; an event still waiting when the
 * render pin stops is dropped; reads still waiting at close end.
 * "DMKSTEST /T" also writes to the debug console (win98rw only: Windows
 * 98 SE ends a program that writes there). The log is DMKSTEST.LOG next
 * to the program; the exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <initguid.h>
#include <mmsystem.h>
#include <ks.h>
#include <ksmedia.h>
#include <setupapi.h>

DEFINE_GUID(SUBTYPE_DIRECTMUSIC, 0x1a82f8bc, 0x3f8b, 0x11d2, 0xb7, 0x74, 0x00, 0x60, 0x08, 0x33, 0x16, 0xc1);

static int check_no, debugcon;
static HANDLE logf = INVALID_HANDLE_VALUE;

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static void out(const char *s)
{
    if (debugcon)
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    if (logf != INVALID_HANDLE_VALUE)
        WriteFile(logf, s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[400];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "DMKSTEST: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

static void finish(int code)
{
    if (logf != INVALID_HANDLE_VALUE)
        CloseHandle(logf);
    ExitProcess((UINT)code);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d, error %d)", check_no, __LINE__, (int)GetLastError()); note(__VA_ARGS__); finish(check_no); } } while (0)

/* times in 100 ns */
static LONGLONG qpc100(void)
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    if (f.QuadPart <= 0)
        f.QuadPart = 1193182;
    return c.QuadPart / f.QuadPart * 10000000 + c.QuadPart % f.QuadPart * 10000000 / f.QuadPart;
}

/* "12.3" from 100 ns */
static const char *ms(LONGLONG t, char *b)
{
    char *p = b;
    if (t < 0) {
        *p++ = '-';
        t = -t;
    }
    wsprintfA(p, "%lu.%lu", (unsigned long)(t / 10000), (unsigned long)(t / 1000 % 10));
    return b;
}

#pragma pack(push, 4)
typedef struct {
    DWORD cbEvent, dwChannelGroup;
    LONGLONG rtDelta;
    DWORD dwFlags;
} EVHDR;
#pragma pack(pop)
#define PAD8(n) (((n) + 7) & ~7u)

static BOOL set_state(HANDLE pin, KSSTATE st)
{
    KSPROPERTY p;
    p.Set = KSPROPSETID_Connection;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    DWORD n;
    return DeviceIoControl(pin, IOCTL_KS_PROPERTY, &p, sizeof p, &st, sizeof st, &n, NULL);
}

static BOOL run(HANDLE pin)
{
    return set_state(pin, KSSTATE_ACQUIRE) && set_state(pin, KSSTATE_PAUSE) && set_state(pin, KSSTATE_RUN);
}

/* ---------------------------------------------------- writing */

static HANDLE rpin, cpin;
static BYTE wbuf[8192];
static DWORD wused;

static void add(DWORD group, LONGLONG delta, const BYTE *b, DWORD n)
{
    EVHDR *h = (EVHDR *)(wbuf + wused);
    h->cbEvent = n;
    h->dwChannelGroup = group;
    h->rtDelta = delta;
    h->dwFlags = n <= 3 && b[0] < 0xF0 ? 1 : 0;   /* DMUS_EVENT_STRUCTURED */
    memcpy(h + 1, b, n);
    wused += PAD8(sizeof *h + n);
}

/* one write of what was added, with its base time; returns how long it took to complete */
static LONGLONG flush(LONGLONG base)
{
    static KSSTREAM_HEADER h;
    OVERLAPPED ov;
    ZeroMemory(&h, sizeof h);
    ZeroMemory(&ov, sizeof ov);
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    h.Size = sizeof h;
    h.PresentationTime.Time = base;
    h.PresentationTime.Numerator = h.PresentationTime.Denominator = 1;
    h.OptionsFlags = KSSTREAM_HEADER_OPTIONSF_TIMEVALID;
    h.FrameExtent = sizeof wbuf;
    h.DataUsed = wused;
    h.Data = wbuf;
    LONGLONG t0 = qpc100();
    DWORD n;
    BOOL r = DeviceIoControl(rpin, IOCTL_KS_WRITE_STREAM, NULL, 0, &h, sizeof h, &n, &ov);
    CHECK(r || GetLastError() == ERROR_IO_PENDING, "IOCTL_KS_WRITE_STREAM");
    CHECK(GetOverlappedResult(rpin, &ov, &n, TRUE), "the write did not complete");
    CloseHandle(ov.hEvent);
    wused = 0;
    return qpc100() - t0;
}

/* ---------------------------------------------------- reading */

#define NR 4
#define RSIZE 4096
static BYTE rbuf[NR][RSIZE];
static KSSTREAM_HEADER rhdr[NR];
static OVERLAPPED rov[NR];
static int rnext;                       /* the read to wait for next */
static DWORD roff;                      /* in it: the next event, once complete */
static BOOL rdone;
static LONGLONG rdone_at;

static void post(int k)
{
    ZeroMemory(&rhdr[k], sizeof rhdr[k]);
    rhdr[k].Size = sizeof rhdr[k];
    rhdr[k].FrameExtent = RSIZE;
    rhdr[k].Data = rbuf[k];
    ResetEvent(rov[k].hEvent);
    DWORD n;
    BOOL r = DeviceIoControl(cpin, IOCTL_KS_READ_STREAM, NULL, 0, &rhdr[k], sizeof rhdr[k], &n, &rov[k]);
    CHECK(r || GetLastError() == ERROR_IO_PENDING, "IOCTL_KS_READ_STREAM");
}

typedef struct {
    LONGLONG t;                         /* the stamp: base + delta */
    DWORD group, flags, n;
    BYTE b[RSIZE];
} EVENT;

static int reads_done;

/* the next captured event, or FALSE after ms without one */
static BOOL next_event(EVENT *e, DWORD wait_ms)
{
    for (;;) {
        if (!rdone) {
            if (WaitForSingleObject(rov[rnext].hEvent, wait_ms) != WAIT_OBJECT_0)
                return FALSE;
            DWORD n;
            CHECK(GetOverlappedResult(cpin, &rov[rnext], &n, FALSE), "read %d", reads_done);
            rdone = TRUE;
            rdone_at = qpc100();
            roff = 0;
            reads_done++;
            CHECK(rhdr[rnext].DataUsed <= RSIZE, "read %d: %lu bytes", reads_done, rhdr[rnext].DataUsed);
        }
        KSSTREAM_HEADER *h = &rhdr[rnext];
        if (roff + sizeof(EVHDR) <= h->DataUsed) {
            EVHDR *v = (EVHDR *)(rbuf[rnext] + roff);
            CHECK(roff + sizeof *v + v->cbEvent <= h->DataUsed, "an event past the data");
            e->t = h->PresentationTime.Time + v->rtDelta;
            if (h->PresentationTime.Denominator && h->PresentationTime.Numerator != h->PresentationTime.Denominator)
                e->t = h->PresentationTime.Time * h->PresentationTime.Numerator / h->PresentationTime.Denominator +
                       v->rtDelta;
            e->group = v->dwChannelGroup;
            e->flags = v->dwFlags;
            e->n = v->cbEvent;
            memcpy(e->b, v + 1, v->cbEvent < sizeof e->b ? v->cbEvent : sizeof e->b);
            roff += PAD8(sizeof *v + v->cbEvent);
            return TRUE;
        }
        if (roff == 0) {
            char b1[24];
            note("read %d: empty, time %s, flags %lx", reads_done, ms(h->PresentationTime.Time, b1), h->OptionsFlags);
        }
        rdone = FALSE;
        post(rnext);
        rnext = (rnext + 1) % NR;
    }
}

static LONGLONG offs;                   /* master clock - qpc100 */
static LONGLONG clock_now(void) { return qpc100() + offs; }

static void show(const char *what, EVENT *e, LONGLONG want)
{
    char b1[24], b2[24];
    note("%s: %lu bytes %02x %02x %02x, group %lu, flags %lu, stamp %s ms after its time, read %s ms after", what, e->n,
         e->b[0], e->n > 1 ? e->b[1] : 0, e->n > 2 ? e->b[2] : 0, e->group, e->flags, ms(e->t - want, b1),
         ms(rdone_at + offs - e->t, b2));
}

/* the event that should come next: bytes, group, and the stamp within [-1, late] ms of want */
static void expect(const char *what, const BYTE *b, DWORD n, DWORD group, LONGLONG want, LONGLONG late)
{
    EVENT e;
    CHECK(next_event(&e, 3000), "%s did not come back", what);
    show(what, &e, want);
    CHECK(e.n == n, "%s: %lu bytes", what, e.n);
    for (DWORD i = 0; i < n; i++)
        CHECK(e.b[i] == b[i], "%s: byte %lu is %02x", what, i, e.b[i]);
    CHECK(e.group == group, "%s: group %lu", what, e.group);
    CHECK(e.flags == (n <= 3 && b[0] < 0xF0 ? 1u : 0u), "%s: flags %lu", what, e.flags);
    CHECK(e.t - want >= -10000 && e.t - want <= late, "%s: off its time", what);
}

/* which reads ended, and how many bytes each holds */
static void reads_state(const char *when)
{
    char b[200], *p = b;
    for (int k = 0; k < NR; k++) {
        DWORD r = WaitForSingleObject(rov[k].hEvent, 0);
        DWORD n = 0;
        BOOL ok = r == WAIT_OBJECT_0 && GetOverlappedResult(cpin, &rov[k], &n, FALSE);
        p += wsprintfA(p, " %d:%s/%lu/%lu", k, r == WAIT_OBJECT_0 ? (ok ? "done" : "err") : "wait",
                       rhdr[k].DataUsed, r == WAIT_OBJECT_0 && !ok ? GetLastError() : 0);
    }
    note("%s:%s", when, b);
}

static void diagnose(void)
{
    /* the loop's ways of giving back (tests/wdm/dmloop.cpp, groups 101-104):
     * a whole event and Notify of the miniport's service group; the same
     * with Notify(NULL); a byte per event, incomplete; all bytes in one
     * incomplete event */
    static const BYTE on[] = { 0x90, 0x3C, 0x40 };
    for (int style = 1; style <= 4; style++) {
        add(100 + style, 0, on, 3);
        flush(0);
        Sleep(2000);
        char w[40];
        wsprintfA(w, "way %d, 2 s after", style);
        reads_state(w);
    }
    for (int i = 0; i < 300; i++)
        add(104, 0, on, 3);
    flush(0);
    Sleep(1000);
    reads_state("1 s after 300 more");
    set_state(cpin, KSSTATE_PAUSE);
    Sleep(500);
    reads_state("capture PAUSE");
    set_state(cpin, KSSTATE_STOP);
    Sleep(500);
    reads_state("capture STOP");
    /* render timing alone, seen in the driver's log: 200 and 250 ms ahead */
    LONGLONG base = qpc100() + 2000000;
    add(1, 0, on, 3);
    add(1, 500000, on, 3);
    flush(base);
    Sleep(600);
    note("render: events for %lu.%lu and +50 ms written", (unsigned long)(base / 10000), (unsigned long)(base / 1000 % 10));
    set_state(rpin, KSSTATE_PAUSE);
    set_state(rpin, KSSTATE_STOP);
    CloseHandle(rpin);
    CloseHandle(cpin);
    Sleep(500);
    reads_state("closed");
    for (int k = 0; k < NR; k++)
        if (rhdr[k].DataUsed) {
            EVHDR *v = (EVHDR *)rbuf[k];
            note("read %d: %lu bytes, time %lu, first event %lu bytes group %lu delta %lu flags %lu: %02x %02x %02x", k,
                 rhdr[k].DataUsed, (unsigned long)rhdr[k].PresentationTime.Time, v->cbEvent, v->dwChannelGroup,
                 (unsigned long)v->rtDelta, v->dwFlags, rbuf[k][20], rbuf[k][21], rbuf[k][22]);
        }
    finish(99);
}

static BOOL ends_with(const char *s, const char *tail)
{
    int n = lstrlenA(s), m = lstrlenA(tail);
    return n >= m && !lstrcmpiA(s + n - m, tail);
}

static BOOL in_category(const GUID *cat, const char *tail)
{
    HDEVINFO set = SetupDiGetClassDevsA(cat, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return FALSE;
    static BYTE buf[600];
    SP_DEVICE_INTERFACE_DETAIL_DATA_A *det = (void *)buf;
    SP_DEVICE_INTERFACE_DATA id;
    BOOL found = FALSE;
    for (DWORD i = 0; i < 32 && !found; i++) {
        ZeroMemory(&id, sizeof id);
        id.cbSize = sizeof id;
        if (!SetupDiEnumDeviceInterfaces(set, NULL, cat, i, &id))
            break;
        det->cbSize = sizeof *det;
        DWORD need = 0;
        if (SetupDiGetDeviceInterfaceDetailA(set, &id, det, sizeof buf, &need, NULL) && ends_with(det->DevicePath, tail))
            found = TRUE;
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

static HANDLE open_pin(HANDLE filter, ULONG pin, ACCESS_MASK access)
{
    struct {
        KSPIN_CONNECT c;
        KSDATAFORMAT f;
    } conn;
    ZeroMemory(&conn, sizeof conn);
    conn.c.Interface.Set = KSINTERFACESETID_Standard;
    conn.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    conn.c.Medium.Set = KSMEDIUMSETID_Standard;
    conn.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    conn.c.PinId = pin;
    conn.c.Priority.PriorityClass = KSPRIORITY_NORMAL;
    conn.c.Priority.PrioritySubClass = 1;
    conn.f.FormatSize = sizeof conn.f;
    conn.f.MajorFormat = KSDATAFORMAT_TYPE_MUSIC;
    conn.f.SubFormat = SUBTYPE_DIRECTMUSIC;
    conn.f.Specifier = KSDATAFORMAT_SPECIFIER_NONE;
    HANDLE h = NULL;
    DWORD e = KsCreatePin(filter, &conn.c, access, &h);
    CHECK(!e && h, "KsCreatePin %lu: %lu", pin, e);
    return h;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] == 'T' || p[1] == 't'))
            debugcon = 1;
    char path[MAX_PATH];
    DWORD pl = GetModuleFileNameA(NULL, path, sizeof path);
    while (pl && path[pl - 1] != '\\')
        pl--;
    lstrcpyA(path + pl, "DMKSTEST.LOG");
    logf = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    /* the filter: KSCATEGORY_AUDIO, its reference string "DMusLoop" */
    HDEVINFO set = SetupDiGetClassDevsA(&KSCATEGORY_AUDIO, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    CHECK(set != INVALID_HANDLE_VALUE, "SetupDiGetClassDevs");
    static BYTE buf[600];
    static char fpath[600];
    SP_DEVICE_INTERFACE_DETAIL_DATA_A *det = (void *)buf;
    SP_DEVICE_INTERFACE_DATA id;
    for (DWORD i = 0; i < 32; i++) {
        ZeroMemory(&id, sizeof id);
        id.cbSize = sizeof id;
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &KSCATEGORY_AUDIO, i, &id))
            break;
        det->cbSize = sizeof *det;
        DWORD need = 0;
        if (!SetupDiGetDeviceInterfaceDetailA(set, &id, det, sizeof buf, &need, NULL))
            continue;
        note("audio interface %s", det->DevicePath);
        if (ends_with(det->DevicePath, "\\DMusLoop"))
            lstrcpyA(fpath, det->DevicePath);
    }
    SetupDiDestroyDeviceInfoList(set);
    CHECK(fpath[0], "no DMusLoop filter");
    note("render category %d, capture category %d", in_category(&KSCATEGORY_RENDER, "\\DMusLoop"),
         in_category(&KSCATEGORY_CAPTURE, "\\DMusLoop"));
    HANDLE filter = CreateFileA(fpath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    CHECK(filter != INVALID_HANDLE_VALUE, "the filter did not open");
    note("filter open");

    KSPROPERTY p;
    p.Set = KSPROPSETID_Pin;
    p.Id = KSPROPERTY_PIN_CTYPES;
    p.Flags = KSPROPERTY_TYPE_GET;
    ULONG pins = 0;
    DWORD n = 0;
    CHECK(DeviceIoControl(filter, IOCTL_KS_PROPERTY, &p, sizeof p, &pins, sizeof pins, &n, NULL) && pins == 4,
          "pin count %lu", pins);

    /* the pins: capture first, so nothing written is lost */
    cpin = open_pin(filter, 3, GENERIC_READ);
    note("capture pin open");
    rpin = open_pin(filter, 0, GENERIC_WRITE);
    note("render pin open");
    for (int k = 0; k < NR; k++)
        rov[k].hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    int diag = 0;
    for (const char *q = cmd; *q; q++)
        if (q[0] == '/' && (q[1] == 'D' || q[1] == 'd'))
            diag = 1;
    if (diag) {                         /* a master clock, then reads queued before RUN */
        HDEVINFO cs = SetupDiGetClassDevsA(&KSCATEGORY_CLOCK, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        static BYTE cb[600];
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *cd = (void *)cb;
        SP_DEVICE_INTERFACE_DATA ci;
        ZeroMemory(&ci, sizeof ci);
        ci.cbSize = sizeof ci;
        cd->cbSize = sizeof *cd;
        DWORD need = 0;
        if (cs != INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces(cs, NULL, &KSCATEGORY_CLOCK, 0, &ci) &&
            SetupDiGetDeviceInterfaceDetailA(cs, &ci, cd, sizeof cb, &need, NULL)) {
            note("clock %s", cd->DevicePath);
            HANDLE cf = CreateFileA(cd->DevicePath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
            HANDLE clk = NULL;
            KSCLOCK_CREATE cc;
            cc.CreateFlags = 0;
            DWORD ce = cf != INVALID_HANDLE_VALUE ? KsCreateClock(cf, &cc, &clk) : GetLastError();
            note("clock open %d, KsCreateClock %lu", cf != INVALID_HANDLE_VALUE, ce);
            if (!ce && clk) {
                KSPROPERTY mp;
                mp.Set = KSPROPSETID_Stream;
                mp.Id = KSPROPERTY_STREAM_MASTERCLOCK;
                mp.Flags = KSPROPERTY_TYPE_SET;
                DWORD n2;
                BOOL r1 = DeviceIoControl(cpin, IOCTL_KS_PROPERTY, &mp, sizeof mp, &clk, sizeof clk, &n2, NULL);
                DWORD e1 = GetLastError();
                BOOL r2 = DeviceIoControl(rpin, IOCTL_KS_PROPERTY, &mp, sizeof mp, &clk, sizeof clk, &n2, NULL);
                note("master clock on capture %d (%lu), render %d (%lu)", r1, r1 ? 0 : e1, r2, r2 ? 0 : GetLastError());
            }
        } else
            note("no clock interface");
        CHECK(set_state(cpin, KSSTATE_ACQUIRE) && set_state(cpin, KSSTATE_PAUSE), "capture PAUSE");
        for (int k = 0; k < NR; k++)
            post(k);
        CHECK(set_state(cpin, KSSTATE_RUN), "capture RUN");
    } else {
        CHECK(run(cpin), "capture RUN");
        for (int k = 0; k < NR; k++)
            post(k);
    }
    CHECK(run(rpin), "render RUN");

    char b1[24], b2[24];
    static const BYTE on[] = { 0x90, 0x3C, 0x40 }, cc[] = { 0xB1, 0x07, 0x64 }, off[] = { 0x80, 0x3C, 0x00 };
    static const BYTE pc[] = { 0xC2, 0x05 };

    /* "/D": how the port gives back what was captured, step by step (to
     * learn it on Windows 98 SE) */
    if (diag)
        diagnose();

    /* 1. time 0: at once; the stamp gives the master clock */
    LONGLONG t0 = qpc100();
    add(1, 0, on, 3);
    LONGLONG took = flush(0);
    EVENT e;
    CHECK(next_event(&e, 2000), "the event for time 0 did not come back");
    LONGLONG back = qpc100();
    offs = e.t - (t0 + back) / 2;
    note("time 0: written in %s ms, back after %s ms, master clock - QueryPerformanceCounter = %s ms", ms(took, b1),
         ms(back - t0, b2), ms(offs, (char[24]){ 0 }));
    CHECK(e.n == 3 && e.b[0] == 0x90 && e.group == 1 && e.flags == 1, "the event for time 0");
    CHECK(back - t0 < 300000, "the event for time 0 took %s ms", ms(back - t0, b1));

    /* 2. three events 200, 250 and 300 ms ahead in one write, groups 1, 2, 1 */
    LONGLONG base = clock_now() + 2000000;
    add(1, 0, on, 3);
    add(2, 500000, cc, 3);
    add(1, 1000000, off, 3);
    took = flush(base);
    note("timed events: written in %s ms", ms(took, b1));
    expect("note on", on, 3, 1, base, 300000);
    expect("controller", cc, 3, 2, base + 500000, 300000);
    expect("note off", off, 3, 1, base + 1000000, 300000);

    /* 3. two writes out of order: the later one is due first */
    base = clock_now();
    add(1, 0, off, 3);
    flush(base + 3000000);
    add(3, 0, pc, 2);
    flush(base + 1000000);
    expect("the second write", pc, 2, 3, base + 1000000, 300000);
    expect("the first write", off, 3, 1, base + 3000000, 300000);

    /* 4. system exclusive: 12 bytes, then 5000 */
    static BYTE sx[5000];
    sx[0] = 0xF0;
    for (int i = 1; i < 4999; i++)
        sx[i] = (BYTE)(i & 0x7F);
    sx[4999] = 0xF7;
    static BYTE sx12[12] = { 0xF0, 0x7D, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xF7 };
    base = clock_now() + 1000000;
    add(1, 0, sx12, 12);
    flush(base);
    expect("12-byte system exclusive", sx12, 12, 1, base, 300000);
    {
        static BYTE big[sizeof(EVHDR) + 5008];
        EVHDR *h = (EVHDR *)big;
        h->cbEvent = 5000;
        h->dwChannelGroup = 1;
        h->rtDelta = 0;
        h->dwFlags = 0;
        memcpy(h + 1, sx, 5000);
        memcpy(wbuf, big, sizeof big);
        wused = PAD8(sizeof *h + 5000);
    }
    base = clock_now() + 1000000;
    flush(base);
    /* a page is the most an event holds: the port may cut it into pieces */
    DWORD got = 0;
    int pieces = 0;
    while (got < 5000) {
        CHECK(next_event(&e, 3000), "the long system exclusive: %lu of 5000 bytes", got);
        pieces++;
        CHECK(e.n <= 5000 - got && e.group == 1, "a piece of %lu bytes", e.n);
        for (DWORD i = 0; i < e.n; i++)
            CHECK(e.b[i] == sx[got + i], "the long system exclusive: byte %lu", got + i);
        got += e.n;
        if (pieces == 1)
            note("5000-byte system exclusive: first piece %lu bytes, stamp %s ms after its time", e.n,
                 ms(e.t - base, b1));
    }
    note("5000-byte system exclusive back in %d piece(s)", pieces);

    /* 5. stopping the render pin drops what waits */
    base = clock_now() + 3000000;
    add(1, 0, on, 3);
    flush(base);
    Sleep(50);
    CHECK(set_state(rpin, KSSTATE_PAUSE) && set_state(rpin, KSSTATE_STOP), "render STOP");
    Sleep(500);
    CHECK(run(rpin), "render RUN again");
    BOOL late = next_event(&e, 600);
    if (late)
        show("after STOP", &e, base);
    CHECK(!late, "an event written before STOP came back");
    note("an event waiting at STOP is dropped");
    base = clock_now();
    add(4, 0, cc, 3);
    flush(0);
    expect("after RUN again", cc, 3, 4, base, 300000);

    /* 6. close: the render pin, then capture with its reads waiting */
    CHECK(set_state(rpin, KSSTATE_PAUSE) && set_state(rpin, KSSTATE_STOP), "render STOP at the end");
    CHECK(CloseHandle(rpin), "closing the render pin");
    CHECK(CloseHandle(cpin), "closing the capture pin");
    int ended = 0;
    for (int k = 0; k < NR; k++)
        if (WaitForSingleObject(rov[k].hEvent, 2000) == WAIT_OBJECT_0)
            ended++;
    note("%d of %d waiting reads ended at close", ended, NR);
    CHECK(ended == NR, "reads still waiting after close");
    CHECK(CloseHandle(filter), "closing the filter");
    note("PASS");
    finish(0);
}
