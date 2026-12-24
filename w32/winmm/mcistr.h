/* A command string WINMM hands to an MCI driver of ours (MCIAVI32): the
 * words of the string, t[0] the command and t[1] the device, with "wait"
 * and "notify" already taken out into f. A private message: a driver that
 * does not know it leaves handled at 0 and WINMM answers
 * MCIERR_UNRECOGNIZED_COMMAND.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MCISTR_H
#define MCISTR_H
#define MCI_DRV_STRING (DRV_USER + 0x0D57)
struct mci_string {
    u32 size;                           /* sizeof (struct mci_string) */
    char **t;
    u32 n;
    DWORD f;
    char *out;                          /* the answer */
    u32 on;
    HWND cbw;                           /* the notify window */
    int handled;                        /* the driver sets it */
};

/* mcistr.c */
enum { MCIS_NUMBER, MCIS_POINT, MCIS_SPAN, MCIS_MODE, MCIS_BOOL, MCIS_FORMAT };  /* how a "status" is shown */
int mci_is(const char *a, const char *b);           /* the same word */
int mci_number(const char *s, DWORD *v);
MCIERROR mci_format(char **t, u32 n, DWORD *fmt);
int mci_status_item(char **t, u32 n, DWORD *f, DWORD *item);
void mci_status_text(int kind, DWORD v, char *out, u32 on);     /* a time: as a number */
DWORD mci_caps_item(const char *a, const char *b);
#endif
