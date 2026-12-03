/* TESTWDM.SYS and WDMTEST.EXE (docs/WDM.md): what the program asks the
 * test driver. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TESTWDM_H
#define TESTWDM_H

#define TW_CODE(fn, method) (((0x22) << 16) | ((fn) << 2) | (method))   /* FILE_DEVICE_UNKNOWN, any access */
#define IOCTL_TW_RESULTS TW_CODE(0x800, 0)      /* METHOD_BUFFERED: out struct tw_results */
#define IOCTL_TW_FACTORIAL TW_CODE(0x801, 0)    /* METHOD_BUFFERED: in n, out n! from the device */
#define IOCTL_TW_PATTERN TW_CODE(0x802, 2)      /* METHOD_OUT_DIRECT: in a seed, out filled through the MDL */
#define IOCTL_TW_ECHO TW_CODE(0x803, 3)         /* METHOD_NEITHER: out = in */
#define IOCTL_TW_DMA TW_CODE(0x804, 0)          /* METHOD_BUFFERED: the device copies 4 KiB there and back */

/* the checks the driver made itself, one bit each */
#define TW_ENTRY 0x0001         /* DriverEntry: pool, strings, registry */
#define TW_ADDDEVICE 0x0002     /* device, stack, symbolic link, interface */
#define TW_START 0x0004         /* START_DEVICE with the edu's resources */
#define TW_REGS 0x0008          /* its registers: identity, liveness, factorial */
#define TW_IRQ 0x0010           /* its interrupt, the ISR and the DPC */
#define TW_TIMER 0x0020         /* a timer with a DPC */
#define TW_THREAD 0x0040        /* a system thread and events */
#define TW_WORK 0x0080          /* a work item */
#define TW_DMA 0x0100           /* a common buffer, read and written by the device */
#define TW_PCR 0x0200           /* FS selects the processor control region: fs:[0], fs:[124h] */
#define TW_ALL 0x03FF

struct tw_results {
    unsigned long passed, failed;   /* TW_* */
    unsigned long interrupts;       /* the ISR's count */
    unsigned long creates, closes;  /* IRP_MJ_CREATE and IRP_MJ_CLOSE seen */
    unsigned long ident;            /* the edu's identification register */
};
#endif
