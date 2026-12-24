/* COMDLG32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CDLG_H
#define CDLG_H
#define _COMDLG32_
#include "../lib/mini.h"
#include <commdlg.h>
#include <cderr.h>
#include <dlgs.h>

extern HINSTANCE cd_inst;
static inline const char *strchr_(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c)
            return s;
    return NULL;
}
void cd_error(DWORD e);                 /* for CommDlgExtendedError */

/* dialogs (comdlg32.rc). The controls of the file dialogs carry the
 * numbers of the SDK's dlgs.h, which templates and hook procedures use:
 * edt1 the name, cmb1 the type, cmb2 the drive, lst1 the files, lst2 the
 * folders (old style only), stc1 the folder shown, chx1, pshHelp */
#define IDD_OPEN        100             /* the Explorer style */
#define IDD_OLDOPEN     101             /* the style of Windows 3.1 */
#define IDD_NOTEMPLATE  102             /* a hook's window without a template */

#define IDD_COLOR       200
#define IDC_CC_GRID     201
#define IDC_CC_CUSTOM   202
#define IDC_CC_SAMPLE   203
#define IDC_CC_R        204
#define IDC_CC_G        205
#define IDC_CC_B        206
#define IDC_CC_ADD      207

#define IDD_FONT        300
#define IDC_CF_FACE     301
#define IDC_CF_STYLE    302
#define IDC_CF_SIZE     303
#define IDC_CF_SAMPLE   304
#define IDC_CF_UNDER    305
#define IDC_CF_STRIKE   306

/* strings */
#define IDS_SAVE        1000
#define IDS_OPEN        1001
#define IDS_NOTFOUND    1002
#define IDS_REPLACE     1003
#define IDS_BADNAME     1004
#define IDS_NODRIVE     1005
#define IDS_ALLFILES    1006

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

extern UINT cd_lbsel, cd_fileok, cd_help;       /* registered messages */
extern DWORD cd_tls;                            /* the dialog being made */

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
/* olddlg.c */
INT_PTR CALLBACK old_proc(HWND d, UINT m, WPARAM wp, LPARAM lp);
void old_fill(HWND d, struct fd *f);
#endif
