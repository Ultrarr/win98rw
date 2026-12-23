/* RECTEST.EXE - recording: WINMM's waveIn and DSOUND's capture
 * (IDirectSoundCapture, its buffers and notifications, full duplex).
 * Without switches it checks the devices, formats and buffers without
 * recording (any card, test.img). With /R it records QEMU's input, a
 * 1000 Hz tone that scripts/test-qemu.sh plays into the AC'97 codec:
 * waveIn at 22 kHz 16-bit mono and 11 kHz 8-bit stereo, a looping
 * DirectSound capture buffer, and a full duplex object that plays and
 * records at once (on a card that can). Each recording must be mostly
 * the tone (Goertzel). With /P (for people, on real hardware) it records
 * 3 s from the card's input (the microphone) and plays them back.
 * Prints "RECTEST: PASS"; the exit code is the number of the failed
 * check. With /T the output also goes to the QEMU debug
 * console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>              /* the dsound.h GUIDs only */
#include <dsound.h>

static int testmode;
static HANDLE out;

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

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void num(const char *what, long v)
{
    char b[80], t[16];
    int n = 0, i = 0, neg = v < 0;
    unsigned long u = neg ? -(unsigned long)v : (unsigned long)v;
    do t[n++] = (char)('0' + u % 10); while (u /= 10);
    for (const char *p = what; *p && i < 60; p++) b[i++] = *p;
    b[i++] = ' ';
    if (neg) b[i++] = '-';
    while (n) b[i++] = t[--n];
    b[i++] = '\r'; b[i++] = '\n'; b[i] = 0;
    say("RECTEST: ");
    say(b);
}

static void fail(int n, const char *what)
{
    char b[9] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 100), (char)('0' + n / 10 % 10), (char)('0' + n % 10), 0 };
    say("RECTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}

#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)
#define OK(n, hr, what) CHECK(n, (hr) == DS_OK, what)

static char big[132300];                    /* 3 s of 22 kHz 16-bit mono */

/* sine from a 64-entry quarter table, no FPU needed */
static const short q[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039,
    11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159,
    20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245,
    27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113, 31356, 31580,
    31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767 };

static int sine(unsigned ph)                /* ph: 0..65535 is one period */
{
    unsigned i = (ph >> 8) & 255, k = i & 63;
    int v = (i & 64) ? q[64 - k] : q[k];
    return i & 128 ? -v : v;
}

/* n bytes of a tone at hz (half amplitude) in 16-bit mono or 8-bit mono */
static void tone(void *buf, unsigned n, unsigned rate, unsigned hz, int bits, unsigned *ph)
{
    unsigned step = (unsigned)((unsigned long long)hz * 65536 / rate);
    unsigned char *b = buf;
    short *s = buf;
    for (unsigned i = 0; i < n / (unsigned)(bits / 8); i++, *ph += step) {
        int v = sine(*ph & 0xFFFF) / 2;
        if (bits == 8)
            *b++ = (unsigned char)((v >> 8) + 128);
        else
            *s++ = (short)v;
    }
}

static void fmt(WAVEFORMATEX *f, unsigned rate, int bits, int ch)
{
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(ch * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
    f->cbSize = 0;
}

/* Goertzel: the share of the energy of n samples at the frequency whose
 * k = 2 cos(2 pi f / rate) */
static double share(const short *x, unsigned n, unsigned step, double k)
{
    double a = 0, b = 0, e = 0;
    for (unsigned i = 0; i < n; i++) {
        double v = x[i * step], t = v + k * a - b;
        b = a;
        a = t;
        e += v * v;
    }
    double p = a * a + b * b - k * a * b;
    return e > 0 ? p / (e * n / 2) : 0;
}

/* ------------------------------------------------------------ waveIn */

static volatile LONG in_opens, in_datas, in_closes;
static void CALLBACK on_wavein(HWAVEIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    if (msg == WIM_OPEN) in_opens++;
    if (msg == WIM_DATA) in_datas++;
    if (msg == WIM_CLOSE) in_closes++;
}

/* Records for 0.8 s at rate/bits/ch into four headers of 0.1 s, put back
 * as they come; QEMU's input plays a 1000 Hz tone (scripts/test-qemu.sh),
 * which must be most of the last full header. k1000 = 2 cos(2 pi 1000 /
 * rate). */
static void record(int n, unsigned rate, int bits, int ch, double k1000)
{
    WAVEFORMATEX f;
    fmt(&f, rate, bits, ch);
    HWAVEIN h = NULL;
    in_opens = in_datas = in_closes = 0;
    CHECK(n, waveInOpen(&h, WAVE_MAPPER, &f, (DWORD_PTR)on_wavein, 0, CALLBACK_FUNCTION) == 0, "waveInOpen");
    CHECK(n, in_opens == 1, "WIM_OPEN");
    HWAVEIN h2;
    CHECK(n, waveInOpen(&h2, 0, &f, 0, 0, CALLBACK_NULL) == MMSYSERR_ALLOCATED, "a second waveInOpen");
    static WAVEHDR hd[4];
    unsigned bytes = f.nAvgBytesPerSec / 10 / f.nBlockAlign * f.nBlockAlign;
    for (int i = 0; i < 4; i++) {
        memset(&hd[i], 0, sizeof hd[i]);
        hd[i].lpData = big + i * bytes;
        hd[i].dwBufferLength = bytes;
        CHECK(n, waveInPrepareHeader(h, &hd[i], sizeof hd[i]) == 0, "waveInPrepareHeader");
        CHECK(n, waveInAddBuffer(h, &hd[i], sizeof hd[i]) == 0, "waveInAddBuffer");
    }
    MMTIME t;
    t.wType = TIME_MS;
    waveInGetPosition(h, &t, sizeof t);
    CHECK(n, t.u.ms == 0, "the position before waveInStart");
    DWORD t0 = timeGetTime();
    CHECK(n + 1, waveInStart(h) == 0, "waveInStart");
    int full = 0, last = -1;
    while (timeGetTime() - t0 < 800) {
        Sleep(10);
        for (int i = 0; i < 4; i++)
            if (hd[i].dwFlags & WHDR_DONE) {
                CHECK(n + 2, hd[i].dwBytesRecorded == bytes, "a returned header is full");
                full++;
                last = i;
                /* keep a copy of the last one: it is queued again */
                memcpy(big + 4 * bytes, hd[i].lpData, bytes);
                CHECK(n + 2, waveInAddBuffer(h, &hd[i], sizeof hd[i]) == 0, "waveInAddBuffer again");
            }
    }
    DWORD el = timeGetTime() - t0;
    t.wType = TIME_MS;
    waveInGetPosition(h, &t, sizeof t);
    /* WINMM's thread marks a header done and then calls back: the last
     * header seen above can still be before its WIM_DATA */
    for (int i = 0; i < 20 && in_datas < full; i++)
        Sleep(10);
    num("  headers recorded", full);
    num("  position ms", (long)t.u.ms);
    num("  elapsed ms", (long)el);
    /* the waveform: 16-bit or 8-bit, the left channel */
    static short x[4410];
    unsigned frames = bytes / f.nBlockAlign;
    if (frames > 4410)
        frames = 4410;
    for (unsigned i = 0; i < frames; i++) {
        const unsigned char *p = (const unsigned char *)big + 4 * bytes + i * f.nBlockAlign;
        x[i] = bits == 16 ? *(const short *)p : (short)((p[0] - 128) * 256);
    }
    int peak = 0;
    for (unsigned i = 0; i < frames; i++)
        peak = x[i] > peak ? x[i] : -x[i] > peak ? -x[i] : peak;
    num("  peak", peak);
    double sh = share(x, frames, 1, k1000);
    num("  share of 1000 Hz, percent", (long)(sh * 100));
    CHECK(n + 3, full >= 5 && in_datas >= full, "headers did not come back (WIM_DATA)");
    CHECK(n + 3, t.u.ms >= el * 3 / 4 && t.u.ms <= el * 5 / 4, "the position does not follow the time");
    CHECK(n + 4, last >= 0 && sh > 0.5, "the recording is not the 1000 Hz tone");
    CHECK(n + 5, waveInStop(h) == 0, "waveInStop");
    CHECK(n + 5, waveInClose(h) == WAVERR_STILLPLAYING, "waveInClose with headers queued");
    CHECK(n + 5, waveInReset(h) == 0, "waveInReset");
    for (int i = 0; i < 4; i++) {
        CHECK(n + 5, (hd[i].dwFlags & WHDR_DONE) && !(hd[i].dwFlags & WHDR_INQUEUE), "waveInReset returns the headers");
        waveInUnprepareHeader(h, &hd[i], sizeof hd[i]);
    }
    t.wType = TIME_BYTES;
    waveInGetPosition(h, &t, sizeof t);
    CHECK(n + 5, t.u.cb == 0, "the position after waveInReset");
    CHECK(n + 6, waveInClose(h) == 0 && in_closes == 1, "waveInClose");
}

/* the device, a stream opened and closed, without recording */
static void check_wavein(void)
{
    UINT n = waveInGetNumDevs();
    num("wave input devices", (long)n);
    if (!n)
        return;
    WAVEINCAPSA c;
    CHECK(10, waveInGetDevCapsA(0, &c, sizeof c) == 0 && (c.dwFormats & WAVE_FORMAT_2M16), "waveInGetDevCaps");
    say("RECTEST: input ");
    say(c.szPname);
    say("\r\n");
    WAVEFORMATEX f;
    fmt(&f, 22050, 16, 1);
    HWAVEIN h = NULL, h2;
    in_opens = in_closes = 0;
    CHECK(11, waveInOpen(NULL, WAVE_MAPPER, &f, 0, 0, WAVE_FORMAT_QUERY) == 0, "waveInOpen WAVE_FORMAT_QUERY");
    CHECK(11, waveInOpen(&h, WAVE_MAPPER, &f, (DWORD_PTR)on_wavein, 0, CALLBACK_FUNCTION) == 0 && in_opens == 1,
          "waveInOpen");
    CHECK(11, waveInOpen(&h2, 0, &f, 0, 0, CALLBACK_NULL) == MMSYSERR_ALLOCATED, "a second waveInOpen");
    WAVEHDR hd;
    memset(&hd, 0, sizeof hd);
    hd.lpData = big;
    hd.dwBufferLength = 4410;
    CHECK(12, waveInAddBuffer(h, &hd, sizeof hd) == WAVERR_UNPREPARED, "waveInAddBuffer unprepared");
    CHECK(12, waveInPrepareHeader(h, &hd, sizeof hd) == 0 && waveInAddBuffer(h, &hd, sizeof hd) == 0,
          "waveInAddBuffer");
    CHECK(12, waveInClose(h) == WAVERR_STILLPLAYING, "waveInClose with a header queued");
    CHECK(12, waveInReset(h) == 0 && (hd.dwFlags & WHDR_DONE) && hd.dwBytesRecorded == 0, "waveInReset");
    CHECK(12, waveInUnprepareHeader(h, &hd, sizeof hd) == 0, "waveInUnprepareHeader");
    CHECK(13, waveInClose(h) == 0 && in_closes == 1, "waveInClose");
    say("RECTEST: wave input checked\r\n");
}

static void check_record_wavein(void)
{
    CHECK(80, waveInGetNumDevs() == 1, "no wave input device");
    record(81, 22050, 16, 1, 1.91935);
    record(88, 11025, 8, 2, 1.683906);
    say("RECTEST: recorded the 1000 Hz tone with waveIn\r\n");
}

/* ------------------------------------------------------------ DirectSound capture */

/* ------------------------------------------------------------ capture */

static int cdevices;
static GUID cguid;

static BOOL CALLBACK on_cdev(LPGUID g, LPCSTR desc, LPCSTR mod, LPVOID ctx)
{
    (void)mod;
    (void)ctx;
    if (cdevices++ == 0)
        CHECK(90, g == NULL, "the first capture device is the primary driver (NULL GUID)");
    else {
        cguid = *g;
        say("RECTEST: capture device ");
        say(desc);
        say("\r\n");
    }
    return TRUE;
}

static int same_guid(const GUID *a, const GUID *b)
{
    const unsigned char *x = (const void *)a, *y = (const void *)b;
    for (int i = 0; i < 16; i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}

static void cdesc(DSCBUFFERDESC *d, WAVEFORMATEX *f, DWORD bytes)
{
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
    d->dwBufferBytes = bytes;
    d->lpwfxFormat = f;
}

/* The device, its caps, a buffer and the class factory; nothing records. */
static void check_capture(void)
{
    cdevices = 0;
    OK(90, DirectSoundCaptureEnumerateA(on_cdev, NULL), "DirectSoundCaptureEnumerate");
    CHECK(90, cdevices == (waveInGetNumDevs() ? 2 : 0), "capture devices are the wave input devices");
    if (!cdevices) {
        say("RECTEST: no wave input, capture checks skipped\r\n");
        return;
    }
    GUID g;
    OK(91, GetDeviceID(&DSDEVID_DefaultCapture, &g), "GetDeviceID of the default capture device");
    CHECK(91, same_guid(&g, &cguid), "GetDeviceID gives the listed capture device");
    LPDIRECTSOUNDCAPTURE c = NULL;
    OK(92, DirectSoundCaptureCreate(NULL, &c, NULL), "DirectSoundCaptureCreate");
    DSCCAPS cc;
    memset(&cc, 0, sizeof cc);
    cc.dwSize = sizeof cc;
    OK(92, IDirectSoundCapture_GetCaps(c, &cc), "capture GetCaps");
    CHECK(92, (cc.dwFlags & DSCCAPS_EMULDRIVER) && (cc.dwFormats & WAVE_FORMAT_2M16) && cc.dwChannels >= 1,
          "capture caps: emulated, 22 kHz 16-bit mono");
    CHECK(92, IDirectSoundCapture_Initialize(c, NULL) == DSERR_ALREADYINITIALIZED, "capture Initialize twice");
    WAVEFORMATEX f;
    DSCBUFFERDESC d;
    LPDIRECTSOUNDCAPTUREBUFFER b = NULL, b2 = NULL;
    fmt(&f, 22050, 16, 1);
    cdesc(&d, &f, 0);
    CHECK(93, IDirectSoundCapture_CreateCaptureBuffer(c, &d, &b, NULL) == DSERR_INVALIDPARAM, "a capture buffer of 0 bytes");
    cdesc(&d, &f, 8821);
    OK(93, IDirectSoundCapture_CreateCaptureBuffer(c, &d, &b, NULL), "CreateCaptureBuffer");
    CHECK(93, IDirectSoundCapture_CreateCaptureBuffer(c, &d, &b2, NULL) == DSERR_ALLOCATED, "a second capture buffer");
    DSCBCAPS bc;
    memset(&bc, 0, sizeof bc);
    bc.dwSize = sizeof bc;
    OK(94, IDirectSoundCaptureBuffer_GetCaps(b, &bc), "capture buffer GetCaps");
    CHECK(94, bc.dwBufferBytes == 8820, "the capture buffer is whole frames");
    WAVEFORMATEX g2;
    DWORD w = 0;
    OK(94, IDirectSoundCaptureBuffer_GetFormat(b, &g2, sizeof g2, &w), "capture buffer GetFormat");
    CHECK(94, w >= 16 && g2.nSamplesPerSec == 22050 && g2.wBitsPerSample == 16 && g2.nChannels == 1,
          "the capture format is what we asked for");
    DWORD st = 1, cp = 1, rp = 1;
    OK(94, IDirectSoundCaptureBuffer_GetStatus(b, &st), "capture GetStatus");
    OK(94, IDirectSoundCaptureBuffer_GetCurrentPosition(b, &cp, &rp), "capture GetCurrentPosition");
    CHECK(94, st == 0 && cp == 0 && rp == 0, "a capture buffer before Start");
    LPDIRECTSOUNDCAPTUREBUFFER8 b8 = NULL;
    CHECK(94, IDirectSoundCaptureBuffer_QueryInterface(b, &IID_IDirectSoundCaptureBuffer8, (void **)&b8) == E_NOINTERFACE,
          "IDirectSoundCaptureBuffer8 from a DirectSound 7 capture device");
    /* the count answered is the interface's own; the buffer still holds the device */
    CHECK(95, IDirectSoundCapture_Release(c) == 0, "Release of the capture device while its buffer lives");
    OK(95, IDirectSoundCaptureBuffer_GetCaps(b, &bc), "the capture buffer after its device's Release");
    CHECK(95, IDirectSoundCaptureBuffer_Release(b) == 0, "Release of the capture buffer");
    /* the class factory, as CoCreateInstance uses it */
    typedef HRESULT (WINAPI *gco_fn)(REFCLSID, REFIID, LPVOID *);
    gco_fn gco = (gco_fn)GetProcAddress(GetModuleHandleA("DSOUND.DLL"), "DllGetClassObject");
    static const GUID iid_cf = { 0x00000001, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
    IClassFactory *cf = NULL;
    CHECK(96, gco && gco(&CLSID_DirectSoundCapture8, &iid_cf, (void **)&cf) == S_OK, "the capture class factory");
    LPDIRECTSOUNDCAPTURE8 c8 = NULL;
    OK(96, cf->lpVtbl->CreateInstance(cf, NULL, &IID_IDirectSoundCapture8, (void **)&c8), "CreateInstance of capture");
    CHECK(96, IDirectSoundCapture_GetCaps(c8, &cc) == DSERR_UNINITIALIZED, "an uninitialized capture device");
    OK(96, IDirectSoundCapture_Initialize(c8, &DSDEVID_DefaultVoiceCapture), "capture Initialize");
    CHECK(96, IDirectSoundCapture_Release(c8) == 0, "Release of the capture device");
    IDirectSoundFullDuplex *fd = NULL;
    CHECK(96, gco(&CLSID_DirectSoundFullDuplex, &iid_cf, (void **)&cf) == S_OK &&
              cf->lpVtbl->CreateInstance(cf, NULL, &IID_IDirectSoundFullDuplex, (void **)&fd) == S_OK,
          "CreateInstance of full duplex");
    CHECK(96, IDirectSoundFullDuplex_Release(fd) == 0, "Release of an uninitialized full duplex object");
    say("RECTEST: capture device and buffer checked\r\n");
}

/* Records into a looping buffer (22050 Hz, 16-bit mono) for 1.2 s:
 * notifications at the half, the end and Stop, the cursors move, and the
 * buffer holds the 1000 Hz tone. */
static void capture(int n, LPDIRECTSOUNDCAPTUREBUFFER b)
{
    DSCBCAPS bc;
    memset(&bc, 0, sizeof bc);
    bc.dwSize = sizeof bc;
    OK(n, IDirectSoundCaptureBuffer_GetCaps(b, &bc), "capture buffer GetCaps");
    DWORD size = bc.dwBufferBytes;
    LPDIRECTSOUNDNOTIFY nt = NULL;
    OK(n, IDirectSoundCaptureBuffer_QueryInterface(b, &IID_IDirectSoundNotify, (void **)&nt), "capture IDirectSoundNotify");
    HANDLE ev[3];
    DSBPOSITIONNOTIFY pn[3];
    for (int i = 0; i < 3; i++)
        ev[i] = CreateEventA(NULL, FALSE, FALSE, NULL);
    pn[0].dwOffset = size / 2 - 2;
    pn[1].dwOffset = size - 2;
    pn[2].dwOffset = DSBPN_OFFSETSTOP;
    for (int i = 0; i < 3; i++)
        pn[i].hEventNotify = ev[i];
    OK(n, IDirectSoundNotify_SetNotificationPositions(nt, 3, pn), "capture SetNotificationPositions");
    DWORD t0 = timeGetTime();
    OK(n + 1, IDirectSoundCaptureBuffer_Start(b, DSCBSTART_LOOPING), "capture Start");
    DWORD st = 0;
    IDirectSoundCaptureBuffer_GetStatus(b, &st);
    CHECK(n + 1, st == (DSCBSTATUS_CAPTURING | DSCBSTATUS_LOOPING), "status capturing and looping");
    CHECK(n + 1, IDirectSoundNotify_SetNotificationPositions(nt, 3, pn) == DSERR_INVALIDCALL,
          "SetNotificationPositions while capturing");
    int halves = 0, ends = 0, moves = 0;
    DWORD last = 0;
    while (timeGetTime() - t0 < 1200) {
        DWORD w = WaitForMultipleObjects(2, ev, FALSE, 50);
        if (w == WAIT_OBJECT_0)
            halves++;
        if (w == WAIT_OBJECT_0 + 1)
            ends++;
        DWORD cp = 0, rp = 0;
        OK(n + 2, IDirectSoundCaptureBuffer_GetCurrentPosition(b, &cp, &rp), "capture GetCurrentPosition");
        CHECK(n + 2, cp < size && rp < size && !(rp & 1), "capture positions in the buffer");
        moves += rp != last;
        last = rp;
    }
    OK(n + 3, IDirectSoundCaptureBuffer_Stop(b), "capture Stop");
    DWORD el = timeGetTime() - t0;
    IDirectSoundCaptureBuffer_GetStatus(b, &st);
    num("  capture notifications at the half", halves);
    num("  capture notifications at the end", ends);
    num("  read cursor moves", moves);
    num("  elapsed ms", (long)el);
    CHECK(n + 3, st == 0, "status after capture Stop");
    CHECK(n + 3, WaitForSingleObject(ev[2], 0) == WAIT_OBJECT_0, "the capture stop notification");
    /* 1.2 s through a buffer of 0.4 s: each offset passes about three times */
    CHECK(n + 4, halves >= 2 && ends >= 2 && halves <= 4 && ends <= 4, "the capture notifications do not follow the time");
    CHECK(n + 4, moves >= 10, "the capture read cursor does not move");
    void *p1, *p2;
    DWORD n1, n2;
    OK(n + 5, IDirectSoundCaptureBuffer_Lock(b, 0, 0, &p1, &n1, &p2, &n2, DSCBLOCK_ENTIREBUFFER), "capture Lock");
    CHECK(n + 5, n1 == size && !p2 && !n2, "capture Lock of the whole buffer");
    const short *x = p1;
    int peak = 0;
    for (unsigned i = 0; i < size / 2; i++)
        peak = x[i] > peak ? x[i] : -x[i] > peak ? -x[i] : peak;
    double sh = share(x, size / 2, 1, 1.91935);
    num("  peak", peak);
    num("  share of 1000 Hz, percent", (long)(sh * 100));
    CHECK(n + 5, peak > 1000 && sh > 0.5, "the capture buffer does not hold the 1000 Hz tone");
    OK(n + 5, IDirectSoundCaptureBuffer_Unlock(b, p1, n1, p2, n2), "capture Unlock");
    IDirectSoundNotify_Release(nt);
    for (int i = 0; i < 3; i++)
        CloseHandle(ev[i]);
}

static void check_record(void)
{
    cdevices = 0;
    OK(100, DirectSoundCaptureEnumerateA(on_cdev, NULL), "DirectSoundCaptureEnumerate");
    CHECK(100, cdevices == 2, "no capture device");
    LPDIRECTSOUNDCAPTURE8 c = NULL;
    OK(100, DirectSoundCaptureCreate8(NULL, &c, NULL), "DirectSoundCaptureCreate8");
    WAVEFORMATEX f;
    DSCBUFFERDESC d;
    fmt(&f, 22050, 16, 1);
    cdesc(&d, &f, 17640);
    LPDIRECTSOUNDCAPTUREBUFFER b = NULL;
    OK(100, IDirectSoundCapture_CreateCaptureBuffer(c, &d, &b, NULL), "CreateCaptureBuffer");
    capture(101, b);
    CHECK(107, IDirectSoundCaptureBuffer_Release(b) == 0, "Release of the capture buffer");
    CHECK(107, IDirectSoundCapture_Release(c) == 0, "Release of the capture device");
    say("RECTEST: captured the 1000 Hz tone\r\n");

    /* full duplex: a capture buffer and a playing buffer at once */
    WAVEFORMATEX pf;
    DSBUFFERDESC pd;
    fmt(&pf, 22050, 16, 1);
    memset(&pd, 0, sizeof pd);
    pd.dwSize = sizeof pd;
    pd.dwFlags = DSBCAPS_GLOBALFOCUS;
    pd.dwBufferBytes = 8820;
    pd.lpwfxFormat = &pf;
    LPDIRECTSOUNDFULLDUPLEX fd = NULL;
    LPDIRECTSOUNDCAPTUREBUFFER8 cb8 = NULL;
    LPDIRECTSOUNDBUFFER8 pb8 = NULL;
    HRESULT r = DirectSoundFullDuplexCreate(NULL, NULL, &d, &pd, NULL, DSSCL_PRIORITY, &fd, &cb8, &pb8, NULL);
    if (r == DSERR_ALLOCATED) {
        say("RECTEST: the card does not play and record at once, full duplex skipped\r\n");
        return;
    }
    OK(108, r, "DirectSoundFullDuplexCreate");
    CHECK(108, fd && cb8 && pb8, "the full duplex buffers");
    void *p1, *p2;
    DWORD n1, n2;
    OK(108, IDirectSoundBuffer8_Lock(pb8, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER), "Lock");
    unsigned ph = 0;
    tone(p1, n1, 22050, 440, 16, &ph);
    IDirectSoundBuffer8_Unlock(pb8, p1, n1, p2, n2);
    OK(108, IDirectSoundBuffer8_Play(pb8, 0, 0, DSBPLAY_LOOPING), "Play in full duplex");
    capture(109, (LPDIRECTSOUNDCAPTUREBUFFER)cb8);
    DWORD st = 0;
    IDirectSoundBuffer8_GetStatus(pb8, &st);
    CHECK(115, st & DSBSTATUS_PLAYING, "the buffer played on while recording");
    IDirectSoundBuffer8_Stop(pb8);
    IDirectSoundBuffer8_Release(pb8);
    IDirectSoundCaptureBuffer8_Release(cb8);
    CHECK(115, IDirectSoundFullDuplex_Release(fd) == 0, "Release of the full duplex object");
    say("RECTEST: full duplex played and recorded\r\n");
}


/* /P: 3 s from the input, then played back */
static void record_play(void)
{
    WAVEFORMATEX f;
    fmt(&f, 22050, 16, 1);
    HWAVEIN h = NULL;
    CHECK(120, waveInOpen(&h, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) == 0, "waveInOpen");
    WAVEHDR hd;
    memset(&hd, 0, sizeof hd);
    hd.lpData = big;
    hd.dwBufferLength = sizeof big;
    CHECK(120, waveInPrepareHeader(h, &hd, sizeof hd) == 0 && waveInAddBuffer(h, &hd, sizeof hd) == 0, "waveInAddBuffer");
    say("RECTEST: recording 3 seconds, speak into the microphone\r\n");
    CHECK(120, waveInStart(h) == 0, "waveInStart");
    DWORD t0 = timeGetTime();
    while (!(hd.dwFlags & WHDR_DONE) && timeGetTime() - t0 < 5000)
        Sleep(50);
    CHECK(121, hd.dwFlags & WHDR_DONE, "the recording did not end");
    waveInUnprepareHeader(h, &hd, sizeof hd);
    waveInClose(h);
    const short *x = (const short *)big;
    int peak = 0;
    for (unsigned i = 0; i < hd.dwBytesRecorded / 2; i++)
        peak = x[i] > peak ? x[i] : -x[i] > peak ? -x[i] : peak;
    num("  peak (of 32767)", peak);
    HWAVEOUT o = NULL;
    CHECK(122, waveOutOpen(&o, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) == 0, "waveOutOpen");
    hd.dwFlags = 0;
    hd.dwBufferLength = hd.dwBytesRecorded;
    say("RECTEST: playing it back\r\n");
    CHECK(122, waveOutPrepareHeader(o, &hd, sizeof hd) == 0 && waveOutWrite(o, &hd, sizeof hd) == 0, "waveOutWrite");
    t0 = timeGetTime();
    while (!(hd.dwFlags & WHDR_DONE) && timeGetTime() - t0 < 5000)
        Sleep(50);
    waveOutUnprepareHeader(o, &hd, sizeof hd);
    waveOutClose(o);
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    int rec = 0, play = 0;
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'r')
            rec = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'p')
            play = 1;
    if (play)
        record_play();
    else if (rec) {
        check_record_wavein();
        check_record();
    } else {
        check_wavein();
        check_capture();
    }
    say("RECTEST: PASS\r\n");
    ExitProcess(0);
}
