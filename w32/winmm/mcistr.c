/* The words of MCI command strings that every device type has: numbers,
 * time formats, and the items of "status" and "capability" with their
 * answers. For the built-in devices (mciseq.c, mcicda.c) and MCIAVI32.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <mmsystem.h>
#include "../lib/mini.h"
#include "mcistr.h"

int mci_is(const char *a, const char *b) { return !stricmp_(a, b); }
#define is mci_is

int mci_number(const char *s, DWORD *v)
{
    u32 r = 0;
    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        r = r * 10 + (u32)(*s - '0');
    }
    *v = r;
    return 1;
}

static const struct { DWORD id; const char *name; } formats[] = {   /* the first of an id is how it is shown */
    { MCI_FORMAT_MILLISECONDS, "milliseconds" }, { MCI_FORMAT_MILLISECONDS, "ms" }, { MCI_FORMAT_FRAMES, "frames" },
    { MCI_FORMAT_MSF, "msf" }, { MCI_FORMAT_TMSF, "tmsf" }, { MCI_FORMAT_BYTES, "bytes" },
    { MCI_FORMAT_SAMPLES, "samples" }, { MCI_SEQ_FORMAT_SONGPTR, "song pointer" },
    { MCI_SEQ_FORMAT_SONGPTR, "songpointer" },
};
#define NFORMATS (sizeof formats / sizeof formats[0])

/* "set x time format" from t[4]; the device says which it takes */
MCIERROR mci_format(char **t, u32 n, DWORD *fmt)
{
    if (n > 5 && is(t[4], "song") && is(t[5], "pointer")) {
        *fmt = MCI_SEQ_FORMAT_SONGPTR;
        return 0;
    }
    for (u32 i = 0; i < NFORMATS; i++)
        if (is(t[4], formats[i].name)) {
            *fmt = formats[i].id;
            return 0;
        }
    return MCIERR_BAD_TIME_FORMAT;
}

/* the item of a "status": how its answer is shown (MCIS_*), or -1 */
int mci_status_item(char **t, u32 n, DWORD *f, DWORD *item)
{
    const char *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
    *f |= MCI_STATUS_ITEM;
    if (is(a, "mode"))
        return *item = MCI_STATUS_MODE, MCIS_MODE;
    if (is(a, "length"))
        return *item = MCI_STATUS_LENGTH, MCIS_SPAN;
    if (is(a, "position") || (is(a, "start") && is(b, "position"))) {
        if (is(a, "start") || is(b, "start"))
            *f |= MCI_STATUS_START;
        return *item = MCI_STATUS_POSITION, MCIS_POINT;
    }
    if (is(a, "ready"))
        return *item = MCI_STATUS_READY, MCIS_BOOL;
    if (is(a, "media") && is(b, "present"))
        return *item = MCI_STATUS_MEDIA_PRESENT, MCIS_BOOL;
    if (is(a, "time") && is(b, "format"))
        return *item = MCI_STATUS_TIME_FORMAT, MCIS_FORMAT;
    if (is(a, "number") && n > 4 && is(t[4], "tracks"))
        return *item = MCI_STATUS_NUMBER_OF_TRACKS, MCIS_NUMBER;
    if (is(a, "current") && is(b, "track"))
        return *item = MCI_STATUS_CURRENT_TRACK, MCIS_NUMBER;
    return -1;
}

void mci_status_text(int kind, DWORD v, char *out, u32 on)
{
    const char *s = "milliseconds";
    switch (kind) {
    case MCIS_MODE:
        s = v == MCI_MODE_PLAY ? "playing" : v == MCI_MODE_PAUSE ? "paused" : v == MCI_MODE_SEEK ? "seeking"
            : v == MCI_MODE_RECORD ? "recording" : v == MCI_MODE_OPEN ? "open" : v == MCI_MODE_NOT_READY ? "not ready"
            : "stopped";
        break;
    case MCIS_BOOL:
        s = v ? "true" : "false";
        break;
    case MCIS_FORMAT:
        for (u32 i = NFORMATS; i--;)
            if (formats[i].id == v)
                s = formats[i].name;
        break;
    default:
        snprintf_(out, on, "%u", (u32)v);
        return;
    }
    strncpy_(out, s, on);
}

/* the item of a "capability", 0: none of these */
DWORD mci_caps_item(const char *a, const char *b)
{
    static const struct { const char *a, *b; DWORD item; } caps[] = {
        { "can", "play", MCI_GETDEVCAPS_CAN_PLAY }, { "can", "record", MCI_GETDEVCAPS_CAN_RECORD },
        { "can", "eject", MCI_GETDEVCAPS_CAN_EJECT }, { "can", "save", MCI_GETDEVCAPS_CAN_SAVE },
        { "has", "audio", MCI_GETDEVCAPS_HAS_AUDIO }, { "has", "video", MCI_GETDEVCAPS_HAS_VIDEO },
        { "uses", NULL, MCI_GETDEVCAPS_USES_FILES }, { "compound", NULL, MCI_GETDEVCAPS_COMPOUND_DEVICE },
        { "device", "type", MCI_GETDEVCAPS_DEVICE_TYPE },
    };
    for (u32 i = 0; i < sizeof caps / sizeof caps[0]; i++)
        if (is(a, caps[i].a) && (!caps[i].b || is(b, caps[i].b)))
            return caps[i].item;
    return 0;
}
