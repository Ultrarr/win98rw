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
/* IRP_MJ_INTERNAL_DEVICE_CONTROL (NTKTEST.VXD through NTKERN), METHOD_NEITHER:
 * out the driver's PDO */
#define IOCTL_TW_INTERNAL_PDO TW_CODE(0x810, 3)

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
#define TW_FAILLOAD 0x0400      /* ZwLoadDriver of a driver whose import is missing */
#define TW_REFUSE 0x0800        /* ZwLoadDriver of a driver whose DriverEntry fails */
#define TW_LATEWORK 0x1000      /* ... and leaves a work item, waiting or running */
#define TW_ALL 0x1FFF

struct tw_results {
    unsigned long passed, failed;   /* TW_* */
    unsigned long interrupts;       /* the ISR's count */
    unsigned long creates, closes;  /* IRP_MJ_CREATE and IRP_MJ_CLOSE seen */
    unsigned long ident;            /* the edu's identification register */
};
/* NTKTEST.VXD's checks of NTKERN's VxD services (tests/ntktest.c), one
 * bit each: at Device_Init, before NTOSKRNL runs ... */
#define NB_VERSION 0x01         /* _NTKERN_Get_Version: 4.10 */
#define NB_CREATE 0x02          /* _NtKernCreateFile: no such name */
#define NB_HANDLE 0x04          /* close, read, device control: no such handle */
#define NB_DEVNODE 0x08         /* _NtKernPhysicalDeviceObjectToDevNode(0): 0 */
#define NB_WORK 0x10            /* _NtKernQueueWorkItem: the routine ran */
#define NB_CACHE 0x20           /* _NtKernSetPhysicalCacheTypeRange: defaults, bad ranges */
#define NB_ALL 0x3F
/* ... and with TESTWDM.SYS */
#define NF_OPEN 0x01            /* _NtKernCreateFile: \??\TESTWDM */
#define NF_IOCTL 0x02           /* _NtKernDeviceIoControl: the device's factorial */
#define NF_RW 0x04              /* _NtKernWriteFile, _NtKernReadFile */
#define NF_PDO 0x08             /* _NtKernInternalDeviceIoControl gives the PDO, its device node */
#define NF_CANCEL 0x10          /* _NtKernCancelIoFile */
#define NF_WORK 0x20            /* _NtKernQueueWorkItem: NTOSKRNL's worker thread runs it */
#define NF_CLOSE 0x40           /* _NtKernClose, then the handle is gone */
#define NF_ALL 0x7F
#endif
