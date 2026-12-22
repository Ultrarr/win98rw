/* MCIWnd: the window class "MCIWndClass" that plays a file through MCI,
 * with a play bar, and the MCIWNDM_* messages and MCI command messages of
 * the Video for Windows SDK (the MCIWnd macros of vfw.h send them). The
 * video is drawn by the device into the window ("window handle"), above
 * the play bar: a play/stop button and a position bar to click or drag.
 * Our choices: no menu button and no error message boxes (errors are kept
 * for MCIWndGetError); MCIWndOpenDialog, MCIWndNew, recording and saving
 * are refused; the window's title shows what MCIWNDF_SHOWNAME, _SHOWPOS and
 * _SHOWMODE ask for.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"
#include <digitalv.h>

#define BAR_H 26                        /* the play bar */
#define BTN_W 24

static unsigned len_(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }

struct mw {
    HWND w, owner;
    DWORD style;                        /* MCIWNDF_* */
    MCIDEVICEID dev;
    char alias[16], file[MAX_PATH], device[32], ret[128];
    LONG err;
    UINT zoom;
    int repeat, has_video, dragging;
    UINT active_ms, inactive_ms;
    LONG len, pos;
    DWORD mode;
    SIZE vsize;                         /* the video's own size */
};

static LONG mw_send(struct mw *m, char *out, UINT on, const char *fmt, ...)
{
    char cmd[MAX_PATH + 64], r[128];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vsnprintf_(cmd, sizeof cmd, fmt, ap);
    __builtin_va_end(ap);
    r[0] = 0;
    m->err = (LONG)mciSendStringA(cmd, out ? out : r, out ? on : sizeof r, m->w);
    return m->err;
}

static LONG num(const char *s)
{
    LONG v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v;
}

static LONG status_num(struct mw *m, const char *item)
{
    char r[32];
    if (!m->dev || mw_send(m, r, sizeof r, "status %s %s", m->alias, item))
        return 0;
    return num(r);
}

static int bar_h(struct mw *m) { return m->style & MCIWNDF_NOPLAYBAR ? 0 : BAR_H; }

static void bar_rects(struct mw *m, RECT *btn, RECT *track)
{
    RECT c;
    GetClientRect(m->w, &c);
    SetRect(btn, 0, c.bottom - bar_h(m), BTN_W, c.bottom);
    SetRect(track, BTN_W + 6, c.bottom - bar_h(m) + 6, c.right - 6, c.bottom - 6);
}

static void title(struct mw *m)
{
    if (!(m->style & MCIWNDF_SHOWALL) || GetWindowLongA(m->w, GWL_STYLE) & WS_CHILD)
        return;
    char t[MAX_PATH + 64] = "", mode[32] = "";
    const char *n = m->file;
    for (const char *p = m->file; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            n = p + 1;
    if (m->style & MCIWNDF_SHOWNAME)
        strncpy_(t, n, sizeof t);
    if (m->style & MCIWNDF_SHOWPOS)
        snprintf_(t + len_(t), sizeof t - len_(t), "%s%d", t[0] ? " " : "", (int)m->pos);
    if (m->style & MCIWNDF_SHOWMODE && m->dev && !mw_send(m, mode, sizeof mode, "status %s mode", m->alias))
        snprintf_(t + len_(t), sizeof t - len_(t), "%s(%s)", t[0] ? " " : "", mode);
    SetWindowTextA(m->w, t);
}

static void paint_bar(struct mw *m, HDC dc)
{
    if (!bar_h(m))
        return;
    RECT c, btn, tr;
    GetClientRect(m->w, &c);
    bar_rects(m, &btn, &tr);
    RECT bar = { 0, c.bottom - bar_h(m), c.right, c.bottom };
    FillRect(dc, &bar, GetSysColorBrush(COLOR_BTNFACE));
    DrawEdge(dc, &btn, EDGE_RAISED, BF_RECT);
    HBRUSH text = GetSysColorBrush(COLOR_BTNTEXT);
    HGDIOBJ ob = SelectObject(dc, text), op = SelectObject(dc, GetStockObject(NULL_PEN));
    int cx = (btn.left + btn.right) / 2, cy = (btn.top + btn.bottom) / 2;
    if (m->mode == MCI_MODE_PLAY) {     /* a square: stop */
        RECT s = { cx - 4, cy - 4, cx + 4, cy + 4 };
        FillRect(dc, &s, text);
    } else {                            /* a triangle: play */
        POINT p[3] = { { cx - 3, cy - 6 }, { cx - 3, cy + 6 }, { cx + 4, cy } };
        Polygon(dc, p, 3);
    }
    SelectObject(dc, ob);
    SelectObject(dc, op);
    if (tr.right <= tr.left)
        return;
    RECT groove = { tr.left, (tr.top + tr.bottom) / 2 - 2, tr.right, (tr.top + tr.bottom) / 2 + 2 };
    DrawEdge(dc, &groove, EDGE_SUNKEN, BF_RECT);
    int x = m->len > 0 ? tr.left + (int)((long long)(tr.right - tr.left - 8) * m->pos / m->len) : tr.left;
    RECT thumb = { x, tr.top, x + 8, tr.bottom };
    FillRect(dc, &thumb, GetSysColorBrush(COLOR_BTNFACE));
    DrawEdge(dc, &thumb, EDGE_RAISED, BF_RECT);
}

static void refresh(struct mw *m)
{
    DWORD old_mode = m->mode;
    LONG old_pos = m->pos;
    m->pos = status_num(m, "position");
    char r[32];
    m->mode = MCI_MODE_NOT_READY;
    if (m->dev && !mw_send(m, r, sizeof r, "status %s mode", m->alias))
        m->mode = !strcmp_(r, "playing") ? MCI_MODE_PLAY : !strcmp_(r, "paused") ? MCI_MODE_PAUSE
                : !strcmp_(r, "seeking") ? MCI_MODE_SEEK : MCI_MODE_STOP;
    if (old_pos != m->pos || old_mode != m->mode) {
        if (bar_h(m)) {
            RECT c;
            GetClientRect(m->w, &c);
            c.top = c.bottom - bar_h(m);
            InvalidateRect(m->w, &c, FALSE);
        }
        title(m);
    }
    if (m->owner && m->style & MCIWNDF_NOTIFYMODE && old_mode != m->mode)
        PostMessageA(m->owner, MCIWNDM_NOTIFYMODE, (WPARAM)m->w, (LPARAM)m->mode);
    if (m->owner && m->style & MCIWNDF_NOTIFYPOS && old_pos != m->pos)
        PostMessageA(m->owner, MCIWNDM_NOTIFYPOS, (WPARAM)m->w, (LPARAM)m->pos);
    SetTimer(m->w, 1, m->mode == MCI_MODE_PLAY ? m->active_ms : m->inactive_ms, NULL);
}

static void notify_error(struct mw *m)
{
    if (m->err && m->owner && m->style & MCIWNDF_NOTIFYERROR)
        PostMessageA(m->owner, MCIWNDM_NOTIFYERROR, (WPARAM)m->w, (LPARAM)m->err);
}

/* the window to fit the video (at the zoom) and the bar */
static void layout(struct mw *m, int resize_window)
{
    int vw = m->has_video ? (int)(m->vsize.cx * m->zoom / 100) : 0, vh = m->has_video ? (int)(m->vsize.cy * m->zoom / 100) : 0;
    if (resize_window && !(m->style & MCIWNDF_NOAUTOSIZEWINDOW)) {
        RECT r = { 0, 0, vw > 200 || m->has_video ? vw : 200, vh + bar_h(m) };
        if (r.right < BTN_W + 60)
            r.right = BTN_W + 60;
        AdjustWindowRectEx(&r, (DWORD)GetWindowLongA(m->w, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(m->w, GWL_EXSTYLE));
        SetWindowPos(m->w, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (m->dev && m->has_video) {
        RECT c;
        GetClientRect(m->w, &c);
        if (m->style & MCIWNDF_NOAUTOSIZEMOVIE)
            mw_send(m, NULL, 0, "put %s destination at 0 0 %d %d", m->alias, vw, vh);
        else
            mw_send(m, NULL, 0, "put %s destination at 0 0 %d %d", m->alias, (int)c.right, (int)(c.bottom - bar_h(m)));
    }
    InvalidateRect(m->w, NULL, TRUE);
    if (m->owner && m->style & MCIWNDF_NOTIFYSIZE)
        PostMessageA(m->owner, MCIWNDM_NOTIFYSIZE, (WPARAM)m->w, 0);
}

static void mw_close(struct mw *m)
{
    if (!m->dev)
        return;
    mw_send(m, NULL, 0, "close %s", m->alias);
    m->dev = 0;
    m->file[0] = m->device[0] = 0;
    m->len = m->pos = 0;
    m->has_video = 0;
    m->mode = MCI_MODE_NOT_READY;
    InvalidateRect(m->w, NULL, TRUE);
}

static LONG mw_open(struct mw *m, const char *file)
{
    if ((DWORD_PTR)file == (DWORD_PTR)-1 || !file || !file[0])
        return m->err = MCIERR_UNSUPPORTED_FUNCTION;     /* no open dialog */
    mw_close(m);
    if (mw_send(m, NULL, 0, "open \"%s\" alias %s", file, m->alias)) {
        notify_error(m);
        return m->err;
    }
    m->dev = mciGetDeviceIDA(m->alias);
    strncpy_(m->file, file, sizeof m->file);
    char r[64];
    if (!mw_send(m, r, sizeof r, "capability %s device type", m->alias))
        strncpy_(m->device, r, sizeof m->device);
    m->has_video = !mw_send(m, r, sizeof r, "capability %s has video", m->alias) && !strcmp_(r, "true");
    if (m->has_video) {
        mw_send(m, NULL, 0, "window %s handle %u", m->alias, (unsigned)(DWORD_PTR)m->w);
        if (!mw_send(m, r, sizeof r, "where %s source", m->alias)) {
            const char *p = r;
            LONG v[4] = { 0 };
            for (int i = 0; i < 4; i++) {
                while (*p == ' ')
                    p++;
                v[i] = num(p);
                while (*p >= '0' && *p <= '9')
                    p++;
            }
            m->vsize.cx = v[2];
            m->vsize.cy = v[3];
        }
    }
    m->len = status_num(m, "length");
    m->err = 0;
    layout(m, 1);
    refresh(m);
    if (m->owner && m->style & MCIWNDF_NOTIFYMEDIA)
        PostMessageA(m->owner, MCIWNDM_NOTIFYMEDIA, (WPARAM)m->w, (LPARAM)m->file);
    return 0;
}

static LONG mw_play(struct mw *m, const char *extra)
{
    if (!m->dev)
        return m->err = MCIERR_INVALID_DEVICE_ID;
    mw_send(m, NULL, 0, "play %s%s notify", m->alias, extra);
    notify_error(m);
    refresh(m);
    return m->err;
}

static void seek_at(struct mw *m, int x)
{
    RECT btn, tr;
    bar_rects(m, &btn, &tr);
    if (!m->dev || m->len <= 0 || tr.right - tr.left <= 8)
        return;
    LONG p = (LONG)((long long)(x - tr.left) * m->len / (tr.right - tr.left - 8));
    p = p < 0 ? 0 : p >= m->len ? m->len - 1 : p;
    mw_send(m, NULL, 0, "seek %s to %d", m->alias, (int)p);
    refresh(m);
}

/* a string out to an A or W buffer */
static LONG give(const char *s, LPARAM buf, WPARAM n, int wide)
{
    if (!buf || !n)
        return 0;
    if (wide)
        MultiByteToWideChar(CP_ACP, 0, s, -1, (WCHAR *)buf, (int)n), ((WCHAR *)buf)[n - 1] = 0;
    else
        strncpy_((char *)buf, s, (unsigned)n);
    return 0;
}

static void ansi(char *d, LPARAM s, unsigned n, int wide)
{
    d[0] = 0;
    if (!s)
        return;
    if (wide)
        WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)s, -1, d, (int)n, NULL, NULL), d[n - 1] = 0;
    else
        strncpy_(d, (const char *)s, n);
}

static LRESULT CALLBACK mw_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mw *m = (struct mw *)GetWindowLongPtrA(w, 0);
    char s[MAX_PATH + 64];
    int wide = 0;
    if (!m && msg != WM_CREATE && msg != WM_NCCREATE)
        return DefWindowProcA(w, msg, wp, lp);
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
        if (!m)
            return -1;
        SetWindowLongPtrA(w, 0, (LONG_PTR)m);
        m->w = w;
        m->owner = cs->hwndParent;
        m->style = (DWORD)cs->style & 0xFFFF;
        m->zoom = 100;
        m->active_ms = 500;
        m->inactive_ms = 2000;
        m->mode = MCI_MODE_NOT_READY;
        snprintf_(m->alias, sizeof m->alias, "%u", (unsigned)(DWORD_PTR)w);
        if (cs->lpCreateParams)
            mw_open(m, (const char *)cs->lpCreateParams);
        else
            layout(m, 1);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(w, 1);
        mw_close(m);
        SetWindowLongPtrA(w, 0, 0);
        HeapFree(GetProcessHeap(), 0, m);
        return 0;
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_TIMER:
        refresh(m);
        return 0;
    case WM_SIZE:
        if (m->dev && m->has_video && !(m->style & MCIWNDF_NOAUTOSIZEMOVIE))
            mw_send(m, NULL, 0, "put %s destination at 0 0 %d %d", m->alias, (int)LOWORD(lp),
                    (int)HIWORD(lp) - bar_h(m));
        InvalidateRect(w, NULL, TRUE);
        return 0;
    case WM_ERASEBKGND: {
        RECT c;
        GetClientRect(w, &c);
        c.bottom -= bar_h(m);
        if (!m->has_video)
            FillRect((HDC)wp, &c, GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        if (m->dev && m->has_video)
            mw_send(m, NULL, 0, "update %s hdc %u", m->alias, (unsigned)(DWORD_PTR)dc);
        paint_bar(m, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        RECT btn, tr;
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        bar_rects(m, &btn, &tr);
        if (!bar_h(m) || !m->dev)
            return 0;
        if (PtInRect(&btn, p)) {
            if (m->mode == MCI_MODE_PLAY)
                mw_send(m, NULL, 0, "stop %s", m->alias), refresh(m);
            else
                mw_play(m, "");
        } else if (p.y >= tr.top - 4 && p.y < tr.bottom + 4 && p.x >= tr.left && p.x < tr.right) {
            if (m->mode == MCI_MODE_PLAY)
                mw_send(m, NULL, 0, "stop %s", m->alias);
            m->dragging = 1;
            SetCapture(w);
            seek_at(m, p.x);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (m->dragging)
            seek_at(m, (short)LOWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        if (m->dragging) {
            m->dragging = 0;
            ReleaseCapture();
        }
        return 0;
    case MM_MCINOTIFY:
        if (wp == MCI_NOTIFY_SUCCESSFUL && m->repeat && m->dev) {
            mw_send(m, NULL, 0, "seek %s to start", m->alias);
            mw_play(m, "");
        }
        refresh(m);
        return 0;
    case WM_PALETTECHANGED:
        if ((HWND)wp == w)
            return 0;
        /* fall through */
    case WM_QUERYNEWPALETTE:
    case MCIWNDM_REALIZE:
        if (m->dev && m->has_video)
            mw_send(m, NULL, 0, "realize %s %s", m->alias, msg == WM_PALETTECHANGED || (msg == MCIWNDM_REALIZE && wp) ? "background" : "normal");
        return 0;

    /* the MCI commands as messages */
    case MCI_PLAY:
        return mw_play(m, "");
    case MCI_STOP:
    case MCI_PAUSE:
    case MCI_RESUME:
        mw_send(m, NULL, 0, "%s %s", msg == MCI_STOP ? "stop" : msg == MCI_PAUSE ? "pause" : "resume", m->alias);
        refresh(m);
        return m->err;
    case MCI_SEEK:
        if ((LONG)lp == MCIWND_START)
            mw_send(m, NULL, 0, "seek %s to start", m->alias);
        else if ((LONG)lp == MCIWND_END)
            mw_send(m, NULL, 0, "seek %s to end", m->alias);
        else
            mw_send(m, NULL, 0, "seek %s to %d", m->alias, (int)lp);
        refresh(m);
        return m->err;
    case MCI_STEP:
        mw_send(m, NULL, 0, "step %s by %d%s", m->alias, (int)((LONG)lp < 0 ? -(LONG)lp : (LONG)lp),
                (LONG)lp < 0 ? " reverse" : "");
        refresh(m);
        return m->err;
    case MCI_CLOSE:
        mw_close(m);
        layout(m, 0);
        return 0;
    case MCI_RECORD:
    case MCI_SAVE:
    case MCIWNDM_NEWA:
    case MCIWNDM_NEWW:
    case MCIWNDM_PLAYREVERSE:
    case MCIWNDM_OPENINTERFACE:
    case MCIWNDM_EJECT:
        return m->err = MCIERR_UNSUPPORTED_FUNCTION;

    case MCIWNDM_OPENW:
        wide = 1;
        /* fall through */
    case MCIWNDM_OPENA:
        if (lp == (LPARAM)-1)
            return m->err = MCIERR_UNSUPPORTED_FUNCTION;
        ansi(s, lp, sizeof s, wide);
        return mw_open(m, s);
    case MCIWNDM_GETDEVICEID: return m->dev;
    case MCIWNDM_GETALIAS: return (LRESULT)(DWORD_PTR)w;
    case MCIWNDM_GETSTART: return 0;
    case MCIWNDM_GETLENGTH: return m->len = status_num(m, "length");
    case MCIWNDM_GETEND: return status_num(m, "length");
    case MCIWNDM_GETPOSITIONW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETPOSITIONA:
        m->pos = status_num(m, "position");
        if (lp && wp) {
            snprintf_(s, sizeof s, "%d", (int)m->pos);
            give(s, lp, wp, wide);
        }
        return m->pos;
    case MCIWNDM_GETMODEW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETMODEA:
        refresh(m);
        if (lp && wp) {
            if (!m->dev || mw_send(m, s, sizeof s, "status %s mode", m->alias))
                strncpy_(s, "not ready", sizeof s);
            give(s, lp, wp, wide);
        }
        return m->mode;
    case MCIWNDM_SETTIMEFORMATW:
        wide = 1;
        /* fall through */
    case MCIWNDM_SETTIMEFORMATA:
        ansi(s, lp, 32, wide);
        mw_send(m, NULL, 0, "set %s time format %s", m->alias, s);
        m->len = status_num(m, "length");
        refresh(m);
        return m->err;
    case MCIWNDM_GETTIMEFORMATW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETTIMEFORMATA: {
        DWORD f = MCI_FORMAT_MILLISECONDS;
        if (m->dev && !mw_send(m, s, sizeof s, "status %s time format", m->alias)) {
            f = !strcmp_(s, "frames") ? MCI_FORMAT_FRAMES : MCI_FORMAT_MILLISECONDS;
            give(s, lp, wp, wide);
        }
        return (LRESULT)f;
    }
    case MCIWNDM_SETZOOM:
        m->zoom = (UINT)lp ? (UINT)lp : 100;
        layout(m, 1);
        return 0;
    case MCIWNDM_GETZOOM: return m->zoom;
    case MCIWNDM_SETVOLUME:
        return mw_send(m, NULL, 0, "setaudio %s volume to %u", m->alias, (unsigned)lp);
    case MCIWNDM_GETVOLUME: return 1000;
    case MCIWNDM_SETSPEED:
        return mw_send(m, NULL, 0, "set %s speed %u", m->alias, (unsigned)lp);
    case MCIWNDM_GETSPEED: return 1000;
    case MCIWNDM_SETREPEAT: m->repeat = lp != 0; return 0;
    case MCIWNDM_GETREPEAT: return m->repeat;
    case MCIWNDM_VALIDATEMEDIA: m->len = status_num(m, "length"); refresh(m); return 0;
    case MCIWNDM_PLAYFROM:
        if ((LONG)lp != MCIWND_START)
            snprintf_(s, sizeof s, " from %d", (int)lp);
        else
            strncpy_(s, " from 0", sizeof s);
        return mw_play(m, s);
    case MCIWNDM_PLAYTO:
        snprintf_(s, sizeof s, " to %d", (int)lp);
        return mw_play(m, (LONG)lp == MCIWND_END ? "" : s);
    case MCIWNDM_GET_SOURCE:
    case MCIWNDM_GET_DEST: {
        RECT *r = (RECT *)lp;
        if (!r || mw_send(m, s, sizeof s, "where %s %s", m->alias, msg == MCIWNDM_GET_SOURCE ? "source" : "destination"))
            return m->err ? m->err : MCIERR_NULL_PARAMETER_BLOCK;
        LONG v[4] = { 0 };
        const char *p = s;
        for (int i = 0; i < 4; i++) {
            while (*p == ' ')
                p++;
            v[i] = num(p);
            while (*p >= '0' && *p <= '9')
                p++;
        }
        SetRect(r, v[0], v[1], v[0] + v[2], v[1] + v[3]);
        return 0;
    }
    case MCIWNDM_PUT_SOURCE:
    case MCIWNDM_PUT_DEST: {
        RECT *r = (RECT *)lp;
        if (!r)
            return MCIERR_NULL_PARAMETER_BLOCK;
        return mw_send(m, NULL, 0, "put %s %s at %d %d %d %d", m->alias, msg == MCIWNDM_PUT_SOURCE ? "source" : "destination",
                       (int)r->left, (int)r->top, (int)(r->right - r->left), (int)(r->bottom - r->top));
    }
    case MCIWNDM_CAN_PLAY: return m->dev != 0;
    case MCIWNDM_CAN_WINDOW: return m->has_video;
    case MCIWNDM_CAN_RECORD:
    case MCIWNDM_CAN_SAVE:
    case MCIWNDM_CAN_EJECT:
    case MCIWNDM_CAN_CONFIG: return FALSE;
    case MCIWNDM_PALETTEKICK: return TRUE;
    case MCIWNDM_GETPALETTE: return 0;
    case MCIWNDM_SETPALETTE: return 0;
    case MCIWNDM_GETERRORW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETERRORA:
        if (lp && wp) {
            if (!mciGetErrorStringA((MCIERROR)m->err, s, sizeof s))
                s[0] = 0;
            give(s, lp, wp, wide);
        }
        return m->err;
    case MCIWNDM_GETFILENAMEW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETFILENAMEA:
        give(m->file, lp, wp, wide);
        return 0;
    case MCIWNDM_GETDEVICEW:
        wide = 1;
        /* fall through */
    case MCIWNDM_GETDEVICEA:
        give(m->device, lp, wp, wide);
        return 0;
    case MCIWNDM_SENDSTRINGW:
        wide = 1;
        /* fall through */
    case MCIWNDM_SENDSTRINGA: {
        /* the command without the device: the alias goes after the first word */
        char c[MAX_PATH];
        ansi(c, lp, sizeof c, wide);
        char *rest = c;
        while (*rest && *rest != ' ')
            rest++;
        if (*rest)
            *rest++ = 0;
        mw_send(m, m->ret, sizeof m->ret, "%s %s %s", c, m->alias, rest);
        refresh(m);
        return m->err;
    }
    case MCIWNDM_RETURNSTRINGW:
        wide = 1;
        /* fall through */
    case MCIWNDM_RETURNSTRINGA:
        give(m->ret, lp, wp, wide);
        return m->err;
    case MCIWNDM_SETOWNER: m->owner = (HWND)wp; return 0;
    case MCIWNDM_GETSTYLES: return m->style;
    case MCIWNDM_CHANGESTYLES:
        m->style = (m->style & ~(DWORD)wp) | ((DWORD)lp & (DWORD)wp);
        layout(m, 1);
        return 0;
    case MCIWNDM_SETTIMERS:
        m->active_ms = (UINT)wp ? (UINT)wp : 500;
        m->inactive_ms = (UINT)lp ? (UINT)lp : 2000;
        refresh(m);
        return 0;
    case MCIWNDM_SETACTIVETIMER: m->active_ms = (UINT)wp ? (UINT)wp : 500; return 0;
    case MCIWNDM_SETINACTIVETIMER: m->inactive_ms = (UINT)wp ? (UINT)wp : 2000; return 0;
    case MCIWNDM_GETACTIVETIMER: return m->active_ms;
    case MCIWNDM_GETINACTIVETIMER: return m->inactive_ms;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

EXPORT BOOL WINAPIV MCIWndRegisterClass(void)
{
    WNDCLASSA wc;
    HINSTANCE inst = GetModuleHandleA("MSVFW32.DLL");
    if (GetClassInfoA(inst, "MCIWndClass", &wc))
        return TRUE;
    memset(&wc, 0, sizeof wc);
    wc.style = CS_DBLCLKS | CS_GLOBALCLASS;
    wc.lpfnWndProc = mw_proc;
    wc.cbWndExtra = sizeof(void *);
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "MCIWndClass";
    return RegisterClassA(&wc) != 0;
}

/* dwStyle: window styles, MCIWNDF_* in its low word (where a window
 * class keeps its own styles); the file goes to WM_CREATE */
static HWND create(HWND parent, HINSTANCE inst, DWORD style, const char *file)
{
    if (!MCIWndRegisterClass())
        return NULL;
    if (!(style & 0xFFFF0000))
        style |= parent ? WS_CHILD | WS_BORDER | WS_VISIBLE : WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    return CreateWindowExA(0, "MCIWndClass", "", style, CW_USEDEFAULT, CW_USEDEFAULT, 200, 100, parent, NULL,
                           inst ? inst : GetModuleHandleA(NULL), (LPVOID)file);
}

EXPORT HWND WINAPIV MCIWndCreateA(HWND parent, HINSTANCE inst, DWORD style, LPCSTR file)
{
    return create(parent, inst, style, file && file[0] ? file : NULL);
}

EXPORT HWND WINAPIV MCIWndCreateW(HWND parent, HINSTANCE inst, DWORD style, LPCWSTR file)
{
    char a[MAX_PATH];
    if (file && file[0])
        WideCharToMultiByte(CP_ACP, 0, file, -1, a, sizeof a, NULL, NULL);
    return create(parent, inst, style, file && file[0] ? a : NULL);
}

#undef MCIWndCreate
EXPORT HWND WINAPIV MCIWndCreate(HWND parent, HINSTANCE inst, DWORD style, LPCSTR file)
{
    return MCIWndCreateA(parent, inst, style, file);
}
