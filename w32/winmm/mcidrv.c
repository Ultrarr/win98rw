/* MCI devices run by installable MCI drivers (our MCIAVI32.DLL for
 * "avivideo", or any driver SYSTEM.INI [mci32] names), next to the
 * sequencer of mciseq.c. As the MCI driver documentation describes it:
 * WINMM picks the device ID, opens the driver with OpenDriver (section
 * "mci32", an MCI_OPEN_DRIVER_PARMS as the DRV_OPEN parameter, where the
 * driver puts its device type), sends MCI_OPEN_DRIVER with the open
 * parameters, then the commands, and MCI_CLOSE_DRIVER before CloseDriver.
 * Drivers get the Unicode forms of the parameters, as on Windows.
 * The device type of a file comes from its extension: WIN.INI
 * [mci extensions], else avi = avivideo, the MPEG-1 ones = mpegvideo
 * (MCIAVI32 too, reading them through AVIFile and MPGFILE.DLL), and the
 * MIDI ones, sequencer.
 * Command strings use the digital video commands of the MCI reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <mmddk.h>
#include <digitalv.h>
#include <mciavi.h>
#include "mci.h"
#include "mcistr.h"

#define MAX_MDEV 8

static struct mdev {
    MCIDEVICEID id;                     /* 0: free */
    DWORD pid;
    char alias[64], file[MAX_PATH];
    HDRVR h;
    DWORD_PTR data;                     /* mciSetDriverData */
    UINT type;                          /* MCI_DEVTYPE_* the driver gave */
    YIELDPROC yield;                    /* asked during waits (mciDriverYield) */
    DWORD ydata;                        /* its data: the break key for ours */
    HWND bwnd;                          /* MCI_BREAK_HWND */
} md[MAX_MDEV];

static struct mdev *mdev_of(MCIDEVICEID id)
{
    for (int i = 0; id && i < MAX_MDEV; i++)
        if (md[i].id == id && md[i].pid == me())
            return &md[i];
    return NULL;
}

int mcidrv_owns(MCIDEVICEID id) { return mdev_of(id) != NULL; }

/* The yield procedure MCI_BREAK sets: nonzero (end the wait) while the
 * break key is down. The low word of the data is the virtual key, the
 * high word nonzero when the key counts only with the window MCI_BREAK
 * named in front. */
static UINT CALLBACK break_yield(MCIDEVICEID id, DWORD data)
{
    static SHORT (WINAPI *key)(int);
    static HWND (WINAPI *fg)(void);
    if (!key) {
        key = (void *)user32("GetAsyncKeyState");
        fg = (void *)user32("GetForegroundWindow");
    }
    struct mdev *d = mdev_of(id);
    if (!key || !d || (data & 0xFFFF) == 0)
        return 0;
    if (data >> 16 && fg && d->bwnd && fg() != d->bwnd)
        return 0;
    return key((int)(data & 0xFFFF)) & 0x8000 ? (UINT)-1 : 0;
}

MCIDEVICEID mcidrv_by_name(const char *n)
{
    for (int i = 0; i < MAX_MDEV; i++)
        if (md[i].id && md[i].pid == me() && (!stricmp_(md[i].alias, n) || !stricmp_(md[i].file, n)))
            return md[i].id;
    return 0;
}

PROCESS_END void mcidrv_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_MDEV; i++)
        if (md[i].pid == pid)
            mci_id_free(md[i].id), md[i].id = 0;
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

static const char *extension(const char *file)
{
    const char *x = NULL;
    for (const char *p = path_base(file); *p; p++)
        if (*p == '.')
            x = p + 1;
    return x;
}

static const char *type_of_extension(const char *x)
{
    static const struct { const char *ext, *type; } known[] = {
        { "avi", "avivideo" }, { "mpg", "mpegvideo" }, { "mpeg", "mpegvideo" }, { "mpe", "mpegvideo" },
        { "m1v", "mpegvideo" }, { "mpa", "mpegvideo" }, { "mp2", "mpegvideo" }, { "mp3", "mpegvideo" },
        { "mid", "sequencer" }, { "midi", "sequencer" }, { "rmi", "sequencer" }, { "kar", "sequencer" },
        { "wav", "waveaudio" },
    };
    for (u32 i = 0; i < sizeof known / sizeof known[0]; i++)
        if (!stricmp_(x, known[i].ext))
            return known[i].type;
    return NULL;
}

const char *mci_file_type(const char *file)
{
    const char *x = extension(file);
    return x ? type_of_extension(x) : NULL;
}

/* MCI_GETDEVCAPS of a built-in device: bit n of yes for item n, 1 to 9 */
MCIERROR mci_devcaps(MCI_GETDEVCAPS_PARMS *p, UINT type, u32 yes)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (p->dwItem < MCI_GETDEVCAPS_CAN_RECORD || p->dwItem > MCI_GETDEVCAPS_CAN_SAVE)
        return MCIERR_UNSUPPORTED_FUNCTION;
    p->dwReturn = p->dwItem == MCI_GETDEVCAPS_DEVICE_TYPE ? type : yes >> p->dwItem & 1;
    return 0;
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
    const char *x = extension(o->lpstrElementName), *t = x ? type_of_extension(x) : NULL;
    if (x && !GetProfileStringA("mci extensions", x, "", type, n) && t)
        strncpy_(type, t, n);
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
    d->id = mci_id_new();
    if (!d->id)
        return MCIERR_OUT_OF_MEMORY;
    d->pid = me();
    d->yield = break_yield;             /* Ctrl+Break ends a wait until MCI_BREAK */
    d->ydata = VK_CANCEL;
    MCI_OPEN_DRIVER_PARMS odp = { d->id, L"", MCI_TABLE_NOT_PRESENT, 0 };
    /* the driver: SYSTEM.INI [mci32] type=file, else our own */
    const char *name = type, *section = "mci32";
    if (!GetPrivateProfileStringA("mci32", type, "", dll, sizeof dll, "system.ini")) {
        if (stricmp_(type, "avivideo") && stricmp_(type, "digitalvideo") && stricmp_(type, "mpegvideo")) {
            mci_id_free(d->id), d->id = 0;
            return MCIERR_DEVICE_NOT_INSTALLED;
        }
        name = "mciavi32.dll";
        section = NULL;
    }
    d->h = driver_open(name, section, (LPARAM)&odp);
    if (!d->h) {
        mci_id_free(d->id), d->id = 0;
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
        mci_id_free(d->id), d->id = 0;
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
    mci_id_free(d->id), d->id = 0;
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
    if (m == MCI_BREAK) {               /* MCI's own: the driver never sees it */
        MCI_BREAK_PARMS *b = (MCI_BREAK_PARMS *)p;
        if (f & MCI_BREAK_OFF && f & MCI_BREAK_KEY)
            return MCIERR_FLAGS_NOT_COMPATIBLE;
        if (f & MCI_BREAK_OFF) {
            d->yield = NULL;
        } else if (f & MCI_BREAK_KEY) {
            if (!b)
                return MCIERR_NULL_PARAMETER_BLOCK;
            d->yield = break_yield;
            d->bwnd = f & MCI_BREAK_HWND ? b->hwndBreak : NULL;
            d->ydata = (DWORD)(b->nVirtKey & 0xFFFF) | (d->bwnd ? 0x10000u : 0);
        } else {
            return MCIERR_MISSING_PARAMETER;
        }
        return mci_done(id, f, p);
    }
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
    return post_message((HWND)wnd, MM_MCINOTIFY, status, id);
}

/* a command that is done when it returns: its notification, and success */
MCIERROR mci_done(MCIDEVICEID id, DWORD f, DWORD_PTR p)
{
    if (f & MCI_NOTIFY && p)
        mciDriverNotify((HANDLE)((MCI_GENERIC_PARMS *)p)->dwCallback, id, MCI_NOTIFY_SUCCESSFUL);
    return 0;
}

/* a driver in a wait asks whether to go on: nonzero ends the wait */
EXPORT UINT WINAPI mciDriverYield(MCIDEVICEID id)
{
    struct mdev *d = mdev_of(id);
    return d && d->yield ? d->yield(id, d->ydata) : 0;
}

EXPORT BOOL WINAPI mciSetYieldProc(MCIDEVICEID id, YIELDPROC p, DWORD data)
{
    struct mdev *d = mdev_of(id);
    if (!d)
        return FALSE;
    d->yield = p;
    d->ydata = data;
    d->bwnd = NULL;
    return TRUE;
}

EXPORT YIELDPROC WINAPI mciGetYieldProc(MCIDEVICEID id, LPDWORD data)
{
    struct mdev *d = mdev_of(id);
    if (!d)
        return NULL;
    if (data)
        *data = d->ydata;
    return d->yield;
}
EXPORT UINT WINAPI mciLoadCommandResource(HANDLE h, LPCWSTR name, UINT type) { return MCI_NO_COMMAND_TABLE; }
EXPORT BOOL WINAPI mciFreeCommandResource(UINT table) { return TRUE; }

/* ------------------------------------------------ command strings */

/* A command string for a driver's device: "close" here (the driver may be
 * unloaded by it), the rest goes to the driver as MCI_DRV_STRING (mcistr.h).
 * A driver that does not know the message leaves handled at 0. */
MCIERROR mcidrv_string(MCIDEVICEID id, char **t, u32 n, DWORD f, char *out, u32 on, HWND cbw)
{
    struct mdev *d = mdev_of(id);
    if (!d)
        return MCIERR_INVALID_DEVICE_ID;
    if (!stricmp_(t[0], "close")) {
        MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
        return close_dev(d, f, (DWORD_PTR)&g);
    }
    if (!stricmp_(t[0], "break")) {     /* "break dev on 27", "break dev off" */
        MCI_BREAK_PARMS b = { (DWORD_PTR)cbw, 0, NULL };
        DWORD bf = f, key;
        for (u32 i = 2; i < n; i++) {
            if (!t[i][0])
                continue;
            if (!stricmp_(t[i], "off"))
                bf |= MCI_BREAK_OFF;
            else if (!stricmp_(t[i], "on") && i + 1 < n && mci_number(t[i + 1], &key) && key <= 0xFFFF)
                bf |= MCI_BREAK_KEY, b.nVirtKey = (int)key, i++;
            else
                return MCIERR_BAD_CONSTANT;
        }
        return mcidrv_cmd(id, MCI_BREAK, bf, (DWORD_PTR)&b, 0);
    }
    struct mci_string s = { sizeof s, t, n, f, out, on, cbw, 0 };
    MCIERROR r = (MCIERROR)SendDriverMessage(d->h, MCI_DRV_STRING, 0, (LPARAM)&s);
    return s.handled ? r : MCIERR_UNRECOGNIZED_COMMAND;
}
