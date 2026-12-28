/* MCIAVI32.DLL - the MCI "avivideo" driver: plays AVI files in a window
 * or full screen with their sound, for mciSendCommand / mciSendString
 * ("open intro.avi", "play intro.avi fullscreen wait"). Written from the
 * MCI command reference of the Windows SDK (the digital video commands
 * and the MCIAVI extensions) and the MCI driver documentation of the DDK;
 * Wine's mciavi32 (LGPL-2.1-or-later) for details such as the rectangles
 * of put and where (right and bottom are the width and height) and the
 * last position (the last frame).
 *
 * The file is read with AVIFIL32, frames are decompressed and drawn by
 * DrawDib (MSVFW32), the sound goes to waveOut, through MSACM32 when it is
 * compressed (play.c). The default time format is frames.
 * A file with sound but no video (WAV, MP3) opens too, as in Windows 98 SE:
 * its frames are the samples, and it has no window.
 * Our choices: one video and one audio stream (the first of each); reverse
 * play, recording, saving, freezing and signals are not supported; "set
 * speed" takes only the normal speed (1000).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mciavi.h"
#include "../winmm/mcistr.h"
#include "../lib/screen565.h"

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

static void done_now(struct avi *a, DWORD f, DWORD_PTR p)
{
    if (f & MCI_NOTIFY && p)
        mciDriverNotify((HANDLE)((MCI_GENERIC_PARMS *)p)->dwCallback, a->id, MCI_NOTIFY_SUCCESSFUL);
}

/* a pending play notification goes out as status (aborted, superseded) */
static void drop_owed(struct avi *a, UINT status)
{
    if (a->owed) {
        a->owed = 0;
        mciDriverNotify(a->notify, a->id, status);
    }
}

/* a play pauses or goes on */
static void set_mode(struct avi *a, DWORD mode)
{
    a->mode = mode;
    play_wake(a);
}

static DWORD to_fmt(struct avi *a, LONG k) { return a->timefmt == MCI_FORMAT_FRAMES ? (DWORD)k : frame_to_ms(a, k); }
static LONG from_fmt(struct avi *a, DWORD v) { return a->timefmt == MCI_FORMAT_FRAMES ? (LONG)v : ms_to_frame(a, v); }

static void close_file(struct avi *a)
{
    if (a->vs)
        AVIStreamRelease(a->vs);
    if (a->as)
        AVIStreamRelease(a->as);
    if (a->f)
        AVIFileRelease(a->f);
    a->vs = a->as = NULL;
    a->f = NULL;
    if (a->vfmt)
        HeapFree(GetProcessHeap(), 0, a->vfmt);
    if (a->fbuf)
        HeapFree(GetProcessHeap(), 0, a->fbuf);
    a->vfmt = NULL;
    a->fbuf = NULL;
    a->fbuf_size = 0;
}

/* The MPEG-1 reader (MPGFILE) makes its frames in the pixels asked for:
 * those of the screen need no conversion when drawn. An AVI file open for
 * reading refuses, its frames are as they are. */
static void ask_screen_pixels(struct avi *a, LONG size)
{
    struct {
        BITMAPINFOHEADER h;
        DWORD masks[3];
    } want = { *a->vfmt, { 0 } };
    if (want.h.biCompression != BI_RGB || want.h.biBitCount != 24)
        return;
    HDC s = GetDC(NULL);
    int bpp = GetDeviceCaps(s, BITSPIXEL) * GetDeviceCaps(s, PLANES);
    ReleaseDC(NULL, s);
    if (bpp != 16 && bpp != 15 && bpp != 32)
        return;
    want.h.biBitCount = bpp == 32 ? 32 : 16;
    if (bpp == 16 && is_565(NULL)) {
        want.h.biCompression = BI_BITFIELDS;
        memcpy(want.masks, masks_565, sizeof masks_565);
    }
    want.h.biSizeImage = 0;
    if (AVIStreamSetFormat(a->vs, 0, &want, sizeof want) == AVIERR_OK)
        AVIStreamReadFormat(a->vs, 0, a->vfmt, &size);
}

static MCIERROR open_file(struct avi *a, const WCHAR *name)
{
    char path[MAX_PATH] = "";
    WideCharToMultiByte(CP_ACP, 0, name, -1, path, sizeof path, NULL, NULL);
    if (open_media(&a->f, path))
        return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES ? MCIERR_FILE_NOT_FOUND : MCIERR_INVALID_FILE;
    if (AVIFileGetStream(a->f, &a->vs, streamtypeVIDEO, 0))
        a->vs = NULL;
    if (AVIFileGetStream(a->f, &a->as, streamtypeAUDIO, 0))
        a->as = NULL;
    AVIFILEINFOA fi;
    if (!a->vs && a->as && AVIFileInfoA(a->f, &fi, sizeof fi) == 0 && fi.dwRate && fi.dwScale && fi.dwLength) {
        a->rate = fi.dwRate;
        a->scale = fi.dwScale;
        a->first = 0;
        a->frames = (LONG)fi.dwLength;
        return 0;
    }
    if (!a->vs) {
        close_file(a);
        return MCIERR_INVALID_FILE;
    }
    AVISTREAMINFOA si;
    LONG n = 0;
    if (AVIStreamInfoA(a->vs, &si, sizeof si) || !si.dwRate || !si.dwScale || AVIStreamReadFormat(a->vs, 0, NULL, &n) || n < 40) {
        close_file(a);
        return MCIERR_INVALID_FILE;
    }
    a->rate = si.dwRate;
    a->scale = si.dwScale;
    a->first = AVIStreamStart(a->vs);
    a->frames = AVIStreamLength(a->vs);
    LONG size = n + 256 * sizeof(RGBQUAD);
    a->vfmt = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)size);
    if (!a->vfmt || AVIStreamReadFormat(a->vs, 0, a->vfmt, &n)) {
        close_file(a);
        return MCIERR_OUT_OF_MEMORY;
    }
    ask_screen_pixels(a, size);
    int w = a->vfmt->biWidth, h = iabs_(a->vfmt->biHeight);
    SetRect(&a->src, 0, 0, w, h);
    SetRect(&a->dst, 0, 0, w, h);
    return 0;
}

static MCIERROR do_open(struct avi *a, DWORD f, MCI_DGV_OPEN_PARMSW *o)
{
    if (!o)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (f & MCI_OPEN_SHAREABLE)
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (f & MCI_OPEN_ELEMENT && o->lpstrElementName && o->lpstrElementName[0]) {
        u32 i = 0;
        for (; o->lpstrElementName[i] && i < MAX_PATH - 1; i++)
            a->file[i] = o->lpstrElementName[i];
        a->file[i] = 0;
        MCIERROR r = open_file(a, a->file);
        if (r)
            return r;
    }
    stage_create(a, f & MCI_DGV_OPEN_WS ? o->dwStyle : 0, f & MCI_DGV_OPEN_PARENT ? o->hWndParent : NULL);
    done_now(a, f, (DWORD_PTR)o);
    return 0;
}

static MCIERROR do_play(struct avi *a, DWORD f, MCI_DGV_PLAY_PARMS *p)
{
    if (!a->f)
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (f & MCI_DGV_PLAY_REVERSE)
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (f & (MCI_FROM | MCI_TO | MCI_NOTIFY) && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    LONG from = f & MCI_FROM ? from_fmt(a, p->dwFrom) : a->pos, to = f & MCI_TO ? from_fmt(a, p->dwTo) : a->frames - 1;
    if (to >= a->frames && f & MCI_TO && to <= a->frames)
        to = a->frames - 1;             /* "to" the length: the end */
    if (from < 0 || from >= a->frames || to >= a->frames || to < from)
        return MCIERR_OUTOFRANGE;
    if (a->mode == MCI_MODE_PAUSE && !(f & (MCI_FROM | MCI_TO))) {     /* go on */
        if (f & MCI_NOTIFY)
            drop_owed(a, MCI_NOTIFY_SUPERSEDED), a->notify = (HWND)p->dwCallback, a->owed = 1;
        set_mode(a, MCI_MODE_PLAY);
        return 0;
    }
    play_stop(a);
    drop_owed(a, f & MCI_NOTIFY ? MCI_NOTIFY_SUPERSEDED : MCI_NOTIFY_ABORTED);
    if (from == a->frames - 1 && !(f & MCI_FROM) && to == from)
        from = 0;                       /* at the end: play from the start */
    a->from = from;
    a->to = to;
    a->flags = f;
    a->clock_told = 0;
    clock_set(a, frame_to_ms(a, from), 0);
    a->mode = MCI_MODE_PLAY;
    /* with the video off SE leaves its window hidden */
    if (!(f & MCI_MCIAVI_PLAY_FULLSCREEN) && a->vs && a->video_on && !a->user && a->stage && !IsWindowVisible(a->stage))
        ShowWindow(a->stage, SW_SHOWNA);
    if (f & MCI_NOTIFY)
        a->notify = (HWND)p->dwCallback, a->owed = 1;
    if (f & MCI_WAIT) {
        DWORD r = play_run(a);
        if (a->owed)
            drop_owed(a, r);
        return 0;
    }
    DWORD tid;
    a->thread = CreateThread(NULL, 0, play_thread, a, 0, &tid);
    if (!a->thread) {
        a->mode = MCI_MODE_STOP;
        a->owed = 0;
        return MCIERR_OUT_OF_MEMORY;
    }
    return 0;
}

static MCIERROR do_status(struct avi *a, DWORD f, MCI_DGV_STATUS_PARMSW *p)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (!(f & MCI_STATUS_ITEM))
        return MCIERR_MISSING_PARAMETER;
    switch (p->dwItem) {
    case MCI_STATUS_LENGTH: p->dwReturn = to_fmt(a, a->f ? a->frames : 0); break;
    case MCI_STATUS_POSITION: p->dwReturn = f & MCI_STATUS_START ? 0 : to_fmt(a, a->pos); break;
    case MCI_W98_STATUS_CLOCK: p->dwReturn = play_clock(a); break;
    case MCI_STATUS_MODE: p->dwReturn = a->f ? a->mode : MCI_MODE_NOT_READY; break;
    case MCI_STATUS_READY: p->dwReturn = TRUE; break;
    case MCI_STATUS_MEDIA_PRESENT: p->dwReturn = a->f != NULL; break;
    case MCI_STATUS_TIME_FORMAT: p->dwReturn = a->timefmt; break;
    case MCI_STATUS_NUMBER_OF_TRACKS:
    case MCI_STATUS_CURRENT_TRACK: p->dwReturn = 1; break;
    case MCI_DGV_STATUS_HWND: p->dwReturn = (DWORD_PTR)(a->user ? a->user : a->stage); break;
    case MCI_DGV_STATUS_FRAME_RATE: p->dwReturn = a->scale ? (DWORD)((u64)a->rate * 1000 / a->scale) : 0; break;
    case MCI_DGV_STATUS_SPEED: p->dwReturn = 1000; break;
    case MCI_DGV_STATUS_AUDIO: p->dwReturn = a->audio_on && a->as ? MCI_ON : MCI_OFF; break;
    case MCI_DGV_STATUS_VIDEO: p->dwReturn = a->video_on ? MCI_ON : MCI_OFF; break;
    case MCI_DGV_STATUS_VOLUME: p->dwReturn = a->volume; break;
    case MCI_AVI_STATUS_FRAMES_SKIPPED: p->dwReturn = a->skipped; break;
    case MCI_AVI_STATUS_LAST_PLAY_SPEED: p->dwReturn = 1000; break;
    case MCI_AVI_STATUS_AUDIO_BREAKS: p->dwReturn = 0; break;
    default: return MCIERR_UNSUPPORTED_FUNCTION;
    }
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_caps(struct avi *a, DWORD f, MCI_GETDEVCAPS_PARMS *p)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (!(f & MCI_GETDEVCAPS_ITEM))
        return MCIERR_MISSING_PARAMETER;
    switch (p->dwItem) {
    case MCI_GETDEVCAPS_DEVICE_TYPE: p->dwReturn = MCI_DEVTYPE_DIGITAL_VIDEO; break;
    case MCI_GETDEVCAPS_HAS_AUDIO:
    case MCI_GETDEVCAPS_HAS_VIDEO:
    case MCI_GETDEVCAPS_USES_FILES:
    case MCI_GETDEVCAPS_COMPOUND_DEVICE:
    case MCI_GETDEVCAPS_CAN_PLAY:
    case MCI_DGV_GETDEVCAPS_CAN_STRETCH: p->dwReturn = TRUE; break;
    case MCI_GETDEVCAPS_CAN_RECORD:
    case MCI_GETDEVCAPS_CAN_EJECT:
    case MCI_GETDEVCAPS_CAN_SAVE:
    case MCI_DGV_GETDEVCAPS_CAN_REVERSE:
    case MCI_DGV_GETDEVCAPS_CAN_FREEZE:
    case MCI_DGV_GETDEVCAPS_CAN_LOCK:
    case MCI_DGV_GETDEVCAPS_CAN_STR_IN:
    case MCI_DGV_GETDEVCAPS_CAN_TEST:
    case MCI_DGV_GETDEVCAPS_HAS_STILL: p->dwReturn = FALSE; break;
    case MCI_DGV_GETDEVCAPS_PALETTES:
    case MCI_DGV_GETDEVCAPS_MAX_WINDOWS: p->dwReturn = 1; break;
    case MCI_DGV_GETDEVCAPS_MAXIMUM_RATE:
    case MCI_DGV_GETDEVCAPS_MINIMUM_RATE: p->dwReturn = 1000; break;
    default: return MCIERR_UNSUPPORTED_FUNCTION;
    }
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static void wcopy(WCHAR *d, const char *s, DWORD n)
{
    if (!d || !n)
        return;
    MultiByteToWideChar(CP_ACP, 0, s, -1, d, (int)n);
    d[n - 1] = 0;
}

static MCIERROR do_info(struct avi *a, DWORD f, MCI_DGV_INFO_PARMSW *p)
{
    if (!p || !p->lpstrReturn || !p->dwRetSize)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (f & MCI_INFO_PRODUCT)
        wcopy(p->lpstrReturn, "Video for Windows", p->dwRetSize);
    else if (f & MCI_INFO_FILE) {
        DWORD i = 0;
        for (; a->file[i] && i + 1 < p->dwRetSize; i++)
            p->lpstrReturn[i] = a->file[i];
        p->lpstrReturn[i] = 0;
    } else if (f & MCI_DGV_INFO_TEXT) {
        char t[256];
        if (!a->stage || !GetWindowTextA(a->stage, t, sizeof t))
            t[0] = 0;
        wcopy(p->lpstrReturn, t, p->dwRetSize);
    } else
        return MCIERR_MISSING_PARAMETER;
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_set(struct avi *a, DWORD f, MCI_DGV_SET_PARMS *p)
{
    if (f & ~(MCI_NOTIFY | MCI_WAIT) && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (f & MCI_SET_TIME_FORMAT) {
        if (p->dwTimeFormat != MCI_FORMAT_FRAMES && p->dwTimeFormat != MCI_FORMAT_MILLISECONDS)
            return MCIERR_BAD_TIME_FORMAT;
        a->timefmt = p->dwTimeFormat;
    }
    if (f & MCI_SET_AUDIO && f & (MCI_SET_ON | MCI_SET_OFF))
        a->audio_on = (f & MCI_SET_ON) != 0;
    if (f & MCI_SET_VIDEO && f & (MCI_SET_ON | MCI_SET_OFF))
        a->video_on = (f & MCI_SET_ON) != 0;
    if (f & MCI_DGV_SET_SPEED && p->dwSpeed != 1000)
        return MCIERR_OUTOFRANGE;
    if (f & (MCI_SET_DOOR_OPEN | MCI_SET_DOOR_CLOSED | MCI_DGV_SET_SEEK_EXACTLY | MCI_DGV_SET_FILEFORMAT))
        return MCIERR_UNSUPPORTED_FUNCTION;
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_setaudio(struct avi *a, DWORD f, MCI_DGV_SETAUDIO_PARMSW *p)
{
    if (f & (MCI_SET_ON | MCI_SET_OFF))
        a->audio_on = (f & MCI_SET_ON) != 0;
    if (f & MCI_DGV_SETAUDIO_ITEM) {
        if (!p)
            return MCIERR_NULL_PARAMETER_BLOCK;
        if (p->dwItem != MCI_DGV_SETAUDIO_VOLUME || !(f & MCI_DGV_SETAUDIO_VALUE))
            return MCIERR_UNSUPPORTED_FUNCTION;
        if (p->dwValue > 1000)
            return MCIERR_OUTOFRANGE;
        a->volume = p->dwValue;         /* from the next play on */
    }
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_window(struct avi *a, DWORD f, MCI_DGV_WINDOW_PARMSW *p)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (f & MCI_DGV_WINDOW_HWND) {
        HWND w = p->hWnd == MCI_DGV_WINDOW_DEFAULT ? NULL : p->hWnd;
        if (w && !IsWindow(w))
            return MCIERR_NO_WINDOW;
        EnterCriticalSection(&a->cs);
        a->user = w;
        if (w && a->stage)
            ShowWindow(a->stage, SW_HIDE);
        RECT r;
        if (w && GetClientRect(w, &r))
            SetRect(&a->dst, 0, 0, r.right, r.bottom);
        else
            SetRect(&a->dst, 0, 0, a->src.right, a->src.bottom);
        LeaveCriticalSection(&a->cs);
        if (w)
            InvalidateRect(w, NULL, FALSE);
    }
    if (f & MCI_DGV_WINDOW_STATE) {
        HWND w = a->user ? a->user : a->stage;
        if (w)
            ShowWindow(w, (int)p->nCmdShow);
    }
    if (f & MCI_DGV_WINDOW_TEXT && a->stage) {
        char t[256] = "";
        if (p->lpstrText)
            WideCharToMultiByte(CP_ACP, 0, p->lpstrText, -1, t, sizeof t, NULL, NULL);
        SetWindowTextA(a->stage, t);
    }
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_put(struct avi *a, DWORD f, MCI_DGV_RECT_PARMS *p)
{
    if (f & MCI_DGV_RECT && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    EnterCriticalSection(&a->cs);
    if (f & MCI_DGV_PUT_DESTINATION) {
        RECT r;
        if (f & MCI_DGV_RECT)
            a->dst = p->rc;
        else if (GetClientRect(a->user ? a->user : a->stage, &r))
            SetRect(&a->dst, 0, 0, r.right, r.bottom);
    }
    if (f & MCI_DGV_PUT_SOURCE) {
        if (f & MCI_DGV_RECT)
            a->src = p->rc;
        else if (a->vfmt)
            SetRect(&a->src, 0, 0, a->vfmt->biWidth, iabs_(a->vfmt->biHeight));
    }
    LeaveCriticalSection(&a->cs);
    if (f & MCI_DGV_PUT_WINDOW && a->stage) {
        if (f & MCI_DGV_RECT) {
            RECT r = { p->rc.left, p->rc.top, p->rc.left + p->rc.right, p->rc.top + p->rc.bottom };
            if (f & MCI_DGV_PUT_CLIENT)
                AdjustWindowRect(&r, (DWORD)GetWindowLongA(a->stage, GWL_STYLE), FALSE);
            MoveWindow(a->stage, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
        }
    }
    if (f & (MCI_DGV_PUT_FRAME | MCI_DGV_PUT_VIDEO))
        return MCIERR_UNSUPPORTED_FUNCTION;
    HWND w = out_window(a);
    if (w)
        InvalidateRect(w, NULL, FALSE);
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_where(struct avi *a, DWORD f, MCI_DGV_RECT_PARMS *p)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    RECT r;
    if (f & MCI_DGV_WHERE_MAX) {
        SetRect(&p->rc, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    } else if (f & MCI_DGV_WHERE_DESTINATION)
        p->rc = a->dst;
    else if (f & MCI_DGV_WHERE_SOURCE)
        p->rc = a->src;
    else if (f & MCI_DGV_WHERE_WINDOW && a->stage && GetWindowRect(a->stage, &r))
        SetRect(&p->rc, r.left, r.top, r.right - r.left, r.bottom - r.top);
    else
        return MCIERR_UNSUPPORTED_FUNCTION;
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_update(struct avi *a, DWORD f, MCI_DGV_UPDATE_PARMS *p)
{
    if (!p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    if (!(f & MCI_DGV_UPDATE_HDC) || !p->hDC)
        return MCIERR_MISSING_PARAMETER;
    if (a->vs && a->decoded < 0)
        show_frame(a, a->pos, 0);
    EnterCriticalSection(&a->cs);
    if (a->decoded >= 0)
        redraw(a, p->hDC, f & MCI_DGV_RECT ? &p->rc : &a->dst);
    LeaveCriticalSection(&a->cs);
    done_now(a, f, (DWORD_PTR)p);
    return 0;
}

static MCIERROR do_close(struct avi *a, DWORD f, MCI_GENERIC_PARMS *p)
{
    play_stop(a);
    drop_owed(a, MCI_NOTIFY_ABORTED);
    done_now(a, f, (DWORD_PTR)p);
    if (a->stage)
        DestroyWindow(a->stage);
    a->stage = NULL;
    close_file(a);
    return 0;
}

static MCIERROR command(struct avi *a, UINT m, DWORD f, DWORD_PTR p)
{
    if (f & MCI_NOTIFY && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    switch (m) {
    case MCI_OPEN_DRIVER: return do_open(a, f, (MCI_DGV_OPEN_PARMSW *)p);
    case MCI_CLOSE_DRIVER: return do_close(a, f, (MCI_GENERIC_PARMS *)p);
    case MCI_PLAY: return do_play(a, f, (MCI_DGV_PLAY_PARMS *)p);
    case MCI_STATUS: return do_status(a, f, (MCI_DGV_STATUS_PARMSW *)p);
    case MCI_GETDEVCAPS: return do_caps(a, f, (MCI_GETDEVCAPS_PARMS *)p);
    case MCI_INFO: return do_info(a, f, (MCI_DGV_INFO_PARMSW *)p);
    case MCI_SET: return do_set(a, f, (MCI_DGV_SET_PARMS *)p);
    case MCI_SETAUDIO: return do_setaudio(a, f, (MCI_DGV_SETAUDIO_PARMSW *)p);
    case MCI_WINDOW: return do_window(a, f, (MCI_DGV_WINDOW_PARMSW *)p);
    case MCI_PUT: return do_put(a, f, (MCI_DGV_RECT_PARMS *)p);
    case MCI_WHERE: return do_where(a, f, (MCI_DGV_RECT_PARMS *)p);
    case MCI_UPDATE: return do_update(a, f, (MCI_DGV_UPDATE_PARMS *)p);
    case MCI_STOP:
        play_stop(a);
        drop_owed(a, MCI_NOTIFY_ABORTED);
        done_now(a, f, p);
        return 0;
    case MCI_PAUSE:
        if (a->mode == MCI_MODE_PLAY)
            set_mode(a, MCI_MODE_PAUSE);
        done_now(a, f, p);
        return 0;
    case MCI_RESUME:
        if (a->mode == MCI_MODE_PAUSE)
            set_mode(a, MCI_MODE_PLAY);
        done_now(a, f, p);
        return 0;
    case MCI_CUE:
        done_now(a, f, p);
        return 0;
    case MCI_SEEK: {
        MCI_SEEK_PARMS *s = (MCI_SEEK_PARMS *)p;
        if (!a->f)
            return MCIERR_UNSUPPORTED_FUNCTION;
        LONG k = f & MCI_SEEK_TO_START ? 0 : f & MCI_SEEK_TO_END ? a->frames - 1 : s && f & MCI_TO ? from_fmt(a, s->dwTo) : -1;
        if (k == a->frames && f & MCI_TO)
            k = a->frames - 1;
        if (k < 0)
            return MCIERR_MISSING_PARAMETER;
        if (k >= a->frames)
            return MCIERR_OUTOFRANGE;
        play_stop(a);
        drop_owed(a, MCI_NOTIFY_ABORTED);
        HWND w = out_window(a);
        show_frame(a, k, w && IsWindowVisible(w));
        done_now(a, f, p);
        return 0;
    }
    case MCI_STEP: {
        MCI_DGV_STEP_PARMS *s = (MCI_DGV_STEP_PARMS *)p;
        if (!a->vs)
            return MCIERR_UNSUPPORTED_FUNCTION;
        LONG n = f & MCI_DGV_STEP_FRAMES && s ? (LONG)s->dwFrames : 1, k = a->pos + (f & MCI_DGV_STEP_REVERSE ? -n : n);
        play_stop(a);
        drop_owed(a, MCI_NOTIFY_ABORTED);
        HWND w = out_window(a);
        show_frame(a, k < 0 ? 0 : k >= a->frames ? a->frames - 1 : k, w && IsWindowVisible(w));
        done_now(a, f, p);
        return 0;
    }
    case MCI_REALIZE: {
        HWND w = out_window(a);
        HDC dc = GetDC(w);
        DrawDibRealize(a->dd, dc, (f & MCI_DGV_REALIZE_BKGD) != 0);
        ReleaseDC(w, dc);
        done_now(a, f, p);
        return 0;
    }
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

EXPORT LRESULT WINAPI DriverProc(DWORD_PTR id, HDRVR h, UINT m, LPARAM p1, LPARAM p2)
{
    struct avi *a = (struct avi *)id;
    switch (m) {
    case DRV_LOAD: case DRV_FREE: case DRV_ENABLE: case DRV_DISABLE:
        return 1;
    case DRV_OPEN: {
        MCI_OPEN_DRIVER_PARMS *o = (MCI_OPEN_DRIVER_PARMS *)p2;
        if (!o)
            return 1;                   /* opened to be configured */
        a = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *a);
        if (!a)
            return 0;
        InitializeCriticalSection(&a->cs);
        InitializeCriticalSection(&a->clock_cs);
        a->id = o->wDeviceID;
        a->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
        a->dd = DrawDibOpen();
        a->decoded = -1;
        a->timefmt = MCI_FORMAT_FRAMES;
        a->audio_on = a->video_on = 1;
        a->volume = 1000;
        a->mode = MCI_MODE_STOP;
        o->wType = MCI_DEVTYPE_DIGITAL_VIDEO;
        o->wCustomCommandTable = MCI_NO_COMMAND_TABLE;
        mciSetDriverData(a->id, (DWORD_PTR)a);
        return (LRESULT)a;
    }
    case DRV_CLOSE:
        if (id > 1) {
            if (a->f || a->stage)
                do_close(a, 0, NULL);
            DrawDibClose(a->dd);
            CloseHandle(a->wake);
            DeleteCriticalSection(&a->cs);
            DeleteCriticalSection(&a->clock_cs);
            HeapFree(GetProcessHeap(), 0, a);
        }
        return 1;
    case DRV_QUERYCONFIGURE:
        return 0;
    case DRV_CONFIGURE:
        return DRVCNF_OK;
    }
    if (m == MCI_DRV_STRING)
        return id > 1 ? (LRESULT)mciavi_string(a->id, (struct mci_string *)p2) : MCIERR_INVALID_DEVICE_ID;
    if (m >= DRV_MCI_FIRST && m <= DRV_MCI_LAST)
        return id > 1 ? (LRESULT)command(a, m, (DWORD)p1, (DWORD_PTR)p2) : MCIERR_INVALID_DEVICE_ID;
    return DefDriverProc(id, h, m, p1, p2);
}
