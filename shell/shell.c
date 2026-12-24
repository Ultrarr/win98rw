/* SHELL.EXE - the win98rw desktop: the wallpaper, shortcuts and a
 * shortcut menu (Properties opens the display settings), a taskbar with a Start button, task buttons, the notification area and
 * a clock. An ordinary
 * Win32 GUI program that imports only KERNEL32, USER32 and GDI32 and uses
 * no C runtime, so it costs a few pages of RAM and no CPU while idle:
 *  - task buttons are updated from shell hook messages when USER32 has
 *    RegisterShellHookWindow (ours does), else by EnumWindows once a second;
 *  - the clock timer fires once a minute, at the minute;
 *  - once a second it looks at one event: did a file change (desk_watch).
 * The Start menu and desktop shortcuts come from SHELL.INI next to the EXE
 * (see shell/SHELL.INI), in the user's language when it has sections for
 * it, and from the Start Menu and Desktop folders; the desktop's items are
 * dragged, renamed and deleted there. The shell's own strings are resources in English and Russian
 * (shell/shell.rc), LoadStringA picks the user's language. Window classes
 * are "Progman" (desktop) and "Shell_TrayWnd" (taskbar), as in Windows
 * 95/98, because programs look for them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <ddeml.h>                  /* SHELL /T asks the Program Manager's DDE server */
#include "shellres.h"
#include "../apps/dosprmpt/dosprmptres.h"     /* SHELL /T checks DOSPRMPT.DLL's title */

#ifndef HSHELL_WINDOWCREATED
#define HSHELL_WINDOWCREATED 1
#define HSHELL_WINDOWDESTROYED 2
#define HSHELL_WINDOWACTIVATED 4
#define HSHELL_REDRAW 6
#endif
#ifndef HSHELL_LANGUAGE
#define HSHELL_LANGUAGE 8
#endif

#ifndef CSIDL_PROGRAMS
#define CSIDL_PROGRAMS 2
#endif

#define SHELL_TITLE "win98rw shell"   /* tells our taskbar from another shell's */
#define BAR_H 28            /* taskbar height, as in Windows 98 */
#define MAX_TASKS 64
#define MAX_CMDS 512
#define IDM_FIRST 100          /* menu command ids: IDM_FIRST + index into cmds */
#ifndef CSIDL_DESKTOPDIRECTORY
#define CSIDL_DESKTOPDIRECTORY 0x10
#endif
#ifndef CSIDL_COMMON_DESKTOPDIRECTORY
#define CSIDL_COMMON_DESKTOPDIRECTORY 0x19
#endif
#define TIMER_CLOCK 1
#define TIMER_POLL 2
#define TIMER_TEST 3
#define TIMER_START 4
#define TIMER_RUNONCE 5
#define TIMER_TIP 6         /* the pointer rested on an icon or the clock: its tip */
#define TIMER_DESK 8        /* the Desktop folders may have changed: they are read again */
#define TIMER_RENAME 10     /* the desktop's: a click on a name was no double click */
#define WM_NAME_END (WM_APP + 1)    /* the desktop's: the box with an item's name is done with */
#define TIMER_WATCH 9       /* did a file change? (desk_watch) */
#ifndef SHGFI_W98RW_NOARROW
#define SHGFI_W98RW_NOARROW 0x08000000      /* SHELL32 (w32/shell32/shell.h): a link's icon without the arrow */
#endif
#define TIMER_FS 7          /* a window went away while the bar was behind a full-screen one */
static void runonce_check(void);
#define ICON_W 75           /* desktop shortcut grid */
#define ICON_H 70

/* ---- tiny string helpers (no C runtime) -------------------------------- */

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void scpy(char *d, const char *s, int max)
{
    int i = 0;
    for (; s[i] && i < max - 1; i++) d[i] = s[i];
    d[i] = 0;
}

static int sieq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

/* appends s to d (size max) */
static void scat(char *d, const char *s, int max)
{
    int n = slen(d);
    if (n < max) scpy(d + n, s, max - n);
}

/* fmt with its first "%s" replaced by arg (our resources have no other %) */
static void fmt1(char *d, int max, const char *fmt, const char *arg)
{
    int i = 0;
    for (; fmt[i] && !(fmt[i] == '%' && fmt[i + 1] == 's'); i++) ;
    scpy(d, fmt, i + 1 < max ? i + 1 : max);
    if (!fmt[i]) return;
    scat(d, arg, max);
    scat(d, fmt + i + 2, max);
}

static int memcmp_(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i]) return 1;
    return 0;
}

/* gcc may emit calls to these for struct copies and zeroing */
void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--) *p++ = *q++;
    return d;
}

/* ---- strings ------------------------------------------------------------ */
/* Our resource strings (shell.rc) in the user's language, loaded once into
 * a pool. def (English) when a string is missing or does not fit. */

static HINSTANCE inst;
static char strpool[2048];
static int strpool_n;
static const char *strs[IDS_SHELL_LAST + 1];

static const char *str(UINT id, const char *def)
{
    if (id > IDS_SHELL_LAST) return def;
    if (strs[id]) return strs[id];
    int room = (int)sizeof strpool - strpool_n;
    int n = room > 2 ? LoadStringA(inst, id, strpool + strpool_n, room) : 0;
    if (n <= 0 || n >= room - 1) return def;
    strs[id] = strpool + strpool_n;
    strpool_n += n + 1;
    return strs[id];
}

/* ---- SHELL.INI ---------------------------------------------------------- */
/* The file is read once into ini[] and cut into NUL-terminated lines in
 * place. A section is a list of entries "Name=Command"; "-" is a menu
 * separator; a command "=>Section" opens a submenu; "@run" and "@exit" are
 * built in. Entries keep their order. [Name.LLLL] (LLLL: a language id in
 * hex, 0419 Russian) is used instead of [Name] for users of that language
 * (or, failing an exact match, of the same primary language). The file is
 * text in the ANSI code page. */

static char ini[8192];
static char *lines[512];
static int nlines;
static char exedir[MAX_PATH];
static WORD langid;             /* the user's language */

static const char *default_ini(void)
{
    /* the Start menu without SHELL.INI, in our language */
    static char def[512];
    def[0] = 0;
    scat(def, "[Start]\n", sizeof def);
    scat(def, str(IDS_PROGRAMS, "Programs"), sizeof def);
    scat(def, "==>Programs\n-\n", sizeof def);
    scat(def, str(IDS_MS_DOS_PROMPT, "MS-DOS Prompt"), sizeof def);
    scat(def, "=@dos\n-\n", sizeof def);
    scat(def, str(IDS_RUN_ITEM, "Run..."), sizeof def);
    scat(def, "=@run\n", sizeof def);
    scat(def, str(IDS_STANDBY_ITEM, "Stand By"), sizeof def);
    scat(def, "=@standby\n", sizeof def);
    scat(def, str(IDS_SHUT_DOWN_ITEM, "Shut Down..."), sizeof def);
    scat(def, "=@exit\n[Programs]\n", sizeof def);
    return def;
}

static void load_ini(void)
{
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exedir, sizeof exedir);
    int i = (int)n;
    while (i > 0 && exedir[i - 1] != '\\' && exedir[i - 1] != '/') i--;
    exedir[i] = 0;
    scpy(path, exedir, sizeof path);
    scpy(path + i, "SHELL.INI", (int)sizeof path - i);

    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    if (h != INVALID_HANDLE_VALUE) {
        ReadFile(h, ini, sizeof ini - 1, &got, NULL);
        CloseHandle(h);
    }
    if (!got) {
        scpy(ini, default_ini(), sizeof ini);
        got = (DWORD)slen(ini);
    }
    ini[got] = 0;
    char *p = ini;
    while (*p && nlines < (int)(sizeof lines / sizeof *lines)) {
        char *e = p;
        while (*e && *e != '\n' && *e != '\r') e++;
        char *next = *e ? e + 1 : e;
        *e = 0;
        while (*p == ' ' || *p == '\t') p++;
        char *t = p + slen(p);
        while (t > p && (t[-1] == ' ' || t[-1] == '\t')) *--t = 0;
        if (*p && *p != ';') lines[nlines++] = p;
        p = next;
    }
}

/* Is line the header of section name? Returns 0 if not, 1 for "[name]",
 * else 0x10000 | the language id of "[name.LLLL]". */
static DWORD ini_header(const char *l, const char *name)
{
    if (l[0] != '[') return 0;
    l++;
    for (; *name; l++, name++) {
        char x = *l, y = *name;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
    }
    if (l[0] == ']' && !l[1]) return 1;
    if (l[0] != '.') return 0;
    DWORD id = 0;
    for (int k = 1; k <= 4; k++) {
        char c = l[k];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 :
                c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return 0;
        id = id << 4 | (DWORD)v;
    }
    return l[5] == ']' && !l[6] ? 0x10000 | id : 0;
}

/* Index of the first line of a section, or -1: with localized, the
 * section for the user's language ([name.LLLL], exact, then the same
 * primary language), else [name] */
static int ini_find(const char *name, int localized)
{
    int plain = -1, primary = -1;
    for (int i = 0; i < nlines; i++) {
        DWORD h = ini_header(lines[i], name);
        if (h == 1) {
            if (plain < 0) plain = i + 1;
        } else if (h && localized) {
            WORD id = (WORD)h;
            if (id == langid) return i + 1;
            if (PRIMARYLANGID(id) == PRIMARYLANGID(langid) && primary < 0) primary = i + 1;
        }
    }
    return primary >= 0 ? primary : plain;
}

static int ini_section(const char *name) { return ini_find(name, 1); }

/* Splits "Name=Command" (first '=') once; returns the command or NULL */
static char *ini_value(char *line)
{
    for (char *p = line; *p; p++)
        if (*p == '=') { *p = 0; return p + 1; }
    for (char *p = line; ; p++)        /* already split: value follows the NUL */
        if (!*p) return p[1] ? p + 1 : NULL;
}

/* Value of key in section (the user's language first, then [section]),
 * or def */
static const char *ini_get(const char *section, const char *key, const char *def)
{
    for (int pass = 1; pass >= 0; pass--) {
        int i = ini_find(section, pass);
        for (; i >= 0 && i < nlines && lines[i][0] != '['; i++) {
            char *v = ini_value(lines[i]);
            if (v && sieq(lines[i], key)) return v;
        }
    }
    return def;
}

/* A string of ours that [Shell] key= in SHELL.INI can override */
static const char *shell_str(const char *key, UINT id, const char *def)
{
    return ini_get("Shell", key, str(id, def));
}

/* ---- commands ----------------------------------------------------------- */

static const char *cmds[MAX_CMDS];
static int ncmds;
static HWND desk, bar, runwnd;
static void wp_load(void);
static int wp_loaded;            /* a wallpaper is set (wp_bmp, below) */

static int add_cmd(const char *c)
{
    if (ncmds >= MAX_CMDS) return -1;
    cmds[ncmds] = c;
    return ncmds++;
}

static void run_dialog(void);

/* The directory of the program in a command line ("C:\GAMES\X.EXE /Y",
 * "\"C:\A B\X.EXE\"", or with blanks unquoted: "C:\A B\X.EXE"), or ""
 * when the program has no path. Unquoted, the program ends at the first
 * ".EXE", ".COM", ".BAT" or ".PIF" followed by a blank or the end, else
 * at the first blank. */
static void prog_dir(const char *cmd, char *dir, int max)
{
    int n = 0, end;
    dir[0] = 0;
    if (cmd[0] == '"') {
        cmd++;
        while (cmd[n] && cmd[n] != '"') n++;
        end = n;
    } else {
        end = -1;
        for (n = 0; cmd[n] && end < 0; n++) {
            if (cmd[n] != '.' || !cmd[n + 1] || !cmd[n + 2] || !cmd[n + 3]) continue;
            char e[4];
            for (int i = 0; i < 3; i++) e[i] = (char)(cmd[n + 1 + i] & ~0x20);
            e[3] = 0;
            if ((cmd[n + 4] == 0 || cmd[n + 4] == ' ') &&
                (sieq(e, "EXE") || sieq(e, "COM") || sieq(e, "BAT") || sieq(e, "PIF")))
                end = n + 4;
        }
        if (end < 0)
            for (end = 0; cmd[end] && cmd[end] != ' '; end++) {}
    }
    int last = -1;
    for (int i = 0; i < end; i++)
        if (cmd[i] == '\\' || cmd[i] == '/') last = i;
    if (last < 0 || last + 2 > max) return;
    for (int i = 0; i < last; i++) dir[i] = cmd[i];
    if (last == 2 && cmd[1] == ':') dir[last++] = '\\';     /* "C:\" */
    dir[last] = 0;
}

/* The program's file name in cmd (its first word, or the quoted part),
 * without its directory: the title of a box about it */
static void prog_name(const char *cmd, char *out, int max)
{
    char dir[MAX_PATH];
    int skip = 0, end = 0;
    prog_dir(cmd, dir, sizeof dir);
    if (cmd[0] == '"') cmd++;
    if (dir[0]) skip = slen(dir) + (dir[slen(dir) - 1] == '\\' ? 0 : 1);
    cmd += skip;
    while (cmd[end] && cmd[end] != ' ' && cmd[end] != '"') end++;
    scpy(out, cmd, end + 1 < max ? end + 1 : max);
}

/* Programs just started. A Win32 program is loaded in its own process
 * after CreateProcess has returned; one that finds no memory for its image
 * ends at once with STATUS_NO_MEMORY (KERNEL32 proc.c), and the shell
 * says so, as Windows 98 does. A program is watched for START_WATCH_MS. */
#define MAX_STARTS 8
#define START_WATCH_MS 15000
#define STATUS_NO_MEMORY_ 0xC0000017u
static struct start { HANDLE h; DWORD t0; char name[64]; } starts[MAX_STARTS];
static int nstarts;

static void no_memory_box(const char *name)
{
    static char msg[512];
    fmt1(msg, sizeof msg, str(IDS_NO_MEMORY, "There is not enough memory to run %s.\n\n"
                                             "Quit one or more programs, and then try again."), name);
    MessageBoxA(bar, msg, name, MB_OK | MB_ICONEXCLAMATION);
}

/* the "starting" pointer until the program looks for input (USER32's
 * start feedback, as Windows shows it for programs started from the shell) */
static void start_feedback(DWORD pid)
{
    static void (WINAPI *fb)(DWORD);
    static int looked;
    if (!looked) {
        looked = 1;
        HMODULE u = GetModuleHandleA("USER32.DLL");
        fb = u ? (void (WINAPI *)(DWORD))(void *)GetProcAddress(u, "W98RW_StartFeedback") : NULL;
    }
    if (fb)
        fb(pid);
}

static void start_watch(HANDLE h, const char *cmd)
{
    if (nstarts == MAX_STARTS) {
        CloseHandle(starts[0].h);
        for (int i = 1; i < nstarts; i++) starts[i - 1] = starts[i];
        nstarts--;
    }
    struct start *st = &starts[nstarts++];
    st->h = h;
    st->t0 = GetTickCount();
    prog_name(cmd, st->name, sizeof st->name);
    SetTimer(bar, TIMER_START, 250, NULL);
}

static void starts_check(void)
{
    for (int i = 0; i < nstarts; i++) {
        DWORD code = STILL_ACTIVE;
        GetExitCodeProcess(starts[i].h, &code);
        if (code == STILL_ACTIVE && GetTickCount() - starts[i].t0 < START_WATCH_MS) continue;
        struct start st = starts[i];
        for (int k = i + 1; k < nstarts; k++) starts[k - 1] = starts[k];
        nstarts--;
        i--;
        CloseHandle(st.h);
        if (!nstarts) KillTimer(bar, TIMER_START);
        if (code == STATUS_NO_MEMORY_) no_memory_box(st.name);   /* the list is consistent: the box's ticks may come here */
    }
}

/* The command line for cmd. A program whose path has a space and no quotes
 * gets them, as from Windows 98's Run box and shortcuts: without them the
 * program takes the rest of its own path for a file to open. */
static void program_line(char *line, int n, const char *cmd)
{
    for (int i = 0, space = 0; cmd[0] != '"' && i < n; i++) {
        if (cmd[i] && cmd[i] != ' ')
            continue;
        scpy(line, cmd, i + 1);
        DWORD a = GetFileAttributesA(line);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            if (!space || i + slen(cmd + i) + 3 > n) break;
            line[0] = '"';
            scpy(line + 1, cmd, i + 1);
            line[i + 1] = '"';
            scpy(line + i + 2, cmd + i, n - i - 2);
            return;
        }
        if (!cmd[i]) break;
        space = 1;
    }
    scpy(line, cmd, n);
}

static void launch(const char *cmd)
{
    if (!cmd || !*cmd) return;
    if (sieq(cmd, "@run")) { run_dialog(); return; }
    if (sieq(cmd, "@exit")) {
        if (MessageBoxA(bar, shell_str("ExitQuestion", IDS_EXIT_QUESTION, "Exit to DOS?"),
                        shell_str("ExitTitle", IDS_EXIT_TITLE, "Shut Down"),
                        MB_YESNO | MB_ICONQUESTION) == IDYES) {
            ExitWindowsEx(EWX_SHUTDOWN, 0);
            PostQuitMessage(0);
        }
        return;
    }
    if (sieq(cmd, "@standby")) {    /* the programs are asked, then the machine sleeps */
        SetSystemPowerState(FALSE, FALSE);
        return;
    }
    if (sieq(cmd, "@dos")) {        /* the MS-DOS Prompt window, in our process */
        HMODULE m = LoadLibraryA("DOSPRMPT.DLL");
        HWND (WINAPI *open_dos)(LPCSTR) =
            m ? (HWND (WINAPI *)(LPCSTR))(void *)GetProcAddress(m, "DosPromptOpen") : NULL;
        if (open_dos && open_dos(NULL))
            return;
        cmd = "COMMAND.COM";        /* no window: full screen, as before */
    }
    /* A shortcut or a document of the Start Menu folder (a path with no
     * arguments that is not a program): opened as Windows opens it */
    int cl = slen(cmd);
    if (cl > 4 && cmd[1] == ':' && !sieq(cmd + cl - 4, ".EXE") && !sieq(cmd + cl - 4, ".COM") &&
        !sieq(cmd + cl - 4, ".BAT") && GetFileAttributesA(cmd) != INVALID_FILE_ATTRIBUTES) {
        HMODULE sh = LoadLibraryA("SHELL32.DLL");
        HINSTANCE (WINAPI *exec)(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, INT) =
            sh ? (HINSTANCE (WINAPI *)(HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, INT))(void *)GetProcAddress(sh, "ShellExecuteA") : NULL;
        if (exec && (UINT_PTR)exec(bar, NULL, cmd, NULL, NULL, SW_SHOWNORMAL) > 32)
            return;
    }
    /* Relative program names are looked up next to SHELL.EXE first, then on
     * the PATH by CreateProcess itself. A program given with its path starts
     * in its own directory, as from a Windows 98 shortcut: games open their
     * data files relative to it. */
    static char line[MAX_PATH * 2];
    program_line(line, sizeof line, cmd);
    static char pdir[MAX_PATH];
    prog_dir(cmd, pdir, sizeof pdir);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, pdir[0] ? pdir : NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        start_feedback(pi.dwProcessId);
        start_watch(pi.hProcess, cmd);
        return;
    }
    DWORD err = GetLastError();
    static char full[MAX_PATH * 2];
    int n = slen(exedir);
    scpy(full, exedir, sizeof full);
    scpy(full + n, cmd, (int)sizeof full - n);
    if (cmd[0] != '\\' && cmd[1] != ':' &&
        CreateProcessA(NULL, full, NULL, NULL, FALSE, 0, NULL, exedir[0] ? exedir : NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        start_feedback(pi.dwProcessId);
        start_watch(pi.hProcess, cmd);
        return;
    }
    if (err == ERROR_NOT_ENOUGH_MEMORY || err == ERROR_OUTOFMEMORY) {
        static char name[64];
        prog_name(cmd, name, sizeof name);
        no_memory_box(name);
        return;
    }
    static char msg[MAX_PATH * 2 + 128];
    fmt1(msg, sizeof msg, str(IDS_CANNOT_RUN, "Cannot run %s"), cmd);
    MessageBoxA(bar, msg, str(IDS_ERROR_TITLE, "Shell"), MB_OK | MB_ICONEXCLAMATION);
}

/* The Start menu's 16x16 icons (USER32 asks for them with WM_DRAWITEM,
 * HBMMENU_CALLBACK): what each item runs or the submenu's section, the
 * icon found the first time it is drawn (a program's own is read from
 * its EXE). */
static HICON res_icon(int id, int size);
static HICON item_icon(const char *cmd, int size, int menu);
#define MAX_MICONS 512
static struct { const char *cmd; HICON h; } micons[MAX_MICONS];
static int nmicons;

static void menu_icon(HMENU m, const char *cmd)
{
    if (nmicons >= MAX_MICONS) return;
    micons[nmicons].cmd = cmd;
    micons[nmicons].h = NULL;       /* the menu was built again: from icache */
    MENUITEMINFOA mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    mi.fMask = MIIM_BITMAP | MIIM_DATA;
    mi.hbmpItem = HBMMENU_CALLBACK;
    mi.dwItemData = (ULONG_PTR)++nmicons;
    SetMenuItemInfoA(m, (UINT)GetMenuItemCount(m) - 1, TRUE, &mi);
}

/* icons of the Start menu's items by command, kept while the menu is
 * built again (each time it opens: installers add shortcuts) */
#define MAX_ICACHE 192
static struct { char cmd[MAX_PATH]; HICON h; } icache[MAX_ICACHE];
static int nicache;

static HICON cached_icon(const char *c)
{
    for (int i = 0; i < nicache; i++)
        if (sieq(icache[i].cmd, c)) return icache[i].h;
    HICON h = c[0] == '=' ? res_icon(sieq(c + 2, "Games") ? IDI_GAMES : IDI_GROUP, 16) : item_icon(c, 16, 1);
    if (nicache < MAX_ICACHE && slen(c) < MAX_PATH) {
        scpy(icache[nicache].cmd, c, MAX_PATH);
        icache[nicache++].h = h;
    }
    return h;
}

static void menu_icon_draw(const DRAWITEMSTRUCT *di)
{
    int i = (int)di->itemData - 1;
    if (i < 0 || i >= nmicons) return;
    if (!micons[i].h)
        micons[i].h = cached_icon(micons[i].cmd);
    DrawIconEx(di->hDC, di->rcItem.left, di->rcItem.top + (di->rcItem.bottom - di->rcItem.top - 16) / 2,
               micons[i].h, 16, 16, 0, NULL, DI_NORMAL);
}

/* ---- the Start Menu folder ---------------------------------------------- */
/* What installers put in the Start Menu's Programs folder (shortcuts made
 * through IShellLink, PIFs, folders of them) shows in Programs after the
 * entries of SHELL.INI, as in Windows 98: a folder is a submenu, a file an
 * item without its .lnk/.pif/.url extension that the shell opens
 * (ShellExecute). Folders first, then files, each by name. The commands
 * and names are kept in fpool until the menu is built again. */
static char fpool[24576];
static int fpool_n;

static char *fpool_add(const char *a, const char *b)
{
    int na = slen(a), nb = b ? slen(b) : 0;
    if (fpool_n + na + nb + 1 > (int)sizeof fpool) return NULL;
    char *p = fpool + fpool_n;
    memcpy(p, a, na);
    if (nb) memcpy(p + na, b, nb);
    p[na + nb] = 0;
    fpool_n += na + nb + 1;
    return p;
}

/* "dir\\name" in fpool */
static char *fpool_path(const char *dir, const char *name)
{
    int nd = slen(dir), nn = slen(name);
    if (fpool_n + nd + 1 + nn + 1 > (int)sizeof fpool || nd + 1 + nn >= MAX_PATH) return NULL;
    char *p = fpool + fpool_n;
    memcpy(p, dir, nd);
    p[nd] = '\\';
    memcpy(p + nd + 1, name, nn + 1);
    fpool_n += nd + nn + 2;
    return p;
}

#define MAXICONS 128            /* the desktop's items */
static const char *icon_name[MAXICONS], *icon_cmd[MAXICONS];
static POINT icon_pos[MAXICONS];        /* the top left corner of its place on the screen */
static POINT icon_home[MAXICONS];       /* the place kept for it (icons_layout) */
static char icon_kept[MAXICONS];        /* icon_home holds one */
static char icon_dir[MAXICONS];         /* a folder: items can be dropped on it */
static FILETIME desk_time[MAXICONS];    /* a Desktop folder's file: when it was written */
static int nicons, nini;        /* all, and those of SHELL.INI, which come first */
static int icon_sel = -1;       /* the selected one */
static void desk_folder(void);
static void desk_watch(void);
static void icons_layout(void);
static int place_read(const char *cmd, POINT *at);
static int has_file(const char *path);
static void name_begin(int i, const char *text);
static int file_delete(const char *path);
static int ini_item_write(const char *name, const char *cmd);

/* An item being pressed, dragged or renamed: the items stay what they are
 * until that is over (desk_folder waits) */
static int press_i = -1, press_label, press_was;        /* the button is down on it; on its name; it was selected before */
static POINT press_at;
static int drag_on, drag_x, drag_y, drag_over = -1;     /* the picture's place; the folder under the pointer */
static HWND name_edit;
static int name_i;
static int desk_late;           /* a change of the folders waits */
static void desk_settled(void);

/* the length of a name without the extension the menu does not show */
static int shown_len(const char *n)
{
    int l = slen(n);
    if (l > 4 && (sieq(n + l - 4, ".lnk") || sieq(n + l - 4, ".pif") || sieq(n + l - 4, ".url")))
        l -= 4;
    return l;
}

static int is_shortcut(const char *n) { return shown_len(n) != slen(n); }

static int name_before(const char *a, const char *b)
{
    int la = shown_len(a), lb = shown_len(b);
    for (int i = 0;; i++) {
        char x = i < la ? a[i] : 0, y = i < lb ? b[i] : 0;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return (unsigned char)x < (unsigned char)y;
        if (!x) return 0;
    }
}

static void folder_menu(HMENU m, const char *dir, int depth)
{
    enum { MAXN = 64 };
    static char pat[MAX_PATH];
    char *names[MAXN];
    int dirs[MAXN], n = 0;
    if (depth > 6 || slen(dir) + 4 >= MAX_PATH) return;
    scpy(pat, dir, sizeof pat);
    scat(pat, "\\*", sizeof pat);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.' || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) ||
            sieq(fd.cFileName, "desktop.ini") || n >= MAXN)
            continue;
        char *nm = fpool_add(fd.cFileName, NULL);
        if (!nm) break;
        int isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        int k = n++;                    /* in order: folders, then by name */
        while (k > 0 && (dirs[k - 1] < isdir || (dirs[k - 1] == isdir && name_before(nm, names[k - 1])))) {
            names[k] = names[k - 1];
            dirs[k] = dirs[k - 1];
            k--;
        }
        names[k] = nm;
        dirs[k] = isdir;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    for (int i = 0; i < n; i++) {
        char *full = fpool_path(dir, names[i]);
        if (!full) break;
        if (dirs[i]) {
            HMENU sub = CreatePopupMenu();
            if (!sub) break;
            folder_menu(sub, full, depth + 1);
            if (GetMenuItemCount(sub) == 0)
                AppendMenuA(sub, MF_GRAYED, 0, str(IDS_EMPTY, "(Empty)"));
            AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, names[i]);
            menu_icon(m, "=>");
            continue;
        }
        int nl = slen(names[i]);
        if (nl > 4 && (sieq(names[i] + nl - 4, ".lnk") || sieq(names[i] + nl - 4, ".pif") ||
                       sieq(names[i] + nl - 4, ".url")))
            names[i][nl - 4] = 0;       /* shown without it, as Windows does */
        int id = add_cmd(full);
        if (id < 0) break;
        AppendMenuA(m, MF_STRING, IDM_FIRST + id, names[i]);
        menu_icon(m, full);
    }
}

static int have_apm;            /* the kernel has an APM BIOS: Stand By in the Start menu */

/* Builds a popup menu from a section; depth stops loops between sections */
static HMENU build_menu(const char *section, int depth)
{
    HMENU m = CreatePopupMenu();
    int i = ini_section(section);
    if (!m || i < 0 || depth > 8) return m;
    for (; i < nlines && lines[i][0] != '['; i++) {
        char *name = lines[i];
        if (name[0] == '-') { AppendMenuA(m, MF_SEPARATOR, 0, NULL); continue; }
        char *v = ini_value(name);
        if (!v) continue;
        if (v[0] == '=' && v[1] == '>') {
            HMENU sub = build_menu(v + 2, depth + 1);
            if (sub && GetMenuItemCount(sub) == 0)
                AppendMenuA(sub, MF_GRAYED, 0, str(IDS_EMPTY, "(Empty)"));
            AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, name);
            menu_icon(m, v);
        } else if (sieq(v, "@standby") && !have_apm) {
            continue;               /* no APM: the machine cannot sleep */
        } else {
            int id = add_cmd(v);
            if (id >= 0) {
                AppendMenuA(m, MF_STRING, IDM_FIRST + id, name);
                menu_icon(m, v);
            }
        }
    }
    if (sieq(section, "Programs")) {    /* and the Start Menu's Programs folder */
        char dir[MAX_PATH];
        HMODULE sh = LoadLibraryA("SHELL32.DLL");
        BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
            sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
        if (special && special(NULL, dir, CSIDL_PROGRAMS, FALSE)) {
            if (GetMenuItemCount(m) > 0) {
                HANDLE h;
                WIN32_FIND_DATAA fd;
                char pat[MAX_PATH];
                scpy(pat, dir, sizeof pat);
                scat(pat, "\\*", sizeof pat);
                int any = 0;
                if ((h = FindFirstFileA(pat, &fd)) != INVALID_HANDLE_VALUE) {
                    do any |= fd.cFileName[0] != '.';
                    while (!any && FindNextFileA(h, &fd));
                    FindClose(h);
                }
                if (any) AppendMenuA(m, MF_SEPARATOR, 0, NULL);
            }
            folder_menu(m, dir, 0);
        }
    }
    return m;
}

/* The Start menu, built again each time it opens */
static HMENU start_build(void)
{
    ncmds = 0;
    nmicons = 0;
    fpool_n = 0;
    return build_menu("Start", 0);
}

/* ---- drawing helpers ---------------------------------------------------- */

static HFONT font, boldfont;

static void fill(HDC dc, int x, int y, int w, int h, int sys)
{
    RECT r = { x, y, x + w, y + h };
    FillRect(dc, &r, GetSysColorBrush(sys));
}

/* Windows 95 3D frame: raised (button up) or sunken (pressed, clock) */
static void edge3d(HDC dc, int x, int y, int w, int h, int sunken, int outer_only)
{
    int tl1 = sunken ? COLOR_3DDKSHADOW : COLOR_3DHILIGHT;
    int br1 = sunken ? COLOR_3DHILIGHT : COLOR_3DDKSHADOW;
    int tl2 = sunken ? COLOR_3DSHADOW : COLOR_3DLIGHT;
    int br2 = sunken ? COLOR_3DLIGHT : COLOR_3DSHADOW;
    if (outer_only) { tl1 = sunken ? COLOR_3DSHADOW : COLOR_3DHILIGHT; br1 = sunken ? COLOR_3DHILIGHT : COLOR_3DSHADOW; }
    fill(dc, x, y, w - 1, 1, tl1);
    fill(dc, x, y, 1, h - 1, tl1);
    fill(dc, x, y + h - 1, w, 1, br1);
    fill(dc, x + w - 1, y, 1, h, br1);
    if (outer_only) return;
    fill(dc, x + 1, y + 1, w - 3, 1, tl2);
    fill(dc, x + 1, y + 1, 1, h - 3, tl2);
    fill(dc, x + 1, y + h - 2, w - 2, 1, br2);
    fill(dc, x + w - 2, y + 1, 1, h - 2, br2);
}

static void text(HDC dc, const char *s, int x, int y, int w, int h, UINT fmt)
{
    RECT r = { x, y, x + w, y + h };
    DrawTextA(dc, s, -1, &r, fmt | DT_NOPREFIX);
}

/* ---- taskbar ------------------------------------------------------------ */

static HWND tasks[MAX_TASKS];
static int ntasks;
static HWND active;          /* last active task window */
static int start_down;       /* Start menu open */
static UINT shellhook_msg;   /* 0: polling with EnumWindows */
static UINT dosmode_msg;     /* "W98RW_DosMode": DOSPRMPT wrote DOSMODE.BAT, the desktop ends for it */
static int scr_w, scr_h;
static HMENU startmenu;
static const char *start_label;

/* Window layout of the bar, computed in bar_layout() */
static int start_w, clock_w, lang_w, pow_w, task_x, task_w, task_slot;
static int bar_metrics_ok;   /* the widths above are measured */

/* ---- the battery (APM, kernel/apm.c) ------------------------------------
 * Next to the clock while the machine has a battery: a small battery
 * drawn in its colour (green, yellow when low, red when critical) and the
 * charge in percent. Read at each minute and when USER32 says the power
 * changed (WM_POWERBROADCAST). */
static SYSTEM_POWER_STATUS power;

static int battery_shown(void)
{
    return have_apm && power.BatteryFlag != 128 && power.BatteryFlag != 255 && power.BatteryLifePercent <= 100;
}

/* 1 when what is shown changes */
static int power_read(void)
{
    SYSTEM_POWER_STATUS old = power;
    if (!have_apm || !GetSystemPowerStatus(&power)) return 0;
    return old.BatteryLifePercent != power.BatteryLifePercent || old.BatteryFlag != power.BatteryFlag ||
           old.ACLineStatus != power.ACLineStatus;
}


/* ---- the notification area (Shell_NotifyIcon) ---------------------------
 * The programs' icons in the clock's box, the newest on the left, as in
 * Windows 98. SHELL32 hands each NIM_ADD, NIM_MODIFY and NIM_DELETE over as
 * WM_COPYDATA (w32/shell32/shell32.c) with a 16x16 icon, which we copy. The
 * mouse over an icon goes to its window as the icon's callback message
 * (wParam: the icon's id, lParam: the mouse message). An icon whose window
 * is gone is dropped when the mouse finds it and at each minute. When the
 * shell starts, "TaskbarCreated" tells the programs that were running to
 * add their icons again. */
#define MAX_TRAY 32
#define TRAY_SLOT 18            /* a 16x16 icon and the room between two */
#define TRAY_SIG 0x34753423     /* SHELL32's signature in the WM_COPYDATA */
struct tray_msg { DWORD sig, msg; NOTIFYICONDATAA nid; };
static struct tray { HWND w; UINT id, cbmsg; HICON icon; char tip[64]; } tray[MAX_TRAY];
static int ntray;               /* icons, shown or not (no picture yet) */
static int tray_w;              /* the icons' part of the clock's box */
static UINT taskbar_created_msg;

/* the pointer rests on: an icon (its index), the clock or the battery */
#define HOT_NONE  (-1)
#define HOT_CLOCK 1000
#define HOT_POWER 1001
static int hot = HOT_NONE;
static HWND tipwnd;
static char tiptext[128];
static void tip_hide(void);
static void tip_show(void);

static int tray_find(HWND w, UINT id)
{
    for (int i = 0; i < ntray; i++)
        if (tray[i].w == w && tray[i].id == id) return i;
    return -1;
}

static int tray_shown(void)
{
    int n = 0;
    for (int i = 0; i < ntray; i++) n += tray[i].icon != NULL;
    return n;
}

/* the icon drawn at place k from the left (the newest first) */
static int tray_at_place(int k)
{
    for (int i = ntray - 1; i >= 0; i--)
        if (tray[i].icon && !k--) return i;
    return -1;
}

static void tray_remove(int i)
{
    if (tray[i].icon) DestroyIcon(tray[i].icon);
    for (; i < ntray - 1; i++) tray[i] = tray[i + 1];
    ntray--;
    if (hot >= 0 && hot < MAX_TRAY) {   /* the indexes moved */
        hot = HOT_NONE;
        tip_hide();
    }
}

/* the icons changed: the whole bar when the box's width changed (the task
 * buttons get another width), else only the box */
static void tray_changed(int width)
{
    RECT r;
    GetClientRect(bar, &r);
    if (width) bar_metrics_ok = 0;
    else r.left = r.right - clock_w - 2;
    InvalidateRect(bar, &r, FALSE);
}

static BOOL tray_cmd(DWORD msg, const NOTIFYICONDATAA *n)
{
    if (msg > NIM_DELETE) return FALSE;
    int i = tray_find(n->hWnd, n->uID), was = tray_shown();
    if (msg == NIM_ADD) {
        if (i >= 0 || ntray >= MAX_TRAY || !IsWindow(n->hWnd)) return FALSE;
        i = ntray++;
        memset(&tray[i], 0, sizeof tray[i]);
        tray[i].w = n->hWnd;
        tray[i].id = n->uID;
    } else if (i < 0) {
        return FALSE;
    }
    if (msg == NIM_DELETE) {
        tray_remove(i);
    } else {
        if (n->uFlags & NIF_MESSAGE) tray[i].cbmsg = n->uCallbackMessage;
        if (n->uFlags & NIF_ICON) {
            if (tray[i].icon) DestroyIcon(tray[i].icon);
            tray[i].icon = n->hIcon ? CopyIcon(n->hIcon) : NULL;
        }
        if (n->uFlags & NIF_TIP) {
            scpy(tray[i].tip, n->szTip, sizeof tray[i].tip);
            if (hot == i && tipwnd && IsWindowVisible(tipwnd)) tip_show();   /* the new text at once */
        }
    }
    tray_changed(tray_shown() != was);
    return TRUE;
}

/* the mouse over icon i: its window hears of it, if it still exists */
static void tray_notify(int i, UINT m)
{
    if (!IsWindow(tray[i].w)) {
        tray_remove(i);
        tray_changed(1);
        return;
    }
    /* posted: the program's window may belong to a hung program, and
     * the message's numbers need nothing from our address space */
    if (tray[i].cbmsg && !PostMessageA(tray[i].w, tray[i].cbmsg, tray[i].id, m)) {
        tray_remove(i);
        tray_changed(1);
    }
}

/* at each minute: the icons of windows that ended without NIM_DELETE */
static void tray_sweep(void)
{
    int gone = 0;
    for (int i = ntray - 1; i >= 0; i--)
        if (!IsWindow(tray[i].w)) { tray_remove(i); gone = 1; }
    if (gone) tray_changed(1);
}

/* "85%" */
static void pct_text(int pc, char *t)
{
    int n = 0;
    if (pc >= 100) t[n++] = '1';
    if (pc >= 10) t[n++] = (char)('0' + pc / 10 % 10);
    t[n++] = (char)('0' + pc % 10);
    t[n++] = '%';
    t[n] = 0;
}

static int is_task(HWND w)
{
    if (w == desk || w == bar || w == runwnd) return 0;
    if (!IsWindowVisible(w)) return 0;
    LONG ex = GetWindowLongA(w, GWL_EXSTYLE);
    if (ex & WS_EX_APPWINDOW) return 1;
    return !(ex & WS_EX_TOOLWINDOW) && !GetWindow(w, GW_OWNER);
}

/* a window USER32 named in a shell hook message. USER32 has checked that it
 * gets a button; what the program did to it since comes in later messages */
static void task_add(HWND w)
{
    if (w == desk || w == bar || w == runwnd || !IsWindow(w)) return;
    for (int i = 0; i < ntasks; i++) if (tasks[i] == w) return;
    if (ntasks < MAX_TASKS) tasks[ntasks++] = w;
}

static void task_remove(HWND w)
{
    for (int i = 0; i < ntasks; i++)
        if (tasks[i] == w) {
            for (; i < ntasks - 1; i++) tasks[i] = tasks[i + 1];
            ntasks--;
            return;
        }
}

/* ---- icons (shell.rc, pictures in icons/) ------------------------------ */

static HICON res_icon(int id, int size)
{
    return LoadImageA(inst, MAKEINTRESOURCEA(id), IMAGE_ICON, size, size, LR_SHARED);
}

/* a task button's 16x16 icon: what the window or its class has, asked
 * once per window (WM_GETICON goes to the program's thread) and again
 * when the program says the button changed (HSHELL_REDRAW) */
static struct { HWND w; HICON i; } ticons[MAX_TASKS];

static HICON task_icon(HWND w)
{
    int slot = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (ticons[i].w == w)
            return ticons[i].i;
        if (slot < 0 && (!ticons[i].w || !IsWindow(ticons[i].w)))
            slot = i;
    }
    DWORD_PTR r = 0;
    HICON h = NULL;
    /* one question to the program's thread: ICON_SMALL2 is the small icon,
     * else the big one, else the class's (DefWindowProc) */
    if (SendMessageTimeoutA(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 200, &r) && r)
        h = (HICON)r;
    if (!h) h = (HICON)GetClassLongA(w, GCL_HICONSM);
    if (!h) h = (HICON)GetClassLongA(w, GCL_HICON);
    if (!h) h = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    if (slot >= 0) {
        ticons[slot].w = w;
        ticons[slot].i = h;
    }
    return h;
}

static void task_icon_forget(HWND w)
{
    for (int i = 0; i < MAX_TASKS; i++)
        if (ticons[i].w == w) ticons[i].w = NULL;
}

static HWND scan[MAX_TASKS];
static int nscan;

static BOOL CALLBACK enum_proc(HWND w, LPARAM lp)
{
    (void)lp;
    if (nscan < MAX_TASKS && is_task(w)) scan[nscan++] = w;
    return TRUE;
}

/* Polling mode: keeps the existing order, appends new windows at the end.
 * Returns nonzero when the bar must be repainted. */
static int poll_tasks(void)
{
    static DWORD titles;     /* cheap checksum over all titles */
    nscan = 0;
    EnumWindows(enum_proc, 0);
    int changed = 0;
    for (int i = 0; i < ntasks; i++) {
        int found = 0;
        for (int j = 0; j < nscan; j++) if (scan[j] == tasks[i]) found = 1;
        if (!found) { task_remove(tasks[i]); i--; changed = 1; }
    }
    for (int j = nscan - 1; j >= 0; j--) {      /* EnumWindows is top first */
        int found = 0;
        for (int i = 0; i < ntasks; i++) if (scan[j] == tasks[i]) found = 1;
        if (!found && ntasks < MAX_TASKS) { tasks[ntasks++] = scan[j]; changed = 1; }
    }
    DWORD sum = 0;
    char t[80];
    for (int i = 0; i < ntasks; i++) {
        int n = GetWindowTextA(tasks[i], t, sizeof t);
        for (int k = 0; k < n; k++) sum = sum * 31 + (unsigned char)t[k];
        sum += IsIconic(tasks[i]);
    }
    HWND fg = GetForegroundWindow();
    if (fg != bar && fg != active) { active = fg; changed = 1; }
    if (sum != titles) { titles = sum; changed = 1; }
    return changed;
}

/* The clock's text: the time in the user's format (GetTimeFormatA
 * without seconds: "22:58" in Russian, "10:58 PM" in English), else HH:MM */
static int clock_text(const SYSTEMTIME *st, char *c, int n)
{
    int k = GetTimeFormatA(LOCALE_USER_DEFAULT, TIME_NOSECONDS, st, NULL, c, n);
    if (k > 1) return k - 1;
    if (n < 6) return 0;
    c[0] = (char)('0' + st->wHour / 10); c[1] = (char)('0' + st->wHour % 10); c[2] = ':';
    c[3] = (char)('0' + st->wMinute / 10); c[4] = (char)('0' + st->wMinute % 10); c[5] = 0;
    return 5;
}

/* The fixed part of the layout: the widths of the Start button, the clock
 * and the keyboard layout indicator. Measured once (bar_metrics_ok) and
 * again when the language or a setting changes. */
static void bar_metrics(HDC dc)
{
    SIZE sz;
    HGDIOBJ old = SelectObject(dc, boldfont);
    GetTextExtentPoint32A(dc, start_label, slen(start_label), &sz);
    start_w = sz.cx + 28;
    SelectObject(dc, font);
    /* wide enough for any time: a morning, an evening and a 2-digit hour */
    clock_w = 0;
    for (int k = 0; k < 2; k++) {
        SYSTEMTIME st;
        memset(&st, 0, sizeof st);
        st.wYear = 2000; st.wMonth = 1; st.wDay = 1;
        st.wHour = k ? 22 : 10;
        st.wMinute = 58;
        char c[32];
        int n = clock_text(&st, c, sizeof c);
        GetTextExtentPoint32A(dc, c, n, &sz);
        if (sz.cx + 18 > clock_w) clock_w = sz.cx + 18;
    }
    /* the keyboard layout indicator (En/Ru) when there is more than one */
    lang_w = 0;
    if (GetKeyboardLayoutList(0, NULL) > 1) {
        GetTextExtentPoint32A(dc, "Ru", 2, &sz);
        lang_w = sz.cx + 10 > 23 ? sz.cx + 10 : 23;     /* text or a 16x16 flag */
        clock_w += lang_w;
    }
    int shown = tray_shown();
    tray_w = shown ? shown * TRAY_SLOT + 4 : 0;
    clock_w += tray_w;
    pow_w = 0;
    if (battery_shown()) {
        GetTextExtentPoint32A(dc, "100%", 4, &sz);
        pow_w = 16 + sz.cx + 6;
        clock_w += pow_w;
    }
    SelectObject(dc, old);
    task_x = 2 + start_w + 4;
    bar_metrics_ok = 1;
}

/* the task buttons share the room between the Start button and the clock */
static void bar_layout(void)
{
    int avail = scr_w - task_x - clock_w - 6;
    task_slot = ntasks ? avail / ntasks : avail;
    if (task_slot > 160) task_slot = 160;
    task_w = task_slot - 3;
}

/* Only what lies in the update rectangle is drawn: a task button that
 * appears or changes does not redraw the Start button and the clock, the
 * clock's minute does not redraw the buttons. */
static int touches(const RECT *clip, int x, int w)
{
    return x < clip->right && x + w > clip->left;
}

static void bar_paint(HDC dc, const RECT *clip)
{
    RECT rc;
    GetClientRect(bar, &rc);
    int w = rc.right, h = rc.bottom;
    if (!bar_metrics_ok) bar_metrics(dc);
    bar_layout();
    fill(dc, clip->left, 2, clip->right - clip->left, h - 2, COLOR_3DFACE);
    fill(dc, clip->left, 0, clip->right - clip->left, 1, COLOR_3DLIGHT);
    fill(dc, clip->left, 1, clip->right - clip->left, 1, COLOR_3DHILIGHT);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    HGDIOBJ old = SelectObject(dc, font);

    /* Start button with the system's logo */
    int y = 4, bh = h - 6;
    if (touches(clip, 2, start_w)) {
        edge3d(dc, 2, y, start_w, bh, start_down, 0);
        int d = start_down ? 1 : 0;
        DrawIconEx(dc, 5 + d, y + (bh - 16) / 2 + d, res_icon(IDI_START, 16), 16, 16, 0, NULL, DI_NORMAL);
        SelectObject(dc, boldfont);
        text(dc, start_label, 23 + d, y + d, start_w - 25, bh, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        SelectObject(dc, font);
    }

    /* Task buttons */
    for (int i = 0; i < ntasks; i++) {
        int x = task_x + i * task_slot;
        if (!touches(clip, x, task_w)) continue;
        int down = tasks[i] == active && !IsIconic(tasks[i]);
        if (down) {
            /* pressed task: dithered light face in Windows 98; plain here */
            fill(dc, x + 2, y + 2, task_w - 4, bh - 4, COLOR_3DHILIGHT);
        }
        edge3d(dc, x, y, task_w, bh, down, 0);
        char t[128];
        GetWindowTextA(tasks[i], t, sizeof t);
        DrawIconEx(dc, x + 4 + down, y + (bh - 16) / 2 + down, task_icon(tasks[i]), 16, 16, 0, NULL, DI_NORMAL);
        if (down) SelectObject(dc, boldfont);
        text(dc, t, x + 23 + down, y + down, task_w - 27, bh, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
        if (down) SelectObject(dc, font);
    }

    /* Clock */
    int cx = w - clock_w - 2;
    if (touches(clip, cx, clock_w)) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char c[32];
        clock_text(&st, c, sizeof c);
        edge3d(dc, cx, y, clock_w, bh, 1, 1);
        for (int k = 0, i; (i = tray_at_place(k)) >= 0; k++)
            DrawIconEx(dc, cx + 4 + k * TRAY_SLOT, y + (bh - 16) / 2, tray[i].icon, 16, 16, 0, NULL, DI_NORMAL);
        cx += tray_w;           /* then the layout, the battery and the time */
        text(dc, c, cx + lang_w + pow_w, y, clock_w - tray_w - lang_w - pow_w, bh, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        if (pow_w) {            /* the battery: an outline, its tip, the charge */
            int bx = cx + lang_w + 5, by = y + (bh - 8) / 2, pc = power.BatteryLifePercent;
            RECT o = { bx, by, bx + 12, by + 8 }, tip = { bx + 12, by + 2, bx + 14, by + 6 };
            HBRUSH k = CreateSolidBrush(GetSysColor(COLOR_BTNTEXT));
            FrameRect(dc, &o, k);
            FillRect(dc, &tip, k);
            DeleteObject(k);
            RECT f = { bx + 1, by + 1, bx + 1 + (10 * (pc > 100 ? 100 : pc) + 50) / 100, by + 7 };
            COLORREF col = power.BatteryFlag & 4 ? RGB(255, 0, 0) : power.BatteryFlag & 2 ? RGB(255, 255, 0) : RGB(0, 160, 0);
            HBRUSH b = CreateSolidBrush(col);
            if (f.right > f.left) FillRect(dc, &f, b);
            DeleteObject(b);
            char t[8];
            pct_text(pc, t);
            text(dc, t, bx + 16, y, pow_w - 16, bh, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        }
        int lang = LOWORD((DWORD)(UINT_PTR)GetKeyboardLayout(0)) & 0x3FF;
        if (lang_w && (lang == LANG_RUSSIAN || lang == LANG_ENGLISH)) {   /* the layout's flag */
            DrawIconEx(dc, cx + 5 + (lang_w - 5 - 16) / 2, y + (bh - 16) / 2,
                       res_icon(lang == LANG_RUSSIAN ? IDI_LANG_RU : IDI_LANG_EN, 16), 16, 16, 0, NULL, DI_NORMAL);
        } else if (lang_w) {
            RECT r = { cx + 5, y + 3, cx + lang_w, y + bh - 3 };
            HBRUSH b = CreateSolidBrush(RGB(0, 0, 128));
            FillRect(dc, &r, b);
            DeleteObject(b);
            SetTextColor(dc, RGB(255, 255, 255));
            text(dc, lang == LANG_RUSSIAN ? "Ru" : "En", r.left, y, r.right - r.left, bh, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        }
    }
    SelectObject(dc, old);
}

/* ---- tips over the notification area ----------------------------------
 * The pointer resting half a second on an icon shows the program's tip, on
 * the battery the charge, on the clock the date, as Windows 98 does. Moving
 * on to another of them changes the tip at once; leaving the bar or a
 * click hides it. A window of our own: no COMCTL32 for the shell. */

/* what lies under x on the bar: an icon (its index), the battery, the clock */
static int hot_at(int x)
{
    RECT cr;
    GetClientRect(bar, &cr);
    int cx = cr.right - 2 - clock_w;
    if (!bar_metrics_ok || x < cx || x >= cr.right - 2) return HOT_NONE;
    if (x < cx + tray_w) {
        int k = x - cx - 4;
        return k >= 0 ? tray_at_place(k / TRAY_SLOT) : HOT_NONE;
    }
    int b = cx + tray_w + lang_w;
    if (x < b) return HOT_NONE;         /* the keyboard layout */
    if (pow_w && x < b + pow_w) return HOT_POWER;
    return HOT_CLOCK;
}

static int tip_text(char *b, int n)
{
    b[0] = 0;
    if (hot >= 0 && hot < ntray) {
        scpy(b, tray[hot].tip, n);
    } else if (hot == HOT_CLOCK) {
        if (GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, NULL, NULL, b, n) <= 0) b[0] = 0;
    } else if (hot == HOT_POWER && battery_shown()) {
        char pc[8];
        pct_text(power.BatteryLifePercent, pc);
        fmt1(b, n, power.ACLineStatus == 1 ? str(IDS_BATTERY_AC, "%s, on AC power") : str(IDS_BATTERY_LEFT, "%s remaining"), pc);
    }
    return b[0] != 0;
}

static void tip_hide(void)
{
    if (bar) KillTimer(bar, TIMER_TIP);
    if (tipwnd && IsWindowVisible(tipwnd)) ShowWindow(tipwnd, SW_HIDE);
}

static void tip_show(void)
{
    if (!tip_text(tiptext, sizeof tiptext)) { tip_hide(); return; }
    if (!tipwnd)
        tipwnd = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, "W98RWTip", "", WS_POPUP, 0, 0, 1, 1, NULL, NULL, inst, NULL);
    if (!tipwnd) return;
    SetWindowTextA(tipwnd, tiptext);
    HDC dc = GetDC(tipwnd);
    HGDIOBJ o = SelectObject(dc, font);
    RECT r = { 0, 0, 0, 0 };
    DrawTextA(dc, tiptext, -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, o);
    ReleaseDC(tipwnd, dc);
    int w = r.right + 8, h = r.bottom + 4;
    POINT pt;
    RECT br;
    GetCursorPos(&pt);
    GetWindowRect(bar, &br);
    int x = pt.x;
    if (x + w > scr_w) x = scr_w - w;
    if (x < 0) x = 0;
    SetWindowPos(tipwnd, HWND_TOPMOST, x, br.top - h - 2, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(tipwnd, NULL, FALSE);
}

static LRESULT CALLBACK tip_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        GetClientRect(w, &r);
        FillRect(dc, &r, GetSysColorBrush(COLOR_INFOBK));
        FrameRect(dc, &r, GetSysColorBrush(COLOR_WINDOWFRAME));
        HGDIOBJ o = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(COLOR_INFOTEXT));
        text(dc, tiptext, 4, 0, r.right - 4, r.bottom, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        SelectObject(dc, o);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProcA(w, m, wp, lp);
}

/* the pointer moved over the bar at x */
static void bar_hover(int x)
{
    int h = hot_at(x);
    if (h != hot) {
        int shown = tipwnd && IsWindowVisible(tipwnd);
        hot = h;
        if (h == HOT_NONE) tip_hide();
        else if (shown) tip_show();
        else SetTimer(bar, TIMER_TIP, 500, NULL);
    }
    TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, bar, 0 };
    TrackMouseEvent(&t);
}

/* the task buttons need painting: all of them, or from button i on */
static void tasks_changed(int from)
{
    RECT r;
    GetClientRect(bar, &r);
    r.left = task_x + (from > 0 ? from * task_slot : 0);
    r.right -= clock_w + 2;
    if (!bar_metrics_ok) r.left = 0;
    InvalidateRect(bar, &r, FALSE);
}

/* one task button */
static void task_changed(HWND t)
{
    for (int i = 0; i < ntasks; i++)
        if (tasks[i] == t) {
            RECT r;
            GetClientRect(bar, &r);
            r.left = task_x + i * task_slot;
            r.right = r.left + task_slot;
            InvalidateRect(bar, &r, FALSE);
        }
}

static void clock_arm(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    UINT ms = (60 - st.wSecond) * 1000 - st.wMilliseconds;
    SetTimer(bar, TIMER_CLOCK, ms ? ms : 1000, NULL);
}

static void open_start(void)
{
    if (start_down) return;
    RECT sr = { 0, 0, 2 + start_w + 2, BAR_H };
    start_down = 1;
    InvalidateRect(bar, &sr, FALSE);
    UpdateWindow(bar);
    /* first to the front: a full-screen program behind gives the display
     * back as it loses it; the WM_DISPLAYCHANGE that brings the bar back
     * to the desktop's bottom is taken before the bar's place is read */
    SetForegroundWindow(bar);
    MSG dm;
    while (PeekMessageA(&dm, NULL, WM_DISPLAYCHANGE, WM_DISPLAYCHANGE, PM_REMOVE))
        DispatchMessageA(&dm);
    RECT r;
    GetWindowRect(bar, &r);
    HMENU fresh = start_build();       /* with what installers added meanwhile */
    if (fresh && GetMenuItemCount(fresh) > 0) {
        if (startmenu) DestroyMenu(startmenu);
        startmenu = fresh;
    } else if (fresh) {
        DestroyMenu(fresh);
    }
    int id = TrackPopupMenu(startmenu, TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_LEFTBUTTON,
                            r.left + 2, r.top + 2, 0, bar, NULL);
    PostMessageA(bar, WM_NULL, 0, 0);
    start_down = 0;
    InvalidateRect(bar, &sr, FALSE);
    UpdateWindow(bar);
    if (id >= IDM_FIRST && id < IDM_FIRST + ncmds) launch(cmds[id - IDM_FIRST]);
}

static void task_click(int i)
{
    HWND w = tasks[i];
    if (w == active && !IsIconic(w)) {
        ShowWindow(w, SW_MINIMIZE);
        active = NULL;
    } else {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        active = w;
    }
    tasks_changed(0);
}

/* ---- SHELL /T: self test for CI ---------------------------------------- */
/* Driven by a timer: a top-level window must get a task button through the
 * shell hook (or polling) and lose it when destroyed, SC_TASKLIST and a
 * real Ctrl+Esc (typed by scripts/qemu-input.py after "SHELL: input
 * ctrlesc") must open the Start menu and EndMenu close it, and the work
 * area must leave room for the bar, a folder of the Start Menu folder must
 * show in Programs. The strings must come from our
 * resources in the user's language, DOSPRMPT.DLL's from its own (the
 * checks compare with LoadStringA, so they pass in any language). Prints SHELL: PASS or SHELL: FAIL n to
 * the QEMU debug console (port E9h) and quits. */

static int testmode, test_step;
static HWND test_wnd;

static void debugcon(const char *s)
{
    for (; *s; s++) __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void test_end(int n, const char *what)
{
    if (n) {
        char b[] = "SHELL: FAIL 00: ", *p = b + 12;
        if (n >= 10) *p++ = (char)('0' + n / 10);
        *p++ = (char)('0' + n % 10);
        *p++ = ':'; *p++ = ' '; *p = 0;
        debugcon(b);
        debugcon(what);
        debugcon("\r\n");
    } else {
        debugcon("SHELL: PASS\r\n");
    }
    KillTimer(bar, TIMER_TEST);
    if (test_wnd) DestroyWindow(test_wnd);
    PostQuitMessage(n);
}

static int has_task(HWND w)
{
    if (!shellhook_msg) poll_tasks();
    for (int i = 0; i < ntasks; i++) if (tasks[i] == w) return 1;
    return 0;
}

/* a submenu named name somewhere in m */
static HMENU find_sub(HMENU m, const char *name, int depth)
{
    char t[128];
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n && depth < 4; i++) {
        HMENU sub = GetSubMenu(m, i);
        if (!sub) continue;
        if (GetMenuStringA(m, (UINT)i, t, sizeof t, MF_BYPOSITION) && sieq(t, name)) return sub;
        HMENU r = find_sub(sub, name, depth + 1);
        if (r) return r;
    }
    return NULL;
}

/* a folder with a PIF in the Start Menu's Programs folder shows in
 * Programs as a submenu with "Test" in it */
static int test_start_folder(void)
{
    char dir[MAX_PATH], file[MAX_PATH], t[64];
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
        sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
    if (!special || !special(NULL, dir, CSIDL_PROGRAMS, TRUE)) return 0;
    scat(dir, "\\W98RW Shell Test", sizeof dir);
    CreateDirectoryA(dir, NULL);
    scpy(file, dir, sizeof file);
    scat(file, "\\Test.pif", sizeof file);
    HANDLE h = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    HMENU m = start_build();
    HMENU sub = m ? find_sub(m, "W98RW Shell Test", 0) : NULL;
    int ok = sub && GetMenuItemCount(sub) == 1 && GetMenuStringA(sub, 0, t, sizeof t, MF_BYPOSITION) && sieq(t, "Test");
    if (m) DestroyMenu(m);
    DeleteFileA(file);
    RemoveDirectoryA(dir);
    if (startmenu) DestroyMenu(startmenu);
    startmenu = start_build();          /* the old one's commands were replaced */
    return ok;
}

/* the desktop's item for the file path, or -1 */
static int desk_find(const char *path)
{
    for (int i = nini; i < nicons; i++)
        if (sieq(icon_cmd[i], path)) return i;
    return -1;
}

static int place_of(int i) { return icon_pos[i].y << 16 | icon_pos[i].x; }

static int test_file(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return h != INVALID_HANDLE_VALUE;
}

/* What is in the Desktop folders shows after SHELL.INI's items: a PIF as
 * "W98RW Desk", a folder, a file of all users. The items that stay keep
 * their places, a new one takes the first free one; a hidden file does not
 * show. desk_watch alone (the timer's work) sees each change. */
static int test_desk_folder(void)       /* 0 or the step that failed */
{
    static char pif[MAX_PATH], dir[MAX_PATH], all[MAX_PATH], hid[MAX_PATH];
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
        sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
    if (!special || !special(NULL, pif, CSIDL_DESKTOPDIRECTORY, TRUE) ||
        !special(NULL, all, CSIDL_COMMON_DESKTOPDIRECTORY, TRUE)) return 9;
    scpy(dir, pif, sizeof dir);
    scpy(hid, pif, sizeof hid);
    scat(pif, "\\W98RW Desk.pif", sizeof pif);
    scat(dir, "\\W98RW Dir", sizeof dir);
    scat(hid, "\\W98RW Hidden.txt", sizeof hid);
    scat(all, "\\W98RW All.txt", sizeof all);
    desk_watch();
    int was = nicons, bad = 0;          /* the first step that failed */
#define STEP(n, ok) do { if (!(ok) && !bad) bad = n; } while (0)
    STEP(1, test_file(pif));
    desk_watch();
    int i = desk_find(pif), at = i >= 0 ? place_of(i) : -1;
    STEP(2, nicons == was + 1 && i >= 0 && sieq(icon_name[i], "W98RW Desk"));
    STEP(3, CreateDirectoryA(dir, NULL) && test_file(hid) && SetFileAttributesA(hid, FILE_ATTRIBUTE_HIDDEN));
    desk_watch();
    i = desk_find(pif);
    int d = desk_find(dir);             /* before the file in the list, after it on the screen */
    STEP(4, nicons == was + 2);
    STEP(5, d >= 0 && d < i && place_of(i) == at && place_of(d) != at);
    DeleteFileA(pif);
    STEP(6, test_file(all));
    desk_watch();
    i = desk_find(all);
    STEP(7, nicons == was + 2 && i >= 0 && place_of(i) == at && sieq(icon_name[i], "W98RW All.txt"));
    DeleteFileA(all);
    SetFileAttributesA(hid, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(hid);
    RemoveDirectoryA(dir);
    desk_watch();
    STEP(8, nicons == was);
#undef STEP
    return bad;
}

/* the button goes down on item i, the mouse moves to where the item lies
 * at x, y; the button is still down */
static void test_drag(int i, int x, int y)
{
    int cx = icon_pos[i].x + ICON_W / 2, cy = icon_pos[i].y + 18;
    SendMessageA(desk, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
    SendMessageA(desk, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((cx + x + ICON_W / 2) / 2, cy));
    SendMessageA(desk, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + ICON_W / 2, y + 18));
}

static void test_drop(int x, int y) { SendMessageA(desk, WM_LBUTTONUP, 0, MAKELPARAM(x + ICON_W / 2, y + 18)); }

/* A desktop item is dragged, the drag of it given up, its place read again
 * as after a restart and on a smaller screen, renamed, dropped on a folder;
 * the folder is deleted with it; an entry of SHELL.INI is written and
 * deleted. 0 or the step that failed */
static int test_desk_items(void)
{
    static char file[MAX_PATH], dir[MAX_PATH], renamed[MAX_PATH], moved[MAX_PATH], t[64];
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
        sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
    if (!special || !special(NULL, dir, CSIDL_DESKTOPDIRECTORY, TRUE)) return 9;
    scpy(file, dir, sizeof file);
    scpy(renamed, dir, sizeof renamed);
    scat(file, "\\W98RW Item.pif", sizeof file);
    scat(renamed, "\\W98RW Name.pif", sizeof renamed);
    scat(dir, "\\W98RW Dir", sizeof dir);
    scpy(moved, dir, sizeof moved);
    scat(moved, "\\W98RW Name.pif", sizeof moved);
    if (!test_file(file) || !CreateDirectoryA(dir, NULL)) return 9;
    desk_folder();
    int i = desk_find(file), was = nicons, bad = 0;
    if (i < 0) return 9;
    int x = scr_w - 2 * ICON_W + 7, y = scr_h / 2 + 5;      /* no place of the grid */
    POINT p;
#define STEP(n, ok) do { if (!(ok) && !bad) bad = n; } while (0)
    test_drag(i, x, y);
    STEP(1, drag_on && press_i == i && GetCapture() == desk);
    test_drop(x, y);
    STEP(1, !drag_on && press_i < 0 && GetCapture() != desk && icon_sel == i);
    STEP(1, icon_pos[i].x == x && icon_pos[i].y == y && place_read(file, &p) && p.x == x && p.y == y);
    test_drag(i, x - 90, y);
    SendMessageA(desk, WM_KEYDOWN, VK_ESCAPE, 0);
    test_drop(x - 90, y);
    STEP(2, press_i < 0 && icon_pos[i].x == x && icon_pos[i].y == y);
    for (int k = 0; k < nicons; k++) {                      /* as a new desktop reads them */
        p = icon_pos[k];
        icon_pos[k].x = icon_pos[k].y = 0;
        icon_kept[k] = (char)place_read(icon_cmd[k], &icon_home[k]);
        STEP(3, icon_kept[k] && icon_home[k].x == p.x && icon_home[k].y == p.y);
    }
    int w = scr_w;
    scr_w = x + ICON_W / 2;
    icons_layout();
    STEP(4, icon_pos[i].x + ICON_W <= scr_w);
    scr_w = w;
    icons_layout();
    STEP(4, icon_pos[i].x == x && icon_pos[i].y == y);
    name_begin(i, icon_name[i]);
    STEP(5, name_edit && GetWindowTextA(name_edit, t, sizeof t) && sieq(t, "W98RW Item"));
    SetWindowTextA(name_edit, " W98RW Name. ");
    SendMessageA(desk, WM_NAME_END, 1, (LPARAM)name_edit);
    i = desk_find(renamed);
    STEP(5, !name_edit && nicons == was && i >= 0 && has_file(renamed) && !has_file(file));
    STEP(5, i >= 0 && icon_sel == i && icon_pos[i].x == x && icon_pos[i].y == y && !place_read(file, &p));
    int d = desk_find(dir);
    if (i >= 0 && d >= 0) {
        p = icon_pos[d];
        test_drag(i, p.x, p.y);
        STEP(6, drag_over == d);
        test_drop(p.x, p.y);
    }
    STEP(6, has_file(moved) && desk_find(renamed) < 0 && nicons == was - 1);
    STEP(7, file_delete(dir) && !has_file(dir));
    DeleteFileA(file);
    DeleteFileA(renamed);
    desk_folder();
    STEP(7, nicons == was - 2 && !place_read(renamed, &p));
    scpy(file, exedir, sizeof file);
    scat(file, "SHELL.INI", sizeof file);
    if (ini_section("Desktop") > 0) {
        scpy(moved, lines[ini_section("Desktop") - 1] + 1, sizeof moved);
        moved[slen(moved) - 1] = 0;
        STEP(8, ini_item_write("W98RW Test", "@run") && GetPrivateProfileStringA(moved, "W98RW Test", "", t, sizeof t, file) && sieq(t, "@run"));
        STEP(8, ini_item_write("W98RW Test", NULL) && !GetPrivateProfileStringA(moved, "W98RW Test", "", t, sizeof t, file));
    }
#undef STEP
    return bad;
}

/* The Program Manager's DDE server (SHELL32's ShellDDEInit, started by
 * main): a client as a setup program is one makes a group with two items,
 * which show in the Start menu's Programs; the groups and the group's
 * items are asked for; a command nobody knows and an item for a program
 * that is not there are refused; the item and the group are deleted; a
 * 16-bit program (W16APP) makes a group by messages. 0, or the failure:
 * 40 to 45. */
static HDDEDATA CALLBACK dde_test_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    (void)type; (void)fmt; (void)c; (void)h1; (void)h2; (void)d; (void)d1; (void)d2;
    return 0;
}

static int has_text(const char *s, const char *what)
{
    int n = lstrlenA(what);
    for (; *s; s++)
        if (!memcmp_(s, what, n)) return 1;
    return 0;
}

static int dde_test_request(DWORD id, HCONV c, const char *item, char *out, int max)
{
    HSZ h = DdeCreateStringHandleA(id, item, CP_WINANSI);
    HDDEDATA d = DdeClientTransaction(NULL, 0, c, h, CF_TEXT, XTYP_REQUEST, 5000, NULL);
    DWORD n = d ? DdeGetData(d, (LPBYTE)out, (DWORD)max - 1, 0) : 0;
    out[n] = 0;
    if (d) DdeFreeDataHandle(d);
    DdeFreeStringHandle(id, h);
    return d != 0;
}

static int test_dde(void)
{
    static char make[] = "[CreateGroup(W98RW DDE Test)][AddItem(guitest readme.txt,\"Note, Pad\")]"
                         "[ShowGroup(W98RW DDE Test,1)][AddItem(SHELL.EXE)]";
    static char bad[] = "[NoSuchCommand(1)]";
    static char missing[] = "[AddItem(W98NONE.EXE)]";
    static char del[] = "[DeleteItem(SHELL)]";
    static char delgroup[] = "[DeleteGroup(W98RW DDE Test)]";
    static char text[2048];
    char dir[MAX_PATH], file[MAX_PATH], t[64];
    DWORD id = 0, res = 0;
    int fail = 0;
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
        sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
    if (!special || !special(NULL, dir, CSIDL_PROGRAMS, TRUE)) return 40;
    scat(dir, "\\W98RW DDE Test", sizeof dir);
    if (DdeInitializeA(&id, dde_test_cb, APPCMD_CLIENTONLY, 0) != DMLERR_NO_ERROR) return 40;
    HSZ pm = DdeCreateStringHandleA(id, "PROGMAN", CP_WINANSI);
    HCONV c = DdeConnect(id, pm, pm, NULL);
    if (!c) fail = 40;
    /* the group and its two items: link files, and a submenu of Programs */
    if (!fail && (!DdeClientTransaction((LPBYTE)make, sizeof make, c, 0, 0, XTYP_EXECUTE, 5000, &res) ||
                  !(res & DDE_FACK)))
        fail = 41;
    if (!fail) {
        scpy(file, dir, sizeof file);
        scat(file, "\\Note, Pad.lnk", sizeof file);
        if (GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) fail = 41;
        scpy(file, dir, sizeof file);
        scat(file, "\\SHELL.lnk", sizeof file);
        if (GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) fail = 41;
        HMENU m = start_build();
        HMENU sub = m ? find_sub(m, "W98RW DDE Test", 0) : NULL;
        int seen = 0;
        for (int i = 0; sub && i < GetMenuItemCount(sub); i++)
            seen += GetMenuStringA(sub, (UINT)i, t, sizeof t, MF_BYPOSITION) && sieq(t, "Note, Pad");
        if (!sub || GetMenuItemCount(sub) != 2 || seen != 1) fail = 41;
        if (m) DestroyMenu(m);
    }
    /* what a program asks to see whether its group is there */
    if (!fail && (!dde_test_request(id, c, "Groups", text, sizeof text) || !has_text(text, "W98RW DDE Test\r\n")))
        fail = 42;
    if (!fail && (!dde_test_request(id, c, "W98RW DDE Test", text, sizeof text) ||
                  memcmp_(text, "\"W98RW DDE Test\",", 17) || !has_text(text, ",2,") ||
                  !has_text(text, "\"Note, Pad\",\"") || !has_text(text, " readme.txt\",")))
        fail = 42;
    if (!fail && dde_test_request(id, c, "W98RW No Such Group", text, sizeof text)) fail = 42;
    if (!fail && DdeClientTransaction((LPBYTE)bad, sizeof bad, c, 0, 0, XTYP_EXECUTE, 5000, &res)) fail = 43;
    if (!fail && DdeClientTransaction((LPBYTE)missing, sizeof missing, c, 0, 0, XTYP_EXECUTE, 5000, &res)) fail = 43;
    /* how commands are written, as Windows takes and refuses them */
    static const struct { const char *text; int ok; } forms[] = {
        { "", 0 }, { "CreateGroup", 0 }, { "[CreateGroup", 0 }, { "[CreateGroup]", 0 }, { "[CreateGroup()]", 0 },
        { "[sHOWgROUP(W98RW DDE Test,1)]", 1 }, { "[ShowGroup(W98RW DDE Test)]", 0 },
        { "[AddItem(guitest,a[b,c]d)]", 0 }, { "[AddItem(guitest,\"a[b,c]d\")]", 1 },
        { "  [  AddItem  (  guitest  ,  spaced  )  ]  ", 1 }, { "[AddItem(guitest,one)][AddItem(guitest,two)]", 1 },
        { "[FakeCommand(test)][DeleteGroup(W98RW DDE Test)]", 0 }, { "[DeleteItem(one.lnk)]", 0 },
        { "[DeleteItem(one)]", 1 }, { "[DeleteItem(one)]", 0 }, { "[ReplaceItem(two)]", 1 },
        { "[ExitProgman]", 1 }, { "[ExitProgman(1)]", 1 }, { "[Reload(W98RW DDE Test)]", 1 },
    };
    for (unsigned i = 0; !fail && i < sizeof forms / sizeof *forms; i++) {
        HDDEDATA r = DdeClientTransaction((LPBYTE)forms[i].text, (DWORD)lstrlenA(forms[i].text) + 1, c, 0, 0,
                                          XTYP_EXECUTE, 5000, &res);
        if ((r != 0) != forms[i].ok) {
            debugcon("SHELL: DDE command ");
            debugcon(forms[i].text);
            debugcon(forms[i].ok ? " was refused\r\n" : " was taken\r\n");
            fail = 43;
        }
    }
    if (!fail) {
        scpy(file, dir, sizeof file);
        scat(file, "\\a[b,c]d.lnk", sizeof file);
        if (GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) fail = 43;
        scpy(file, dir, sizeof file);
        scat(file, "\\spaced.lnk", sizeof file);
        if (GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) fail = 43;
        scpy(file, dir, sizeof file);
        scat(file, "\\two.lnk", sizeof file);
        if (GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES) fail = 43;
        scpy(file, dir, sizeof file);
        scat(file, "\\SHELL.lnk", sizeof file);
    }
    if (!fail && (!DdeClientTransaction((LPBYTE)del, sizeof del, c, 0, 0, XTYP_EXECUTE, 5000, &res) ||
                  GetFileAttributesA(file) != INVALID_FILE_ATTRIBUTES))
        fail = 44;
    if (c && (!DdeClientTransaction((LPBYTE)delgroup, sizeof delgroup, c, 0, 0, XTYP_EXECUTE, 5000, &res) ||
              GetFileAttributesA(dir) != INVALID_FILE_ATTRIBUTES) && !fail)
        fail = 44;
    /* a 16-bit program asks for its group with WM_DDE_* messages, as
     * 16-bit setup programs do */
    if (!fail) {
        static char cmd16[] = "W16APP.EXE progman";
        static char del16[] = "[DeleteGroup(W98RW Sixteen)]";
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        DWORD code = STILL_ACTIVE, t0 = GetTickCount();
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        if (!CreateProcessA(NULL, cmd16, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            fail = 45;
        } else {
            while (code == STILL_ACTIVE && GetTickCount() - t0 < 30000) {
                MSG m;
                MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 100, QS_ALLINPUT);
                while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
                GetExitCodeProcess(pi.hProcess, &code);
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            special(NULL, file, CSIDL_PROGRAMS, TRUE);
            scat(file, "\\W98RW Sixteen\\Sixteen Bits.lnk", sizeof file);
            if (code != 45 || GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) {
                debugcon("SHELL: the 16-bit DDE client ended with ");
                debugcon(code == 45 ? "45 and no link\r\n" : code == STILL_ACTIVE ? "no end\r\n" : "another code\r\n");
                fail = 45;
            }
            DdeClientTransaction((LPBYTE)del16, sizeof del16, c, 0, 0, XTYP_EXECUTE, 5000, &res);
        }
    }
    if (c) DdeDisconnect(c);
    DdeFreeStringHandle(id, pm);
    DdeUninitialize(id);
    if (startmenu) DestroyMenu(startmenu);
    startmenu = start_build();          /* the old one's commands were replaced */
    return fail;
}

/* The notification area (part of SHELL /T, before the rest): an icon
 * through SHELL32 as a program adds it (its own handle destroyed at once),
 * its room on the bar, the mouse to its window, its tip and a change of it,
 * the clock's tip, NIM_DELETE, the icon of a window that went away, and
 * TaskbarCreated to the programs' windows. Failures 20 to 29. */
#define TRAY_TEST_MSG (WM_APP + 7)
static HWND tray_twnd;
static UINT tray_last_m, tray_last_id, tray_created;
static int tray_test_step, tray_test_done;
static BOOL (WINAPI *tray_notify_fn)(DWORD, PNOTIFYICONDATAA);

static LRESULT CALLBACK tray_test_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == TRAY_TEST_MSG) { tray_last_id = (UINT)wp; tray_last_m = (UINT)lp; return 0; }
    if (taskbar_created_msg && m == taskbar_created_msg) { tray_created++; return 0; }
    return DefWindowProcA(w, m, wp, lp);
}

static BOOL tray_test_cmd(DWORD msg, UINT id, UINT flags, HICON icon, const char *tip)
{
    NOTIFYICONDATAA nd;
    memset(&nd, 0, sizeof nd);
    nd.cbSize = NOTIFYICONDATAA_V1_SIZE;
    nd.hWnd = tray_twnd;
    nd.uID = id;
    nd.uFlags = flags;
    nd.uCallbackMessage = TRAY_TEST_MSG;
    nd.hIcon = icon;
    if (tip) scpy(nd.szTip, tip, sizeof nd.szTip);
    return tray_notify_fn(msg, &nd);
}

/* the x of the middle of the icon at place k, of the clock */
static int tray_test_x(int k) { RECT r; GetClientRect(bar, &r); return r.right - 2 - clock_w + 4 + k * TRAY_SLOT + 8; }

static int tip_is(const char *want)
{
    char got[128];
    return tipwnd && IsWindowVisible(tipwnd) && GetWindowTextA(tipwnd, got, sizeof got) > 0 && !lstrcmpA(got, want);
}

static void tray_tick(void)
{
    char want[128];
    RECT r;
    switch (tray_test_step++) {
    case 0: {
        HMODULE sh = LoadLibraryA("SHELL32.DLL");
        tray_notify_fn = sh ? (BOOL (WINAPI *)(DWORD, PNOTIFYICONDATAA))(void *)GetProcAddress(sh, "Shell_NotifyIconA") : NULL;
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = tray_test_proc;
        wc.hInstance = inst;
        wc.lpszClassName = "W98RWTrayTest";
        RegisterClassA(&wc);
        tray_twnd = CreateWindowExA(0, "W98RWTrayTest", "Tray test", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        if (!tray_notify_fn || !tray_twnd) { test_end(20, "no Shell_NotifyIconA or no window"); return; }
        HICON ic = CopyIcon(res_icon(IDI_DOS, 32));
        if (!tray_test_cmd(NIM_ADD, 5, NIF_MESSAGE | NIF_ICON | NIF_TIP, ic, "W98RW tray test")) {
            test_end(20, "NIM_ADD failed");
            return;
        }
        DestroyIcon(ic);                /* the taskbar keeps a copy */
        if (tray_test_cmd(NIM_ADD, 5, NIF_ICON, ic, NULL)) { test_end(20, "NIM_ADD of the same icon twice"); return; }
        if (ntray != 1 || !tray[0].icon || tray[0].icon == ic || lstrcmpA(tray[0].tip, "W98RW tray test")) {
            test_end(21, "the icon is not kept");
            return;
        }
        UpdateWindow(bar);              /* measures the bar again */
        if (!bar_metrics_ok || tray_w != TRAY_SLOT + 4 || hot_at(tray_test_x(0)) != 0) {
            test_end(22, "no room for the icon on the bar");
            return;
        }
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0), 10));
        SendMessageA(bar, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(tray_test_x(0), 10));
        return;
    }
    case 1:
        if (tray_last_id != 5 || tray_last_m != WM_LBUTTONDOWN) { test_end(23, "the click did not reach the icon's window"); return; }
        /* the real pointer too: any window that changes makes USER32 look
         * where it is, and the bar would hear that the mouse left */
        POINT at = { tray_test_x(0), 10 };
        ClientToScreen(bar, &at);
        SetCursorPos(at.x, at.y);
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0) + 1, 10));   /* the click hid the tip: rest again */
        hot = HOT_NONE;
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0), 10));
        return;
    case 2:                             /* 300 ms later: no tip yet */
        return;
    case 3:                             /* 600 ms after the pointer came to rest */
        if (!tip_is("W98RW tray test")) { test_end(24, "no tip over the icon"); return; }
        if (!tray_test_cmd(NIM_MODIFY, 5, NIF_TIP, NULL, "Changed") || !tip_is("Changed")) {
            test_end(25, "NIM_MODIFY of the tip");
            return;
        }
        if (tray_test_cmd(NIM_MODIFY, 6, NIF_TIP, NULL, "None")) { test_end(25, "NIM_MODIFY of an icon that is not there"); return; }
        GetClientRect(bar, &r);
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(r.right - 8, 10));
        if (GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, NULL, NULL, want, sizeof want) <= 0 || !tip_is(want)) {
            test_end(26, "the clock's tip is not the date");
            return;
        }
        SendMessageA(bar, WM_MOUSELEAVE, 0, 0);
        if (tipwnd && IsWindowVisible(tipwnd)) { test_end(26, "the tip stays after the mouse left"); return; }
        /* a second icon goes and comes back as the program says */
        if (!tray_test_cmd(NIM_ADD, 6, NIF_ICON, res_icon(IDI_RUN, 16), NULL) || ntray != 2 ||
            !tray_test_cmd(NIM_DELETE, 6, 0, NULL, NULL) || ntray != 1 || tray_test_cmd(NIM_DELETE, 6, 0, NULL, NULL)) {
            test_end(27, "NIM_DELETE");
            return;
        }
        /* the window ends without NIM_DELETE: its icon goes at the minute */
        DestroyWindow(tray_twnd);
        tray_sweep();
        UpdateWindow(bar);
        if (ntray || tray_w) { test_end(28, "the icon of a window that went away stays"); return; }
        /* a shell that starts says so to the programs */
        tray_twnd = CreateWindowExA(0, "W98RWTrayTest", "Tray test", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        tray_created = 0;
        if (taskbar_created_msg != RegisterWindowMessageA("TaskbarCreated")) { test_end(29, "no TaskbarCreated message"); return; }
        SendNotifyMessageA(HWND_BROADCAST, taskbar_created_msg, 0, 0);
        return;
    default:
        if (tray_created != 1) { test_end(29, "TaskbarCreated did not reach the programs"); return; }
        DestroyWindow(tray_twnd);
        tray_twnd = NULL;
        tray_test_done = 1;
        return;
    }
}

static int desk_test_done;
static void desk_tick(void);

static int bar_behind;
static void bar_fullscreen_check(void);
#define W98RW_HSHELL_FULLSCREEN 0x7F01     /* USER32's (w32/user32/user.h) */
#define W98RW_HSHELL_WINDOWED 0x7F02

static void test_tick(void)
{
    RECT r;
    char want[128], got[128];
    if (!tray_test_done) {
        tray_tick();
        return;
    }
    if (!desk_test_done) {
        desk_tick();
        return;
    }
    switch (test_step++) {
    case 0:
        if (!startmenu || GetMenuItemCount(startmenu) < 1) { test_end(1, "empty Start menu"); return; }
        if (!test_start_folder()) { test_end(19, "the Start Menu folder is not in Programs"); return; }
        {
            int f = test_desk_folder();
            if (f) {
                static char m[] = "the Desktop folders on the desktop, step 0";
                m[sizeof m - 2] = (char)('0' + f);
                test_end(19, m);
                return;
            }
            f = test_desk_items();
            if (f) {
                static char m[] = "a desktop item dragged 1, given up 2, its place read 3, on a small screen 4, renamed 5, moved 6, deleted 7, in SHELL.INI 8: step 0";
                m[sizeof m - 2] = (char)('0' + f);
                test_end(39, m);
                return;
            }
            f = test_dde();
            if (f) { test_end(f, "DDE to PROGMAN: connect 40, group and items 41, requests 42, how commands are written 43, delete 44, a 16-bit program 45"); return; }
        }
        if (LoadStringA(inst, IDS_START, want, sizeof want) <= 0 ||
            LoadStringA(inst, IDS_SHELL_LAST, got, sizeof got) <= 0) {
            test_end(16, "no string resources");
            return;
        }
        if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &r, 0) && r.bottom != scr_h - BAR_H) {
            test_end(2, "work area not set");
            return;
        }
        test_wnd = CreateWindowExA(0, "W98RWTest", "Shell test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   40, 40, 300, 200, NULL, NULL, inst, NULL);
        if (!test_wnd) test_end(3, "cannot create a window");
        return;
    case 1:
        /* the button goes when the window is hidden and comes back with it;
         * a window with an owner has one only with WS_EX_APPWINDOW */
        static int hid;
        static HWND own;
        switch (hid++) {
        case 0:
            if (!has_task(test_wnd)) { test_end(4, "no task button for a new window"); return; }
            ShowWindow(test_wnd, SW_HIDE);
            test_step--;
            return;
        case 1:
            if (has_task(test_wnd)) { test_end(55, "task button left for a hidden window"); return; }
            ShowWindow(test_wnd, SW_SHOWNA);
            own = CreateWindowExA(0, "W98RWTest", "Owned", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  60, 60, 200, 100, test_wnd, NULL, inst, NULL);
            test_step--;
            return;
        case 2:
            if (!has_task(test_wnd)) { test_end(55, "no task button for a window shown again"); return; }
            if (has_task(own)) { test_end(56, "task button for a window with an owner"); return; }
            ShowWindow(own, SW_HIDE);
            SetWindowLongA(own, GWL_EXSTYLE, WS_EX_APPWINDOW);
            ShowWindow(own, SW_SHOW);
            test_step--;
            return;
        case 3:
            if (!has_task(own)) { test_end(56, "no task button with WS_EX_APPWINDOW"); return; }
            DestroyWindow(own);
            break;
        }
        PostMessageA(bar, WM_SYSCOMMAND, SC_TASKLIST, 0);   /* opens the menu; ticks go on inside it */
        return;
    case 2:
        if (!start_down) { test_end(5, "SC_TASKLIST did not open the Start menu"); return; }
        EndMenu();
        return;
    case 3: {
        /* Ctrl+Esc pressed for real: the test runner types it through the
         * QEMU monitor (scripts/qemu-input.py), USER32 turns it into
         * SC_TASKLIST for the shell hook window. Up to 20 s for the key. */
        static int tries;
        if (start_down) { EndMenu(); return; }
        if (!tries) debugcon("SHELL: input ctrlesc\n");
        if (++tries > 66) { test_end(50, "Ctrl+Esc did not open the Start menu"); return; }
        test_step--;
        return;
    }
    case 4:
        if (start_down) { test_end(6, "Start menu did not close"); return; }
        DestroyWindow(test_wnd);
        return;
    case 5:
        if (has_task(test_wnd)) { test_end(7, "task button left after DestroyWindow"); return; }
        test_wnd = NULL;
        launch("GUITEST.EXE /P");   /* a Win32 program: a process of its own */
        return;
    case 6: {
        /* its window gets a task button; a click on it activates the window
         * of the other process, WM_CLOSE ends it */
        static int tries;
        DWORD pid = 0;
        test_wnd = FindWindowA(NULL, "GUITEST child");
        if (!test_wnd || !has_task(test_wnd)) {
            if (++tries > 100) { test_end(13, "GUITEST.EXE /P: no window or no task button"); return; }
            test_step--;
            return;
        }
        static int phase, keys;
        if (!phase) {
            GetWindowThreadProcessId(test_wnd, &pid);
            if (pid == GetCurrentProcessId()) { test_end(13, "GUITEST.EXE /P runs in our process"); return; }
            for (int i = 0; i < ntasks; i++)
                if (tasks[i] == test_wnd && active != test_wnd)
                    task_click(i);
            if (GetForegroundWindow() != test_wnd) { test_end(14, "task button did not activate GUITEST.EXE"); return; }
            phase = 1;
            test_step--;
            return;
        }
        /* Ctrl+Esc while the other process's window is in front: the key
         * is the user's input to the shell, so the Start menu takes the
         * foreground (a full-screen game behind it loses it) */
        if (phase == 1) {
            if (!start_down) {
                if (!keys) debugcon("SHELL: input ctrlesc2\n");
                if (++keys > 66) { test_end(51, "Ctrl+Esc over another program did not open the Start menu"); return; }
                test_step--;
                return;
            }
            if (GetForegroundWindow() != bar) { test_end(52, "Ctrl+Esc over another program: the Start menu did not take the foreground"); return; }
            phase = 2;
            EndMenu();
            test_step--;
            return;
        }
        if (start_down) { test_step--; return; }
        /* the other program's window covers the screen: the bar goes
         * behind it, and comes back when the program ends (case 7) */
        SetWindowPos(test_wnd, NULL, 0, 0, scr_w, scr_h, SWP_NOZORDER);
        SetForegroundWindow(test_wnd);
        bar_fullscreen_check();
        if (!bar_behind) { test_end(53, "the bar did not go behind a full-screen window"); return; }
        PostMessageA(test_wnd, WM_CLOSE, 0, 0);
        return;
    }
    case 7: {
        static int tries;
        if (IsWindow(test_wnd)) {
            if (++tries > 100) { test_end(15, "GUITEST.EXE /P did not end on WM_CLOSE"); return; }
            test_step--;
            return;
        }
        if (has_task(test_wnd)) { test_end(15, "task button left after GUITEST.EXE ended"); return; }
        static int back;
        if (bar_behind || !(GetWindowLongA(bar, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            if (++back > 10) { test_end(54, "the bar stayed behind after the full-screen program ended"); return; }
            test_step--;
            return;
        }
        /* The user's last input was Ctrl+Esc and the shell has the
         * foreground. A program started by one that has ended since is
         * new and comes to the front all the same, as on Windows 98 */
        static int relaunch;
        if (!relaunch) {
            relaunch = 1;
            tries = 0;
            SetForegroundWindow(bar);
            launch("GUITEST.EXE /L");
            test_wnd = NULL;
            test_step--;
            return;
        }
        if (relaunch == 1) {
            test_wnd = FindWindowA(NULL, "GUITEST child");
            if (!test_wnd) {
                if (++tries > 100) { test_end(57, "GUITEST.EXE /L: no window"); return; }
                test_step--;
                return;
            }
            if (GetForegroundWindow() != test_wnd) { test_end(57, "a new program did not get the foreground"); return; }
            relaunch = 2;
            tries = 0;
            PostMessageA(test_wnd, WM_CLOSE, 0, 0);
            test_step--;
            return;
        }
        test_wnd = NULL;
        return;
    }
    case 8:
        /* a program whose image does not fit in memory and the swap file
         * (tests/bigimg.c, 1.75 GB of zeros): it ends at once, and the
         * shell says that memory is short */
        launch("BIGIMG.EXE");
        return;
    case 9: {
        static int tries;
        static char text[256];
        HWND box = FindWindowA(NULL, "BIGIMG.EXE");
        if (!box) {
            if (++tries > 100) { test_end(18, "BIGIMG.EXE: no box about the memory"); return; }
            test_step--;
            return;
        }
        /* the box's text is the IDS_NO_MEMORY string */
        HWND c = GetWindow(box, GW_CHILD);
        int seen = 0;
        for (; c && !seen; c = GetWindow(c, GW_HWNDNEXT))
            if (GetWindowTextA(c, text, sizeof text) > 0)
                for (int i = 0; text[i] && !seen; i++)
                    seen = text[i] == 'B' && !memcmp_(text + i, "BIGIMG.EXE", 10);
        PostMessageA(box, WM_COMMAND, IDOK, 0);
        if (!seen) { test_end(18, "BIGIMG.EXE: the box does not name the program"); return; }
        return;
    }
    case 10: {
        /* CreateProcessA: a missing program fails, a DOS program runs (text
         * mode and back) and its exit code arrives */
        static char none[] = "NOSUCH.EXE", dos[] = "XMSTEST.COM";
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        if (CreateProcessA(NULL, none, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ||
            GetLastError() != ERROR_FILE_NOT_FOUND) {
            test_end(8, "CreateProcessA of a missing program");
            return;
        }
        DWORD code = 1;
        if (!CreateProcessA(NULL, dos, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            test_end(9, "CreateProcessA XMSTEST.COM failed");
            return;
        }
        if (WaitForSingleObject(pi.hProcess, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(pi.hProcess, &code) || code != 0) {
            test_end(9, "XMSTEST.COM: no wait or exit code");
            return;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        launch("@dos");             /* the Start menu's MS-DOS Prompt */
        return;
    }
    case 11: {
        /* the DOS window has a task button; EXIT ends its VM and the window */
        static const BYTE exit_keys[] = { 0x12, 0x2D, 0x17, 0x14, 0x1C };   /* e x i t Enter */
        test_wnd = FindWindowA("W98RW_DosPrompt", NULL);
        if (!test_wnd) { test_end(10, "@dos opened no MS-DOS Prompt window"); return; }
        if (!has_task(test_wnd)) { test_end(11, "no task button for the MS-DOS Prompt"); return; }
        HMODULE dm = GetModuleHandleA("DOSPRMPT.DLL");
        if (!dm || LoadStringA(dm, IDS_DOS_TITLE, want, sizeof want) <= 0 ||
            !GetWindowTextA(test_wnd, got, sizeof got) || lstrcmpA(want, got)) {
            test_end(17, "MS-DOS Prompt title is not DOSPRMPT.DLL's string");
            return;
        }
        for (int i = 0; i < (int)sizeof exit_keys; i++)
            PostMessageA(test_wnd, WM_KEYDOWN, 0, 1 | (LPARAM)exit_keys[i] << 16);
        return;
    }
    default:
        if (!IsWindow(test_wnd)) {
            test_wnd = NULL;
            test_end(0, "");
        } else if (test_step > 11 + 100) {
            test_end(12, "MS-DOS Prompt did not end on EXIT");
        }
        return;
    }
}

/* The bar goes behind an active window that covers the whole screen (a
 * full-screen game) or belongs to one (the dialog of Blizzard's updater on
 * its black screen), as Windows 98's taskbar does, and comes back on top
 * when another window is active. Checked on activation, when USER32 says
 * that a window grew to the screen or left it, and with the clock. */
static void bar_fullscreen_check(void)
{
    HWND f = GetForegroundWindow();
    int cover = 0;
    RECT r;
    for (; !cover && f && f != bar && f != desk; f = GetWindow(f, GW_OWNER))
        cover = IsWindowVisible(f) && GetWindowRect(f, &r) && r.left <= 0 && r.top <= 0 && r.right >= GetSystemMetrics(SM_CXSCREEN) &&
                r.bottom >= GetSystemMetrics(SM_CYSCREEN);
    if (cover == bar_behind)
        return;
    bar_behind = cover;
    UINT sw = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    if (cover) {
        SetWindowPos(bar, HWND_NOTOPMOST, 0, 0, 0, 0, sw);
        SetWindowPos(bar, HWND_BOTTOM, 0, 0, 0, 0, sw);
    } else
        SetWindowPos(bar, HWND_TOPMOST, 0, 0, 0, 0, sw);
}

/* a left click on the bar at x: Start, the keyboard layout or a task */
static void bar_click(HWND w, int x)
{
    if (x < 2 + start_w) { open_start(); return; }
    RECT cr;
    GetClientRect(w, &cr);
    int lx = cr.right - 2 - clock_w + tray_w;
    if (lang_w && x >= lx && x < lx + lang_w) {
        ActivateKeyboardLayout((HKL)HKL_NEXT, 0);
        bar_metrics_ok = 0;
        InvalidateRect(w, NULL, FALSE);
        return;
    }
    if (x >= task_x && task_slot > 0) {
        int i = (x - task_x) / task_slot;
        if (i < ntasks && (x - task_x) % task_slot < task_w) task_click(i);
    }
}

static LRESULT CALLBACK bar_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (dosmode_msg && m == dosmode_msg) {
        /* MS-DOS mode: AUTOEXEC.BAT runs DOSMODE.BAT and starts us again */
        ExitWindowsEx(EWX_SHUTDOWN, 0);
        PostQuitMessage(0);
        return 1;
    }
    if (shellhook_msg && m == shellhook_msg) {
        HWND t = (HWND)lp;
        int n = ntasks, slot = task_slot;
        HWND was = active;
        switch (wp & 0x7fff) {
        case HSHELL_WINDOWCREATED: task_add(t); break;
        case HSHELL_WINDOWDESTROYED:
            task_icon_forget(t);
            task_remove(t);
            if (active == t) active = NULL;
            /* look at the foreground again once it is gone. A full-screen
             * game that ends may leave no window active, and an owned
             * dialog that comes up next is not told either */
            SetTimer(w, TIMER_FS, 200, NULL);
            SetTimer(w, TIMER_DESK, 1000, NULL);
            break;
        case HSHELL_WINDOWACTIVATED & 0x7fff: active = t; task_add(t); bar_fullscreen_check(); break;
        case W98RW_HSHELL_FULLSCREEN:
        case W98RW_HSHELL_WINDOWED: bar_fullscreen_check(); return 0;
        case HSHELL_REDRAW: task_icon_forget(t); task_changed(t); return 0;
        case HSHELL_LANGUAGE: bar_metrics_ok = 0; InvalidateRect(w, NULL, FALSE); return 0;
        default: return 0;
        }
        /* repaint what changed: every button when their number changed
         * their width or one went away, else the new one and the two that
         * swapped the pressed look */
        bar_layout();
        if (task_slot != slot || ntasks < n)
            tasks_changed(0);
        else {
            if (ntasks > n) tasks_changed(n);
            if (was != active) { task_changed(was); task_changed(active); }
        }
        return 0;
    }
    switch (m) {
    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT *)lp)->CtlType == ODT_MENU) {
            menu_icon_draw((DRAWITEMSTRUCT *)lp);
            return TRUE;
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        bar_paint(dc, &ps.rcPaint);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETTINGCHANGE:      /* the time format may be another one */
        bar_metrics_ok = 0;
        InvalidateRect(w, NULL, FALSE);
        break;
    case WM_POWERBROADCAST:     /* mains, battery, waking: the battery again */
        if (power_read()) {
            bar_metrics_ok = 0;
            InvalidateRect(w, NULL, FALSE);
        }
        return TRUE;
    case WM_DISPLAYCHANGE: {    /* another screen size: the desktop, the bar and the work area follow */
        scr_w = LOWORD(lp);
        scr_h = HIWORD(lp);
        if (scr_w <= 0 || scr_h <= 0) break;
        SetWindowPos(desk, HWND_BOTTOM, 0, 0, scr_w, scr_h, SWP_NOACTIVATE);
        SetWindowPos(w, NULL, 0, scr_h - BAR_H, scr_w, BAR_H, SWP_NOACTIVATE | SWP_NOZORDER);
        RECT work = { 0, 0, scr_w, scr_h - BAR_H };
        SystemParametersInfoA(SPI_SETWORKAREA, 0, &work, 0);
        bar_metrics_ok = 0;
        if (wp_loaded) wp_load();   /* another size or depth: the picture again */
        InvalidateRect(w, NULL, TRUE);
        InvalidateRect(desk, NULL, TRUE);
        if (press_i < 0 && !name_edit) icons_layout();
        bar_fullscreen_check();     /* a window can cover the smaller screen without a change of its own */
        break;
    }
    case WM_MOUSEACTIVATE:      /* clicking the bar leaves the active task active */
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: {
        int x = (short)LOWORD(lp);
        if (m == WM_MOUSEMOVE) bar_hover(x);
        else tip_hide();
        int h = hot_at(x);
        if (h >= 0 && h < MAX_TRAY) {       /* a notification icon: its program's */
            tray_notify(h, m);
            return 0;
        }
        if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
            bar_click(w, x);
            return 0;
        }
        break;
    }
    case WM_MOUSELEAVE:
        hot = HOT_NONE;
        tip_hide();
        return 0;
    case WM_COPYDATA: {         /* SHELL32's Shell_NotifyIcon */
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        const struct tray_msg *t = cd ? (const struct tray_msg *)cd->lpData : NULL;
        if (!t || cd->dwData != 1 || cd->cbData < 8 + NOTIFYICONDATAA_V1_SIZE || t->sig != TRAY_SIG) return FALSE;
        return tray_cmd(t->msg, &t->nid);
    }
    case WM_TIMER:
        if (wp == TIMER_CLOCK) {
            clock_arm();
            tray_sweep();
            bar_fullscreen_check();
            if (power_read()) {
                bar_metrics_ok = 0;
                InvalidateRect(w, NULL, FALSE);
            }
            RECT r;
            GetClientRect(w, &r);
            r.left = r.right - clock_w - 2;
            InvalidateRect(w, &r, FALSE);
        } else if (wp == TIMER_FS) {
            KillTimer(w, TIMER_FS);
            bar_fullscreen_check();
        } else if (wp == TIMER_DESK) {
            KillTimer(w, wp);
            desk_folder();
        } else if (wp == TIMER_WATCH) {
            desk_watch();
        } else if (wp == TIMER_TIP) {
            KillTimer(w, TIMER_TIP);
            tip_show();
        } else if (wp == TIMER_TEST) {
            static int busy;        /* a step that runs a message loop (DDE) is not run again inside it */
            if (!busy) {
                busy = 1;
                test_tick();
                busy = 0;
            }
        } else if (wp == TIMER_START) {
            starts_check();
        } else if (wp == TIMER_RUNONCE) {
            runonce_check();
        } else if (wp == TIMER_POLL && poll_tasks()) {
            tasks_changed(0);
        }
        return 0;
    case WM_SYSCOMMAND:         /* Ctrl+Esc: USER sends SC_TASKLIST to the shell */
        if ((wp & 0xfff0) == SC_TASKLIST) { open_start(); return 0; }
        break;
    case WM_COMMAND:
        if (LOWORD(wp) >= IDM_FIRST && LOWORD(wp) < IDM_FIRST + ncmds) launch(cmds[LOWORD(wp) - IDM_FIRST]);
        return 0;
    case WM_CLOSE:              /* Alt+F4 on the bar asks to shut down, as in 98 */
        launch("@exit");
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

/* ---- desktop ------------------------------------------------------------ */


static HICON icon_h[MAXICONS];

/* SHELL32's icon for a file: its type's, a program's own, a shortcut's */
static HICON file_icon(const char *path, UINT flags)
{
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    DWORD_PTR (WINAPI *info)(LPCSTR, DWORD, SHFILEINFOA *, UINT, UINT) =
        sh ? (DWORD_PTR (WINAPI *)(LPCSTR, DWORD, SHFILEINFOA *, UINT, UINT))(void *)GetProcAddress(sh, "SHGetFileInfoA") : NULL;
    SHFILEINFOA fi;
    memset(&fi, 0, sizeof fi);
    return info && info(path, 0, &fi, sizeof fi, SHGFI_ICON | flags) ? fi.hIcon : NULL;
}

/* A desktop item's icon: ours for our programs and the shell's commands,
 * the DOS prompt's for DOS programs, else the program's own (SHELL32's
 * ExtractIcon reads it from the EXE) or the generic program icon. */
static HICON item_icon(const char *cmd, int size, int menu)
{
    if (sieq(cmd, "@dos")) return res_icon(IDI_DOS, size);
    if (sieq(cmd, "@run")) return res_icon(IDI_RUN, size);
    if (sieq(cmd, "@exit") || sieq(cmd, "@standby")) return res_icon(IDI_SHUTDOWN, size);
    int cl = slen(cmd);
    if (cl > 4 && cmd[1] == ':' && (sieq(cmd + cl - 4, ".LNK") || sieq(cmd + cl - 4, ".URL") ||
                                    sieq(cmd + cl - 4, ".TXT") || sieq(cmd + cl - 4, ".RTF") ||
                                    sieq(cmd + cl - 4, ".HLP") || sieq(cmd + cl - 4, ".DOC"))) {
        /* a shortcut or a document of the Start Menu folder: SHELL32's icon
         * for it (a shortcut's is its target's) */
        HICON f = file_icon(cmd, SHGFI_W98RW_NOARROW | (size > 16 ? SHGFI_LARGEICON : SHGFI_SMALLICON));
        if (f) return f;
        return LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    }
    char name[MAX_PATH];
    prog_name(cmd, name, sizeof name);
    int n = slen(name);
    if ((n > 4 && (sieq(name + n - 4, ".COM") || sieq(name + n - 4, ".BAT") || sieq(name + n - 4, ".PIF"))) ||
        sieq(name, "COMMAND"))
        return res_icon(IDI_DOS, size);
    if (menu && sieq(name, "FM.EXE"))   /* the desktop's My Computer opens FM too */
        return res_icon(IDI_FM, size);
    static const struct { const char *exe; int id; } ours[] = {
        { "FM.EXE", IDI_COMPUTER }, { "CONTROL.EXE", IDI_CONTROL }, { "NOTEPAD.EXE", IDI_NOTEPAD },
        { "REGEDIT.EXE", IDI_REGEDIT }, { "DOSPRMPT.EXE", IDI_DOS },
    };
    for (unsigned i = 0; i < sizeof ours / sizeof *ours; i++)
        if (sieq(name, ours[i].exe)) return res_icon(ours[i].id, size);
    HICON h = NULL;
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    UINT (WINAPI *extract)(LPCSTR, int, HICON *, HICON *, UINT) =
        sh ? (UINT (WINAPI *)(LPCSTR, int, HICON *, HICON *, UINT))(void *)GetProcAddress(sh, "ExtractIconExA") : NULL;
    if (extract) {
        char path[MAX_PATH], dir[MAX_PATH];
        prog_dir(cmd, dir, sizeof dir);
        if (!dir[0]) scpy(dir, exedir, sizeof dir);
        n = slen(dir);
        scpy(path, dir, sizeof path);
        if (n && path[n - 1] != '\\') scat(path, "\\", sizeof path);
        scat(path, name, sizeof path);
        if (!extract(path, 0, size > 16 ? &h : NULL, size > 16 ? NULL : &h, 1)) h = NULL;
    }
    return h ? h : LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
}

static void draw_item_icon(HDC dc, int x, int y, int i, int sel)
{
    if (!icon_h[i] && i >= nini)        /* a file: a shortcut has the arrow */
        icon_h[i] = file_icon(icon_cmd[i], SHGFI_LARGEICON | (is_shortcut(icon_cmd[i]) ? SHGFI_LINKOVERLAY : 0));
    if (!icon_h[i]) icon_h[i] = item_icon(icon_cmd[i], 32, 0);
    DrawIconEx(dc, x, y, icon_h[i], 32, 32, 0, NULL, DI_NORMAL);
    if (sel) {      /* selected: the picture half covered in the selection colour, as in Windows */
        static const WORD dots[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
        HBITMAP pat = CreateBitmap(8, 8, 1, 1, dots);
        HBRUSH b = CreatePatternBrush(pat);
        HDC m = CreateCompatibleDC(dc);
        HBITMAP mb = CreateCompatibleBitmap(dc, 32, 32);
        HGDIOBJ om = SelectObject(m, mb), omb = SelectObject(m, b);
        /* black where the icon is and the dots are, white elsewhere: those
         * pixels go black, then take the selection colour */
        PatBlt(m, 0, 0, 32, 32, WHITENESS);
        DrawIconEx(m, 0, 0, icon_h[i], 32, 32, 0, NULL, DI_MASK);
        PatBlt(m, 0, 0, 32, 32, 0x00FA0089);           /* DPo */
        BitBlt(dc, x, y, 32, 32, m, 0, 0, SRCAND);
        HGDIOBJ obr = SelectObject(dc, GetSysColorBrush(COLOR_HIGHLIGHT));
        BitBlt(dc, x, y, 32, 32, m, 0, 0, 0x00BA0B09);  /* DPSnao: D | (P & ~S) */
        SelectObject(dc, obr);
        SelectObject(m, omb);
        SelectObject(m, om);
        DeleteObject(mb);
        DeleteDC(m);
        DeleteObject(b);
        DeleteObject(pat);
    }
}

static void icon_rect(int i, RECT *r)
{
    SetRect(r, icon_pos[i].x, icon_pos[i].y, icon_pos[i].x + ICON_W, icon_pos[i].y + ICON_H);
}

static void icon_redraw(int i)
{
    RECT r;
    if (!desk || i < 0 || i >= nicons) return;
    icon_rect(i, &r);
    InvalidateRect(desk, &r, FALSE);
}

/* where item i's name is drawn, as wide as its text */
static void label_rect(HDC dc, int i, RECT *m)
{
    int left = icon_pos[i].x + 2, wide = ICON_W - 4;
    SetRect(m, left, icon_pos[i].y + 38, left + wide, icon_pos[i].y + ICON_H);
    DrawTextA(dc, icon_name[i], -1, m, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    int wd = m->right - m->left;
    if (wd > wide) wd = wide;
    m->left = left + (wide - wd) / 2 - 1;
    m->right = m->left + wd + 2;
    if (m->bottom > icon_pos[i].y + ICON_H) m->bottom = icon_pos[i].y + ICON_H;
}

/* The item whose picture or name is at x, y, the uppermost first, or -1;
 * *label: it is the name. */
static int icon_hit(int x, int y, int *label)
{
    POINT p = { x, y };
    int hit = -1;
    HDC dc = GetDC(desk);
    HGDIOBJ old = SelectObject(dc, font);
    *label = 0;
    for (int i = nicons - 1; i >= 0 && hit < 0; i--) {
        RECT r;
        icon_rect(i, &r);
        if (!PtInRect(&r, p)) continue;
        if (y < r.top + 38) {
            if (x >= r.left + (ICON_W - 32) / 2 - 2 && x < r.left + (ICON_W + 32) / 2 + 2) hit = i;
            continue;
        }
        label_rect(dc, i, &r);
        if (PtInRect(&r, p)) { hit = i; *label = 1; }
    }
    SelectObject(dc, old);
    ReleaseDC(desk, dc);
    return hit;
}

static int icon_at(int x, int y)
{
    int label;
    return icon_hit(x, y, &label);
}

/* ---- the items' places --------------------------------------------------- */
/* Every item lies where it was dropped, and new ones take the first free
 * place of the grid, down the columns from the left. The places are kept in
 * the registry, HKCU\Software\win98rw\Desktop: the value of the item's
 * command (a file's path) is "x,y". On a smaller screen (a game's, or the
 * display settings') an item whose place is outside goes to a free one, but
 * the place is kept for the time the screen is large again. */
static const char *place_key = "Software\\win98rw\\Desktop";
static int reg_read(HKEY root, const char *sub, const char *name, char *out, DWORD n);
static int reg_write(HKEY root, const char *sub, const char *name, const char *v);

static char *put_int(char *p, int v)
{
    char t[12];
    int n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do t[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = t[--n];
    return p;
}

static void place_save(int i)
{
    char v[32], *p = put_int(v, icon_home[i].x);
    *p++ = ',';
    *put_int(p, icon_home[i].y) = 0;
    reg_write(HKEY_CURRENT_USER, place_key, icon_cmd[i], v);
}

static int place_read(const char *cmd, POINT *at)
{
    char v[32];
    LONG c[2] = { 0, 0 };
    if (!reg_read(HKEY_CURRENT_USER, place_key, cmd, v, sizeof v)) return 0;
    const char *p = v;
    for (int k = 0; k < 2; k++) {
        if (*p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9' && c[k] < 100000) c[k] = c[k] * 10 + *p++ - '0';
        if (*p++ != (k ? 0 : ',')) return 0;
    }
    at->x = c[0];
    at->y = c[1];
    return 1;
}

static void icon_move(int i, int x, int y)
{
    if (icon_pos[i].x == x && icon_pos[i].y == y) return;
    icon_redraw(i);
    icon_pos[i].x = x;
    icon_pos[i].y = y;
    icon_redraw(i);
}

/* item i is to stay at x, y, inside the screen */
static void icon_keep(int i, int x, int y)
{
    int mx = scr_w - ICON_W, my = scr_h - BAR_H - ICON_H;
    if (x > mx) x = mx;
    if (y > my) y = my;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    icon_move(i, x, y);
    if (icon_kept[i] && icon_home[i].x == x && icon_home[i].y == y) return;
    icon_home[i] = icon_pos[i];
    icon_kept[i] = 1;
    place_save(i);
}

/* the first place of the grid that no item marked in placed[] touches */
static POINT place_free(const char *placed)
{
    int rows = (scr_h - BAR_H) / ICON_H, cols = (scr_w - 4) / ICON_W;
    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    POINT p = { 4, 4 };
    for (int s = 0; s < rows * cols; s++) {
        int i = 0;
        p.x = 4 + s / rows * ICON_W;
        p.y = 4 + s % rows * ICON_H;
        while (i < nicons && !(placed[i] && icon_pos[i].x < p.x + ICON_W && p.x < icon_pos[i].x + ICON_W &&
                               icon_pos[i].y < p.y + ICON_H && p.y < icon_pos[i].y + ICON_H)) i++;
        if (i == nicons) return p;
    }
    return p;                           /* all full: over the last one */
}

/* every item to its place, those without one to free ones */
static void icons_layout(void)
{
    static char placed[MAXICONS];
    for (int i = 0; i < nicons; i++) {
        placed[i] = icon_kept[i] && icon_home[i].x + ICON_W <= scr_w && icon_home[i].y + ICON_H <= scr_h - BAR_H;
        if (placed[i]) icon_move(i, icon_home[i].x, icon_home[i].y);
    }
    for (int i = 0; i < nicons; i++) {
        if (placed[i]) continue;
        POINT p = place_free(placed);
        placed[i] = 1;
        if (icon_kept[i]) icon_move(i, p.x, p.y);
        else icon_keep(i, p.x, p.y);
    }
}

/* The menu's Arrange Icons: the items in their order down the columns; and
 * Line Up Icons: each to the free place of the grid nearest to it. */
static void icons_arrange(void)
{
    static char placed[MAXICONS];
    memset(placed, 0, sizeof placed);
    for (int i = 0; i < nicons; i++) {
        POINT p = place_free(placed);
        icon_keep(i, p.x, p.y);
        placed[i] = 1;
    }
}

static void icons_line_up(void)
{
    int rows = (scr_h - BAR_H) / ICON_H, cols = (scr_w - 4) / ICON_W;
    static char used[1024];
    memset(used, 0, sizeof used);
    if (rows * cols > (int)sizeof used) return;
    for (int i = 0; i < nicons; i++) {
        int best = -1, dist = 0;
        for (int s = 0; s < rows * cols; s++) {
            int dx = 4 + s / rows * ICON_W - icon_pos[i].x, dy = 4 + s % rows * ICON_H - icon_pos[i].y;
            int d = dx * dx + dy * dy;
            if (!used[s] && (best < 0 || d < dist)) { best = s; dist = d; }
        }
        if (best < 0) return;
        used[best] = 1;
        icon_keep(i, 4 + best / rows * ICON_W, 4 + best % rows * ICON_H);
    }
}

/* ---- wallpaper ---------------------------------------------------------- */
/* The picture USER32's SPI_GETDESKWALLPAPER names (a .BMP), laid out as
 * HKCU\Control Panel\Desktop says: TileWallpaper "1" tiles it, else
 * WallpaperStyle "2" stretches it over the screen, else it is centred on
 * the background colour. It is loaded once, as a bitmap in the screen's
 * format, so a repaint is BitBlts from it and nothing else: a stretched
 * picture is stretched once into a screen-sized bitmap, a small tile is
 * repeated into a block of at least TILE_MIN pixels each way so a repaint
 * needs few blits. The desktop is painted only where it is uncovered
 * (WM_PAINT's rectangle). */
#define TILE_MIN 128
enum { WP_CENTER, WP_TILE, WP_STRETCH };
static HBITMAP wp_bmp;          /* NULL: no wallpaper */
static int wp_w, wp_h, wp_style;
static HDC wp_dc;               /* wp_bmp selected, while there is one */
static HGDIOBJ wp_old;

static void wp_free(void)
{
    wp_loaded = 0;
    if (wp_dc) { SelectObject(wp_dc, wp_old); DeleteDC(wp_dc); wp_dc = NULL; }
    if (wp_bmp) { DeleteObject(wp_bmp); wp_bmp = NULL; }
}

/* a w x h bitmap in the screen's format with src drawn by how */
static HBITMAP wp_make(HBITMAP src, int sw, int sh, int w, int h, int tile)
{
    HDC sdc = GetDC(desk), a = CreateCompatibleDC(sdc), b = CreateCompatibleDC(sdc);
    HBITMAP n = CreateCompatibleBitmap(sdc, w, h);
    if (n && a && b) {
        HGDIOBJ oa = SelectObject(a, src), ob = SelectObject(b, n);
        if (tile)
            for (int y = 0; y < h; y += sh)
                for (int x = 0; x < w; x += sw)
                    BitBlt(b, x, y, sw, sh, a, 0, 0, SRCCOPY);
        else {
            SetStretchBltMode(b, COLORONCOLOR);
            StretchBlt(b, 0, 0, w, h, a, 0, 0, sw, sh, SRCCOPY);
        }
        SelectObject(a, oa);
        SelectObject(b, ob);
    }
    if (a) DeleteDC(a);
    if (b) DeleteDC(b);
    ReleaseDC(desk, sdc);
    return n;
}

static void wp_load(void)
{
    char path[MAX_PATH], v[16];
    wp_free();
    path[0] = 0;
    if (!SystemParametersInfoA(SPI_GETDESKWALLPAPER, sizeof path, path, 0) || !path[0])
        return;
    wp_style = WP_CENTER;
    if (reg_read(HKEY_CURRENT_USER, "Control Panel\\Desktop", "TileWallpaper", v, sizeof v) && v[0] == '1')
        wp_style = WP_TILE;
    else if (reg_read(HKEY_CURRENT_USER, "Control Panel\\Desktop", "WallpaperStyle", v, sizeof v) && v[0] == '2')
        wp_style = WP_STRETCH;
    HBITMAP b = (HBITMAP)LoadImageA(NULL, path, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
    BITMAP bm;
    if (!b || !GetObjectA(b, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        if (b) DeleteObject(b);
        return;
    }
    wp_w = bm.bmWidth;
    wp_h = bm.bmHeight;
    HBITMAP n = NULL;
    if (wp_style == WP_STRETCH && (wp_w != scr_w || wp_h != scr_h)) {
        n = wp_make(b, wp_w, wp_h, scr_w, scr_h, 0);
        if (n) { wp_w = scr_w; wp_h = scr_h; }
    } else if (wp_style == WP_TILE && (wp_w < TILE_MIN || wp_h < TILE_MIN)) {
        int w = (TILE_MIN + wp_w - 1) / wp_w * wp_w, h = (TILE_MIN + wp_h - 1) / wp_h * wp_h;
        n = wp_make(b, wp_w, wp_h, w, h, 1);
        if (n) { wp_w = w; wp_h = h; }
    }
    if (n) { DeleteObject(b); b = n; }
    wp_bmp = b;
    HDC sdc = GetDC(desk);
    wp_dc = CreateCompatibleDC(sdc);
    ReleaseDC(desk, sdc);
    if (!wp_dc) { wp_free(); return; }
    wp_old = SelectObject(wp_dc, wp_bmp);
    wp_loaded = 1;
}

/* the background colour where the picture is not (outside r) */
static void fill_outside(HDC dc, const RECT *clip, const RECT *r)
{
    HBRUSH bg = GetSysColorBrush(COLOR_BACKGROUND);
    RECT x;
    if (!IntersectRect(&x, clip, r)) { FillRect(dc, clip, bg); return; }
    RECT s[4] = {
        { clip->left, clip->top, clip->right, x.top },
        { clip->left, x.bottom, clip->right, clip->bottom },
        { clip->left, x.top, x.left, x.bottom },
        { x.right, x.top, clip->right, x.bottom },
    };
    for (int i = 0; i < 4; i++)
        if (s[i].right > s[i].left && s[i].bottom > s[i].top) FillRect(dc, &s[i], bg);
}

static void wp_paint(HDC dc, const RECT *c)
{
    if (!wp_bmp) { FillRect(dc, c, GetSysColorBrush(COLOR_BACKGROUND)); return; }
    if (wp_style == WP_TILE) {
        for (int y = c->top / wp_h * wp_h; y < c->bottom; y += wp_h)
            for (int x = c->left / wp_w * wp_w; x < c->right; x += wp_w) {
                RECT t = { x, y, x + wp_w, y + wp_h }, i;
                if (IntersectRect(&i, &t, c))
                    BitBlt(dc, i.left, i.top, i.right - i.left, i.bottom - i.top, wp_dc, i.left - x, i.top - y, SRCCOPY);
            }
        return;
    }
    int x0 = (scr_w - wp_w) / 2, y0 = (scr_h - wp_h) / 2;     /* centred (a stretched one is the screen's size) */
    RECT r = { x0, y0, x0 + wp_w, y0 + wp_h }, i;
    fill_outside(dc, c, &r);
    if (IntersectRect(&i, &r, c))
        BitBlt(dc, i.left, i.top, i.right - i.left, i.bottom - i.top, wp_dc, i.left - x0, i.top - y0, SRCCOPY);
}

/* the background colour the display settings keep, HKCU\Control Panel\
 * Colors Background "R G B", as USER of Windows 98 takes it at start */
static void bg_load(void)
{
    char v[32];
    if (!reg_read(HKEY_CURRENT_USER, "Control Panel\\Colors", "Background", v, sizeof v)) return;
    int c[3] = { 0, 0, 0 }, k = 0;
    for (const char *p = v; *p && k < 3; ) {
        while (*p == ' ') p++;
        if (*p < '0' || *p > '9') return;
        while (*p >= '0' && *p <= '9') c[k] = c[k] * 10 + *p++ - '0';
        if (c[k] > 255) return;
        k++;
    }
    if (k != 3) return;
    INT idx = COLOR_BACKGROUND;
    COLORREF rgb = RGB(c[0], c[1], c[2]);
    if (GetSysColor(COLOR_BACKGROUND) != rgb) SetSysColors(1, &idx, &rgb);
}

static void desk_paint(HDC dc, RECT *clip)
{
    wp_paint(dc, clip);
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < nicons; i++) {
        RECT r, x;
        icon_rect(i, &r);
        if (!IntersectRect(&x, &r, clip)) continue;
        int cx = r.left + (ICON_W - 32) / 2;
        int sel = i == icon_sel || i == drag_over;
        draw_item_icon(dc, cx, r.top + 2, i, sel);
        if (name_edit && i == name_i) continue;         /* the edit box has the name */
        RECT tr = { r.left + 2, r.top + 38, r.right - 2, r.bottom };
        if (sel) {
            RECT m;
            label_rect(dc, i, &m);
            FillRect(dc, &m, GetSysColorBrush(COLOR_HIGHLIGHT));
            SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
        } else {
            SetTextColor(dc, RGB(255, 255, 255));
        }
        DrawTextA(dc, icon_name[i], -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

/* the dragged item under the pointer: every other dot of its picture, its
 * name in black, as on Windows 98 */
static void drag_paint(HDC dc)
{
    static const WORD dots[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    HBITMAP pat = CreateBitmap(8, 8, 1, 1, dots), mb = CreateCompatibleBitmap(dc, 32, 32);
    HBRUSH b = CreatePatternBrush(pat);
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ om = SelectObject(m, mb), ob = SelectObject(m, b);
    int x = drag_x + (ICON_W - 32) / 2, y = drag_y + 2;
    BitBlt(m, 0, 0, 32, 32, dc, x, y, SRCCOPY);
    DrawIconEx(m, 0, 0, icon_h[press_i], 32, 32, 0, NULL, DI_NORMAL);
    BitBlt(m, 0, 0, 32, 32, dc, x, y, SRCINVERT);       /* where they differ, */
    PatBlt(m, 0, 0, 32, 32, 0x00A000C9);                /* DPa: at every other dot, */
    BitBlt(dc, x, y, 32, 32, m, 0, 0, SRCINVERT);       /* the icon's */
    SelectObject(m, ob);
    SelectObject(m, om);
    DeleteDC(m);
    DeleteObject(mb);
    DeleteObject(b);
    DeleteObject(pat);
    RECT t = { drag_x + 2, drag_y + 38, drag_x + ICON_W - 2, drag_y + ICON_H };
    HGDIOBJ of = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextA(dc, icon_name[press_i], -1, &t, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, of);
}

/* While an item is dragged each repaint is composed off the screen, so
 * that nothing flickers under the pointer. */
static void desk_paint_drag(HDC dc, RECT *c)
{
    int w = c->right - c->left, h = c->bottom - c->top;
    HDC m = CreateCompatibleDC(dc);
    HBITMAP b = w > 0 && h > 0 ? CreateCompatibleBitmap(dc, w, h) : NULL;
    if (m && b) {
        HGDIOBJ o = SelectObject(m, b);
        SetViewportOrgEx(m, -c->left, -c->top, NULL);
        desk_paint(m, c);
        drag_paint(m);
        SetViewportOrgEx(m, 0, 0, NULL);
        BitBlt(dc, c->left, c->top, w, h, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
    } else if (w > 0 && h > 0) {
        desk_paint(dc, c);
        drag_paint(dc);
    }
    if (b) DeleteObject(b);
    if (m) DeleteDC(m);
}

static void icon_select(int i)
{
    if (i == icon_sel) return;
    icon_redraw(icon_sel);
    icon_sel = i;
    icon_redraw(i);
}

/* the item nearest to the selected one towards dx, dy (an arrow key), or
 * the selected one when there is none; the first when none is selected */
static int icon_next(int dx, int dy)
{
    if (icon_sel < 0) return nicons ? 0 : -1;
    int best = icon_sel, dist = 0;
    for (int i = 0; i < nicons; i++) {
        int x = icon_pos[i].x - icon_pos[icon_sel].x, y = icon_pos[i].y - icon_pos[icon_sel].y;
        int on = x * dx + y * dy, off = x * dy + y * dx;
        if (off < 0) off = -off;
        if (on <= 0 || off > 2 * on) continue;
        int d = on * on + 4 * off * off;
        if (best == icon_sel || d < dist) { best = i; dist = d; }
    }
    return best;
}

/* ---- dragging, renaming and deleting ------------------------------------- */

static void desk_error(UINT id, const char *def, const char *name)
{
    char msg[MAX_PATH + 256];
    fmt1(msg, sizeof msg, str(id, def), name);
    MessageBoxA(desk, msg, str(IDS_ERROR_TITLE, "Shell"), MB_OK | MB_ICONEXCLAMATION);
}

/* the item with this command (a file's path), or -1 */
static int icon_find(const char *cmd)
{
    for (int i = 0; i < nicons; i++)
        if (sieq(icon_cmd[i], cmd)) return i;
    return -1;
}

static int has_file(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

/* the start of the file name in a path */
static int name_start(const char *path)
{
    int n = slen(path);
    while (n && path[n - 1] != '\\') n--;
    return n;
}

static void drag_redraw(void)
{
    RECT r = { drag_x, drag_y, drag_x + ICON_W, drag_y + ICON_H };
    InvalidateRect(desk, &r, FALSE);
}

/* The folder at x, y that the dragged file can go into, or -1. *off: the
 * pointer is over another window, where nothing can be dropped. */
static int drop_target(int x, int y, int *off)
{
    POINT p = { x, y };
    ClientToScreen(desk, &p);
    *off = WindowFromPoint(p) != desk;
    if (*off || press_i < nini) return -1;
    int i = icon_at(x, y);
    return i >= 0 && i != press_i && icon_dir[i] ? i : -1;
}

static void drag_to(int x, int y)
{
    int off, over = drop_target(x, y, &off);
    if (!drag_on) {
        int cx = GetSystemMetrics(SM_CXDRAG), cy = GetSystemMetrics(SM_CYDRAG);
        if (cx < 2) cx = 4;
        if (cy < 2) cy = 4;
        int dx = x - press_at.x, dy = y - press_at.y;
        if (dx < cx && dx > -cx && dy < cy && dy > -cy) return;
        drag_on = 1;
    } else {
        drag_redraw();
    }
    SetCursor(LoadCursorA(NULL, off ? (LPCSTR)IDC_NO : (LPCSTR)IDC_ARROW));
    drag_x = icon_pos[press_i].x + x - press_at.x;
    drag_y = icon_pos[press_i].y + y - press_at.y;
    drag_redraw();
    if (over != drag_over) {
        icon_redraw(drag_over);
        drag_over = over;
        icon_redraw(over);
    }
    UpdateWindow(desk);
}

/* the press or the drag is over, whatever comes of it */
static void press_end(void)
{
    if (press_i < 0) return;
    if (drag_on) drag_redraw();
    icon_redraw(drag_over);
    press_i = drag_over = -1;
    drag_on = 0;
    SetCursor(LoadCursorA(NULL, (LPCSTR)IDC_ARROW));
    if (GetCapture() == desk) ReleaseCapture();
}

/* the button is up at x, y */
static void drag_drop(int x, int y)
{
    int i = press_i, dragged = drag_on, off, over = drop_target(x, y, &off);
    int px = icon_pos[i].x + x - press_at.x, py = icon_pos[i].y + y - press_at.y;
    press_end();
    if (!dragged) {
        /* a click on the name of the item that was selected: unless it
         * becomes a double click, the name is to be changed */
        if (press_was && press_label) SetTimer(desk, TIMER_RENAME, GetDoubleClickTime(), NULL);
    } else if (over >= 0) {
        char to[MAX_PATH];
        const char *name = icon_cmd[i] + name_start(icon_cmd[i]);
        scpy(to, icon_cmd[over], sizeof to);
        scat(to, "\\", sizeof to);
        scat(to, name, sizeof to);
        if (has_file(to)) desk_error(IDS_NAME_EXISTS, "There is already a file or a folder with the name %s.", name);
        else if (slen(to) == MAX_PATH - 1 || !MoveFileA(icon_cmd[i], to)) desk_error(IDS_CANNOT_MOVE, "Cannot move %s", name);
        else desk_late = 1;
    } else if (!off) {
        icon_keep(i, px, py);
    }
    desk_settled();
}

/* The items of SHELL.INI: its section in use is changed. Those that open
 * the system's own programs can be renamed but not deleted, as My Computer
 * in Windows 98. */
static int can_delete(int i) { return i >= nini || icon_cmd[i][1] == ':' || icon_cmd[i][0] == '"'; }

static int ini_item_write(const char *name, const char *cmd)
{
    char path[MAX_PATH], sect[64];
    int i = ini_section("Desktop");
    if (i < 1) return 0;
    scpy(sect, lines[i - 1] + 1, sizeof sect);          /* "[Desktop.0419]" */
    int n = slen(sect);
    if (n) sect[n - 1] = 0;
    scpy(path, exedir, sizeof path);
    scat(path, "SHELL.INI", sizeof path);
    return WritePrivateProfileStringA(sect, name, cmd, path);
}

/* item i, of SHELL.INI, is no more */
static void ini_item_drop(int i)
{
    icon_redraw(i);
    if (icon_h[i]) DestroyIcon(icon_h[i]);
    for (nicons--, nini--; i < nicons; i++) {
        icon_name[i] = icon_name[i + 1];
        icon_cmd[i] = icon_cmd[i + 1];
        icon_h[i] = icon_h[i + 1];
        icon_pos[i] = icon_pos[i + 1];
        icon_home[i] = icon_home[i + 1];
        icon_kept[i] = icon_kept[i + 1];
        icon_dir[i] = icon_dir[i + 1];
        desk_time[i] = desk_time[i + 1];
    }
    icon_h[nicons] = NULL;
}

/* deletes a file or a folder with what is in it; there is no Recycle Bin */
static int file_delete(const char *path)
{
    char from[MAX_PATH + 1];
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    int (WINAPI *op)(SHFILEOPSTRUCTA *) = sh ? (int (WINAPI *)(SHFILEOPSTRUCTA *))(void *)GetProcAddress(sh, "SHFileOperationA") : NULL;
    SHFILEOPSTRUCTA o;
    if (!op) return DeleteFileA(path);
    scpy(from, path, MAX_PATH);
    from[slen(from) + 1] = 0;
    memset(&o, 0, sizeof o);
    o.hwnd = desk;
    o.wFunc = FO_DELETE;
    o.pFrom = from;
    o.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return !op(&o) && !has_file(path);
}

static void icon_delete(int i)
{
    char cmd[MAX_PATH], name[MAX_PATH], msg[MAX_PATH + 256];
    if (i < 0 || !can_delete(i)) return;
    scpy(cmd, icon_cmd[i], sizeof cmd);
    scpy(name, icon_name[i], sizeof name);
    fmt1(msg, sizeof msg, icon_dir[i] ? str(IDS_DELETE_FOLDER, "Are you sure you want to remove the folder '%s' and all its contents?")
                                      : str(IDS_DELETE_FILE, "Are you sure you want to delete '%s'?"), name);
    if (MessageBoxA(desk, msg, str(IDS_DELETE_TITLE, "Confirm Delete"), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    i = icon_find(cmd);                 /* the items may have changed meanwhile */
    if (i < 0) return;
    if (i >= nini) {
        if (!file_delete(cmd)) desk_error(IDS_CANNOT_DELETE, "Cannot delete %s", name);
        desk_folder();
        return;
    }
    if (!ini_item_write(name, NULL)) {
        desk_error(IDS_CANNOT_DELETE, "Cannot delete %s", name);
        return;
    }
    reg_write(HKEY_CURRENT_USER, place_key, cmd, NULL);
    icon_select(-1);
    ini_item_drop(i);
}

/* Gives item i the name; 0 when that cannot be, after a message. A
 * shortcut's extension, which does not show, stays. */
static int icon_rename(int i, const char *name)
{
    char to[MAX_PATH];
    const char *old = icon_cmd[i];
    if (i < nini) {
        int bad = name[0] == '[' || name[0] == ';' || name[0] == '-';
        for (const char *p = name; *p; p++) bad |= *p == '=';
        if (bad) { desk_error(IDS_BAD_NAME, "The name %s cannot be used.", name); return 0; }
        for (int k = 0; k < nini; k++)
            if (k != i && sieq(icon_name[k], name)) {
                desk_error(IDS_NAME_EXISTS, "There is already a file or a folder with the name %s.", name);
                return 0;
            }
        char *kept = HeapAlloc(GetProcessHeap(), 0, slen(name) + 1);
        if (!kept || !ini_item_write(icon_name[i], NULL) || !ini_item_write(name, old)) {
            desk_error(IDS_CANNOT_RENAME, "Cannot rename %s", icon_name[i]);
            return 0;
        }
        scpy(kept, name, slen(name) + 1);
        icon_name[i] = kept;            /* the old one is the file's text */
        return 1;
    }
    for (const char *p = name; *p; p++)
        for (const char *q = "\\/:*?\"<>|"; *q; q++)
            if (*p == *q || (unsigned char)*p < ' ') {
                desk_error(IDS_BAD_CHARS, "A filename cannot contain any of the following characters:\n\\ / : * ? \" < > |", name);
                return 0;
            }
    int n = name_start(old);
    scpy(to, old, n + 1);
    scat(to, name, sizeof to);
    if (!icon_dir[i]) scat(to, old + n + shown_len(old + n), sizeof to);
    if (!lstrcmpA(to, old)) return 1;
    if (!sieq(to, old) && has_file(to)) {
        desk_error(IDS_NAME_EXISTS, "There is already a file or a folder with the name %s.", name);
        return 0;
    }
    if (slen(to) == MAX_PATH - 1 || !MoveFileA(old, to)) {
        desk_error(IDS_CANNOT_RENAME, "Cannot rename %s", icon_name[i]);
        return 0;
    }
    /* the same item: it keeps its place and stays selected */
    static char now[MAX_PATH];
    if (!sieq(to, old)) reg_write(HKEY_CURRENT_USER, place_key, old, NULL);
    scpy(now, to, sizeof now);
    icon_cmd[i] = now;                  /* desk_folder finds it by that */
    desk_time[i].dwHighDateTime = ~0u;
    place_save(i);
    desk_late = 1;
    return 1;
}

static WNDPROC name_proc0;

static LRESULT CALLBACK name_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE)) {
        PostMessageA(desk, WM_NAME_END, wp == VK_RETURN, (LPARAM)w);
        return 0;
    }
    if (m == WM_CHAR && (wp == '\r' || wp == 27)) return 0;
    if (m == WM_KILLFOCUS) PostMessageA(desk, WM_NAME_END, 1, (LPARAM)w);
    if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    return CallWindowProcA(name_proc0, w, m, wp, lp);
}

/* the box as wide as the name, under the picture and inside the screen */
static void name_place(void)
{
    char t[MAX_PATH];
    RECT m = { 0, 0, 0, 0 };
    GetWindowTextA(name_edit, t, sizeof t);
    HDC dc = GetDC(desk);
    HGDIOBJ old = SelectObject(dc, font);
    DrawTextA(dc, t[0] ? t : " ", -1, &m, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    ReleaseDC(desk, dc);
    int w = m.right + 14, h = m.bottom + 4, x;
    if (w < 24) w = 24;
    if (w > scr_w / 2) w = scr_w / 2;
    x = icon_pos[name_i].x + (ICON_W - w) / 2;
    if (x + w > scr_w) x = scr_w - w;
    if (x < 0) x = 0;
    SetWindowPos(name_edit, HWND_TOP, x, icon_pos[name_i].y + 36, w, h, SWP_NOACTIVATE);
}

/* the box in place of item i's name, with text in it */
static void name_begin(int i, const char *text)
{
    KillTimer(desk, TIMER_RENAME);
    if (name_edit || press_i >= 0 || i < 0) return;
    icon_select(i);
    name_i = i;
    HWND e = CreateWindowExA(0, "EDIT", text, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 24, 17, desk, (HMENU)1, inst, NULL);
    if (!e) return;
    name_edit = e;
    name_proc0 = (WNDPROC)SetWindowLongA(e, GWL_WNDPROC, (LONG)name_proc);
    SendMessageA(e, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(e, EM_LIMITTEXT, 200, 0);
    SendMessageA(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(2, 2));
    name_place();
    SendMessageA(e, EM_SETSEL, 0, -1);
    icon_redraw(i);
    ShowWindow(e, SW_SHOW);
    SetFocus(e);
}

/* the box goes; with save the item gets the name typed */
static void name_end(int save)
{
    char t[MAX_PATH], *p = t;
    HWND e = name_edit;
    if (!e) return;
    int i = name_i, had = GetFocus() == e;
    char cmd[MAX_PATH];
    scpy(cmd, icon_cmd[i], sizeof cmd);
    GetWindowTextA(e, t, sizeof t);
    name_edit = NULL;
    SetWindowLongA(e, GWL_WNDPROC, (LONG)name_proc0);
    DestroyWindow(e);
    if (had) SetFocus(desk);
    icon_redraw(i);
    while (*p == ' ') p++;
    int n = slen(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '.')) p[--n] = 0;
    if (save && n && lstrcmpA(p, icon_name[i]) && !icon_rename(i, p) && had) {
        name_begin(icon_find(cmd), p);  /* another try, as in Windows 98 */
        return;
    }
    icon_redraw(i);
    desk_settled();
}

/* nothing is being done with the items any more: a change that waited */
static void desk_settled(void)
{
    if (!desk_late || press_i >= 0 || name_edit) return;
    desk_late = 0;
    desk_folder();
}

/* The desktop's shortcut menu (a right click, the Menu key or Shift+F10),
 * as in Windows 98: on an item, Open, Delete and Rename; elsewhere, Arrange
 * Icons, Line Up Icons, Refresh and Properties, which opens the display settings (wallpaper, background colour, screen
 * mode) in the control panel. */
enum { DM_OPEN = 1, DM_REFRESH, DM_PROPERTIES, DM_DELETE, DM_RENAME, DM_ARRANGE, DM_LINE_UP };
#define DESK_PROPERTIES "CONTROL.EXE display"
static int deskmenu_open;       /* the test: the menu is up */
static HMENU deskmenu_last;     /* the test: the menu that is up */

static void desk_refresh(void)
{
    for (int i = nini; i < nicons; i++) desk_time[i].dwHighDateTime = ~0u;     /* the icons too */
    desk_folder();
    bg_load();
    wp_load();
    InvalidateRect(desk, NULL, FALSE);
}

static void desk_menu(int x, int y)
{
    int on = -1;
    if (x == -1 && y == -1) {           /* from the keyboard: at the selected item or the corner */
        RECT r = { 4, 4, 4, 4 };
        on = icon_sel;
        if (on >= 0) icon_rect(on, &r);
        x = r.left + 16;
        y = r.top + 16;
        POINT p = { x, y };
        ClientToScreen(desk, &p);
        x = p.x;
        y = p.y;
    } else {
        POINT p = { x, y };
        ScreenToClient(desk, &p);
        on = icon_at(p.x, p.y);
        icon_select(on);
    }
    HMENU m = CreatePopupMenu();
    if (!m) return;
    char cmd[MAX_PATH] = "";            /* the items may change while the menu is up */
    if (on >= 0) {
        scpy(cmd, icon_cmd[on], sizeof cmd);
        AppendMenuA(m, MF_STRING, DM_OPEN, str(IDS_DESK_OPEN, "&Open"));
        SetMenuDefaultItem(m, DM_OPEN, FALSE);
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        if (can_delete(on)) AppendMenuA(m, MF_STRING, DM_DELETE, str(IDS_DESK_DELETE, "&Delete"));
        AppendMenuA(m, MF_STRING, DM_RENAME, str(IDS_DESK_RENAME, "Rena&me"));
    } else {
        AppendMenuA(m, MF_STRING, DM_ARRANGE, str(IDS_DESK_ARRANGE, "Arrange &Icons"));
        AppendMenuA(m, MF_STRING, DM_LINE_UP, str(IDS_DESK_LINE_UP, "Li&ne Up Icons"));
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        AppendMenuA(m, MF_STRING, DM_REFRESH, str(IDS_DESK_REFRESH, "R&efresh"));
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        AppendMenuA(m, MF_STRING, DM_PROPERTIES, str(IDS_DESK_PROPERTIES, "P&roperties"));
    }
    SetForegroundWindow(desk);
    deskmenu_open = 1;
    deskmenu_last = m;
    int id = TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, desk, NULL);
    deskmenu_open = 0;
    deskmenu_last = NULL;
    DestroyMenu(m);
    if (id == DM_OPEN) launch(cmd);
    else if (id == DM_REFRESH) desk_refresh();
    else if (id == DM_PROPERTIES) launch(DESK_PROPERTIES);
    else if (id == DM_ARRANGE) icons_arrange();
    else if (id == DM_LINE_UP) icons_line_up();
    else if (id == DM_DELETE) icon_delete(icon_find(cmd));
    else if (id == DM_RENAME && (on = icon_find(cmd)) >= 0) name_begin(on, icon_name[on]);
}

static LRESULT CALLBACK desk_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CONTEXTMENU:
        desk_menu((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_ACTIVATE:           /* a DOS program may have saved a file there */
        if (LOWORD(wp) != WA_INACTIVE) SetTimer(bar, TIMER_DESK, 100, NULL);
        break;
    case WM_RBUTTONDOWN:
        KillTimer(w, TIMER_RENAME);
        if (press_i >= 0) {             /* the drag is given up */
            press_end();
            desk_settled();
            return 0;
        }
        SetFocus(w);
        icon_select(icon_at((short)LOWORD(lp), (short)HIWORD(lp)));
        return 0;
    case WM_SETTINGCHANGE:      /* the display settings chose another wallpaper */
        if (wp == SPI_SETDESKWALLPAPER) desk_refresh();
        return 0;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        if (drag_on) desk_paint_drag(dc, &ps.rcPaint);
        else desk_paint(dc, &ps.rcPaint);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_WINDOWPOSCHANGING:  /* the desktop stays under every window */
        ((WINDOWPOS *)lp)->hwndInsertAfter = HWND_BOTTOM;
        return 0;
    case WM_LBUTTONDOWN: {
        int label, had = GetFocus() == w, was = icon_sel;
        KillTimer(w, TIMER_RENAME);
        SetFocus(w);
        if (name_edit) name_end(1);
        int i = icon_hit((short)LOWORD(lp), (short)HIWORD(lp), &label);
        icon_select(i);
        if (i < 0) return 0;
        press_i = i;
        press_label = label;
        press_was = had && i == was;
        press_at.x = (short)LOWORD(lp);
        press_at.y = (short)HIWORD(lp);
        SetCapture(w);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (press_i >= 0) drag_to((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        if (press_i >= 0) drag_drop((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_CAPTURECHANGED:     /* another window has the mouse now */
        if ((HWND)lp != w && press_i >= 0) {
            press_end();
            desk_settled();
        }
        return 0;
    case WM_TIMER:
        if (wp != TIMER_RENAME) break;
        KillTimer(w, wp);
        if (icon_sel >= 0 && GetFocus() == w) name_begin(icon_sel, icon_name[icon_sel]);
        return 0;
    case WM_NAME_END:
        if (name_edit && (HWND)lp == name_edit) name_end((int)wp);
        return 0;
    case WM_COMMAND:
        if (name_edit && (HWND)lp == name_edit && HIWORD(wp) == EN_CHANGE) name_place();
        return 0;
    case WM_LBUTTONDBLCLK: {
        KillTimer(w, TIMER_RENAME);
        int i = icon_at((short)LOWORD(lp), (short)HIWORD(lp));
        if (i >= 0) launch(icon_cmd[i]);
        return 0;
    }
    case WM_KEYDOWN:
        KillTimer(w, TIMER_RENAME);
        if (press_i >= 0) {             /* a drag: Esc gives it up */
            if (wp != VK_ESCAPE) return 0;
            press_end();
            desk_settled();
        } else if (wp == VK_RETURN && icon_sel >= 0) launch(icon_cmd[icon_sel]);
        else if (wp == VK_DOWN) icon_select(icon_next(0, 1));
        else if (wp == VK_RIGHT) icon_select(icon_next(1, 0));
        else if (wp == VK_UP) icon_select(icon_next(0, -1));
        else if (wp == VK_LEFT) icon_select(icon_next(-1, 0));
        else if (wp == VK_DELETE) icon_delete(icon_sel);
        else if (wp == VK_F2 && icon_sel >= 0) name_begin(icon_sel, icon_name[icon_sel]);
        else if (wp == VK_F10 && (GetKeyState(VK_SHIFT) & 0x8000)) desk_menu(-1, -1);
        return 0;
    case WM_KEYUP:
        if (wp == VK_APPS) desk_menu(-1, -1);
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_TASKLIST) { open_start(); return 0; }
        if ((wp & 0xfff0) == SC_CLOSE) { launch("@exit"); return 0; }
        break;
    case WM_CLOSE:
        launch("@exit");
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void load_icons(void)
{
    int i = ini_section("Desktop");
    if (i < 0) return;
    for (; i < nlines && lines[i][0] != '[' && nicons < MAXICONS; i++) {
        char *v = ini_value(lines[i]);
        if (!v || lines[i][0] == '-') continue;
        icon_kept[nicons] = (char)place_read(v, &icon_home[nicons]);
        icon_name[nicons] = lines[i];
        icon_cmd[nicons++] = v;
    }
    nini = nicons;
}

/* What installers and the user put in the Desktop folders follows: the
 * user's (WINDOWS\Desktop) and the one for all users (WINDOWS\All
 * Users\Desktop), folders first, then files, each by name. They are opened
 * as the Start Menu folder's files are. The folders are read at start, on
 * Refresh, within a second after a program changed a file (desk_watch),
 * and for what DOS programs do when the desktop comes to the front or a
 * window has closed. An item that stays keeps its place, a new one takes
 * the first free place, as on Windows 98 (icons_layout). */
struct desk_item { char *path, *name; int dir; FILETIME t; };    /* t: when written, and the size in it */

/* adds the items of folder csidl to it[], in order; the paths and the names
 * without their extension go to *pp, up to end. Returns the new number. */
static int desk_read(int csidl, struct desk_item *it, int n, char **pp, char *end)
{
    char dir[MAX_PATH], pat[MAX_PATH + 2], *p = *pp;
    WIN32_FIND_DATAA fd;
    HMODULE sh = LoadLibraryA("SHELL32.DLL");
    BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
        sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
    if (!special || !special(NULL, dir, csidl, FALSE)) return n;
    scpy(pat, dir, sizeof pat);
    scat(pat, "\\*", sizeof pat);
    int nd = slen(dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return n;
    do {
        const char *f = fd.cFileName;
        int nn = slen(f), isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) || sieq(f, "desktop.ini") ||
            (isdir && f[0] == '.' && (!f[1] || (f[1] == '.' && !f[2]))))
            continue;
        if (n >= MAXICONS || nd + 1 + nn >= MAX_PATH || p + nd + 2 * nn + 3 > end) break;
        struct desk_item x = { p, p + nd + nn + 2, isdir, fd.ftLastWriteTime };
        x.t.dwLowDateTime ^= fd.nFileSizeLow;   /* a file's time is only good for 2 s */
        memcpy(p, dir, nd);
        p[nd] = '\\';
        memcpy(p + nd + 1, f, nn + 1);
        int l = isdir ? nn : shown_len(f);
        memcpy(x.name, f, l);
        x.name[l] = 0;
        p = x.name + l + 1;
        int k = n++;
        for (; k > nini && (it[k - 1].dir < isdir || (it[k - 1].dir == isdir && name_before(x.name, it[k - 1].name))); k--)
            it[k] = it[k - 1];
        it[k] = x;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    *pp = p;
    return n;
}

static int same_time(const FILETIME *a, const FILETIME *b)
{
    return a->dwLowDateTime == b->dwLowDateTime && a->dwHighDateTime == b->dwHighDateTime;
}

static void desk_folder(void)
{
    static char pool[2][8192];          /* the names shown, and those just read */
    static struct desk_item it[MAXICONS];
    static HICON old_h[MAXICONS], new_h[MAXICONS];
    static POINT new_pos[MAXICONS], new_home[MAXICONS];
    static char new_kept[MAXICONS], stays[MAXICONS];
    static int cur;
    if (press_i >= 0 || name_edit) {    /* not under the user's hands */
        desk_late = 1;
        return;
    }
    char *p = pool[!cur], *end = p + sizeof pool[0];
    int n = desk_read(CSIDL_DESKTOPDIRECTORY, it, nini, &p, end), sel = icon_sel;
    n = desk_read(CSIDL_COMMON_DESKTOPDIRECTORY, it, n, &p, end);
    int same = n == nicons;
    for (int i = nini; same && i < n; i++)
        same = !lstrcmpA(it[i].path, icon_cmd[i]) && same_time(&it[i].t, &desk_time[i]);
    if (same) return;
    /* a file that stays keeps its place and its icon */
    memcpy(old_h + nini, icon_h + nini, (nicons - nini) * sizeof *old_h);
    memset(stays, 0, sizeof stays);
    if (sel >= nini) icon_sel = -1;
    for (int i = nini; i < n; i++) {
        new_h[i] = NULL;
        new_kept[i] = 0;
        new_pos[i].x = new_pos[i].y = -ICON_H * 2;      /* nowhere yet */
        for (int k = nini; k < nicons; k++) {
            if (lstrcmpA(it[i].path, icon_cmd[k])) continue;
            if (k == sel) icon_sel = i;
            new_pos[i] = icon_pos[k];
            new_home[i] = icon_home[k];
            new_kept[i] = icon_kept[k];
            stays[k] = 1;
            if (same_time(&it[i].t, &desk_time[k])) {
                new_h[i] = old_h[k];
                old_h[k] = NULL;
            } else {
                icon_redraw(k);
            }
            break;
        }
        if (!new_kept[i]) new_kept[i] = (char)place_read(it[i].path, &new_home[i]);
    }
    for (int k = nini; k < nicons; k++) {
        if (old_h[k]) DestroyIcon(old_h[k]);    /* (a shared one stays) */
        if (stays[k]) continue;
        icon_redraw(k);
        reg_write(HKEY_CURRENT_USER, place_key, icon_cmd[k], NULL);
    }
    nicons = n;
    for (int i = nini; i < n; i++) {
        icon_pos[i] = new_pos[i];
        icon_home[i] = new_home[i];
        icon_kept[i] = new_kept[i];
        icon_name[i] = it[i].name;
        icon_cmd[i] = it[i].path;
        icon_dir[i] = (char)it[i].dir;
        icon_h[i] = new_h[i];
        desk_time[i] = it[i].t;
    }
    cur = !cur;
    icons_layout();
}

/* Once a second: has a program made, changed or deleted a file in one of
 * the Desktop folders since the last look? Then they are read again, and
 * once more a second later: the notification comes when a file is made,
 * what is in it may follow. (A thread waiting for the notification would
 * cost 64 KiB of stack.) Not behind a full-screen program. */
static void desk_watch(void)
{
    static const int csidl[2] = { CSIDL_DESKTOPDIRECTORY, CSIDL_COMMON_DESKTOPDIRECTORY };
    static HANDLE h[2];
    static int started, again;
    if (!started) {
        HMODULE sh = LoadLibraryA("SHELL32.DLL");
        BOOL (WINAPI *special)(HWND, LPSTR, int, BOOL) =
            sh ? (BOOL (WINAPI *)(HWND, LPSTR, int, BOOL))(void *)GetProcAddress(sh, "SHGetSpecialFolderPathA") : NULL;
        char dir[MAX_PATH];
        started = 1;
        for (int i = 0; i < 2; i++) {
            if (!special || !special(NULL, dir, csidl[i], TRUE)) continue;
            h[i] = FindFirstChangeNotificationA(dir, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
            if (h[i] == INVALID_HANDLE_VALUE) h[i] = NULL;
        }
        if (!h[0] && !h[1]) KillTimer(bar, TIMER_WATCH);
        return;
    }
    if (bar_behind || press_i >= 0 || name_edit) return;
    int changed = 0;
    for (int i = 0; i < 2; i++)
        if (h[i] && WaitForSingleObject(h[i], 0) == WAIT_OBJECT_0) {
            FindNextChangeNotification(h[i]);
            changed = 1;
        }
    if (changed || again) desk_folder();
    again = changed;
}

/* ---- Run dialog --------------------------------------------------------- */

static HWND run_edit;
#define RUN_OK 1
#define RUN_CANCEL 2

static LRESULT CALLBACK run_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == RUN_OK) {
            static char buf[MAX_PATH];
            GetWindowTextA(run_edit, buf, sizeof buf);
            DestroyWindow(w);
            launch(buf);
        } else if (LOWORD(wp) == RUN_CANCEL) {
            DestroyWindow(w);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        HGDIOBJ old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        text(dc, shell_str("RunPrompt", IDS_RUN_PROMPT, "Type the name of a program:"), 10, 10, 300, 16, DT_SINGLELINE | DT_LEFT);
        SelectObject(dc, old);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        runwnd = NULL;
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static void run_dialog(void)
{
    if (runwnd) { SetForegroundWindow(runwnd); return; }
    int ww = 330, wh = 120 + GetSystemMetrics(SM_CYCAPTION);
    runwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, "W98RWRun", shell_str("RunTitle", IDS_RUN_TITLE, "Run"),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             8, scr_h - BAR_H - wh - 8, ww, wh, NULL, NULL, inst, NULL);
    if (!runwnd) return;
    run_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                               10, 32, 304, 22, runwnd, (HMENU)10, inst, NULL);
    HWND ok = CreateWindowExA(0, "BUTTON", str(IDS_OK, "OK"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                              150, 64, 78, 24, runwnd, (HMENU)RUN_OK, inst, NULL);
    HWND ca = CreateWindowExA(0, "BUTTON", str(IDS_CANCEL, "Cancel"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                              236, 64, 78, 24, runwnd, (HMENU)RUN_CANCEL, inst, NULL);
    SendMessageA(run_edit, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(ok, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(ca, WM_SETFONT, (WPARAM)font, 0);
    ShowWindow(runwnd, SW_SHOW);
    SetForegroundWindow(runwnd);
    SetFocus(run_edit);
}

/* ---- Run and RunOnce ---------------------------------------------------- */

/* The registry's start-up programs (docs/REGSVR32.md): HKLM RunOnce before the
 * desktop, each entry deleted and then run to its end, in turn (installers
 * finish there, e.g. "regsvr32 /s x.dll" after a restart); then HKLM Run,
 * HKCU Run and HKCU RunOnce (deleted) started without waiting. An entry
 * whose name starts with '!' is deleted only after it has run. ADVAPI32 is
 * loaded here only, so the shell still imports nothing but KERNEL32, USER32
 * and GDI32. */
typedef LONG (WINAPI *RegOpenKeyExA_t)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *RegEnumValueA_t)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *RegDeleteValueA_t)(HKEY, LPCSTR);
typedef LONG (WINAPI *RegCloseKey_t)(HKEY);
static RegOpenKeyExA_t pRegOpenKeyExA;
static RegEnumValueA_t pRegEnumValueA;
static RegDeleteValueA_t pRegDeleteValueA;
typedef LONG (WINAPI *RegQueryValueExA_t)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static RegQueryValueExA_t pRegQueryValueExA;
static RegCloseKey_t pRegCloseKey;
typedef LONG (WINAPI *RegCreateKeyA_t)(HKEY, LPCSTR, PHKEY);
typedef LONG (WINAPI *RegSetValueExA_t)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
static RegCreateKeyA_t pRegCreateKeyA;
static RegSetValueExA_t pRegSetValueExA;

static const char run_key[] = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char runonce_key[] = "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";

static HANDLE run_one(char *line)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    static char dir[MAX_PATH];
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    prog_dir(line, dir, sizeof dir);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, dir[0] ? dir : NULL, &si, &pi)) {
        OutputDebugStringA("shell: cannot run ");
        OutputDebugStringA(line);
        OutputDebugStringA("\n");
        return NULL;
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

/* HKCU RunOnce must leave the desktop responsive while a ! command runs.
 * A new command written under the same name belongs to the next boot. */
static struct pending_once {
    struct pending_once *next;
    HANDLE process;
    char name[256], data[MAX_PATH * 2];
    DWORD type;
} *pending_once;

static int delete_if_same(HKEY k, const char *name, DWORD type, const char *data)
{
    char now[MAX_PATH * 2];
    DWORD n = sizeof now, t;
    if (pRegQueryValueExA(k, name, NULL, &t, (BYTE *)now, &n) || t != type)
        return 0;
    now[n < sizeof now ? n : sizeof now - 1] = 0;
    return !lstrcmpA(now, data) && !pRegDeleteValueA(k, name);
}

static void runonce_check(void)
{
    struct pending_once **link = &pending_once;
    while (*link) {
        struct pending_once *p = *link;
        DWORD rc = WaitForSingleObject(p->process, 0);
        if (rc == WAIT_TIMEOUT) {
            link = &p->next;
            continue;
        }
        HKEY k;
        if (rc == WAIT_OBJECT_0 && !pRegOpenKeyExA(HKEY_CURRENT_USER, runonce_key, 0, KEY_ALL_ACCESS, &k)) {
            delete_if_same(k, p->name, p->type, p->data);
            pRegCloseKey(k);
        }
        *link = p->next;
        CloseHandle(p->process);
        HeapFree(GetProcessHeap(), 0, p);
    }
    if (!pending_once) KillTimer(bar, TIMER_RUNONCE);
}

static void run_key_values(HKEY root, const char *sub, int once, int wait)
{
    HKEY k;
    if (!pRegOpenKeyExA || pRegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k)) return;
    static char name[256], data[MAX_PATH * 2], line[MAX_PATH * 2];
    /* Deletion shifts the next value into this slot. Skip retained entries
     * so one failed launch cannot starve the rest or loop forever. */
    DWORD index = 0;
    for (DWORD i = 0; i < 256; i++) {
        DWORD nn = sizeof name, dn = sizeof data - 1, type = 0;
        if (pRegEnumValueA(k, index, name, &nn, NULL, &type, (BYTE *)data, &dn)) break;
        data[dn < sizeof data ? dn : sizeof data - 1] = 0;
        int late = once && name[0] == '!';
        if (once && !late && pRegDeleteValueA(k, name)) {
            index++;
            continue;
        }
        if (!once || late) index++;
        if (type == REG_EXPAND_SZ) {
            DWORD len = ExpandEnvironmentStringsA(data, line, sizeof line);
            if (!len || len > sizeof line) line[0] = 0;
        } else if (type == REG_SZ) {
            scpy(line, data, sizeof line);
        } else {
            line[0] = 0;
        }
        if (!line[0]) continue;
        HANDLE process = run_one(line);
        if (!process) continue;
        if (late && !wait) {
            struct pending_once *p = HeapAlloc(GetProcessHeap(), 0, sizeof *p);
            if (p && SetTimer(bar, TIMER_RUNONCE, 250, NULL)) {
                p->process = process;
                scpy(p->name, name, sizeof p->name);
                scpy(p->data, data, sizeof p->data);
                p->type = type;
                p->next = pending_once;
                pending_once = p;
                continue;
            }
            if (p) HeapFree(GetProcessHeap(), 0, p);
            /* No watcher: leave the value for the next boot. */
        } else if (wait && WaitForSingleObject(process, INFINITE) == WAIT_OBJECT_0 && late) {
            if (delete_if_same(k, name, type, data)) index--;
        }
        CloseHandle(process);
    }
    pRegCloseKey(k);
}

static int reg_link(void)
{
    if (!pRegOpenKeyExA) {
        HMODULE a = LoadLibraryA("ADVAPI32.DLL");
        if (!a) return 0;
        pRegOpenKeyExA = (RegOpenKeyExA_t)(void *)GetProcAddress(a, "RegOpenKeyExA");
        pRegEnumValueA = (RegEnumValueA_t)(void *)GetProcAddress(a, "RegEnumValueA");
        pRegDeleteValueA = (RegDeleteValueA_t)(void *)GetProcAddress(a, "RegDeleteValueA");
        pRegQueryValueExA = (RegQueryValueExA_t)(void *)GetProcAddress(a, "RegQueryValueExA");
        pRegCloseKey = (RegCloseKey_t)(void *)GetProcAddress(a, "RegCloseKey");
        pRegCreateKeyA = (RegCreateKeyA_t)(void *)GetProcAddress(a, "RegCreateKeyA");
        pRegSetValueExA = (RegSetValueExA_t)(void *)GetProcAddress(a, "RegSetValueExA");
        if (!pRegOpenKeyExA || !pRegEnumValueA || !pRegDeleteValueA || !pRegQueryValueExA || !pRegCloseKey) {
            pRegOpenKeyExA = NULL;
            return 0;
        }
    }
    return 1;
}

/* a string value; 0 when there is none */
static int reg_read(HKEY root, const char *sub, const char *name, char *out, DWORD n)
{
    HKEY k;
    DWORD t = 0, cb = n - 1;
    if (!reg_link() || pRegOpenKeyExA(root, sub, 0, KEY_READ, &k)) return 0;
    LONG e = pRegQueryValueExA(k, name, NULL, &t, (BYTE *)out, &cb);
    pRegCloseKey(k);
    if (e || t != REG_SZ) return 0;
    out[cb < n ? cb : n - 1] = 0;
    return 1;
}

/* writes a string value (NULL deletes it); 0 on failure */
static int reg_write(HKEY root, const char *sub, const char *name, const char *v)
{
    HKEY k;
    if (!reg_link() || !pRegCreateKeyA || !pRegSetValueExA || pRegCreateKeyA(root, sub, &k)) return 0;
    LONG e = v ? pRegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)slen(v) + 1) : pRegDeleteValueA(k, name);
    pRegCloseKey(k);
    return !e || !v;
}

/* forgets the places of items that went while the desktop was not up */
static void places_prune(void)
{
    HKEY k;
    char name[MAX_PATH];
    DWORD n;
    if (!reg_link() || pRegOpenKeyExA(HKEY_CURRENT_USER, place_key, 0, KEY_ALL_ACCESS, &k)) return;
    for (DWORD i = 0; n = sizeof name, !pRegEnumValueA(k, i, name, &n, NULL, NULL, NULL, NULL); )
        if (icon_find(name) >= 0 || pRegDeleteValueA(k, name)) i++;
    pRegCloseKey(k);
}

/* The test of the wallpaper and the desktop's menu: a 4x2 picture, red
 * on the left half and green on the right, tiled, centred and stretched
 * through SPI_SETDESKWALLPAPER as the display settings set it; the screen
 * is read back where no desktop item is. The user's settings are put
 * back after. */
static int desk_test_step;
static char dt_path[MAX_PATH], dt_old[MAX_PATH], dt_tile[16], dt_style[16];
static int dt_had_tile, dt_had_style;
#define DT_KEY "Control Panel\\Desktop"

static int near_(COLORREF a, COLORREF b)
{
    int d0 = GetRValue(a) - GetRValue(b), d1 = GetGValue(a) - GetGValue(b), d2 = GetBValue(a) - GetBValue(b);
    return d0 > -24 && d0 < 24 && d1 > -24 && d1 < 24 && d2 > -24 && d2 < 24;
}

static COLORREF dt_pixel(int x, int y)
{
    UpdateWindow(desk);
    HDC dc = GetDC(desk);
    COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(desk, dc);
    return c;
}

static int is_red(COLORREF c) { return GetRValue(c) >= 200 && GetGValue(c) < 64 && GetBValue(c) < 64; }
static int is_green(COLORREF c) { return GetGValue(c) >= 200 && GetRValue(c) < 64 && GetBValue(c) < 64; }

static int dt_set(const char *tile, const char *style)
{
    return reg_write(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", tile) &&
           reg_write(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", style) &&
           SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, dt_path, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
}

static void desk_tick(void)
{
    int y = scr_h - BAR_H - 6;          /* below the desktop items, above the bar */
    int xt = (scr_w - 40) & ~3;         /* tile: x % 4 is 0 there */
    switch (desk_test_step++) {
    case 0: {
        static const BYTE bmp[78] = {
            'B', 'M', 78, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
            40, 0, 0, 0, 4, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0, 0, 0, 0, 0, 24, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0,
            0, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0,
        };
        DWORD n;
        scpy(dt_path, exedir, sizeof dt_path);
        scat(dt_path, "W98RWWP.BMP", sizeof dt_path);
        HANDLE f = CreateFileA(dt_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        int ok = f != INVALID_HANDLE_VALUE && WriteFile(f, bmp, sizeof bmp, &n, NULL) && n == sizeof bmp;
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (!ok) { test_end(30, "cannot write the test picture"); return; }
        if (!SystemParametersInfoA(SPI_GETDESKWALLPAPER, sizeof dt_old, dt_old, 0)) { test_end(31, "SPI_GETDESKWALLPAPER failed"); return; }
        dt_had_tile = reg_read(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", dt_tile, sizeof dt_tile);
        dt_had_style = reg_read(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", dt_style, sizeof dt_style);
        if (!dt_set("1", "0")) { test_end(31, "SPI_SETDESKWALLPAPER failed"); return; }
        char got[MAX_PATH];
        if (!SystemParametersInfoA(SPI_GETDESKWALLPAPER, sizeof got, got, 0) || !sieq(got, dt_path)) { test_end(31, "SPI_GETDESKWALLPAPER: not the new picture"); return; }
        if (!reg_read(HKEY_CURRENT_USER, DT_KEY, "Wallpaper", got, sizeof got) || !sieq(got, dt_path)) { test_end(31, "Wallpaper not in the registry"); return; }
        if (!wp_loaded || wp_style != WP_TILE) { test_end(32, "WM_SETTINGCHANGE did not load the tiled picture"); return; }
        if (!is_red(dt_pixel(xt + 1, y)) || !is_green(dt_pixel(xt + 2, y))) { test_end(33, "the tiled wallpaper is not on the screen"); return; }
        return;
    }
    case 1: {
        if (!dt_set("0", "0")) { test_end(31, "SPI_SETDESKWALLPAPER failed"); return; }
        int x0 = (scr_w - 4) / 2, y0 = (scr_h - 2) / 2;
        if (!wp_loaded || wp_style != WP_CENTER) { test_end(32, "no centred picture"); return; }
        if (!near_(dt_pixel(xt + 1, y), GetSysColor(COLOR_BACKGROUND))) { test_end(34, "no background colour around the centred picture"); return; }
        if (!is_red(dt_pixel(x0, y0)) || !is_green(dt_pixel(x0 + 3, y0 + 1))) { test_end(34, "the centred picture is not in the middle"); return; }
        return;
    }
    case 2:
        if (!dt_set("0", "2")) { test_end(31, "SPI_SETDESKWALLPAPER failed"); return; }
        if (!wp_loaded || wp_style != WP_STRETCH) { test_end(32, "no stretched picture"); return; }
        if (!is_red(dt_pixel(scr_w * 3 / 8, y)) || !is_green(dt_pixel(scr_w * 5 / 8, y))) { test_end(35, "the stretched picture does not cover the screen"); return; }
        return;
    case 3:     /* the user's settings back */
        reg_write(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", dt_had_tile ? dt_tile : NULL);
        reg_write(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", dt_had_style ? dt_style : NULL);
        SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, dt_old, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        DeleteFileA(dt_path);
        if (!dt_old[0] && wp_loaded) { test_end(36, "the wallpaper did not go away"); return; }
        /* the shortcut menu of the empty desktop; ticks go on inside it */
        PostMessageA(desk, WM_CONTEXTMENU, (WPARAM)desk, MAKELPARAM(xt - 40, y - 40));
        return;
    case 4:
        if (!deskmenu_open || !deskmenu_last) { test_end(37, "a right click on the desktop opened no menu"); return; }
        if (GetMenuItemCount(deskmenu_last) != 6 || GetMenuItemID(deskmenu_last, 0) != DM_ARRANGE ||
            GetMenuItemID(deskmenu_last, 3) != DM_REFRESH || GetMenuItemID(deskmenu_last, 5) != DM_PROPERTIES) {
            test_end(37, "the desktop menu has not Arrange Icons, Refresh and Properties");
            return;
        }
        EndMenu();
        return;
    default:
        if (deskmenu_open) {
            if (desk_test_step > 50) test_end(38, "the desktop menu did not close");
            return;
        }
        desk_test_done = 1;
        return;
    }
}

static void run_registry(int before_desktop)
{
    if (!reg_link()) return;
    if (before_desktop) {
        run_key_values(HKEY_LOCAL_MACHINE, runonce_key, 1, 1);
        return;
    }
    run_key_values(HKEY_LOCAL_MACHINE, run_key, 0, 0);
    run_key_values(HKEY_CURRENT_USER, run_key, 0, 0);
    run_key_values(HKEY_CURRENT_USER, runonce_key, 1, 0);
}

/* ---- startup ------------------------------------------------------------ */

static ATOM reg(const char *name, WNDPROC proc, UINT style, int bg)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.style = style;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = bg ? (HBRUSH)(INT_PTR)(bg + 1) : NULL;
    wc.lpszClassName = name;
    return RegisterClassA(&wc);
}

/* SYSTEM.INI's [boot] drivers= with more than what every Windows 98 has
 * there (mmsystem.dll, power.drv): the message server (W16RUN /MSGSRV,
 * w16/msgsrv16.c) loads them; the programs that start after this may need
 * them loaded, so they wait for that however long it takes, as in Windows
 * 98: a driver may show a message (BatteryScope's SBS.DRV does, and its
 * program started meanwhile hung in the driver). The desktop works on. */
static void boot_drivers(void)
{
    static char line[1024];
    int want = 0;
    GetPrivateProfileStringA("boot", "drivers", "", line, sizeof line, "system.ini");
    for (char *p = line; *p;) {
        char *name = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
        if (*p) *p++ = 0;
        want |= *name && lstrcmpiA(name, "mmsystem.dll") && lstrcmpiA(name, "power.drv");
    }
    if (!want) return;
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, "W98RW_MsgSrvReady");
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char cmd[] = "W16RUN.EXE /MSGSRV";
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        HANDLE h[2] = { ready, pi.hProcess };
        while (MsgWaitForMultipleObjects(2, h, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 2) {
            MSG msg;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    PostQuitMessage((int)msg.wParam);
                    goto out;
                }
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }
    out:
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(ready);
}

static RECT oldwork;

void __stdcall start(void)
{
    inst = GetModuleHandleA(NULL);
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't' && (!p[2] || p[2] == ' ')) testmode = 1;
    if (FindWindowA("Shell_TrayWnd", SHELL_TITLE)) ExitProcess(1);   /* one shell only */
    langid = GetUserDefaultLangID();
    load_ini();
    if (!testmode) run_registry(1);
    start_label = shell_str("Start", IDS_START, "Start");

    scr_w = GetSystemMetrics(SM_CXSCREEN);
    scr_h = GetSystemMetrics(SM_CYSCREEN);
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!font) font = (HFONT)GetStockObject(SYSTEM_FONT);
    LOGFONTA lf;
    boldfont = NULL;
    if (GetObjectA(font, sizeof lf, &lf)) {
        lf.lfWeight = FW_BOLD;
        boldfont = CreateFontIndirectA(&lf);
    }
    if (!boldfont) boldfont = font;

    if (!reg("Progman", desk_proc, CS_DBLCLKS, 0) || !reg("Shell_TrayWnd", bar_proc, CS_DBLCLKS, 0) ||
        !reg("W98RWTip", tip_proc, CS_SAVEBITS, 0) ||
        !reg("W98RWRun", run_proc, 0, COLOR_3DFACE) || !reg("W98RWTest", DefWindowProcA, 0, COLOR_WINDOW))
        ExitProcess(2);

    desk = CreateWindowExA(WS_EX_TOOLWINDOW, "Progman", "Program Manager", WS_POPUP | WS_CLIPCHILDREN,
                           0, 0, scr_w, scr_h, NULL, NULL, inst, NULL);
    bar = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, "Shell_TrayWnd", SHELL_TITLE, WS_POPUP,
                          0, scr_h - BAR_H, scr_w, BAR_H, NULL, NULL, inst, NULL);
    if (!desk || !bar) ExitProcess(3);
    /* Alt+Tab from a full-screen game with no other window goes there */
    BOOL (WINAPI *name_desk)(HWND) = (BOOL (WINAPI *)(HWND))(void *)GetProcAddress(GetModuleHandleA("USER32.DLL"), "SetShellWindow");
    if (name_desk && !testmode) name_desk(desk);

    if (testmode) place_key = "Software\\win98rw\\DeskTest";
    load_icons();
    desk_folder();
    icons_layout();
    places_prune();
    startmenu = start_build();
    bg_load();
    wp_load();

    SystemParametersInfoA(SPI_GETWORKAREA, 0, &oldwork, 0);
    RECT work = { 0, 0, scr_w, scr_h - BAR_H };
    SystemParametersInfoA(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);

    /* Event-driven task list when USER32 offers the shell hook */
    HMODULE user = GetModuleHandleA("USER32.DLL");
    BOOL (WINAPI *hook)(HWND) = user ? (BOOL (WINAPI *)(HWND))(void *)GetProcAddress(user, "RegisterShellHookWindow") : NULL;
    if (hook && hook(bar)) shellhook_msg = RegisterWindowMessageA("SHELLHOOK");
    dosmode_msg = RegisterWindowMessageA("W98RW_DosMode");
    poll_tasks();
    if (!shellhook_msg) SetTimer(bar, TIMER_POLL, 1000, NULL);

    /* Ctrl+Alt+Del: USER32's Close Program window, in a thread of its own
     * that runs even while the taskbar's thread does not */
    LPTHREAD_START_ROUTINE cp = user ? (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(user, "W98RW_CloseProgramThread") : NULL;
    DWORD cp_tid;
    HANDLE cp_thread = cp ? CreateThread(NULL, 0, cp, NULL, 0, &cp_tid) : NULL;
    if (cp_thread) CloseHandle(cp_thread);
    /* APM: USER32's power thread tells the programs (WM_POWERBROADCAST)
     * and answers the BIOS's standby and suspend requests */
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    DWORD (WINAPI *apm_ver)(void) = k32 ? (DWORD (WINAPI *)(void))(void *)GetProcAddress(k32, "W98RW_ApmVersion") : NULL;
    have_apm = apm_ver && apm_ver() != 0;
    LPTHREAD_START_ROUTINE pw = have_apm && user ? (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(user, "W98RW_PowerThread") : NULL;
    HANDLE pw_thread = pw ? CreateThread(NULL, 0, pw, NULL, 0, &cp_tid) : NULL;
    if (pw_thread) CloseHandle(pw_thread);
    power_read();
    clock_arm();
    desk_watch();
    SetTimer(bar, TIMER_WATCH, 1000, NULL);

    SetWindowPos(desk, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ShowWindow(bar, SW_SHOWNA);
    UpdateWindow(desk);
    UpdateWindow(bar);

    /* the programs that were running put their icons back, as after
     * Explorer's restart in Windows 98 */
    taskbar_created_msg = RegisterWindowMessageA("TaskbarCreated");
    SendNotifyMessageA(HWND_BROADCAST, taskbar_created_msg, 0, 0);

    /* setup programs make their program group by DDE to "PROGMAN", as
     * they did with Program Manager: SHELL32 answers it in this thread */
    HMODULE sh32 = LoadLibraryA("SHELL32.DLL");
    void (WINAPI *dde_init)(BOOL) = sh32 ? (void (WINAPI *)(BOOL))(void *)GetProcAddress(sh32, "ShellDDEInit") : NULL;
    if (dde_init) dde_init(TRUE);

    if (testmode) SetTimer(bar, TIMER_TEST, 300, NULL);

    /* The registry's Run entries and the programs listed in [Startup] run
     * once the desktop is up */
    if (!testmode) {
        boot_drivers();
        run_registry(0);
    }
    int i = testmode ? -1 : ini_section("Startup");
    for (; i >= 0 && i < nlines && lines[i][0] != '['; i++) {
        char *v = ini_value(lines[i]);
        if (v && lines[i][0] != '-') launch(v);
    }

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (runwnd && msg.message == WM_KEYDOWN && (msg.hwnd == run_edit || GetParent(msg.hwnd) == runwnd)) {
            if (msg.wParam == VK_RETURN) { SendMessageA(runwnd, WM_COMMAND, RUN_OK, 0); continue; }
            if (msg.wParam == VK_ESCAPE) { SendMessageA(runwnd, WM_COMMAND, RUN_CANCEL, 0); continue; }
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (dde_init) dde_init(FALSE);
    SystemParametersInfoA(SPI_SETWORKAREA, 0, &oldwork, SPIF_SENDCHANGE);
    ExitProcess((UINT)msg.wParam);
}
