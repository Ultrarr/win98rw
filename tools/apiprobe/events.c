/* APIPROBE's part about WinEvents (docs/testing/win32.md, "Less common
 * exports of USER32"): SetWinEventHook and what USER32 tells its hooks. A
 * line is one action with the events it causes:
 *   API event <in|out> <action>: event(window object child) ...
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"

typedef VOID (CALLBACK *evproc)(HANDLE, DWORD, HWND, LONG, LONG, DWORD, DWORD);
static HANDLE (WINAPI *hook)(DWORD, DWORD, HMODULE, evproc, DWORD, DWORD, DWORD);
static BOOL (WINAPI *unhook)(HANDLE);
static VOID (WINAPI *notify)(DWORD, HWND, LONG, LONG);

static char line[1100];
static int calls;
static DWORD me_tid, last_tid;
static HANDLE last_hook;
static struct { HWND h; char c; } tag[16];
static int ntag;
static void name(HWND h, char c)
{
    if (ntag < 16)
        tag[ntag].h = h, tag[ntag++].c = c;
}
static char tag_of(HWND h)
{
    if (!h)
        return '0';
    for (int i = ntag - 1; i >= 0; i--)
        if (tag[i].h == h)
            return tag[i].c;
    return h == GetDesktopWindow() ? 'D' : '?';
}
static void gone(void)
{
    for (int i = 0; i < ntag; i++)
        if (!IsWindow(tag[i].h))
            tag[i].h = (HWND)-1;
}
static int shapes;                      /* the pointer's shape is of interest: it also changes with the time a program takes */
static VOID CALLBACK on_event(HANDLE hk, DWORD e, HWND h, LONG obj, LONG child, DWORD tid, DWORD ms)
{
    if (e == EVENT_OBJECT_NAMECHANGE && obj == OBJID_CURSOR && !shapes)
        return;
    calls++;
    last_tid = tid;
    last_hook = hk;
    if (lstrlenA(line) < 1000)
        wsprintfA(line + lstrlenA(line), " %lx(%c %ld %ld%s)", e, tag_of(h), obj, child, tid == me_tid ? "" : " other");
    (void)ms;
}
static void pump(int ms)
{
    DWORD t = GetTickCount();
    MSG m;
    do {
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(10);
    } while (GetTickCount() - t < (DWORD)ms);
}
static const char *mode;
static void done(const char *what)
{
    pump(60);
    say("API event %s %s:%s", mode, what, line);
    line[0] = 0;
    gone();
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcA(h, m, w, l); }

static void key(int vk)
{
    keybd_event((BYTE)vk, (BYTE)MapVirtualKeyA((UINT)vk, 0), 0, 0);
    keybd_event((BYTE)vk, (BYTE)MapVirtualKeyA((UINT)vk, 0), KEYEVENTF_KEYUP, 0);
}
static DWORD WINAPI keys(void *a)
{
    const BYTE *k = a;
    for (; *k; k++) {
        Sleep(250);
        key(*k);
    }
    return 0;
}
static void type_later(const char *k)
{
    DWORD id;
    CloseHandle(CreateThread(0, 0, keys, (void *)k, 0, &id));
}
static INT_PTR CALLBACK dlg(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        name(h, 'd');
        name(GetDlgItem(h, 1), 'o');
        return TRUE;
    }
    if (m == WM_COMMAND)
        EndDialog(h, (INT_PTR)w);
    return FALSE;
}
static HWND child(HWND p, const char *c, const char *t, DWORD style, int id, char tagc, const char *what)
{
    HWND h = CreateWindowExA(0, c, t, WS_CHILD | WS_VISIBLE | style, 10, 10 + 25 * id, 90, id == 3 ? 60 : 20, p, (HMENU)(INT_PTR)id,
                             GetModuleHandleA(0), 0);
    name(h, tagc);
    /* the tag comes after the events of an in-context hook: say '?' there */
    done(what);
    return h;
}

static void actions(DWORD flags, HMODULE mod)
{
    HINSTANCE inst = GetModuleHandleA(0);
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    c.lpszClassName = "APIPROBE events";
    RegisterClassA(&c);
    SetCursorPos(600, 10);
    pump(100);
    line[0] = 0;
    ntag = 0;
    CLR;
    /* always a window under the others, also where no desktop has its own */
    HWND low = CreateWindowExA(0, c.lpszClassName, "low", WS_POPUP, 0, 0, 5, 5, 0, 0, inst, 0);
    HANDLE hk = hook(1, 0x7FFFFFFF, mod, on_event, GetCurrentProcessId(), 0, flags);
    const char *e = err();
    say("API event %s hook: %d %s", mode, hk != 0, e);
    if (!hk)
        return;
    done("nothing");
    HWND w = CreateWindowExA(0, c.lpszClassName, "one", WS_OVERLAPPEDWINDOW | WS_VSCROLL, 100, 100, 300, 250, 0, 0, inst, 0);
    name(w, 'w');
    done("create");
    ShowWindow(w, SW_SHOWNA);
    done("show");
    SetForegroundWindow(w);
    done("foreground");
    notify(0x4242, w, 5, 6);
    done("notify");
    notify(EVENT_OBJECT_NAMECHANGE, 0, -4, 0);
    done("notify no window");
    SetWindowTextA(w, "two");
    done("text");
    MoveWindow(w, 120, 110, 300, 250, TRUE);
    done("move");
    MoveWindow(w, 120, 110, 320, 260, TRUE);
    done("size");
    HWND ow = CreateWindowExA(0, c.lpszClassName, "owned", WS_POPUP | WS_BORDER | WS_VISIBLE, 500, 100, 50, 50, w, 0, inst, 0);
    name(ow, 'p');
    done("owned popup");
    SetWindowTextA(ow, "new");
    done("popup text");
    ShowOwnedPopups(w, FALSE);
    done("owned hidden");
    ShowOwnedPopups(w, TRUE);
    done("owned shown");
    DestroyWindow(ow);
    done("owned destroy");
    EnableWindow(w, FALSE);
    done("disable");
    EnableWindow(w, TRUE);
    done("enable");
    HWND b = child(w, "BUTTON", "&But", BS_AUTOCHECKBOX | WS_TABSTOP, 1, 'b', "button");
    HWND ed = child(w, "EDIT", "abc", WS_BORDER | WS_TABSTOP, 2, 'e', "edit");
    HWND l = child(w, "LISTBOX", "", WS_BORDER | WS_TABSTOP, 3, 'l', "list");
    HWND s = child(w, "STATIC", "text", 0, 6, 's', "static");
    HWND sb = child(w, "SCROLLBAR", "", 0, 7, 'r', "scroll bar");
    SetFocus(b);
    done("focus button");
    SetFocus(ed);
    done("focus edit");
    SendMessageA(ed, WM_CHAR, 'x', 0);
    done("char");
    SendMessageA(ed, EM_SETSEL, 0, 2);
    done("edit select");
    SetWindowTextA(ed, "new");
    done("edit text");
    SetFocus(l);
    done("focus empty list");
    SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"a");
    SendMessageA(l, LB_ADDSTRING, 0, (LPARAM)"b");
    done("list add");
    SendMessageA(l, LB_SETCURSEL, 1, 0);
    done("list select");
    SendMessageA(l, WM_KEYDOWN, VK_UP, 0);
    done("list key");
    SendMessageA(l, LB_DELETESTRING, 0, 0);
    done("list delete");
    SendMessageA(l, LB_INSERTSTRING, 0, (LPARAM)"c");
    done("list insert");
    SendMessageA(l, LB_RESETCONTENT, 0, 0);
    done("list reset");
    SetWindowTextA(s, "other");
    done("static text");
    SetWindowTextA(b, "&Name");
    done("button text");
    HWND ml = child(w, "LISTBOX", "", WS_BORDER | LBS_MULTIPLESEL, 8, 'm', "multiple list");
    SendMessageA(ml, LB_ADDSTRING, 0, (LPARAM)"a");
    SendMessageA(ml, LB_ADDSTRING, 0, (LPARAM)"b");
    done("multiple list add");
    SendMessageA(ml, LB_SETSEL, TRUE, 1);
    done("multiple list select");
    SendMessageA(ml, LB_SETSEL, FALSE, 1);
    done("multiple list unselect");
    SendMessageA(ml, LB_SETSEL, TRUE, -1);
    done("multiple list select all");
    SendMessageA(ml, LB_SETCARETINDEX, 1, 0);
    done("multiple list caret");
    DestroyWindow(ml);
    done("shown child destroy");
    HWND cb = child(w, "COMBOBOX", "", CBS_DROPDOWNLIST, 9, 'c', "combo");
    name((HWND)FindWindowExA(cb, 0, "EDIT", 0), 'E');
    SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)"a");
    SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)"b");
    done("combo add");
    SendMessageA(cb, CB_SETCURSEL, 1, 0);
    done("combo select");
    SendMessageA(cb, CB_SHOWDROPDOWN, TRUE, 0);
    done("combo open");
    SendMessageA(cb, CB_SHOWDROPDOWN, FALSE, 0);
    done("combo close");
    DestroyWindow(cb);
    done("combo destroy");
    HWND ce = child(w, "COMBOBOX", "", CBS_DROPDOWN, 9, 'c', "combo with a field");
    DestroyWindow(ce);
    pump(60);
    gone();
    line[0] = 0;
    SendMessageA(b, BM_SETCHECK, 1, 0);
    done("check");
    SendMessageA(b, BM_SETSTATE, 1, 0);
    done("push");
    SendMessageA(b, BM_SETSTATE, 0, 0);
    done("release");
    SetScrollRange(sb, SB_CTL, 0, 50, FALSE);
    done("scroll range");
    SetScrollPos(sb, SB_CTL, 5, TRUE);
    done("scroll pos");
    SetScrollPos(w, SB_VERT, 7, TRUE);
    done("window scroll pos");
    EnableScrollBar(w, SB_VERT, ESB_DISABLE_BOTH);
    done("scroll bar disable");
    ShowScrollBar(w, SB_VERT, FALSE);
    done("scroll bar hide");
    MoveWindow(b, 12, 36, 90, 20, TRUE);
    done("child move");
    ShowWindow(b, SW_HIDE);
    done("child hide");
    ShowWindow(b, SW_SHOW);
    done("child show");
    BringWindowToTop(b);
    done("child to top");
    BringWindowToTop(sb);
    done("other child to top");
    SetWindowPos(sb, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    done("child to bottom");
    SetWindowPos(w, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    done("frame changed");
    SetWindowPos(w, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    done("nothing changed");
    SetWindowLongA(w, GWL_STYLE, GetWindowLongA(w, GWL_STYLE) & ~WS_MAXIMIZEBOX);
    done("style");
    SetParent(b, 0);
    done("parent none");
    SetParent(b, w);
    done("parent back");
    SetFocus(w);
    done("focus window");
    CreateCaret(w, 0, 2, 10);
    done("caret create");
    SetCaretPos(5, 5);
    done("caret move hidden");
    ShowCaret(w);
    done("caret show");
    SetCaretPos(9, 5);
    done("caret move");
    HideCaret(w);
    done("caret hide");
    DestroyCaret();
    done("caret destroy");
    SetCapture(w);
    done("capture");
    ReleaseCapture();
    done("capture end");
    SetCursorPos(200, 200);
    done("pointer over the window");
    SetCursor(LoadCursorA(0, (LPCSTR)IDC_ARROW));
    pump(30);
    shapes = 1;
    SetCursor(LoadCursorA(0, (LPCSTR)IDC_WAIT));
    done("pointer shape");
    shapes = 0;
    ShowCursor(FALSE);
    done("pointer hidden");
    ShowCursor(TRUE);
    done("pointer shown");
    SetCursorPos(600, 10);
    done("pointer away");
    MessageBeep(0);
    done("beep");
    ShowWindow(w, SW_MINIMIZE);
    done("minimize");
    ShowWindow(w, SW_RESTORE);
    done("restore");
    ShowWindow(w, SW_MAXIMIZE);
    done("maximize");
    ShowWindow(w, SW_RESTORE);
    done("restore again");
    HMENU m = CreatePopupMenu(), sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, 13, "Sub");
    AppendMenuA(m, MF_STRING, 11, "One");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, "Two");
    static const char mk[] = { VK_DOWN, VK_DOWN, VK_RIGHT, VK_LEFT, VK_ESCAPE, 0 };
    type_later(mk);
    TrackPopupMenu(m, 0, 150, 150, 0, w, 0);
    done("popup menu");
    DestroyMenu(m);
    HMENU bar = CreateMenu();
    m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, 11, "One");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)m, "&File");
    AppendMenuA(bar, MF_STRING, 12, "&Go");
    SetMenu(w, bar);
    done("set menu");
    static const char bk[] = { VK_RIGHT, VK_LEFT, VK_DOWN, VK_ESCAPE, VK_ESCAPE, 0 };
    type_later(bk);
    SendMessageA(w, WM_SYSCOMMAND, SC_KEYMENU, 0);
    done("menu bar");
    static const char ek[] = { VK_ESCAPE, VK_ESCAPE, 0 };
    type_later(ek);
    SendMessageA(w, WM_SYSCOMMAND, SC_KEYMENU, ' ');
    done("system menu");
    EnableMenuItem(bar, 12, MF_GRAYED);
    DrawMenuBar(w);
    done("menu item grey");
    static const char sk[] = { VK_RIGHT, VK_RETURN, 0 };
    type_later(sk);
    SendMessageA(w, WM_SYSCOMMAND, SC_SIZE, 0);
    done("size by keys");
    static struct { DLGTEMPLATE t; WORD menu, cls, title; DLGITEMTEMPLATE i; WORD c[2], text[3], extra; } __attribute__((packed, aligned(4))) dt = {
        { WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 1, 10, 10, 80, 40 }, 0, 0, 0,
        { WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 5, 5, 40, 14, 1 }, { 0xFFFF, 0x80 }, { 'O', 'K', 0 }, 0 };
    static const char rk[] = { VK_RETURN, 0 };
    type_later(rk);
    DialogBoxIndirectParamA(inst, &dt.t, w, dlg, 0);
    done("dialog");
    HWND w2 = CreateWindowExA(0, c.lpszClassName, "second", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 300, 200, 150, 100, 0, 0, inst, 0);
    name(w2, '2');
    done("second window");
    SetForegroundWindow(w);
    done("switch");
    DestroyWindow(w2);
    done("second destroyed");
    SetWindowPos(w, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    done("to the bottom");
    ShowWindow(w, SW_HIDE);
    done("hide");
    DestroyWindow(l);
    done("child destroy");
    DestroyWindow(w);
    done("destroy");
    CLR;
    BOOL u = unhook(hk);
    e = err();
    notify(0x4242, 0, 1, 1);
    done("notify after the end");
    CLR;
    BOOL v = unhook(hk);
    const char *e2 = err();
    say("API event %s unhook: %d %s again %d %s", mode, u, e, v, e2);
    DestroyWindow(low);
}

static HANDLE cb_hook;
static VOID CALLBACK end_self(HANDLE hk, DWORD e, HWND h, LONG obj, LONG child, DWORD tid, DWORD ms)
{
    on_event(hk, e, h, obj, child, tid, ms);
    unhook(cb_hook);
}
static DWORD WINAPI notify_thread(void *a)
{
    int how = (int)(INT_PTR)a;
    MSG m;
    if (how & 1)
        PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE);
    notify(0x4243, 0, 3, 4);
    if (how & 4)
        notify(0x4244, tag[0].h, 3, 4);
    CLR;
    BOOL r = unhook(cb_hook);
    say("API event unhook in another thread: %d %s", r, err());
    if (how & 2)
        Sleep(400);
    return 0;
}
static HANDLE try(const char *what, DWORD lo, DWORD hi, HMODULE m, evproc p, DWORD pid, DWORD tid, DWORD f)
{
    CLR;
    HANDLE h = hook(lo, hi, m, p, pid, tid, f);
    const char *e = err();
    CLR;
    BOOL u = h ? unhook(h) : 0;
    say("API event hook %s: %d %s end %d", what, h != 0, e, u);
    return h;
}

void events(const char *only)
{
    HMODULE usr = GetModuleHandleA("USER32.DLL"), exe = GetModuleHandleA(0);
    DWORD pid = GetCurrentProcessId(), id;
    MSG m;
    hook = (void *)GetProcAddress(usr, "SetWinEventHook");
    unhook = (void *)GetProcAddress(usr, "UnhookWinEvent");
    notify = (void *)GetProcAddress(usr, "NotifyWinEvent");
    if (!hook || !unhook || !notify) {
        say("API event: not exported");
        return;
    }
    me_tid = GetCurrentThreadId();
    if (*only != 'a') {
        mode = "rules";
        try("no procedure", 1, 2, 0, 0, 0, 0, 0);
        try("min above max", 9, 2, 0, on_event, 0, 0, 0);
        try("min 0", 0, 2, 0, on_event, 0, 0, 0);
        try("max negative", 1, 0xFFFFFFFF, 0, on_event, 0, 0, 0);
        try("all of all", 1, 0x7FFFFFFF, 0, on_event, 0, 0, 0);
        try("in context no module", 1, 2, 0, on_event, pid, 0, 4);
        try("in context no module all", 1, 2, 0, on_event, 0, 0, 4);
        try("in context exe all", 1, 2, exe, on_event, 0, 0, 4);
        try("in context bad module", 1, 2, (HMODULE)0x1234, on_event, 0, 0, 4);
        try("out of context module", 1, 2, exe, on_event, pid, 0, 0);
        try("bad process", 1, 2, 0, on_event, 0x1234, 0, 0);
        try("bad thread", 1, 2, 0, on_event, 0, 0x1234, 0);
        try("own thread", 1, 2, 0, on_event, 0, me_tid, 0);
        try("own both", 1, 2, 0, on_event, pid, me_tid, 0);
        try("flags 8", 1, 2, 0, on_event, 0, 0, 8);
        try("skip own process", 1, 2, 0, on_event, 0, 0, 2);
        CLR;
        BOOL r = unhook((HANDLE)0x1234);
        say("API event unhook bad: %d %s", r, err());
        for (int f = 0; f < 8; f++) {
            HANDLE h = hook(0x4240, 0x424F, f & 4 ? exe : 0, on_event, pid, 0, (DWORD)f);
            calls = 0;
            notify(0x4242, 0, 1, 2);
            int c0 = calls;
            PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE);
            int c1 = calls;
            notify(0x4242, 0, 1, 3);
            Sleep(100);
            int c2 = calls;
            SendMessageA(GetDesktopWindow(), WM_NULL, 0, 0);
            int c3 = calls;
            DWORD qs = GetQueueStatus(QS_ALLINPUT) & ~0x00270027u;    /* not the pointer and the windows before */
            DWORD mw = MsgWaitForMultipleObjects(0, 0, FALSE, 50, QS_ALLINPUT);
            int c4 = calls;
            pump(30);
            say("API event flags %d: at once %d peek %d then sleep %d send %d queue %lx wait %d gave %lx pump %d handle %d%s", f, c0, c1, c2, c3,
                qs, c4, mw, calls, line[0] ? last_hook == h : 0, line);
            line[0] = 0;
            notify(0x4250, 0, 1, 2);
            notify(0x423F, 0, 1, 2);
            pump(30);
            say("API event flags %d out of range:%s", f, line);
            line[0] = 0;
            unhook(h);
        }
        HANDLE a = hook(0x4240, 0x424F, 0, on_event, pid, 0, 0);
        cb_hook = hook(0x4240, 0x424F, 0, end_self, pid, 0, 0);
        notify(0x4241, 0, 1, 1);
        notify(0x4241, 0, 1, 2);
        pump(50);
        say("API event two hooks, one ends itself:%s", line);
        line[0] = 0;
        notify(0x4241, 0, 1, 1);
        unhook(a);
        pump(50);
        say("API event ended before it is told:%s", line);
        line[0] = 0;
        tag[0].h = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 5, 5, 0, 0, exe, 0);
        tag[0].c = 's', ntag = 1;
        for (int k = 0; k < 16; k++) {
            /* 8: a hook in context, else of one thread or of the process */
            cb_hook = k & 8 ? hook(0x4240, 0x424F, exe, on_event, pid, 0, 4) : hook(0x4240, 0x424F, 0, on_event, k == 7 ? 0 : pid, k == 7 ? me_tid : 0, 0);
            HANDLE t = CreateThread(0, 0, notify_thread, (void *)(INT_PTR)(k & 7), 0, &id);
            Sleep(200);
            pump(100);
            say("API event from another thread %d:%s its id %d", k, line, line[0] ? last_tid == id : 0);
            line[0] = 0;
            WaitForSingleObject(t, 3000);
            CloseHandle(t);
            CLR;
            r = unhook(cb_hook);
            say("API event unhook after the other thread: %d %s", r, err());
        }
        DestroyWindow(tag[0].h);
    }
    if (!*only || only[1] == 'o') {     /* "ao": the actions, out of context; "ai": in context */
        mode = "out";
        actions(0, 0);
    }
    if (!*only || only[1] == 'i') {
        mode = "in";
        actions(4, exe);
    }
}
