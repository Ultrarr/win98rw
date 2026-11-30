/* REGEDIT.EXE: the window version (regwin.c) and its resource ids.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef REGWIN_H
#define REGWIN_H

#define IDR_MENU 1
#define IDD_EDIT 10
#define IDD_DWORD 11
#define IDD_ASK 12

#define IDC_NAME 1001
#define IDC_DATA 1002
#define IDC_DATALABEL 1003
#define IDC_HEX 1004
#define IDC_DEC 1005

#define IDM_IMPORT 101
#define IDM_EXPORT 102
#define IDM_EXIT 103
#define IDM_MODIFY 110
#define IDM_NEWKEY 111
#define IDM_NEWSTR 112
#define IDM_NEWBIN 113
#define IDM_NEWDWORD 114
#define IDM_DELETE 115
#define IDM_RENAME 116
#define IDM_REFRESH 120
#define IDM_ABOUT 130

#ifndef RC_INVOKED
/* Runs the registry editor window; test: the self-test (REGEDIT /T).
 * Returns the exit code, or -1 when no window could be made (then the
 * text-mode editor is used). */
int regwin_main(int test);
#endif
#endif
