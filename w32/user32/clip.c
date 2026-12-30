/* USER32.DLL for win98rw: the clipboard, as Windows 98 SE has it
 * (docs/testing/win32.md "The clipboard").
 * One clipboard for all processes (USER32's data is shared). Memory is
 * copied to the shared heap, and GetClipboardData gives each caller a new
 * copy in its own; GDI objects go in as they are, GDI32 shares them. The
 * window that empties the clipboard owns it. SetClipboardData with no
 * handle promises the format: WM_RENDERFORMAT when it is asked for,
 * WM_RENDERALLFORMATS when the owner goes, WM_DESTROYCLIPBOARD when it is
 * emptied again. CloseClipboard adds the formats that can be made from
 * those there (made_from): CF_UNICODETEXT is not among them. The viewer
 * chain gets WM_DRAWCLIPBOARD after a change. No call sets an error.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define NCLIP 64
enum { MEMORY, PROMISED = 1, MADE = 2 };        /* MADE: from another format, h comes when it is asked for */
static struct clip { u16 fmt; u8 how; unsigned n; HANDLE h; } clip[NCLIP];      /* in the order they came; n: bytes of memory */
static int nclip;
static int clip_open;
static DWORD clip_pid, clip_tid;        /* the process and the thread that have it open */
static HWND clip_opener, clip_owner, clip_viewer;
static u8 clip_changed;                 /* since it was opened: the viewers hear of it at the end */
static DWORD clip_seq;

/* the copies that GetClipboardData gave a process: freed when it asks for
 * something after the clipboard was emptied */
#define NGIVEN 32
static struct { DWORD pid, emptied; HGLOBAL h; } given[NGIVEN];
static DWORD clip_emptied;

static int is_open(void) { return clip_open && clip_tid == GetCurrentThreadId(); }
static HWND living(HWND h) { return h && IsWindow(h) ? h : NULL; }

static int gdi_format(UINT f)
{
    return f == CF_BITMAP || f == CF_PALETTE || f == CF_ENHMETAFILE || f == CF_METAFILEPICT ||
           f == CF_DSPBITMAP || f == CF_DSPENHMETAFILE || f == CF_DSPMETAFILEPICT;
}

/* memory with a METAFILEPICT, whose metafile the clipboard has too */
static int picture_format(UINT f) { return f == CF_METAFILEPICT || f == CF_DSPMETAFILEPICT; }

/* the format that f is made from when the clipboard is closed */
static UINT made_from(UINT f)
{
    switch (f) {
    case CF_LOCALE: case CF_OEMTEXT: return CF_TEXT;
    case CF_TEXT: return CF_OEMTEXT;
    case CF_METAFILEPICT: return CF_ENHMETAFILE;
    case CF_ENHMETAFILE: return CF_METAFILEPICT;
    case CF_BITMAP: return CF_DIB;
    case CF_DIB: return CF_BITMAP;
    }
    return 0;
}

static void data_free(UINT f, HANDLE h)
{
    if (!h)
        return;
    if (picture_format(f))
        DeleteMetaFile(((METAFILEPICT *)h)->hMF);
    if (!gdi_format(f) || picture_format(f))
        mem_free(h);
    else if (f == CF_ENHMETAFILE || f == CF_DSPENHMETAFILE)
        DeleteEnhMetaFile(h);
    else
        DeleteObject(h);
}

static struct clip *clip_find(UINT f)
{
    for (int i = 0; i < nclip; i++)
        if (clip[i].fmt == f)
            return &clip[i];
    return NULL;
}

static struct clip *clip_add(UINT f, int how)
{
    if (nclip == NCLIP)
        return NULL;
    clip[nclip] = (struct clip){ (u16)f, (u8)how, 0, NULL };
    return &clip[nclip++];
}

static void clip_drop(struct clip *c)
{
    data_free(c->fmt, c->h);
    memmove(c, c + 1, (unsigned)((u8 *)&clip[nclip--] - (u8 *)(c + 1)));
}

static void clip_drop_all(void)
{
    while (nclip)
        clip_drop(&clip[nclip - 1]);
    clip_emptied++;
    clip_changed = 1;
    clip_seq++;
}

/* what was made from format f is made again when it is asked for */
static void clip_stale(UINT f)
{
    for (int i = 0; i < nclip; i++)
        if (clip[i].how == MADE && made_from(clip[i].fmt) == f) {
            data_free(clip[i].fmt, clip[i].h);
            clip[i].h = NULL;
        }
}

static void clip_draw(void)
{
    static int notifying;
    clip_changed = 0;
    if (!notifying && living(clip_viewer)) {
        /* A viewer may itself empty and close the clipboard. */
        notifying = 1;
        SendMessageA(clip_viewer, WM_DRAWCLIPBOARD, (WPARAM)living(clip_owner), 0);
        notifying = 0;
    }
}

/* It stays open for the window it was opened with: another thread that
 * opens it with this one has it from then on */
EXPORT BOOL WINAPI OpenClipboard(HWND h)
{
    if (h && !IsWindow(h))
        return FALSE;
    if (clip_open && h != clip_opener && (!clip_opener || IsWindow(clip_opener)))
        return FALSE;
    clip_open = 1;
    clip_tid = GetCurrentThreadId();
    clip_pid = GetCurrentProcessId();
    clip_opener = h;
    return TRUE;
}

/* a process (tid 0) or a thread ended with the clipboard open: that empties it */
PROCESS_END void clip_end(DWORD pid, DWORD tid)
{
    if (!tid)
        for (int i = 0; i < NGIVEN; i++)
            if (given[i].pid == pid)
                given[i].pid = 0;       /* they went with its heap */
    if (!clip_open || (tid ? clip_tid != tid : clip_pid != pid))
        return;
    clip_drop_all();
    clip_owner = NULL;
    clip_open = 0;
}

EXPORT BOOL WINAPI CloseClipboard(void)
{
    if (!is_open())
        return FALSE;
    for (int i = 0, n = nclip; i < n; i++) {
        static const u8 made[] = { CF_LOCALE, CF_TEXT, CF_OEMTEXT, CF_METAFILEPICT, CF_ENHMETAFILE, CF_BITMAP, CF_DIB };
        for (unsigned k = 0; k < sizeof made; k++)
            if (made_from(made[k]) == clip[i].fmt && !clip_find(made[k]))
                clip_add(made[k], MADE);
    }
    clip_open = 0;
    clip_tid = 0;
    if (clip_changed)
        clip_draw();
    return TRUE;
}

EXPORT BOOL WINAPI EmptyClipboard(void)
{
    if (!is_open())
        return FALSE;
    if (living(clip_owner))
        SendMessageA(clip_owner, WM_DESTROYCLIPBOARD, 0, 0);
    clip_drop_all();
    clip_owner = clip_opener;
    return TRUE;
}

/* Any thread may, while the clipboard is open: the owner answers
 * WM_RENDERFORMAT while another has it. The memory is copied and stays the
 * program's: many look into it afterwards. */
EXPORT HANDLE WINAPI SetClipboardData(UINT f, HANDLE h)
{
    f &= 0xFFFF;
    if (!f || !clip_open)
        return NULL;
    if (nclip == NCLIP && !clip_find(f))
        return NULL;
    HANDLE c = NULL;
    unsigned size = 0;
    if (h && gdi_format(f) && !picture_format(f)) {
        const int kind = f == CF_PALETTE ? OBJ_PAL : f == CF_ENHMETAFILE || f == CF_DSPENHMETAFILE ? OBJ_ENHMETAFILE : OBJ_BITMAP;
        if ((int)GetObjectType(h) != kind)
            return NULL;
        c = gdi_share(h);               /* the object itself */
    } else if (h) {
        const SIZE_T n = GlobalSize(h);
        if (!n || n == (SIZE_T)-1 || (picture_format(f) && n < sizeof(METAFILEPICT)))
            return NULL;
        const void *p = GlobalLock(h);
        if (!p)
            return NULL;
        if ((c = mem_alloc(size = (unsigned)n)) != NULL)
            memcpy(c, p, size);
        GlobalUnlock(h);
        if (!c)
            return NULL;
        if (picture_format(f))
            gdi_share(((METAFILEPICT *)c)->hMF);
    }
    struct clip *k = clip_find(f);
    if (!k && !(k = clip_add(f, 0))) {
        if (c && !gdi_format(f))
            mem_free(c);
        return NULL;
    }
    if (k->h != c)
        data_free(f, k->h);
    k->h = c;
    k->n = size;
    k->how = h ? MEMORY : PROMISED;
    clip_stale(f);
    clip_changed = 1;
    clip_seq++;
    return h;
}

/* CF_TEXT from CF_OEMTEXT or the other way */
static HANDLE other_text(const char *s, unsigned n, int to_oem)
{
    char *out = mem_alloc(n);
    if (out)
        to_oem ? CharToOemBuffA(s, out, n) : OemToCharBuffA(s, out, n);
    return out;
}

/* a bitmap as a DIB: of its own depth up to 8 bits, else of 24 */
static HANDLE bitmap_dib(HBITMAP b, unsigned *n)
{
    BITMAP bm;
    if (GetObjectA(b, sizeof bm, &bm) < (int)sizeof bm)
        return NULL;
    const int bpp = bm.bmBitsPixel <= 8 ? bm.bmBitsPixel : 24, colors = bpp <= 8 ? 1 << bpp : 0;
    const unsigned bits = (unsigned)(((bm.bmWidth * bpp + 31) >> 5) * 4 * bm.bmHeight);
    BITMAPINFO *bi = mem_alloc(*n = sizeof(BITMAPINFOHEADER) + (unsigned)colors * 4 + bits);
    if (!bi)
        return NULL;
    bi->bmiHeader = (BITMAPINFOHEADER){ .biSize = sizeof bi->bmiHeader, .biWidth = bm.bmWidth, .biHeight = bm.bmHeight,
                                        .biPlanes = 1, .biBitCount = (WORD)bpp, .biSizeImage = bits, .biClrUsed = (DWORD)colors };
    HDC dc = GetDC(NULL);
    GetDIBits(dc, b, 0, (UINT)bm.bmHeight, &bi->bmiColors[colors], bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    bi->bmiHeader.biClrUsed = (DWORD)colors;
    return bi;
}

static HANDLE dib_bitmap(const BITMAPINFO *bi, unsigned n)
{
    /* The clipboard holds a packed DIB. Check its variable-length parts
     * against the copy before asking GDI to read the pixels. */
    const BITMAPINFOHEADER *h = &bi->bmiHeader;
    if (n < sizeof *h || h->biSize < sizeof *h || h->biSize > n ||
        h->biWidth <= 0 || !h->biHeight || !h->biBitCount || h->biBitCount > 32)
        return NULL;
    unsigned colors = h->biClrUsed ? h->biClrUsed : h->biBitCount <= 8 ? 1u << h->biBitCount : 0;
    unsigned off = h->biSize;
    if (h->biCompression == BI_BITFIELDS) {
        if (n < sizeof *h + 12 || (off != sizeof *h && off < sizeof *h + 12))
            return NULL;
        if (off == sizeof *h)
            off += 12;
    }
    if (colors > (n - off) / 4)
        return NULL;
    off += colors * 4;
    if (h->biCompression == BI_RGB || h->biCompression == BI_BITFIELDS) {
        unsigned height = h->biHeight < 0 ? 0u - (unsigned)h->biHeight : (unsigned)h->biHeight;
        u64 pitch = (((u64)h->biWidth * h->biBitCount + 31) >> 5) * 4;
        if (pitch > n - off || height > (n - off) / (unsigned)pitch)
            return NULL;
    } else if (!h->biSizeImage || h->biSizeImage > n - off)
        return NULL;
    HDC dc = GetDC(NULL);
    HBITMAP b = CreateDIBitmap(dc, h, CBM_INIT, (const u8 *)h + off, bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    return b;
}

static HANDLE emf_picture(HENHMETAFILE e)
{
    ENHMETAHEADER eh;
    METAFILEPICT *mp = NULL;
    HDC dc = GetDC(NULL);
    const UINT n = GetWinMetaFileBits(e, 0, NULL, MM_ANISOTROPIC, dc);
    BYTE *b = n && GetEnhMetaFileHeader(e, sizeof eh, &eh) ? mem_alloc(n) : NULL;
    if (b && GetWinMetaFileBits(e, n, b, MM_ANISOTROPIC, dc) == n && (mp = mem_alloc(sizeof *mp)) != NULL) {
        mp->mm = MM_ANISOTROPIC;
        mp->xExt = eh.rclFrame.right - eh.rclFrame.left;        /* Windows 98 leaves 0 */
        mp->yExt = eh.rclFrame.bottom - eh.rclFrame.top;
        mp->hMF = gdi_share(SetMetaFileBitsEx(n, b));
    }
    mem_free(b);
    ReleaseDC(NULL, dc);
    return mp;
}

static HANDLE picture_emf(const METAFILEPICT *mp)
{
    const UINT n = GetMetaFileBitsEx(mp->hMF, 0, NULL);
    BYTE *b = n ? mem_alloc(n) : NULL;
    HANDLE e = b && GetMetaFileBitsEx(mp->hMF, n, b) == n ? SetWinMetaFileBits(n, b, NULL, mp) : NULL;
    mem_free(b);
    return e;
}

/* format f from what the clipboard has as made_from(f), n bytes; and n of what is made */
static HANDLE make_data(UINT f, HANDLE h, unsigned *n)
{
    DWORD *lang;
    HANDLE made = NULL;
    switch (f) {
    case CF_LOCALE:
        if ((lang = mem_alloc(*n = sizeof *lang)) != NULL)
            *lang = MAKELONG(GetUserDefaultLangID(), GetUserDefaultLangID());
        return lang;
    case CF_TEXT: case CF_OEMTEXT: return other_text(h, *n, f == CF_OEMTEXT);
    case CF_DIB: return bitmap_dib(h, n);
    case CF_METAFILEPICT: *n = sizeof(METAFILEPICT); return emf_picture(h);
    case CF_BITMAP: made = dib_bitmap(h, *n); break;
    case CF_ENHMETAFILE: made = picture_emf(h); break;
    }
    return made ? gdi_share(made) : NULL;
}

/* The owner puts a format it has promised while the clipboard stays open
 * for whoever asked; others run, so entries are looked up again after it */
static void clip_render(UINT f)
{
    const struct clip *c = clip_find(f);
    if (c && c->how == PROMISED && living(clip_owner)) {
        const u8 was = clip_changed;
        SendMessageA(clip_owner, WM_RENDERFORMAT, f, 0);
        clip_changed = was;             /* no news for the viewers */
    }
}

/* a copy for this process, of a size that divides by 32 */
static HGLOBAL give(const void *p, unsigned n)
{
    const DWORD pid = GetCurrentProcessId();
    int k = -1;
    for (int i = 0; i < NGIVEN; i++) {
        if (given[i].pid == pid && given[i].emptied != clip_emptied) {
            GlobalFree(given[i].h);
            given[i].pid = 0;
        }
        if (!given[i].pid)
            k = i;
    }
    HGLOBAL h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, (n + 31) & ~31u);
    if (!h)
        return NULL;
    memcpy((void *)h, p, n);
    if (k >= 0) {
        given[k].pid = pid;
        given[k].emptied = clip_emptied;
        given[k].h = h;
    }
    return h;
}

EXPORT HANDLE WINAPI GetClipboardData(UINT f)
{
    f &= 0xFFFF;
    if (!is_open())
        return NULL;
    clip_render(f);
    struct clip *c = clip_find(f);
    if (!c)
        return NULL;
    if (c->how == MADE && !c->h) {
        if (f != CF_LOCALE)
            clip_render(made_from(f));
        const struct clip *from = clip_find(made_from(f));
        unsigned n = from ? from->n : 0;
        HANDLE h = f == CF_LOCALE || (from && from->h) ? make_data(f, from ? from->h : NULL, &n) : NULL;
        if (!(c = clip_find(f)) || c->how != MADE) {
            data_free(f, h);
            return NULL;
        }
        c->h = h;
        c->n = n;
    }
    return !c->h || (gdi_format(f) && !picture_format(f)) ? c->h : give(c->h, c->n);
}

EXPORT BOOL WINAPI IsClipboardFormatAvailable(UINT f) { return (f & 0xFFFF) && clip_find(f & 0xFFFF); }
EXPORT int WINAPI CountClipboardFormats(void) { return nclip; }
EXPORT UINT WINAPI EnumClipboardFormats(UINT f)
{
    if (!is_open())
        return 0;
    const struct clip *c = f ? clip_find(f & 0xFFFF) : clip;
    if (f && c)
        c++;
    return c && c < clip + nclip ? c->fmt : 0;
}
EXPORT int WINAPI GetPriorityClipboardFormat(UINT *list, int n)
{
    if (!nclip)
        return 0;
    for (int i = 0; i < n; i++)
        if (IsClipboardFormatAvailable(list[i]))
            return (int)list[i];
    return -1;
}
EXPORT HWND WINAPI GetClipboardOwner(void) { return living(clip_owner); }
EXPORT HWND WINAPI GetOpenClipboardWindow(void) { return clip_open ? living(clip_opener) : NULL; }
EXPORT DWORD WINAPI GetClipboardSequenceNumber(void) { return clip_seq; }

EXPORT int WINAPI GetClipboardFormatNameA(UINT f, LPSTR out, int n)
{
    const char *s = f >= 0xC000 ? regmsg_name(f) : NULL;
    if (!s || !out || n <= 0)
        return 0;
    lstrcpynA(out, s, n);
    return lstrlenA(out);
}

/* the clipboard viewer chain: each viewer passes WM_DRAWCLIPBOARD and
 * WM_CHANGECBCHAIN on to the one SetClipboardViewer gave it */
EXPORT HWND WINAPI SetClipboardViewer(HWND h)
{
    if (h && !IsWindow(h))
        return NULL;
    HWND prev = living(clip_viewer);
    clip_viewer = h;
    if (h)
        SendMessageA(h, WM_DRAWCLIPBOARD, (WPARAM)living(clip_owner), 0);
    return prev;
}
EXPORT HWND WINAPI GetClipboardViewer(void) { return living(clip_viewer); }
EXPORT BOOL WINAPI ChangeClipboardChain(HWND remove, HWND next)
{
    HWND v = living(clip_viewer);
    if (!v || !IsWindow(remove) || (next && !IsWindow(next)))
        return FALSE;
    if (v != remove)
        return SendMessageA(v, WM_CHANGECBCHAIN, (WPARAM)remove, (LPARAM)next) != 0;
    clip_viewer = next;
    return TRUE;
}

/* wnd.c: window w is to be destroyed: what it has promised is rendered
 * first, the rest of that goes */
PROCESS_END void clip_window_gone(HWND w)
{
    int promised = 0, lost = 0;
    if (w != clip_owner)
        return;
    for (int i = 0; i < nclip; i++)
        promised |= clip[i].how == PROMISED;
    if (promised)
        SendMessageA(w, WM_RENDERALLFORMATS, 0, 0);
    if (w == clip_owner)
        clip_owner = NULL;
    for (int i = nclip; i-- > 0; )
        if (clip[i].how == PROMISED) {
            const UINT f = clip[i].fmt;
            clip_drop(&clip[i]);
            for (int k = nclip; k-- > 0; )
                if (clip[k].how == MADE && !clip[k].h && made_from(clip[k].fmt) == f)
                    clip_drop(&clip[k]);
            i = nclip;
            lost = 1;
        }
    if (lost)
        clip_draw();
}
