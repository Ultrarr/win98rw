/* KERNEL32.DLL for win98rw: starting a program (CreateProcessA, WinExec,
 * LoadModule): finding it, telling a Win32 program from a Win16 or a DOS
 * one, shortcuts to DOS programs (.PIF), and running a DOS program from
 * here or in a DOS window. The processes themselves are in proc.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/process.h"

/* Win32 children are processes of their own (proc.c): CreateProcessA
 * returns at once and the child runs whenever its parent waits. DOS
 * programs (.COM, .BAT through COMSPEC, MZ .EXE without a PE or NE header;
 * a 16-bit Windows program goes to W16RUN.EXE)
 * run in a DOS window (dos_window below) while there is a desktop. Without
 * one, or with W98RW_DOSRUN on, they
 * run synchronously with INT 21h AX=4B00h from here; the screen goes to text
 * mode for them and USER32 gets it back afterwards. Their process handle is
 * already signalled then: WaitForSingleObject returns at once, GetExitCodeProcess
 * gives the code from INT 21h AX=4D00h. */

/* the extension of a name with its dot, or where the name ends */
static const char *ext_of(const char *p)
{
    const char *e = p + strlen(p);
    for (const char *q = e; q > p && !is_sep(q[-1]) && q[-1] != ':'; q--)
        if (q[-1] == '.')
            return q - 1;
    return e;
}

/* What find_program found: 1 a Win32 program, which pe_probe has left open
 * for the loader, 2 another file, 3 one that another open keeps from
 * being read */
static int prog_kind;

static int is_file(const char *p)
{
    prog_kind = pe_probe(p);
    return prog_kind != 0;
}

static const char *skip_blanks(const char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

/* s, or as much of it as out[size] holds */
static void copy_cut(char *out, const char *s, u32 size)
{
    u32 n = strlen(s);
    if (n >= size)
        n = size - 1;
    memcpy(out, s, n);
    out[n] = 0;
}

typedef int (*look_fn)(const char *path);   /* 0: no such file */

/* Looks for name (with .COM, .EXE, .BAT when it has no extension) in dir */
static int try_dir(char *out, const char *dir, u32 dl, const char *name, look_fn look)
{
    static const char *const exts[] = { ".COM", ".EXE", ".BAT" };
    u32 nl = strlen(name);
    if (dl + nl + 6 > MAX_PATH)
        return 0;
    memcpy(out, dir, dl);
    if (dl && !is_sep(out[dl - 1]) && out[dl - 1] != ':')
        out[dl++] = '\\';
    memcpy(out + dl, name, nl + 1);
    if (*ext_of(name))
        return look(out);
    for (int i = 0; i < 3; i++) {
        strcpy_(out + dl + nl, exts[i]);
        int k = look(out);
        if (k)
            return k;
    }
    return 0;
}

/* Program search as in Windows 9x: as given (current directory), the
 * directory of the calling program, then each PATH entry. look: is_file, or
 * pe_look_ahead for program_ahead, during which others may run: nothing
 * static is used then */
static int search_program(char *out, const char *name, look_fn look)
{
    int k = try_dir(out, "", 0, name, look);
    if (k)
        return k;
    int qualified = 0;
    for (const char *p = name; *p; p++)
        if (is_sep(*p) || *p == ':')
            qualified = 1;
    if (qualified)
        return 0;
    const char *ep = exe_mod ? exe_mod->path : "";
    u32 el = strlen(ep);
    while (el && !is_sep(ep[el - 1]) && ep[el - 1] != ':')
        el--;
    if (el && (k = try_dir(out, ep, el, name, look)) != 0)
        return k;
    /* then, as CreateProcess documents, the system and the Windows folder
     * (MSIEXEC.EXE is in C:\WINDOWS\SYSTEM, which PATH does not name) */
    char sd[MAX_PATH];
    UINT sl = GetSystemDirectoryA(sd, sizeof sd);
    if (sl && sl < sizeof sd && (k = try_dir(out, sd, sl, name, look)) != 0)
        return k;
    sl = GetWindowsDirectoryA(sd, sizeof sd);
    if (sl && sl < sizeof sd && (k = try_dir(out, sd, sl, name, look)) != 0)
        return k;
    char path[512];
    DWORD n = GetEnvironmentVariableA("PATH", path, sizeof path);
    if (!n || n >= sizeof path)
        return 0;
    for (char *d = path; *d; ) {
        char *e = d;
        while (*e && *e != ';')
            e++;
        if (e > d && (k = try_dir(out, d, (u32)(e - d), name, look)) != 0)
            return k;
        d = *e ? e + 1 : e;
    }
    return 0;
}

static int find_program(char *out, const char *name) { return search_program(out, name, is_file); }

/* CreateProcess called from the program's own code, before anything is
 * held or changed: the directory entry and the headers of the program come
 * into the disk cache, others may run meanwhile (pe_ahead's rules). The
 * search below looks at everything again. 1 if the disk was needed for the
 * headers. */
static __attribute__((noinline)) int program_ahead(const char *app, const char *cmd, const char *dir)
{
    char name[MAX_PATH], out[MAX_PATH];
    u32 n = 0;
    int whole = app && *app, quoted = 0;
    const char *c = whole ? app : cmd ? cmd : "";
    if (!whole) {
        c = skip_blanks(c);
        if (*c == '"') {
            quoted = 1;
            c++;
        }
    }
    while (*c) {
        /* as the search: a name with blanks and no quotes word by word */
        for (; *c && (whole || (quoted ? *c != '"' : *c != ' ' && *c != '\t')); c++) {
            if (n == MAX_PATH - 1)
                return 0;
            name[n++] = *c;
        }
        name[n] = 0;
        if (!n)
            return 0;
        int k = 0;
        if (dir && *dir && name[0] != '\\' && name[1] != ':')
            k = try_dir(out, dir, strlen(dir), name, pe_look_ahead);
        if (!k)
            k = search_program(out, name, pe_look_ahead);
        if (k || whole || quoted)
            return k == 2;
        c = skip_blanks(c);
        if (*c && n < MAX_PATH - 1)
            name[n++] = ' ';
    }
    return 0;
}

/* Hands the screen to a DOS program and takes it back, if USER32 has it */
static void dos_screen(int to_dos)
{
    struct module *u = mod_shared("USER32.DLL");
    if (!u)
        return;
    if (to_dos) {
        struct rm r = { 0 };
        r.eax = 0x0003;                 /* 80x25 text */
        rm_int(0x10, &r);
        return;
    }
    u32 fn = pe_export(u, "W98RW_UserScreenRestored", 0);
    if (fn)
        ((void (WINAPI *)(void))fn)();
}

/* W98RW_DOSRUN: AUTO, RAM or DISK hand the machine to a DOS program that
 * asks for DPMI: the kernel puts the desktop's memory into an LZ4 image
 * (AUTO: in memory, or in a file on one of its drives when less than
 * 20 MiB would be left free; RAM or DISK force the place) and brings it
 * back when the program ends (vendor API 320h/321h, dosrun_arm,
 * docs/DOSRUN.md). Unset or OFF (the default) leaves the desktop where it
 * is: a GUI program's DOS program then runs in a DOS window, in a VM with
 * a DPMI host of its own (dos_window). */
static int dosrun_on(void)
{
    return env_is("W98RW_DOSRUN", "AUTO") || env_is("W98RW_DOSRUN", "RAM") || env_is("W98RW_DOSRUN", "DISK");
}

static void dosrun_arm(int on)
{
    if (!k32_have_vendor())
        return;
    u32 b = 0, c = 0, d = 0, si = 0;
    static char path[128];
    if (on) {
        if (!dosrun_on())
            return;
        b = env_is("W98RW_DOSRUN", "RAM") ? 3 : env_is("W98RW_DOSRUN", "DISK") ? 5 : 1;
        /* the image file: next to the system when the kernel serves
         * that drive, else at the root of its first drive */
        u32 mask = kio_drives(0);
        char w[MAX_PATH];
        int d0 = GetWindowsDirectoryA(w, sizeof w) && w[1] == ':' ? (w[0] & ~0x20) - 'A' : -1;
        DWORD a = d0 >= 0 ? GetFileAttributesA(w) : INVALID_FILE_ATTRIBUTES;
        if (d0 >= 0 && d0 < 26 && (mask >> d0 & 1) && strlen(w) < 100 &&
            a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            strcpy_(path, w);
            u32 l = strlen(path);
            if (path[l - 1] != '\\')
                path[l++] = '\\';
            strcpy_(path + l, "DOSRUN.SWP");
            nls_name_to_dos(path);
        } else {
            path[0] = 0;
            for (u32 i = 2; i < 26 && !path[0]; i++)
                if (mask >> i & 1) {
                    strcpy_(path, "C:\\DOSRUN.SWP");
                    path[0] = (char)('A' + i);
                }
        }
        si = path[0] ? (u32)path : 0;
    }
    k32_vcall(W98RW_DOSRUN_ARM, &b, &c, &d, &si, NULL);
}

/* what the last handover did, for tests and measurements: flags (1 it
 * happened, 2 the image was on disk, 4 the file failed), the switches out
 * and back in microseconds, the desktop's memory and its image in KiB,
 * the memory free for the program, the count since boot, XMS memory the
 * program left (KiB) */
EXPORT BOOL WINAPI W98RW_DosRunInfo(DWORD info[8])
{
    u32 si = (u32)info;
    return k32_have_vendor() && !k32_vcall(W98RW_DOSRUN_INFO, NULL, NULL, NULL, &si, NULL);
}

/* The running process is a GUI program (no console of its own) */
static int cur_is_gui(void)
{
    return cur && cur->exe && nt_of(cur->exe->base)->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
}

/* DOS would start anything. Windows 98 refuses a file without the "MZ"
 * of an .EXE unless it is called .COM: a shortcut or a text given to
 * CreateProcess is ERROR_BAD_EXE_FORMAT. */
static int is_dos_program(const char *p)
{
    if (!stricmp_(ext_of(p), ".COM"))
        return 1;
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u8 b[2];
    DWORD got = 0;
    int mz = ReadFile(h, b, sizeof b, &got, NULL) && got == sizeof b && b[0] == 'M' && b[1] == 'Z';
    CloseHandle(h);
    return mz;
}

/* A console program, or a DOS program of one, whose console is not to be
 * seen: started so, or in the console of one that was */
static int starts_hidden(DWORD flags, const STARTUPINFOA *si)
{
    if ((si->dwFlags & STARTF_USESHOWWINDOW) && si->wShowWindow == SW_HIDE)
        return 1;
    return !(flags & (CREATE_NEW_CONSOLE | DETACHED_PROCESS)) && cur->con_hide;
}

/* A DOS program (prog with its command tail) started while the desktop
 * is up runs in a DOS machine of its own, as in Windows 98: DOSPRMPT.EXE
 * in a process of its own, whose handle the caller gets, shows it in a
 * window and ends with it (dosstd.c).
 *
 * A console program's DOS program goes on in the caller's console: it has
 * the caller's standard handles, or those it was given (with or without
 * bInheritHandles), its variables or the block given for it, and the text
 * of the console. For a GUI program Windows 98 starts a new machine:
 * nothing is redirected and the variables are the system's (the first
 * program's), not the caller's and not a block given for it.
 *
 * NULL: not this way (W98RW_DOSRUN on, no desktop, no DOSPRMPT.EXE), the
 * caller runs it in VM 1. */
static struct proc *dos_window(const char *prog, const char *args, const char *env, DWORD flags, const STARTUPINFOA *si)
{
    static char dp[MAX_PATH], line[300], sp[MAX_PATH];
    int gui = cur_is_gui();
    if (dosrun_on() || (!gui && !con_desktop()) || !find_program(dp, "DOSPRMPT.EXE"))
        return NULL;
    if (!GetShortPathNameA(prog, sp, sizeof sp))
        strcpy_(sp, prog);
    u32 pl = strlen(sp), al = strlen(args);
    if (13 + pl + al >= sizeof line)
        return NULL;
    strcpy_(line, "DOSPRMPT.EXE ");
    strcpy_(line + 13, sp);
    if (al) {
        line[13 + pl] = ' ';
        strcpy_(line + 14 + pl, args);
    }
    if (gui)
        return proc_spawn(dp, line, procs[0].env, si, FALSE);
    int own = (flags & (CREATE_NEW_CONSOLE | DETACHED_PROCESS)) != 0;
    if (si->dwFlags & STARTF_USESTDHANDLES) {
        spawn_std[0] = si->hStdInput;
        spawn_std[1] = si->hStdOutput;
        spawn_std[2] = si->hStdError;
        spawn_std_set = 1;
    }
    spawn_std_dup = 1;
    struct proc *p = proc_spawn(dp, line, env, si, FALSE);
    spawn_std_set = spawn_std_dup = 0;
    if (p)
        p->dos_con = (u8)(DOSCON_CHILD | (own ? 0 : DOSCON_SHARED) | (starts_hidden(flags, si) ? DOSCON_HIDE : 0));
    return p;
}

/* INT 21h AX=4B00h, all it needs in the transfer buffer. env: the block
 * given for the program, NULL: the caller's variables */
static int dos_exec(const char *path, const char *tail, const char *env, DWORD *code)
{
    u32 pl = strlen(path), tl = strlen(tail);
    if (pl >= 128 || tl > 126)
        return fail(ERROR_FILENAME_EXCED_RANGE);
    u8 *p = xb, *t = xb + 128, *blk = xb + 256;
    memcpy(p, path, pl + 1);
    t[0] = (u8)(tl + (tl ? 1 : 0));     /* DOS wants a leading blank */
    u32 at = 1;
    if (tl) t[at++] = ' ';
    memcpy(t + at, tail, tl);
    t[at + tl] = '\r';
    memset(blk, 0, 14);
    /* its variables in the transfer buffer, from which DOS copies them; if
     * they do not fit our DOS environment, by segment: the DPMI host has put
     * a selector into our PSP, so "0 = the caller's" would hand DOS garbage */
    u8 *e = xb + 512;
    e += -(((u32)boot.rmseg << 4) + xb_off(e)) & 15;
    u16 envseg = boot.envseg;
    if (!env)
        env = cur->env;
    if (env_size(env) <= (u32)(xb + XB_DATA - e)) {
        env_copy((char *)e, env);
        envseg = (u16)((((u32)boot.rmseg << 4) + xb_off(e)) >> 4);
    }
    *(u16 *)(blk + 0) = envseg;
    *(u16 *)(blk + 2) = xb_off(t);
    *(u16 *)(blk + 4) = boot.rmseg;
    *(u16 *)(blk + 6) = 0xFFFF;         /* FCBs: none */
    *(u16 *)(blk + 8) = 0xFFFF;
    *(u16 *)(blk + 10) = 0xFFFF;
    *(u16 *)(blk + 12) = 0xFFFF;
    dos_screen(1);
    k32_break_restore();
    struct rm r = { 0 };
    r.eax = 0x4B00; r.edx = xb_off(p); r.ebx = xb_off(blk);
    u8 fpu[108];
    __asm__ volatile("fnsave %0" : "=m"(fpu));   /* a DOS program may change the FPU's state */
    dosrun_arm(1);
    int failed = dos(&r);
    u32 err = r.eax;
    dosrun_arm(0);
    __asm__ volatile("frstor %0" :: "m"(fpu));
    if (!failed) {
        struct rm c = { 0 };
        c.eax = 0x4D00;
        dos(&c);
        *code = c.eax & 0xFF;
    }
    k32_break_again();
    dos_screen(0);
    if (failed)
        return fail(dos_err(err));
    return 1;
}

/* an NE image (MZ header whose e_lfanew points at "NE"): a 16-bit
 * Windows program or DLL */
static int is_ne(const char *p)
{
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u8 b[64];
    DWORD got = 0;
    int ne = 0;
    if (ReadFile(h, b, sizeof b, &got, NULL) && got == sizeof b && b[0] == 'M' && b[1] == 'Z') {
        u32 o = *(u32 *)(b + 0x3C);
        /* the target system at 36h: 2 Windows, 4 Windows/386, 0 not given
         * (early Windows programs); 1 (OS/2) and the rest run their DOS
         * part, as on Windows 9x: Borland's 16-bit DPMI programs are NE
         * files for OS/2 with a stub that loads RTM.EXE (Dune Runner's
         * INSTALL.EXE) */
        if (o >= 0x40 && SetFilePointer(h, (LONG)o, NULL, FILE_BEGIN) == o && ReadFile(h, b, 0x38, &got, NULL) &&
            got == 0x38 && b[0] == 'N' && b[1] == 'E' && (b[0x36] == 0 || b[0x36] == 2 || b[0x36] == 4))
            ne = 1;
    }
    CloseHandle(h);
    return ne;
}

/* A program information file (.PIF, Windows 3.x/9x) names a DOS program;
 * starting the PIF starts that program. Its basic section (the first 171h
 * bytes) holds the program at 24h (63 bytes), the start folder at 65h (64)
 * and the parameters at A5h (64), each ended by a zero or padded with
 * blanks. A program or folder that starts with "\" is on the PIF's drive;
 * a bare program name is looked for next to the PIF first. With no start
 * folder the program's own folder is used. line gets the command line
 * (the program quoted, then tail, else the PIF's parameters), dir the
 * folder; 0 if the file is no PIF or names no program. */
static void pif_field(char *out, const u8 *b, u32 at, u32 len)
{
    u32 n = 0;
    while (n < len && b[at + n] && b[at + n] != '\r' && b[at + n] != '\n') {
        out[n] = (char)b[at + n];
        n++;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

static int pif_target(const char *pif, const char *tail, char *line, u32 linesz, char *dir)
{
    u8 b[0x171];
    char full[MAX_PATH], prog[MAX_PATH], sdir[MAX_PATH], parm[80];
    HANDLE f = CreateFileA(pif, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD got = 0;
    BOOL rd = ReadFile(f, b, sizeof b, &got, NULL);
    CloseHandle(f);
    if (!rd || got < 0xE5 || !GetFullPathNameA(pif, sizeof full, full, NULL))
        return 0;
    pif_field(prog, b, 0x24, 63);
    pif_field(sdir, b, 0x65, 64);
    pif_field(parm, b, 0xA5, 64);
    if (!prog[0])
        return 0;
    u32 pl = (u32)(path_base(full) - full);     /* the PIF's folder, with its "\" */
    static char res[MAX_PATH];
    const char *use = prog;
    if (prog[0] == '\\' && full[1] == ':') {
        res[0] = full[0]; res[1] = ':';
        memcpy(res + 2, prog, strlen(prog) + 1);
        use = res;
    } else if (path_base(prog) == prog && pl + strlen(prog) < MAX_PATH) {
        memcpy(res, full, pl);
        memcpy(res + pl, prog, strlen(prog) + 1);
        if (GetFileAttributesA(res) != INVALID_FILE_ATTRIBUTES)
            use = res;
    }
    if (sdir[0] == '\\' && full[1] == ':') {
        dir[0] = full[0]; dir[1] = ':';
        memcpy(dir + 2, sdir, strlen(sdir) + 1);
    } else if (sdir[0]) {
        memcpy(dir, sdir, strlen(sdir) + 1);
    } else {
        u32 dl = strlen(use);
        while (dl && use[dl - 1] != '\\' && use[dl - 1] != ':')
            dl--;
        if (dl > 1 && use[dl - 1] == '\\' && use[dl - 2] != ':')
            dl--;                   /* "C:\GAMES\X.EXE" -> "C:\GAMES", "C:\X" -> "C:\" */
        memcpy(dir, use, dl);
        dir[dl] = 0;
    }
    const char *args = tail && *tail ? tail : parm;
    if (strlen(use) + strlen(args) + 4 >= linesz)
        return 0;
    line[0] = '"';
    strcpy_(line + 1, use);
    strcpy_(line + strlen(line), args[0] ? "\" " : "\"");
    strcpy_(line + strlen(line), args);
    return 1;
}

/* cold: program_ahead's answer */
static BOOL create_process(int cold, LPCSTR app, LPSTR cmd, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir,
                           LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    if (!si || (si->lpTitle && k32_probe_strlen(si->lpTitle, 0) < 0) ||
        (si->lpReserved2 && si->cbReserved2 && IsBadReadPtr(si->lpReserved2, si->cbReserved2)))
        return fail(ERROR_INVALID_PARAMETER);        /* as Windows 98 */
    /* a bad block faults here, before anything is held, as on Windows 98.
     * CREATE_UNICODE_ENVIRONMENT changes nothing there: it is read as
     * ANSI all the same */
    if (env)
        env_size(env);
    static char name[MAX_PATH], path[MAX_PATH], tail[260], olddir[MAX_PATH];
    const char *c = skip_blanks(cmd ? cmd : ""), *first = c, *past;
    /* the program: app, or the first (maybe quoted) word of cmd */
    u32 n = 0;
    int quoted = *c == '"';
    if (quoted) {
        for (c++; *c && *c != '"'; c++)
            if (n < MAX_PATH - 1) name[n++] = *c;
        if (*c) c++;
    } else {
        for (; *c && *c != ' ' && *c != '\t'; c++)
            if (n < MAX_PATH - 1) name[n++] = *c;
    }
    name[n] = 0;
    if (app && *app)
        copy_cut(name, app, sizeof name);
    past = c;
    c = skip_blanks(c);
    if (!name[0])
        return fail(ERROR_INVALID_PARAMETER);

    int cd = 0;
    if (dir && *dir) {
        if (!GetCurrentDirectoryA(sizeof olddir, olddir) || !SetCurrentDirectoryA(dir))
            return FALSE;
        cd = 1;
    }
    DWORD code = 0;
    int ok = 0;
    struct proc *child = NULL;
    int found = find_program(path, name);
    /* An unquoted name with blanks ("C:\GAMES\GRAND THEFT AUTO.EXE /X"):
     * as in Windows, the first word, then the first two, and so on, until
     * one names a program; the rest is the command tail */
    while (!found && !quoted && !(app && *app) && *c) {
        u32 at = strlen(name);
        const char *w = c;
        while (*w && *w != ' ' && *w != '\t')
            w++;
        if (at + 1 + (u32)(w - c) >= MAX_PATH)
            break;
        name[at++] = ' ';
        memcpy(name + at, c, (u32)(w - c));
        name[at + (w - c)] = 0;
        past = w;
        c = skip_blanks(w);
        found = find_program(path, name);
    }
    copy_cut(tail, c, sizeof tail);
    if (cold)
        pe_probe_cold();
    static int pif_depth;
    char pif_line[MAX_PATH + 300], pif_dir[MAX_PATH];
    int pif = 0;
    if (!found) {
        SETERR(ERROR_FILE_NOT_FOUND);
    } else if (prog_kind == 3) {
        SETERR(ERROR_SHARING_VIOLATION);
    } else if (!stricmp_(ext_of(path), ".PIF")) {
        pe_probe_end();
        pif = pif_depth < 2 && pif_target(path, tail, pif_line, sizeof pif_line, pif_dir);
        if (!pif)
            SETERR(ERROR_BAD_FORMAT);
    } else if (!stricmp_(ext_of(path), ".BAT")) {
        static char comspec[MAX_PATH], args[260], bat[MAX_PATH];
        pe_probe_end();
        /* COMMAND.COM takes a name without blanks; %0 is the short name on
         * Windows 98 too */
        if (!GetShortPathNameA(path, bat, sizeof bat))
            strcpy_(bat, path);
        if (!GetEnvironmentVariableA("COMSPEC", comspec, sizeof comspec))
            strcpy_(comspec, "COMMAND.COM");
        u32 pl = strlen(bat), tl = strlen(tail);
        if (pl + tl + 5 >= sizeof args) {
            SETERR(ERROR_FILENAME_EXCED_RANGE);
        } else {
            strcpy_(args, "/C ");
            strcpy_(args + 3, bat);
            if (tl) { args[3 + pl] = ' '; strcpy_(args + 4 + pl, tail); }
            child = dos_window(comspec, args, env, flags, si);
            ok = child ? 1 : dos_exec(comspec, args, env, &code);
        }
    } else if (prog_kind == 1) {
        /* What the program sees as its command line, as on Windows 98 SE: the
         * one given, without the blanks before a name that was taken from
         * it. A name with blanks that had no quotes gets them, so that it
         * stays one word (3DMark 99 starts "Result Browser.exe FILE").
         * Without a command line, the program's path, in quotes if it has
         * blanks (MechWarrior 2's SPLASH.EXE starts the game from
         * "C:\Program Files" like that) */
        const char *line = cmd;
        char *own = NULL;
        u32 len = cmd ? (u32)(past - first) : strlen(path);
        if (cmd && !(app && *app))
            line = first;
        if (!cmd || (line == first && !quoted && !(app && *app))) {
            const char *word = cmd ? first : path;
            u32 blank = 0;
            while (blank < len && word[blank] != ' ' && word[blank] != '\t')
                blank++;
            line = word;
            if (blank < len) {
                own = HeapAlloc(GetProcessHeap(), 0, strlen(word) + 3);
                if (own) {
                    own[0] = '"';
                    memcpy(own + 1, word, len);
                    own[len + 1] = '"';
                    strcpy_(own + len + 2, word + len);
                    line = own;
                }
            }
        }
        if ((si->dwFlags & STARTF_USESTDHANDLES) && inherit) {
            spawn_std[0] = si->hStdInput;
            spawn_std[1] = si->hStdOutput;
            spawn_std[2] = si->hStdError;
            spawn_std_set = 1;
        }
        child = proc_spawn(path, line, env, si, inherit);
        if (child && si->lpTitle && ((flags & CREATE_NEW_CONSOLE) || cur_is_gui()))
            child->con_title = 1;
        if (child)
            child->con_hide = (u8)starts_hidden(flags, si);
        klog("CreateProcess: %s -> %s\n", line, child ? "started" : "failed");
        if (own)
            HeapFree(GetProcessHeap(), 0, own);
        spawn_std_set = 0;
        ok = child != NULL;
        DWORD pc = flags & (IDLE_PRIORITY_CLASS | BELOW_NORMAL_PRIORITY_CLASS | NORMAL_PRIORITY_CLASS |
                           ABOVE_NORMAL_PRIORITY_CLASS | HIGH_PRIORITY_CLASS | REALTIME_PRIORITY_CLASS);
        if (child && pc)
            proc_prio_set(child, pc);
        if (child && (flags & (DEBUG_PROCESS | DEBUG_ONLY_THIS_PROCESS))) {
            /* the calling thread debugs it (debug.c); DEBUG_PROCESS alone:
             * the processes it starts too */
            child->dbg_tid = k32_self()->tid;
            child->dbg_kids = (flags & DEBUG_PROCESS) && !(flags & DEBUG_ONLY_THIS_PROCESS);
            child->dbg_new = 1;
        }
        if (child && (flags & CREATE_SUSPENDED)) {
            /* it stops before its first instruction, with its program in
             * memory; a debugged one stops for its debugger on the way */
            thread_hold(child);
            child->refs++;              /* it may end meanwhile */
            struct thread *t = thread_first(child);
            t->refs++;
            while (!child->dbg_tid && child->state == P_RUN && child->held == 1)
                k32_wait(5, 0);
            t->refs--;
            child->refs--;
        }
    } else if (is_ne(path)) {
        /* a 16-bit Windows program: W16RUN.EXE (in the Windows folder)
         * runs it as a Win16 task in a process of its own (w16/task16.c) */
        static char run[MAX_PATH], line[MAX_PATH + 300];
        if (strlen(path) + strlen(tail) + 16 >= sizeof line) {
            SETERR(ERROR_FILENAME_EXCED_RANGE);
        } else if (!find_program(run, "W16RUN.EXE") || prog_kind != 1) {
            SETERR(ERROR_BAD_EXE_FORMAT);
        } else {
            strcpy_(line, "W16RUN \"");
            strcpy_(line + strlen(line), path);
            strcpy_(line + strlen(line), tail[0] ? "\" " : "\"");
            strcpy_(line + strlen(line), tail);
            child = proc_spawn(run, line, env, si, inherit);
            ok = child != NULL;
        }
    } else if (!is_dos_program(path)) {
        SETERR(ERROR_BAD_EXE_FORMAT);
    } else {
        child = dos_window(path, tail, env, flags, si);
        ok = child ? 1 : dos_exec(path, tail, env, &code);
    }
    if (!child)
        pe_probe_end();         /* else the child's loader takes the open file */
    if (cd) {
        DWORD e = last_error;
        SetCurrentDirectoryA(olddir);
        last_error = e;
    }
    if (pif) {
        /* the PIF's program, as if it had been named (a PIF naming a PIF
         * goes one level, no further) */
        pif_depth++;
        BOOL r = create_process(0, NULL, pif_line, inherit, flags, env, pif_dir[0] ? pif_dir : NULL, si, pi);
        pif_depth--;
        return r;
    }
    if (!ok)
        return FALSE;
    u16 ref = child ? (u16)(child - procs + 1) : 0;
    HANDLE h = h_new_code(H_PROC, ref, code);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;               /* a child runs anyway, without a handle */
    if (child)
        child->refs++;
    if (child && (flags & CREATE_DEFAULT_ERROR_MODE))
        child->error_mode = 0;
    if (pi) {
        pi->hProcess = h;
        /* the thread's own handle, for ResumeThread and the like; a DOS
         * program that has run and ended has only its exit code */
        struct thread *t = child ? thread_first(child) : NULL;
        pi->hThread = t ? h_new(H_THREAD, (u16)(t - threads + 1)) : h_new(H_PROC, ref);
        if (pi->hThread != INVALID_HANDLE_VALUE) {
            if (t)
                t->refs++;
            else
                handles[(u32)pi->hThread / 4].code = code;
            if (child && !t)
                child->refs++;
        }
        pi->dwProcessId = child ? child->pid : 0x1000 + (u32)h;
        pi->dwThreadId = t ? t->tid : 0x1001 + (u32)h;
    } else {
        CloseHandle(h);
    }
    SETERR(0);
    return TRUE;
}

__attribute__((noinline)) EXPORT BOOL WINAPI CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                                            LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags,
                                                            LPVOID env, LPCSTR dir, LPSTARTUPINFOA si,
                                                            LPPROCESS_INFORMATION pi)
{
    (void)pa; (void)ta;
    return create_process(K32_WAITS() && program_ahead(app, cmd, dir), app, cmd, inherit, flags, env, dir, si, pi);
}

/* starts the command line; what WinExec and LoadModule return: above 31 is
 * success */
static UINT run_line(int cold, char *line, const char *env, STARTUPINFOA *si)
{
    PROCESS_INFORMATION pi;
    if (!create_process(cold, NULL, line, FALSE, 0, (LPVOID)env, NULL, si, &pi))
        return last_error == ERROR_FILE_NOT_FOUND ? 2 : last_error == ERROR_PATH_NOT_FOUND ? 3 : 11;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 33;
}

__attribute__((noinline)) EXPORT UINT WINAPI WinExec(LPCSTR cmd, UINT show)
{
    int cold = K32_WAITS() && program_ahead(NULL, cmd, NULL);
    static char line[MAX_PATH + 260];
    u32 n = strlen(cmd);
    if (n >= sizeof line) return ERROR_FILENAME_EXCED_RANGE;
    memcpy(line, cmd, n + 1);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = (WORD)show;
    return run_line(cold, line, NULL, &si);
}

/* LoadModule (the Win16 way to start a program, kept in Win32): the
 * parameter block's command tail is a counted string (a length byte, the
 * characters, maybe a CR). As WinExec: above 31 is success. */
struct loadparms32 { LPSTR env; LPSTR cmdline; LPWORD show; DWORD reserved; };

__attribute__((noinline)) EXPORT DWORD WINAPI LoadModule(LPCSTR name, LPVOID block)
{
    const struct loadparms32 *lp = block;
    int cold = K32_WAITS() && program_ahead(name, NULL, NULL);
    static char line[MAX_PATH + 260];
    u32 n = strlen(name);
    if (n + 3 >= sizeof line) return ERROR_FILENAME_EXCED_RANGE;
    line[0] = '"';
    memcpy(line + 1, name, n);
    line[++n] = '"';
    line[++n] = 0;
    if (lp && lp->cmdline) {
        u32 k = (u8)lp->cmdline[0];
        const char *t = lp->cmdline + 1;
        while (k && (t[k - 1] == '\r' || t[k - 1] == '\n'))
            k--;
        if (k && n + 1 + k < sizeof line) {
            line[n++] = ' ';
            memcpy(line + n, t, k);
            line[n + k] = 0;
        }
    }
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (lp && lp->show && lp->show[0] == 2) {
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = lp->show[1];
    }
    return run_line(cold, line, lp ? lp->env : NULL, &si);
}
