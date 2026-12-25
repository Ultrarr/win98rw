/* SPDX-License-Identifier: GPL-2.0-or-later
 * The DDK's file system driver interface (IFS spec): the I/O request,
 * the function tables and the find data, for IFSMgr (ifsmgr.c) and the
 * kernel's own FSDs (isofs.c). */
#ifndef IFSFSD_H
#define IFSFSD_H
#include "types.h"

#define PK __attribute__((packed))

struct PK ioreq {
    u32 length;
    u8 flags, user;
    u16 sfn;
    u32 pid, ppath, aux1, data;
    u16 options;
    s16 error;
    u32 rh, fh, pos, aux2, aux3, pev;
    u32 fsd[16];
};
_Static_assert(sizeof(struct ioreq) == 0x74, "IOREQ");
struct hndlfunc { u32 read, write, misc; };
struct PK hndlmisc { u16 version; u8 revision, size; u32 fn[8]; };
struct PK volfunc { u16 version; u8 revision, size; u32 fn[15]; };
struct PK w32find {
    u32 attr;
    u32 ctime[2], atime[2], wtime[2];
    u32 size_hi, size_lo, r0, r1;
    u16 name[260], alt[14];
};
_Static_assert(sizeof(struct w32find) == 592, "WIN32_FIND_DATA (Unicode)");
struct PK byhandle {
    u32 attr, ctime[2], atime[2], wtime[2], serial, size_hi, size_lo, links, idx_hi, idx_lo;
};
struct event { u32 handle, flags, func, vm; };

#define IFSMGRVERSION 0x22
#define IFS_REVISION 0x10
#define STATUS_PENDING (-1)
#define ERROR_IFSVOL_EXISTS 284

#define VFN_DELETE 0
#define VFN_DIR 1
#define VFN_FILEATTRIB 2
#define VFN_FLUSH 3
#define VFN_GETDISKINFO 4
#define VFN_OPEN 5
#define VFN_RENAME 6
#define VFN_SEARCH 7
#define VFN_QUERY 8
#define VFN_DISCONNECT 9
#define VFN_FINDOPEN 13
#define HM_SEEK 0
#define HM_CLOSE 1
#define HM_COMMIT 2
#define HM_FILELOCKS 3
#define HM_FILETIMES 4
#define HM_ENUMHANDLE 7

#define IFSFN_READ 0
#define IFSFN_WRITE 1
#define IFSFN_FINDNEXT 2
#define IFSFN_SEEK 10
#define IFSFN_CLOSE 11
#define IFSFN_COMMIT 12
#define IFSFN_FILELOCKS 13
#define IFSFN_FILETIMES 14
#define IFSFN_ENUMHANDLE 17
#define IFSFN_FINDCLOSE 18
#define IFSFN_DELETE 31
#define IFSFN_DIR 32
#define IFSFN_FILEATTRIB 33
#define IFSFN_FLUSH 34
#define IFSFN_GETDISKINFO 35
#define IFSFN_OPEN 36
#define IFSFN_RENAME 37
#define IFSFN_QUERY 39
#define IFSFN_DISCONNECT 40
#define IFSFN_FINDOPEN 44
#define IFSFH_RES_LOCAL 0x10
#define BCS_WANSI 0
#define BCS_OEM 1
#define BCS_UNI 2
#define MAP_FLAG_LOSS 1
#define MAP_FLAG_TRUNCATE 2
#define UFLG_META 1
#define UFLG_NT 2
#define UFLG_NT_DOS 4

#define IR_FSD_MOUNT 0
#define FILE_FLAG_WILDCARDS 0x80000000u
#define FILE_FLAG_HAS_STAR 0x40000000u
#define FILE_FLAG_LONG_PATH 0x20000000u
#define FILE_FLAG_KEEP_CASE 0x10000000u
#define FILE_FLAG_HAS_DOT 0x08000000u
#define FILE_FLAG_IS_LFN 0x04000000u
#define CLOSE_FOR_PROCESS 1
#define CLOSE_FINAL 2
#define LOCK_REGION 0
#define UNLOCK_REGION 1
#define LOCKF_DOS 0                 /* no lock meets another */
#define LOCKF_RD 1                  /* a read lock (NetWare's only) */
#define LOCKF_NW 2
#define LOCKF_INACTIVE 0x80         /* while the volume is locked (kfsrange.c) */
#define FILE_BEGIN 0
#define FILE_END 2
#define ENUMH_GETFILEINFO 0
#define GET_ATTRIBUTES 0
#define SET_ATTRIBUTES 1
#define GET_MODIFY_DATETIME 0         /* FILETIMES: the time in ir_aux2 */
#define SET_MODIFY_DATETIME 1
#define GET_LAST_ACCESS_DATETIME 4
#define SET_LAST_ACCESS_DATETIME 5
#define GET_CREATION_DATETIME 6     /* and its 10 ms units in ir_options */
#define SET_CREATION_DATETIME 7

#define IFS_VERSION 0x030A

/* for the kernel's own FSDs (ifsmgr.c) */
u32 ifs_add_fsd(u32 mount_fn, u32 prio);          /* a mount entry point; ~0 if no room */
static inline int fsd_fail(struct ioreq *ir, int e)
{
    ir->error = (s16)e;
    return e;
}
int fsd_ok(struct ioreq *ir);                      /* nothing to do */
int fsd_nofunc(struct ioreq *ir);                  /* ERROR_INVALID_FUNCTION */
void fsd_time(u32 *ft, u32 datetime);              /* a DOS time as the FILETIME at ft */
int fsd_attr_ok(u32 want, u32 have);               /* does a search for want find an entry with have */
/* the pattern of a search: the parsed path's last element, or "*" */
void fsd_pattern(const u8 *pp, u16 *pat, u32 max);
/* do the names of a find's answer match it, the long or the short one */
int fsd_match(const u16 *pat, const u16 *name, const u16 *alias);
extern const struct hndlmisc fsd_find_misc;        /* a search whose handle is a heap block */
#endif
