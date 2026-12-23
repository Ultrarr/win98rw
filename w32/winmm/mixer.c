/* The mixer API on the card's mixer chip (SB Pro and SB16): one
 * destination, the speakers (master volume), with four sources: wave
 * output, the FM synthesizer, CD audio and line in. Each line has a
 * volume and a mute control. Line ids: 0 the destination, 1-4 the
 * sources; control id = line * 2 + (0 volume, 1 mute) (our choice).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/ahead.h"

#define NLINES 5
static const struct {
    DWORD type, target;
    const char *shrt, *name;
} lines[NLINES] = {
    { MIXERLINE_COMPONENTTYPE_DST_SPEAKERS, MIXERLINE_TARGETTYPE_WAVEOUT, "Volume", "Volume Control" },
    { MIXERLINE_COMPONENTTYPE_SRC_WAVEOUT, MIXERLINE_TARGETTYPE_WAVEOUT, "Wave", "Wave" },
    { MIXERLINE_COMPONENTTYPE_SRC_SYNTHESIZER, MIXERLINE_TARGETTYPE_MIDIOUT, "Synth", "MIDI Synth" },
    { MIXERLINE_COMPONENTTYPE_SRC_COMPACTDISC, MIXERLINE_TARGETTYPE_UNDEFINED, "CD", "CD Audio" },
    { MIXERLINE_COMPONENTTYPE_SRC_LINE, MIXERLINE_TARGETTYPE_UNDEFINED, "Line", "Line In" },
};
static const HMIXER the_mixer = (HMIXER)0x4D584D58;

static u32 *vol_of(u32 line)
{
    u32 *v[NLINES] = { &card.vol_master, &card.vol_wave, &card.vol_midi, &card.vol_cd, &card.vol_line };
    return v[line];
}

static int have(void) { return card_probe() && card.mix_steps; }

/* the mixer a handle or id names (only ours) */
static int obj_ok(HMIXEROBJ h, DWORD flags)
{
    if (!have())
        return 0;
    switch (flags & 0xF0000000u) {
    case MIXER_OBJECTF_HMIXER:
        return (HMIXER)h == the_mixer;
    case MIXER_OBJECTF_MIXER:           /* the flags' 0: a handle does as well as an id on
                                         * Windows 98 (Age of Empires passes it so) */
        return (UINT_PTR)h == 0 || (HMIXER)h == the_mixer;
    case MIXER_OBJECTF_WAVEOUT:
    case MIXER_OBJECTF_MIDIOUT:
        return (UINT_PTR)h == 0;
    case MIXER_OBJECTF_HWAVEOUT:
    case MIXER_OBJECTF_HMIDIOUT:
        return h != NULL;
    }
    return 0;
}

EXPORT UINT WINAPI mixerGetNumDevs(void)
{
    CARD_AHEAD();
    return have() ? 1 : 0;
}

EXPORT MMRESULT WINAPI mixerGetDevCapsA(UINT_PTR id, LPMIXERCAPSA c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    if (!have() || (id && (HMIXER)id != the_mixer))
        return MMSYSERR_BADDEVICEID;
    MIXERCAPSA m;
    memset(&m, 0, sizeof m);
    m.wMid = card.mid;
    m.wPid = card.pid_mixer;
    m.vDriverVersion = 0x0400;
    snprintf_(m.szPname, sizeof m.szPname, "%s Mixer", card.name);
    m.cDestinations = 1;
    memcpy(c, &m, n < sizeof m ? n : sizeof m);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerGetDevCapsW(UINT_PTR id, LPMIXERCAPSW c, UINT n)
{
    MIXERCAPSA a;
    MMRESULT r = mixerGetDevCapsA(id, &a, sizeof a);
    if (r)
        return r;
    MIXERCAPSW w;
    w.wMid = a.wMid;
    w.wPid = a.wPid;
    w.vDriverVersion = a.vDriverVersion;
    wide_from(w.szPname, a.szPname, MAXPNAMELEN);
    w.fdwSupport = a.fdwSupport;
    w.cDestinations = a.cDestinations;
    memcpy(c, &w, n < sizeof w ? n : sizeof w);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerOpen(LPHMIXER ph, UINT id, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    CARD_AHEAD();
    if (ph)
        *ph = NULL;
    if (!obj_ok((HMIXEROBJ)(UINT_PTR)id, flags & 0xF0000000u ? flags : MIXER_OBJECTF_MIXER))
        return MMSYSERR_BADDEVICEID;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    *ph = the_mixer;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerClose(HMIXER h) { return h == the_mixer ? MMSYSERR_NOERROR : MMSYSERR_INVALHANDLE; }

EXPORT MMRESULT WINAPI mixerGetID(HMIXEROBJ h, PUINT id, DWORD flags)
{
    if (!obj_ok(h, flags))
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = 0;
    return MMSYSERR_NOERROR;
}

EXPORT DWORD WINAPI mixerMessage(HMIXER h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_NOTSUPPORTED; }

static void line_info(MIXERLINEA *l, u32 i)
{
    DWORD keep = l->cbStruct;
    memset(l, 0, sizeof *l);
    l->cbStruct = keep;
    l->dwDestination = 0;
    l->dwSource = i ? i - 1 : 0;
    l->dwLineID = i;
    l->fdwLine = MIXERLINE_LINEF_ACTIVE | (i ? MIXERLINE_LINEF_SOURCE : 0);
    l->dwComponentType = lines[i].type;
    l->cChannels = 2;
    l->cConnections = i ? 0 : NLINES - 1;
    l->cControls = 2;
    strncpy_(l->szShortName, lines[i].shrt, sizeof l->szShortName);
    strncpy_(l->szName, lines[i].name, sizeof l->szName);
    l->Target.dwType = lines[i].target;
    l->Target.wMid = card.mid;
    l->Target.vDriverVersion = 0x0400;
    if (lines[i].target != MIXERLINE_TARGETTYPE_UNDEFINED)
        snprintf_(l->Target.szPname, sizeof l->Target.szPname, "%s %s", card.name,
                  lines[i].target == MIXERLINE_TARGETTYPE_WAVEOUT ? "Wave Out" : "MIDI");
}

EXPORT MMRESULT WINAPI mixerGetLineInfoA(HMIXEROBJ h, LPMIXERLINEA l, DWORD flags)
{
    if (!obj_ok(h, flags))
        return MMSYSERR_INVALHANDLE;
    if (!l || l->cbStruct < sizeof *l)
        return MMSYSERR_INVALPARAM;
    u32 i = NLINES;
    switch (flags & MIXER_GETLINEINFOF_QUERYMASK) {
    case MIXER_GETLINEINFOF_DESTINATION:
        if (l->dwDestination != 0)
            return MIXERR_INVALLINE;
        i = 0;
        break;
    case MIXER_GETLINEINFOF_SOURCE:
        if (l->dwDestination != 0 || l->dwSource >= NLINES - 1)
            return MIXERR_INVALLINE;
        i = l->dwSource + 1;
        break;
    case MIXER_GETLINEINFOF_LINEID:
        i = l->dwLineID;
        break;
    case MIXER_GETLINEINFOF_COMPONENTTYPE:
        for (i = 0; i < NLINES && lines[i].type != l->dwComponentType; i++)
            ;
        break;
    case MIXER_GETLINEINFOF_TARGETTYPE:
        for (i = 0; i < NLINES && lines[i].target != l->Target.dwType; i++)
            ;
        break;
    default:
        return MMSYSERR_INVALFLAG;
    }
    if (i >= NLINES)
        return MIXERR_INVALLINE;
    line_info(l, i);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerGetLineInfoW(HMIXEROBJ h, LPMIXERLINEW l, DWORD flags)
{
    if (!l || l->cbStruct < sizeof *l)
        return MMSYSERR_INVALPARAM;
    MIXERLINEA a;
    memset(&a, 0, sizeof a);
    a.cbStruct = sizeof a;
    a.dwDestination = l->dwDestination;
    a.dwSource = l->dwSource;
    a.dwLineID = l->dwLineID;
    a.dwComponentType = l->dwComponentType;
    a.Target.dwType = l->Target.dwType;
    MMRESULT r = mixerGetLineInfoA(h, &a, flags);
    if (r)
        return r;
    l->dwDestination = a.dwDestination;
    l->dwSource = a.dwSource;
    l->dwLineID = a.dwLineID;
    l->fdwLine = a.fdwLine;
    l->dwUser = a.dwUser;
    l->dwComponentType = a.dwComponentType;
    l->cChannels = a.cChannels;
    l->cConnections = a.cConnections;
    l->cControls = a.cControls;
    wide_from(l->szShortName, a.szShortName, MIXER_SHORT_NAME_CHARS);
    wide_from(l->szName, a.szName, MIXER_LONG_NAME_CHARS);
    l->Target.dwType = a.Target.dwType;
    l->Target.dwDeviceID = a.Target.dwDeviceID;
    l->Target.wMid = a.Target.wMid;
    l->Target.wPid = a.Target.wPid;
    l->Target.vDriverVersion = a.Target.vDriverVersion;
    wide_from(l->Target.szPname, a.Target.szPname, MAXPNAMELEN);
    return MMSYSERR_NOERROR;
}

static void control(MIXERCONTROLA *c, u32 id)
{
    memset(c, 0, sizeof *c);
    c->cbStruct = sizeof *c;
    c->dwControlID = id;
    if (id & 1) {
        c->dwControlType = MIXERCONTROL_CONTROLTYPE_MUTE;
        strncpy_(c->szShortName, "Mute", sizeof c->szShortName);
        snprintf_(c->szName, sizeof c->szName, "%s Mute", lines[id / 2].shrt);
        c->Bounds.dwMinimum = 0;
        c->Bounds.dwMaximum = 1;
    } else {
        c->dwControlType = MIXERCONTROL_CONTROLTYPE_VOLUME;
        strncpy_(c->szShortName, "Volume", sizeof c->szShortName);
        snprintf_(c->szName, sizeof c->szName, "%s Volume", lines[id / 2].shrt);
        c->Bounds.dwMinimum = 0;
        c->Bounds.dwMaximum = 0xFFFF;
        c->Metrics.cSteps = card.mix_steps;
    }
}

static void control_w(MIXERCONTROLW *w, const MIXERCONTROLA *a)
{
    memset(w, 0, sizeof *w);
    w->cbStruct = sizeof *w;
    w->dwControlID = a->dwControlID;
    w->dwControlType = a->dwControlType;
    w->fdwControl = a->fdwControl;
    w->cMultipleItems = a->cMultipleItems;
    wide_from(w->szShortName, a->szShortName, MIXER_SHORT_NAME_CHARS);
    wide_from(w->szName, a->szName, MIXER_LONG_NAME_CHARS);
    memcpy(&w->Bounds, &a->Bounds, sizeof w->Bounds);
    memcpy(&w->Metrics, &a->Metrics, sizeof w->Metrics);
}

static MMRESULT line_controls(HMIXEROBJ h, MIXERLINECONTROLSA *lc, DWORD flags, int wide)
{
    if (!obj_ok(h, flags))
        return MMSYSERR_INVALHANDLE;
    if (!lc || lc->cbStruct < sizeof *lc || !lc->pamxctrl)
        return MMSYSERR_INVALPARAM;
    u32 first, n;
    switch (flags & MIXER_GETLINECONTROLSF_QUERYMASK) {
    case MIXER_GETLINECONTROLSF_ALL:
        if (lc->dwLineID >= NLINES)
            return MIXERR_INVALLINE;
        if (lc->cControls < 2)
            return MMSYSERR_INVALPARAM;
        first = lc->dwLineID * 2;
        n = 2;
        break;
    case MIXER_GETLINECONTROLSF_ONEBYID:
        if (lc->dwControlID >= NLINES * 2)
            return MIXERR_INVALCONTROL;
        first = lc->dwControlID;
        n = 1;
        lc->dwLineID = first / 2;
        break;
    case MIXER_GETLINECONTROLSF_ONEBYTYPE:
        if (lc->dwLineID >= NLINES)
            return MIXERR_INVALLINE;
        if (lc->dwControlType == MIXERCONTROL_CONTROLTYPE_VOLUME)
            first = lc->dwLineID * 2;
        else if (lc->dwControlType == MIXERCONTROL_CONTROLTYPE_MUTE)
            first = lc->dwLineID * 2 + 1;
        else
            return MIXERR_INVALCONTROL;
        n = 1;
        break;
    default:
        return MMSYSERR_INVALFLAG;
    }
    u8 *out = (u8 *)lc->pamxctrl;
    for (u32 i = 0; i < n; i++, out += lc->cbmxctrl) {
        MIXERCONTROLA a;
        control(&a, first + i);
        if (wide) {
            MIXERCONTROLW w;
            control_w(&w, &a);
            memcpy(out, &w, lc->cbmxctrl < sizeof w ? lc->cbmxctrl : sizeof w);
        } else {
            memcpy(out, &a, lc->cbmxctrl < sizeof a ? lc->cbmxctrl : sizeof a);
        }
    }
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerGetLineControlsA(HMIXEROBJ h, LPMIXERLINECONTROLSA lc, DWORD flags)
{
    return line_controls(h, lc, flags, 0);
}

EXPORT MMRESULT WINAPI mixerGetLineControlsW(HMIXEROBJ h, LPMIXERLINECONTROLSW lc, DWORD flags)
{
    return line_controls(h, (MIXERLINECONTROLSA *)lc, flags, 1);
}

static MMRESULT details(HMIXEROBJ h, LPMIXERCONTROLDETAILS d, DWORD flags, int set)
{
    if (!obj_ok(h, flags))
        return MMSYSERR_INVALHANDLE;
    if (!d || d->cbStruct < sizeof *d || !d->paDetails)
        return MMSYSERR_INVALPARAM;
    if ((flags & MIXER_GETCONTROLDETAILSF_QUERYMASK) != MIXER_GETCONTROLDETAILSF_VALUE)
        return MMSYSERR_NOTSUPPORTED;
    u32 id = d->dwControlID;
    if (id >= NLINES * 2)
        return MIXERR_INVALCONTROL;
    u32 ch = d->cChannels == 2 ? 2 : 1, line = id / 2;
    DWORD *v = (DWORD *)d->paDetails;   /* UNSIGNED and BOOLEAN are one DWORD each */
    if (d->cbDetails < sizeof(DWORD))
        return MMSYSERR_INVALPARAM;
    u32 step = d->cbDetails / sizeof(DWORD);
    if (id & 1) {
        if (set) {
            card.mute = (u8)(v[0] ? card.mute | 1u << line : card.mute & ~(1u << line));
            card_mixer_apply();
        } else {
            for (u32 c = 0; c < ch; c++)
                v[c * step] = card.mute >> line & 1;
        }
        return MMSYSERR_NOERROR;
    }
    u32 *vol = vol_of(line);
    if (set) {
        u32 l = v[0] & 0xFFFF, r = ch == 2 ? v[step] & 0xFFFF : l;
        *vol = l | r << 16;
        card_mixer_apply();
    } else {
        v[0] = *vol & 0xFFFF;
        if (ch == 2)
            v[step] = *vol >> 16;
    }
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI mixerGetControlDetailsA(HMIXEROBJ h, LPMIXERCONTROLDETAILS d, DWORD f) { return details(h, d, f, 0); }
EXPORT MMRESULT WINAPI mixerGetControlDetailsW(HMIXEROBJ h, LPMIXERCONTROLDETAILS d, DWORD f) { return details(h, d, f, 0); }
EXPORT MMRESULT WINAPI mixerSetControlDetails(HMIXEROBJ h, LPMIXERCONTROLDETAILS d, DWORD f) { return details(h, d, f, 1); }

/* ---------------------------------------------------------------- aux */

/* The auxiliary audio devices of the card's mixer, as Windows 98's sound
 * card drivers offer them: 0 the CD's audio input (what games turn up or
 * down for their CD music), 1 line in. Their volumes are the mixer's CD
 * and line volumes (0xRRRRLLLL). */
#define NAUX 2
#ifndef AUXDM_GETNUMDEVS
#define AUXDM_GETNUMDEVS 3     /* the driver messages (mmddk.h) */
#define AUXDM_GETDEVCAPS 4
#define AUXDM_GETVOLUME 5
#define AUXDM_SETVOLUME 6
#endif

EXPORT UINT WINAPI auxGetNumDevs(void)
{
    CARD_AHEAD();
    return have() ? NAUX : 0;
}

EXPORT MMRESULT WINAPI auxGetDevCapsA(UINT_PTR d, LPAUXCAPSA c, UINT n)
{
    if (!c)
        return MMSYSERR_INVALPARAM;
    if (d == (UINT_PTR)-1)
        d = 0;                      /* AUX_MAPPER: the first device */
    if (!have() || d >= NAUX)
        return MMSYSERR_BADDEVICEID;
    AUXCAPSA a;
    memset(&a, 0, sizeof a);
    a.wMid = card.mid;
    a.wPid = card.pid_mixer;
    a.vDriverVersion = 0x0400;
    snprintf_(a.szPname, sizeof a.szPname, d ? "%s Line In" : "%s CD Audio", card.name);
    a.wTechnology = d ? AUXCAPS_AUXIN : AUXCAPS_CDAUDIO;
    a.dwSupport = AUXCAPS_VOLUME | AUXCAPS_LRVOLUME;
    memcpy(c, &a, n < sizeof a ? n : sizeof a);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI auxGetDevCapsW(UINT_PTR d, LPAUXCAPSW c, UINT n)
{
    AUXCAPSA a;
    MMRESULT r = auxGetDevCapsA(d, &a, sizeof a);
    if (r)
        return r;
    if (!c)
        return MMSYSERR_INVALPARAM;
    AUXCAPSW w;
    memset(&w, 0, sizeof w);
    w.wMid = a.wMid;
    w.wPid = a.wPid;
    w.vDriverVersion = a.vDriverVersion;
    wide_from(w.szPname, a.szPname, MAXPNAMELEN);
    w.wTechnology = a.wTechnology;
    w.dwSupport = a.dwSupport;
    memcpy(c, &w, n < sizeof w ? n : sizeof w);
    return MMSYSERR_NOERROR;
}

static u32 *aux_vol(UINT d)
{
    return !have() || d >= NAUX ? NULL : d ? &card.vol_line : &card.vol_cd;
}

EXPORT MMRESULT WINAPI auxGetVolume(UINT d, LPDWORD v)
{
    u32 *p = aux_vol(d);
    if (!p)
        return MMSYSERR_BADDEVICEID;
    if (!v)
        return MMSYSERR_INVALPARAM;
    *v = *p;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI auxSetVolume(UINT d, DWORD v)
{
    u32 *p = aux_vol(d);
    if (!p)
        return MMSYSERR_BADDEVICEID;
    *p = v;
    card_mixer_apply();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI auxOutMessage(UINT d, UINT m, DWORD_PTR a, DWORD_PTR b)
{
    switch (m) {
    case AUXDM_GETNUMDEVS: return auxGetNumDevs();
    case AUXDM_GETDEVCAPS: return auxGetDevCapsA(d, (LPAUXCAPSA)a, (UINT)b);
    case AUXDM_GETVOLUME: return auxGetVolume(d, (LPDWORD)a);
    case AUXDM_SETVOLUME: return auxSetVolume(d, (DWORD)a);
    }
    return aux_vol(d) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_BADDEVICEID;
}
