/* KSTEST.EXE - plays through a WDM audio driver with kernel streaming, as
 * a program does without WINMM (docs/WDM.md): AC97WDM.SYS under PortCls
 * and KS.SYS on QEMU's AC'97. SETUPAPI finds the render filter, CreateFile
 * opens it, a KS property counts its pins, KSUSER's KsCreatePin connects
 * pin 0 for 16-bit stereo at 48 kHz, the connection state goes to RUN, and
 * 1.5 s of a 1000 Hz tone goes out in 100 ms frames, four of them queued
 * with overlapped IOCTL_KS_WRITE_STREAM; then 500 Hz for 1 s. QEMU records
 * the codec (scripts/wavcheck.py). "KSTEST /T" writes to the debug
 * console; the exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <initguid.h>
#include <mmsystem.h>
#include <ks.h>
#include <ksmedia.h>
#include <setupapi.h>

static int check_no;

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static void out(const char *s)
{
    for (const char *p = s; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)lstrlenA(s), &w, NULL);
}

static void note(const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "KSTEST: ");
    wvsprintfA(b + 8, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

#define CHECK(cond, ...) do { check_no++; if (!(cond)) { note("FAIL %d (line %d, error %d)", check_no, __LINE__, (int)GetLastError()); note(__VA_ARGS__); ExitProcess((UINT)check_no); } } while (0)

#define RATE 48000
#define FRAME (RATE * 4 / 10)           /* 100 ms */
#define NQ 4

static short frames[NQ][FRAME / 2];
static KSSTREAM_HEADER hdr[NQ];
static OVERLAPPED ov[NQ];
static DWORD phase;

static void tone(short *b, DWORD hz)
{
    /* a sine from a table of 48 steps per 1000 Hz period would be enough;
     * an integer sine by the rotation of a vector keeps it exact */
    static const short sine48[48] = {
        0, 2139, 4240, 6270, 8191, 9969, 11585, 12997, 14189, 15137, 15826, 16244,
        16384, 16244, 15826, 15137, 14189, 12997, 11585, 9969, 8191, 6270, 4240, 2139,
        0, -2139, -4240, -6270, -8191, -9969, -11585, -12997, -14189, -15137, -15826, -16244,
        -16384, -16244, -15826, -15137, -14189, -12997, -11585, -9969, -8191, -6270, -4240, -2139,
    };
    DWORD step = hz / 500;              /* in 48ths of a period per two samples: 1000 Hz = 1 step */
    for (int i = 0; i < FRAME / 4; i++) {
        short v = sine48[(phase / 2) % 48];
        phase += step;
        b[i * 2] = b[i * 2 + 1] = v;
    }
}

static BOOL set_state(HANDLE pin, KSSTATE st)
{
    KSPROPERTY p;
    p.Set = KSPROPSETID_Connection;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    DWORD n;
    return DeviceIoControl(pin, IOCTL_KS_PROPERTY, &p, sizeof p, &st, sizeof st, &n, NULL);
}

static void submit(HANDLE pin, int k, DWORD hz)
{
    tone(frames[k], hz);
    ZeroMemory(&hdr[k], sizeof hdr[k]);
    hdr[k].Size = sizeof hdr[k];
    hdr[k].FrameExtent = FRAME;
    hdr[k].DataUsed = FRAME;
    hdr[k].Data = frames[k];
    ZeroMemory(&ov[k], sizeof ov[k]);
    DWORD n;
    BOOL r = DeviceIoControl(pin, IOCTL_KS_WRITE_STREAM, NULL, 0, &hdr[k], sizeof hdr[k], &n, &ov[k]);
    CHECK(r || GetLastError() == ERROR_IO_PENDING, "IOCTL_KS_WRITE_STREAM");
}

void __stdcall start(void)
{
    /* the render filter */
    HDEVINFO set = SetupDiGetClassDevsA(&KSCATEGORY_RENDER, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    CHECK(set != INVALID_HANDLE_VALUE, "SetupDiGetClassDevs");
    SP_DEVICE_INTERFACE_DATA id;
    ZeroMemory(&id, sizeof id);
    id.cbSize = sizeof id;
    /* three: the wave filter ("...\Wave"), the FM synthesizer's MIDI filter
     * and the DirectMusic loop (DMKSTEST's) */
    static BYTE buf[512];
    SP_DEVICE_INTERFACE_DETAIL_DATA_A *det = (void *)buf;
    static char wave[512];
    for (DWORD i = 0; i < 3; i++) {
        CHECK(SetupDiEnumDeviceInterfaces(set, NULL, &KSCATEGORY_RENDER, i, &id), "no render interface");
        det->cbSize = sizeof *det;
        DWORD need = 0;
        CHECK(SetupDiGetDeviceInterfaceDetailA(set, &id, det, sizeof buf, &need, NULL), "interface detail");
        DWORD n = lstrlenA(det->DevicePath);
        if (n > 5 && !lstrcmpiA(det->DevicePath + n - 5, "\\Wave"))
            lstrcpyA(wave, det->DevicePath);
    }
    CHECK(!SetupDiEnumDeviceInterfaces(set, NULL, &KSCATEGORY_RENDER, 3, &id) && GetLastError() == ERROR_NO_MORE_ITEMS,
          "a fourth render interface");
    CHECK(wave[0], "no wave filter");
    lstrcpyA(det->DevicePath, wave);
    SetupDiDestroyDeviceInfoList(set);
    note("filter %s", det->DevicePath);
    HANDLE filter = CreateFileA(det->DevicePath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    CHECK(filter != INVALID_HANDLE_VALUE, "the filter did not open");

    /* KSPROPERTY_PIN_CTYPES: four pins, the streams, the speaker and the microphone */
    KSPROPERTY p;
    p.Set = KSPROPSETID_Pin;
    p.Id = KSPROPERTY_PIN_CTYPES;
    p.Flags = KSPROPERTY_TYPE_GET;
    ULONG pins = 0;
    DWORD n = 0;
    CHECK(DeviceIoControl(filter, IOCTL_KS_PROPERTY, &p, sizeof p, &pins, sizeof pins, &n, NULL) && pins == 4,
          "pin count %u", (unsigned)pins);

    /* the pin: 16-bit stereo, 48 kHz */
    struct {
        KSPIN_CONNECT c;
        KSDATAFORMAT_WAVEFORMATEX f;
    } conn;
    ZeroMemory(&conn, sizeof conn);
    conn.c.Interface.Set = KSINTERFACESETID_Standard;
    conn.c.Interface.Id = KSINTERFACE_STANDARD_STREAMING;
    conn.c.Medium.Set = KSMEDIUMSETID_Standard;
    conn.c.Medium.Id = KSMEDIUM_TYPE_ANYINSTANCE;
    conn.c.PinId = 0;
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
    HANDLE pin = NULL;
    DWORD e = KsCreatePin(filter, &conn.c, GENERIC_WRITE, &pin);
    CHECK(!e && pin, "KsCreatePin: %u", (unsigned)e);
    CHECK(set_state(pin, KSSTATE_ACQUIRE) && set_state(pin, KSSTATE_PAUSE), "ACQUIRE and PAUSE");

    /* 15 frames of 1000 Hz, then 10 of 500 Hz, four queued */
    int sent = 0, done = 0, total = 25;
    for (int k = 0; k < NQ; k++)
        submit(pin, k, 1000), sent++;
    CHECK(set_state(pin, KSSTATE_RUN), "RUN");
    DWORD t0 = GetTickCount();
    while (done < total) {
        int k = done % NQ;
        DWORD got = 0;
        CHECK(GetOverlappedResult(pin, &ov[k], &got, TRUE), "frame %d", done);
        CHECK(hdr[k].DataUsed == FRAME, "frame %d: %u bytes used", done, (unsigned)hdr[k].DataUsed);
        done++;
        if (sent < total)
            submit(pin, k, sent < 15 ? 1000 : 500), sent++;
    }
    DWORD ms = GetTickCount() - t0;
    note("%d frames of 100 ms in %u ms", total, (unsigned)ms);
    CHECK(ms > 2000 && ms < 3500, "the stream took %u ms", (unsigned)ms);
    Sleep(500);                         /* a write completes once it is in the port's ring: let it drain */
    CHECK(set_state(pin, KSSTATE_PAUSE) && set_state(pin, KSSTATE_STOP), "STOP");
    CHECK(CloseHandle(pin), "closing the pin");
    CHECK(CloseHandle(filter), "closing the filter");
    note("a tone through AC97WDM.SYS, PortCls and KS");
    note("PASS");
    ExitProcess(0);
}
