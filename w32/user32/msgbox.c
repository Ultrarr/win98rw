/* USER32.DLL for win98rw: MessageBox and MessageBeep.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* Laid out as Windows 98 does (measured there): the message font, text and
 * buttons 11 pixels from the edges and 15 apart, heights and the text's
 * top in whole dialog units (13 pixels are 8 units), a text line at most
 * 5/8 of the screen less the margins. Without a Cancel button (and with
 * more than one) there is no way out but the buttons: the system menu has
 * no Close and the close box is greyed; for a lone OK too, though Escape
 * still ends that one. */
#define MB_UNITS(px) (((px) * 8 + 6) / 13)      /* nearest */
#define MB_UNITS_UP(px) (((px) * 8 + 12) / 13)
#define MB_PIXELS(du) (((du) * 13 + 4) / 8)

struct mbox {
    LPCSTR text;
    const u8 *ids;                      /* the buttons */
    int n;
    HWND *held;                         /* the windows an MB_TASKMODAL box disabled */
    int nheld;
};

/* MB_TASKMODAL without an owner takes the input from every top-level window
 * of the calling thread; one that was disabled before stays so afterwards. */
static void task_hold(struct mbox *b)
{
    int max = 0;
    for (struct wnd *w = desktop->child; w; w = w->next)
        max += w->tid == MET() && !(w->style & WS_DISABLED);
    if (!max || !(b->held = mem_alloc_raw((unsigned)max * sizeof *b->held)))
        return;
    for (struct wnd *w = desktop->child; w && b->nheld < max; w = w->next)
        if (w->tid == MET() && !(w->style & WS_DISABLED))
            b->held[b->nheld++] = w->h;
    for (int i = 0; i < b->nheld; i++)
        EnableWindow(b->held[i], FALSE);
}

static void task_release(struct mbox *b)
{
    HWND *held = b->held;
    int n = b->nheld;
    b->held = NULL;                     /* WM_ENABLE may end the box again */
    b->nheld = 0;
    for (int i = 0; i < n; i++)
        EnableWindow(held[i], TRUE);
    mem_free(held);
}

static INT_PTR CALLBACK mbox_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        int id = LOWORD(wp);
        struct mbox *b = (struct mbox *)GetWindowLongA(h, DWL_USER);
        int ok = 0;
        for (int i = 0; b && i < b->n; i++)
            ok |= b->ids[i] == id;
        if (id == IDCANCEL && !ok && b && b->n == 1 && b->ids[0] == IDOK)
            id = IDOK, ok = 1;          /* Esc closes an OK-only box */
        if (ok) {
            task_release(b);            /* first, so that one of them can be active next */
            EndDialog(h, id);
        }
        return TRUE;
    }
    return FALSE;
}

const char *box_word(int id, WORD lang)
{
    static const u8 words[] = {
        [IDOK] = UI_OK, [IDCANCEL] = UI_CANCEL, [IDABORT] = UI_ABORT, [IDRETRY] = UI_RETRY, [IDIGNORE] = UI_IGNORE,
        [IDYES] = UI_YES, [IDNO] = UI_NO, [IDCLOSE] = UI_CLOSE_BUTTON,
    };
    return ui_text(words[id], lang);
}

EXPORT int WINAPI MessageBoxExA(HWND owner, LPCSTR text, LPCSTR caption, UINT type, WORD lang)
{
    static const struct { u8 n, ids[3]; } kinds[] = {
        [MB_OK] = { 1, { IDOK } }, [MB_OKCANCEL] = { 2, { IDOK, IDCANCEL } },
        [MB_ABORTRETRYIGNORE] = { 3, { IDABORT, IDRETRY, IDIGNORE } }, [MB_YESNOCANCEL] = { 3, { IDYES, IDNO, IDCANCEL } },
        [MB_YESNO] = { 2, { IDYES, IDNO } }, [MB_RETRYCANCEL] = { 2, { IDRETRY, IDCANCEL } },
    };
    wnd_init();
    struct mbox b = { .text = text ? text : "" };
    /* on the debug console too: a box behind a full-screen game is
     * otherwise invisible */
    dbgout("user32: MessageBox \"%s\": %s\n", caption ? caption : "", b.text);
    UINT kind = type & MB_TYPEMASK;
    if (kind > MB_RETRYCANCEL)
        kind = MB_OK;
    b.n = kinds[kind].n;
    b.ids = kinds[kind].ids;
    int def = (int)((type & MB_DEFMASK) >> 8);
    if (def >= b.n)
        def = 0;
    /* measure the text */
    HDC dc = GetDC(NULL);
    HFONT font = message_font();
    HFONT of = SelectObject(dc, font);
    static const LPCSTR icon_ids[4] = { IDI_HAND, IDI_QUESTION, IDI_EXCLAMATION, IDI_ASTERISK };
    UINT ik = (type & MB_ICONMASK) >> 4;
    int iw = ik >= 1 && ik <= 4 ? 48 : 0;           /* the icon and its gap */
    RECT tr;
    rc_set(&tr, 0, 0, scr_w * 5 / 8 - 28 - iw, 0);
    DrawTextA(dc, b.text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_EXPANDTABS | DT_NOPREFIX);
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);
    int bw = 75, bh = 23, gap = 6, mg = 11;
    int buttons_w = b.n * bw + (b.n - 1) * gap;
    int th = *b.text ? tr.bottom - tr.top : 0;
    int sh = MB_PIXELS(MB_UNITS_UP(th) + 1);        /* the text's window */
    int area = imax(sh, iw ? 34 : 0);
    int ty = iw && th < 32 ? MB_PIXELS(MB_UNITS(mg + (32 - th) / 2)) : mg;
    int cw = imax(iw + tr.right - tr.left, buttons_w) + 2 + 2 * mg - 1;
    int ch = mg + area + 15 + bh + mg;
    RECT wr;
    rc_set(&wr, 0, 0, cw, ch);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    int sysmodal = (type & MB_MODEMASK) == MB_SYSTEMMODAL;
    DWORD exstyle = WS_EX_CONTROLPARENT | WS_EX_WINDOWEDGE | (sysmodal ? 0 : WS_EX_DLGMODALFRAME) |
                    (sysmodal || (type & MB_TOPMOST) ? WS_EX_TOPMOST : 0);
    AdjustWindowRectEx(&wr, style, FALSE, exstyle);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    if (!caption)
        caption = ui_text(UI_ERROR, lang);
    int locked = dlg_lock_owner(owner);
    if (!owner && (type & MB_MODEMASK) == MB_TASKMODAL)
        task_hold(&b);
    HWND dlg = CreateWindowExA(exstyle, "#32770", caption, style,
                               (scr_w - cw) / 2, (scr_h - ch) / 2 - 4, ww, wh, owner, NULL, NULL, NULL);
    if (!dlg) {
        if (locked == 1)
            EnableWindow(owner, TRUE);
        task_release(&b);
        return 0;
    }
    SetWindowLongA(dlg, DWL_DLGPROC, (LONG)mbox_proc);
    SetWindowLongA(dlg, DWL_USER, (LONG)&b);
    int cancel = 0;
    for (int i = 0; i < b.n; i++)
        cancel |= b.ids[i] == IDCANCEL;
    if (!cancel)
        DeleteMenu(GetSystemMenu(dlg, FALSE), SC_CLOSE, MF_BYCOMMAND);
    if (iw)
        own_icon(dlg, mg, mg, icon_ids[ik - 1], 20);
    own_child(dlg, 0, "Static", b.text, WS_GROUP | SS_LEFT | SS_NOPREFIX, mg + iw, ty, cw - 2 * mg + 1 - iw, sh, 0xFFFF, font);
    int x = (cw - buttons_w) / 2, y = ch - mg - bh;
    HWND defb = NULL;
    for (int i = 0; i < b.n; i++) {
        HWND c = own_child(dlg, 0, "Button", box_word(b.ids[i], lang),
                           WS_TABSTOP | (i == 0 ? WS_GROUP : 0) | (i == def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                           x + i * (bw + gap), y, bw, bh, b.ids[i], font);
        if (i == def)
            defb = c;
    }
    SendMessageA(dlg, DM_SETDEFID, (WPARAM)b.ids[def], 0);
    ShowWindow(dlg, SW_SHOW);
    if (defb)
        SetFocus(defb);
    MessageBeep(type & MB_ICONMASK);
    int r = (int)modal_loop(dlg, owner, 0);
    task_release(&b);                   /* the box went without a button: WM_QUIT, DestroyWindow */
    return r;
}

EXPORT int WINAPI MessageBoxA(HWND owner, LPCSTR text, LPCSTR caption, UINT type)
{
    return MessageBoxExA(owner, text, caption, type, 0);
}

EXPORT int WINAPI MessageBoxIndirectA(const MSGBOXPARAMSA *p)
{
    return MessageBoxExA(p->hwndOwner, p->lpszText, p->lpszCaption, p->dwStyle, (WORD)p->dwLanguageId);
}

EXPORT int WINAPI MessageBoxExW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type, WORD lang)
{
    char *t = narrow(text), *c = narrow(caption);
    int r = MessageBoxExA(owner, t, c, type, lang);
    mem_free(t);
    mem_free(c);
    return r;
}

EXPORT int WINAPI MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type)
{
    return MessageBoxExW(owner, text, caption, type, 0);
}

/* The sound of the event for t (the registry's sound scheme) through
 * WINMM, else the default sound; when neither plays, a beep on the PC
 * speaker (KERNEL32's W98RW_SpeakerTone), as the SDK describes it.
 * 0FFFFFFFFh asks for the speaker beep alone. */
EXPORT BOOL WINAPI MessageBeep(UINT t)
{
    if (!beep_wanted())                 /* SPI_SETBEEP */
        return TRUE;
    if (t != 0xFFFFFFFFu) {
        const char *a = t == MB_ICONHAND ? "SystemHand" : t == MB_ICONQUESTION ? "SystemQuestion" :
                        t == MB_ICONEXCLAMATION ? "SystemExclamation" :
                        t == MB_ICONASTERISK ? "SystemAsterisk" : "SystemDefault";
        HMODULE w = LoadLibraryA("WINMM.DLL");
        BOOL (WINAPI *play)(LPCSTR, HMODULE, DWORD) = w ? (void *)GetProcAddress(w, "PlaySoundA") : NULL;
        if (play && play(a, NULL, 0x00010000 | 0x0001))     /* SND_ALIAS | SND_ASYNC */
            return TRUE;
    }
    BOOL (WINAPI *tone)(DWORD, DWORD) = K32_PROC("SpeakerTone");
    if (tone)
        tone(880, 150);
    return TRUE;
}
