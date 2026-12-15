/* REGEDIT.EXE: the window version (regwin.c) and its resource ids.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef REGWIN_H
#define REGWIN_H

#define IDR_MENU 1
#define IDR_POPUP 2                 /* the shortcut menus: a key, a value, no value */

/* icons (icons/): the program, the tree's root, keys, string and other values */
#define IDI_REGEDIT 1
#define IDI_COMPUTER 2
#define IDI_FOLDER 3
#define IDI_FOLDER_OPEN 4
#define IDI_STRING 5
#define IDI_BINARY 6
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
#define IDM_EXPAND 117
#define IDM_COPYNAME 118
#define IDM_REFRESH 120
#define IDM_ABOUT 130

/* strings (regedit.rc, English and Russian) */
#define IDS_TITLE 200
#define IDS_MYCOMPUTER 201
#define IDS_DEFAULT 202
#define IDS_NOTSET 203
#define IDS_ZEROBIN 204
#define IDS_COL_NAME 205
#define IDS_COL_DATA 206
#define IDS_CONFIRM 207
#define IDS_ABOUT 208
#define IDS_COLLAPSE 209
#define IDS_EDIT_STRING 210
#define IDS_EDIT_BINARY 211
#define IDS_BINARY_LABEL 212
#define IDS_NOT_NUMBER 213
#define IDS_NOT_HEX 214
#define IDS_CANNOT_EDIT 215
#define IDS_RENAME_VALUE 220
#define IDS_RENAME_KEY 221
#define IDS_NEW_NAME 222
#define IDS_VALUE_EXISTS 223
#define IDS_CANNOT_RENAME_VALUE 224
#define IDS_KEY_BACKSLASH 225
#define IDS_KEY_EXISTS 226
#define IDS_CANNOT_RENAME_KEY 227
#define IDS_DELETE_VALUE 230
#define IDS_CANNOT_DELETE_VALUE 231
#define IDS_DELETE_KEY 232
#define IDS_CANNOT_DELETE_KEY 233
#define IDS_NEW_KEY 240
#define IDS_CANNOT_CREATE_KEY 241
#define IDS_NEW_VALUE 242
#define IDS_CANNOT_CREATE_VALUE 243
#define IDS_EXPORT 250
#define IDS_EXPORT_BRANCH 251
#define IDS_EXPORT_ALL 252
#define IDS_CANNOT_CREATE_FILE 253
#define IDS_CANNOT_EXPORT 254
#define IDS_IMPORT 255
#define IDS_IMPORT_LABEL 256
#define IDS_CANNOT_OPEN 257
#define IDS_IMPORT_ERRORS 258
#define IDS_IMPORTED 259

#ifndef RC_INVOKED
/* Runs the registry editor window; test: the self-test (REGEDIT /T).
 * Returns the exit code, or -1 when no window could be made (then the
 * text-mode editor is used). */
int regwin_main(int test);
#endif
#endif
