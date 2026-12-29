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
#include <shlobj.h>
#include "shellres.h"
#define APP_STRINGS (IDS_SHELL_LAST + 1)
#include "../apps/app.h"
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

#define SHELL_TITLE "win98rw shell"   /* tells our taskbar from another shell's */
#define BAR_H 28            /* taskbar height, as in Windows 98 */
#define MAX_TASKS 64
#define MAX_CMDS 512
#define IDM_FIRST 100          /* menu command ids: IDM_FIRST + index into cmds */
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

static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

static int sieq(const char *a, const char *b)
{
    for (; up(*a) == up(*b); a++, b++)
        if (!*a) return 1;
    return 0;
}

/* do the n characters of s end in one of the extensions of list, as in
 * ".EXE.COM" (in capitals, three letters each)? */
static int ends_in(const char *s, int n, const char *list)
{
    for (; n > 4 && *list; list += 4) {
        int k = 0;
        while (k < 4 && up(s[n - 4 + k]) == list[k]) k++;
        if (k == 4) return 1;
    }
    return 0;
}

static int has_ext(const char *s, const char *list) { return ends_in(s, slen(s), list); }

/* appends s to d (size max) */
static void scat(char *d, const char *s, int max)
{
    int n = slen(d);
    if (n < max) scpy(d + n, s, max - n);
}

/* d (size MAX_PATH) = dir\\name */
static char *path_in(char *d, const char *dir, const char *name)
{
    int n = slen(dir);
    scpy(d, dir, MAX_PATH);
    if (n && dir[n - 1] != '\\') scat(d, "\\", MAX_PATH);
    scat(d, name, MAX_PATH);
    return d;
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

static int has_file(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

/* ---- functions of other DLLs --------------------------------------------- */
/* We import KERNEL32, USER32 and GDI32 only. SHELL32 and ADVAPI32 are
 * loaded when first needed, and the desktop comes up without them. */

/* a special folder of SHELL32's (MAX_PATH bytes); 0 without one */
static int folder_path(int csidl, char *out, BOOL make)
{
    __typeof__(&SHGetSpecialFolderPathA) special = DLLFN("SHELL32.DLL", SHGetSpecialFolderPathA);
    return special && special(NULL, out, csidl, make);
}

/* ADVAPI32's registry functions, once reg_link has found them */
#define REG_FUNCTIONS(f) f(RegOpenKeyExA) f(RegEnumValueA) f(RegDeleteValueA) f(RegQueryValueExA) \
                         f(RegCloseKey) f(RegCreateKeyA) f(RegSetValueExA)
#define f(name) static __typeof__(&name) p##name;
REG_FUNCTIONS(f)
#undef f

static int reg_link(void)
{
    static int linked = -1;
    if (linked < 0) {
        linked = 1;
#define f(name) p##name = DLLFN("ADVAPI32.DLL", name); linked &= p##name != NULL;
        REG_FUNCTIONS(f)
#undef f
    }
    return linked;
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
    if (!reg_link() || pRegCreateKeyA(root, sub, &k)) return 0;
    LONG e = v ? pRegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, (DWORD)slen(v) + 1) : pRegDeleteValueA(k, name);
    pRegCloseKey(k);
    return !e || !v;
}

/* ---- icons (shell.rc, pictures in icons/) ------------------------------ */

static HICON res_icon(int id, int size)
{
    return LoadImageA(inst, MAKEINTRESOURCEA(id), IMAGE_ICON, size, size, LR_SHARED);
}

static void icon16(HDC dc, int x, int y, HICON h) { DrawIconEx(dc, x, y, h, 16, 16, 0, NULL, DI_NORMAL); }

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

/* the Start menu without SHELL.INI, in our language */
static void default_ini(void)
{
    const char *part[] = {
        "[Start]\n", str(IDS_PROGRAMS), "==>Programs\n-\n", str(IDS_MS_DOS_PROMPT), "=@dos\n-\n",
        str(IDS_RUN_ITEM), "=@run\n", str(IDS_STANDBY_ITEM), "=@standby\n",
        str(IDS_SHUT_DOWN_ITEM), "=@exit\n[Programs]\n",
    };
    for (unsigned i = 0; i < sizeof part / sizeof *part; i++) scat(ini, part[i], sizeof ini);
}

static void load_ini(void)
{
    char path[MAX_PATH];
    GetModuleFileNameA(NULL, exedir, sizeof exedir);
    *(char *)base_name(exedir) = 0;
    HANDLE h = CreateFileA(path_in(path, exedir, "SHELL.INI"), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    if (h != INVALID_HANDLE_VALUE) {
        ReadFile(h, ini, sizeof ini - 1, &got, NULL);
        CloseHandle(h);
    }
    if (!got) {
        default_ini();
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
    for (; *name; l++, name++)
        if (up(*l) != up(*name)) return 0;
    if (l[0] == ']' && !l[1]) return 1;
    if (l[0] != '.') return 0;
    DWORD id = 0;
    for (int k = 1; k <= 4; k++) {
        char c = up(l[k]);
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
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
static const char *shell_str(const char *key, UINT id)
{
    return ini_get("Shell", key, str(id));
}

/* ---- commands ----------------------------------------------------------- */

static const char *cmds[MAX_CMDS];
static int ncmds;
static HWND desk, bar, runwnd;
static int testmode;             /* SHELL /T */
static void wp_load(void);
static int wp_loaded;            /* a wallpaper is set (wp_bmp, below) */

static void launch(const char *cmd);

/* the item id of a menu was chosen */
static void run_cmd(int id)
{
    if (id >= IDM_FIRST && id < IDM_FIRST + ncmds) launch(cmds[id - IDM_FIRST]);
}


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
        for (end = -1; ; n++) {
            if (cmd[n] && cmd[n] != ' ') continue;
            if (end < 0) end = n;               /* the first blank */
            if (ends_in(cmd, n, ".EXE.COM.BAT.PIF")) { end = n; break; }
            if (!cmd[n]) break;
        }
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
    fmt1(msg, sizeof msg, str(IDS_NO_MEMORY), name);
    MessageBoxA(bar, msg, name, MB_OK | MB_ICONEXCLAMATION);
}

/* the "starting" pointer until the program looks for input (USER32's
 * start feedback, as Windows shows it for programs started from the shell) */
static void start_feedback(DWORD pid)
{
    void (WINAPI *feedback)(DWORD) = dll_fn("USER32.DLL", "W98RW_StartFeedback");
    if (feedback) feedback(pid);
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

static int start_program(char *line, const char *dir, const char *cmd)
{
    PROCESS_INFORMATION pi;
    if (!spawn(NULL, line, dir[0] ? dir : NULL, &pi)) return 0;
    start_feedback(pi.dwProcessId);
    start_watch(pi.hProcess, cmd);
    return 1;
}

static void message(HWND owner, UINT id, const char *name)
{
    char msg[MAX_PATH * 2 + 256];
    fmt1(msg, sizeof msg, str(id), name);
    MessageBoxA(owner, msg, str(IDS_ERROR_TITLE), MB_OK | MB_ICONEXCLAMATION);
}

static void run_dialog(void);

static void launch(const char *cmd)
{
    if (!cmd || !*cmd) return;
    if (sieq(cmd, "@run")) { run_dialog(); return; }
    if (sieq(cmd, "@exit")) {
        if (MessageBoxA(bar, shell_str("ExitQuestion", IDS_EXIT_QUESTION),
                        shell_str("ExitTitle", IDS_EXIT_TITLE),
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
        HWND (WINAPI *open_dos)(LPCSTR) = dll_fn("DOSPRMPT.DLL", "DosPromptOpen");
        if (open_dos && open_dos(NULL))
            return;
        cmd = "COMMAND.COM";        /* no window: full screen, as before */
    }
    /* A shortcut or a document of the Start Menu folder (a path with no
     * arguments that is not a program): opened as Windows opens it */
    if (cmd[0] && cmd[1] == ':' && slen(cmd) > 4 && !has_ext(cmd, ".EXE.COM.BAT") && has_file(cmd)) {
        __typeof__(&ShellExecuteA) exec = DLLFN("SHELL32.DLL", ShellExecuteA);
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
    if (start_program(line, pdir, cmd)) return;
    DWORD err = GetLastError();
    if (cmd[0] != '\\' && cmd[1] != ':') {
        scpy(line, exedir, sizeof line);
        scat(line, cmd, sizeof line);
        if (start_program(line, exedir, cmd)) return;
    }
    if (err == ERROR_NOT_ENOUGH_MEMORY || err == ERROR_OUTOFMEMORY) {
        static char name[64];
        prog_name(cmd, name, sizeof name);
        no_memory_box(name);
        return;
    }
    message(bar, IDS_CANNOT_RUN, cmd);
}

/* The Start menu's 16x16 icons (USER32 asks for them with WM_DRAWITEM,
 * HBMMENU_CALLBACK): what each item runs or the submenu's section, the
 * icon found the first time it is drawn (a program's own is read from
 * its EXE). */
static HICON item_icon(const char *cmd, int size, int menu);
#define MAX_MICONS 512
static struct { const char *cmd; HICON h; } micons[MAX_MICONS];
static int nmicons;

/* adds an item called name that runs cmd, or with sub the submenu */
static void menu_add(HMENU m, const char *name, const char *cmd, HMENU sub)
{
    MENUITEMINFOA mi = { .cbSize = sizeof mi, .fMask = MIIM_BITMAP | MIIM_DATA, .hbmpItem = HBMMENU_CALLBACK };
    if (sub) {
        if (GetMenuItemCount(sub) == 0) AppendMenuA(sub, MF_GRAYED, 0, str(IDS_EMPTY));
        AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, name);
    } else {
        if (ncmds >= MAX_CMDS) return;
        cmds[ncmds] = cmd;
        AppendMenuA(m, MF_STRING, IDM_FIRST + ncmds++, name);
    }
    if (nmicons >= MAX_MICONS) return;
    micons[nmicons].cmd = cmd;
    micons[nmicons].h = NULL;       /* the menu was built again: from icache */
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
    icon16(di->hDC, di->rcItem.left, di->rcItem.top + (di->rcItem.bottom - di->rcItem.top - 16) / 2, micons[i].h);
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

/* "dir\\name" in fpool, or with dir NULL the name alone */
static char *fpool_add(const char *dir, const char *name)
{
    int nd = dir ? slen(dir) + 1 : 0, nn = slen(name) + 1;
    if (fpool_n + nd + nn > (int)sizeof fpool || nd + nn > MAX_PATH) return NULL;
    char *p = fpool + fpool_n;
    if (dir) {
        memcpy(p, dir, nd - 1);
        p[nd - 1] = '\\';
    }
    memcpy(p + nd, name, nn);
    fpool_n += nd + nn;
    return p;
}

#define MAXICONS 128            /* the desktop's items */
struct item {
    const char *name, *cmd;
    HICON h;
    POINT pos;                  /* the top left corner of its place on the screen */
    POINT home;                 /* the place kept for it (icons_layout) */
    FILETIME time;              /* a Desktop folder's file: when it was written, and its size in that */
    char kept;                  /* home holds one */
    char dir;                   /* a folder: items can be dropped on it */
};
static struct item items[MAXICONS];
static int nicons, nini;        /* all, and those of SHELL.INI, which come first */
static int icon_sel = -1;       /* the selected one */
static void desk_folder(void);
static void desk_watch(void);
static void icons_layout(void);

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
    return ends_in(n, l, ".LNK.PIF.URL") ? l - 4 : l;
}

static int is_shortcut(const char *n) { return shown_len(n) != slen(n); }

static int name_before(const char *a, const char *b)
{
    int la = shown_len(a), lb = shown_len(b);
    for (int i = 0;; i++) {
        char x = i < la ? up(a[i]) : 0, y = i < lb ? up(b[i]) : 0;
        if (x != y) return (unsigned char)x < (unsigned char)y;
        if (!x) return 0;
    }
}

/* a file or folder that Windows does not show */
static int is_hidden(const WIN32_FIND_DATAA *fd)
{
    return (fd->dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) || sieq(fd->cFileName, "desktop.ini");
}

static void folder_menu(HMENU m, const char *dir, int depth)
{
    enum { MAXN = 64 };
    static char pat[MAX_PATH];
    char *names[MAXN];
    int dirs[MAXN], n = 0;
    if (depth > 6 || slen(dir) + 4 >= MAX_PATH) return;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path_in(pat, dir, "*"), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.' || is_hidden(&fd) || n >= MAXN) continue;
        char *nm = fpool_add(NULL, fd.cFileName);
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
        char *full = fpool_add(dir, names[i]);
        if (!full) break;
        if (dirs[i]) {
            HMENU sub = CreatePopupMenu();
            if (!sub) break;
            folder_menu(sub, full, depth + 1);
            menu_add(m, names[i], "=>", sub);
        } else {
            names[i][shown_len(names[i])] = 0;
            menu_add(m, names[i], full, NULL);
        }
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
            if (sub) menu_add(m, name, v, sub);
        } else if (!sieq(v, "@standby") || have_apm) {      /* no APM: the machine cannot sleep */
            menu_add(m, name, v, NULL);
        }
    }
    char dir[MAX_PATH];
    if (sieq(section, "Programs") && folder_path(CSIDL_PROGRAMS, dir, FALSE)) {    /* and the Start Menu's Programs folder */
        int n = GetMenuItemCount(m);
        folder_menu(m, dir, 0);
        if (n > 0 && GetMenuItemCount(m) > n) InsertMenuA(m, (UINT)n, MF_BYPOSITION | MF_SEPARATOR, 0, NULL);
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

/* Windows 95 3D frame, as a button's */
static void edge(HDC dc, int x, int y, int w, int h, UINT kind)
{
    RECT r = { x, y, x + w, y + h };
    DrawEdge(dc, &r, kind, BF_RECT | BF_SOFT);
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
static int key_task = -1;    /* the task button that has the keyboard (Win+Tab) */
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

/* the bar's parts have other widths now */
static void bar_changed(void)
{
    bar_metrics_ok = 0;
    InvalidateRect(bar, NULL, FALSE);
}

/* the clock's box needs painting */
static void clock_changed(void)
{
    RECT r;
    GetClientRect(bar, &r);
    r.left = r.right - clock_w - 2;
    InvalidateRect(bar, &r, FALSE);
}

/* the icons changed: the whole bar when the box's width changed (the task
 * buttons get another width), else only the box */
static void tray_changed(int width)
{
    if (width) bar_changed();
    else clock_changed();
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

static int task_find(HWND w)
{
    int i = 0;
    while (i < ntasks && tasks[i] != w) i++;
    return i < ntasks ? i : -1;
}

/* a window USER32 named in a shell hook message. USER32 has checked that it
 * gets a button; what the program did to it since comes in later messages */
static void task_add(HWND w)
{
    if (w == desk || w == bar || w == runwnd || !IsWindow(w) || task_find(w) >= 0) return;
    if (ntasks < MAX_TASKS) tasks[ntasks++] = w;
}

static void task_remove(HWND w)
{
    int i = task_find(w);
    if (i < 0) return;
    if (key_task >= i) key_task--;
    for (ntasks--; i < ntasks; i++) tasks[i] = tasks[i + 1];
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
    for (int j = nscan - 1; j >= 0; j--)        /* EnumWindows is top first */
        if (task_find(scan[j]) < 0 && ntasks < MAX_TASKS) { tasks[ntasks++] = scan[j]; changed = 1; }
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
        edge(dc, 2, y, start_w, bh, start_down ? EDGE_SUNKEN : EDGE_RAISED);
        int d = start_down ? 1 : 0;
        icon16(dc, 5 + d, y + (bh - 16) / 2 + d, res_icon(IDI_START, 16));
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
        edge(dc, x, y, task_w, bh, down ? EDGE_SUNKEN : EDGE_RAISED);
        char t[128];
        GetWindowTextA(tasks[i], t, sizeof t);
        icon16(dc, x + 4 + down, y + (bh - 16) / 2 + down, task_icon(tasks[i]));
        if (down) SelectObject(dc, boldfont);
        text(dc, t, x + 23 + down, y + down, task_w - 27, bh, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS);
        if (down) SelectObject(dc, font);
        if (i == key_task) {
            RECT f = { x + 3, y + 3, x + task_w - 3, y + bh - 3 };
            DrawFocusRect(dc, &f);
        }
    }

    /* Clock */
    int cx = w - clock_w - 2;
    if (touches(clip, cx, clock_w)) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char c[32];
        clock_text(&st, c, sizeof c);
        edge(dc, cx, y, clock_w, bh, BDR_SUNKENOUTER);
        for (int k = 0, i; (i = tray_at_place(k)) >= 0; k++)
            icon16(dc, cx + 4 + k * TRAY_SLOT, y + (bh - 16) / 2, tray[i].icon);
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
            icon16(dc, cx + 5 + (lang_w - 5 - 16) / 2, y + (bh - 16) / 2, res_icon(lang == LANG_RUSSIAN ? IDI_LANG_RU : IDI_LANG_EN, 16));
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
        fmt1(b, n, power.ACLineStatus == 1 ? str(IDS_BATTERY_AC) : str(IDS_BATTERY_LEFT), pc);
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
    int i = task_find(t);
    RECT r;
    if (i < 0) return;
    GetClientRect(bar, &r);
    r.left = task_x + i * task_slot;
    r.right = r.left + task_slot;
    InvalidateRect(bar, &r, FALSE);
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
    run_cmd(id);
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

/* ---- the Windows key's combinations ------------------------------------
 * As in Windows 98 SE (docs/testing/shell.md, "The Windows key"; Win+D is
 * our addition), where the
 * shell registers them as hot keys. The key alone is USER32's: it sends
 * SC_TASKLIST. Win+F (Find) and Win+F1 (Help) have nothing to open here, so
 * those keys go to the program. */
#ifndef MOD_WIN
#define MOD_WIN 8
#endif
enum { WK_RUN = 1, WK_FILES, WK_SYSTEM, WK_MINIMIZE, WK_UNDO, WK_DESKTOP, WK_NEXT, WK_BACK };
static const struct { BYTE id, mods, vk; } win_keys[] = {
    { WK_RUN, MOD_WIN, 'R' }, { WK_FILES, MOD_WIN, 'E' }, { WK_SYSTEM, MOD_WIN, VK_PAUSE },
    { WK_MINIMIZE, MOD_WIN, 'M' }, { WK_UNDO, MOD_WIN | MOD_SHIFT, 'M' }, { WK_DESKTOP, MOD_WIN, 'D' },
    { WK_NEXT, MOD_WIN, VK_TAB }, { WK_BACK, MOD_WIN | MOD_SHIFT, VK_TAB },
};

static HWND put_away[MAX_TASKS];        /* minimized by Win+M or Win+D, the lowest first */
static int nput_away;

/* Minimizes the task windows, also those without a minimize box, the lowest
 * first, and gives the desktop the keyboard. Returns how many. A program
 * that does not respond keeps its windows. */
static int minimize_all(void)
{
    int n = 0, kept = 0;
    nscan = 0;
    EnumWindows(enum_proc, 0);
    for (int i = 0; i < nput_away; i++)
        if (IsWindow(put_away[i]) && IsIconic(put_away[i])) put_away[kept++] = put_away[i];
    nput_away = kept;
    for (int i = nscan - 1; i >= 0; i--) {
        HWND w = scan[i];
        if (IsIconic(w) || IsHungAppWindow(w)) continue;
        if (!n++) SetForegroundWindow(desk);
        ShowWindow(w, SW_SHOWMINNOACTIVE);
        if (nput_away < MAX_TASKS) put_away[nput_away++] = w;
    }
    if (n) {
        active = NULL;
        tasks_changed(0);
    }
    return n;
}

static void minimize_undo(void)
{
    HWND top = NULL;
    for (int i = 0; i < nput_away; i++) {
        HWND w = put_away[i];
        if (!IsWindow(w) || !IsIconic(w) || IsHungAppWindow(w)) continue;
        ShowWindow(w, SW_RESTORE);
        top = w;
    }
    nput_away = 0;
    if (top) SetForegroundWindow(top);
}

/* the keyboard goes to task button i, -1 for none */
static void key_task_set(int i)
{
    int was = key_task;
    key_task = i;
    if (was >= 0 && was < ntasks) task_changed(tasks[was]);
    if (i >= 0) task_changed(tasks[i]);
}

static void key_task_step(int by)
{
    if (!ntasks) return;
    int at = task_find(active);
    if (key_task >= 0) at = (key_task + ntasks + by) % ntasks;
    SetForegroundWindow(bar);
    key_task_set(at < 0 ? 0 : at);
}

/* a key while a task button has the keyboard */
static void key_task_key(WPARAM vk)
{
    if (key_task < 0) return;
    HWND w = tasks[key_task];
    switch (vk) {
    case VK_LEFT: case VK_UP: key_task_step(-1); break;
    case VK_RIGHT: case VK_DOWN: key_task_step(1); break;
    case VK_ESCAPE:
        w = active;
        if (!w || IsIconic(w)) w = desk;
        /* fall through */
    case VK_RETURN: case VK_SPACE:
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        break;
    }
}

static void win_key(int id)
{
    if (start_down) {                   /* the menu closes first */
        EndMenu();
        PostMessageA(bar, WM_HOTKEY, (WPARAM)id, 0);
        return;
    }
    switch (id) {
    case WK_RUN: launch("@run"); break;
    case WK_FILES: launch("FM.EXE"); break;
    case WK_SYSTEM: launch("CONTROL.EXE devices"); break;
    case WK_MINIMIZE: minimize_all(); break;
    case WK_UNDO: minimize_undo(); break;
    case WK_DESKTOP: if (!minimize_all()) minimize_undo(); break;
    case WK_NEXT: key_task_step(1); break;
    case WK_BACK: key_task_step(-1); break;
    }
}

static int bar_behind;
#define W98RW_HSHELL_FULLSCREEN 0x7F01     /* USER32's (w32/user32/user.h) */
#define W98RW_HSHELL_WINDOWED 0x7F02


static int covers_screen(HWND w)
{
    RECT r;
    return IsWindowVisible(w) && !IsIconic(w) && GetWindowRect(w, &r) && r.left <= 0 && r.top <= 0 &&
           r.right >= GetSystemMetrics(SM_CXSCREEN) && r.bottom >= GetSystemMetrics(SM_CYSCREEN);
}

static HWND over_screen;        /* the last window that covered the screen */

/* The bar goes behind a window that covers the whole screen (a full-screen
 * game) and stays there while that window covers it, also when a dialog, a
 * message of InstallShield's setup programs or another program is active,
 * until the bar itself is activated, as Windows 98's taskbar does
 * (SCRPROBE /B /S). Checked on activation, when USER32 says that a window
 * grew to the screen or left it, and with the clock. */
static void bar_fullscreen_check(void)
{
    HWND f = GetForegroundWindow();
    for (HWND o = f; o && o != bar && o != desk; o = GetWindow(o, GW_OWNER))
        if (covers_screen(o)) {
            over_screen = o;
            break;
        }
    int cover = f != bar && covers_screen(over_screen);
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

static void runonce_check(void);
static void test_tick(void);

/* a left click on the bar at x: Start, the keyboard layout or a task */
static void bar_click(HWND w, int x)
{
    if (x < 2 + start_w) { open_start(); return; }
    RECT cr;
    GetClientRect(w, &cr);
    int lx = cr.right - 2 - clock_w + tray_w;
    if (lang_w && x >= lx && x < lx + lang_w) {
        ActivateKeyboardLayout((HKL)HKL_NEXT, 0);
        bar_changed();
        return;
    }
    if (x >= task_x && task_slot > 0) {
        int i = (x - task_x) / task_slot;
        if (i < ntasks && (x - task_x) % task_slot < task_w) task_click(i);
    }
}

static LRESULT CALLBACK bar_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE)
        bar_fullscreen_check();     /* Start over a full-screen window: the bar comes to the front */
    if (m == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)
        key_task_set(-1);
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
            if (t != bar && t != desk) over_screen = t;
            /* fall through */
        case W98RW_HSHELL_WINDOWED: bar_fullscreen_check(); return 0;
        case HSHELL_REDRAW: task_icon_forget(t); task_changed(t); return 0;
        case HSHELL_LANGUAGE: bar_changed(); return 0;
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
    case WM_HOTKEY:
        win_key((int)wp);
        return 0;
    case WM_KEYDOWN:
        key_task_key(wp);
        return 0;
    case WM_SETTINGCHANGE:      /* the time format may be another one */
        bar_changed();
        break;
    case WM_POWERBROADCAST:     /* mains, battery, waking: the battery again */
        if (power_read()) bar_changed();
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
        switch (wp) {
        case TIMER_CLOCK:
            clock_arm();
            tray_sweep();
            bar_fullscreen_check();
            if (power_read()) bar_changed();
            clock_changed();
            break;
        case TIMER_FS:
            KillTimer(w, wp);
            bar_fullscreen_check();
            break;
        case TIMER_DESK:
            KillTimer(w, wp);
            desk_folder();
            break;
        case TIMER_TIP:
            KillTimer(w, wp);
            tip_show();
            break;
        case TIMER_WATCH: desk_watch(); break;
        case TIMER_START: starts_check(); break;
        case TIMER_RUNONCE: runonce_check(); break;
        case TIMER_POLL: if (poll_tasks()) tasks_changed(0); break;
        case TIMER_TEST: test_tick(); break;
        }
        return 0;
    case WM_SYSCOMMAND:         /* Ctrl+Esc: USER sends SC_TASKLIST to the shell */
        if ((wp & 0xfff0) == SC_TASKLIST) { open_start(); return 0; }
        break;
    case WM_COMMAND:
        run_cmd(LOWORD(wp));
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

/* SHELL32's icon for a file: its type's, a program's own, a shortcut's */
static HICON file_icon(const char *path, UINT flags)
{
    __typeof__(&SHGetFileInfoA) info = DLLFN("SHELL32.DLL", SHGetFileInfoA);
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
    if (cmd[0] && cmd[1] == ':' && has_ext(cmd, ".LNK.URL.TXT.RTF.HLP.DOC")) {
        /* a shortcut or a document of the Start Menu folder: SHELL32's icon
         * for it (a shortcut's is its target's) */
        HICON f = file_icon(cmd, SHGFI_W98RW_NOARROW | (size > 16 ? SHGFI_LARGEICON : SHGFI_SMALLICON));
        return f ? f : LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    }
    char name[MAX_PATH];
    prog_name(cmd, name, sizeof name);
    if (has_ext(name, ".COM.BAT.PIF") || sieq(name, "COMMAND"))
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
    __typeof__(&ExtractIconExA) extract = DLLFN("SHELL32.DLL", ExtractIconExA);
    if (extract) {
        char path[MAX_PATH], dir[MAX_PATH];
        prog_dir(cmd, dir, sizeof dir);
        path_in(path, dir[0] ? dir : exedir, name);
        if (!extract(path, 0, size > 16 ? &h : NULL, size > 16 ? NULL : &h, 1)) h = NULL;
    }
    return h ? h : LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
}

/* a brush of every other dot, for what is half covered or half there */
static HBRUSH dots_brush(void)
{
    static const WORD dots[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    HBITMAP pat = CreateBitmap(8, 8, 1, 1, dots);
    HBRUSH b = CreatePatternBrush(pat);
    DeleteObject(pat);
    return b;
}

static void draw_item_icon(HDC dc, int x, int y, int i, int sel)
{
    if (!items[i].h && i >= nini)        /* a file: a shortcut has the arrow */
        items[i].h = file_icon(items[i].cmd, SHGFI_LARGEICON | (is_shortcut(items[i].cmd) ? SHGFI_LINKOVERLAY : 0));
    if (!items[i].h) items[i].h = item_icon(items[i].cmd, 32, 0);
    DrawIconEx(dc, x, y, items[i].h, 32, 32, 0, NULL, DI_NORMAL);
    if (sel) {      /* selected: the picture half covered in the selection colour, as in Windows */
        HBRUSH b = dots_brush();
        HDC m = CreateCompatibleDC(dc);
        HBITMAP mb = CreateCompatibleBitmap(dc, 32, 32);
        HGDIOBJ om = SelectObject(m, mb), omb = SelectObject(m, b);
        /* black where the icon is and the dots are, white elsewhere: those
         * pixels go black, then take the selection colour */
        PatBlt(m, 0, 0, 32, 32, WHITENESS);
        DrawIconEx(m, 0, 0, items[i].h, 32, 32, 0, NULL, DI_MASK);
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
    }
}

static void icon_rect(int i, RECT *r)
{
    SetRect(r, items[i].pos.x, items[i].pos.y, items[i].pos.x + ICON_W, items[i].pos.y + ICON_H);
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
    int left = items[i].pos.x + 2, wide = ICON_W - 4;
    SetRect(m, left, items[i].pos.y + 38, left + wide, items[i].pos.y + ICON_H);
    DrawTextA(dc, items[i].name, -1, m, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    int wd = m->right - m->left;
    if (wd > wide) wd = wide;
    m->left = left + (wide - wd) / 2 - 1;
    m->right = m->left + wd + 2;
    if (m->bottom > items[i].pos.y + ICON_H) m->bottom = items[i].pos.y + ICON_H;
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
    char v[32], *p = put_int(v, items[i].home.x);
    *p++ = ',';
    *put_int(p, items[i].home.y) = 0;
    reg_write(HKEY_CURRENT_USER, place_key, items[i].cmd, v);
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
    if (items[i].pos.x == x && items[i].pos.y == y) return;
    icon_redraw(i);
    items[i].pos.x = x;
    items[i].pos.y = y;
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
    if (items[i].kept && items[i].home.x == x && items[i].home.y == y) return;
    items[i].home = items[i].pos;
    items[i].kept = 1;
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
        while (i < nicons && !(placed[i] && items[i].pos.x < p.x + ICON_W && p.x < items[i].pos.x + ICON_W &&
                               items[i].pos.y < p.y + ICON_H && p.y < items[i].pos.y + ICON_H)) i++;
        if (i == nicons) return p;
    }
    return p;                           /* all full: over the last one */
}

/* every item to its place, those without one to free ones */
static void icons_layout(void)
{
    static char placed[MAXICONS];
    for (int i = 0; i < nicons; i++) {
        placed[i] = items[i].kept && items[i].home.x + ICON_W <= scr_w && items[i].home.y + ICON_H <= scr_h - BAR_H;
        if (placed[i]) icon_move(i, items[i].home.x, items[i].home.y);
    }
    for (int i = 0; i < nicons; i++) {
        if (placed[i]) continue;
        POINT p = place_free(placed);
        placed[i] = 1;
        if (items[i].kept) icon_move(i, p.x, p.y);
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
            int dx = 4 + s / rows * ICON_W - items[i].pos.x, dy = 4 + s % rows * ICON_H - items[i].pos.y;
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
        DrawTextA(dc, items[i].name, -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

/* the dragged item under the pointer: every other dot of its picture, its
 * name in black, as on Windows 98 */
static void drag_paint(HDC dc)
{
    HBITMAP mb = CreateCompatibleBitmap(dc, 32, 32);
    HBRUSH b = dots_brush();
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ om = SelectObject(m, mb), ob = SelectObject(m, b);
    int x = drag_x + (ICON_W - 32) / 2, y = drag_y + 2;
    BitBlt(m, 0, 0, 32, 32, dc, x, y, SRCCOPY);
    DrawIconEx(m, 0, 0, items[press_i].h, 32, 32, 0, NULL, DI_NORMAL);
    BitBlt(m, 0, 0, 32, 32, dc, x, y, SRCINVERT);       /* where they differ, */
    PatBlt(m, 0, 0, 32, 32, 0x00A000C9);                /* DPa: at every other dot, */
    BitBlt(dc, x, y, 32, 32, m, 0, 0, SRCINVERT);       /* the icon's */
    SelectObject(m, ob);
    SelectObject(m, om);
    DeleteDC(m);
    DeleteObject(mb);
    DeleteObject(b);
    RECT t = { drag_x + 2, drag_y + 38, drag_x + ICON_W - 2, drag_y + ICON_H };
    HGDIOBJ of = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextA(dc, items[press_i].name, -1, &t, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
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
        int x = items[i].pos.x - items[icon_sel].pos.x, y = items[i].pos.y - items[icon_sel].pos.y;
        int on = x * dx + y * dy, off = x * dy + y * dx;
        if (off < 0) off = -off;
        if (on <= 0 || off > 2 * on) continue;
        int d = on * on + 4 * off * off;
        if (best == icon_sel || d < dist) { best = i; dist = d; }
    }
    return best;
}

/* ---- dragging, renaming and deleting ------------------------------------- */


/* the item with this command (a file's path), or -1 */
static int icon_find(const char *cmd)
{
    for (int i = 0; i < nicons; i++)
        if (sieq(items[i].cmd, cmd)) return i;
    return -1;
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
    return i >= 0 && i != press_i && items[i].dir ? i : -1;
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
    drag_x = items[press_i].pos.x + x - press_at.x;
    drag_y = items[press_i].pos.y + y - press_at.y;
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
    int px = items[i].pos.x + x - press_at.x, py = items[i].pos.y + y - press_at.y;
    press_end();
    if (!dragged) {
        /* a click on the name of the item that was selected: unless it
         * becomes a double click, the name is to be changed */
        if (press_was && press_label) SetTimer(desk, TIMER_RENAME, GetDoubleClickTime(), NULL);
    } else if (over >= 0) {
        char to[MAX_PATH];
        const char *name = base_name(items[i].cmd);
        path_in(to, items[over].cmd, name);
        if (has_file(to)) message(desk, IDS_NAME_EXISTS, name);
        else if (slen(to) == MAX_PATH - 1 || !MoveFileA(items[i].cmd, to)) message(desk, IDS_CANNOT_MOVE, name);
        else desk_late = 1;
    } else if (!off) {
        icon_keep(i, px, py);
    }
    desk_settled();
}

/* The items of SHELL.INI: its section in use is changed. Those that open
 * the system's own programs can be renamed but not deleted, as My Computer
 * in Windows 98. */
static int can_delete(int i) { return i >= nini || items[i].cmd[1] == ':' || items[i].cmd[0] == '"'; }

static int ini_item_write(const char *name, const char *cmd)
{
    char path[MAX_PATH], sect[64];
    int i = ini_section("Desktop");
    if (i < 1) return 0;
    scpy(sect, lines[i - 1] + 1, sizeof sect);          /* "[Desktop.0419]" */
    int n = slen(sect);
    if (n) sect[n - 1] = 0;
    return WritePrivateProfileStringA(sect, name, cmd, path_in(path, exedir, "SHELL.INI"));
}

/* item i, of SHELL.INI, is no more */
static void ini_item_drop(int i)
{
    icon_redraw(i);
    if (items[i].h) DestroyIcon(items[i].h);
    for (nicons--, nini--; i < nicons; i++) items[i] = items[i + 1];
    items[nicons].h = NULL;
}

/* deletes a file or a folder with what is in it; there is no Recycle Bin */
static int file_delete(const char *path)
{
    char from[MAX_PATH + 1];
    __typeof__(&SHFileOperationA) op = DLLFN("SHELL32.DLL", SHFileOperationA);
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
    scpy(cmd, items[i].cmd, sizeof cmd);
    scpy(name, items[i].name, sizeof name);
    fmt1(msg, sizeof msg, items[i].dir ? str(IDS_DELETE_FOLDER)
                                      : str(IDS_DELETE_FILE), name);
    if (MessageBoxA(desk, msg, str(IDS_DELETE_TITLE), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    i = icon_find(cmd);                 /* the items may have changed meanwhile */
    if (i < 0) return;
    if (i >= nini) {
        if (!file_delete(cmd)) message(desk, IDS_CANNOT_DELETE, name);
        desk_folder();
        return;
    }
    if (!ini_item_write(name, NULL)) {
        message(desk, IDS_CANNOT_DELETE, name);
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
    const char *old = items[i].cmd;
    if (i < nini) {
        int bad = name[0] == '[' || name[0] == ';' || name[0] == '-';
        for (const char *p = name; *p; p++) bad |= *p == '=';
        if (bad) { message(desk, IDS_BAD_NAME, name); return 0; }
        for (int k = 0; k < nini; k++)
            if (k != i && sieq(items[k].name, name)) {
                message(desk, IDS_NAME_EXISTS, name);
                return 0;
            }
        char *kept = HeapAlloc(GetProcessHeap(), 0, slen(name) + 1);
        if (!kept || !ini_item_write(items[i].name, NULL) || !ini_item_write(name, old)) {
            message(desk, IDS_CANNOT_RENAME, items[i].name);
            return 0;
        }
        scpy(kept, name, slen(name) + 1);
        items[i].name = kept;            /* the old one is the file's text */
        return 1;
    }
    for (const char *p = name; *p; p++)
        for (const char *q = "\\/:*?\"<>|"; *q; q++)
            if (*p == *q || (unsigned char)*p < ' ') {
                message(desk, IDS_BAD_CHARS, name);
                return 0;
            }
    int n = (int)(base_name(old) - old);
    scpy(to, old, n + 1);
    scat(to, name, sizeof to);
    if (!items[i].dir) scat(to, old + n + shown_len(old + n), sizeof to);
    if (!lstrcmpA(to, old)) return 1;
    if (!sieq(to, old) && has_file(to)) {
        message(desk, IDS_NAME_EXISTS, name);
        return 0;
    }
    if (slen(to) == MAX_PATH - 1 || !MoveFileA(old, to)) {
        message(desk, IDS_CANNOT_RENAME, items[i].name);
        return 0;
    }
    /* the same item: it keeps its place and stays selected */
    static char now[MAX_PATH];
    if (!sieq(to, old)) reg_write(HKEY_CURRENT_USER, place_key, old, NULL);
    scpy(now, to, sizeof now);
    items[i].cmd = now;                  /* desk_folder finds it by that */
    items[i].time.dwHighDateTime = ~0u;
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
    x = items[name_i].pos.x + (ICON_W - w) / 2;
    if (x + w > scr_w) x = scr_w - w;
    if (x < 0) x = 0;
    SetWindowPos(name_edit, HWND_TOP, x, items[name_i].pos.y + 36, w, h, SWP_NOACTIVATE);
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
    scpy(cmd, items[i].cmd, sizeof cmd);
    GetWindowTextA(e, t, sizeof t);
    name_edit = NULL;
    SetWindowLongA(e, GWL_WNDPROC, (LONG)name_proc0);
    DestroyWindow(e);
    if (had) SetFocus(desk);
    icon_redraw(i);
    while (*p == ' ') p++;
    int n = slen(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '.')) p[--n] = 0;
    if (save && n && lstrcmpA(p, items[i].name) && !icon_rename(i, p) && had) {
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
    for (int i = nini; i < nicons; i++) items[i].time.dwHighDateTime = ~0u;     /* the icons too */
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
        scpy(cmd, items[on].cmd, sizeof cmd);
        AppendMenuA(m, MF_STRING, DM_OPEN, str(IDS_DESK_OPEN));
        SetMenuDefaultItem(m, DM_OPEN, FALSE);
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        if (can_delete(on)) AppendMenuA(m, MF_STRING, DM_DELETE, str(IDS_DESK_DELETE));
        AppendMenuA(m, MF_STRING, DM_RENAME, str(IDS_DESK_RENAME));
    } else {
        AppendMenuA(m, MF_STRING, DM_ARRANGE, str(IDS_DESK_ARRANGE));
        AppendMenuA(m, MF_STRING, DM_LINE_UP, str(IDS_DESK_LINE_UP));
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        AppendMenuA(m, MF_STRING, DM_REFRESH, str(IDS_DESK_REFRESH));
        AppendMenuA(m, MF_SEPARATOR, 0, NULL);
        AppendMenuA(m, MF_STRING, DM_PROPERTIES, str(IDS_DESK_PROPERTIES));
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
    else if (id == DM_RENAME && (on = icon_find(cmd)) >= 0) name_begin(on, items[on].name);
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
        if (icon_sel >= 0 && GetFocus() == w) name_begin(icon_sel, items[icon_sel].name);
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
        if (i >= 0) launch(items[i].cmd);
        return 0;
    }
    case WM_KEYDOWN:
        KillTimer(w, TIMER_RENAME);
        if (press_i >= 0) {             /* a drag: Esc gives it up */
            if (wp != VK_ESCAPE) return 0;
            press_end();
            desk_settled();
        } else if (wp == VK_RETURN && icon_sel >= 0) launch(items[icon_sel].cmd);
        else if (wp == VK_DOWN) icon_select(icon_next(0, 1));
        else if (wp == VK_RIGHT) icon_select(icon_next(1, 0));
        else if (wp == VK_UP) icon_select(icon_next(0, -1));
        else if (wp == VK_LEFT) icon_select(icon_next(-1, 0));
        else if (wp == VK_DELETE) icon_delete(icon_sel);
        else if (wp == VK_F2 && icon_sel >= 0) name_begin(icon_sel, items[icon_sel].name);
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
        items[nicons].kept = (char)place_read(v, &items[nicons].home);
        items[nicons].name = lines[i];
        items[nicons++].cmd = v;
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
/* adds the items of folder csidl to it[], in order; the paths and the names
 * without their extension go to *pp, up to end. Returns the new number. */
static int desk_read(int csidl, struct item *it, int n, char **pp, char *end)
{
    char dir[MAX_PATH], pat[MAX_PATH], *p = *pp;
    WIN32_FIND_DATAA fd;
    if (!folder_path(csidl, dir, FALSE)) return n;
    int nd = slen(dir);
    HANDLE h = FindFirstFileA(path_in(pat, dir, "*"), &fd);
    if (h == INVALID_HANDLE_VALUE) return n;
    do {
        const char *f = fd.cFileName;
        int nn = slen(f), isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (is_hidden(&fd) || (isdir && f[0] == '.' && (!f[1] || (f[1] == '.' && !f[2])))) continue;
        if (n >= MAXICONS || nd + 1 + nn >= MAX_PATH || p + nd + 2 * nn + 3 > end) break;
        char *name = p + nd + nn + 2;
        struct item x = { .name = name, .cmd = p, .dir = (char)isdir, .time = fd.ftLastWriteTime };
        x.time.dwLowDateTime ^= fd.nFileSizeLow;        /* a file's time is only good for 2 s */
        memcpy(p, dir, nd);
        p[nd] = '\\';
        memcpy(p + nd + 1, f, nn + 1);
        int l = isdir ? nn : shown_len(f);
        memcpy(name, f, l);
        name[l] = 0;
        p = name + l + 1;
        int k = n++;
        for (; k > nini && (it[k - 1].dir < isdir || (it[k - 1].dir == isdir && name_before(name, it[k - 1].name))); k--)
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
    static struct item now[MAXICONS];
    static int cur;
    if (press_i >= 0 || name_edit) {    /* not under the user's hands */
        desk_late = 1;
        return;
    }
    char *p = pool[!cur], *end = p + sizeof pool[0];
    int n = desk_read(CSIDL_DESKTOPDIRECTORY, now, nini, &p, end), sel = icon_sel < nini ? icon_sel : -1;
    n = desk_read(CSIDL_COMMON_DESKTOPDIRECTORY, now, n, &p, end);
    int same = n == nicons;
    for (int i = nini; same && i < n; i++)
        same = !lstrcmpA(now[i].cmd, items[i].cmd) && same_time(&now[i].time, &items[i].time);
    if (same) return;
    /* a file that stays keeps its place, and its icon if it was not written */
    for (int i = nini; i < n; i++) {
        struct item *x = &now[i];
        int k = nini;
        while (k < nicons && (!items[k].cmd || lstrcmpA(x->cmd, items[k].cmd))) k++;
        x->pos.x = x->pos.y = -ICON_H * 2;              /* nowhere yet */
        if (k < nicons) {
            struct item *old = &items[k];
            if (k == icon_sel) sel = i;
            x->pos = old->pos;
            x->home = old->home;
            x->kept = old->kept;
            if (same_time(&x->time, &old->time)) {
                x->h = old->h;
                old->h = NULL;
            } else {
                icon_redraw(k);
            }
            old->cmd = NULL;            /* found */
        }
        if (!x->kept) x->kept = (char)place_read(x->cmd, &x->home);
    }
    for (int k = nini; k < nicons; k++) {
        if (items[k].h) DestroyIcon(items[k].h);        /* (a shared one stays) */
        if (!items[k].cmd) continue;
        icon_redraw(k);                 /* its file is gone */
        reg_write(HKEY_CURRENT_USER, place_key, items[k].cmd, NULL);
    }
    icon_sel = sel;
    nicons = n;
    memcpy(items + nini, now + nini, (unsigned)(n - nini) * sizeof *items);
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
        char dir[MAX_PATH];
        started = 1;
        for (int i = 0; i < 2; i++) {
            if (!folder_path(csidl[i], dir, TRUE)) continue;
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
        text(dc, shell_str("RunPrompt", IDS_RUN_PROMPT), 10, 10, 300, 16, DT_SINGLELINE | DT_LEFT);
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

static HWND run_control(DWORD ex, const char *cls, const char *name, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(ex, cls, name, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, x, y, w, h,
                             runwnd, (HMENU)(INT_PTR)id, inst, NULL);
    SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    return c;
}

static void run_dialog(void)
{
    if (runwnd) { SetForegroundWindow(runwnd); return; }
    int ww = 330, wh = 120 + GetSystemMetrics(SM_CYCAPTION);
    runwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, "W98RWRun", shell_str("RunTitle", IDS_RUN_TITLE),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             8, scr_h - BAR_H - wh - 8, ww, wh, NULL, NULL, inst, NULL);
    if (!runwnd) return;
    run_edit = run_control(WS_EX_CLIENTEDGE, "EDIT", "", ES_AUTOHSCROLL, 10, 32, 304, 22, 10);
    run_control(0, "BUTTON", str(IDS_OK), BS_DEFPUSHBUTTON, 150, 64, 78, 24, RUN_OK);
    run_control(0, "BUTTON", str(IDS_CANCEL), BS_PUSHBUTTON, 236, 64, 78, 24, RUN_CANCEL);
    ShowWindow(runwnd, SW_SHOW);
    SetForegroundWindow(runwnd);
    SetFocus(run_edit);
}

/* ---- Run and RunOnce ---------------------------------------------------- */

/* The registry's start-up programs (docs/REGSVR32.md): HKLM RunOnce before the
 * desktop, each entry deleted and then run to its end, in turn (installers
 * finish there, e.g. "regsvr32 /s x.dll" after a restart); then HKLM Run,
 * HKCU Run and HKCU RunOnce (deleted) started without waiting. An entry
 * whose name starts with '!' is deleted only after it has run.*/
static const char run_key[] = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const char runonce_key[] = "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";

static HANDLE run_one(char *line)
{
    PROCESS_INFORMATION pi;
    static char dir[MAX_PATH];
    prog_dir(line, dir, sizeof dir);
    if (spawn(NULL, line, dir[0] ? dir : NULL, &pi)) return pi.hProcess;
    OutputDebugStringA("shell: cannot run ");
    OutputDebugStringA(line);
    OutputDebugStringA("\n");
    return NULL;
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
    if (!reg_link() || pRegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k)) return;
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

/* ---- WIN.INI and the StartUp folder ------------------------------------- */
/* What Windows 98 starts besides the registry's programs (docs/AUTOSTART.md
 * has the order and what was compared). */

static BOOL open_file(const char *file, const char *dir, int show, HANDLE *process)
{
    __typeof__(&ShellExecuteExA) exec = DLLFN("SHELL32.DLL", ShellExecuteExA);
    SHELLEXECUTEINFOA e;
    memset(&e, 0, sizeof e);
    e.cbSize = sizeof e;
    e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    e.hwnd = bar;
    e.lpFile = file;
    e.lpDirectory = dir;
    e.nShow = show;
    BOOL ok = exec && exec(&e);
    *process = ok ? e.hProcess : NULL;
    return ok;
}

/* Opens a program, shortcut, document or folder. A box says that it cannot
 * be opened, and the next one waits until it is answered. */
static void autostart(const char *file, const char *dir, int show)
{
    HANDLE process;
    if (!open_file(file, dir, show, &process))
        message(bar, IDS_CANNOT_RUN, file);
    else if (process)
        start_watch(process, file);
}

/* load= or run= in [windows] of WIN.INI: files with blanks or commas
 * between them. Quotes mean nothing there and none can have arguments. Each
 * starts in its own folder. */
static void run_win_ini(const char *key, int show)
{
    char line[1024], path[MAX_PATH], dir[MAX_PATH];
    static const char *const ext[] = { ".EXE", ".COM", ".BAT", ".PIF", ".LNK" };
    GetProfileStringA("windows", key, "", line, sizeof line);
    for (char *p = line; *p;) {
        char *name = p, *file;
        while (*p && *p != ' ' && *p != '\t' && *p != ',') p++;
        if (*p) *p++ = 0;
        if (!*name) continue;
        DWORD n = 0;
        for (unsigned i = 0; i < sizeof ext / sizeof *ext && (!n || n >= sizeof path); i++)
            n = SearchPathA(NULL, name, ext[i], sizeof path, path, &file);
        if (!n || n >= sizeof path) {
            message(bar, IDS_CANNOT_RUN, name);
            continue;
        }
        scpy(dir, path, sizeof dir);
        n = (DWORD)(base_name(path) - path);
        dir[n > 3 ? n - 1 : n] = 0;             /* "C:\" keeps its backslash */
        autostart(path, dir, show);
    }
}

/* The files of a StartUp folder, by name. The folder is searched again for
 * each: the desktop works on behind a box, and a program may delete its own
 * shortcut. */
static void run_startup_folder(int csidl)
{
    char dir[MAX_PATH], windir[MAX_PATH], path[MAX_PATH], last[MAX_PATH] = "", next[MAX_PATH];
    WIN32_FIND_DATAA fd;
    if (!folder_path(csidl, dir, FALSE) || slen(dir) + 3 > MAX_PATH) return;
    GetWindowsDirectoryA(windir, sizeof windir);
    for (;; scpy(last, next, sizeof last)) {
        HANDLE h = FindFirstFileA(path_in(path, dir, "*"), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        next[0] = 0;
        do {
            if (fd.cFileName[0] == '.' || is_hidden(&fd) || lstrcmpiA(fd.cFileName, last) <= 0) continue;
            if (!next[0] || lstrcmpiA(fd.cFileName, next) < 0) scpy(next, fd.cFileName, sizeof next);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        if (!next[0]) return;
        autostart(path_in(path, dir, next), windir, SW_SHOWNORMAL);
    }
}

/* Everything that starts once the desktop is up. Shift held down leaves
 * out WIN.INI and the StartUp folders, not the registry. */
static void run_programs(void)
{
    BOOL (WINAPI *shift)(void) = dll_fn("USER32.DLL", "W98RW_ShiftHeld");
    int skip = shift && shift();
    if (!skip) {
        run_win_ini("load", SW_SHOWMINNOACTIVE);
        run_win_ini("run", SW_SHOWNORMAL);
    }
    run_key_values(HKEY_LOCAL_MACHINE, run_key, 0, 0);
    run_key_values(HKEY_CURRENT_USER, run_key, 0, 0);
    if (!skip) {
        run_startup_folder(CSIDL_COMMON_STARTUP);
        run_startup_folder(CSIDL_STARTUP);
    }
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
    PROCESS_INFORMATION pi;
    char cmd[] = "W16RUN.EXE /MSGSRV";
    if (spawn(NULL, cmd, NULL, &pi)) {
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
        CloseHandle(pi.hProcess);
    }
    CloseHandle(ready);
}

#include "selftest.h"

static void user32_thread(const char *name)
{
    DWORD tid;
    LPTHREAD_START_ROUTINE fn = dll_fn("USER32.DLL", name);
    HANDLE h = fn ? CreateThread(NULL, 0, fn, NULL, 0, &tid) : NULL;
    if (h) CloseHandle(h);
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
    if (!testmode) run_key_values(HKEY_LOCAL_MACHINE, runonce_key, 1, 1);
    start_label = shell_str("Start", IDS_START);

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
    BOOL (WINAPI *name_desk)(HWND) = dll_fn("USER32.DLL", "SetShellWindow");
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
    BOOL (WINAPI *hook)(HWND) = dll_fn("USER32.DLL", "RegisterShellHookWindow");
    if (hook && hook(bar)) shellhook_msg = RegisterWindowMessageA("SHELLHOOK");
    for (unsigned i = 0; i < sizeof win_keys / sizeof *win_keys; i++)
        RegisterHotKey(bar, win_keys[i].id, win_keys[i].mods, win_keys[i].vk);
    dosmode_msg = RegisterWindowMessageA("W98RW_DosMode");
    poll_tasks();
    if (!shellhook_msg) SetTimer(bar, TIMER_POLL, 1000, NULL);

    /* Ctrl+Alt+Del: USER32's Close Program window, in a thread of its own
     * that runs even while the taskbar's thread does not */
    user32_thread("W98RW_CloseProgramThread");
    /* APM: USER32's power thread tells the programs (WM_POWERBROADCAST)
     * and answers the BIOS's standby and suspend requests */
    DWORD (WINAPI *apm_ver)(void) = dll_fn("KERNEL32.DLL", "W98RW_ApmVersion");
    have_apm = apm_ver && apm_ver() != 0;
    if (have_apm) user32_thread("W98RW_PowerThread");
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
    void (WINAPI *dde_init)(BOOL) = dll_fn("SHELL32.DLL", "ShellDDEInit");
    if (dde_init) dde_init(TRUE);

    if (testmode) SetTimer(bar, TIMER_TEST, 300, NULL);

    /* The programs of WIN.INI, the registry and the StartUp folders, then
     * those listed in [Startup] of SHELL.INI */
    if (!testmode) {
        boot_drivers();
        run_programs();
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
