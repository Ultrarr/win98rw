/* W16MID.DRV - a 16-bit MMSYSTEM installable driver in C (Open Watcom,
 * Win16 large model) for the native backend's MIDI output and mixer
 * (w32/winmm/drv16.c, docs/cleanroom/mmsystem-drivers.md): one MIDI
 * output device (modMessage) and one mixer (mxdMessage) with a speakers
 * line and a wave line, each with a volume and a mute control. No
 * hardware: the driver keeps what it was sent, and its own messages
 * (DRV_USER + n through midiOutMessage) give it back to SNDTEST.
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

#pragma pack(1)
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

static void copy(char FAR *d, const char *s)
{
    while ((*d++ = *s++) != 0)
        ;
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
    case MODM_GETNUMDEVS:
        return 1;
    case MODM_GETDEVCAPS: {
        MIDIOUTCAPS FAR *c = (MIDIOUTCAPS FAR *)p1;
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

int FAR PASCAL LibMain(HINSTANCE hi, WORD ds, WORD heap, LPSTR cmd)
{
    return 1;
}
