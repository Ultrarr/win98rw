/* APPTEST: the checks of COMDLG32's file dialogs (filedlg.c)
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef APPTEST_FILEDLG_H
#define APPTEST_FILEDLG_H
struct file_dialog_failure {
    int check;                          /* number of the APPTEST check */
    const char *name;
    long got;
};
const struct file_dialog_failure *file_dialogs(void);       /* NULL: all right */
#endif
