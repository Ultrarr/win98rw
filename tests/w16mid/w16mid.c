/* W16MID.DRV - a 16-bit MMSYSTEM installable driver in C (Open Watcom,
 * Win16 large model) for the native backend's MIDI output and mixer
 * (w32/winmm/drv16.c, docs/cleanroom/mmsystem-drivers.md): one MIDI
 * output device (modMessage) and one mixer (mxdMessage) with a speakers
 * line and a wave line, each with a volume and a mute control. No
 * hardware: the driver keeps what it was sent, and its own messages
 * (DRV_USER + n through midiOutMessage) give it back to SNDTEST.
 * One MIDI input device (midMessage) plays MIDITEST's input sequences
 * (tests/miditest.c) from a multimedia timer when midiInMessage asks
 * (DRV_USER + 10, the sequence), and reports them through DriverCallback
 * as a card's driver does from its interrupt: short messages with
 * running status filled in, system exclusives into the queued buffers,
 * time stamps in ms from midiInStart.
 * On DRVM_ENABLE it asks MMSYSTEM for the id of its card's VxD
 * (DRV_QUERYDRIVERIDS), as SBFM.DRV does; DRV_USER + 6 gives the answer.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>

#include <string.h>

#define MODM_GETNUMDEVS 1
#define MODM_GETDEVCAPS 2
#define MODM_OPEN 3
#define MODM_CLOSE 4
#define MODM_PREPARE 5
#define MODM_UNPREPARE 6
#define MODM_DATA 7
#define MODM_LONGDATA 8
#define MODM_RESET 9
#define MODM_GETVOLUME 10
#define MODM_SETVOLUME 11
#define MXDM_GETNUMDEVS 1
#define MXDM_OPEN 3
#define MXDM_CLOSE 4
#define MXDM_GETLINEINFO 5
#define MXDM_GETLINECONTROLS 6
#define MXDM_GETCONTROLDETAILS 7
#define MXDM_SETCONTROLDETAILS 8
#define MIXERR_INVALLINE 1024
#define MIXERR_INVALCONTROL 1025
#define MIXER_GETLINEINFOF_COMPONENTTYPE 3L
#define MIXER_GETLINECONTROLSF_ONEBYTYPE 2L
#define TYPE_SPEAKERS 4L
#define TYPE_WAVEOUT 0x1008L
#define CT_VOLUME 0x50030001L
#define CT_MUTE 0x20010002L

#define MIDM_GETNUMDEVS 53
#define MIDM_GETDEVCAPS 54
#define MIDM_OPEN 55
#define MIDM_CLOSE 56
#define MIDM_PREPARE 57
#define MIDM_UNPREPARE 58
#define MIDM_ADDBUFFER 59
#define MIDM_START 60
#define MIDM_STOP 61
#define MIDM_RESET 62

BOOL WINAPI DriverCallback(DWORD cb, UINT flags, HANDLE dev, UINT msg, DWORD user, DWORD p1, DWORD p2);

#pragma pack(1)
typedef struct {
    HANDLE hmidi;
    DWORD callback, instance;
    WORD mapped;                        /* dnDevNode follows a WORD, as SE passes it */
    DWORD devnode, ids;
} MOPEN;
typedef struct {
    DWORD size, dest, source, id, flags, user, type, chans, conns, ctls;
    char sname[16], name[64];
    DWORD ttype, tdev;
    WORD tmid, tpid, tver;
    char tname[32];
} XLINE;
typedef struct {
    DWORD size, id, type, flags, items;
    char sname[16], name[64];
    long min, max;
    DWORD bounds[4], metrics[6];
} XCTL;
typedef struct {
    DWORD size, line, type, n, cb;
    XCTL FAR *ctl;
} XLC;
typedef struct {
    DWORD size, id, chans, items, cb;
    DWORD FAR *details;
} XCD;
#pragma pack()

static DWORD last_short, sysex, volume = 0xFFFFFFFFL;
static DWORD value[4][2];               /* control id: line * 2 + (0 volume, 1 mute) */
static int mopen;
#define DRVM_ENABLE 103
#define DRV_QUERYDRIVERIDS 0x804
static WORD vxd_ids[4], vxd_count, vxd_ret = 0xFFFF;

static void copy(char FAR *d, const char *s)
{
    while ((*d++ = *s++) != 0)
        ;
}

/* GETDEVCAPS of a Plug and Play driver: dwParam2 is the device node (a
 * linear address, above 64 KiB) and dwParam1 a MDEVICECAPSEX, the size and
 * address of the caps; otherwise they are the caps and their size */
static void FAR *caps_of(DWORD *p1, DWORD *p2)
{
    if (*p2 > 0xFFFFL) {
        DWORD FAR *cx = (DWORD FAR *)*p1;
        *p2 = cx[0];
        *p1 = cx[1];
    }
    return (void FAR *)*p1;
}

LRESULT FAR PASCAL __export DriverProc(DWORD id, HANDLE h, UINT msg, LPARAM p1, LPARAM p2)
{
    switch (msg) {
    case DRV_LOAD:
    case DRV_ENABLE:
    case DRV_CLOSE:
    case DRV_DISABLE:
    case DRV_FREE:
        return 1;
    case DRV_OPEN:
        return 0x1234;                  /* the instance's id */
    case DRV_USER:                      /* W16DLG's ApiTest (USER's SendDriverMessage): */
        return id == 0x1234 && h ? p1 + 1 : 0;  /* the id and handle came */
    }
    return 0;
}

DWORD FAR PASCAL __export modMessage(UINT dev, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
    switch (msg) {
    case DRVM_ENABLE:
        vxd_ids[0] = vxd_ids[1] = 0;
        vxd_count = 4;
        vxd_ret = (WORD)midiOutMessage((HMIDIOUT)0, DRV_QUERYDRIVERIDS, (DWORD)(WORD FAR *)vxd_ids,
                                       (DWORD)(WORD FAR *)&vxd_count);
        return 0;
    case MODM_GETNUMDEVS:
        return 1;
    case MODM_GETDEVCAPS: {
        MIDIOUTCAPS FAR *c = (MIDIOUTCAPS FAR *)caps_of(&p1, &p2);
        if (p2 < sizeof *c)
            return MMSYSERR_INVALPARAM;
        _fmemset(c, 0, sizeof *c);
        c->wMid = 1;
        c->wPid = 0x77;
        c->vDriverVersion = 0x100;
        copy(c->szPname, "W16MID synth");
        c->wTechnology = MOD_SYNTH;
        c->wVoices = c->wNotes = 24;
        c->wChannelMask = 0xFFFF;
        c->dwSupport = MIDICAPS_VOLUME | MIDICAPS_LRVOLUME;
        return 0;
    }
    case MODM_OPEN:
        if (mopen)
            return MMSYSERR_ALLOCATED;
        mopen = 1;
        *(DWORD FAR *)user = 0x1234L;
        return 0;
    case MODM_CLOSE:
        mopen = 0;
        return 0;
    case MODM_DATA:
        if (user != 0x1234L)
            return MMSYSERR_INVALHANDLE;
        last_short = p1;
        return 0;
    case MODM_PREPARE:
    case MODM_UNPREPARE:
        return MMSYSERR_NOTSUPPORTED;
    case MODM_LONGDATA: {
        MIDIHDR FAR *h = (MIDIHDR FAR *)p1;
        sysex = h->dwBufferLength << 8 | (BYTE)h->lpData[0];
        h->dwFlags |= MHDR_DONE;
        return 0;
    }
    case MODM_RESET:
        return 0;
    case MODM_GETVOLUME:
        *(DWORD FAR *)p1 = volume;
        return 0;
    case MODM_SETVOLUME:
        volume = p1;
        return 0;
    case DRV_USER + 1:
        return last_short;
    case DRV_USER + 2:
        return sysex;
    case DRV_USER + 3:                  /* the wave line's volume, left */
        return value[2][0];
    case DRV_USER + 4:                  /* the speakers' mute */
        return value[1][0];
    case DRV_USER + 5:                  /* the speakers' volume, left */
        return value[0][0];
    case DRV_USER + 6:                  /* the VxD's id, how many ids, the error */
        return vxd_ret ? 0xFF000000L | vxd_ret : MAKELONG(vxd_ids[0], vxd_count << 8 | (BYTE)vxd_ids[1]);
    }
    return msg >= 100 ? 0 : MMSYSERR_NOTSUPPORTED;     /* DRVM_INIT, DRVM_ENABLE, DRVM_EXIT */
}

DWORD FAR PASCAL __export mxdMessage(UINT dev, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
    switch (msg) {
    case MXDM_GETNUMDEVS:
        return 1;
    case MXDM_OPEN:
        *(DWORD FAR *)user = 0x5678L;
        return 0;
    case MXDM_CLOSE:
        return 0;
    case MXDM_GETLINEINFO: {
        XLINE FAR *l = (XLINE FAR *)p1;
        int line;
        if ((p2 & 15) != MIXER_GETLINEINFOF_COMPONENTTYPE || user != 0x5678L)
            return MMSYSERR_NOTSUPPORTED;
        if (l->type == TYPE_SPEAKERS)
            line = 0;
        else if (l->type == TYPE_WAVEOUT)
            line = 1;
        else
            return MIXERR_INVALLINE;
        l->id = line;
        l->dest = 0;
        l->source = line;
        l->chans = 2;
        l->ctls = 2;
        copy(l->name, line ? "Wave" : "Speakers");
        return 0;
    }
    case MXDM_GETLINECONTROLS: {
        XLC FAR *lc = (XLC FAR *)p1;
        XCTL FAR *c = lc->ctl;
        if ((p2 & 15) != MIXER_GETLINECONTROLSF_ONEBYTYPE || lc->line > 1)
            return MIXERR_INVALLINE;
        if (lc->type != CT_VOLUME && lc->type != CT_MUTE)
            return MIXERR_INVALCONTROL;
        c->id = lc->line * 2 + (lc->type == CT_MUTE);
        c->type = lc->type;
        c->min = 0;
        c->max = lc->type == CT_MUTE ? 1 : 0xFFFF;
        return 0;
    }
    case MXDM_SETCONTROLDETAILS:
    case MXDM_GETCONTROLDETAILS: {
        XCD FAR *d = (XCD FAR *)p1;
        if (d->id > 3)
            return MIXERR_INVALCONTROL;
        if (msg == MXDM_SETCONTROLDETAILS) {
            value[d->id][0] = d->details[0];
            value[d->id][1] = d->chans > 1 ? d->details[1] : d->details[0];
        } else {
            d->details[0] = value[d->id][0];
            if (d->chans > 1)
                d->details[1] = value[d->id][1];
        }
        return 0;
    }
    }
    return msg >= 100 ? 0 : MMSYSERR_NOTSUPPORTED;
}

/* ------------------------------------------------------- MIDI input */

/* the sequences: ms after the previous event, length, bytes */
static const BYTE seq1[] = {
    100, 3, 0x90, 0x3C, 0x64,  50, 2, 0x3E, 0x50,  50, 2, 0xC0, 0x05,  50, 1, 0xF8,
    50, 6, 0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7,
    100, 40, 0xF0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
    26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 0xF7,
    100, 3, 0x80, 0x3C, 0x00,  50, 3, 0xE0, 0x00, 0x40,  0
};
static const BYTE seq2[] = { 50, 3, 0x90, 0x40, 0x64, 50, 3, 0x80, 0x40, 0x00, 0 };
static const BYTE seq3[] = { 100, 3, 0x90, 0x41, 0x64, 0 };

static MOPEN in_od;
static DWORD in_flags, in_t0, seq_t;
static int in_open, in_started;
static UINT in_timer;
static const BYTE *seq_p;
#define NIB 8
static MIDIHDR FAR *in_q[NIB];
static int in_nq;
static BYTE in_status;
static DWORD sx_stamp;

static void in_cb(UINT msg, DWORD p1, DWORD p2)
{
    DriverCallback(in_od.callback, HIWORD(in_flags), in_od.hmidi, msg, in_od.instance, p1, p2);
}

static void in_give_back(DWORD stamp)       /* the oldest buffer, done */
{
    MIDIHDR FAR *h = in_q[0];
    int i;
    if (!in_nq)
        return;
    for (i = 1; i < in_nq; i++)
        in_q[i - 1] = in_q[i];
    in_nq--;
    h->dwFlags = (h->dwFlags & ~MHDR_INQUEUE) | MHDR_DONE;
    in_cb(MIM_LONGDATA, (DWORD)h, stamp);
}

static void in_bytes(const BYTE *b, int n, DWORD stamp)
{
    int i;
    if (b[0] == 0xF0) {                 /* a system exclusive through the buffers */
        sx_stamp = stamp;
        for (i = 0; i < n; i++) {
            MIDIHDR FAR *h;
            if (!in_nq)
                return;                 /* no buffer: dropped */
            h = in_q[0];
            h->lpData[h->dwBytesRecorded++] = b[i];
            if (b[i] == 0xF7 || h->dwBytesRecorded == h->dwBufferLength)
                in_give_back(sx_stamp);
        }
        return;
    }
    {
        DWORD m = 0;
        if (b[0] & 0x80) {
            if (b[0] < 0xF0)
                in_status = b[0];
            for (i = n - 1; i >= 0; i--)
                m = m << 8 | b[i];
        } else {                        /* running status, filled in */
            for (i = n - 1; i >= 0; i--)
                m = m << 8 | b[i];
            m = m << 8 | in_status;
        }
        in_cb(MIM_DATA, m, stamp);
    }
}

void CALLBACK __export __loadds in_tick(UINT id, UINT msg, DWORD user, DWORD a, DWORD b)
{
    DWORD now = timeGetTime();
    while (seq_p && *seq_p && now - seq_t >= *seq_p) {
        seq_t += *seq_p;
        if (in_started)
            in_bytes(seq_p + 2, seq_p[1], seq_t - in_t0);
        seq_p += 2 + seq_p[1];
    }
    if (seq_p && !*seq_p) {
        seq_p = 0;
        timeKillEvent(in_timer);
        in_timer = 0;
    }
}

DWORD FAR PASCAL __export midMessage(UINT dev, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
    switch (msg) {
    case MIDM_GETNUMDEVS:
        return 1;
    case MIDM_GETDEVCAPS: {
        MIDIINCAPS FAR *c = (MIDIINCAPS FAR *)caps_of(&p1, &p2);
        if (p2 < sizeof *c)
            return MMSYSERR_INVALPARAM;
        _fmemset(c, 0, sizeof *c);
        c->wMid = 1;
        c->wPid = 0x78;
        c->vDriverVersion = 0x100;
        copy(c->szPname, "W16MID input");
        return 0;
    }
    case MIDM_OPEN:
        if (in_open)
            return MMSYSERR_ALLOCATED;
        in_open = 1;
        in_od = *(MOPEN FAR *)p1;
        in_flags = p2;
        in_nq = 0;
        in_started = 0;
        *(DWORD FAR *)user = 0x4321L;
        in_cb(MIM_OPEN, 0, 0);
        return 0;
    case MIDM_CLOSE:
        if (in_nq)
            return MIDIERR_STILLPLAYING;
        if (in_timer)
            timeKillEvent(in_timer);
        in_timer = 0;
        seq_p = 0;
        in_open = 0;
        in_cb(MIM_CLOSE, 0, 0);
        return 0;
    case MIDM_PREPARE:
    case MIDM_UNPREPARE:
        return MMSYSERR_NOTSUPPORTED;
    case MIDM_ADDBUFFER: {
        MIDIHDR FAR *h = (MIDIHDR FAR *)p1;
        if (user != 0x4321L)
            return MMSYSERR_INVALHANDLE;
        if (h->dwFlags & MHDR_INQUEUE)
            return MIDIERR_STILLPLAYING;    /* as SB16SND: the driver sets INQUEUE itself */
        if (in_nq == NIB)
            return MMSYSERR_NOMEM;
        h->dwBytesRecorded = 0;
        h->dwFlags |= MHDR_INQUEUE;
        in_q[in_nq++] = h;
        return 0;
    }
    case MIDM_START:
        in_started = 1;
        in_t0 = timeGetTime();
        return 0;
    case MIDM_STOP:
        in_started = 0;
        if (in_nq && in_q[0]->dwBytesRecorded)
            in_give_back(sx_stamp);
        return 0;
    case MIDM_RESET:
        in_started = 0;
        while (in_nq)
            in_give_back(timeGetTime() - in_t0);
        return 0;
    case DRV_USER + 10:                 /* play sequence p1 */
        seq_p = p1 == 1 ? seq1 : p1 == 2 ? seq2 : p1 == 3 ? seq3 : 0;
        seq_t = timeGetTime();
        if (seq_p && !in_timer)
            in_timer = timeSetEvent(5, 1, in_tick, 0, TIME_PERIODIC);
        return seq_p && in_timer ? 0 : MMSYSERR_ERROR;
    }
    return msg >= 100 ? 0 : MMSYSERR_NOTSUPPORTED;
}

int FAR PASCAL LibMain(HINSTANCE hi, WORD ds, WORD heap, LPSTR cmd)
{
    return 1;
}
