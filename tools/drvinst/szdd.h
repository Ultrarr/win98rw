/* SPDX-License-Identifier: GPL-2.0-or-later
 * Files compressed by Microsoft's COMPRESS.EXE ("SZDD" header, names
 * ending in '_' such as VMM32.VX_): driver disks of the Windows 95/98 era
 * ship most of their files this way, and Windows 98's setup expands them
 * as it copies them. Format: docs/cleanroom/szdd.md. */
#ifndef DRVINST_SZDD_H
#define DRVINST_SZDD_H

/* 1 when the data starts with the SZDD header. */
int szdd_is(const unsigned char *in, unsigned long n);
/* Expands SZDD data into a new buffer (free with free()); *outn gets its
 * length. Returns 0, or -1 when the data is not SZDD or is cut short. */
int szdd_expand(const unsigned char *in, unsigned long n, unsigned char **out, unsigned long *outn);
/* The letter COMPRESS /R put in place of the last one of the name (the
 * header keeps it), 0 if it did not keep one. */
char szdd_last_char(const unsigned char *in, unsigned long n);

#endif
