/* KSPOS.EXE - when a WDM audio driver's render pin completes its stream
 * writes and what KSPROPERTY_AUDIO_POSITION says meanwhile (docs/WDM.md),
 * for comparing PortCls with Windows 98 SE's. It opens the first render
 * filter with a PCM sink pin by kernel streaming, without WINMM or
 * KMixer, as 16-bit stereo at 48 kHz, and:
 *
 *   A  queues four 20 ms writes in PAUSE and looks at them for 100 ms;
 *   B  runs, keeps four queued until 25 are sent (500 ms), notes when
 *      each write completes and the position then, and every 10 ms;
 *   C  lets it run dry for 200 ms, then sends five more;
 *   D  pauses for 200 ms with four queued, and runs again;
 *   E  stops with four queued: how they end, and the position;
 *   F  runs once more from the start with ten writes;
 *   G  the same with six writes of 100 ms, which take several mappings
 *      each on a scatter/gather chip, then closes with four queued.
 *
 * The left channel is a ramp of the frame number and the right one a
 * level per write (1000 times its number in the phase, plus 1), so a
 * recording of the card shows order, repeats and gaps.
 *
 * "KSPOS /L" plays through AC97WDM.SYS's "PciLoop" subdevice instead, a
 * WavePci miniport without hardware (tests/wdm/pciloop.cpp).
 *
 * "KSPOS" writes KSPOS.LOG next to the program and only reports; "KSPOS
 * /T" writes to the debug console too and checks: nothing is played or
 * completed before RUN, PlayOffset never passes WriteOffset nor goes
 * back, 500 ms take 500 ms, a write completes no earlier than it was
 * played (less 60 ms the driver may hold), PAUSE holds the position, and
 * STOP ends every write and takes the position to 0. The exit code is
 * the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <initguid.h>
#include <mmsystem.h>
#include <ks.h>
#include <ksmedia.h>
#include <setupapi.h>

#define RATE 48000u
#define PIECE (RATE / 50 * 4)           /* 20 ms in bytes */
#define PIECES 5                        /* the longest write, in those */
#define NQ 4

static int check_no, checking, loop;
static HANDLE logf = INVALID_HANDLE_VALUE;
static char logb[24000];
static DWORD logn;

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

/* kept in memory until the end: a file write would disturb the timing */
static void note(const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "KSPOS: ");
    wvsprintfA(b + 7, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    DWORD n = (DWORD)lstrlenA(b);
    if (logn + n < sizeof logb) {
        lstrcpyA(logb + logn, b);
        logn += n;
    }
}

static void finish(int code)
{
    DWORD w;
    if (checking)
        for (DWORD i = 0; i < logn; i++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(logb[i]));
    if (logf != INVALID_HANDLE_VALUE) {
        WriteFile(logf, logb, logn, &w, NULL);
        CloseHandle(logf);
    }
    ExitProcess((UINT)code);
}

/* what the probe itself needs */
#define NEED(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d, error %d)", check_no, __LINE__, (int)GetLastError()); note(__VA_ARGS__); finish(check_no); } } while (0)
/* what is only checked with /T */
#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("%s %d (line %d)", (LPSTR)(checking ? "FAIL" : "differs"), check_no, __LINE__); note(__VA_ARGS__); if (checking) finish(check_no); } } while (0)

static LARGE_INTEGER freq, zero;

/* tenths of a millisecond since the probe started */
static DWORD now(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (DWORD)(((ULONGLONG)(c.QuadPart - zero.QuadPart) * 10000) / (DWORD)freq.QuadPart);
}

static HANDLE pin;
static short data[NQ][PIECES * PIECE / 2];
static DWORD piece = PIECE;
static KSSTREAM_HEADER hdr[NQ];
static OVERLAPPED ov[NQ];
static DWORD sent, done, frame_no, label, run_at, last_play;
static int bad_order, went_back, early;

static BOOL set_state(KSSTATE st)
{
    KSPROPERTY p;
    p.Set = KSPROPSETID_Connection;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    DWORD n;
    return DeviceIoControl(pin, IOCTL_KS_PROPERTY, &p, sizeof p, &st, sizeof st, &n, NULL);
}

static DWORD position(DWORD *wr)
{
    KSPROPERTY p;
    KSAUDIO_POSITION a = { 0, 0 };
    p.Set = KSPROPSETID_Audio;
    p.Id = KSPROPERTY_AUDIO_POSITION;
    p.Flags = KSPROPERTY_TYPE_GET;
    DWORD n;
    if (!DeviceIoControl(pin, IOCTL_KS_PROPERTY, &p, sizeof p, &a, sizeof a, &n, NULL))
        note("position: error %d", (int)GetLastError());
    *wr = (DWORD)a.WriteOffset;
    DWORD play = (DWORD)a.PlayOffset;
    if (play > *wr)
        bad_order++;
    if (play < last_play)
        went_back++;
    last_play = play;
    return play;
}

static void submit(void)
{
    DWORD k = sent % NQ;
    label++;
    for (DWORD i = 0; i < piece / 4; i++) {
        data[k][i * 2] = (short)(frame_no++ & 0x3FFF);
        data[k][i * 2 + 1] = (short)(label * 1000 + 1);
    }
    ZeroMemory(&hdr[k], sizeof hdr[k]);
    hdr[k].Size = sizeof hdr[k];
    hdr[k].PresentationTime.Numerator = 1;
    hdr[k].PresentationTime.Denominator = 1;
    hdr[k].FrameExtent = piece;
    hdr[k].DataUsed = piece;
    hdr[k].Data = data[k];
    HANDLE e = ov[k].hEvent;
    ZeroMemory(&ov[k], sizeof ov[k]);
    ov[k].hEvent = e;
    DWORD n;
    BOOL r = DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &hdr[k], sizeof hdr[k], &n, &ov[k]);
    NEED(r || GetLastError() == ERROR_IO_PENDING, "IOCTL_KS_WRITE_STREAM %d", (int)sent);
    sent++;
}

/* notes the writes that finished, in order */
static void collect(char phase)
{
    while (done < sent && WaitForSingleObject(ov[done % NQ].hEvent, 0) == WAIT_OBJECT_0) {
        DWORD k = done % NQ, got = 0, w, p, e = 0;
        if (!GetOverlappedResult(pin, &ov[k], &got, FALSE))
            e = GetLastError();
        p = w = 0;
        if (pin)
            p = position(&w);
        done++;
        note("%c %5u write %u ended (error %u), play %u write %u", phase, (unsigned)(now() - run_at), (unsigned)done,
             (unsigned)e, (unsigned)p, (unsigned)w);
        /* 60 ms: what a driver may take ahead of the hardware */
        if (!e && p + 3 * PIECE < done * piece)
            early++;
    }
}

/* for MS milliseconds: collects, keeps the queue full up to UNTIL writes
 * and notes the position every STEP ms */
static void watch(char phase, DWORD ms, DWORD until, DWORD step, int till_done)
{
    DWORD t0 = now(), next = t0;
    while (now() - t0 < ms * 10) {
        collect(phase);
        while (sent < until && sent - done < NQ)
            submit();
        if (till_done && done == until)
            break;
        if ((int)(now() - next) >= 0) {
            DWORD w, p = position(&w);
            note("%c %5u play %u write %u", phase, (unsigned)(now() - run_at), (unsigned)p, (unsigned)w);
            next += step * 10;
        }
        Sleep(1);
    }
}

static BOOL has_pcm_sink(HANDLE f, ULONG *id)
{
    KSPROPERTY p;
    p.Set = KSPROPSETID_Pin;
    p.Id = KSPROPERTY_PIN_CTYPES;
    p.Flags = KSPROPERTY_TYPE_GET;
    ULONG pins = 0;
    DWORD n;
    if (!DeviceIoControl(f, IOCTL_KS_PROPERTY, &p, sizeof p, &pins, sizeof pins, &n, NULL))
        return FALSE;
    for (ULONG i = 0; i < pins; i++) {
        KSP_PIN q;
        ULONG v = 0;
        static BYTE buf[2048];
        ZeroMemory(&q, sizeof q);
        q.Property.Set = KSPROPSETID_Pin;
        q.Property.Flags = KSPROPERTY_TYPE_GET;
        q.PinId = i;
        q.Property.Id = KSPROPERTY_PIN_DATAFLOW;
        if (!DeviceIoControl(f, IOCTL_KS_PROPERTY, &q, sizeof q, &v, sizeof v, &n, NULL) || v != KSPIN_DATAFLOW_IN)
            continue;
        q.Property.Id = KSPROPERTY_PIN_COMMUNICATION;
        if (!DeviceIoControl(f, IOCTL_KS_PROPERTY, &q, sizeof q, &v, sizeof v, &n, NULL) || v != KSPIN_COMMUNICATION_SINK)
            continue;
        q.Property.Id = KSPROPERTY_PIN_DATARANGES;
        if (!DeviceIoControl(f, IOCTL_KS_PROPERTY, &q, sizeof q, buf, sizeof buf, &n, NULL) ||
            n < sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE))
            continue;
        KSDATARANGE *r = (KSDATARANGE *)(buf + sizeof(KSMULTIPLE_ITEM));
        if (IsEqualGUID(&r->MajorFormat, &KSDATAFORMAT_TYPE_AUDIO)) {
            *id = i;
            return TRUE;
        }
    }
    return FALSE;
}

void __stdcall start(void)
{
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] == 'T' || c[1] == 't'))
            checking = 1;
        else if (c[0] == '/' && (c[1] == 'L' || c[1] == 'l'))
            loop = 1;
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, sizeof path - 4);
    while (n && path[n - 1] != '\\')
        n--;
    lstrcpyA(path + n, "KSPOS.LOG");
    logf = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&zero);

    const GUID *cls = loop ? &KSCATEGORY_AUDIO : &KSCATEGORY_RENDER;
    HDEVINFO set = SetupDiGetClassDevsA(cls, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    NEED(set != INVALID_HANDLE_VALUE, "SetupDiGetClassDevs");
    HANDLE filter = INVALID_HANDLE_VALUE;
    ULONG pin_id = 0;
    static BYTE buf[512];
    SP_DEVICE_INTERFACE_DETAIL_DATA_A *det = (void *)buf;
    for (DWORD i = 0; i < 16; i++) {
        SP_DEVICE_INTERFACE_DATA id;
        ZeroMemory(&id, sizeof id);
        id.cbSize = sizeof id;
        if (!SetupDiEnumDeviceInterfaces(set, NULL, cls, i, &id))
            break;
        det->cbSize = sizeof *det;
        DWORD need = 0;
        if (!SetupDiGetDeviceInterfaceDetailA(set, &id, det, sizeof buf, &need, NULL))
            continue;
        note("interface %s", det->DevicePath);
        /* not the software filters (KMixer, the synthesizers) of SE */
        if ((det->DevicePath[4] | 0x20) == 's')
            continue;
        DWORD len = (DWORD)lstrlenA(det->DevicePath);
        if (loop && (len < 8 || lstrcmpiA(det->DevicePath + len - 8, "\\PciLoop")))
            continue;
        filter = CreateFileA(det->DevicePath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
        if (filter == INVALID_HANDLE_VALUE)
            continue;
        if (has_pcm_sink(filter, &pin_id))
            break;
        CloseHandle(filter);
        filter = INVALID_HANDLE_VALUE;
    }
    NEED(filter != INVALID_HANDLE_VALUE, "no render filter with a PCM sink pin");
    note("filter %s, pin %u", det->DevicePath, (unsigned)pin_id);

    struct {
        KSPIN_CONNECT c;
        KSDATAFORMAT_WAVEFORMATEX f;
    } conn;
    ZeroMemory(&conn, sizeof conn);
    conn.c.Interface.Set = KSINTERFACESETID_Standard;
    conn.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    conn.c.Medium.Set = KSMEDIUMSETID_Standard;
    conn.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    conn.c.PinId = pin_id;
    conn.c.Priority.PriorityClass = KSPRIORITY_NORMAL;
    conn.c.Priority.PrioritySubClass = 1;
    conn.f.DataFormat.FormatSize = sizeof conn.f;
    conn.f.DataFormat.SampleSize = 4;
    conn.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    conn.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    conn.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    conn.f.WaveFormatEx.wFormatTag = WAVE_FORMAT_PCM;
    conn.f.WaveFormatEx.nChannels = 2;
    conn.f.WaveFormatEx.nSamplesPerSec = RATE;
    conn.f.WaveFormatEx.nAvgBytesPerSec = RATE * 4;
    conn.f.WaveFormatEx.nBlockAlign = 4;
    conn.f.WaveFormatEx.wBitsPerSample = 16;
    DWORD e;
    /* SE's mixer keeps the pin for a while after the last sound */
    for (int i = 0; (e = KsCreatePin(filter, &conn.c, GENERIC_WRITE, &pin)) == ERROR_NO_SYSTEM_RESOURCES && i < 30; i++)
        Sleep(500);
    NEED(!e && pin, "KsCreatePin: %u", (unsigned)e);
    for (int k = 0; k < NQ; k++) {
        ov[k].hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
        NEED(ov[k].hEvent, "CreateEvent");
    }

    DWORD p, w;
    NEED(set_state(KSSTATE_ACQUIRE) && set_state(KSSTATE_PAUSE), "ACQUIRE and PAUSE");
    run_at = now();
    watch('A', 100, NQ, 50, 0);
    p = position(&w);
    note("A: 4 writes in PAUSE: play %u write %u, %u ended", (unsigned)p, (unsigned)w, (unsigned)done);
    CHECK(p == 0, "PlayOffset %u before RUN", (unsigned)p);
    CHECK(done == 0, "%u writes ended before RUN", (unsigned)done);

    run_at = now();
    NEED(set_state(KSSTATE_RUN), "RUN");
    watch('B', 1500, 25, 10, 1);
    DWORD t = now() - run_at;
    note("B: 25 writes of 20 ms ended after %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(done == 25, "%u of 25 writes ended", (unsigned)done);
    CHECK(t > 4300 && t < 6500, "500 ms took %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(early <= 3, "%u writes ended early", (unsigned)early);

    watch('C', 200, sent, 40, 0);
    p = position(&w);
    note("C: dry for 200 ms: play %u write %u of %u sent", (unsigned)p, (unsigned)w, (unsigned)(sent * PIECE));
    CHECK(p == sent * PIECE, "PlayOffset %u after everything played", (unsigned)p);
    t = now();
    watch('C', 1000, 30, 20, 1);
    t = now() - t;
    note("C: 5 more writes ended after %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(done == 30, "%u of 30 writes ended", (unsigned)done);
    CHECK(t > 500 && t < 2500, "100 ms took %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));

    watch('D', 100, 34, 20, 0);
    watch('D', 1, 38, 1, 0);
    NEED(set_state(KSSTATE_PAUSE), "PAUSE");
    DWORD p0 = position(&w), d0;
    collect('D');
    d0 = done;
    watch('D', 200, sent, 100, 0);
    p = position(&w);
    note("D: 200 ms of PAUSE: play %u to %u, %u writes ended meanwhile", (unsigned)p0, (unsigned)p, (unsigned)(done - d0));
    CHECK(p == p0, "PlayOffset moved from %u to %u in PAUSE", (unsigned)p0, (unsigned)p);
    CHECK(done == d0, "%u writes ended in PAUSE", (unsigned)(done - d0));
    NEED(set_state(KSSTATE_RUN), "RUN after PAUSE");
    watch('D', 1000, sent, 20, 1);
    note("D: after the PAUSE %u of %u writes ended", (unsigned)done, (unsigned)sent);
    CHECK(done == sent, "%u of %u writes ended", (unsigned)done, (unsigned)sent);
    watch('D', 100, sent, 50, 0);
    CHECK(!bad_order, "PlayOffset passed WriteOffset %d times", bad_order);
    CHECK(!went_back, "PlayOffset went back %d times", went_back);

    while (sent - done < NQ)
        submit();
    watch('E', 10, sent, 10, 0);
    set_state(KSSTATE_PAUSE);
    set_state(KSSTATE_ACQUIRE);
    set_state(KSSTATE_STOP);
    watch('E', 50, sent, 100, 1);
    p = position(&w);
    note("E: stopped with writes queued: %u of %u ended, play %u write %u", (unsigned)done, (unsigned)sent, (unsigned)p,
         (unsigned)w);
    CHECK(done == sent, "STOP left %u writes", (unsigned)(sent - done));
    CHECK(p == 0 && w == 0, "position %u, %u after STOP", (unsigned)p, (unsigned)w);

    /* again from the start, on the same pin */
    sent = done = label = last_play = 0;
    NEED(set_state(KSSTATE_ACQUIRE) && set_state(KSSTATE_PAUSE), "ACQUIRE and PAUSE again");
    while (sent < NQ)
        submit();
    run_at = now();
    NEED(set_state(KSSTATE_RUN), "RUN again");
    watch('F', 1000, 10, 20, 1);
    t = now() - run_at;
    note("F: 10 writes ended after %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(done == 10, "%u of 10 writes ended", (unsigned)done);
    CHECK(t > 1300 && t < 3500, "200 ms took %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    watch('F', 100, sent, 50, 0);
    NEED(set_state(KSSTATE_PAUSE) && set_state(KSSTATE_ACQUIRE) && set_state(KSSTATE_STOP), "STOP");

    sent = done = label = last_play = 0;
    piece = PIECES * PIECE;
    NEED(set_state(KSSTATE_ACQUIRE) && set_state(KSSTATE_PAUSE), "ACQUIRE and PAUSE a third time");
    while (sent < NQ)
        submit();
    run_at = now();
    NEED(set_state(KSSTATE_RUN), "RUN a third time");
    watch('G', 1500, 6, 50, 1);
    t = now() - run_at;
    note("G: 6 writes of 100 ms ended after %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(done == 6, "%u of 6 writes ended", (unsigned)done);
    CHECK(t > 5300 && t < 8000, "600 ms took %u.%u ms", (unsigned)(t / 10), (unsigned)(t % 10));
    CHECK(!bad_order, "PlayOffset passed WriteOffset %d times", bad_order);
    watch('G', 100, 10, 50, 0);
    NEED(CloseHandle(pin) && CloseHandle(filter), "closing");
    pin = NULL;
    collect('G');
    note("G: closed: %u of %u writes ended", (unsigned)done, (unsigned)sent);
    note("PASS");
    finish(0);
}
