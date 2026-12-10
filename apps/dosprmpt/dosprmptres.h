/* DOSPRMPT.EXE and DOSPRMPT.DLL: ids of the strings in
 * apps/dosprmpt/dosprmpt.rc (English and Russian). SHELL /T reads
 * IDS_DOS_TITLE from DOSPRMPT.DLL too.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DOSPRMPTRES_H
#define DOSPRMPTRES_H

#define IDS_DOS_TITLE           1   /* the window title */
#define IDS_DOS_TITLE_FULL      2   /* ... while the VM runs full screen */
#define IDS_DOS_ENDED           3   /* texts in the window */
#define IDS_DOS_NEEDS_FULL      4
#define IDS_DOS_RUNS_FULL       5
#define IDS_DOS_STILL_RUNNING   6   /* closing the window */
#define IDS_DOS_CANNOT_START    7   /* DOSPRMPT.EXE could not open a window */
#define IDS_DOS_NEEDS_W98RW     8
#define IDS_DOS_VCPI_ASK        9   /* %s program: it asked for VCPI */
#define IDS_DOS_MODE_ASK        10  /* %s program: set to run in MS-DOS mode */
#define IDS_DOS_VCPI_NO_PROG    11  /* VCPI asked for in a plain prompt */
#define IDS_DOS_MODE_ITEM       12  /* the system menu's item */
#define IDS_DOS_MODE_NO_SHELL   13  /* no desktop shell to end */
#define IDS_DOS_LAST            13

/* the window icon (icons/dos-prompt.ico) */
#define IDI_DOSPRMPT            1

#endif
