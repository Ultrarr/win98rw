/* MCI devices run by installable MCI drivers (our MCIAVI32.DLL for
 * "avivideo", or any driver SYSTEM.INI [mci32] names), next to the
 * sequencer of mciseq.c. As the MCI driver documentation describes it:
 * WINMM picks the device ID, opens the driver with OpenDriver (section
 * "mci32", an MCI_OPEN_DRIVER_PARMS as the DRV_OPEN parameter, where the
 * driver puts its device type), sends MCI_OPEN_DRIVER with the open
 * parameters, then the commands, and MCI_CLOSE_DRIVER before CloseDriver.
 * Drivers get the Unicode forms of the parameters, as on Windows.
 * The device type of a file comes from its extension: WIN.INI
 * [mci extensions], else avi = avivideo (and the MIDI ones, sequencer).
 * Command strings use the digital video commands of the MCI reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <mmddk.h>
#include <digitalv.h>
#include <mciavi.h>
#include "mci.h"

#define MAX_MDEV 8

static struct mdev {
    MCIDEVICEID id;                     /* 0: free */
    DWORD pid;
    char alias[64], file[MAX_PATH];
    HDRVR h;
    DWORD_PTR data;                     /* mciSetDriverData */
    UINT type;                          /* MCI_DEVTYPE_* the driver gave */
} md[MAX_MDEV];

static struct mdev *mdev_of(MCIDEVICEID id)
{
    u32 i = (u32)id - MDEV_BASE;
    return i < MAX_MDEV && md[i].id == id && md[i].pid == me() ? &md[i] : NULL;
}

int mcidrv_owns(MCIDEVICEID id) { return mdev_of(id) != NULL; }

MCIDEVICEID mcidrv_by_name(const char *n)
{
    for (int i = 0; i < MAX_MDEV; i++)
        if (md[i].id && md[i].pid == me() && (!stricmp_(md[i].alias, n) || !stricmp_(md[i].file, n)))
            return md[i].id;
    return 0;
}

void mcidrv_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_MDEV; i++)
        if (md[i].pid == pid)
            md[i].id = 0;
}

static const struct { UINT type; const char *name; } types[] = {
    { MCI_DEVTYPE_VCR, "vcr" }, { MCI_DEVTYPE_VIDEODISC, "videodisc" }, { MCI_DEVTYPE_OVERLAY, "overlay" },
    { MCI_DEVTYPE_CD_AUDIO, "cdaudio" }, { MCI_DEVTYPE_DAT, "dat" }, { MCI_DEVTYPE_SCANNER, "scanner" },
    { MCI_DEVTYPE_ANIMATION, "animation" }, { MCI_DEVTYPE_DIGITAL_VIDEO, "digitalvideo" },
    { MCI_DEVTYPE_OTHER, "other" }, { MCI_DEVTYPE_WAVEFORM_AUDIO, "waveaudio" },
    { MCI_DEVTYPE_SEQUENCER, "sequencer" },
};

const char *mci_type_name(UINT type)
{
    for (u32 i = 0; i < sizeof types / sizeof types[0]; i++)
        if (types[i].type == type)
            return types[i].name;
    return "other";
}

/* the device type an open asks for: a name, from the type, its ID or the
 * file's extension; "" if none */
void mci_open_type(DWORD f, const MCI_OPEN_PARMSA *o, char *type, u32 n)
{
    type[0] = 0;
    if (f & MCI_OPEN_TYPE && f & MCI_OPEN_TYPE_ID) {
        UINT t = LOWORD((DWORD_PTR)o->lpstrDeviceType);
        strncpy_(type, t == MCI_DEVTYPE_DIGITAL_VIDEO ? "avivideo" : mci_type_name(t), n);
        return;
    }
    if (f & MCI_OPEN_TYPE && o->lpstrDeviceType) {
        strncpy_(type, o->lpstrDeviceType, n);
        return;
    }
    if (!(f & MCI_OPEN_ELEMENT) || !o->lpstrElementName)
        return;
    const char *x = NULL;
    for (const char *p = o->lpstrElementName; *p; p++)
        if (*p == '.')
            x = p + 1;
        else if (*p == '\\' || *p == '/')
            x = NULL;
    if (!x)
        return;
    if (GetProfileStringA("mci extensions", x, "", type, n))
        return;
    if (!stricmp_(x, "avi"))
        strncpy_(type, "avivideo", n);
    else if (!stricmp_(x, "mid") || !stricmp_(x, "midi") || !stricmp_(x, "rmi") || !stricmp_(x, "kar"))
        strncpy_(type, "sequencer", n);
}

MCIERROR mcidrv_open(DWORD f, MCI_OPEN_PARMSA *o, const char *type)
{
    char dll[MAX_PATH];
    struct mdev *d = NULL;
    for (int i = 0; i < MAX_MDEV && !d; i++)
        if (!md[i].id)
            d = &md[i];
    if (!d)
        return MCIERR_OUT_OF_MEMORY;
    memset(d, 0, sizeof *d);
    d->id = (MCIDEVICEID)(MDEV_BASE + (d - md));
    d->pid = me();
    MCI_OPEN_DRIVER_PARMS odp = { d->id, L"", MCI_TABLE_NOT_PRESENT, 0 };
    /* the driver: SYSTEM.INI [mci32] type=file, else our own */
    const char *name = type, *section = "mci32";
    if (!GetPrivateProfileStringA("mci32", type, "", dll, sizeof dll, "system.ini")) {
        if (stricmp_(type, "avivideo") && stricmp_(type, "digitalvideo")) {
            d->id = 0;
            return MCIERR_DEVICE_NOT_INSTALLED;
        }
        name = "mciavi32.dll";
        section = NULL;
    }
    d->h = driver_open(name, section, (LPARAM)&odp);
    if (!d->h) {
        d->id = 0;
        return MCIERR_DEVICE_NOT_INSTALLED;
    }
    d->type = odp.wType;
    WCHAR wt[64], we[MAX_PATH], wa[64];
    MCI_DGV_OPEN_PARMSW w;
    memset(&w, 0, sizeof w);
    w.dwCallback = o->dwCallback;
    w.wDeviceID = d->id;
    if (f & MCI_OPEN_TYPE_ID)
        w.lpstrDeviceType = (LPWSTR)o->lpstrDeviceType;
    else if (o->lpstrDeviceType)
        wide_from(wt, o->lpstrDeviceType, 64), w.lpstrDeviceType = wt;
    if (o->lpstrElementName)
        wide_from(we, o->lpstrElementName, MAX_PATH), w.lpstrElementName = we;
    if (f & MCI_OPEN_ALIAS && o->lpstrAlias)
        wide_from(wa, o->lpstrAlias, 64), w.lpstrAlias = wa;
    if (f & (MCI_DGV_OPEN_WS | MCI_DGV_OPEN_PARENT)) {
        w.dwStyle = ((MCI_DGV_OPEN_PARMSA *)o)->dwStyle;
        w.hWndParent = ((MCI_DGV_OPEN_PARMSA *)o)->hWndParent;
    }
    MCIERROR r = (MCIERROR)SendDriverMessage(d->h, MCI_OPEN_DRIVER, f, (LPARAM)&w);
    if (r) {
        CloseDriver(d->h, 0, 0);
        d->id = 0;
        return r;
    }
    if (f & MCI_OPEN_ELEMENT && o->lpstrElementName)
        strncpy_(d->file, o->lpstrElementName, sizeof d->file);
    strncpy_(d->alias, f & MCI_OPEN_ALIAS && o->lpstrAlias ? o->lpstrAlias : d->file[0] ? d->file : type, sizeof d->alias);
    o->wDeviceID = d->id;
    return 0;
}

static MCIERROR close_dev(struct mdev *d, DWORD f, DWORD_PTR p)
{
    MCI_GENERIC_PARMS g = { 0 };
    MCIERROR r = (MCIERROR)SendDriverMessage(d->h, MCI_CLOSE_DRIVER, f, p ? (LPARAM)p : (LPARAM)&g);
    CloseDriver(d->h, 0, 0);
    d->id = 0;
    return r;
}

void mcidrv_close_all(void)
{
    for (int i = 0; i < MAX_MDEV; i++)
        if (md[i].id && md[i].pid == me())
            close_dev(&md[i], 0, 0);
}

/* a command to a driver's device; wide: the strings in p are Unicode */
MCIERROR mcidrv_cmd(MCIDEVICEID id, UINT m, DWORD f, DWORD_PTR p, int wide)
{
    struct mdev *d = mdev_of(id);
    if (!d)
        return MCIERR_INVALID_DEVICE_ID;
    if (m == MCI_CLOSE)
        return close_dev(d, f, p);
    if (!wide && p && m == MCI_INFO) {
        MCI_DGV_INFO_PARMSA *a = (MCI_DGV_INFO_PARMSA *)p;
        WCHAR b[MAX_PATH];
        MCI_DGV_INFO_PARMSW w = { a->dwCallback, b, MAX_PATH, f & MCI_DGV_INFO_ITEM ? a->dwItem : 0 };
        b[0] = 0;
        MCIERROR r = (MCIERROR)SendDriverMessage(d->h, m, f, (LPARAM)&w);
        if (!r && a->lpstrReturn && a->dwRetSize)
            ansi_from(a->lpstrReturn, b, a->dwRetSize);
        return r;
    }
    if (!wide && p && m == MCI_WINDOW && f & MCI_DGV_WINDOW_TEXT) {
        MCI_DGV_WINDOW_PARMSA *a = (MCI_DGV_WINDOW_PARMSA *)p;
        WCHAR t[128];
        MCI_DGV_WINDOW_PARMSW w = { a->dwCallback, a->hWnd, a->nCmdShow, t };
        wide_from(t, a->lpstrText ? a->lpstrText : "", 128);
        return (MCIERROR)SendDriverMessage(d->h, m, f, (LPARAM)&w);
    }
    if (!wide && (m == MCI_LOAD || m == MCI_SAVE))
        return MCIERR_UNSUPPORTED_FUNCTION;
    return (MCIERROR)SendDriverMessage(d->h, m, f, (LPARAM)p);
}

/* ------------------------------------------------ what drivers call */

EXPORT BOOL WINAPI mciSetDriverData(MCIDEVICEID id, DWORD_PTR data)
{
    struct mdev *d = mdev_of(id);
    if (!d)
        return FALSE;
    d->data = data;
    return TRUE;
}

EXPORT DWORD_PTR WINAPI mciGetDriverData(MCIDEVICEID id)
{
    struct mdev *d = mdev_of(id);
    return d ? d->data : 0;
}

EXPORT BOOL WINAPI mciDriverNotify(HANDLE wnd, MCIDEVICEID id, UINT status)
{
    static BOOL (WINAPI *pm)(HWND, UINT, WPARAM, LPARAM);
    if (!pm)
        pm = (void *)user32("PostMessageA");
    return wnd && pm && pm((HWND)wnd, MM_MCINOTIFY, status, id);
}

EXPORT UINT WINAPI mciDriverYield(MCIDEVICEID id) { return 0; }
EXPORT UINT WINAPI mciLoadCommandResource(HANDLE h, LPCWSTR name, UINT type) { return MCI_NO_COMMAND_TABLE; }
EXPORT BOOL WINAPI mciFreeCommandResource(UINT table) { return TRUE; }

/* ------------------------------------------------ command strings */

static int is(const char *a, const char *b) { return a && !stricmp_(a, b); }

static int num(const char *s, DWORD *v)
{
    u32 r = 0;
    if (!s || !*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        r = r * 10 + (u32)(*s - '0');
    }
    *v = r;
    return 1;
}

/* "at x y w h" from t[i]: the rectangle as MCI keeps it (right and bottom
 * are the width and height) */
static int at_rect(char **t, u32 n, u32 i, RECT *rc)
{
    DWORD v[4];
    if (i + 4 >= n + 0 || !is(t[i], "at"))
        return 0;
    for (int k = 0; k < 4; k++)
        if (!num(t[i + 1 + k], &v[k]))
            return 0;
    rc->left = (LONG)v[0];
    rc->top = (LONG)v[1];
    rc->right = (LONG)v[2];
    rc->bottom = (LONG)v[3];
    return 1;
}

static const char *mode_name(DWORD m)
{
    switch (m) {
    case MCI_MODE_PLAY: return "playing";
    case MCI_MODE_PAUSE: return "paused";
    case MCI_MODE_SEEK: return "seeking";
    case MCI_MODE_RECORD: return "recording";
    case MCI_MODE_OPEN: return "open";
    case MCI_MODE_NOT_READY: return "not ready";
    default: return "stopped";
    }
}

/* t[0] the command, t[1] the device, then the arguments ("wait" and
 * "notify" already taken out into f) */
MCIERROR mcidrv_string(MCIDEVICEID id, char **t, u32 n, DWORD f, char *out, u32 on, HWND cbw)
{
    u32 k = 2;
    for (u32 i = 2; i < n; i++)         /* drop the emptied words */
        if (t[i][0])
            t[k++] = t[i];
    n = k;
    const char *c = t[0], *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
    MCIERROR r;
    if (is(c, "close")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        return mcidrv_cmd(id, MCI_CLOSE, f, (DWORD_PTR)&g, 0);
    }
    if (is(c, "play")) {
        MCI_DGV_PLAY_PARMS p = { (DWORD_PTR)cbw, 0, 0 };
        for (u32 i = 2; i < n; i++) {
            if (is(t[i], "from") && i + 1 < n && num(t[i + 1], &p.dwFrom))
                f |= MCI_FROM, i++;
            else if (is(t[i], "to") && i + 1 < n && num(t[i + 1], &p.dwTo))
                f |= MCI_TO, i++;
            else if (is(t[i], "fullscreen"))
                f |= MCI_MCIAVI_PLAY_FULLSCREEN;
            else if (is(t[i], "window"))
                f |= MCI_MCIAVI_PLAY_WINDOW;
            else if (is(t[i], "repeat"))
                f |= MCI_DGV_PLAY_REPEAT;
            else if (is(t[i], "reverse"))
                f |= MCI_DGV_PLAY_REVERSE;
            else
                return MCIERR_BAD_CONSTANT;
        }
        return mcidrv_cmd(id, MCI_PLAY, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "stop") || is(c, "pause") || is(c, "resume") || is(c, "cue")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        return mcidrv_cmd(id, is(c, "stop") ? MCI_STOP : is(c, "pause") ? MCI_PAUSE : is(c, "resume") ? MCI_RESUME : MCI_CUE,
                          f, (DWORD_PTR)&g, 0);
    }
    if (is(c, "seek")) {
        MCI_SEEK_PARMS p = { (DWORD_PTR)cbw, 0 };
        if (is(a, "to") && is(b, "start"))
            f |= MCI_SEEK_TO_START;
        else if (is(a, "to") && is(b, "end"))
            f |= MCI_SEEK_TO_END;
        else if (is(a, "to") && num(b, &p.dwTo))
            f |= MCI_TO;
        else
            return MCIERR_MISSING_PARAMETER;
        return mcidrv_cmd(id, MCI_SEEK, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "step")) {
        MCI_DGV_STEP_PARMS p = { (DWORD_PTR)cbw, 0 };
        for (u32 i = 2; i < n; i++)
            if (is(t[i], "by") && i + 1 < n && num(t[i + 1], &p.dwFrames))
                f |= MCI_DGV_STEP_FRAMES, i++;
            else if (is(t[i], "reverse"))
                f |= MCI_DGV_STEP_REVERSE;
        return mcidrv_cmd(id, MCI_STEP, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "set")) {
        MCI_DGV_SET_PARMS p = { (DWORD_PTR)cbw, 0, 0, 0, 0 };
        if (is(a, "time") && is(b, "format") && n > 4) {
            f |= MCI_SET_TIME_FORMAT;
            if (is(t[4], "ms") || is(t[4], "milliseconds"))
                p.dwTimeFormat = MCI_FORMAT_MILLISECONDS;
            else if (is(t[4], "frames"))
                p.dwTimeFormat = MCI_FORMAT_FRAMES;
            else
                return MCIERR_BAD_TIME_FORMAT;
        } else if (is(a, "audio")) {
            const char *v = n > 4 ? t[4] : b;
            f |= MCI_SET_AUDIO;
            p.dwAudio = is(b, "left") ? MCI_SET_AUDIO_LEFT : is(b, "right") ? MCI_SET_AUDIO_RIGHT : MCI_SET_AUDIO_ALL;
            f |= is(v, "on") ? MCI_SET_ON : is(v, "off") ? MCI_SET_OFF : 0;
        } else if (is(a, "video")) {
            f |= MCI_SET_VIDEO | (is(b, "on") ? MCI_SET_ON : is(b, "off") ? MCI_SET_OFF : 0);
        } else if (is(a, "speed") && num(b, &p.dwSpeed)) {
            f |= MCI_DGV_SET_SPEED;
        } else {
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        return mcidrv_cmd(id, MCI_SET, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "setaudio")) {
        MCI_DGV_SETAUDIO_PARMSA p = { (DWORD_PTR)cbw, 0, 0, 0, NULL, NULL };
        if (is(a, "volume") && is(b, "to") && n > 4 && num(t[4], &p.dwValue)) {
            f |= MCI_DGV_SETAUDIO_ITEM | MCI_DGV_SETAUDIO_VALUE;
            p.dwItem = MCI_DGV_SETAUDIO_VOLUME;
        } else if (is(a, "on") || is(a, "off")) {
            f |= is(a, "on") ? MCI_SET_ON : MCI_SET_OFF;
        } else {
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        return mcidrv_cmd(id, MCI_SETAUDIO, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "status")) {
        MCI_DGV_STATUS_PARMSA p = { (DWORD_PTR)cbw, 0, 0, 0, NULL, 0 };
        int kind = 0;                   /* 0 number, 1 mode, 2 bool, 3 time format */
        f |= MCI_STATUS_ITEM;
        if (is(a, "mode"))
            p.dwItem = MCI_STATUS_MODE, kind = 1;
        else if (is(a, "length"))
            p.dwItem = MCI_STATUS_LENGTH;
        else if (is(a, "position")) {
            p.dwItem = MCI_STATUS_POSITION;
            if (is(b, "start"))
                f |= MCI_STATUS_START;
        } else if (is(a, "start") && is(b, "position"))
            p.dwItem = MCI_STATUS_POSITION, f |= MCI_STATUS_START;
        else if (is(a, "ready"))
            p.dwItem = MCI_STATUS_READY, kind = 2;
        else if (is(a, "media") && is(b, "present"))
            p.dwItem = MCI_STATUS_MEDIA_PRESENT, kind = 2;
        else if (is(a, "time") && is(b, "format"))
            p.dwItem = MCI_STATUS_TIME_FORMAT, kind = 3;
        else if (is(a, "number") && n > 4 && is(t[4], "tracks"))
            p.dwItem = MCI_STATUS_NUMBER_OF_TRACKS;
        else if (is(a, "current") && is(b, "track"))
            p.dwItem = MCI_STATUS_CURRENT_TRACK;
        else if (is(a, "window") && is(b, "handle"))
            p.dwItem = MCI_DGV_STATUS_HWND;
        else if (is(a, "frame") && is(b, "rate"))
            p.dwItem = MCI_DGV_STATUS_FRAME_RATE;
        else if (is(a, "speed"))
            p.dwItem = MCI_DGV_STATUS_SPEED;
        else if (is(a, "audio"))
            p.dwItem = MCI_DGV_STATUS_AUDIO, kind = 2;
        else if (is(a, "video"))
            p.dwItem = MCI_DGV_STATUS_VIDEO, kind = 2;
        else
            return MCIERR_UNSUPPORTED_FUNCTION;
        r = mcidrv_cmd(id, MCI_STATUS, f, (DWORD_PTR)&p, 0);
        if (!r) {
            if (kind == 1)
                strncpy_(out, mode_name(p.dwReturn), on);
            else if (kind == 2)
                strncpy_(out, p.dwReturn == MCI_ON || p.dwReturn == TRUE ? "true" : "false", on);
            else if (kind == 3)
                strncpy_(out, p.dwReturn == MCI_FORMAT_FRAMES ? "frames" : "milliseconds", on);
            else
                snprintf_(out, on, "%u", (u32)p.dwReturn);
        }
        return r;
    }
    if (is(c, "capability")) {
        MCI_GETDEVCAPS_PARMS p = { (DWORD_PTR)cbw, 0, 0 };
        int kind = 2;
        p.dwItem = is(a, "device") && is(b, "type") ? (kind = 4, MCI_GETDEVCAPS_DEVICE_TYPE)
                 : is(a, "can") ? (is(b, "play") ? MCI_GETDEVCAPS_CAN_PLAY : is(b, "record") ? MCI_GETDEVCAPS_CAN_RECORD
                                   : is(b, "eject") ? MCI_GETDEVCAPS_CAN_EJECT : is(b, "save") ? MCI_GETDEVCAPS_CAN_SAVE
                                   : is(b, "stretch") ? MCI_DGV_GETDEVCAPS_CAN_STRETCH
                                   : is(b, "reverse") ? MCI_DGV_GETDEVCAPS_CAN_REVERSE : 0)
                 : is(a, "has") ? (is(b, "audio") ? MCI_GETDEVCAPS_HAS_AUDIO : is(b, "video") ? MCI_GETDEVCAPS_HAS_VIDEO : 0)
                 : is(a, "uses") ? MCI_GETDEVCAPS_USES_FILES
                 : is(a, "compound") ? MCI_GETDEVCAPS_COMPOUND_DEVICE : 0;
        if (!p.dwItem)
            return MCIERR_UNSUPPORTED_FUNCTION;
        r = mcidrv_cmd(id, MCI_GETDEVCAPS, f | MCI_GETDEVCAPS_ITEM, (DWORD_PTR)&p, 0);
        if (!r)
            strncpy_(out, kind == 4 ? mci_type_name(p.dwReturn) : p.dwReturn ? "true" : "false", on);
        return r;
    }
    if (is(c, "info")) {
        MCI_DGV_INFO_PARMSA p = { (DWORD_PTR)cbw, out, on, 0 };
        f |= is(a, "product") ? MCI_INFO_PRODUCT : is(a, "file") ? MCI_INFO_FILE
           : is(a, "window") && is(b, "text") ? MCI_DGV_INFO_TEXT : 0;
        return mcidrv_cmd(id, MCI_INFO, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "window")) {
        MCI_DGV_WINDOW_PARMSA p = { (DWORD_PTR)cbw, NULL, 0, NULL };
        DWORD v;
        if (is(a, "handle")) {
            f |= MCI_DGV_WINDOW_HWND;
            if (is(b, "default"))
                p.hWnd = MCI_DGV_WINDOW_DEFAULT;
            else if (num(b, &v))
                p.hWnd = (HWND)(DWORD_PTR)v;
            else
                return MCIERR_BAD_INTEGER;
        } else if (is(a, "state")) {
            static const struct { const char *s; UINT v; } st[] = {
                { "hide", SW_HIDE }, { "show", SW_SHOW }, { "minimize", SW_MINIMIZE }, { "maximize", SW_MAXIMIZE },
                { "restore", SW_RESTORE }, { "minimized", SW_SHOWMINIMIZED }, { "maximized", SW_SHOWMAXIMIZED },
                { "no", SW_SHOWNA }, { "normal", SW_SHOWNORMAL }, { "iconic", SW_SHOWMINNOACTIVE },
            };
            f |= MCI_DGV_WINDOW_STATE;
            p.nCmdShow = (UINT)-1;
            for (u32 i = 0; i < sizeof st / sizeof st[0]; i++)
                if (is(b, st[i].s))
                    p.nCmdShow = st[i].v;
            if (p.nCmdShow == (UINT)-1)
                return MCIERR_BAD_CONSTANT;
        } else if (is(a, "text") && n > 3) {
            f |= MCI_DGV_WINDOW_TEXT;
            p.lpstrText = t[3];
        } else {
            return MCIERR_MISSING_PARAMETER;
        }
        return mcidrv_cmd(id, MCI_WINDOW, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "put") || is(c, "where")) {
        int put = is(c, "put");
        MCI_DGV_RECT_PARMS p;
        memset(&p, 0, sizeof p);
        p.dwCallback = (DWORD_PTR)cbw;
        f |= is(a, "source") ? (put ? MCI_DGV_PUT_SOURCE : MCI_DGV_WHERE_SOURCE)
           : is(a, "destination") ? (put ? MCI_DGV_PUT_DESTINATION : MCI_DGV_WHERE_DESTINATION)
           : is(a, "window") ? (put ? MCI_DGV_PUT_WINDOW : MCI_DGV_WHERE_WINDOW)
           : is(a, "frame") ? (put ? MCI_DGV_PUT_FRAME : MCI_DGV_WHERE_FRAME)
           : is(a, "video") ? (put ? MCI_DGV_PUT_VIDEO : MCI_DGV_WHERE_VIDEO) : 0;
        if (!(f & ~(MCI_WAIT | MCI_NOTIFY)))
            return MCIERR_MISSING_PARAMETER;
        if (put && at_rect(t, n, 3, &p.rc))
            f |= MCI_DGV_RECT;
        else if (!put && is(b, "max"))
            f |= MCI_DGV_WHERE_MAX;
        r = mcidrv_cmd(id, put ? MCI_PUT : MCI_WHERE, f, (DWORD_PTR)&p, 0);
        if (!r && !put)
            snprintf_(out, on, "%d %d %d %d", (int)p.rc.left, (int)p.rc.top, (int)p.rc.right, (int)p.rc.bottom);
        return r;
    }
    if (is(c, "update")) {
        MCI_DGV_UPDATE_PARMS p;
        DWORD v;
        memset(&p, 0, sizeof p);
        p.dwCallback = (DWORD_PTR)cbw;
        if (!is(a, "hdc") || !num(b, &v))
            return MCIERR_MISSING_PARAMETER;
        p.hDC = (HDC)(DWORD_PTR)v;
        f |= MCI_DGV_UPDATE_HDC;
        if (at_rect(t, n, 4, &p.rc))
            f |= MCI_DGV_RECT;
        return mcidrv_cmd(id, MCI_UPDATE, f, (DWORD_PTR)&p, 0);
    }
    if (is(c, "realize")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        f |= is(a, "background") ? MCI_DGV_REALIZE_BKGD : MCI_DGV_REALIZE_NORM;
        return mcidrv_cmd(id, MCI_REALIZE, f, (DWORD_PTR)&g, 0);
    }
    return MCIERR_UNRECOGNIZED_COMMAND;
}
