/* COMDLG32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CDLG_H
#define CDLG_H
#define _COMDLG32_
#include "../lib/mini.h"
#include <commdlg.h>
#include <cderr.h>

extern HINSTANCE cd_inst;
static inline const char *strchr_(const char *s, int c)
{
    for (; *s; s++)
        if (*s == (char)c)
            return s;
    return NULL;
}
void cd_error(DWORD e);                 /* for CommDlgExtendedError */

/* dialogs (comdlg32.rc) */
#define IDD_OPEN        100
#define IDC_FD_DIR      101
#define IDC_FD_LIST     102
#define IDC_FD_NAME     103
#define IDC_FD_TYPE     104
#define IDC_FD_DRIVES   105
#define IDC_FD_RO       106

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
#endif
