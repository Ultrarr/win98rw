/* MIDITEST.EXE - MIDI input through WINMM (midiIn*): the device and its
 * caps, open and close, short messages with running status, a real-time
 * byte, system exclusives split over small buffers, the time stamps,
 * stop, restart, reset and the errors of the API. The same input
 * sequences come from one of two sources:
 *   default  W16MID.DRV, the test driver of the native backend (CI's
 *            native.img), plays them from a timer when midiInMessage
 *            asks it (DRV_USER + 10, the sequence number);
 *   /S       a scripted MIDI source on the machine: the system exclusive
 *            F0 7D 57 33 n F7 sent to the first MIDI port output makes the
 *            bench's 86Box play sequence n into the card's MIDI input (the
 *            F03 recipe in win98helpers), so the same program runs on
 *            Windows 98 SE and on win98rw with the Sound Blaster 16 driver.
 *            Without a MIDI port the number goes to port EAh, which the
 *            bench also takes (a Win32 program may do that on win98rw).
 * /D n picks device n (default 0). The output goes to MIDI.LOG in the
 * current directory and to the console; /T copies it to port E9h.
 * Every callback is logged; the checks print FAIL lines and the exit
 * code is the number of the first failed check, 0 and "MIDITEST: PASS"
 * when all passed. The sequences, in ms after the previous line:
 *   1: 100 90 3C 64 | 50 3E 50 (running status) | 50 C0 05 | 50 F8 |
 *      50 F0 7E 7F 09 01 F7 | 100 F0 00..25 F7 (40 bytes) | 100 80 3C 00 |
 *      50 E0 00 40
 *   2: 50 90 40 64 | 50 80 40 00           (while stopped)
 *   3: 100 90 41 64                        (after the restart)
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>

static int testmode, scripted, dev, failed, first_fail;
static HANDLE out, logf;

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static void say(const char *s)
{
    DWORD w;
    int n = lstrlenA(s);
    WriteFile(out, s, (DWORD)n, &w, NULL);
    WriteFile(logf, s, (DWORD)n, &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void sayf(const char *fmt, ...)
{
    char b[300];
    va_list a;
    va_start(a, fmt);
    wvsprintfA(b, fmt, a);
    va_end(a);
    say("MIDITEST: ");
    say(b);
    say("\r\n");
}

static void check(int n, int ok, const char *what)
{
    if (ok)
        return;
    sayf("FAIL %d: %s", n, what);
    failed++;
    if (!first_fail)
        first_fail = n;
}

/* --------------------------------------------------------- callbacks */

#define NEV 64
static volatile struct ev { UINT msg; DWORD p1, p2, t; DWORD rec, flags; } ev[NEV];
static volatile LONG nev;
static HMIDIIN hin;
static DWORD t_start;

static void CALLBACK cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    LONG i = nev;
    if (i >= NEV || inst != 0x5A5A)
        return;
    ev[i].msg = msg;
    ev[i].p1 = (DWORD)p1;
    ev[i].p2 = (DWORD)p2;
    ev[i].t = timeGetTime();
    if (msg == MIM_LONGDATA || msg == MIM_LONGERROR) {
        MIDIHDR *m = (MIDIHDR *)p1;
        ev[i].rec = m->dwBytesRecorded;
        ev[i].flags = m->dwFlags;
    }
    nev = i + 1;
}

static const char *mname(UINT m)
{
    switch (m) {
    case MIM_OPEN: return "MIM_OPEN";
    case MIM_CLOSE: return "MIM_CLOSE";
    case MIM_DATA: return "MIM_DATA";
    case MIM_LONGDATA: return "MIM_LONGDATA";
    case MIM_ERROR: return "MIM_ERROR";
    case MIM_LONGERROR: return "MIM_LONGERROR";
    case MIM_MOREDATA: return "MIM_MOREDATA";
    }
    return "?";
}

static LONG shown;
static void show(void)
{
    for (; shown < nev; shown++) {
        volatile struct ev *e = &ev[shown];
        if (e->msg == MIM_LONGDATA || e->msg == MIM_LONGERROR)
            sayf("ev %d %s hdr %d stamp %lu at %lu: %lu bytes flags %lx", (int)shown, mname(e->msg),
                 (int)e->p1, e->p2, e->t - t_start, e->rec, e->flags);
        else
            sayf("ev %d %s %08lx stamp %lu at %lu", (int)shown, mname(e->msg), e->p1, e->p2, e->t - t_start);
    }
}

/* ------------------------------------------------------------ input */

static HMIDIOUT port;

static void play(int seq)
{
    if (scripted && !port) {
        __asm__ volatile("outb %0, $0xea" :: "a"((unsigned char)seq));
        return;
    }
    if (scripted) {
        char sx[6] = { (char)0xF0, 0x7D, 0x57, 0x33, (char)seq, (char)0xF7 };
        MIDIHDR h;
        memset(&h, 0, sizeof h);
        h.lpData = sx;
        h.dwBufferLength = sizeof sx;
        midiOutPrepareHeader(port, &h, sizeof h);
        MMRESULT r = midiOutLongMsg(port, &h, sizeof h);
        for (int i = 0; i < 100 && !(h.dwFlags & MHDR_DONE); i++)
            Sleep(1);
        midiOutUnprepareHeader(port, &h, sizeof h);
        if (r)
            sayf("midiOutLongMsg: %u", r);
        return;
    }
    midiInMessage(hin, DRV_USER + 10, (DWORD_PTR)seq, 0);
}

static void wait(DWORD ms)
{
    DWORD t0 = timeGetTime();
    while (timeGetTime() - t0 < ms)
        Sleep(10);
}

#define NHDR 8
#define HSIZE 16
static MIDIHDR hdr[NHDR];
static char data[NHDR][HSIZE];

static int index_of(DWORD p1)
{
    for (int i = 0; i < NHDR; i++)
        if (p1 == (DWORD)&hdr[i])
            return i;
    return -1;
}

/* the next event of the kind, from *k on */
static volatile struct ev *next_of(LONG *k, UINT msg)
{
    for (; *k < nev; (*k)++)
        if (ev[*k].msg == msg)
            return &ev[(*k)++];
    return NULL;
}

static int stamp_near(DWORD stamp, DWORD want, DWORD tol) { return stamp + tol >= want && stamp <= want + tol; }

static int args(const char *c)
{
    while (*c && *c != ' ')
        c++;
    while (*c) {
        if (*c == '/' && (c[1] | 0x20) == 't')
            testmode = 1;
        if (*c == '/' && (c[1] | 0x20) == 's')
            scripted = 1;
        if (*c == '/' && (c[1] | 0x20) == 'd') {
            const char *p = c + 2;
            while (*p == ' ')
                p++;
            dev = 0;
            while (*p >= '0' && *p <= '9')
                dev = dev * 10 + *p++ - '0';
        }
        c++;
    }
    return 0;
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    logf = CreateFileA("MIDI.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    args(GetCommandLineA());
    if (scripted) {                     /* the first MIDI port: the bench listens there */
        UINT no = midiOutGetNumDevs(), i;
        MIDIOUTCAPSA oc;
        for (i = 0; i < no; i++)
            if (!midiOutGetDevCapsA(i, &oc, sizeof oc) && oc.wTechnology == MOD_MIDIPORT)
                break;
        MMRESULT r = i < no ? midiOutOpen(&port, i, 0, 0, CALLBACK_NULL) : MMSYSERR_BADDEVICEID;
        sayf("MIDI port for the bench: device %u of %u, open %u", i, no, r);
        if (r)
            port = 0;                   /* port EAh instead (it needs IOPL 3: not Windows 98) */
    }
    UINT n = midiInGetNumDevs();
    sayf("%u MIDI input devices, source %s", n, scripted ? "the bench script" : "the driver");
    check(1, (int)n > dev, "no MIDI input device");
    if (n <= (UINT)dev) {
        ExitProcess(1);
    }
    for (UINT i = 0; i < n; i++) {
        MIDIINCAPSA c;
        memset(&c, 0, sizeof c);
        MMRESULT r = midiInGetDevCapsA(i, &c, sizeof c);
        sayf("device %u: %u \"%s\" mid %u pid %u version %x support %lx", i, r, c.szPname, c.wMid, c.wPid,
             c.vDriverVersion, c.dwSupport);
        check(2, r == MMSYSERR_NOERROR && c.szPname[0], "midiInGetDevCaps");
    }
    MIDIINCAPSW cw;                     /* Windows 98 SE answers this with an error: not a check */
    sayf("midiInGetDevCapsW: %u", midiInGetDevCapsW(dev, &cw, sizeof cw));
    check(4, midiInGetDevCapsA(n, &(MIDIINCAPSA){0}, sizeof(MIDIINCAPSA)) == MMSYSERR_BADDEVICEID,
          "caps of a device that is not there");
    HMIDIIN h2 = (HMIDIIN)1;
    MMRESULT r = midiInOpen(&h2, n + 5, 0, 0, CALLBACK_NULL);
    sayf("open of device %u: %u", n + 5, r);
    check(5, r == MMSYSERR_BADDEVICEID, "open of a device that is not there");

    /* open */
    t_start = timeGetTime();
    r = midiInOpen(&hin, (UINT)dev, (DWORD_PTR)cb, 0x5A5A, CALLBACK_FUNCTION);
    sayf("midiInOpen: %u", r);
    check(6, r == MMSYSERR_NOERROR && hin, "midiInOpen");
    if (r)
        ExitProcess(6);
    r = midiInOpen(&h2, (UINT)dev, 0, 0, CALLBACK_NULL);
    sayf("second open: %u", r);
    check(3, r == MMSYSERR_ALLOCATED, "a second open of the device is refused");
    if (!r)
        midiInClose(h2);
    UINT id = 99;
    check(7, midiInGetID(hin, &id) == MMSYSERR_NOERROR && id == (UINT)dev, "midiInGetID");
    wait(50);
    show();
    LONG k = 0;
    check(8, next_of(&k, MIM_OPEN) != NULL, "MIM_OPEN");

    /* buffers: unprepared ones are refused */
    for (int i = 0; i < NHDR; i++) {
        hdr[i].lpData = data[i];
        hdr[i].dwBufferLength = HSIZE;
        hdr[i].dwUser = (DWORD_PTR)i;
    }
    r = midiInAddBuffer(hin, &hdr[0], sizeof hdr[0]);
    sayf("add an unprepared buffer: %u", r);
    check(9, r == MIDIERR_UNPREPARED, "an unprepared buffer is refused");
    for (int i = 0; i < 4; i++) {
        check(10, midiInPrepareHeader(hin, &hdr[i], sizeof hdr[i]) == MMSYSERR_NOERROR, "midiInPrepareHeader");
        check(11, midiInAddBuffer(hin, &hdr[i], sizeof hdr[i]) == MMSYSERR_NOERROR, "midiInAddBuffer");
    }
    sayf("flags of a queued buffer %lx", hdr[0].dwFlags);
    check(12, (hdr[0].dwFlags & (MHDR_PREPARED | MHDR_INQUEUE | MHDR_DONE)) == (MHDR_PREPARED | MHDR_INQUEUE),
          "a queued buffer is prepared and in the queue");
    r = midiInUnprepareHeader(hin, &hdr[0], sizeof hdr[0]);
    sayf("unprepare a queued buffer: %u", r);
    check(13, r == MIDIERR_STILLPLAYING, "a queued buffer cannot be unprepared");

    /* sequence 1 */
    LONG before = nev;
    DWORD t0 = timeGetTime();
    check(14, midiInStart(hin) == MMSYSERR_NOERROR, "midiInStart");
    play(1);
    wait(1000);
    show();
    sayf("sequence 1: %d events, started at %lu", (int)(nev - before), t0 - t_start);
    static const DWORD shorts[6] = { 0x643C90, 0x503E90, 0x05C0, 0xF8, 0x003C80, 0x4000E0 };
    static const DWORD at[6] = { 100, 150, 200, 250, 500, 550 };
    k = before;
    for (int i = 0; i < 6; i++) {
        volatile struct ev *e = next_of(&k, MIM_DATA);
        check(20 + i, e && e->p1 == shorts[i], "a short message as it came");
        check(30 + i, e && stamp_near(e->p2, at[i], 20), "its time stamp");
    }
    /* the two system exclusives in the four buffers, in order */
    k = before;
    static const DWORD lens[4] = { 6, 16, 16, 8 };
    int b = 0;
    for (int i = 0; i < 4; i++) {
        volatile struct ev *e = next_of(&k, MIM_LONGDATA);
        int hi = e ? index_of(e->p1) : -1;
        check(40 + i, hi == i, "the buffers come back in the order they were added");
        check(44 + i, e && e->rec == lens[i], "bytes recorded");
        check(48 + i, e && (e->flags & (MHDR_DONE | MHDR_INQUEUE)) == MHDR_DONE, "done, not queued");
        check(52 + i, e && stamp_near(e->p2, i ? 400 : 300, 40), "its time stamp");
        if (hi >= 0 && e && e->rec <= HSIZE) {
            const unsigned char *d = (const unsigned char *)data[hi];
            for (DWORD j = 0; j < e->rec; j++, b++) {
                unsigned want = b < 6 ? (unsigned)((const unsigned char[]){ 0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7 })[b]
                                      : b == 6 ? 0xF0 : b == 45 ? 0xF7 : (unsigned)(b - 7);
                if (d[j] != want) {
                    sayf("sysex byte %d is %x, not %x", b, d[j], want);
                    check(56, 0, "the system exclusive bytes");
                    break;
                }
            }
        }
    }
    check(57, b == 46, "all system exclusive bytes");

    /* stop: what comes now is not delivered; then start again */
    check(60, midiInStop(hin) == MMSYSERR_NOERROR, "midiInStop");
    before = nev;
    play(2);
    wait(400);
    show();
    sayf("while stopped: %d events", (int)(nev - before));
    k = before;
    check(61, next_of(&k, MIM_DATA) == NULL, "nothing arrives while stopped");
    before = nev;
    check(62, midiInStart(hin) == MMSYSERR_NOERROR, "midiInStart again");
    play(3);
    wait(400);
    show();
    k = before;
    volatile struct ev *e = next_of(&k, MIM_DATA);
    check(63, e && e->p1 == 0x644190, "the note after the restart");
    if (e)
        sayf("time stamp after the restart %lu", e->p2);
    check(64, e && stamp_near(e->p2, 100, 20), "time stamps count from the new start");

    /* reset: the queued buffers come back, empty */
    for (int i = 4; i < 6; i++) {
        midiInPrepareHeader(hin, &hdr[i], sizeof hdr[i]);
        midiInAddBuffer(hin, &hdr[i], sizeof hdr[i]);
    }
    before = nev;
    check(70, midiInReset(hin) == MMSYSERR_NOERROR, "midiInReset");
    sayf("after midiInReset: %d events at once, flags %lx %lx", (int)(nev - before), hdr[4].dwFlags, hdr[5].dwFlags);
    check(71, (hdr[4].dwFlags & (MHDR_DONE | MHDR_INQUEUE)) == MHDR_DONE &&
                  (hdr[5].dwFlags & (MHDR_DONE | MHDR_INQUEUE)) == MHDR_DONE, "reset returns the buffers done");
    wait(100);
    show();
    k = before;
    for (int i = 4; i < 6; i++) {
        volatile struct ev *x = next_of(&k, MIM_LONGDATA);
        check(72, x && index_of(x->p1) == i && x->rec == 0, "the buffers come back empty, in order");
    }

    /* close with a queued buffer: refused; then reset and close */
    midiInPrepareHeader(hin, &hdr[6], sizeof hdr[6]);
    midiInAddBuffer(hin, &hdr[6], sizeof hdr[6]);
    r = midiInClose(hin);
    sayf("close with a queued buffer: %u", r);
    check(80, r == MIDIERR_STILLPLAYING, "close with a queued buffer is refused");
    midiInReset(hin);
    for (int i = 0; i < 7; i++)
        check(81, midiInUnprepareHeader(hin, &hdr[i], sizeof hdr[i]) == MMSYSERR_NOERROR, "unprepare");
    before = nev;
    r = midiInClose(hin);
    sayf("midiInClose: %u", r);
    check(82, r == MMSYSERR_NOERROR, "midiInClose");
    wait(50);
    show();
    k = before;
    check(83, next_of(&k, MIM_CLOSE) != NULL, "MIM_CLOSE");
    check(84, midiInStart(hin) == MMSYSERR_INVALHANDLE, "a closed handle");
    if (failed)
        sayf("%d checks failed", failed);
    else
        say("MIDITEST: PASS\r\n");
    ExitProcess((UINT)first_fail);
}
