/* DMTEST.EXE - checks our DirectMusic DLLs (DMUSIC, DMSYNTH, DMLOADER,
 * DMIME): the ports, the loader reading a standard MIDI file and a DLS
 * collection from memory, and the performance playing the MIDI file as
 * a segment, once on the software synthesizer (into DirectSound) and once
 * on the FM synthesizer (WINMM's OPL3 port), with segment notifications
 * and a tempo change in the middle. Then a second segment plays an
 * instrument of the DLS collection, downloaded to the synthesizer. A DMSG
 * switches to that instrument on a different channel and repeats the test.
 * The tones, for scripts/wavcheck.py in QEMU's recordings:
 *   587 Hz (D5 on the flute, the built-in GM set) 0.6 s on the codec,
 *   1837 Hz (the DLS sine, 22050 / 12) twice for 0.6 s on the codec,
 *   3090 Hz (the style on the same instrument) twice for 0.25 s,
 *   1333 Hz (8 kHz PCM) 0.4 s and a five-frame loop at 1600 Hz
 *   on the second pass for 0.65 s on the codec,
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
#include <dmusics.h>
#include <dmksctrl.h>
#define TEST "DMTEST"
#include "lib/say.h"
#include "lib/tone.h"
#define DLS_CAP 16384
#include "lib/dmusic.h"

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n--; p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

#define OK(n, hr, what) CHECK(n, SUCCEEDED(hr), what)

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
    OK(10, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicSegment8, (void **)&s), "load segment from memory");
    return s;
}

/* Capture the band's messages before synthesis so
 * the channel, bank, instrument and time can be checked independently. */
static IDirectMusicSegment8 *band_segment;
static DMUS_PATCH_PMSG patch_msg;
static DMUS_WAVE_PMSG wave_msg;
static DMUS_NOTE_PMSG note_msg;
static unsigned sent, wave_sent, note_sent, sig_sent;

static HRESULT WINAPI probe_qi(IDirectMusicPerformance *p, REFIID id, void **out)
{
    *out = NULL;
    return E_NOINTERFACE;
}

static HRESULT WINAPI probe_alloc(IDirectMusicPerformance *p, ULONG size, DMUS_PMSG **msg)
{
    if (size == sizeof wave_msg) {
        memset(&wave_msg, 0, sizeof wave_msg);
        *msg = (DMUS_PMSG *)&wave_msg;
        return S_OK;
    }
    if (size == sizeof note_msg) {
        memset(&note_msg, 0, sizeof note_msg);
        *msg = (DMUS_PMSG *)&note_msg;
        return S_OK;
    }
    CHECK(16, size == sizeof patch_msg && size == sizeof(DMUS_TIMESIG_PMSG), "patch or signature message size");
    memset(&patch_msg, 0, sizeof patch_msg);
    *msg = (DMUS_PMSG *)&patch_msg;
    return S_OK;
}

static HRESULT WINAPI probe_send(IDirectMusicPerformance *p, DMUS_PMSG *msg)
{
    if (msg->dwType == DMUS_PMSGT_NOTE) {
        const DMUS_NOTE_PMSG *note = (DMUS_NOTE_PMSG *)msg;
        int odd = note_sent & 1;
        if (note_sent >= 4) {           /* the fill, then the motif */
            CHECK(42, msg->dwPChannel == 2 && msg->mtTime == (note_sent == 4 ? 9216 : 0) + 96 &&
                  note->bMidiValue == 72 && note->mtDuration == 100, "fill or motif note");
            note_sent++;
            return S_OK;
        }
        CHECK(41, msg->dwPChannel == 2 && msg->dwVirtualTrackID == 23 &&
              msg->mtTime == (MUSIC_TIME)(1681 + note_sent * 2304 + 96), "style note position");
        CHECK(41, note->bFlags == DMUS_NOTEF_NOTEON && note->mtDuration == 384 && note->nOffset == 17 &&
              note->bVelocity == (odd ? 90 : 80), "style note variation");
        CHECK(41, note->wMusicValue == (odd ? 65 : 69) && note->bMidiValue == 69 &&
              note->bPlayModeFlags == (odd ? DMUS_PLAYMODE_FIXEDTOCHORD : DMUS_PLAYMODE_FIXED),
              "fixed and chord-relative pitch");
        note_sent++;
        return S_OK;
    }
    if (msg->dwType == DMUS_PMSGT_TIMESIG) {
        const DMUS_TIMESIG_PMSG *sig = (DMUS_TIMESIG_PMSG *)msg;
        CHECK(41, sig->bBeatsPerMeasure == 3 && sig->bBeat == 4 && sig->wGridsPerBeat == 6,
              "style signature sent");
        sig_sent++;
        return S_OK;
    }
    if (msg->dwType == DMUS_PMSGT_WAVE) {
        CHECK(19, msg == (DMUS_PMSG *)&wave_msg && msg->punkUser && msg->dwPChannel == 2 &&
              msg->dwVirtualTrackID == 21 && msg->mtTime == 288, "wave message");
        int loop = wave_sent == 1;
        CHECK(19, !!(wave_msg.bFlags & DMUS_WAVEF_STREAMING) == !loop &&
              wave_msg.rtDuration == (loop ? 1152 : 614) &&
              wave_msg.rtStartOffset == (loop ? 1000000 : 0), "wave variation and offset");
        IUnknown_Release(msg->punkUser);
        wave_sent++;
        return S_OK;
    }
    CHECK(16, msg->dwType == DMUS_PMSGT_PATCH && (msg->dwFlags & DMUS_PMSGF_MUSICTIME), "patch message");
    CHECK(16, msg->dwPChannel == 2 && msg->dwVirtualTrackID == 17, "band channel and track");
    CHECK(16, msg->mtTime == (sent ? 480 : 96), "band change time plus offset");
    CHECK(16, patch_msg.byInstrument == (sent ? 80 : 73) && patch_msg.byMSB == (sent ? 0 : 3) &&
              patch_msg.byLSB == (sent ? 0 : 5), "instrument and bank");
    sent++;
    return S_OK;
}

static void band_item(int second)
{
    int item = open_ck("LIST", "lbnd");
    int time = open_ck(second ? "bd2h" : "bdih", NULL);
    if (second)
        put(400, 4);                    /* logical */
    put(second ? 384 : 0, 4);          /* physical */
    close_ck(time);
    int band = open_ck("RIFF", "DMBD");
    int list = open_ck("LIST", "lbil");
    int ins = open_ck("LIST", "lbin");
    int c = open_ck("bins", NULL);
    DMUS_IO_INSTRUMENT v = { 0 };
    v.dwPatch = second ? 80 : 0x030549;
    v.dwPChannel = 2;
    v.dwFlags = DMUS_IO_INST_PATCH | (second ? 0 : DMUS_IO_INST_BANKSELECT);
    memcpy(dls + dn, &v, sizeof v);
    dn += sizeof v;
    close_ck(c);
    close_ck(ins);
    close_ck(list);
    close_ck(band);
    close_ck(item);
}

static IDirectMusicPerformanceVtbl probe_vt = {
    .QueryInterface = probe_qi, .AllocPMsg = probe_alloc, .SendPMsg = probe_send,
};

/* Segment dispatch on SE: call each matching track in order, including
 * those after a failure. Static test objects need no lifetime management. */
struct test_track {
    IDirectMusicTrack iface;
    int id, skip;
    HRESULT result;
};
static int calls;

static HRESULT WINAPI test_qi(IDirectMusicTrack *t, REFIID iid, void **out)
{
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDirectMusicTrack))
        return E_NOINTERFACE;
    *out = t;
    return S_OK;
}

static ULONG WINAPI test_ref(IDirectMusicTrack *t) { return 1; }
static struct test_track copies[3];
static HRESULT WINAPI test_init(IDirectMusicTrack *t, IDirectMusicSegment *s)
{
    for (int i = 0; i < 3; i++)
        if (t == &copies[i].iface)
            return copies[i].result;
    return S_OK;
}

static HRESULT WINAPI test_clone(IDirectMusicTrack *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicTrack **out)
{
    struct test_track *p = (struct test_track *)t;
    calls = calls * 10 + p->id;
    *out = SUCCEEDED(p->result) ? &copies[p->id - 1].iface : NULL;
    return p->result;
}

static HRESULT WINAPI test_support(IDirectMusicTrack *t, REFGUID g)
{
    return ((struct test_track *)t)->skip ? DMUS_E_TYPE_UNSUPPORTED : S_OK;
}

static HRESULT WINAPI test_set(IDirectMusicTrack *t, REFGUID g, MUSIC_TIME mt, void *value)
{
    struct test_track *p = (struct test_track *)t;
    calls = calls * 10 + p->id;
    return p->result;
}

static IDirectMusicTrackVtbl test_vt = {
    .QueryInterface = test_qi, .AddRef = test_ref, .Release = test_ref, .Init = test_init,
    .SetParam = test_set, .IsParamSupported = test_support, .Clone = test_clone,
};

static void check_segment_clone(IDirectMusicSegment8 *s, struct test_track *tracks, const DWORD *groups)
{
    OK(38, IDirectMusicSegment8_SetLength(s, 1536), "source length");
    /* Failure in Clone on the first, middle, last or all tracks. Also
     * let Init reject the middle copy after Clone has succeeded. */
    static const struct { int failed; HRESULT init; } cases[] = {
        { 0, S_OK }, { 1, S_OK }, { 2, S_OK }, { 4, S_OK }, { 7, S_OK }, { 0, E_FAIL }, { 0, S_FALSE },
    };
    for (unsigned j = 0; j < sizeof cases / sizeof cases[0]; j++) {
        int missing = cases[j].failed | (FAILED(cases[j].init) ? 2 : 0);
        for (int i = 0; i < 3; i++) {
            tracks[i].result = (cases[j].failed & (1 << i)) ? E_OUTOFMEMORY : S_OK;
            copies[i].iface.lpVtbl = &test_vt;
            copies[i].result = i == 1 ? cases[j].init : S_OK;
        }
        IDirectMusicSegment *copy = NULL;
        calls = 0;
        HRESULT hr = IDirectMusicSegment8_Clone(s, 0, 768, &copy);
        CHECK(38, hr == (missing ? S_FALSE : S_OK) && copy && calls == 123, "partial segment clone");
        for (int i = 0; i < 3; i++) {
            DWORD g = 0;
            hr = IDirectMusicSegment_GetTrackGroup(copy, &copies[i].iface, &g);
            CHECK(38, (missing & (1 << i)) ? FAILED(hr) : (hr == S_OK && g == groups[i]), "cloned track groups");
        }
        IDirectMusicSegment_Release(copy);
    }
}

static void check_dispatch(void)
{
    IDirectMusicSegment8 *s = NULL;
    OK(37, create(&CLSID_DirectMusicSegment, "DMIME.DLL", &IID_IDirectMusicSegment8, (void **)&s), "empty segment");
    IUnknown *path = (IUnknown *)s;     /* opaque to the test tracks */
    CHECK(37, IDirectMusicSegment8_SetParam(s, &GUID_Download, 1, 0, 0, path) == DMUS_E_TRACK_NOT_FOUND &&
          IDirectMusicSegment8_Download(s, path) == S_OK && IDirectMusicSegment8_Unload(s, path) == S_OK,
          "empty segment download");
    struct test_track tracks[] = {
        { { &test_vt }, 1, 0, E_FAIL }, { { &test_vt }, 2, 0, S_OK }, { { &test_vt }, 3, 0, E_INVALIDARG },
    };
    const DWORD groups[] = { 1, 3, 2 };
    for (int i = 0; i < 3; i++)
        OK(37, IDirectMusicSegment8_InsertTrack(s, &tracks[i].iface, groups[i]), "insert test track");
    static const struct { DWORD group, index; HRESULT second, expected; int skip_last, order; } cases[] = {
        { 1, DMUS_SEG_ALLTRACKS, S_OK, S_OK, 0, 12 },
        { 1, DMUS_SEG_ALLTRACKS, S_FALSE, S_FALSE, 0, 12 },
        { 1, DMUS_SEG_ALLTRACKS, E_POINTER, E_POINTER, 0, 12 },
        { 3, DMUS_SEG_ALLTRACKS, S_OK, E_INVALIDARG, 0, 123 },
        { 3, DMUS_SEG_ALLTRACKS, S_FALSE, S_FALSE, 1, 12 },
        { 2, DMUS_SEG_ALLTRACKS, S_OK, E_INVALIDARG, 0, 23 },
        { 4, DMUS_SEG_ALLTRACKS, S_OK, DMUS_E_TRACK_NOT_FOUND, 0, 0 },
        { 1, 0, S_OK, E_FAIL, 0, 1 },
        { 1, 1, S_OK, S_OK, 0, 2 },
        { 1, 2, S_OK, DMUS_E_TRACK_NOT_FOUND, 0, 0 },
    };
    DMUS_CHORD_KEY key = { 0 };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        calls = 0;
        tracks[1].result = cases[i].second;
        tracks[2].skip = cases[i].skip_last;
        HRESULT hr = IDirectMusicSegment8_SetParam(s, &GUID_ChordParam, cases[i].group, cases[i].index, 0, &key);
        CHECK(37, hr == cases[i].expected && calls == cases[i].order, "SetParam result and call order");
    }
    calls = 0;
    CHECK(37, IDirectMusicSegment8_Download(s, path) == E_INVALIDARG && calls == 123, "last download error");
    tracks[2].result = DMUS_E_TRACK_NOT_FOUND;
    calls = 0;
    CHECK(37, IDirectMusicSegment8_Unload(s, path) == S_OK && calls == 123, "unload with no matching track");
    check_segment_clone(s, tracks, groups);
    IDirectMusicSegment8_Release(s);
}

/* trkh identifies a plain chunk by ckid and a LIST or RIFF by type. */
static int open_track(REFCLSID cls, DWORD index, const char *id, int plain)
{
    int track = open_ck("RIFF", "DMTK");
    int c = open_ck("trkh", NULL);
    memcpy(dls + dn, cls, sizeof(GUID));
    dn += sizeof(GUID);
    put(index, 4); put(1, 4);
    if (!plain)
        put(0, 4);
    fcc(id);
    if (plain)
        put(0, 4);
    close_ck(c);
    return track;
}

static void write_ref(REFCLSID cls, REFGUID id)
{
    int obj = open_ck("LIST", "DMRF");
    int c = open_ck("refh", NULL);
    memcpy(dls + dn, cls, sizeof(GUID));
    dn += sizeof(GUID);
    put(DMUS_OBJ_CLASS | DMUS_OBJ_OBJECT, 4);
    close_ck(c);
    c = open_ck("guid", NULL);
    memcpy(dls + dn, id, sizeof(GUID));
    dn += sizeof(GUID);
    close_ck(c);
    close_ck(obj);
}

static void check_chord_edits(void)
{
    IDirectMusicTrack *track = NULL;
    OK(17, IDirectMusicSegment8_GetTrack(band_segment, &CLSID_DirectMusicChordTrack, 1, 0, &track), "chord track");
    DMUS_CHORD_KEY key = { 0 };
    MUSIC_TIME next = -1;
    const MUSIC_TIME starts[] = { 384, 768, 900 };
    for (int i = 0; i < 3; i++) {
        IDirectMusicTrack *copy = NULL;
        OK(17, IDirectMusicTrack_Clone(track, starts[i], 1152, &copy), "clone chord track");
        OK(17, IDirectMusicTrack_GetParam(copy, &GUID_ChordParam, 0, &next, &key), "active chord in clone");
        CHECK(17, key.wszName[0] == (i ? 'B' : 'A') && next == (i ? 0 : 384), "clone boundary");
        IDirectMusicTrack_Release(copy);
    }
    key.wszName[0] = 'X';
    OK(17, IDirectMusicTrack_SetParam(track, &GUID_ChordParam, 0, &key), "replace chord");
    key.wszName[0] = 0;
    OK(17, IDirectMusicTrack_GetParam(track, &GUID_ChordParam, 0, &next, &key), "read changed chord");
    CHECK(17, key.wszName[0] == 'X' && next == 768, "replacement took effect");
    key.wszName[0] = 'Y';
    OK(17, IDirectMusicSegment8_SetParam(band_segment, &GUID_ChordParam, 1, 0, 384, &key), "insert chord");
    key.wszName[0] = 'Z';
    OK(17, IDirectMusicSegment8_SetParam(band_segment, &GUID_ChordParam, 1, DMUS_SEG_ALLTRACKS, 900, &key),
       "append chord");
    key.bSubChordCount = DMUS_MAXSUBCHORD + 1;
    CHECK(17, IDirectMusicSegment8_SetParam(band_segment, &GUID_ChordParam, 1, 0, 384, &key) == E_INVALIDARG,
          "segment returns the track error");
    CHECK(17, IDirectMusicSegment8_SetParam(band_segment, &GUID_ChordParam, 1, DMUS_SEG_ALLTRACKS, 0, NULL) == E_POINTER,
          "all tracks report failure");
    const MUSIC_TIME times[] = { 383, 384, 768, 900 }, gaps[] = { 1, 384, 132, 0 };
    for (int i = 0; i < 4; i++) {
        OK(17, IDirectMusicTrack_GetParam(track, &GUID_ChordParam, times[i], &next, &key), "read edited track");
        CHECK(17, key.wszName[0] == "XYBZ"[i] && next == gaps[i], "edited track stays ordered");
    }
    IDirectMusicTrack_Release(track);
}

/* Exhaust the segment slots without relying on the guest heap size. */
static void check_track_limit(void)
{
    IDirectMusicSegment8 *s;
    IPersistStream *ps;
    OK(40, create(&CLSID_DirectMusicSegment, "DMIME.DLL", &IID_IDirectMusicSegment8, (void **)&s), "segment for track limit");
    OK(40, IDirectMusicSegment8_QueryInterface(s, &IID_IPersistStream, (void **)&ps), "segment stream");
    for (int count = 33; count >= 32; count--) {
        dn = 0;
        int segment = open_ck("RIFF", "DMSG");
        int tracks = open_ck("LIST", "trkl");
        for (int i = 0; i < count; i++) {
            int track = open_track(&CLSID_DirectMusicTempoTrack, i, "tetr", 1);
            int tempo = open_ck("tetr", NULL);
            put(sizeof(DMUS_IO_TEMPO_ITEM), 4);
            close_ck(tempo);
            close_ck(track);
        }
        close_ck(tracks);
        close_ck(segment);
        IStream *stream;
        ULONG written;
        LARGE_INTEGER zero = { 0 };
        OK(40, CreateStreamOnHGlobal(NULL, TRUE, &stream), "segment memory stream");
        OK(40, IStream_Write(stream, dls, dn, &written), "write segment");
        CHECK(40, written == (ULONG)dn, "complete segment stream");
        OK(40, IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL), "rewind segment");
        HRESULT hr = IPersistStream_Load(ps, stream);
        IStream_Release(stream);
        IDirectMusicTrack *t = NULL;
        if (count == 33) {
            CHECK(40, hr == E_OUTOFMEMORY, "segment dropped the last track");
            CHECK(40, FAILED(IDirectMusicSegment8_GetTrack(s, &GUID_NULL, 1, 0, &t)) && !t, "partial segment");
        } else {
            CHECK(40, hr == S_OK, "reload segment at track limit");
            OK(40, IDirectMusicSegment8_GetTrack(s, &CLSID_DirectMusicTempoTrack, 1, 31, &t), "last tempo track");
            IDirectMusicTrack_Release(t);
        }
    }
    IPersistStream_Release(ps);
    IDirectMusicSegment8_Release(s);
    dn = 0;
}

static int note_stride;                 /* where the size of a note is in dls */

static void write_part(int second)
{
    int part = open_ck("LIST", "part");
    int h = open_ck("prth", NULL);
    DMUS_IO_STYLEPART ph = { .timeSig = { 3, 4, 6 }, .wNbrMeasures = 1, .bPlayModeFlags = DMUS_PLAYMODE_FIXED,
                             .bInvertUpper = 127, .guidPartID = { 0x2497ad81 + second, 5, 6, { 7 } } };
    ph.dwVariationChoices[0] = ph.dwVariationChoices[1] = 0x7fffffff;   /* any chord */
    memcpy(dls + dn, &ph, sizeof ph);
    dn += sizeof ph;
    close_ck(h);
    h = open_ck("note", NULL);
    if (!second)
        note_stride = dn;
    put(sizeof(DMUS_IO_STYLENOTE), 4);
    for (int i = 0; i < 2 - second; i++) {
        DMUS_IO_STYLENOTE n = { .mtGridStart = 13, .nTimeOffset = 17, .dwVariation = 1u << i, .mtDuration = 384,
                                .wMusicValue = i ? 65 : 69, .bVelocity = 80 + 10 * i,
                                .bPlayModeFlags = i ? DMUS_PLAYMODE_FIXEDTOCHORD : DMUS_PLAYMODE_NONE };
        if (second)
            n = (DMUS_IO_STYLENOTE){ .dwVariation = 3, .mtDuration = 100, .wMusicValue = 72, .bVelocity = 100 };
        memcpy(dls + dn, &n, sizeof n);
        dn += sizeof n;
    }
    close_ck(h);
    close_ck(part);
}

/* A groove pattern X, a fill F and a motif M, one measure each. */
static void write_patterns(void)
{
    static const struct { char name; WORD kind; } all[] = {
        { 'X', DMUS_EMBELLISHT_NORMAL }, { 'F', DMUS_EMBELLISHT_FILL }, { 'M', DMUS_EMBELLISHT_MOTIF },
    };
    write_part(0);
    write_part(1);
    for (int i = 0; i < 3; i++) {
        int pattern = open_ck("LIST", "pttn");
        int h = open_ck("ptnh", NULL);
        DMUS_IO_PATTERN pa = { .timeSig = { 3, 4, 6 }, .bGrooveTop = 100, .wEmbellishment = all[i].kind,
                               .wNbrMeasures = 1 };
        memcpy(dls + dn, &pa, sizeof pa);
        dn += sizeof pa;
        close_ck(h);
        int info = open_ck("LIST", "UNFO");
        h = open_ck("UNAM", NULL);
        put(all[i].name, 2); put(0, 2);
        close_ck(h);
        close_ck(info);
        h = open_ck("rhtm", NULL);
        put(7, 4);
        close_ck(h);
        int pref = open_ck("LIST", "pref");
        h = open_ck("prfc", NULL);
        DMUS_IO_PARTREF pr = { .guidPartID = { 0x2497ad81 + (i > 0), 5, 6, { 7 } }, .wLogicalPartID = 3,
                               .dwPChannel = 2, .bRandomVariation = DMUS_VARIATIONT_SEQUENTIAL };
        memcpy(dls + dn, &pr, sizeof pr);
        dn += sizeof pr;
        close_ck(h);
        close_ck(pref);
        if (all[i].kind == DMUS_EMBELLISHT_MOTIF) {
            h = open_ck("mtfs", NULL);
            put(2, 4); put(0, 4); put(0, 4); put(0, 4); put(DMUS_SEGF_GRID, 4);
            close_ck(h);
        }
        close_ck(pattern);
    }
}

/* A failed reload must leave the previous pattern playable. */
static void check_pattern_reload(IDirectMusicStyle *style)
{
    IPersistStream *ps = NULL;
    IStream *stream;
    ULONG written;
    LARGE_INTEGER zero = { 0 };
    OK(41, IDirectMusicStyle_QueryInterface(style, &IID_IPersistStream, (void **)&ps), "style persistence");
    OK(41, CreateStreamOnHGlobal(NULL, TRUE, &stream), "bad style stream");
    memset(dls + note_stride, 0, 4);
    OK(41, IStream_Write(stream, dls, dn, &written), "write bad stride");
    CHECK(41, written == (ULONG)dn, "complete bad style");
    OK(41, IStream_Seek(stream, zero, STREAM_SEEK_SET, NULL), "rewind bad style");
    CHECK(41, IPersistStream_Load(ps, stream) == DMUS_E_INVALIDFILE, "zero note stride");
    IStream_Release(stream);
    IPersistStream_Release(ps);
}

static void check_motif(IDirectMusicStyle *style, IDirectMusicPerformance *p)
{
    WCHAR name[DMUS_MAX_NAME] = { 0 };
    CHECK(42, IDirectMusicStyle_EnumMotif(style, 0, name) == S_OK && name[0] == 'M' && !name[1] &&
          IDirectMusicStyle_EnumMotif(style, 1, name) == S_FALSE, "motif names");
    IDirectMusicSegment *motif = NULL;
    IDirectMusicSegmentState *ss = NULL;
    IDirectMusicTrack *track = NULL;
    void *state = NULL;
    MUSIC_TIME length = 0;
    DWORD repeats = 0, resolution = 0;
    name[0] = 'M';
    name[1] = 0;
    CHECK(42, IDirectMusicStyle_GetMotif(style, name, &motif) == S_OK && motif, "GetMotif");
    OK(42, IDirectMusicSegment_GetLength(motif, &length), "motif length");
    OK(42, IDirectMusicSegment_GetRepeats(motif, &repeats), "motif repeats");
    OK(42, IDirectMusicSegment_GetDefaultResolution(motif, &resolution), "motif resolution");
    CHECK(42, length == 2304 && repeats == 2 && resolution == DMUS_SEGF_GRID, "motif settings");
    OK(42, IDirectMusicSegment_GetTrack(motif, &CLSID_DirectMusicMotifTrack, 1, 0, &track), "motif track");
    OK(42, IDirectMusicSegment_InitPlay(motif, &ss, p, 0), "motif state");
    OK(42, IDirectMusicTrack_InitPlay(track, ss, p, &state, 24, 0), "motif track state");
    OK(42, IDirectMusicTrack_Play(track, state, 0, 2304, 96, DMUS_TRACKF_START, p, ss, 24), "play motif");
    CHECK(42, note_sent == 6, "the motif's note");
    OK(42, IDirectMusicTrack_EndPlay(track, state), "end of the motif");
    IDirectMusicSegmentState_Release(ss);
    IDirectMusicTrack_Release(track);
    IDirectMusicSegment_Release(motif);
    name[0] = 'N';
    CHECK(42, IDirectMusicStyle_GetMotif(style, name, &motif) == S_FALSE, "no such motif");

    /* commands: the one in force, and those set later */
    DMUS_COMMAND_PARAM cmd = { 0 };
    MUSIC_TIME next = -1;
    OK(42, IDirectMusicSegment8_GetParam(band_segment, &GUID_CommandParam, 1, 0, 9216, &next, &cmd), "command");
    CHECK(42, cmd.bCommand == DMUS_COMMANDT_FILL && cmd.bGrooveLevel == 50, "fill with a level of its own");
    cmd = (DMUS_COMMAND_PARAM){ DMUS_COMMANDT_GROOVE, 80, 10, 0 };
    OK(42, IDirectMusicSegment8_SetParam(band_segment, &GUID_CommandParam, 1, 0, 12000, &cmd), "set a command");
    OK(42, IDirectMusicSegment8_GetParam(band_segment, &GUID_CommandParam, 1, 0, 13000, &next, &cmd), "new command");
    CHECK(42, cmd.bCommand == DMUS_COMMANDT_GROOVE && cmd.bGrooveLevel == 80 && !next, "set command");
    static const CLSID *const classes[] = {
        &CLSID_DirectMusicBand, &CLSID_DirectMusicBandTrack, &CLSID_DirectMusicCommandTrack,
        &CLSID_DirectMusicMotifTrack, &CLSID_DirectMusicPatternTrack, &CLSID_DirectMusicMuteTrack,
        &CLSID_DirectMusicStyleTrack, &CLSID_DirectMusicChordTrack,
    };
    for (unsigned i = 0; i < sizeof classes / sizeof *classes; i++) {
        IUnknown *u = NULL;
        OK(42, create(classes[i], "DMIME.DLL", &IID_IUnknown, (void **)&u), "class of a style's objects");
        IUnknown_Release(u);
    }
    say("DMTEST: motifs and commands: PASS\r\n");
}

static void check_pattern(IDirectMusicStyle *style, IDirectMusicPerformance *p)
{
    IDirectMusicStyle8 *st = NULL;
    OK(41, IDirectMusicStyle_QueryInterface(style, &IID_IDirectMusicStyle8, (void **)&st), "style8");
    WCHAR name[DMUS_MAX_NAME] = { 0 };
    DWORD lo = 0, hi = 0;
    CHECK(41, IDirectMusicStyle8_EnumPattern(st, 0, 0, name) == S_OK && name[0] == 'X' && !name[1],
          "pattern name");
    CHECK(41, IDirectMusicStyle8_EnumPattern(st, 1, DMUS_STYLET_PATTERN, name) == S_OK && name[0] == 'F' &&
          IDirectMusicStyle8_EnumPattern(st, 2, DMUS_STYLET_PATTERN, name) == S_FALSE &&
          IDirectMusicStyle8_EnumPattern(st, 0, DMUS_STYLET_MOTIF, name) == S_OK && name[0] == 'M' &&
          IDirectMusicStyle8_EnumPattern(st, 1, DMUS_STYLET_MOTIF, name) == S_FALSE &&
          IDirectMusicStyle8_EnumPattern(st, 0, 2, name) == E_INVALIDARG, "pattern filters");
    CHECK(41, IDirectMusicStyle8_GetEmbellishmentLength(st, 0, 1, &lo, &hi) == S_OK && lo == 1 && hi == 1,
          "length in measures");
    CHECK(41, IDirectMusicStyle8_GetEmbellishmentLength(st, DMUS_COMMANDT_BREAK, 1, &lo, &hi) == S_FALSE && !lo && !hi,
          "no break");
    IDirectMusicStyle8_Release(st);

    IDirectMusicTrack *track = NULL;
    IDirectMusicSegmentState *ss = NULL;
    void *state = NULL;
    OK(41, IDirectMusicSegment8_GetTrack(band_segment, &CLSID_DirectMusicStyleTrack, 1, 0, &track), "style track");
    OK(41, IDirectMusicSegment8_InitPlay(band_segment, &ss, p, 0), "pattern state");
    OK(41, IDirectMusicTrack_InitPlay(track, ss, p, &state, 23, 0), "style track state");
    for (int i = 0; i < 4; i++) {
        MUSIC_TIME start = i * 2304;
        OK(41, IDirectMusicTrack_Play(track, state, start, start + 1664, 96, i ? 0 : DMUS_TRACKF_START,
                                      p, ss, 23), "before pattern note");
        CHECK(41, note_sent == (unsigned)i, "pattern interval end");
        OK(41, IDirectMusicTrack_Play(track, state, start + 1664, start + 2304, 96, 0, p, ss, 23), "at note");
        CHECK(41, note_sent == (unsigned)i + 1, "one note per pattern");
    }
    CHECK(41, sig_sent == 1, "one time signature");
    /* the command at the fifth measure asks for a fill */
    OK(42, IDirectMusicTrack_Play(track, state, 9216, 9216 + 2304, 96, 0, p, ss, 23), "fill");
    CHECK(42, note_sent == 5, "the fill's note");
    OK(42, IDirectMusicTrack_EndPlay(track, state), "end of the style track");
    IDirectMusicSegmentState_Release(ss);
    IDirectMusicTrack_Release(track);
    say("DMTEST: style patterns: PASS\r\n");
    check_motif(style, p);
}

/* A chord of the chord map: its name and which of the subchords it is. */
static void write_map_chord(char name, int id)
{
    int chord = open_ck("LIST", "chrd");
    int c = open_ck("INAM", NULL);
    put(name, 2); put(0, 2);
    close_ck(c);
    c = open_ck("sbcn", NULL);
    for (int i = 0; i < 4; i++)
        put(id, 2);
    close_ck(c);
    close_ck(chord);
}

/* Scale of D. The graph goes S, M (as often as needed), E; the signposts
 * are S for the letter A and E, with the cadence C, for the letter B. The
 * palette has P on each root. */
static IDirectMusicChordMap *load_map(void)
{
    static const struct { DWORD pattern; BYTE root; } subs[] = { { 0x91, 0 }, { 0x89, 5 }, { 0x491, 7 }, { 0x91, 2 } };
    static const struct { char name; BYTE sub, flags, to[2]; } graph[] = {
        { 'S', 0, 2, { 2, 0 } }, { 'M', 1, 0, { 2, 3 } }, { 'E', 2, 4, { 0, 0 } }, { 'C', 3, 4, { 0, 0 } },
    };
    static unsigned char data[6144];
    dn = 0;
    int form = open_ck("RIFF", "DMPR");
    int c = open_ck("perh", NULL);
    put('T', 2);
    for (int i = 0; i < 19; i++)
        put(0, 2);
    put(0x02000ab5, 4); put(0, 4);
    close_ck(c);
    c = open_ck("chdt", NULL);
    put(sizeof(DMUS_IO_CHORDMAP_SUBCHORD), 2);
    for (int i = 0; i < 4 + 24; i++) {
        DMUS_IO_CHORDMAP_SUBCHORD s = { 0x2d5, 0xab5ab5, 0xffffff, i - 4, 2, 0, 0xffffffff };
        if (i < 4)
            s.dwChordPattern = subs[i].pattern, s.bChordRoot = subs[i].root;
        memcpy(dls + dn, &s, sizeof s);
        dn += sizeof s;
    }
    close_ck(c);
    int list = open_ck("LIST", "chpl");
    for (int i = 0; i < 24; i++)
        write_map_chord('P', 4 + i);
    close_ck(list);
    list = open_ck("LIST", "cmap");
    for (int i = 0; i < 4; i++) {
        int entry = open_ck("LIST", "choe");
        c = open_ck("cheh", NULL);
        put(graph[i].flags, 4); put(i + 1, 2); put(0, 2);
        close_ck(c);
        write_map_chord(graph[i].name, graph[i].sub);
        c = open_ck("ncsq", NULL);
        put(sizeof(DMUS_IO_NEXTCHORD), 2);
        for (int k = 0; k < 2; k++)
            for (int to = graph[i].to[k]; to; to = to == 3 ? 4 : 0) {   /* where E is, C is as well */
                put(0, 4); put(100, 2); put(1, 2); put(16, 2); put(to, 2);
            }
        close_ck(c);
        close_ck(entry);
    }
    close_ck(list);
    list = open_ck("LIST", "spsq");
    for (int i = 0; i < 2; i++) {
        int item = open_ck("LIST", "spst");
        c = open_ck("spsh", NULL);
        put(i ? DMUS_SIGNPOSTF_B : DMUS_SIGNPOSTF_A, 4); put(i ? DMUS_SPOSTCADENCEF_1 : 0, 4);
        close_ck(c);
        write_map_chord(i ? 'E' : 'S', i ? 2 : 0);
        if (i) {
            int cade = open_ck("LIST", "cade");
            write_map_chord('C', 3);
            close_ck(cade);
        }
        close_ck(item);
    }
    close_ck(list);
    close_ck(form);
    CHECK(43, (unsigned)dn <= sizeof data, "chord map size");
    memcpy(data, dls, dn);
    DMUS_OBJECTDESC d = { .dwSize = sizeof d, .dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY,
                          .guidClass = CLSID_DirectMusicChordMap, .pbMemData = data, .llMemLength = dn };
    IDirectMusicChordMap *map = NULL;
    DWORD scale = 0;
    OK(43, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicChordMap, (void **)&map), "load chord map");
    OK(43, IDirectMusicChordMap_GetScale(map, &scale), "scale of the chord map");
    CHECK(43, scale == 0x02000ab5, "scale of the chord map");
    dn = 0;
    return map;
}

/* A template of 12 measures with A at the start and B, after a cadence, in the ninth. */
static IDirectMusicSegment8 *load_template(void)
{
    static unsigned char data[256];
    dn = 0;
    int form = open_ck("RIFF", "DMSG");
    int c = open_ck("segh", NULL);
    put(0, 4); put(12 * 2304, 4); put(0, 4); put(0, 4); put(0, 4); put(0, 4);
    close_ck(c);
    int tracks = open_ck("LIST", "trkl");
    int track = open_track(&CLSID_DirectMusicSignPostTrack, 0, "sgnp", 1);
    c = open_ck("sgnp", NULL);
    put(sizeof(DMUS_IO_SIGNPOST), 4);
    for (int i = 0; i < 2; i++) {
        DMUS_IO_SIGNPOST s = { i * 8 * 2304, i ? DMUS_SIGNPOSTF_B | DMUS_SIGNPOSTF_CADENCE : DMUS_SIGNPOSTF_A, i * 8 };
        memcpy(dls + dn, &s, sizeof s);
        dn += sizeof s;
    }
    close_ck(c);
    close_ck(track);
    close_ck(tracks);
    close_ck(form);
    CHECK(43, (unsigned)dn <= sizeof data, "template size");
    memcpy(data, dls, dn);
    IDirectMusicSegment8 *s = load_segment(data, dn);
    dn = 0;
    return s;
}

/* The chords of a segment by their names, and where the last one starts. */
static void read_chords(IDirectMusicSegment *s, char *names, unsigned size, MUSIC_TIME *last)
{
    MUSIC_TIME mt = 0, next = 0;
    unsigned n = 0;
    do {
        DMUS_CHORD_KEY k = { 0 };
        next = 0;
        OK(43, IDirectMusicSegment_GetParam(s, &GUID_ChordParam, 0xffffffff, 0, mt, &next, &k), "composed chord");
        CHECK(43, n + 1 < size && k.wMeasure == mt / 2304 && k.bBeat == mt % 2304 / 768 && k.bKey == 2, "place of a chord");
        names[n++] = k.wszName[0];
        *last = mt;
        mt += next;
    } while (next);
    names[n] = 0;
}

static void check_composer(IDirectMusicStyle *style)
{
    IDirectMusicComposer *co = NULL;
    OK(43, create(&CLSID_DirectMusicComposer, "DMIME.DLL", &IID_IDirectMusicComposer, (void **)&co), "composer");
    IDirectMusicChordMap *map = load_map(), *got = NULL;
    IDirectMusicSegment8 *tpl = load_template();
    IDirectMusicSegment *s = NULL, *t = NULL;
    char names[40];
    MUSIC_TIME last = 0, length = 0, next = 0;
    unsigned counts[2];

    CHECK(43, IDirectMusicComposer_ComposeSegmentFromTemplate(co, NULL, (IDirectMusicSegment *)tpl, 0, map, &s) ==
          E_INVALIDARG && !s, "a template without a style");
    for (int i = 0; i < 2; i++) {               /* many chords, then few */
        OK(43, IDirectMusicComposer_ComposeSegmentFromTemplate(co, style, (IDirectMusicSegment *)tpl, i * 3, map, &s),
           "compose from a template");
        read_chords(s, names, sizeof names, &last);
        unsigned n = lstrlenA(names);
        CHECK(43, n >= 4 && names[0] == 'S' && names[n - 2] == 'C' && names[n - 1] == 'E' && last == 8 * 2304,
              "from signpost to signpost through a cadence");
        for (unsigned k = 1; k + 2 < n; k++)
            CHECK(43, names[k] == 'M', "chords of the graph");
        counts[i] = n;
        if (!i)
            IDirectMusicSegment_Release(s);
    }
    CHECK(43, counts[0] > counts[1], "activity");
    OK(43, IDirectMusicSegment_GetLength(s, &length), "length");
    OK(43, IDirectMusicSegment_GetParam(s, &GUID_IDirectMusicChordMap, 0xffffffff, 0, 0, NULL, &got), "chord map parameter");
    CHECK(43, length == 12 * 2304 && got == map, "composed segment");
    IDirectMusicChordMap_Release(got);

    DMUS_CHORD_KEY k = { 0 };
    OK(43, IDirectMusicComposer_ComposeTransition(co, s, NULL, 9 * 2304, DMUS_COMMANDT_FILL, 0, map, &t), "transition");
    OK(43, IDirectMusicSegment_GetLength(t, &length), "transition's length");
    DMUS_COMMAND_PARAM cmd = { 0 };
    OK(43, IDirectMusicSegment_GetParam(t, &GUID_CommandParam, 0xffffffff, 0, 0, &next, &cmd), "transition's command");
    OK(43, IDirectMusicSegment_GetParam(t, &GUID_ChordParam, 0xffffffff, 0, 0, &next, &k), "transition's chord");
    CHECK(43, length == 2304 && cmd.bCommand == DMUS_COMMANDT_FILL && k.wszName[0] == 'E', "transition");
    IDirectMusicSegment_Release(t);

    OK(43, IDirectMusicComposer_ChangeChordMap(co, s, FALSE, map), "change the chord map");
    OK(43, IDirectMusicSegment_GetParam(s, &GUID_ChordParam, 0xffffffff, 0, 8 * 2304, &next, &k), "changed chord");
    CHECK(43, k.wszName[0] == 'P' && k.SubChordList[0].bChordRoot == 7, "the palette's chord on the same root");
    IDirectMusicSegment_Release(s);

    CHECK(43, IDirectMusicComposer_ComposeTemplateFromShape(co, 4, DMUS_SHAPET_LEVEL, FALSE, TRUE, 5, &t) == E_INVALIDARG,
          "an ending longer than the template");
    OK(43, IDirectMusicComposer_ComposeTemplateFromShape(co, 8, DMUS_SHAPET_RISING, TRUE, TRUE, 2, &t), "template of a shape");
    OK(43, IDirectMusicSegment_GetLength(t, &length), "template's length");
    OK(43, IDirectMusicSegment_GetParam(t, &GUID_CommandParam, 0xffffffff, 0, 0, &next, &cmd), "template's first command");
    CHECK(43, length == 8 * 3072 && cmd.bCommand == DMUS_COMMANDT_INTRO, "template of a shape");
    IDirectMusicSegment_Release(t);
    OK(43, IDirectMusicComposer_ComposeSegmentFromShape(co, style, 8, DMUS_SHAPET_SONG, 1, FALSE, FALSE, map, &s), "segment of a shape");
    OK(43, IDirectMusicSegment_GetLength(s, &length), "shape's length");
    CHECK(43, length == 8 * 2304, "segment of a shape");
    IDirectMusicSegment_Release(s);
    IDirectMusicSegment8_Release(tpl);
    IDirectMusicChordMap_Release(map);
    IDirectMusicComposer_Release(co);
    say("DMTEST: chord maps and composer: PASS\r\n");
}

static void check_bands(void)
{
    check_track_limit();
    IDirectMusicPerformance p = { &probe_vt };
    static const GUID style_id = { 0x55425891, 0x76ae, 0x47ac, { 0x92, 0x51, 7, 8, 9, 10, 11, 12 } };
    int style = open_ck("RIFF", "DMST");
    int sc = open_ck("guid", NULL);
    memcpy(dls + dn, &style_id, sizeof(GUID));
    dn += sizeof(GUID);
    close_ck(sc);
    sc = open_ck("styh", NULL);
    DMUS_IO_STYLE sh = { { 3, 4, 6 }, 120.0 };
    memcpy(dls + dn, &sh, sizeof sh);
    dn += sizeof sh;
    close_ck(sc);
    write_patterns();
    close_ck(style);
    static unsigned char style_data[2048];
    CHECK(18, (unsigned)dn <= sizeof style_data, "style size");
    memcpy(style_data, dls, dn);
    DMUS_OBJECTDESC desc = { 0 };
    desc.dwSize = sizeof desc;
    desc.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY | DMUS_OBJ_OBJECT;
    desc.guidClass = CLSID_DirectMusicStyle;
    desc.guidObject = style_id;
    desc.pbMemData = style_data;
    desc.llMemLength = dn;
    IDirectMusicStyle *st = NULL;
    OK(18, IDirectMusicLoader8_GetObject(loader, &desc, &IID_IDirectMusicStyle, (void **)&st), "style");
    check_pattern_reload(st);
    dn = 0;
    int segment = open_ck("RIFF", "DMSG");
    int c = open_ck("segh", NULL);
    put(0, 4);
    put(4608, 4);
    put(0, 4); put(0, 4); put(0, 4); put(DMUS_PPQ, 4);
    close_ck(c);
    int tracks = open_ck("LIST", "trkl");
    int track = open_track(&CLSID_DirectMusicBandTrack, 0, "DMBT", 0);
    int form = open_ck("RIFF", "DMBT");
    c = open_ck("bdth", NULL);
    put(0, 4);
    close_ck(c);
    int bands = open_ck("LIST", "lbdl");
    band_item(0);
    band_item(1);
    close_ck(bands);
    close_ck(form);
    close_ck(track);
    /* One calibration tone after the change. The sequence carries no
     * program change of its own. Only the band selects the DLS sine. */
    track = open_track(&CLSID_DirectMusicSeqTrack, 1, "seqt", 1);
    int seq = open_ck("seqt", NULL);
    c = open_ck("evtl", NULL);
    DMUS_IO_SEQ_ITEM tone = { .mtTime = 480, .mtDuration = 922, .dwPChannel = 2,
                              .bStatus = 0x90, .bByte1 = 60, .bByte2 = 100 };
    put(sizeof tone, 4);
    memcpy(dls + dn, &tone, sizeof tone);
    dn += sizeof tone;
    close_ck(c);
    close_ck(seq);
    close_ck(track);
    track = open_track(&CLSID_DirectMusicChordTrack, 2, "cord", 0);
    int chords = open_ck("LIST", "cord");
    c = open_ck("crdh", NULL);
    put(0x02000ab5, 4);
    close_ck(c);
    for (int i = 0; i < 2; i++) {
        c = open_ck("crdb", NULL);
        DMUS_IO_CHORD chord = { .wszName = { 'A' + i }, .mtTime = i * 768, .bBeat = i };
        DMUS_IO_SUBCHORD sub = { .dwChordPattern = 0x91, .dwScalePattern = 0xab5,
                                 .dwInversionPoints = 0x3ff, .dwLevels = 1,
                                 .bChordRoot = 3 + i, .bScaleRoot = 2 };
        put(sizeof chord, 4);
        memcpy(dls + dn, &chord, sizeof chord);
        dn += sizeof chord;
        put(1, 4);
        put(sizeof sub, 4);
        memcpy(dls + dn, &sub, sizeof sub);
        dn += sizeof sub;
        close_ck(c);
    }
    close_ck(chords);
    close_ck(track);
    track = open_track(&CLSID_DirectMusicStyleTrack, 3, "sttr", 0);
    int styles = open_ck("LIST", "sttr");
    int ref = open_ck("LIST", "strf");
    c = open_ck("stmp", NULL);
    put(0, 4);
    close_ck(c);
    write_ref(&CLSID_DirectMusicStyle, &style_id);
    close_ck(ref);
    close_ck(styles);
    close_ck(track);
    track = open_track(&CLSID_DirectMusicCommandTrack, 4, "cmnd", 1);
    c = open_ck("cmnd", NULL);
    DMUS_IO_COMMAND fill = { .mtTime = 9216, .wMeasure = 4, .bCommand = DMUS_COMMANDT_FILL, .bGrooveLevel = 50 };
    put(sizeof fill, 4);
    memcpy(dls + dn, &fill, sizeof fill);
    dn += sizeof fill;
    close_ck(c);
    close_ck(track);
    close_ck(tracks);
    close_ck(segment);
    static unsigned char data[1536];
    CHECK(16, (unsigned)dn <= sizeof data, "DMSG size");
    memcpy(data, dls, dn);
    band_segment = load_segment(data, dn);
    dn = 0;                             /* reuse the RIFF writer for the DLS */
    IDirectMusicTrack *t = NULL;
    OK(16, IDirectMusicSegment8_GetTrack(band_segment, &CLSID_DirectMusicBandTrack, 1, 0, &t), "band track");
    OK(16, IDirectMusicTrack_Play(t, NULL, 0, 384, 96, DMUS_TRACKF_START, &p, NULL, 17), "first band");
    CHECK(16, sent == 1, "change at the end belongs to the next interval");
    OK(16, IDirectMusicTrack_Play(t, NULL, 384, 768, 96, 0, &p, NULL, 17), "second band");
    CHECK(16, sent == 2, "two patches");
    IDirectMusicTrack_Release(t);
    IDirectMusicStyle *got = NULL;
    MUSIC_TIME change = -1;
    OK(18, IDirectMusicSegment8_GetParam(band_segment, &GUID_IDirectMusicStyle, 1, 0, 0, &change, &got),
       "style parameter");
    CHECK(18, got == st && change == 0, "style reference");
    double tempo = 0;
    DMUS_TIMESIGNATURE sig;
    OK(18, IDirectMusicStyle_GetTempo(got, &tempo), "style tempo");
    OK(18, IDirectMusicStyle_GetTimeSignature(got, &sig), "style signature");
    CHECK(18, tempo == 120.0 && sig.bBeatsPerMeasure == 3 && sig.bBeat == 4 && sig.wGridsPerBeat == 6, "style header");
    check_pattern(got, &p);
    check_composer(got);
    IDirectMusicStyle_Release(got);
    IDirectMusicStyle_Release(st);
    const MUSIC_TIME times[] = { 0, 767, 768, 900 };
    for (int i = 0; i < 4; i++) {
        DMUS_CHORD_KEY key = { 0 };
        MUSIC_TIME next = -1;
        OK(17, IDirectMusicSegment8_GetParam(band_segment, &GUID_ChordParam, 1, 0, times[i], &next, &key),
           "chord parameter");
        int second = times[i] >= 768;
        CHECK(17, key.wszName[0] == 'A' + second && key.bBeat == second && key.bKey == 2 && key.dwScale == 0xab5 &&
              key.bSubChordCount == 1 && key.SubChordList[0].bChordRoot == 3 + second &&
              key.SubChordList[0].dwChordPattern == 0x91 && next == (second ? 0 : 768 - times[i]), "chord and next");
    }
    check_chord_edits();
    say("DMTEST: style and chord parameters: PASS\r\n");
    say("DMTEST: DMSG band changes: PASS\r\n");
}

static IDirectMusicSegment8 *seg1, *seg2, *wave_segment;
static IDirectMusicCollection *coll;

static void wave_header(const GUID *id, int streaming)
{
    int form = open_ck("RIFF", "WAVE");
    int c = open_ck("guid", NULL);
    memcpy(dls + dn, id, sizeof(GUID));
    dn += sizeof(GUID);
    close_ck(c);
    c = open_ck("fmt ", NULL);
    put(1, 2); put(1, 2); put(8000, 4); put(8000, 4); put(1, 2); put(8, 2);
    close_ck(c);
    if (streaming) {
        c = open_ck("wavh", NULL);
        put(2500000, 4); put(0, 4); put(DMUS_WAVEF_STREAMING, 4);
        close_ck(c);
    }
    c = open_ck("data", NULL);
    for (int i = 0; i < 3200; i++) {
        unsigned period = i < 800 ? 8 : i < 2400 ? 5 : 10;
        put(streaming ? 128 : 128 + sine((i % period) * 65536 / period) / 512, 1);
    }
    close_ck(c);
    close_ck(form);
}

static IDirectMusicObject *load_sample(const GUID *id, int streaming)
{
    static unsigned char wave_data[4096];
    IStream *stream = NULL;
    ULONG written;
    LARGE_INTEGER at = { 0 };
    DMUS_OBJECTDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_OBJECT;
    d.guidClass = CLSID_DirectSoundWave;
    d.guidObject = *id;
    dn = 0;
    wave_header(id, streaming);
    if (streaming) {
        OK(19, CreateStreamOnHGlobal(NULL, TRUE, &stream), "wave stream");
        OK(19, IStream_Write(stream, dls, dn, &written), "write silent wave");
        CHECK(19, written == (ULONG)dn, "wave stream size");
        OK(19, IStream_Seek(stream, at, STREAM_SEEK_SET, NULL), "rewind wave");
        d.dwValidData |= DMUS_OBJ_STREAM;
        d.pStream = stream;
    } else {
        CHECK(19, (unsigned)dn <= sizeof wave_data, "PCM size");
        memcpy(wave_data, dls, dn);
        d.dwValidData |= DMUS_OBJ_MEMORY;
        d.pbMemData = wave_data;
        d.llMemLength = dn;
    }
    IDirectMusicObject *wave = NULL;
    OK(19, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicObject, (void **)&wave), "PCM wave");
    if (streaming) {
        /* An eager copy would leave the first tone silent in the recording. */
        at.QuadPart = dn - 3200;
        dn = 0;
        for (int i = 0; i < 3200; i++)
            put(128 + sine((unsigned)(i % 6) * 65536 / 6) / 512, 1);
        OK(19, IStream_Seek(stream, at, STREAM_SEEK_SET, NULL), "wave data position");
        OK(19, IStream_Write(stream, dls, dn, &written), "replace silence");
        CHECK(19, written == (ULONG)dn, "wave data size");
        IStream_Release(stream);
    }
    dn = 0;
    return wave;
}

static IDirectMusicSegment8 *load_wave(void)
{
    static const GUID wave_id = { 0xc7a37ce2, 0x53ea, 0x4798, { 0x80, 0xfb, 7, 8, 9, 1, 2, 3 } };
    static const GUID loop_id = { 0xc7a37ce3, 0x53ea, 0x4798, { 0x80, 0xfb, 7, 8, 9, 1, 2, 3 } };
    IDirectMusicObject *wave = load_sample(&wave_id, 1);
    IDirectMusicObject *loop = load_sample(&loop_id, 0);
    int c;
    int segment = open_ck("RIFF", "DMSG");
    c = open_ck("segh", NULL);
    put(1, 4); put(1536, 4); put(0, 4); put(0, 4); put(0, 4); put(DMUS_PPQ, 4);
    close_ck(c);
    int tracks = open_ck("LIST", "trkl");
    int track = open_track(&CLSID_DirectMusicWaveTrack, 0, "wavt", 0);
    int waves = open_ck("LIST", "wavt");
    c = open_ck("wath", NULL);
    put(0, 4); put(0, 4);
    close_ck(c);
    int part = open_ck("LIST", "wavp");
    c = open_ck("waph", NULL);
    put(0, 4); put(10, 4); put(2, 4); put(0, 4); put(0, 4); put(0, 4);
    close_ck(c);
    int items = open_ck("LIST", "wavi");
    /* Sparse mask 0xA. The first item is disabled, then play bits 1 and 3. */
    for (int i = 0; i < 3; i++) {
        int item = open_ck("LIST", "wave");
        c = open_ck("waih", NULL);
        DMUS_IO_WAVE_ITEM_HEADER wi = { .dwVariations = 1u << i, .rtTime = 192,
                                        .rtDuration = 614, .mtLogicalTime = 192, .dwFlags = DMUS_WAVEF_STREAMING };
        /* Both items name a five-frame loop. SE ignores it for the
         * streaming source, where repeating it would cut the 1333 Hz tone. */
        wi.dwLoopStart = 800;
        wi.dwLoopEnd = 804;
        if (i == 2) {
            wi.dwVariations = 8;
            wi.dwFlags = 0;
            wi.rtStartOffset = 1000000;
            wi.rtDuration = 1152;
        }
        memcpy(dls + dn, &wi, sizeof wi);
        dn += sizeof wi;
        close_ck(c);
        write_ref(&CLSID_DirectSoundWave, i == 2 ? &loop_id : &wave_id);
        close_ck(item);
    }
    close_ck(items);
    close_ck(part);
    close_ck(waves);
    close_ck(track);
    close_ck(tracks);
    close_ck(segment);
    static unsigned char data[1024];
    CHECK(19, (unsigned)dn <= sizeof data, "wave segment size");
    memcpy(data, dls, dn);
    IDirectMusicSegment8 *ws = load_segment(data, dn);
    dn = 0;
    IDirectMusicTrack *wt = NULL;
    OK(19, IDirectMusicSegment8_GetTrack(ws, &CLSID_DirectMusicWaveTrack, 1, 0, &wt), "wave track");
    IDirectMusicPerformance p = { &probe_vt };
    void *state = NULL, *other = NULL;
    OK(19, IDirectMusicTrack_InitPlay(wt, NULL, &p, &state, 21, 0), "wave state");
    OK(19, IDirectMusicTrack_InitPlay(wt, NULL, &p, &other, 21, 0), "second wave state");
    for (unsigned i = 0; i < 3; i++) {
        DWORD flags = i ? DMUS_TRACKF_LOOP : DMUS_TRACKF_START;
        OK(19, IDirectMusicTrack_Play(wt, state, 0, 192, 96, flags, &p, NULL, 21), "before wave");
        CHECK(19, wave_sent == i, "wave at boundary");
        OK(19, IDirectMusicTrack_Play(wt, state, 192, 900, 96, 0, &p, NULL, 21), "at wave");
        CHECK(19, wave_sent == i + 1, "one wave per pass");
        if (i == 1) {
            OK(19, IDirectMusicTrack_Play(wt, other, 0, 900, 96, 0, &p, NULL, 21), "concurrent wave");
            CHECK(19, wave_sent == 3, "independent variation");
            wave_sent--;
        }
    }
    IDirectMusicTrack_EndPlay(wt, other);
    IDirectMusicTrack_EndPlay(wt, state);
    IDirectMusicTrack_Release(wt);
    IDirectMusicObject_Release(loop);
    IDirectMusicObject_Release(wave);
    return ws;
}

/* One instrument, 130 pool entries. Key 126 has four velocity
 * layers, two sharing a wave. Only key 127 lacks sample data. */
static IDirectMusicCollection *layered;
static void load_layers(void)
{
    int riff = open_ck("RIFF", "DLS ");
    int c = open_ck("colh", NULL);
    put(1, 4);
    close_ck(c);
    int lins = open_ck("LIST", "lins"), ins = open_ck("LIST", "ins ");
    c = open_ck("insh", NULL);
    put(131, 4); put(0, 4); put(81, 4);
    close_ck(c);
    int lrgn = open_ck("LIST", "lrgn");
    for (int i = 0; i < 131; i++) {
        int key = i < 126 ? i : i < 130 ? 126 : 127;
        int low = key == 126 ? (i - 126) * 32 : 0;
        int rgn = open_ck("LIST", "rgn ");
        c = open_ck("rgnh", NULL);
        put(key, 2); put(key, 2);
        put(low, 2); put(key == 126 ? low + 31 : 127, 2);
        put(0, 4);
        close_ck(c);
        c = open_ck("wlnk", NULL);
        put(0, 4); put(1, 4); put(i >= 129 ? i - 1 : i, 4);
        close_ck(c);
        close_ck(rgn);
    }
    close_ck(lrgn);
    close_ck(ins);
    close_ck(lins);
    c = open_ck("ptbl", NULL);
    put(8, 4); put(130, 4);
    int offsets = dn;
    for (int i = 0; i < 130; i++)
        put(0, 4);
    close_ck(c);
    int pool = open_ck("LIST", "wvpl"), base = dn;
    for (int i = 0; i < 130; i++) {
        int off = dn - base;
        memcpy(dls + offsets + 4 * i, &off, 4);
        int w = open_ck("LIST", "wave");
        c = open_ck("fmt ", NULL);
        put(1, 2); put(1, 2); put(8000, 4); put(16000, 4); put(2, 2); put(16, 2);
        close_ck(c);
        if (i != 129) {
            c = open_ck("data", NULL);
            put(i, 4);
            close_ck(c);
        }
        close_ck(w);
    }
    close_ck(pool);
    close_ck(riff);
    DMUS_OBJECTDESC d = { .dwSize = sizeof d, .dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_MEMORY,
                          .guidClass = CLSID_DirectMusicCollection, .pbMemData = dls, .llMemLength = dn };
    OK(36, IDirectMusicLoader8_GetObject(loader, &d, &IID_IDirectMusicCollection, (void **)&layered),
       "layered collection");
    dn = 0;
}

static void check_layers(IDirectMusicPort *port)
{
    IDirectMusicInstrument *ins = NULL;
    IDirectMusicDownloadedInstrument *di = NULL;
    OK(36, IDirectMusicCollection_GetInstrument(layered, 81, &ins), "layered instrument");
    CHECK(36, IDirectMusicPort_DownloadInstrument(port, ins, &di, NULL, 0) == DMUS_E_BADWAVE && !di,
          "bad wave past 128 should cancel the download");
    DMUS_NOTERANGE range = { 0, 126 };
    OK(36, IDirectMusicPort_DownloadInstrument(port, ins, &di, &range, 1), "129 waves in range");
    OK(36, IDirectMusicPort_UnloadInstrument(port, di), "unload 129 waves");
    IDirectMusicDownloadedInstrument_Release(di);
    IDirectMusicInstrument_Release(ins);
    say("DMTEST: layered instrument: PASS\r\n");
}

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

    check_bands();
    wave_segment = load_wave();
    load_layers();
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
    CHECK(15, name[0] == 'S' && name[1] == 'i' && name[2] == 'n' && !name[3], "the instrument's name");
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

/* Render a short pulse without a sink. The built-in instrument needs
 * no download. All Sound Off cuts the voice without its own release. */
static void synth_event(IDirectMusicSynth8 *s, BYTE status, BYTE a, BYTE b)
{
    struct { DMUS_EVENTHEADER h; BYTE data[8]; } e = {
        .h = { .cbEvent = 3, .dwChannelGroup = 1, .dwFlags = DMUS_EVENT_STRUCTURED },
        .data = { status, a, b }
    };
    OK(42, IDirectMusicSynth8_PlayBuffer(s, 0, (BYTE *)&e, sizeof e), "synth message");
}

static int synth_peak(IDirectMusicSynth8 *s, DWORD *pos, DWORD frames)
{
    short buf[256];
    int peak = 0;
    while (frames) {
        DWORD n = frames > 128 ? 128 : frames;
        OK(42, IDirectMusicSynth8_Render(s, buf, n, *pos), "render");
        *pos += n;
        frames -= n;
        for (DWORD i = 0; i < n * 2; i++) {
            int a = buf[i] < 0 ? -buf[i] : buf[i];
            if (a > peak)
                peak = a;
        }
    }
    return peak;
}

static void check_effects(void)
{
    IDirectMusicSynth8 *s;
    OK(42, create(&CLSID_DirectMusicSynth, "DMSYNTH.DLL", &IID_IDirectMusicSynth8, (void **)&s), "synth");
    IKsControl *ks;
    OK(42, IDirectMusicSynth8_QueryInterface(s, &IID_IKsControl, (void **)&ks), "synth properties");
    for (int i = 0; i < 3; i++) {
        DMUS_PORTPARAMS8 pp = { .dwSize = sizeof pp, .dwValidParams = i ? DMUS_PORTPARAMS_EFFECTS : 0,
                               .dwEffectFlags = i == 2 ? DMUS_EFFECT_REVERB : 0 };
        OK(42, IDirectMusicSynth8_Open(s, &pp), "open synth");
        DWORD pos = 0, fx = 100, bytes = 0;
        KSPROPERTY pr = { .Set = GUID_DMUS_PROP_Effects, .Flags = KSPROPERTY_TYPE_GET };
        OK(42, ks->lpVtbl->KsProperty(ks, &pr, sizeof pr, &fx, sizeof fx, &bytes), "get effects");
        CHECK(42, bytes == sizeof fx && fx == pp.dwEffectFlags && fx == (i == 1 ? 0 : DMUS_EFFECT_REVERB),
              "effects follow Open");
        synth_event(s, 0x90, 60, 100);
        CHECK(42, synth_peak(s, &pos, 401) > 100, "dry signal");
        synth_event(s, 0xB0, 120, 0);
        int tail = synth_peak(s, &pos, 1323);
        CHECK(42, i == 1 ? !tail : tail > 10, "reverb only when enabled");
        pr.Flags = KSPROPERTY_TYPE_SET;
        fx = 0;
        OK(42, ks->lpVtbl->KsProperty(ks, &pr, sizeof pr, &fx, sizeof fx, &bytes), "disable effects");
        CHECK(42, !synth_peak(s, &pos, 1323), "disable clears reverb");
        fx = DMUS_EFFECT_REVERB;
        OK(42, ks->lpVtbl->KsProperty(ks, &pr, sizeof pr, &fx, sizeof fx, &bytes), "enable effects");
        CHECK(42, !synth_peak(s, &pos, 1323), "no old reverb after enabling");
        synth_event(s, 0x90, 60, 100);
        CHECK(42, synth_peak(s, &pos, 401) > 100, "second signal");
        synth_event(s, 0xB0, 120, 0);
        CHECK(42, synth_peak(s, &pos, 1323) > 10, "enabled while open");
        OK(42, IDirectMusicSynth8_Close(s), "close synth");
    }
    ks->lpVtbl->Release(ks);
    IDirectMusicSynth8_Release(s);
    say("DMTEST: reverb: PASS\r\n");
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
    OK(28, IDirectMusicSegment8_SetParam(seg2, &GUID_Unload, 0xFFFFFFFF, 0, 0, pf), "GUID_Unload");

    /* Load it again through the band, on a different performance channel. */
    OK(33, IDirectMusicSegment8_SetParam(band_segment, &GUID_ConnectToDLSCollection, 1, 0, 0, coll),
       "band collection");
    OK(33, IDirectMusicSegment8_SetParam(band_segment, &GUID_Download, 1, 0, 0, pf), "download the band");
    l = play(34, pf, band_segment, ev);
    CHECK(34, l > 29900000 && l < 30100000, "two measures with band and style");
    OK(35, IDirectMusicSegment8_SetParam(band_segment, &GUID_Unload, 1, 0, 0, pf), "unload the band");
    OK(19, IDirectMusicSegment8_Download(wave_segment, (IUnknown *)pf), "wave download");
    l = play(19, pf, wave_segment, ev);
    CHECK(19, l > 19900000 && l < 20100000, "two wave passes");
    OK(19, IDirectMusicSegment8_Unload(wave_segment, (IUnknown *)pf), "wave unload");
    say("DMTEST: wave track: PASS\r\n");
    check_layers(port);
    DMUS_SYNTHSTATS st;
    memset(&st, 0, sizeof st);
    st.dwSize = sizeof st;
    OK(27, IDirectMusicPort_GetRunningStats(port, &st), "GetRunningStats");
    num("synthesizer CPU load in hundredths of a per cent:", (long)st.dwTotalCPU);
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
    testmode = has(GetCommandLineA(), 't');
    CoInitialize(NULL);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    check_dispatch();
    check_ports();
    check_effects();
    check_loader();
    if (waveOutGetNumDevs() == 0)
        say("DMTEST: no sound card, the synthesizer's checks skipped\r\n");
    else
        check_synth(ev);
    check_fm(ev);
    IDirectMusicSegment8_Release(wave_segment);
    IDirectMusicSegment8_Release(seg1);
    IDirectMusicSegment8_Release(seg2);
    IDirectMusicSegment8_Release(band_segment);
    IDirectMusicCollection_Release(layered);
    IDirectMusicCollection_Release(coll);
    IDirectMusicLoader8_Release(loader);
    IDirectMusic8_Release(dm);
    say("DMTEST: PASS\r\n");
    ExitProcess(0);
}
