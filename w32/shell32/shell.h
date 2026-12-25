/* SHELL32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SHELL_H
#define SHELL_H
#define _SHELL32_
#include "../lib/path.h"
#include <shellapi.h>
#include <shlobj.h>

extern HINSTANCE shell_inst;

static inline int strncmp_i(const char *a, const char *b, unsigned n)
{
    for (; n; n--, a++, b++) {
        int x = (u8)*a, y = (u8)*b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y || !x)
            return x - y;
    }
    return 0;
}
/* a decimal number, after spaces */
static inline int num(const char *s)
{
    int v = 0, neg;
    while (*s == ' ')
        s++;
    neg = *s == '-';
    for (s += neg; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (*s - '0');
    return neg ? -v : v;
}
/* path += \name, in MAX_PATH bytes; a path of "" becomes the name */
static inline void path_add(char *d, const char *s)
{
    unsigned l = strlen(d);
    if (l && d[l - 1] != '\\' && l < MAX_PATH - 1)
        d[l++] = '\\';
    strncpy_(d + l, s, MAX_PATH - l);
}
/* the last part of a path, with the backslash that may follow it */
static inline const char *path_leaf(const char *p)
{
    const char *n = p;
    for (; *p; p++)
        if ((*p == '\\' || *p == '/') && p[1])
            n = p + 1;
    return n;
}

/* My Computer's item: the name IShellFolder gives it for parsing */
#define MYCOMP_ITEM "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"
/* and Control Panel's, in My Computer; an applet is CPANEL_ITEM\page, the
 * page by the word CONTROL.EXE takes */
#define CPANEL_ITEM "::{21EC2020-3AEA-1069-A2DD-08002B30309D}"
#define CPANEL_PAGES 8
extern const char *const cpanel_page[CPANEL_PAGES];
int cpanel_item(const char *path);              /* 0 Control Panel, 1 + page an applet, -1 neither */
void cpanel_name(int item, char *out, unsigned n);
LPITEMIDLIST pidl_of_cpanel(void);              /* from the desktop: My Computer, Control Panel */
#define CPANEL_ATTRS (SFGAO_FOLDER | SFGAO_CANLINK)
#define APPLET_ATTRS SFGAO_CANLINK
LPITEMIDLIST pidl_of_path(const char *path);
int pidl_path(LPCITEMIDLIST l, const char *base, char *out);
void mycomp_name(char *out, unsigned n);
int path_is_drive(const char *p);
void drive_name(const char *p, char *out, unsigned n);
DWORD drive_attrs(const char *p);
int class_value(const char *key, char *out, unsigned n);    /* the default value of HKCR\key; 0 without one */
int make_dirs(const char *path);                /* the folder and those above it; is it there now? */
int del_tree(const char *path);                 /* a file or a whole folder; 0 or the error */
int path_is_link(const char *path);
/* what a shell link holds (link.c) */
struct lnk_info {
    char path[MAX_PATH], args[MAX_PATH], dir[MAX_PATH], desc[MAX_PATH], icon[MAX_PATH];
    int icon_idx, show;
    WORD hotkey;
};
int lnk_get(const char *file, struct lnk_info *o);
int lnk_put(const char *file, const struct lnk_info *in);

/* the shell's own icons (fileinfo.c): the order of the system image list.
 * Each is ICON resource SI_ICON_BASE + its number in shell32.rc. */
enum { SI_DOC, SI_FOLDER, SI_PROGRAM, SI_DRIVE, SI_FLOPPY, SI_FOLDER_OPEN, SI_CDROM, SI_REMOVABLE,
       SI_RAMDISK, SI_FLOPPY525, SI_MYCOMPUTER, SI_DESKTOP, SI_DOS, SI_BATCH, SI_TEXT, SI_SETTINGS,
       SI_SYSTEM, SI_LIBRARY, SI_REGISTRY, SI_IMAGE, SI_WAVE, SI_MUSIC, SI_MIDI, SI_VIDEO,
       SI_ARCHIVE, SI_FONT, SI_HELP, SI_CDAUDIO, SI_CONTROL, SI_N };
#define SI_ICON_BASE 200
HICON shell_icon(int which, int small);
/* SHGetFileInfo, for SHELL.EXE's Start menu: a link's icon without the arrow */
#define SHGFI_W98RW_NOARROW 0x08000000

/* resources (shell32.rc) */
#define IDD_BROWSE      100
#define IDC_BR_TITLE    101
#define IDC_BR_PATH     102
#define IDC_BR_LIST     103
#define IDC_BR_DRIVES   104
#define IDS_MYCOMP      110
#define IDS_RESTART     111
#define IDS_RESTARTCAP  112
#define IDS_FLOPPY      113
#define IDS_CPANEL      120     /* + 1 + page: the names of its applets */
#define IDI_LINK        30      /* the arrow of a shortcut (SHGFI_LINKOVERLAY), by Windows' number */
#endif
