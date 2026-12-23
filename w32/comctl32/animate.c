/* COMCTL32.DLL for win98rw: the animation control (SysAnimate32).
 *
 * It plays a silent AVI clip from a resource of type "AVI" or from a
 * file: frames stored uncompressed (BI_RGB) or run-length encoded
 * (BI_RLE8), as the documentation of the control requires. ACM_OPEN loads
 * the clip and shows its first frame, ACM_PLAY plays frames from..to a
 * number of times (-1: until ACM_STOP) on a timer at the clip's frame
 * rate, and the parent gets ACN_START and ACN_STOP in WM_COMMAND.
 * ACS_CENTER centres the frame in the window, otherwise the window takes
 * the frame's size; ACS_AUTOPLAY plays as soon as the clip is opened;
 * the clip plays on a thread of the control's own, as the documentation
 * says, or on a timer of the window's thread with ACS_TIMER; with the
 * thread the program's message queue stays empty between its own
 * messages, so its idle-time work runs while the clip plays (Half-Life's
 * menu starts a game from MFC's idle handler under its animated logo);
 * ACS_TRANSPARENT lets the brush the parent gives for WM_CTLCOLORSTATIC
 * show where a frame has the clip's background colour (that of the first
 * pixel of frame 0); the brush may be a pattern. Written
 * from the Platform SDK documentation of the control and the AVI RIFF
 * file format (avih, strf, movi, the 00db/00dc frame chunks).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct bi8 { BITMAPINFOHEADER h; RGBQUAD pal[256]; };

struct an {
    u8 *file;                   /* the clip: our copy */
    u32 len;
    BITMAPINFOHEADER *fmt;      /* in file */
    u32 ncolors;
    struct bi8 bi;
    u32 w, h, stride, usec;
    u32 nframes, cap;
    u32 *at, *size;             /* each frame's data in file */
    u8 *pix;                    /* the current picture (8 bits or the frame as stored) */
    int cur, from, to, left;    /* left: plays still to go, -1 for ever */
    int playing;
    u8 tcolor;                  /* ACS_TRANSPARENT: frame 0's top left pixel */
    /* playback without ACS_TIMER: the thread and what it shares with
     * the window's thread, all under cs */
    CRITICAL_SECTION cs;
    HANDLE thread, wake;        /* wake: play, stop or the window's end */
    HWND hwnd;
    u32 gen;                    /* changes on every play, stop and close */
    int dead;                   /* the window is gone: the thread frees all */
};

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static int is(const u8 *p, const char *s) { return !memcmp(p, s, 4); }

static void an_close(struct an *a)
{
    mem_free(a->file);
    mem_free(a->at);
    mem_free(a->size);
    mem_free(a->pix);
    a->file = NULL;
    a->at = a->size = NULL;
    a->pix = NULL;
    a->fmt = NULL;
    a->len = a->ncolors = a->w = a->h = a->stride = a->usec = a->nframes = a->cap = 0;
    a->cur = a->from = a->to = a->left = 0;
    a->playing = 0;
    a->tcolor = 0;
    memset(&a->bi, 0, sizeof a->bi);
    a->gen++;
}

static int add_frame(struct an *a, u32 at, u32 n)
{
    if (a->nframes == a->cap) {
        u32 cap = a->cap ? a->cap * 2 : 64;
        u32 *x = mem_alloc(cap * 4), *y = mem_alloc(cap * 4);
        if (!x || !y) {
            mem_free(x);
            mem_free(y);
            return 0;
        }
        if (a->nframes) {
            memcpy(x, a->at, a->nframes * 4);
            memcpy(y, a->size, a->nframes * 4);
        }
        mem_free(a->at);
        mem_free(a->size);
        a->at = x;
        a->size = y;
        a->cap = cap;
    }
    a->at[a->nframes] = at;
    a->size[a->nframes++] = n;
    return 1;
}

/* the chunks in [p, end): headers, the stream format and the frames */
static int walk(struct an *a, u32 p, u32 end, int depth)
{
    const u8 *f = a->file;
    while (p + 8 <= end && depth < 8) {
        u32 n = rd32(f + p + 4);
        if (n > end - p - 8)
            n = end - p - 8;
        const u8 *id = f + p, *d = f + p + 8;
        if (is(id, "LIST") || is(id, "RIFF")) {
            if (n >= 4 && !walk(a, p + 12, p + 8 + n, depth + 1))
                return 0;
        } else if (is(id, "avih") && n >= 40) {
            a->usec = rd32(d);
        } else if (is(id, "strf") && !a->fmt && n >= sizeof(BITMAPINFOHEADER)) {
            a->fmt = (BITMAPINFOHEADER *)d;
            a->ncolors = (n - a->fmt->biSize) / 4;
        } else if ((id[2] == 'd' && (id[3] == 'b' || id[3] == 'c')) && id[0] == '0' && id[1] == '0') {
            if (!add_frame(a, p + 8, n))
                return 0;
        }
        p += 8 + n + (n & 1);
    }
    return 1;
}

/* frame i over the current picture */
static void decode(struct an *a, u32 i)
{
    const u8 *s = a->file + a->at[i];
    u32 n = a->size[i];
    /* the clip's own format: bi says what pix holds (BI_RGB once opened) */
    if (a->fmt->biCompression == BI_RGB) {
        if (n > a->stride * a->h)
            n = a->stride * a->h;
        memcpy(a->pix, s, n);
        return;
    }
    /* BI_RLE8: count + colour, or 0 + an escape; untouched pixels keep
     * the previous frame's colour (delta frames) */
    u32 x = 0, y = 0, k = 0;
    while (k + 1 < n && y < a->h) {
        u8 c = s[k++], v = s[k++];
        if (c) {
            for (; c && x < a->w; c--)
                a->pix[y * a->stride + x++] = v;
        } else if (v == 0) {
            x = 0;
            y++;
        } else if (v == 1) {
            break;
        } else if (v == 2) {
            if (k + 1 >= n)
                break;
            x += s[k++];
            y += s[k++];
        } else {
            for (u32 j = 0; j < v && k < n; j++, k++)
                if (x < a->w)
                    a->pix[y * a->stride + x++] = s[k];
            if (v & 1)
                k++;            /* runs of literal bytes are word aligned */
        }
    }
}

static int an_open(HWND h, struct an *a, HINSTANCE inst, LPCSTR name, int wide)
{
    an_close(a);
    if (!name)
        return TRUE;            /* closing only */
    char path[MAX_PATH];
    if (wide && !IS_INTRESOURCE(name)) {
        if (!WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)name, -1, path, sizeof path, NULL, NULL))
            return FALSE;
        name = path;
    }
    if (!inst)
        inst = (HINSTANCE)GetWindowLongA(h, GWL_HINSTANCE);
    HRSRC r = FindResourceA(inst, name, "AVI");
    if (r) {
        HGLOBAL g = LoadResource(inst, r);
        const void *p = g ? LockResource(g) : NULL;
        a->len = SizeofResource(inst, r);
        a->file = p && a->len ? mem_alloc_raw(a->len) : NULL;
        if (a->file)
            memcpy(a->file, p, a->len);
    } else if (!IS_INTRESOURCE(name)) {
        HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD got = 0;
            a->len = GetFileSize(f, NULL);
            a->file = a->len && a->len != INVALID_FILE_SIZE ? mem_alloc_raw(a->len) : NULL;
            if (a->file && (!ReadFile(f, a->file, a->len, &got, NULL) || got != a->len)) {
                mem_free(a->file);
                a->file = NULL;
            }
            CloseHandle(f);
        }
    }
    if (!a->file || a->len < 12 || !is(a->file, "RIFF") || !is(a->file + 8, "AVI ") ||
        !walk(a, 12, a->len, 0) || !a->fmt || !a->nframes) {
        an_close(a);
        return FALSE;
    }
    BITMAPINFOHEADER *b = a->fmt;
    if ((b->biCompression != BI_RGB && b->biCompression != BI_RLE8) || b->biWidth <= 0 || b->biWidth > 4096 ||
        b->biHeight == 0 || b->biHeight > 4096 || b->biHeight < -4096 ||
        (b->biCompression == BI_RLE8 && b->biBitCount != 8)) {
        an_close(a);
        return FALSE;
    }
    a->bi.h = *b;
    a->bi.h.biSize = sizeof a->bi.h;
    a->bi.h.biCompression = b->biCompression;
    a->w = (u32)b->biWidth;
    a->h = (u32)(b->biHeight < 0 ? -b->biHeight : b->biHeight);
    a->stride = ((a->w * b->biBitCount + 31) / 32) * 4;
    u32 nc = b->biBitCount <= 8 ? (b->biClrUsed ? b->biClrUsed : 1u << b->biBitCount) : 0;
    if (nc > 256)
        nc = 256;
    if (nc > a->ncolors)
        nc = a->ncolors;
    memcpy(a->bi.pal, (const u8 *)b + b->biSize, nc * 4);
    a->bi.h.biClrUsed = nc;
    a->pix = mem_alloc(a->stride * a->h);
    if (!a->pix) {
        an_close(a);
        return FALSE;
    }
    if (!a->usec)
        a->usec = 66666;
    a->cur = 0;
    decode(a, 0);
    a->tcolor = a->pix[b->biHeight > 0 ? (a->h - 1) * a->stride : 0];
    a->bi.h.biCompression = BI_RGB;     /* what pix holds */
    a->bi.h.biSizeImage = 0;
    if (!(GetWindowLongA(h, GWL_STYLE) & ACS_CENTER))
        SetWindowPos(h, NULL, 0, 0, (int)a->w, (int)a->h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static void notify(HWND h, WORD code)
{
    HWND p = GetParent(h);
    if (p)
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static void stop(HWND h, struct an *a)
{
    EnterCriticalSection(&a->cs);
    int was = a->playing;
    a->playing = 0;
    a->gen++;
    LeaveCriticalSection(&a->cs);
    if (!was)
        return;
    KillTimer(h, 1);
    if (a->wake)
        SetEvent(a->wake);
    notify(h, ACN_STOP);
}

/* frame i shown: decoded from the last key frame we know (0) when going back */
static void seek(struct an *a, int i)
{
    if (a->fmt->biCompression == BI_RLE8 && i < a->cur) {
        a->cur = 0;
        decode(a, 0);
    }
    if (a->fmt->biCompression == BI_RLE8)
        while (a->cur < i)
            decode(a, (u32)++a->cur);
    else
        decode(a, (u32)(a->cur = i));
}

/* ACS_TRANSPARENT: the pixels in the colour of the clip's first pixel
 * (top left of frame 0) let the parent's WM_CTLCOLORSTATIC brush show,
 * which may be a pattern (Half-Life's menu gives its background picture).
 * The window is filled with the brush in memory, the other pixels go
 * over it through a mask, and the result is copied in one go. */
static int paint_transparent(struct an *a, HDC dc, const RECT *r, HBRUSH bk, int x, int y)
{
    int cw = r->right, ch = r->bottom, w = (int)a->w, ht = (int)a->h;
    if (cw <= 0 || ch <= 0)
        return 1;
    u32 mstride = ((a->w + 31) / 32) * 4;
    struct { BITMAPINFOHEADER h; RGBQUAD pal[2]; } mi = { { sizeof(BITMAPINFOHEADER), w, a->bi.h.biHeight, 1, 1, BI_RGB, 0, 0, 0, 2, 0 },
                                                          { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } } };
    u8 *mask = mem_alloc(mstride * a->h);
    HDC fin = CreateCompatibleDC(dc), mdc = CreateCompatibleDC(dc), pdc = CreateCompatibleDC(dc);
    HBITMAP fb = CreateCompatibleBitmap(dc, cw, ch), mb = CreateBitmap(w, ht, 1, 1, NULL), pb = CreateCompatibleBitmap(dc, w, ht);
    int ok = mask && fin && mdc && pdc && fb && mb && pb;
    if (ok) {
        u8 t = a->tcolor;
        for (u32 j = 0; j < a->h; j++)
            for (u32 i = 0; i < a->w; i++)
                if (a->pix[j * a->stride + i] == t)
                    mask[j * mstride + i / 8] |= (u8)(0x80 >> (i & 7));
        struct bi8 bi = a->bi;
        if (t < bi.h.biClrUsed)                         /* black where the brush shows */
            bi.pal[t].rgbRed = bi.pal[t].rgbGreen = bi.pal[t].rgbBlue = 0;
        HGDIOBJ of = SelectObject(fin, fb), om = SelectObject(mdc, mb), op = SelectObject(pdc, pb);
        RECT all = { 0, 0, cw, ch };
        FillRect(fin, &all, bk);
        SetDIBitsToDevice(mdc, 0, 0, a->w, a->h, 0, 0, 0, a->h, mask, (BITMAPINFO *)&mi, DIB_RGB_COLORS);
        SetDIBitsToDevice(pdc, 0, 0, a->w, a->h, 0, 0, 0, a->h, a->pix, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        SetTextColor(fin, RGB(0, 0, 0));
        SetBkColor(fin, RGB(255, 255, 255));
        BitBlt(fin, x, y, w, ht, mdc, 0, 0, SRCAND);    /* clears the frame's own pixels */
        BitBlt(fin, x, y, w, ht, pdc, 0, 0, SRCPAINT);
        BitBlt(dc, 0, 0, cw, ch, fin, 0, 0, SRCCOPY);
        SelectObject(fin, of);
        SelectObject(mdc, om);
        SelectObject(pdc, op);
    }
    if (fb) DeleteObject(fb);
    if (mb) DeleteObject(mb);
    if (pb) DeleteObject(pb);
    if (fin) DeleteDC(fin);
    if (mdc) DeleteDC(mdc);
    if (pdc) DeleteDC(pdc);
    mem_free(mask);
    return ok;
}

/* the brush comes from the parent, which may be busy on another thread:
 * it is asked for before the lock is taken */
static HBRUSH background(HWND h, HDC dc)
{
    HBRUSH bk = (HBRUSH)SendMessageA(GetParent(h), WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h);
    return bk ? bk : GetSysColorBrush(COLOR_3DFACE);
}

/* under cs */
static void paint(HWND h, struct an *a, HDC dc, HBRUSH bk)
{
    RECT r;
    GetClientRect(h, &r);
    if (!a->pix) {
        FillRect(dc, &r, bk);
        return;
    }
    int x = 0, y = 0;
    if (GetWindowLongA(h, GWL_STYLE) & ACS_CENTER) {
        x = (r.right - (int)a->w) / 2;
        y = (r.bottom - (int)a->h) / 2;
    }
    if (!(GetWindowLongA(h, GWL_STYLE) & ACS_TRANSPARENT) || a->bi.h.biBitCount != 8 || !a->bi.h.biClrUsed ||
        !paint_transparent(a, dc, &r, bk, x, y)) {
        FillRect(dc, &r, bk);
        SetDIBitsToDevice(dc, x, y, a->w, a->h, 0, 0, 0, a->h, a->pix, (BITMAPINFO *)&a->bi, DIB_RGB_COLORS);
    }
}

/* the next frame to show, or -1 when the last play has ended; under cs */
static int next_frame(struct an *a)
{
    int next = a->cur + 1;
    if (next > a->to) {
        if (a->left > 0 && --a->left == 0)
            return -1;
        next = a->from;
    }
    return next;
}

#define AN_ENDED (WM_USER + 0x7E00)     /* from the thread: the last play has ended */

static void free_an(struct an *a)
{
    an_close(a);
    if (a->wake)
        CloseHandle(a->wake);
    if (a->thread)
        CloseHandle(a->thread);
    DeleteCriticalSection(&a->cs);
    mem_free(a);
}

/* a frame each clip period while playing; draws through GetDC as the
 * window's thread would on WM_PAINT. Nothing is held while the parent is
 * asked for its brush, so a parent that stops or closes the clip from its
 * WM_CTLCOLORSTATIC (or is busy) never waits for this thread. */
static DWORD WINAPI anim_thread(void *p)
{
    struct an *a = p;
    for (;;) {
        EnterCriticalSection(&a->cs);
        if (a->dead)
            break;
        if (!a->playing) {
            LeaveCriticalSection(&a->cs);
            WaitForSingleObject(a->wake, INFINITE);
            continue;
        }
        DWORD period = a->usec / 1000 ? a->usec / 1000 : 1;
        LeaveCriticalSection(&a->cs);
        if (WaitForSingleObject(a->wake, period) == WAIT_OBJECT_0)
            continue;                           /* stopped, played again or closed */
        EnterCriticalSection(&a->cs);
        if (a->dead)
            break;
        if (!a->playing || !a->pix) {
            LeaveCriticalSection(&a->cs);
            continue;
        }
        int next = next_frame(a);
        if (next < 0) {
            a->playing = 0;
            a->gen++;
            LeaveCriticalSection(&a->cs);
            PostMessageA(a->hwnd, AN_ENDED, 0, 0);
            continue;
        }
        seek(a, next);
        u32 gen = a->gen;
        HWND h = a->hwnd;
        LeaveCriticalSection(&a->cs);
        HDC dc = GetDC(h);
        if (!dc)
            continue;
        HBRUSH bk = background(h, dc);
        EnterCriticalSection(&a->cs);
        if (a->dead) {
            ReleaseDC(h, dc);
            break;
        }
        if (a->gen == gen && IsWindowVisible(h))
            paint(h, a, dc, bk);
        LeaveCriticalSection(&a->cs);
        ReleaseDC(h, dc);
    }
    LeaveCriticalSection(&a->cs);
    free_an(a);
    return 0;
}

static int start_thread(HWND h, struct an *a)
{
    if (a->thread)
        return 1;
    if (!a->wake)
        a->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD id;
    a->hwnd = h;
    a->thread = a->wake ? CreateThread(NULL, 0, anim_thread, a, 0, &id) : NULL;
    return a->thread != NULL;
}

static LRESULT play(HWND h, struct an *a, int times, int from, int to)
{
    if (!a->pix)
        return FALSE;
    int last = (int)a->nframes - 1;
    if (to < 0 || to > last)
        to = last;
    if (from < 0 || from > to)
        return FALSE;
    stop(h, a);
    EnterCriticalSection(&a->cs);
    a->from = from;
    a->to = to;
    a->left = times;
    seek(a, from);
    LeaveCriticalSection(&a->cs);
    InvalidateRect(h, NULL, FALSE);
    if (!times)
        return TRUE;
    if (!(GetWindowLongA(h, GWL_STYLE) & ACS_TIMER) && !start_thread(h, a))
        return FALSE;
    EnterCriticalSection(&a->cs);
    a->playing = 1;
    a->gen++;
    LeaveCriticalSection(&a->cs);
    if (a->thread)
        SetEvent(a->wake);
    else
        SetTimer(h, 1, a->usec / 1000 ? a->usec / 1000 : 1, NULL);
    notify(h, ACN_START);
    return TRUE;
}

LRESULT WINAPI animate_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct an *a = DATA(h);
    if (!a && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        a = mem_alloc(sizeof *a);
        if (!a)
            return FALSE;
        InitializeCriticalSection(&a->cs);
        a->hwnd = h;
        SET_DATA(h, a);
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        KillTimer(h, 1);
        SET_DATA(h, NULL);
        if (a->thread) {                        /* the thread frees it all */
            EnterCriticalSection(&a->cs);
            a->dead = 1;
            a->playing = 0;
            LeaveCriticalSection(&a->cs);
            SetEvent(a->wake);
        } else
            free_an(a);
        return DefWindowProcA(h, m, wp, lp);
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = wp ? (HDC)wp : BeginPaint(h, &ps);
        HBRUSH bk = background(h, dc);
        EnterCriticalSection(&a->cs);
        paint(h, a, dc, bk);
        LeaveCriticalSection(&a->cs);
        if (!wp)
            EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER: {
        if (wp != 1 || !a->playing || a->thread)
            return 0;
        EnterCriticalSection(&a->cs);
        int next = next_frame(a);
        if (next >= 0)
            seek(a, next);
        LeaveCriticalSection(&a->cs);
        if (next < 0)
            stop(h, a);
        else
            InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case AN_ENDED:                              /* ACN_STOP from the window's thread */
        KillTimer(h, 1);
        notify(h, ACN_STOP);
        return 0;
    case ACM_OPENA:
    case ACM_OPENW: {
        stop(h, a);
        EnterCriticalSection(&a->cs);
        int ok = an_open(h, a, (HINSTANCE)wp, (LPCSTR)lp, m == ACM_OPENW);
        LeaveCriticalSection(&a->cs);
        if (ok && a->pix && (GetWindowLongA(h, GWL_STYLE) & ACS_AUTOPLAY))
            play(h, a, -1, 0, -1);
        return ok;
    }
    case ACM_PLAY:
        return play(h, a, (int)(short)LOWORD(wp) == -1 ? -1 : (int)wp, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
    case ACM_STOP:
        stop(h, a);
        return TRUE;
    case WM_USER + 104:         /* ACM_ISPLAYING */
        return a->playing;
    default:
        return DefWindowProcA(h, m, wp, lp);
    }
}
