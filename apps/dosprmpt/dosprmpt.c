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

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

typedef DWORD (WINAPI *create_t)(LPCSTR, LPCSTR);
typedef DWORD (WINAPI *screen_t)(DWORD, LPVOID, DWORD);
typedef DWORD (WINAPI *keys_t)(DWORD, const BYTE *, DWORD);
typedef BOOL (WINAPI *full_t)(DWORD, BOOL);
typedef BOOL (WINAPI *req_t)(DWORD);
typedef BOOL (WINAPI *mouse_t)(DWORD, int, int, DWORD, DWORD);
typedef DWORD (WINAPI *paste_t)(DWORD, const BYTE *, DWORD);
typedef DWORD (WINAPI *gfx_t)(DWORD, LPVOID, DWORD, BOOL);
typedef BOOL (WINAPI *vcpi_t)(DWORD, BOOL);
typedef DWORD (WINAPI *winreq_t)(DWORD, LPVOID, DWORD);
typedef BOOL (WINAPI *windone_t)(DWORD, DWORD, DWORD);
typedef DWORD (WINAPI *titles_t)(DWORD, LPVOID, DWORD);
typedef DWORD (WINAPI *clipget_t)(LPVOID, DWORD);
typedef BOOL (WINAPI *clipput_t)(LPCVOID, DWORD);

static create_t vm_create;
static screen_t vm_screen;
static keys_t vm_keys;
static full_t vm_full;
static req_t vm_request_full;
static mouse_t vm_mouse;            /* newer kernels only: NULL without */
static paste_t vm_paste;
static gfx_t vm_gfx;                /* newer kernels only: NULL without */
static vcpi_t vm_vcpi;              /* newer kernels only: NULL without */
static winreq_t vm_winreq;          /* newer kernels only: NULL without */
static windone_t vm_windone;
static titles_t vm_titles;          /* newer kernels only: NULL without */
static clipget_t clip_get;          /* newer kernels only: NULL without */
static clipput_t clip_put;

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
static int test_mode;                   /* DOSPRMPT /T */
static int test_keys;                   /* /T /K: QEMU supplies the keystrokes for MOUSTEST */
static int standalone;                  /* DOSPRMPT.EXE: quit with the last window */
static int windows;                     /* open DOS windows */
static HINSTANCE inst;                  /* the EXE, or the DLL (DllMain) */

#define TIMER_POLL 1
#define TIMER_BLINK 2
#define TIMER_TEST 3

/* the 16 text colours of the VGA */
static const COLORREF vga[16] = {
    RGB(0, 0, 0), RGB(0, 0, 170), RGB(0, 170, 0), RGB(0, 170, 170),
    RGB(170, 0, 0), RGB(170, 0, 170), RGB(170, 85, 0), RGB(170, 170, 170),
    RGB(85, 85, 85), RGB(85, 85, 255), RGB(85, 255, 85), RGB(85, 255, 255),
    RGB(255, 85, 85), RGB(255, 85, 255), RGB(255, 255, 85), RGB(255, 255, 255),
};

static void e9(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void test_fail(int n, const char *what)
{
    char b[160];
    if (D) {
    wsprintfA(b, "DOSPRMPT: vm %d screen %d flags %x mode %x %dx%d\r\n", (int)vm, have_screen, scr[3], scr[0], scr[1], scr[2]);
    e9(b);
    for (int y = 0; have_screen && (scr[3] & 1) && y < rows; y++) {
        int x = 0;
        for (; x < cols && x < 80; x++) {
            BYTE c = scr[16 + (y * cols + x) * 2];
            b[x] = c >= ' ' && c < 0x7F ? (char)c : '.';
        }
        b[x] = '\r'; b[x + 1] = '\n'; b[x + 2] = 0;
        e9(b);
    }
    }
    wsprintfA(b, "DOSPRMPT: FAIL %d: %s\r\n", n, what);
    e9(b);
    ExitProcess((UINT)n);
}

/* ------------------------------------------------------------ strings */

/* Our resource string in the user's language (from inst, so the DLL reads
 * its own), loaded once; def (English) when it is missing */
static const char *str(UINT id, const char *def)
{
    static char pool[4096];
    static int used;
    static const char *s[IDS_DOS_LAST + 1];
    if (id > IDS_DOS_LAST)
        return def;
    if (s[id])
        return s[id];
    int room = (int)sizeof pool - used;
    int n = room > 2 ? LoadStringA(inst, id, pool + used, room) : 0;
    if (n <= 0 || n >= room - 1)
        return def;
    s[id] = pool + used;
    used += n + 1;
    return s[id];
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

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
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
    char win[MAX_PATH], bat[MAX_PATH], dir[MAX_PATH], sdir[MAX_PATH], full[MAX_PATH], sprog[MAX_PATH], line[600];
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
    lstrcpyA(sdir, dir);
    HANDLE f = CreateFileA(bat, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    put(f, "@ECHO OFF", NULL);
    put(f, "REM MS-DOS mode (DOSPRMPT): AUTOEXEC.BAT runs this, then the desktop again", NULL);
    wsprintfA(line, "%s\\DOSMOUSE", win);
    put(f, line, NULL);
    if (sdir[0] && sdir[1] == ':') {
        wsprintfA(line, "%c:", sdir[0]);
        put(f, line, NULL);
        put(f, "CD ", sdir);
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
        MessageBoxA(owner, str(IDS_DOS_MODE_NO_SHELL, "The program runs when the desktop is shut down (Start, Shut Down)."),
                    str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_OK | MB_ICONINFORMATION);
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
        e9("DOSPRMPT: a program ended without VCPI in the window\r\n");
        vcpi_seen = 1;
        vm_vcpi(vm, FALSE);
        d->f_vcpi = 2;
        return;
    }
    char msg[700];
    int yes = 0;
    if (d->f_prog[0]) {
        wsprintfA(msg, str(IDS_DOS_VCPI_ASK, "%s needs MS-DOS mode (VCPI). Run it without the desktop?"), base_name(d->f_prog));
        yes = MessageBoxA(d->f_wnd, msg, str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_YESNO | MB_ICONQUESTION) == IDYES;
    } else {
        MessageBoxA(d->f_wnd, str(IDS_DOS_VCPI_NO_PROG, "This program needs MS-DOS mode (VCPI)."),
                    str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_OK | MB_ICONINFORMATION);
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
    DWORD err = 0, code = 0;
    HANDLE proc = NULL;
    static const int shows[4] = { SW_SHOWNORMAL, SW_SHOWMINNOACTIVE, SW_SHOWMAXIMIZED, SW_SHOWNORMAL };
    int show = shows[(flags >> 4) & 3];
    wx_seen = 1;
    if (test_mode) {
        e9("DOSPRMPT: the VM starts a Windows program: ");
        e9(prog);
        e9("\r\n");
    }
    if ((scr[3] & 3) == 3 && vm_full)
        vm_full(vm, FALSE);             /* full screen in text: back to the desktop, where it starts */
    if (flags & WX_SHELL) {
        /* START: a program found as the Run box finds it, or a document */
        static char line[400];
        lstrcpynA(line, prog, sizeof line);
        char *file;
        const char *params = wx_split(line, &file);
        HMODULE sh = LoadLibraryA("SHELL32.DLL");
        BOOL (WINAPI *exec)(LPSHELLEXECUTEINFOA) =
            sh ? (BOOL (WINAPI *)(LPSHELLEXECUTEINFOA))(void *)GetProcAddress(sh, "ShellExecuteExA") : NULL;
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
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        wsprintfA(cmd, *args ? "\"%s\" %s" : "\"%s\"", prog, args);
        if (!CreateProcessA(prog, cmd, NULL, NULL, FALSE, 0, NULL, *dir ? dir : NULL, &si, &pi)) {
            err = wx_error();
        } else {
            CloseHandle(pi.hThread);
            proc = pi.hProcess;
        }
    }
    if (!err && (flags & WX_WAIT) && proc) {
        d->f_wx_proc = proc;            /* answered when it ends (wx_poll) */
        return;
    }
    if (proc)
        CloseHandle(proc);
    vm_windone(vm, err, code);
}

/* START /W: has its program ended? */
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
                    SetClipboardData(f, g);
                }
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
    static const char row1[] = "1234567890-=", row2[] = "qwertyuiop[]",
                      row3[] = "asdfghjkl;'", row4[] = "zxcvbnm,./";
    for (; *s; s++) {
        char c = *s;
        BYTE sc = 0;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        for (int i = 0; row1[i] && !sc; i++) if (row1[i] == c) sc = (BYTE)(2 + i);
        for (int i = 0; row2[i] && !sc; i++) if (row2[i] == c) sc = (BYTE)(0x10 + i);
        for (int i = 0; row3[i] && !sc; i++) if (row3[i] == c) sc = (BYTE)(0x1E + i);
        for (int i = 0; row4[i] && !sc; i++) if (row4[i] == c) sc = (BYTE)(0x2C + i);
        if (c == ' ') sc = 0x39;
        if (c == '\r') sc = 0x1C;
        if (c == '\\') sc = 0x2B;
        if (c == ':') {                 /* Shift+; */
            put_code(0x2A);
            put_code(0x27);
            put_code(0xA7);
            put_code(0xAA);
            continue;
        }
        if (!sc)
            continue;
        put_code(sc);
        put_code((BYTE)(sc | 0x80));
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
    const char *def = full ? str(IDS_DOS_TITLE_FULL, "MS-DOS Prompt (full screen)") :
                             str(IDS_DOS_TITLE, "MS-DOS Prompt");
    /* the titles its programs set (INT 2Fh AX=168Eh): "VM - program",
     * either alone, or ours */
    char t[128], w[128];
    DWORD n = vm && vm_titles ? vm_titles(vm, t, sizeof t - 1) : 0;
    D->f_title_gen = have_screen ? scr[12] : 0;
    if (n >= 2) {
        const char *app = t, *vmt = t + lstrlenA(t) + 1;
        int k = 0;
        t[n] = 0;
        for (const char *p = *vmt ? vmt : app; *p && k < (int)sizeof w - 1; p++)
            w[k++] = *p;
        if (*vmt && *app) {
            for (const char *p = " - "; *p && k < (int)sizeof w - 1; p++)
                w[k++] = *p;
            for (const char *p = app; *p && k < (int)sizeof w - 1; p++)
                w[k++] = *p;
        }
        w[k] = 0;
        if (k) {
            OemToCharBuffA(w, w, (DWORD)k);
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
                D->f_bmi.c[i].rgbRed = (BYTE)(c[0] << 2 | c[0] >> 4);
                D->f_bmi.c[i].rgbGreen = (BYTE)(c[1] << 2 | c[1] >> 4);
                D->f_bmi.c[i].rgbBlue = (BYTE)(c[2] << 2 | c[2] >> 4);
                D->f_bmi.c[i].rgbReserved = 0;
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

/* the marked block to the clipboard, as text (ANSI) and OEM text */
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
    if (!OpenClipboard(main_wnd)) {
        GlobalFree(g);
        return 0;
    }
    EmptyClipboard();
    SetClipboardData(CF_DIB, g);
    CloseClipboard();
    return 1;
}

static int copy_sel(void)
{
    int x0, y0, x1, y1;
    if (sel && gfx_mode)
        return copy_sel_gfx();
    if (!sel || !have_screen || !(scr[3] & 1))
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
            BYTE c = scr[16 + (y * cols + x) * 2];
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
    if (!OpenClipboard(main_wnd)) {
        GlobalFree(g);
        GlobalFree(o);
        return 0;
    }
    EmptyClipboard();
    SetClipboardData(CF_TEXT, g);
    SetClipboardData(CF_OEMTEXT, o);
    CloseClipboard();
    return 1;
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

static void paint(HDC dc)
{
    if (gfx_mode) {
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
    if (!have_screen || !(scr[3] & 1)) {
        RECT r;
        GetClientRect(main_wnd, &r);
        FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
        SetTextColor(dc, vga[7]);
        SetBkColor(dc, vga[0]);
        const char *m = !vm ? str(IDS_DOS_ENDED, "The DOS session has ended.") :
                        (scr[3] & 0x10) ? str(IDS_DOS_NEEDS_FULL, "This program needs the full screen (Alt+Enter).") :
                        str(IDS_DOS_RUNS_FULL, "The DOS session runs full screen. Alt+Enter brings it back.");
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
    const BYTE *cell = scr + 16;
    char run[MAXCOLS];
    for (int y = 0; y < rows; y++) {
        int x = 0;
        while (x < cols) {
            BYTE a = cell[(y * cols + x) * 2 + 1];
            int n = 0;
            while (x + n < cols && cell[(y * cols + x + n) * 2 + 1] == a) {
                BYTE c = cell[(y * cols + x + n) * 2];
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

/* ------------------------------------------------------------ self-test */

/* s anywhere on the screen, or (col0) at the start of a line */
static int screen_has(const char *s, int col0)
{
    if (!have_screen || !(scr[3] & 1))
        return 0;
    int n = lstrlenA(s);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x + n <= cols && (!col0 || !x); x++) {
            int k = 0;
            while (k < n && scr[16 + (y * cols + x + k) * 2] == (BYTE)s[k])
                k++;
            if (k == n)
                return 1;
        }
    return 0;
}

/* Only full-screen DOS masks the yellow X on blue under the pointer. */
static void check_mouse_cell(int code)
{
    const BYTE *p = scr + 16 + (12 * 80 + 40) * 2;
    if (!(scr[3] & 1) || scr[0] != 3 || cols != 80 || rows != 25 ||
        (scr[11] & 3) != 3 || p[0] != 'X' || p[1] != ((scr[3] & 2) ? 0x61 : 0x1E))
        test_fail(code, "MOUSTEST cursor over X in mode 3");
}

/* a pixel of the window's picture (a DAC index); -1 outside */
static int gfx_px(int x, int y)
{
    if (!gfx_mode || x < 0 || y < 0 || x >= D->f_gw || y >= D->f_gh)
        return -1;
    return D->f_gfx[16 + 768 + y * D->f_gw + x];
}

static int gfx_is(int mode, int w, int h)
{
    return gfx_mode && D->f_gfx[0] == mode && D->f_gw == w && D->f_gh == h;
}

static void gfx_check(int x, int y, int want, int code)
{
    int got = gfx_px(x, y);
    if (got != want) {
        char b[96];
        wsprintfA(b, "DOSPRMPT: pixel %d, %d is %d, not %d\r\n", x, y, got, want);
        e9(b);
        test_fail(code, "a pixel of the picture in the window");
    }
}

/* the picture of mode 12h as GFXTEST draws it (DAC indexes of the EGA
 * palette: colour 4 -> 4, 11 -> 3Bh, 9 -> 39h, 15 -> 3Fh, 13 -> 3Dh) */
static void check_12h(int code)
{
    gfx_check(100, 5, 4, code);         /* set/reset */
    gfx_check(100, 50, 0x3B, code);     /* XOR */
    gfx_check(8, 200, 0x39, code);      /* write mode 2, bit mask F0h */
    gfx_check(12, 200, 0, code);
    gfx_check(100, 305, 4, code);       /* write mode 1 copy */
    gfx_check(100, 150, 0, code);
    gfx_check(639, 479, 0x3F, code);    /* BIOS pixel */
    int yellow = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++)
            yellow += gfx_px(x, y) == 0x3E;
    if (yellow < 10)
        test_fail(code, "the BIOS's 'B' in mode 12h");
}

/* the graphics part of the self-test (GFXTEST.COM): 1 when a step is done */
static int gfx_step(int *step)
{
    switch (*step) {
    case 20:                            /* mode 4 */
        if (!gfx_is(4, 320, 200) || gfx_px(319, 199) != 0x15)
            return 0;
        gfx_check(0, 0, 0x17, 40);      /* B800:0 = E4h: colours 3, 2, 1, 0 */
        gfx_check(1, 0, 0x15, 40);
        gfx_check(2, 0, 0x13, 40);
        gfx_check(3, 0, 0, 40);
        gfx_check(10, 10, 0x17, 40);
        if (D->f_sx != 2 || D->f_sy != 2)
            test_fail(41, "320x200 is not shown at double size");
        e9("DOSPRMPT: mode 4 in the window\r\n");
        type_text(" ");
        *step = 21;
        return 1;
    case 21:                            /* mode 13h */
        if (!gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xAA || !(scr[11] & 1))
            return 0;
        gfx_check(300, 150, 1, 42);
        for (int x = 20; x < 256; x += 47)
            gfx_check(x, 10, x, 42);
        gfx_check(100, 100, 0x37, 42);
        if (D->f_gfx[16 + 3] != 63 || D->f_gfx[16 + 4] || D->f_gfx[16 + 7] != 63 || D->f_gfx[16 + 6])
            test_fail(43, "the DAC in mode 13h");
        {
            int white = 0;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    white += gfx_px(x, y) == 15;
            if (white < 8)
                test_fail(44, "the BIOS's 'A' in mode 13h");
        }
        /* the mouse: picture pixel 160, 50 is 320, 50 for INT 33h */
        vm_mouse(vm, 160, 50, 0, 0);
        vm_mouse(vm, 160, 50, 1, 0);
        vm_mouse(vm, 160, 50, 0, 0);
        e9("DOSPRMPT: mode 13h in the window, clicked at 160, 50\r\n");
        type_text(" ");
        *step = 22;
        return 1;
    case 22:                            /* mode 12h */
        if (!gfx_is(0x12, 640, 480) || gfx_px(0, 479) != 0x3D)
            return 0;
        check_12h(45);
        e9("DOSPRMPT: mode 12h in the window\r\n");
        if (!vm_request_full(vm))
            test_fail(46, "full screen in mode 12h");
        *step = 23;
        return 1;
    case 23:
        if (!(scr[3] & 2))
            return 0;
        if (!vm_full(vm, FALSE))
            test_fail(47, "back into the window in mode 12h");
        *step = 24;
        return 1;
    case 24:
        if ((scr[3] & 2) || !gfx_is(0x12, 640, 480) || GetForegroundWindow() != main_wnd)
            return 0;
        check_12h(48);                  /* through the card and back */
        e9("DOSPRMPT: graphics full screen and back\r\n");
        /* mark 16x16 pixels from 96, 0 (Shift: the program has no mouse
         * now, but marking must work either way) and copy them */
        SendMessageA(main_wnd, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(96, 0));
        SendMessageA(main_wnd, WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT, MAKELPARAM(111, 15));
        SendMessageA(main_wnd, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(111, 15));
        SendMessageA(main_wnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1, 1));
        SendMessageA(main_wnd, WM_RBUTTONUP, 0, MAKELPARAM(1, 1));
        {
            int ok = 0;
            if (OpenClipboard(main_wnd)) {
                HGLOBAL g = GetClipboardData(CF_DIB);
                const BITMAPINFOHEADER *bh = g ? GlobalLock(g) : NULL;
                if (bh) {
                    const RGBQUAD *pal = (const RGBQUAD *)(bh + 1);
                    const BYTE *bits = (const BYTE *)(pal + 256);
                    ok = bh->biWidth == 16 && bh->biHeight == 16 && bh->biBitCount == 8 &&
                         bits[0] == 4 && pal[4].rgbRed == 170 && !pal[4].rgbGreen && !pal[4].rgbBlue;
                    GlobalUnlock(g);
                }
                CloseClipboard();
            }
            if (!ok || sel)
                test_fail(49, "copying a block of the picture (CF_DIB)");
        }
        e9("DOSPRMPT: copied a block of the picture\r\n");
        type_text(" ");
        *step = 25;
        return 1;
    case 25:                            /* mode X */
        if (!gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xAB)
            return 0;
        if (D->f_gfx[1] != 2)
            test_fail(50, "mode X is not unchained");
        gfx_check(5, 3, 0x2C, 50);
        gfx_check(6, 3, 0x2D, 50);
        gfx_check(4, 3, 0, 50);
        e9("DOSPRMPT: mode X in the window\r\n");
        type_text(" ");
        *step = 27;
        return 1;
    }
    return 0;
}

static void test_step(void)
{
    static int step, ticks;
    static DWORD returned;
    static const char *command;
    static int sent;
    ticks++;
    /* DosVmKeys acknowledges scan bytes queued for IRQ 1, not characters
     * read by COMMAND.COM. The BIOS holds only 15 characters. Wait for
     * the root prompt and the echo of each short burst, including the
     * last one before Enter. In particular, type IF only after START /W
     * has returned and the next prompt is on the screen. */
    if (command) {
        if (ticks > 300)
            test_fail(56, "the shell did not echo the typed command");
        if (pend_n || !have_screen || !(scr[3] & 1) || scr[5] >= rows ||
            scr[4] != 4 + sent || scr[4] >= cols)
            return;
        const BYTE *line = scr + 16 + 2 * scr[5] * cols;
        if (line[2] != ':' || line[4] != '\\' || line[6] != '>')
            return;
        for (int i = 0; i < sent; i++)
            if (line[2 * (4 + i)] != (BYTE)command[i])
                return;
        if (command[sent] == '\r') {
            type_text("\r");
            command += sent + 1;
            sent = 0;
            if (!*command)
                command = NULL;
        } else {
            char part[9];
            int n = 0;
            while (n < 8 && command[sent] && command[sent] != '\r')
                part[n++] = command[sent++];
            part[n] = 0;
            type_text(part);
        }
        return;
    }
    switch (step) {
    case 0:                             /* the shell's prompt */
        if (ticks == 1) {               /* the title: our string, any language */
            char want[128], got[128];
            if (LoadStringA(inst, IDS_DOS_TITLE, want, sizeof want) <= 0)
                test_fail(8, "no string resources");
            if (!GetWindowTextA(main_wnd, got, sizeof got) || lstrcmpA(want, got))
                test_fail(9, "the window title is not the resource string");
        }
        if (screen_has(":\\>", 0)) {
            command = "echo dosprompt ok\r";
            step = 1, ticks = 0;
            e9("DOSPRMPT: the shell runs in the window\r\n");
        } else if (ticks > 300) {
            test_fail(1, "no shell prompt in the window");
        }
        break;
    case 1:
        if (screen_has("dosprompt ok", 1) && !pend_n) {   /* ECHO's output line */
            step = 10, ticks = 0;
            e9("DOSPRMPT: typed keys run a command\r\n");
            if (!vm_mouse || !vm_paste)
                test_fail(11, "W98RW_DosVmMouse, W98RW_DosVmPaste");
            command = "moustest /t\r";
        } else if (ticks > 300) {
            test_fail(2, "typed command did not run");
        }
        break;
    case 10:                            /* MOUSTEST has the mouse, its cursor shows */
        if (screen_has("MOUSTEST: READY", 1) && (scr[11] & 3) == 3 && !pend_n) {
            check_mouse_cell(57);
            if (!vm_has_mouse() || (!test_keys && !vm_request_full(vm)))
                test_fail(58, "MOUSTEST full-screen request");
            if (test_keys)
                e9("DOSPRMPT: input dosfull\r\n");
            step = 13, ticks = 0;
        } else if (ticks > 300) {
            test_fail(13, "MOUSTEST did not take the mouse");
        }
        break;
    case 13:
        if (scr[3] & 2) {
            check_mouse_cell(59);
            if (test_keys)
                e9("DOSPRMPT: input dosmode\r\n");
            else
                type_text("f");
            step = 14, ticks = 0;
        } else if (ticks > 300) {
            test_fail(60, "MOUSTEST did not go full screen");
        }
        break;
    case 14:
        if ((scr[3] & 2) && screen_has("MOUSTEST: FULL", 1)) {
            check_mouse_cell(61);
            if (test_keys && ((GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_MENU)) & 0x8000))
                test_fail(69, "Alt or Enter still down in full screen");
            if (test_keys)
                e9("DOSPRMPT: input dosback\r\n");
            else if (!vm_full(vm, FALSE))
                test_fail(62, "MOUSTEST back into the window");
            step = 15, ticks = 0;
        } else if (ticks > 300) {
            test_fail(63, "MOUSTEST did not finish the full-screen mode set");
        }
        break;
    case 15:
    case 16:
        if (!(scr[3] & 2) && GetForegroundWindow() == main_wnd) {
            if (test_keys) {
                /* A repeated Enter can take the screen back after a brief
                 * return. Wait past even the longest keyboard delay. */
                if (step == 15) {
                    returned = GetTickCount();
                    step = 16;
                }
                if (GetTickCount() - returned < 1200)
                    break;
                if ((GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_MENU)) & 0x8000)
                    test_fail(67, "Alt or Enter still down after Alt+Enter");
                e9("DOSPRMPT: Alt+Enter round trip: PASS\r\n");
            }
            check_mouse_cell(64);
            if (test_keys)
                e9("DOSPRMPT: input dosread\r\n");
            else
                type_text("r");
            step = 17, ticks = 0;
        } else if (step == 16) {
            test_fail(66, "MOUSTEST lost the window after Alt+Enter");
        } else if (ticks > 300) {
            test_fail(65, "MOUSTEST did not return to the foreground");
        }
        break;
    case 17:                            /* DOS has sampled B800h before the mouse moves */
        if (screen_has("MOUSTEST: BACK 1E58 6158 1E58", 1)) {
            DWORD cell = (DWORD)(cw | ch << 8);
            int x = 10 * cw + cw / 2, y = 5 * ch + ch / 2;
            if (!vm_has_mouse())
                test_fail(12, "the window does not give the mouse to the program");
            vm_mouse(vm, x, y, 0, cell);
            vm_mouse(vm, x, y, 1, cell);
            vm_mouse(vm, x, y, 0, cell);
            vm_mouse(vm, x, y, 1u << 8, cell);
            e9("DOSPRMPT: MOUSTEST has the mouse, clicked at 10, 5\r\n");
            step = 11, ticks = 0;
        } else if (ticks > 300) {
            test_fail(68, "MOUSTEST did not verify the windowed cell");
        }
        break;
    case 11:
        if (screen_has("MOUSTEST: PASS", 1) && !(scr[11] & 1)) {
            /* mark "dosprompt ok" with the mouse and copy it (right button) */
            int y = 0;
            while (y < rows && !(scr[16 + y * cols * 2] == 'd' && scr[16 + (y * cols + 1) * 2] == 'o'))
                y++;
            if (y == rows)
                test_fail(14, "no line to mark");
            SendMessageA(main_wnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, y * ch + 1));
            SendMessageA(main_wnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(11 * cw + 1, y * ch + ch - 1));
            SendMessageA(main_wnd, WM_LBUTTONUP, 0, MAKELPARAM(11 * cw + 1, y * ch + ch - 1));
            SendMessageA(main_wnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1, 1));
            SendMessageA(main_wnd, WM_RBUTTONUP, 0, MAKELPARAM(1, 1));
            int ok = 0;
            if (OpenClipboard(main_wnd)) {
                HGLOBAL g = GetClipboardData(CF_TEXT);
                const char *t = g ? GlobalLock(g) : NULL;
                ok = t && !lstrcmpA(t, "dosprompt ok");
                if (t)
                    GlobalUnlock(g);
                CloseClipboard();
            }
            if (!ok || sel)
                test_fail(15, "marking with the mouse did not copy \"dosprompt ok\"");
            e9("DOSPRMPT: marked and copied a line with the mouse\r\n");
            /* paste a command: the right button with nothing marked */
            static const char cmd[] = "echo pasted ok\r\n";
            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof cmd);
            char *t = g ? GlobalLock(g) : NULL;
            if (!t || !OpenClipboard(main_wnd))
                test_fail(16, "clipboard");
            memcpy(t, cmd, sizeof cmd);
            GlobalUnlock(g);
            EmptyClipboard();
            SetClipboardData(CF_TEXT, g);
            CloseClipboard();
            SendMessageA(main_wnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1, 1));
            SendMessageA(main_wnd, WM_RBUTTONUP, 0, MAKELPARAM(1, 1));
            step = 12, ticks = 0;
        } else if (ticks > 300) {
            test_fail(17, "MOUSTEST did not pass, or kept the mouse after it ended");
        }
        break;
    case 12:
        if (screen_has("pasted ok", 1) && !paste_n) {
            e9("DOSPRMPT: pasted a command\r\n");
            step = 20, ticks = 0;
            if (!vm_gfx)
                test_fail(19, "W98RW_DosVmGraphics");
            command = "gfxtest /t\r";
        } else if (ticks > 300) {
            test_fail(18, "the pasted command did not run");
        }
        break;
    case 20: case 21: case 22: case 23: case 24: case 25: case 26:
        if (gfx_step(&step))
            ticks = 0;
        else if (ticks > 400)
            test_fail(30 + step - 20, "graphics in the window (GFXTEST)");
        break;
    case 27:                            /* GFXTEST is back in text mode */
        if (screen_has("GFXTEST: PASS", 1) && !(scr[3] & 0x20) && !D->f_shown_gfx) {
            e9("DOSPRMPT: GFXTEST ran in the window\r\n");
            step = 28, ticks = 0;
            command = "cls\rdpmitest /t\r";
        } else if (ticks > 300) {
            test_fail(37, "GFXTEST did not pass in the window");
        }
        break;
    case 28:                            /* a DPMI client in the window, next to the desktop's */
        if (screen_has("DPMITEST: PASS", 1) && screen_has("In a DOS VM with a host", 1) && !pend_n) {
            e9("DOSPRMPT: DPMITEST ran in the window\r\n");
            step = 29, ticks = 0;
            command = "cls\rc:\\w4g\\w4gtest\r";
        } else if (ticks > 400) {
            test_fail(38, "DPMITEST did not pass in the window");
        }
        break;
    case 29:                            /* a DOS/4GW program (WMAKE) in the window */
        if (screen_has("W4GTEST: WMAKE under DOS/4GW in a DOS VM: PASS", 1) && !pend_n) {
            e9("DOSPRMPT: a DOS/4GW program ran in the window\r\n");
            step = 30, ticks = 0;
            if (!vm_vcpi)
                test_fail(40, "W98RW_DosVmVcpi");
            command = "cls\rvcpitest /t /w\r";
        } else if (ticks > 600) {
            test_fail(39, "the DOS/4GW program (C:\\W4G\\W4GTEST.BAT) did not pass in the window");
        }
        break;
    case 30:                            /* VCPI asked for in the window: no at once, the offer after */
        if (screen_has("VCPITEST: no VCPI in a DOS window: PASS", 1) && vcpi_seen && !pend_n) {
            e9("DOSPRMPT: a VCPI program got no VCPI in the window, then MS-DOS mode was offered\r\n");
            step = 31, ticks = 0;
            if (!vm_winreq || !vm_windone)
                test_fail(51, "W98RW_DosVmWinRequest");
            command = "cls\rwinxtest /t\r";
        } else if (ticks > 300) {
            test_fail(41, "VCPITEST /W: no VCPI answer, or no MS-DOS mode offer after it");
        }
        break;
    case 31:                            /* Windows programs from the window's VM */
        if (screen_has("WINXTEST: PASS", 1) && wx_seen && !pend_n) {
            e9("DOSPRMPT: WINXTEST started Windows programs from the window\r\n");
            step = 32, ticks = 0;
            command = "cls\rstart /w winxw exit 7\rif errorlevel 7 echo start-w-ok\r";
        } else if (ticks > 600) {
            test_fail(52, "WINXTEST did not pass in the window");
        }
        break;
    case 32:                            /* START.COM by a name: found, waited for, its exit code */
        if (screen_has("start-w-ok", 1) && !pend_n) {
            e9("DOSPRMPT: START /W waited for a Windows program\r\n");
            step = 33, ticks = 0;
            if (!clip_get || !clip_put)
                test_fail(55, "W98RW_DosClipGet, W98RW_DosClipPut");
            static const char w2d[] = "win-to-dos";
            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof w2d);
            char *t = g ? GlobalLock(g) : NULL;
            if (!t || !OpenClipboard(main_wnd))
                test_fail(16, "clipboard");
            memcpy(t, w2d, sizeof w2d);
            GlobalUnlock(g);
            EmptyClipboard();
            SetClipboardData(CF_TEXT, g);
            CloseClipboard();
            command = "cls\rcliptest /t\r";
        } else if (ticks > 400) {
            test_fail(53, "START /W WINXW EXIT 7 did not set ERRORLEVEL 7");
        }
        break;
    case 33: {                          /* the clipboard of DOS programs, both ways */
        int ok = 0;
        if (screen_has("CLIPTEST: PASS", 1) && OpenClipboard(main_wnd)) {
            HGLOBAL g = GetClipboardData(CF_TEXT);
            const char *t = g ? GlobalLock(g) : NULL;
            ok = t && !lstrcmpA(t, "dos-to-win");
            if (t)
                GlobalUnlock(g);
            CloseClipboard();
        }
        if (ok && !pend_n) {
            e9("DOSPRMPT: CLIPTEST copied text between a DOS program and the desktop\r\n");
            step = 2, ticks = 0;
            if (!vm_request_full(vm))
                test_fail(3, "W98RW_DosVmRequestFullScreen");
        } else if (ticks > 500) {
            test_fail(54, "CLIPTEST did not pass, or its text did not reach the desktop's clipboard");
        }
        break;
    }
    case 2:                             /* USER32 puts it full screen */
        if (scr[3] & 2) {
            step = 3, ticks = 0;
            if (!vm_full(vm, FALSE))
                test_fail(5, "back into the window");
        } else if (ticks > 300) {
            test_fail(4, "Alt+Enter request did not go full screen");
        }
        break;
    case 3:
        if (!(scr[3] & 2) && GetForegroundWindow() == main_wnd) {
            e9("DOSPRMPT: full screen and back into the window\r\n");
            command = "exit\r";
            step = 4, ticks = 0;
        } else if (ticks > 300) {
            test_fail(6, "the window did not get the screen back");
        }
        break;
    case 4:
        if (!vm) {
            e9("DOSPRMPT: PASS\r\n");
            step = 5;
        } else if (ticks > 300) {
            test_fail(7, "EXIT did not end the VM");
        }
        break;
    }
}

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
                if (!test_mode) {
                    DestroyWindow(h);
                    return 0;
                }
                InvalidateRect(h, NULL, FALSE);
            }
        } else if (wp == TIMER_BLINK) {
            blink_on = !blink_on;
            InvalidateRect(h, NULL, FALSE);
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
            if (MessageBoxA(h, str(IDS_DOS_STILL_RUNNING, "The DOS session is still running. Type EXIT in it to end it?"),
                            str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_YESNO | MB_ICONQUESTION) == IDYES)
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
        HeapFree(GetProcessHeap(), 0, D);
        D = NULL;
        if (--windows == 0 && standalone)
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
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
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    vm_create = (create_t)GetProcAddress(k32, "W98RW_DosVmCreate");
    vm_screen = (screen_t)GetProcAddress(k32, "W98RW_DosVmScreen");
    vm_keys = (keys_t)GetProcAddress(k32, "W98RW_DosVmKeys");
    vm_full = (full_t)GetProcAddress(k32, "W98RW_DosVmFullScreen");
    vm_request_full = (req_t)GetProcAddress(k32, "W98RW_DosVmRequestFullScreen");
    if (!vm_create || !vm_screen || !vm_keys || !vm_full || !vm_request_full)
        return 0;
    vm_mouse = (mouse_t)GetProcAddress(k32, "W98RW_DosVmMouse");
    vm_paste = (paste_t)GetProcAddress(k32, "W98RW_DosVmPaste");
    vm_gfx = (gfx_t)GetProcAddress(k32, "W98RW_DosVmGraphics");
    vm_vcpi = (vcpi_t)GetProcAddress(k32, "W98RW_DosVmVcpi");
    vm_winreq = (winreq_t)GetProcAddress(k32, "W98RW_DosVmWinRequest");
    vm_windone = (windone_t)GetProcAddress(k32, "W98RW_DosVmWinDone");
    vm_titles = (titles_t)GetProcAddress(k32, "W98RW_DosVmTitles");
    clip_get = (clipget_t)GetProcAddress(k32, "W98RW_DosClipGet");
    clip_put = (clipput_t)GetProcAddress(k32, "W98RW_DosClipPut");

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
        wsprintfA(msg, str(IDS_DOS_MODE_ASK, "%s is set to run in MS-DOS mode. Continue?"), base_name(prog));
        if (MessageBoxA(NULL, msg, str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_YESNO | MB_ICONQUESTION) == IDYES) {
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
    HWND h = CreateWindowExA(0, "W98RW_DosPrompt", str(IDS_DOS_TITLE, "MS-DOS Prompt"), style,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, inst, NULL);
    if (!h) {
        HeapFree(GetProcessHeap(), 0, d);
        return NULL;
    }
    d->f_wnd = h;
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
                        str(IDS_DOS_MODE_ITEM, "MS-DOS mode (without the desktop)"));
        }
    }
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(h);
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
        MessageBoxA(NULL, setup() ? str(IDS_DOS_CANNOT_START, "Could not start a DOS session.") :
                                    str(IDS_DOS_NEEDS_W98RW, "MS-DOS Prompt needs win98rw."),
                    str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_OK | MB_ICONSTOP);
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
