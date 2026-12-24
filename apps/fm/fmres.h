/* FM.EXE string IDs (fm.rc has them in English and in Russian)
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FMRES_H
#define FMRES_H

/* panels */
#define IDS_UP              1   /* size column of ".." */
#define IDS_DIR             2   /* size column of a folder */
#define IDS_SIZE_HUGE       3   /* 4 GB and more */
#define IDS_SIZE_KB         4   /* %lu: file size in KB, size column */
#define IDS_KB              5   /* %lu: kilobytes, footer */
#define IDS_MB              6   /* %lu: megabytes, footer */
#define IDS_MARKED          7   /* %d items, %s size */
#define IDS_FREE            8   /* %s size */

/* status line */
#define IDS_PROGRESS        9   /* %s what, %s name */
#define IDS_COPYING         10
#define IDS_MOVING          11
#define IDS_DELETING        12
#define IDS_DRIVE_LEFT      13
#define IDS_DRIVE_RIGHT     14

/* input box */
#define IDS_OK              15
#define IDS_CANCEL          16
#define IDS_COPY            17  /* titles */
#define IDS_MOVE            18
#define IDS_COPY_ONE        19  /* %s name */
#define IDS_COPY_MANY       20  /* %d items */
#define IDS_MOVE_ONE        21
#define IDS_MOVE_MANY       22
#define IDS_NEWDIR          23
#define IDS_NEWDIR_PROMPT   24
#define IDS_RENAME          25
#define IDS_RENAME_PROMPT   26

/* questions */
#define IDS_DEL_FILE        27  /* %s name */
#define IDS_DEL_DIR         28  /* %s name */
#define IDS_DEL_MANY        29  /* %d items */
#define IDS_EXISTS          30  /* %s path */
#define IDS_INTO_ITSELF     31  /* %s path */
#define IDS_NO_PROGRAM      32  /* %s ext, %s ext, %s FM.INI */
#define IDS_HELP            33

/* errors: "what", the name, then IDS_ERROR */
#define IDS_ERROR           34  /* %s what, %s name, %lu code */
#define IDS_ERR_RUN         35
#define IDS_ERR_START       36
#define IDS_ERR_NOFOLDER    37
#define IDS_ERR_COPY        38
#define IDS_ERR_MOVE        39
#define IDS_ERR_DELETE      40
#define IDS_ERR_MKDIR       41
#define IDS_ERR_RENAME      42
#define IDS_ERR_OPENDIR     43
#define IDS_ERR_DRIVE       44
#define IDS_ERR_FLUSH       45

/* key bar: F1..F10, then the short forms for narrow screens */
#define IDS_KEY1            50
#define IDS_KEYSHORT1       60

#define IDS_COUNT           70

/* the program icon (icons/app-fm.ico) */
#define IDI_FM              1

#endif
