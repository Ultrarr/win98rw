/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_FILES_H
#define W98RW_VENDOR_FILES_H

/* File handles, paths and volumes (kernel/kfsw32.c). */
#define W98RW_FS_DRIVES                0x420
#define W98RW_FS_OPEN                  0x421
#define W98RW_FS_CLOSE                 0x422
#define W98RW_FS_READ                  0x423
#define W98RW_FS_WRITE                 0x424
#define W98RW_FS_SEEK                  0x425
#define W98RW_FS_INFO                  0x426
#define W98RW_INFO_CD                  0x100    /* EDX, beside the open mode: a CD-ROM drive's */
#define W98RW_INFO_FSD                 0x200    /* or a file that a VxD file system driver reads */
#define W98RW_FS_SET_TIME              0x427
/* EDX of W98RW_FS_SET_TIME: which time, numbered as AL of INT 21h AH=57h */
#define FT_WRITTEN 1
#define FT_USED    5                    /* only the date counts */
#define FT_MADE    7
/* beside it: by INT 21h's rules, not SetFileTime's (dos_time_ok); its AL=0,
 * 4 and 6 too: ECX the time, EDX the 10 ms units */
#define FT_DOS     0x100
#define W98RW_FS_PATH                  0x428
#define W98RW_FS_RENAME                0x429
#define W98RW_FS_FIND_FIRST            0x42A
#define W98RW_FS_FIND_NEXT             0x42B
#define W98RW_FS_SPACE                 0x42C
#define W98RW_FS_COMMIT                0x42D    /* EDX 0, or: */
#define W98RW_COMMIT_CLOSE             1        /* only what the close of EBX would write (a removable disk);
                                                 * EBX 0: waits for the flush that earlier calls left */
#define W98RW_FS_VOLUME                0x42E
#define W98RW_FS_ADDREF                0x42F

/* SUBST drives (kernel/subst.c): EBX drive, ECX what to do */
#define W98RW_SUBST                    0x480
#define SUBST_MAX  260                  /* the directory as programs are told it */
#define SUBST_REAL 68                   /* the same in 8.3 names, as long as DOS takes one */
#define SUBST_GONE 0x80000000u          /* a change: the drive went */

/* locked byte ranges (kernel/kfsrange.c): EBX a file handle, ECX: */
#define W98RW_FS_RANGE                 0x481
#define W98RW_RANGE_LOCK   0            /* ESI the first byte, EDI how many */
#define W98RW_RANGE_UNLOCK 1
#define W98RW_RANGE_READ   2            /* may EDI bytes be read at the handle's position? */
#define W98RW_RANGE_WRITE  3
/* EAX of W98RW_RANGE_READ, _WRITE: only the drive's own driver knows, at
 * the transfer: it has to be one call */
#define W98RW_RANGE_WHOLE  0xFFFF
#define W98RW_RANGE_GONE   5            /* the process with the address space ESI ended (no handle) */
#define W98RW_RANGE_LEAVE  4            /* the process with the address space ESI closed its last handle to it */

/* The disk that a call needs is not in the drive (kernel/kfskept.c). Only a
 * caller that may wait gets W98RW_E_DISK. The registers are for the question
 * to the user: EBX the drive (0 = A:) | the volume << 8, ECX the serial
 * number, EDX, ESI, EDI the label (11 characters and a 0). The call is made
 * again after OK. After Cancel W98RW_FS_DISK comes first, with EBX as it was
 * given: the call then goes on, or fails, without that disk. */
#define W98RW_FS_DISK                  0x482
#define W98RW_E_DISK                   999

/* FS_READ and FS_WRITE: the caller's buffer is not there (ERROR_NOACCESS) */
#define W98RW_E_BUFFER                 998

#endif
