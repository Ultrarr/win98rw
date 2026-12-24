/* USER32.DLL for win98rw: Close Program, the window Ctrl+Alt+Del opens.
 *
 * As in Windows 98 it lists the programs' windows, marks those that do
 * not respond, and ends the chosen one: End Task asks a program that
 * responds to close (WM_CLOSE) and ends one that does not, also one that
 * stops responding within END_WAIT ms of being asked; Shut Down is the
 * Start menu's; Cancel closes the window. Pressing Ctrl+Alt+Del again
 * while it is open does not restart the machine (Windows 98 does): it is
 * not worth losing the disk cache's writes.
 *
 * It runs in a thread of its own (W98RW_CloseProgramThread; the shell
 * starts it), which waits in the kernel without being run until the
 * kernel takes Ctrl+Alt+Del (KERNEL32's W98RW_WaitCtrlAltDel, kernel/
 * input.c). So it works while every other thread of every program is
 * busy, the shell's included: the timer preempts them, and this thread
 * runs above normal priority. A thread stuck inside a system DLL cannot
 * be preempted; the kernel's watchdog ends that one (kernel/dpmi.c). The
 * words are English or Russian, by the user's language.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/vendor.h"
#include "../../common/vendor/files.h"
#include "../../common/vendor/msgsrv.h"

enum { T_TITLE, T_END, T_DOWN, T_CANCEL, T_HUNG, T_ASK, T_N };
static const char *const en[T_N] = {
    [T_TITLE] = "Close Program", [T_END] = "&End Task", [T_DOWN] = "&Shut Down",
    [T_CANCEL] = "Cancel", [T_HUNG] = " [Not responding]",
    [T_ASK] = "The program may be busy or may have stopped working.\r\n\r\n"
              "Cancel leaves it as it is.\r\n\r\n"
              "End Task closes it at once; what it has not saved is lost.",
};
static const char *const ru_utf8[T_N] = {
    [T_TITLE] = "Завершение работы программы", [T_END] = "&Снять задачу", [T_DOWN] = "&Завершить работу",
    [T_CANCEL] = "Отмена", [T_HUNG] = " [не отвечает]",
    [T_ASK] = "Программа занята или перестала работать.\r\n\r\n"
              "Отмена: оставить её как есть.\r\n\r\n"
              "Снять задачу: закрыть её сейчас, несохранённые данные пропадут.",
};
static char words[T_N][200];

static void load_words(void)
{
    WORD lang = GetUserDefaultLangID();
    int ru = PRIMARYLANGID(lang) == LANG_RUSSIAN && GetACP() == 1251;
    for (int i = 0; i < T_N; i++) {
        WCHAR w[200];
        int n;
        if (!ru || (n = MultiByteToWideChar(CP_UTF8, 0, ru_utf8[i], -1, w, 200)) <= 0 ||
            !WideCharToMultiByte(CP_ACP, 0, w, n, words[i], sizeof words[i], NULL, NULL))
            lstrcpynA(words[i], en[i], sizeof words[i]);
    }
}

/* the words of EndTask's question (sysbox.c) */
const char *end_word(int k)
{
    static const u8 at[] = { [END_TEXT] = T_ASK, [END_BUTTON] = T_END, [END_CANCEL] = T_CANCEL };
    if (!words[0][0])
        load_words();
    return words[at[k]];
}

#define ID_LIST 100
#define ID_END 101
#define ID_DOWN 102
#define END_WAIT 10000              /* ms a program asked to close may take */
#define CLASS "W98RWCloseProgram"

static HWND dlg, list;
static HWND asked;                  /* End Task asked it to close (WM_CLOSE) */
static DWORD asked_at;

static void end_process(DWORD pid)
{
    HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (p) {
        TerminateProcess(p, 1);
        CloseHandle(p);
    }
}

/* the programs' windows, the selected one kept selected */
static void fill(void)
{
    LRESULT sel = SendMessageA(list, LB_GETCURSEL, 0, 0);
    HWND keep = sel >= 0 ? (HWND)SendMessageA(list, LB_GETITEMDATA, (WPARAM)sel, 0) : NULL;
    SendMessageA(list, WM_SETREDRAW, FALSE, 0);
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    int n = 0, at = 0;
    for (struct wnd *w = desktop->child; w; w = w->next) {
        if (!SHELL_TOP(w) || !ISVIS(w) || !w->text[0] || w->pid == ME())
            continue;
        char t[160];
        lstrcpynA(t, w->text, 120);
        if (thread_hung(w->tid))
            lstrcatA(t, words[T_HUNG]);
        LRESULT i = SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)t);
        SendMessageA(list, LB_SETITEMDATA, (WPARAM)i, (LPARAM)w->h);
        if (w->h == keep)
            at = n;
        n++;
    }
    SendMessageA(list, LB_SETCURSEL, (WPARAM)(n ? at : -1), 0);
    SendMessageA(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
}

static void end_task(void)
{
    LRESULT sel = SendMessageA(list, LB_GETCURSEL, 0, 0);
    struct wnd *w = sel >= 0 ? W((HWND)SendMessageA(list, LB_GETITEMDATA, (WPARAM)sel, 0)) : NULL;
    if (!w)
        return;
    if (thread_hung(w->tid))
        end_process(w->pid);
    else {
        asked = w->h;
        asked_at = GetTickCount();
        PostMessageA(w->h, WM_CLOSE, 0, 0);
    }
    DestroyWindow(dlg);
}

static LRESULT CALLBACK cp_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_END:
            end_task();
            return 0;
        case ID_DOWN:
            DestroyWindow(h);
            ExitWindowsEx(EWX_SHUTDOWN, 0);
            return 0;
        case IDCANCEL:
            DestroyWindow(h);
            return 0;
        case ID_LIST:
            if (HIWORD(wp) == LBN_DBLCLK)
                end_task();
            return 0;
        }
        break;
    case WM_TIMER:                  /* who responds changes */
        fill();
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        dlg = list = NULL;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void open_window(void)
{
    static int registered;
    HINSTANCE inst = GetModuleHandleA("USER32.DLL");
    if (!registered) {
        WNDCLASSA wc = { CS_GLOBALCLASS, cp_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                         (HBRUSH)(COLOR_BTNFACE + 1), NULL, CLASS };
        registered = RegisterClassA(&wc) != 0;
        load_words();
    }
    int cw = 320, ch = 230;
    dlg = CreateWindowExA(WS_EX_TOPMOST | WS_EX_DLGMODALFRAME, CLASS, words[T_TITLE],
                          WS_POPUP | WS_CAPTION | WS_SYSMENU, (scr_w - cw) / 2, (scr_h - ch) / 2, cw, ch,
                          NULL, NULL, inst, NULL);
    if (!dlg)
        return;
    RECT cr;
    GetClientRect(dlg, &cr);
    int bw = (cr.right - 40) / 3, by = cr.bottom - 33;
    list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", NULL,
                           WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                           10, 10, cr.right - 20, by - 20, dlg, (HMENU)ID_LIST, inst, NULL);
    HWND b1 = CreateWindowExA(0, "BUTTON", words[T_END], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                              10, by, bw, 23, dlg, (HMENU)ID_END, inst, NULL);
    HWND b2 = CreateWindowExA(0, "BUTTON", words[T_DOWN], WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              20 + bw, by, bw, 23, dlg, (HMENU)ID_DOWN, inst, NULL);
    HWND b3 = CreateWindowExA(0, "BUTTON", words[T_CANCEL], WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              30 + 2 * bw, by, bw, 23, dlg, (HMENU)IDCANCEL, inst, NULL);
    HGDIOBJ font = GetStockObject(DEFAULT_GUI_FONT);
    HWND parts[] = { list, b1, b2, b3 };
    for (int i = 0; i < 4; i++)
        SendMessageA(parts[i], WM_SETFONT, (WPARAM)font, 0);
    fill();
    SetTimer(dlg, 1, 1000, NULL);
    ShowWindow(dlg, SW_SHOW);
    activate(W(dlg), ACT_USER);         /* Ctrl+Alt+Del: the user's, past the foreground lock */
    SetFocus(list);
}

/* the window's own message loop: Enter is End Task, Esc Cancel, Tab
 * moves between the controls */
static void run_window(void)
{
    MSG m;
    while (dlg && GetMessageA(&m, NULL, 0, 0)) {
        if (m.message == WM_KEYDOWN && dlg && (m.hwnd == dlg || IsChild(dlg, m.hwnd))) {
            if (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE) {
                HWND f = GetFocus();
                int id = m.wParam == VK_ESCAPE ? IDCANCEL : f && f != list ? GetDlgCtrlID(f) : ID_END;
                PostMessageA(dlg, WM_COMMAND, (WPARAM)id, 0);
                continue;
            }
            if (m.wParam == VK_TAB) {
                HWND n = GetNextDlgTabItem(dlg, GetFocus(), GetKeyState(VK_SHIFT) < 0);
                if (n)
                    SetFocus(n);
                continue;
            }
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* a program End Task asked to close: ended if it stops responding
 * before its window goes (one that asks to save its work is left alone) */
static void follow_asked(void)
{
    while (asked && GetTickCount() - asked_at < END_WAIT) {
        struct wnd *w = W(asked);
        if (!w)
            break;
        if (thread_hung(w->tid)) {
            end_process(w->pid);
            break;
        }
        Sleep(250);
    }
    asked = NULL;
}

/* The process of 16-bit Windows that does what VxDs ask of the SHELL
 * device (kernel/appy.c, w16/msgsrv16.c) */
static void msgsrv_start(void)
{
    unsigned b = 0;
    if (vendor(W98RW_MSGSRV_CLAIM, &b, NULL, NULL, 0) || !b)
        return;
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "W16RUN.EXE /MSGSRV";
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

/* WM_DEVICECHANGE to every top-level window for the drives that SUBST made
 * or removed (kernel/subst.c). KERNEL32's DefineDosDevice calls it; what a
 * DOS program did, the thread below tells. */
EXPORT VOID WINAPI W98RW_DriveChange(void)
{
    static struct { DWORD size, type, reserved, units; WORD flags; } v;
    unsigned b = 0, c = 3;
    while (b = 0, c = 3, !vendor(W98RW_SUBST, &b, &c, NULL, 0) && b) {
        HWND l[256];
        int n = 0;
        wnd_init();
        for (struct wnd *w = desktop->child; w && n < 256; w = w->next)
            l[n++] = w->h;              /* a window may go while another answers */
        v.size = 18;
        v.type = 2;                     /* DBT_DEVTYP_VOLUME */
        v.units = b & 0x03FFFFFF;
        v.flags = 1;                    /* DBTF_MEDIA, as on Windows 98 */
        for (int i = 0; i < n; i++) {
            DWORD_PTR r;
            if (IsWindow(l[i]))         /* DBT_DEVICEREMOVECOMPLETE, DBT_DEVICEARRIVAL */
                SendMessageTimeoutA(l[i], WM_DEVICECHANGE, b & SUBST_GONE ? 0x8004 : 0x8000, (LPARAM)&v,
                                    SMTO_ABORTIFHUNG, HUNG_MS, &r);
        }
    }
}

EXPORT DWORD WINAPI W98RW_CloseProgramThread(LPVOID unused)
{
    (void)unused;
    DWORD (WINAPI *wait)(DWORD) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_WaitCtrlAltDel");
    if (!wait)
        return 1;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    DWORD seen = wait(0xFFFFFFFFu);     /* the count now: returns at once */
    for (;;) {
        DWORD now = wait(seen);
        if (now == seen) {              /* a drive changed, or a VxD wants the message server */
            W98RW_DriveChange();
            msgsrv_start();
            continue;
        }
        seen = now;
        wnd_init();
        if (!dlg)
            open_window();
        run_window();
        follow_asked();
    }
}
