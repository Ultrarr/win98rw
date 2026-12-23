/* SHELL.EXE: ids of the strings in shell/shell.rc (English and Russian).
 * The [Shell] section of SHELL.INI can override some of them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SHELLRES_H
#define SHELLRES_H

#define IDS_START           1   /* the Start button */
#define IDS_RUN_TITLE       2   /* the Run box */
#define IDS_RUN_PROMPT      3
#define IDS_OK              4
#define IDS_CANCEL          5
#define IDS_EXIT_TITLE      6   /* @exit's question */
#define IDS_EXIT_QUESTION   7
#define IDS_EMPTY           8   /* an empty submenu */
#define IDS_CANNOT_RUN      9   /* "...%s...": the program that did not start */
#define IDS_ERROR_TITLE     10
#define IDS_PROGRAMS        11  /* the Start menu when there is no SHELL.INI */
#define IDS_MS_DOS_PROMPT   12
#define IDS_RUN_ITEM        13
#define IDS_SHUT_DOWN_ITEM  14
#define IDS_NO_MEMORY       15  /* "...%s...": a program that found no memory to start */
#define IDS_STANDBY_ITEM    16  /* the Start menu's Stand By (with APM) */
#define IDS_BATTERY_LEFT    17  /* "...%s...": the battery's tip, the charge in percent */
#define IDS_BATTERY_AC      18  /* the same on mains power */
#define IDS_DESK_OPEN       19  /* the desktop's shortcut menu */
#define IDS_DESK_REFRESH    20
#define IDS_DESK_PROPERTIES 21
#define IDS_DESK_DELETE     22
#define IDS_DESK_RENAME     23
#define IDS_DESK_ARRANGE    24
#define IDS_DESK_LINE_UP    25
#define IDS_DELETE_TITLE    26  /* deleting a desktop item asks */
#define IDS_DELETE_FILE     27  /* "...%s..." */
#define IDS_DELETE_FOLDER   28  /* "...%s..." */
#define IDS_CANNOT_DELETE   29  /* "...%s..." */
#define IDS_CANNOT_RENAME   30  /* "...%s..." */
#define IDS_CANNOT_MOVE     31  /* "...%s..." */
#define IDS_NAME_EXISTS     32  /* "...%s..." */
#define IDS_BAD_NAME        33  /* "...%s...": not for an item of SHELL.INI */
#define IDS_BAD_CHARS       34
#define IDS_SHELL_LAST      34

/* icons (icons/, icons/README.md): SHELL.EXE's own, the Start button's,
 * the desktop items' and the language indicator's */
#define IDI_SHELL           1
#define IDI_START           2
#define IDI_COMPUTER        3
#define IDI_CONTROL         4
#define IDI_DOS             5
#define IDI_RUN             6
#define IDI_SHUTDOWN        7
#define IDI_GROUP           8
#define IDI_GAMES           9
#define IDI_NOTEPAD         10
#define IDI_FM              11
#define IDI_REGEDIT         12
#define IDI_LANG_EN         13
#define IDI_LANG_RU         14

#endif
