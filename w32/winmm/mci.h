/* MCI inside WINMM: the sequencer and wave audio (mciseq.c), CD audio
 * (mcicda.c) and devices of installable MCI drivers (mcidrv.c); installable
 * drivers (driver.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MCI_H
#define MCI_H
#define MCI_MAX_ID 32                   /* device IDs 1..32, shared by all types (mciid.c) */
MCIDEVICEID mci_id_new(void);
void mci_id_free(MCIDEVICEID id);
HDRVR driver_open(const char *name, const char *section, LPARAM lp);
int mcidrv_owns(MCIDEVICEID id);
MCIDEVICEID mcidrv_by_name(const char *n);
void mcidrv_process_end(DWORD pid);
void mcidrv_close_all(void);
const char *mci_type_name(UINT type);
const char *mci_file_type(const char *file);         /* the type of its extension, NULL if none */
MCIERROR mci_devcaps(MCI_GETDEVCAPS_PARMS *p, UINT type, u32 yes);
MCIERROR mci_done(MCIDEVICEID id, DWORD f, DWORD_PTR p);
void mci_open_type(DWORD f, const MCI_OPEN_PARMSA *o, char *type, u32 n);
MCIERROR mcidrv_open(DWORD f, MCI_OPEN_PARMSA *o, const char *type);
MCIERROR mcidrv_cmd(MCIDEVICEID id, UINT m, DWORD f, DWORD_PTR p, int wide);
MCIERROR mcidrv_string(MCIDEVICEID id, char **t, u32 n, DWORD f, char *out, u32 on, HWND cbw);
MCIERROR mcicda_open(DWORD f, MCI_OPEN_PARMSA *o);
int mcicda_owns(MCIDEVICEID id);
MCIDEVICEID mcicda_by_name(const char *n);
void mcicda_process_end(DWORD pid);
void mcicda_close_all(void);
MCIERROR mcicda_cmd(MCIDEVICEID id, UINT m, DWORD f, DWORD_PTR p);
int mcicda_time_arg(MCIDEVICEID id, const char *s, DWORD *v);
void mcicda_time_text(MCIDEVICEID id, DWORD v, int span, char *out, u32 on);
#endif
