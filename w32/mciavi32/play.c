/* MCIAVI32: the windows, drawing frames, and the play loop.
 *
 * The sound is the clock: the loop keeps NBUF buffers of sound queued on
 * the wave mapper (converted to PCM by MSACM32 when the file's is not),
 * asks waveOutGetPosition how far it has played, and decompresses and
 * draws the frame of that moment. Frames it is late for are decompressed
 * without drawing (DDF_HURRYUP). Without sound (none in the file, "set
 * audio off", or no card) GetTickCount is the clock.
 * Our choices: full screen is a black window over the whole screen with
 * the picture scaled to fit, whole times its size when it can be, at the
 * screen's own mode; a key or a mouse click there stops the play.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mciavi.h"

LONG ms_to_frame(struct avi *a, u32 ms) { return (LONG)((u64)ms * a->rate / ((u64)a->scale * 1000)); }
u32 frame_to_ms(struct avi *a, LONG k) { return (u32)((u64)k * a->scale * 1000 / a->rate); }

/* The play loop's time is now ms; it goes on by itself (runs) until the
 * loop looks again. */
void clock_set(struct avi *a, u32 ms, int runs)
{
    EnterCriticalSection(&a->clock_cs);
    a->clock_ms = ms;
    a->clock_tick = GetTickCount();
    a->clock_runs = runs;
    LeaveCriticalSection(&a->clock_cs);
}

/* the time of the play, or the position when there is none */
u32 play_clock(struct avi *a)
{
    if (a->mode == MCI_MODE_STOP)
        return frame_to_ms(a, a->pos);
    EnterCriticalSection(&a->clock_cs);
    u32 ms = a->clock_ms + (a->clock_runs ? GetTickCount() - a->clock_tick : 0), end = frame_to_ms(a, a->to + 1);
    if (ms > end)
        ms = end;
    if (ms < a->clock_told)
        ms = a->clock_told;
    a->clock_told = ms;
    LeaveCriticalSection(&a->clock_cs);
    return ms;
}

/* ends the play loop's rest: there is a command */
void play_wake(struct avi *a) { SetEvent(a->wake); }

static void ask_stop(struct avi *a)
{
    a->stop = 1;
    play_wake(a);
}

/* ------------------------------------------------------------ windows */

static LRESULT CALLBACK stage_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    struct avi *a = (struct avi *)GetWindowLongPtrA(w, GWLP_USERDATA);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        if (a)
            paint(a, w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;                       /* WM_PAINT covers it all */
    case WM_CLOSE:                      /* closing the window stops the play */
        if (a) {
            ask_stop(a);
            ShowWindow(w, SW_HIDE);
        }
        return 0;
    case WM_KEYDOWN:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (a && w == a->full)
            ask_stop(a);
        break;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void register_class(void)
{
    static int done;
    if (done)
        return;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = stage_proc;
    wc.hInstance = GetModuleHandleA("MCIAVI32.DLL");
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "AVIWnd32";
    RegisterClassA(&wc);
    done = 1;
}

/* the window MCI calls the default one: hidden until a play */
void stage_create(struct avi *a, DWORD style, HWND parent)
{
    register_class();
    RECT r = { 0, 0, a->vfmt ? a->vfmt->biWidth : 160, a->vfmt ? iabs_(a->vfmt->biHeight) : 120 };
    if (!style)
        style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&r, style, FALSE);
    char title[MAX_PATH];
    const WCHAR *n = a->file;
    for (const WCHAR *p = a->file; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            n = p + 1;
    WideCharToMultiByte(CP_ACP, 0, n, -1, title, sizeof title, NULL, NULL);
    a->stage = CreateWindowExA(0, "AVIWnd32", title, style & ~WS_VISIBLE, style & WS_CHILD ? 0 : CW_USEDEFAULT,
                               style & WS_CHILD ? 0 : CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, parent, NULL,
                               GetModuleHandleA("MCIAVI32.DLL"), NULL);
    if (a->stage)
        SetWindowLongPtrA(a->stage, GWLP_USERDATA, (LONG_PTR)a);
}

HWND out_window(struct avi *a) { return a->full ? a->full : a->user ? a->user : a->stage; }

/* ------------------------------------------------------------ drawing */

static void draw_rect(struct avi *a, RECT *d)
{
    if (a->full) {                      /* the picture scaled to fit, centred */
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        int w = a->src.right, h = a->src.bottom, k = sw / w < sh / h ? sw / w : sh / h;
        if (k >= 1)
            w *= k, h *= k;
        else if (w * sh > h * sw)
            h = h * sw / w, w = sw;
        else
            w = w * sh / h, h = sh;
        d->left = (sw - w) / 2;
        d->top = (sh - h) / 2;
        d->right = w;
        d->bottom = h;
    } else
        *d = a->dst;
}

static BOOL draw(struct avi *a, HDC dc, const RECT *at, UINT flags)
{
    RECT d;
    if (at)
        d = *at;
    else
        draw_rect(a, &d);
    return DrawDibDraw(a->dd, dc, d.left, d.top, d.right, d.bottom, a->vfmt, flags & DDF_UPDATE ? NULL : a->fbuf,
                a->src.left, a->src.top, a->src.right, a->src.bottom, flags);
}

static void decode_from_key(struct avi *a, LONG k, int draw_it);

/* The picture again, at a rectangle or its usual place. DrawDib may keep it in video memory, where a change of
 * the display mode loses it: then it is made anew, once (the drawing may
 * fail for good). */
void redraw(struct avi *a, HDC dc, const RECT *at)
{
    BOOL ok = draw(a, dc, at, DDF_UPDATE);
    if (!ok && a->kept) {
        a->kept = 0;
        decode_from_key(a, a->decoded, 0);
        ok = draw(a, dc, at, DDF_UPDATE);
    }
    a->kept = ok;
}

/* the window's picture again, black around it */
void paint(struct avi *a, HWND w, HDC dc)
{
    RECT c, d;
    if (!w || !GetClientRect(w, &c))
        c.left = c.top = 0, c.right = a->dst.left + a->dst.right, c.bottom = a->dst.top + a->dst.bottom;
    draw_rect(a, &d);
    HBRUSH black = GetStockObject(BLACK_BRUSH);
    RECT parts[4] = {
        { c.left, c.top, c.right, d.top }, { c.left, d.top + d.bottom, c.right, c.bottom },
        { c.left, d.top, d.left, d.top + d.bottom }, { d.left + d.right, d.top, c.right, d.top + d.bottom },
    };
    for (int i = 0; i < 4; i++)
        if (parts[i].right > parts[i].left && parts[i].bottom > parts[i].top)
            FillRect(dc, &parts[i], black);
    EnterCriticalSection(&a->cs);
    if (a->decoded >= 0 && a->video_on)
        redraw(a, dc, NULL);
    else
        FillRect(dc, &(RECT){ d.left, d.top, d.left + d.right, d.top + d.bottom }, black);
    LeaveCriticalSection(&a->cs);
}

/* decompress frame k into DrawDib (draw_it: also onto the window) */
static void decode(struct avi *a, LONG k, int draw_it)
{
    LONG bytes = 0, samples;
    AVIStreamRead(a->vs, a->first + k, 1, NULL, 0, &bytes, &samples);
    if (bytes > a->fbuf_size) {
        u8 *n = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)bytes);
        if (!n)
            return;
        if (a->fbuf)
            HeapFree(GetProcessHeap(), 0, a->fbuf);
        a->fbuf = n;
        a->fbuf_size = bytes;
    }
    HWND w = out_window(a);
    HDC dc = GetDC(w);
    if (bytes && AVIStreamRead(a->vs, a->first + k, 1, a->fbuf, a->fbuf_size, &bytes, &samples) == 0 && bytes) {
        a->vfmt->biSizeImage = (DWORD)bytes;
        BOOL ok = draw(a, dc, NULL, (AVIStreamIsKeyFrame(a->vs, a->first + k) ? 0 : DDF_NOTKEYFRAME) |
                                    (draw_it && a->video_on ? 0 : DDF_HURRYUP));
        a->decoded = k;
        if (!ok && a->kept) {           /* lost, see redraw */
            a->kept = 0;
            decode_from_key(a, k, draw_it);
        } else
            a->kept = ok;
    } else if (draw_it && a->video_on && a->decoded >= 0) {
        redraw(a, dc, NULL);            /* an empty chunk: the picture stays */
    }
    if (bytes == 0 && a->decoded >= 0)
        a->decoded = k;
    ReleaseDC(w, dc);
}

/* frame k with nothing before it kept */
static void decode_from_key(struct avi *a, LONG k, int draw_it)
{
    LONG key = AVIStreamFindSample(a->vs, a->first + k, FIND_KEY | FIND_PREV) - a->first;
    for (LONG i = key < 0 ? 0 : key; i < k; i++)
        decode(a, i, 0);
    decode(a, k, draw_it);
}

/* make frame k the current one */
void show_frame(struct avi *a, LONG k, int draw_it)
{
    if (k >= a->frames)
        k = a->frames - 1;
    if (k < 0)
        k = 0;
    if (!a->vs) {
        a->pos = k;
        return;
    }
    EnterCriticalSection(&a->cs);
    if (k != a->decoded) {
        LONG key = AVIStreamFindSample(a->vs, a->first + k, FIND_KEY | FIND_PREV) - a->first;
        if (a->decoded >= key && a->decoded >= 0 && a->decoded < k) {
            for (LONG i = a->decoded + 1; i < k; i++)
                decode(a, i, 0);
            decode(a, k, draw_it);
        } else
            decode_from_key(a, k, draw_it);
    } else if (draw_it && a->video_on) {
        HWND w = out_window(a);
        HDC dc = GetDC(w);
        redraw(a, dc, NULL);
        ReleaseDC(w, dc);
    }
    a->pos = k;
    LeaveCriticalSection(&a->cs);
}

/* ------------------------------------------------------------- sound */

struct snd {
    HWAVEOUT wo;
    HACMSTREAM acm;
    union { WAVEFORMATEX w; u8 b[64]; } pcm;
    WAVEFORMATEX *fmt;
    LONG at, end;                       /* stream samples: the next to read, the end */
    LONG chunk;                         /* samples a buffer */
    DWORD unit;                         /* bytes a sample, 0: they differ */
    u32 base_ms;                        /* the time of the first sample played */
    u8 *src;
    LONG src_size;
    WAVEHDR h[NBUF];
    ACMSTREAMHEADER ah[NBUF];
    int queued, done;                   /* buffers out, all of the sound written */
};

static void snd_close(struct snd *s)
{
    if (s->wo) {
        waveOutReset(s->wo);
        for (int i = 0; i < NBUF; i++)
            if (s->h[i].dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(s->wo, &s->h[i], sizeof s->h[i]);
        waveOutClose(s->wo);
    }
    for (int i = 0; i < NBUF; i++) {
        if (s->acm && s->ah[i].fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED) {
            s->ah[i].cbSrcLength = (DWORD)s->src_size;
            acmStreamUnprepareHeader(s->acm, &s->ah[i], 0);
        }
        if (s->h[i].lpData)
            HeapFree(GetProcessHeap(), 0, s->h[i].lpData);
    }
    if (s->acm)
        acmStreamClose(s->acm, 0);
    if (s->src)
        HeapFree(GetProcessHeap(), 0, s->src);
    if (s->fmt)
        HeapFree(GetProcessHeap(), 0, s->fmt);
    memset(s, 0, sizeof *s);
}

static int snd_open(struct avi *a, struct snd *s, u32 from_ms, u32 to_ms)
{
    memset(s, 0, sizeof *s);
    LONG n = 0;
    AVISTREAMINFOA si;
    if (!a->as || AVIStreamInfoA(a->as, &si, sizeof si) || !si.dwRate || AVIStreamReadFormat(a->as, 0, NULL, &n) || n < 16)
        return 0;
    s->fmt = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)(n < (LONG)sizeof(WAVEFORMATEX) ? sizeof(WAVEFORMATEX) : (u32)n));
    if (!s->fmt || AVIStreamReadFormat(a->as, 0, s->fmt, &n))
        goto fail;
    if (s->fmt->wFormatTag == WAVE_FORMAT_PCM) {
        memcpy(&s->pcm, s->fmt, sizeof(PCMWAVEFORMAT));
        s->pcm.w.cbSize = 0;
    } else {
        memset(&s->pcm, 0, sizeof s->pcm);
        s->pcm.w.wFormatTag = WAVE_FORMAT_PCM;
        if (acmFormatSuggest(NULL, s->fmt, &s->pcm.w, sizeof s->pcm, ACM_FORMATSUGGESTF_WFORMATTAG) ||
            acmStreamOpen(&s->acm, NULL, s->fmt, &s->pcm.w, NULL, 0, 0, ACM_STREAMOPENF_NONREALTIME))
            goto fail;
    }
    if (waveOutOpen(&s->wo, WAVE_MAPPER, &s->pcm.w, 0, 0, CALLBACK_NULL)) {
        s->wo = NULL;
        goto fail;
    }
    if (a->volume < 1000) {
        DWORD v = a->volume * 0xFFFF / 1000;
        waveOutSetVolume(s->wo, v | v << 16);
    }
    s->at = AVIStreamTimeToSample(a->as, (LONG)from_ms);
    if (s->at < AVIStreamStart(a->as))
        s->at = AVIStreamStart(a->as);
    s->end = AVIStreamStart(a->as) + AVIStreamLength(a->as);
    LONG stop = AVIStreamTimeToSample(a->as, (LONG)to_ms) + 1;    /* the sound of the frames played */
    if (stop > s->at && stop < s->end)
        s->end = stop;
    if (!a->vs && a->to == a->frames - 1)
        s->end = 0x7FFFFFFF;            /* a file of sound: all there is, its length may be a guess (MPGFILE) */
    s->base_ms = (u32)AVIStreamSampleToTime(a->as, s->at);
    s->chunk = (LONG)(si.dwRate / si.dwScale / 4);         /* a quarter of a second */
    if (s->chunk < 1)
        s->chunk = 1;
    s->unit = si.dwSampleSize;
    LONG bytes;
    AVIStreamRead(a->as, s->at, s->chunk, NULL, 0, &bytes, NULL);
    s->src_size = bytes > 0 ? bytes : s->chunk * (LONG)(si.dwSampleSize ? si.dwSampleSize : 1);
    s->src = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)s->src_size);
    DWORD out = (DWORD)s->src_size;
    if (s->acm && acmStreamSize(s->acm, (DWORD)s->src_size, &out, ACM_STREAMSIZEF_SOURCE))
        goto fail;
    for (int i = 0; i < NBUF; i++) {
        s->h[i].lpData = HeapAlloc(GetProcessHeap(), 0, out);
        if (!s->src || !s->h[i].lpData)
            goto fail;
        s->h[i].dwBufferLength = out;
        s->h[i].dwFlags = WHDR_DONE;
        if (s->acm) {
            s->ah[i].cbStruct = sizeof s->ah[i];
            s->ah[i].pbSrc = s->src;
            s->ah[i].cbSrcLength = (DWORD)s->src_size;
            s->ah[i].pbDst = (BYTE *)s->h[i].lpData;
            s->ah[i].cbDstLength = out;
            if (acmStreamPrepareHeader(s->acm, &s->ah[i], 0))
                goto fail;
        }
    }
    return 1;
fail:
    snd_close(s);
    return 0;
}

/* keep the buffers full, one of them a call: reading the sound takes time
 * (MPEG audio is decoded), the first one is to play at once and the
 * pictures are not to wait. Returns 0 once all is played. */
static int snd_feed(struct snd *s, PAVISTREAM as)
{
    for (int i = 0; i < NBUF; i++) {
        WAVEHDR *h = &s->h[i];
        if (!(h->dwFlags & WHDR_DONE))
            continue;
        if (h->dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(s->wo, h, sizeof *h);
            s->queued--;
        }
        if (s->at >= s->end) {
            s->done = 1;
            continue;
        }
        LONG bytes = 0, samples = 0, want = s->end - s->at < s->chunk ? s->end - s->at : s->chunk;
        if (AVIStreamRead(as, s->at, want, s->acm ? s->src : (u8 *)h->lpData, s->acm ? s->src_size : (LONG)h->dwBufferLength,
                          &bytes, &samples) || !samples) {
            s->at = s->end;
            continue;
        }
        s->at += samples;
        DWORD len = (DWORD)bytes;
        if (s->acm) {
            s->ah[i].cbSrcLength = (DWORD)bytes;
            if (acmStreamConvert(s->acm, &s->ah[i], ACM_STREAMCONVERTF_BLOCKALIGN | (s->at >= s->end ? ACM_STREAMCONVERTF_END : 0)))
                continue;
            len = s->ah[i].cbDstLengthUsed;
            /* what there was no room for is read again */
            if (s->ah[i].cbSrcLengthUsed && s->ah[i].cbSrcLengthUsed < (DWORD)bytes && s->unit)
                s->at -= (LONG)(((DWORD)bytes - s->ah[i].cbSrcLengthUsed) / s->unit);
        }
        if (!len)
            continue;
        h->dwBufferLength = len;
        h->dwFlags = 0;
        if (waveOutPrepareHeader(s->wo, h, sizeof *h) == 0 && waveOutWrite(s->wo, h, sizeof *h) == 0)
            s->queued++;
        else
            h->dwFlags = WHDR_DONE;
        break;
    }
    return s->queued > 0 || !s->done;
}

static u32 snd_ms(struct snd *s)
{
    MMTIME t;
    t.wType = TIME_MS;
    if (waveOutGetPosition(s->wo, &t, sizeof t))
        return s->base_ms;
    return s->base_ms + (t.wType == TIME_MS ? t.u.ms : (u32)((u64)t.u.cb * 1000 / s->pcm.w.nAvgBytesPerSec));
}

/* ------------------------------------------------------------ playing */

static void pump_windows(struct avi *a)
{
    MSG m;
    HWND w[2] = { a->full, a->stage };
    for (int i = 0; i < 2; i++)
        while (w[i] && PeekMessageA(&m, w[i], 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
}

/* nothing to do for ms: until a message or a command (wake) */
static void rest(struct avi *a, DWORD ms)
{
    if (a->flags & MCI_WAIT && ms > 20)
        ms = 20;                        /* the break key ends a wait: it is asked for */
    MsgWaitForMultipleObjects(1, &a->wake, FALSE, ms, QS_ALLINPUT);
}

static void full_open(struct avi *a)
{
    register_class();
    a->full = CreateWindowExA(WS_EX_TOPMOST, "AVIWnd32", "", WS_POPUP, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                              GetSystemMetrics(SM_CYSCREEN), NULL, NULL, GetModuleHandleA("MCIAVI32.DLL"), NULL);
    if (!a->full)
        return;
    SetWindowLongPtrA(a->full, GWLP_USERDATA, (LONG_PTR)a);
    ShowWindow(a->full, SW_SHOW);
    SetFocus(a->full);
    HDC dc = GetDC(a->full);
    RECT r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
    ReleaseDC(a->full, dc);
}

DWORD play_run(struct avi *a)
{
    struct snd s;
    int sound = 0, repeat = (a->flags & MCI_DGV_PLAY_REPEAT) != 0;
    DWORD result = MCI_NOTIFY_SUCCESSFUL;
    if (a->flags & MCI_MCIAVI_PLAY_FULLSCREEN)
        full_open(a);
    a->skipped = 0;
again:
    if (a->vs && a->video_on)
        show_frame(a, a->from, 1);
    else
        a->pos = a->from, a->decoded = -1;  /* sound only: no frames decoded */
    if (a->audio_on)
        sound = snd_open(a, &s, frame_to_ms(a, a->from), frame_to_ms(a, a->to + 1));
    u32 start_ms = frame_to_ms(a, a->from), t0 = GetTickCount(), paused_at = 0, last_ms = start_ms, last_tick = t0;
    if (sound)
        snd_feed(&s, a->as);
    for (;;) {
        pump_windows(a);
        if (a->stop || (a->flags & MCI_WAIT && mciDriverYield(a->id))) {  /* the break key ends a wait */
            result = MCI_NOTIFY_ABORTED;
            break;
        }
        if (a->mode == MCI_MODE_PAUSE) {
            if (!paused_at) {
                paused_at = GetTickCount();
                if (sound)
                    waveOutPause(s.wo);
                clock_set(a, play_clock(a), 0);
            }
            rest(a, 100);
            continue;
        }
        if (paused_at) {
            u32 gap = GetTickCount() - paused_at;
            t0 += gap;
            last_tick += gap;
            paused_at = 0;
            if (sound)
                waveOutRestart(s.wo);
        }
        /* the clock: the sound while it plays, then the tick count */
        u32 now;
        int playing = sound && snd_feed(&s, a->as);
        if (playing && !s.done) {
            now = snd_ms(&s);
            last_ms = now;
            last_tick = GetTickCount();
        } else if (playing) {
            now = snd_ms(&s);
            if (now == last_ms)
                now = last_ms + (GetTickCount() - last_tick);
            else
                last_ms = now, last_tick = GetTickCount();
        } else {
            now = sound ? last_ms + (GetTickCount() - last_tick) : start_ms + (GetTickCount() - t0);
        }
        if (a->mode == MCI_MODE_PLAY)
            clock_set(a, now, 1);
        LONG k = ms_to_frame(a, now);
        if (!a->vs && sound)            /* the end of a file of sound is that of its sound */
            k = !playing ? a->to + 1 : k < a->to ? k : a->to;
        if (k > a->to) {
            if (a->pos < a->to && a->vs && a->video_on)
                show_frame(a, a->to, 1);
            else if (a->pos < a->to)
                a->pos = a->to;
            if (playing && !a->stop) {  /* the sound still plays */
                rest(a, 20);
                continue;
            }
            if (repeat && !a->stop) {
                if (sound)
                    snd_close(&s);
                sound = 0;
                a->from = 0;
                a->clock_told = 0;
                clock_set(a, 0, 0);
                goto again;
            }
            break;
        }
        if (!a->vs) {
            a->pos = k;
            rest(a, 15);                /* for whoever asks for the position */
        } else if (k > a->pos && !a->video_on) {
            a->pos = k;
        } else if (k > a->pos) {
            EnterCriticalSection(&a->cs);
            /* late: the pictures between are not drawn, and those before a key frame not needed */
            LONG i = a->pos + 1;
            if (i < k) {
                LONG key = AVIStreamFindSample(a->vs, a->first + k, FIND_PREV | FIND_KEY) - a->first;
                a->skipped += k - i;
                for (i = key > i ? key : i; i < k; i++)
                    decode(a, i, 0);
            }
            decode(a, k, 1);
            a->pos = k;
            LeaveCriticalSection(&a->cs);
        } else {                        /* until the next frame's time; the sound needs a look now and then */
            u32 due = frame_to_ms(a, a->pos + 1) + 1;
            rest(a, due <= now ? 1 : due - now < 50 ? due - now : 50);
        }
    }
    if (sound)
        snd_close(&s);
    if (a->full) {
        DestroyWindow(a->full);
        a->full = NULL;
        HWND w = out_window(a);
        if (w && IsWindowVisible(w))
            InvalidateRect(w, NULL, FALSE);
    }
    a->mode = MCI_MODE_STOP;
    return result;
}

DWORD WINAPI play_thread(LPVOID p)
{
    struct avi *a = p;
    DWORD r = play_run(a);
    if (a->owed && r == MCI_NOTIFY_SUCCESSFUL) {
        a->owed = 0;
        mciDriverNotify(a->notify, a->id, MCI_NOTIFY_SUCCESSFUL);
    }
    return 0;
}

/* stops a play and waits for its thread */
void play_stop(struct avi *a)
{
    ask_stop(a);
    if (a->thread) {
        while (WaitForSingleObject(a->thread, 20) == WAIT_TIMEOUT)
            pump_windows(a);
        CloseHandle(a->thread);
        a->thread = NULL;
    }
    a->stop = 0;
    a->mode = MCI_MODE_STOP;
}
