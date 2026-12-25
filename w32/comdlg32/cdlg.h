/* COMDLG32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CDLG_H
#define CDLG_H
#define _COMDLG32_
#include "../lib/path.h"
#include <commdlg.h>
#include <cderr.h>
#include <dlgs.h>
#include <colordlg.h>

extern HINSTANCE cd_inst;
void cd_error(DWORD e);                 /* for CommDlgExtendedError */

/* dialogs (comdlg32.rc). The controls of the file dialogs carry the
 * numbers of the SDK's dlgs.h, which templates and hook procedures use:
 * edt1 the name, cmb1 the type, cmb2 the drive, lst1 the files, lst2 the
 * folders (old style only), stc1 the folder shown, chx1, pshHelp */
#define IDD_OPEN        100             /* the Explorer style */
#define IDD_OLDOPEN     101             /* the style of Windows 3.1 */
#define IDD_NOTEMPLATE  102             /* a hook's window without a template */

/* ChooseColor and ChooseFont: the numbers of colordlg.h and dlgs.h */
#define IDD_COLOR       200
#define IDD_FONT        300

/* strings */
#define IDS_SAVE        1000
#define IDS_OPEN        1001
#define IDS_NOTFOUND    1002
#define IDS_REPLACE     1003
#define IDS_BADNAME     1004
#define IDS_NODRIVE     1005
#define IDS_ALLFILES    1006
#define IDS_STYLES      1010            /* Regular, Italic, Bold, Bold Italic */
#define IDS_COLORS      1020            /* the 16 colours of a font */
#define IDS_NOSCRIPT    1040
#define IDS_BADSIZE     1041
#define IDS_SIZERANGE   1042
#define IDS_NOFACE      1043
#define IDS_NOSTYLE     1044
#define IDS_NOFONTS     1045
#define IDS_FONTS       1046
#define IDS_TRUETYPE    1047
#define IDS_SCREENFONT  1048
#define IDS_PRINTERR    1049
#define IDS_NOPRINTER   1050

/* one Open or Save As dialog (filedlg.c, olddlg.c) */
struct fd {
    OPENFILENAMEA *ofn;
    int save;
    char dir[MAX_PATH];
    char pat[128];          /* the current type's patterns: "*.mp3;*.mp2" */
    /* the Explorer style */
    HWND child;             /* the program's window (hook or template) */
    const void *tpl;        /* its template, or the whole dialog's */
    char defext[64];        /* set by CDM_SETDEFEXT */
    int defext_set;
    int ready;              /* CDN_INITDONE was sent */
    /* the old style */
    int old;
    int depth;              /* lines of lst2 that are the path */
    int picked;             /* a line of lst2 was chosen since the lists were filled */
    HICON icons[5];
};

extern UINT cd_lbsel, cd_fileok, cd_help, cd_colorok, cd_setrgb;       /* registered messages */
extern DWORD cd_tls;                            /* the dialog being made */

/* main.c, for every dialog */
void cd_register(void);
void cd_str(int id, char *b, int n, const char *def);
/* a message box with the text id (def without resources), in which arg is put */
int cd_say(HWND d, int id, const char *def, const char *arg, const char *title, UINT flags);
/* a template of the program: its name in m, or in m the handle of its memory */
#define CD_NOTEMPLATE 0
#define CD_BYNAME 1
#define CD_BYHANDLE 2
DWORD cd_template(int how, HINSTANCE m, LPCSTR name, const void **t);
/* the dialog from the template t, or from our own one with the number id */
INT_PTR cd_dialog(int how, HINSTANCE m, const void *t, int id, HWND owner, DLGPROC proc, LPARAM lp);
void cd_drop(HWND d, int id);                   /* hide and disable a control */

/* filedlg.c, used by both styles */
int fd_scan(struct fd *f, char ***dirs, int *nd, char ***files, int *nf);
void fd_scan_free(char **dirs, int nd, char **files, int nf);
void fd_types(HWND d, struct fd *f);
void fd_type_pattern(struct fd *f, int i);
int fd_go(HWND d, struct fd *f, const char *to);
void fd_start(HWND d, struct fd *f);
int fd_finish(HWND d, struct fd *f);
void fd_setup(HWND d, struct fd *f);
void fd_no_drive(HWND d, const char *drive);
void fd_mark_drive(HWND d, struct fd *f);
void fd_help(HWND d, struct fd *f);
/* olddlg.c */
INT_PTR CALLBACK old_proc(HWND d, UINT m, WPARAM wp, LPARAM lp);
void old_fill(HWND d, struct fd *f);
#endif
