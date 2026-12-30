/* USER32.DLL for win98rw: messages for programs that use the W calls.
 * Windows 98 runs a message loop written with the W calls (Wine's own
 * tests do: PeekMessageW, DispatchMessageW). Messages are kept in ANSI:
 * a character message is handed out as its Unicode character, and text
 * goes through the ANSI code page for the few messages that carry it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* the ANSI copy of w, freed with mem_free */
char *narrow(LPCWSTR w)
{
    if (!w)
        return NULL;
    int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = mem_alloc((unsigned)(n > 0 ? n : 1));
    if (s && n > 0)
        WideCharToMultiByte(CP_ACP, 0, w, -1, s, n, NULL, NULL);
    return s;
}

static void char_to_w(MSG *m)
{
    if (m->message == WM_CHAR || m->message == WM_SYSCHAR || m->message == WM_DEADCHAR ||
        m->message == WM_SYSDEADCHAR) {
        char c = (char)m->wParam;
        WCHAR w = 0;
        if (MultiByteToWideChar(CP_ACP, 0, &c, 1, &w, 1) == 1)
            m->wParam = w;
    }
}
static WPARAM char_to_a(UINT msg, WPARAM wp)
{
    if (msg == WM_CHAR || msg == WM_SYSCHAR || msg == WM_DEADCHAR || msg == WM_SYSDEADCHAR) {
        WCHAR w = (WCHAR)wp;
        char c = 0;
        if (WideCharToMultiByte(CP_ACP, 0, &w, 1, &c, 1, NULL, NULL) == 1)
            return (BYTE)c;
    }
    return wp;
}

EXPORT BOOL WINAPI PeekMessageW(LPMSG m, HWND h, UINT lo, UINT hi, UINT rm)
{
    BOOL r = PeekMessageA(m, h, lo, hi, rm);
    if (r)
        char_to_w(m);
    return r;
}
EXPORT BOOL WINAPI GetMessageW(LPMSG m, HWND h, UINT lo, UINT hi)
{
    BOOL r = GetMessageA(m, h, lo, hi);
    if (r > 0)
        char_to_w(m);
    return r;
}
EXPORT LRESULT WINAPI DispatchMessageW(const MSG *m)
{
    if (!m)
        return 0;
    MSG a = *m;
    a.wParam = char_to_a(m->message, m->wParam);
    return USER_WAITS() ? dispatch_program(&a) : DispatchMessageA(&a);
}
EXPORT_TURN BOOL WINAPI PostMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    if (msg == WM_NOTIFY)
        return fail(ERROR_CALL_NOT_IMPLEMENTED);
    return PostMessageA(h, msg, char_to_a(msg, wp), lp);
}
EXPORT_TURN BOOL WINAPI PostThreadMessageW(DWORD tid, UINT msg, WPARAM wp, LPARAM lp)
{
    USER_TURN;
    if (msg == WM_NOTIFY)
        return fail(ERROR_CALL_NOT_IMPLEMENTED);
    return PostThreadMessageA(tid, msg, char_to_a(msg, wp), lp);
}
EXPORT BOOL WINAPI IsDialogMessageW(HWND dlg, LPMSG m)
{
    if (!m)
        return FALSE;
    MSG a = *m;
    a.wParam = char_to_a(m->message, m->wParam);
    return IsDialogMessageA(dlg, &a);
}

/* WM_SETTEXT and WM_GETTEXT carry text: through the ANSI code page */
static LRESULT send_w(HWND h, UINT msg, WPARAM wp, LPARAM lp, int def)
{
    if (def && msg == WM_NOTIFYFORMAT && lp == NF_QUERY)
        return NFR_UNICODE;         /* a Unicode window procedure asks for Unicode */
    if (def && msg == WM_SETTEXT && IS_INTRESOURCE(lp))
        return DefWindowProcA(h, msg, wp, lp);
    if (msg == WM_SETTEXT && lp) {
        char *s = narrow((LPCWSTR)lp);
        LRESULT r = def ? DefWindowProcA(h, msg, wp, (LPARAM)s) : SendMessageA(h, msg, wp, (LPARAM)s);
        mem_free(s);
        return r;
    }
    if (msg == WM_GETTEXT && lp && wp) {
        char *s = mem_alloc((unsigned)wp * 2 + 1);
        if (!s)
            return 0;
        LRESULT r = def ? DefWindowProcA(h, msg, wp * 2, (LPARAM)s) : SendMessageA(h, msg, wp * 2, (LPARAM)s);
        int n = MultiByteToWideChar(CP_ACP, 0, s, -1, (LPWSTR)lp, (int)wp);
        if (n <= 0) {
            ((LPWSTR)lp)[wp - 1] = 0;
            n = (int)wp;
        }
        mem_free(s);
        (void)r;
        return n - 1;
    }
    wp = char_to_a(msg, wp);
    return def ? DefWindowProcA(h, msg, wp, lp) : SendMessageA(h, msg, wp, lp);
}
EXPORT LRESULT WINAPI SendMessageW(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT r = send_w(h, msg, wp, lp, 0);
    if (USER_WAITS())
        take_turn();
    return r;
}
EXPORT LRESULT WINAPI DefWindowProcW(HWND h, UINT msg, WPARAM wp, LPARAM lp) { return send_w(h, msg, wp, lp, 1); }
