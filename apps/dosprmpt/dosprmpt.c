/* DOSPRMPT.EXE - "MS-DOS Prompt" for win98rw: a DOS VM in a window.
 *
 * DOSPRMPT [program [arguments]] starts the program (default: COMSPEC, the
 * command shell) in a new DOS VM and shows its text screen in a window,
 * as the MS-DOS Prompt of Windows 98 does. Keys typed into the window go
 * to the VM; Alt+Enter puts it full screen (Alt+Enter there brings it back
 * into the window). The window closes when the VM ends; closing the
 * window while the VM runs asks first, and ends the VM by typing EXIT.
 * A VM that sets a graphics mode the window cannot show goes full screen
 * by itself. A Windows program its DOS program runs (EXEC of a PE or NE
 * file, START.COM) starts on the desktop (wx_take).
 *
 * The mouse: while a DOS program uses INT 33h, the pointer and buttons
 * over the window go to it (the kernel's mouse for DOS windows,
 * kernel/vmouse.c, draws its text cursor only full screen). Otherwise, or with
 * Shift held, dragging marks a block of text, as QuickEdit does in
 * Windows 98: Enter or the right button copies it to the clipboard, Esc
 * drops it, and the right button with nothing marked pastes the
 * clipboard's text into the VM's keyboard buffer.
 *
 * Graphics: a program in one of the VGA's standard graphics modes (CGA
 * modes 4-6, 0Dh-12h, 13h and its unchained "mode X") keeps running in
 * the window, as in Windows 98: the kernel gives the VM a virtual VGA
 * (kernel/vvga.c) and the window shows its picture, 320-pixel modes and
 * 200-line modes at double size. Other modes go full screen. Marking
 * works in graphics too and copies a bitmap (CF_DIB).
 *
 * A program that starts a DOS program gets the handle of DOSPRMPT.EXE's
 * process (KERNEL32, start.c), which therefore ends with the DOS program's
 * exit code (serve). For a console program's child, which goes on in its
 * console, the window comes only when the program runs a while (SHOW_MS).
 *
 * Uses KERNEL32's W98RW_DosVm* functions (looked up with GetProcAddress,
 * so on another Windows it just says it needs win98rw). No C runtime:
 * imports only KERNEL32, USER32 and GDI32. The strings are resources in
 * English and Russian (dosprmpt.rc); LoadStringA picks the user's language,
 * from DOSPRMPT.DLL's own resources in the DLL.
 *
 * DOSPRMPT /T is the CI self-test: it types a command, checks the output
 * in the window, runs MOUSTEST.COM and clicks it through the window,
 * copies a line with the mouse and pastes a command, goes full screen and
 * back, has WINXTEST.COM and START /W start Windows programs from the
 * window, types EXIT and checks that the VM and the window end, and that
 * the title is our resource string. It
 * prints DOSPRMPT: PASS or DOSPRMPT: FAIL n to the QEMU debug console
 * (port E9h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include "dosprmptres.h"
#define APP_STRINGS (IDS_DOS_LAST + 1)
#include "../app.h"

/* KERNEL32's functions for DOS windows (setup) */
static DWORD (WINAPI *vm_create)(LPCSTR, LPCSTR);
static DWORD (WINAPI *vm_screen)(DWORD, LPVOID, DWORD);
static DWORD (WINAPI *vm_keys)(DWORD, const BYTE *, DWORD);
static BOOL (WINAPI *vm_full)(DWORD, BOOL);
static BOOL (WINAPI *vm_request_full)(DWORD);
/* newer kernels only: NULL without */
static BOOL (WINAPI *vm_mouse)(DWORD, int, int, DWORD, DWORD);
static DWORD (WINAPI *vm_paste)(DWORD, const BYTE *, DWORD);
static DWORD (WINAPI *vm_gfx)(DWORD, LPVOID, DWORD, BOOL);
static BOOL (WINAPI *vm_vcpi)(DWORD, BOOL);
static DWORD (WINAPI *vm_winreq)(DWORD, LPVOID, DWORD);
static BOOL (WINAPI *vm_windone)(DWORD, DWORD, DWORD);
static DWORD (WINAPI *vm_titles)(DWORD, LPVOID, DWORD);
static DWORD (WINAPI *clip_get)(LPVOID, DWORD);
static BOOL (WINAPI *clip_put)(LPCVOID, DWORD);
static DWORD (WINAPI *vm_run)(LPCSTR, LPCSTR);
static DWORD (WINAPI *vm_serve)(DWORD);
static DWORD (WINAPI *vm_console)(void);

static const struct { void *fn; const char *name; } vm_fns[] = {
    { &vm_create, "W98RW_DosVmCreate" }, { &vm_screen, "W98RW_DosVmScreen" }, { &vm_keys, "W98RW_DosVmKeys" },
    { &vm_full, "W98RW_DosVmFullScreen" }, { &vm_request_full, "W98RW_DosVmRequestFullScreen" },
    { &vm_mouse, "W98RW_DosVmMouse" }, { &vm_paste, "W98RW_DosVmPaste" }, { &vm_gfx, "W98RW_DosVmGraphics" },
    { &vm_vcpi, "W98RW_DosVmVcpi" }, { &vm_winreq, "W98RW_DosVmWinRequest" }, { &vm_windone, "W98RW_DosVmWinDone" },
    { &vm_titles, "W98RW_DosVmTitles" }, { &clip_get, "W98RW_DosClipGet" }, { &clip_put, "W98RW_DosClipPut" },
    { &vm_run, "W98RW_DosVmRun" }, { &vm_serve, "W98RW_DosVmServe" }, { &vm_console, "W98RW_DosVmConsole" },
};

#define MAXCOLS 132
#define MAXROWS 60
#define SCRSIZE (16 + MAXCOLS * MAXROWS * 2)
#define GFXSIZE (16 + 768 + 800 * 600)   /* a picture (W98RW_DosVmGraphics) */

/* one DOS window; several can be open in a program that hosts them
 * through DOSPRMPT.DLL */
struct dw {
    DWORD f_vm;                         /* the VM's id, 0 once it ended */
    BYTE f_scr[SCRSIZE];                /* header + cells, as last read */
    int f_have_screen;
    int f_cols, f_rows;
    HWND f_wnd;
    int f_blink_on;
    BYTE f_title_gen;                   /* screen header byte 12 at the last title */
    BYTE f_pend[256];                   /* keys waiting for room in the VM's queue (16) */
    int f_pend_n;
    BYTE f_down[32];                    /* keys the VM was told are down (key_id) */
    BYTE f_synth;                       /* Shift 1, Ctrl 2, Alt 4 pressed around a BIOS key */
    int f_sel;                          /* marking text: 0 no, 1 dragging, 2 marked */
    int f_ax, f_ay, f_bx, f_by;         /* the block: where it started, where it ends (cells) */
    int f_mbtn;                         /* buttons the VM's mouse has */
    int f_mcap;                         /* the mouse is captured for the VM */
    BYTE f_paste[1024];                 /* pasted text waiting for room in the VM's buffer */
    int f_paste_n, f_paste_r;
    BYTE *f_gfx;                        /* the picture in a graphics mode, or NULL */
    int f_gw, f_gh, f_sx, f_sy;         /* its size and how much it is enlarged */
    int f_shown_gfx;                    /* the window is sized for the picture */
    char f_prog[128], f_args[128];      /* what it runs ("": the command shell) */
    int f_vcpi;                         /* 1 its program's VCPI question is open, 2 answered */
    HANDLE f_wx_proc;                   /* a Windows program the VM waits for (START /W) */
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[256];
    } f_bmi;
    HPALETTE f_pal;                     /* f_bmi's colours on a 256-colour screen, or NULL */
    int f_pal_old;                      /* they have changed since */
};
static struct dw *D;                    /* the window being handled */
#define vm (D->f_vm)
#define scr (D->f_scr)
#define have_screen (D->f_have_screen)
#define cols (D->f_cols)
#define rows (D->f_rows)
#define main_wnd (D->f_wnd)
#define blink_on (D->f_blink_on)
#define pend (D->f_pend)
#define pend_n (D->f_pend_n)
#define sel (D->f_sel)
#define paste_n (D->f_paste_n)
#define paste_r (D->f_paste_r)
#define gfx_mode (have_screen && (scr[3] & 0x20) && D->f_gfx && D->f_gw)

static int cw = 8, ch = 16;             /* character cell in pixels */
static HFONT font;
static int test_mode;                   /* DOSPRMPT /T (selftest.h) */
static int test_keys;                   /* /T /K: QEMU supplies the keystrokes for MOUSTEST */
static int standalone;                  /* DOSPRMPT.EXE: quit with the last window */
static int windows;                     /* open DOS windows */
static int serving;                     /* the process ends with its DOS program (serve) */
static DWORD from_console;              /* a console program started it: CON_* (vm_console) */
#define CON_CHILD 1
#define CON_HIDE 4                      /* its console is not seen: no window */
#define SHOW_MS 250                     /* our choice: compilers and unpackers run many short programs */

#define TIMER_POLL 1
#define TIMER_BLINK 2
#define TIMER_TEST 3
#define TIMER_SHOW 4

/* the 16 text colours of the VGA */
static const COLORREF vga[16] = {
    RGB(0, 0, 0), RGB(0, 0, 170), RGB(0, 170, 0), RGB(0, 170, 170),
    RGB(170, 0, 0), RGB(170, 0, 170), RGB(170, 85, 0), RGB(170, 170, 170),
    RGB(85, 85, 85), RGB(85, 85, 255), RGB(85, 255, 85), RGB(85, 255, 255),
    RGB(255, 85, 85), RGB(255, 85, 255), RGB(255, 255, 85), RGB(255, 255, 255),
};

/* the text cell at x, y: its character, then its colours */
static const BYTE *cell_of(int x, int y) { return scr + 16 + (y * cols + x) * 2; }
static int is_text(void) { return have_screen && (scr[3] & 1); }

static int box(HWND owner, const char *text, UINT flags)
{
    return MessageBoxA(owner, text, str(IDS_DOS_TITLE), flags);
}

/* ------------------------------------------------------------ MS-DOS mode */

/* A DOS program that needs VCPI (Origin's JEMM, older DOS extenders)
 * cannot run in a DOS window: the kernel gives VCPI only to a program
 * that has the machine (docs/VCPI.md). Such a program runs in "MS-DOS
 * mode", as in Windows 98: the desktop ends, AUTOEXEC.BAT runs
 * DOSMODE.BAT in the Windows directory (the mouse driver, the program in
 * its folder) and starts the desktop again. The programs set to run so
 * are values of HKLM\Software\win98rw\DosMode: the full path in capitals,
 * DWORD 1. The kernel stops a program that asks for VCPI in a window and
 * the window asks the user (W98RW_DosVmVcpi answers); the system menu
 * sets or clears it by hand. */
#define IDM_DOSMODE 0x7F10
static const char dm_key[] = "Software\\win98rw\\DosMode";
static int went_dos;                    /* DosPromptOpen: the desktop ends for it */
static int vcpi_seen;                   /* the self-test: a VCPI question came */

static void dm_name(const char *prog, char *out, DWORD n)
{
    if (!GetFullPathNameA(prog, n, out, NULL))
        lstrcpynA(out, prog, (int)n);
    CharUpperA(out);
}

static int dm_get(const char *prog)
{
    char name[MAX_PATH];
    HKEY k;
    DWORD v = 0, t, n = sizeof v;
    if (!prog[0] || RegOpenKeyExA(HKEY_LOCAL_MACHINE, dm_key, 0, KEY_READ, &k))
        return 0;
    dm_name(prog, name, sizeof name);
    if (RegQueryValueExA(k, name, NULL, &t, (BYTE *)&v, &n) || t != REG_DWORD)
        v = 0;
    RegCloseKey(k);
    return v == 1;
}

static void dm_set(const char *prog, int on)
{
    char name[MAX_PATH];
    HKEY k;
    DWORD one = 1;
    if (!prog[0] || RegCreateKeyExA(HKEY_LOCAL_MACHINE, dm_key, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL))
        return;
    dm_name(prog, name, sizeof name);
    if (on)
        RegSetValueExA(k, name, 0, REG_DWORD, (const BYTE *)&one, sizeof one);
    else
        RegDeleteValueA(k, name);
    RegCloseKey(k);
}

static void put(HANDLE f, const char *a, const char *b)
{
    DWORD w;
    WriteFile(f, a, (DWORD)lstrlenA(a), &w, NULL);
    if (b)
        WriteFile(f, b, (DWORD)lstrlenA(b), &w, NULL);
    WriteFile(f, "\r\n", 2, &w, NULL);
}

/* DOSMODE.BAT for prog (in its own folder) and asks the desktop
 * shell to end; owner: the window for messages */
static void dos_mode(HWND owner, const char *prog, const char *args)
{
    char win[MAX_PATH], bat[MAX_PATH], dir[MAX_PATH], full[MAX_PATH], sprog[MAX_PATH], line[600];
    if (!GetWindowsDirectoryA(win, sizeof win - 16))
        lstrcpyA(win, "C:\\WINDOWS");
    wsprintfA(bat, "%s\\DOSMODE.BAT", win);
    if (!GetFullPathNameA(prog, sizeof full, full, NULL))
        lstrcpynA(full, prog, sizeof full);
    if (!GetShortPathNameA(full, sprog, sizeof sprog))
        lstrcpyA(sprog, full);
    lstrcpyA(dir, sprog);               /* it runs in its own folder, as a PIF's default */
    *(char *)base_name(dir) = 0;
    int n = lstrlenA(dir);
    if (n > 3 && dir[n - 1] == '\\')
        dir[n - 1] = 0;
    HANDLE f = CreateFileA(bat, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    put(f, "@ECHO OFF", NULL);
    put(f, "REM MS-DOS mode (DOSPRMPT): AUTOEXEC.BAT runs this, then the desktop again", NULL);
    wsprintfA(line, "%s\\DOSMOUSE", win);
    put(f, line, NULL);
    if (dir[0] && dir[1] == ':') {
        wsprintfA(line, "%c:", dir[0]);
        put(f, line, NULL);
        put(f, "CD ", dir);
    }
    wsprintfA(line, "%s %s", sprog, args ? args : "");
    put(f, line, NULL);
    wsprintfA(line, "%s\\DOSMOUSE /U", win);
    put(f, line, NULL);
    wsprintfA(line, "%c:", win[0]);
    put(f, line, NULL);
    put(f, "CD \\", NULL);
    CloseHandle(f);
    HWND shell = FindWindowA("Shell_TrayWnd", NULL);
    if (shell)
        PostMessageA(shell, RegisterWindowMessageA("W98RW_DosMode"), 0, 0);
    else
        box(owner, str(IDS_DOS_MODE_NO_SHELL), MB_OK | MB_ICONINFORMATION);
}

/* the window's program got no VCPI (none in a DOS window) and soon ended:
 * it may need MS-DOS mode. Programs that go on with DPMI never come here. */
static void vcpi_asked(void)
{
    struct dw *d = D;
    if (d->f_vcpi)
        return;
    d->f_vcpi = 1;
    if (test_mode) {
        debug_out("DOSPRMPT: a program ended without VCPI in the window\r\n");
        vcpi_seen = 1;
        vm_vcpi(vm, FALSE);
        d->f_vcpi = 2;
        return;
    }
    char msg[700];
    int yes = 0;
    if (d->f_prog[0]) {
        wsprintfA(msg, str(IDS_DOS_VCPI_ASK), base_name(d->f_prog));
        yes = box(d->f_wnd, msg, MB_YESNO | MB_ICONQUESTION) == IDYES;
    } else {
        box(d->f_wnd, str(IDS_DOS_VCPI_NO_PROG), MB_OK | MB_ICONINFORMATION);
    }
    D = d;                              /* the box's messages may have changed it */
    d->f_vcpi = 2;
    if (!vm)
        return;
    if (!yes) {
        vm_vcpi(vm, FALSE);
        return;
    }
    dm_set(d->f_prog, 1);
    vm_vcpi(vm, TRUE);
    dos_mode(d->f_wnd, d->f_prog, d->f_args);
}

/* ------------------------------------------------- Windows programs */

/* The VM's program starts a Windows program (screen header flag 80h): a
 * PE or NE file it runs with INT 21h AX=4B00h, or START.COM's command
 * line (kernel/winexec.c). It starts on the desktop, as from a Windows 98
 * DOS box; the VM waits for the answer: at once, or with START /W when
 * the program has ended. */
#define WX_WAIT 1
#define WX_SHELL 2
static int wx_seen;                     /* the self-test: a request came */

static DWORD wx_error(void)
{
    DWORD e = GetLastError();
    if (e == ERROR_BAD_EXE_FORMAT || !e || e > 0xFF)
        return 11;                      /* DOS: invalid format */
    return e;                           /* 2, 3, 5, 8: the same codes as DOS's */
}

/* "prog args" -> prog (unquoted) and the rest */
static const char *wx_split(char *line, char **prog)
{
    char *c = line;
    while (*c == ' ' || *c == '\t')
        c++;
    if (*c == '"') {
        *prog = ++c;
        while (*c && *c != '"')
            c++;
    } else {
        *prog = c;
        while (*c && *c != ' ' && *c != '\t')
            c++;
    }
    if (*c)
        *c++ = 0;
    while (*c == ' ' || *c == '\t')
        c++;
    return c;
}

static void wx_take(void)
{
    static BYTE req[2 + 400];
    struct dw *d = D;
    DWORD n = vm_winreq(vm, req, sizeof req - 1);
    if (n < 3)
        return;
    req[n] = 0;
    WORD flags = (WORD)(req[0] | req[1] << 8);
    char *prog = (char *)req + 2, *args = prog + lstrlenA(prog) + 1, *dir = args + lstrlenA(args) + 1;
    DWORD err = 0;
    HANDLE proc = NULL;
    static const int shows[4] = { SW_SHOWNORMAL, SW_SHOWMINNOACTIVE, SW_SHOWMAXIMIZED, SW_SHOWNORMAL };
    int show = shows[(flags >> 4) & 3];
    wx_seen = 1;
    if (test_mode) {
        debug_out("DOSPRMPT: the VM starts a Windows program: ");
        debug_out(prog);
        debug_out("\r\n");
    }
    if ((scr[3] & 3) == 3 && vm_full)
        vm_full(vm, FALSE);             /* full screen in text: back to the desktop, where it starts */
    if (flags & WX_SHELL) {
        /* START: a program found as the Run box finds it, or a document */
        static char line[400];
        lstrcpynA(line, prog, sizeof line);
        char *file;
        const char *params = wx_split(line, &file);
        __typeof__(&ShellExecuteExA) exec = DLLFN("SHELL32.DLL", ShellExecuteExA);
        SHELLEXECUTEINFOA e;
        memset(&e, 0, sizeof e);
        e.cbSize = sizeof e;
        e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        e.hwnd = d->f_wnd;
        e.lpFile = file;
        e.lpParameters = *params ? params : NULL;
        e.lpDirectory = *dir ? dir : NULL;
        e.nShow = show;
        if (!exec)
            err = 2;
        else if (!exec(&e))
            err = wx_error();
        else
            proc = e.hProcess;
    } else {
        static char cmd[400];
        PROCESS_INFORMATION pi;
        wsprintfA(cmd, *args ? "\"%s\" %s" : "\"%s\"", prog, args);
        if (spawn(prog, cmd, *dir ? dir : NULL, &pi))
            proc = pi.hProcess;
        else
            err = wx_error();
    }
    if (!err && (flags & WX_WAIT) && proc) {
        d->f_wx_proc = proc;            /* answered when it ends (wx_poll) */
        return;
    }
    if (proc)
        CloseHandle(proc);
    vm_windone(vm, err, 0);
}

/* START /W: has its program ended? */
static void wx_poll(void)
{
    struct dw *d = D;
    if (!d->f_wx_proc || WaitForSingleObject(d->f_wx_proc, 0) != WAIT_OBJECT_0)
        return;
    DWORD code = 0;
    GetExitCodeProcess(d->f_wx_proc, &code);
    CloseHandle(d->f_wx_proc);
    d->f_wx_proc = NULL;
    if (vm)
        vm_windone(vm, 0, code);
}

/* ------------------------------------------- the DOS programs' clipboard */

/* DOS programs' INT 2Fh AX=17xxh clipboard lives in the kernel
 * (docs/cleanroom/dosclip.md); the window copies text between it and
 * USER32's: the desktop's text in when USER32's clipboard changes, a DOS
 * program's change out once. Every window of the process shares this. */
static DWORD clip_seq = 0xFFFFFFFFu;    /* USER32's, at the last copy either way */

static void clip_to_dos(HWND h)
{
    static const UINT fmts[2] = { CF_TEXT, CF_OEMTEXT };
    DWORD n = 2;
    BYTE *list = NULL;
    if (!OpenClipboard(h))
        return;
    for (int pass = 0; pass < 2; pass++) {
        DWORD at = 0;
        for (int i = 0; i < 2; i++) {
            HGLOBAL g = IsClipboardFormatAvailable(fmts[i]) ? GetClipboardData(fmts[i]) : NULL;
            const char *t = g ? GlobalLock(g) : NULL;
            if (!t)
                continue;
            DWORD len = (DWORD)lstrlenA(t) + 1;
            if (len > 128 * 1024)
                len = 0;                /* the kernel keeps 256 KiB in all */
            if (len && list) {
                WORD f = (WORD)fmts[i];
                memcpy(list + at, &f, 2);
                memcpy(list + at + 2, &len, 4);
                memcpy(list + at + 6, t, len - 1);
                list[at + 6 + len - 1] = 0;
            }
            if (len)
                at += 6 + len;
            GlobalUnlock(g);
        }
        if (!pass) {
            n = at + 2;
            list = HeapAlloc(GetProcessHeap(), 0, n);
            if (!list)
                break;
        } else {
            list[at] = list[at + 1] = 0;
        }
    }
    CloseClipboard();
    if (list && clip_put(list, n))
        clip_seq = GetClipboardSequenceNumber();
    if (list)
        HeapFree(GetProcessHeap(), 0, list);
}

static void clip_from_dos(HWND h)
{
    DWORD n = clip_get(NULL, 0);
    if (!n)
        return;
    BYTE *list = HeapAlloc(GetProcessHeap(), 0, n);
    if (!list)
        return;
    if (clip_get(list, n) == n && OpenClipboard(h)) {
        EmptyClipboard();
        for (DWORD at = 0; at + 6 <= n;) {
            WORD f;
            DWORD len;
            memcpy(&f, list + at, 2);
            if (!f)
                break;
            memcpy(&len, list + at + 2, 4);
            if (len > n - at - 6)
                break;
            if (f == CF_TEXT || f == CF_OEMTEXT) {
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, len + 1);
                char *t = g ? GlobalLock(g) : NULL;
                if (t) {
                    memcpy(t, list + at + 6, len);
                    t[len] = 0;         /* text ends with its zero, whatever DOS gave */
                    GlobalUnlock(g);
                    SetClipboardData(f, g);     /* which copies it */
                }
                GlobalFree(g);
            }
            at += 6 + len;
        }
        CloseClipboard();
        clip_seq = GetClipboardSequenceNumber();
    }
    HeapFree(GetProcessHeap(), 0, list);
}

static void clip_sync(HWND h)
{
    if (!clip_get || !clip_put)
        return;
    clip_from_dos(h);
    if (GetClipboardSequenceNumber() != clip_seq)
        clip_to_dos(h);
}

/* ------------------------------------------------------------ keys */

static void flush_keys(void)
{
    if (!vm || !pend_n)
        return;
    DWORD took = vm_keys(vm, pend, (DWORD)pend_n);
    if (took) {
        pend_n -= (int)took;
        for (int i = 0; i < pend_n; i++)
            pend[i] = pend[i + took];
    }
}

static void put_code(BYTE c)
{
    if (pend_n < (int)sizeof pend)
        pend[pend_n++] = c;
}

/* Keys go to the VM as a keyboard sends them: the make code when a key
 * goes down (again for each repeat), the break code when it goes up.
 * USER32 says when a key is released (the kernel's key events), and games
 * that look at which keys are held (Rayman) need the time in between:
 * a make and break together came and went between two of their frames.
 * Shift, Ctrl and Alt come as keys of their own. Where USER32 has only
 * the BIOS (a key with its modifiers, its up at once) the modifiers are
 * pressed around the key. */
static const BYTE mod_scan[3] = { 0x2A, 0x1D, 0x38 };

static int key_id(LPARAM lp) { return (int)((lp >> 16) & 0x7F) | ((lp >> 24) & 1 ? 0x80 : 0); }
static int key_is_down(int id) { return D->f_down[id >> 3] >> (id & 7) & 1; }

static void key_code(int id, int up)
{
    if (id & 0x80)
        put_code(0xE0);
    put_code((BYTE)((id & 0x7F) | (up ? 0x80 : 0)));
    if (up)
        D->f_down[id >> 3] &= (BYTE)~(1u << (id & 7));
    else
        D->f_down[id >> 3] |= (BYTE)(1u << (id & 7));
}

static void synth_up(void)
{
    for (int i = 2; i >= 0; i--)
        if (D->f_synth >> i & 1)
            key_code(mod_scan[i], 1);
    D->f_synth = 0;
}

static void key_press(UINT vk, LPARAM lp)
{
    int id = key_id(lp);
    if (!(id & 0x7F))
        return;
    if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU) {
        int want[3] = { GetKeyState(VK_SHIFT) & 0x8000, GetKeyState(VK_CONTROL) & 0x8000,
                        (lp >> 29) & 1 || (GetKeyState(VK_MENU) & 0x8000) };
        int held[3] = { key_is_down(0x2A) || key_is_down(0x36), key_is_down(0x1D) || key_is_down(0x9D),
                        key_is_down(0x38) || key_is_down(0xB8) };
        for (int i = 0; i < 3; i++)
            if (want[i] && !held[i]) {
                key_code(mod_scan[i], 0);
                D->f_synth |= (BYTE)(1u << i);
            }
    }
    key_code(id, 0);
    flush_keys();
}

static void key_release(LPARAM lp)
{
    int id = key_id(lp);
    if (!key_is_down(id))
        return;                         /* its press was ours (Alt+Enter, a marked block) */
    key_code(id, 1);
    synth_up();
    flush_keys();
}

/* the window loses the keyboard: what the VM holds goes up */
static void keys_release_all(void)
{
    if (!vm)
        return;
    for (int id = 0; id < 256; id++)
        if (key_is_down(id) && !(D->f_synth && (id == 0x2A || id == 0x1D || id == 0x38)))
            key_code(id, 1);
    synth_up();
    flush_keys();
}

/* typing text (the self-test and EXIT on close): letters, digits, space,
 * Enter and a few signs of the US layout */
static void type_text(const char *s)
{
    /* by scan code; \1: a key that types nothing here */
    static const char keys[] = "\1\1" "1234567890-=" "\1\1" "qwertyuiop[]" "\r\1" "asdfghjkl;'" "\1\1" "\\zxcvbnm,./" "\1\1\1 ";
    for (; *s; s++) {
        char c = *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s == ':' ? ';' : *s;
        BYTE sc = 0;
        while (keys[sc] && keys[sc] != c)
            sc++;
        if (!keys[sc])
            continue;
        if (*s == ':')                  /* Shift+; */
            put_code(0x2A);
        put_code(sc);
        put_code((BYTE)(sc | 0x80));
        if (*s == ':')
            put_code(0xAA);
    }
    flush_keys();
}

/* ------------------------------------------------------------ screen */

static void fit_window(void)
{
    RECT r = { 0, 0, cols * cw, rows * ch };
    if (D->f_shown_gfx)
        r.right = D->f_gw * D->f_sx, r.bottom = D->f_gh * D->f_sy;
    DWORD st = (DWORD)GetWindowLongA(main_wnd, GWL_STYLE);
    AdjustWindowRect(&r, st, FALSE);
    SetWindowPos(main_wnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void set_title(void)
{
    int full = have_screen && (scr[3] & 2);
    const char *def = full ? str(IDS_DOS_TITLE_FULL) : str(IDS_DOS_TITLE);
    /* the titles its programs set (INT 2Fh AX=168Eh): "VM - program",
     * either alone, or ours */
    char t[128], w[128];
    DWORD n = vm && vm_titles ? vm_titles(vm, t, sizeof t - 1) : 0;
    D->f_title_gen = have_screen ? scr[12] : 0;
    if (n >= 2) {
        const char *app = t, *own = t + lstrlenA(t) + 1;    /* the program's, its VM's */
        t[n] = 0;
        lstrcpynA(w, *own ? own : app, sizeof w);
        if (*own && *app) {
            lstrcpynA(w + lstrlenA(w), " - ", (int)sizeof w - lstrlenA(w));
            lstrcpynA(w + lstrlenA(w), app, (int)sizeof w - lstrlenA(w));
        }
        if (w[0]) {
            OemToCharA(w, w);
            SetWindowTextA(main_wnd, w);
            return;
        }
    }
    SetWindowTextA(main_wnd, def);
}

/* reads the screen; returns 1 if it changed */
static int poll_screen(void)
{
    if (!vm)
        return 0;
    BYTE old3 = scr[3];
    DWORD n = vm_screen(vm, scr, sizeof scr);
    if (!n) {                           /* the VM ended */
        vm = 0;
        return 0;
    }
    int first = !have_screen;
    have_screen = 1;
    if ((scr[3] & 1) && (scr[1] != cols || scr[2] != rows) && scr[1] && scr[2] &&
        scr[1] <= MAXCOLS && scr[2] <= MAXROWS) {
        cols = scr[1];
        rows = scr[2];
        fit_window();
    }
    if (first || (old3 & 2) != (scr[3] & 2) || scr[12] != D->f_title_gen)
        set_title();
    int changed = first || (scr[3] & 4) || (old3 & 0x33) != (scr[3] & 0x33);
    if ((scr[3] & 0x20) && vm_gfx) {
        if (!D->f_gfx)
            D->f_gfx = HeapAlloc(GetProcessHeap(), 0, GFXSIZE);
        DWORD n = D->f_gfx ? vm_gfx(vm, D->f_gfx, GFXSIZE, (old3 & 0x20) ? TRUE : FALSE) : 0;
        if (n > 16 + 768) {
            const BYTE *h = D->f_gfx;
            int w = h[2] | h[3] << 8, ht = h[4] | h[5] << 8;
            for (int i = 0; i < 256; i++) {
                const BYTE *c = D->f_gfx + 16 + i * 3;
                RGBQUAD was = D->f_bmi.c[i];
                D->f_bmi.c[i].rgbRed = (BYTE)(c[0] << 2 | c[0] >> 4);
                D->f_bmi.c[i].rgbGreen = (BYTE)(c[1] << 2 | c[1] >> 4);
                D->f_bmi.c[i].rgbBlue = (BYTE)(c[2] << 2 | c[2] >> 4);
                D->f_bmi.c[i].rgbReserved = 0;
                if (was.rgbRed != D->f_bmi.c[i].rgbRed || was.rgbGreen != D->f_bmi.c[i].rgbGreen ||
                    was.rgbBlue != D->f_bmi.c[i].rgbBlue)
                    D->f_pal_old = 1;
            }
            if (w != D->f_gw || ht != D->f_gh || !D->f_shown_gfx) {
                D->f_gw = w;
                D->f_gh = ht;
                D->f_sx = w <= 400 ? 2 : 1;     /* 320 wide: double */
                D->f_sy = ht <= 300 ? 2 : 1;    /* 200 or 240 lines: double */
                D->f_shown_gfx = 1;
                D->f_sel = 0;
                fit_window();
            }
            D->f_bmi.h.biSize = sizeof D->f_bmi.h;
            D->f_bmi.h.biWidth = w;
            D->f_bmi.h.biHeight = -ht;      /* top line first */
            D->f_bmi.h.biPlanes = 1;
            D->f_bmi.h.biBitCount = 8;
            D->f_bmi.h.biCompression = BI_RGB;
            D->f_bmi.h.biClrUsed = 256;
            changed = 1;
        }
    } else if (D->f_shown_gfx && (scr[3] & 1)) {
        D->f_shown_gfx = 0;                 /* text again */
        D->f_gw = 0;
        D->f_sel = 0;
        fit_window();
        changed = 1;
    }
    return changed;
}

/* ------------------------------------------------------------ mouse */

static void sel_rect(int *x0, int *y0, int *x1, int *y1)
{
    *x0 = D->f_ax < D->f_bx ? D->f_ax : D->f_bx;
    *x1 = D->f_ax < D->f_bx ? D->f_bx : D->f_ax;
    *y0 = D->f_ay < D->f_by ? D->f_ay : D->f_by;
    *y1 = D->f_ay < D->f_by ? D->f_by : D->f_ay;
    int w = gfx_mode ? D->f_gw : cols, h = gfx_mode ? D->f_gh : rows;
    if (*x1 >= w) *x1 = w - 1;
    if (*y1 >= h) *y1 = h - 1;
}

static void cell_at(LPARAM lp, int *x, int *y)
{
    int px = (short)LOWORD(lp), py = (short)HIWORD(lp);
    if (gfx_mode) {                     /* graphics: the picture's pixels */
        *x = px < 0 ? 0 : px / D->f_sx >= D->f_gw ? D->f_gw - 1 : px / D->f_sx;
        *y = py < 0 ? 0 : py / D->f_sy >= D->f_gh ? D->f_gh - 1 : py / D->f_sy;
        return;
    }
    *x = px < 0 ? 0 : px / cw >= cols ? cols - 1 : px / cw;
    *y = py < 0 ? 0 : py / ch >= rows ? rows - 1 : py / ch;
}

/* a DOS program has the mouse (it reset INT 33h), in the window */
static int vm_has_mouse(void)
{
    return vm && vm_mouse && have_screen && (scr[3] & 0x21) && !(scr[3] & 2) && (scr[11] & 1);
}

/* g to the clipboard as f, with g2 as f2 (0: g alone); 0: it is busy, and
 * they are freed */
static int clip_set(UINT f, HGLOBAL g, UINT f2, HGLOBAL g2)
{
    if (!OpenClipboard(main_wnd)) {
        GlobalFree(g);
        if (f2)
            GlobalFree(g2);
        return 0;
    }
    EmptyClipboard();
    SetClipboardData(f, g);
    if (f2)
        SetClipboardData(f2, g2);
    CloseClipboard();
    return 1;
}

/* the marked part of the picture to the clipboard, as a 256-colour DIB */
static int copy_sel_gfx(void)
{
    int x0, y0, x1, y1;
    sel_rect(&x0, &y0, &x1, &y1);
    int w = x1 - x0 + 1, h = y1 - y0 + 1, pitch = (w + 3) & ~3;
    DWORD size = sizeof D->f_bmi + (DWORD)(pitch * h);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, size);
    BYTE *p = g ? GlobalLock(g) : NULL;
    if (!p) {
        if (g) GlobalFree(g);
        return 0;
    }
    memset(p, 0, size);
    memcpy(p, &D->f_bmi, sizeof D->f_bmi);
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)p;
    bh->biWidth = w;
    bh->biHeight = h;                   /* bottom-up, as programs expect */
    bh->biSizeImage = (DWORD)(pitch * h);
    BYTE *bits = p + sizeof D->f_bmi;
    const BYTE *pic = D->f_gfx + 16 + 768;
    for (int y = 0; y < h; y++)
        memcpy(bits + (h - 1 - y) * pitch, pic + (y0 + y) * D->f_gw + x0, (unsigned)w);
    GlobalUnlock(g);
    return clip_set(CF_DIB, g, 0, NULL);
}

/* the marked block to the clipboard, as text (ANSI) and OEM text */
static int copy_sel(void)
{
    int x0, y0, x1, y1;
    if (sel && gfx_mode)
        return copy_sel_gfx();
    if (!sel || !is_text())
        return 0;
    sel_rect(&x0, &y0, &x1, &y1);
    DWORD size = (DWORD)((y1 - y0 + 1) * (x1 - x0 + 3) + 1);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, size), o = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, size);
    char *t = g ? GlobalLock(g) : NULL, *u = o ? GlobalLock(o) : NULL;
    if (!t || !u) {
        if (g) GlobalFree(g);
        if (o) GlobalFree(o);
        return 0;
    }
    int n = 0;
    for (int y = y0; y <= y1; y++) {
        int line = n;
        for (int x = x0; x <= x1; x++) {
            BYTE c = *cell_of(x, y);
            u[n++] = (char)(c ? c : ' ');
        }
        while (n > line && u[n - 1] == ' ')
            n--;                        /* no trailing blanks */
        if (y < y1) {
            u[n++] = '\r';
            u[n++] = '\n';
        }
    }
    u[n] = 0;
    if (!OemToCharBuffA(u, t, (DWORD)n + 1))
        memcpy(t, u, (unsigned)n + 1);
    GlobalUnlock(g);
    GlobalUnlock(o);
    return clip_set(CF_TEXT, g, CF_OEMTEXT, o);
}

static void flush_paste(void)
{
    if (!vm || !vm_paste || paste_r >= paste_n)
        return;
    paste_r += (int)vm_paste(vm, D->f_paste + paste_r, (DWORD)(paste_n - paste_r));
    if (paste_r >= paste_n)
        paste_r = paste_n = 0;
}

/* the clipboard's text into the VM's keyboard buffer: lines end with
 * Enter (CR), in the OEM code page */
static void paste_clip(void)
{
    if (!vm || !vm_paste || paste_n || !OpenClipboard(main_wnd))
        return;
    HGLOBAL g = GetClipboardData(CF_TEXT);
    const char *p = g ? GlobalLock(g) : NULL;
    if (p) {
        char a[sizeof D->f_paste];
        int n = 0;
        for (; *p && n < (int)sizeof a; p++)
            if (*p != '\n')
                a[n++] = *p;
        if (!CharToOemBuffA(a, (char *)D->f_paste, (DWORD)n))
            memcpy(D->f_paste, a, (unsigned)n);
        paste_n = n;
        paste_r = 0;
        GlobalUnlock(g);
    }
    CloseClipboard();
    flush_paste();
}

static void sel_drop(void)
{
    if (sel) {
        sel = 0;
        InvalidateRect(main_wnd, NULL, FALSE);
    }
}

/* the pointer and buttons for the VM's mouse */
static void to_vm(LPARAM lp, WPARAM wp, int wheel)
{
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp), b = 0;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    DWORD cell = (DWORD)(cw | ch << 8);
    if (gfx_mode) {                     /* the picture's pixels, no cell */
        cell_at(MAKELPARAM(x, y), &x, &y);
        cell = 0;
    } else {
        if (x >= cols * cw) x = cols * cw - 1;
        if (y >= rows * ch) y = rows * ch - 1;
    }
    if (wp & MK_LBUTTON) b |= 1;
    if (wp & MK_RBUTTON) b |= 2;
    if (wp & MK_MBUTTON) b |= 4;
    vm_mouse(vm, x, y, (DWORD)b | (DWORD)(wheel & 0xFF) << 8, cell);
    if (b && !D->f_mcap) {
        SetCapture(main_wnd);
        D->f_mcap = 1;
    } else if (!b && D->f_mcap) {
        D->f_mcap = 0;
        ReleaseCapture();
    }
    D->f_mbtn = b;
}

/* a mouse message: 1 if handled */
static int on_mouse(UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_MOUSEWHEEL) {
        if (vm_has_mouse() && !sel) {
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            ScreenToClient(main_wnd, &pt);
            int notches = -(short)HIWORD(wp) / 120;
            to_vm(MAKELPARAM(pt.x, pt.y), LOWORD(wp), notches ? notches : (short)HIWORD(wp) > 0 ? -1 : 1);
        }
        return 1;
    }
    if (vm_has_mouse() && (D->f_mcap || (!sel && !(wp & MK_SHIFT)))) {
        to_vm(lp, wp, 0);
        return 1;
    }
    int x, y;
    cell_at(lp, &x, &y);
    switch (m) {
    case WM_LBUTTONDOWN:
        sel = 1;
        D->f_ax = D->f_bx = x;
        D->f_ay = D->f_by = y;
        SetCapture(main_wnd);
        InvalidateRect(main_wnd, NULL, FALSE);
        return 1;
    case WM_MOUSEMOVE:
        if (sel == 1 && (x != D->f_bx || y != D->f_by)) {
            D->f_bx = x;
            D->f_by = y;
            InvalidateRect(main_wnd, NULL, FALSE);
        }
        return 1;
    case WM_LBUTTONUP:
        if (sel == 1) {
            ReleaseCapture();
            sel = 2;
        }
        return 1;
    case WM_RBUTTONUP:
        if (sel == 2) {
            copy_sel();
            sel_drop();
        } else if (!sel) {
            paste_clip();
        }
        return 1;
    }
    return 1;
}

/* On a 256-colour screen the picture brings its own colours: without a
 * palette it would be drawn with the 20 of the system. */
static void use_palette(HDC dc)
{
    struct {
        WORD ver, n;
        PALETTEENTRY e[256];
    } p;
    if (!(GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE))
        return;
    if (!D->f_pal || D->f_pal_old) {
        p.ver = 0x300;
        p.n = 256;
        for (int i = 0; i < 256; i++) {
            p.e[i].peRed = D->f_bmi.c[i].rgbRed;
            p.e[i].peGreen = D->f_bmi.c[i].rgbGreen;
            p.e[i].peBlue = D->f_bmi.c[i].rgbBlue;
            p.e[i].peFlags = 0;
        }
        if (D->f_pal)
            SetPaletteEntries(D->f_pal, 0, 256, p.e);
        else
            D->f_pal = CreatePalette((const LOGPALETTE *)&p);
        D->f_pal_old = 0;
    }
    if (D->f_pal) {
        SelectPalette(dc, D->f_pal, FALSE);
        RealizePalette(dc);
    }
}

static void paint(HDC dc)
{
    if (gfx_mode) {
        use_palette(dc);
        StretchDIBits(dc, 0, 0, D->f_gw * D->f_sx, D->f_gh * D->f_sy, 0, 0, D->f_gw, D->f_gh,
                      D->f_gfx + 16 + 768, (const BITMAPINFO *)&D->f_bmi, DIB_RGB_COLORS, SRCCOPY);
        if (sel) {
            int x0, y0, x1, y1;
            sel_rect(&x0, &y0, &x1, &y1);
            RECT r = { x0 * D->f_sx, y0 * D->f_sy, (x1 + 1) * D->f_sx, (y1 + 1) * D->f_sy };
            InvertRect(dc, &r);
        }
        return;
    }
    HGDIOBJ of = SelectObject(dc, font);
    if (!is_text()) {
        RECT r;
        GetClientRect(main_wnd, &r);
        FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
        SetTextColor(dc, vga[7]);
        SetBkColor(dc, vga[0]);
        const char *m = str(!vm ? IDS_DOS_ENDED : (scr[3] & 0x10) ? IDS_DOS_NEEDS_FULL : IDS_DOS_RUNS_FULL);
        /* the window's font is the OEM one: the ANSI text in the OEM code page */
        char o[MAXCOLS];
        int n = lstrlenA(m);
        if (n > (int)sizeof o)
            n = (int)sizeof o;
        if (!CharToOemBuffA(m, o, (DWORD)n))
            memcpy(o, m, (unsigned)n);
        TextOutA(dc, cw, ch, o, n);
        SelectObject(dc, of);
        return;
    }
    char run[MAXCOLS];
    for (int y = 0; y < rows; y++) {
        int x = 0;
        while (x < cols) {
            const BYTE *cell = cell_of(x, y);
            BYTE a = cell[1];
            int n = 0;
            while (x + n < cols && cell[n * 2 + 1] == a) {
                BYTE c = cell[n * 2];
                run[n++] = (char)(c ? c : ' ');
            }
            SetTextColor(dc, vga[a & 15]);
            SetBkColor(dc, vga[(a >> 4) & 7]);
            TextOutA(dc, x * cw, y * ch, run, n);
            x += n;
        }
    }
    if (sel) {                          /* the marked block */
        int x0, y0, x1, y1;
        sel_rect(&x0, &y0, &x1, &y1);
        RECT r = { x0 * cw, y0 * ch, (x1 + 1) * cw, (y1 + 1) * ch };
        InvertRect(dc, &r);
    }
    /* the cursor: CRTC registers 0Ah/0Bh (start and end line, bit 5 off) */
    int cx = scr[4], cy = scr[5], cs = scr[6], ce = scr[7];
    if (blink_on && GetFocus() == main_wnd && !(cs & 0x20) && cx < cols && cy < rows) {
        cs &= 0x1F;
        ce &= 0x1F;
        int lines = 16;                 /* scan lines per character on the VGA */
        if (rows > 30)
            lines = 8;
        if (ce < cs || ce >= lines)
            ce = lines - 1;
        if (cs >= lines)
            cs = lines - 2;
        RECT r = { cx * cw, cy * ch + cs * ch / lines, cx * cw + cw, cy * ch + (ce + 1) * ch / lines };
        InvertRect(dc, &r);
    }
    SelectObject(dc, of);
}

#include "selftest.h"

/* ------------------------------------------------------------ window */

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    D = (struct dw *)GetWindowLongA(h, GWL_USERDATA);
    if (!D)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_TIMER:
        if (wp == TIMER_POLL) {
            flush_keys();
            flush_paste();
            if (poll_screen())
                InvalidateRect(h, NULL, FALSE);
            if (vm && have_screen && (scr[3] & 0x40) && vm_vcpi)
                vcpi_asked();           /* its program ended without VCPI */
            else if (vm && !(scr[3] & 0x40) && D->f_vcpi == 2)
                D->f_vcpi = 0;          /* ready for the next one */
            if (vm && have_screen && (scr[3] & 0x80) && vm_winreq && vm_windone)
                wx_take();              /* it starts a Windows program */
            wx_poll();
            clip_sync(h);
            if (!vm) {
                KillTimer(h, TIMER_POLL);
                if (serving)
                    return 0;           /* serve ends the process, with the exit code */
                if (!test_mode) {
                    DestroyWindow(h);
                    return 0;
                }
                InvalidateRect(h, NULL, FALSE);
            }
        } else if (wp == TIMER_BLINK) {
            blink_on = !blink_on;
            InvalidateRect(h, NULL, FALSE);
        } else if (wp == TIMER_SHOW) {
            KillTimer(h, TIMER_SHOW);
            ShowWindow(h, SW_SHOW);
        } else if (wp == TIMER_TEST) {
            test_step();
            if (!vm && test_mode)
                DestroyWindow(h);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_QUERYNEWPALETTE:
    case WM_PALETTECHANGED:             /* another window took the screen's colours */
        if (D->f_pal && (HWND)wp != h)
            InvalidateRect(h, NULL, FALSE);
        return D->f_pal != NULL;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN) {          /* Alt+Enter */
            if (vm)
                vm_request_full(vm);
            return 0;
        }
        if (wp == VK_F4 && (lp >> 29 & 1))
            break;                      /* Alt+F4 closes the window */
        if (wp == VK_SPACE)
            break;                      /* the system menu */
        key_press((UINT)wp, lp);
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MOUSEWHEEL:
        on_mouse(m, wp, lp);
        return 0;
    case WM_KEYDOWN:
        if (sel && (wp == VK_RETURN || wp == VK_ESCAPE)) {
            if (wp == VK_RETURN && sel == 2)
                copy_sel();             /* Enter copies the block, as in Windows 98 */
            sel_drop();
            return 0;
        }
        if (sel && wp != VK_SHIFT)
            sel_drop();
        if (wp == VK_RETURN && (lp >> 29 & 1)) {
            if (vm)
                vm_request_full(vm);
            return 0;
        }
        key_press((UINT)wp, lp);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        key_release(lp);
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
        return 0;
    case WM_KILLFOCUS:
        keys_release_all();
        /* fall through */
    case WM_SETFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == IDM_DOSMODE) {
            int on = !dm_get(D->f_prog);
            dm_set(D->f_prog, on);
            CheckMenuItem(GetSystemMenu(h, FALSE), IDM_DOSMODE, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
            return 0;
        }
        break;
    case WM_CLOSE:
        if (vm && !test_mode) {
            if (box(h, str(IDS_DOS_STILL_RUNNING), MB_YESNO | MB_ICONQUESTION) == IDYES)
                type_text("\rexit\r");
            return 0;
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        SetWindowLongA(h, GWL_USERDATA, 0);
        if (D->f_wx_proc)
            CloseHandle(D->f_wx_proc);
        if (D->f_gfx)
            HeapFree(GetProcessHeap(), 0, D->f_gfx);
        if (D->f_pal)
            DeleteObject(D->f_pal);
        HeapFree(GetProcessHeap(), 0, D);
        D = NULL;
        if (--windows == 0 && standalone)
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* The thread that gives the DOS program its standard handles; its end is
 * the process's */
static DWORD WINAPI serve(LPVOID arg)
{
    ExitProcess(vm_serve((DWORD)arg));
    return 0;
}

/* the command line after our own name: "/T" and the program to run */
static __attribute__((unused)) const char *args_of(const char *c)
{
    if (*c == '"') {
        c++;
        while (*c && *c != '"')
            c++;
        if (*c)
            c++;
    } else {
        while (*c && *c != ' ' && *c != '\t')
            c++;
    }
    while (*c == ' ' || *c == '\t')
        c++;
    return c;
}

static int setup(void)
{
    static int done;
    if (done)
        return done > 0;
    done = -1;
    for (unsigned i = 0; i < sizeof vm_fns / sizeof *vm_fns; i++)
        *(void **)vm_fns[i].fn = dll_fn("KERNEL32.DLL", vm_fns[i].name);
    if (!vm_create || !vm_screen || !vm_keys || !vm_full || !vm_request_full)
        return 0;

    font = GetStockObject(OEM_FIXED_FONT);
    HDC dc = GetDC(NULL);
    HGDIOBJ of = SelectObject(dc, font);
    TEXTMETRICA tm;
    if (GetTextMetricsA(dc, &tm)) {
        cw = tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : 8;
        ch = tm.tmHeight > 0 ? tm.tmHeight : 16;
    }
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(IDI_DOSPRMPT));
    wc.lpszClassName = "W98RW_DosPrompt";
    if (!RegisterClassA(&wc))
        return 0;
    done = 1;
    return 1;
}

/* Opens a DOS window running cmd ("program arguments"; NULL or empty:
 * COMSPEC) in this program, driven by its message loop. Returns the
 * window, or NULL (no win98rw, no VM). Exported by DOSPRMPT.DLL, so the
 * desktop shell can open DOS windows without a process of their own. */
__declspec(dllexport) HWND WINAPI DosPromptOpen(LPCSTR cmd)
{
    if (!setup())
        return NULL;
    static char prog[128];
    const char *a = cmd ? cmd : "", *pargs = NULL;
    while (*a == ' ')
        a++;
    prog[0] = 0;
    if (*a) {
        int i = 0;
        while (*a && *a != ' ' && i < (int)sizeof prog - 1)
            prog[i++] = *a++;
        prog[i] = 0;
        while (*a == ' ')
            a++;
        pargs = *a ? a : NULL;
    }
    if (prog[0] && !test_mode && dm_get(prog)) {    /* set to run in MS-DOS mode */
        char msg[700];
        wsprintfA(msg, str(IDS_DOS_MODE_ASK), base_name(prog));
        if (box(NULL, msg, MB_YESNO | MB_ICONQUESTION) == IDYES) {
            dos_mode(NULL, prog, pargs);
            went_dos = 1;
            return NULL;
        }
    }
    struct dw *d = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *d);
    if (!d)
        return NULL;
    lstrcpynA(d->f_prog, prog, sizeof d->f_prog);
    lstrcpynA(d->f_args, pargs ? pargs : "", sizeof d->f_args);
    d->f_cols = 80;
    d->f_rows = 25;
    d->f_blink_on = 1;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, d->f_cols * cw, d->f_rows * ch };
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowExA(0, "W98RW_DosPrompt", str(IDS_DOS_TITLE), style,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, inst, NULL);
    if (!h) {
        HeapFree(GetProcessHeap(), 0, d);
        return NULL;
    }
    d->f_wnd = h;
    serving = standalone && !test_mode && vm_run && vm_serve;
    if (serving) {
        d->f_vm = vm_run(prog[0] ? prog : NULL, pargs);
        from_console = vm_console ? vm_console() : 0;
    } else
        d->f_vm = vm_create(prog[0] ? prog : NULL, pargs);
    if (!d->f_vm) {
        DestroyWindow(h);
        HeapFree(GetProcessHeap(), 0, d);
        return NULL;
    }
    SetWindowLongA(h, GWL_USERDATA, (LONG)d);
    windows++;
    if (prog[0] && vm_vcpi) {           /* MS-DOS mode for this program, by hand */
        HMENU sm = GetSystemMenu(h, FALSE);
        if (sm) {
            AppendMenuA(sm, MF_SEPARATOR, 0, NULL);
            AppendMenuA(sm, MF_STRING | (dm_get(prog) ? MF_CHECKED : 0), IDM_DOSMODE,
                        str(IDS_DOS_MODE_ITEM));
        }
    }
    if (serving) {
        DWORD tid;
        HANDLE t = CreateThread(NULL, 0, serve, (LPVOID)d->f_vm, 0, &tid);
        if (!t)
            ExitProcess(1);
        CloseHandle(t);
    }
    if (!from_console) {
        ShowWindow(h, SW_SHOW);
        UpdateWindow(h);
        if (!IsIconic(h))               /* load= in WIN.INI, a shortcut: opened minimized */
            SetFocus(h);
    } else if (!(from_console & CON_HIDE))
        SetTimer(h, TIMER_SHOW, SHOW_MS, NULL);
    SetTimer(h, TIMER_POLL, 55, NULL);
    SetTimer(h, TIMER_BLINK, 275, NULL);
    if (test_mode)
        SetTimer(h, TIMER_TEST, 55, NULL);
    return h;
}

#ifdef DOSPRMPT_DLL
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        inst = h;
    return TRUE;
}
#else
void __stdcall start(void)
{
    inst = GetModuleHandleA(NULL);
    standalone = 1;
    const char *a = args_of(GetCommandLineA());
    if ((a[0] == '/' || a[0] == '-') && (a[1] == 'T' || a[1] == 't') && (a[2] == ' ' || !a[2])) {
        test_mode = 1;
        a = args_of(a);
        if ((a[0] == '/' || a[0] == '-') && (a[1] == 'K' || a[1] == 'k') && (a[2] == ' ' || !a[2])) {
            test_keys = 1;
            a = args_of(a);
        }
    }
    if (!DosPromptOpen(a)) {
        if (went_dos)
            ExitProcess(0);             /* the desktop ends for the program */
        if (test_mode)
            test_fail(10, "DosPromptOpen");
        box(NULL, str(setup() ? IDS_DOS_CANNOT_START : IDS_DOS_NEEDS_W98RW), MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess(0);
}
#endif
