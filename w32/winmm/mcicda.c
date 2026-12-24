/* MCI device "cdaudio", built into WINMM: Red Book audio of a CD-ROM
 * drive. The table of contents, the plays and the position are MSCDEX's
 * device requests (INT 2Fh AX=1510h, KERNEL32's W98RW_CdRequest), so they
 * work with whatever runs the drive: the kernel (kernel/mscdex.c) or Windows
 * drivers with CDFS.VXD, whose requests go through IOS.
 * A play the drive refuses (a data track, or no audio at all, like
 * QEMU's drive) is a silent play: it takes its time, the position moves
 * and the notification comes at its end, so a program that waits for
 * the end of a track behaves as with a disc it cannot hear.
 *
 * Times are frames of 1/75 s from the start of the disc, with the
 * two-second lead-in of the Red Book: track 1 starts at 00:02:00. The
 * time formats are milliseconds, MSF (the default) and TMSF, packed as
 * MCI_MAKE_MSF and MCI_MAKE_TMSF; in command strings mm:ss:ff and
 * tt:mm:ss:ff. The answers for lengths, a paused play, a missing disc and
 * the disc's identity are Windows 98 SE's (tools/cdswap).
 * Written from the MCI command reference of the Windows SDK (the
 * cdaudio commands and their flags) and MSCDEX's device requests.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "mci.h"

#define MAX_CDA 4
#define LEAD_IN 150                     /* frames before track 1 */
#define MAX_TRACKS 99
#define TOC_MS 1000                     /* a table of contents this old is read again */

static struct cda {
    MCIDEVICEID id;                     /* 0: free */
    DWORD pid;
    char alias[64];
    char drive;                         /* 'D' */
    u8 share;                           /* opened with MCI_OPEN_SHAREABLE */
    DWORD fmt;                          /* MCI_FORMAT_MSF, _TMSF, _MILLISECONDS */
    DWORD mode;                         /* MCI_MODE_STOP, _PLAY, _OPEN */
    u32 pos;                            /* frames: where a play starts or stood still */
    /* the table of contents */
    u32 ntr;                            /* tracks, 0: no disc */
    u32 start[MAX_TRACKS + 1];          /* frames; start[ntr] is the lead-out */
    u8 data[MAX_TRACKS];                /* a data track */
    u32 toc_at;                         /* GetTickCount when read */
    u32 disc, identity;                 /* tells discs apart, and MCI's "identity" */
    /* a play */
    u32 to;                             /* frames: its end */
    u32 t0;                             /* GetTickCount at pos (silent plays) */
    u8 real;                            /* the drive plays it */
    u8 owed;                            /* a notification is owed to wnd */
    HWND wnd;
    UINT timer;
    u32 gen;
} cd[MAX_CDA];

static struct cda *cda_of(MCIDEVICEID id)
{
    for (int i = 0; id && i < MAX_CDA; i++)
        if (cd[i].id == id && cd[i].pid == me())
            return &cd[i];
    return NULL;
}

int mcicda_owns(MCIDEVICEID id) { return cda_of(id) != NULL; }

MCIDEVICEID mcicda_by_name(const char *n)
{
    for (int i = 0; i < MAX_CDA; i++)
        if (cd[i].id && cd[i].pid == me() && !stricmp_(cd[i].alias, n))
            return cd[i].id;
    return 0;
}

PROCESS_END void mcicda_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_CDA; i++)
        if (cd[i].pid == pid)
            mci_id_free(cd[i].id), cd[i].id = 0;
}

/* a device request to the drive: MSCDEX's status word, 8000h and an error
 * code when it fails, 200h while the drive plays */
#define RQ_FAILED 0x8000
#define RQ_BUSY 0x0200
static u32 request(const struct cda *c, BYTE *req, DWORD len, BYTE *ctl, DWORD clen)
{
    static DWORD (WINAPI *fn)(DWORD, BYTE *, DWORD, BYTE *, DWORD);
    if (!fn)
        fn = (void *)kernel32("W98RW_CdRequest");
    return fn ? fn((DWORD)(c->drive - 'A'), req, len, ctl, clen) : RQ_FAILED;
}

static u32 ioctl(const struct cda *c, u8 cmd, BYTE *ctl, DWORD clen)
{
    BYTE r[26] = { 0, 0, cmd };         /* 3 input, 12 output */
    return request(c, r, sizeof r, ctl, clen);
}

static void drive_simple(const struct cda *c, u8 cmd)
{
    BYTE r[13] = { 0, 0, cmd };
    request(c, r, sizeof r, NULL, 0);
}

/* an address of MSCDEX's: frame, second, minute */
static u32 red_book(const BYTE *p) { return ((u32)p[2] * 60 + p[1]) * 75 + p[0]; }

/* The table of contents: IOCTL input 10 gives the first and the last track
 * and the lead-out, 11 a track's start and kind. */
static void toc(struct cda *c)
{
    u32 now = GetTickCount();
    if (c->toc_at && now - c->toc_at < TOC_MS)
        return;
    c->toc_at = now ? now : 1;
    BYTE d[7] = { 10 };
    if (ioctl(c, 3, d, sizeof d) & RQ_FAILED || !d[1] || d[2] < d[1] || d[2] > MAX_TRACKS) {
        c->ntr = 0;                     /* no disc */
        c->disc = 0;
        return;
    }
    u32 n = 0, end = red_book(d + 3), sum = 0;
    for (u32 t = d[1]; t <= d[2]; t++) {
        BYTE k[7] = { 11, (BYTE)t };
        if (ioctl(c, 3, k, sizeof k) & RQ_FAILED)
            break;
        c->start[n] = red_book(k + 2);
        c->data[n++] = (k[6] & 0x40) != 0;
        sum += (u32)k[4] << 16 | (u32)k[3] << 8 | k[2];
    }
    c->start[n] = end;
    c->ntr = n;
    /* the disc's identity: the starts added up, and for one or two tracks
     * its length in frames too (SE, also the serial number of the volume) */
    c->identity = n < 3 && n ? sum + end - c->start[0] : sum;
    if (n && c->disc != (sum ^ (end << 8)) && c->mode != MCI_MODE_PLAY)
        c->pos = c->start[0];           /* another disc: from its start */
    c->disc = sum ^ (end << 8);
}

static u32 ntracks(struct cda *c) { toc(c); return c->ntr; }

/* the track at frame f, 1-based */
static u32 track_at(struct cda *c, u32 f)
{
    u32 t = 1;
    while (t < c->ntr && f >= c->start[t])
        t++;
    return t;
}

/* a time in the device's format to frames from the start of the disc,
 * ~0u when it is not on the disc */
static u32 to_frames(struct cda *c, DWORD v)
{
    u32 f;
    if (!ntracks(c))
        return ~0u;
    switch (c->fmt) {
    case MCI_FORMAT_MILLISECONDS:
        f = (u32)((u64)v * 75 / 1000);
        break;
    case MCI_FORMAT_TMSF:
        if (MCI_TMSF_TRACK(v) < 1 || MCI_TMSF_TRACK(v) > c->ntr)
            return ~0u;
        f = c->start[MCI_TMSF_TRACK(v) - 1] + (MCI_TMSF_MINUTE(v) * 60 + MCI_TMSF_SECOND(v)) * 75 + MCI_TMSF_FRAME(v);
        break;
    default:
        if (MCI_MSF_FRAME(v) >= 75)
            return ~0u;
        f = (MCI_MSF_MINUTE(v) * 60 + MCI_MSF_SECOND(v)) * 75 + MCI_MSF_FRAME(v);
        break;
    }
    /* SE refuses the frame after the last one, the end in the table of
     * contents, too */
    return f < c->start[c->ntr] ? f : ~0u;
}

/* frames to the format: a point on the disc, or (span) a length */
static DWORD from_frames(struct cda *c, u32 f, int span)
{
    switch (c->fmt) {
    case MCI_FORMAT_MILLISECONDS:
        return (DWORD)((u64)f * 1000 / 75);
    case MCI_FORMAT_TMSF:
        if (!span) {
            u32 t = track_at(c, f), r = f > c->start[t - 1] ? f - c->start[t - 1] : 0;
            return MCI_MAKE_TMSF(t, r / 4500, r / 75 % 60, r % 75);
        }
        /* a length in TMSF is in MSF */
        __attribute__((fallthrough));
    default:
        return MCI_MAKE_MSF(f / 4500, f / 75 % 60, f % 75);
    }
}

static void post(HWND w, UINT flag, MCIDEVICEID id)
{
    static BOOL (WINAPI *pm)(HWND, UINT, WPARAM, LPARAM);
    if (!pm)
        pm = (void *)user32("PostMessageA");
    if (pm && w)
        pm(w, MM_MCINOTIFY, flag, id);
}

static MCIERROR done(struct cda *c, DWORD f, DWORD_PTR p)
{
    if (f & MCI_NOTIFY && p)
        post((HWND)((MCI_GENERIC_PARMS *)p)->dwCallback, MCI_NOTIFY_SUCCESSFUL, c->id);
    return 0;
}

/* ---------------------------------------------------------------- plays */

/* where the play is now (frames), and whether it is over */
static u32 play_pos(struct cda *c, int *over)
{
    *over = 0;
    if (c->mode != MCI_MODE_PLAY)
        return c->pos;
    if (c->real) {
        BYTE q[11] = { 12 };            /* the Q channel: minute, second and frame on the disc last */
        u32 st = ioctl(c, 3, q, sizeof q);
        if (!(st & RQ_FAILED)) {
            if (st & RQ_BUSY)
                return ((u32)q[8] * 60 + q[9]) * 75 + q[10];
            *over = 1;
            return c->to;
        }
    }
    u32 f = c->pos + (GetTickCount() - c->t0) * 75 / 1000;
    if (f >= c->to) {
        *over = 1;
        return c->to;
    }
    return f;
}

/* the play ended by itself: the device stops, the notification goes */
static void ended(struct cda *c)
{
    c->pos = c->to;
    c->mode = MCI_MODE_STOP;
    if (c->timer)
        timeKillEvent(c->timer), c->timer = 0;
    if (c->owed)
        c->owed = 0, post(c->wnd, MCI_NOTIFY_SUCCESSFUL, c->id);
}

/* a look at the device: a play that is over ends now */
static void check(struct cda *c)
{
    int over;
    play_pos(c, &over);
    if (over)
        ended(c);
}

static void CALLBACK play_timer(UINT tid, UINT msg, DWORD_PTR user, DWORD_PTR a, DWORD_PTR b)
{
    struct cda *c = &cd[user >> 16];
    if (c->id && (user & 0xFFFF) == (c->gen & 0xFFFF) && c->timer == tid) {
        c->timer = 0;
        int over;
        play_pos(c, &over);
        if (over || !c->real)
            ended(c);
        else                        /* the drive is still at it: look again soon */
            c->timer = timeSetEvent(250, 0, play_timer, user, TIME_ONESHOT);
    }
}

static void arm(struct cda *c, u32 frames)
{
    if (c->timer)
        timeKillEvent(c->timer), c->timer = 0;
    u32 ms = frames * 1000 / 75;
    c->timer = timeSetEvent(ms < 1 ? 1 : ms > 1000000 ? 1000000 : ms, 0, play_timer,
                            (DWORD_PTR)((c - cd) << 16 | (c->gen & 0xFFFF)), TIME_ONESHOT);
}

/* the owed notification of a play that will not end by itself */
static void abort_owed(struct cda *c, UINT how)
{
    if (c->owed)
        c->owed = 0, post(c->wnd, how, c->id);
}

/* stop and pause are the same for the program; a paused drive goes on
 * from where it was, a stopped one (the request twice) forgets the play */
static void halt(struct cda *c, int pause)
{
    int over;
    u32 f = play_pos(c, &over);
    if (c->mode == MCI_MODE_PLAY && c->real) {
        drive_simple(c, 133);
        if (!pause)
            drive_simple(c, 133);
    }
    if (c->timer)
        timeKillEvent(c->timer), c->timer = 0;
    c->gen++;
    c->pos = f;
    c->mode = MCI_MODE_STOP;
}

static MCIERROR start(struct cda *c, u32 from, u32 to)
{
    c->gen++;
    c->pos = from;
    c->to = to;
    c->t0 = GetTickCount();
    c->mode = MCI_MODE_PLAY;
    /* play audio: the first block and how many, both from 00:02:00. The
     * drive gets the last frame to play, one before "to" (SE sends
     * 34:21:10 for a play up to 34:21:11: CDAPROBE, docs/testing/sound.md) */
    BYTE r[22] = { 0, 0, 132 };
    u32 at = from > LEAD_IN ? from - LEAD_IN : 0, n = to - from;
    memcpy(r + 14, &at, 4);
    memcpy(r + 18, &n, 4);
    c->real = from < to && !c->data[track_at(c, from) - 1] && !(request(c, r, sizeof r, NULL, 0) & RQ_FAILED);
    if (from >= to)
        ended(c);
    else
        arm(c, to - from);
    return 0;
}

/* ------------------------------------------------------------- commands */

static char first_cd(void)
{
    for (char d = 'C'; d <= 'Z'; d++) {
        char root[4] = { d, ':', '\\', 0 };
        if (GetDriveTypeA(root) == DRIVE_CDROM)
            return d;
    }
    return 0;
}

MCIERROR mcicda_open(DWORD f, MCI_OPEN_PARMSA *o)
{
    char d = 0;
    if (f & MCI_OPEN_ELEMENT && o->lpstrElementName && o->lpstrElementName[0]) {
        /* the drive: "E:" or "E" */
        char e = o->lpstrElementName[0];
        d = (char)(e >= 'a' && e <= 'z' ? e - 32 : e);
        char root[4] = { d, ':', '\\', 0 };
        if (d < 'A' || d > 'Z' || GetDriveTypeA(root) != DRIVE_CDROM)
            return MCIERR_INVALID_FILE;
    } else {
        d = first_cd();
    }
    if (!d)
        return MCIERR_HARDWARE;
    if (f & MCI_OPEN_ALIAS && o->lpstrAlias && mcicda_by_name(o->lpstrAlias))
        return MCIERR_DUPLICATE_ALIAS;
    /* one open of a drive at a time, in any process, unless every open
     * says shareable (SE: MCIERR_MUST_USE_SHAREABLE, MCIPROBE) */
    for (int i = 0; i < MAX_CDA; i++)
        if (cd[i].id && cd[i].drive == d && (!cd[i].share || !(f & MCI_OPEN_SHAREABLE)))
            return MCIERR_MUST_USE_SHAREABLE;
    struct cda *c = NULL;
    for (int i = 0; i < MAX_CDA && !c; i++)
        if (!cd[i].id)
            c = &cd[i];
    if (!c)
        return MCIERR_OUT_OF_MEMORY;
    if (c->timer)
        timeKillEvent(c->timer);
    u32 gen = c->gen;
    memset(c, 0, sizeof *c);
    c->gen = gen + 1;
    c->pid = me();
    c->drive = d;
    c->fmt = MCI_FORMAT_MSF;
    c->mode = MCI_MODE_STOP;
    toc(c);
    c->pos = c->start[0];
    strncpy_(c->alias, f & MCI_OPEN_ALIAS && o->lpstrAlias ? o->lpstrAlias : "cdaudio", sizeof c->alias);
    c->share = (u8)!!(f & MCI_OPEN_SHAREABLE);
    c->id = mci_id_new();
    if (!c->id)
        return MCIERR_OUT_OF_MEMORY;
    o->wDeviceID = c->id;
    return done(c, f, (DWORD_PTR)o);
}

static void close_dev(struct cda *c)
{
    halt(c, 0);
    abort_owed(c, MCI_NOTIFY_ABORTED);
    mci_id_free(c->id);
    c->id = 0;
}

void mcicda_close_all(void)
{
    for (int i = 0; i < MAX_CDA; i++)
        if (cd[i].id && cd[i].pid == me())
            close_dev(&cd[i]);
}

MCIERROR mcicda_cmd(MCIDEVICEID id, UINT m, DWORD f, DWORD_PTR p)
{
    struct cda *c = cda_of(id);
    if (!c)
        return MCIERR_INVALID_DEVICE_ID;
    if (f & MCI_NOTIFY && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (m != MCI_CLOSE)
        check(c);
    switch (m) {
    case MCI_CLOSE:
        close_dev(c);
        if (f & MCI_NOTIFY)
            post((HWND)((MCI_GENERIC_PARMS *)p)->dwCallback, MCI_NOTIFY_SUCCESSFUL, id);
        return 0;
    case MCI_PLAY: {
        const MCI_PLAY_PARMS *pp = (const MCI_PLAY_PARMS *)p;
        if (!ntracks(c))
            return MCIERR_HARDWARE;
        if (f & (MCI_FROM | MCI_TO) && !pp)
            return MCIERR_NULL_PARAMETER_BLOCK;
        int over;
        u32 here = play_pos(c, &over);
        u32 from = f & MCI_FROM ? to_frames(c, pp->dwFrom) : here;
        u32 to = f & MCI_TO ? to_frames(c, pp->dwTo) : c->start[c->ntr];
        if (from == ~0u || to == ~0u || to < from)
            return MCIERR_OUTOFRANGE;
        halt(c, 0);
        abort_owed(c, MCI_NOTIFY_SUPERSEDED);
        if (f & MCI_NOTIFY)
            c->owed = 1, c->wnd = (HWND)pp->dwCallback;
        return start(c, from, to);
    }
    case MCI_STOP:
    case MCI_PAUSE:
        halt(c, m == MCI_PAUSE);
        if (m == MCI_STOP)
            abort_owed(c, MCI_NOTIFY_ABORTED);
        return done(c, f, p);
    case MCI_SEEK: {
        const MCI_SEEK_PARMS *sp = (const MCI_SEEK_PARMS *)p;
        if (!ntracks(c))
            return MCIERR_HARDWARE;
        u32 t;
        if (f & MCI_SEEK_TO_START)
            t = c->start[0];
        else if (f & MCI_SEEK_TO_END)
            t = c->start[c->ntr];
        else if (f & MCI_TO && sp) {
            t = to_frames(c, sp->dwTo);
            if (t == ~0u)
                return MCIERR_OUTOFRANGE;
        } else
            return MCIERR_MISSING_PARAMETER;
        halt(c, 0);
        abort_owed(c, MCI_NOTIFY_ABORTED);
        c->pos = t;
        return done(c, f, p);
    }
    case MCI_SET: {
        const MCI_SET_PARMS *sp = (const MCI_SET_PARMS *)p;
        if (f & MCI_SET_TIME_FORMAT) {
            if (!sp)
                return MCIERR_NULL_PARAMETER_BLOCK;
            if (sp->dwTimeFormat != MCI_FORMAT_MILLISECONDS && sp->dwTimeFormat != MCI_FORMAT_MSF &&
                sp->dwTimeFormat != MCI_FORMAT_TMSF)
                return MCIERR_BAD_TIME_FORMAT;
            c->fmt = sp->dwTimeFormat;
        }
        /* the door is the drive's; the audio channels: done */
        if (f & MCI_SET_DOOR_OPEN) {
            BYTE eject[1] = { 0 };
            halt(c, 0);
            abort_owed(c, MCI_NOTIFY_ABORTED);
            ioctl(c, 12, eject, sizeof eject);
            c->toc_at = 0;
        }
        if (f & MCI_SET_DOOR_CLOSED) {
            BYTE close[1] = { 5 };
            ioctl(c, 12, close, sizeof close);
            c->toc_at = 0;
        }
        return done(c, f, p);
    }
    case MCI_STATUS: {
        MCI_STATUS_PARMS *sp = (MCI_STATUS_PARMS *)p;
        if (!sp)
            return MCIERR_NULL_PARAMETER_BLOCK;
        if (!(f & MCI_STATUS_ITEM))
            return MCIERR_MISSING_PARAMETER;
        u32 nt = ntracks(c);
        if (f & MCI_TRACK && (sp->dwTrack < 1 || sp->dwTrack > nt))
            return MCIERR_OUTOFRANGE;
        u32 tr = f & MCI_TRACK ? sp->dwTrack : 0;
        int over;
        switch (sp->dwItem) {
        case MCI_STATUS_LENGTH:
            if (!nt)
                return MCIERR_HARDWARE;
            /* the disc and its last track end a frame before the lead-out, as on SE */
            sp->dwReturn = from_frames(c, (tr ? c->start[tr] - c->start[tr - 1] : c->start[nt] - c->start[0]) -
                                          (!tr || tr == nt), 1);
            break;
        case MCI_STATUS_POSITION:
            if (!nt)
                return MCIERR_HARDWARE;
            sp->dwReturn = from_frames(c, tr ? c->start[tr - 1] : f & MCI_STATUS_START ? c->start[0] : play_pos(c, &over), 0);
            break;
        case MCI_STATUS_NUMBER_OF_TRACKS:
            if (!nt)
                return MCIERR_HARDWARE;
            sp->dwReturn = nt;
            break;
        case MCI_STATUS_CURRENT_TRACK: sp->dwReturn = nt ? track_at(c, play_pos(c, &over)) : 1; break;
        case MCI_STATUS_MODE: sp->dwReturn = nt ? c->mode : MCI_MODE_OPEN; break;
        case MCI_STATUS_MEDIA_PRESENT: sp->dwReturn = nt != 0; break;
        case MCI_STATUS_READY: sp->dwReturn = nt != 0; break;
        case MCI_STATUS_TIME_FORMAT: sp->dwReturn = c->fmt; break;
        case MCI_CDA_STATUS_TYPE_TRACK:
            if (!tr)
                return MCIERR_MISSING_PARAMETER;
            sp->dwReturn = c->data[tr - 1] ? MCI_CDA_TRACK_OTHER : MCI_CDA_TRACK_AUDIO;
            break;
        default:
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        return done(c, f, p);
    }
    case MCI_GETDEVCAPS: {
        MCI_GETDEVCAPS_PARMS *gp = (MCI_GETDEVCAPS_PARMS *)p;
        if (!gp)
            return MCIERR_NULL_PARAMETER_BLOCK;
        switch (gp->dwItem) {
        case MCI_GETDEVCAPS_DEVICE_TYPE: gp->dwReturn = MCI_DEVTYPE_CD_AUDIO; break;
        case MCI_GETDEVCAPS_HAS_AUDIO:
        case MCI_GETDEVCAPS_CAN_PLAY:
        case MCI_GETDEVCAPS_CAN_EJECT: gp->dwReturn = TRUE; break;
        case MCI_GETDEVCAPS_USES_FILES:
        case MCI_GETDEVCAPS_COMPOUND_DEVICE:
        case MCI_GETDEVCAPS_CAN_RECORD:
        case MCI_GETDEVCAPS_HAS_VIDEO:
        case MCI_GETDEVCAPS_CAN_SAVE: gp->dwReturn = FALSE; break;
        default: return MCIERR_UNSUPPORTED_FUNCTION;
        }
        return done(c, f, p);
    }
    case MCI_INFO: {
        MCI_INFO_PARMSA *ip = (MCI_INFO_PARMSA *)p;
        if (!ip || !ip->lpstrReturn)
            return MCIERR_NULL_PARAMETER_BLOCK;
        if (f & MCI_INFO_PRODUCT)
            strncpy_(ip->lpstrReturn, "win98rw CD audio", ip->dwRetSize);
        else if (f & MCI_INFO_MEDIA_IDENTITY) {
            if (!ntracks(c))
                return MCIERR_HARDWARE;
            snprintf_(ip->lpstrReturn, ip->dwRetSize, "%u", c->identity);
        }
        else
            return MCIERR_MISSING_PARAMETER;
        return done(c, f, p);
    }
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

/* ------------------------------------------------- the command strings */

static int eq(const char *a, const char *b) { return !stricmp_(a, b); }

/* a number, or a time with colons: tt:mm:ss:ff in TMSF, mm:ss:ff in MSF */
static int time_arg(struct cda *c, const char *s, DWORD *v)
{
    u32 part[4] = { 0 }, n = 0;
    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s == ':') {
            if (++n > 3)
                return 0;
        } else if (*s >= '0' && *s <= '9')
            part[n] = part[n] * 10 + (u32)(*s - '0');
        else
            return 0;
    }
    if (!n)
        *v = c->fmt == MCI_FORMAT_TMSF ? MCI_MAKE_TMSF(part[0], 0, 0, 0)
           : c->fmt == MCI_FORMAT_MSF ? MCI_MAKE_MSF(part[0], 0, 0) : part[0];
    else if (c->fmt == MCI_FORMAT_TMSF)
        *v = MCI_MAKE_TMSF(part[0], part[1], part[2], part[3]);
    else
        *v = MCI_MAKE_MSF(part[0], part[1], part[2]);
    return 1;
}

static void put_time(struct cda *c, DWORD v, int span, char *out, u32 on)
{
    if (c->fmt == MCI_FORMAT_MILLISECONDS)
        snprintf_(out, on, "%u", (u32)v);
    else if (c->fmt == MCI_FORMAT_TMSF && !span)
        snprintf_(out, on, "%02u:%02u:%02u:%02u", MCI_TMSF_TRACK(v), MCI_TMSF_MINUTE(v), MCI_TMSF_SECOND(v),
                  MCI_TMSF_FRAME(v));
    else
        snprintf_(out, on, "%02u:%02u:%02u", MCI_MSF_MINUTE(v), MCI_MSF_SECOND(v), MCI_MSF_FRAME(v));
}

static const char *fmt_name(DWORD f)
{
    return f == MCI_FORMAT_MILLISECONDS ? "milliseconds" : f == MCI_FORMAT_TMSF ? "tmsf" : "msf";
}

/* t[0] the command, t[1] the device, "wait" and "notify" already in f */
MCIERROR mcicda_string(MCIDEVICEID id, char **t, u32 n, DWORD f, char *out, u32 on, HWND cbw)
{
    struct cda *c = cda_of(id);
    if (!c)
        return MCIERR_INVALID_DEVICE_ID;
    const char *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
    MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
    if (eq(t[0], "close"))
        return mcicda_cmd(id, MCI_CLOSE, f, (DWORD_PTR)&g);
    if (eq(t[0], "stop") || eq(t[0], "pause") || eq(t[0], "resume"))
        return mcicda_cmd(id, eq(t[0], "stop") ? MCI_STOP : eq(t[0], "pause") ? MCI_PAUSE : MCI_RESUME, f, (DWORD_PTR)&g);
    if (eq(t[0], "play")) {
        MCI_PLAY_PARMS pp = { (DWORD_PTR)cbw, 0, 0 };
        for (u32 i = 2; i + 1 < n; i++) {
            if (eq(t[i], "from") && time_arg(c, t[i + 1], &pp.dwFrom))
                f |= MCI_FROM, i++;
            else if (eq(t[i], "to") && time_arg(c, t[i + 1], &pp.dwTo))
                f |= MCI_TO, i++;
        }
        return mcicda_cmd(id, MCI_PLAY, f, (DWORD_PTR)&pp);
    }
    if (eq(t[0], "seek")) {
        MCI_SEEK_PARMS sp = { (DWORD_PTR)cbw, 0 };
        if (eq(a, "to") && eq(b, "start"))
            f |= MCI_SEEK_TO_START;
        else if (eq(a, "to") && eq(b, "end"))
            f |= MCI_SEEK_TO_END;
        else if (eq(a, "to") && time_arg(c, b, &sp.dwTo))
            f |= MCI_TO;
        return mcicda_cmd(id, MCI_SEEK, f, (DWORD_PTR)&sp);
    }
    if (eq(t[0], "set")) {
        MCI_SET_PARMS sp = { (DWORD_PTR)cbw, 0, 0 };
        if (eq(a, "time") && eq(b, "format") && n > 4) {
            f |= MCI_SET_TIME_FORMAT;
            const char *w = t[4];
            sp.dwTimeFormat = eq(w, "ms") || eq(w, "milliseconds") ? MCI_FORMAT_MILLISECONDS
                            : eq(w, "msf") ? MCI_FORMAT_MSF : eq(w, "tmsf") ? MCI_FORMAT_TMSF : ~0u;
            if (sp.dwTimeFormat == ~0u)
                return MCIERR_BAD_TIME_FORMAT;
        } else if (eq(a, "door")) {
            f |= eq(b, "open") ? MCI_SET_DOOR_OPEN : MCI_SET_DOOR_CLOSED;
        } else if (eq(a, "audio")) {
            f |= MCI_SET_AUDIO;
        } else {
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        return mcicda_cmd(id, MCI_SET, f, (DWORD_PTR)&sp);
    }
    if (eq(t[0], "status")) {
        MCI_STATUS_PARMS sp = { (DWORD_PTR)cbw, 0, 0, 0 };
        int kind = 0;                   /* 0 number, 1 point, 2 span, 3 mode, 4 bool, 5 format, 6 track type */
        f |= MCI_STATUS_ITEM;
        for (u32 i = 2; i + 1 < n; i++)
            if (eq(t[i], "track")) {
                DWORD v = 0;
                for (const char *s = t[i + 1]; *s >= '0' && *s <= '9'; s++)
                    v = v * 10 + (DWORD)(*s - '0');
                sp.dwTrack = v;
                f |= MCI_TRACK;
            }
        if (eq(a, "mode"))
            sp.dwItem = MCI_STATUS_MODE, kind = 3;
        else if (eq(a, "length"))
            sp.dwItem = MCI_STATUS_LENGTH, kind = 2;
        else if (eq(a, "position")) {
            sp.dwItem = MCI_STATUS_POSITION, kind = 1;
            if (eq(b, "start"))
                f |= MCI_STATUS_START;
        } else if (eq(a, "ready"))
            sp.dwItem = MCI_STATUS_READY, kind = 4;
        else if (eq(a, "media") && eq(b, "present"))
            sp.dwItem = MCI_STATUS_MEDIA_PRESENT, kind = 4;
        else if (eq(a, "time") && eq(b, "format"))
            sp.dwItem = MCI_STATUS_TIME_FORMAT, kind = 5;
        else if (eq(a, "number") && n > 4 && eq(t[4], "tracks"))
            sp.dwItem = MCI_STATUS_NUMBER_OF_TRACKS;
        else if (eq(a, "current") && eq(b, "track"))
            sp.dwItem = MCI_STATUS_CURRENT_TRACK;
        else if (eq(a, "type"))
            sp.dwItem = MCI_CDA_STATUS_TYPE_TRACK, kind = 6;
        else
            return MCIERR_UNSUPPORTED_FUNCTION;
        MCIERROR r = mcicda_cmd(id, MCI_STATUS, f, (DWORD_PTR)&sp);
        if (r)
            return r;
        switch (kind) {
        case 1: case 2: put_time(c, sp.dwReturn, kind == 2, out, on); break;
        case 3: {
            DWORD m = sp.dwReturn;
            strncpy_(out, m == MCI_MODE_PLAY ? "playing" : m == MCI_MODE_OPEN ? "open"
                          : m == MCI_MODE_NOT_READY ? "not ready" : "stopped", on);
            break;
        }
        case 4: strncpy_(out, sp.dwReturn ? "true" : "false", on); break;
        case 5: strncpy_(out, fmt_name(sp.dwReturn), on); break;
        case 6: strncpy_(out, sp.dwReturn == MCI_CDA_TRACK_AUDIO ? "audio" : "other", on); break;
        default: snprintf_(out, on, "%u", (u32)sp.dwReturn); break;
        }
        return 0;
    }
    if (eq(t[0], "capability")) {
        MCI_GETDEVCAPS_PARMS gp = { (DWORD_PTR)cbw, 0, 0 };
        if (eq(a, "device") && eq(b, "type")) {
            strncpy_(out, "cdaudio", on);
            return 0;
        }
        gp.dwItem = eq(a, "can") ? (eq(b, "play") ? MCI_GETDEVCAPS_CAN_PLAY : eq(b, "record") ? MCI_GETDEVCAPS_CAN_RECORD
                                    : eq(b, "eject") ? MCI_GETDEVCAPS_CAN_EJECT : eq(b, "save") ? MCI_GETDEVCAPS_CAN_SAVE : 0)
                  : eq(a, "has") ? (eq(b, "audio") ? MCI_GETDEVCAPS_HAS_AUDIO : eq(b, "video") ? MCI_GETDEVCAPS_HAS_VIDEO : 0)
                  : eq(a, "uses") ? MCI_GETDEVCAPS_USES_FILES : eq(a, "compound") ? MCI_GETDEVCAPS_COMPOUND_DEVICE : 0;
        if (!gp.dwItem)
            return MCIERR_UNSUPPORTED_FUNCTION;
        MCIERROR r = mcicda_cmd(id, MCI_GETDEVCAPS, f | MCI_GETDEVCAPS_ITEM, (DWORD_PTR)&gp);
        if (!r)
            strncpy_(out, gp.dwReturn ? "true" : "false", on);
        return r;
    }
    if (eq(t[0], "info")) {
        MCI_INFO_PARMSA ip = { (DWORD_PTR)cbw, out, on };
        return mcicda_cmd(id, MCI_INFO, f | (eq(a, "identity") ? MCI_INFO_MEDIA_IDENTITY : MCI_INFO_PRODUCT), (DWORD_PTR)&ip);
    }
    return MCIERR_UNRECOGNIZED_COMMAND;
}
