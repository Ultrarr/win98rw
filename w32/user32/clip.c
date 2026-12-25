/* USER32.DLL for win98rw: the clipboard.
 * One clipboard for all processes (USER32's data is shared): up to 16
 * formats, the memory ones copied to the shared heap, the GDI ones
 * (bitmap, palette, metafiles) kept as handles, which GDI32 shares.
 * As the SDK describes: the window that empties the clipboard owns it;
 * SetClipboardData with no handle promises the format (WM_RENDERFORMAT
 * when it is asked for, WM_RENDERALLFORMATS when the owner goes,
 * WM_DESTROYCLIPBOARD when it is emptied again); CF_TEXT, CF_OEMTEXT and
 * CF_UNICODETEXT are made from each other on request; a clipboard viewer
 * chain gets WM_DRAWCLIPBOARD after a change.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define NCLIP 16
static struct { UINT fmt; HANDLE h; u8 promised; } clip[NCLIP];
static int clip_open;
static DWORD clip_pid;                  /* the process that has it open */
static DWORD clip_tid;              /* the thread that has it open */
static HWND clip_opener, clip_owner, clip_viewer;
static u8 clip_changed;
static DWORD clip_seq;

static int gdi_format(UINT f)
{
    return f == CF_BITMAP || f == CF_PALETTE || f == CF_ENHMETAFILE || f == CF_METAFILEPICT ||
           f == CF_DSPBITMAP || f == CF_DSPENHMETAFILE || f == CF_DSPMETAFILEPICT;
}

/* memory with a METAFILEPICT, whose metafile the clipboard has too */
static int picture_format(UINT f) { return f == CF_METAFILEPICT || f == CF_DSPMETAFILEPICT; }

static void clip_drop(int i)
{
    if (clip[i].h) {
        if (picture_format(clip[i].fmt)) {
            DeleteMetaFile(((METAFILEPICT *)clip[i].h)->hMF);
            mem_free(clip[i].h);
        } else if (gdi_format(clip[i].fmt))
            clip[i].fmt == CF_ENHMETAFILE || clip[i].fmt == CF_DSPENHMETAFILE ? DeleteEnhMetaFile(clip[i].h)
                                                                              : DeleteObject(clip[i].h);
        else
            mem_free(clip[i].h);
    }
    clip[i].fmt = 0;
    clip[i].h = NULL;
    clip[i].promised = 0;
}

static int clip_find(UINT f)
{
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt == f)
            return i;
    return -1;
}

EXPORT BOOL WINAPI OpenClipboard(HWND h)
{
    if (clip_open && clip_tid != GetCurrentThreadId())
        return fail(ERROR_ACCESS_DENIED);
    clip_open = 1;
    clip_tid = GetCurrentThreadId();
    clip_pid = GetCurrentProcessId();
    clip_opener = h;
    return TRUE;
}

/* a process (tid 0) or a thread ended with the clipboard open: others get it */
PROCESS_END void clip_end(DWORD pid, DWORD tid)
{
    if (clip_open && (tid ? clip_tid == tid : clip_pid == pid))
        clip_open = 0;
}

EXPORT BOOL WINAPI CloseClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId())
        return fail(ERROR_CLIPBOARD_NOT_OPEN);
    clip_open = 0;
    clip_tid = 0;
    if (clip_changed) {
        clip_changed = 0;
        if (clip_viewer && IsWindow(clip_viewer))
            SendMessageA(clip_viewer, WM_DRAWCLIPBOARD, 0, 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI EmptyClipboard(void)
{
    if (!clip_open || clip_tid != GetCurrentThreadId())
        return fail(ERROR_CLIPBOARD_NOT_OPEN);
    if (clip_owner && IsWindow(clip_owner))
        SendMessageA(clip_owner, WM_DESTROYCLIPBOARD, 0, 0);
    for (int i = 0; i < NCLIP; i++)
        if (clip[i].fmt)
            clip_drop(i);
    clip_owner = clip_opener;
    clip_changed = 1;
    clip_seq++;
    return TRUE;
}

EXPORT HANDLE WINAPI SetClipboardData(UINT f, HANDLE h)
{
    if (!f || (!clip_open && !h)) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int k = clip_find(f);
    if (k < 0)
        k = clip_find(0);
    if (k < 0) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    HANDLE c = NULL;
    if (h && gdi_format(f) && !picture_format(f))
        c = gdi_share(h);           /* the GDI object itself goes to the clipboard */
    else if (h) {                   /* memory: copied where every process reads it */
        SIZE_T n = GlobalSize(h);
        if (n == (SIZE_T)-1)
            n = 0;
        if (picture_format(f) && n < sizeof(METAFILEPICT)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        c = mem_alloc((unsigned)n);
        if (!c)
            return NULL;
        memcpy(c, GlobalLock(h), (unsigned)n);
        GlobalUnlock(h);
        GlobalFree(h);
        if (picture_format(f))
            gdi_share(((METAFILEPICT *)c)->hMF);
    }
    if (clip[k].fmt == f)
        clip_drop(k);
    clip[k].fmt = f;
    clip[k].h = c;
    clip[k].promised = !h;
    clip_changed = 1;
    clip_seq++;
    return c ? c : h;
}

/* CF_TEXT, CF_OEMTEXT and CF_UNICODETEXT from one another */
static HANDLE clip_text(UINT want)
{
    static const UINT order[3] = { CF_UNICODETEXT, CF_TEXT, CF_OEMTEXT };
    for (int j = 0; j < 3; j++) {
        int i = order[j] == want ? -1 : clip_find(order[j]);
        if (i < 0 || !clip[i].h)
            continue;
        UINT from = order[j];
        WCHAR *w;
        int wn;
        if (from == CF_UNICODETEXT) {
            w = clip[i].h;
            wn = lstrlenW(w) + 1;
        } else {
            const char *s = clip[i].h;
            UINT cp = from == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            wn = MultiByteToWideChar(cp, 0, s, -1, NULL, 0);
            if (!(w = mem_alloc((unsigned)wn * 2)))
                return NULL;
            MultiByteToWideChar(cp, 0, s, -1, w, wn);
        }
        void *out;
        unsigned n;
        if (want == CF_UNICODETEXT) {
            n = (unsigned)wn * 2;
            if ((out = mem_alloc(n)))
                memcpy(out, w, n);
        } else {
            UINT cp = want == CF_OEMTEXT ? CP_OEMCP : CP_ACP;
            n = (unsigned)WideCharToMultiByte(cp, 0, w, wn, NULL, 0, NULL, NULL);
            if ((out = mem_alloc(n ? n : 1)))
                WideCharToMultiByte(cp, 0, w, wn, out, (int)n, NULL, NULL);
        }
        if (w != clip[i].h)
            mem_free(w);
        int k = clip_find(0);
        if (!out || k < 0) {
            mem_free(out);
            return NULL;
        }
        clip[k].fmt = want;         /* kept until the clipboard is emptied */
        clip[k].h = out;
        return out;
    }
    return NULL;
}

EXPORT HANDLE WINAPI GetClipboardData(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId()) {
        SetLastError(ERROR_CLIPBOARD_NOT_OPEN);
        return NULL;
    }
    int i = clip_find(f);
    if (i >= 0 && clip[i].promised && clip_owner && IsWindow(clip_owner)) {
        clip_open = 0;              /* the owner opens it to put the data */
        SendMessageA(clip_owner, WM_RENDERFORMAT, f, 0);
        clip_open = 1;
        clip_tid = GetCurrentThreadId();
        i = clip_find(f);
    }
    if (i >= 0)
        return clip[i].h;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_text(f);
    return NULL;
}

EXPORT BOOL WINAPI IsClipboardFormatAvailable(UINT f)
{
    if (clip_find(f) >= 0)
        return TRUE;
    if (f == CF_TEXT || f == CF_OEMTEXT || f == CF_UNICODETEXT)
        return clip_find(CF_TEXT) >= 0 || clip_find(CF_OEMTEXT) >= 0 || clip_find(CF_UNICODETEXT) >= 0;
    return FALSE;
}
EXPORT int WINAPI CountClipboardFormats(void) { int n = 0; for (int i = 0; i < NCLIP; i++) n += clip[i].fmt != 0; return n; }
EXPORT UINT WINAPI EnumClipboardFormats(UINT f)
{
    if (!clip_open || clip_tid != GetCurrentThreadId())
        return fail(ERROR_CLIPBOARD_NOT_OPEN);
    int found = f == 0;
    for (int i = 0; i < NCLIP; i++) {
        if (!clip[i].fmt) continue;
        if (found) return clip[i].fmt;
        if (clip[i].fmt == f) found = 1;
    }
    return fail(ERROR_SUCCESS);
}
EXPORT int WINAPI GetPriorityClipboardFormat(UINT *list, int n)
{
    if (!CountClipboardFormats())
        return 0;
    for (int i = 0; i < n; i++)
        if (IsClipboardFormatAvailable(list[i]))
            return (int)list[i];
    return -1;
}
EXPORT HWND WINAPI GetClipboardOwner(void) { return clip_owner && IsWindow(clip_owner) ? clip_owner : NULL; }
EXPORT HWND WINAPI GetOpenClipboardWindow(void) { return clip_open ? clip_opener : NULL; }
EXPORT DWORD WINAPI GetClipboardSequenceNumber(void) { return clip_seq; }

EXPORT int WINAPI GetClipboardFormatNameA(UINT f, LPSTR out, int n)
{
    const char *s = f >= 0xC000 ? regmsg_name(f) : NULL;
    if (!s || !out || n <= 0)
        return fail(ERROR_INVALID_PARAMETER);
    lstrcpynA(out, s, n);
    return lstrlenA(out);
}

/* the clipboard viewer chain: each viewer passes WM_DRAWCLIPBOARD and
 * WM_CHANGECBCHAIN on to the one SetClipboardViewer gave it */
EXPORT HWND WINAPI SetClipboardViewer(HWND h)
{
    HWND prev = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    clip_viewer = h;
    if (h)
        SendMessageA(h, WM_DRAWCLIPBOARD, 0, 0);
    return prev;
}
EXPORT HWND WINAPI GetClipboardViewer(void) { return clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL; }
EXPORT BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND v = clip_viewer && IsWindow(clip_viewer) ? clip_viewer : NULL;
    if (v == remove)
        clip_viewer = next;
    else if (v)
        SendMessageA(v, WM_CHANGECBCHAIN, (WPARAM)remove, (LPARAM)next);
    return TRUE;
}

/* wnd.c: window w is destroyed: promised formats are rendered first, the
 * viewer chain loses it */
PROCESS_END void clip_window_gone(HWND w)
{
    if (w == clip_owner) {
        int promised = 0;
        for (int i = 0; i < NCLIP; i++)
            promised |= clip[i].fmt && clip[i].promised;
        if (promised && !clip_open) {
            SendMessageA(w, WM_RENDERALLFORMATS, 0, 0);
            clip_open = 0;
        }
        for (int i = 0; i < NCLIP; i++)
            if (clip[i].fmt && clip[i].promised)
                clip_drop(i);
        clip_owner = NULL;
    }
    if (w == clip_viewer)
        clip_viewer = NULL;
    if (w == clip_opener && clip_open)
        clip_open = 0;
}
