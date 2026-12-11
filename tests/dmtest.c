/* DMTEST.EXE - checks our DirectMusic DLLs (DMUSIC, DMSYNTH, DMLOADER,
 * DMIME): the ports, the loader reading a standard MIDI file and a DLS
 * collection from memory, and the performance playing the MIDI file as
 * a segment, once on the software synthesizer (into DirectSound) and once
 * on the FM synthesizer (WINMM's OPL3 port), with segment notifications
 * and a tempo change in the middle. Then a second segment plays an
 * instrument of the DLS collection, downloaded to the synthesizer.
 * The tones, for scripts/wavcheck.py in QEMU's recordings:
 *   587 Hz (D5 on the flute, the built-in GM set) 0.6 s on the codec,
 *   1837 Hz (the DLS sine, 22050 / 12) 0.6 s on the codec,
 *   587 Hz 0.6 s on the FM chip.
 * Prints the synthesizer's CPU load, then "DMTEST: PASS"; the exit code is
 * the number of the failed check. With /T the output also goes to the
 * QEMU debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>
#include <dmusici.h>
#include <dmusicf.h>
#include <dmplugin.h>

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

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n--; p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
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
    char b[96], t[16];
    int n = 0, i = 0, neg = v < 0;
    unsigned long u = neg ? -(unsigned long)v : (unsigned long)v;
    do t[n++] = (char)('0' + u % 10); while (u /= 10);
    for (const char *p = what; *p && i < 80; p++) b[i++] = *p;
    b[i++] = ' ';
    if (neg) b[i++] = '-';
    while (n) b[i++] = t[--n];
    b[i++] = '\r'; b[i++] = '\n'; b[i] = 0;
    say("DMTEST: ");
    say(b);
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("DMTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}

#define CHECK(n, c, what) do { if (!(c)) fail(n, what); } while (0)
#define OK(n, hr, what) CHECK(n, SUCCEEDED(hr), what)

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

/* CoCreateInstance, and while OLE32 has no registry entries for these
 * classes, the class factory of the DLL itself */
static HRESULT create(REFCLSID c, const char *dll, REFIID r, void **o)
{
    HRESULT hr = CoCreateInstance(c, NULL, CLSCTX_INPROC_SERVER, r, o);
    if (SUCCEEDED(hr))
        return hr;
    HMODULE m = LoadLibraryA(dll);
    if (!m)
        return hr;
    HRESULT(WINAPI * get)(REFCLSID, REFIID, void **) =
        (HRESULT(WINAPI *)(REFCLSID, REFIID, void **))(void *)GetProcAddress(m, "DllGetClassObject");
    IClassFactory *f;
    if (!get || FAILED(hr = get(c, &IID_IClassFactory, (void **)&f)))
        return hr;
    hr = IClassFactory_CreateInstance(f, NULL, r, o);
    IClassFactory_Release(f);
    return hr;
}

/* ------------------------------------------------------------ the music */

/* D5 on the flute for 0.6 s at 120 beats a minute, then 0.25 s of rest
 * at 240: the segment is 0.85 s long */
static const unsigned char midi1[] = {
    'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xE0,
    'M', 'T', 'r', 'k', 0, 0, 0, 31,
    0x00, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20,
    0x00, 0xC0, 73,
    0x00, 0x90, 74, 100,
    0x84, 0x40, 0x80, 74, 0,
    0x00, 0xFF, 0x51, 3, 0x03, 0xD0, 0x90,
    0x83, 0x60, 0xFF, 0x2F, 0,
};

/* program 80 (the DLS collection's sine) on channel 2, its unity note
 * C4 for 0.6 s */
static const unsigned char midi2[] = {
    'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0x01, 0xE0,
    'M', 'T', 'r', 'k', 0, 0, 0, 23,
    0x00, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20,
    0x00, 0xC1, 80,
    0x00, 0x91, 60, 100,
    0x84, 0x40, 0x81, 60, 0,
    0x60, 0xFF, 0x2F, 0,
};

/* a DLS level 1 collection: one instrument (bank 0, program 80) with one
 * region over all keys playing one looped wave, a sine of 12 samples at
 * 22050 Hz with its unity note at C4 */
static unsigned char dls[4096];
static int dn;
static void put(unsigned v, int n) { while (n--) { dls[dn++] = (unsigned char)v; v >>= 8; } }
static void fcc(const char *s) { for (int i = 0; i < 4; i++) dls[dn++] = (unsigned char)s[i]; }
static int open_ck(const char *id, const char *type)
{
    fcc(id);
    int at = dn;
    put(0, 4);
    if (type)
        fcc(type);
    return at;
}
static void close_ck(int at)
{
    unsigned n = (unsigned)(dn - at - 4);
    dls[at] = (unsigned char)n;
    dls[at + 1] = (unsigned char)(n >> 8);
    dls[at + 2] = (unsigned char)(n >> 16);
    dls[at + 3] = (unsigned char)(n >> 24);
    if (n & 1)
        dls[dn++] = 0;
}

#define WAVE_N 1200
static void make_dls(void)
{
    int riff = open_ck("RIFF", "DLS ");
    int c = open_ck("colh", NULL);
    put(1, 4);
    close_ck(c);
    int lins = open_ck("LIST", "lins");
    int ins = open_ck("LIST", "ins ");
    c = open_ck("insh", NULL);
    put(1, 4);                              /* regions */
    put(0, 4);                              /* bank */
    put(80, 4);                             /* program */
    close_ck(c);
    int lrgn = open_ck("LIST", "lrgn");
    int rgn = open_ck("LIST", "rgn ");
    c = open_ck("rgnh", NULL);
    put(0, 2); put(127, 2); put(0, 2); put(127, 2); put(0, 2); put(0, 2);
    close_ck(c);
    c = open_ck("wsmp", NULL);
    put(20, 4); put(60, 2); put(0, 2); put(0, 4); put(0, 4); put(1, 4);
    put(16, 4); put(0, 4); put(0, 4); put(WAVE_N, 4);
    close_ck(c);
    c = open_ck("wlnk", NULL);
    put(0, 2); put(0, 2); put(1, 4); put(0, 4);
    close_ck(c);
    close_ck(rgn);
    close_ck(lrgn);
    close_ck(ins);
    close_ck(lins);
    c = open_ck("ptbl", NULL);
    put(8, 4); put(1, 4); put(0, 4);
    close_ck(c);
    int wvpl = open_ck("LIST", "wvpl");
    int wave = open_ck("LIST", "wave");
    c = open_ck("fmt ", NULL);
    put(1, 2); put(1, 2); put(22050, 4); put(44100, 4); put(2, 2); put(16, 2);
    close_ck(c);
    c = open_ck("data", NULL);
    for (int i = 0; i < WAVE_N; i++)
        put((unsigned)(sine((unsigned)((i % 12) * 65536 / 12)) / 2), 2);
    close_ck(c);
    close_ck(wave);
    close_ck(wvpl);
    close_ck(riff);
}

/* ------------------------------------------------------------ checks */

static IDirectMusic8 *dm;
static IDirectMusicLoader8 *loader;
static GUID fm_port;
static int have_fm, have_synth;

static void check_ports(void)
{
    OK(1, create(&CLSID_DirectMusic, "DMUSIC.DLL", &IID_IDirectMusic8, (void **)&dm), "DirectMusic object");
    OK(2, IDirectMusic8_SetDirectSound(dm, NULL, NULL), "SetDirectSound");
    DMUS_PORTCAPS caps;
    for (DWORD i = 0;; i++) {
        memset(&caps, 0, sizeof caps);
        caps.dwSize = sizeof caps;
        if (IDirectMusic8_EnumPort(dm, i, &caps) != S_OK)
            break;
        char name[80];
        int k = 0;
        for (; k < 79 && caps.wszDescription[k]; k++)
            name[k] = (char)caps.wszDescription[k];
        name[k] = 0;
        say("DMTEST: port ");
        say(name);
        say("\r\n");
        if (caps.dwFlags & DMUS_PC_SOFTWARESYNTH) {
            CHECK(3, caps.dwFlags & DMUS_PC_DLS, "the synthesizer takes DLS instruments");
            have_synth = 1;
        }
        if (caps.dwType == DMUS_PORT_WINMM_DRIVER && (caps.dwFlags & DMUS_PC_GMINHARDWARE) && !have_fm) {
            fm_port = caps.guidPort;
            have_fm = 1;
        }
    }
    CHECK(4, have_synth, "EnumPort: the software synthesizer");
    if (testmode) {
        GUID implicit, automatic;
        OK(4, IDirectMusic8_GetDefaultPort(dm, &implicit), "default port");
        CHECK(4, SetEnvironmentVariableA("W98RW_DMPORT", "AuTo"), "set auto port");
        OK(4, IDirectMusic8_GetDefaultPort(dm, &automatic), "auto port");
        CHECK(4, IsEqualGUID(&implicit, &automatic), "auto must use the default port");
        SetEnvironmentVariableA("W98RW_DMPORT", NULL);
    }
    IReferenceClock *ck;
    OK(5, IDirectMusic8_GetMasterClock(dm, NULL, &ck), "GetMasterClock");
    REFERENCE_TIME a, b;
    IReferenceClock_GetTime(ck, &a);
    Sleep(30);
    IReferenceClock_GetTime(ck, &b);
    CHECK(5, b - a >= 200000 && b - a < 2000000, "the master clock runs");
    IReferenceClock_Release(ck);
}

static IDirectMusicSegment8 *load_segment(const unsigned char *mem, unsigned n)
{
    DMUS_OBJECTDESC d;
    IDirectMusicSegment8 *s = NULL;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY;
    d.guidClass = CLSID_DirectMusicSegment;
    d.pbMemData = (LPBYTE)mem;
    d.llMemLength = n;
    OK(10, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicSegment8, (void **)&s), "a MIDI file as a segment");
    return s;
}

static IDirectMusicSegment8 *seg1, *seg2;
static IDirectMusicCollection *coll;

static void check_loader(void)
{
    OK(9, create(&CLSID_DirectMusicLoader, "DMLOADER.DLL", &IID_IDirectMusicLoader8, (void **)&loader), "loader");
    seg1 = load_segment(midi1, sizeof midi1);
    MUSIC_TIME len = 0;
    OK(11, IDirectMusicSegment8_GetLength(seg1, &len), "GetLength");
    CHECK(11, len == 1056 * DMUS_PPQ / 480, "segment length: the end of the track");
    IDirectMusicTrack *t;
    OK(12, IDirectMusicSegment8_GetTrack(seg1, &CLSID_DirectMusicTempoTrack, 0xFFFFFFFF, 0, &t), "the tempo track");
    DMUS_TEMPO_PARAM tp;
    MUSIC_TIME next = 0;
    OK(12, IDirectMusicTrack_GetParam(t, &GUID_TempoParam, 100, &next, &tp), "GetParam tempo");
    CHECK(12, (int)tp.dblTempo == 120 && next == 576 * DMUS_PPQ / 480 - 100, "tempo 120 until the change");
    IDirectMusicTrack_Release(t);
    OK(13, IDirectMusicSegment8_GetTrack(seg1, &CLSID_DirectMusicSeqTrack, 0xFFFFFFFF, 0, &t), "the sequence track");
    IDirectMusicTrack_Release(t);
    seg2 = load_segment(midi2, sizeof midi2);

    make_dls();
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY;
    d.guidClass = CLSID_DirectMusicCollection;
    d.pbMemData = dls;
    d.llMemLength = dn;
    OK(14, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicCollection, (void **)&coll), "a DLS collection");
    DWORD patch = 0;
    WCHAR name[64];
    OK(15, IDirectMusicCollection_EnumInstrument(coll, 0, &patch, name, 64), "EnumInstrument");
    CHECK(15, patch == 80, "the instrument's patch");
    CHECK(15, IDirectMusicCollection_EnumInstrument(coll, 1, &patch, name, 64) == S_FALSE, "one instrument only");
}

/* plays a segment and follows its notifications; returns the length it
 * played in 100 ns units */
static long play(int n, IDirectMusicPerformance8 *pf, IDirectMusicSegment8 *s, HANDLE ev)
{
    IDirectMusicSegmentState *ss = NULL;
    OK(n, IDirectMusicPerformance8_PlaySegment(pf, (IDirectMusicSegment *)s, 0, 0, &ss), "PlaySegment");
    CHECK(n, IDirectMusicPerformance8_IsPlaying(pf, (IDirectMusicSegment *)s, NULL) == S_OK, "IsPlaying at the start");
    REFERENCE_TIME t0 = 0, t1 = 0;
    int started = 0, ended = 0, music = 0;
    DWORD until = GetTickCount() + 6000;
    while (!ended && (long)(until - GetTickCount()) > 0) {
        WaitForSingleObject(ev, 100);
        DMUS_NOTIFICATION_PMSG *m;
        while (IDirectMusicPerformance8_GetNotificationPMsg(pf, &m) == S_OK) {
            if (IsEqualGUID(&m->guidNotificationType, &GUID_NOTIFICATION_SEGMENT)) {
                CHECK(n, m->punkUser == (IUnknown *)ss, "the notification names its segment state");
                if (m->dwNotificationOption == DMUS_NOTIFICATION_SEGSTART) {
                    started = 1;
                    t0 = m->rtTime;
                } else if (m->dwNotificationOption == DMUS_NOTIFICATION_SEGEND) {
                    ended = 1;
                    t1 = m->rtTime;
                }
            } else if (IsEqualGUID(&m->guidNotificationType, &GUID_NOTIFICATION_PERFORMANCE))
                music |= m->dwNotificationOption == DMUS_NOTIFICATION_MUSICSTARTED ? 1 :
                         m->dwNotificationOption == DMUS_NOTIFICATION_MUSICSTOPPED ? 2 : 0;
            IDirectMusicPerformance8_FreePMsg(pf, (DMUS_PMSG *)m);
        }
    }
    CHECK(n, started && ended, "SEGSTART and SEGEND notifications");
    Sleep(50);
    DMUS_NOTIFICATION_PMSG *m;
    while (IDirectMusicPerformance8_GetNotificationPMsg(pf, &m) == S_OK) {
        if (IsEqualGUID(&m->guidNotificationType, &GUID_NOTIFICATION_PERFORMANCE) &&
            m->dwNotificationOption == DMUS_NOTIFICATION_MUSICSTOPPED)
            music |= 2;
        IDirectMusicPerformance8_FreePMsg(pf, (DMUS_PMSG *)m);
    }
    CHECK(n, music == 3, "MUSICSTARTED and MUSICSTOPPED notifications");
    CHECK(n, IDirectMusicPerformance8_IsPlaying(pf, NULL, ss) == S_FALSE, "IsPlaying after the end");
    IDirectMusicSegmentState_Release(ss);
    Sleep(300);                             /* the release of the last note */
    return (long)(t1 - t0);
}

static IDirectMusicPerformance8 *perf_on(int n, REFGUID port_guid, IDirectMusicPort **port, HANDLE ev)
{
    IDirectMusicPerformance8 *pf;
    OK(n, create(&CLSID_DirectMusicPerformance, "DMIME.DLL", &IID_IDirectMusicPerformance8, (void **)&pf), "performance");
    IDirectMusic *d = (IDirectMusic *)dm;
    OK(n, IDirectMusicPerformance8_Init(pf, &d, NULL, NULL), "Init");
    DMUS_PORTPARAMS8 pp;
    memset(&pp, 0, sizeof pp);
    pp.dwSize = sizeof pp;
    pp.dwValidParams = DMUS_PORTPARAMS_CHANNELGROUPS;
    pp.dwChannelGroups = 1;
    OK(n, IDirectMusic8_CreatePort(dm, port_guid, &pp, port, NULL), "CreatePort");
    OK(n, IDirectMusicPerformance8_AddPort(pf, *port), "AddPort");
    OK(n, IDirectMusicPerformance8_AssignPChannelBlock(pf, 0, *port, 1), "AssignPChannelBlock");
    OK(n, IDirectMusicPerformance8_AddNotificationType(pf, &GUID_NOTIFICATION_SEGMENT), "AddNotificationType");
    OK(n, IDirectMusicPerformance8_AddNotificationType(pf, &GUID_NOTIFICATION_PERFORMANCE), "AddNotificationType");
    OK(n, IDirectMusicPerformance8_SetNotificationHandle(pf, ev, 0), "SetNotificationHandle");
    return pf;
}

static void done(IDirectMusicPerformance8 *pf, IDirectMusicPort *port)
{
    IDirectMusicPerformance8_CloseDown(pf);
    IDirectMusicPerformance8_Release(pf);
    IDirectMusicPort_Release(port);
}

static void check_synth(HANDLE ev)
{
    IDirectMusicPort *port;
    IDirectMusicPerformance8 *pf = perf_on(20, &CLSID_DirectMusicSynth, &port, ev);
    MUSIC_TIME mt;
    REFERENCE_TIME rt, back;
    OK(21, IDirectMusicPerformance8_GetTime(pf, &rt, &mt), "GetTime");
    OK(21, IDirectMusicPerformance8_MusicToReferenceTime(pf, mt + DMUS_PPQ, &back), "MusicToReferenceTime");
    CHECK(21, back - rt > 4900000 && back - rt < 5100000, "a quarter note is 0.5 s at 120");
    /* 0.6 s at 120, 0.25 s at 240 */
    long l = play(22, pf, seg1, ev);
    num("segment length in 100 ns units", l);
    CHECK(23, l > 8400000 && l < 8600000, "the tempo change halfway");

    /* the DLS instrument, downloaded through the segment */
    OK(24, IDirectMusicSegment8_SetParam(seg2, &GUID_ConnectToDLSCollection, 0xFFFFFFFF, 0, 0, coll),
       "GUID_ConnectToDLSCollection");
    OK(25, IDirectMusicSegment8_SetParam(seg2, &GUID_Download, 0xFFFFFFFF, 0, 0, pf), "GUID_Download");
    play(26, pf, seg2, ev);
    DMUS_SYNTHSTATS st;
    memset(&st, 0, sizeof st);
    st.dwSize = sizeof st;
    OK(27, IDirectMusicPort_GetRunningStats(port, &st), "GetRunningStats");
    num("synthesizer CPU load in tenths of a per cent:", (long)st.dwTotalCPU);
    OK(28, IDirectMusicSegment8_SetParam(seg2, &GUID_Unload, 0xFFFFFFFF, 0, 0, pf), "GUID_Unload");
    done(pf, port);
}

static void check_fm(HANDLE ev)
{
    if (!have_fm) {
        say("DMTEST: no FM synthesizer, its checks skipped\r\n");
        return;
    }
    IDirectMusicPort *port;
    IDirectMusicPerformance8 *pf = perf_on(30, &fm_port, &port, ev);
    long l = play(31, pf, seg1, ev);
    CHECK(32, l > 8400000 && l < 8600000, "FM: the segment's length");
    done(pf, port);
    say("DMTEST: FM notes played\r\n");
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
    CoInitialize(NULL);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    check_ports();
    check_loader();
    if (waveOutGetNumDevs() == 0)
        say("DMTEST: no sound card, the synthesizer's checks skipped\r\n");
    else
        check_synth(ev);
    check_fm(ev);
    IDirectMusicSegment8_Release(seg1);
    IDirectMusicSegment8_Release(seg2);
    IDirectMusicCollection_Release(coll);
    IDirectMusicLoader8_Release(loader);
    IDirectMusic8_Release(dm);
    say("DMTEST: PASS\r\n");
    ExitProcess(0);
}
