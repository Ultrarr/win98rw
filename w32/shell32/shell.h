/* SHELL32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SHELL_H
#define SHELL_H
#define _SHELL32_
#include "../lib/mini.h"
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
static inline const char *strchr_(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c)
            return s;
    return NULL;
}

/* My Computer's item: the name IShellFolder gives it for parsing */
#define MYCOMP_ITEM "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"
LPITEMIDLIST pidl_of_path(const char *path);
int pidl_path(LPCITEMIDLIST l, const char *base, char *out);
void mycomp_name(char *out, unsigned n);
int path_is_drive(const char *p);
void drive_name(const char *p, char *out, unsigned n);
DWORD drive_attrs(const char *p);
int is_dir_(const char *p);
int lnk_read(const char *file, char *path, char *args, char *dir, int *show);
int path_is_link(const char *path);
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
       SI_ARCHIVE, SI_FONT, SI_HELP, SI_CDAUDIO, SI_N };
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
#define IDI_LINK        30      /* the arrow of a shortcut (SHGFI_LINKOVERLAY), by Windows' number */
#endif
