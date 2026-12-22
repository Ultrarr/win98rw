/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_FILES_H
#define W98RW_VENDOR_FILES_H

/* File handles, paths and volumes (kernel/kfs.c). */
#define W98RW_FS_DRIVES                0x420
#define W98RW_FS_OPEN                  0x421
#define W98RW_FS_CLOSE                 0x422
#define W98RW_FS_READ                  0x423
#define W98RW_FS_WRITE                 0x424
#define W98RW_FS_SEEK                  0x425
#define W98RW_FS_INFO                  0x426
#define W98RW_FS_SET_TIME              0x427
#define W98RW_FS_PATH                  0x428
#define W98RW_FS_RENAME                0x429
#define W98RW_FS_FIND_FIRST            0x42A
#define W98RW_FS_FIND_NEXT             0x42B
#define W98RW_FS_SPACE                 0x42C
#define W98RW_FS_COMMIT                0x42D
#define W98RW_FS_VOLUME                0x42E
#define W98RW_FS_ADDREF                0x42F

/* FS_READ and FS_WRITE: the caller's buffer is not there (ERROR_NOACCESS) */
#define W98RW_E_BUFFER                 998

#endif
