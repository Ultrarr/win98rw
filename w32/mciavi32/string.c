/* MCIAVI32: the digital video command strings of the MCI reference.
 * WINMM splits a string into words and hands those for our devices to
 * us as MCI_DRV_STRING (w32/winmm/mcistr.h); "close" it does itself.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mciavi.h"
#include "../winmm/mcistr.h"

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
 * "notify" already taken out into f); each command goes back through
 * mciSendCommandA, so WINMM converts the strings in it */
static MCIERROR parse(MCIDEVICEID id, char **t, u32 n, DWORD f, char *out, u32 on, HWND cbw)
{
    u32 k = 2;
    for (u32 i = 2; i < n; i++)         /* drop the emptied words */
        if (t[i][0])
            t[k++] = t[i];
    n = k;
    const char *c = t[0], *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
    MCIERROR r;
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
        return mciSendCommandA(id, MCI_PLAY, f, (DWORD_PTR)&p);
    }
    if (is(c, "stop") || is(c, "pause") || is(c, "resume") || is(c, "cue")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        return mciSendCommandA(id, is(c, "stop") ? MCI_STOP : is(c, "pause") ? MCI_PAUSE : is(c, "resume") ? MCI_RESUME : MCI_CUE,
                          f, (DWORD_PTR)&g);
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
        return mciSendCommandA(id, MCI_SEEK, f, (DWORD_PTR)&p);
    }
    if (is(c, "step")) {
        MCI_DGV_STEP_PARMS p = { (DWORD_PTR)cbw, 0 };
        for (u32 i = 2; i < n; i++)
            if (is(t[i], "by") && i + 1 < n && num(t[i + 1], &p.dwFrames))
                f |= MCI_DGV_STEP_FRAMES, i++;
            else if (is(t[i], "reverse"))
                f |= MCI_DGV_STEP_REVERSE;
        return mciSendCommandA(id, MCI_STEP, f, (DWORD_PTR)&p);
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
        return mciSendCommandA(id, MCI_SET, f, (DWORD_PTR)&p);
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
        return mciSendCommandA(id, MCI_SETAUDIO, f, (DWORD_PTR)&p);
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
        r = mciSendCommandA(id, MCI_STATUS, f, (DWORD_PTR)&p);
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
        r = mciSendCommandA(id, MCI_GETDEVCAPS, f | MCI_GETDEVCAPS_ITEM, (DWORD_PTR)&p);
        if (!r)
            strncpy_(out, kind == 4 ? (p.dwReturn == MCI_DEVTYPE_DIGITAL_VIDEO ? "digitalvideo" : "other") : p.dwReturn ? "true" : "false", on);
        return r;
    }
    if (is(c, "info")) {
        MCI_DGV_INFO_PARMSA p = { (DWORD_PTR)cbw, out, on, 0 };
        f |= is(a, "product") ? MCI_INFO_PRODUCT : is(a, "file") ? MCI_INFO_FILE
           : is(a, "window") && is(b, "text") ? MCI_DGV_INFO_TEXT : 0;
        return mciSendCommandA(id, MCI_INFO, f, (DWORD_PTR)&p);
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
        return mciSendCommandA(id, MCI_WINDOW, f, (DWORD_PTR)&p);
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
        r = mciSendCommandA(id, put ? MCI_PUT : MCI_WHERE, f, (DWORD_PTR)&p);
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
        return mciSendCommandA(id, MCI_UPDATE, f, (DWORD_PTR)&p);
    }
    if (is(c, "realize")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        f |= is(a, "background") ? MCI_DGV_REALIZE_BKGD : MCI_DGV_REALIZE_NORM;
        return mciSendCommandA(id, MCI_REALIZE, f, (DWORD_PTR)&g);
    }
    return MCIERR_UNRECOGNIZED_COMMAND;
}

MCIERROR mciavi_string(MCIDEVICEID id, struct mci_string *s)
{
    if (!s || s->size < sizeof *s || s->n < 2)
        return MCIERR_NULL_PARAMETER_BLOCK;
    s->handled = 1;
    return parse(id, s->t, s->n, s->f, s->out, s->on, s->cbw);
}
