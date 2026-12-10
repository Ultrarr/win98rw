/* GRPCONV.EXE for win98rw: makes the Start menu entries that old setup
 * programs describe in the Windows directory's SETUP.INI, then run
 * "grpconv -o" for (docs/GRPCONV.md):
 *
 *   [progman.groups]
 *   group1=Games\Parkan            the folder under Start Menu\Programs
 *   [group1]
 *   "Parkan","C:\PARKAN\PARKAN.EXE /x","C:\PARKAN\P.ICO",0,,"C:\PARKAN"
 *
 * An item line is description, command line, icon file, icon index, a
 * field we skip, working directory; quotes are optional. A line with only
 * a description removes that shortcut. Each item becomes a .lnk (CLSID_ShellLink)
 * in the group's folder, which the shell's Programs menu shows.
 * Without -o, or with the other Windows 98 switches, it does the same
 * (our choice: there are no Program Manager .GRP files here). SETUP.INI
 * is left in place (our choice). Exit code 0, or 1 if SETUP.INI has no
 * [progman.groups].
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

static char ini[MAX_PATH];

/* the next field of a comma separated line, quotes taken off */
static const char *field(const char *p, char *out, unsigned n)
{
    unsigned k = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            if (k + 1 < n)
                out[k++] = *p;
        if (*p == '"')
            p++;
        while (*p && *p != ',')
            p++;
    } else {
        for (; *p && *p != ','; p++)
            if (k + 1 < n)
                out[k++] = *p;
        while (k && (out[k - 1] == ' ' || out[k - 1] == '\t'))
            k--;
    }
    out[k] = 0;
    return *p == ',' ? p + 1 : p;
}

/* a name for a file: the characters a file name may not hold become '_' */
static void file_name(char *s)
{
    for (; *s; s++)
        if (strchr("\\/:*?\"<>|", *s) || (unsigned char)*s < 32)
            *s = '_';
}

/* split a command line into the program and its arguments: a quoted
 * program, the whole line if it is a file, else up to the first blank */
static void split_cmd(const char *cmd, char *prog, char *args)
{
    prog[0] = args[0] = 0;
    while (*cmd == ' ')
        cmd++;
    if (*cmd == '"') {
        const char *e = strchr(cmd + 1, '"');
        unsigned n = e ? (unsigned)(e - cmd - 1) : strlen(cmd + 1);
        if (n >= MAX_PATH)
            n = MAX_PATH - 1;
        memcpy(prog, cmd + 1, n);
        prog[n] = 0;
        cmd = e ? e + 1 : cmd + 1 + n;
    } else if (GetFileAttributesA(cmd) != INVALID_FILE_ATTRIBUTES) {
        lstrcpynA(prog, cmd, MAX_PATH);
        cmd += strlen(cmd);
    } else {
        const char *e = strchr(cmd, ' ');
        unsigned n = e ? (unsigned)(e - cmd) : strlen(cmd);
        if (n >= MAX_PATH)
            n = MAX_PATH - 1;
        memcpy(prog, cmd, n);
        prog[n] = 0;
        cmd += n;
    }
    while (*cmd == ' ')
        cmd++;
    lstrcpynA(args, cmd, MAX_PATH);
}

static const char *base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/* the folders of PATH (a group may be "Games\Parkan") */
static void make_dirs(char *path)
{
    for (char *p = path + 3; *p; p++)
        if (*p == '\\') {
            *p = 0;
            CreateDirectoryA(path, NULL);
            *p = '\\';
        }
    CreateDirectoryA(path, NULL);
}

static int make_link(const char *lnk, const char *prog, const char *args, const char *icon, int idx, const char *dir,
                     const char *desc)
{
    IShellLinkA *sl = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl)))
        return 0;
    sl->lpVtbl->SetPath(sl, prog);
    if (*args)
        sl->lpVtbl->SetArguments(sl, args);
    if (*icon)
        sl->lpVtbl->SetIconLocation(sl, icon, idx);
    if (*dir)
        sl->lpVtbl->SetWorkingDirectory(sl, dir);
    sl->lpVtbl->SetDescription(sl, desc);
    IPersistFile *pf = NULL;
    int ok = 0;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        WCHAR w[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, lnk, -1, w, MAX_PATH);
        ok = SUCCEEDED(pf->lpVtbl->Save(pf, w, TRUE));
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    return ok;
}

/* one [groupN] section into the folder of group NAME */
static void do_group(const char *programs, const char *key, const char *name)
{
    char dir[MAX_PATH], gname[MAX_PATH];
    lstrcpynA(gname, name, sizeof gname);
    for (char *s = gname; *s; s++)          /* "\\" separates subfolders */
        if (strchr("/:*?\"<>|", *s))
            *s = '_';
    snprintf(dir, sizeof dir, "%s\\%s", programs, gname);
    make_dirs(dir);
    static char sec[32768];
    DWORD n = GetPrivateProfileSectionA(key, sec, sizeof sec, ini);
    for (char *l = sec; n && *l; l += strlen(l) + 1) {
        if (*l == ';')
            continue;
        char desc[MAX_PATH], cmd[MAX_PATH * 2], icon[MAX_PATH], idx[16], skip[MAX_PATH], wd[MAX_PATH];
        const char *p = field(l, desc, sizeof desc);
        p = field(p, cmd, sizeof cmd);
        p = field(p, icon, sizeof icon);
        p = field(p, idx, sizeof idx);
        p = field(p, skip, sizeof skip);
        field(p, wd, sizeof wd);
        char prog[MAX_PATH], args[MAX_PATH], fn[MAX_PATH], lnk[MAX_PATH * 2];
        split_cmd(cmd, prog, args);
        if (!*desc && !*prog)
            continue;
        if (!*desc) {                       /* the program's name, without its extension */
            lstrcpynA(desc, base(prog), sizeof desc);
            char *dot = strrchr(desc, '.');
            if (dot)
                *dot = 0;
        }
        lstrcpynA(fn, desc, sizeof fn);
        file_name(fn);
        snprintf(lnk, sizeof lnk, "%s\\%s.lnk", dir, fn);
        if (!*prog) {                       /* only a description: the item goes */
            DeleteFileA(lnk);
            continue;
        }
        if (!make_link(lnk, prog, args, icon, atoi(idx), wd, desc))
            OutputDebugStringA("GRPCONV: a shortcut could not be made\n");
    }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    GetWindowsDirectoryA(ini, sizeof ini);
    size_t k = strlen(ini);
    snprintf(ini + k, sizeof ini - k, "%sSETUP.INI", k && ini[k - 1] == '\\' ? "" : "\\");
    static char groups[16384];
    DWORD n = GetPrivateProfileSectionA("progman.groups", groups, sizeof groups, ini);
    if (!n)
        return 1;
    char programs[MAX_PATH];
    if (!SHGetSpecialFolderPathA(NULL, programs, CSIDL_PROGRAMS, TRUE))
        return 1;
    CoInitialize(NULL);
    for (char *l = groups; *l; l += strlen(l) + 1) {
        char *eq = strchr(l, '=');
        if (!eq || *l == ';')
            continue;
        *eq = 0;
        char name[MAX_PATH];
        field(eq + 1, name, sizeof name);
        if (*name)
            do_group(programs, l, name);
    }
    CoUninitialize();
    return 0;
}
