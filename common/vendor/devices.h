/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_DEVICES_H
#define W98RW_VENDOR_DEVICES_H

/* WDM requests (ntkern/ntoskrnl/io.c). */
#define W98RW_WDM_OPEN                 0x430
#define W98RW_WDM_CLOSE                0x431
#define W98RW_WDM_IOCTL                0x432
#define W98RW_WDM_READ                 0x433
#define W98RW_WDM_WRITE                0x434
#define W98RW_WDM_OPEN_RELATIVE        0x435
#define W98RW_WDM_IOCTL_ASYNC          0x436
#define W98RW_WDM_RESULT               0x437
#define W98RW_WDM_INTERFACE            0x438

/* VxDs and CONFIGMG (kernel/dioc.c). */
#define W98RW_VXD_OPEN                 0x440
#define W98RW_VXD_LOAD_OPEN            0x441
#define W98RW_VXD_CLOSE                0x442
#define W98RW_VXD_IOCTL                0x443
#define W98RW_CM_LOCATE_DEVNODE        0x448
#define W98RW_CM_NODE_INFO             0x449
#define W98RW_CM_NODE_DRIVER           0x44A
#define W98RW_CM_SETUP_NODE            0x44B
/* Exclusive end of this dispatch range. */
#define W98RW_CM_LIMIT                 0x44C

#endif
